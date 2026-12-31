// ladderclimb (FarCry5Ladder.h): the state behind the pad's polls, the log, the switch.
#include "FarCry5Ladder.h"
#include "FarCry5RopeHand.h"
#include "FarCry5Suit.h"
#include "FarCry5Vault.h"
#include "FarCry5HandActs.h"
#include "FarCry5HandActs2.h"
#include "FarCry5Lua.h"

#include <imgui.h>
#include <spdlog/spdlog.h>

#include <safetyhook.hpp>
#include <windows.h>

#include <chrono>
#include <cstring>
#include <mutex>

namespace fc5::ladder
{
    namespace
    {
        std::atomic<bool>    g_on{ true };
        std::atomic<float>   g_cam_z{ 0.0f };
        std::atomic<int64_t> g_cam_t{ 0 };
        std::mutex           g_mtx;
        Climb                g_c;
        bool                 g_was = false;
        double               g_t0 = 0.0, g_log_t = 0.0;
        float                g_z0 = 0.0f;
        int                  g_grabs = 0, g_said = 0, g_flips = 0;

        double now_s() { return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count(); }
        bool   say() { return g_said < 600 && ++g_said; }
    }

    bool on() { return g_on.load(); }
    bool on_ladder() { return fc5::lua::ladder_state() == 1; }

    void note_cam_z(float z)
    {
        g_cam_z = z;
        g_cam_t = int64_t(now_s() * 1000.0);
    }

    Climb::Out poll(const PadIn& p)
    {
        std::lock_guard _{ g_mtx };
        const double t      = now_s();
        const bool   ladder = p.allowed && on_ladder();
        Climb::In    in{};
        in.on     = ladder && g_on.load();
        in.cam_ok = int64_t(t * 1000.0) - g_cam_t.load() < 250;
        in.cam_z  = g_cam_z.load();
        in.thumb  = p.thumb;
        in.t      = t;
        for (int h = 0; h < 2; ++h) {
            in.grip[h]    = p.grip[h];
            in.tracked[h] = p.tracked[h];
            in.y[h]       = p.y[h];
        }
        const float hand = g_c.hand_sum, cam = g_c.cam_sum;
        const auto  out  = g_c.step(in);
        if (ladder != g_was) {
            g_was = ladder;
            if (ladder) {
                g_t0    = t;
                g_z0    = in.cam_z;
                g_grabs = g_flips = 0;
                if (say()) spdlog::info("[Ladder] on a ladder (the game says so) at height {:.2f}: {}", in.cam_z,
                                        g_on.load() ? "grip and pull down to climb, both hands off hangs, the thumbstick climbs too" : "ladderclimb off");
            } else if (say())
                spdlog::info("[Ladder] off the ladder after {:.1f} s: {:+.2f} m, {} grabs; the hands pulled {:+.2f} m, the game climbed {:+.2f} m", t - g_t0, in.cam_z - g_z0, g_grabs, hand, cam);
        }
        if (!in.on) return out;
        for (int h = 0; h < 2; ++h)
            if (out.grabbed[h]) {
                g_grabs++;
                if (say()) spdlog::info("[Ladder] {} hand took hold (hand height {:.2f}, camera {:.2f}, still to climb {:+.2f} m)", h ? "left" : "right", p.y[h], in.cam_z, g_c.want);
            }
        if (g_c.flips != g_flips) {
            g_flips = g_c.flips;
            if (say()) spdlog::info("[Ladder] the game climbs the other way on this ladder: the stick turned round");
        }
        if ((out.push || g_c.lead >= 0 || std::abs(p.thumb) > 0.3f) && t - g_log_t > 0.25 && say()) {
            g_log_t = t;
            spdlog::info("[Ladder] lead {}, pulled {:+.2f} m, climbed {:+.2f} m (camera {:.2f}), left {:+.2f} m, stick {:+.2f}{}", g_c.lead < 0 ? "none" : g_c.lead ? "left" : "right", g_c.hand_sum, g_c.cam_sum,
                         in.cam_z, g_c.want, out.push ? out.stick : 0.0f, std::abs(p.thumb) > 0.3f ? " (the thumbstick climbs)" : "");
        }
        return out;
    }

    static std::atomic<bool> g_arms{ true }, g_turn{ true }, g_rope_on{ true };
    bool turn_on() { return g_turn.load(); }
    bool rope_on() { return g_rope_on.load(); }

