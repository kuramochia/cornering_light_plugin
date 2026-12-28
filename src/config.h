#pragma once

#include "light_intent.h"

#include <filesystem>
#include <optional>

namespace config {

constexpr wchar_t file_name[] = L"cornering_light_plugin.ini";

enum class Status { loaded, missing, invalid };

struct Settings {
    light_intent::Mode mode = light_intent::Mode::headlights;
    Status status = Status::invalid;
    bool logging = true;
    bool invalid_logging = false;
    double fade_seconds = 0;
    bool invalid_fade_seconds = false;
    std::optional<float> brightness_cd;
    bool invalid_brightness_cd = false;
    bool reverse_enabled = false;
    bool invalid_reverse_enabled = false;
    light_intent::Mode reverse_mode = light_intent::Mode::headlights;
    bool invalid_reverse_mode = false;
    light_intent::SteeringSettings steering;
    bool invalid_steering_enabled = false;
    bool invalid_steering_mode = false;
    bool invalid_steering_speed = false;
    bool invalid_steering_angles = false;
};

Settings read_ini(const std::filesystem::path& path);
const Settings& at_startup(const std::filesystem::path& path);

} // namespace config
