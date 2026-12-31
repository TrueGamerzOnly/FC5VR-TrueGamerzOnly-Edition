#pragma once
// carrybody (personal build v59, user 28 Dec 2026: "carrying a body glitches tf outa my hands and the body itself"): a body lifted or carried is drawn right at the player, and
// the rules that tell the player's own meshes by their place or their skin took it for the player's. The player's own meshes are the ones drawn as such while nothing is carried;
// anything else during a carry is the body, left where the game has it. (No game in here: PC test, carrybodytest.cpp.)
#include <cstdint>
#include <mutex>
#include <unordered_map>

namespace fc5::carrybody
{
    inline constexpr int kFrames = 30;   // drawn in so many frames: the player's own
    inline uint64_t key(const void* ib, uint32_t count, uint32_t start, int32_t base)
    {
        return (uint64_t(reinterpret_cast<uintptr_t>(ib)) * 0x9E3779B97F4A7C15ull) ^ (uint64_t(count) << 32) ^ (uint64_t(start) << 8) ^ uint64_t(uint32_t(base));
    }
    class Own
    {
        struct Seen { int last{ -1 }, n{ 0 }; };
        std::unordered_map<uint64_t, Seen> m;
        std::mutex                         mx;
        int                                known{ 0 };
    public:
        void note(uint64_t k, int frame)
        {
            std::lock_guard _{ mx };
            if (m.size() > 8192) { m.clear(); known = 0; }
            Seen& s = m[k];
            if (s.last != frame) { s.last = frame; if (++s.n == kFrames) ++known; }
        }
        bool own(uint64_t k)
        {
            std::lock_guard _{ mx };
            const auto it = m.find(k);
            return !known || (it != m.end() && it->second.n >= kFrames);   // (nothing learnt yet: as before)
        }
        size_t size() { std::lock_guard _{ mx }; return m.size(); }
    };
    inline Own& world() { static Own o; return o; }    // the player's body in the world's view
    inline Own& hands() { static Own o; return o; }    // the first-person arms and clothes
}
