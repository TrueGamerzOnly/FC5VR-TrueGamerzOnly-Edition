// chuteprobe (log only, default on for now, saved; F11 Comfort > Cinematics and vehicles; the coordinator's 30 Oct note after author
//): is the open canopy a draw the mod can tell
// apart? While falling, under the game's wingsuit or parachute (chuteopen) and for 3 s after, each world draw within 8 m of the camera
// is keyed by its pixel shader and index count; a new key is logged once ("[ChuteProbe] new draw", its offset from the camera, "2-8 m
// above" marked, the shader's materials), and when the window closes a summary lists the keys by frames drawn with when each was
// first and last seen against the landing (a canopy should be drawn above the head and vanish at the landing). A skinned canopy may
// carry the player's root as its position (under the camera), so all heights are kept. Nothing on screen changes.
#include "FarCry5Stereo.h"
#include "FarCry5SessionLogs.h"
#include "FarCry5Ladder.h"
#include "FarCry5ChuteLines.h"
#include "FarCry5Record.h"

#include <spdlog/spdlog.h>

#include <algorithm>
#include <cmath>
#include <vector>

// The world pass's draws (with vehicle_probe), only while the window is open.
void FarCry5Stereo::chute_probe(ID3D11DeviceContext* ctx, UINT count)
{
    if (!m_cp_on.load()) return;
    ID3D11PixelShader* ps = nullptr;
    ctx->PSGetShader(&ps, nullptr, nullptr);
    if (!ps) return;
    ps->Release();   // only its address is kept, as a key
    ID3D11Buffer* b1 = nullptr;
    ctx->VSGetConstantBuffers(1, 1, &b1);
    if (!b1) return;
    ObjConsts c{};
    bool      have = false;
    {
        std::lock_guard _{ m_obj_mtx };
        if (auto it = m_obj_consts.find(b1); it != m_obj_consts.end()) { c = it->second; have = true; }
    }
    b1->Release();
    if (!have) return;
    const glm::vec3 rel = glm::vec3{ c.f[3], c.f[7], c.f[11] } - m_world_cam_pos;
    if (glm::length(rel) > 8.0f) return;
    const int   frame = m_frame.load();
    const float t     = std::chrono::duration<float>(std::chrono::steady_clock::now() - m_cp_t0).count();
    const auto  key   = std::make_pair(static_cast<void*>(ps), count);
    {
        std::lock_guard _{ m_cp_mtx };
        if (auto it = m_cp_draws.find(key); it != m_cp_draws.end()) {
            if (it->second.last_frame != frame) {
                it->second.last_frame = frame;
                it->second.frames++;
                it->second.last = t;
            }
            return;
        }
    }
    std::string names;
    {
        std::lock_guard _{ m_ps_mtx };
        if (auto it = m_ps_names.find(ps); it != m_ps_names.end()) names = it->second.substr(0, 160);
    }
    std::lock_guard _{ m_cp_mtx };
    if (m_cp_draws.size() >= 400) return;
    ChuteDraw d;
    d.off        = rel;
    d.frames     = 1;
    d.first      = t;
    d.last       = t;
    d.last_frame = frame;
    d.names      = names;
    m_cp_draws.emplace(key, d);
    if (m_cp_logged++ < 80)
        spdlog::info("[ChuteProbe] new draw: ps {} {} indices at ({:+.2f}, {:+.2f}, {:+.2f}) m from the camera{} ({:.1f} s into the window; {}): {}", static_cast<void*>(ps), count,
                     rel.x, rel.y, rel.z, rel.z >= 2.0f && rel.z <= 8.0f ? ", 2-8 m above" : "", t,
                     m_co_suit ? "the game says wingsuit / parachute" : m_falling ? "falling" : "after", names);
}

