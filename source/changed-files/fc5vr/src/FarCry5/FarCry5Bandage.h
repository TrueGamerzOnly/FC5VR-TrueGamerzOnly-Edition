#pragma once
// bandage (personal build v59, user 28 Dec 2026: "i want to wrap a real bandage around my wrist"): while a hand goes round the other forearm (wraphands) it holds a roll of gauze, the
// strip runs from it onto the arm and lies round it as far as the hand has gone; done, the finished bandage stays on the arm for a while.
// The arm's own axes: x across the wrist's wide side, y from the wrist to the elbow, z = x cross y. Metres. (No game in here: PC test, bandagetest.cpp.)
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <mutex>
#include <vector>
#include <glm/glm.hpp>
#include "FarCry5ThrowProps.h"

namespace fc5::bandage
{
    inline constexpr float kPi = 3.14159265f, kTurn = 2.0f * kPi;
    inline constexpr float kWide = 0.045f, kFrom = 0.012f, kPitch = 0.030f, kLayer = 0.0014f;   // the strip's width; its first edge from the wrist; up the arm a round; a layer
    inline constexpr int   kSides = 20, kFree = 4, kMax = 3 * kSides + kFree + 2;               // pieces a round; from the arm to the roll
    inline constexpr float kPiece = 0.012f, kLong = kFrom + kWide + 2.2f * kPitch;              // m: one piece's own length (stretched as needed); the finished bandage's end
    inline constexpr float kRoll = 0.021f, kRollLeft = 0.013f;                                  // the roll's radius, and when it is nearly used up
    inline constexpr float kShow = 1.2f;                                                        // rad round the arm before anything shows
    inline constexpr double kKeep = 30.0;                                                       // s the finished one stays

    // Half the arm's width and thickness, y up it, size: the player's setting.
    inline glm::vec2 round_at(float y, float size) { const float k = std::clamp(y / 0.12f, 0.0f, 1.2f); return glm::vec2{ 0.0355f + 0.0060f * k, 0.0300f + 0.0070f * k } * size; }
    // A point of the strip's middle line; a: rad about y, from z towards x.
    inline glm::vec3 on_arm(float a, float y, float layer, float size)
    {
        const glm::vec2 r = round_at(y, size) + layer;
        return { r.x * std::sin(a), y, r.y * std::cos(a) };
    }
    inline float angle_of(const glm::vec3& p, float size) { const glm::vec2 r = round_at(p.y, size); return std::atan2(p.x / r.x, p.z / r.y); }

    // The strip while it is being laid: how far the hand has gone round, steadily followed.
    struct Lay
    {
        float a0{ 0.0f }, was{ 0.0f }, gone{ 0.0f }, dir{ 1.0f };
        // turned: rad gone round so far (with its sign, about the arm towards the elbow); roll: the hand in the arm's axes.
        void start(const glm::vec3& roll, float turned, float size)
        {
            was  = angle_of(roll, size);
            dir  = turned < 0.0f ? -1.0f : 1.0f;
            gone = std::min(std::abs(turned), 3.0f * kTurn);
            a0   = was - dir * gone;
        }
        void step(const glm::vec3& roll, float size)
        {
            if (std::hypot(roll.x, roll.z) < 0.02f) return;   // over the arm's own line: no angle
            const float a = angle_of(roll, size);
            float       d = std::remainder(a - was, kTurn);
            was  = a;
            gone = std::clamp(gone + dir * d, 0.0f, 3.0f * kTurn);
        }
        // Points of the strip's middle line from its start on the arm to the roll (arm axes); returns how many pieces.
        int points(const glm::vec3& roll, float size, glm::vec3 (&q)[kMax + 1], int& on) const
        {
            // It leaves the arm where the straight way to the hand touches it: a quarter round before the hand when that is far off.
            const float far_ = std::hypot(roll.x, roll.z), r = 0.5f * (round_at(roll.y, size).x + round_at(roll.y, size).y);
            const float lag  = far_ > r ? std::acos(std::clamp(r / far_, 0.0f, 1.0f)) : 0.0f, laid = std::max(0.0f, gone - lag);
            const float step = kTurn / float(kSides);
            on = std::min(int(std::ceil(laid / step)), 3 * kSides);
            for (int i = 0; i <= on; ++i) {
                const float w = std::min(float(i) * step, laid), n = w / kTurn;
                q[i] = on_arm(a0 + dir * w, std::min(kFrom + 0.5f * kWide + kPitch * n, kLong - 0.5f * kWide), kLayer * (1.0f + n), size);
            }
            const glm::vec3 from = q[on];
            for (int i = 1; i <= kFree; ++i) {
                const float k = float(i) / float(kFree);
                q[on + i]     = glm::mix(from, roll, k);   // (pulled tight)
            }
            return on + kFree;
        }
        float roll_radius() const { return glm::mix(kRoll, kRollLeft, std::clamp(gone / (1.5f * kTurn), 0.0f, 1.0f)); }
    };

