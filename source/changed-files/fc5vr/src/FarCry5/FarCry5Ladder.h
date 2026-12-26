#pragma once

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <functional>
#include <string>

// ladderclimb (personal build, user 25 Dec 2026): hand over hand on the game's ladders. While the game says the player is on a ladder
// (FarCry5Lua ladder_state: the game's own check, state 0x10 of its player states), a grip press anywhere takes hold; pulling that hand down climbs as
// far as it is pulled, pushing it up climbs down; the hand that took hold last leads. Both hands off: hanging still (the stick is let go). The thumbstick
// still climbs, as before. The game itself moves the player: the left stick is pushed until the game's camera has gone as far as the hand pulled.
// Every grip press is the ladder's meanwhile (no D-pad at the ear, no weapon off the hip, no two-handed hold), and one still held when the ladder ends
// does nothing until it is let go.
// ladderclimb on|off (saved, default on; F11 Layout > On foot: switches).
namespace fc5::ladder
{
    // The climb itself: no game in here (tested on the PC, laddertest.cpp).
    struct Climb
    {
        struct In
        {
            bool   on{ false };                   // on a ladder
            bool   grip[2]{};                     // 0 right, 1 left
            bool   tracked[2]{};
            float  y[2]{};                        // the hands' heights (m, up)
            bool   cam_ok{ false };
            float  cam_z{ 0.0f };                 // the game camera's height (m, up)
            float  thumb{ 0.0f };                 // the left thumbstick's up / down
            double t{ 0.0 };                      // s
        };
        struct Out
        {
            bool  take[2]{};                      // this grip is the ladder's
            bool  push{ false };
            float stick{ 0.0f };                  // the left stick's up / down while push
            bool  grabbed[2]{};                   // took hold just now
            bool  drop{ false };                  // ropehands: let go of the rope (both hands open)
            float swing{ 0.0f };                  // ropeswing: the game's left stick up / down
            bool  over{ false };                  // ropeledge: climb over the edge (the game's climb trigger held)
        };

        static constexpr float kStart = 0.05f, kStop = 0.015f;   // m left to climb: the push starts, ends
        static constexpr float kAhead = 0.60f, kDebt = 0.55f;    // at most this far behind the hand; the game's overshoot kept against the next pull
        static constexpr float kFree = 0.25f;                    // no hand on it: at most this much of the last pull is finished
        static constexpr float kTurn = 0.03f;                    // the hand's travel that sets or turns the direction

        bool   was_on{ false }, was_grip[2]{}, hold[2]{}, wait[2]{};
        int    lead{ -1 }, dir{ 0 };
        float  y_last{ 0.0f }, y_ext{ 0.0f }, want{ 0.0f }, z_last{ 0.0f };
        bool   z_have{ false }, pushing{ false };
        double push_t{ 0.0 };
        float  push_z{ 0.0f };
        int    sign{ 1 };                         // -1: the game climbs down on the stick's up (it turned out so on this ladder)
        int    flips{ 0 };
        float  vz{ 0.0f }, z_v{ 0.0f };           // the camera's climb (m/s, over 30 ms or more): what is still under way when the stick is let go
        double t_v{ 0.0 };
        float  hand_sum{ 0.0f }, cam_sum{ 0.0f }; // log: pulled, climbed

        void lead_to(int h, const In& in)
        {
            lead = h;                             // (the direction stays: the next hand goes on with what the last one left)
            if (h >= 0) y_last = y_ext = in.y[h];
        }

