#pragma once

#include <chrono>
#include <cstdint>

namespace Qorvexa {

class Time final {
public:
    void Reset() noexcept;
    void Update() noexcept;

    [[nodiscard]] float GetDeltaTime() const noexcept;
    [[nodiscard]] double GetTotalTime() const noexcept;
    [[nodiscard]] float GetFramesPerSecond() const noexcept;
    [[nodiscard]] std::uint64_t GetFrameCount() const noexcept;

private:
    using Clock = std::chrono::steady_clock;

    Clock::time_point start_time_{};
    Clock::time_point previous_frame_time_{};
    Clock::time_point fps_sample_time_{};

    float delta_time_ = 0.0f;
    float frames_per_second_ = 0.0f;
    double total_time_ = 0.0;

    std::uint64_t frame_count_ = 0;
    std::uint64_t fps_sample_frames_ = 0;
};

}
