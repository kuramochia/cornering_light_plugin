#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <bcrypt.h>
#include <MinHook.h>
#include <scssdk_telemetry.h>

#include <array>
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <iterator>
#include <mutex>
#include <new>
#include <utility>
#include <vector>

#include "config.h"
#include "fade.h"
#include "flare_color.h"
#include "flare_marker.h"
#include "game_builds.h"
#include "light_intent.h"
#include "player_light_control.h"
#include "telemetry.h"

#pragma comment(lib, "Version.lib")

namespace {

constexpr std::array events{
    SCS_TELEMETRY_EVENT_started, SCS_TELEMETRY_EVENT_paused, SCS_TELEMETRY_EVENT_frame_end,
};

using Predicate = bool(__fastcall*)(void*);
// MinHook が設定するトランポリン。detour からゲーム本来の関数を呼び出す。
Predicate original_lamp_state = nullptr;
Predicate original_left_indicator_phase = nullptr;
unsigned char* hook_module = nullptr;
const game_builds::Profile* hook_profile = nullptr;
scs_log_t game_log = nullptr;
std::atomic<bool> log_all{false};
std::atomic<bool> running{false};
std::atomic<bool> read_failed{false};
bool reported_read_failure = false;

using player_light_control::ReferenceMatch;
constexpr unsigned reference_count = static_cast<unsigned>(ReferenceMatch::count);
constexpr std::array reference_names{"no-flare-flags", "no-fresh-telemetry", "matches", "differs"};
static_assert(reference_names.size() == reference_count);

struct IndicatorPhaseReading {
    // getter の直後に届く SDK コールバックと、スレッド・値を照合するための一時記録。
    player_light_control::VehicleLightReference reference;
    DWORD thread = 0;
    bool lit = false;
};

struct LightingState {
    bool driving = false;
    IndicatorPhaseReading pending_phase;
    player_light_control::VehicleLightReference player_vehicle;
    light_intent::Inputs frame;
    unsigned steering_state = 0;
    player_light_control::Command command;
    // 左右別に、照合結果・元の状態・返却状態の組み合わせをビット記録し、ログの重複を抑える。
    std::array<unsigned, 2> seen{};
    std::array<unsigned, 2> reported{};
};

// SDK コールバックと detour が共有する状態を保護する。
std::mutex lighting_mutex;
LightingState lighting;
telemetry::Diagnostics diagnostics;
unsigned char module_anchor;
light_intent::Mode light_mode = light_intent::Mode::headlights;
light_intent::SteeringSettings steering_settings;
bool reverse_enabled = false;
light_intent::Mode reverse_mode = light_intent::Mode::headlights;
double fade_seconds = 0;
std::optional<float> brightness_cd;
std::filesystem::path ini_path;
config::Reloader config_reloader;
std::mutex reload_mutex;
bool reverse_available = false;
bool steering_available = false;

SCSAPI_VOID log_message(scs_log_type_t type, scs_string_t message)
{
    if (!log_all && type != SCS_LOG_TYPE_error) {
        return;
    }
    if (game_log) {
        game_log(type, message);
    } else if (type == SCS_LOG_TYPE_error) {
        OutputDebugStringA(message);
        OutputDebugStringA("\n");
    }
}

std::filesystem::path plugin_ini_path()
{
    HMODULE self = nullptr;
    if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
            reinterpret_cast<LPCWSTR>(&module_anchor), &self)) {
        return {};
    }
    std::array<wchar_t, 32768> path{};
    const auto length = GetModuleFileNameW(self, path.data(), static_cast<DWORD>(path.size()));
    return length && length < path.size()
        ? std::filesystem::path(path.data()).parent_path() / config::file_name : std::filesystem::path{};
}

std::string getSelfDllVersion()
{
    HMODULE self = nullptr;
    if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
            reinterpret_cast<LPCWSTR>(&module_anchor), &self)) {
        return "";
    }

    std::array<wchar_t, MAX_PATH> path{};
    const auto length = GetModuleFileNameW(self, path.data(), static_cast<DWORD>(path.size()));
    if (length == 0 || length >= path.size()) {
        return "";
    }

    UINT size = GetFileVersionInfoSizeW(path.data(), nullptr);
    if (size == 0) {
        return "";
    }

    std::vector<unsigned char> buffer(size);
    if (GetFileVersionInfoW(path.data(), 0, size, buffer.data())) {
        VS_FIXEDFILEINFO* version_info = nullptr;
        UINT version_info_size = 0;
        if (VerQueryValueW(buffer.data(), L"\\", reinterpret_cast<LPVOID*>(&version_info), &version_info_size)
                && version_info && version_info_size >= sizeof(*version_info)) {
            const auto major = HIWORD(version_info->dwFileVersionMS);
            const auto minor = LOWORD(version_info->dwFileVersionMS);
            const auto build = HIWORD(version_info->dwFileVersionLS);
            const auto revision = LOWORD(version_info->dwFileVersionLS);
            return std::to_string(major) + "." + std::to_string(minor) + "."
                + std::to_string(build) + "." + std::to_string(revision);
        }
    }
    return "";
}

