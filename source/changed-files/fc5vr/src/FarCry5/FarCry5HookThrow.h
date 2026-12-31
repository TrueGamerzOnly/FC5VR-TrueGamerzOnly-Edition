#pragma once
// hookthrow (personal build, user 25 Dec 2026): the grappling hook thrown by hand. The game shows a marker on each anchor (its CFCXGrappleIndicator); with one shown and looked at, a free
// hand's grip closed, swung toward it and let go holds the game's grapple button (pad X: held from the ground, a press in the air) until the rope has caught, 1.3 s at most.
// Rope to rope: hanging by one hand, the other reaches out to the side and closes on the hook; thrown, the button is held on the rope: the game's own transfer to
// the next rope. Until a hand holds the new one, open hands do not let go. No hook in the air: the game does not catch there.
// The game picks the anchor and throws, as with the button. The gesture has no game in it (PC test, hookthrowtest.cpp).
#include <algorithm>
#include <cmath>
#include <string>
#include <glm/glm.hpp>

namespace fc5::hookthrow
{
    inline float deg(const glm::vec3& a, const glm::vec3& b)
    {
        const float l = glm::length(a) * glm::length(b);
        return l > 1e-6f ? glm::degrees(std::acos(std::clamp(glm::dot(a, b) / l, -1.0f, 1.0f))) : 180.0f;
    }
    // A hand's last places (tracking space, m).
    struct Path
    {
        static constexpr int kN = 64;
        double t[kN]{}; glm::vec3 p[kN]{}; int n = 0, at = 0;
        void clear() { n = at = 0; }
        void add(double now, const glm::vec3& q)
        {
            if (n) { const int l = (at + kN - 1) % kN; if (now - t[l] < 0.003 || p[l] == q) return; }   // (a pose read twice)
            t[at] = now; p[at] = q; at = (at + 1) % kN; n = std::min(n + 1, kN);
        }
        // The fastest stretch (25 to 70 ms long) of the last 200 ms: people slow down before the grip opens.
        glm::vec3 swing(double now) const
        {
            glm::vec3 best{ 0.0f };
            for (int i = 0; i < n; ++i) {
                const int a = (at + kN - n + i) % kN;
                if (now - t[a] > 0.2) continue;
                for (int j = i + 1; j < n; ++j) {
                    const int    b = (at + kN - n + j) % kN;
                    const double d = t[b] - t[a];
                    if (d < 0.025 || d > 0.07) continue;
                    const glm::vec3 v = (p[b] - p[a]) / float(d);
                    if (glm::length(v) > glm::length(best)) best = v;
                }
            }
            return best;
        }
    };

    struct In
    {
        double    t{ 0.0 };
        bool      allowed{ false };               // on foot or in the air, motion controls, a marker can be used
        bool      caught{ false };                // on the rope
        bool      grip[2]{}, free[2]{}, tracked[2]{};   // 0 right, 1 left; free: that hand holds nothing and its grip is nobody's
        glm::vec3 pos[2]{};                       // tracking space
        bool      marker{ false };                // the marker nearest to where the head looks ...
        glm::vec3 to{ 0.0f }, look{ 0.0f, 0.0f, -1.0f };   // ... its direction and the look, tracking space
        glm::vec3 hook{ 0.0f };                   // hookrope: the swung hook's speed, tracking space
        bool      holds{ false };                 // a hand holds the rope
        bool      claim[2]{};                     // rope to rope: this grip took the hook while hanging (Claim)
        bool      air{ false };                   // falling: no hook there
        float     dist{ 0.0f };                   // m to the marker
        glm::vec3 anchor{ 0.0f }; bool anchor_ok{ false };   // where the rope hangs from (world)
    };
    // Rope to rope: which hand's grip is the hook's and not the rope's. Only the hand that is not on the rope, held out to the side of the one that is, with a marker looked at.
    struct Claim
    {
        static constexpr float kOut = 0.45f, kLook = 25.0f;   // m, level, from the hand on the rope (climbing hands stay within 0.35 m); deg
        bool was[2]{}, mine[2]{};
        bool step(int h, bool on, bool grip, bool other_holds, const glm::vec3& me, const glm::vec3& other, bool marker, float look_off)
        {
            const bool press = grip && !was[h];
            was[h] = grip;
            if (!grip) { const bool r = mine[h]; mine[h] = false; return r; }   // (still the hook's in the poll it opens: that is the throw)
            if (press) mine[h] = on && other_holds && marker && look_off < kLook && std::hypot(me.x - other.x, me.z - other.z) >= kOut;
            return mine[h];
        }
    };
    struct Out
    {
        bool  press{ false };                     // the game's grapple button
        bool  keep{ false };                      // rope to rope: thrown, no hand on the new rope yet: open hands do not let go
        bool  from_rope{ false };                 // the throw that ended (or began) was from a rope
        bool  ready[2]{}, thrown[2]{};            // this poll: a fist closed on the hook; let go in a throw
        int   ended{ 0 };                         // this poll: 1 caught, 2 gave up
        bool  let_go{ false };                    // this poll: a free hand let go (the figures below, for the log)
        float speed{ 0.0f }, off{ 0.0f }, look_off{ 0.0f }, hook{ 0.0f }, hook_off{ 180.0f };
        int   tick{ -1 };                         // hookrope: the swung hook went through its lowest point: this hand
    };
    struct Throw
    {
        static constexpr float  kLook = 25.0f, kLookKeep = 45.0f;   // deg: the marker this near the look to take the hook; at the throw (between, look where you like)
        static constexpr float  kSwing = 1.5f, kOff = 70.0f;        // m/s at least; the swing this near the marker's direction
        static constexpr float  kHook = 4.0f, kHookOff = 50.0f;     // or the swung hook itself: m/s, deg
        static constexpr double kHold = 1.3, kAgain = 0.5;          // s: the button at most; not again before
        Path   path[2];
        bool   was[2]{}, have[2]{}, mine[2]{};    // the grip; closed on the hook; closed as a free hand
        double until{ -1.0 }, last{ -10.0 }, t0{ 0.0 };
        // Rope to rope: 1 the button on the rope, 2 off it, on the way to the next.
        static constexpr double kWay = 8.0;       // s at most (its throw from the ground takes up to 7)
        bool      keep = false;
        int       ph = 0;
        double    pt = 0.0;
        glm::vec3 from{ 0.0f }; bool from_ok = false;
        void      phase(int k, double t) { ph = k; pt = t; }
        bool   holding() const { return have[0] || have[1]; }
        bool   pressing(double t) const { return t < until; }

