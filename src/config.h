#pragma once

#include "light_intent.h"

#include <filesystem>

namespace config {

constexpr wchar_t file_name[] = L"cornering_light_plugin.ini";

enum class Status { loaded, missing, invalid };

struct Settings {
    light_intent::Mode mode = light_intent::Mode::headlights;
    Status status = Status::invalid;
    bool logging = true;
    bool invalid_logging = false;
};

Settings read_ini(const std::filesystem::path& path);
const Settings& at_startup(const std::filesystem::path& path);

} // namespace config
