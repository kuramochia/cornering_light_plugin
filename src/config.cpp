#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#include "config.h"

namespace config {

Settings read_ini(const std::filesystem::path& path)
{
    using light_intent::Mode;

    if (!path.is_absolute()) {
        return {};
    }
    const auto attributes = GetFileAttributesW(path.c_str());
    if (attributes == INVALID_FILE_ATTRIBUTES) {
        const auto error = GetLastError();
        return {Mode::headlights, error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND
            ? Status::missing : Status::invalid};
    }
    if (attributes & FILE_ATTRIBUTE_DIRECTORY) {
        return {};
    }

    // INI の数値は 0 / 1 のみ受け付け、それ以外は既定値を使い不正として通知する。
    const auto mode = GetPrivateProfileIntW(L"lighting", L"mode", 0, path.c_str());
    const auto logging = GetPrivateProfileIntW(L"lighting", L"logging", 1, path.c_str());
    return {
        .mode = mode == 1 ? Mode::parking : Mode::headlights,
        .status = mode <= 1 ? Status::loaded : Status::invalid,
        .logging = logging != 0,
        .invalid_logging = logging > 1,
    };
}

const Settings& at_startup(const std::filesystem::path& path)
{
    // 同一プロセス内では初回の設定を保持し、再初期化時にも読み直さない。
    static const Settings settings = read_ini(path);
    return settings;
}

} // namespace config
