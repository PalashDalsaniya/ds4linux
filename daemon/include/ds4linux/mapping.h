#pragma once
// ds4linux::daemon — Profile mapping: deadzones and button remaps applied to
// the normalised controller state before it reaches the virtual output.

#include "ds4linux/virtual_device.h"

#include <ds4linux/profile.h>

#include <array>
#include <chrono>
#include <cstdint>

namespace ds4linux::daemon {

/// Pressed state of every DS4 button, indexed by DS4Button (D-pad included).
using ButtonSet = std::array<bool, kDS4ButtonCount>;
[[nodiscard]] ButtonSet pressed_buttons(const DS4InputState& s);

/// Tracks the controller's roll: its tilt about the axis pointing away from
/// the player, in degrees, positive with the right side down.  The tilt comes
/// from the accelerometer (gravity), smoothed adaptively: strongly at rest,
/// barely while turning (One Euro filter).  Feed it every motion frame.
class RollTracker {
public:
    /// Update from the state's IMU fields; `now` times the frame when the
    /// state carries no sensor clock.  Returns the new roll.
    double update(const DS4InputState& s, std::chrono::steady_clock::time_point now);

    [[nodiscard]] double degrees() const noexcept { return valid_ ? roll_ : 0.0; }
    void reset() noexcept { valid_ = false; }

private:
    bool          valid_ = false;
    double        roll_  = 0.0;
    double        speed_ = 0.0;   // smoothed tilt speed, deg/s
    bool          had_sensor_time_ = false;
    std::uint32_t last_sensor_us_  = 0;
    std::chrono::steady_clock::time_point last_time_{};
};

/// Apply a profile's deadzones, gyro steering and button remaps to a raw
/// controller state.  `roll_deg` is the controller's roll (see RollTracker),
/// used when the profile's gyro steering is on.
[[nodiscard]] DS4InputState apply_profile(const DS4InputState& raw, const Profile& p,
                                          double roll_deg = 0.0);

/// Scale a rumble motor value (0–255) by the profile's rumble strength.
[[nodiscard]] std::uint8_t scale_rumble(int value, double strength);

} // namespace ds4linux::daemon
