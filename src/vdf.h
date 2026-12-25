#pragma once

#include <string>
#include <utility>
#include <vector>

namespace sm {

struct VdfNode {
    bool isMap = true;
    std::string value;
    std::vector<std::pair<std::string, VdfNode>> entries;

    static VdfNode makeString(std::string val);
    static VdfNode makeMap();

    // Case-sensitive exact lookup or insert
    VdfNode* find(const std::string& key);
    const VdfNode* find(const std::string& key) const;

    // Case-insensitive lookup returning {actual_key, pointer} or {"", nullptr}
    std::pair<std::string, VdfNode*> findCI(const std::string& key);
    std::pair<std::string, const VdfNode*> findCI(const std::string& key) const;

    // Insert or replace preserving key order (exact match)
    VdfNode& set(const std::string& key, VdfNode node);
    VdfNode& setString(const std::string& key, std::string val);

    bool remove(const std::string& key);
    bool removeCI(const std::string& key);
};

VdfNode vdfLoads(const std::string& text);
std::string vdfDumps(const VdfNode& node, int indent = 0);

VdfNode& vdfEnsurePath(VdfNode& root, const std::vector<std::string>& path);
const VdfNode* vdfFollowPathCI(const VdfNode& root, const std::vector<std::string>& path);

}  // namespace sm
