// hookthrow (FarCry5HookThrow.h): the anchors' markers as the game shows them, and the state behind the pad's polls.
#include "FarCry5HookThrow.h"

#include <safetyhook.hpp>
#include <spdlog/spdlog.h>
#include <intrin.h>
#include <windows.h>

#include <atomic>
#include <chrono>
#include <cstring>
#include <mutex>

namespace fc5::hookthrow
{
    namespace
    {
        double now_s() { return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count(); }

        std::atomic<bool> g_on{ true }, g_look{ false }, g_rope{ true }, g_holds[2]{};
        std::atomic<int>  g_low{ 0 };
        int               g_low_was = 0;
        View              g_view;                  // under g_seen_mtx, with these two
        glm::vec3         g_swing{ 0.0f };
        double            g_swing_t = -10.0, g_wait = -1.0;   // g_wait: thrown then, not on the rope yet (the game's own throw takes 4 to 7 s)
        std::mutex        g_mtx;       // the gesture (both pad pollers come here)
        Throw             g_throw;
        Claim             g_claim;
        std::atomic<bool> g_mark_ok{ false };      // the last poll's marker, and how far from the look
        std::atomic<float> g_mark_off{ 180.0f };
        std::mutex        g_seen_mtx;  // the markers and the view
        struct Marker { void* id = nullptr; glm::vec3 p{ 0.0f }; double t = -10.0; };
        Marker            g_mark[16];
        glm::vec3         g_cam{ 0.0f };
        glm::mat3         g_to_world{ 1.0f };
        double            g_view_t = -10.0;
        int               g_said = 0;
        bool              g_shown_was = false;
        double            g_shown_t = -10.0;

        // The game's HUD icons share one function that fades an icon by its place (FC_m64+0x249E110: icon, dt, place, bool). The grapple marker's update calls it only
        // while its marker is shown (the call at +0x2495CFD): that call alone is noted.
        safetyhook::InlineHook g_hook{};
        const void*            g_from = nullptr;
        bool read3(const float* p, float* o)
        {
            __try { std::memcpy(o, p, 12); return true; }
            __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
        }
        void __fastcall hk_icon(void* icon, float dt, const float* place, bool b)
        {
            const void* from = _ReturnAddress();
            float       p[3]{};
            if (from == g_from && place && read3(place, p) && std::isfinite(p[0] + p[1] + p[2])) {
                const double t = now_s();
                std::lock_guard _{ g_seen_mtx };
                Marker* m = nullptr;
                for (auto& k : g_mark) if (k.id == icon) m = &k;
                if (!m) { m = &g_mark[0]; for (auto& k : g_mark) if (k.t < m->t) m = &k; }
                *m = { icon, { p[0], p[1], p[2] }, t };
            }
            g_hook.call<void>(icon, dt, place, b);
        }
        bool hooked()
        {
            static const bool ok = [] {
                uint8_t* base = reinterpret_cast<uint8_t*>(GetModuleHandleA("FC_m64.dll"));
                static const uint8_t kFn[]{ 0x40, 0x53, 0x48, 0x83, 0xEC, 0x70, 0x80, 0x79, 0x58, 0x00, 0x48, 0x8B, 0xD9, 0x0F, 0x29, 0x74, 0x24, 0x60 };
                static const uint8_t kMark[]{ 0x4C, 0x89, 0x44, 0x24, 0x18, 0x55, 0x53, 0x56, 0x57, 0x41, 0x55, 0x48, 0x8D, 0x6C, 0x24, 0xC9 };
                if (base && std::memcmp(base + 0x249E110, kFn, sizeof(kFn)) == 0 && std::memcmp(base + 0x2495990, kMark, sizeof(kMark)) == 0 && base[0x2495CFD] == 0xE8) {
                    int32_t rel = 0;
                    std::memcpy(&rel, base + 0x2495CFE, 4);
                    if (0x2495D02 + rel == 0x249E110) {
                        g_from = base + 0x2495D02;
                        g_hook = safetyhook::create_inline(base + 0x249E110, reinterpret_cast<void*>(&hk_icon));
                    }
                }
                if (g_hook) spdlog::info("[Hook] hookthrow: the game's grapple markers are read (FC_m64.dll+0x2495990): look at one, close a free hand, swing at it and let go");
                else spdlog::error("[Hook] hookthrow: the game's grapple markers not found: the hook by its button only");
                return bool(g_hook);
            }();
            return ok;
        }
    }

