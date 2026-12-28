#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#include "../src/config.h"

#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <optional>
#include <string_view>

namespace {

bool matches(const config::Settings& settings, config::Status status, light_intent::Mode mode,
    bool logging = true, bool invalid_logging = false)
{
    return settings.status == status && settings.mode == mode
        && settings.logging == logging && settings.invalid_logging == invalid_logging;
}

bool write_config(const std::filesystem::path& path, std::optional<int> mode, std::optional<int> logging = {},
    const char* steering_mode = nullptr)
{
    std::ofstream file(path);
    file << "[lighting]\n";
    if (mode) {
        file << "mode=" << *mode << '\n';
    }
    if (logging) {
        file << "logging=" << *logging << '\n';
    }
    if (steering_mode) {
        file << "[steering]\nmode=" << steering_mode << '\n';
    }
    file.close();
    return static_cast<bool>(file);
}

bool verify_startup_settings(const std::filesystem::path& path)
{
    using config::Status;
    using light_intent::Mode;

    if (!write_config(path, 1, 1) || !matches(config::at_startup(path), Status::loaded, Mode::parking, true)) {
        std::fputs("could not load parking mode with logging=1 at startup\n", stderr);
        return false;
    }
    if (config::at_startup(path).steering.mode != Mode::parking || config::at_startup(path).invalid_steering_mode) {
        std::fputs("missing steering mode did not inherit lighting mode\n", stderr);
        return false;
    }
    if (config::at_startup(path).reverse_mode != Mode::parking || config::at_startup(path).invalid_reverse_mode) {
        std::fputs("missing reverse mode did not inherit lighting mode\n", stderr);
        return false;
    }
    if (!write_config(path, 0, 0) || !matches(config::read_ini(path), Status::loaded, Mode::headlights, false)
        || !matches(config::at_startup(path), Status::loaded, Mode::parking, true)) {
        std::fputs("editing the file changed the startup settings, or the edited file was not readable\n", stderr);
        return false;
    }
    if (!write_config(path, std::nullopt) || !matches(config::read_ini(path), Status::loaded, Mode::headlights)) {
        std::fputs("missing settings did not default to headlights and logging=1\n", stderr);
        return false;
    }
    const auto defaults = config::read_ini(path);
    if (defaults.fade_seconds != 0 || defaults.invalid_fade_seconds) {
        std::fputs("missing fade duration did not default to zero\n", stderr);
        return false;
    }
    if (defaults.brightness_cd || defaults.invalid_brightness_cd) {
        std::fputs("missing brightness_cd did not retain the MOD brightness\n", stderr);
        return false;
    }
    struct BrightnessCase {
        const char* value;
        std::optional<float> expected;
    };
    for (const auto& test : {BrightnessCase{"7200.5", 7200.5F}, {"0", 0.0F}, {"-1", {}}, {"nan", {}},
            {"inf", {}}, {"3.5e38", {}}, {"1e-100", {}}, {"7200 cd", {}}, {"", {}}}) {
        {
            std::ofstream file(path);
            file << "[lighting]\nbrightness_cd=" << test.value << '\n';
        }
        const auto settings = config::read_ini(path);
        if (settings.brightness_cd != test.expected || settings.invalid_brightness_cd == test.expected.has_value()) {
            std::fprintf(stderr, "incorrect brightness_cd handling for '%s'\n", test.value);
            return false;
        }
    }
    for (const auto* value : {"0", "0.5", "1000000000", "-1", "nan", "inf", "1e999", "1e-999", "bad"}) {
        {
            std::ofstream file(path);
            file << "[lighting]\nfade_seconds=" << value << '\n';
        }
        const auto fade = config::read_ini(path);
        const std::string_view input(value);
        const bool valid = input == "0" || input == "0.5" || input == "1000000000";
        const double expected = input == "0.5" ? 0.5 : input == "1000000000" ? 1000000000.0 : 0.0;
        if (fade.invalid_fade_seconds == valid || fade.fade_seconds != expected) {
            std::fputs("fade duration was not validated correctly\n", stderr);
            return false;
        }
    }
    if (defaults.reverse_enabled || defaults.invalid_reverse_enabled) {
        std::fputs("missing reverse setting did not default to disabled\n", stderr);
        return false;
    }
    if (defaults.steering.enabled || defaults.steering.max_speed_kmh != 40
        || defaults.steering.on_percent != 15 || defaults.steering.off_percent != 5
        || defaults.invalid_steering_enabled || defaults.invalid_steering_speed || defaults.invalid_steering_angles) {
        std::fputs("missing steering settings did not use defaults\n", stderr);
        return false;
    }
    if (!write_config(path, 1, -1) || !matches(config::read_ini(path), Status::loaded, Mode::parking, true, true)) {
        std::fputs("invalid logging value did not fall back to logging=1 without changing the lighting mode\n", stderr);
        return false;
    }
    if (!write_config(path, 2) || !matches(config::read_ini(path), Status::invalid, Mode::headlights)) {
        std::fputs("invalid mode did not fall back to headlights\n", stderr);
        return false;
    }
    {
        std::ofstream file(path);
        file << "[steering]\nenabled=1\nmax_speed_kmh=32.5\non_percent=25.5\noff_percent=7.5\n";
    }
    const auto custom = config::read_ini(path);
    if (!custom.steering.enabled || custom.steering.max_speed_kmh != 32.5F
        || custom.steering.on_percent != 25.5F || custom.steering.off_percent != 7.5F
        || custom.invalid_steering_enabled || custom.invalid_steering_speed || custom.invalid_steering_angles) {
        std::fputs("custom steering settings were not loaded\n", stderr);
        return false;
    }
    {
        std::ofstream file(path);
        file << "[steering]\nenabled=2\nmax_speed_kmh=-1\non_percent=5\noff_percent=5\n";
    }
    const auto invalid = config::read_ini(path);
    if (invalid.steering.enabled || invalid.steering.max_speed_kmh != 40
        || invalid.steering.on_percent != 15 || invalid.steering.off_percent != 5
        || !invalid.invalid_steering_enabled || !invalid.invalid_steering_speed || !invalid.invalid_steering_angles) {
        std::fputs("invalid steering settings did not fall back and report errors\n", stderr);
        return false;
    }
    {
        std::ofstream file(path);
        file << "[steering]\nenabled=bad\nmax_speed_kmh=nan\non_percent=101\noff_percent=0\n";
    }
    const auto malformed = config::read_ini(path);
    if (!malformed.invalid_steering_enabled || !malformed.invalid_steering_speed
        || !malformed.invalid_steering_angles) {
        std::fputs("malformed steering settings were not rejected\n", stderr);
        return false;
    }
    for (const auto* value : {"0", "1", "2", "-1", "bad"}) {
        {
            std::ofstream file(path);
            file << "[reverse]\nenabled=" << value << '\n';
        }
        const auto reverse = config::read_ini(path);
        const std::string_view input(value);
        if (reverse.reverse_enabled != (input == "1")
            || reverse.invalid_reverse_enabled != (input != "0" && input != "1")) {
            std::fputs("reverse enabled setting was not validated correctly\n", stderr);
            return false;
        }
    }
    return true;
}

bool verify_steering_mode(const std::filesystem::path& path, int lighting_mode, const char* steering_mode,
    light_intent::Mode expected, bool invalid = false)
{
    if (!write_config(path, lighting_mode, {}, steering_mode)) {
        std::fputs("could not write steering mode test INI\n", stderr);
        return false;
    }
    const auto settings = config::read_ini(path);
    const auto expected_lighting = lighting_mode == 1 ? light_intent::Mode::parking : light_intent::Mode::headlights;
    if (!matches(settings, config::Status::loaded, expected_lighting) || settings.steering.mode != expected
        || settings.invalid_steering_mode != invalid) {
        std::fputs("incorrect steering mode or unexpected change to lighting mode\n", stderr);
        return false;
    }
    return true;
}

bool verify_reverse_mode(const std::filesystem::path& path, int lighting_mode, const char* reverse_mode,
    light_intent::Mode expected, bool invalid = false)
{
    {
        std::ofstream file(path);
        file << "[lighting]\nmode=" << lighting_mode << "\n[reverse]\nenabled=1\nmode=" << reverse_mode << '\n';
        if (!file) {
            std::fputs("could not write reverse mode test INI\n", stderr);
            return false;
        }
    }
    const auto settings = config::read_ini(path);
    const auto expected_lighting = lighting_mode == 1 ? light_intent::Mode::parking : light_intent::Mode::headlights;
    if (!matches(settings, config::Status::loaded, expected_lighting) || !settings.reverse_enabled
        || settings.reverse_mode != expected || settings.invalid_reverse_mode != invalid) {
        std::fputs("incorrect reverse mode or unexpected change to lighting mode\n", stderr);
        return false;
    }
    return true;
}

} // namespace

