// vault, handwalls (FarCry5Vault.h): the rays round the hands, the state behind the pad's polls, the log, the switches.
#include "FarCry5Vault.h"
#include "FarCry5GameRay.h"
#include "FarCry5HandActs.h"
#include "FarCry5HandActs2.h"
#include "FarCry5HookThrow.h"
#include "FarCry5Ladder.h"
#include "FarCry5Lua.h"

#include <spdlog/spdlog.h>

#include <atomic>
#include <chrono>
#include <cstring>
#include <mutex>

namespace fc5::vault
{
    namespace
    {
        std::atomic<bool>   g_on{ true }, g_walls{ true };
        std::atomic<bool>   g_buzz[2]{};
        std::atomic<double> g_fired{ -100.0 };
        std::mutex          g_mx;                 // what the rays found, for the pad
        struct Seen { double t = -100.0; int edge[2]{}; float top[2]{}, over[2]{}; bool gun[2]{}, by_gun[2]{}; float cam[3]{}; } g_seen;
        std::mutex          g_pad_mx;
        Grab                g_grab;
        int                 g_said = 0;

        double now_s() { return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count(); }
        bool   say() { return g_said < 500 && ++g_said; }
        const char* side(int h) { return h ? "left" : "right"; }
        constexpr int kPer = Top::kRays + 1;      // a hand's rays: straight down round it, then from the head to it
        constexpr int kAll = 1 + 2 * kPer;        // the ground first
        constexpr int kSent = kAll + 1;           // v54: the last one ahead of the repair torch
        static_assert(kSent <= fc5::gameray::kFeel);
    }

    bool   on() { return g_on.load(); }
    bool   walls_on() { return g_walls.load(); }
    double since_fired() { return now_s() - g_fired.load(); }
    bool   buzz(int h) { return g_buzz[h & 1].exchange(false); }
    bool   by_gun(int h)
    {
        std::lock_guard _{ g_mx };
        return now_s() - g_seen.t < 0.3 && g_seen.by_gun[h & 1];
    }

