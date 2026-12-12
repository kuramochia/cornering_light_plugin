#pragma once

#include <scssdk_telemetry.h>
#include <common/scssdk_telemetry_truck_common_channels.h>

#include <optional>

namespace light_intent {

// 左右を同時に表現できる点灯要求のビット。
constexpr unsigned left = 1;
constexpr unsigned right = 2;

enum class Mode { headlights, parking };

struct Inputs {
    // 未通知や値なしは false ではなく nullopt として区別する。
    std::optional<bool> electric, left, right, hazard, low_beam, high_beam, parking;

    constexpr bool complete(Mode mode) const
    {
        // 選択中のモードで使用しないライトの入力は必須にしない。
        return electric && left && right && hazard
            && (mode == Mode::parking ? parking.has_value() : low_beam && high_beam);
    }
    bool operator==(const Inputs&) const = default;
};

struct Channel {
    scs_string_t name;
    std::optional<bool> Inputs::*field;
};

constexpr Channel channels[] = {
    {SCS_TELEMETRY_TRUCK_CHANNEL_electric_enabled, &Inputs::electric},
    {SCS_TELEMETRY_TRUCK_CHANNEL_lblinker, &Inputs::left},
    {SCS_TELEMETRY_TRUCK_CHANNEL_rblinker, &Inputs::right},
    {SCS_TELEMETRY_TRUCK_CHANNEL_hazard_warning, &Inputs::hazard},
    {SCS_TELEMETRY_TRUCK_CHANNEL_light_low_beam, &Inputs::low_beam},
    {SCS_TELEMETRY_TRUCK_CHANNEL_light_high_beam, &Inputs::high_beam},
    {SCS_TELEMETRY_TRUCK_CHANNEL_light_parking, &Inputs::parking},
};

constexpr unsigned requested(const Inputs& in, Mode mode)
{
    // 必須入力が欠ける場合、電源オフ、ハザード中は要求を解除する。
    if (!in.complete(mode) || !*in.electric || *in.hazard) {
        return 0;
    }
    const bool lights_on = mode == Mode::parking ? *in.parking : *in.low_beam || *in.high_beam;
    if (!lights_on) {
        return 0;
    }
    // 電球の点滅位相ではなく、ウィンカー操作状態から左右の要求を作る。
    return (*in.left ? left : 0U) | (*in.right ? right : 0U);
}

} // namespace light_intent
