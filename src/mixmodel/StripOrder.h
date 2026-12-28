// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once
#include "ModelJson.h"
#include <algorithm>
#include <cstddef>
#include <set>

namespace ez::mixmodel {
class StripOrder {
public:
    const std::vector<std::string>& ids() const { return order; }

    bool append(std::string id)
    {
        if (id.empty() || std::find(order.begin(), order.end(), id) != order.end()) return false;
        order.push_back(std::move(id));
        return true;
    }

    // Destination is the final index after the drop.
    bool move(std::size_t from, std::size_t to)
    {
        if (from >= order.size() || to >= order.size()) return false;
        using Index = std::vector<std::string>::difference_type;
        auto first = order.begin() + static_cast<Index>(from);
        auto last = order.begin() + static_cast<Index>(to);
        if (first < last) std::rotate(first, first + 1, last + 1);
        if (first > last) std::rotate(last, first, first + 1);
        return true;
    }

    std::string save() const { return json::strings(order); }

    bool load(std::string_view data)
    {
        json::Reader reader(data);
        std::vector<std::string> next;
        if (!json::strings(reader, next) || !reader.done()) return false;
        const std::set<std::string> unique(next.begin(), next.end());
        if (unique.size() != next.size() || unique.count("")) return false;
        for (const auto& id : defaults())
            if (!unique.count(id)) return false;
        order = std::move(next);
        return true;
    }

private:
    static std::vector<std::string> defaults() {
        return {"listening", "mic", "chat", "music", "browser", "game", "system"};
    }
    std::vector<std::string> order = defaults();
};
} // namespace ez::mixmodel
