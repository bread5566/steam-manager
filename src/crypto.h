#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace sm {

struct JwtInfo {
    std::optional<std::string> steam_id;
    std::optional<int64_t> issued_at;
    std::optional<int64_t> expires_at;
    std::optional<std::string> issuer;
    std::vector<std::string> audience;

    std::optional<bool> isExpired() const;
};

std::string connectCacheKey(const std::string& accountName);

std::string encryptLinuxToken(
    const std::string& token,
    const std::string& accountName,
    const std::optional<std::vector<uint8_t>>& iv = std::nullopt);

std::string decryptLinuxToken(
    const std::string& blobHex,
    const std::string& accountName);

JwtInfo parseJwt(const std::string& token);

bool isLikelySteamJwt(const std::string& token);

// Returns {optional_login, token}
std::pair<std::optional<std::string>, std::string> parseNfaString(const std::string& raw);

// Normalizes formats like "login:eyJ..." into "login----eyJ..."
std::string normalizeNfaInput(const std::string& raw);

}  // namespace sm
