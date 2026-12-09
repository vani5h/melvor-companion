#pragma once
#include "detection.hpp"
#include "audio.hpp"
#include <chrono>
#include <optional>

namespace companion {
class HiddenWindow {
public:
    HiddenWindow() = default;
    HiddenWindow(const HiddenWindow&) = delete;
    HiddenWindow& operator=(const HiddenWindow&) = delete;
    ~HiddenWindow() { restore(); }

    bool owns_window() const noexcept;
    std::optional<std::chrono::seconds> hidden_duration() const noexcept;
    bool hide(const WindowInfo& target);
    bool recover_previous_hide(const WindowInfo& target);
    bool restore() noexcept;
    void refresh_audio() noexcept;
    // Caps the hidden game's resident RAM; returns a Windows error code on failure.
    std::optional<DWORD> limit_memory(size_t megabytes) noexcept;
    void release_memory_limit() noexcept;
    void refresh_memory_limit() noexcept; // lifts the cap if the window was shown by other means

private:
    struct WorkingSet { SIZE_T min, max; };
    std::optional<WorkingSet> original_; // limits to restore; set only while we hold a cap
    HWND window_{};
    DWORD pid_{};
    HiddenAudio audio_;
    std::chrono::steady_clock::time_point hidden_since_{};
};
}
