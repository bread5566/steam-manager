#include "vault.h"
#include "crypto.h"

#include <QByteArray>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

#include <sys/stat.h>

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <ctime>
#include <fstream>
#include <stdexcept>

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

std::filesystem::path defaultVaultPath() {
    const char* xdg = std::getenv("XDG_CONFIG_HOME");
    std::filesystem::path base;
    if (xdg && *xdg) {
        base = xdg;
    } else {
        const char* home = std::getenv("HOME");
        base = std::filesystem::path(home ? home : ".") / ".config";
    }
    return base / "steam-manager" / "accounts.json";
}

}  // namespace

AccountVault::AccountVault(std::optional<std::filesystem::path> path)
    : path_(path.has_value() ? *path : defaultVaultPath()) {}

std::vector<VaultAccount> AccountVault::load() const {
    if (!std::filesystem::exists(path_)) {
        return {};
    }

    std::ifstream in(path_, std::ios::binary);
    if (!in) {
        throw std::runtime_error("Cannot open vault file: " + path_.string());
    }
    std::string raw((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    if (trim(raw).empty()) {
        return {};
    }

    QJsonParseError err{};
    QJsonDocument doc = QJsonDocument::fromJson(QByteArray::fromStdString(raw), &err);
    if (err.error != QJsonParseError::NoError || !doc.isObject()) {
        throw std::runtime_error("Corrupt vault JSON: " + err.errorString().toStdString());
    }

    std::vector<VaultAccount> accounts;
    QJsonArray arr = doc.object().value("accounts").toArray();
    for (const QJsonValue& val : arr) {
        if (!val.isObject()) continue;
        QJsonObject obj = val.toObject();
        VaultAccount acc;
        acc.account_name = obj.value("account_name").toString().toStdString();
        acc.refresh_token = obj.value("refresh_token").toString().toStdString();
        if (obj.contains("steam_id") && !obj.value("steam_id").isNull()) {
            std::string sid = obj.value("steam_id").toString().toStdString();
            if (!sid.empty()) acc.steam_id = sid;
        }
        acc.note = obj.value("note").toString().toStdString();
        acc.added_at = obj.value("added_at").toInteger(0);
        if (obj.contains("expires_at") && !obj.value("expires_at").isNull()) {
            acc.expires_at = obj.value("expires_at").toInteger();
        }
        accounts.push_back(std::move(acc));
    }
    return accounts;
}

void AccountVault::save(const std::vector<VaultAccount>& accounts) const {
    std::filesystem::create_directories(path_.parent_path());

    QJsonArray arr;
    for (const auto& acc : accounts) {
        QJsonObject obj;
        obj["account_name"] = QString::fromStdString(acc.account_name);
        obj["refresh_token"] = QString::fromStdString(acc.refresh_token);
        if (acc.steam_id.has_value()) {
            obj["steam_id"] = QString::fromStdString(*acc.steam_id);
        } else {
            obj["steam_id"] = QJsonValue::Null;
        }
        obj["note"] = QString::fromStdString(acc.note);
        obj["added_at"] = static_cast<qint64>(acc.added_at);
        if (acc.expires_at.has_value()) {
            obj["expires_at"] = static_cast<qint64>(*acc.expires_at);
        } else {
            obj["expires_at"] = QJsonValue::Null;
        }
        arr.append(obj);
    }

    QJsonObject root;
    root["version"] = 1;
    root["accounts"] = arr;

    QByteArray jsonBytes = QJsonDocument(root).toJson(QJsonDocument::Indented);

    std::filesystem::path tmp = path_;
    tmp.replace_extension(".json.tmp");
    {
        std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
        if (!out) {
            throw std::runtime_error("Cannot write temporary vault file: " + tmp.string());
        }
        out.write(jsonBytes.constData(), jsonBytes.size());
    }
    ::chmod(tmp.c_str(), 0600);
    std::filesystem::rename(tmp, path_);
}

VaultAccount AccountVault::upsert(
    const std::string& accountName,
    const std::string& refreshToken,
    const std::string& note) {
    JwtInfo jwt = parseJwt(refreshToken);
    auto accounts = load();
    int64_t now = static_cast<int64_t>(std::time(nullptr));

    VaultAccount entry;
    entry.account_name = trim(accountName);
    entry.refresh_token = trim(refreshToken);
    entry.steam_id = jwt.steam_id;
    entry.note = trim(note);
    entry.added_at = now;
    entry.expires_at = jwt.expires_at;

    std::string targetLower = toLower(entry.account_name);
    for (auto& existing : accounts) {
        if (toLower(existing.account_name) == targetLower) {
            if (entry.note.empty() && !existing.note.empty()) {
                entry.note = existing.note;
            }
            existing = entry;
            save(accounts);
            return entry;
        }
    }

    accounts.push_back(entry);
    save(accounts);
    return entry;
}

std::optional<VaultAccount> AccountVault::get(const std::string& query) const {
    std::string q = toLower(trim(query));
    for (const auto& acc : load()) {
        if (toLower(acc.account_name) == q ||
            (acc.steam_id.has_value() && toLower(*acc.steam_id) == q)) {
            return acc;
        }
    }
    return std::nullopt;
}

bool AccountVault::remove(const std::string& query) {
    std::string q = toLower(trim(query));
    auto accounts = load();
    size_t origSize = accounts.size();
    accounts.erase(
        std::remove_if(accounts.begin(), accounts.end(), [&](const VaultAccount& acc) {
            return toLower(acc.account_name) == q ||
                   (acc.steam_id.has_value() && toLower(*acc.steam_id) == q);
        }),
        accounts.end());
    if (accounts.size() == origSize) {
        return false;
    }
    save(accounts);
    return true;
}

bool AccountVault::updateNote(const std::string& query, const std::string& note) {
    std::string q = toLower(trim(query));
    auto accounts = load();
    for (auto& acc : accounts) {
        if (toLower(acc.account_name) == q ||
            (acc.steam_id.has_value() && toLower(*acc.steam_id) == q)) {
            acc.note = trim(note);
            save(accounts);
            return true;
        }
    }
    return false;
}

}  // namespace sm