void apply_settings(const config::Settings& settings)
{
    light_mode = settings.mode;
    steering_settings = settings.steering;
    reverse_enabled = settings.reverse_enabled;
    reverse_mode = settings.reverse_mode;
    fade_seconds = settings.fade_seconds;
    brightness_cd = settings.brightness_cd;
    log_all = settings.logging;
}

void load_settings()
{
    ini_path = plugin_ini_path();
    const auto& settings = config::at_startup(ini_path);
    apply_settings(settings);
    if (settings.invalid_logging) {
        log_message(SCS_LOG_TYPE_error, "[cornering-light] invalid [lighting] logging value; using logging=1");
    }
    if (settings.invalid_fade_seconds) {
        log_message(SCS_LOG_TYPE_error, "[cornering-light] invalid [lighting] fade_seconds; using 0");
    }
    if (settings.invalid_brightness_cd) {
        log_message(SCS_LOG_TYPE_error, "[cornering-light] invalid [lighting] brightness_cd; using MOD brightness");
    } else if (brightness_cd && log_all) {
        char message[128];
        std::snprintf(message, sizeof(message), "[cornering-light] brightness_cd override=%.6g cd", *brightness_cd);
        log_message(SCS_LOG_TYPE_message, message);
    }
    if (settings.invalid_reverse_enabled) {
        log_message(SCS_LOG_TYPE_error, "[cornering-light] invalid [reverse] enabled; using enabled=0");
    }
    if (settings.invalid_reverse_mode) {
        log_message(SCS_LOG_TYPE_error, "[cornering-light] invalid [reverse] mode; using [lighting] mode");
    }
    if (settings.invalid_steering_enabled) {
        log_message(SCS_LOG_TYPE_error, "[cornering-light] invalid [steering] enabled; using enabled=0");
    }
    if (settings.invalid_steering_mode) {
        log_message(SCS_LOG_TYPE_error, "[cornering-light] invalid [steering] mode; using [lighting] mode");
    }
    if (settings.invalid_steering_speed) {
        log_message(SCS_LOG_TYPE_error, "[cornering-light] invalid [steering] max_speed_kmh; using 40");
    }
    if (settings.invalid_steering_angles) {
        log_message(SCS_LOG_TYPE_error, "[cornering-light] invalid [steering] angles; using on=15 and off=5 percent");
    }
    switch (settings.status) {
    case config::Status::loaded:
        log_message(SCS_LOG_TYPE_message, light_mode == light_intent::Mode::parking
            ? "[cornering-light] lighting mode=1 (parking)" : "[cornering-light] lighting mode=0 (headlights)");
        break;
    case config::Status::missing:
        log_message(SCS_LOG_TYPE_message, "[cornering-light] cornering_light_plugin.ini not found; using mode=0");
        break;
    case config::Status::invalid:
        log_message(SCS_LOG_TYPE_error, "[cornering-light] cannot read a valid [lighting] mode in "
            "cornering_light_plugin.ini; using mode=0");
        break;
    }
}

