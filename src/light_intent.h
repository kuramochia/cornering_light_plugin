#pragma once

#include <scssdk_telemetry.h>
#include <common/scssdk_telemetry_truck_common_channels.h>

#include <cmath>
#include <optional>

namespace light_intent {

// 左右を同時に表現できる点灯要求のビット。
constexpr unsigned left = 1;
constexpr unsigned right = 2;

enum class Mode { headlights, parking };

struct SteeringSettings {
    bool enabled = false;
    Mode mode = Mode::headlights;
    float max_speed_kmh = 40.0F;
    float on_percent = 15.0F;
    float off_percent = 5.0F;
};

struct Inputs {
    // 未通知や値なしは false ではなく nullopt として区別する。
    std::optional<bool> electric, left, right, hazard, low_beam, high_beam, parking, reverse;
    std::optional<float> speed, steering;

    constexpr bool has_light_inputs(Mode mode) const
    {
        return mode == Mode::parking ? parking.has_value() : low_beam.has_value() && high_beam.has_value();
    }

    constexpr bool lights_on(Mode mode) const
    {
        return has_light_inputs(mode)
            && (mode == Mode::parking ? *parking : *low_beam || *high_beam);
    }

    constexpr bool complete(Mode mode) const
    {
        // 選択中のモードで使用しないライトの入力は必須にしない。
        return electric && left && right && hazard && has_light_inputs(mode);
    }

    constexpr bool allows_lighting(Mode mode) const
    {
        return complete(mode) && *electric && !*hazard && lights_on(mode);
    }

    bool has_steering_inputs() const
    {
        return speed && steering && std::isfinite(*speed) && std::isfinite(*steering)
            && *steering >= -1.0F && *steering <= 1.0F;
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
    {SCS_TELEMETRY_TRUCK_CHANNEL_light_reverse, &Inputs::reverse},
};

struct FloatChannel {
    scs_string_t name;
    std::optional<float> Inputs::*field;
};

constexpr FloatChannel steering_channels[] = {
    {SCS_TELEMETRY_TRUCK_CHANNEL_speed, &Inputs::speed},
    {SCS_TELEMETRY_TRUCK_CHANNEL_effective_steering, &Inputs::steering},
};

constexpr unsigned requested(const Inputs& in, Mode mode)
{
    if (!in.allows_lighting(mode)) {
        return 0;
    }
    // 電球の点滅位相ではなく、ウィンカー操作状態から左右の要求を作る。
    return (*in.left ? left : 0U) | (*in.right ? right : 0U);
}

inline unsigned steering_requested(const Inputs& in, const SteeringSettings& settings, unsigned previous)
{
    if (!settings.enabled || !in.allows_lighting(settings.mode) || !in.has_steering_inputs()
        || std::abs(*in.speed) * 3.6F > settings.max_speed_kmh) {
        return 0;
    }

    const auto active = [&](float angle, unsigned side) {
        return angle > 0.0F && (angle >= settings.on_percent / 100.0F
            || ((previous & side) && angle >= settings.off_percent / 100.0F));
    };
    return (active(*in.steering, left) ? left : 0U)
        | (active(-*in.steering, right) ? right : 0U);
}

} // namespace light_intent
