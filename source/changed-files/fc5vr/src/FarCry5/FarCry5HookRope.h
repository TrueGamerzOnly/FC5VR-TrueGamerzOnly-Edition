#pragma once
// hookrope (personal build, user 25 Dec 2026): the grappling hook on its rope, held in the fist and swung before the throw. The game's own hook (WPN_GrappleHook: its handle's foot at
// z -0.027, the claws at z 0.33, metres), the rope our own shape. World, z up. (No game in here: PC test, hookropetest.cpp.)
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>
#include <glm/glm.hpp>
#include "FarCry5ThrowProps.h"

namespace fc5::hookrope
{
    inline constexpr float kSeg = 0.05f, kFoot = -0.027f, kHead = 0.36f;   // m: one piece of rope; the handle's foot in the model; from there to the claws' weight
    inline constexpr int   kLine = 11, kTail = 5, kMax = kLine + 2;        // pieces from the fist to the hook; those hanging loose under the fist

    // A rope from the fist, n pieces, with or without the hook on its end (the last point: the claws).
    struct Rope
    {
        int       n{ kLine };
        bool      hook{ true };
        glm::vec3 p[kMax]{}, v[kMax]{};
        glm::vec3 hand0{ 0.0f }, hand_v{ 0.0f };   // the fist last time, and its steady speed (walking)
        glm::vec3 hv{ 0.0f }, w{ 0.0f };           // the fist's own speed; how it goes round (rad/s, about this axis)
        int       last() const { return hook ? n + 1 : n; }
        void start(const glm::vec3& hand, int pieces, bool with_hook)
        {
            n = pieces; hook = with_hook; hand0 = hand; hand_v = hv = w = glm::vec3{ 0.0f };
            for (int i = 0; i <= last(); ++i) { p[i] = hand - glm::vec3{ 0, 0, i <= n ? 0.3f * kSeg * float(i) : 0.3f * kSeg * float(n) + kHead }; v[i] = glm::vec3{ 0.0f }; }
        }
        // out: 0..1 of the rope let out; loose: nobody holds it.
        void step(const glm::vec3& hand, float dt, float out, bool loose)
        {
            if (!(dt > 1e-4f)) return;
            dt = std::min(dt, 0.05f);
            const glm::vec3 d = hand - hand0;
            if (!loose && glm::length(d) / dt > 20.0f) {   // the player was moved or turned: the rope with them
                for (int i = 0; i <= last(); ++i) p[i] += d;
                hand0 = hand;
            } else hand_v += (d / dt - hand_v) * (1.0f - std::exp(-dt / 0.3f));
            // A hand going round takes the hook round with it, at its own rate and in its own plane: whirling a weight goes by its pull on the hand, which no controller gives.
            {
                const glm::vec3 was = hv, raw = loose || glm::length(d) / dt > 20.0f ? glm::vec3{ 0.0f } : d / dt - hand_v;
                hv += (raw - hv) * (1.0f - std::exp(-dt / 0.035f));
                const float     q = glm::length(was) * glm::length(hv), e = std::exp(-dt / 0.22f);
                const glm::vec3 r = q > 0.12f ? glm::cross(was, hv) / (q * dt) : glm::vec3{ 0.0f };
                w = w * e + r * (1.0f - e);
            }
            const float     round = glm::length(w), help = hook && !loose ? std::clamp((round - 3.5f) / 2.5f, 0.0f, 1.0f) : 0.0f;
            const glm::vec3 ax = round > 0.1f ? w / round : glm::vec3{ 0.0f }, turn = ax * std::min(round, 16.0f);
            const int       m = std::max(1, int(std::ceil(dt * 900.0f)));
            const float     h = dt / float(m), seg = kSeg * std::clamp(out, 0.3f, 1.0f);
            const glm::vec3 base = hand0, to = hand - base;   // worked out from the fist: the world's places are too coarse for these steps
            for (int i = 0; i <= last(); ++i) p[i] -= base;
            for (int k = 1; k <= m; ++k) {
                glm::vec3 o[kMax];
                for (int i = 0; i <= last(); ++i) {
                    o[i] = p[i];
                    v[i].z -= 9.81f * h;
                    if (help > 0.0f && i) {
                        const glm::vec3 r = p[i] - p[0];
                        glm::vec3       a = (glm::cross(turn, r) - ax * (4.0f * glm::dot(r, ax)) - v[i]) * 6.0f;
                        if (const float l = glm::length(a); l > 24.0f) a *= 24.0f / l;
                        v[i] += a * (help * h);
                    }
                    v[i] *= std::exp(-(hook && i >= n ? 0.12f : 1.2f) * h);
                    v[i] /= 1.0f + 0.015f * glm::length(v[i]) * h;   // the air: the more the faster
                    if (const float s = glm::length(v[i]); s > 25.0f) v[i] *= 25.0f / s;
                    p[i] += v[i] * h;
                }
                const glm::vec3 at = to * (float(k) / float(m));
                auto w = [&](int i) { return i == 0 && !loose ? 0.0f : i == n + 1 ? 0.03f : hook && i == n ? 0.3f : 1.0f; };
                for (int it = 0; it < 12; ++it) {
                    if (!loose) p[0] = at;
                    for (int i = 0; i < last(); ++i) {
                        const glm::vec3 e = p[i + 1] - p[i];
                        const float     l = glm::length(e), L = i < n ? seg : kHead, a = w(i), b = w(i + 1);
                        if (l < 1e-6f || a + b <= 0.0f || (i < n && l < L)) continue;   // a rope pulls, it does not push; the hook is stiff
                        const glm::vec3 c = e * ((l - L) / l / (a + b));
                        p[i] += c * a;
                        p[i + 1] -= c * b;
                    }
                }
                if (!loose)   // no point further from the fist than its rope lets it be (the hook is heavy, the rope light)
                    for (int i = 1; i <= last(); ++i) {
                        const float     L = i <= n ? seg * float(i) : seg * float(n) + kHead;
                        const glm::vec3 e = p[i] - at;
                        if (const float l = glm::length(e); l > L) p[i] = at + e * (L / l);
                    }
                for (int i = 0; i <= last(); ++i) v[i] = (p[i] - o[i]) / h;
            }
            for (int i = 0; i <= last(); ++i) p[i] += base;
            hand0 = hand;
        }
        glm::vec3 swing() const { return v[last()] - hand_v; }   // the hook's own speed, without the player's walk
        bool      sane() const { for (int i = 0; i <= last(); ++i) if (!(glm::length(p[i] - p[0]) < 3.0f) || !(glm::length(v[i]) < 60.0f)) return false; return true; }
    };