// Once per update_vehicle: opens the window while falling or under a wingsuit / parachute, closes it 3 s after, then the summary.
void FarCry5Stereo::chute_probe_tick()
{
    const auto now  = std::chrono::steady_clock::now();
    const bool want = m_chute_probe.load() && fc5::sessionlogs::on() && (m_falling || m_co_suit || m_chute_vehicle);
    if (want) {
        if (!m_cp_on.load()) {
            std::lock_guard _{ m_cp_mtx };
            m_cp_draws.clear();
            m_cp_logged = 0;
            m_cp_t0     = now;
            m_cp_land_t = {};
            m_cp_on     = true;
        }
        m_cp_until = now + std::chrono::seconds(3);
        return;
    }
    if (!m_cp_on.load()) return;
    if (m_cp_land_t == std::chrono::steady_clock::time_point{}) m_cp_land_t = now;   // the fall or the wingsuit / parachute over
    if (now < m_cp_until && m_chute_probe.load()) return;
    m_cp_on = false;
    std::vector<std::pair<std::pair<void*, UINT>, ChuteDraw>> v;
    {
        std::lock_guard _{ m_cp_mtx };
        v.assign(m_cp_draws.begin(), m_cp_draws.end());
        m_cp_draws.clear();
    }
    const float land = std::chrono::duration<float>(m_cp_land_t - m_cp_t0).count();
    const float span = std::chrono::duration<float>(now - m_cp_t0).count();
    std::sort(v.begin(), v.end(), [](const auto& a, const auto& b) { return a.second.frames > b.second.frames; });
    spdlog::info("[ChuteProbe] summary: {} distinct draws within 8 m over {:.1f} s, the fall or wingsuit / parachute over at {:.1f} s; the 15 drawn most:", v.size(), span, land);
    for (size_t i = 0; i < v.size() && i < 15; ++i) {
        const auto& d = v[i].second;
        spdlog::info("[ChuteProbe]   ps {} {} indices at ({:+.2f}, {:+.2f}, {:+.2f}){}: {} frames, seen {:.1f}-{:.1f} s{}: {}", v[i].first.first, v[i].first.second, d.off.x, d.off.y,
                     d.off.z, d.off.z >= 2.0f && d.off.z <= 8.0f ? " (2-8 m above)" : "", d.frames, d.first, d.last,
                     d.last < land - 0.2f ? " (gone before the end)" : d.last < land + 0.5f ? " (gone at the end)" : " (still drawn after)", d.names);
    }
}

