#pragma once
// heavyhands (personal build v55, user 27 Dec 2026: "i need a motion for heavy attacks ... heavy enemies, and breaking destroyable walls, its hold the attack button").
// A melee weapon drawn back over the shoulder and kept there a moment (a buzz: ready), then swung forward: the game's attack button is held, whatever the
// swing meets (meleehit only presses at a person, and briefly). heavyearly: held from the buzz on and let go in the swing, for a game that strikes as the
// button is let go. Pure code (PC test: personal-build\heavytest.cpp).
#include "FarCry5HandActs2.h"

#include <atomic>
#include <chrono>

namespace fc5::heavy
{
    using acts::V3;
    using acts::dot;
    using acts::len;

    struct Swing
    {
        static constexpr double kHeld = 0.5, kDwell = 0.35, kLate = 1.0, kEarlyTail = 0.05, kCharge = 0.65, kCancelX = 0.15, kCancel = 0.22, kLongest = 6.0, kGap = 0.4, kDrawn = 0.85, kSlow = 0.25;
        double t_was{ -10.0 }, held_t{ -1.0 }, still_t{ -1.0 }, ready_t{ -10.0 }, zone_t{ -10.0 }, until{ -10.0 }, fired_t{ -10.0 }, cancel_t{ -10.0 };
        V3     p{};
        bool   ready{ false };
        int    fast{ 0 };
        bool   left{ false };                                // v63: the hand has been away from the shoulder since the weapon was taken
        float  top_v{ 0.0f }, top_f{ 0.0f };                 // the fastest since it was ready, for the log
        struct Out { bool x{ false }, press{ false }, readied{ false }, began{ false }, lost{ false }; float v{ 0.0f }, ahead{ 0.0f }, drop{ 0.0f }, top_v{ 0.0f }, top_f{ 0.0f }; const char* why{ "" }; };
        static bool back(float ahead, float drop) { return ahead < 0.16f && drop < 0.24f && drop > -0.60f; }   // by or over the shoulder, over the head
        // w: the weapon hand; melee: a melee weapon is in it; blocked: the other trigger (the throw's aim) and the like.
        Out step(const acts2::In& in, int w, bool melee, bool blocked, bool early, double hold_s)
        {
            Out          r;
            const double dt = in.t - t_was;
            const auto&  h  = in.h[w];
            if (dt >= 0.0 && dt < 0.004) { r.press = pressing(in.t, early); r.x = in.t - cancel_t < kCancelX; return r; }   // the pad is polled by two callers
            const V3 q = h.pos - in.head, d = q - p;
            // v57: the pad is polled more often than the controllers get a new place: a repeat is no hand at rest (it broke off every swing).
            if (dt >= 0.0 && dt < 0.2 && len(d) < 1e-5f && in.ok && melee && !blocked && h.tracked) { r.press = pressing(in.t, early); r.x = in.t - cancel_t < kCancelX; return r; }
            t_was = in.t;
            p          = q;
            if (!in.ok || !melee || blocked || !h.tracked) {
                r.lost = ready; r.top_v = top_v; r.top_f = top_f; r.why = !in.ok ? "not playing" : !melee ? "no melee weapon in the hand" : blocked ? "the other trigger" : "not tracked";
                if (ready && early && in.ok) cancel_t = in.t;
                ready = left = false; held_t = still_t = -1.0; fast = 0; until = -10.0;
                if (!in.ok) cancel_t = -10.0;
                r.press = pressing(in.t, early); r.x = in.t - cancel_t < kCancelX;
                return r;
            }
            if (held_t < 0.0) held_t = in.t;
            const bool  good = dt < kSlow;   // v63: 0.1 threw the swing away when the pictures came over 100 ms apart
            const float v    = good ? len(d) / float(dt) : 0.0f, f = good ? dot(d, in.fwd) / float(dt) : 0.0f;
            r.v = v; r.ahead = in.ahead(w); r.drop = in.drop(w);
            const bool zone = back(r.ahead, r.drop);
            if (zone) zone_t = in.t;
            left = left || !zone;
            if (!zone || v > 0.8f) still_t = -1.0;
            else if (still_t < 0.0) still_t = in.t;
            if (!ready && zone && still_t >= 0.0 && in.t - still_t > kDwell && in.t - held_t > (left ? kHeld : kDrawn) && in.t > until + kGap) { ready = r.readied = true; ready_t = in.t; top_v = top_f = 0.0f; fast = 0; }
            if (ready) {
                if (v < 20.0f) { top_v = std::max(top_v, v); top_f = std::max(top_f, f); }
                r.top_v = top_v; r.top_f = top_f;
                fast = v > 1.8f && v < 20.0f && f > 0.5f ? fast + 1 : 0;
                const bool one = dt >= 0.03 && v > 2.5f && v < 20.0f && f > 1.2f && len(d) > 0.12f;   // v63: few pictures a second: one long step is the swing
                if (fast >= 2 || one) {
                    ready = false; fast = 0; fired_t = in.t;
                    until   = early ? std::max(in.t + kEarlyTail, ready_t + kCharge) : in.t + hold_s;   // (v58: charged first, then let go: that is the blow)
                    r.began = true;
                } else if (in.t - zone_t > kLate || (early && in.t - ready_t > kLongest)) {
                    ready = false; r.lost = true; r.why = in.t - zone_t > kLate ? "too slow" : "held too long";
                    if (early) cancel_t = in.t;   // the game's cancel (X) before the button goes: let go alone it would strike
                }
            }
            r.press = pressing(in.t, early);
            r.x     = in.t - cancel_t < kCancelX;
            return r;
        }
        bool pressing(double t, bool early) const { return t < until || t - cancel_t < kCancel || (early && ready); }
    };

    // meleethrowbutton (v56): a melee weapon let go in a swing is thrown only with the other hand's trigger held (the game's own aim for it); without it the
    // same swing is a heavy attack. The trigger may be let go a moment before the grip.
    inline std::atomic<bool>    g_throw_need{ true };
    inline std::atomic<int64_t> g_throw_ms{ -1000000 };
    inline int64_t ms_now() { return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count(); }
    inline void    note_throw() { g_throw_ms = ms_now(); }
    inline bool    throw_ok(int late_ms) { return !g_throw_need.load() || ms_now() - g_throw_ms.load() <= late_ms; }

    // ---- the game's side (FarCry5HandActs2.cpp)
    void  note_held(bool melee);       // render thread: a melee weapon is in the hand
    bool  held();
    bool  on();
    bool  early();
    float hold_s();
    void  set_press(bool press);       // pad thread
    inline std::atomic<int64_t> g_swing_ms{ -1000000 };   // when the last swing began: from then on the aim stays where it is, or on the body met
    inline void note_swing() { g_swing_ms = ms_now(); }
    inline bool swinging() { return ms_now() - g_swing_ms.load() < 1000; }
    bool  press();                     // held now
    bool  busy();                      // now or in the last 0.4 s: meleehit's own short press waits
}