    // ropehands: is the rope swinging (the camera's level speed, over 50 ms or more)
    static std::atomic<float>   g_hspeed{ 0.0f }, g_vx{ 0.0f }, g_vy{ 0.0f };
    static std::atomic<int64_t> g_xy_t{ 0 };
    static std::atomic<bool>    g_calm{ true };
    bool rope_calm() { return g_calm.load(); }
    void note_cam_xy(float x, float y)
    {
        static float  x0 = 0.0f, y0 = 0.0f;
        static double t0 = 0.0;
        const double  t  = now_s();
        g_xy_t           = int64_t(t * 1000.0);
        if (t - t0 < 0.05) return;
        const float v = std::hypot(x - x0, y - y0) / float(t - t0);
        const bool  ok = t - t0 < 0.5 && std::isfinite(v);
        g_hspeed      = ok ? v : 0.0f;
        g_vx          = ok ? (x - x0) / float(t - t0) : 0.0f;
        g_vy          = ok ? (y - y0) / float(t - t0) : 0.0f;
        x0 = x;
        y0 = y;
        t0 = t;
    }

    // ropehands: the game's climb speed on the rope (FC_m64+0x1FB0560: float(locomotion, dt)), answered by the hands while they hold it.
    static safetyhook::InlineHook g_climb_hook{};
    static std::atomic<int64_t>   g_hands_t{ 0 };        // ms: a hand held the rope
    static std::atomic<float>     g_pull{ 0.0f };        // m: pulled, not climbed yet
    static std::atomic<float>     g_len{ 0.0f }, g_len_min{ 0.0f }, g_len_max{ 0.0f }, g_went{ 0.0f }, g_v{ 0.0f };
    static std::atomic<int>       g_calls{ 0 };
    static std::atomic<bool>      g_swing_on{ true };

    static std::atomic<bool>      g_grip_on{ true };
    static std::mutex             g_rv_mtx;
    static RopeView               g_rv;
    static double                 g_rv_t = -100.0, g_hook_t = -100.0;
    bool     rope_grip() { return g_grip_on.load(); }
    RopeView rope_view()
    {
        const double    t = now_s();
        std::lock_guard _{ g_rv_mtx };
        RopeView        v = g_rv;
        v.on      = v.on && t - g_rv_t < 0.3;
        v.hook_ok = t - g_hook_t < 0.5;
        v.len     = g_len.load();
        return v;
    }

    static RopeLines              g_lines;                 // under g_rv_mtx
    static std::atomic<uint8_t*>  g_rope_at{ nullptr };
    // The game's rope (its solver at +0x20): the corners of its taut way and its simulated points. No C++ objects in here (__try).
    static bool read_lines(uint8_t* rope, RopeLines* o)
    {
        __try {
            uint8_t* const s = rope + 0x20;
            uint8_t* const sim = *reinterpret_cast<uint8_t**>(s + 0xD8);
            for (int k = 0; k < 2; ++k) {
                o->n[k] = 0;
                if (k && !sim) continue;
                const uint8_t* arr    = k ? sim + 0x110 : s + 0x130;
                const uint8_t* p      = *reinterpret_cast<uint8_t* const*>(arr);
                const uint32_t n      = *reinterpret_cast<const uint32_t*>(arr + 12) & 0x7FFFFFFFu;
                const size_t   stride = k ? 72 : 24, off = k ? 0 : 8;
                if (!p || n < 2 || n > 512) continue;
                for (uint32_t i = 0; i < n; ++i) memcpy(o->p[k][i], p + i * stride + off, 12);
                o->n[k] = int(n);
            }
            return o->n[0] > 1 || o->n[1] > 1;
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            o->n[0] = o->n[1] = 0;
            return false;
        }
    }
    bool rope_lines(RopeLines& at_update, RopeLines& now)
    {
        at_update.n[0] = at_update.n[1] = now.n[0] = now.n[1] = 0;
        {
            std::lock_guard _{ g_rv_mtx };
            if (now_s() - g_hook_t > 0.2) return false;
            for (int k = 0; k < 2; ++k) {
                at_update.n[k] = g_lines.n[k];
                std::memcpy(at_update.p[k], g_lines.p[k], sizeof(float) * 3 * size_t(g_lines.n[k]));
            }
        }
        if (uint8_t* r = g_rope_at.load()) read_lines(r, &now);
        return true;
    }

    static std::atomic<int64_t>   g_over_t{ 0 };         // ms: ropeledge holds the trigger: the game's own climb meanwhile

    static std::atomic<float> g_pulse{ 0.0f };   // log: the climb trigger's pulse (s)

    // ropelt: the trigger that goes down, held (0..1). The game's own way down is its trigger value (locomotion +0x20) x its climb speed x its factor for down, for as long as
    // it is held; but that value drops to nothing while the trigger is still down. Put back for the call: the game's own speed, stopped by the rope's end as ever.
    static std::atomic<float>   g_down{ 0.0f };
    static std::atomic<int64_t> g_down_t{ 0 };
    static std::atomic<float>   g_down_in{ 0.0f }, g_down_v{ 0.0f };   // log: the game's own value, the speed it answered
    static std::atomic<int>     g_down_lost{ 0 }, g_down_calls{ 0 };

