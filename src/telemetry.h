#pragma once

#include "light_intent.h"

#include <optional>

namespace telemetry {

struct Snapshot {
    bool driving = false;
    light_intent::Inputs inputs;
    light_intent::Mode mode = light_intent::Mode::headlights;
    unsigned steering_request = 0;
    std::optional<bool> steering_ready;
    bool reverse_enabled = false;
    light_intent::Mode reverse_mode = light_intent::Mode::headlights;

    constexpr unsigned requested() const
    {
        return driving ? light_intent::requested(inputs, mode) | steering_request
            | (reverse_enabled && inputs.reverse.value_or(false) && inputs.lights_on(reverse_mode)
                ? light_intent::left | light_intent::right : 0U) : 0U;
    }
    bool operator==(const Snapshot&) const = default;
};

Snapshot finish_frame(bool driving, light_intent::Inputs& frame, light_intent::Mode mode);
Snapshot finish_frame(bool driving, light_intent::Inputs& frame, light_intent::Mode mode,
    const light_intent::SteeringSettings& settings, unsigned& steering_state, bool reverse_enabled = false,
    light_intent::Mode reverse_mode = light_intent::Mode::headlights);

class Diagnostics {
public:
    void publish(scs_log_t log, const Snapshot& snapshot);

private:
    std::optional<Snapshot> last_logged_;
};

} // namespace telemetry