    // The cloth: warm white, the threads a little darker; drawn into the material's colour texture (BC1, all its mips): one block a square of the weave.
    inline constexpr float kUv = 8.5f, kUv0 = 0.03f;   // texture a metre
    inline void paint(std::vector<uint8_t>& d, uint32_t w, uint32_t h, uint32_t mips)
    {
        size_t at = 0;
        for (uint32_t m = 0; m < mips; ++m, w = std::max(1u, w / 2), h = std::max(1u, h / 2))
            for (uint32_t y = 0; y < std::max(1u, (h + 3) / 4); ++y)
                for (uint32_t x = 0; x < std::max(1u, (w + 3) / 4); ++x, at += 8) {
                    if (at + 8 > d.size()) return;
                    // 0 (236, 228, 208), 1 (190, 178, 152), 2 and 3 between
                    const bool    one = ((x + y) & 1) != 0;
                    const uint8_t far_ = 0xAA, a[4]{ 0x43, 0x43, 0x43, 0x43 }, b[4]{ 0xFF, 0x00, 0x00, 0x55 };   // from the second mip on the threads run together
                    uint8_t       o[8]{ 0x3A, 0xEF, 0x93, 0xBD, far_, far_, far_, far_ };
                    if (m < 2) for (int i = 0; i < 4; ++i) o[4 + i] = one ? a[i] : b[i];
                    std::copy(o, o + 8, d.begin() + std::ptrdiff_t(at));
                }
    }

    using V = fc5::throwprops::V;
    struct Mesh { std::vector<V> v; std::vector<uint32_t> ib; std::vector<glm::vec2> uv; };   // uv: metres on the cloth
    // One piece of the strip: x its width (middle 0), y along it, z out of the arm. Its ends lean a little so that the pieces shade as one round.
    inline void piece(Mesh& o)
    {
        constexpr int   A = 6;
        constexpr float T = 0.0005f;
        const float     lean = kPi / float(kSides);
        for (int side = 0; side < 2; ++side) {
            const float    s = side ? -1.0f : 1.0f;
            const uint32_t at = uint32_t(o.v.size());
            for (int j = 0; j < 2; ++j)
                for (int i = 0; i <= A; ++i) {
                    const float x = kWide * (float(i) / float(A) - 0.5f), e = std::max(0.0f, std::abs(x) / (0.5f * kWide) - 0.7f) / 0.3f;
                    o.v.push_back({ { x, kPiece * float(j), s * T * (1.0f - 0.6f * e) }, glm::normalize(glm::vec3{ 0.35f * e * (x < 0 ? -1.0f : 1.0f), (j ? lean : -lean), s }), { 0, 1, 0 } });
                    o.uv.push_back({ x + 0.5f * kWide, kPiece * float(j) });
                }
            for (uint32_t i = 0; i < uint32_t(A); ++i) {
                const uint32_t a = at + i, b = a + 1, c = b + A + 1, d = a + A + 1;
                for (uint32_t k : { a, b, c, a, c, b, a, c, d, a, d, c }) o.ib.push_back(k);   // both ways round
            }
        }
    }
    // The roll, about x (the strip's width), one unit of kRoll round.
    inline void roll(Mesh& o)
    {
        const float W = 0.5f * kWide;
        fc5::throwprops::turned(o.v, o.ib, { { 0.003f, -W + 0.001f }, { 0.007f, -W }, { 0.0075f, -W + 0.0012f }, { 0.011f, -W }, { 0.0115f, -W + 0.0012f }, { 0.015f, -W }, { 0.0155f, -W + 0.0012f }, { kRoll - 0.001f, -W }, { kRoll, -W + 0.001f },
                                             { kRoll, W - 0.001f }, { kRoll - 0.001f, W }, { 0.0155f, W - 0.0012f }, { 0.015f, W }, { 0.0115f, W - 0.0012f }, { 0.011f, W }, { 0.0075f, W - 0.0012f }, { 0.007f, W }, { 0.003f, W - 0.001f } }, 22);
        const glm::mat3 R{ { 0, 0, -1 }, { 1, 0, 0 }, { 0, -1, 0 } };   // y -> x
        for (auto& q : o.v) {
            o.uv.push_back({ q.p.y + W, 0.03f + 0.021f * std::atan2(q.p.z, q.p.x) / kPi });
            q = { R * q.p, R * q.n, R * q.u };
        }
    }
    // The finished bandage in the arm's axes, for size 1: its rounds lie over each other, each edge a small step.
    inline void done(Mesh& o)
    {
        constexpr int A = 40, B = 54;
        auto rise = [](float a, float y) {   // the layers over the arm: a new edge every kPitch up it, wound with the angle
            const float t = (y - kFrom) / kPitch - a / kTurn, f = t - std::floor(t);
            const float end = std::clamp((y - kFrom) / 0.002f, 0.0f, 1.0f) * std::clamp((kLong - y) / 0.002f, 0.0f, 1.0f);
            return (kLayer * (0.9f + 1.3f * f * std::clamp((1.0f - f) / 0.06f, 0.0f, 1.0f)) + 0.0004f * std::sin(3.0f * a + 90.0f * y)) * end - 0.004f * (1.0f - end);
        };
        auto pt = [&](int i, int j) { const float a = kTurn * float(i) / float(A), y = kFrom + (kLong - kFrom) * float(j) / float(B); return on_arm(a, y, rise(a, y), 1.0f); };
        for (int j = 0; j <= B; ++j)
            for (int i = 0; i <= A; ++i) {
                const glm::vec3 a = pt(i + 1, j) - pt(i - 1, j), b = pt(i, std::min(j + 1, B)) - pt(i, std::max(j - 1, 0)), p = pt(i, j);
                glm::vec3       n = glm::normalize(glm::cross(a, b));
                if (n.x * p.x + n.z * p.z < 0.0f) n = -n;
                o.v.push_back({ p, n, glm::normalize(a) });
                o.uv.push_back({ p.y - kFrom, 0.095f * float(i) / float(A) });
            }
        for (int j = 0; j < B; ++j)
            for (int i = 0; i < A; ++i) {
                const uint32_t a = uint32_t(j * (A + 1) + i), b = a + 1, c = b + A + 1, d = a + A + 1;
                for (uint32_t k : { a, b, c, a, c, b, a, c, d, a, d, c }) o.ib.push_back(k);
            }
    }