    static float __fastcall hk_climb(uint8_t* loco, float dt)
    {
        const int64_t ms    = int64_t(now_s() * 1000.0);
        const float   down  = ms - g_down_t.load() < 150 && ms - g_over_t.load() > 150 ? g_down.load() : 0.0f;
        const bool    hands = ms - g_hands_t.load() < 150 && ms - g_over_t.load() > 150;
        g_calls++;
        uint8_t* rope = loco ? *reinterpret_cast<uint8_t**>(loco + 0x10) : nullptr;
        if (rope && loco[0x18]) {
            g_len     = *reinterpret_cast<float*>(loco + 0x4C);
            g_len_min = *reinterpret_cast<float*>(loco + 0x48);
            g_len_max = *reinterpret_cast<float*>(rope + 0x230);
            const float* hook = reinterpret_cast<float*>(rope + 0x2B8);
            if (std::isfinite(hook[0] + hook[1] + hook[2])) {
                std::lock_guard _{ g_rv_mtx };
                std::memcpy(g_rv.hook, hook, 12);
                read_lines(rope, &g_lines);
                g_rope_at = rope;
                g_hook_t = now_s();
            }
            if (down > 0.0f) {
                float&      in  = *reinterpret_cast<float*>(loco + 0x20);
                const float was = in;
                in              = std::min(was, -down);
                float       v   = g_climb_hook.call<float>(loco, dt);
                in              = was;
                if (v > -0.5f) v = std::max(-4.0f * down, std::min(0.0f, (g_len.load() - g_len_max.load()) / std::max(dt, 0.001f)));   // (4 m/s: the game's own, by the log)
                g_down_in       = was;
                g_down_v        = v;
                g_v             = v;
                g_down_calls++;
                if (was > -0.05f) g_down_lost++;
                g_went.fetch_add(v * dt);
                return v;
            }
            if (hands) {
                const float v = RopeFollow::speed(g_pull.load(), dt, g_len.load(), g_len_min.load(), g_len_max.load());
                g_pull.fetch_add(-v * dt);
                g_went.fetch_add(v * dt);
                g_v = v;
                *reinterpret_cast<float*>(loco + 0x1C8) = 0.0f;   // the trigger's own pulse starts over after the hands, as after a release
                return v;
            }
        }
        g_v = 0.0f;
        const float r = g_climb_hook.call<float>(loco, dt);
        if (rope) g_pulse = *reinterpret_cast<float*>(loco + 0x1C8);
        return r;
    }

    // ropeledge: the game's edge check (FC_m64+0x20DE760), asked again near the top of the rope.
    static safetyhook::InlineHook g_edge_hook{};
    static std::atomic<int64_t>   g_rope_t{ 0 }, g_edge_t{ 0 };   // ms: on the rope; an edge can be climbed
    static std::atomic<bool>      g_ledge_on{ true };

    struct EdgeSaw { int n = 0, best = -1; float d = 0, dz = 0, face = 0, least = 0, most = 0, far2 = 0, angle = 0; bool again = false, fault = false; };


    static bool edge_again(uint8_t* q, void* list, EdgeSaw& s, bool ask)   // ask: false only looks (log)
    {
        __try {
            const uint8_t* e = *reinterpret_cast<uint8_t**>(list);
            s.n     = int((*reinterpret_cast<uint64_t*>(static_cast<uint8_t*>(list) + 8) >> 32) & 0x7FFFFFFF);
            s.least = *reinterpret_cast<float*>(q + 0x94);
            s.most  = *reinterpret_cast<float*>(q + 0x98);
            s.far2  = *reinterpret_cast<float*>(q + 0xA4);
            s.angle = *reinterpret_cast<float*>(q + 0xB8);
            if (!e || s.n <= 0 || s.n > 4096) return false;
            const float* pos = reinterpret_cast<float*>(q + 0x40);
            float        pt[3]{}, to[2]{}, bd = 1e9f;
            bool         ok = false;
            for (int i = 0; i < s.n; ++i, e += 0x60) {
                if (!e[0x54]) continue;
                Ledge::Edge g;
                std::memcpy(g.in, e + 0x30, 12);
                std::memcpy(g.a, e + 0x3C, 12);
                std::memcpy(g.b, e + 0x48, 12);
                float      p[3]{}, w[2]{}, d = 1e9f, dz = 0.0f;
                const bool r = Ledge::reach(g, pos, s.least, s.most, p, w, d, dz);
                if (r < ok || (r == ok && !(d < bd))) continue;   // one in reach before any other, the nearest of them; else the nearest for the log
                ok     = r;
                bd     = d;
                s.best = i;
                s.d    = d;
                s.dz   = dz;
                const float* f = reinterpret_cast<float*>(q + 0x58);
                s.face = std::acos(std::clamp(f[0] * w[0] + f[1] * w[1], -1.0f, 1.0f)) * 57.29578f;
                std::memcpy(pt, p, 12);
                std::memcpy(to, w, 8);
            }
            if (!ok || !ask) return false;
            uint8_t keep[0xBC - 0x58];
            std::memcpy(keep, q + 0x58, sizeof(keep));
            float* f = reinterpret_cast<float*>(q + 0x58);
            f[0] = to[0]; f[1] = to[1]; f[2] = 0.0f;
            const float* eye = reinterpret_cast<float*>(q + 0x78);
            float        lx = pt[0] - eye[0], ly = pt[1] - eye[1], lz = pt[2] - eye[2];
            const float  l = std::sqrt(lx * lx + ly * ly + lz * lz);
            if (l > 0.01f) {
                float* look = reinterpret_cast<float*>(q + 0x84);
                look[0] = lx / l; look[1] = ly / l; look[2] = lz / l;
            }
            *reinterpret_cast<float*>(q + 0x94) = s.least - Ledge::kLower;
            *reinterpret_cast<float*>(q + 0x98) = s.most + Ledge::kHigher;
            *reinterpret_cast<float*>(q + 0xA4) = std::max(s.far2, (Ledge::kFar + 0.1f) * (Ledge::kFar + 0.1f));
            *reinterpret_cast<float*>(q + 0xB8) = 180.0f;
            s.again = g_edge_hook.call<bool>(q, list);
            std::memcpy(q + 0x58, keep, sizeof(keep));   // (what it found is kept past +0xD0)
            return s.again;
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            s.fault = true;
            return false;
        }
    }