        Out step(const In& in)
        {
            Out out{};
            if (in.on != was_on) {
                was_on = in.on;
                for (int h = 0; h < 2; ++h) {
                    wait[h] = in.grip[h];         // held from before, or still held at the end: nobody's until let go
                    hold[h] = false;
                }
                lead    = -1;
                dir     = 0;
                want    = hand_sum = cam_sum = 0.0f;
                pushing = z_have = false;
                sign    = 1;
                flips   = 0;
            }
            for (int h = 0; h < 2; ++h) {
                if (!in.grip[h]) wait[h] = false;
                const bool press = in.on && in.grip[h] && !was_grip[h] && !wait[h] && in.tracked[h];
                was_grip[h]      = in.grip[h];
                if (press) {
                    hold[h]        = true;
                    out.grabbed[h] = true;
                    lead_to(h, in);
                }
                if (!in.grip[h]) hold[h] = false;
                out.take[h] = in.grip[h] && (in.on || wait[h]);
            }
            if (!in.on) return out;
            if (lead >= 0 && !hold[lead]) lead_to(hold[1 - lead] ? 1 - lead : -1, in);
            // The game's climb since the last call comes off what is left.
            if (in.cam_ok) {
                const float dz = in.cam_z - z_last;
                if (z_have && std::abs(dz) < 0.5f) {
                    want -= dz;
                    cam_sum += dz;
                }
                if (!z_have || std::abs(in.cam_z - z_v) > 1.0f) {
                    vz  = 0.0f;
                    z_v = in.cam_z;
                    t_v = in.t;
                } else if (in.t - t_v >= 0.03) {
                    vz  = (in.cam_z - z_v) / float(in.t - t_v);
                    z_v = in.cam_z;
                    t_v = in.t;
                }
                z_last = in.cam_z;
                z_have = true;
            } else z_have = false;
            // The leading hand: down = up the ladder.
            if (lead >= 0 && in.tracked[lead]) {
                const float up = y_last - in.y[lead];
                y_last         = in.y[lead];
                if (std::abs(up) < 0.4f) {
                    want += up;
                    hand_sum += up;
                } else y_ext = y_last;            // a tracking jump
                const float moved = y_ext - y_last;   // from where it last turned
                if (dir == 0 ? std::abs(moved) > kTurn : float(dir) * moved < -kTurn) {
                    dir = moved > 0.0f ? 1 : -1;
                    if (want * float(dir) > std::abs(moved)) want = moved;   // the overshoot the other way is not climbed back
                    y_ext = y_last;
                } else if (dir != 0 && float(dir) * moved > 0.0f) y_ext = y_last;   // still the same way
            }
            if (std::abs(in.thumb) > 0.3f) {      // climbed with the thumbstick
                want    = 0.0f;
                pushing = false;
                return out;
            }
            const float ahead = lead >= 0 ? kAhead : kFree;
            if (dir >= 0) want = std::clamp(want, -kDebt, ahead);
            if (dir < 0) want = std::clamp(want, -ahead, kDebt);
            if (dir == 0 && lead < 0) want = 0.0f;
            const float left = dir == 0 ? 0.0f : want * float(dir) - std::clamp(vz * float(dir), 0.0f, 3.0f) * 0.08f;
            const bool  go   = in.cam_ok && dir != 0 && left > (pushing ? kStop : kStart);
            if (go && !pushing) {
                push_t = in.t;
                push_z = in.cam_z;
            }
            pushing = go;
            if (!go) return out;
            const float went = (in.cam_z - push_z) * float(dir);
            if (went > 0.05f) {                   // it goes: counted again from here
                push_t = in.t;
                push_z = in.cam_z;
            } else if (went < -0.25f && flips < 2) {
                sign = -sign;
                flips++;
                push_t = in.t;
                push_z = in.cam_z;
            } else if (in.t - push_t > 1.2) {     // it does not (the ladder's end, something in the way): not pushed for ever
                want    = 0.0f;
                pushing = false;
                return out;
            }
            out.push  = true;
            out.stick = float(sign * dir) * std::clamp(0.45f + 2.2f * left, 0.45f, 1.0f);
            return out;
        }
    };

    // ladderturn: getting on, the game turns its own body to the rungs (from the top half a turn, over about 2 s). The view goes with it, in turns of 30 deg or
    // more, until the game's body stands still; after that the player looks and turns as they like. (No game in here: PC test.)
    struct Facing
    {
        struct In
        {
            bool   on{ false };                   // on a ladder
            bool   ok{ false };                   // the game's heading was read lately
            float  off{ 0.0f };                   // the game's heading, left of the player's own body (radians)
            float  yaw{ 0.0f };                   // the view's own heading (radians)
            int    frame{ 0 }, seen{ 0 };         // now; when off was read
            bool   busy{ false };                 // another turn under way
            double t{ 0.0 };
        };
        static constexpr float kStep = 0.5236f, kEnd = 0.4363f, kStill = 0.0524f;   // 30, 25, 3 deg
        bool   was{ false }, done{ false };
        double t0{ 0.0 }, still{ 0.0 };
        int    last_frame{ 0 }, turns{ 0 };
        float  world{ 0.0f }, sum{ 0.0f };
        static float wrap(float a) { return std::remainder(a, 6.28318531f); }

