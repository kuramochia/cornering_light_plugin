#include "telemetry.h"

#include <cstdio>
#include <utility>

namespace telemetry {

namespace {

const char* text(std::optional<bool> value)
{
    return value ? (*value ? "on" : "off") : "unknown";
}

} // namespace

Snapshot finish_frame(bool driving, light_intent::Inputs& frame, light_intent::Mode mode)
{
    unsigned state = 0;
    return finish_frame(driving, frame, mode, {}, state);
}

Snapshot finish_frame(bool driving, light_intent::Inputs& frame, light_intent::Mode mode,
    const light_intent::SteeringSettings& settings, unsigned& steering_state, bool reverse_enabled,
    light_intent::Mode reverse_mode)
{
    const auto inputs = std::exchange(frame, {});
    steering_state = driving ? light_intent::steering_requested(inputs, settings, steering_state) : 0;
    std::optional<bool> steering_ready;
    if (driving && settings.enabled) {
        steering_ready = inputs.complete(settings.mode) && inputs.has_steering_inputs();
    }
    return {driving, driving ? inputs : light_intent::Inputs{}, mode, steering_state, steering_ready,
        reverse_enabled, reverse_mode};
}

void Diagnostics::publish(scs_log_t log, const Snapshot& snapshot)
{
    // 同じ状態を毎フレーム出力せず、変化したときだけ記録する。
    auto summary = snapshot;
    summary.inputs.speed.reset();
    summary.inputs.steering.reset();
    if (last_logged_ == summary) {
        return;
    }
    last_logged_ = summary;
    const auto& in = snapshot.inputs;
    const bool ready = in.complete(snapshot.mode) || snapshot.steering_ready.value_or(false)
        || (snapshot.reverse_enabled && in.reverse.has_value() && in.has_light_inputs(snapshot.reverse_mode));
    const char* steering_status = !snapshot.driving ? "paused"
        : !snapshot.steering_ready.has_value() ? "disabled" : *snapshot.steering_ready ? "ready" : "waiting";
    const unsigned requested = snapshot.requested();

    char message[320];
    std::snprintf(message, sizeof(message),
        "[cornering-light] state=%s electric=%s left=%s right=%s hazard=%s low_beam=%s high_beam=%s parking=%s "
        "reverse=%s reverse.enabled=%s steering=%s steering.left=%s steering.right=%s "
        "target.left_clight=%s target.right_clight=%s",
        !snapshot.driving ? "paused" : ready ? "active" : "waiting",
        text(in.electric), text(in.left), text(in.right), text(in.hazard),
        text(in.low_beam), text(in.high_beam), text(in.parking), text(in.reverse), text(snapshot.reverse_enabled),
        steering_status,
        text((snapshot.steering_request & light_intent::left) != 0),
        text((snapshot.steering_request & light_intent::right) != 0),
        text((requested & light_intent::left) != 0), text((requested & light_intent::right) != 0));
    log(SCS_LOG_TYPE_message, message);
}

} // namespace telemetry
