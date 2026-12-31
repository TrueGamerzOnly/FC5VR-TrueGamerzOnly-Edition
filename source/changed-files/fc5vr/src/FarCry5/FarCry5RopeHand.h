#pragma once
// ropegrip (personal build, user 25 Dec 2026): a hand that holds the grapple's rope is drawn on it, not beside it. The rope: the game's own (its rope object's corners, or its
// simulated points: whichever its climbing hands are found on); the drawn hand goes to the rope at the controller's height along it and turns by the least that puts the rope through the fist.
// Only the picture: the climb follows the controllers as before. (No game in here: PC test, ropehandtest.cpp.)
#include <algorithm>
#include <cmath>
#include <mutex>
#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

// What the arms' draw needs of the rope (FarCry5Ladder.cpp).
namespace fc5::ladder
{
    struct RopeView
    {
        bool  on{ false }, hold[2]{};             // on the rope; 0 right, 1 left
        bool  hook_ok{ false };                   // read from the game lately
        float hook[3]{};                          // the rope's upper end (world)
        float len{ 0.0f };
    };
    RopeView rope_view();
    // The rope as the game has it, read twice: at its climb update and at this draw. [0] the corners of its taut way, [1] the points of its simulation.
    struct RopeLines { int n[2]{}; float p[2][512][3]{}; };
    bool     rope_lines(RopeLines& at_update, RopeLines& now);
    bool     rope_grip();                         // ropegrip on|off (saved, default on): the holding hand drawn on the rope
}

namespace fc5::ropehand
{
    inline constexpr float kNear = 0.55f, kFar = 0.80f;   // m from the rope: drawn on it up to here; not any more from here
    inline constexpr float kUnderHook = 0.10f;            // m: not nearer the hook
    inline constexpr float kSecs = 0.10f;                 // s onto the rope, off it
    inline float ease(float u, bool hold, float dt) { return std::clamp(u + (hold ? dt : -dt) / kSecs, 0.0f, 1.0f); }

    // Up the rope. low: a place on it at the game's hands. false: not a rope.
    inline bool line(const glm::vec3& hook, const glm::vec3& low, glm::vec3& dir)
    {
        const glm::vec3 d = hook - low;
        const float     l = glm::length(d);
        if (!(l > 0.3f && l < 60.0f)) return false;
        dir = d / l;
        return dir.z > 0.1f;
    }
    // Is the hook the game names where its rope can reach (len: the rope's length)?
    inline bool fits(const glm::vec3& hook, const glm::vec3& low, float len) { return std::abs(glm::length(hook - low) - len) < 2.5f; }
    inline glm::vec3 closest(const glm::vec3& hook, const glm::vec3& dir, const glm::vec3& p) { return hook + dir * std::min(glm::dot(p - hook, dir), -kUnderHook); }

    // H: the hand on its controller (rest model -> world); grip, axis: where and which way the rope goes through the fist (rest model; the axis up the rope);
    // u: 0 on the controller .. 1 on the rope.
    inline glm::mat4 snap(const glm::mat4& H, const glm::vec3& grip, const glm::vec3& axis, const glm::vec3& hook, const glm::vec3& dir, float u)
    {
        const glm::vec3 p = glm::vec3{ H * glm::vec4{ grip, 1.0f } }, to = closest(hook, dir, p);
        u = std::clamp(u, 0.0f, 1.0f) * std::clamp((kFar - glm::length(to - p)) / (kFar - kNear), 0.0f, 1.0f);
        u = u * u * (3.0f - 2.0f * u);
        const glm::vec3 a = glm::normalize(glm::mat3{ H } * axis);
        if (!(u > 0.0f) || !std::isfinite(a.x + to.x)) return H;
        const glm::vec3 d = glm::dot(a, dir) < 0.0f ? -dir : dir;   // the hand upside down: the rope the other way through it
        const glm::quat q = glm::normalize(glm::quat{ 1.0f + glm::dot(a, d), glm::cross(a, d) });
        const glm::mat3 R = glm::mat3_cast(glm::slerp(glm::quat{ 1.0f, 0.0f, 0.0f, 0.0f }, q, u)) * glm::mat3{ H };
        glm::mat4       r{ R };
        r[3] = glm::vec4{ glm::mix(p, to, u) - R * grip, 1.0f };
        return r;
    }

