#pragma once
// throwtarget on|off (personal build, saved, default on): while a throwing knife or a raised melee weapon (never a rock) is in the hand, the person looked at is marked
// with a ring round the head and neck; a throw let go roughly that way is aimed there (drop, movement and the throwable's own lift counted in). Nothing explosive.
// Only people in plain sight and alive: the game's own ray (FarCry5GameRay) must reach them. FarCry5ThrowTarget.cpp uses this; the plain sums are here for the PC test.
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <string>
#include <vector>

#include <glm/glm.hpp>

namespace fc5::throwtarget
{
    constexpr uint64_t kKnife = 0x0020073973355f29ull;   // WPN_Throwing_Knife (throwfile, log 25 Dec)
    constexpr uint32_t kMeleeSig = 0x4D454C45u;           // m_arc_fit's key for a thrown melee weapon

    bool on();
    void set_on(bool v);
    bool command(const std::string& cmd, const std::string& arg, float fv, bool& persist);

    // Items aimed at people. Grenades, the molotov, dynamite, pipe bombs, C4 and mines are not in it, nor is any item whose id is not known (it is logged).
    inline bool item_ok(uint64_t item) { return item == kKnife; }

    inline float angle_deg(const glm::vec3& a, const glm::vec3& b)
    {
        const float la = glm::length(a), lb = glm::length(b);
        if (la < 1e-5f || lb < 1e-5f) return 180.0f;
        return glm::degrees(std::acos(std::clamp(glm::dot(a, b) / (la * lb), -1.0f, 1.0f)));
    }

    // The launch direction (unit) from o that meets a point at p moving at vel, with the launch speed s and gravity g (z up), the low way. t: the flight's time.
    // False: out of reach (dir then points straight at it).
    inline bool solve(const glm::vec3& o, const glm::vec3& p, const glm::vec3& vel, float s, float g, float extra_s, glm::vec3& dir, float& t)
    {
        glm::vec3 q = p;
        t = glm::length(p - o) / std::max(s, 0.1f);
        bool ok = false;
        for (int k = 0; k < 4; ++k) {
            q = p + vel * (t + extra_s);
            const glm::vec3 r = q - o;
            const float     d = std::sqrt(r.x * r.x + r.y * r.y), h = r.z;
            if (glm::length(r) < 0.05f) return false;
            if (d < 0.05f || g < 0.01f) { dir = glm::normalize(r); t = glm::length(r) / s; ok = true; continue; }
            const float disc = s * s * s * s - g * (g * d * d + 2.0f * h * s * s);
            if (disc < 0.0f) { dir = glm::normalize(r); return false; }
            const float th = std::atan2(s * s - std::sqrt(disc), g * d);
            dir = glm::vec3{ r.x / d * std::cos(th), r.y / d * std::cos(th), std::sin(th) };
            t   = d / std::max(s * std::cos(th), 0.1f);
            ok  = true;
        }
        return ok;
    }

    struct Pt { float t; glm::vec3 p; };
    struct Flight { bool ok{ false }; glm::vec3 p0{ 0.0f }, v0{ 0.0f }; float g{ 9.81f }, t0{ 0.0f }; int n{ 0 }; };

