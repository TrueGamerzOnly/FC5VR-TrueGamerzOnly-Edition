#pragma once
// suitarms (personal build v44): the wingsuit flown with the arms, as a plane's wings. The game counts the wingsuit and the parachute opened from it as the
// same vehicle and player state (log 25 Dec): the canopy being drawn, and the button pressed last (A the chute, the left stick's click the suit), tell them apart.
#include <algorithm>
#include <atomic>
#include <cmath>

namespace fc5::suit
{
    inline std::atomic<bool> g_on{ true };      // suitarms on|off (saved)
    inline std::atomic<bool> g_flip{ false };   // suitflip on|off (saved): arms low climbs, arms high dives

    struct Kind   // (PC test.)
    {
        int    last{ 0 };   // 1 A, 2 the stick's click
        double t0{ -100.0 }, seen{ -100.0 };
        bool   step(double t, bool flying, bool canopy, bool a, bool click)   // true: the parachute
        {
            if (a) { last = 1; t0 = t; }
            else if (click) { last = 2; t0 = t; }
            if (!flying) return false;
            if (canopy) seen = t;
            if (last == 2 && t - t0 < 1.5) return false;   // (the canopy folding away)
            return t - seen < 0.4 || (last == 1 && t - t0 < 4.0);
        }
    };

    inline std::atomic<float>  g_sink{ 0.0f }, g_ahead{ 0.0f };   // v45: the camera's own speed, m/s: down, level
    inline std::atomic<double> g_speed_t{ -100.0 };

    struct Speed   // from the camera's places, over 0.15 s (the game moves it every other frame). (PC test.)
    {
        double t0{ -100.0 };
        float  x{}, y{}, z{}, sink{}, ahead{};
        bool   step(double t, float cx, float cy, float cz)   // z up; true: a new speed
        {
            const double dt = t - t0;
            if (dt >= 0.0 && dt < 0.15) return false;
            const float  f = float(dt), dx = cx - x, dy = cy - y, dz = cz - z;
            const bool   ok = dt > 0.0 && dt < 0.6 && dx * dx + dy * dy + dz * dz < 900.0f * f * f * 9.0f;   // (under 90 m/s: not a jump of the camera)
            t0 = t; x = cx; y = cy; z = cz;
            if (!ok) return false;
            sink  = -dz / f;
            ahead = std::hypot(dx, dy) / f;
            return true;
        }
    };

    // v45: arms level hold a glide: the stick pulled back (0..0.8) as the path gets steeper than about 25 deg; nothing while too slow to pull up.
    inline float glide_pull(float sink, float ahead)
    {
        if (!std::isfinite(sink + ahead) || sink <= 0.0f) return 0.0f;
        const float slope = sink / std::max(ahead, 1.0f);
        return std::clamp((slope - 0.45f) / 0.55f, 0.0f, 0.8f) * std::clamp((ahead - 5.0f) / 4.0f, 0.0f, 1.0f);
    }

    // v45: a thumbstick already pushed when the wings catch (the run off the edge) doesn't count until let go once.
    struct Thumb   // (PC test.)
    {
        bool was_on{ false }, free{ false };
        bool step(bool on, float mag)   // true: the thumbstick steers
        {
            if (!on) { was_on = false; return true; }
            if (!was_on) { was_on = true; free = false; }
            if (mag < 0.25f) free = true;
            return free && mag > 0.45f;
        }
    };

