#pragma once
// throwprops (personal build): the lighter's shape, metres. x the wide way, y up, z the thin way; the origin is the case's top edge, middle.
#include <cmath>
#include <cstdint>
#include <vector>
#include <glm/glm.hpp>

namespace fc5::throwprops
{
    struct V { glm::vec3 p, n, u; };
    inline constexpr float kWick = 0.0155f;   // the flame's foot above the origin

    inline void lighter(std::vector<V>& v, std::vector<uint32_t>& ib)
    {
        auto face = [&](const std::vector<glm::vec3>& q, const glm::vec3& n, const glm::vec3& u) {
            const uint32_t a = uint32_t(v.size());
            for (const auto& p : q) v.push_back({ p, n, u });
            for (uint32_t i = 1; i + 1 < q.size(); ++i)
                for (uint32_t k : { 0u, i, i + 1, 0u, i + 1, i }) ib.push_back(a + k);   // both ways round
        };
        // A loop of points (counter-clockwise from +axis) pushed along the axis, the end faces drawn in by e (a bevel).
        auto prism = [&](const glm::mat3& R, const glm::vec3& at, std::vector<glm::vec2> s, float y0, float y1, float e, bool smooth) {
            const size_t n = s.size();
            auto P = [&](glm::vec2 q, float y, float in) {
                const float l = glm::length(q);
                q *= l > in ? (l - in) / l : 0.0f;
                return at + R * glm::vec3{ q.x, y, q.y };
            };
            struct Ring { float y, in; };
            const Ring r[4]{ { y0, e }, { y0 + e, 0.0f }, { y1 - e, 0.0f }, { y1, e } };
            for (int k = 0; k < 3; ++k)
                for (size_t i = 0; i < n; ++i) {
                    const glm::vec2 a = s[i], b = s[(i + 1) % n];
                    const glm::vec2 d = glm::normalize(b - a), o = smooth ? glm::normalize(a + b) : glm::vec2{ -d.y, d.x } * (glm::dot(glm::vec2{ -d.y, d.x }, a + b) < 0 ? -1.0f : 1.0f);
                    const glm::vec3 nn = R * glm::normalize(glm::vec3{ o.x, k == 0 ? -1.0f : k == 2 ? 1.0f : 0.0f, o.y });
                    face({ P(a, r[k].y, r[k].in), P(b, r[k].y, r[k].in), P(b, r[k + 1].y, r[k + 1].in), P(a, r[k + 1].y, r[k + 1].in) }, nn, R * glm::vec3{ d.x, 0, d.y });
                }
            for (int k : { 0, 3 }) {
                std::vector<glm::vec3> q;
                for (const auto& p : s) q.push_back(P(p, r[k].y, r[k].in));
                face(q, R * glm::vec3{ 0, k ? 1 : -1, 0 }, R * glm::vec3{ 1, 0, 0 });
            }
        };
        // A rounded rectangle, half sizes w, d, corner radius c.
        auto rect = [](float w, float d, float c) {
            std::vector<glm::vec2> s;
            for (int q = 0; q < 4; ++q)
                for (int k = 0; k <= 2; ++k) {
                    const float a = 1.5707963f * (float(q) + float(k) / 2.0f);
                    s.push_back({ (q == 0 || q == 3 ? w - c : c - w) + c * std::cos(a), (q < 2 ? d - c : c - d) + c * std::sin(a) });
                }
            return s;
        };
        auto disc = [](float r, int n) {
            std::vector<glm::vec2> s;
            for (int i = 0; i < n; ++i) s.push_back({ r * std::cos(6.2831853f * float(i) / float(n)), r * std::sin(6.2831853f * float(i) / float(n)) });
            return s;
        };
        const glm::mat3 I{ 1.0f };
        prism(I, { 0, 0, 0 }, rect(0.0185f, 0.0064f, 0.0025f), -0.036f, 0.0f, 0.0006f, false);                     // the case
        prism(I, { -0.0025f, 0, 0 }, rect(0.0105f, 0.0045f, 0.0040f), -0.001f, 0.0135f, 0.0004f, false);           // the wind guard round the wick
        prism(I, { 0.0125f, 0, 0 }, rect(0.0022f, 0.0030f, 0.0008f), -0.001f, 0.0085f, 0.0003f, false);            // the wheel's bracket
        prism(glm::mat3{ { 1, 0, 0 }, { 0, 0, 1 }, { 0, -1, 0 } }, { 0.0125f, 0.0105f, 0 }, disc(0.0036f, 14), -0.0022f, 0.0022f, 0.0004f, true);   // the wheel
        // The lid, hinged at the back edge and thrown open 115 degrees.
        const float     a = 2.0071f, c = std::cos(a), s = std::sin(a);
        const glm::mat3 L{ { c, s, 0 }, { -s, c, 0 }, { 0, 0, 1 } };   // about z
        prism(L, glm::vec3{ -0.0187f, 0.0004f, 0 } + L * glm::vec3{ 0.0185f, 0, 0 }, rect(0.0185f, 0.0064f, 0.0025f), 0.0f, 0.0185f, 0.0006f, false);
        prism(glm::mat3{ { 1, 0, 0 }, { 0, 0, 1 }, { 0, -1, 0 } }, { -0.0190f, 0.0f, 0 }, disc(0.0012f, 8), -0.0045f, 0.0045f, 0.0002f, true);   // the hinge
    }

