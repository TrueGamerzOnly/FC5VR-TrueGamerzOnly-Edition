#pragma once
// vault (personal build v47, user 26 Dec 2026): climbing over things by hand. A grip closed on top of something solid takes hold of it. Low things (railings, road
// blocks): one hand or two, pushed down (or pulled back past) presses the game's own jump / vault button, pad A. High walls: both hands, pulled down. In the air: both
// hands closed on a ledge. The game itself does the vault. What is under the hands comes from the game's own ray cast (FarCry5GameRay).
// handwalls (v48): a hand drawn where it would be inside something solid stays on its surface.
#include <algorithm>
#include <cmath>
#include <string>

namespace fc5::vault
{
    enum Near { kNone = 0, kLow = 1, kHigh = 2 };
    struct Down { bool any{ false }; float z{ 0.0f }, nz{ 0.0f }; };   // what a ray straight down met

    // The top near a hand. d: the rays, from behind the hand to ahead of it; the first kReachLow of them are close enough for a low thing. (PC test.)
    struct Top
    {
        static constexpr int   kRays = 6, kReachLow = 4;
        static constexpr float kAt[kRays]{ -0.06f, 0.0f, 0.06f, 0.12f, 0.20f, 0.30f };   // m ahead of the hand
        static constexpr float kSpan = 0.32f;                                            // m over and under the hand
        static constexpr float kOver = 0.25f, kUnder = 0.14f;                            // m: the top this far over the hand at most, under it
        static constexpr float kFloor = 0.45f, kLowMax = 1.35f;                          // m over the ground: less is no wall; a low one up to here
        static int find(const Down* d, float hand_z, bool ground, float ground_z, bool air, float& top)
        {
            float best = 1e9f;
            int   kind = kNone;
            for (int i = 0; i < kRays; ++i) {
                if (!d[i].any || !(d[i].nz > 0.5f)) continue;
                const float o = d[i].z - hand_z;
                if (o > kOver || o < -kUnder) continue;
                if (ground && d[i].z - ground_z < kFloor) continue;
                const bool high = air || !ground || d[i].z - ground_z > kLowMax;
                if (!high && i >= kReachLow) continue;
                if (std::abs(o) >= best) continue;
                best = std::abs(o);
                top  = d[i].z;
                kind = high ? kHigh : kLow;
            }
            return kind;
        }
    };

    // The hands' part. (PC test.)
    struct Grab
    {
        static constexpr float  kPush = 0.10f, kBack = 0.18f;    // m: a low one: pushed down, or the hand passed back by the body going over
        static constexpr float  kPull = 0.12f, kPullEach = 0.05f;   // m: a high one: both, on average; each at least
        static constexpr double kEarly = 0.4;                    // s: in the air a fist closed this long before the ledge still catches it
        static constexpr double kCool = 0.8, kPress = 0.15, kAgain = 0.30, kAhead = 0.5;
        struct In
        {
            double t{ 0.0 };
            bool   allowed{ false }, air{ false };
            bool   grip[2]{}, tracked[2]{};       // 0 right, 1 left
            bool   gun[2]{}, busy[2]{};           // a weapon in that hand (its grip stays the weapon's); on the weapon, a magazine...
            float  y[2]{}, ahead[2]{};            // m: height, level ahead of the head
            int    edge[2]{};
        };
        struct Out
        {
            bool take[2]{}, grabbed[2]{};
            bool a{ false }, ahead{ false };      // pad A; the left stick pushed ahead
            int  fired{ 0 };                      // this poll: 1 over a low thing, 2 up a high one, 3 a ledge caught in the air
            bool one_only{ false };               // this poll: a high one pulled with one hand
        };
        bool   was[2]{ true, true }, hold[2]{}, mine[2]{}, said{ false };
        int    kind[2]{};
        float  y0[2]{}, a0[2]{};
        double press_t[2]{ -10.0, -10.0 }, fired_t{ -10.0 };
        int    fired_kind{ 0 };

