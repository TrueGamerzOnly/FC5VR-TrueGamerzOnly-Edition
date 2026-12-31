// throwtarget (FarCry5ThrowTarget.h) and the [Moves] log (ladders, rope, wingsuit, parachute: what the motion controls for them will be built on).
//  - Each frame while something to aim is in the hand: the characters drawn (meleehit's list, up to 25 m) nearest to where the head looks; the best one is checked
//    with the game's own ray (no wall between, alive) and only then marked.
//  - At a release (throw_dir_world, the first call of a throw) within kCatch deg of the marked one: that throw follows it until the object has left.
#include "FarCry5HookThrow.h"
#include "FarCry5Stereo.h"
#include "FarCry5ThrowTarget.h"
#include "FarCry5Gesture.h"
#include "FarCry5Heavy.h"
#include "FarCry5GameRay.h"
#include "FarCry5Lua.h"
#include "FarCry5Ladder.h"
#include "FarCry5Suit.h"

#include <d3d11_1.h>
#include <glm/gtc/matrix_access.hpp>
#include <spdlog/spdlog.h>

#include <chrono>

using sclock = std::chrono::steady_clock;

namespace
{
    std::atomic<bool>  g_on{ true };
    std::atomic<float> g_cone{ 12.0f };   // throwtargetcone deg: how near the look a person must be to be marked (kept to 1.6 times that)
    constexpr float    kCatch = 40.0f, kCatchArc = 10.0f;   // the swing this near the marked one goes to it; with the trajectory shown (aimed by hand) nearer
    constexpr float    kRange = 25.0f, kRangeMelee = 12.0f;

    enum Kind { kNone, kKnifeK, kMeleeK };
    const char* kKinds[]{ "nothing", "throwing knife", "melee weapon" };

    float since(sclock::time_point t) { return t.time_since_epoch().count() == 0 ? 1e9f : std::chrono::duration<float>(sclock::now() - t).count(); }
}

namespace fc5::throwtarget
{
    bool on() { return g_on.load(); }
    void set_on(bool v) { g_on = v; }
    bool command(const std::string& cmd, const std::string& arg, float fv, bool& persist)
    {
        if (cmd == "throwtarget") g_on = arg.empty() || arg == "on" || arg == "1" || arg == "true";
        else if (cmd == "throwtargetcone") g_cone = std::clamp(fv, 2.0f, 40.0f);
        else return false;
        persist = true;
        return true;
    }
}

// What is in the hand to be aimed at people.
int FarCry5Stereo::throw_target_kind()
{
    if (!fc5::throwtarget::on() || !m_motion.load() || !m_mo.valid || m_menu_screen_on || m_cine_on || m_in_vehicle.load() || m_wheel_open.load()) return kNone;
    if (fc5::gesture::rock_shown() || fc5::gesture::throw_is_rock()) return kNone;   // a rock is a distraction: it goes where it is thrown
    if (fc5::gesture::throw_v2() && fc5::gesture::throw_phase() == fc5::gesture::ThrowPhase::Held) {
        const uint64_t item = fc5::lua::selected_throwable();
        if (item != 0 && !fc5::throwtarget::item_ok(item)) {
            static uint64_t said = 0;
            if (said != item) spdlog::info("[Target] item {:x} in the hand: not one that is aimed at people", item);
            said = item;
        }
        return fc5::throwtarget::item_ok(item) ? kKnifeK : kNone;
    }
    // A melee weapon is always in the hand: only while it is raised (the hand no lower than 25 cm under the eyes).
    if (fc5::gesture::melee_throw_on() && fc5::heavy::throw_ok(1000) && m_mel_held_melee.load() && m_mo.ctrl_valid && !m_mo.slung && !m_mo.kept && !m_unarmed && m_mo.ctrl_pos_world.z > m_world_cam_pos.z - 0.25f) return kMeleeK;
    return kNone;
}

