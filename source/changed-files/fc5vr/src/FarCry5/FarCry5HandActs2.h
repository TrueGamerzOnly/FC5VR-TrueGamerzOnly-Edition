#pragma once
// handacts, second part (personal build v54, user 27 Dec 2026: "work on it all one by one ... until you have something testable for everything"). Pure code here
// (PC test: personal-build\handacts2test.cpp); the game's side is FarCry5HandActs2.cpp, the pad's in ModConfig.cpp.
//   grabhands    a free hand closed on something while the game shows its use prompt (pad X): held until the prompt is done or the hand opens. Search, pick up, doors,
//                getting into vehicles, locks, alarms, sabotage.
//   dragbodies   the hand closed low down with the right stick's prompt up: the stick click held (carry a body); the hand opened: clicked again (put down).
//   takehands    the same prompt, the hand closed ahead: a click (takedown); in it a flick = throwing knife (RT), a grip at the hip = pistol (LT), where the grenades are = grenade (RB).
//   revivehands  both hands together, two pushes down, with the use prompt up: pad X held while you keep pushing.
//   binochands   both hands up at the eyes: D-pad up; hands down: again.
//   pointhands   point with the index finger (grip closed, trigger not touched): the first companion goes there; keep pointing: the second too. A wave calls them back.
//   maphands     both fists together, then pulled apart: the map.
//   hornhands    a hand on the middle of the wheel: the horn.
//   doorhands    in a vehicle the left hand closed beside you and pushed outwards: get out.
//   torchhands   the repair torch held close to something: it burns by itself.
//   scopebreath  a scope brought close to the eye with both hands on the gun: steadier for some seconds.
#include "FarCry5HandActs.h"
#include "FarCry5HandActsView.h"

namespace fc5::cheats   // v61: the two switches at the top of the Main tab (saved, off by default)
{
    bool god();         // godmode: the game's own god mode
    bool no_reload();   // noreload: the gun in hand kept full, nothing taken from the reserve; hand reloading rests meanwhile
    void draw_menu(std::string& cmds, const std::function<void(const char*)>& hint);
}

namespace fc5::acts2
{
    using acts::V3;
    using acts::dot;
    using acts::len;

    // Tracking space, metres, y up. 0 right, 1 left.
    struct Hand
    {
        V3   pos{}, dir{ 0.0f, 0.0f, -1.0f };   // dir: where the controller points
        bool tracked{ false }, grip{ false }, trig{ false }, touch{ true };   // touch: the finger on the trigger
        bool free{ false };                     // holds nothing and is taken by nothing
        bool near_gun{ false };                 // v57: within reach of the hand that holds the weapon (a pistol's second hand)
        bool by_gun{ false };                   // beside the weapon in the other hand (its grip is the gun's)
        float hip{ 9.0f }, chest{ 9.0f };       // m from the holster, from the place of the grenades
    };
    struct In
    {
        double t{ 0.0 };
        bool   ok{ false }, gun{ false }, px{ false }, prs{ false };
        bool   low{ false }, mag{ false }, strike{ false }, carry{ false };   // v57: crouched by the body; a magazine in the hand; the game: a melee strike or takedown, a body picked up or carried
        // playing on foot; a weapon out; the prompts of pad X and of the right stick's click are up
        V3     head{}, fwd{ 0.0f, 0.0f, -1.0f }, right{ 1.0f, 0.0f, 0.0f }, look{ 0.0f, 0.0f, -1.0f };   // fwd, right: level
        Hand   h[2];
        float  ahead(int k) const { return dot(h[k].pos - head, fwd); }
        float  side(int k) const { return dot(h[k].pos - head, right); }
        float  drop(int k) const { return head.y - h[k].pos.y; }
    };