    static bool __fastcall hk_edge(uint8_t* q, void* list)
    {
        const bool    own = g_edge_hook.call<bool>(q, list);
        const int64_t now = int64_t(now_s() * 1000.0);
        if (q && list && now - g_rope_t.load() > 150 && fc5::vault::since_fired() < 1.0) {   // vault (v47), log only
            static std::atomic<int64_t> vsaid{ 0 };
            static std::atomic<int>     vlines{ 0 };
            if (now - vsaid.load() > 200 && vlines.load() < 200) {
                vsaid = now;
                vlines++;
                EdgeSaw v;
                edge_again(q, list, v, false);
                spdlog::info("[Vault] the game's edge check: {}; {} known, nearest {:.2f} m off, {:+.2f} m over the feet, {:.0f} deg from the way the body faces (its limits: {:.2f} m, {:+.2f} to {:+.2f} m, {:.0f} deg)", own ? "YES" : "no", v.n,
                             v.best < 0 ? -1.0f : v.d, v.dz, v.face, std::sqrt(std::max(0.0f, v.far2)), v.least, v.most, v.angle);
            }
        }
        if (!g_ledge_on.load() || now - g_rope_t.load() > 150 || g_len.load() > g_len_min.load() + 2.0f || !q || !list) return own;
        EdgeSaw s;
        const bool again = edge_again(q, list, s, !own);
        const bool r     = own || again;
        if (s.fault) {
            g_ledge_on = false;
            spdlog::error("[Rope] ropeledge: a fault reading the game's edges: off for this session");
            return own;
        }
        if (r) g_edge_t = now;
        static std::atomic<int64_t> said{ 0 };
        static std::atomic<int>     lines{ 0 };
        if ((own || s.n > 0) && now - said.load() > 300 && lines.load() < 400) {
            said = now;
            lines++;
            if (own) spdlog::info("[Rope] edge: the game's own check found one: {} known, nearest {:.2f} m off, {:+.2f} m over the feet, {:.0f} deg from the way the body faces; level speed {:.1f} m/s, the trigger's pulse {:.2f}, {}", s.n, s.best < 0 ? -1.0f : s.d, s.dz, s.face,
                                  g_hspeed.load(), g_pulse.load(), now - g_over_t.load() < 150 ? "the climb trigger held" : "no trigger");
            else
                spdlog::info("[Rope] edge: {} of them, nearest {:.2f} m off, {:+.2f} m over the feet, {:.0f} deg from the way the body faces (the game's limits: {:.2f} m, {:+.2f} to {:+.2f} m, {:.0f} deg): {}", s.n, s.best < 0 ? -1.0f : s.d,
                             s.dz, s.face, std::sqrt(std::max(0.0f, s.far2)), s.least, s.most, s.angle, s.again ? "can be climbed, asked again facing it" : "no climb");
        }
        return r;
    }

    static void edge_install(uint8_t* base)
    {
        static const uint8_t kFn[]{ 0x4C, 0x8B, 0xDC, 0x55, 0x53, 0x41, 0x54, 0x41, 0x56, 0x41, 0x57, 0x49, 0x8D, 0xAB, 0xD8, 0xFE, 0xFF, 0xFF, 0x48, 0x81, 0xEC, 0x00, 0x02, 0x00, 0x00 };
        if (std::memcmp(base + 0x20DE760, kFn, sizeof(kFn)) == 0) g_edge_hook = safetyhook::create_inline(base + 0x20DE760, reinterpret_cast<void*>(&hk_edge));
        if (g_edge_hook) spdlog::info("[Rope] ropeledge: the game's edge check (FC_m64.dll+0x20de760) helped at the top of the rope");
        else spdlog::error("[Rope] ropeledge: the game's edge check not found: climbing over the edge as the game does it");
    }

