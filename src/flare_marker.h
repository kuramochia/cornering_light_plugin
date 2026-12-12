#pragma once

#include <bit>
#include <cstdint>

namespace flare_marker {

// MOD の state_change_duration を識別子として使用する。float のビット列を厳密に比較し、
// 近い数値を誤認しないようにする（左 0.1273719、右 0.1273723）。
constexpr std::uint32_t left = std::bit_cast<std::uint32_t>(0.1273719f);
constexpr std::uint32_t right = std::bit_cast<std::uint32_t>(0.1273723f);

constexpr int side(std::uint32_t marker, std::uint32_t mask, std::uint32_t expected_mask)
{
    // 戻り値は対象外 0、左 1、右 2。左右は点灯要求のビットにも対応する。
    if (mask != expected_mask) {
        return 0;
    }
    return marker == left ? 1 : marker == right ? 2 : 0;
}

} // namespace flare_marker