    bool on() { return g_on.load(); }
    bool marker_shown() { return g_on.load() && g_mark_ok.load() && g_mark_off.load() < 45.0f; }
    void set_on(bool v) { g_on = v; }
    bool look_aim() { return g_look.load(); }
    View view() { std::lock_guard _{ g_seen_mtx }; return g_view; }
    bool holds(int h) { return g_rope.load() && g_holds[h & 1].load(); }
    bool rope_on() { return g_rope.load(); }
    void set_rope(bool v) { g_rope = v; }
    void note_swing(const glm::vec3& v, bool low)
    {
        std::lock_guard _{ g_seen_mtx };
        g_swing   = v;
        g_swing_t = now_s();
        if (low) ++g_low;
    }
    bool world_dir(const glm::vec3& d, glm::vec3& out)
    {
        std::lock_guard _{ g_seen_mtx };
        out = g_to_world * d;
        return now_s() - g_view_t < 0.3 && std::isfinite(out.x + out.y + out.z);
    }
    void note_view(const glm::vec3& cam, const glm::mat3& to_world)
    {
        if (!std::isfinite(cam.x + cam.y + cam.z + to_world[0][0] + to_world[1][1] + to_world[2][2])) return;
        std::lock_guard _{ g_seen_mtx };
        g_cam      = cam;
        g_to_world = to_world;
        g_view_t   = now_s();
    }

    bool claim(int h, bool hanging, bool grip, bool other_holds, const glm::vec3& me, const glm::vec3& other)
    {
        std::lock_guard _{ g_mtx };
        const bool was = g_claim.mine[h & 1], press = grip && !g_claim.was[h & 1];
        const bool r   = g_claim.step(h & 1, hanging && g_on.load(), grip, other_holds, me, other, g_mark_ok.load(), g_mark_off.load());
        if (press && hanging && other_holds && g_mark_ok.load() && g_said < 300) {
            ++g_said;
            spdlog::info("[Hook] rope to rope: the {} hand closed {:.2f} m to the side of the hand on the rope, the marker {:.0f} deg from the look: {}", h ? "left" : "right", std::hypot(me.x - other.x, me.z - other.z), g_mark_off.load(), r && !was ? "on the hook" : "on the rope");
        }
        return r;
    }