    struct Grab
    {
        static constexpr double kLate = 0.6, kGone = 0.5, kLongest = 15.0, kLeast = 0.15, kClick = 0.12, kLift = 1.2, kChain = 4.0, kLoot = 1.0, kAgain = 10.0;
        enum Kind { kNone = 0, kUse, kDrag, kTake };
        struct One { bool was{ true }; double t0{ -10.0 }; bool wait{ false }; Kind k{ kNone }; bool done{ false }, body{ false }; float y0{ 0.0f }; } o[2];
        double body_t{ -100.0 };                             // v63: a body searched by hand then: the next grab at it lifts it
        double seen_x{ -10.0 }, seen_rs{ -10.0 }, click_t{ -10.0 }, take_t{ -10.0 }, use_t{ -10.0 }, drop_t{ -10.0 };
        int    drops{ 0 };                                   // clicks still to send until the body is down
        double click_at{ -1.0 };
        bool   use_done{ true }, drag{ true };
        bool   use_on{ true }, drag_on{ true }, take_on{ true };
        struct Out { bool x{ false }, rs{ false }, take[2]{}; Kind began{ kNone }; int hand{ -1 }; bool ended{ false }, put_down{ false }; float ahead{ 0 }, drop{ 0 }; double held{ 0 }; };
        static bool reached(const In& in, int h)
        {
            const float a = in.ahead(h), d = in.drop(h), l = std::hypot(a, in.side(h));
            return d > -0.12f && ((a > 0.30f && l > 0.33f) || (d > 0.95f && a > 0.0f) || (in.low && a > 0.20f && d > 0.35f));   // not the hip, the pouch, the chest, the ear
        }
        Out step(const In& in)
        {
            Out r;
            if (in.px) seen_x = in.t;
            if (in.prs) seen_rs = in.t;
            for (int h = 0; h < 2; ++h) {
                One&       c     = o[h];
                const bool grip  = in.h[h].grip && in.h[h].tracked, press = grip && !c.was;
                c.was            = in.h[h].grip;
                if (!in.ok && grip && c.k != kNone) {   // got in, a scene: the closed hand stays used up until it opens (no pistol drawn by it)
                    if (c.k == kUse && !use_done) { use_done = r.ended = true; r.held = in.t - c.t0; }
                    r.take[h] = true;
                    continue;
                }
                if (!in.ok || !grip) {
                    if (in.ok && c.k >= kDrag && in.carry) { drops = 3; drop_t = -10.0; r.put_down = true; }
                    if (c.k == kUse && c.body && in.t - c.t0 > 0.4 && c.t0 > body_t) body_t = in.t;
                    if (c.k == kUse && !use_done) { use_done = r.ended = true; r.held = in.t - c.t0; }
                    c.k = kNone; c.wait = false; c.body = false;
                    continue;
                }
                if (press && in.h[h].free && !in.h[h].by_gun && reached(in, h)) { c.wait = true; c.t0 = in.t; }   // (closed at the pouch, then up to the gun: a reload)
                if (c.wait && in.t - c.t0 > kLate) c.wait = false;
                if (c.wait && c.k == kNone && o[1 - h].k == kNone && in.h[h].free && !in.h[h].by_gun && reached(in, h)) {   // the prompt up already, or a moment after
                    const bool body = drag_on && in.t - seen_rs < 0.3 && (in.drop(h) > 0.60f || in.low);   // both prompts, the hand low: a body
                    if (in.px && use_on && !(body && in.t - body_t < kAgain)) { c.k = kUse; c.body = body; c.y0 = in.h[h].pos.y; }
                    // v57: the same prompt for a takedown and for a body: the click is held, and what the game does with it tells which it was.
                    else if (in.prs && (in.drop(h) > 0.80f || in.low || in.t - body_t < kAgain)) c.k = drag_on ? kDrag : take_on ? kTake : kNone;
                    else if (in.prs) c.k = take_on ? kTake : drag_on ? kDrag : kNone;
                    if (c.k != kNone) {
                        c.wait = false; c.t0 = in.t;
                        if (c.k == kUse) { use_done = false; seen_x = in.t; }
                        if (c.k == kTake) take_t = in.t;
                        c.done = false;
                        r.began = c.k; r.hand = h; r.ahead = in.ahead(h); r.drop = in.drop(h);
                    }
                }
                if (c.k == kUse && c.body) {   // v63: searched for a second at most; the closed hand raised lifts the body
                    const bool up = in.h[h].pos.y - c.y0 > 0.20f;
                    if (!use_done && (in.t - c.t0 > kLoot || (up && in.t - c.t0 > 0.45))) { use_done = r.ended = true; r.held = in.t - c.t0; body_t = in.t; }
                    if (use_done && up && in.t - seen_rs < 0.6) { c.k = kDrag; c.t0 = in.t; c.done = c.body = false; r.began = kDrag; r.hand = h; r.ahead = in.ahead(h); r.drop = in.drop(h); }
                }
                if (c.k >= kDrag && in.carry) body_t = -100.0;
                if (c.k == kUse && !use_done) {
                    r.x = true;
                    if ((in.t - seen_x > kGone && in.t - c.t0 > kLeast) || in.t - c.t0 > kLongest) { use_done = true; r.x = false; r.ended = true; r.held = in.t - c.t0; }
                }
                if (c.k >= kDrag && !c.done) {
                    r.rs = true;
                    if (in.strike) take_t = in.t;
                    if (in.strike || in.carry) c.done = true;
                    else if (in.t - c.t0 > kLift) { c.done = true; if (in.prs) click_at = in.t + 0.15; }   // neither: the short click instead
                }
                r.take[h] = c.k != kNone;
            }
            if (drops > 0 && in.t - drop_t > 0.8) {              // (a click while it is still being picked up is lost: again)
                if (!in.carry || !in.ok) drops = 0;
                else { --drops; click_t = drop_t = in.t; }
            }
            if (click_at > 0.0 && in.t >= click_at) { click_at = -1.0; click_t = in.t; }
            if (in.t - click_t < kClick) r.rs = in.ok;
            return r;
        }
        bool chain(double t) const { return t - take_t < kChain; }
    };