    void frame(const Frame& f, float push[2][3])
    {
        // Render thread only.
        static int               pair = -1000;
        static double            t_was = 0.0, sent_t = -100.0, touch_t[2]{ -100.0, -100.0 };
        static Wall              w[2];
        static bool              touching[2]{}, have_ans = false;
        static fc5::gameray::Hit ans[kAll];
        static double            ans_t = -100.0;
        static int               wall_said = 0;
        const double             t = now_s();
        std::memset(push, 0, sizeof(float) * 6);
        const bool on = f.on && (g_on.load() || g_walls.load());
        if (!on) {
            w[0] = w[1] = {};
            touching[0] = touching[1] = have_ans = false;
            t_was = t;
            return;
        }
        if (f.pair != pair) {                     // once for both eyes
            pair = f.pair;
            fc5::gameray::Hit h[fc5::gameray::kFeel];
            int               n = 0;
            if (fc5::gameray::take_feel(h, n) && n == kSent) {
                fc5::acts2::note_torch(h[kAll].any, h[kAll].along, h[kAll].entity);
                std::memcpy(ans, h, sizeof(ans));
                ans_t    = t;
                have_ans = true;
                const bool  air = fc5::lua::pawn_in_air() == 1;
                Seen        s;
                s.t = t;
                const bool  ground = ans[0].any;
                for (int k = 0; k < 2; ++k) {
                    s.gun[k]    = f.gun[k];
                    s.by_gun[k] = f.by_gun[k];
                    if (!f.valid[k]) continue;
                    Down d[Top::kRays];
                    for (int i = 0; i < Top::kRays; ++i) { const auto& a = ans[1 + k * kPer + i]; d[i] = { a.any, a.z, a.nz }; }
                    const float ahead = (f.hand[k][0] - f.cam[0]) * f.fx + (f.hand[k][1] - f.cam[1]) * f.fy;
                    s.edge[k] = ahead < 0.12f ? int(kNone) : Top::find(d, f.hand[k][2], ground, ans[0].z, air, s.top[k]);   // (by the body: the hip, the pouch)
                    s.over[k] = ground ? s.top[k] - ans[0].z : -1.0f;
                }
                std::memcpy(s.cam, f.cam, sizeof(s.cam));
                std::lock_guard _{ g_mx };
                g_seen = s;
            }
            if (t - ans_t > 0.25) have_ans = false;
            if (t - sent_t > 0.018) {
                sent_t = t;
                fc5::gameray::Seg sg[kSent]{};
                sg[0] = { f.cam[0], f.cam[1], f.cam[2], f.cam[0], f.cam[1], f.cam[2] - 4.0f, false };
                for (int k = 0; k < 2; ++k) {
                    const float* p = f.hand[k];
                    for (int i = 0; i < Top::kRays; ++i) {
                        const float x = p[0] + f.fx * Top::kAt[i], y = p[1] + f.fy * Top::kAt[i];
                        sg[1 + k * kPer + i] = { x, y, p[2] + Top::kSpan, x, y, p[2] - Top::kSpan, false };
                    }
                    float       d[3]{ p[0] - f.cam[0], p[1] - f.cam[1], p[2] - f.cam[2] };
                    const float l = std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]), e = l > 0.05f ? (l + 0.10f) / l : 0.0f;
                    sg[1 + k * kPer + Top::kRays] = { f.cam[0], f.cam[1], f.cam[2], f.cam[0] + d[0] * e, f.cam[1] + d[1] * e, f.cam[2] + d[2] * e, false };
                }
                {
                    fc5::acts::V3 td{};
                    glm::vec3     wd{ 0.0f };
                    const int     g = f.gun[1] ? 1 : 0;
                    if (fc5::acts2::torch_dir(td) && f.valid[g] && fc5::hookthrow::world_dir({ td.x, td.y, td.z }, wd)) {
                        const float* p = f.hand[g];
                        sg[kAll] = { p[0], p[1], p[2], p[0] + wd.x, p[1] + wd.y, p[2] + wd.z, false };
                    }
                }
                fc5::gameray::submit_feel(sg, kSent);
            }
            const float dt = float(t - t_was);
            t_was = t;
            for (int k = 0; k < 2; ++k) {
                float      to[3]{};
                const auto& a = ans[1 + k * kPer + Top::kRays];
                const float p[3]{ a.x, a.y, a.z }, n[3]{ a.nx, a.ny, a.nz };
                const bool in = g_walls.load() && f.valid[k] && Wall::want(have_ans && a.any, p, n, f.cam, f.hand[k], to);
                w[k].ease(to, dt);
                if (in && !touching[k] && t - touch_t[k] > 0.35) {
                    if (!f.gun[k]) g_buzz[k] = true;   // (a gun has its own: weaponcollide)
                    if (wall_said < 150) {
                        ++wall_said;
                        spdlog::info("[HandWall] the {} hand{} met something solid {:.2f} m from the head, its surface facing ({:+.2f} {:+.2f} {:+.2f}): held on it, {:.0f} cm from the controller", side(k), f.gun[k] ? " (weapon)" : "", a.along,
                                     n[0], n[1], n[2], 100.0f * std::sqrt(to[0] * to[0] + to[1] * to[1] + to[2] * to[2]));
                    }
                }
                if (in) touch_t[k] = t;
                touching[k] = in;
            }
        }
        const int lead = f.gun[1] ? 1 : 0;
        for (int k = 0; k < 2; ++k) std::memcpy(push[k], w[f.one ? lead : k].at, sizeof(float) * 3);
    }

    Grab::Out poll(const Pad& in)
    {
        std::lock_guard _{ g_pad_mx };
        const double    t = now_s();
        Seen            s;
        {
            std::lock_guard l{ g_mx };
            s = g_seen;
        }
        Grab::In gi;
        gi.t       = t;
        gi.allowed = in.allowed && g_on.load();
        gi.air     = fc5::lua::pawn_in_air() == 1;
        if (gi.allowed) fc5::ladder::edge_watch();   // log only: what the game's own edge check says at a vault
        for (int h = 0; h < 2; ++h) {
            gi.grip[h]    = in.grip[h];
            gi.tracked[h] = in.tracked[h];
            gi.y[h]       = in.y[h];
            gi.ahead[h]   = in.ahead[h];
            gi.gun[h]     = s.gun[h];
            gi.edge[h]    = t - s.t < 0.2 ? s.edge[h] : int(kNone);
            gi.busy[h]    = in.busy[h] || (s.by_gun[h] && gi.edge[h] != kHigh);
        }
        const auto o = g_grab.step(gi);
        for (int h = 0; h < 2; ++h)
            if (o.grabbed[h] && say())
                spdlog::info("[Vault] the {} hand took hold of a {} edge: {:.2f} m over the ground, {:+.2f} m from the head{}{}", side(h), gi.edge[h] == kHigh ? "high" : "low", s.over[h], s.top[h] - s.cam[2], gi.air ? ", in the air" : "",
                             s.gun[h] ? ", the weapon still in it" : "");
        if (o.one_only && say()) spdlog::info("[Vault] a high edge pulled with one hand: it needs both");
        static double at = -100.0;
        static float  c0[3]{}, high = 0.0f;
        static bool   open = false;
        if (o.fired) {
            g_fired = at = t;
            open    = true;
            std::memcpy(c0, s.cam, sizeof(c0));
            high    = 0.0f;
            if (say()) spdlog::info("[Vault] {}: the game's vault button (A) pressed", o.fired == 1 ? "over a low edge" : o.fired == 2 ? "up a high edge, both hands" : "a ledge caught in the air, both hands");
        }
        if (open && t - s.t < 0.2) high = std::max(high, s.cam[2] - c0[2]);
        if (open && t - at > 1.5) {
            open = false;
            if (say()) spdlog::info("[Vault] 1.5 s later: {:+.2f} m up ({:+.2f} at most), {:.2f} m along{}", s.cam[2] - c0[2], high, std::hypot(s.cam[0] - c0[0], s.cam[1] - c0[1]), gi.air ? ", in the air" : "");
        }
        return o;
    }

    bool command(const std::string& cmd, const std::string& arg, bool& persist)
    {
        if (fc5::acts::command(cmd, arg, persist) || fc5::acts2::command(cmd, arg, persist)) return true;
        if (cmd != "vaulthands" && cmd != "handwalls") return false;
        (cmd == "vaulthands" ? g_on : g_walls) = arg.empty() || arg == "on" || arg == "1" || arg == "true";
        persist = true;
        return true;
    }
}