    Out poll(const Hands& h)
    {
        std::lock_guard _{ g_mtx };
        const double t = now_s();
        In           in{};
        in.t       = t;
        in.allowed = h.allowed && g_on.load() && hooked();
        in.caught  = h.caught;
        in.look    = h.look;
        in.air     = h.air;
        in.holds   = h.holds;
        in.anchor  = h.anchor;
        in.anchor_ok = h.anchor_ok;
        for (int k = 0; k < 2; ++k) in.claim[k] = h.claim[k];
        for (int k = 0; k < 2; ++k) { in.grip[k] = h.grip[k]; in.free[k] = h.free[k]; in.tracked[k] = h.tracked[k]; in.pos[k] = h.pos[k]; }
        float     dist = 0.0f;
        int       shown = 0;
        glm::vec3 place{ 0.0f };
        {
            std::lock_guard l{ g_seen_mtx };
            if (t - g_view_t < 0.3) {
                if (t - g_swing_t < 0.15) in.hook = glm::transpose(g_to_world) * g_swing;
                float     best = 1e9f;
                const glm::mat3 back = glm::transpose(g_to_world);
                for (const auto& m : g_mark) {
                    if (t - m.t > 0.25) continue;
                    const glm::vec3 d = back * (m.p - g_cam);
                    const float     a = deg(d, h.look), l2 = glm::length(d);
                    ++shown;
                    if (l2 < 1.0f || l2 > 150.0f || a >= best) continue;
                    best = a; in.marker = true; in.to = d; dist = l2; place = m.p;
                }
            }
        }
        in.dist    = dist;
        g_mark_ok  = in.allowed && in.marker;
        g_mark_off = in.marker ? deg(in.to, h.look) : 180.0f;
        auto say = [] { return g_said < 300 && ++g_said; };
        if (in.allowed && in.marker != g_shown_was && t - g_shown_t > 1.0) {
            g_shown_was = in.marker;
            g_shown_t   = t;
            if (say()) {
                if (in.marker) spdlog::info("[Hook] {} grapple marker(s) shown, the nearest to the look {:.1f} m away, {:.0f} deg from it", shown, dist, deg(in.to, h.look));
                else spdlog::info("[Hook] no grapple marker shown any more");
            }
        }
        const int ph_was = g_throw.ph;
        Out o = g_throw.step(in);
        if (g_throw.ph != ph_was && g_throw.ph && say())
            spdlog::info("[Hook] rope to rope: {} (marker {:.1f} m away, {:.2f} s after the throw)", g_throw.ph == 1 ? "the game's button on the rope" : "off the old rope", dist, t - g_throw.t0);
        if (o.from_rope && o.ended && say())
            spdlog::info("[Hook] rope to rope: {} {:.2f} s after the throw{}", o.ended == 1 ? "ON THE NEXT ROPE" : "no rope", t - g_throw.t0, o.ended == 2 && h.caught ? ": still on the old one" : "");
        {
            std::lock_guard l{ g_seen_mtx };
            for (int k = 0; k < 2; ++k) {
                g_view.hold[k] = g_throw.have[k];
                g_holds[k]     = g_throw.have[k];
                if (o.thrown[k]) { ++g_view.throws; g_view.hand = k; g_view.to = place; }
            }
        }
        if (const int n = g_low.load(); n != g_low_was) {
            g_low_was = n;
            o.tick    = g_throw.have[0] ? 0 : g_throw.have[1] ? 1 : -1;
        }
        g_look      = in.allowed && (g_throw.holding() || o.press);
        for (int k = 0; k < 2; ++k)
            if (o.ready[k] && say()) spdlog::info("[Hook] the {} hand closed on the hook: marker {:.1f} m away, {:.0f} deg from the look", k ? "left" : "right", dist, deg(in.to, h.look));
        if (o.let_go && (o.speed > 1.0f || o.thrown[0] || o.thrown[1]) && say())
            spdlog::info("[Hook] {}: {:.1f} m/s, the swing {:.0f} deg and the look {:.0f} deg from the marker ({} shown), the hook itself {:.1f} m/s, {:.0f} deg", o.thrown[0] || o.thrown[1] ? "THROWN, the game's grapple button held" : "let go, no throw", o.speed, o.off,
                         o.look_off, shown, o.hook, o.hook_off);
        if ((o.thrown[0] || o.thrown[1]) && !o.from_rope) g_wait = t;
        if ((o.thrown[0] || o.thrown[1]) && say())
            spdlog::info("[Hook] thrown {}: the marker {:.1f} m away, at ({:.1f}, {:.1f}, {:.1f}), {:+.1f} m from the eyes in height", h.caught ? "from a rope" : "from the ground", dist, place.x, place.y, place.z, place.z - g_cam.z);
        if (g_wait > 0.0 && (h.caught || t - g_wait > 9.0)) {
            if (say()) spdlog::info("[Hook] {}", h.caught ? fmt::format("on the rope {:.1f} s after the throw", t - g_wait) : "not on a rope 9 s after the throw");
            g_wait = -1.0;
        }
        return o;
    }
}