int wmain(int argc, wchar_t** argv)
{
    using config::Status;
    using light_intent::Mode;
    if (argc != 2 || !matches(config::read_ini(argv[1]), Status::loaded, Mode::headlights)) {
        std::fputs("the shipped INI did not load with headlights mode and logging=1\n", stderr);
        return EXIT_FAILURE;
    }

    wchar_t file_name[MAX_PATH]{};
    if (!GetTempFileNameW(std::filesystem::temp_directory_path().c_str(), L"clp", 0, file_name)) {
        std::fputs("could not create the temporary INI file\n", stderr);
        return EXIT_FAILURE;
    }
    const bool success = verify_startup_settings(file_name)
        && verify_steering_mode(file_name, 0, "1", Mode::parking)
        && verify_steering_mode(file_name, 1, "0", Mode::headlights)
        && verify_steering_mode(file_name, 1, "2", Mode::parking, true)
        && verify_steering_mode(file_name, 1, "bad", Mode::parking, true)
        && verify_reverse_mode(file_name, 0, "1", Mode::parking)
        && verify_reverse_mode(file_name, 1, "0", Mode::headlights)
        && verify_reverse_mode(file_name, 1, "2", Mode::parking, true)
        && verify_reverse_mode(file_name, 0, "bad", Mode::headlights, true);
    if (!DeleteFileW(file_name)) {
        std::fputs("could not clean up the temporary INI file\n", stderr);
        return EXIT_FAILURE;
    }
    if (!matches(config::read_ini(file_name), Status::missing, Mode::headlights)) {
        std::fputs("missing INI did not fall back to headlights and logging=1\n", stderr);
        return EXIT_FAILURE;
    }
    return success ? EXIT_SUCCESS : EXIT_FAILURE;
}