    // The hook on its way after the throw: from where and how it was swung round to the marker. Its claws' place after t seconds.
    struct Flight
    {
        glm::vec3 p{ 0.0f }, v{ 0.0f }, to{ 0.0f };
        bool      there{ false };
        void step(float dt)
        {
            const glm::vec3 d = to - p;
            const float     l = glm::length(d), s = std::clamp(glm::length(v), 14.0f, 22.0f);
            if (there || l < s * dt + 0.3f) { there = true; return; }
            v += (d / l * s - v) * (1.0f - std::exp(-dt / 0.08f));
            p += v * dt;
        }
    };
    // The rope behind it: a point k (0..1) of the way from the fist to the handle's foot, hanging a little.
    inline glm::vec3 trail(const glm::vec3& hand, const glm::vec3& foot, float k)
    {
        const float l = glm::length(foot - hand);
        return glm::mix(hand, foot, k) - glm::vec3{ 0, 0, std::min(0.10f * l, 0.8f) * 4.0f * k * (1.0f - k) };
    }

    // Its colours, from the user's picture of the game's rope: turquoise strands, dark green-blue between them. The colour goes by the texture's u: strands up to kStrandU, dark from
    // kGrooveU, blended between; both on the hook's plain rubber, away from its screws.
    inline constexpr float kThick = 0.0068f, kStrandU = 0.55f, kGrooveU = 0.92f, kPlainV = 0.62f;
    inline float colour_u(const glm::vec3& p)   // a point of the piece
    {
        const float high = (std::sqrt(p.x * p.x + p.z * p.z) / kThick - 0.80f) / 0.20f;
        return kGrooveU + (kStrandU - kGrooveU) * std::clamp((high - 0.50f) / 0.20f, 0.0f, 1.0f);
    }
    // A BC1 texture (all its mips) painted so.
    inline void paint(std::vector<uint8_t>& d, uint32_t w, uint32_t h, uint32_t mips)
    {
        size_t at = 0;
        for (uint32_t m = 0; m < mips; ++m, w = std::max(1u, w / 2), h = std::max(1u, h / 2))
            for (uint32_t y = 0; y < std::max(1u, (h + 3) / 4); ++y)
                for (uint32_t x = 0; x < std::max(1u, (w + 3) / 4); ++x, at += 8) {
                    if (at + 8 > d.size()) return;
                    uint8_t row = 0;
                    for (uint32_t i = 0; i < 4; ++i) {   // 0 dark (30, 95, 85), 1 strand (0, 165, 160), 2 and 3 between
                        const float k = std::clamp(((float(x * 4 + i) + 0.5f) / float(w) - 0.62f) / 0.20f, 0.0f, 1.0f);
                        row |= uint8_t((k > 0.83f ? 0 : k > 0.5f ? 2 : k > 0.17f ? 3 : 1) << (2 * i));
                    }
                    const uint8_t b[8]{ 0x0A, 0x23, 0x33, 0x05, row, row, row, row };
                    std::copy(b, b + 8, d.begin() + at);
                }
    }

    // One piece of rope, along y: three strands laid round each other, two turns in a piece (as the game's own rope).
    inline void piece(std::vector<fc5::throwprops::V>& v, std::vector<uint32_t>& ib)
    {
        constexpr int   A = 24, B = 20;
        constexpr float R = kThick, T = 6.2831853f;
        auto rad = [](float a) { return R * (0.80f + 0.20f * std::abs(std::cos(1.5f * a))); };
        auto pt  = [&](int i, int j) {
            const float a = T * float(i) / float(A), r = rad(a - 2.0f * T * float(j) / float(B));
            return glm::vec3{ r * std::cos(a), kSeg * float(j) / float(B), r * std::sin(a) };
        };
        for (int j = 0; j <= B; ++j)
            for (int i = 0; i < A; ++i) {
                const glm::vec3 a = pt(i + 1, j) - pt(i - 1, j), b = pt(i, j + 1) - pt(i, j - 1), o = pt(i, j);
                glm::vec3       m = glm::normalize(glm::cross(b, a));
                if (m.x * o.x + m.z * o.z < 0.0f) m = -m;
                v.push_back({ o, m, glm::normalize(b) });
            }
        for (int j = 0; j < B; ++j)
            for (int i = 0; i < A; ++i) {
                const uint32_t a = uint32_t(j * A + i), b = uint32_t(j * A + (i + 1) % A), c = b + A, d = a + A;
                for (uint32_t q : { a, b, c, a, c, b, a, c, d, a, d, c }) ib.push_back(q);   // both ways round
            }
    }
}