        Out step(const In& in)
        {
            Out o;
            for (int h = 0; h < 2; ++h) {
                const bool press = in.grip[h] && !was[h];
                was[h] = in.grip[h];
                if (press) press_t[h] = in.t;
                if (!in.grip[h]) hold[h] = mine[h] = false;
                if (!in.allowed || !in.tracked[h]) hold[h] = false;
            }
            for (int h = 0; h < 2; ++h) {
                if (hold[h] || !in.allowed || !in.tracked[h] || !in.grip[h] || !in.edge[h] || in.busy[h]) continue;
                const bool fresh = in.t == press_t[h];
                const bool late  = in.edge[h] == kHigh && (hold[1 - h] || (in.air && in.t - press_t[h] < kEarly));   // the hand with the gun joins the other
                if (!fresh && !late) continue;
                hold[h]      = true;
                mine[h]      = fresh && !in.gun[h];
                o.grabbed[h] = true;
                kind[h]      = in.edge[h];
                y0[h]        = in.y[h];
                a0[h]        = in.ahead[h];
            }
            float down[2]{}, back[2]{};
            for (int h = 0; h < 2; ++h) {
                o.take[h] = mine[h];              // (nobody else's until let go)
                if (!hold[h]) continue;
                y0[h]   = std::max(y0[h], in.y[h]);
                a0[h]   = std::max(a0[h], in.ahead[h]);
                down[h] = y0[h] - in.y[h];
                back[h] = a0[h] - in.ahead[h];
            }
            if (!hold[0] && !hold[1]) said = false;
            if (in.t - fired_t > kCool) {
                int f = 0;
                const bool both = hold[0] && hold[1];
                if (in.air) f = both ? 3 : 0;
                else {
                    for (int h = 0; h < 2; ++h)
                        if (hold[h] && kind[h] == kLow && (down[h] > kPush || back[h] > kBack)) f = 1;
                    if (!f && both && 0.5f * (down[0] + down[1]) > kPull && std::min(down[0], down[1]) > kPullEach) f = 2;
                    for (int h = 0; h < 2; ++h)
                        if (!f && !both && hold[h] && kind[h] == kHigh && down[h] > kPull && !said) said = o.one_only = true;
                }
                if (f) {
                    o.fired = fired_kind = f;
                    fired_t = in.t;
                    for (int h = 0; h < 2; ++h) { y0[h] = in.y[h]; a0[h] = in.ahead[h]; }   // the next one needs a new push
                }
            }
            const double d = in.t - fired_t;
            if (in.allowed && fired_kind) {
                o.a     = d < kPress || (fired_kind > 1 && in.air && d >= kAgain && d < kAgain + kPress);   // (a jump first where the wall is too high from the ground)
                o.ahead = d < kAhead;
            }
            return o;
        }
    };

    // handwalls: how far a hand is moved to stay out of what lies between it and the head. p, n: the surface met; world, m. (PC test.)
    struct Wall
    {
        static constexpr float kPalm = 0.06f, kMost = 0.9f;
        static bool want(bool any, const float* p, const float* n, const float* cam, const float* hand, float* out)
        {
            out[0] = out[1] = out[2] = 0.0f;
            if (!any) return false;
            float l = 0.0f, side = 0.0f, sep = 0.0f;
            for (int i = 0; i < 3; ++i) { l += n[i] * n[i]; side += (cam[i] - p[i]) * n[i]; sep += (hand[i] - p[i]) * n[i]; }
            if (!(l > 0.8f && l < 1.2f) || !std::isfinite(side + sep) || !(side > 0.02f) || sep >= kPalm) return false;   // the head behind it: nothing known
            const float m = std::min(kPalm - sep, kMost);
            for (int i = 0; i < 3; ++i) out[i] = n[i] * m;
            return true;
        }
        float at[3]{};
        void ease(const float* to, float dt)
        {
            const float k = 1.0f - std::exp(-std::clamp(dt, 0.0f, 0.1f) / 0.025f);
            for (int i = 0; i < 3; ++i) { at[i] += (to[i] - at[i]) * k; if (std::abs(at[i]) < 1e-5f) at[i] = 0.0f; }
        }
        float size() const { return std::sqrt(at[0] * at[0] + at[1] * at[1] + at[2] * at[2]); }
    };

    // ---- the game's side (FarCry5Vault.cpp)
    struct Frame                                  // render thread, every motion update; world, z up; 0 right, 1 left
    {
        int   pair{ 0 };                          // the pair of eyes it is drawn for
        bool  on{ false };                        // on foot, playing
        bool  valid[2]{}, gun[2]{}, by_gun[2]{};  // a weapon in that hand; that hand beside the weapon's barrel (a two-handed hold)
        bool  one{ false };                       // both hands on one weapon: moved together
        float cam[3]{}, hand[2][3]{}, fx{ 0.0f }, fy{ 1.0f };   // f: level, where the head looks
    };
    void frame(const Frame& f, float push[2][3]); // push: how far each hand is moved (handwalls)
    struct Pad { bool allowed{ false }; bool grip[2]{}, tracked[2]{}, busy[2]{}; float y[2]{}, ahead[2]{}; };
    Grab::Out poll(const Pad& in);                // every pad poll
    bool      buzz(int h);                        // that hand just met a wall (once)
    bool      by_gun(int h);                      // v54: that hand is beside the barrel of the weapon in the other
    double    since_fired();                      // s since the last vault asked for
    bool      command(const std::string& cmd, const std::string& arg, bool& persist);
    bool      on();
    bool      walls_on();
}