// The head and neck of a character: its head capsule when its bones are read, else a standing person's (an animal with bones and no head: its middle).
glm::vec3 FarCry5Stereo::throw_target_point(const MeleeBody& b, bool& exact) const
{
    exact = false;
    glm::vec3 sum{ 0.0f };
    int       n = 0;
    for (const auto& c : b.caps) {
        const glm::vec3 m = 0.5f * (c.a + c.b);
        if (c.region == 1) { exact = true; return m - glm::vec3{ 0.0f, 0.0f, 0.06f }; }
        if (c.region == 0) { sum += m; n++; }
    }
    if (n > 0 && b.waiting == 0) { exact = true; return sum / float(n); }
    return b.rel + glm::vec3{ 0.0f, 0.0f, 1.55f };
}

// Each present: who is marked.
void FarCry5Stereo::throw_target_frame()
{
    auto&           s    = m_tt;
    const auto      now  = sclock::now();
    const int       kind = throw_target_kind();
    glm::vec3       d0{ 0.0f };
    float           sp0 = 0.0f;
    const bool      going = !fc5::gesture::throw_is_rock() && fc5::gesture::throw_aim(d0, sp0) && fc5::gesture::throw_phase() != fc5::gesture::ThrowPhase::Held;   // a throw let go and not over
    if (!going && s.thrown) {
        if (s.latched) spdlog::info("[Target] throw over: the last direction was {:.1f} deg off the look, the target {:.1f} m away", fc5::throwtarget::angle_deg(s.cmd, m_mo.head_world), glm::length(s.point - m_world_cam_pos));
        s.thrown = s.latched = false;
    }
    if (m_arc_wait && since(m_arc_rel_t) < 0.7f && glm::length(m_world_cam_pos - m_arc_rel_cam) > 0.12f) m_arc_rel_moved = true;
    if (kind != kNone) { s.kind = kind; s.kind_t = now; }
    s.want = kind != kNone || going;
    if (!s.want || !fc5::throwtarget::on() || !m_mo.valid) {
        s.have = s.seen = false;
        return;
    }
    // The game's answer to the last look at someone.
    fc5::gameray::Sight a{};
    if (fc5::gameray::take_sight(a) && s.have && a.id == s.ask_id && glm::length(glm::vec2{ s.root - s.ask_root }) < 1.5f) {
        const bool ok = a.clear && a.alive;
        if (ok != s.seen && s.said < 200) {
            s.said++;
            spdlog::info("[Target] {} {:.1f} m away{}{}", ok ? "marked: a person" : "not marked: a person", glm::length(s.point - m_world_cam_pos), ok ? (s.exact ? ", head read" : ", standing height") : !a.clear ? fmt::format(", something in between {:.1f} m away", a.wall) : ", not alive or not reached",
                         ok ? fmt::format(", health {:.0f}", a.health) : std::string{});
        }
        s.seen = ok;
        if (ok) s.seen_t = now;
        else if (!s.latched) {   // someone else gets a turn
            s.skip[s.skip_i & 3]   = s.root;
            s.skip_t[s.skip_i & 3] = now;
            s.skip_i++;
        }
    }
    std::vector<MeleeBody> bodies;
    glm::vec3              cam{ 0.0f };
    int                    bf = -100;
    {
        std::lock_guard _{ m_mel_mtx };
        bf = m_mel_bodies_frame;
        if (m_frame.load() - bf <= 6 && bf != s.bodies_frame) bodies = m_mel_bodies;
        cam = m_tt_cam;
    }
    if (!bodies.empty()) {
        s.bodies_frame = bf;
        const glm::vec3 eye  = m_hist[0].cur_frame >= m_frame.load() - 2 ? m_hist[0].cur_cam : m_world_cam_pos;
        const float     cone = g_cone.load(), range = (going ? s.kind : kind) == kMeleeK ? kRangeMelee : kRange;
        const float     dtp  = std::min(since(s.track_t), 1.0f);
        const MeleeBody* best = nullptr;
        float            bs = 1e9f;
        bool             bcur = false;
        for (const auto& b : bodies) {
            const glm::vec3 root = b.rel + cam;
            const bool      cur  = s.have && glm::length(glm::vec2{ root - (s.root + s.vel * dtp) }) < 0.9f && std::abs(root.z - s.root.z) < 1.5f;
            bool            ex   = false;
            const glm::vec3 p    = throw_target_point(b, ex) + cam;
            const float     dist = glm::length(p - eye), ang = fc5::throwtarget::angle_deg(p - eye, m_mo.head_world);
            float           score = ang;
            if (s.latched) {   // the throw is on its way to this one only
                if (!cur) continue;
                score = glm::length(glm::vec2{ root - s.root });
            } else {
                if (dist < 0.8f || dist > range || ang > (cur ? 1.6f * cone : cone)) continue;
                bool skip = false;
                if (!cur || !s.seen) for (int k = 0; k < 4; ++k) skip = skip || (since(s.skip_t[k]) < 0.5f && glm::length(glm::vec2{ root - s.skip[k] }) < 0.6f);
                if (skip) continue;
                if (cur) score -= 4.0f;
            }
            if (score < bs) { bs = score; best = &b; bcur = cur; }
        }
        if (best) {
            const glm::vec3 root = best->rel + cam;
            bool            ex   = false;
            const glm::vec3 p    = throw_target_point(*best, ex) + cam;
            const float     dt   = since(s.track_t);
            if (bcur && dt > 0.004f && dt < 0.5f) {
                const glm::vec3 v = (root - s.root) / dt;
                if (glm::length(v) < 12.0f) s.vel += (v - s.vel) * std::min(1.0f, dt / 0.20f);
                s.point = ex == s.exact ? glm::mix(s.point + s.vel * dt, p, 0.5f) : p;
            } else if (!bcur) {
                s.vel = glm::vec3{ 0.0f };
                s.point = p;
                s.seen  = false;
                s.ask_id++;
            }
            s.root    = root;
            s.exact   = ex;
            s.have    = true;
            s.track_t = now;
        }
    }
    if (s.have && since(s.track_t) > (s.latched ? 1.0f : 0.3f)) s.have = s.seen = false;
    // Asked again ten times a second (the script thread answers at its next tick).
    if (s.have && since(s.ask_t) > 0.1f) {
        s.ask_t    = now;
        s.ask_root = s.root;
        const glm::vec3 c = m_world_cam_pos, mid = s.root + glm::vec3{ 0.0f, 0.0f, std::max(0.4f, 0.6f * (s.point.z - s.root.z)) };
        fc5::gameray::submit_sight({ c.x, c.y, c.z, s.point.x, s.point.y, s.point.z, false }, { c.x, c.y, c.z, mid.x, mid.y, mid.z, false }, s.ask_id);
    }
    // The nearby bones (meleebones reads them within 4 m) for the marked one too, however far.
    m_tt_root_x = s.root.x;
    m_tt_root_y = s.root.y;
    m_tt_bones  = s.have;
}