    // The launch of a followed object. In the hand it first swings about at up to 12 m/s, then it leaves; the flight is the run of steps at half its fastest step's
    // speed or more, up to where it hits something. (The older fit took the first point 1 m from the hand, which for the knife was still the swing: 25 Dec, four
    // throws "178 deg to its left"; the same points give 53-60 m/s, gravity 9.8.) Under 5 points the gravity is taken as 9.81.
    inline Flight fit_flight(const std::vector<Pt>& v)
    {
        Flight r;
        if (v.size() < 3) return r;
        std::vector<float> sp(v.size(), -1.0f);
        float              top = 0.0f;
        for (size_t i = 1; i < v.size(); ++i) {
            const float dt = v[i].t - v[i - 1].t;
            if (dt < 0.004f) continue;
            sp[i] = glm::length(v[i].p - v[i - 1].p) / dt;
            top   = std::max(top, sp[i]);
        }
        if (top < 3.0f) return r;
        size_t a = 0;
        for (size_t i = 1; i < v.size() && a == 0; ++i) if (sp[i] >= 0.5f * top) a = i;
        size_t b = a;
        for (size_t i = a + 1; i < v.size(); ++i) {
            if (sp[i] >= 0.0f && sp[i] < 0.5f * top) break;
            if (v[i].t - v[a].t > 0.5f && b - a + 1 >= 5) break;
            if (v[i].t - v[a].t > 1.0f) break;
            b = i;
        }
        const int n = int(b - a + 1);
        if (n < 3) return r;
        auto fixed_g = [&] {
            double    st = 0, stt = 0;
            glm::dvec3 sy{ 0.0 }, sty{ 0.0 };
            for (size_t i = a; i <= b; ++i) {
                const double     t = v[i].t - v[a].t;
                const glm::dvec3 y = glm::dvec3{ v[i].p } + glm::dvec3{ 0.0, 0.0, 0.5 * 9.81 * t * t };
                st += t; stt += t * t; sy += y; sty += y * t;
            }
            const double D = n * stt - st * st;
            if (D < 1e-9) return false;
            r.v0 = glm::vec3{ (sty * double(n) - sy * st) / D };
            r.p0 = glm::vec3{ (sy * stt - sty * st) / D };
            r.g  = 9.81f;
            return true;
        };
        bool ok = false;
        if (n >= 5) {
            double S[5]{}, B[3][3]{};
            for (size_t i = a; i <= b; ++i) {
                const double t = v[i].t - v[a].t;
                double       q = 1.0;
                for (int k = 0; k < 5; ++k) { S[k] += q; if (k < 3) for (int ax = 0; ax < 3; ++ax) B[ax][k] += v[i].p[ax] * q; q *= t; }
            }
            auto det = [](double a1, double b1, double c1, double d1, double e1, double f1, double g1, double h1, double i1) { return a1 * (e1 * i1 - f1 * h1) - b1 * (d1 * i1 - f1 * g1) + c1 * (d1 * h1 - e1 * g1); };
            const double D = det(S[0], S[1], S[2], S[1], S[2], S[3], S[2], S[3], S[4]);
            if (std::abs(D) > 1e-12) {
                double c[3][3];
                for (int ax = 0; ax < 3; ++ax) {
                    const double* q = B[ax];
                    c[ax][0] = det(q[0], S[1], S[2], q[1], S[2], S[3], q[2], S[3], S[4]) / D;
                    c[ax][1] = det(S[0], q[0], S[2], S[1], q[1], S[3], S[2], q[2], S[4]) / D;
                    c[ax][2] = det(S[0], S[1], q[0], S[1], S[2], q[1], S[2], S[3], q[2]) / D;
                }
                r.p0 = glm::vec3{ float(c[0][0]), float(c[1][0]), float(c[2][0]) };
                r.v0 = glm::vec3{ float(c[0][1]), float(c[1][1]), float(c[2][1]) };
                r.g  = float(-2.0 * c[2][2]);
                ok   = r.g > 4.0f && r.g < 20.0f;
            }
        }
        if (!ok) ok = fixed_g();
        r.ok = ok;
        r.t0 = v[a].t;
        r.n  = n;
        return r;
    }