// chuteshow (personal build, 25 Dec 2026): under the game's wingsuit or parachute, a draw taken for the player's body: its bones as posed (each
// bone's rest centre from the hands' mesh scan, through the draw's palette and object place) reaching kOver above the camera cannot be the
// body: the canopy or its lines, drawn. Once it did, it stays drawn for the flight. Every such draw is logged once as it opens and once after 3 s.
bool FarCry5Stereo::chute_canopy_draw(ID3D11DeviceContext* ctx, UINT count, UINT start, INT base, ID3D11Buffer* palette_cb)
{
    static constexpr float kOver = 1.2f;
    static std::mutex      mtx;
    static std::set<std::tuple<void*, UINT, UINT, INT>>       tall;
    static std::set<std::tuple<void*, UINT, UINT, INT, int>>  said;
    static int             last = -1000;
    static std::chrono::steady_clock::time_point t0{};
    const int  frame = m_frame.load();
    const auto now   = std::chrono::steady_clock::now();
    ID3D11Buffer* ib = nullptr;
    DXGI_FORMAT   ifmt{};
    UINT          ioff = 0;
    ctx->IAGetIndexBuffer(&ib, &ifmt, &ioff);
    if (ib) ib->Release();   // (a key only)
    const auto key = std::make_tuple(static_cast<void*>(ib), count, start, base);
    std::lock_guard _{ mtx };
    if (frame - last > 120 || frame < last) {   // a new flight
        tall.clear();
        said.clear();
        t0 = now;
    }
    last = frame;
    const int phase = now - t0 > std::chrono::seconds(3) ? 1 : 0;
    auto say = [&](const std::string& text) {
        if (said.size() < 80 && said.insert(std::make_tuple(static_cast<void*>(ib), count, start, base, phase)).second)
            spdlog::info("[ChuteShow] {:.1f} s: a draw of {} indices taken for the body: {}", std::chrono::duration<float>(now - t0).count(), count, text);
    };
    if (count == 0) { say("an indirect draw, its size not known: hidden"); return false; }
    const GloveMesh* gm = nullptr;
    if (fc5::rec::is_deferred(ctx)) {
        if (auto it = m_glove_meshes.find(key); it != m_glove_meshes.end()) gm = &it->second;
    } else gm = glove_mesh(ctx, count, start, base);
    const std::vector<glm::vec4>* rc = !gm ? nullptr : gm->rc.size() >= 256 ? &gm->rc : gm->cent.size() >= 256 ? &gm->cent : nullptr;
    if (!rc) { say(gm ? "its vertices cannot be read: hidden" : "its vertices are not read yet: hidden"); return false; }
    ID3D11Buffer* cb[3]{};
    ctx->VSGetConstantBuffers(0, 3, cb);
    float obj[12]{}, lo = 1e9f, hi = -1e9f, side = 0.0f, scale = 1.13f / 32767.0f;
    bool  have = false;
    int   n    = 0;
    fc5::chutelines::Points pts;   // chutelines
    {
        std::lock_guard l{ m_obj_mtx };
        if (cb[1]) if (auto it = m_obj_consts.find(cb[1]); it != m_obj_consts.end() && it->second.size >= 48) { std::memcpy(obj, it->second.f, sizeof(obj)); have = true; }
        if (cb[2]) if (auto it = m_obj_consts.find(cb[2]); it != m_obj_consts.end() && it->second.f[5] > 1e-7f && it->second.f[5] < 1e-2f) scale = it->second.f[5];
        auto it = palette_cb ? m_bone_data.find(palette_cb) : m_bone_data.end();
        if (have && it != m_bone_data.end() && it->second.size() >= 3072) {
            if (count == fc5::chutelines::kIndices && m_world_cam_frame == frame) {
                pts.frame = frame;
                for (int s = 0; s < 2; ++s) {
                    pts.guide[s] = fc5::chutelines::posed(fc5::chutelines::kGuide[s], it->second.data(), obj) - m_world_cam_pos;
                    pts.edge[s]  = fc5::chutelines::posed(fc5::chutelines::kEdge[s], it->second.data(), obj) - m_world_cam_pos;
                }
            }
            for (int s = 0; s < 256; ++s) {
                const glm::vec4& c = (*rc)[s];
                if (c.x < 1.0f) continue;
                const float*    m = it->second.data() + s * 12;
                const glm::vec3 r = glm::vec3{ c.y, c.z, c.w } * scale;
                const glm::vec3 o{ m[0] * r.x + m[1] * r.y + m[2] * r.z + m[3], m[4] * r.x + m[5] * r.y + m[6] * r.z + m[7], m[8] * r.x + m[9] * r.y + m[10] * r.z + m[11] };
                const glm::vec3 w = glm::vec3{ obj[0] * o.x + obj[1] * o.y + obj[2] * o.z + obj[3], obj[4] * o.x + obj[5] * o.y + obj[6] * o.z + obj[7],
                                               obj[8] * o.x + obj[9] * o.y + obj[10] * o.z + obj[11] } - m_world_cam_pos;
                if (!std::isfinite(w.x + w.y + w.z)) continue;
                lo   = std::min(lo, w.z);
                hi   = std::max(hi, w.z);
                side = std::max(side, std::hypot(w.x, w.y));
                n++;
            }
        }
    }
    for (auto* b : cb) if (b) b->Release();
    if (n > 0 && hi > kOver && hi < 40.0f) tall.insert(key);
    const bool show = tall.contains(key) && fc5::ladder::chute_show();
    if (show && pts.frame == frame) fc5::chutelines::note(pts);
    if (have && tall.contains(key)) {   // chutegrips
        const glm::vec3 x{ obj[0], obj[4], obj[8] }, y{ obj[1], obj[5], obj[9] }, z{ obj[2], obj[6], obj[10] };
        if (glm::length(x) > 0.1f && glm::length(y) > 0.1f && glm::length(z) > 0.1f) {
            const glm::mat3 r{ glm::normalize(x), glm::normalize(y), glm::normalize(z) };
            fc5::ladder::note_canopy(&r[0][0]);
        }
    }
    say(n == 0 ? std::string{ "its bones are not known: hidden" }
               : fmt::format("{} bones, {:+.2f} to {:+.2f} m from the camera's height, up to {:.2f} m aside: {}", n, lo, hi, side, show ? "the parachute, drawn" : "hidden"));
    return show;
}