// throw_dir_world: a throw is under way in direction dir (world). True: dir is now the game camera's direction for a hit on the marked person.
bool FarCry5Stereo::throw_target_dir(glm::vec3& dir)
{
    auto&      s  = m_tt;
    const auto ph = fc5::gesture::throw_phase();
    if (fc5::gesture::throw_is_rock()) return false;
    if (ph == fc5::gesture::ThrowPhase::Held) return false;   // the trajectory still being aimed
    const bool melee = ph == fc5::gesture::ThrowPhase::Idle;   // only a thrown melee weapon aims with the throw's phase idle
    if (!s.thrown) {
        s.thrown  = true;
        const float ang   = s.have ? fc5::throwtarget::angle_deg(dir, s.point - m_world_cam_pos) : 180.0f;
        const float limit = !melee && m_arc_v2_dir_ok ? kCatchArc : kCatch;
        const bool  kept  = since(s.kind_t) < 0.6f && (s.kind == kMeleeK) == melee;
        s.latched = fc5::throwtarget::on() && s.have && since(s.seen_t) < 0.5f && kept && ang <= limit;
        if (fc5::throwtarget::on() && kept)
            spdlog::info("[Target] {} let go: {}", kKinds[s.kind], s.latched ? fmt::format("sent to the marked person {:.1f} m away, {:.0f} deg from the swing", glm::length(s.point - m_world_cam_pos), ang)
                                                                 : s.have && since(s.seen_t) < 0.5f ? fmt::format("the swing went {:.0f} deg past the marked person: thrown as swung", ang) : std::string{ "nobody marked: thrown as swung" });
        if (melee) {   // what the game makes of a thrown melee weapon is measured too (its speed is not known before the first one)
            throw_arc_release(m_mo.ctrl_pos_world, dir);
            m_arc_rel_sig = fc5::throwtarget::kMeleeSig;
            m_arc_rel_v2  = false;
            s.aim_t       = -1.0f;
        }
    }
    if (!s.latched) return false;
    bool            measured = false;
    ArcFit          fit      = throw_fit_now(measured);
    if (melee) {
        fit = ArcFit{ fc5::throwtarget::kMeleeSpeed, 0.0f, 9.81f };
        if (auto it = m_arc_fit.find(fc5::throwtarget::kMeleeSig); it != m_arc_fit.end()) { fit = it->second; measured = true; }
    }
    glm::vec3       p = s.point + s.vel * std::min(since(s.track_t), 0.5f);
    if (melee) p.z -= 0.12f;   // the top of the chest: a big spinning thing, and nothing passes over the head
    glm::vec3       o = m_world_cam_pos, want = glm::normalize(p - o);
    const glm::vec3 right = glm::length(glm::cross(want, glm::vec3{ 0, 0, 1 })) > 1e-3f ? glm::normalize(glm::cross(want, glm::vec3{ 0, 0, 1 })) : glm::vec3{ 0.0f };
    o += right * fit.off_r + glm::cross(right, want) * fit.off_u;
    float t = 0.0f;
    const bool reach = fc5::throwtarget::solve(o, p, s.vel, std::max(fit.speed, 3.0f), fit.g, 0.03f, want, t);
    if (!reach && !s.reach_said) spdlog::info("[Target] out of its reach ({:.1f} m at {:.0f} m/s): thrown straight at it", glm::length(p - o), fit.speed);
    s.reach_said = !reach;
    // the game throws its lift above the camera's direction
    const float y = std::atan2(-want.x, want.y) - (melee ? glm::radians(s.side) : 0.0f), pit = std::clamp(std::asin(std::clamp(want.z, -1.0f, 1.0f)) - glm::radians(fit.up), -1.45f, 1.45f);
    dir   = glm::vec3{ -std::sin(y) * std::cos(pit), std::cos(y) * std::cos(pit), std::sin(pit) };
    s.cmd = dir;
    if (since(s.log_t) > 0.25f) {
        s.log_t = sclock::now();
        spdlog::info("[Target] aiming: {:.1f} m, {:.2f} s of flight, moving {:.1f} m/s, camera {:.1f} deg from the straight line ({:.0f} m/s, {:.1f} deg lift, from {:+.2f} right {:+.2f} up, {}), phase {}", glm::length(p - o), t, glm::length(s.vel),
                     fc5::throwtarget::angle_deg(dir, p - m_world_cam_pos), fit.speed, fit.up, fit.off_r, fit.off_u, measured ? "measured" : "known", int(ph));
    }
    // The measured launch is against the last direction asked for, not the camera's a moment after the button.
    if (melee && m_arc_wait && since(m_arc_rel_t) < 0.50f) {   // it leaves about 0.5 s after the grip: the camera and the point then
        m_arc_rel_cam   = m_world_cam_pos;
        m_arc_rel_moved = false;
        s.aim_p         = p;
        s.aim_v         = s.vel;
        s.aim_t         = since(m_arc_rel_t);
    }
    if (m_arc_wait && since(m_arc_rel_t) < (melee ? 0.50f : 0.30f)) {
        m_arc_rel_head  = dir;
        m_arc_rel_pitch = glm::degrees(std::asin(std::clamp(dir.z, -1.0f, 1.0f)));
        m_arc_rel_v2    = false;
    }
    return true;
}

