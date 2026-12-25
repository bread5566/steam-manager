#pragma once

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace sm {

struct VaultAccount {
    std::string account_name;
    std::string refresh_token;
    std::optional<std::string> steam_id;
    std::string note;
    int64_t added_at = 0;
    std::optional<int64_t> expires_at;
};

class AccountVault {
public:
    explicit AccountVault(std::optional<std::filesystem::path> path = std::nullopt);

    const std::filesystem::path& path() const { return path_; }

    std::vector<VaultAccount> load() const;
    void save(const std::vector<VaultAccount>& accounts) const;

    VaultAccount upsert(
        const std::string& accountName,
        const std::string& refreshToken,
        const std::string& note = "");

    std::optional<VaultAccount> get(const std::string& query) const;
    bool remove(const std::string& query);
    bool updateNote(const std::string& query, const std::string& note);

private:
    std::filesystem::path path_;
};

}  // namespace sm
