#pragma once
// handacts (personal build v53, user 27 Dec 2026): more of the game's buttons done with the body. Pure code here (PC test: personal-build\handactstest.cpp);
// the game's side is FarCry5HandActs.cpp.
//   smackhands   while something hurts you (fire, bees): three quick pats with an open hand on your arm or body hold the pad's Y (the user's held B).
//   wraphands    a hand taken round the other forearm twice, as with a bandage: the same button (heal).
//   ziphands     a free hand closed over the head: the pad's A (takes a zipline); let go while riding: A again (lets go of it).
//   bodycrouch   the head well under its standing height: the game crouches; up again: it stands. The view does not go down twice (Lift).
//   cargun       a vehicle with guns of its own: the right trigger shoots them with the hand on the wheel, the gas stays on, no sidearm is drawn.
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <functional>
#include <map>
#include <string>

namespace fc5::acts
{
    struct V3 { float x{ 0.0f }, y{ 0.0f }, z{ 0.0f }; };
    inline V3    operator-(V3 a, V3 b) { return { a.x - b.x, a.y - b.y, a.z - b.z }; }
    inline V3    operator+(V3 a, V3 b) { return { a.x + b.x, a.y + b.y, a.z + b.z }; }
    inline V3    operator*(V3 a, float k) { return { a.x * k, a.y * k, a.z * k }; }
    inline float dot(V3 a, V3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
    inline float len(V3 a) { return std::sqrt(dot(a, a)); }
    inline V3    cross(V3 a, V3 b) { return { a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x }; }

    // Tracking space, metres, y up. 0 right, 1 left. back: from the hand along the forearm to the elbow (length 1).
    struct Hands
    {
        double t{ 0.0 };
        bool   ok{ false };            // on foot, playing
        V3     head{}, pos[2]{}, back[2]{};
        bool   tracked[2]{}, open[2]{}, busy[2]{};   // open: no grip, no trigger; busy: holds a magazine, the gun's front, a scope...
    };

    struct Pats
    {
        static constexpr float  kFast = 0.9f, kStop = 0.45f;     // m/s; a pat ends at this part of its top speed
        static constexpr double kWindow = 1.5, kGap = 0.09, kCool = 1.5;
        static constexpr int    kNeed = 3;
        V3     was[2]{};
        double was_t[2]{ -10.0, -10.0 }, pat_t[kNeed]{ -10.0, -10.0, -10.0 }, fired_t{ -10.0 }, last[2]{ -10.0, -10.0 };
        float  v[2]{}, peak[2]{};
        bool   pat[2]{};                                         // this poll
        static bool on_body(const Hands& in, int h)
        {
            const V3    p = in.pos[h], d = p - in.head;
            const float level = std::hypot(d.x, d.z);
            if (level < 0.30f && d.y < 0.10f && d.y > -0.80f) return true;
            const int o = 1 - h;
            if (!in.tracked[o]) return false;
            const V3    r = p - in.pos[o];
            const float s = std::clamp(dot(r, in.back[o]), 0.0f, 0.35f);
            return len(r - in.back[o] * s) < 0.17f;
        }
        // True once: patted out. hurt: the player lost health a moment ago. burning (v57): the game says so: any quick to and fro of a hand counts, a gun in it or not.
        bool step(const Hands& in, bool hurt, bool burning = false)
        {
            bool fired = false;
            for (int h = 0; h < 2; ++h) {
                pat[h] = false;
                const V3 rel = in.pos[h] - in.head;
                if (!in.ok || !in.tracked[h] || (!burning && (!in.open[h] || in.busy[h])) || in.t - was_t[h] > 0.15) {
                    was[h]   = rel;
                    was_t[h] = in.t;
                    v[h] = peak[h] = 0.0f;
                    continue;
                }
                const double dt = in.t - was_t[h];
                if (dt < 0.008 || (dt < 0.1 && len(rel - was[h]) < 1e-5f)) continue;   // (polled again before the controllers had a new place)
                v[h] += (float(len(rel - was[h]) / dt) - v[h]) * 0.6f;
                was[h]   = rel;
                was_t[h] = in.t;
                peak[h]  = std::max(peak[h], v[h]);
                if (peak[h] > (burning ? 0.6f : kFast) && v[h] < (burning ? 0.6f : kStop) * peak[h]) {
                    peak[h] = v[h];
                    if (!(burning || (hurt && on_body(in, h))) || in.t - last[h] < kGap || in.t - fired_t < kCool) continue;
                    pat[h]  = true;
                    last[h] = in.t;
                    for (int i = 0; i + 1 < kNeed; ++i) pat_t[i] = pat_t[i + 1];
                    pat_t[kNeed - 1] = in.t;
                    if (in.t - pat_t[0] < (burning ? 2.5 : kWindow)) {
                        fired   = true;
                        fired_t = in.t;
                        for (auto& p : pat_t) p = -10.0;
                    }
                }
            }
            return fired;
        }
    };

    // The turning of the hand's own path across the other forearm: one round is 360 deg wherever the round's middle is (the controller does not lie
    // exactly along the arm). Back and forth (pats, a slide) turns sharply and starts over.
    struct Wrap
    {
        static constexpr float  kPi = 3.14159265f, kNeed = 1.5f * 2.0f * kPi * 0.9f, kEasy = 0.9f * 2.0f * kPi * 0.9f, kStep = 0.02f, kSharp = 1.9f, kSize = 0.07f;
        static constexpr double kStill = 0.7, kCool = 2.0;
        struct One
        {
            bool   on{ false }, dir_ok{ false };
            V3     ref{ 0.0f, 1.0f, 0.0f };
            float  px{ 0.0f }, py{ 0.0f }, dx{ 0.0f }, dy{ 0.0f }, turned{ 0.0f }, lo[2]{}, hi[2]{};
            double t{ -10.0 };
            int    ticks{ 0 };
        } one[2];
        double fired_t{ -10.0 };
        bool   tick[2]{};                 // this poll: half a round more
        float  gave_up{ 0.0f };           // this poll: rad gone round when it was dropped (from half a round on), for the log
        static void across(const V3& ax, const V3& ref, const V3& r, float& x, float& y)
        {
            V3          u = cross(ax, ref);
            const float l = std::max(1e-4f, len(u));
            u             = u * (1.0f / l);
            x             = dot(r, u);
            y             = dot(r, cross(ax, u));
        }
        // The hand that has just finished (0, 1), or -1.
        // easy (v57): the game asks for its heal button: one round is enough.
        int step(const Hands& in, bool easy = false)
        {
            int done = -1;
            gave_up  = 0.0f;
            for (int h = 0; h < 2; ++h) {
                tick[h]     = false;
                One&      c = one[h];
                const int o = 1 - h;
                const V3  r = in.pos[h] - in.pos[o];
                const V3  a = in.back[o];
                const float s = dot(r, a);
                const bool  near_arm = in.ok && in.tracked[0] && in.tracked[1] && !in.busy[h] && !in.busy[o] && s > -0.08f && s < 0.42f && len(r - a * s) < 0.28f;
                if (!near_arm || in.t - fired_t < kCool || (c.on && in.t - c.t > kStill)) { if (in.t - fired_t >= kCool && std::abs(c.turned) > kPi) gave_up = std::abs(c.turned); c = One{}; continue; }
                float x, y;
                if (!c.on) {
                    c.on  = true;
                    c.t   = in.t;
                    c.ref = std::abs(a.y) < 0.7f ? V3{ 0.0f, 1.0f, 0.0f } : V3{ 1.0f, 0.0f, 0.0f };
                    across(a, c.ref, r, x, y);
                    c.px = c.lo[0] = c.hi[0] = x;
                    c.py = c.lo[1] = c.hi[1] = y;
                    continue;
                }
                across(a, c.ref, r, x, y);
                const float dx = x - c.px, dy = y - c.py;
                if (std::hypot(dx, dy) < kStep) continue;
                if (c.dir_ok) {
                    const float turn = std::atan2(c.dx * dy - c.dy * dx, c.dx * dx + c.dy * dy);
                    if (std::abs(turn) > kSharp) {
                        if (std::abs(c.turned) > kPi) gave_up = std::abs(c.turned);
                        c = One{};
                        continue;
                    }
                    c.turned += turn;
                }
                c.dir_ok = true;
                c.px = x; c.py = y; c.dx = dx; c.dy = dy; c.t = in.t;
                c.lo[0] = std::min(c.lo[0], x); c.hi[0] = std::max(c.hi[0], x);
                c.lo[1] = std::min(c.lo[1], y); c.hi[1] = std::max(c.hi[1], y);
                const float w = std::abs(c.turned);
                const int   k = int(w / kPi);
                if (k > c.ticks) { c.ticks = k; tick[h] = true; }
                if (w >= (easy ? kEasy : kNeed) && c.hi[0] - c.lo[0] > kSize && c.hi[1] - c.lo[1] > kSize) {
                    done    = h;
                    fired_t = in.t;
                    c       = One{};
                }
            }
            return done;
        }
    };

    // v57: the pad's Y held until the game does it (its states 39: at it, 40: healing), 2.5 s at most.
    struct HoldY
    {
        double t0{ -10.0 }, did_t{ -1.0 };
        bool   on{ false };
        struct Out { bool y{ false }, did{ false }, nothing{ false }; };
        void start(double t) { if (!on) { on = true; t0 = t; did_t = -1.0; } }
        Out  step(double t, bool ok, bool doing)
        {
            Out o;
            if (!on) return o;
            if (doing && did_t < 0.0) { did_t = t; o.did = true; }
            if (!ok || (did_t >= 0.0 ? t - did_t > 0.5 : t - t0 > 2.5)) { on = false; o.nothing = did_t < 0.0; return o; }
            o.y = true;
            return o;
        }
    };

    struct Zip
    {
        static constexpr float  kAbove = 0.12f, kRide = 2.5f, kStop = 0.7f;   // m over the head; m/s
        static constexpr double kPress = 0.15;
        bool   was[2]{ true, true }, hold[2]{}, riding{ false };
        double t0{ -10.0 }, fast_t{ -1.0 }, slow_t{ -1.0 }, press_t{ -10.0 };
        struct Out { bool a{ false }, take[2]{}, grabbed[2]{}, ride_on{ false }, dropped{ false }, ended{ false }; };
        // can: that hand is free. above: over the head, m. speed: across the ground, m/s.
        Out step(double t, bool ok, const bool grip[2], const bool can[2], const float above[2], float speed)
        {
            Out o;
            for (int h = 0; h < 2; ++h) {
                const bool press = grip[h] && !was[h];
                was[h]           = grip[h];
                if (!ok || !grip[h]) hold[h] = false;
                if (!ok || !press || !can[h] || !(above[h] > kAbove)) continue;
                if (!riding && !hold[1 - h]) {
                    press_t = t0 = t;
                    fast_t = slow_t = -1.0;
                }
                hold[h] = o.grabbed[h] = true;
            }
            if (!ok) riding = false;
            const bool any = hold[0] || hold[1];
            if (any && !riding && t - t0 > 0.4) {
                if (!(speed > kRide)) fast_t = -1.0;
                else if (fast_t < 0.0) fast_t = t;
                if (fast_t >= 0.0 && t - fast_t > 0.5) riding = o.ride_on = true;
            }
            if (riding) {
                if (!(speed < kStop)) slow_t = -1.0;
                else if (slow_t < 0.0) slow_t = t;
                if (slow_t >= 0.0 && t - slow_t > 0.5) { riding = false; o.ended = true; }
                else if (!any) { riding = false; o.dropped = true; press_t = t; }
            }
            o.take[0] = hold[0];
            o.take[1] = hold[1];
            o.a       = ok && t - press_t < kPress;
            return o;
        }
    };

    struct Crouch
    {
        static constexpr double kHold = 0.10, kPress = 0.12, kAgain = 0.8;
        float  ref{ -1.0f }, y_was{ 0.0f }, down{ 0.32f };       // ref: the head's standing height; down: this far under it crouches
        bool   low{ false }, ours{ false }, user_was{ false };
        double t_was{ -10.0 }, ok_t{ -1.0 }, side_t{ -1.0 }, press_t{ -10.0 };
        int    tries{ 0 };
        struct Out { bool b{ false }, went_low{ false }, went_up{ false }, new_ref{ false }; };
        float drop() const { return ref < 0.0f ? 0.0f : std::max(0.0f, ref - y_was); }
        void  recentre(float y) { ref = y_was = y; low = ours = false; side_t = -1.0; }
        // y: the head over the floor; stance: the game's (0 stands, 1 crouched); user_b: the player's own crouch button; moving: the stick is pushed; wait: not now (in the air, the weapon wheel).
        Out step(double t, bool ok, float y, int stance, bool user_b, bool moving, bool wait = false)
        {
            Out          o;
            const double dt = t - t_was;
            if (dt < 0.004 && dt >= 0.0) { o.b = t - press_t < kPress; return o; }
            const bool first = ref < 0.0f || dt > 5.0;            // the headset was off
            if (!first && dt < 0.2 && std::abs(y - y_was) > 0.25f) ref += y - y_was;   // the tracking moved, not the head
            y_was = y;
            t_was = t;
            if (first) { ref = y; low = ours = false; ok_t = side_t = -1.0; }
            const bool user = user_b && !user_was;
            user_was        = user_b;
            if (!ok) {
                ok_t = side_t = -1.0;
                low = ours = false;
                return o;
            }
            if (ok_t < 0.0) ok_t = t;
            if (wait) { side_t = -1.0; return o; }
            if (user && low) {                                   // crouched, then the stick: this height is the standing one from now on (sat down)
                ref = y;
                low = ours = false;
                o.new_ref = true;
            }
            if (!low) {
                const float up = y - ref, k = float(std::clamp(dt, 0.0, 0.1));
                if (up > 0.0f) ref += up * (1.0f - std::exp(-k / 0.4f));
                else if (up > -0.12f) ref += up * (1.0f - std::exp(-k / 20.0f));
            }
            const float under = ref - y;
            const bool  over  = low ? under < 0.55f * down : under > down;
            if (!over) side_t = -1.0;
            else if (side_t < 0.0) side_t = t;
            if (over && t - side_t >= kHold && t - ok_t > 0.5) {
                low    = !low;
                side_t = -1.0;
                tries  = 0;
                (low ? o.went_low : o.went_up) = true;
                if (low && stance == 0) { press_t = t; ours = true; }
                else if (low) ours = stance == 1;
                else if (ours && stance == 1) press_t = t;
            } else if (t - press_t > kAgain) {
                const bool wrong = low ? stance == 0 && !moving : ours && stance == 1;
                if (stance == (low ? 1 : 0)) { tries = 0; if (!low) ours = false; else ours = true; }
                else if (wrong && tries < 2) { ++tries; press_t = t; }
            }
            o.b = t - press_t < kPress;
            return o;
        }
    };

    // The game's camera goes down with its crouch and the head has already gone down: the view is at the lower of the two, not at both together.
    struct Lift
    {
        float  stand{ 0.0f }, drop{ 0.0f }, lift{ 0.0f }, seen[2]{};
        int    seen_n{ 0 };
        double seen_t{ -10.0 };
        bool   have{ false };
        double t_was{ -10.0 }, not_up_t{ -10.0 };
        float step(double t, bool ok, int stance, float level, float head_drop)   // level: the game's camera over the body, m
        {
            const float dt = float(std::clamp(t - t_was, 0.0, 0.1));
            t_was          = t;
            if (stance != 0) not_up_t = t;
            if (!ok || stance != 0 || t - not_up_t < 1.0) seen_n = 0;
            else if (seen_n == 0 || t - seen_t >= 0.25) {   // the level a quarter to half a second ago: the game's word for a crouch comes after its camera has started down
                if (seen_n >= 2) { stand = seen[0]; have = true; }
                seen[0] = seen[1];
                seen[1] = level;
                seen_t  = t;
                ++seen_n;
            }
            drop += (std::clamp(head_drop, 0.0f, 1.2f) - drop) * (1.0f - std::exp(-dt / 0.06f));
            const float want = ok && have && (stance == 0 || stance == 1) ? std::min(std::clamp(stand - level, 0.0f, 0.9f), drop) : 0.0f;
            lift += (want - lift) * (1.0f - std::exp(-dt / (ok ? 0.05f : 0.2f)));
            if (lift < 1e-4f && want == 0.0f) lift = 0.0f;
            return lift;
        }
    };

    // Which vehicles have guns of their own: the game's fire button brings the sidearm where there are none. Learnt once for each vehicle.
    struct CarGun
    {
        enum Kind { kUnknown = 0, kArmed = 1, kPlain = 2 };
        static constexpr double kWait = 1.6, kLeast = 0.2;       // s: the sidearm came 0.1 to 1.1 s after its button in the logs
        std::map<uint64_t, Kind> known;
        uint64_t veh{ 0 };
        double   t_was{ -10.0 }, test_t{ -1.0 }, held{ 0.0 }, gun_t{ -10.0 }, y_t{ -10.0 }, shot_t{ -10.0 };
        bool     trig_was{ false }, wheel{ false };
        struct Out { Kind kind{ kPlain }; bool learnt{ false }, put_away{ false }; };
        // on: driving; y: the button that draws the sidearm was sent (or it is being kept out).
        Out step(double t, bool on, uint64_t id, bool trig, bool on_wheel, bool gun_out, bool y)
        {
            Out          o;
            const double dt = std::clamp(t - t_was, 0.0, 0.1);
            t_was           = t;
            if (y) y_t = t;
            if (!on || id == 0) { test_t = -1.0; trig_was = trig; veh = 0; if (gun_out) gun_t = t; return o; }
            if (id != veh) { veh = id; test_t = -1.0; trig_was = true; }
            Kind& k = known[id];
            if (trig && !trig_was && test_t < 0.0 && !gun_out && t - gun_t > 1.0 && t - y_t > 3.0) {
                shot_t = t;
                if (k == kUnknown) { test_t = t; held = 0.0; wheel = on_wheel; }
            }
            trig_was = trig;
            if (test_t >= 0.0) {
                if (trig) held += dt;
                if (y) test_t = -1.0;                            // (nothing learnt: the sidearm was asked for)
                else if (gun_out) { k = kPlain; test_t = -1.0; o.learnt = true; o.put_away = wheel; }
                else if (t - test_t > kWait) { test_t = -1.0; if (held >= kLeast) { k = kArmed; o.learnt = true; } }
            } else if (k == kArmed && gun_out && t - shot_t < kWait && t - y_t > 3.0) { k = kPlain; o.learnt = true; }
            if (gun_out) gun_t = t;
            o.kind = k;
            return o;
        }
    };

    // ---- the game's side (FarCry5HandActs.cpp)
    void  note_health(float hp);          // the game's script thread, 4 times a second
    bool  hurt();                         // health lost in the last seconds
    void  note_drop(float m);             // the head under its standing height (pad thread)
    float head_drop();
    void  note_recentred();               // the view was recentred: this height is the standing one
    bool  take_recentred();
    bool  smack_on();
    bool  wrap_on();
    bool  zip_on();
    bool  crouch_on();
    float crouch_m();
    bool  cargun_on();
    bool  command(const std::string& cmd, const std::string& arg, bool& persist);
    void  draw_menu(std::string& cmds, const std::function<void(const char*)>& hint);
}