    static bool climb_hooked()
    {
        static bool tried = false;
        if (!tried) {
            tried = true;
            uint8_t* base = reinterpret_cast<uint8_t*>(GetModuleHandleA("FC_m64.dll"));
            static const uint8_t kFn[]{ 0x40, 0x53, 0x48, 0x83, 0xEC, 0x40, 0x0F, 0x29, 0x74, 0x24, 0x30, 0x48, 0x8B, 0xD9, 0x0F, 0x29, 0x7C, 0x24, 0x20, 0x0F, 0x28, 0xF9, 0xE8, 0xE5, 0x2E, 0x00, 0x00 };
            static const uint8_t kSpeed[]{ 0x40, 0x53, 0x48, 0x83, 0xEC, 0x30, 0x48, 0x83, 0x79, 0x10, 0x00, 0x48, 0x8B, 0xD9 };
            if (base && std::memcmp(base + 0x1FB0560, kFn, sizeof(kFn)) == 0 && std::memcmp(base + 0x1FB3460, kSpeed, sizeof(kSpeed)) == 0)
                g_climb_hook = safetyhook::create_inline(base + 0x1FB0560, reinterpret_cast<void*>(&hk_climb));
            if (g_climb_hook) edge_install(base);
            if (g_climb_hook) spdlog::info("[Rope] the game's climb speed (FC_m64.dll+0x1fb0560) follows the hands");
            else spdlog::error("[Rope] the game's climb speed not found: the hands climb with the triggers");
        }
        return bool(g_climb_hook);
    }

    void edge_watch()
    {
        static std::atomic<bool> done{ false };
        if (done.exchange(true)) return;
        std::lock_guard _{ g_mtx };
        climb_hooked();
    }

