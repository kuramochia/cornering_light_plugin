#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#include "../src/config.h"

#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <optional>

namespace {

bool matches(const config::Settings& settings, config::Status status, light_intent::Mode mode,
    bool logging = true, bool invalid_logging = false)
{
    return settings.status == status && settings.mode == mode
        && settings.logging == logging && settings.invalid_logging == invalid_logging;
}

bool write_config(const std::filesystem::path& path, std::optional<int> mode, std::optional<int> logging = {})
{
    std::ofstream file(path);
    file << "[lighting]\n";
    if (mode) {
        file << "mode=" << *mode << '\n';
    }
    if (logging) {
        file << "logging=" << *logging << '\n';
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
    if (!write_config(path, 0, 0) || !matches(config::read_ini(path), Status::loaded, Mode::headlights, false)
        || !matches(config::at_startup(path), Status::loaded, Mode::parking, true)) {
        std::fputs("editing the file changed the startup settings, or the edited file was not readable\n", stderr);
        return false;
    }
    if (!write_config(path, std::nullopt) || !matches(config::read_ini(path), Status::loaded, Mode::headlights)) {
        std::fputs("missing settings did not default to headlights and logging=1\n", stderr);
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
    const bool success = verify_startup_settings(file_name);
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
