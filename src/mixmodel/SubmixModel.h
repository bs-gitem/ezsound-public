// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once
#include "ListeningDeviceModel.h"

namespace ez::mixmodel {
class SubmixModel {
public:
    enum class Mix { Personal, Audience };
    Mix selected = Mix::Personal;
    Device audienceDevice;

    std::string save() const {
        return json::strings({selected == Mix::Personal ? "personal" : "audience",
            audienceDevice.id, audienceDevice.name});
    }

    bool load(std::string_view data)
    {
        json::Reader reader(data);
        std::vector<std::string> fields;
        if (!json::strings(reader, fields) || !reader.done() || fields.size() != 3 ||
            (fields[0] != "personal" && fields[0] != "audience")) return false;
        selected = fields[0] == "personal" ? Mix::Personal : Mix::Audience;
        audienceDevice = {std::move(fields[1]), std::move(fields[2])};
        return true;
    }
};
} // namespace ez::mixmodel
