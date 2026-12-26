#pragma once
// chutelines (personal build, user 25 Dec 2026): the parachute's handles hang on its own rigging, as on a real one: from the handle a brake line up to a guide ring at the top of
// that side's riser strap, through it and on to the canopy's back edge. The places are the game's own model's (VEH_Parachute_01, rest pose, metres: x right, y ahead, z up), posed
// by its bones at each draw. (No game in here: PC test, chutelinestest.cpp.)
#include <algorithm>
#include <cmath>
#include <mutex>
#include <glm/glm.hpp>

namespace fc5::chutelines
{
    struct Spot { glm::vec3 at; int bone[2]; float w[2]; };
    inline constexpr unsigned kIndices = 28326;   // the model's draw
    // [0] right, [1] left: on the front of the strap just under its metal link (the link is wholly on one bone); the back edge of the canopy.
    inline const Spot kGuide[2]{ { { 0.255f, 0.034f, 0.574f }, { 2, 2 }, { 1.0f, 0.0f } }, { { -0.255f, 0.034f, 0.574f }, { 1, 1 }, { 1.0f, 0.0f } } };
    inline const Spot kEdge[2]{ { { 2.012f, -1.213f, 5.392f }, { 22, 12 }, { 0.55f, 0.45f } }, { { -1.978f, -1.207f, 5.414f }, { 15, 11 }, { 0.54f, 0.46f } } };

    // pal: the bones, 12 floats each (rows); obj: the draw's object rows. World.
    inline glm::vec3 posed(const Spot& s, const float* pal, const float* obj)
    {
        glm::vec3 o{ 0.0f };
        for (int k = 0; k < 2; ++k) {
            const float* m = pal + s.bone[k] * 12;
            for (int r = 0; r < 3; ++r) o[r] += s.w[k] * (m[r * 4] * s.at.x + m[r * 4 + 1] * s.at.y + m[r * 4 + 2] * s.at.z + m[r * 4 + 3]);
        }
        return { obj[0] * o.x + obj[1] * o.y + obj[2] * o.z + obj[3], obj[4] * o.x + obj[5] * o.y + obj[6] * o.z + obj[7], obj[8] * o.x + obj[9] * o.y + obj[10] * o.z + obj[11] };
    }

    // The four places from the game's camera (world axes), as last drawn.
    struct Points { int frame{ -1000 }; glm::vec3 guide[2]{}, edge[2]{}; };
    inline bool sane(const Points& p)
    {
        for (int s = 0; s < 2; ++s) if (!(glm::length(p.guide[s]) < 2.5f) || !(glm::length(p.edge[s]) < 10.0f)) return false;   // (NaN fails)
        return true;
    }
    inline std::mutex g_mtx;
    inline Points     g_points;
    inline void       note(const Points& p) { if (sane(p)) { std::lock_guard _{ g_mtx }; g_points = p; } }
    inline Points     last() { std::lock_guard _{ g_mtx }; return g_points; }

    // Which way the handle's own lines run up from it at p: to the guide ring; with the hand up at the ring or over it, on up the brake line.
    inline glm::vec3 up_from(const glm::vec3& p, const glm::vec3& guide, const glm::vec3& edge)
    {
        const glm::vec3 g = guide - p, e = glm::normalize(edge - p);
        const float     d = glm::length(g);
        if (!(d > 1e-3f)) return e;
        float k = std::clamp((d - 0.19f) / 0.15f, 0.0f, 1.0f) * std::clamp((g.z / d + 0.2f) / 0.7f, 0.0f, 1.0f);
        k       = k * k * (3.0f - 2.0f * k);
        return glm::normalize(glm::mix(e, g / d, k));
    }
    // A handle not held hangs at least kClear under its ring.
    inline constexpr float kClear = 0.24f;
    inline glm::vec3 clear_of(const glm::vec3& rest, const glm::vec3& guide)
    {
        const glm::vec3 d = rest - guide;
        const float     l = glm::length(d);
        return l >= kClear ? rest : l > 1e-3f ? guide + d * (kClear / l) : guide - glm::vec3{ 0, 0, kClear };
    }
    // Axes with y along d (unit), x as near to like as that allows.
    inline glm::mat3 along(const glm::vec3& d, const glm::vec3& like, const glm::vec3& other)
    {
        glm::vec3 x = like - d * glm::dot(like, d);
        if (glm::length(x) < 0.1f) x = other - d * glm::dot(other, d);
        x = glm::normalize(x);
        return { x, d, glm::cross(x, d) };
    }
    // The line's shape (len long, along y) from a to b: its axes, y stretched.
    inline glm::mat3 stretched(const glm::vec3& a, const glm::vec3& b, float len, const glm::vec3& like, const glm::vec3& other)
    {
        const float l = std::max(glm::length(b - a), 1e-3f);
        glm::mat3   m = along(glm::length(b - a) > 1e-3f ? (b - a) / l : glm::vec3{ 0, 0, 1 }, like, other);
        m[1] *= l / len;
        return m;
    }
}