bool read_file_hash(game_builds::Digest& digest)
{
    std::array<wchar_t, 32768> path{};
    const DWORD length = GetModuleFileNameW(nullptr, path.data(), static_cast<DWORD>(path.size()));
    if (length == 0 || length >= path.size()) {
        return false;
    }

    HANDLE file = CreateFileW(path.data(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE,
        nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) {
        return false;
    }

    LARGE_INTEGER size{};
    // EXE 全体を一度に読み込むため、空ファイルと 256 MiB を超えるファイルを拒否する。
    const bool valid_size = GetFileSizeEx(file, &size) && size.QuadPart > 0 && size.QuadPart <= 256 * 1024 * 1024;
    if (!valid_size) {
        CloseHandle(file);
        return false;
    }

    std::vector<unsigned char> data;
    try {
        data.resize(static_cast<std::size_t>(size.QuadPart));
    } catch (const std::bad_alloc&) {
        CloseHandle(file);
        return false;
    }
    DWORD bytes_read = 0;
    const bool read_ok = ReadFile(file, data.data(), static_cast<DWORD>(data.size()), &bytes_read, nullptr)
        && bytes_read == data.size();
    CloseHandle(file);
    if (!read_ok) {
        return false;
    }

    BCRYPT_ALG_HANDLE algorithm = nullptr;
    if (BCryptOpenAlgorithmProvider(&algorithm, BCRYPT_SHA256_ALGORITHM, nullptr, 0) < 0) {
        return false;
    }
    const NTSTATUS result = BCryptHash(algorithm, nullptr, 0, data.data(), static_cast<ULONG>(data.size()),
        digest.data(), static_cast<ULONG>(digest.size()));
    BCryptCloseAlgorithmProvider(algorithm, 0);
    return result >= 0;
}

struct Flare {
    int side = 0;
    std::uintptr_t light_flags = 0;
};

Flare read_flare(const void* self)
{
    __try {
        const auto* p = static_cast<const unsigned char*>(self);
        std::uint32_t marker = 0, mask = 0;
        std::memcpy(&mask, p + hook_profile->flare_type_offset, sizeof(mask));
        std::memcpy(&marker, p + hook_profile->flare_marker_offset, sizeof(marker));
        Flare flare{flare_marker::side(marker, mask, hook_profile->flare_type_mask)};
        if (flare.side) {
            std::memcpy(&flare.light_flags, p + hook_profile->flare_light_flags_offset, sizeof(flare.light_flags));
        }
        return flare;
    // 対象メモリを読めない場合は照合不能として扱い、ゲーム本来の判定に戻す。
    } __except (GetExceptionCode() == EXCEPTION_ACCESS_VIOLATION ? EXCEPTION_EXECUTE_HANDLER : EXCEPTION_CONTINUE_SEARCH) {
        read_failed.store(true, std::memory_order_relaxed);
    }
    return {};
}

struct FadeInstance {
    const void* flare = nullptr;
    std::uintptr_t owner = 0;
    std::array<float, 3> original{};
    std::array<float, 3> target{};
    std::array<float, 3> applied{};
    fade::Channel channel;
    bool resume_pending = false;
    bool retired = false;
    std::optional<float> brightness;
};

struct FadeNotice {
    const char* error = nullptr;
    const char* event = nullptr;
    bool resumed = false;
    float factor = 0;
};

std::vector<FadeInstance> fade_instances;

bool read_flare_color(const void* self, std::array<float, 3>& color)
{
    __try {
        std::memcpy(color.data(), static_cast<const unsigned char*>(self) + hook_profile->flare_diffuse_color_offset,
            sizeof(float) * color.size());
        return true;
    } __except (GetExceptionCode() == EXCEPTION_ACCESS_VIOLATION ? EXCEPTION_EXECUTE_HANDLER : EXCEPTION_CONTINUE_SEARCH) {
        return false;
    }
}

bool write_flare_color(void* self, const std::array<float, 3>& color)
{
    __try {
        std::memcpy(static_cast<unsigned char*>(self) + hook_profile->flare_diffuse_color_offset, color.data(),
            sizeof(float) * color.size());
        return true;
    } __except (GetExceptionCode() == EXCEPTION_ACCESS_VIOLATION ? EXCEPTION_EXECUTE_HANDLER : EXCEPTION_CONTINUE_SEARCH) {
        return false;
    }
}

bool apply_flare_color(void* self, const Flare& flare, ReferenceMatch reference, bool requested, std::uint64_t now_ms,
    FadeNotice& notice)
{
    auto it = std::find_if(fade_instances.begin(), fade_instances.end(), [&](const FadeInstance& instance) {
        return instance.flare == self && instance.owner == flare.light_flags;
    });
    if (reference == ReferenceMatch::differs) {
        if (it != fade_instances.end()) {
            std::array<float, 3> current{};
            if (!read_flare_color(self, current)) {
                notice.error = "[cornering-light] cannot read previous vehicle flare color";
            } else if (current != it->applied) {
                notice.error = "[cornering-light] previous vehicle flare color changed; not restoring";
            } else if (!write_flare_color(self, it->original)) {
                notice.error = "[cornering-light] cannot restore previous vehicle flare color";
            }
            fade_instances.erase(it);
        }
        return requested;
    }
    if (!player_light_control::command_matches(reference, flare.light_flags, lighting.command, now_ms)) {
        return requested;
    }
    if (it == fade_instances.end() && (!requested || (fade_seconds == 0 && !brightness_cd))) {
        return requested;
    }

    std::array<float, 3> current{};
    if (!read_flare_color(self, current)
        || !std::ranges::all_of(current, [](float value) { return std::isfinite(value); })) {
        notice.error = "[cornering-light] cannot read flare diffuse color";
        return requested;
    }
    if (it != fade_instances.end() && current != it->applied) {
        notice.error = "[cornering-light] flare color changed externally; resetting fade";
        fade_instances.erase(it);
        return requested;
    }
    if (it != fade_instances.end() && fade_seconds == 0 && !brightness_cd) {
        if (!write_flare_color(self, it->original)) {
            notice.error = "[cornering-light] cannot restore flare diffuse color";
            return requested;
        }
        fade_instances.erase(it);
        return requested;
    }
    if (it != fade_instances.end() && it->retired) {
        if (!requested) {
            return false;
        }
        it->channel = {};
        it->channel.resume(now_ms);
        it->resume_pending = false;
        it->retired = false;
    }
    if (it == fade_instances.end()) {
        auto target = current;
        if (brightness_cd) {
            if (const auto adjusted = flare_color::with_candela(current, *brightness_cd)) {
                target = *adjusted;
            } else {
                notice.error = "[cornering-light] cannot scale flare diffuse color in cd; using MOD color";
            }
        }
        try {
            fade_instances.push_back({self, flare.light_flags, current, target, current, {}, false, false, brightness_cd});
        } catch (const std::bad_alloc&) {
            notice.error = "[cornering-light] cannot allocate fade state";
            return requested;
        }
        it = std::prev(fade_instances.end());
        it->channel.resume(now_ms);
    }
    if (it->brightness != brightness_cd) {
        it->target = it->original;
        if (brightness_cd) {
            if (const auto adjusted = flare_color::with_candela(it->original, *brightness_cd)) {
                it->target = *adjusted;
            } else {
                notice.error = "[cornering-light] cannot scale flare diffuse color in cd; using MOD color";
            }
        }
        it->brightness = brightness_cd;
    }
    if (!requested && fade_seconds == 0) {
        it->channel.update(false, now_ms, 0);
        return false;
    }
    const bool was_fading = it->channel.fading();
    const float factor = it->channel.update(requested, now_ms, fade_seconds);
    std::array<float, 3> color{};
    for (std::size_t i = 0; i < color.size(); ++i) {
        color[i] = it->target[i] * factor;
    }
    if (!write_flare_color(self, color)) {
        notice.error = "[cornering-light] cannot write flare diffuse color";
        return requested;
    }
    it->applied = color;
    if (it->resume_pending) {
        notice.resumed = true;
        notice.factor = factor;
        it->resume_pending = false;
    }
    if (was_fading != it->channel.fading()) {
        notice.event = it->channel.fading() ? "started" : requested ? "cancelled by request" : "completed";
    }
    return requested || it->channel.fading();
}

std::uintptr_t read_telemetry_flags(const void* self)
{
    __try {
        std::uintptr_t vehicle = 0;
        std::memcpy(&vehicle, static_cast<const unsigned char*>(self) + hook_profile->telemetry_vehicle_offset, sizeof(vehicle));
        // フラグの値ではなく、そのアドレスをフレア側の参照と比較する。
        return vehicle ? vehicle + hook_profile->vehicle_light_flags_offset : 0;
    } __except (GetExceptionCode() == EXCEPTION_ACCESS_VIOLATION ? EXCEPTION_EXECUTE_HANDLER : EXCEPTION_CONTINUE_SEARCH) {
        read_failed.store(true, std::memory_order_relaxed);
        return 0;
    }
}

bool __fastcall left_indicator_phase_hook(void* self)
{
    // 戻り値を変更せず、SDK が自車の位相を取得した際の車両参照だけを記録する。
    const bool original = original_left_indicator_phase(self);
    if (running.load(std::memory_order_acquire)) {
        const auto flags = read_telemetry_flags(self);
        std::lock_guard lock(lighting_mutex);
        if (lighting.driving && running.load(std::memory_order_relaxed)) {
            lighting.pending_phase = {{flags, GetTickCount64()}, GetCurrentThreadId(), original};
        }
    }
    return original;
}

bool __fastcall corner_lamp_state_hook(void* self)
{
    // まず元の関数を呼ぶ。対象外・照合不能なら、その結果をそのまま返す。
    const bool original = original_lamp_state(self);
    if (running.load(std::memory_order_acquire)) {
        const auto flare = read_flare(self);
        if (flare.side) {
            FadeNotice notice;
            bool effective = original;
            {
                std::lock_guard lock(lighting_mutex);
                if (running.load(std::memory_order_relaxed)) {
                    const auto now_ms = GetTickCount64();
                    const auto reference = player_light_control::match_reference(flare.light_flags, lighting.player_vehicle,
                        now_ms);
                    effective = player_light_control::resolve_lamp_state(original, flare.side, reference,
                        flare.light_flags, lighting.command, now_ms);
                    if ((fade_seconds > 0 || brightness_cd || !fade_instances.empty()) && lighting.driving
                        && (reference == ReferenceMatch::matches || reference == ReferenceMatch::differs)) {
                        effective = apply_flare_color(self, flare, reference, effective, now_ms, notice);
                    }
                    // 各照合結果に 4 通り（元の on/off × 返却する on/off）のビットを割り当てる。
                    const unsigned bit = static_cast<unsigned>(reference) * 4 + 2 * original + effective;
                    lighting.seen[flare.side - 1] |= 1U << bit;
                }
            }
            if (notice.error) {
                log_message(SCS_LOG_TYPE_error, notice.error);
            }
            if (notice.resumed) {
                char message[128];
                std::snprintf(message, sizeof(message), "[cornering-light] %s fade resumed; factor=%.3f",
                    flare.side == 1 ? "left" : "right", notice.factor);
                log_message(SCS_LOG_TYPE_message, message);
            }
            if (notice.event) {
                char message[128];
                std::snprintf(message, sizeof(message), "[cornering-light] %s fade %s",
                    flare.side == 1 ? "left" : "right", notice.event);
                log_message(SCS_LOG_TYPE_message, message);
            }
            return effective;
        }
    }
    return original;
}

SCSAPI_VOID on_input(scs_string_t name, scs_u32_t, const scs_value_t* value, scs_context_t context)
{
    {
        std::lock_guard lock(lighting_mutex);
        // context は登録時に指定した、そのフレームの入力フィールドを指す。
        // 値なしや型不一致は前回値を使わず unknown にする。
        auto& field = *static_cast<std::optional<bool>*>(context);
        field.reset();
        if (value && value->type == SCS_VALUE_TYPE_bool) {
            field = value->value_bool.value != 0;
        }
    }
    if (value && value->type != SCS_VALUE_TYPE_bool) {
        char message[160];
        std::snprintf(message, sizeof(message), "[cornering-light] unexpected value type for %s", name);
        log_message(SCS_LOG_TYPE_error, message);
    }
}

SCSAPI_VOID on_float_input(scs_string_t name, scs_u32_t, const scs_value_t* value, scs_context_t context)
{
    {
        std::lock_guard lock(lighting_mutex);
        auto& field = *static_cast<std::optional<float>*>(context);
        field.reset();
        if (value && value->type == SCS_VALUE_TYPE_float) {
            field = value->value_float.value;
        }
    }
    if (value && value->type != SCS_VALUE_TYPE_float) {
        char message[160];
        std::snprintf(message, sizeof(message), "[cornering-light] unexpected value type for %s", name);
        log_message(SCS_LOG_TYPE_error, message);
    }
}

SCSAPI_VOID on_phase_value(scs_string_t, scs_u32_t, const scs_value_t* value, scs_context_t)
{
    {
        std::lock_guard lock(lighting_mutex);
        // 保留中の getter の記録は一度だけ消費する。同じスレッド・同じ位相の
        // SDK 値と一致した場合に限り、記録された車両参照を自車として採用する。
        const auto phase = std::exchange(lighting.pending_phase, {});
        lighting.player_vehicle = lighting.driving && value && value->type == SCS_VALUE_TYPE_bool
            && phase.thread == GetCurrentThreadId() && phase.lit == (value->value_bool.value != 0)
            ? phase.reference : player_light_control::VehicleLightReference{};
        if (lighting.player_vehicle.light_flags) {
            for (auto& instance : fade_instances) {
                if (instance.owner != lighting.player_vehicle.light_flags) {
                    instance.retired = true;
                }
            }
        }
    }
    if (value && value->type != SCS_VALUE_TYPE_bool) {
        log_message(SCS_LOG_TYPE_error, "[cornering-light] unexpected value type for left indicator phase");
    }
}

SCSAPI_VOID on_event(scs_event_t event, const void*, scs_context_t)
{
    if (event == SCS_TELEMETRY_EVENT_frame_end && running.load(std::memory_order_acquire)) {
        std::lock_guard reload_lock(reload_mutex);
        config::Settings settings;
        switch (config_reloader.take_update(GetTickCount64(), settings)) {
        case config::ReloadResult::updated:
            if ((settings.reverse_enabled && !reverse_available) || (settings.steering.enabled && !steering_available)) {
                log_message(SCS_LOG_TYPE_error,
                    "[cornering-light] settings not reloaded: required telemetry channels unavailable");
                break;
            }
            {
                std::lock_guard lock(lighting_mutex);
                if (steering_settings.enabled != settings.steering.enabled
                    || steering_settings.mode != settings.steering.mode
                    || steering_settings.max_speed_kmh != settings.steering.max_speed_kmh
                    || steering_settings.on_percent != settings.steering.on_percent
                    || steering_settings.off_percent != settings.steering.off_percent) {
                    lighting.steering_state = 0;
                }
                apply_settings(settings);
            }
            log_message(SCS_LOG_TYPE_message, "[cornering-light] INI settings reloaded");
            break;
        case config::ReloadResult::error:
            log_message(SCS_LOG_TYPE_error, "[cornering-light] INI reload failed; previous settings retained");
            break;
        case config::ReloadResult::watch_error:
            log_message(SCS_LOG_TYPE_error, "[cornering-light] INI change notifications stopped");
            break;
        case config::ReloadResult::unchanged:
            break;
        }
    }
    std::array<unsigned, 2> new_decisions{};
    telemetry::Snapshot snapshot;
    bool driving = false;
    {
        std::lock_guard lock(lighting_mutex);
        driving = lighting.driving;
        snapshot.mode = light_mode;
        for (std::size_t i = 0; i < new_decisions.size(); ++i) {
            new_decisions[i] = lighting.seen[i] & ~lighting.reported[i];
            lighting.reported[i] |= new_decisions[i];
        }
        if (event == SCS_TELEMETRY_EVENT_frame_end) {
            // フレームの入力を確定してクリアし、その時点の自車参照と点灯要求を組にする。
            snapshot = telemetry::finish_frame(driving, lighting.frame, light_mode, steering_settings,
                lighting.steering_state, reverse_enabled, reverse_mode);
            lighting.command = driving ? player_light_control::Command{lighting.player_vehicle,
                snapshot.requested()} : player_light_control::Command{};
        } else {
            // 残灯は保持し、停止中の経過時間を含めない。車両参照は再照合する。
            const auto now_ms = GetTickCount64();
            for (auto& instance : fade_instances) {
                if (event == SCS_TELEMETRY_EVENT_paused) {
                    instance.channel.pause(now_ms);
                } else {
                    instance.channel.resume(now_ms);
                    instance.resume_pending = !instance.retired && instance.channel.fading();
                }
            }
            lighting = {};
            lighting.driving = event == SCS_TELEMETRY_EVENT_started;
        }
    }

    if (!reported_read_failure && read_failed.load(std::memory_order_relaxed)) {
        log_message(SCS_LOG_TYPE_error, "[cornering-light] game light state read failed; original behavior retained");
        reported_read_failure = true;
    }
    if (!log_all) {
        return;
    }
    if (event == SCS_TELEMETRY_EVENT_frame_end || event == SCS_TELEMETRY_EVENT_paused) {
        diagnostics.publish(log_message, snapshot);
    }
    for (std::size_t side = 0; side < new_decisions.size(); ++side) {
        for (unsigned ref = 0; ref < reference_count; ++ref) {
            for (unsigned state = 0; state < 4; ++state) {
                if (new_decisions[side] & (1U << (ref * 4 + state))) {
                    char message[192];
                    std::snprintf(message, sizeof(message),
                        "[cornering-light] %s lamp decision; session=%s flags-ref=%s stock=%s effective=%s",
                        side == 0 ? "left" : "right", driving ? "active" : "paused",
                        reference_names[ref], (state & 2) ? "on" : "off", (state & 1) ? "on" : "off");
                    log_message(SCS_LOG_TYPE_message, message);
                }
            }
        }
    }
}

unsigned char* supported_module(const char* game_id, const game_builds::Profile*& profile)
{
    game_builds::Digest digest{};
    if (!read_file_hash(digest)) {
        log_message(SCS_LOG_TYPE_error, "[cornering-light] EXE SHA-256 read failed; hook not installed");
        return nullptr;
    }
    profile = game_builds::find(game_builds::profiles, game_id, digest);
    if (!profile) {
        log_message(SCS_LOG_TYPE_error, "[cornering-light] game ID or EXE SHA-256 mismatch; hook not installed");
        return nullptr;
    }
    auto* module = reinterpret_cast<unsigned char*>(GetModuleHandleW(nullptr));
    const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(module);
    // NT ヘッダー全体が先頭 0x1000 バイト内に収まることも確認する。
    if (!dos || dos->e_magic != IMAGE_DOS_SIGNATURE || dos->e_lfanew < static_cast<LONG>(sizeof(*dos))
        || dos->e_lfanew > 0x1000 - static_cast<LONG>(sizeof(IMAGE_NT_HEADERS64))) {
        log_message(SCS_LOG_TYPE_error, "[cornering-light] invalid PE header; hooks not installed");
        return nullptr;
    }
    const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS64*>(module + dos->e_lfanew);
    if (nt->Signature != IMAGE_NT_SIGNATURE || nt->OptionalHeader.Magic != IMAGE_NT_OPTIONAL_HDR64_MAGIC
        || nt->FileHeader.TimeDateStamp != profile->timestamp || nt->OptionalHeader.SizeOfImage != profile->image_size
        || !game_builds::matches_image(*profile, nt->FileHeader.TimeDateStamp, nt->OptionalHeader.SizeOfImage,
            {module, profile->image_size})) {
        log_message(SCS_LOG_TYPE_error, "[cornering-light] code fingerprint mismatch; hooks not installed");
        return nullptr;
    }
    return module;
}

bool hook_ok(MH_STATUS status, const char* action)
{
    if (status == MH_OK) {
        return true;
    }
    char message[192];
    std::snprintf(message, sizeof(message), "[cornering-light] %s failed: %s", action, MH_StatusToString(status));
    log_message(SCS_LOG_TYPE_error, message);
    return false;
}

bool prepare_hooks(unsigned char* module, const game_builds::Profile& profile)
{
    // 再初期化時は作成済みの detour とトランポリンを再利用する。
    if (hook_module) {
        if (hook_module != module || hook_profile != &profile) {
            log_message(SCS_LOG_TYPE_error, "[cornering-light] game build changed after hook creation");
            return false;
        }
        return true;
    }
    if (!hook_ok(MH_Initialize(), "MinHook initialization")) {
        return false;
    }

    HMODULE pinned = nullptr;
    // フックを作成して元関数のトランポリンを受け取る。この時点ではまだ有効化しない。
    // 片方でも失敗したら MinHook ごと破棄し、中途半端なフックを残さない。
    if (!hook_ok(MH_CreateHook(module + profile.lamp_state.rva, &corner_lamp_state_hook,
            reinterpret_cast<void**>(&original_lamp_state)), "lamp state hook creation")
        || !hook_ok(MH_CreateHook(module + profile.phase_getter.rva, &left_indicator_phase_hook,
            reinterpret_cast<void**>(&original_left_indicator_phase)), "left indicator phase hook creation")) {
        hook_ok(MH_Uninitialize(), "MinHook cleanup");
        return false;
    }
    // 停止時に detour 内を実行中の呼び出しがあってもコードが消えないよう、DLL をゲーム終了まで固定する。
    if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN,
            reinterpret_cast<LPCWSTR>(&module_anchor), &pinned)) {
        log_message(SCS_LOG_TYPE_error, "[cornering-light] could not pin plugin module");
        hook_ok(MH_Uninitialize(), "MinHook cleanup");
        return false;
    }
    hook_module = module;
    hook_profile = &profile;
    return true;
}