    // chutegrips: a round shape about y: its outline (radius, height) from the bottom up.
    inline void turned(std::vector<V>& v, std::vector<uint32_t>& ib, const std::vector<glm::vec2>& o, int sides)
    {
        for (size_t k = 0; k + 1 < o.size(); ++k) {
            const glm::vec2 d = o[k + 1] - o[k];
            const float     l = glm::length(d);
            if (!(l > 1e-6f)) continue;
            for (int i = 0; i < sides; ++i) {
                const uint32_t at = uint32_t(v.size());
                for (int c = 0; c < 4; ++c) {
                    const float     a = 6.2831853f * float(i + (c == 1 || c == 2)) / float(sides);
                    const glm::vec2 q = o[k + (c >= 2)];
                    const glm::vec3 r{ std::cos(a), 0, std::sin(a) };
                    v.push_back({ glm::vec3{ r.x * q.x, q.y, r.z * q.x }, (r * d.y - glm::vec3{ 0, d.x, 0 }) / l, glm::vec3{ -r.z, 0, r.x } });
                }
                for (uint32_t c : { 0u, 1u, 2u, 0u, 2u, 1u, 0u, 2u, 3u, 0u, 3u, 2u }) ib.push_back(at + c);   // both ways round
            }
        }
    }
    inline constexpr float kGripTop = 0.170f, kCable = 1.9f, kBar = 0.070f;   // m: the riser's foot over the bar; its length; the bar's half length
    // The handle: the bar across (x), a line from each end up to the ring under the riser (y).
    inline void chute_grip(std::vector<V>& v, std::vector<uint32_t>& ib)
    {
        auto limb = [&](const std::vector<glm::vec2>& o, int sides, const glm::vec3& at, const glm::vec3& y) {   // turned about y, from at
            const size_t from = v.size();
            turned(v, ib, o, sides);
            const glm::vec3 z{ 0, 0, 1 }, x = glm::cross(y, z);
            const glm::mat3 R{ x, y, z };
            for (size_t i = from; i < v.size(); ++i) v[i] = { at + R * v[i].p, R * v[i].n, R * v[i].u };
        };
        limb({ { 0, -kBar }, { 0.015f, -kBar }, { 0.018f, -0.067f }, { 0.018f, -0.060f }, { 0.0145f, -0.056f }, { 0.0155f, -0.028f }, { 0.0145f, 0.0f }, { 0.0155f, 0.028f }, { 0.0145f, 0.056f }, { 0.018f, 0.060f },
               { 0.018f, 0.067f }, { 0.015f, kBar }, { 0, kBar } }, 20, { 0, 0, 0 }, { 1, 0, 0 });
        const glm::vec3 top{ 0, kGripTop - 0.004f, 0 };
        for (float s : { -1.0f, 1.0f }) {
            const glm::vec3 a{ s * 0.0635f, 0.0f, 0.0f }, d = top - a;
            const float     l = glm::length(d);
            limb({ { 0, 0 }, { 0.004f, 0 }, { 0.004f, l }, { 0, l } }, 10, a, d / l);
        }
        limb({ { 0, -0.010f }, { 0.007f, -0.010f }, { 0.009f, -0.007f }, { 0.009f, 0.005f }, { 0.007f, 0.008f }, { 0, 0.008f } }, 14, top, { 0, 1, 0 });
    }
    inline void chute_cable(std::vector<V>& v, std::vector<uint32_t>& ib) { turned(v, ib, { { 0, 0 }, { 0.005f, 0 }, { 0.005f, kCable }, { 0, kCable } }, 10); }
    // chutelines: the guide ring on the riser, the line (y) through it.
    inline void chute_ring(std::vector<V>& v, std::vector<uint32_t>& ib)
    {
        std::vector<glm::vec2> o;
        for (int i = 0; i <= 10; ++i) o.push_back({ 0.0105f + 0.0030f * std::cos(0.62831853f * float(i)), 0.0030f * std::sin(0.62831853f * float(i)) });
        turned(v, ib, o, 20);
    }
}
