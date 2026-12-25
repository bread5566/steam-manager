#include "crypto.h"

#include <QByteArray>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonValue>

#include <openssl/evp.h>
#include <openssl/rand.h>
#include <openssl/sha.h>
#include <zlib.h>

#include <algorithm>
#include <cctype>
#include <ctime>
#include <iomanip>
#include <regex>
#include <sstream>
#include <stdexcept>

namespace sm {

namespace {

std::string trim(const std::string& s) {
    size_t start = 0;
    while (start < s.size() && std::isspace(static_cast<unsigned char>(s[start]))) {
        ++start;
    }
    size_t end = s.size();
    while (end > start && std::isspace(static_cast<unsigned char>(s[end - 1]))) {
        --end;
    }
    return s.substr(start, end - start);
}

std::string toLowerAscii(std::string s) {
    for (char& c : s) {
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    return s;
}

std::vector<uint8_t> deriveKey(const std::string& accountName) {
    std::vector<uint8_t> key(SHA256_DIGEST_LENGTH);
    SHA256(reinterpret_cast<const unsigned char*>(accountName.data()),
           accountName.size(),
           key.data());
    return key;
}

std::string toHex(const std::vector<uint8_t>& bytes) {
    static const char* kHex = "0123456789abcdef";
    std::string out;
    out.reserve(bytes.size() * 2);
    for (uint8_t b : bytes) {
        out.push_back(kHex[(b >> 4) & 0x0F]);
        out.push_back(kHex[b & 0x0F]);
    }
    return out;
}

std::vector<uint8_t> fromHex(const std::string& hexStr) {
    std::string s = trim(hexStr);
    if (s.size() % 2 != 0) {
        throw std::invalid_argument("Invalid hex string length");
    }
    auto nibble = [](char c) -> uint8_t {
        if (c >= '0' && c <= '9') return static_cast<uint8_t>(c - '0');
        if (c >= 'a' && c <= 'f') return static_cast<uint8_t>(c - 'a' + 10);
        if (c >= 'A' && c <= 'F') return static_cast<uint8_t>(c - 'A' + 10);
        throw std::invalid_argument("Invalid hex character");
    };
    std::vector<uint8_t> out;
    out.reserve(s.size() / 2);
    for (size_t i = 0; i < s.size(); i += 2) {
        out.push_back(static_cast<uint8_t>((nibble(s[i]) << 4) | nibble(s[i + 1])));
    }
    return out;
}

struct EvpCtxDeleter {
    void operator()(EVP_CIPHER_CTX* ctx) const { EVP_CIPHER_CTX_free(ctx); }
};
using EvpCtxPtr = std::unique_ptr<EVP_CIPHER_CTX, EvpCtxDeleter>;

}  // namespace

std::optional<bool> JwtInfo::isExpired() const {
    if (!expires_at.has_value()) {
        return std::nullopt;
    }
    return static_cast<int64_t>(std::time(nullptr)) >= *expires_at;
}

std::string connectCacheKey(const std::string& accountName) {
    std::string norm = toLowerAscii(trim(accountName));
    uLong crc = crc32(0L, Z_NULL, 0);
    crc = crc32(crc, reinterpret_cast<const Bytef*>(norm.data()), static_cast<uInt>(norm.size()));
    std::ostringstream oss;
    oss << std::hex << (crc & 0xFFFFFFFFUL) << "1";
    return oss.str();
}

std::string encryptLinuxToken(
    const std::string& token,
    const std::string& accountName,
    const std::optional<std::vector<uint8_t>>& iv) {
    if (token.empty()) {
        throw std::invalid_argument("Token must not be empty");
    }
    if (accountName.empty()) {
        throw std::invalid_argument("Account name must not be empty");
    }

    auto key = deriveKey(accountName);
    std::vector<uint8_t> ivBytes(16);
    if (iv.has_value()) {
        if (iv->size() != 16) {
            throw std::invalid_argument("IV must be exactly 16 bytes");
        }
        ivBytes = *iv;
    } else {
        if (RAND_bytes(ivBytes.data(), 16) != 1) {
            throw std::runtime_error("RAND_bytes failed");
        }
    }

    // 1. Encrypt 16-byte IV with AES-256-ECB (no padding)
    std::vector<uint8_t> encIv(16);
    {
        EvpCtxPtr ctx(EVP_CIPHER_CTX_new());
        if (!ctx) throw std::runtime_error("EVP_CIPHER_CTX_new failed");
        if (EVP_EncryptInit_ex(ctx.get(), EVP_aes_256_ecb(), nullptr, key.data(), nullptr) != 1) {
            throw std::runtime_error("EVP_EncryptInit_ex (ECB) failed");
        }
        EVP_CIPHER_CTX_set_padding(ctx.get(), 0);
        int outLen1 = 0, outLen2 = 0;
        if (EVP_EncryptUpdate(ctx.get(), encIv.data(), &outLen1, ivBytes.data(), 16) != 1 ||
            EVP_EncryptFinal_ex(ctx.get(), encIv.data() + outLen1, &outLen2) != 1) {
            throw std::runtime_error("AES-256-ECB encryption failed");
        }
        encIv.resize(static_cast<size_t>(outLen1 + outLen2));
    }

    // 2. Encrypt token with AES-256-CBC + PKCS7 padding (default in EVP)
    std::vector<uint8_t> encData(token.size() + 32);
    {
        EvpCtxPtr ctx(EVP_CIPHER_CTX_new());
        if (!ctx) throw std::runtime_error("EVP_CIPHER_CTX_new failed");
        if (EVP_EncryptInit_ex(ctx.get(), EVP_aes_256_cbc(), nullptr, key.data(), ivBytes.data()) != 1) {
            throw std::runtime_error("EVP_EncryptInit_ex (CBC) failed");
        }
        int outLen1 = 0, outLen2 = 0;
        if (EVP_EncryptUpdate(ctx.get(), encData.data(), &outLen1,
                              reinterpret_cast<const unsigned char*>(token.data()),
                              static_cast<int>(token.size())) != 1 ||
            EVP_EncryptFinal_ex(ctx.get(), encData.data() + outLen1, &outLen2) != 1) {
            throw std::runtime_error("AES-256-CBC encryption failed");
        }
        encData.resize(static_cast<size_t>(outLen1 + outLen2));
    }

    std::vector<uint8_t> combined;
    combined.reserve(encIv.size() + encData.size());
    combined.insert(combined.end(), encIv.begin(), encIv.end());
    combined.insert(combined.end(), encData.begin(), encData.end());
    return toHex(combined);
}

std::string decryptLinuxToken(const std::string& blobHex, const std::string& accountName) {
    auto raw = fromHex(blobHex);
    if (raw.size() < 32 || (raw.size() - 16) % 16 != 0) {
        throw std::invalid_argument("Invalid encrypted token blob length");
    }

    auto key = deriveKey(accountName);

    // 1. Decrypt IV with AES-256-ECB (no padding)
    std::vector<uint8_t> ivBytes(16);
    {
        EvpCtxPtr ctx(EVP_CIPHER_CTX_new());
        if (!ctx) throw std::runtime_error("EVP_CIPHER_CTX_new failed");
        if (EVP_DecryptInit_ex(ctx.get(), EVP_aes_256_ecb(), nullptr, key.data(), nullptr) != 1) {
            throw std::runtime_error("EVP_DecryptInit_ex (ECB) failed");
        }
        EVP_CIPHER_CTX_set_padding(ctx.get(), 0);
        int outLen1 = 0, outLen2 = 0;
        if (EVP_DecryptUpdate(ctx.get(), ivBytes.data(), &outLen1, raw.data(), 16) != 1 ||
            EVP_DecryptFinal_ex(ctx.get(), ivBytes.data() + outLen1, &outLen2) != 1) {
            throw std::runtime_error("AES-256-ECB decryption failed");
        }
    }

    // 2. Decrypt ciphertext with AES-256-CBC + PKCS7 unpadding
    std::vector<uint8_t> plaintext(raw.size());
    {
        EvpCtxPtr ctx(EVP_CIPHER_CTX_new());
        if (!ctx) throw std::runtime_error("EVP_CIPHER_CTX_new failed");
        if (EVP_DecryptInit_ex(ctx.get(), EVP_aes_256_cbc(), nullptr, key.data(), ivBytes.data()) != 1) {
            throw std::runtime_error("EVP_DecryptInit_ex (CBC) failed");
        }
        int outLen1 = 0, outLen2 = 0;
        if (EVP_DecryptUpdate(ctx.get(), plaintext.data(), &outLen1,
                              raw.data() + 16, static_cast<int>(raw.size() - 16)) != 1 ||
            EVP_DecryptFinal_ex(ctx.get(), plaintext.data() + outLen1, &outLen2) != 1) {
            throw std::runtime_error("AES-256-CBC decryption failed (wrong key or corrupt blob)");
        }
        plaintext.resize(static_cast<size_t>(outLen1 + outLen2));
    }

    return std::string(reinterpret_cast<const char*>(plaintext.data()), plaintext.size());
}

JwtInfo parseJwt(const std::string& token) {
    std::string t = trim(token);
    size_t dot1 = t.find('.');
    if (dot1 == std::string::npos) {
        throw std::invalid_argument("Invalid JWT format: expected 3 dot-separated parts");
    }
    size_t dot2 = t.find('.', dot1 + 1);
    if (dot2 == std::string::npos || t.find('.', dot2 + 1) != std::string::npos) {
        throw std::invalid_argument("Invalid JWT format: expected 3 dot-separated parts");
    }

    std::string payloadB64 = t.substr(dot1 + 1, dot2 - dot1 - 1);
    QByteArray b64Bytes = QByteArray::fromStdString(payloadB64);
    QByteArray decoded = QByteArray::fromBase64(b64Bytes, QByteArray::Base64UrlEncoding | QByteArray::OmitTrailingEquals);

    QJsonParseError err{};
    QJsonDocument doc = QJsonDocument::fromJson(decoded, &err);
    if (err.error != QJsonParseError::NoError || !doc.isObject()) {
        throw std::invalid_argument("Invalid JWT payload JSON");
    }

    QJsonObject obj = doc.object();
    JwtInfo info;

    if (obj.contains("sub") && !obj["sub"].isNull()) {
        if (obj["sub"].isString()) {
            info.steam_id = obj["sub"].toString().toStdString();
        } else {
            info.steam_id = std::to_string(obj["sub"].toInteger());
        }
    }
    if (obj.contains("iat") && obj["iat"].isDouble()) {
        info.issued_at = obj["iat"].toInteger();
    }
    if (obj.contains("exp") && obj["exp"].isDouble()) {
        info.expires_at = obj["exp"].toInteger();
    }
    if (obj.contains("iss") && obj["iss"].isString()) {
        info.issuer = obj["iss"].toString().toStdString();
    }
    if (obj.contains("aud")) {
        if (obj["aud"].isString()) {
            info.audience.push_back(obj["aud"].toString().toStdString());
        } else if (obj["aud"].isArray()) {
            for (const QJsonValue& v : obj["aud"].toArray()) {
                info.audience.push_back(v.toString().toStdString());
            }
        }
    }
    return info;
}

bool isLikelySteamJwt(const std::string& token) {
    std::string t = trim(token);
    if (t.size() < 10 || t.rfind("ey", 0) != 0) {
        return false;
    }
    size_t dots = static_cast<size_t>(std::count(t.begin(), t.end(), '.'));
    return dots == 2;
}

std::pair<std::optional<std::string>, std::string> parseNfaString(const std::string& raw) {
    std::string text = trim(raw);
    if (text.empty()) {
        throw std::invalid_argument("Empty NFA input");
    }

    auto hasAnySep = [](const std::string& s) {
        return s.find("----") != std::string::npos ||
               s.find('|') != std::string::npos ||
               s.find(';') != std::string::npos ||
               s.find(':') != std::string::npos ||
               s.find(' ') != std::string::npos ||
               s.find('\t') != std::string::npos;
    };

    if (isLikelySteamJwt(text) && !hasAnySep(text)) {
        return {std::nullopt, text};
    }

    const std::vector<std::string> seps = {"----", "::", "|", ";", ":", "\t", " "};
    for (const auto& sep : seps) {
        if (text.find(sep) == std::string::npos) continue;
        std::vector<std::string> parts;
        size_t pos = 0;
        while (true) {
            size_t found = text.find(sep, pos);
            std::string piece = trim(found == std::string::npos ? text.substr(pos) : text.substr(pos, found - pos));
            if (!piece.empty()) {
                parts.push_back(piece);
            }
            if (found == std::string::npos) break;
            pos = found + sep.size();
        }
        for (size_t idx = 0; idx < parts.size(); ++idx) {
            if (isLikelySteamJwt(parts[idx])) {
                std::optional<std::string> login;
                if (idx > 0) {
                    std::string rawLogin = parts[0];
                    // If user pasted "login:pass----eyJ...", take just the login before ':'
                    size_t colonPos = rawLogin.find(':');
                    if (colonPos != std::string::npos && colonPos > 0) {
                        rawLogin = trim(rawLogin.substr(0, colonPos));
                    }
                    if (!rawLogin.empty()) login = rawLogin;
                }
                return {login, parts[idx]};
            }
        }
    }

    static const std::regex kJwtRe(R"((ey[A-Za-z0-9_-]+\.[A-Za-z0-9_-]+\.[A-Za-z0-9_-]+))");
    std::smatch m;
    if (std::regex_search(text, m, kJwtRe)) {
        std::string token = m[1].str();
        std::string prefix = text.substr(0, static_cast<size_t>(m.position(1)));
        const std::string stripChars = " -:|;\t";
        size_t s = prefix.find_first_not_of(stripChars);
        size_t e = prefix.find_last_not_of(stripChars);
        std::optional<std::string> login;
        if (s != std::string::npos && e != std::string::npos) {
            std::string cleaned = prefix.substr(s, e - s + 1);
            size_t sepPos = cleaned.find_first_of(" \t:");
            login = (sepPos == std::string::npos) ? cleaned : cleaned.substr(0, sepPos);
        }
        return {login, token};
    }

    throw std::invalid_argument(
        "Could not recognize a Steam JWT token (expected 'login----eyJ...' or 'login:eyJ...')");
}

std::string normalizeNfaInput(const std::string& raw) {
    // Convert "login:eyJ..." (where ':' immediately precedes a JWT) to "login----eyJ..."
    static const std::regex kColonJwtRe(R"(^([^:\s]+):+(ey[A-Za-z0-9_-]+\.[A-Za-z0-9_-]+\.[A-Za-z0-9_-]+.*)$)");
    std::string t = trim(raw);
    std::smatch m;
    if (std::regex_match(t, m, kColonJwtRe)) {
        return m[1].str() + "----" + m[2].str();
    }
    return raw;
}

}  // namespace sm