        Out step(const In& in)
        {
            Out o{};
            if (ph) {
                const bool other = in.caught && from_ok && in.anchor_ok && glm::length(in.anchor - from) > 3.0f;   // hangs from another place
                const double d = in.t - pt;
                int end = 0;
                if (!in.allowed) end = 2;
                else if (other) end = 1;
                else if (ph == 1) {
                    if (!in.caught) phase(2, in.t);
                    else if (d >= kWay) end = 2;    // (nothing came of it; the button itself only kHold)
                } else if (in.caught) end = 1;
                else if (d >= kWay) end = 2;
                if (end) { o.ended = end; o.from_rope = true; ph = 0; until = -1.0; }
            } else if (until > 0.0 && (in.caught || in.t >= until || !in.allowed)) {
                o.ended = in.caught ? 1 : 2;
                until   = -1.0;
            }
            if (keep && !ph && (in.holds || !in.caught || o.ended == 2)) keep = false;   // a hand on the rope again
            const float la = deg(in.to, in.look);
            for (int h = 0; h < 2; ++h) {
                if (in.tracked[h]) path[h].add(in.t, in.pos[h]);
                else path[h].clear();
                const bool grip = in.grip[h], can = in.allowed && !in.air && (!in.caught || in.claim[h]) && in.free[h] && in.tracked[h];
                if (grip && !was[h]) mine[h] = can;
                if (!can) mine[h] = have[h] = false;
                if (grip && mine[h] && !have[h] && in.marker && la < kLook && until < 0.0) {   // also a fist closed before looking up
                    have[h]    = true;
                    o.ready[h] = true;
                }
                if (!grip && was[h] && mine[h]) {
                    const glm::vec3 v = path[h].swing(in.t);
                    o.let_go   = true;
                    o.speed    = glm::length(v);
                    o.off      = in.marker ? deg(v, in.to) : 180.0f;
                    o.look_off = in.marker ? la : 180.0f;
                    o.hook     = glm::length(in.hook);
                    o.hook_off = in.marker ? deg(in.hook, in.to) : 180.0f;
                    if (have[h] && in.marker && la <= kLookKeep && ((o.speed >= kSwing && o.off <= kOff) || (o.hook >= kHook && o.hook_off <= kHookOff)) && in.t - last > kAgain) {
                        o.thrown[h] = true;
                        t0 = last = in.t;
                        until     = in.t + kHold;
                        if (in.caught) {
                            from    = in.anchor;
                            from_ok = in.anchor_ok;
                            o.from_rope = true;
                            until   = in.t + 2.0 * kWay + 1.0;   // (the phases end it)
                            keep    = true;
                            phase(1, in.t);
                        }
                    }
                }
                if (!grip) mine[h] = have[h] = false;
                was[h] = grip;
            }
            o.press = ph ? ph == 1 && in.t - pt < kHold : in.t < until;
            o.keep  = keep;
            return o;
        }
    };

    // ---- the game's side (FarCry5HookThrow.cpp)
    bool on();                                    // hookthrow on|off (saved, default on)
    bool marker_shown();                          // a marker near the look: an empty hand's grip is the hook's
    void set_on(bool v);
    bool look_aim();                              // the game's aim follows the head now: a fist on the hook, or the button held (any thread)
    bool world_dir(const glm::vec3& d, glm::vec3& out);   // v54: a direction in tracking space, in the world
    void note_view(const glm::vec3& cam, const glm::mat3& to_world);   // render thread: the game camera, tracking space -> world
    // hookrope: what the drawing needs of the pad's side, and what it tells back.
    struct View
    {
        bool      hold[2]{};                      // this hand has the hook (0 right, 1 left)
        int       throws{ 0 }, hand{ 0 };         // so many throws so far; the last one's hand
        glm::vec3 to{ 0.0f };                     // its marker (world)
    };
    View view();
    bool holds(int h);                            // for the fingers: that hand is round the rope
    bool rope_on();                               // hookrope on|off (saved, default on)
    void set_rope(bool v);
    void note_swing(const glm::vec3& v, bool low);   // render thread: the hook's speed (world); low: it just went through its lowest point, fast
    struct Hands { bool allowed{ false }, caught{ false }, holds{ false }, claim[2]{}, air{ false }, anchor_ok{ false }, grip[2]{}, free[2]{}, tracked[2]{}; glm::vec3 anchor{ 0.0f }; glm::vec3 pos[2]{}, look{ 0.0f, 0.0f, -1.0f }; };
    Out  poll(const Hands& in);                   // every pad poll
    bool claim(int h, bool hanging, bool grip, bool other_holds, const glm::vec3& me, const glm::vec3& other);   // rope to rope: this hand's grip is the hook's (before the rope takes it)
}