// The ring round the marked head, in this eye's picture (dots written with ClearView, as the throw's trajectory).
void FarCry5Stereo::throw_target_draw(ID3D11DeviceContext* ctx, ID3D11Texture2D* eye)
{
    const auto& s = m_tt;
    if (!ctx || !eye || !s.want || !s.have || since(s.seen_t) > 0.4f || (s.thrown && !s.latched) || !m_motion.load() || m_menu_screen_on || m_cine_on || m_hist[0].cur_frame != m_frame.load()) return;
    const glm::vec3 p   = s.point + s.vel * std::min(since(s.track_t), 0.1f) + glm::vec3{ 0.0f, 0.0f, 0.03f };
    const glm::vec3 rel = p - m_hist[0].cur_cam;
    const float     dist = glm::length(rel);
    if (dist < 0.3f) return;
    ID3D11DeviceContext1* ctx1 = nullptr;
    if (FAILED(ctx->QueryInterface(__uuidof(ID3D11DeviceContext1), reinterpret_cast<void**>(&ctx1))) || !ctx1) return;
    ID3D11Device* dev = nullptr;
    ctx->GetDevice(&dev);
    ID3D11View*          view = nullptr;
    D3D11_TEXTURE2D_DESC d{};
    eye->GetDesc(&d);
    if (dev) {
        if (d.BindFlags & D3D11_BIND_RENDER_TARGET) {
            ID3D11RenderTargetView* v = nullptr;
            dev->CreateRenderTargetView(eye, nullptr, &v);
            view = v;
        } else if (d.BindFlags & D3D11_BIND_UNORDERED_ACCESS) {
            ID3D11UnorderedAccessView* v = nullptr;
            dev->CreateUnorderedAccessView(eye, nullptr, &v);
            view = v;
        }
        dev->Release();
    }
    if (view) {
        const glm::vec3 f = rel / dist, r = glm::normalize(glm::cross(f, glm::vec3{ 0.0f, 0.0f, 1.0f }) + glm::vec3{ 1e-5f, 0.0f, 0.0f }), u = glm::cross(r, f);
        const float     rad = std::max(0.19f, dist * 0.020f);   // the head's size, never under about 2.3 deg across
        const float     dot = std::clamp(float(d.Width) / 900.0f, 1.8f, 4.0f);
        const float     dark[4]{ 0.0f, 0.0f, 0.0f, 1.0f }, live[4]{ 1.0f, 0.55f, 0.10f, 1.0f }, gone[4]{ 1.0f, 0.12f, 0.08f, 1.0f };
        const float*    col = s.latched ? gone : live;
        auto disc = [&](float x, float y, float rr, const float cc[4]) {
            D3D11_RECT rows[24];
            UINT       n  = 0;
            const LONG ry = (LONG)std::floor(rr);
            for (LONG dy = -ry; dy <= ry && n < 24; ++dy) {
                const LONG hw = (LONG)std::floor(std::sqrt(std::max(0.0f, (rr + 0.5f) * (rr + 0.5f) - float(dy * dy))) - 0.5f);
                rows[n++]     = { (LONG)x - hw, (LONG)y + dy, (LONG)x + hw + 1, (LONG)y + dy + 1 };
            }
            ctx1->ClearView(view, cc, rows, n);
        };
        for (int pass = 0; pass < 2; ++pass)
            for (int k = 0; k < 16; ++k) {
                const float     a  = glm::two_pi<float>() * float(k) / 16.0f;
                const glm::vec4 cl = m_hist[0].cur_vrp * glm::vec4{ rel + (r * std::cos(a) + u * std::sin(a)) * rad, 1.0f };
                if (cl.w <= 0.05f) continue;
                const float x = (cl.x / cl.w * 0.5f + 0.5f) * d.Width, y = (0.5f - cl.y / cl.w * 0.5f) * d.Height;
                if (x < 8 || y < 8 || x > d.Width - 8.0f || y > d.Height - 8.0f) continue;
                if (pass == 0) disc(x, y, dot + 1.5f, dark);
                else disc(x, y, dot, col);
            }
        view->Release();
    }
    ctx1->Release();
}