        // The turn to give the view now (radians, + left), 0 for none.
        float step(const In& in)
        {
            if (!in.on) { was = false; return 0.0f; }
            if (!was) {
                was        = true;
                done       = false;
                t0 = still = in.t;
                last_frame = in.frame;
                turns      = 0;
                sum        = 0.0f;
                world      = in.yaw + in.off;
            }
            if (done) return 0.0f;
            if (in.t - t0 > 6.0) { done = true; return 0.0f; }
            if (!in.ok || in.busy || in.seen <= last_frame + 2) return 0.0f;   // read after the last turn was drawn
            const float off = wrap(in.off);
            if (std::abs(wrap(in.yaw + in.off - world)) > kStill) {
                world = in.yaw + in.off;
                still = in.t;
            }
            const bool settled = in.t - t0 > 1.0 && in.t - still > 0.4;
            if (settled) done = true;
            if (std::abs(off) < (settled ? kEnd : kStep)) return 0.0f;
            last_frame = in.frame;
            turns++;
            sum += off;
            return off;
        }
    };

    // ropehands while swinging: the swing moves the camera up and down too, which is no climbing. The height handed to Climb: the camera's own while the rope
    // hangs still, and while it swings only what the climb sent should have moved (at the speed seen while still). (No game in here: PC test.)
    struct RopeZ
    {
        static constexpr double kHold = 2.0;      // s without a swing before the camera's height counts again
        float  z{ 0.0f }, last{ 0.0f }, speed{ 1.5f };   // speed: m/s at a full push
        double t{ 0.0 }, swung{ -100.0 };
        bool   have{ false };
        bool   calm(double now) const { return now - swung > kHold; }
        void   start() { have = false; swung = -100.0; }
        // hspeed: the camera's level speed (m/s); swing: the left stick's up / down; sent: the climb last sent (-1..1, + up)
        float step(double now, float cam_z, bool cam_ok, float hspeed, float swing, float sent)
        {
            const float dt = have ? std::clamp(float(now - t), 0.0f, 0.1f) : 0.0f;
            t = now;
            if (hspeed > 0.5f || std::abs(swing) > 0.3f) swung = now;
            if (!have) { have = true; z = last = cam_z; return z; }
            const float dz = cam_ok ? cam_z - last : 0.0f;
            if (cam_ok) last = cam_z;
            if (calm(now)) {
                z += dz;
                if (std::abs(sent) > 0.4f && dt > 0.0f && dz * sent > 0.0f) speed += (std::clamp(dz / (sent * dt), 0.3f, 5.0f) - speed) * std::min(1.0f, dt / 0.5f);
            } else z += sent * speed * dt;
            return z;
        }
    };

    // ropehands: the climb speed the game is answered while a hand holds the rope (m/s, + up): what is left of the hand's pull, soon. (PC test.)
    struct RopeFollow
    {
        static constexpr float kRate = 14.0f, kMax = 4.0f, kLeft = 0.8f;   // 1/s; m/s; m at most behind the hand
        static float speed(float want, float dt, float len, float shortest, float longest)
        {
            if (!(dt > 0.0f) || !std::isfinite(want)) return 0.0f;
            float v = std::clamp(want * std::min(kRate, 1.0f / dt), -kMax, kMax);
            if (v > 0.0f) v = std::min(v, std::max(0.0f, (len - shortest) / dt));
            if (v < 0.0f) v = std::max(v, std::min(0.0f, (len - longest) / dt));
            return v;
        }
    };

    // ropeledge: the edge to climb onto from the rope. (PC test.)
    struct Ledge
    {
        static constexpr float kFar = 2.5f, kLower = 0.75f, kHigher = 1.5f;   // m: level distance at most; past the game's own least / most height
        struct Edge { float a[3], b[3], in[3]; };                             // the ends; the way to face it
        // The edge's nearest point: true if it can be climbed from pos (feet). to: level, the way to it; d: level distance; dz: its height over pos.
        static bool reach(const Edge& e, const float* pos, float least, float most, float* pt, float* to, float& d, float& dz)
        {
            const float ex = e.b[0] - e.a[0], ey = e.b[1] - e.a[1], l2 = ex * ex + ey * ey, l = std::sqrt(l2);
            if (!(l > 0.3f)) return false;
            const float inset = std::min(0.3f, l * 0.4f) / l;   // (not at its very end: the game looks for it a little in from the ends)
            const float k = std::clamp(((pos[0] - e.a[0]) * ex + (pos[1] - e.a[1]) * ey) / l2, inset, 1.0f - inset);
            for (int i = 0; i < 3; ++i) pt[i] = e.a[i] + (e.b[i] - e.a[i]) * k;
            const float x = pt[0] - pos[0], y = pt[1] - pos[1], n = std::hypot(e.in[0], e.in[1]);
            d  = std::hypot(x, y);
            dz = pt[2] - pos[2];
            if (!(n > 0.1f) || !std::isfinite(d) || !std::isfinite(dz)) return false;
            if ((x * e.in[0] + y * e.in[1]) / n < -0.2f) return false;        // already past it: the other side
            if (d > 0.2f) { to[0] = x / d; to[1] = y / d; } else { to[0] = e.in[0] / n; to[1] = e.in[1] / n; }
            return d <= kFar && dz >= least - kLower && dz <= most + kHigher;
        }
    };