    // The takedown's next kill, while the game shows its button.
    struct Chain
    {
        bool   was[2]{ true, true };
        V3     p[2]{};
        double t_was{ -10.0 }, t0{ -10.0 }, until{ -10.0 }, pt[2]{ -10.0, -10.0 };
        int    what{ 0 };                                    // 1 pistol (LT), 2 knife (RT), 3 grenade (RB)
        struct Out { int press{ 0 }, began{ 0 }; bool take[2]{}; };
        bool hold[2]{};
        Out step(const In& in, bool on, bool lt, bool rt, bool rb)
        {
            Out          r;
            const double dt = in.t - t_was;
            for (int h = 0; h < 2; ++h) {
                const Hand& a     = in.h[h];
                const bool  press = a.grip && !was[h];
                was[h]            = a.grip;
                if (!a.grip) hold[h] = false;
                const V3    d     = a.pos - in.head;
                const double ds   = in.t - pt[h];
                const bool  fresh = ds > 0.1 || ds < 0.0 || (ds > 0.004 && len(d - p[h]) > 1e-5f);   // (not polled again at the same place)
                const float v     = fresh && ds > 0.0 && ds < 0.1 ? dot(d - p[h], in.look) / float(ds) : 0.0f;
                if (fresh) { p[h] = d; pt[h] = in.t; }
                if (!in.ok || !on || !a.tracked || in.t < until + 0.3) continue;
                int w = 0;
                if (press && lt && a.hip < 0.22f) w = 1;
                else if (press && rb && a.chest < 0.22f) w = 3;
                else if (rt && v > 1.8f && in.ahead(h) > 0.25f) w = 2;
                if (!w) continue;
                if (w != 2) hold[h] = true;
                what = r.began = w;
                until = in.t + 0.15;
            }
            if (dt > 0.004 || dt < 0.0) t_was = in.t;
            if (in.t < until && in.ok) r.press = what;
            for (int h = 0; h < 2; ++h) r.take[h] = hold[h];
            return r;
        }
    };

