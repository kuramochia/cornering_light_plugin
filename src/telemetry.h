#pragma once

#include "light_intent.h"

#include <optional>

namespace telemetry {

struct Snapshot {
    bool driving = false;
    light_intent::Inputs inputs;
    light_intent::Mode mode = light_intent::Mode::headlights;

    constexpr unsigned requested() const { return driving ? light_intent::requested(inputs, mode) : 0U; }
    bool operator==(const Snapshot&) const = default;
};

Snapshot finish_frame(bool driving, light_intent::Inputs& frame, light_intent::Mode mode);

class Diagnostics {
public:
    void publish(scs_log_t log, const Snapshot& snapshot);

private:
    std::optional<Snapshot> last_logged_;
};

} // namespace telemetry
