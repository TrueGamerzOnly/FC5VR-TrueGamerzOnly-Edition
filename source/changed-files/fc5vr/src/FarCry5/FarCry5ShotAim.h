#pragma once
// shotaim (personal build v22): the shots on the dot. Pure code, tested by personal-build\shotaimtest.cpp.
#include <algorithm>
#include <cmath>
#include <glm/glm.hpp>

namespace fc5::shotaim
{
    // The barrel ray's hit used for the shots' convergence. The dot and the scope leave hits under 2 m out (the ray can meet the held gun);
    // the shots did not. With the eye near the shots' line such a hit is left out (converging far instead misses a really near target by no more than
    // the eye's distance from the line); away from it (from the hip) it counts once it has lasted 150 ms after a farther one.
    struct NearHit
    {
        double far_t{ -10.0 }, near_t{ -10.0 };
        bool   near_on{ false };
        float  use(float hit, float eye_off_m, double now)   // -1: a miss
        {
            if (!(hit > 0.5f)) return hit;
            if (hit >= 2.0f) { far_t = now; near_on = false; return hit; }
            if (eye_off_m < 0.12f) return -1.0f;
            if (!near_on) { near_on = true; near_t = now; }
            return now - far_t > 1.0 || now - near_t >= 0.15 ? hit : -1.0f;
        }
    };

    // The barrel turned on by its own turn: a send reaches the game's camera some updates after it is made.
    struct Lead
    {
        glm::vec3 was{ 0.0f }, vel{ 0.0f };
        int       at{ -1 };
        void note(const glm::vec3& dir, int frame, int per_update)
        {
            if (at < 0 || frame < at || frame - at > 8 * per_update) { was = dir; at = frame; vel = glm::vec3{ 0.0f }; return; }
            if (frame - at < per_update) return;
            const glm::vec3 d = (dir - was) * (float(per_update) / float(frame - at));
            vel = glm::length(d) < 0.087f ? 0.5f * vel + 0.5f * d : glm::vec3{ 0.0f };   // over 5 deg in an update: a snap turn, not the hand
            was = dir;
            at  = frame;
        }
        glm::vec3 ahead(const glm::vec3& want, float updates) const
        {
            const float v = glm::length(vel), still = 0.0026f;   // 0.15 deg per update: tremor, no lead
            if (!(updates > 0.0f) || v <= still) return want;
            const float a = std::min(v * updates, 0.052f) * (v - still) / v;   // at most 3 deg
            return glm::normalize(want + vel / v * a);
        }
    };

    // May the shot leave? next_err: the barrel now against where the game's aim will be at its next update (only the sends that have landed by then),
    // deg; not the aim with every send still on its way counted as done, which let shots out before a swing had arrived.
    inline float gate(float barrel_speed) { return std::clamp(barrel_speed, 0.15f, 0.35f); }
    inline bool  open(float next_err, float landing_deg, float barrel_speed, long long held_ms, int wait_ms)
    {
        const float raw = next_err;
        next_err += 0.6f * std::max(0.0f, landing_deg - 1.5f);   // a big send not landed yet may turn the game less than reckoned
        if (next_err < gate(barrel_speed)) return true;
        if (wait_ms <= 0) return false;
        // v43: the longer the press waits, the wider the gate, more for a gun on the move (shots waited up to 0.65 s in a fight, log 25 Dec).
        const float k = std::clamp((float(held_ms) - 40.0f) / 100.0f, 0.0f, 1.0f);
        if (next_err < gate(barrel_speed) + k * (0.25f + std::min(barrel_speed, 1.0f))) return true;
        return (held_ms >= 200 && next_err < 1.5f + barrel_speed) || (held_ms >= wait_ms && next_err < 5.0f) || (held_ms >= wait_ms && raw < 1.5f + 0.5f * std::min(barrel_speed, 5.0f)) ||
               (held_ms >= 400 && raw < 5.0f);   // (a gun whipped round)
    }

    // How much of a new reading of the mouse scale is taken: much more from a large send that shows the scale is well off (the game slows its turning at times).
    inline float scale_blend(float now, float seen, int counts) { return std::abs(counts) >= 40 && std::abs(seen / now - 1.0f) > 0.25f ? 0.6f : 0.2f; }

    // v44: the mouse scale's readings. One odd reading (the game's own animation turning the camera) no longer moves it far: the large step only once two
    // in a row agree. usual: its long-run middle, for a mount to start from (a mount was stuck with 7 times the real one, log 25 Dec 14:29:09).
    struct Scale
    {
        float prev{ -1.0f }, usual{ -1.0f };
        int   n{ 0 };   // readings on foot: the first 40 move usual faster (v52: a bad first one was kept too long)
        float take(float now, float per, int counts, bool foot)
        {
            float k = scale_blend(now, per, counts);
            if (k > 0.2f && !(prev > 0.0f && std::abs(per / prev - 1.0f) < 0.3f)) k = 0.05f;
            prev = per;
            if (foot) {
                const float st = n < 40 ? 1.10f : 1.01f;
                usual = usual < 0.0f ? per : usual * (per > usual ? st : 1.0f / st);
                ++n;
            }
            return (1.0f - k) * now + k * per;
        }
    };

    // v43, fireprep: when the game's aim waits on the barrel though the finger is off the trigger: 5 s after the last press while the gun is not
    // lowered (off_look: barrel against where the head looks, deg), and while the gun is held up to look along.
    struct Prep
    {
        static constexpr float kHot = 60.0f, kIn = 12.0f, kOut = 18.0f;
        double shot{ -100.0 };
        bool   up{ false }, hot{ false };
        bool   step(double t, bool trigger, float off_look)
        {
            if (trigger) shot = t;
            hot = t - shot < 5.0 && off_look < kHot;
            up  = off_look < (up ? kOut : kIn);
            return hot || up;
        }
    };

    // v43: a quick tap is a shot too: the trigger let go before the game's aim was there still counts, for 0.4 s from the press at most.
    struct Tap
    {
        double start{ -100.0 }, open_t{ -100.0 };
        bool   on{ false }, fired{ false }, kept{ false };
        bool   step(double t, bool want, bool finger, bool blocked, bool open)   // want: the trigger as it would be sent; true: hold it
        {
            kept = false;
            if (want) {
                if (!on) { on = true; fired = false; start = t; }
                if (open && !fired) { fired = true; open_t = t; }
                return true;
            }
            if (!on) return false;
            if (finger || blocked || t - start > 0.6) { on = false; return false; }
            if (open && !fired) { fired = true; open_t = t; }
            if (fired ? t - open_t < 0.05 : t - start < 0.4) { kept = true; return true; }   // (0.05 s: the game sees the press)
            on = false;
            return false;
        }
    };
}