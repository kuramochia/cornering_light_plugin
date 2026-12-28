#pragma once

#include <algorithm>
#include <array>
#include <limits>
#include <optional>

namespace flare_color {

inline constexpr float candela_to_linear = 0.00031830987F;

constexpr bool valid_candela(double candela)
{
    return candela >= 0 && candela <= std::numeric_limits<float>::max()
        && (candela == 0 || static_cast<float>(candela * candela_to_linear) > 0);
}

inline std::optional<std::array<float, 3>> with_candela(const std::array<float, 3>& original, float candela)
{
    if (candela == 0) {
        return std::array{0.0F, 0.0F, 0.0F};
    }
    // ゲームと同じ輝度係数で RGB の比率を保ち、色を変えずに強度だけ指定する。
    const double luminance = original[0] * 0.2126729 + original[1] * 0.7151522 + original[2] * 0.0721750;
    if (!(luminance > 0) || std::ranges::any_of(original, [](float value) { return value < 0; })) {
        return std::nullopt;
    }
    const double scale = (static_cast<double>(candela) * candela_to_linear) / luminance;
    return std::array{static_cast<float>(original[0] * scale), static_cast<float>(original[1] * scale),
        static_cast<float>(original[2] * scale)};
}

} // namespace flare_color