    Climb::Out poll_rope(const PadIn& p, bool rope)
    {
        static Climb  c;
        static RopeZ  rz;
        static RopeDrop rd;
        static bool   dropping = false;
        static float  sent = 0.0f;
        static bool   was = false;
        static double t0 = 0.0, log_t = 0.0;
        static float  z0 = 0.0f;
        static int    grabs = 0;
        std::lock_guard _{ g_mtx };
        const double t = now_s();
        Climb::In    in{};
        in.on     = rope && p.allowed && g_rope_on.load();
        in.cam_ok = int64_t(t * 1000.0) - g_cam_t.load() < 250;
        in.cam_z  = g_cam_z.load();
        in.thumb  = p.thumb;
        in.t      = t;
        for (int h = 0; h < 2; ++h) {
            in.grip[h]    = p.grip[h];
            in.tracked[h] = p.tracked[h];
            in.y[h]       = p.y[h];
        }
        const float real_z = in.cam_z;
        const bool  direct = in.on && climb_hooked();
        if (direct) in.cam_ok = false;   // no climb by the triggers: Climb only follows the hands
        static RopeSwing rs;
        if (in.on) {
            if (!was) { rz.start(); rd.start(); sent = 0.0f; dropping = false; }
            in.cam_z = rz.step(t, real_z, in.cam_ok, int64_t(t * 1000.0) - g_xy_t.load() < 250 ? g_hspeed.load() : 0.0f, p.swing, sent);
            g_calm   = rz.calm(t);
        } else g_calm = true;
        const float hand = c.hand_sum, cam = c.cam_sum;
        auto        out  = c.step(in);
        out.drop         = in.on && rd.step(t, c.hold[0] || c.hold[1]);
        {
            std::lock_guard l{ g_rv_mtx };
            g_rv.on = in.on;
            for (int h = 0; h < 2; ++h) g_rv.hold[h] = in.on && c.hold[h];
            g_rv_t = t;
        }
        if (direct) {
            {   // ropelt
                static bool   down_was = false;
                static float  len0 = 0.0f;
                static double dt0 = 0.0, dt_log = 0.0;
                const bool    down = p.thumb < -0.3f;
                g_down             = down ? std::min(1.0f, -p.thumb) : 0.0f;
                g_down_t           = int64_t(t * 1000.0);
                if (down && !down_was) { len0 = g_len.load(); dt0 = dt_log = t; g_down_lost = g_down_calls = 0; }
                if ((down && t - dt_log > 0.5) || (!down && down_was)) {
                    dt_log = t;
                    if (say()) spdlog::info("[Rope] ropelt: {} {:.1f} s: rope {:.2f} -> {:.2f} m (at most {:.2f}), {:+.2f} m/s; the game's own trigger value {:+.2f}, dropped in {} of {} calls",
                                            down ? "going down, held" : "let go after", t - dt0, len0, g_len.load(), g_len_max.load(), g_down_v.load(), g_down_in.load(), g_down_lost.load(), g_down_calls.load());
                }
                down_was = down;
            }
            const bool held = c.lead >= 0 && std::abs(p.thumb) < 0.3f;   // (the triggers and the right stick stay the game's own climb)
            if (!was) { g_pull = 0.0f; g_went = 0.0f; }
            const float up = was ? c.hand_sum - hand : 0.0f;
            if (held) {
                g_pull    = std::clamp(g_pull.load() + up, -RopeFollow::kLeft, RopeFollow::kLeft);
                g_hands_t = int64_t(t * 1000.0);
            } else g_pull = 0.0f;
            g_rope_t = int64_t(t * 1000.0);
            static OverEdge oe;
            if (!was) oe = {};
            const bool ledge = g_ledge_on.load() && int64_t(t * 1000.0) - g_edge_t.load() < 250;
            const bool over  = oe.step(t, ledge, g_ledge_on.load() && g_len.load() < g_len_min.load() + 0.15f, held, g_pull.load(), out.drop);
            if (over && oe.t0 == t && say()) spdlog::info("[Rope] over the edge (the climb trigger held): {}, rope {:.2f} m, an edge {}", oe.by_open ? "both hands open" : "pulled on at the top", g_len.load(), ledge ? "there" : "not seen");
            out.over = over;
            if (over) g_over_t = int64_t(t * 1000.0);
            if (ledge || (over && oe.by_open)) out.drop = false;   // an edge there: climbed, not dropped
            const int h = c.lead;
            out.swing   = g_swing_on.load() ? rs.step(t, h, h >= 0 ? p.x[h] : 0.0f, h >= 0 ? p.y[h] : 0.0f, h >= 0 ? p.z[h] : 0.0f, p.fx, p.fz) : 0.0f;
        }
        if (out.drop && !dropping && say()) spdlog::info("[Rope] both hands open: let go of the rope (pad B)");
        dropping         = out.drop;
        sent             = out.push ? out.stick * float(c.sign) : 0.0f;
        if (in.on != was) {
            was = in.on;
            if (was) {
                t0    = t;
                z0    = in.cam_z;
                grabs = 0;
                if (say()) spdlog::info("[Rope] on the rope at height {:.2f}: grip and pull down to climb, both hands open lets go of the rope, triggers and right stick climb too", in.cam_z);
            } else if (say())
                spdlog::info("[Rope] off the rope after {:.1f} s: {:+.2f} m, {} grabs; the hands pulled {:+.2f} m, the game moved {:+.2f} m", t - t0, in.cam_z - z0, grabs, hand, cam);
        }
        if (!in.on) return out;
        for (int h = 0; h < 2; ++h)
            if (out.grabbed[h]) {
                grabs++;
                if (say()) spdlog::info("[Rope] {} hand took hold (hand height {:.2f}, camera {:.2f}, still to climb {:+.2f} m)", h ? "left" : "right", p.y[h], in.cam_z, c.want);
            }
        if (direct) {
            if ((c.lead >= 0 || std::abs(p.swing) > 0.2f) && t - log_t > 0.25 && say()) {
                log_t = t;
                spdlog::info("[Rope] by hand: lead {}, pulled {:+.2f} m, climbed {:+.2f} m ({:+.2f} m/s, still {:+.2f} m), rope {:.2f} m ({:.2f} to {:.2f}), camera {:.2f}, level speed {:.1f} m/s, swing hand {:+.2f} stick {:+.2f}, game asked {} times",
                             c.lead < 0 ? "none" : c.lead ? "left" : "right", c.hand_sum, g_went.load(), g_v.load(), g_pull.load(), g_len.load(), g_len_min.load(), g_len_max.load(), real_z, g_hspeed.load(), out.swing, p.swing, g_calls.exchange(0));
            }
            return out;
        }
        if ((out.push || c.lead >= 0) && t - log_t > 0.25 && say()) {
            log_t = t;
            spdlog::info("[Rope] lead {}, pulled {:+.2f} m, moved {:+.2f} m (camera {:.2f}), left {:+.2f} m, climb {:+.2f}, turned round {} times; {} (level speed {:.1f} m/s, swing stick {:+.2f}), climb speed {:.2f} m/s", c.lead < 0 ? "none" : c.lead ? "left" : "right", c.hand_sum, c.cam_sum,
                         real_z, c.want, out.push ? out.stick : 0.0f, c.flips, rz.calm(t) ? "hanging still" : "swinging", g_hspeed.load(), p.swing, rz.speed);
        }
        return out;
    }
    bool arms() { return g_arms.load(); }