    struct Revive
    {
        static constexpr double kGo = 1.3, kTwo = 2.0;
        float  hi{ 0.0f }, lo{ 0.0f };
        bool   down{ false }, on{ false };
        double push_t[2]{ -10.0, -10.0 }, seen{ -10.0 }, at_t{ -10.0 };
        struct Out { bool x{ false }, push{ false }, began{ false }; };
        Out step(const In& in)
        {
            Out r;
            if (in.px) seen = in.t;
            const V3   d  = in.h[0].pos - in.h[1].pos;
            const bool at = in.ok && in.h[0].tracked && in.h[1].tracked && len(d) < 0.28f && in.drop(0) > 0.32f && in.drop(1) > 0.32f && in.ahead(0) > 0.0f && in.ahead(1) > 0.0f &&
                            in.t - seen < 1.0 && !in.mag && (!in.gun || in.low);   // v57: with a gun in the hand too, crouched
            const float y = 0.5f * (in.h[0].pos.y + in.h[1].pos.y);
            if (at) at_t = in.t;
            else if (in.ok && in.t - at_t < 0.3) { r.x = on; return r; }   // (a moment off: goes on)
            if (!at) { on = down = false; hi = lo = y; push_t[0] = push_t[1] = -10.0; return r; }
            if (!down) {
                hi = std::max(hi, y);
                if (y < hi - 0.045f) {
                    down = true; lo = y; r.push = true;
                    push_t[0] = push_t[1]; push_t[1] = in.t;
                    if (!on && in.t - push_t[0] < kTwo) on = r.began = true;
                }
            } else {
                lo = std::min(lo, y);
                if (y > lo + 0.035f) { down = false; hi = y; }
            }
            if (on && in.t - push_t[1] > kGo) on = false;
            r.x = on;
            return r;
        }
    };

    struct Binoc
    {
        bool   ours{ false }, spent{ false };            // spent: one press for each raising of the hands
        double at_t{ -1.0 }, off_t{ -1.0 }, tap_t{ -10.0 }, up_t{ -10.0 };
        struct Out { bool up{ false }, opened{ false }, closed{ false }, none{ false }; };
        static bool at_eyes(const In& in, float more)
        {
            for (int k = 0; k < 2; ++k) {
                const float s = (k ? -1.0f : 1.0f) * in.side(k), a = in.ahead(k), d = in.drop(k);
                if (!in.h[k].tracked || !(s > 0.005f - more && s < 0.18f + more && a > -0.02f - more && a < 0.24f + more && d > -0.10f - more && d < 0.16f + more)) return false;
            }
            return std::abs(in.h[0].pos.y - in.h[1].pos.y) < 0.09f + more && std::abs(in.ahead(0) - in.ahead(1)) < 0.10f + more;
        }
        // seen: the game's view is magnified now. busy: a hand holds something at the gun.
        Out step(const In& in, bool seen, bool busy)
        {
            Out        r;
            const bool wide = at_eyes(in, 0.08f);
            if (seen) up_t = in.t;
            if (wide) off_t = -1.0;
            else if (off_t < 0.0) off_t = in.t;
            const bool down = off_t >= 0.0 && in.t - off_t > 0.30;
            if (down && !ours) spent = false;
            if (!ours) {
                if (!in.ok || busy || seen || spent || !at_eyes(in, 0.0f)) at_t = -1.0;
                else if (at_t < 0.0) at_t = in.t;
                else if (in.t - at_t > 0.30) { ours = spent = r.opened = true; tap_t = in.t; at_t = up_t = -1.0; }
            } else if (up_t < 0.0) {
                if (in.t - tap_t > 2.5) { ours = false; r.none = true; }                 // none came
            } else if (in.t - up_t > 0.5) {
                ours = false;                                                             // the game put them away itself
            } else if (down && in.ok) {
                ours = false; r.closed = true; tap_t = in.t;
            }
            r.up = in.t - tap_t < 0.12;
            return r;
        }
    };

