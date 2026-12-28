#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

#include "config.h"
#include "flare_color.h"

#include <cerrno>
#include <cmath>
#include <cwchar>
#include <cwctype>
#include <limits>

namespace config {

namespace {

bool read_number(const std::filesystem::path& path, const wchar_t* section, const wchar_t* key,
    double fallback, double& result, bool reject_range_error = false)
{
    wchar_t buffer[128]{};
    const auto length = GetPrivateProfileStringW(section, key, L"__missing__", buffer, 128, path.c_str());
    if (std::wcscmp(buffer, L"__missing__") == 0) {
        result = fallback;
        return true;
    }
    if (length == 127) {
        return false;
    }
    wchar_t* end = nullptr;
    errno = 0;
    const double value = std::wcstod(buffer, &end);
    if (end == buffer || (reject_range_error && errno == ERANGE) || !std::isfinite(value)) {
        return false;
    }
    while (std::iswspace(*end)) {
        ++end;
    }
    if (*end) {
        return false;
    }
    result = value;
    return true;
}

} // namespace

Settings read_ini(const std::filesystem::path& path)
{
    using light_intent::Mode;

    if (!path.is_absolute()) {
        return {};
    }
    const auto attributes = GetFileAttributesW(path.c_str());
    if (attributes == INVALID_FILE_ATTRIBUTES) {
        const auto error = GetLastError();
        return {Mode::headlights, error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND
            ? Status::missing : Status::invalid};
    }
    if (attributes & FILE_ATTRIBUTE_DIRECTORY) {
        return {};
    }

    // INI の数値は 0 / 1 のみ受け付け、それ以外は既定値を使い不正として通知する。
    const auto mode = GetPrivateProfileIntW(L"lighting", L"mode", 0, path.c_str());
    const auto logging = GetPrivateProfileIntW(L"lighting", L"logging", 1, path.c_str());
    Settings settings{
        .mode = mode == 1 ? Mode::parking : Mode::headlights,
        .status = mode <= 1 ? Status::loaded : Status::invalid,
        .logging = logging != 0,
        .invalid_logging = logging > 1,
    };
    double fade_seconds = 0;
    settings.invalid_fade_seconds = !read_number(path, L"lighting", L"fade_seconds", 0, fade_seconds, true)
        || fade_seconds < 0;
    if (!settings.invalid_fade_seconds) {
        settings.fade_seconds = fade_seconds;
    }
    constexpr double missing_cd = -std::numeric_limits<double>::infinity();
    double candela = missing_cd;
    settings.invalid_brightness_cd = !read_number(path, L"lighting", L"brightness_cd", missing_cd, candela, true)
        || (candela != missing_cd && !flare_color::valid_candela(candela));
    if (!settings.invalid_brightness_cd && candela != missing_cd) {
        settings.brightness_cd = static_cast<float>(candela);
    }
    double reverse_enabled = 0;
    settings.invalid_reverse_enabled = !read_number(path, L"reverse", L"enabled", 0, reverse_enabled)
        || (reverse_enabled != 0 && reverse_enabled != 1);
    settings.reverse_enabled = !settings.invalid_reverse_enabled && reverse_enabled == 1;
    double reverse_mode = 0;
    settings.invalid_reverse_mode = !read_number(path, L"reverse", L"mode",
        settings.mode == Mode::parking ? 1 : 0, reverse_mode)
        || (reverse_mode != 0 && reverse_mode != 1);
    settings.reverse_mode = settings.invalid_reverse_mode ? settings.mode
        : reverse_mode == 1 ? Mode::parking : Mode::headlights;
    double enabled = 0, speed = 40, on = 15, off = 5;
    settings.invalid_steering_enabled = !read_number(path, L"steering", L"enabled", 0, enabled)
        || (enabled != 0 && enabled != 1);
    double steering_mode = 0;
    settings.invalid_steering_mode = !read_number(path, L"steering", L"mode",
        settings.mode == Mode::parking ? 1 : 0, steering_mode)
        || (steering_mode != 0 && steering_mode != 1);
    settings.steering.mode = settings.invalid_steering_mode ? settings.mode
        : steering_mode == 1 ? Mode::parking : Mode::headlights;
    settings.invalid_steering_speed = !read_number(path, L"steering", L"max_speed_kmh", 40, speed)
        || speed < 0 || speed > std::numeric_limits<float>::max();
    const bool valid_on = read_number(path, L"steering", L"on_percent", 15, on);
    const bool valid_off = read_number(path, L"steering", L"off_percent", 5, off);
    settings.invalid_steering_angles = !valid_on || !valid_off || off < 0 || off > 100 || on <= 0 || on > 100
        || static_cast<float>(off) >= static_cast<float>(on);
    settings.steering.enabled = !settings.invalid_steering_enabled && enabled == 1;
    if (!settings.invalid_steering_speed) {
        settings.steering.max_speed_kmh = static_cast<float>(speed);
    }
    if (!settings.invalid_steering_angles) {
        settings.steering.on_percent = static_cast<float>(on);
        settings.steering.off_percent = static_cast<float>(off);
    }
    return settings;
}

const Settings& at_startup(const std::filesystem::path& path)
{
    // 同一プロセス内では初回の設定を保持し、再初期化時にも読み直さない。
    static const Settings settings = read_ini(path);
    return settings;
}

} // namespace config
