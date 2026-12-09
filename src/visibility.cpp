#include "visibility.hpp"
#include <algorithm>
#include <memory>
#include <psapi.h>
#include <system_error>
#include <utility>

namespace companion {
namespace {
constexpr wchar_t marker[] = L"MelvorCompanion.HiddenWindow.29C100B9";

using ProcessHandle = std::unique_ptr<void, decltype(&CloseHandle)>;
ProcessHandle open_for_quota(DWORD pid)
{
    return {OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION | PROCESS_SET_QUOTA, FALSE, pid), CloseHandle};
}
// A new process starts with these soft limits (50 and 345 pages of 4 KiB).
constexpr SIZE_T default_min = 50 * 4096, default_max = 345 * 4096;

// Back to ordinary soft limits: neither bound is enforced.
bool lift_limit(HANDLE process, SIZE_T min, SIZE_T max) noexcept
{
    return SetProcessWorkingSetSizeEx(process, min, max,
                                      QUOTA_LIMITS_HARDWS_MIN_DISABLE | QUOTA_LIMITS_HARDWS_MAX_DISABLE) != FALSE;
}

bool matches_target(const WindowInfo& target)
{
    DWORD pid{};
    wchar_t name[256]{};
    return GetWindowThreadProcessId(target.handle, &pid) && pid == target.pid &&
        !GetWindow(target.handle, GW_OWNER) && GetClassNameW(target.handle, name, 256) &&
        target.window_class == name && std::filesystem::equivalent(process_image(pid), target.image);
}
}
bool HiddenWindow::owns_window() const noexcept
{
    DWORD pid{};
    return window_ && GetWindowThreadProcessId(window_, &pid) && pid == pid_
        && GetPropW(window_, marker) == this;
}

std::optional<std::chrono::seconds> HiddenWindow::hidden_duration() const noexcept
{
    if (!owns_window() || IsWindowVisible(window_)) return std::nullopt;
    return std::chrono::duration_cast<std::chrono::seconds>(std::chrono::steady_clock::now() - hidden_since_);
}
void HiddenWindow::refresh_audio() noexcept {
    if (owns_window() && !IsWindowVisible(window_)) audio_.mute(pid_);
    else audio_.restore();
}

std::optional<DWORD> HiddenWindow::limit_memory(size_t megabytes) noexcept
{
    if (!owns_window() || IsWindowVisible(window_)) return std::nullopt;
    const auto process = open_for_quota(pid_);
    if (!process) return GetLastError();
    SIZE_T min{}, max{};
    DWORD flags{};
    if (!GetProcessWorkingSetSizeEx(process.get(), &min, &max, &flags)) return GetLastError();
    // A hard maximum we did not set in this run was left by a companion that died.
    if (!original_) original_ = (flags & QUOTA_LIMITS_HARDWS_MAX_ENABLE) ? WorkingSet{default_min, default_max} : WorkingSet{min, max};
    if (!owns_window() || IsWindowVisible(window_)) return std::nullopt;
    // Hard maximum: Windows evicts the least recently used pages itself, so no timer is needed.
    const SIZE_T maximum = megabytes * 1024 * 1024;
    const SIZE_T minimum = (std::min)(maximum / 2, SIZE_T{20} * 1024 * 1024); // the minimum may not exceed the maximum
    return SetProcessWorkingSetSizeEx(process.get(), minimum, maximum,
                                      QUOTA_LIMITS_HARDWS_MIN_DISABLE | QUOTA_LIMITS_HARDWS_MAX_ENABLE)
        ? ERROR_SUCCESS : GetLastError();
}

void HiddenWindow::release_memory_limit() noexcept
{
    const auto original = std::exchange(original_, std::nullopt);
    if (!original || !owns_window()) return; // the process may be gone and its ID reused
    if (const auto process = open_for_quota(pid_)) lift_limit(process.get(), original->min, original->max);
}

void HiddenWindow::refresh_memory_limit() noexcept
{
    if (original_ && owns_window() && IsWindowVisible(window_)) release_memory_limit();
}

bool HiddenWindow::hide(const WindowInfo& target)
{
    if (owns_window()) return window_ == target.handle && !IsWindowVisible(window_);
    audio_.restore();
    original_.reset(); // limits remembered from an earlier game process mean nothing for this one
    HWND window = target.handle;
    if (!IsWindowVisible(window) || !matches_target(target)) return false;
    if (!SetPropW(window, marker, this))
        throw std::system_error(GetLastError(), std::system_category(), "SetPropW");
    window_ = window;
    pid_ = target.pid;
    ShowWindow(window, SW_HIDE);
    if (owns_window() && !IsWindowVisible(window)) {
        hidden_since_ = std::chrono::steady_clock::now();
        audio_.mute(pid_);
        return true;
    }
    if (owns_window()) RemovePropW(window, marker);
    window_ = nullptr;
    return false;
}

bool HiddenWindow::recover_previous_hide(const WindowInfo& target)
{
    if (owns_window() || !GetPropW(target.handle, marker) || !matches_target(target)) return false;
    // the old value belongs to the dead process: never dereference it
    if (!SetPropW(target.handle, marker, this)) return false;
    window_ = target.handle;
    pid_ = target.pid;
    hidden_since_ = std::chrono::steady_clock::now();
    // a companion that died while the game was capped leaves the cap on the game
    if (const auto process = open_for_quota(pid_)) {
        SIZE_T min{}, max{};
        DWORD flags{};
        if (GetProcessWorkingSetSizeEx(process.get(), &min, &max, &flags) && (flags & QUOTA_LIMITS_HARDWS_MAX_ENABLE))
            lift_limit(process.get(), default_min, default_max);
    }
    return restore();
}

bool HiddenWindow::restore() noexcept
{
    release_memory_limit(); // before showing, so the game can reload what it needs freely
    if (owns_window()) {
        // behind the user's current window
        if (!IsWindowVisible(window_) &&
            (!SetWindowPos(window_, HWND_BOTTOM, 0, 0, 0, 0,
                           SWP_SHOWWINDOW | SWP_NOACTIVATE | SWP_NOMOVE | SWP_NOSIZE)
             || !IsWindowVisible(window_))) return false;
        RemovePropW(window_, marker);
    }
    window_ = nullptr;
    audio_.restore();
    return true;
}
}
