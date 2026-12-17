#pragma once

#include <cstdint>

namespace player_light_control {

struct VehicleLightReference {
    // フラグのアドレスと取得時刻。アドレスをフレア側と照合して自車を識別する。
    std::uintptr_t light_flags = 0;
    std::uint64_t time_ms = 0;
};

enum class ReferenceMatch { no_flare_flags, no_fresh_telemetry, matches, differs, count };

constexpr ReferenceMatch match_reference(std::uintptr_t flare_flags, VehicleLightReference telemetry,
    std::uint64_t now_ms)
{
    if (!flare_flags) {
        return ReferenceMatch::no_flare_flags;
    }
    // 古い車両参照を使わないよう、有効期間は取得から 250 ms までとする。
    // 時刻が逆行した場合も無効にする。
    if (!telemetry.light_flags || now_ms < telemetry.time_ms || now_ms - telemetry.time_ms > 250) {
        return ReferenceMatch::no_fresh_telemetry;
    }
    return flare_flags == telemetry.light_flags ? ReferenceMatch::matches : ReferenceMatch::differs;
}

struct Command {
    VehicleLightReference owner;
    unsigned lamps = 0;
};

constexpr bool command_matches(ReferenceMatch live_reference, std::uintptr_t flare_flags, Command command,
    std::uint64_t now_ms)
{
    return live_reference == ReferenceMatch::matches
        && match_reference(flare_flags, command.owner, now_ms) == ReferenceMatch::matches;
}

constexpr bool resolve_lamp_state(bool stock, unsigned side, ReferenceMatch live_reference, std::uintptr_t flare_flags,
    Command command, std::uint64_t now_ms)
{
    // 現在の自車参照と照合できないフレアはゲームの判定を維持する。
    if (!side || live_reference != ReferenceMatch::matches) {
        return stock;
    }
    // 自車と確認できたフレアでも、要求作成時の所有車両が一致・有効でなければ消灯する。
    return command_matches(live_reference, flare_flags, command, now_ms) && (command.lamps & side) != 0;
}

} // namespace player_light_control
