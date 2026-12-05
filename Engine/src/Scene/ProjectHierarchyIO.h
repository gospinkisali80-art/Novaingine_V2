#pragma once

#include <cstddef>
#include <cstdint>
#include <istream>
#include <ostream>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace nova {
using ProjectHierarchyLinks = std::vector<std::pair<std::uint32_t, std::uint32_t>>;

inline bool writeProjectHierarchy(std::ostream& output, const ProjectHierarchyLinks& links) {
    output << links.size() << '\n';
    for (const auto& link : links) {
        if (link.first == 0 || link.second == 0 || link.first == link.second) return false;
        output << link.first << ' ' << link.second << '\n';
    }
    return static_cast<bool>(output);
}

inline bool readProjectHierarchy(
    std::istream& input,
    std::size_t objectCount,
    const std::unordered_set<std::uint32_t>& validObjectIds,
    ProjectHierarchyLinks& links) {
    links.clear();
    std::size_t count = 0;
    if (!(input >> count) || count > objectCount) return false;

    std::unordered_map<std::uint32_t, std::uint32_t> parents;
    parents.reserve(count);
    links.reserve(count);
    for (std::size_t index = 0; index < count; ++index) {
        std::uint32_t child = 0, parent = 0;
        if (!(input >> child >> parent) ||
            child == 0 || parent == 0 || child == parent ||
            validObjectIds.find(child) == validObjectIds.end() ||
            validObjectIds.find(parent) == validObjectIds.end() ||
            !parents.emplace(child, parent).second) {
            links.clear();
            return false;
        }
        links.emplace_back(child, parent);
    }

    for (const auto& relation : parents) {
        std::unordered_set<std::uint32_t> visited;
        std::uint32_t cursor = relation.first;
        while (parents.find(cursor) != parents.end()) {
            if (!visited.insert(cursor).second) {
                links.clear();
                return false;
            }
            cursor = parents.at(cursor);
        }
    }
    return true;
}
} // namespace nova
