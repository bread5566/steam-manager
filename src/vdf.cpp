#include "vdf.h"

#include <algorithm>
#include <cctype>
#include <sstream>
#include <stdexcept>

namespace sm {

namespace {

bool equalsCI(const std::string& a, const std::string& b) {
    if (a.size() != b.size()) return false;
    for (size_t i = 0; i < a.size(); ++i) {
        if (std::tolower(static_cast<unsigned char>(a[i])) !=
            std::tolower(static_cast<unsigned char>(b[i]))) {
            return false;
        }
    }
    return true;
}

std::string unescapeVdf(const std::string& s) {
    std::string out;
    out.reserve(s.size());
    for (size_t i = 0; i < s.size();) {
        if (s[i] == '\\' && i + 1 < s.size()) {
            char nxt = s[i + 1];
            if (nxt == 'n') out.push_back('\n');
            else if (nxt == 't') out.push_back('\t');
            else if (nxt == '"') out.push_back('"');
            else if (nxt == '\\') out.push_back('\\');
            else {
                out.push_back('\\');
                out.push_back(nxt);
            }
            i += 2;
        } else {
            out.push_back(s[i]);
            ++i;
        }
    }
    return out;
}

std::string escapeVdf(const std::string& s) {
    std::string out;
    out.reserve(s.size() + 8);
    for (char c : s) {
        if (c == '\\') out += "\\\\";
        else if (c == '"') out += "\\\"";
        else if (c == '\n') out += "\\n";
        else if (c == '\t') out += "\\t";
        else out.push_back(c);
    }
    return out;
}

enum class TokType { Str, LBrace, RBrace };
struct Token {
    TokType type;
    std::string val;
};

std::vector<Token> tokenize(const std::string& text) {
    std::vector<Token> tokens;
    size_t i = 0;
    const size_t n = text.size();

    // Strip UTF-8 BOM if present
    if (n >= 3 &&
        static_cast<unsigned char>(text[0]) == 0xEF &&
        static_cast<unsigned char>(text[1]) == 0xBB &&
        static_cast<unsigned char>(text[2]) == 0xBF) {
        i = 3;
    }

    while (i < n) {
        char ch = text[i];
        if (ch == ' ' || ch == '\t' || ch == '\r' || ch == '\n') {
            ++i;
            continue;
        }
        if (ch == '/' && i + 1 < n && text[i + 1] == '/') {
            size_t nl = text.find('\n', i + 2);
            i = (nl == std::string::npos) ? n : nl + 1;
            continue;
        }
        if (ch == '{') {
            tokens.push_back({TokType::LBrace, "{"});
            ++i;
            continue;
        }
        if (ch == '}') {
            tokens.push_back({TokType::RBrace, "}"});
            ++i;
            continue;
        }
        if (ch == '"') {
            ++i;
            std::string raw;
            while (i < n) {
                char c = text[i];
                if (c == '\\' && i + 1 < n) {
                    raw.push_back(c);
                    raw.push_back(text[i + 1]);
                    i += 2;
                    continue;
                }
                if (c == '"') {
                    ++i;
                    break;
                }
                raw.push_back(c);
                ++i;
            }
            tokens.push_back({TokType::Str, unescapeVdf(raw)});
            continue;
        }

        // Unquoted token
        size_t start = i;
        while (i < n && text[i] != ' ' && text[i] != '\t' && text[i] != '\r' &&
               text[i] != '\n' && text[i] != '{' && text[i] != '}' && text[i] != '"') {
            ++i;
        }
        tokens.push_back({TokType::Str, text.substr(start, i - start)});
    }
    return tokens;
}

VdfNode parseMap(const std::vector<Token>& tokens, size_t& pos) {
    VdfNode result = VdfNode::makeMap();
    while (pos < tokens.size()) {
        const Token& tok = tokens[pos];
        if (tok.type == TokType::RBrace) {
            ++pos;
            return result;
        }
        if (tok.type != TokType::Str) {
            throw std::runtime_error("Unexpected VDF token at position " + std::to_string(pos));
        }
        std::string key = tok.val;
        ++pos;
        if (pos >= tokens.size()) {
            throw std::runtime_error("Unexpected EOF after VDF key '" + key + "'");
        }
        const Token& valTok = tokens[pos];
        if (valTok.type == TokType::LBrace) {
            ++pos;
            result.set(key, parseMap(tokens, pos));
        } else if (valTok.type == TokType::Str) {
            ++pos;
            result.setString(key, valTok.val);
        } else {
            throw std::runtime_error("Unexpected value token for VDF key '" + key + "'");
        }
    }
    return result;
}

}  // namespace

VdfNode VdfNode::makeString(std::string val) {
    VdfNode n;
    n.isMap = false;
    n.value = std::move(val);
    return n;
}

VdfNode VdfNode::makeMap() {
    VdfNode n;
    n.isMap = true;
    return n;
}

VdfNode* VdfNode::find(const std::string& key) {
    if (!isMap) return nullptr;
    for (auto& [k, v] : entries) {
        if (k == key) return &v;
    }
    return nullptr;
}

const VdfNode* VdfNode::find(const std::string& key) const {
    if (!isMap) return nullptr;
    for (const auto& [k, v] : entries) {
        if (k == key) return &v;
    }
    return nullptr;
}

std::pair<std::string, VdfNode*> VdfNode::findCI(const std::string& key) {
    if (!isMap) return {"", nullptr};
    for (auto& [k, v] : entries) {
        if (equalsCI(k, key)) return {k, &v};
    }
    return {"", nullptr};
}

std::pair<std::string, const VdfNode*> VdfNode::findCI(const std::string& key) const {
    if (!isMap) return {"", nullptr};
    for (const auto& [k, v] : entries) {
        if (equalsCI(k, key)) return {k, &v};
    }
    return {"", nullptr};
}

VdfNode& VdfNode::set(const std::string& key, VdfNode node) {
    isMap = true;
    for (auto& [k, v] : entries) {
        if (k == key) {
            v = std::move(node);
            return v;
        }
    }
    entries.emplace_back(key, std::move(node));
    return entries.back().second;
}

VdfNode& VdfNode::setString(const std::string& key, std::string val) {
    return set(key, VdfNode::makeString(std::move(val)));
}

bool VdfNode::remove(const std::string& key) {
    if (!isMap) return false;
    auto it = std::remove_if(entries.begin(), entries.end(), [&](const auto& kv) {
        return kv.first == key;
    });
    if (it == entries.end()) return false;
    entries.erase(it, entries.end());
    return true;
}

bool VdfNode::removeCI(const std::string& key) {
    if (!isMap) return false;
    auto it = std::remove_if(entries.begin(), entries.end(), [&](const auto& kv) {
        return equalsCI(kv.first, key);
    });
    if (it == entries.end()) return false;
    entries.erase(it, entries.end());
    return true;
}

VdfNode vdfLoads(const std::string& text) {
    auto tokens = tokenize(text);
    size_t pos = 0;
    return parseMap(tokens, pos);
}

std::string vdfDumps(const VdfNode& node, int indent) {
    if (!node.isMap) return "";
    std::ostringstream oss;
    std::string tab(static_cast<size_t>(indent), '\t');
    bool first = true;
    for (const auto& [key, val] : node.entries) {
        if (!first) oss << "\n";
        first = false;
        std::string ekey = escapeVdf(key);
        if (val.isMap) {
            oss << tab << "\"" << ekey << "\"\n";
            oss << tab << "{\n";
            std::string inner = vdfDumps(val, indent + 1);
            if (!inner.empty()) {
                oss << inner << "\n";
            }
            oss << tab << "}";
        } else {
            oss << tab << "\"" << ekey << "\"\t\t\"" << escapeVdf(val.value) << "\"";
        }
    }
    return oss.str();
}

VdfNode& vdfEnsurePath(VdfNode& root, const std::vector<std::string>& path) {
    VdfNode* cur = &root;
    cur->isMap = true;
    for (const auto& seg : path) {
        auto [actualKey, ptr] = cur->findCI(seg);
        if (ptr != nullptr && ptr->isMap) {
            cur = ptr;
        } else {
            cur = &cur->set(seg, VdfNode::makeMap());
        }
    }
    return *cur;
}

const VdfNode* vdfFollowPathCI(const VdfNode& root, const std::vector<std::string>& path) {
    const VdfNode* cur = &root;
    for (const auto& seg : path) {
        if (!cur || !cur->isMap) return nullptr;
        auto [_, ptr] = cur->findCI(seg);
        cur = ptr;
    }
    return cur;
}

}  // namespace sm