    // ---- between the threads
    // The gesture (pad thread): the hand going round (0 right, 1 left, -1 none), rad so far, how often one was finished and on which arm, on the steady clock (s).
    struct View { int hand{ -1 }, done_arm{ -1 }, done_n{ 0 }; float turned{ 0.0f }; double t{ -100.0 }, done_t{ -100.0 }; };
    // The forearm as last drawn, in its controller's axes: the wrist, the way to the elbow, the wrist's wide side.
    struct Arm { bool ok{ false }; glm::vec3 wrist{ 0.0f }, to{ 0.0f, 0.0f, 1.0f }, wide{ 1.0f, 0.0f, 0.0f }; };
    inline std::mutex g_mtx;
    inline View       g_view;
    inline Arm        g_arm[2];
    inline float      g_size{ 1.0f };
    inline bool       g_on{ true };
    inline View  view() { std::lock_guard _{ g_mtx }; return g_view; }
    inline void  note_wrap(int hand, float turned, double t) { std::lock_guard _{ g_mtx }; g_view.hand = hand; g_view.turned = turned; g_view.t = t; }
    inline void  note_done(int hand, double t) { std::lock_guard _{ g_mtx }; g_view.hand = -1; g_view.done_arm = 1 - hand; g_view.done_t = t; ++g_view.done_n; }
    inline Arm   arm(int s) { std::lock_guard _{ g_mtx }; return g_arm[s & 1]; }
    inline void  note_arm(int s, const glm::vec3& wrist, const glm::vec3& to, const glm::vec3& wide)
    {
        if (!std::isfinite(wrist.x + wrist.y + wrist.z + to.x + to.y + to.z + wide.x + wide.y + wide.z) || glm::length(wrist) > 0.3f || !(glm::length(to) > 0.5f)) return;
        std::lock_guard _{ g_mtx };
        g_arm[s & 1] = { true, wrist, to, wide };
    }
    inline float size() { std::lock_guard _{ g_mtx }; return g_size; }
    inline bool  on() { std::lock_guard _{ g_mtx }; return g_on; }
    inline void  set_size(float v) { std::lock_guard _{ g_mtx }; g_size = std::clamp(v, 0.7f, 2.0f); }
    inline void  set_on(bool v) { std::lock_guard _{ g_mtx }; g_on = v; }
    // The arm's axes (columns) from the two directions.
    inline glm::mat3 axes(const glm::vec3& to, const glm::vec3& wide)
    {
        const glm::vec3 y = glm::normalize(to);
        glm::vec3       x = wide - y * glm::dot(wide, y);
        if (!(glm::length(x) > 0.1f)) x = glm::cross(y, std::abs(y.z) < 0.9f ? glm::vec3{ 0, 0, 1 } : glm::vec3{ 1, 0, 0 });
        x = glm::normalize(x);
        return { x, y, glm::cross(x, y) };
    }
}
