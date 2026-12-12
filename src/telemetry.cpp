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
    // 前フレームの値を再利用しない。停止中は今回受信した値も点灯判定に使わない。
    const auto inputs = std::exchange(frame, {});
    return {driving, driving ? inputs : light_intent::Inputs{}, mode};
}

void Diagnostics::publish(scs_log_t log, const Snapshot& snapshot)
{
    // 同じ状態を毎フレーム出力せず、変化したときだけ記録する。
    if (last_logged_ == snapshot) {
        return;
    }
    last_logged_ = snapshot;
    const auto& in = snapshot.inputs;
    const bool ready = snapshot.driving && in.complete(snapshot.mode);
    const unsigned requested = snapshot.requested();

    char message[256];
    std::snprintf(message, sizeof(message),
        "[cornering-light] state=%s electric=%s left=%s right=%s hazard=%s low_beam=%s high_beam=%s parking=%s "
        "target.left_clight=%s target.right_clight=%s",
        !snapshot.driving ? "paused" : ready ? "active" : "waiting",
        text(in.electric), text(in.left), text(in.right), text(in.hazard),
        text(in.low_beam), text(in.high_beam), text(in.parking),
        text((requested & light_intent::left) != 0), text((requested & light_intent::right) != 0));
    log(SCS_LOG_TYPE_message, message);
}

} // namespace telemetry