    // chutehands, chuteshow.
    static std::atomic<bool> g_chute_on{ true }, g_chute_show{ true }, g_chute_grips{ true };
    static std::mutex        g_view_mtx;
    static ChuteView         g_view;
    static double            g_view_t = -100.0, g_rot_t = -100.0;
    bool                     chute_grips() { return g_chute_grips.load() && g_chute_on.load(); }
    void                     note_canopy(const float* rot)
    {
        for (int i = 0; i < 9; ++i) if (!std::isfinite(rot[i])) return;
        std::lock_guard _{ g_view_mtx };
        std::memcpy(g_view.rot, rot, sizeof(g_view.rot));
        g_rot_t = now_s();
    }
    ChuteView                chute_view()
    {
        const double    t = now_s();
        std::lock_guard _{ g_view_mtx };
        ChuteView       v = g_view;
        v.on     = v.on && t - g_view_t < 0.3;
        v.rot_ok = t - g_rot_t < 0.3;
        v.v_ok   = int64_t(t * 1000.0) - g_xy_t.load() < 250;
        v.vx     = g_vx.load();
        v.vy     = g_vy.load();
        return v;
    }
    bool                     chute_show() { return g_chute_show.load(); }
    ChuteHands::Out          poll_chute(const PadIn& p, bool chute, float head_y)
    {
        static ChuteHands c;
        static bool       was = false;
        static double     log_t = 0.0;
        static int        lines = 0;
        std::lock_guard   _{ g_mtx };
        const double      t  = now_s();
        const bool        on = chute && p.allowed && g_chute_on.load();
        const auto        o  = c.step(on, p.grip, p.tracked, p.y, head_y);
        {
            std::lock_guard l{ g_view_mtx };
            g_view.on = on;
            for (int h = 0; h < 2; ++h) g_view.hold[h] = c.hold[h];
            g_view_t = t;
        }
        if (on != was) {
            was = on;
            spdlog::info("[Chute] {}", on ? "the parachute is open: grip by the head takes a handle; hands up glides ahead, pull one to turn, both to brake" : "the handles are gone (landed, or cut)");
        }
        for (int h = 0; h < 2; ++h)
            if (o.grabbed[h]) spdlog::info("[Chute] {} handle taken, {:+.2f} m from the head", h ? "left" : "right", p.y[h] - head_y);
        if ((c.hold[0] || c.hold[1]) && t - log_t > 0.25 && lines < 600) {
            log_t = t;
            lines++;
            spdlog::info("[Chute] pulled right {:.2f} left {:.2f}: left stick {:+.2f} {:+.2f}, level speed {:.1f} m/s", o.pull[0], o.pull[1], o.x, o.y, g_hspeed.load());
        }
        return o;
    }

    bool command(const std::string& cmd, const std::string& arg, bool& persist)
    {
        if (fc5::vault::command(cmd, arg, persist)) return true;
        if (cmd == "ladderturn" || cmd == "ropehands") {
            (cmd == "ladderturn" ? g_turn : g_rope_on) = arg.empty() || arg == "on" || arg == "1" || arg == "true";
            persist = true;
            return true;
        }
        if (cmd == "chutehands" || cmd == "chuteshow") {
            (cmd == "chutehands" ? g_chute_on : g_chute_show) = arg.empty() || arg == "on" || arg == "1" || arg == "true";
            persist = true;
            return true;
        }
        if (cmd == "suitarms" || cmd == "suitflip") {
            (cmd == "suitarms" ? fc5::suit::g_on : fc5::suit::g_flip) = arg.empty() || arg == "on" || arg == "1" || arg == "true";
            persist = true;
            return true;
        }
        if (cmd == "ropegrip") {
            g_grip_on = arg.empty() || arg == "on" || arg == "1" || arg == "true";
            persist   = true;
            return true;
        }
        if (cmd == "chutegrips") {
            g_chute_grips = arg.empty() || arg == "on" || arg == "1" || arg == "true";
            persist       = true;
            return true;
        }
        if (cmd == "ropeledge") {
            g_ledge_on = arg.empty() || arg == "on" || arg == "1" || arg == "true";
            persist    = true;
            return true;
        }
        if (cmd == "ropeswing") {
            g_swing_on = arg.empty() || arg == "on" || arg == "1" || arg == "true";
            persist    = true;
            return true;
        }
        if (cmd == "ladderarms") {
            g_arms  = arg.empty() || arg == "on" || arg == "1" || arg == "true";
            persist = true;
            return true;
        }
        if (cmd != "ladderclimb") return false;
        g_on    = arg.empty() || arg == "on" || arg == "1" || arg == "true";
        persist = true;
        return true;
    }

