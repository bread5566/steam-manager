#include "steam_files.h"
#include "crypto.h"
#include "vdf.h"

#include <QProcess>
#include <QStandardPaths>

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstdlib>
#include <ctime>
#include <fstream>
#include <stdexcept>
#include <thread>

namespace sm {

namespace {

std::string trim(const std::string& s) {
    size_t start = 0;
    while (start < s.size() && std::isspace(static_cast<unsigned char>(s[start]))) ++start;
    size_t end = s.size();
    while (end > start && std::isspace(static_cast<unsigned char>(s[end - 1]))) --end;
    return s.substr(start, end - start);
}

std::string toLower(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

std::filesystem::path homeDir() {
    const char* h = std::getenv("HOME");
    return std::filesystem::path(h ? h : ".");
}

std::filesystem::path findLocalVdf(const std::filesystem::path& steamDir) {
    auto primary = steamDir / "local.vdf";
    if (std::filesystem::exists(primary)) return primary;
    auto alt = steamDir / "config" / "local.vdf";
    if (std::filesystem::exists(alt)) return alt;
    return primary;
}

std::filesystem::path findRegistryVdf(const std::filesystem::path& steamDir, const std::filesystem::path& home) {
    if (steamDir.string().find(".var/app/com.valvesoftware.Steam") != std::string::npos) {
        return home / ".var/app/com.valvesoftware.Steam/.steam/registry.vdf";
    }
    auto sibling = steamDir / "registry.vdf";
    if (std::filesystem::exists(sibling)) return sibling;
    return home / ".steam/registry.vdf";
}

void backupFile(const std::filesystem::path& p) {
    if (!std::filesystem::exists(p)) return;
    auto bak = p;
    bak += ".bak";
    std::error_code ec;
    std::filesystem::copy_file(p, bak, std::filesystem::copy_options::overwrite_existing, ec);
}

VdfNode readVdf(const std::filesystem::path& p) {
    if (!std::filesystem::exists(p)) return VdfNode::makeMap();
    std::ifstream in(p, std::ios::binary);
    if (!in) return VdfNode::makeMap();
    std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    if (trim(text).empty()) return VdfNode::makeMap();
    return vdfLoads(text);
}

void writeVdf(const std::filesystem::path& p, const VdfNode& data) {
    std::filesystem::create_directories(p.parent_path());
    backupFile(p);
    auto tmp = p;
    tmp += ".tmp";
    {
        std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
        if (!out) {
            throw std::runtime_error("Cannot write VDF file: " + tmp.string());
        }
        std::string dumped = vdfDumps(data) + "\n";
        out.write(dumped.data(), static_cast<std::streamsize>(dumped.size()));
    }
    std::filesystem::rename(tmp, p);
}

const VdfNode* getConnectCache(const VdfNode& localData) {
    const VdfNode* n = vdfFollowPathCI(
        localData, {"MachineUserConfigStore", "Software", "valve", "Steam", "ConnectCache"});
    return (n && n->isMap) ? n : nullptr;
}

std::string getStringCI(const VdfNode& map, const std::string& key) {
    auto [_, ptr] = map.findCI(key);
    if (ptr && !ptr->isMap) return ptr->value;
    return "";
}

}  // namespace

SteamPaths detectSteamPaths(const std::optional<std::filesystem::path>& customSteamDir) {
    auto home = homeDir();
    if (customSteamDir.has_value()) {
        auto dir = std::filesystem::weakly_canonical(*customSteamDir);
        return SteamPaths{
            dir,
            findLocalVdf(dir),
            dir / "config" / "config.vdf",
            dir / "config" / "loginusers.vdf",
            findRegistryVdf(dir, home),
        };
    }

    std::vector<std::filesystem::path> candidates = {
        home / ".local/share/Steam",
        home / ".steam/steam",
        home / ".var/app/com.valvesoftware.Steam/.local/share/Steam",
        home / ".var/app/com.valvesoftware.Steam/.steam/steam",
    };

    std::filesystem::path chosen = home / ".local/share/Steam";
    for (const auto& cand : candidates) {
        if (std::filesystem::exists(cand / "config" / "loginusers.vdf") ||
            std::filesystem::exists(cand / "local.vdf")) {
            chosen = cand;
            break;
        }
    }

    return SteamPaths{
        chosen,
        findLocalVdf(chosen),
        chosen / "config" / "config.vdf",
        chosen / "config" / "loginusers.vdf",
        findRegistryVdf(chosen, home),
    };
}

std::pair<std::string, std::string> injectAccountToken(
    const SteamPaths& paths,
    const std::string& accountName,
    const std::string& refreshToken,
    const std::optional<std::string>& steamId,
    const std::optional<std::string>& personaName) {
    std::string accountClean = trim(accountName);
    std::string tokenClean = trim(refreshToken);
    if (accountClean.empty()) throw std::invalid_argument("Account name cannot be empty");
    if (tokenClean.empty()) throw std::invalid_argument("Refresh token cannot be empty");

    std::string resolvedSteamId;
    if (steamId.has_value() && !steamId->empty()) {
        resolvedSteamId = *steamId;
    } else {
        auto jwt = parseJwt(tokenClean);
        if (!jwt.steam_id.has_value() || jwt.steam_id->empty()) {
            throw std::invalid_argument("Could not extract SteamID64 ('sub') from JWT token");
        }
        resolvedSteamId = *jwt.steam_id;
    }

    // 1. Encrypt token & update local.vdf
    std::string cacheKey = connectCacheKey(accountClean);
    std::string encryptedHex = encryptLinuxToken(tokenClean, accountClean);

    VdfNode localData = readVdf(paths.local_vdf);
    VdfNode& connectCache = vdfEnsurePath(
        localData, {"MachineUserConfigStore", "Software", "Valve", "Steam", "ConnectCache"});
    connectCache.setString(cacheKey, encryptedHex);
    writeVdf(paths.local_vdf, localData);

    // 2. Update config.vdf -> Accounts -> <account_name> -> SteamID
    VdfNode configData = readVdf(paths.config_vdf);
    VdfNode& accountsMap = vdfEnsurePath(
        configData, {"InstallConfigStore", "Software", "Valve", "Steam", "Accounts"});
    auto [existingCfgKey, existingCfgPtr] = accountsMap.findCI(accountClean);
    std::string targetKey = existingCfgKey.empty() ? toLower(accountClean) : existingCfgKey;
    VdfNode accEntry = (existingCfgPtr && existingCfgPtr->isMap) ? *existingCfgPtr : VdfNode::makeMap();
    accEntry.setString("SteamID", resolvedSteamId);
    accountsMap.set(targetKey, std::move(accEntry));
    writeVdf(paths.config_vdf, configData);

    // 3. Update loginusers.vdf
    VdfNode loginData = readVdf(paths.loginusers_vdf);
    VdfNode& users = vdfEnsurePath(loginData, {"users"});

    for (auto& [uid, entry] : users.entries) {
        if (entry.isMap && uid != resolvedSteamId) {
            for (const char* flag : {"AutoLogin", "AllowAutoLogin", "MostRecent"}) {
                auto [fkey, fptr] = entry.findCI(flag);
                if (fptr) fptr->value = "0";
            }
        }
    }

    VdfNode* existingPtr = users.find(resolvedSteamId);
    VdfNode existing = (existingPtr && existingPtr->isMap) ? *existingPtr : VdfNode::makeMap();
    std::string existingPersona = getStringCI(existing, "PersonaName");
    std::string finalPersona = (personaName.has_value() && !personaName->empty())
                                   ? *personaName
                                   : (!existingPersona.empty() ? existingPersona : accountClean);

    existing.setString("AccountName", accountClean);
    existing.setString("PersonaName", finalPersona);
    existing.setString("RememberPassword", "1");
    existing.setString("WantsOfflineMode", "0");
    existing.setString("SkipOfflineModeWarning", "0");
    existing.setString("AutoLogin", "1");
    existing.setString("MostRecent", "1");
    existing.setString("timestamp", std::to_string(static_cast<int64_t>(std::time(nullptr))));
    users.set(resolvedSteamId, std::move(existing));
    writeVdf(paths.loginusers_vdf, loginData);

    // 4. Update registry.vdf
    VdfNode regData = readVdf(paths.registry_vdf);
    VdfNode& steamReg = vdfEnsurePath(
        regData, {"Registry", "HKCU", "Software", "Valve", "Steam"});
    steamReg.setString("AutoLoginUser", accountClean);
    steamReg.setString("RememberPassword", "1");
    writeVdf(paths.registry_vdf, regData);

    return {resolvedSteamId, cacheKey};
}

std::vector<LocalSteamAccount> listLocalAccounts(const SteamPaths& paths) {
    VdfNode loginData = readVdf(paths.loginusers_vdf);
    auto [_, usersPtr] = loginData.findCI("users");
    if (!usersPtr || !usersPtr->isMap) return {};

    VdfNode localData = readVdf(paths.local_vdf);
    const VdfNode* connectCache = getConnectCache(localData);

    std::vector<LocalSteamAccount> result;
    for (const auto& [steamId, entry] : usersPtr->entries) {
        if (!entry.isMap) continue;
        std::string accName = getStringCI(entry, "AccountName");
        std::string persona = getStringCI(entry, "PersonaName");
        std::string mostRecent = getStringCI(entry, "MostRecent");
        std::string autoLogin = getStringCI(entry, "AutoLogin");
        std::string allowAuto = getStringCI(entry, "AllowAutoLogin");

        bool hasToken = false;
        bool decryptable = false;
        if (!accName.empty() && connectCache) {
            std::string key = connectCacheKey(accName);
            std::string blob = getStringCI(*connectCache, key);
            if (!blob.empty()) {
                hasToken = true;
                try {
                    std::string pt = decryptLinuxToken(blob, accName);
                    decryptable = isLikelySteamJwt(pt);
                } catch (...) {
                    decryptable = false;
                }
            }
        }

        LocalSteamAccount acc;
        acc.steam_id = steamId;
        acc.account_name = accName;
        acc.persona_name = persona;
        acc.most_recent = (mostRecent == "1" || autoLogin == "1");
        acc.allow_auto_login = (autoLogin == "1" || allowAuto == "1");
        acc.has_token = hasToken;
        acc.token_decryptable = decryptable;
        result.push_back(std::move(acc));
    }
    return result;
}

std::vector<std::tuple<std::string, std::string, std::string>> extractLocalTokens(
    const SteamPaths& paths) {
    VdfNode loginData = readVdf(paths.loginusers_vdf);
    auto [_, usersPtr] = loginData.findCI("users");
    if (!usersPtr || !usersPtr->isMap) return {};

    VdfNode localData = readVdf(paths.local_vdf);
    const VdfNode* connectCache = getConnectCache(localData);
    if (!connectCache) return {};

    std::vector<std::tuple<std::string, std::string, std::string>> extracted;
    for (const auto& [steamId, entry] : usersPtr->entries) {
        if (!entry.isMap) continue;
        std::string accName = getStringCI(entry, "AccountName");
        if (accName.empty()) continue;

        std::string key = connectCacheKey(accName);
        std::string blob = getStringCI(*connectCache, key);
        if (blob.empty()) continue;

        try {
            std::string token = decryptLinuxToken(blob, accName);
            if (isLikelySteamJwt(token)) {
                extracted.emplace_back(accName, steamId, token);
            }
        } catch (...) {
            continue;
        }
    }
    return extracted;
}

std::string switchLocalAccount(const SteamPaths& paths, const std::string& accountName) {
    VdfNode loginData = readVdf(paths.loginusers_vdf);
    auto [_, usersPtr] = loginData.findCI("users");
    if (!usersPtr || !usersPtr->isMap) {
        throw std::runtime_error("No accounts found in loginusers.vdf");
    }

    std::string targetUid;
    std::string targetActualName;
    std::string needle = toLower(trim(accountName));
    for (const auto& [uid, entry] : usersPtr->entries) {
        if (!entry.isMap) continue;
        std::string accName = getStringCI(entry, "AccountName");
        if (!accName.empty() && toLower(accName) == needle) {
            targetUid = uid;
            targetActualName = accName;
            break;
        }
    }

    if (targetUid.empty()) {
        throw std::runtime_error("Account '" + accountName + "' not found in loginusers.vdf");
    }

    for (auto& [uid, entry] : usersPtr->entries) {
        if (!entry.isMap) continue;
        bool isTarget = (uid == targetUid);
        for (const char* flag : {"AutoLogin", "AllowAutoLogin", "MostRecent"}) {
            auto [fkey, fptr] = entry.findCI(flag);
            if (fptr) fptr->value = isTarget ? "1" : "0";
        }
        if (isTarget) {
            entry.setString("AutoLogin", "1");
            entry.setString("MostRecent", "1");
            entry.setString("RememberPassword", "1");
            entry.setString("timestamp", std::to_string(static_cast<int64_t>(std::time(nullptr))));
        }
    }
    writeVdf(paths.loginusers_vdf, loginData);

    VdfNode configData = readVdf(paths.config_vdf);
    VdfNode& accountsMap = vdfEnsurePath(
        configData, {"InstallConfigStore", "Software", "Valve", "Steam", "Accounts"});
    auto [existingCfgKey, existingCfgPtr] = accountsMap.findCI(targetActualName);
    std::string targetKey = existingCfgKey.empty() ? toLower(targetActualName) : existingCfgKey;
    VdfNode accEntry = (existingCfgPtr && existingCfgPtr->isMap) ? *existingCfgPtr : VdfNode::makeMap();
    accEntry.setString("SteamID", targetUid);
    accountsMap.set(targetKey, std::move(accEntry));
    writeVdf(paths.config_vdf, configData);

    VdfNode regData = readVdf(paths.registry_vdf);
    VdfNode& steamReg = vdfEnsurePath(
        regData, {"Registry", "HKCU", "Software", "Valve", "Steam"});
    steamReg.setString("AutoLoginUser", targetActualName);
    steamReg.setString("RememberPassword", "1");
    writeVdf(paths.registry_vdf, regData);

    return targetUid;
}

bool removeLocalAccount(
    const SteamPaths& paths,
    const std::string& steamId,
    const std::string& accountName) {
    bool removedAny = false;
    std::string resolvedAccountName = trim(accountName);

    // 1. Remove from loginusers.vdf
    if (std::filesystem::exists(paths.loginusers_vdf)) {
        VdfNode loginData = readVdf(paths.loginusers_vdf);
        auto [_, usersPtr] = loginData.findCI("users");
        if (usersPtr && usersPtr->isMap) {
            if (resolvedAccountName.empty()) {
                if (auto* entry = usersPtr->find(steamId); entry && entry->isMap) {
                    resolvedAccountName = getStringCI(*entry, "AccountName");
                }
            }
            if (usersPtr->remove(steamId)) {
                writeVdf(paths.loginusers_vdf, loginData);
                removedAny = true;
            }
        }
    }

    // 2. Remove ConnectCache entry from local.vdf
    if (!resolvedAccountName.empty() && std::filesystem::exists(paths.local_vdf)) {
        VdfNode localData = readVdf(paths.local_vdf);
        VdfNode* cur = &localData;
        for (const char* seg : {"MachineUserConfigStore", "Software", "Valve", "Steam", "ConnectCache"}) {
            if (!cur || !cur->isMap) {
                cur = nullptr;
                break;
            }
            auto [_, next] = cur->findCI(seg);
            cur = next;
        }
        if (cur && cur->isMap) {
            std::string cacheKey = connectCacheKey(resolvedAccountName);
            if (cur->removeCI(cacheKey)) {
                writeVdf(paths.local_vdf, localData);
                removedAny = true;
            }
        }
    }

    // 3. Remove from config.vdf -> Accounts
    if (!resolvedAccountName.empty() && std::filesystem::exists(paths.config_vdf)) {
        VdfNode configData = readVdf(paths.config_vdf);
        VdfNode* cur = &configData;
        for (const char* seg : {"InstallConfigStore", "Software", "Valve", "Steam", "Accounts"}) {
            if (!cur || !cur->isMap) {
                cur = nullptr;
                break;
            }
            auto [_, next] = cur->findCI(seg);
            cur = next;
        }
        if (cur && cur->isMap && cur->removeCI(resolvedAccountName)) {
            writeVdf(paths.config_vdf, configData);
            removedAny = true;
        }
    }

    // 4. Clear AutoLoginUser in registry.vdf if it pointed to this account
    if (!resolvedAccountName.empty() && std::filesystem::exists(paths.registry_vdf)) {
        VdfNode regData = readVdf(paths.registry_vdf);
        VdfNode* cur = &regData;
        for (const char* seg : {"Registry", "HKCU", "Software", "Valve", "Steam"}) {
            if (!cur || !cur->isMap) {
                cur = nullptr;
                break;
            }
            auto [_, next] = cur->findCI(seg);
            cur = next;
        }
        if (cur && cur->isMap) {
            auto [key, val] = cur->findCI("AutoLoginUser");
            if (val && !val->isMap && toLower(trim(val->value)) == toLower(resolvedAccountName)) {
                val->value = "";
                writeVdf(paths.registry_vdf, regData);
            }
        }
    }

    return removedAny;
}

bool isSteamRunning() {
    QProcess proc;
    proc.start("pgrep", {"-x", "steam"});
    proc.waitForFinished(2000);
    return proc.exitStatus() == QProcess::NormalExit && proc.exitCode() == 0;
}

void stopSteam(double timeoutSec) {
    if (!isSteamRunning()) return;

    QString steamBin = QStandardPaths::findExecutable("steam");
    if (!steamBin.isEmpty()) {
        QProcess::execute(steamBin, {"-shutdown"});
    }

    auto deadline = std::chrono::steady_clock::now() +
                    std::chrono::milliseconds(static_cast<int>(timeoutSec * 1000));
    while (std::chrono::steady_clock::now() < deadline) {
        if (!isSteamRunning()) return;
        std::this_thread::sleep_for(std::chrono::milliseconds(400));
    }

    QProcess::execute("pkill", {"-TERM", "-x", "steam"});
    std::this_thread::sleep_for(std::chrono::milliseconds(1000));
}

void startSteam() {
    QString steamBin = QStandardPaths::findExecutable("steam");
    if (steamBin.isEmpty()) {
        throw std::runtime_error("Не найден исполняемый файл 'steam' в PATH");
    }
    if (!QProcess::startDetached(steamBin, {})) {
        throw std::runtime_error("Не удалось запустить Steam");
    }
}

}  // namespace sm