    // v46: both hands behind the back dive like arms down. The headset may not see them there: a hand lost from sight keeps its last place from the head,
    // and one lost low and behind counts as behind the back however wide. (PC test.)
    struct Back
    {
        float x[2]{}, y[2]{}, z[2]{};   // from the head, stage axes: the last good places
        bool  have[2]{};
        // on: the controller is switched on; valid: it has a place; seen: the headset tracks it. h*: stage places, d*: the head's. f: level ahead of the head.
        float step(const bool* on, const bool* valid, const bool* seen, float* hx, float* hy, float* hz, float dx, float dy, float dz, float fx, float fz)   // 0..1
        {
            for (int h = 0; h < 2; ++h) {
                if (!on[h]) { have[h] = false; continue; }
                if (valid[h]) { x[h] = hx[h] - dx; y[h] = hy[h] - dy; z[h] = hz[h] - dz; have[h] = true; }
                else if (have[h]) { hx[h] = dx + x[h]; hy[h] = dy + y[h]; hz[h] = dz + z[h]; }
            }
            if (!have[0] || !have[1]) return 0.0f;
            const float narrow = std::clamp((0.62f - std::hypot(x[0] - x[1], z[0] - z[1])) / 0.12f, 0.0f, 1.0f);
            float       b = 1.0f;
            for (int h = 0; h < 2; ++h) {
                const float behind = std::clamp((-(x[h] * fx + z[h] * fz) - 0.08f) / 0.10f, 0.0f, 1.0f), low = std::clamp((-0.30f - y[h]) / 0.10f, 0.0f, 1.0f);
                const bool  lost   = !(valid[h] && seen[h]) && y[h] < -0.42f;
                b = std::min(b, behind * low * (lost ? 1.0f : narrow));
            }
            return std::isfinite(b) ? b : 0.0f;
        }
    };

    struct Arms   // hands 0 right, 1 left; y up; x, z level. (PC test.)
    {
        static constexpr float kOpen = 0.90f, kShut = 0.45f, kShoulder = 0.25f;                 // m
        static constexpr float kRoll0 = 0.10f, kRoll1 = 0.65f;                                  // rad: 6 to 37 deg of tilt
        static constexpr float kLow0 = -0.25f, kLow1 = -0.55f, kHigh0 = 0.12f, kHigh1 = 0.37f;   // m from the shoulders: dive, climb
        bool   on{ false }, caught{ false };
        float  x{ 0.0f }, y{ 0.0f };
        double was{ -1.0 }, good{ -1.0 }, back_t{ -1.0 };
        void   step(double t, bool fly, const bool* tracked, const float* hx, const float* hy, const float* hz, float head, float pull = 0.0f, float back = 0.0f)   // pull: glide_pull; back: Back
        {
            caught = false;
            const float dt = was < 0.0 ? 0.0f : float(std::clamp(t - was, 0.0, 0.1));
            was = t;
            const float span = std::hypot(hx[0] - hx[1], hz[0] - hz[1]);
            const bool  ok   = fly && tracked[0] && tracked[1] && std::isfinite(head + span + hy[0] + hy[1]);
            if (ok) good = t;
            else if (on && fly && t - good < 0.25) return;   // v46: a moment without a controller
            if (back < 0.5f) back_t = t;
            const bool behind = back >= 0.5f && t - back_t > 0.15;   // v46
            if (!ok || (span < kShut && back <= 0.0f)) on = false;
            else if (!on && (span > kOpen || behind)) on = caught = true;
            float wx = 0.0f, wy = 0.0f;
            if (on) {
                const float roll = std::atan2(hy[1] - hy[0], span), m = 0.5f * (hy[0] + hy[1]) - (head - kShoulder);   // roll + : the right hand lower
                wx = std::copysign(std::clamp((std::abs(roll) - kRoll0) / (kRoll1 - kRoll0), 0.0f, 1.0f), roll);
                wy = m < kLow0 ? std::min(1.0f, (m - kLow0) / (kLow1 - kLow0)) : m > kHigh0 ? -std::min(1.0f, (m - kHigh0) / (kHigh1 - kHigh0)) : 0.0f;   // + dive
                wx *= 1.0f - back;   // v46
                wy = std::max(wy, wy + (1.0f - wy) * back);
                wy = wy > 0.0f ? wy - pull * (1.0f - wy) : std::min(wy, -pull);   // v45
            }
            const float k = 1.0f - std::exp(-dt / 0.10f);
            x += (wx - x) * k;
            y += (wy - y) * k;
            if (!ok) x = y = 0.0f;
        }
    };
}