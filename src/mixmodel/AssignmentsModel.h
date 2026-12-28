// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once
#include "ListeningDeviceModel.h"
#include <array>
#include <map>

namespace ez::mixmodel {
class AssignmentsModel {
public:
    enum class Direction { Recording, Playback };
    enum class Role { Default, DefaultCommunication };
    using ReadDevice = Device (*)(Direction, Role, void* context);
    using Applications = std::map<std::string, std::string>;

    bool refresh(ReadDevice read, void* context = nullptr)
    {
        if (!read) return false;
        std::array<Device, 4> next;
        for (auto direction : {Direction::Recording, Direction::Playback})
            for (auto role : {Role::Default, Role::DefaultCommunication})
                next[index(direction, role)] = read(direction, role, context);
        defaults = std::move(next);
        return true;
    }

    const Device& device(Direction direction, Role role) const { return defaults[index(direction, role)]; }
    const Applications& applications() const { return apps; }

    bool assign(std::string application, std::string channel)
    {
        if (application.empty() || channel.empty()) return false;
        apps.insert_or_assign(std::move(application), std::move(channel));
        return true;
    }

    // Default devices are a live projection. Restore only app assignments from disk.
    std::string save() const
    {
        std::string out = "[";
        for (const auto& row : apps) json::append(out, json::strings({row.first, row.second}));
        return out + ']';
    }

    bool load(std::string_view data)
    {
        json::Reader reader(data);
        Applications next;
        if (!reader.array([&] {
            std::vector<std::string> row;
            return json::strings(reader, row) && row.size() == 2 && !row[0].empty() &&
                !row[1].empty() && next.emplace(std::move(row[0]), std::move(row[1])).second;
        }) || !reader.done()) return false;
        apps = std::move(next);
        return true;
    }

private:
    static std::size_t index(Direction direction, Role role) {
        return (direction == Direction::Recording ? 0u : 2u) + (role == Role::Default ? 0u : 1u);
    }

    std::array<Device, 4> defaults;
    Applications apps;
};
} // namespace ez::mixmodel
