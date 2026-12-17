#include "../src/telemetry.h"
#include "../src/fade.h"

#include <cstdio>
#include <cstdlib>
#include <limits>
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

    fade::Channel hazard_fade, electric_fade;
    hazard_fade.resume(0);
    electric_fade.resume(0);
    inputs = left_on_low;
    const auto turn_on = headlights_frame().requested();
    require(hazard_fade.update((turn_on & light_intent::left) != 0, 0, 5) == 1
            && electric_fade.update((turn_on & light_intent::left) != 0, 0, 5) == 1,
        "turn signal did not start fading state");
    inputs = left_on_low;
    inputs.hazard = true;
    const auto hazard_request = headlights_frame().requested();
    inputs = left_on_low;
    inputs.electric = false;
    const auto electric_request = headlights_frame().requested();
    require(hazard_request == 0 && electric_request == 0
            && hazard_fade.update(hazard_request != 0, 100, 5) == 1
            && electric_fade.update(electric_request != 0, 100, 5) == 1
            && hazard_fade.update(false, 2600, 5) == 0.5F
            && electric_fade.update(false, 2600, 5) == 0.5F,
        "hazard or electric off did not begin fading");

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

    unsigned reverse_steering_state = 0;
    const auto reverse_frame = [&](bool enabled, bool driving = true, Mode mode = Mode::headlights) {
        return telemetry::finish_frame(driving, inputs, Mode::headlights, {}, reverse_steering_state, enabled, mode);
    };
    inputs = {.hazard = true, .low_beam = true, .high_beam = false, .reverse = true};
    auto reversing = reverse_frame(true);
    require(reversing.requested() == (light_intent::left | light_intent::right),
        "reverse light did not activate both sides with hazards on and low beams on");
    diagnostics.publish(log, reversing);
    expect("active", true, true);
    require(log_lines.back().find("reverse=on reverse.enabled=on") != std::string::npos,
        "reverse light state was not reported");
    inputs = {.hazard = true, .low_beam = false, .high_beam = true, .reverse = true};
    require(reverse_frame(true).requested() == (light_intent::left | light_intent::right),
        "high beams did not activate reverse lighting");
    inputs = {.hazard = true, .low_beam = false, .high_beam = false, .parking = true, .reverse = true};
    require(reverse_frame(true).requested() == 0, "parking lights activated reverse in headlights mode");
    inputs = {.hazard = true, .low_beam = true, .reverse = true};
    diagnostics.publish(log, reverse_frame(true));
    expect("waiting", false, false);
    inputs = {.hazard = true, .low_beam = true, .high_beam = false, .reverse = true};
    require(reverse_frame(false).requested() == 0, "disabled reverse activation turned lights on");
    inputs = {.low_beam = true, .high_beam = false, .reverse = true};
    require(reverse_frame(true, false).requested() == 0, "reverse activation remained on while paused");
    inputs = {.hazard = true, .parking = true, .reverse = true};
    require(reverse_frame(true, true, Mode::parking).requested() == (light_intent::left | light_intent::right),
        "parking lights did not activate reverse independently of indicator mode");
    inputs = {.hazard = true, .low_beam = true, .high_beam = false, .parking = false, .reverse = true};
    require(reverse_frame(true, true, Mode::parking).requested() == 0,
        "headlights activated reverse in parking mode");
    inputs = {.hazard = true, .low_beam = true, .high_beam = false, .reverse = true};
    require(reverse_frame(true, true, Mode::parking).requested() == 0, "missing parking input activated reverse");
    inputs = left_on_low;
    inputs.parking = false;
    inputs.reverse = true;
    require(reverse_frame(true, true, Mode::parking).requested() == light_intent::left,
        "reverse mode suppressed an independent indicator request");
    inputs = left_on_low;
    inputs.reverse = false;
    require(reverse_frame(true).requested() == light_intent::left, "reverse off suppressed the indicator");
    inputs = left_on_low;
    require(reverse_frame(true).requested() == light_intent::left, "missing reverse input suppressed the indicator");
    inputs = {};
    require(reverse_frame(true).requested() == 0, "missing reverse input reused the previous frame");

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

    light_intent::SteeringSettings settings{.enabled = true};
    unsigned steering_state = 0;
    const auto steer = [&](float angle, float speed, bool driving = true) {
        inputs = left_on_low;
        inputs.left = false;
        inputs.steering = angle;
        inputs.speed = speed;
        return telemetry::finish_frame(driving, inputs, Mode::headlights, settings, steering_state);
    };
    require(steer(0.149F, 0).requested() == 0, "steering activated below the on threshold");
    require(steer(0.15F, 40.0F / 3.6F).requested() == light_intent::left,
        "steering did not activate at the on and speed thresholds");
    require(steer(0.05F, 0).requested() == light_intent::left, "steering turned off at the off threshold");
    require(steer(0.049F, 0).requested() == 0, "steering remained active below the off threshold");
    require(steer(-0.15F, -40.0F / 3.6F).requested() == light_intent::right,
        "right steering or reverse speed was incorrect");
    require(steer(-0.1F, -40.1F / 3.6F).requested() == 0, "steering remained active above reverse speed limit");
    require(steer(-0.1F, 0).requested() == 0, "steering state was retained after speeding");
    require(steer(0.15F, 0).requested() == light_intent::left, "left steering did not activate");
    require(steer(-0.15F, 0).requested() == light_intent::right, "steering direction did not switch");
    require(steer(-0.1F, 0, false).requested() == 0, "paused steering was not cleared");
    require(steer(-0.1F, 0).requested() == 0, "paused steering state was retained");
    require(steer(0.15F, 0).requested() == light_intent::left, "steering did not restart");
    inputs = right_on_high;
    inputs.speed = 0.0F;
    const auto missing_steering = telemetry::finish_frame(true, inputs, Mode::headlights, settings, steering_state);
    require(missing_steering.requested() == light_intent::right && missing_steering.steering_ready == false,
        "missing steering did not clear steering state while preserving indicator");
    require(steer(0.1F, 0).requested() == 0, "missing steering retained hysteresis state");
    require(steer(0.15F, std::numeric_limits<float>::quiet_NaN()).requested() == 0,
        "invalid speed activated steering");
    require(steer(1.1F, 0).requested() == 0, "out-of-range steering activated");
    inputs = right_on_high;
    inputs.speed = 0.0F;
    inputs.steering = 0.15F;
    require(telemetry::finish_frame(true, inputs, Mode::headlights, settings, steering_state).requested()
        == (light_intent::left | light_intent::right), "steering and indicator requests were not combined");
    inputs = left_on_low;
    inputs.hazard = true;
    inputs.speed = 0.0F;
    inputs.steering = 0.15F;
    require(telemetry::finish_frame(true, inputs, Mode::headlights, settings, steering_state).requested() == 0,
        "hazard did not clear steering");
    require(steer(0.1F, 0).requested() == 0, "hazard retained steering state");
    settings.on_percent = 30;
    settings.off_percent = 10;
    settings.max_speed_kmh = 20;
    require(steer(-0.29F, 0).requested() == 0 && steer(-0.3F, 0).requested() == light_intent::right
        && steer(-0.1F, 0).requested() == light_intent::right && steer(-0.099F, 0).requested() == 0,
        "custom steering thresholds were not applied");
    require(steer(0.3F, 21.0F / 3.6F).requested() == 0, "custom speed threshold was not applied");
    settings.off_percent = 0;
    require(steer(0.3F, 0).requested() == light_intent::left && steer(0.0F, 0).requested() == 0,
        "zero off threshold did not clear at neutral");
    settings.enabled = false;
    require(steer(1.0F, 0).requested() == 0, "disabled steering activated");

    settings = {.enabled = true, .mode = Mode::parking};
    auto turn = right_on_high;
    turn.speed = 0.0F;
    turn.steering = 0.15F;
    const auto turn_frame = [&](Mode mode = Mode::headlights) {
        inputs = turn;
        return telemetry::finish_frame(true, inputs, mode, settings, steering_state);
    };
    const auto no_parking = turn_frame();
    require(no_parking.requested() == light_intent::right && no_parking.steering_ready == false,
        "missing parking light input did not inhibit steering alone");
    turn.parking = true;
    require(turn_frame().requested() == (light_intent::left | light_intent::right),
        "independent steering and indicator modes did not combine");
    turn.high_beam.reset();
    diagnostics.publish(log, turn_frame());
    expect("active", true, false);
    turn.parking = false;
    require(turn_frame().requested() == 0, "turning parking lights off did not clear the steering request");
    turn.parking = true;
    turn.steering = 0.1F;
    require(turn_frame().requested() == 0, "turning the lights back on restored a stale steering request");

    settings.mode = Mode::headlights;
    turn.high_beam = false;
    turn.steering = 0.15F;
    require(turn_frame(Mode::parking).requested() == light_intent::right,
        "parking lights alone activated steering in headlights mode");
    turn.high_beam = true;
    turn.parking.reset();
    require(turn_frame(Mode::parking).requested() == light_intent::left,
        "high beams did not activate steering independently of the indicator mode");
}
