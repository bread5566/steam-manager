#include "crypto.h"
#include "steam_files.h"
#include "vault.h"
#include "vdf.h"

#include <QByteArray>

#include <cassert>
#include <filesystem>
#include <iostream>

int main() {
    // 1. Test ConnectCache key (matches Python crc32)
    assert(sm::connectCacheKey("testuser") == "50d91a511");
    assert(sm::connectCacheKey("  TestUser ") == "50d91a511");

    // 2. Test AES-256-ECB + CBC roundtrip with deterministic IV
    std::string header = QByteArray("{\"typ\":\"JWT\",\"alg\":\"EdDSA\"}")
                             .toBase64(QByteArray::Base64UrlEncoding | QByteArray::OmitTrailingEquals)
                             .toStdString();
    std::string payload = QByteArray("{\"sub\":\"76561198000000001\",\"iat\":1700000000,\"exp\":2000000000}")
                              .toBase64(QByteArray::Base64UrlEncoding | QByteArray::OmitTrailingEquals)
                              .toStdString();
    std::string fakeJwt = header + "." + payload + ".c2lnbmF0dXJl";

    std::vector<uint8_t> iv(16, 0x42);
    std::string enc = sm::encryptLinuxToken(fakeJwt, "testuser", iv);
    std::string dec = sm::decryptLinuxToken(enc, "testuser");
    assert(dec == fakeJwt);

    // 3. Test JWT + NFA parsing (both ---- and : formats)
    auto [login, tok] = sm::parseNfaString("testuser----" + fakeJwt);
    assert(login.has_value() && *login == "testuser");
    assert(tok == fakeJwt);

    assert(sm::normalizeNfaInput("testuser:" + fakeJwt) == "testuser----" + fakeJwt);
    auto [login2, tok2] = sm::parseNfaString("testuser:" + fakeJwt);
    assert(login2.has_value() && *login2 == "testuser");
    assert(tok2 == fakeJwt);

    auto jwt = sm::parseJwt(tok);
    assert(jwt.steam_id.has_value() && *jwt.steam_id == "76561198000000001");
    assert(jwt.expires_at.has_value() && *jwt.expires_at == 2000000000);

    // 4. Test VDF roundtrip
    std::string sampleVdf = "\"users\"\n{\n\t\"123\"\n\t{\n\t\t\"AccountName\"\t\t\"alice\"\n\t}\n}\n";
    auto parsed = sm::vdfLoads(sampleVdf);
    auto* users = parsed.find("users");
    assert(users && users->isMap);
    auto* u123 = users->find("123");
    assert(u123 && u123->find("AccountName")->value == "alice");

    // 5. Test Vault + Steam injection + local removal in temp dir
    auto tmpDir = std::filesystem::temp_directory_path() / "steam_manager_cpp_test";
    std::filesystem::remove_all(tmpDir);
    std::filesystem::create_directories(tmpDir);

    sm::AccountVault vault(tmpDir / "accounts.json");
    vault.upsert("testuser", fakeJwt, "main acc");
    auto loaded = vault.load();
    assert(loaded.size() == 1);
    assert(loaded[0].account_name == "testuser");
    assert(loaded[0].note == "main acc");

    auto paths = sm::detectSteamPaths(tmpDir / "steam");
    auto [sid, cacheKey] = sm::injectAccountToken(paths, "testuser", fakeJwt);
    assert(sid == "76561198000000001");
    assert(cacheKey == "50d91a511");

    auto localAccs = sm::listLocalAccounts(paths);
    assert(localAccs.size() == 1);
    assert(localAccs[0].account_name == "testuser");
    assert(localAccs[0].has_token && localAccs[0].token_decryptable);

    auto extracted = sm::extractLocalTokens(paths);
    assert(extracted.size() == 1);
    assert(std::get<2>(extracted[0]) == fakeJwt);

    assert(sm::removeLocalAccount(paths, sid, "testuser"));
    assert(sm::listLocalAccounts(paths).empty());
    assert(sm::extractLocalTokens(paths).empty());

    std::filesystem::remove_all(tmpDir);
    std::cout << "ALL C++ CORE TESTS PASSED!\n";
    return 0;
}