void disable_hook(void* address, const char* action)
{
    const auto status = MH_DisableHook(address);
    if (status != MH_ERROR_DISABLED) {
        hook_ok(status, action);
    }
}

bool enable_hooks(unsigned char* module, const game_builds::Profile& profile)
{
    if (!prepare_hooks(module, profile)) {
        return false;
    }
    // 両フックの有効化が成功してから running を立てる。途中失敗時は両方を無効化する。
    if (!hook_ok(MH_EnableHook(module + profile.phase_getter.rva), "enabling left indicator phase hook")
        || !hook_ok(MH_EnableHook(module + profile.lamp_state.rva), "enabling lamp state hook")) {
        disable_hook(module + profile.lamp_state.rva, "lamp state hook rollback");
        disable_hook(module + profile.phase_getter.rva, "left indicator phase hook rollback");
        return false;
    }
    running.store(true, std::memory_order_release);
    return true;
}

void rollback_callbacks(const scs_telemetry_init_params_v100_t& api, std::size_t channels,
    std::size_t float_channels, std::size_t events_registered)
{
    // 初期化途中の失敗時は、登録済みのイベントと入力チャンネルを逆順に解除する。
    while (events_registered > 0) {
        if (api.unregister_from_event(events[--events_registered]) != SCS_RESULT_ok) {
            log_message(SCS_LOG_TYPE_error, "[cornering-light] event rollback failed");
        }
    }
    while (float_channels > 0) {
        if (api.unregister_from_channel(light_intent::steering_channels[--float_channels].name, SCS_U32_NIL,
                SCS_VALUE_TYPE_float) != SCS_RESULT_ok) {
            log_message(SCS_LOG_TYPE_error, "[cornering-light] steering channel rollback failed");
        }
    }
    while (channels > 0) {
        if (api.unregister_from_channel(light_intent::channels[--channels].name, SCS_U32_NIL,
                SCS_VALUE_TYPE_bool) != SCS_RESULT_ok) {
            log_message(SCS_LOG_TYPE_error, "[cornering-light] input channel rollback failed");
        }
    }
    if (api.unregister_from_channel(SCS_TELEMETRY_TRUCK_CHANNEL_light_lblinker, SCS_U32_NIL,
            SCS_VALUE_TYPE_bool) != SCS_RESULT_ok) {
        log_message(SCS_LOG_TYPE_error, "[cornering-light] channel rollback failed");
    }
}

} // namespace