    // ropeledge: when the game's climb trigger is held to go over the edge. ledge: an edge is there now; top: the rope is as short as it gets; held: a hand on the rope;
    // pull: m pulled and not climbed; open: both hands opened. (PC test.)
    struct OverEdge
    {
        static constexpr float  kPull = 0.4f, kBack = 0.3f;   // m: pulled on; the hand gone up again by this: down, not over
        static constexpr double kHold = 1.5, kGap = 0.3;
        double t0{ -100.0 }, t1{ -100.0 };
        float  peak{ 0.0f };
        bool   on{ false }, by_open{ false };
        bool   step(double t, bool ledge, bool top, bool held, float pull, bool open)
        {
            if (on) {
                peak = held ? std::max(peak, pull) : 0.0f;
                if (t - t0 < kHold && !(held && !by_open && pull < peak - kBack)) return true;
                on = false;
                t1 = t;
            }
            if (t - t1 < kGap) return false;
            by_open = open && ledge;
            if (!by_open && !(top && held && pull > kPull)) return false;
            on   = true;
            t0   = t;
            peak = held ? pull : 0.0f;
            return true;
        }
    };

    // chutehands: the parachute's two handles. A grip pressed by the head takes that side's; how far it is pulled down from its highest: one turns that way, both brake; hands up glides ahead. (PC test.)
    struct ChuteHands
    {
        static constexpr float kUnder = 0.22f, kSlack = 0.04f, kFull = 0.30f;   // m: taken from this far under the head up; slack; a full pull past it
        struct Out { bool take[2]{}, grabbed[2]{}; float pull[2]{}, x{ 0.0f }, y{ 0.0f }; };
        bool  was[2]{ true, true }, hold[2]{}, mine[2]{};
        float top[2]{};
        Out   step(bool on, const bool* grip, const bool* tracked, const float* y, float head)
        {
            Out o;
            for (int h = 0; h < 2; ++h) {
                const bool press = grip[h] && !was[h];
                was[h] = grip[h];
                if (!grip[h]) hold[h] = mine[h] = false;
                if (!on) hold[h] = false;
                if (on && press && tracked[h] && std::isfinite(head) && y[h] > head - kUnder) {
                    hold[h] = mine[h] = o.grabbed[h] = true;
                    top[h]  = y[h];
                }
                o.take[h] = mine[h];   // (still held after the landing: nothing else until let go)
                if (!hold[h] || !tracked[h]) continue;
                top[h]    = std::max(top[h], y[h]);
                o.pull[h] = std::clamp((top[h] - y[h] - kSlack) / kFull, 0.0f, 1.0f);
            }
            o.x = o.pull[0] - o.pull[1];
            // A handle held: full ahead with the hands up, less the further both are pulled, then braked; a turn takes from the way ahead (a stick's round reach).
            if (hold[0] || hold[1]) o.y = std::min(1.0f - 2.0f * std::min(o.pull[0], o.pull[1]), std::sqrt(std::max(0.0f, 1.0f - o.x * o.x)));
            return o;
        }
    };

    // chutegrips: where the two grips hang and how one goes into the fist. World, z up. (PC test.)
    struct ChuteGrip
    {
        static constexpr float kSide = 0.23f, kAhead = 0.34f, kUp = 0.05f;            // m from the head, by the body's heading: hanging there, in sight
        static constexpr float kRiserSide = 0.17f, kRiserAhead = 0.20f, kRiser = 2.0f;   // where its cable goes to
        // The canopy's axes (columns right, ahead, up), turned half round if it glides the other way (v: level speed).
        static bool backward(const float* r, float vx, float vy) { return r[3] * vx + r[4] * vy < 0.0f; }
        static float ease(float u, bool held, float dt) { return std::clamp(u + (held ? dt : -dt) / 0.12f, 0.0f, 1.0f); }
    };
    // What the pad thread and the canopy's draw know, for the grips' draw.
    struct ChuteView
    {
        bool  on{ false }, hold[2]{};             // under the open parachute; 0 right, 1 left
        bool  rot_ok{ false };                    // the canopy was drawn lately
        float rot[9]{ 1, 0, 0, 0, 1, 0, 0, 0, 1 };   // its axes in the world, column by column
        bool  v_ok{ false };
        float vx{ 0.0f }, vy{ 0.0f };             // the camera's level speed
    };

