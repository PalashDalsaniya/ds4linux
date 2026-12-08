// ds4linux::daemon — Profile mapping implementation

#include "ds4linux/mapping.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>

namespace ds4linux::daemon {

// ── Deadzones ────────────────────────────────────────────────────────────────
// Stick bytes are 0..255 with 0x80 at rest.  They are normalised to -1..1
// (128 steps below centre, 127 above) so the centre maps back to exactly 0x80.

static double stick_to_unit(std::uint8_t v) {
    return v >= 0x80 ? (v - 0x80) / 127.0 : (v - 0x80) / 128.0;
}

static std::uint8_t unit_to_stick(double f) {
    f = std::clamp(f, -1.0, 1.0);
    const long v = 0x80 + std::lround(f >= 0 ? f * 127.0 : f * 128.0);
    return static_cast<std::uint8_t>(std::clamp(v, 0L, 255L));
}

/// Rescale a magnitude through a deadzone.  Below `inner` → 0; from inner to
/// outer → 0..1 linearly; at or beyond outer → at least 1 (values past full
/// deflection, e.g. stick corners, are kept).  inner=0, outer=1 is identity.
static double rescale(double m, const DeadzoneParams& dz) {
    if (m <= dz.inner) return 0.0;
    if (m >= dz.outer) return std::max(1.0, m);
    return (m - dz.inner) / (dz.outer - dz.inner);
}

static void apply_stick_deadzone(std::uint8_t& x, std::uint8_t& y, const DeadzoneParams& dz) {
    if (dz.type == DeadzoneType::None) return;
    double fx = stick_to_unit(x), fy = stick_to_unit(y);

    if (dz.type == DeadzoneType::Circular) {
        const double m = std::hypot(fx, fy);
        if (m <= 0.0) return;
        const double k = rescale(m, dz) / m;
        fx *= k;
        fy *= k;
    } else {
        fx = std::copysign(rescale(std::fabs(fx), dz), fx);
        fy = std::copysign(rescale(std::fabs(fy), dz), fy);
    }
    x = unit_to_stick(fx);
    y = unit_to_stick(fy);
}

static void apply_trigger_deadzone(std::uint8_t& t, const DeadzoneParams& dz) {
    if (dz.type == DeadzoneType::None) return;
    const double f = std::min(1.0, rescale(t / 255.0, dz));
    t = static_cast<std::uint8_t>(std::lround(f * 255.0));
}

// ── Gyro steering ────────────────────────────────────────────────────────────

// One Euro filter (Casiez et al. 2012) on the accelerometer's tilt: heavy
// smoothing while the controller is held still, almost none while it turns,
// so it neither jitters at rest nor lags a fast swing.  The gyro isn't used:
// with the controller pitched toward the player a steering turn spreads over
// several gyro axes, and reading one of them lagged by up to seconds.
static constexpr double kRollMinCutoff   = 1.0;   // Hz, at rest
static constexpr double kRollBeta        = 0.05;  // cutoff increase per deg/s
static constexpr double kRollSpeedCutoff = 1.0;   // Hz, for the speed estimate
// A longer gap between motion frames restarts from the raw tilt.
static constexpr double kRollMaxGap = 0.25;  // s

/// Smoothing factor of a first-order low-pass at `cutoff` Hz for a step `dt`.
static double lowpass_alpha(double cutoff, double dt) {
    const double tau = 1.0 / (2.0 * std::numbers::pi * cutoff);
    return dt / (dt + tau);
}

double RollTracker::update(const DS4InputState& s, std::chrono::steady_clock::time_point now) {
    double dt = 0.0;
    if (s.has_sensor_time && had_sensor_time_) {
        dt = static_cast<std::uint32_t>(s.sensor_time_us - last_sensor_us_) * 1e-6;
    } else if (last_time_ != std::chrono::steady_clock::time_point{}) {
        dt = std::chrono::duration<double>(now - last_time_).count();
    }
    had_sensor_time_ = s.has_sensor_time;
    last_sensor_us_  = s.sensor_time_us;
    last_time_       = now;

    const double ax = s.accel_x, ay = s.accel_y, az = s.accel_z;
    if (ax == 0 && ay == 0 && az == 0) {   // no motion data
        valid_ = false;
        return 0.0;
    }
    // Roll from gravity, independent of how far the controller is pitched.
    // Accel X goes positive when the left side dips, so negate it for
    // "positive = right side down" (checked on hardware).
    const double accel_roll = -std::atan2(ax, std::hypot(ay, az)) * 180.0 / std::numbers::pi;

    if (!valid_ || dt > kRollMaxGap) {
        roll_  = accel_roll;
        speed_ = 0.0;
        valid_ = true;
    } else if (dt > 0) {
        speed_ += lowpass_alpha(kRollSpeedCutoff, dt) * ((accel_roll - roll_) / dt - speed_);
        const double cutoff = kRollMinCutoff + kRollBeta * std::fabs(speed_);
        roll_ += lowpass_alpha(cutoff, dt) * (accel_roll - roll_);
    }
    return roll_;
}

/// Stick deflection (-1..1) for a roll angle under the steering settings.
static double roll_to_unit(double roll_deg, const GyroSteeringParams& g) {
    const double m = std::fabs(roll_deg);
    if (m <= g.deadzone || g.max_angle <= g.deadzone) return 0.0;
    const double f = std::min(1.0, (m - g.deadzone) / (g.max_angle - g.deadzone));
    return std::copysign(f, roll_deg) * (g.invert ? -1.0 : 1.0);
}

// ── Button remapping ─────────────────────────────────────────────────────────

static bool& at(ButtonSet& s, DS4Button b) { return s[static_cast<std::size_t>(b)]; }

ButtonSet pressed_buttons(const DS4InputState& s) {
    ButtonSet b{};
    at(b, DS4Button::Cross)    = s.cross;
    at(b, DS4Button::Circle)   = s.circle;
    at(b, DS4Button::Square)   = s.square;
    at(b, DS4Button::Triangle) = s.triangle;
    at(b, DS4Button::L1)       = s.l1;
    at(b, DS4Button::R1)       = s.r1;
    at(b, DS4Button::L2)       = s.l2_btn;
    at(b, DS4Button::R2)       = s.r2_btn;
    at(b, DS4Button::Share)    = s.share;
    at(b, DS4Button::Options)  = s.options;
    at(b, DS4Button::L3)       = s.l3;
    at(b, DS4Button::R3)       = s.r3;
    at(b, DS4Button::PS)       = s.ps;
    at(b, DS4Button::Touchpad) = s.touchpad;
    at(b, DS4Button::DpadUp)    = s.hat_y < 0;
    at(b, DS4Button::DpadDown)  = s.hat_y > 0;
    at(b, DS4Button::DpadLeft)  = s.hat_x < 0;
    at(b, DS4Button::DpadRight) = s.hat_x > 0;
    return b;
}

static void write_buttons(DS4InputState& s, ButtonSet& b) {
    s.cross    = at(b, DS4Button::Cross);
    s.circle   = at(b, DS4Button::Circle);
    s.square   = at(b, DS4Button::Square);
    s.triangle = at(b, DS4Button::Triangle);
    s.l1       = at(b, DS4Button::L1);
    s.r1       = at(b, DS4Button::R1);
    s.l2_btn   = at(b, DS4Button::L2);
    s.r2_btn   = at(b, DS4Button::R2);
    s.share    = at(b, DS4Button::Share);
    s.options  = at(b, DS4Button::Options);
    s.l3       = at(b, DS4Button::L3);
    s.r3       = at(b, DS4Button::R3);
    s.ps       = at(b, DS4Button::PS);
    s.touchpad = at(b, DS4Button::Touchpad);
    s.hat_x = int{at(b, DS4Button::DpadRight)} - int{at(b, DS4Button::DpadLeft)};
    s.hat_y = int{at(b, DS4Button::DpadDown)}  - int{at(b, DS4Button::DpadUp)};
}

static void apply_button_map(DS4InputState& s, const ButtonMap& map) {
    if (map.empty()) return;

    const ButtonSet in = pressed_buttons(s);
    ButtonSet out{};
    auto target_of = [&](DS4Button b) {
        auto it = map.find(b);
        return it != map.end() ? it->second : b;
    };

    // Analog triggers follow their button: an L2/R2 that stays L2/R2 keeps
    // its analog value; a button mapped onto L2/R2 drives it fully.
    std::uint8_t l2 = 0, r2 = 0;
    for (std::size_t i = 0; i < kDS4ButtonCount; ++i) {
        const auto src = static_cast<DS4Button>(i);
        const auto dst = target_of(src);
        if (dst == DS4Button::None) continue;
        if (in[i]) at(out, dst) = true;

        const std::uint8_t level =
            src == DS4Button::L2 ? s.l2 : src == DS4Button::R2 ? s.r2
                                        : (in[i] ? 255 : 0);
        if (dst == DS4Button::L2) l2 = std::max(l2, level);
        if (dst == DS4Button::R2) r2 = std::max(r2, level);
    }
    write_buttons(s, out);
    s.l2 = l2;
    s.r2 = r2;
}

// ── Public API ───────────────────────────────────────────────────────────────

DS4InputState apply_profile(const DS4InputState& raw, const Profile& p, double roll_deg) {
    DS4InputState s = raw;
    apply_stick_deadzone(s.lx, s.ly, p.left_stick_dz);
    if (p.gyro_steering.enabled) {
        // Added to the physical stick so the thumb can still correct
        s.lx = unit_to_stick(stick_to_unit(s.lx) + roll_to_unit(roll_deg, p.gyro_steering));
    }
    apply_stick_deadzone(s.rx, s.ry, p.right_stick_dz);
    apply_trigger_deadzone(s.l2, p.left_trigger_dz);
    apply_trigger_deadzone(s.r2, p.right_trigger_dz);
    apply_button_map(s, p.button_map);
    return s;
}

std::uint8_t scale_rumble(int value, double strength) {
    const double v = std::clamp(value, 0, 255) * std::clamp(strength, 0.0, 1.0);
    return static_cast<std::uint8_t>(std::lround(v));
}

} // namespace ds4linux::daemon
