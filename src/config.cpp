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
#include <system_error>

namespace config {

namespace {

bool read_number(const std::filesystem::path& path, const wchar_t* section, const wchar_t* key,
    double fallback, double& result)
{
    wchar_t buffer[128]{};
    const auto length = GetPrivateProfileStringW(section, key, L"__missing__", buffer, 128, path.c_str());
    if (std::wcscmp(buffer, L"__missing__") == 0) {
        wchar_t check[128]{};
        GetPrivateProfileStringW(section, key, L"__absent__", check, 128, path.c_str());
        if (std::wcscmp(check, L"__absent__") == 0) {
            result = fallback;
            return true;
        }
    }
    if (length == 127) {
        return false;
    }
    wchar_t* end = nullptr;
    errno = 0;
    const double value = std::wcstod(buffer, &end);
    if (end == buffer || errno == ERANGE || !std::isfinite(value)) {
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
    double mode = 0, logging = 1;
    const bool valid_mode = read_number(path, L"lighting", L"mode", 0, mode) && (mode == 0 || mode == 1);
    const bool valid_logging = read_number(path, L"lighting", L"logging", 1, logging)
        && (logging == 0 || logging == 1);
    Settings settings{
        .mode = mode == 1 ? Mode::parking : Mode::headlights,
        .status = valid_mode ? Status::loaded : Status::invalid,
        .logging = !valid_logging || logging == 1,
        .invalid_logging = !valid_logging,
    };
    double fade_seconds = 0;
    settings.invalid_fade_seconds = !read_number(path, L"lighting", L"fade_seconds", 0, fade_seconds)
        || fade_seconds < 0;
    if (!settings.invalid_fade_seconds) {
        settings.fade_seconds = fade_seconds;
    }
    constexpr double missing_cd = -std::numeric_limits<double>::infinity();
    double candela = missing_cd;
    settings.invalid_brightness_cd = !read_number(path, L"lighting", L"brightness_cd", missing_cd, candela)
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

Reloader::~Reloader()
{
    stop();
}

bool Reloader::arm()
{
    const auto event = request_.hEvent;
    request_ = {};
    request_.hEvent = event;
    ResetEvent(event);
    return ReadDirectoryChangesW(directory_, buffer_.data(), static_cast<DWORD>(buffer_.size()), FALSE,
        FILE_NOTIFY_CHANGE_FILE_NAME | FILE_NOTIFY_CHANGE_LAST_WRITE | FILE_NOTIFY_CHANGE_SIZE,
        nullptr, &request_, nullptr) != FALSE;
}

void Reloader::cancel_request()
{
    CancelIoEx(directory_, &request_);
    DWORD bytes = 0;
    GetOverlappedResult(directory_, &request_, &bytes, TRUE);
}

bool Reloader::start(const std::filesystem::path& path)
{
    stop();
    if (!path.is_absolute() || path.filename().empty()) {
        return false;
    }
    path_ = path;
    filename_ = path.filename().native();
    changed_ = false;
    watch_failed_ = false;
    retry_ = false;
    retry_after_ = 0;
    directory_ = CreateFileW(path.parent_path().c_str(), FILE_LIST_DIRECTORY,
        FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING,
        FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OVERLAPPED, nullptr);
    if (directory_ == INVALID_HANDLE_VALUE) {
        return false;
    }
    stop_event_ = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    request_.hEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (!stop_event_ || !request_.hEvent || !arm()) {
        stop();
        return false;
    }
    try {
        worker_ = std::thread(&Reloader::watch, this);
    } catch (const std::system_error&) {
        cancel_request();
        stop();
        return false;
    }
    // Cover changes between the initial settings read and starting the watch.
    changed_.store(true, std::memory_order_release);
    return true;
}

void Reloader::stop()
{
    if (worker_.joinable()) {
        SetEvent(stop_event_);
        worker_.join();
    }
    if (request_.hEvent) {
        CloseHandle(request_.hEvent);
    }
    request_ = {};
    if (stop_event_) {
        CloseHandle(stop_event_);
        stop_event_ = nullptr;
    }
    if (directory_ != INVALID_HANDLE_VALUE) {
        CloseHandle(directory_);
        directory_ = INVALID_HANDLE_VALUE;
    }
    changed_ = false;
    watch_failed_ = false;
    retry_ = false;
}

void Reloader::watch()
{
    const HANDLE events[]{stop_event_, request_.hEvent};
    for (;;) {
        const auto wait = WaitForMultipleObjects(2, events, FALSE, INFINITE);
        if (wait == WAIT_OBJECT_0) {
            cancel_request();
            return;
        }
        if (wait != WAIT_OBJECT_0 + 1) {
            cancel_request();
            watch_failed_.store(true, std::memory_order_release);
            return;
        }
        DWORD bytes = 0;
        const bool ok = GetOverlappedResult(directory_, &request_, &bytes, FALSE) != FALSE;
        const auto error = ok ? ERROR_SUCCESS : GetLastError();
        if (!ok && error != ERROR_NOTIFY_ENUM_DIR) {
            watch_failed_.store(true, std::memory_order_release);
            return;
        }
        bool relevant = !ok || bytes == 0;
        std::size_t offset = 0;
        while (offset < bytes) {
            constexpr auto header = offsetof(FILE_NOTIFY_INFORMATION, FileName);
            if (bytes - offset < header) {
                relevant = true;
                break;
            }
            const auto* entry = reinterpret_cast<const FILE_NOTIFY_INFORMATION*>(buffer_.data() + offset);
            if (entry->FileNameLength % sizeof(wchar_t) != 0 || entry->FileNameLength > bytes - offset - header) {
                relevant = true;
                break;
            }
            if (CompareStringOrdinal(entry->FileName, static_cast<int>(entry->FileNameLength / sizeof(wchar_t)),
                    filename_.c_str(), static_cast<int>(filename_.size()), TRUE) == CSTR_EQUAL) {
                relevant = true;
            }
            if (!entry->NextEntryOffset) {
                break;
            }
            if (entry->NextEntryOffset > bytes - offset || entry->NextEntryOffset % alignof(DWORD) != 0) {
                relevant = true;
                break;
            }
            offset += entry->NextEntryOffset;
        }
        if (!arm()) {
            watch_failed_.store(true, std::memory_order_release);
            return;
        }
        if (relevant) {
            changed_.store(true, std::memory_order_release);
        }
    }
}

ReloadResult Reloader::take_update(std::uint64_t now_ms, Settings& settings)
{
    if (watch_failed_.exchange(false, std::memory_order_acq_rel)) {
        return ReloadResult::watch_error;
    }
    const bool changed = changed_.exchange(false, std::memory_order_acq_rel);
    if (!changed && (!retry_ || now_ms < retry_after_)) {
        return ReloadResult::unchanged;
    }
    HANDLE file = CreateFileW(path_.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
        FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) {
        const auto error = GetLastError();
        const bool was_retry = retry_;
        retry_ = error == ERROR_SHARING_VIOLATION || error == ERROR_LOCK_VIOLATION;
        retry_after_ = now_ms + 250;
        return was_retry && retry_ ? ReloadResult::unchanged : ReloadResult::error;
    }
    retry_ = false;
    const auto candidate = read_ini(path_);
    CloseHandle(file);
    if (candidate.status != Status::loaded || candidate.invalid_logging || candidate.invalid_fade_seconds
        || candidate.invalid_brightness_cd || candidate.invalid_reverse_enabled || candidate.invalid_reverse_mode
        || candidate.invalid_steering_enabled || candidate.invalid_steering_mode || candidate.invalid_steering_speed
        || candidate.invalid_steering_angles) {
        return ReloadResult::error;
    }
    settings = candidate;
    return ReloadResult::updated;
}

} // namespace config
