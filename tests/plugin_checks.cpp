#include <scssdk_telemetry.h>
#include <eurotrucks2/scssdk_eut2.h>

#include <cstdio>
#include <cstdlib>
#include <algorithm>
#include <cmath>
#include <string>
#include <string_view>
#include <vector>

#include "../src/fade.h"
#include "../src/flare_color.h"
#include "../src/flare_marker.h"
#include "../src/game_builds.h"
#include "../src/light_intent.h"
#include "../src/player_light_control.h"

namespace {

struct LogEntry {
    scs_log_type_t type;
    std::string message;
};

std::vector<LogEntry> logged;
bool registered = false;

SCSAPI_VOID log(scs_log_type_t type, scs_string_t message)
{
    logged.push_back({type, message});
    std::puts(message);
}

SCSAPI_RESULT register_event(scs_event_t, scs_telemetry_event_callback_t, scs_context_t)
{
    registered = true;
    return SCS_RESULT_ok;
}

void require(bool condition, const char* message)
{
    if (!condition) {
        std::fprintf(stderr, "%s\n", message);
        std::exit(EXIT_FAILURE);
    }
}

} // namespace

int main(int argc, char** argv)
{
    const auto white = flare_color::with_candela({0.764F, 0.764F, 0.764F}, 7200);
    require(white && std::abs((*white)[0] - 2.291831F) < 0.00001F
            && (*white)[0] == (*white)[1] && (*white)[0] == (*white)[2],
        "7200 cd did not give the expected white diffuse intensity");
    const std::array tinted{1.0F, 0.5F, 0.25F};
    const auto scaled = flare_color::with_candela(tinted, 7200);
    require(scaled && std::abs((*scaled)[0] - 3.895732F) < 0.00001F
            && (*scaled)[1] == (*scaled)[0] * 0.5F && (*scaled)[2] == (*scaled)[0] * 0.25F,
        "candela override rejected a tinted flare or changed the RGB ratio");
    const std::array black{0.0F, 0.0F, 0.0F};
    require(flare_color::with_candela(tinted, 0) == black && !flare_color::with_candela(black, 7200),
        "zero override or colorless-source handling was incorrect");

    fade::Channel left_fade, right_fade;
    left_fade.resume(100);
    right_fade.resume(100);
    require(left_fade.update(true, 100, 5) == 1 && right_fade.update(true, 100, 5) == 1,
        "fade channels did not turn on");
    require(left_fade.update(false, 200, 5) == 1 && left_fade.update(false, 2700, 5) == 0.5F
            && right_fade.update(true, 2700, 5) == 1,
        "fade was not linear or independent");
    left_fade.pause(2700);
    left_fade.resume(12700);
    require(left_fade.update(false, 12700, 5) == 0.5F && left_fade.update(false, 15199, 5) > 0
            && left_fade.update(false, 15200, 5) == 0 && !left_fade.fading(),
        "pause advanced the fade or its duration was incorrect");
    require(left_fade.update(true, 16000, 5) == 1 && left_fade.update(false, 16100, 5) == 1
            && left_fade.update(false, 18600, 5) == 0.5F && left_fade.update(true, 18600, 5) == 1
            && left_fade.update(false, 18700, 5) == 1 && left_fade.update(false, 23700, 5) == 0,
        "reactivation did not restore brightness and restart the next fade");
    require(right_fade.update(false, 2701, 0) == 0 && !right_fade.fading(), "zero delay was not immediate");
    require(right_fade.update(true, 3000, 0.5) == 1 && right_fade.update(false, 3100, 0.5) == 1
            && right_fade.update(false, 3350, 0.5) == 0.5F && right_fade.update(false, 3600, 0.5) == 0,
        "fractional fade duration was not respected");
    fade::Channel long_fade;
    long_fade.resume(0);
    require(long_fade.update(true, 0, 1000000000) == 1
            && long_fade.update(false, 0, 1000000000) == 1
            && long_fade.update(false, 500000000000ULL, 1000000000) == 0.5F
            && long_fade.update(false, 1000000000000ULL, 1000000000) == 0,
        "large fade duration overflowed or was not linear");

    const auto& supported = game_builds::profiles[0];
    require(flare_marker::side(flare_marker::left, 0x2000, supported.flare_type_mask) == 1, "left marker not identified");
    require(flare_marker::side(flare_marker::right, 0x2000, supported.flare_type_mask) == 2, "right marker not identified");
    require(flare_marker::side(flare_marker::left, 0x40, supported.flare_type_mask) == 0, "wrong light type was accepted");
    require(flare_marker::side(flare_marker::left + 1, 0x2000, supported.flare_type_mask) == 0, "unrelated marker was accepted");
    require(flare_marker::side(flare_marker::left, 0x40, 0x40) == 1, "profile light type was ignored");

    auto other = supported;
    other.game_id = "ats";
    other.sha256[0] ^= 1;
    const std::array candidates{supported, other};
    require(game_builds::find(candidates, "eut2", supported.sha256) == &candidates[0], "ETS2 profile not selected");
    require(game_builds::find(candidates, "ats", other.sha256) == &candidates[1], "ATS profile not selected");
    require(!game_builds::find(candidates, "ats", supported.sha256), "wrong game ID accepted");
    auto unknown_hash = supported.sha256;
    unknown_hash[1] ^= 1;
    require(!game_builds::find(candidates, "eut2", unknown_hash), "unknown hash accepted");
    require(!game_builds::find(game_builds::profiles, "ats", supported.sha256), "unregistered ATS build accepted");
    const auto& ats = game_builds::profiles[1];
    require(game_builds::find(game_builds::profiles, "ats", ats.sha256) == &ats,
        "registered ATS build not selected");
    require(!game_builds::find(game_builds::profiles, "eut2", ats.sha256), "ATS build accepted as ETS2");
    auto unknown_ats_hash = ats.sha256;
    unknown_ats_hash[1] ^= 1;
    require(!game_builds::find(game_builds::profiles, "ats", unknown_ats_hash), "unknown ATS build accepted");
    constexpr game_builds::Digest removed_build{
        0x05, 0x5e, 0xc5, 0x34, 0x3d, 0x53, 0xbd, 0x42,
        0x7d, 0xe5, 0x4b, 0x06, 0xec, 0xa7, 0x49, 0x37,
        0xf0, 0xd3, 0x48, 0xdb, 0xb0, 0xc5, 0xd7, 0x18,
        0x62, 0xed, 0xdd, 0xcf, 0x45, 0xe2, 0xdb, 0x66};
    require(!game_builds::find(game_builds::profiles, "eut2", removed_build), "ETS2 1.62.3.3 remained supported");

    constexpr std::array<unsigned char, 2> lamp_bytes{1, 2};
    constexpr std::array<unsigned char, 2> phase_bytes{3, 4};
    auto sample = supported;
    sample.image_size = 8;
    sample.lamp_state = {1, lamp_bytes};
    sample.phase_getter = {5, phase_bytes};
    std::array<unsigned char, 8> image{0, 1, 2, 0, 0, 3, 4, 0};
    require(game_builds::matches_image(sample, sample.timestamp, 8, image), "valid fingerprint rejected");
    require(!game_builds::matches_image(sample, sample.timestamp + 1, 8, image), "wrong timestamp accepted");
    require(!game_builds::matches_image(sample, sample.timestamp, 7, image), "wrong image size accepted");
    image[1] ^= 1;
    require(!game_builds::matches_image(sample, sample.timestamp, 8, image), "wrong lamp bytes accepted");
    image[1] ^= 1;
    image[5] ^= 1;
    require(!game_builds::matches_image(sample, sample.timestamp, 8, image), "wrong phase bytes accepted");
    image[5] ^= 1;
    sample.phase_getter.rva = 7;
    require(!game_builds::matches_image(sample, sample.timestamp, 8, image), "out-of-range hook accepted");

    using player_light_control::ReferenceMatch;
    using player_light_control::match_reference;
    require(match_reference(0x10, {0x10, 500}, 750) == ReferenceMatch::matches, "matching fresh references not recognized");
    require(match_reference(0x20, {0x10, 500}, 750) == ReferenceMatch::differs,
        "different references were treated as matching");
    require(match_reference(0x10, {0x10, 500}, 751) == ReferenceMatch::no_fresh_telemetry, "old telemetry was accepted");
    require(match_reference(0x10, {}, 0) == ReferenceMatch::no_fresh_telemetry, "missing telemetry was accepted");
    require(match_reference(0, {0x10, 500}, 500) == ReferenceMatch::no_flare_flags, "missing flare reference was accepted");

    using player_light_control::Command;
    using player_light_control::resolve_lamp_state;
    const unsigned left = flare_marker::side(flare_marker::left, 0x2000, supported.flare_type_mask);
    const unsigned right = flare_marker::side(flare_marker::right, 0x2000, supported.flare_type_mask);
    constexpr light_intent::Inputs left_on_low{
        .electric = true, .left = true, .right = false, .hazard = false, .low_beam = true, .high_beam = false,
    };
    using light_intent::Mode;
    const Command turn_left{{0x10, 500}, light_intent::requested(left_on_low, Mode::headlights)};
    require(player_light_control::command_matches(ReferenceMatch::matches, 0x10, turn_left, 510)
            && !player_light_control::command_matches(ReferenceMatch::no_fresh_telemetry, 0x10, turn_left, 510)
            && !player_light_control::command_matches(ReferenceMatch::differs, 0x10, turn_left, 510)
            && !player_light_control::command_matches(ReferenceMatch::matches, 0x20, turn_left, 510)
            && !player_light_control::command_matches(ReferenceMatch::matches, 0x10, turn_left, 751),
        "fade accepted a stale, missing or different owner");
    require(resolve_lamp_state(false, left, ReferenceMatch::matches, 0x10, turn_left, 510), "owned left lamp remained off");
    require(!resolve_lamp_state(true, right, ReferenceMatch::matches, 0x10, turn_left, 510), "owned right lamp remained on");
    require(!resolve_lamp_state(false, left, ReferenceMatch::differs, 0x20, turn_left, 510), "foreign flare was enabled");
    require(resolve_lamp_state(true, left, ReferenceMatch::differs, 0x20, turn_left, 510), "foreign flare was disabled");
    require(resolve_lamp_state(true, 0, ReferenceMatch::matches, 0x10, turn_left, 510), "stock lamp was disabled");
    require(!resolve_lamp_state(false, left, ReferenceMatch::no_fresh_telemetry, 0x10, turn_left, 510),
        "missing live owner was accepted");
    require(!resolve_lamp_state(false, left, ReferenceMatch::matches, 0x10, turn_left, 751), "stale command was accepted");
    require(!resolve_lamp_state(false, left, ReferenceMatch::matches, 0x20, turn_left, 510),
        "command followed a vehicle change");
    auto inputs = left_on_low;
    inputs.right = true;
    inputs.hazard = true;
    const Command hazard{{0x10, 500}, light_intent::requested(inputs, Mode::headlights)};
    require(!resolve_lamp_state(true, left, ReferenceMatch::matches, 0x10, hazard, 510), "hazard left lamp on");
    inputs = left_on_low;
    inputs.low_beam = false;
    const Command no_headlights{{0x10, 500}, light_intent::requested(inputs, Mode::headlights)};
    require(!resolve_lamp_state(true, left, ReferenceMatch::matches, 0x10, no_headlights, 510),
        "lamp stayed on without headlights");

    scs_telemetry_init_params_v100_t api{};
    api.common.game_id = SCS_GAME_ID_EUT2;
    api.common.log = log;
    api.register_for_event = register_event;
    require(scs_telemetry_init(SCS_TELEMETRY_VERSION_CURRENT, &api) == SCS_RESULT_generic_error,
        "non-ETS2 executable must be rejected");
    require(!registered, "callbacks must not register for an unsupported executable");
    require(std::ranges::any_of(logged, [](const LogEntry& entry) {
        return entry.type == SCS_LOG_TYPE_error && entry.message.find("EXE SHA-256 mismatch") != std::string::npos;
    }), "missing error for unknown executable");
    api.common.game_id = "ats";
    require(scs_telemetry_init(SCS_TELEMETRY_VERSION_CURRENT, &api) == SCS_RESULT_generic_error,
        "unregistered ATS executable must be rejected");
    require(!registered, "callbacks must not register for an unregistered ATS executable");
    if (argc == 2 && std::string_view(argv[1]) == "errors-only") {
        require(std::ranges::all_of(logged, [](const LogEntry& entry) {
            return entry.type == SCS_LOG_TYPE_error;
        }), "the plugin wrote a non-error message with logging=0");
    } else {
        require(std::ranges::any_of(logged, [](const LogEntry& entry) {
            return entry.type == SCS_LOG_TYPE_message && entry.message.find("lighting mode=0") != std::string::npos;
        }), "missing startup message with logging=1");
    }
}
