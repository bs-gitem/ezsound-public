// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once
#include "ModelJson.h"
#include <optional>

namespace ez::mixmodel {
struct Device {
    std::string id;
    std::string name;
    std::string_view label() const {
        return id.empty() ? std::string_view("Select Listening Device") : std::string_view(name);
    }
};

class ListeningDeviceModel {
public:
    enum class Slot { A, B };

    const Device& device(Slot slot) const { return slot == Slot::A ? a : b; }
    bool isActive(Slot slot) const { return active == slot; }
    std::optional<Slot> activeSlot() const { return active; }
    bool muted = false;

    void assign(Slot slot, Device device)
    {
        if (device.id.empty()) device = {};
        (slot == Slot::A ? a : b) = std::move(device);
        if (active && this->device(*active).id.empty()) active.reset();
        if (!active) {
            if (!a.id.empty()) active = Slot::A;
            else if (!b.id.empty()) active = Slot::B;
        }
    }

    bool select(Slot slot)
    {
        if (device(slot).id.empty()) return false;
        active = slot;
        return true;
    }

    std::string save() const
    {
        return "[" + json::strings({a.id, a.name, b.id, b.name,
            active ? (active == Slot::A ? "A" : "B") : ""}) + "," + json::boolean(muted) + "]";
    }

    bool load(std::string_view data)
    {
        json::Reader reader(data);
        std::vector<std::string> fields;
        ListeningDeviceModel next;
        if (!reader.take("[") || !json::strings(reader, fields) || fields.size() != 5 ||
            !reader.take(",") || !reader.boolean(next.muted) || !reader.take("]") || !reader.done())
            return false;
        next.assign(Slot::A, {fields[0], fields[1]});
        next.assign(Slot::B, {fields[2], fields[3]});
        if (fields[4] == "A") { if (!next.select(Slot::A)) return false; }
        else if (fields[4] == "B") { if (!next.select(Slot::B)) return false; }
        else if (!fields[4].empty() || next.active) return false;
        *this = std::move(next);
        return true;
    }

private:
    Device a, b;
    std::optional<Slot> active;
};
} // namespace ez::mixmodel
