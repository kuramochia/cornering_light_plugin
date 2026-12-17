#pragma once

#include <algorithm>
#include <cstdint>

namespace fade {

class Channel {
public:
    void pause(std::uint64_t now_ms)
    {
        advance(now_ms);
        paused_ = true;
    }

    void resume(std::uint64_t now_ms)
    {
        last_ms_ = now_ms;
        paused_ = false;
    }

    float update(bool requested, std::uint64_t now_ms, double seconds)
    {
        advance(now_ms);
        if (requested) {
            on_ = true;
            fading_ = false;
            elapsed_ms_ = 0;
            return 1.0F;
        }
        if (on_) {
            on_ = false;
            fading_ = seconds > 0;
            elapsed_ms_ = 0;
            last_ms_ = now_ms;
        }
        if (!fading_ || seconds <= 0) {
            fading_ = false;
            return 0.0F;
        }
        const double remaining = 1.0 - (elapsed_ms_ / 1000.0) / seconds;
        if (remaining <= 0) {
            fading_ = false;
            return 0.0F;
        }
        return static_cast<float>(std::min(remaining, 1.0));
    }

    bool fading() const { return fading_; }

private:
    void advance(std::uint64_t now_ms)
    {
        if (!paused_ && fading_ && now_ms >= last_ms_) {
            elapsed_ms_ += static_cast<double>(now_ms - last_ms_);
        }
        last_ms_ = now_ms;
    }

    std::uint64_t last_ms_ = 0;
    double elapsed_ms_ = 0;
    bool on_ = false;
    bool fading_ = false;
    bool paused_ = true;
};

} // namespace fade
