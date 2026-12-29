#pragma once

#include "light_intent.h"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <array>
#include <atomic>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <thread>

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

enum class ReloadResult { unchanged, updated, error, watch_error };

class Reloader {
public:
    Reloader() = default;
    ~Reloader();
    Reloader(const Reloader&) = delete;
    Reloader& operator=(const Reloader&) = delete;

    bool start(const std::filesystem::path& path);
    void stop();
    ReloadResult take_update(std::uint64_t now_ms, Settings& settings);

private:
    bool arm();
    void watch();
    void cancel_request();

    std::filesystem::path path_;
    std::wstring filename_;
    HANDLE directory_ = INVALID_HANDLE_VALUE;
    HANDLE stop_event_ = nullptr;
    OVERLAPPED request_{};
    alignas(DWORD) std::array<unsigned char, 8192> buffer_{};
    std::thread worker_;
    std::atomic<bool> changed_{false};
    std::atomic<bool> watch_failed_{false};
    std::uint64_t retry_after_ = 0;
    bool retry_ = false;
};

} // namespace config