// [Moves]: four lines a second while on a ladder, a rope, falling, in the wingsuit or under the parachute (any state of the character that is not
// standing, crouching, knocked down or seated): where the camera goes, both hands from it, the grips, and what the pad sent the game.
void FarCry5Stereo::moves_log_frame()
{
    static sclock::time_point last{}, air_t{};
    static glm::vec3          was{ 0.0f };
    static int                lines = 0;
    static bool               on_was = false;
    if (m_mo.valid) {   // hookthrow: tracking space -> the world, for the pad's side
        std::lock_guard _{ m_ref_mtx };
        if (m_have_ref) fc5::hookthrow::note_view(m_mo.cam, glm::transpose(m_mo.body_rot) * glm::mat3{ m_ref_inv });
    }
    {   // suitarms v45: how steeply the wingsuit sinks
        static fc5::suit::Speed sp;
        const double            t = std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
        const glm::vec3         c = m_world_cam_pos;
        if (sp.step(t, c.x, c.y, c.z)) {
            fc5::suit::g_sink    = sp.sink;
            fc5::suit::g_ahead   = sp.ahead;
            fc5::suit::g_speed_t = t;
        }
    }
    if (!m_motion.load() || !m_mo.valid || m_menu_screen_on || m_cine_on || lines > 2400) return;
    const int st = fc5::lua::pawn_stance(), air = fc5::lua::pawn_in_air();
    int       drv = -1, type = -1;
    const int veh = fc5::lua::vehicle_state(drv, type);
    if (air != 1) air_t = {};
    else if (air_t.time_since_epoch().count() == 0) air_t = sclock::now();
    const bool odd  = st > 1 && st != 4 && st != 18;
    const bool suit = veh == 1 && (type == 2 || type == 6);
    const bool go   = odd || suit || fc5::ladder::on_ladder() || m_falling || m_co_suit || (air == 1 && since(air_t) > 0.6f);
    const float dt  = since(last);
    if (!go) {
        if (on_was) spdlog::info("[Moves] over: state {}, in air {}, vehicle {} type {}", st, air, veh, type);
        on_was = false;
        return;
    }
    if (on_was && dt < 0.25f) return;
    const glm::vec3 cam = m_world_cam_pos, v = on_was && dt < 1.0f ? (cam - was) / dt : glm::vec3{ 0.0f };
    if (!on_was) spdlog::info("[Moves] begins: state {}, in air {}, vehicle {} type {}, at ({:.2f}, {:.2f}, {:.2f})", st, air, veh, type, cam.x, cam.y, cam.z);
    on_was = true;
    last   = sclock::now();
    was    = cam;
    lines++;
    const glm::vec3 h  = glm::normalize(m_mo.head_world);
    const float     hy = std::atan2(-h.x, h.y);
    const glm::vec3 fw{ -std::sin(hy), std::cos(hy), 0.0f }, rt{ std::cos(hy), std::sin(hy), 0.0f };
    auto hand = [&](const glm::vec3& w, bool ok) {
        const glm::vec3 r = w - cam;
        return ok ? fmt::format("({:+.2f} {:+.2f} {:+.2f})", glm::dot(r, rt), r.z, glm::dot(r, fw)) : std::string{ "(-)" };
    };
    const bool     gun_off = m_mo.slung || m_mo.kept || m_mo.bow;
    const uint64_t k = fc5::throwtarget::g_pad_sticks.load(), b = fc5::throwtarget::g_pad_buttons.load();
    auto           ax = [&](int i) { return float(int16_t(uint16_t(k >> (16 * i)))) / 32767.0f; };
    spdlog::info("[Moves] state {} air {} veh {}/{} suit {} fall {}: camera z {:.2f}, moving right {:+.1f} up {:+.1f} ahead {:+.1f} m/s, look {:+.0f} deg up; weapon hand {} other hand {} (right up ahead), grips right {} left {}; "
                 "pad left ({:+.2f} {:+.2f}) right ({:+.2f} {:+.2f}) buttons {:04x} LT {} RT {}",
                 st, air, veh, type, m_co_suit, m_falling, cam.z, glm::dot(v, rt), v.z, glm::dot(v, fw), glm::degrees(std::asin(std::clamp(h.z, -1.0f, 1.0f))),
                 hand(gun_off ? m_mo.hand_pos_world : m_mo.ctrl_pos_world, m_mo.ctrl_valid), hand(m_mo.other_pos_world, m_mo.other_valid), m_finger_grip_in[0] ? 1 : 0, m_finger_grip_in[1] ? 1 : 0,
                 ax(0), ax(1), ax(2), ax(3), unsigned(b & 0xFFFF), unsigned(b >> 16 & 0xFF), unsigned(b >> 24 & 0xFF));
}