    // The thrown melee weapon among everything followed near the hand (it is a new object, first set about 0.5 s after the grip is let go, and often gone
    // after 4 places; pooled objects jump kilometres, bullets and people pass by): each track cut where it jumps, a flight from near the hand, the way asked
    // for, about as fast as known. -1: none.
    constexpr float kMeleeSpeed = 38.0f;   // log 25 Dec 01:57: four flights at 37-40 m/s
    inline int pick_thrown(const std::vector<std::vector<Pt>>& tracks, const glm::vec3& hand, const glm::vec3& dir, float known, Flight& out)
    {
        int   best = -1;
        float bs   = 1e9f;
        for (size_t i = 0; i < tracks.size(); ++i) {
            const auto& v = tracks[i];
            size_t      a = 0;
            for (size_t k = 1; k <= v.size(); ++k) {
                const bool cut = k == v.size() || glm::length(v[k].p - v[k - 1].p) > std::max(3.0f, 120.0f * (v[k].t - v[k - 1].t));
                if (!cut) continue;
                const std::vector<Pt> part(v.begin() + a, v.begin() + k);
                a = k;
                const Flight f = fit_flight(part);
                if (!f.ok || f.t0 < 0.25f || f.t0 > 1.3f) continue;
                const float s = glm::length(f.v0);
                const glm::vec3 u = f.v0 / s, rel = f.p0 - hand;   // (p0 can be one step out: a track that begins in flight)
                const float     along = glm::dot(rel, u), beside = glm::length(rel - u * along);
                if (s < 15.0f || s > 80.0f || along < -1.0f || along > 6.0f || beside > 1.2f || glm::length(part.back().p - f.p0) < 2.0f) continue;
                const float off = angle_deg(f.v0, dir);
                if (off > 20.0f) continue;
                const float score = 3.0f * std::abs(std::log(s / known)) + off / 10.0f + 0.3f * beside;
                if (score < bs) { bs = score; best = int(i); out = f; }
            }
        }
        return best;
    }

    // The flight's closest point to a (moving) point: metres to its right and above it, seen along the flight; when (s after launch).
    inline glm::vec2 passed(const Flight& f, const glm::vec3& p, const glm::vec3& vel, float& when, float& dist)
    {
        dist = 1e9f;
        glm::vec3 d{ 0.0f };
        for (float t = -0.15f; t < 1.5f; t += 0.001f) {
            const glm::vec3 r = f.p0 + f.v0 * t - glm::vec3{ 0.0f, 0.0f, 0.5f * f.g * t * t } - (p + vel * t);
            if (glm::length(r) < dist) { dist = glm::length(r); when = t; d = r; }
        }
        const glm::vec3 u = glm::normalize(f.v0), right = glm::normalize(glm::cross(u, glm::vec3{ 0.0f, 0.0f, 1.0f }) + glm::vec3{ 1e-6f, 0.0f, 0.0f }), up = glm::cross(right, u);
        return { glm::dot(d, right), glm::dot(d, up) };
    }

    // Where the flight's line passes the game camera: metres to its right and above it.
    inline glm::vec2 line_off(const glm::vec3& p0, const glm::vec3& v0, const glm::vec3& cam)
    {
        const glm::vec3 u = glm::normalize(v0), w = p0 - cam, off = w - u * glm::dot(w, u);
        const glm::vec3 right = glm::normalize(glm::cross(u, glm::vec3{ 0.0f, 0.0f, 1.0f })), up = glm::cross(right, u);
        return { glm::dot(off, right), glm::dot(off, up) };
    }

    // ---- ladder / rope / wingsuit / parachute log ([Moves]): what the pad hook sends the game (packed; ModConfig.cpp)
    inline std::atomic<uint64_t> g_pad_sticks{ 0 }, g_pad_buttons{ 0 };
    inline void note_pad(int lx, int ly, int rx, int ry, unsigned buttons, unsigned lt, unsigned rt)
    {
        g_pad_sticks  = uint64_t(uint16_t(int16_t(lx))) | uint64_t(uint16_t(int16_t(ly))) << 16 | uint64_t(uint16_t(int16_t(rx))) << 32 | uint64_t(uint16_t(int16_t(ry))) << 48;
        g_pad_buttons = uint64_t(buttons & 0xFFFFu) | uint64_t(lt & 0xFFu) << 16 | uint64_t(rt & 0xFFu) << 24;
    }
}