SCSAPI_RESULT scs_telemetry_init(scs_u32_t version, const scs_telemetry_init_params_t* params)
{
    if (version != SCS_TELEMETRY_VERSION_1_00 && version != SCS_TELEMETRY_VERSION_1_01) {
        return SCS_RESULT_unsupported;
    }
    if (!params) {
        return SCS_RESULT_invalid_parameter;
    }
    const auto& api = *static_cast<const scs_telemetry_init_params_v100_t*>(params);
    if (!api.common.log || !api.common.game_id) {
        return SCS_RESULT_invalid_parameter;
    }
    game_log = api.common.log;
    load_settings();

    const auto dll_version = getSelfDllVersion();
    log_message(SCS_LOG_TYPE_message, ("[cornering-light] DLL version: " + dll_version).c_str());

    const game_builds::Profile* profile = nullptr;
    auto* module = supported_module(api.common.game_id, profile);
    if (!module) {
        return SCS_RESULT_generic_error;
    }
    if (log_all) {
        char message[192];
        std::snprintf(message, sizeof(message), "[cornering-light] selected build: %.*s",
            static_cast<int>(profile->name.size()), profile->name.data());
        log_message(SCS_LOG_TYPE_message, message);
    }
    if (!api.register_for_channel || !api.unregister_from_channel || !api.register_for_event || !api.unregister_from_event) {
        log_message(SCS_LOG_TYPE_error, "[cornering-light] required SDK callbacks are missing");
        return SCS_RESULT_invalid_parameter;
    }
    {
        std::lock_guard lock(lighting_mutex);
        lighting = {};
        fade_instances.clear();
    }
    read_failed = false;
    reported_read_failure = false;
    diagnostics = {};

    // 毎フレーム通知を受け、値が利用できない場合も unknown として反映する。
    constexpr scs_u32_t flags = SCS_TELEMETRY_CHANNEL_FLAG_each_frame | SCS_TELEMETRY_CHANNEL_FLAG_no_value;
    if (api.register_for_channel(SCS_TELEMETRY_TRUCK_CHANNEL_light_lblinker, SCS_U32_NIL,
            SCS_VALUE_TYPE_bool, flags, on_phase_value, nullptr) != SCS_RESULT_ok) {
        log_message(SCS_LOG_TYPE_error, "[cornering-light] left indicator phase channel registration failed");
        return SCS_RESULT_generic_error;
    }

    std::size_t channels_registered = 0;
    reverse_available = false;
    steering_available = false;
    for (const auto& channel : light_intent::channels) {
        if (api.register_for_channel(channel.name, SCS_U32_NIL, SCS_VALUE_TYPE_bool, flags, on_input,
                &(lighting.frame.*channel.field)) != SCS_RESULT_ok) {
            char message[160];
            std::snprintf(message, sizeof(message), "[cornering-light] cannot register input channel %s", channel.name);
            log_message(SCS_LOG_TYPE_error, message);
            if (channel.field != &light_intent::Inputs::reverse || reverse_enabled) {
                rollback_callbacks(api, channels_registered, 0, 0);
                return SCS_RESULT_generic_error;
            }
            continue;
        }
        ++channels_registered;
        if (channel.field == &light_intent::Inputs::reverse) {
            reverse_available = true;
        }
    }

    std::size_t float_channels_registered = 0;
    for (const auto& channel : light_intent::steering_channels) {
        if (api.register_for_channel(channel.name, SCS_U32_NIL, SCS_VALUE_TYPE_float, flags, on_float_input,
                &(lighting.frame.*channel.field)) != SCS_RESULT_ok) {
            char message[160];
            std::snprintf(message, sizeof(message), "[cornering-light] cannot register input channel %s", channel.name);
            log_message(SCS_LOG_TYPE_error, message);
            if (steering_settings.enabled) {
                rollback_callbacks(api, channels_registered, float_channels_registered, 0);
                return SCS_RESULT_generic_error;
            }
            while (float_channels_registered > 0) {
                if (api.unregister_from_channel(light_intent::steering_channels[--float_channels_registered].name,
                        SCS_U32_NIL, SCS_VALUE_TYPE_float) != SCS_RESULT_ok) {
                    log_message(SCS_LOG_TYPE_error, "[cornering-light] steering channel rollback failed");
                }
            }
            break;
        }
        ++float_channels_registered;
    }
    steering_available = float_channels_registered == std::size(light_intent::steering_channels);

    std::size_t events_registered = 0;
    for (const auto event : events) {
        if (api.register_for_event(event, on_event, nullptr) != SCS_RESULT_ok) {
            log_message(SCS_LOG_TYPE_error, "[cornering-light] event registration failed");
            rollback_callbacks(api, channels_registered, float_channels_registered, events_registered);
            return SCS_RESULT_generic_error;
        }
        ++events_registered;
    }
    if (!enable_hooks(module, *profile)) {
        rollback_callbacks(api, channels_registered, float_channels_registered, events_registered);
        return SCS_RESULT_generic_error;
    }
    {
        std::lock_guard lock(reload_mutex);
        if (!config_reloader.start(ini_path)) {
            log_message(SCS_LOG_TYPE_error, "[cornering-light] cannot start INI change notifications");
        }
    }
    log_message(SCS_LOG_TYPE_message, "[cornering-light] player vehicle cornering light control active");
    if (log_all) {
        diagnostics.publish(log_message, {false, {}, light_mode});
    }
    return SCS_RESULT_ok;
}

SCSAPI_VOID scs_telemetry_shutdown()
{
    // 新しい制御を止めてからフックを無効化する。実行中の detour のため DLL は固定したまま。
    running.store(false, std::memory_order_relaxed);
    {
        std::lock_guard lock(reload_mutex);
        config_reloader.stop();
    }
    if (hook_module && hook_profile) {
        disable_hook(hook_module + hook_profile->lamp_state.rva, "disabling lamp state hook");
        disable_hook(hook_module + hook_profile->phase_getter.rva, "disabling left indicator phase hook");
    }
    log_message(SCS_LOG_TYPE_message, "[cornering-light] stopped");
}