    // ropeswing: a hand on the rope pulled toward the player swings them forward, pushed away back; a pull down is a climb and does not. (PC test.)
    struct RopeSwing
    {
        static constexpr float  kFrom = 0.35f, kFull = 1.0f, kDown = 1.2f;   // m/s: from here, full; level speed over this much of the up / down speed
        static constexpr double kKeep = 0.25;                                // s it goes on after the hand
        int    lead{ -1 };
        double t0{ 0.0 }, until{ 0.0 };
        float  x{ 0.0f }, y{ 0.0f }, z{ 0.0f }, out{ 0.0f };
        float step(double t, int hand, float px, float py, float pz, float fx, float fz)   // hand: the leading one, -1 none; f: level, ahead
        {
            if (hand != lead || hand < 0 || t - t0 > 0.3) {
                lead = hand;
                t0 = t; x = px; y = py; z = pz;
            } else if (t - t0 >= 0.04) {
                const float dt = float(t - t0), pull = -((px - x) * fx + (pz - z) * fz) / dt, vy = std::abs(py - y) / dt;
                t0 = t; x = px; y = py; z = pz;
                if (std::abs(pull) > kFrom && std::abs(pull) > kDown * vy && std::abs(pull) < 8.0f) {
                    out   = std::clamp(pull / kFull, -1.0f, 1.0f);
                    until = t + kKeep;
                }
            }
            if (t > until) out = 0.0f;
            return hand >= 0 ? out : 0.0f;
        }
    };

    // ropehands: both hands opened = let go of the rope (the game's B). Only once a hand has held it, and not in the moment between two hands. (PC test.)
    struct RopeDrop
    {
        static constexpr double kOpen = 0.25, kPress = 0.15, kAgain = 0.6;   // s: open this long; B held; asked again if still on the rope
        bool   held{ false };
        double open_t{ 0.0 };
        void   start() { held = false; }
        bool   step(double t, bool any_hold)      // true: press B
        {
            if (any_hold) { held = true; open_t = t; return false; }
            if (!held) return false;
            const double s = t - open_t - kOpen;
            return s >= 0.0 && std::fmod(s, kAgain) < kPress;
        }
    };

    struct PadIn
    {
        bool  allowed{ false };                   // motion controls, on foot, not the flat screen, no load
        bool  grip[2]{}, tracked[2]{};            // 0 right, 1 left
        float y[2]{};
        float thumb{ 0.0f };
        float swing{ 0.0f };                      // ropehands: the left stick's up / down (the game's swing)
        float x[2]{}, z[2]{}, fx{ 0.0f }, fz{ -1.0f };   // ropeswing: the hands level, and level ahead of the head
    };
    void       note_cam_xy(float x, float y);     // render thread, with note_cam_z
    bool       rope_calm();                       // the rope hangs still: the camera's height tells the climb
    bool       on();                              // ladderclimb
    bool       on_ladder();                       // the game says so (any thread)
    bool       turn_on();                         // ladderturn on|off (saved, default on)
    bool       rope_on();                         // ropehands on|off (saved, default on): the grapple's rope hand over hand
    Climb::Out poll_rope(const PadIn& in, bool rope);   // as poll, for the rope; thumb: the triggers' or the stick's own climb
    ChuteHands::Out poll_chute(const PadIn& in, bool chute, float head_y);   // chutehands; chute: under the open parachute
    ChuteView  chute_view();
    void       note_canopy(const float* rot);     // the canopy's draw: its axes, column by column
    bool       chute_grips();                     // chutegrips on|off (saved, default on): the two grips drawn
    bool       chute_show();                      // chuteshow on|off (saved, default on): the canopy drawn
    bool       arms();                            // ladderarms on|off (saved, default on): the arms and hands drawn on a ladder, on the controllers
    void       note_cam_z(float z);               // render thread, every motion update
    Climb::Out poll(const PadIn& in);             // both pad pollers: same input, same answer
    void       edge_watch();                      // vault (v47), log only: the game's edge check is watched on foot too
    bool       command(const std::string& cmd, const std::string& arg, bool& persist);
    void       draw_menu(std::string& cmds, const std::function<void(const char*)>& hint);
}
