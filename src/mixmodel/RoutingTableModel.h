// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once
#include "ModelJson.h"
#include <algorithm>
#include <optional>
#include <set>
#include <stdexcept>
#include <vector>

namespace ez::mixmodel {
class RoutingTableModel {
public:
    RoutingTableModel() : RoutingTableModel(
        {"mic","chat","music","browser","game","system"},
        {"personal","audience","voice_chat","vod1","vod2","vod3"}) {}

    // The caller supplies actual visible source and mix IDs when the configuration differs.
    RoutingTableModel(std::vector<std::string> sourceIds, std::vector<std::string> mixIds)
        : rows(std::move(sourceIds)), columns(std::move(mixIds)),
          cells(rows.size(), std::vector<bool>(columns.size()))
    {
        if (!validAxis(rows) || !validAxis(columns)) throw std::invalid_argument("routing axis IDs");
    }

    const auto& sources() const { return rows; }
    const auto& mixes() const { return columns; }

    std::optional<bool> get(std::string_view source, std::string_view mix) const
    {
        const auto row = find(rows, source);
        const auto column = find(columns, mix);
        if (row == rows.size() || column == columns.size()) return std::nullopt;
        return cells[row][column];
    }

    bool set(std::string_view source, std::string_view mix, bool enabled)
    {
        const auto row = find(rows, source);
        const auto column = find(columns, mix);
        if (row == rows.size() || column == columns.size()) return false;
        cells[row][column] = enabled;
        return true;
    }

    std::string save() const
    {
        std::string out = "[" + json::strings(rows) + "," + json::strings(columns) + ",[";
        for (std::size_t i = 0; i < cells.size(); ++i) {
            if (i != 0) out += ',';
            std::string row = "[";
            for (const bool enabled : cells[i]) json::append(row, json::boolean(enabled));
            out += row + ']';
        }
        return out + "]]";
    }

    bool load(std::string_view data)
    {
        json::Reader reader(data);
        std::vector<std::string> nextRows, nextColumns;
        if (!reader.take("[") || !json::strings(reader, nextRows) || !reader.take(",") ||
            !json::strings(reader, nextColumns) || !reader.take(",") ||
            !validAxis(nextRows) || !validAxis(nextColumns)) return false;
        std::vector<std::vector<bool>> next;
        if (!reader.array([&] {
            if (next.size() == nextRows.size()) return false;
            std::vector<bool> row;
            if (!reader.array([&] {
                bool enabled = false;
                if (row.size() == nextColumns.size() || !reader.boolean(enabled)) return false;
                row.push_back(enabled);
                return true;
            }) || row.size() != nextColumns.size()) return false;
            next.push_back(std::move(row));
            return true;
        }) || next.size() != nextRows.size() || !reader.take("]") || !reader.done()) return false;
        rows = std::move(nextRows);
        columns = std::move(nextColumns);
        cells = std::move(next);
        return true;
    }

private:
    static bool validAxis(const std::vector<std::string>& axis) {
        const std::set<std::string> ids(axis.begin(), axis.end());
        return ids.size() == axis.size() && !ids.count("");
    }

    static std::size_t find(const std::vector<std::string>& axis, std::string_view id) {
        return static_cast<std::size_t>(std::find(axis.begin(), axis.end(), id) - axis.begin());
    }

    std::vector<std::string> rows, columns;
    std::vector<std::vector<bool>> cells;
};
} // namespace ez::mixmodel