    struct Point
    {
        struct One { bool was{ true }; double still{ -1.0 }; int sent{ 0 }; double sent_t{ -10.0 }; V3 p{}; bool gun{ false }; V3 d0{}; double steady{ -1.0 }; } o[2];
        double t_was{ -10.0 }, tap_t{ -10.0 };
        int    tap{ 0 };                                     // 1: the first companion (D-pad left), 2: the second (right)
        struct Out { int press{ 0 }, began{ 0 }, hand{ -1 }; bool pointing{ false }, take[2]{}; int aim_hand{ -1 }, sent{ 0 }; };
        static constexpr double kShow = 0.15, kSteady = 0.7;   // v62: the laser shows; the order goes once it has stayed within 5 deg this long
        Out last{};
        Out step(const In& in, bool blocked)
        {
            Out          r;
            const double dt = in.t - t_was;
            if (dt < 0.004 && dt >= 0.0) { if (in.t - tap_t < 0.12) r.press = tap; for (int h = 0; h < 2; ++h) r.take[h] = o[h].sent > 0; r.pointing = last.pointing; r.aim_hand = last.aim_hand; r.sent = last.sent; return r; }
            t_was = in.t;
            for (int h = 0; h < 2; ++h) {
                One&        c = o[h];
                const Hand& a = in.h[h];
                const V3    q = a.pos - in.head;
                const float v = dt < 0.1 ? len(q - c.p) / float(dt) : 9.0f;
                c.p           = q;
                if (!a.grip) { c.sent = 0; c.still = -1.0; c.was = false; c.gun = false; continue; }
                if (!c.was) { c.was = true; c.gun = a.by_gun || a.near_gun; }   // v57: closed at the gun: the gun's until it opens
                const bool aiming = c.still >= 0.0;   // (v62: under way it may move to aim, and a prompt under the laser does not end it)
                const bool can = in.ok && (!blocked || aiming) && a.tracked && a.free && !c.gun && !a.by_gun && !a.trig && !a.touch && in.ahead(h) > 0.36f && in.drop(h) > -0.22f && in.drop(h) < 0.42f &&
                                 dot(a.dir, in.look) > (aiming ? 0.55f : 0.75f) && (c.sent || aiming ? v < 1.5f : v < 0.45f);
                if (!can) { c.still = -1.0; r.take[h] = c.sent > 0; continue; }
                if (c.still < 0.0 || dot(a.dir, c.d0) < 0.9962f) { c.d0 = a.dir; c.steady = in.t; }
                if (c.still < 0.0) c.still = in.t;
                if (in.t - c.still > kShow) { r.pointing = true; r.aim_hand = h; }
                const bool steady = in.t - c.steady > kSteady;
                if (c.sent == 0 && steady) { c.sent = 1; c.sent_t = tap_t = in.t; tap = r.began = 1; r.hand = h; }
                else if (c.sent == 1 && steady && in.t - c.sent_t > 1.3) { c.sent = 2; tap_t = in.t; tap = r.began = 2; r.hand = h; }
                r.take[h] = c.sent > 0;
                if (r.aim_hand == h) r.sent = c.sent;
            }
            if (in.t - tap_t < 0.12) r.press = tap;
            last = r;
            return r;
        }
    };

    // wheelhand (v62): the weapon wheel open, the left hand moved from where it was then is the stick.
    struct WheelHand
    {
        static constexpr float kIn = 0.045f, kOut = 0.030f;   // m to pick, m back to let the stick go (the game keeps the slot)
        bool was{ false }, on{ false };
        V3   p0{}, right{}, up{};
        int  slot{ -1 };
        struct Out { bool on{ false }, tick{ false }; float x{ 0.0f }, y{ 0.0f }; };
        // p: the hand from the head; right, up: the head's, kept from the opening.
        Out step(bool open, bool tracked, V3 p, V3 r, V3 u)
        {
            Out o;
            if (!open || !tracked) { was = was && open; on = false; if (!open) slot = -1; return o; }
            if (!was) { was = true; on = false; slot = -1; p0 = p; right = r; up = u; }
            const float x = dot(p - p0, right), y = dot(p - p0, up), l = std::hypot(x, y);
            on = l > (on ? kOut : kIn);
            if (!on) return o;
            o.on = true; o.x = x / l; o.y = y / l;
            const float a = std::atan2(o.x, o.y) * 1.2732395f;   // eighths of a turn from straight up
            if (slot < 0 || std::abs(std::remainder(a - float(slot), 8.0f)) > 0.6f) { slot = (int(std::lround(a)) + 8) % 8; o.tick = true; }
            return o;
        }
    };

