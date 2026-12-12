#include "../src/telemetry.h"

#include <cstdio>
#include <cstdlib>
#include <string>
#include <string_view>
#include <vector>

namespace {

std::vector<std::string> log_lines;

void require(bool condition, const char* message)
{
    if (!condition) {
        std::fprintf(stderr, "%s\n", message);
        std::exit(EXIT_FAILURE);
    }
}

SCSAPI_VOID log(scs_log_type_t, scs_string_t message)
{
    log_lines.emplace_back(message);
}

void expect(std::string_view status, bool left, bool right)
{
    require(!log_lines.empty(), "missing snapshot");
    const auto& line = log_lines.back();
    require(line.find("state=" + std::string(status)) != std::string::npos, "wrong snapshot status");
    require(line.ends_with(std::string("target.left_clight=") + (left ? "on" : "off") +
            " target.right_clight=" + (right ? "on" : "off")), "wrong cornering-light state");
}

} // namespace

int main()
{
    using light_intent::Mode;

    telemetry::Diagnostics diagnostics;
    diagnostics.publish(log, {});
    expect("paused", false, false);

    constexpr light_intent::Inputs left_on_low{
        .electric = true, .left = true, .right = false, .hazard = false, .low_beam = true, .high_beam = false,
    };
    constexpr light_intent::Inputs right_on_high{
        .electric = true, .left = false, .right = true, .hazard = false, .low_beam = false, .high_beam = true,
    };

    auto inputs = left_on_low;
    const auto headlights_frame = [&](bool driving = true) {
        return telemetry::finish_frame(driving, inputs, Mode::headlights);
    };
    inputs.electric = false;
    diagnostics.publish(log, headlights_frame());
    expect("active", false, false);

    inputs = left_on_low;
    const auto left = headlights_frame();
    require(left.requested() == light_intent::left, "left turn was not requested");
    diagnostics.publish(log, left);
    expect("active", true, false);
    const auto steady_count = log_lines.size();
    inputs = left_on_low;
    diagnostics.publish(log, headlights_frame());
    require(log_lines.size() == steady_count, "steady indicator produced repeated updates");

    inputs = left_on_low;
    inputs.low_beam = false;
    inputs.parking = true;
    diagnostics.publish(log, headlights_frame());
    expect("active", false, false);
    require(log_lines.back().find("low_beam=off high_beam=off") != std::string::npos, "headlight state was not reported");

    inputs.electric = true;
    inputs.left = false;
    inputs.right = true;
    inputs.low_beam = false;
    inputs.high_beam = true;
    const auto incomplete = headlights_frame();
    require(incomplete.requested() == 0, "missing hazard input reused the previous frame");
    diagnostics.publish(log, incomplete);
    expect("waiting", false, false);
    require(log_lines.back().find("hazard=unknown") != std::string::npos, "missing input was not reported");

    inputs = right_on_high;
    diagnostics.publish(log, headlights_frame());
    expect("active", false, true);

    inputs.electric = true;
    inputs.left = false;
    inputs.right = true;
    inputs.hazard = false;
    inputs.high_beam = true;
    diagnostics.publish(log, headlights_frame());
    expect("waiting", false, false);
    require(log_lines.back().find("low_beam=unknown high_beam=on") != std::string::npos,
        "missing beam input reused the previous frame");

    inputs = right_on_high;
    inputs.left = true;
    inputs.hazard = true;
    diagnostics.publish(log, headlights_frame());
    expect("active", false, false);

    inputs = right_on_high;
    diagnostics.publish(log, headlights_frame(false));
    expect("paused", false, false);
    diagnostics.publish(log, headlights_frame());
    expect("waiting", false, false);

    inputs = {.electric = true, .left = true, .right = false, .hazard = false, .low_beam = {}, .high_beam = {},
        .parking = true};
    diagnostics.publish(log, telemetry::finish_frame(true, inputs, Mode::parking));
    expect("active", true, false);
    require(log_lines.back().find("parking=on") != std::string::npos, "parking light state was not reported");

    inputs = right_on_high;
    inputs.parking = false;
    diagnostics.publish(log, telemetry::finish_frame(true, inputs, Mode::parking));
    expect("active", false, false);

    inputs = right_on_high;
    diagnostics.publish(log, telemetry::finish_frame(true, inputs, Mode::parking));
    expect("waiting", false, false);
}
