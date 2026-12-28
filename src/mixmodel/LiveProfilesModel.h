// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once
#include "ModelJson.h"
#include <algorithm>
#include <utility>

namespace ez::mixmodel {
class LiveProfilesModel {
public:
    struct Row { std::string id, name; };
    enum class Action { Restore, Snapshot, Duplicate, MoveToTrash, Rename };
    enum class Result { Ok, Missing, ReadOnly, Invalid, Unavailable, Failed };
    // Bind these operations to the existing profile parser, saver and trash mover.
    using Execute = bool (*)(Action, const Row& source, const Row* destination, void* context);

    const auto& profiles() const { return rows; }
    const Row& deviceProfile() const { return device; }
    const std::string& selectedId() const { return selected; }

    bool setDeviceProfile(Row row)
    {
        if (!row.id.empty() && find(row.id) != rows.end()) return false;
        if (!selected.empty() && selected == device.id) selected.clear();
        device = std::move(row);
        return true;
    }

    bool add(Row row)
    {
        if (row.id.empty() || row.name.empty() || row.id == device.id || find(row.id) != rows.end()) return false;
        rows.push_back(std::move(row));
        return true;
    }

    bool select(std::string_view id)
    {
        if (!id.empty() && id != device.id && find(id) == rows.end()) return false;
        selected = id;
        return true;
    }

    Result restore(std::string_view id, Execute call, void* context = nullptr) {
        return run(Action::Restore, id, {}, call, context);
    }
    Result snapshot(std::string_view id, Execute call, void* context = nullptr) {
        return run(Action::Snapshot, id, {}, call, context);
    }
    Result duplicate(std::string_view id, Row destination, Execute call, void* context = nullptr) {
        return run(Action::Duplicate, id, std::move(destination), call, context);
    }
    Result rename(std::string_view id, std::string name, Execute call, void* context = nullptr) {
        return run(Action::Rename, id, {std::string(id), std::move(name)}, call, context);
    }
    Result remove(std::string_view id, Execute call, void* context = nullptr) {
        return run(Action::MoveToTrash, id, {}, call, context);
    }

    std::string save() const
    {
        std::string list = "[";
        for (const auto& row : rows) json::append(list, json::strings({row.id, row.name}));
        return "[" + json::strings({device.id, device.name, selected}) + "," + list + "]]";
    }

    bool load(std::string_view data)
    {
        json::Reader reader(data);
        std::vector<std::string> fields;
        LiveProfilesModel next;
        if (!reader.take("[") || !json::strings(reader, fields) || fields.size() != 3 ||
            !reader.take(",") || !next.setDeviceProfile({fields[0], fields[1]})) return false;
        if (!reader.array([&] {
            std::vector<std::string> row;
            return json::strings(reader, row) && row.size() == 2 &&
                next.add({std::move(row[0]), std::move(row[1])});
        }) || !reader.take("]") || !reader.done() || !next.select(fields[2])) return false;
        *this = std::move(next);
        return true;
    }

private:
    std::vector<Row>::const_iterator find(std::string_view id) const {
        return std::find_if(rows.begin(), rows.end(), [&](const Row& row) { return row.id == id; });
    }

    auto find(std::string_view id) {
        return rows.begin() + (std::as_const(*this).find(id) - rows.cbegin());
    }

    Result run(Action action, std::string_view id, Row destination, Execute call, void* context)
    {
        if (id.empty()) return Result::Missing;
        const bool isDevice = id == device.id;
        const auto row = find(id);
        if (!isDevice && row == rows.end()) return Result::Missing;
        if (isDevice && (action == Action::Snapshot || action == Action::MoveToTrash || action == Action::Rename)) return Result::ReadOnly;
        const bool copying = action == Action::Duplicate;
        if (copying && (destination.id.empty() || destination.name.empty() ||
            destination.id == device.id || find(destination.id) != rows.end())) return Result::Invalid;
        const bool renaming = action == Action::Rename;
        if (renaming && destination.name.empty()) return Result::Invalid;
        if (!call) return Result::Unavailable;
        if (!call(action, isDevice ? device : *row, (copying || renaming) ? &destination : nullptr, context))
            return Result::Failed;
        if (renaming) row->name = std::move(destination.name);
        if (copying) rows.push_back(std::move(destination));
        if (action == Action::Restore) selected = id;
        if (action == Action::MoveToTrash) {
            if (selected == id) selected.clear();
            rows.erase(row);
        }
        return Result::Ok;
    }

    std::vector<Row> rows;
    Row device;
    std::string selected;
};
} // namespace ez::mixmodel