    struct Wave
    {
        static constexpr double kWindow = 2.2;
        static constexpr float  kSwing = 0.11f;
        struct One { float hi{ 0.0f }, lo{ 0.0f }; int dir{ 0 }; double turn[4]{ -10.0, -10.0, -10.0, -10.0 }; } o[2];
        double fired_t{ -10.0 };
        struct Out { int hold{ 0 }; bool began{ false }; int hand{ -1 }; };   // hold: 1 D-pad left, 2 right
        Out step(const In& in)
        {
            Out r;
            for (int h = 0; h < 2; ++h) {
                One&        c = o[h];
                const Hand& a = in.h[h];
                const float x = in.side(h);
                if (!in.ok || !a.tracked || !a.free || a.grip || a.trig || in.drop(h) > 0.06f || in.ahead(h) < 0.05f || in.t - fired_t < 3.0) { c = One{}; c.hi = c.lo = x; continue; }
                c.hi = std::max(c.hi, x); c.lo = std::min(c.lo, x);
                const bool left = c.dir >= 0 && x < c.hi - kSwing, right = c.dir <= 0 && x > c.lo + kSwing;
                if (!left && !right) continue;
                c.dir = left ? -1 : 1;
                c.hi = c.lo = x;
                for (int i = 0; i < 3; ++i) c.turn[i] = c.turn[i + 1];
                c.turn[3] = in.t;
                if (in.t - c.turn[0] < kWindow) { fired_t = in.t; r.began = true; r.hand = h; c = One{}; }
            }
            const double d = in.t - fired_t;
            if (in.ok) r.hold = d < 0.65 ? 1 : d > 0.80 && d < 1.45 ? 2 : 0;
            return r;
        }
    };

    struct Map
    {
        double near_t{ -10.0 }, fired_t{ -10.0 };
        bool   ready{ false };
        struct Out { bool back{ false }, ready{ false }, fired{ false }, take{ false }; };
        Out step(const In& in)
        {
            Out         r;
            const float d    = len(in.h[0].pos - in.h[1].pos);
            const bool  both = in.ok && !in.gun && in.h[0].tracked && in.h[1].tracked && in.h[0].grip && in.h[1].grip && in.h[0].free && in.h[1].free;
            bool        zone = both;
            for (int h = 0; h < 2; ++h) zone = zone && in.ahead(h) > 0.18f && in.drop(h) > 0.0f && in.drop(h) < 0.65f;
            if (!both) ready = false;
            else if (zone && d < 0.15f) { if (!ready && in.t - fired_t > 1.0) ready = r.ready = true; near_t = in.t; }
            else if (ready && in.t - near_t > 1.5) ready = false;
            else if (ready && zone && d > 0.36f) { ready = false; fired_t = in.t; r.fired = true; }
            r.take = ready || in.t - fired_t < 0.3;
            r.back = in.t - fired_t < 0.12;
            return r;
        }
    };

    struct Horn
    {
        bool on[2]{};
        // p: the hand from the wheel's middle; n: out of the wheel towards the driver.
        bool step(int h, bool ok, bool held, V3 p, V3 n, float radius)
        {
            const float out = dot(p, n), flat = len(p - n * out), r = std::clamp(radius * 0.55f, 0.07f, 0.12f);
            on[h] = ok && !held && flat < r * (on[h] ? 1.3f : 1.0f) && out < (on[h] ? 0.10f : 0.06f) && out > -0.12f;
            return on[h];
        }
    };