    // The rope as a chain of points, the hook last. Below its first point it goes on straight.
    struct Path { int n{ 0 }; glm::vec3 p[512]{}; float len{ 0.0f }; };
    inline bool path(const float (*q)[3], int n, const glm::vec3& hook, Path& o)
    {
        o.n = 0; o.len = 0.0f;
        for (int i = 0; i < n && i < 512; ++i) {
            const glm::vec3 a{ q[i][0], q[i][1], q[i][2] };
            if (!std::isfinite(a.x + a.y + a.z)) return false;
            if (o.n && glm::length(a - o.p[o.n - 1]) < 0.005f) continue;   // (points not let out yet lie on each other)
            o.p[o.n++] = a;
        }
        if (o.n < 2) return false;
        if (glm::length(o.p[0] - hook) < glm::length(o.p[o.n - 1] - hook)) std::reverse(o.p, o.p + o.n);
        for (int i = 1; i < o.n; ++i) o.len += glm::length(o.p[i] - o.p[i - 1]);
        return o.len > 0.3f && o.len < 80.0f;
    }
    inline constexpr float kBelow = 1.5f;   // m: straight on under the first point
    inline glm::vec3 at(const Path& r, float s)
    {
        for (int i = 1; i < r.n; ++i) {
            const glm::vec3 d = r.p[i] - r.p[i - 1];
            const float     l = glm::length(d);
            if (s <= l || i == r.n - 1) return r.p[i - 1] + d * (std::min(s, l) / l);
            s -= l;
        }
        return r.p[0];
    }
    // The place on the rope nearest to p, and the way up it there (over 20 cm); returns how far p is.
    inline float nearest(const Path& r, const glm::vec3& p, glm::vec3& on, glm::vec3& dir)
    {
        float best = 1e9f, s = 0.0f, from = 0.0f;
        for (int i = 1; i < r.n; ++i) {
            const glm::vec3 d = r.p[i] - r.p[i - 1];
            const float     l = glm::length(d), t = std::clamp(glm::dot(p - r.p[i - 1], d) / l, i == 1 ? -kBelow : 0.0f, l), e = glm::length(r.p[i - 1] + d * (t / l) - p);
            if (e < best) { best = e; s = from + t; }
            from += l;
        }
        s   = std::min(s, r.len - kUnderHook);
        on  = at(r, s);
        dir = glm::normalize(at(r, std::min(s + 0.1f, r.len)) - at(r, s - 0.1f));
        return glm::length(on - p);
    }

    // The hollow of a closed hand, where a rope or a bar goes through it: a circle through each finger's joints and tip (j: index .. little; knuckle, the two joints, the tip),
    // across the line of the knuckles. false: the hand is open.
    struct Fist { glm::vec3 c{ 0.0f }, axis{ 0.0f, 0.0f, 1.0f }; float r{ 0.0f }; };
    inline bool fist(const glm::vec3 (&j)[4][4], Fist& o)
    {
        glm::vec3 a{ 0.0f };
        for (int k = 0; k < 3; ++k) a += (j[0][k] - j[3][k]) + (j[1][k] - j[2][k]) / 3.0f;
        if (!(glm::length(a) > 0.01f)) return false;
        a = glm::normalize(a);
        const glm::vec3 x = glm::normalize(glm::cross(a, std::abs(a.z) < 0.9f ? glm::vec3{ 0, 0, 1 } : glm::vec3{ 1, 0, 0 })), y = glm::cross(a, x);
        glm::vec3 sum{ 0.0f };
        float     r = 0.0f;
        int       n = 0;
        for (int f = 0; f < 4; ++f) {
            const glm::vec3 m = 0.25f * (j[f][0] + j[f][1] + j[f][2] + j[f][3]);
            double uu = 0, vv = 0, uv = 0, pu = 0, pv = 0;
            for (int k = 0; k < 4; ++k) {
                const double u = glm::dot(j[f][k] - m, x), v = glm::dot(j[f][k] - m, y), q = u * u + v * v;
                uu += u * u; vv += v * v; uv += u * v; pu += u * q; pv += v * q;
            }
            const double det = uu * vv - uv * uv;
            if (!(det > 1e-12)) continue;   // straight
            const double cu = 0.5 * (pu * vv - pv * uv) / det, cv = 0.5 * (pv * uu - pu * uv) / det, rr = std::sqrt(cu * cu + cv * cv + 0.25 * (uu + vv));
            if (!(rr > 0.008 && rr < 0.045)) continue;
            sum += m + x * float(cu) + y * float(cv);
            r += float(rr);
            ++n;
        }
        if (n < 3) return false;
        o.c    = sum / float(n);
        o.axis = a;
        o.r    = r / float(n);
        return true;
    }

    // The fist of each hand as last drawn on foot or under the parachute, in its controller's axes (0 right, 1 left): for the parachute's handles.
    struct DrawnFist { bool ok{ false }; glm::vec3 c{ 0.0f }, axis{ 0.0f, 1.0f, 0.0f }; };
    inline std::mutex g_fist_mtx;
    inline DrawnFist  g_fist[2];
    inline DrawnFist  drawn_fist(int s) { std::lock_guard _{ g_fist_mtx }; return g_fist[s & 1]; }
    // The same, or the usual place of it (the user's logs of 25 Dec: the left one) until it has been seen.
    inline DrawnFist  usual_fist(int s)
    {
        const DrawnFist d = drawn_fist(s);
        if (d.ok) return d;
        const float m = (s & 1) ? 1.0f : -1.0f;
        return { false, glm::vec3{ m * 0.016f, -0.001f, 0.011f }, glm::normalize(glm::vec3{ m * 0.14f, 0.88f, -0.46f }) };
    }
    inline void       note_fist(int s, const Fist& f)
    {
        std::lock_guard _{ g_fist_mtx };
        DrawnFist&      d = g_fist[s & 1];
        const glm::vec3 a = d.ok && glm::dot(d.axis, f.axis) < 0.0f ? -f.axis : f.axis;
        if (!std::isfinite(f.c.x + f.c.y + f.c.z + a.x + a.y + a.z)) return;
        d.c    = d.ok ? d.c + (f.c - d.c) * 0.2f : f.c;
        d.axis = d.ok ? glm::normalize(d.axis + (a - d.axis) * 0.2f) : a;
        d.ok   = true;
    }
}
