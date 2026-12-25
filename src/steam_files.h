#pragma once

#include <filesystem>
#include <optional>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

namespace sm {

struct SteamPaths {
    std::filesystem::path steam_dir;
    std::filesystem::path local_vdf;
    std::filesystem::path config_vdf;
    std::filesystem::path loginusers_vdf;
    std::filesystem::path registry_vdf;
};

struct LocalSteamAccount {
    std::string steam_id;
    std::string account_name;
    std::string persona_name;
    bool most_recent = false;
    bool allow_auto_login = false;
    bool has_token = false;
    bool token_decryptable = false;
};

SteamPaths detectSteamPaths(const std::optional<std::filesystem::path>& customSteamDir = std::nullopt);

// Returns {steam_id, connect_cache_key}
std::pair<std::string, std::string> injectAccountToken(
    const SteamPaths& paths,
    const std::string& accountName,
    const std::string& refreshToken,
    const std::optional<std::string>& steamId = std::nullopt,
    const std::optional<std::string>& personaName = std::nullopt);

std::vector<LocalSteamAccount> listLocalAccounts(const SteamPaths& paths);

// Returns list of {account_name, steam_id, plaintext_jwt}
std::vector<std::tuple<std::string, std::string, std::string>> extractLocalTokens(
    const SteamPaths& paths);

std::string switchLocalAccount(const SteamPaths& paths, const std::string& accountName);

bool removeLocalAccount(
    const SteamPaths& paths,
    const std::string& steamId,
    const std::string& accountName = "");

bool isSteamRunning();
void stopSteam(double timeoutSec = 10.0);
void startSteam();

}  // namespace sm