    void draw_menu(std::string& cmds, const std::function<void(const char*)>& hint)
    {
        fc5::acts::draw_menu(cmds, hint);
        fc5::acts2::draw_menu(cmds, hint);
        bool vh = fc5::vault::on();
        if (ImGui::Checkbox("Vault and climb with your hands##vaulthands", &vh)) cmds += vh ? "vaulthands on\n" : "vaulthands off\n";
        hint("Put a hand on top of a railing or a low wall, grip and push down to go over it. A high wall takes both hands, pulled down. In the air, grip a ledge with both hands to catch it. Right A still vaults.");
        bool hw = fc5::vault::walls_on();
        if (ImGui::Checkbox("Hands stop at walls##handwalls", &hw)) cmds += hw ? "handwalls on\n" : "handwalls off\n";
        hint("On foot your hands stay on the surface of walls, tables and other solid things instead of going through them. Off: they go through.");
        bool v = g_on.load();
        if (ImGui::Checkbox("Ladders: climb hand over hand##ladderclimb", &v)) cmds += v ? "ladderclimb on\n" : "ladderclimb off\n";
        hint("On a ladder, grip and pull down to climb, push up to climb down, then reach with the other hand. Let go with both hands and you hang there. The "
             "thumbstick still climbs. Off: the thumbstick only.");
        bool tn = g_turn.load();
        if (ImGui::Checkbox("Ladders: turn the view to the ladder when getting on##ladderturn", &tn)) cmds += tn ? "ladderturn on\n" : "ladderturn off\n";
        hint("Getting on from the top, the game turns round to face the rungs. The view turns with it, in steps. Off: the view stays where it was.");
        bool rp = g_rope_on.load();
        if (ImGui::Checkbox("Grapple rope: climb hand over hand##ropehands", &rp)) cmds += rp ? "ropehands on\n" : "ropehands off\n";
        hint("On the grapple's rope, grip and pull down to climb, push up to go down. Once you hold it, open both hands to let go of the rope and drop or leap off. The triggers and the right stick still climb. Off: left X lets go.");
        if (rp) {
            bool gr = g_grip_on.load();
            if (ImGui::Checkbox("Grapple rope: your hand holds on to the rope##ropegrip", &gr)) cmds += gr ? "ropegrip on\n" : "ropegrip off\n";
            hint("While you grip, your hand is drawn on the rope with the rope through its fist, at your controller's height. Off: the hand stays on the controller, beside the rope.");
            bool lg = g_ledge_on.load();
            if (ImGui::Checkbox("Grapple rope: climb over the edge at the top##ropeledge", &lg)) cmds += lg ? "ropeledge on\n" : "ropeledge off\n";
            hint("At the top of the rope beside an edge, keep pulling or open both hands to climb over it. Off: only the game's own prompt (right A), and opening both hands drops you.");
            bool sw = g_swing_on.load();
            if (ImGui::Checkbox("Grapple rope: swing with the arms##ropeswing", &sw)) cmds += sw ? "ropeswing on\n" : "ropeswing off\n";
            hint("Holding the rope, pull your hand toward you to swing forward, push it away to swing back. The left stick swings too.");
        }
        bool ch = g_chute_on.load();
        if (ImGui::Checkbox("Parachute: steer with its handles##chutehands", &ch)) cmds += ch ? "chutehands on\n" : "chutehands off\n";
        hint("Under the open parachute, reach up beside your head and grip to take a handle. Holding one with your hands up glides ahead at full speed. Pull the right one down to turn right, the left one to turn left, both to slow down and brake. The left stick still steers.");
        bool cg = g_chute_grips.load();
        if (ImGui::Checkbox("Parachute: show the two handles##chutegrips", &cg)) cmds += cg ? "chutegrips on\n" : "chutegrips off\n";
        hint("Two grips on cables hang beside your head under the open parachute; the one you take is in your hand.");
        bool cs = g_chute_show.load();
        if (ImGui::Checkbox("Parachute: show the canopy##chuteshow", &cs)) cmds += cs ? "chuteshow on\n" : "chuteshow off\n";
        hint("The canopy was hidden together with your body. On: whatever of it reaches well above your head is drawn. Off: hidden, as before.");
        bool sa = fc5::suit::g_on.load();
        if (ImGui::Checkbox("Wingsuit: fly with your arms##suitarms", &sa)) cmds += sa ? "suitarms on\n" : "suitarms off\n";
        hint("Hold your arms out to the sides like wings. Tilt them to turn toward the lower hand, lower both to dive, raise both to pull up. The left stick still steers.");
        if (sa) {
            bool sf = fc5::suit::g_flip.load();
            if (ImGui::Checkbox("Wingsuit: up and down the other way round##suitflip", &sf)) cmds += sf ? "suitflip on\n" : "suitflip off\n";
            hint("If raising your arms makes you dive, tick this.");
        }
        bool a = g_arms.load();
        if (ImGui::Checkbox("Ladders: show your arms and hands##ladderarms", &a)) cmds += a ? "ladderarms on\n" : "ladderarms off\n";
        hint("On a ladder your body, arms and hands stay visible, the hands on your controllers. Needs the body and arms on. Off: hidden, as before.");
    }
}
