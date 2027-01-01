#include "core/Time.hpp"

namespace Qorvexa {

void Time::Reset() noexcept
{
    const auto now = Clock::now();

    start_time_ = now;
    previous_frame_time_ = now;
    fps_sample_time_ = now;

    delta_time_ = 0.0f;
    frames_per_second_ = 0.0f;
    total_time_ = 0.0;

    frame_count_ = 0;
    fps_sample_frames_ = 0;
}

void Time::Update() noexcept
{
    const auto now = Clock::now();

    const std::chrono::duration<float> frame_elapsed =
        now - previous_frame_time_;
    const std::chrono::duration<double> total_elapsed =
        now - start_time_;
    const std::chrono::duration<float> fps_elapsed =
        now - fps_sample_time_;

    delta_time_ = frame_elapsed.count();
    total_time_ = total_elapsed.count();
    previous_frame_time_ = now;

    ++frame_count_;
    ++fps_sample_frames_;

    if (fps_elapsed.count() >= 1.0f) {
        frames_per_second_ =
            static_cast<float>(fps_sample_frames_) / fps_elapsed.count();

        fps_sample_frames_ = 0;
        fps_sample_time_ = now;
    }
}

float Time::GetDeltaTime() const noexcept
{
    return delta_time_;
}

double Time::GetTotalTime() const noexcept
{
    return total_time_;
}

float Time::GetFramesPerSecond() const noexcept
{
    return frames_per_second_;
}

std::uint64_t Time::GetFrameCount() const noexcept
{
    return frame_count_;
}

}
