#include <scssdk_telemetry.h>
#include <eurotrucks2/scssdk_eut2.h>

#include <cstdio>
#include <cstdlib>
#include <algorithm>
#include <string>
#include <string_view>
#include <vector>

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
