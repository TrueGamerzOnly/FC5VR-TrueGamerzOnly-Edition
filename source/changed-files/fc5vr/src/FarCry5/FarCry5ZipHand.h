#pragma once
// ziphand (personal build v59, user 28 Dec 2026: "i want to see my left hand grabbing the zipline"): on a zipline the free hand is drawn closed round the game's own cable.
// The cable: points along it (world), read from the game (FarCry5Lua.cpp zip_line). (No game in here: PC test, ziphandtest.cpp.)
#include <algorithm>
#include <cmath>
#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

namespace fc5::ziphand
{
    inline constexpr int   kPts  = 65;
    inline constexpr float kNear = 1.0f, kFar = 1.4f;   // m from the hand to the cable: drawn on it up to here; not any more from here
    inline constexpr float kSecs = 0.12f;               // s onto the cable, off it
    struct Cable { int n{ 0 }; glm::vec3 p[kPts]{}; };

    // The place on the cable nearest to p and the way it runs there; returns how far p is.
    inline float nearest(const Cable& c, const glm::vec3& p, glm::vec3& on, glm::vec3& dir)
    {
        float best = 1e9f;
        for (int i = 1; i < c.n; ++i) {
            const glm::vec3 d = c.p[i] - c.p[i - 1];
            const float     l = glm::length(d);
            if (!(l > 1e-3f)) continue;
            const float     t = std::clamp(glm::dot(p - c.p[i - 1], d) / l, 0.0f, l);
            const glm::vec3 q = c.p[i - 1] + d * (t / l);
            if (const float e = glm::length(q - p); e < best) { best = e; on = q; dir = d / l; }
        }
        return best;
    }
    // R, P: the hand's controller (world), moved so that the hollow of its fist (grip) is on the cable and the fist's line (axis; both in the controller's axes)
    // runs along it, turned by the least that does it. u: 0 as it was .. 1 on the cable. Returns how far the cable was (1e9: none).
    inline float snap(const Cable& c, float u, const glm::vec3& grip, const glm::vec3& axis, glm::mat3& R, glm::vec3& P)
    {
        glm::vec3       to{ 0.0f }, dir{ 0.0f };
        const glm::vec3 p = P + R * grip;
        const float     far_ = nearest(c, p, to, dir);
        u = std::clamp(u, 0.0f, 1.0f) * std::clamp((kFar - far_) / (kFar - kNear), 0.0f, 1.0f);
        u = u * u * (3.0f - 2.0f * u);
        const glm::vec3 a = glm::normalize(R * axis);
        if (!(u > 0.0f) || !std::isfinite(a.x + to.x + dir.x)) return far_;
        const glm::vec3 d = glm::dot(a, dir) < 0.0f ? -dir : dir;
        const glm::quat q = glm::normalize(glm::quat{ 1.0f + glm::dot(a, d), glm::cross(a, d) });
        R = glm::mat3_cast(glm::slerp(glm::quat{ 1.0f, 0.0f, 0.0f, 0.0f }, q, u)) * R;
        P = glm::mix(p, to, u) - R * grip;
        return far_;
    }
}