    struct Door
    {
        bool   was{ true }, hold{ false }, done{ false };
        V3     p0{};
        double until{ -10.0 };
        struct Out { bool x{ false }, take{ false }, took{ false }, fired{ false }; };
        // wheel: m from the wheel, bars or stick. The left hand; right: the head's level right side.
        Out step(double t, bool ok, bool grip, bool held, float wheel, V3 rel, V3 right)
        {
            Out         r;
            const bool  press = grip && !was;
            const float side  = -dot(rel, right);
            was               = grip;
            if (!ok || !grip) hold = done = false;
            if (ok && press && !held && wheel > 0.25f && side > 0.28f && rel.y < -0.18f && rel.y > -0.85f) { hold = r.took = true; done = false; p0 = rel; }
            if (hold && !done && -dot(rel - p0, right) > 0.12f) { done = r.fired = true; until = t + 0.9; }
            r.take = hold;
            r.x    = ok && t < until;
            return r;
        }
    };

    struct Torch
    {
        bool   on{ false };
        double near_t{ -10.0 };
        // along: m from the hand to the first solid thing ahead of the torch (over 5: nothing).
        bool step(double t, bool ok, float along)
        {
            if (along < (on ? 0.65f : 0.50f)) near_t = t;
            on = ok && t - near_t < 0.25;
            return on;
        }
    };

    struct Breath
    {
        static constexpr float kHold = 7.0f;
        float  v{ 0.0f }, air{ kHold };
        double t_was{ -10.0 }, at{ -1.0 };
        float step(double t, bool close)
        {
            const float dt = float(std::clamp(t - t_was, 0.0, 0.1));
            t_was          = t;
            if (!close) at = -1.0;
            else if (at < 0.0) at = t;
            const bool want = close && t - at > 0.25 && air > 0.0f;
            air             = std::clamp(air + (want ? -dt : close ? 0.0f : 2.0f * dt), 0.0f, kHold);
            v += ((want ? 1.0f : 0.0f) - v) * (1.0f - std::exp(-dt / (want ? 0.15f : 0.35f)));
            if (v < 0.001f) v = 0.0f;
            return v;
        }
    };

    // ---- the game's side (FarCry5HandActs2.cpp)
    enum Act { kGrab = 0, kDrag, kTake, kReviveIt, kBinoc, kPointIt, kMap, kHorn, kDoor, kTorch, kBreath, kActs };
    bool        on(int act);
    bool        say();                                                // room left in this session's log lines
    std::string states();                                             // the game's player states now, for the log
    void        prompt_log();                                         // [Prompt]: which button prompts the game shows, at each change
    bool        prompt(int pad);                                      // drawn within the last 0.3 s
    int         breath_news();                                        // once: 1 the breath is held now, 2 let out (0 nothing new)
    bool        wheel_hand_on();                                      // wheelhand
    void        set_pointing(bool v, bool other = true, int sent = 0);   // other: the hand without the weapon; sent: orders given by this pointing
    int         point_sent();
    bool        point_other();
    bool        point_finger();                                       // pointfinger: the companion goes where the finger points (off: where the head looks)
    struct PointRay { glm::vec3 o{ 0.0f }, d{ 0.0f }, p{ 0.0f }; int frame{ -100 }; bool steer{ false }, hit{ false }; float dist{ 0.0f }, err{ -1.0f }; };
    PointRay&   point_ray();                                          // present thread: the laser's line, where it ends, how far the game's aim is from that (deg)
    bool        pointing();                                           // the game's aim follows the head
    void        set_torch(bool out, const V3& dir);                   // pad thread: the torch in hand, where it points (tracking space)
    bool        torch_dir(V3& dir);                                   // render thread, for its ray
    void        note_torch(bool any, float along, uint64_t entity);   // the ray's answer
    float       torch_along(uint64_t& entity);
    void        zip_log(bool riding);                                 // log only: where the game's own hands and head are on a zipline
    bool        command(const std::string& cmd, const std::string& arg, bool& persist);
    void        draw_menu(std::string& cmds, const std::function<void(const char*)>& hint);
}

namespace fc5::padglyph
{
    // FarCry5PadGlyph.cpp: when a HUD draw last showed that button's icon (GetTickCount64, 0 never); pad: padglyph::Pad's number.
    uint64_t    pad_prompt_ms(int pad);
    int         pad_count();
    const char* pad_name(int pad);
}
