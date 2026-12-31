// throwable (author 16 Oct):
// the game's own throwable model in the left hand and on the chest.
//
// The game draws its throwable (a rigid mesh of the weapon pass, e.g. the grenade: 2502 indices, weapon material
// #A7E51697, object transform at VS b1, previous at b3; simulator 16 Oct) only while the throw button (pad RB) is held,
// and hides the gun meanwhile. The throwable gesture (FarCry5Gesture) holds RB from the grab to the throw, so:
//  - in the hand: every weapon-pass draw that was not drawn in the last frame before the grab is the throwable; its
//    object transform is moved from the game's left hand to the left controller, the same move the left glove gets
//    (throwhand);
//  - on the chest: the throwable's draw (shaders, mesh, textures, material constants) is recorded at the grab and drawn
//    again at the chest from then on, between throws (throwchest). The game never draws it there, so the chest shows the
//    throwable of the last grab: nothing before the first grab of a session, and the old one for a moment after the
//    selection changes (until the next grab).
//  - throwlibrary on|off (new, saved, default off; 2 Nov, author 21:40, his 30 Oct question "place selected throwable model instead of the pouch"; research\2026-11-02_throwables.md): the
//    recording is kept per throwable the game says is selected (FarCry5Lua.cpp), so changing the selection brings that one's own copy at once, and the chest shows it instead of the pouch.
//    One never yet held in this session has no copy: the pouch until the player first holds it (author 3 Nov: never a fake throw to fetch it), unless throwfile has built one.
//  - throwfile on|off (new, saved, default off; 3 Nov, research\2026-11-03_throwable_models.md): the selected throwable with no copy gets one built from the game's own files
//    (FarCry5ThrowFile.cpp), drawn with the shaders and states of a weapon-pass draw of the same vertex format seen earlier in the game, so it shows as soon as it is selected. A real hold replaces it.
//    throwlibflip deg (saved, default 180): their turn on the chest about the chest's right, on top of throwrot ("they were upside down").
//  - throwhandscale x (saved, default 1.00, 0.1 to 3; 5 Nov, author): how big the throwable looks with throwv2, in the hand and on
//    the chest, all its parts together, about the point held (the name is from when it was the hand only). The grab zone of a model shown on the chest follows it. The pouch and the throw do not
//    change, and once thrown it flies at the game's own size.
#include "FarCry5Stereo.h"
#include "FarCry5Lua.h"
#include "FarCry5Record.h"
#include "FarCry5ThrowFile.h"
#include "FarCry5ThrowFx.h"
#include "FarCry5RopeHand.h"
#include "FarCry5ChuteLines.h"
#include "FarCry5ThrowProps.h"
#include "FarCry5HookRope.h"
#include "FarCry5HookThrow.h"
#include "FarCry5Bandage.h"
#include "FarCry5HandActs.h"
#include "FarCry5Ladder.h"

#include <spdlog/spdlog.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <istream>
#include <map>
#include <memory>
#include <set>
#include <thread>
#include <tuple>
#include <vector>

#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>

// The original of a hooked context method (as in FarCry5Stereo.cpp).
template <typename R, typename... A>
static R call_orig(safetyhook::InlineHook& h, int idx, ID3D11DeviceContext* ctx, A... a)
{
    if (fc5::rec::is_deferred(ctx)) return reinterpret_cast<R(STDMETHODCALLTYPE*)(ID3D11DeviceContext*, A...)>(fc5::rec::deferred_method(idx))(ctx, a...);
    return h.unsafe_call<R>(ctx, a...);
}

namespace
{
    using Key = std::tuple<void*, UINT, UINT, INT>;   // index buffer, start, count, base

    constexpr int kSrv = 16, kSmp = 16, kPsCb = 8, kVb = 4, kMaxRec = 6;   // a throwable of up to 6 parts (headset 25 Oct: 4)

    // throwstrap on|off (saved, default on; author 15 Nov 13:53Z). Their models (read from the game files, tools\bodyworn):
    //  - WPN_Throwing_Knife: 36 cm along -y from its origin, which is the blade's tip; the handle from y -0.34 to -0.24, the blade flat in y-z.
    //    The chest's usual turn (the model's z up) laid it level, pointing into the chest; in the hand the tip was held, the handle forward.
    //  - WPN_C4: a block 28 x 16 x 8 cm (y, x, z) round its origin, the detonator on its top (+z), an aerial along +y to 37 cm. It lay level.
    // Strapped: on the chest, upright and flat against it (the knife's handle up, the C4's aerial up and its top facing out), its middle on the
    // chest point; in the hand, the knife by its handle with the blade forward and upright, the C4 held at its lower end, upright, facing
    // forward. Each turn takes the model's own axes to the chest's (x right, y up, z back) or the controller's (x right, y up, -z forward).
    struct Strap
    {
        uint64_t    item;
        const char* name;
        glm::mat3   chest;      // model axes -> chest axes (its columns: where the model's x, y, z go)
        glm::vec3   chest_at;   // the model point put on the chest point
        glm::mat3   hand;       // model axes -> controller axes
        glm::vec3   grip;       // the model point put on the controller (+ throwhandpos)
    };
    const Strap kStraps[]{
        { 0x0020073973355f29ull, "WPN_Throwing_Knife", glm::mat3{ glm::vec3{ 0, 0, 1 }, glm::vec3{ 0, -1, 0 }, glm::vec3{ 1, 0, 0 } }, glm::vec3{ 0.0f, -0.18f, 0.0f },
          glm::mat3{ glm::vec3{ 1, 0, 0 }, glm::vec3{ 0, 0, -1 }, glm::vec3{ 0, 1, 0 } }, glm::vec3{ 0.0f, -0.29f, 0.0f } },
        { 0x002007583c1932e0ull, "WPN_C4", glm::mat3{ glm::vec3{ -1, 0, 0 }, glm::vec3{ 0, 1, 0 }, glm::vec3{ 0, 0, -1 } }, glm::vec3{ 0.0f, 0.0f, 0.0f },
          glm::mat3{ glm::vec3{ -1, 0, 0 }, glm::vec3{ 0, 1, 0 }, glm::vec3{ 0, 0, -1 } }, glm::vec3{ 0.0f, -0.10f, 0.0f } },
    };
    const Strap* strap_of(uint64_t item)
    {
        for (const auto& s : kStraps)
            if (s.item == item) return &s;
        return nullptr;
    }

    // throwprops: in both grenades' models bone 1 is the pin, 2 its ring, 3 the lever (read from the game files, 24 Dec). ring: its middle; out: the way it is pulled.
    struct Pin { uint64_t item; glm::vec3 ring, out; };
    const Pin kPins[]{ { 0x00200739732adedcull, { 0.0225f, -0.0386f, 0.0772f }, { 0, -1, 0 } },    // WPN_Grenade
                       { 0x00200756db498c6bull, { -0.0392f, -0.0193f, 0.0966f }, { -1, 0, 0 } } };   // WPN_Grenade_02
    const Pin* pin_of(uint64_t item)
    {
        for (const auto& p : kPins) if (p.item == item) return &p;
        return nullptr;
    }
    // Where it burns, in the model's axes: the molotov's cloth, the dynamite's and the pipe bomb's fuse.
    struct Burn { uint64_t item; glm::vec3 at; bool fuse; };
    const Burn kBurns[]{ { 0x00200739732e0f9bull, { 0.0f, -0.006f, 0.243f }, false }, { 0x002007479aaa1868ull, { 0.0f, 0.0f, 0.279f }, true }, { 0x00200758bc0015a5ull, { 0.0f, 0.0f, 0.311f }, true } };
    const Burn* burn_of(uint64_t item)
    {
        for (const auto& b : kBurns) if (b.item == item) return &b;
        return nullptr;
    }

    // One recorded draw of the throwable.
    struct Rec
    {
        Key                       key{};
        UINT                      count{ 0 }, start{ 0 };
        INT                       base{ 0 };
        ID3D11InputLayout*        il{ nullptr };
        D3D11_PRIMITIVE_TOPOLOGY  topo{ D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST };
        ID3D11Buffer*             vb[kVb]{};
        UINT                      stride[kVb]{}, off[kVb]{};
        ID3D11Buffer*             ib{ nullptr };
        DXGI_FORMAT               ib_fmt{ DXGI_FORMAT_R16_UINT };
        UINT                      ib_off{ 0 };
        ID3D11VertexShader*       vs{ nullptr };
        ID3D11PixelShader*        ps{ nullptr };
        ID3D11Buffer*             vs_cb2{ nullptr };   // CSceneGeometry, copied
        float                     obj[32]{};           // CSceneTransform (b1) as recorded: 3x4 rows + the rest
        ID3D11ShaderResourceView* srv[kSrv]{};
        ID3D11SamplerState*       smp[kSmp]{};
        ID3D11Buffer*             ps_cb[kPsCb]{};      // copies; nullptr where the camera buffer was bound
        bool                      ps_cb_view[kPsCb]{}; // the camera (VS b0) was bound there: the current one is used
        ID3D11RasterizerState*    rs{ nullptr };
        ID3D11DepthStencilState*  dss{ nullptr };
        UINT                      ds_ref{ 0 };
        ID3D11BlendState*         bs{ nullptr };
        float                     bf[4]{};
        UINT                      mask{ 0xffffffff };
        glm::mat3                 rq{ 1.0f };          // the object's axes in the game camera's (q) axes, as held
        glm::vec3                 tq{ 0.0f };          // its origin there
        glm::vec3                 Fq{ 0.0f };          // the game's left hand there when it was recorded (throwv2: the copy in the hand)
        // 28 Oct (simulator, the author's save: the molotov 8244 and the C4 16110 + 192 not seen in the hand, the knife was): a skinned part
        // (BLENDINDICES in its layout) takes its bone palette from VS b3 and b4, where a rigid one has its previous transform (b3): copied.
        bool                      skinned{ false };
        ID3D11Buffer*             bones[2]{};
        float                     geom[12]{};          // CSceneGeometry (b2) as recorded (for the log, and throwfile's own scales)

        void release()
        {
            auto rel = [](auto*& p) { if (p) p->Release(); p = nullptr; };
            rel(il); rel(ib); rel(vs); rel(ps); rel(vs_cb2); rel(rs); rel(dss); rel(bs);
            for (auto*& p : vb) rel(p);
            for (auto*& p : srv) rel(p);
            for (auto*& p : smp) rel(p);
            for (auto*& p : ps_cb) rel(p);
            for (auto*& p : bones) rel(p);
        }
    };

    template <class T> T* addref(T* p) { if (p) p->AddRef(); return p; }

    ID3D11Buffer* copy_buffer(ID3D11Device* dev, ID3D11DeviceContext* ctx, ID3D11Buffer* src)
    {
        if (!src || !dev) return nullptr;
        D3D11_BUFFER_DESC d{};
        src->GetDesc(&d);
        D3D11_BUFFER_DESC n{};
        n.ByteWidth = d.ByteWidth;
        n.Usage     = D3D11_USAGE_DEFAULT;
        n.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
        ID3D11Buffer* dst = nullptr;
        if (SUCCEEDED(dev->CreateBuffer(&n, nullptr, &dst)) && dst) ctx->CopyResource(dst, src);
        return dst;
    }

    glm::mat4 from_rows(const float* f)
    {
        glm::mat4 m{ 1.0f };
        for (int r = 0; r < 3; ++r) for (int c = 0; c < 4; ++c) m[c][r] = f[r * 4 + c];
        return m;
    }
    void to_rows(const glm::mat4& m, float* f)
    {
        for (int r = 0; r < 3; ++r) for (int c = 0; c < 4; ++c) f[r * 4 + c] = m[c][r];
    }
    glm::mat3 orthonormal(const glm::mat3& m)
    {
        glm::vec3 x = glm::normalize(m[0]);
        glm::vec3 y = m[1] - x * glm::dot(x, m[1]);
        y           = glm::length(y) > 1e-6f ? glm::normalize(y) : glm::vec3{ 0, 1, 0 };
        return glm::mat3{ x, y, glm::cross(x, y) };
    }
}

struct FarCry5Stereo::ThrowableState
{
    std::atomic<bool>  hand{ true };    // throwhand: the held throwable follows the left controller
    std::atomic<bool>  chest{ false };   // throwchest: the recorded throwable drawn on the chest between throws (off: pouch mode, the default since 28 Oct)
    std::atomic<float> rot[3]{ 0.0f, 90.0f, 0.0f };   // throwrot: its turn on the chest (yaw, pitch, roll, deg)
    std::atomic<float> hand_rot[3]{ 0.0f, 90.0f, 0.0f };   // throwhandrot: the copy's turn in the hand (throwv2), controller axes (90 deg: the knife along the controller, not hanging down)
    // throwhandrot2: the same for every throwable but the knife (2502 indices). Author 29 Oct (the
    // molotov and the grenade): the copy's axes are the controller's turned by the pitch, and +90 puts a model's up (z) down; -90 stands it up.
    std::atomic<float> hand_rot2[3]{ 0.0f, -90.0f, 0.0f };
    std::atomic<float> hand_off[3]{ 0.0f, 0.0f, 0.0f };   // throwhandpos: its origin from the controller (m, controller axes)
    std::atomic<float> hand_scale{ 1.0f };   // throwhandscale: its size in the hand and on the chest (throwv2)
    std::atomic<int>   log{ 2 };        // throwdrawlog N: the next N throwable draws logged
    std::chrono::steady_clock::time_point probe_until{};   // throwprobe S (test)
    std::set<Key>                         probe_seen;
    struct HudTex { UINT w{ 0 }, h{ 0 }; int fmt{ 0 }, slot{ 0 }; uint64_t n{ 0 }; };
    std::chrono::steady_clock::time_point hp_until{};   // hudtexprobe S (test)
    std::map<void*, HudTex>               hp;
    std::chrono::steady_clock::time_point ap_until{};   // throwallprobe S (test)
    int                                   ap_frame{ -1 }, ap_rb_frames{ 0 };
    std::set<std::tuple<UINT, UINT, INT>> ap_base, ap_seen;

    // Weapon-pass draws by frame: the last idle frame's set is "the gun"; while a throw is under way anything else is
    // the throwable.
    int           set_frame{ -1 };
    // By shape (count, start, base), not by index buffer: a weapon put back after a throw comes with new buffers (simulator 25 Oct: the gun's
    // parts looked new and spoiled the frames where the thrown throwable showed).
    using Shape = std::tuple<UINT, UINT, INT>;
    std::set<Shape> cur, idle;
    std::map<Shape, int> weapon_frames;   // personal build: idle frames each part was drawn in; one drawn in 300 of them is a weapon's, never the throwable
    bool          idle_phase{ true };

    glm::vec3 F{ 0.0f };   // the game's left hand (gloves' left-hand bones' centre), q axes (last gloves draw)
    int       F_frame{ -100 };

    std::vector<Rec> recs;
    uint64_t         recs_key{ 0 };     // throwlibrary: whose copy recs is (the game's selected throwable then)
    std::map<uint64_t, std::vector<Rec>> lib;   // throwlibrary: the others
    std::atomic<bool> library{ true };   // throwlibrary: always on since the F11 reorganisation (13 Nov), not saved
    std::atomic<float> lib_flip{ 180.0f };   // throwlibflip
    std::atomic<bool>  strap{ true };        // throwstrap (kStraps)
    uint64_t           strap_said{ 0 };      // the item throwstrap's log line was written for
    // throwfile: the shaders and states of a weapon-pass draw, per vertex size; the read in progress; the items that cannot be read.
    std::atomic<bool>  file{ true };   // throwfile: always on since the F11 reorganisation (13 Nov), not saved
    std::atomic<uint64_t> file_force{ 0 };   // throwfileitem <hex> (test): that item taken as selected
    std::map<UINT, Rec> tmpl;
    struct FileJob { uint64_t item{ 0 }; std::atomic<bool> done{ false }; bool ok{ false }; fc5::throwfile::Model m; };
    std::shared_ptr<FileJob> job;
    std::set<uint64_t> file_bad, file_said;
    std::map<uint64_t, std::array<float, 6>> file_box;   // each read model's bounding box (its own axes, metres): its grab zone on the chest
    uint64_t           zone_said{ 0 };
    ID3D11Buffer*      file_bones{ nullptr };   // identity: a skinned model in the pose it is stored in
    // throwprops: the same without the pin and its ring, and with only them.
    ID3D11Buffer*      no_pin_bones{ nullptr };
    ID3D11Buffer*      pin_bones{ nullptr };
    int                pin{ 0 };               // 0 in the grenade, 1 being pulled, 2 in the other hand, 3 falling, 4 gone
    std::chrono::steady_clock::time_point pin_t{}, prop_now{}, lit_t{};
    glm::vec3          pin_p0{ 0.0f }, pin_p{ 0.0f };   // the ring's middle (world): at the last change, and as last drawn
    glm::mat3          pin_r0{ 1.0f }, pin_r{ 1.0f };
    int                prop_pair{ -1 };
    bool               lit{ false };
    glm::vec3          burn_lag{ 0.0f }, light_lag{ 0.0f };   // the flames lean away from the hand's motion
    std::vector<Rec>   lighter;
    std::shared_ptr<FileJob> lighter_job;
    bool               lighter_bad{ false };
    std::vector<Rec>   chute_grip, chute_cable, chute_ring;   // chutegrips
    fc5::chutelines::Points chute_pts;         // chutelines: the canopy's places from the game's camera, by the body's heading
    bool               chute_tied{ false }, chute_tied_said{ false };
    std::shared_ptr<FileJob> chute_job;
    bool               chute_bad{ false }, chute_said{ false }, chute_flip{ false }, chute_way{ false }, chute_was{ false };
    glm::mat3          chute_R{ 1.0f };           // the canopy's right, ahead, up (one for both eyes)
    float              chute_u[2]{};              // 0 hanging, 1 in the fist; 0 right, 1 left
    // hookrope: the grappling hook in the fist.
    std::vector<Rec>   hook, hook_rope;
    std::shared_ptr<FileJob> hook_job;
    bool               hook_bad{ false }, hook_said{ false }, hook_low{ false };
    int                hook_mode{ 0 }, hook_hand{ 0 }, hook_throws{ -1 };   // 0 none, 1 in the fist, 2 thrown, 3 dropped
    float              hook_t{ 0.0f };
    glm::vec3          hook_at{ 0.0f }, hook_x{ 1.0f, 0.0f, 0.0f };
    fc5::hookrope::Rope   hook_line, hook_tail;
    fc5::hookrope::Flight hook_fly;
    // bandage (v59)
    std::vector<Rec>   band_strip, band_roll, band_done;
    std::shared_ptr<FileJob> band_job;
    bool               band_bad{ false };
    int                band_hand{ -1 };       // the hand going round now
    fc5::bandage::Lay  band_lay;
    std::vector<Rec> pend;              // this frame's recording, committed at the next frame unless it was a junk frame
    int              pend_frame{ -1 };
    bool             pend_peek{ false };
    int              rec_frame{ -1 };
    int              junk_frame{ -1 };   // a frame with a big new mesh (the gun coming back): nothing recorded or moved in it
    bool             grab_recorded{ false };
    std::atomic<bool> any{ false };   // recs not empty (read by the pad thread: throwable_recorded)
    uint64_t         moved{ 0 }, chest_draws{ 0 };

    ID3D11Buffer* standin[2]{};      // object transform (b1) and previous (b3) for the held throwable
    ID3D11Buffer* orig[3]{};         // VS b1..b3 as the game bound them
    ID3D11Buffer* chest_cb[kMaxRec]{};   // object transform per recorded draw, on the chest

    // The pouch (throwpouch): a small bag at the chest point, built in the gloves' vertex format from two of their own
    // vertices (texture places, defaults) and drawn with the gloves' shaders, textures and lighting, hanging on a bone
    // palette of its own.
    std::atomic<bool>  pouch{ true };   // on by default since 28 Oct (pouch mode, headset-confirmed; it was off from 18 Oct: "its just bad")
    std::atomic<float> pouch_up{ 0.03f };   // throwpouchup: the throwable's origin above the pouch's centre (m); a knife (origin at one end) then stands ~20 cm out of the top
    // The pouch's mesh per host draw: 0 the hands' draw, 1 the first-person clothing draw (throwpouchmat cloth). Each is built in its
    // host's own vertex format, from its host's own vertices.
    struct PouchMesh
    {
        ID3D11Buffer*      vb{ nullptr };
        ID3D11Buffer*      ib{ nullptr };
        UINT               n{ 0 };
        UINT               stride{ 0 };
        ID3D11InputLayout* il{ nullptr };     // the layout it was built for (rebuilt if the host's changes)
        ID3D11Buffer*      host{ nullptr };   // cloth: the clothing mesh's vertex buffer it was built from (compared only)
        int                host_frame{ -1 };  // cloth: the last frame that mesh was drawn
        bool               srv_logged{ false };
        void release()
        {
            if (vb) vb->Release();
            if (ib) ib->Release();
            vb = ib = nullptr;
            il     = nullptr;
            host   = nullptr;
        }
    };
    PouchMesh          pm[2];
    std::atomic<bool>  pouch_rebuild{ false };   // set by the pouch commands: both meshes rebuilt at the next draw (on the render thread)
    ID3D11Buffer*      pouch_bones{ nullptr };
    bool               pouch_failed{ false };
    // throwpouchmat (30 Oct, author 09:25): with
    // his bare arms the pouch took the skin's material (#D31033ED, its makeup and tattoo textures). cloth (default): it is drawn in the
    // first-person clothing draw (a Character_Clothing material, his shirt and sleeves #2892C62B), hidden with the arms, so it takes
    // their cloth texture. The game lights it either way (a G-buffer draw, lit by the deferred lighting with the world).
    std::atomic<int>   pouch_mat{ 1 };          // 0 hands, 1 cloth
    int                cloth_seen{ -1 };        // the last frame a usable clothing draw was seen
    int                cloth_wait{ -1 };        // the first frame the hands' draw waited for one (cloth)
    bool               cloth_fallback_logged{ false }, cloth_logged{ false };
    std::map<ID3D11PixelShader*, bool> cloth_ps;          // pixel shader -> a Character_Clothing material
    std::set<ID3D11VertexShader*>      cloth_vs_bad;      // clothing vertex shaders without the hands' constant slots (logged once)
    // 28 Oct (author: the pouch; his 13:48 log: "stride 36"): the gloves are several draws, not all in the
    // 40-byte skinned format; the pouch was given up for the session at the first one. Now a draw in another format is passed over
    // (logged once per layout) and the pouch is built at, and drawn with, the first draw in the right one, once per frame.
    std::set<ID3D11InputLayout*> pouch_skip[2];
    int                pouch_frame{ -1 };
    uint64_t           copy_draws{ 0 };
    uint64_t           pouch_draws{ 0 };
    std::atomic<float> pouch_back{ 0.04f };   // throwpouchback: the pouch moved this far towards the body from the throwable's chest point (m)
    std::atomic<float> pouch_tex[2]{ 0.25f, 0.75f };   // throwpouchtex A B: where in the gloves' vertex buffer the body's and the flap's texture places are taken (0..1)
    std::atomic<bool>  pouch_v2{ true };     // throwpouchv2: the 29 Oct model (soft bag, lid and flap, band, stud, tab); off: the 27 Oct shape
    std::atomic<float> pouch_uv{ 0.04f };    // throwpouchuv: how much of the hands' surface (m) each pouch surface's texture spans; 0: one texel per part (as before)
    // throwv2rb grab: the copy goes in the hand only once this hold's own recording is in (the game's selected throwable, not the last one).
    bool               hand_ok{ false };
    // After a hold ends (put back or thrown; author 29 Oct): the game keeps drawing
    // its throwable a while as it puts it away; the recorded parts stay hidden until a frame goes by without them (at most 10 s).
    bool               active_was{ false }, linger{ false };
    int                linger_last{ 0 };
    std::chrono::steady_clock::time_point linger_t0{};
    int                big_logs{ 0 }, big_frame{ -1 };
    bool               was_held{ false };
};

// slingthrowhide (FarCry5Holster.cpp): a draw of the last frame before the throw (the weapon's parts, by shape).
bool FarCry5Stereo::throwable_idle_part(UINT count, UINT start, INT base) const
{
    return m_th && m_th->idle.contains(ThrowableState::Shape{ count, start, base });
}

void FarCry5Stereo::throwable_note_support(const glm::mat4&, const glm::vec3& F)
{
    if (!m_th) m_th = new ThrowableState{};
    m_th->F       = F;
    m_th->F_frame = m_frame.load();
}

bool FarCry5Stereo::throwable_draw(ID3D11DeviceContext* ctx, UINT count, UINT start, INT base, bool record_only)
{
    if (!m_th) m_th = new ThrowableState{};
    auto&      t     = *m_th;
    const int  frame = m_frame.load();
    const auto phase = fc5::gesture::throw_phase();
    const bool rb    = m_rb_down.load();   // any throw (left grip + B too) shows the game's throwable: recorded for the chest
    // Also while the game's throw animation lets it go (Follow). throwv2: in the hand before RB the game draws no throwable (the mod's
    // copy is drawn instead: throwable_hand), so only RB or the throw's own phases count.
    const bool held  = fc5::gesture::throw_v2() ? (rb || phase == fc5::gesture::ThrowPhase::Throw || phase == fc5::gesture::ThrowPhase::Follow)
                                                : phase != fc5::gesture::ThrowPhase::Idle;
    const bool peek  = fc5::gesture::throw_peeking();
    if (t.file.load() && !rb && phase == fc5::gesture::ThrowPhase::Idle) throwfile_note(ctx);
    if (frame != t.set_frame) {
        const bool active = phase != fc5::gesture::ThrowPhase::Idle || rb;
        if (t.active_was && !active && fc5::gesture::throw_v2() && !t.recs.empty()) {
            t.linger      = true;
            t.linger_t0   = std::chrono::steady_clock::now();
            t.linger_last = frame;
        }
        if (active) t.linger = false;
        t.active_was = active;
        if (t.idle_phase) {
            t.idle = std::move(t.cur);
            for (const auto& s : t.idle) t.weapon_frames[s]++;
        }
        t.cur.clear();
        t.set_frame  = frame;
        t.idle_phase = phase == fc5::gesture::ThrowPhase::Idle && !rb;
        if (t.idle_phase) t.grab_recorded = false;
        // The last frame's recording, kept only if no big new mesh came in that frame (the gun coming back after a throw: headset 25 Oct,
        // a multi-part throwable recorded and thrown away again every frame while the gun came back): the chest keeps the last good one.
        if (!t.pend.empty()) {
            if (t.pend_frame != t.junk_frame) {
                for (auto& r : t.recs) r.release();
                t.recs          = std::move(t.pend);
                t.recs_key      = fc5::lua::selected_throwable();
                t.any           = true;
                t.grab_recorded = true;
                t.hand_ok       = phase == fc5::gesture::ThrowPhase::Held || phase == fc5::gesture::ThrowPhase::Aim;
                std::string parts;
                for (const auto& r : t.recs) parts += fmt::format(" {}{}", r.count, r.skinned ? " (skinned)" : "");
                spdlog::info("[Throwable] recorded for the chest: {} draws (indices:{}), {:.2f} m from the game camera{}", t.recs.size(), parts, glm::length(t.recs.front().tq),
                             t.pend_peek ? " (peek)" : "");
                if (t.pend_peek) fc5::gesture::throw_peek_seen();
                // What the game drew it with, for throwfile's own copies to compare (once per recording).
                for (const auto& r : t.recs) {
                    std::string geom, srvs, psn;
                    for (float f : r.geom) geom += fmt::format(" {:.6g}", f);
                    std::vector<std::pair<std::string, UINT>> slots;
                    {
                        std::lock_guard _{ m_ps_mtx };
                        if (auto it = m_ps_names.find(r.ps); it != m_ps_names.end()) psn = it->second.substr(0, 9);
                        if (auto it = m_ps_tex_slots.find(r.ps); it != m_ps_tex_slots.end()) slots = it->second;
                    }
                    for (int i = 0; i < kSrv; ++i) {
                        if (!r.srv[i]) continue;
                        D3D11_SHADER_RESOURCE_VIEW_DESC vd{};
                        r.srv[i]->GetDesc(&vd);
                        ID3D11Resource* res = nullptr;
                        r.srv[i]->GetResource(&res);
                        D3D11_TEXTURE2D_DESC td{};
                        if (res && vd.ViewDimension == D3D11_SRV_DIMENSION_TEXTURE2D) static_cast<ID3D11Texture2D*>(res)->GetDesc(&td);
                        if (res) res->Release();
                        const auto it = std::find_if(slots.begin(), slots.end(), [&](const auto& q) { return q.second == UINT(i); });
                        srvs += fmt::format(" t{} {} {}x{} view {};", i, it != slots.end() ? it->first : std::string{ "?" }, td.Width, td.Height, int(vd.Format));
                    }
                    spdlog::info("[Throwable] recorded draw {} indices, pixel shader {}, stride {}: CSceneGeometry{};{}", r.count, psn, r.stride[0], geom, srvs);
                }
            } else {
                for (auto& r : t.pend) r.release();
                spdlog::info("[Throwable] a recording dropped: a big new mesh came in the same frame (the gun coming back)");
            }
            t.pend.clear();
        }
    }
    ID3D11Buffer* ib = nullptr;
    DXGI_FORMAT   fmt{};
    UINT          ib_off = 0;
    ctx->IAGetIndexBuffer(&ib, &fmt, &ib_off);
    const Key key{ ib, start, count, base };
    if (t.linger) {
        if (frame - t.linger_last > 20 || std::chrono::steady_clock::now() - t.linger_t0 > std::chrono::seconds(10)) {
            t.linger = false;
            spdlog::info("[Throwable] the game's throwable put away ({:.1f} s after the hold ended)", std::chrono::duration<float>(std::chrono::steady_clock::now() - t.linger_t0).count());
        } else if (std::any_of(t.recs.begin(), t.recs.end(), [&](const Rec& r) { return r.key == key; })) {
            t.linger_last = frame;
            if (ib) ib->Release();
            return true;   // not drawn
        }
    }
    const ThrowableState::Shape shape{ count, start, base };
    t.cur.insert(shape);
    // throwprobe S (test): for S seconds every weapon-pass draw that the last idle frame did not have is logged once, whatever
    // the pad does (which draws a rock throw, a D-pad throw or a cancelled throw makes).
    if (std::chrono::steady_clock::now() < t.probe_until && !t.idle.empty() && !t.idle.contains(shape) && t.probe_seen.insert(key).second)
        spdlog::info("[ThrowProbe] frame {}: new weapon-pass draw {} indices from {} base {} (index buffer {}), RB {}, phase {}", frame, count, start, base, (void*)ib, rb, int(phase));
    if (!(held || rb) || t.idle.empty() || t.idle.contains(shape) || !fc5::gesture::throw_on()) {
        if (ib) ib->Release();
        return false;
    }
    // Personal build: a weapon raised again while the throwable is held (the pistol) was recorded as the throwable and shown on the chest.
    if (const auto wf = t.weapon_frames.find(shape); wf != t.weapon_frames.end() && wf->second >= 300) {
        static int said = 0;
        if (said < 40) {
            said++;
            spdlog::info("[Throwable] a known weapon's part ({} indices) came up during the hold (phase {}): not taken for the throwable", count, int(phase));
        }
        if (ib) ib->Release();
        return false;
    }
    // A big new mesh is not a throwable (simulator 25 Oct: with none left, RB brought back the gun's parts, 11040 and 16110 indices, which
    // were recorded and drawn in the hand): that frame records nothing (knife 2502, rock 582).
    // Headset 27 Oct (throwv2rb grab, author): with RB held from the grab a big
    // new mesh came with them while still in the hand (no gun coming back then), and the frame's early return left the game's own
    // throwable drawn where the game holds it. Now a junk frame only records nothing (the game's throwable is still hidden), and while
    // the game holds the throw ready from the grab (Held, Aim) a big mesh does not make the frame junk.
    // Headset 27 Oct 21:10 (author): that big mesh is the throwable itself, the
    // molotov's main part (11040 indices from 0 in the index buffer of its 4122-index part): held from the grab it is recorded and hidden
    // like any part (the 25 Oct "gun's parts, 11040 and 16110" were most likely the molotov too).
    const bool ready = fc5::gesture::throw_v2_rb_grab() && (phase == fc5::gesture::ThrowPhase::Held || phase == fc5::gesture::ThrowPhase::Aim);
    if (count > 8000) {
        if (t.big_logs < 40 && t.big_frame != frame && (!ready || t.big_frame < frame - 1)) {
            t.big_logs++;
            spdlog::info("[Throwable] a big new mesh in the weapon pass: {} indices from {}, phase {}{}", count, start, int(phase), ready ? " (held from the grab: a part of the throwable)" : " (that frame records nothing)");
        }
        t.big_frame = frame;
        if (!ready) {
            t.junk_frame = frame;
            if (ib) ib->Release();
            return false;
        }
    }
    const bool junk = t.junk_frame == frame;
    if (count <= 8000) m_arc_sig = count;   // throwarc: the throwable in hand (its measured launch, per throwable)
    // The throwable. A rigid mesh: object transform at b1 (128 B), previous at b3.
    ID3D11Buffer* cb[4]{};
    ctx->VSGetConstantBuffers(0, 4, cb);
    float obj[32]{}, prev[32]{};
    bool  have = false;
    {
        std::lock_guard _{ m_obj_mtx };
        auto it1 = cb[1] ? m_obj_consts.find(cb[1]) : m_obj_consts.end();
        auto it3 = cb[3] ? m_obj_consts.find(cb[3]) : m_obj_consts.end();
        if (it1 != m_obj_consts.end() && it1->second.size == 128) {
            std::memcpy(obj, it1->second.f, sizeof(obj));
            std::memcpy(prev, (it3 != m_obj_consts.end() && it3->second.size == 128) ? it3->second.f : it1->second.f, sizeof(prev));
            have = true;
        }
    }
    const auto& hm    = m_hand_map;
    const bool  fresh = have && m_mo.valid && m_mo.other_valid && frame - hm.frame <= 1;
    if (t.log.load() > 0) {
        t.log--;
        spdlog::info("[Throwable] the game's throwable drawn: {} indices from {} (index buffer {}), object at ({:.2f}, {:.2f}, {:.2f}){}", count, start, (void*)ib, obj[3], obj[7], obj[11],
                     have ? "" : ", no rigid transform at b1: left as drawn");
    }
    // Record it for the chest, once per press (the draws of the first frame it shows, committed at the next frame if that frame was
    // clean). Simulator 25 Oct, the author's save: his other throwable is not drawn at all while RB is held, only in the throw itself (Throw,
    // Follow; in the headset its first frame there had 3 parts), so those count too; a frame where the gun comes back is not clean.
    // rockhand: a rock throw's draws are not the chest's throwable: only named in the log (rock 582 indices; another count: a can or a bone).
    const bool a_rock = fc5::gesture::throw_is_rock();
    if (a_rock && held) {
        static UINT said_count = 0;
        static auto said_t     = std::chrono::steady_clock::now() - std::chrono::hours(1);
        const auto  tn         = std::chrono::steady_clock::now();
        if (count != said_count || tn - said_t > std::chrono::seconds(3)) {
            said_count = count;
            spdlog::info("[Rock] the game draws {} indices from {} in its throw (phase {})", count, start, int(phase));
        }
        said_t = tn;
    }
    const bool rec_ok = held && !junk && !a_rock;
    if (fresh && rec_ok && !t.grab_recorded && (t.pend.empty() || t.pend_frame == frame)) {
        if (t.pend.empty()) {
            t.pend_frame = frame;
            t.pend_peek  = peek;
        }
        const bool dup = std::any_of(t.pend.begin(), t.pend.end(), [&](const Rec& r) { return r.key == key; });
        if ((int)t.pend.size() < kMaxRec && !dup) {
            Rec r{};
            r.key   = key;
            r.count = count;
            r.start = start;
            r.base  = base;
            ctx->IAGetInputLayout(&r.il);
            ctx->IAGetPrimitiveTopology(&r.topo);
            ctx->IAGetVertexBuffers(0, kVb, r.vb, r.stride, r.off);
            r.ib     = addref(ib);
            r.ib_fmt = fmt;
            r.ib_off = ib_off;
            ctx->VSGetShader(&r.vs, nullptr, nullptr);
            ctx->PSGetShader(&r.ps, nullptr, nullptr);
            ctx->PSGetShaderResources(0, kSrv, r.srv);
            ctx->PSGetSamplers(0, kSmp, r.smp);
            ctx->RSGetState(&r.rs);
            ctx->OMGetDepthStencilState(&r.dss, &r.ds_ref);
            ctx->OMGetBlendState(&r.bs, r.bf, &r.mask);
            ID3D11Device* dev = nullptr;
            ctx->GetDevice(&dev);
            auto copy_cb = [&](ID3D11Buffer* src) -> ID3D11Buffer* {
                if (!src || !dev) return nullptr;
                D3D11_BUFFER_DESC d{};
                src->GetDesc(&d);
                D3D11_BUFFER_DESC n{};
                n.ByteWidth = d.ByteWidth;
                n.Usage     = D3D11_USAGE_DEFAULT;
                n.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
                ID3D11Buffer* dst = nullptr;
                if (SUCCEEDED(dev->CreateBuffer(&n, nullptr, &dst)) && dst) ctx->CopyResource(dst, src);
                return dst;
            };
            r.vs_cb2 = copy_cb(cb[2]);
            {
                std::lock_guard _{ m_obj_mtx };
                if (auto it = cb[2] ? m_obj_consts.find(cb[2]) : m_obj_consts.end(); it != m_obj_consts.end()) std::memcpy(r.geom, it->second.f, sizeof(r.geom));
            }
            {
                std::lock_guard _{ m_ps_mtx };
                if (auto it = m_layouts.find(r.il); it != m_layouts.end())
                    r.skinned = std::any_of(it->second.begin(), it->second.end(), [](const LayoutElem& e) { return _stricmp(e.semantic.c_str(), "BLENDINDICES") == 0; });
            }
            if (r.skinned) {
                ID3D11Buffer* bc[2]{};
                ctx->VSGetConstantBuffers(3, 2, bc);
                for (int i = 0; i < 2; ++i) {
                    r.bones[i] = copy_cb(bc[i]);
                    if (bc[i]) bc[i]->Release();
                }
            }
            ID3D11Buffer* pcb[kPsCb]{};
            ctx->PSGetConstantBuffers(0, kPsCb, pcb);
            for (int i = 0; i < kPsCb; ++i) {
                r.ps_cb_view[i] = pcb[i] && pcb[i] == cb[0];
                if (pcb[i] && !r.ps_cb_view[i]) r.ps_cb[i] = copy_cb(pcb[i]);
                if (pcb[i]) pcb[i]->Release();
            }
            if (dev) dev->Release();
            std::memcpy(r.obj, obj, sizeof(obj));
            const glm::mat4 O = from_rows(obj);
            r.rq              = hm.rot * glm::mat3{ O };
            r.tq              = hm.rot * (glm::vec3{ O[3] } - hm.cam);
            r.Fq              = t.F;
            t.pend.push_back(r);
        }
    }
    // In the hand: the move that puts the game's left hand on the left controller (as the gloves get it, FarCry5Stereo
    // weapon_draw_impl), from this frame's placement and the last gloves draw's hand centre.
    const bool hide = peek || fc5::gesture::throw_v2();
    if (!record_only && held && have && (hide || (fresh && t.hand.load() && frame - t.F_frame <= 2))) {
        // throwv2 with throwv2hand right: the right hand (its own controller, also with the weapon on the sling).
        glm::vec3 hp = m_mo.other_pos_world;
        glm::mat3 hr = m_mo.other_rot_world;
        throwable_hold_pose(hp, hr);
        const glm::mat3 rT = glm::transpose(hm.rot);
        const glm::mat3 WT = glm::transpose(hm.w_rot);
        const glm::mat3 LR = hr * hm.corr;
        const glm::mat3 G  = rT * WT * LR * hm.rot;
        const glm::vec3 c  = hm.cam + rT * (hm.grip + WT * (hp - hm.w_pos)) - rT * WT * LR * t.F;
        glm::mat4       A{ G };
        A[3] = glm::vec4{ c - G * hm.cam, 1.0f };
        float o1[32], o3[32];
        std::memcpy(o1, obj, sizeof(o1));
        to_rows(A * from_rows(obj), o1);
        // nearfine: the game's throwable moved to the hand: the game camera + G (its place from the camera) + the hand's offset.
        if (!hide) near_place(o1, glm::dmat3{ G } * near_u(obj, obj + 16) + glm::dvec3{ rT * (hm.grip + WT * fine_from_grip(hp, hm.w_pos)) - rT * WT * LR * t.F }, 1);
        if (peek || fc5::gesture::throw_v2()) {
            // throwpeek: the game's throwable is only looked at (recorded), not shown: collapsed to a point in front of the camera. throwv2: the
            // mod's copy is in the hand instead (the game's raise and throw animation do not move it).
            glm::mat4 Z{ 0.0f };
            Z[3] = glm::vec4{ hm.cam, 1.0f };
            to_rows(Z, o1);
        }
        std::memcpy(o3, o1, sizeof(o3));   // no motion of its own (as the moved gloves: DLSS takes it with the view)
        ID3D11Device* dev = nullptr;
        ctx->GetDevice(&dev);
        for (auto*& s : t.standin) {
            if (s || !dev) continue;
            D3D11_BUFFER_DESC d{};
            d.ByteWidth = 128;
            d.Usage     = D3D11_USAGE_DEFAULT;
            d.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
            dev->CreateBuffer(&d, nullptr, &s);
        }
        if (dev) dev->Release();
        if (t.standin[0] && t.standin[1] && !m_th_cb_swapped) {
            ctx->VSGetConstantBuffers(1, 3, t.orig);
            call_orig<void>(m_update_sub_hook, 48, ctx, static_cast<ID3D11Resource*>(t.standin[0]), 0u, static_cast<const D3D11_BOX*>(nullptr), static_cast<const void*>(o1), 0u, 0u);
            call_orig<void>(m_update_sub_hook, 48, ctx, static_cast<ID3D11Resource*>(t.standin[1]), 0u, static_cast<const D3D11_BOX*>(nullptr), static_cast<const void*>(o3), 0u, 0u);
            ID3D11Buffer* b[3]{ t.standin[0], t.orig[1], t.standin[1] };
            call_orig<void>(m_vs_cb_hook, 7, ctx, 1u, 3u, static_cast<ID3D11Buffer* const*>(b));
            m_th_cb_swapped   = true;
            m_hand_cb_swapped = true;   // the draw hooks restore through hands_cb_restore
            if (t.moved++ % 300 == 0)
                spdlog::info("[Throwable] in the left hand: moved from the game's left hand ({:.2f}, {:.2f}, {:.2f}) (q) to the left controller ({:.2f}, {:.2f}, {:.2f})", t.F.x, t.F.y,
                             t.F.z, m_mo.other_pos_world.x, m_mo.other_pos_world.y, m_mo.other_pos_world.z);
        }
    }
    for (auto* b : cb) if (b) b->Release();
    if (ib) ib->Release();
    // throwv2: a new draw while the throwable is held that has no rigid transform to collapse (a skinned throwable) is not drawn at all.
    return !record_only && !have && fc5::gesture::throw_v2();
}

void FarCry5Stereo::throwable_restore(ID3D11DeviceContext* ctx)
{
    m_th_cb_swapped = false;
    if (!m_th) return;
    call_orig<void>(m_vs_cb_hook, 7, ctx, 1u, 3u, static_cast<ID3D11Buffer* const*>(m_th->orig));
    for (auto*& p : m_th->orig) {
        if (p) p->Release();
        p = nullptr;
    }
}

// On the chest: the recorded draws, drawn just before the gloves (the gloves draw's targets and camera are bound), at the
// throwable's place on the chest, turned by throwrot in the body's frame. Every binding changed is put back.
void FarCry5Stereo::throwable_chest(ID3D11DeviceContext* ctx)
{
    if (!m_th) m_th = new ThrowableState{};
    auto& t = *m_th;
    // throwlibrary saved on: its command comes with the settings, before the game's scripts are ready, and the query is refused then (author 4 Nov 20:50: 4.5 s too early, so nothing was ever selected and only the pouch showed). Asked again here.
    if (t.library.load()) fc5::lua::throwable_query(true);
    // throwlibrary: the selection changed: the copy in use put away, that one's own copy taken out (or none, until its first grab).
    const uint64_t forced = t.file_force.load();   // throwfileitem (test)
    const bool     rock = fc5::gesture::rock_shown();   // rockhand: the rock's own model from the game's files (WPN_Rock)
    const uint64_t sel = forced ? forced : rock ? 0x00200739732e8e7dull : t.library.load() ? fc5::lua::selected_throwable() : 0;
    if (t.library.load() && sel != 0 && sel != t.recs_key && (rock || fc5::gesture::throw_phase() == fc5::gesture::ThrowPhase::Idle) && !m_rb_down.load()) {
        if (!t.recs.empty() && t.recs_key != 0) {
            auto& old = t.lib[t.recs_key];
            for (auto& r : old) r.release();
            old = std::move(t.recs);
        } else {
            for (auto& r : t.recs) r.release();
        }
        t.recs.clear();
        if (const auto it = t.lib.find(sel); it != t.lib.end()) {
            t.recs = std::move(it->second);
            t.lib.erase(it);
            spdlog::info("[Throwable] throwlibrary: the selected throwable's own copy ({} draws)", t.recs.size());
        }
        t.recs_key = sel;
    }
    if (t.file.load()) throwfile_step(ctx, sel);
    // throwlibrary: its copy on the chest instead of the pouch, once there is one.
    const bool lib_chest = t.library.load() && !t.recs.empty();
    throwable_pouch(ctx);
    // throwv2: in the hand before RB (the game draws nothing there then), the recorded copy goes to the holding hand instead.
    const auto ph      = fc5::gesture::throw_phase();
    const bool hold    = rock || ph == fc5::gesture::ThrowPhase::Held || ph == fc5::gesture::ThrowPhase::Aim;
    if (hold && !t.was_held) t.hand_ok = false;   // a new grab: with throwv2rb grab, nothing in the hand until the game has drawn this one
    t.was_held = hold;
    // (The game's own throwable is hidden throughout with throwv2: throwable_draw.) Until RB is let go at the throw (Held, Aim).
    const bool in_hand = fc5::gesture::throw_v2() && hold && (rock || !fc5::gesture::throw_v2_rb_grab() || t.hand_ok || fc5::gesture::throw_arm_step());
    // throwprops: the pin's and the fuse's state (changed at the first eye of a pair only).
    const auto av    = fc5::gesture::throw_arm_view();
    const bool props = fc5::throwfx::on() && fc5::gesture::throw_v2() && fc5::gesture::throw_on() && !t.recs.empty();
    const Pin* pin   = props && av.kind == 1 ? pin_of(t.recs_key) : nullptr;
    const Burn* burn = props && av.kind == 2 && in_hand ? burn_of(t.recs_key) : nullptr;
    const bool new_pair = (m_frame.load() & ~1) != t.prop_pair;
    float      prop_dt  = 0.0f;
    if (new_pair) {
        const auto now = std::chrono::steady_clock::now();
        prop_dt        = std::clamp(std::chrono::duration<float>(now - t.prop_now).count(), 0.0f, 0.1f);
        t.prop_now     = now;
        t.prop_pair    = m_frame.load() & ~1;
        auto to = [&](int s) {
            t.pin    = s;
            t.pin_t  = now;
            t.pin_p0 = t.pin_p;
            t.pin_r0 = t.pin_r;
            spdlog::info("[Throwable] throwprops: the pin {}", s == 1 ? "is being pulled" : s == 2 ? "is in the other hand" : s == 3 ? "is let go" : s == 4 ? "is gone" : "is in the grenade");
        };
        if (!pin) t.pin = 0;
        else if (in_hand && !av.done) {
            if ((av.taken ? 1 : 0) != t.pin) to(av.taken ? 1 : 0);
        } else if (t.pin == 1) to(2);
        else if (t.pin == 0 && in_hand) t.pin = 4;   // pulled between two pictures: nothing to start from
        else if (t.pin == 2 && !av.grip) to(3);
        else if (t.pin == 3 && now - t.pin_t > std::chrono::milliseconds(1200)) to(4);
        const bool lit = burn && av.done;
        if (lit && !t.lit) t.lit_t = now;
        t.lit = lit;
    }
    const bool pin_out = pin && t.pin >= 1 && t.pin <= 3 && (t.pin > 1 || in_hand);
    const bool main_ok = !t.recs.empty() && fc5::gesture::throw_on() && (in_hand || ((t.chest.load() || lib_chest) && ph == fc5::gesture::ThrowPhase::Idle));
    // chutegrips: under the open parachute, its two grips.
    const auto cv    = fc5::ladder::chute_view();
    const bool chute = cv.on && fc5::ladder::chute_grips() && !t.chute_grip.empty() && !t.chute_cable.empty() && !t.chute_ring.empty();
    if (!cv.on && t.chute_was) t.chute_u[0] = t.chute_u[1] = 0.0f;
    if (!cv.on) t.chute_way = t.chute_flip = t.chute_tied = t.chute_tied_said = false;
    if (new_pair && chute) {
        // On the body's heading, level: in front of the player whichever way the canopy has turned.
        const glm::vec3 f{ -m_mo.chest_rot_world[2].x, -m_mo.chest_rot_world[2].y, 0.0f };
        if (m_mo.chest_valid && glm::length(f) > 0.2f) {
            const glm::vec3 a = glm::normalize(f);
            t.chute_R         = glm::mat3{ glm::cross(a, glm::vec3{ 0, 0, 1 }), a, glm::vec3{ 0, 0, 1 } };
        }
        for (int h = 0; h < 2; ++h) t.chute_u[h] = fc5::ladder::ChuteGrip::ease(t.chute_u[h], cv.hold[h], prop_dt);
        // chutelines: once for both eyes; while the canopy is not drawn (out of sight) its last places turn with the body.
        if (const auto p = fc5::chutelines::last(); m_frame.load() - p.frame >= 0 && m_frame.load() - p.frame <= 3) {
            const glm::mat3 to = glm::transpose(t.chute_R);
            const int       w  = glm::dot(p.guide[0] - p.guide[1], t.chute_R[0]) < 0.0f ? 1 : 0;   // by the player's own sides
            for (int s = 0; s < 2; ++s) { t.chute_pts.guide[s] = to * p.guide[s ^ w]; t.chute_pts.edge[s] = to * p.edge[s ^ w]; }
            t.chute_tied = true;
        }
    }
    t.chute_was = cv.on;
    // hookrope: taken, swung, thrown or let go: once for both eyes.
    const auto hv = fc5::hookthrow::view();
    if (t.hook_throws < 0) t.hook_throws = hv.throws;
    if (new_pair) {
        const bool      off   = m_mo.slung || m_mo.kept;
        auto            fist  = [&](int h) {   // the hollow of the fist as drawn
            const bool weapon = (h == 1) == m_left_handed.load();
            const auto df     = fc5::ropehand::drawn_fist(h);
            return (!weapon ? m_mo.other_pos_world : off ? m_mo.hand_pos_world : m_mo.ctrl_pos_world) + (!weapon ? m_mo.other_rot_world : off ? m_mo.hand_rot_world : m_mo.ctrl_rot_world) * df.c;
        };
        const int  now_h  = hv.hold[0] ? 0 : hv.hold[1] ? 1 : -1;
        const bool usable = m_mo.valid && fc5::hookthrow::rope_on() && !t.hook.empty() && !t.hook_rope.empty();
        auto&      L      = t.hook_line;
        t.hook_t += prop_dt;
        if (!usable) t.hook_mode = 0;
        else if (t.hook_mode == 1 && hv.throws != t.hook_throws) {
            t.hook_mode = 2;
            t.hook_t    = 0.0f;
            t.hook_fly  = { L.p[L.last()], L.v[L.last()], hv.to, false };
        } else if (now_h >= 0 && (t.hook_mode != 1 || now_h != t.hook_hand)) {
            t.hook_mode = 1;
            t.hook_hand = now_h;
            t.hook_t    = 0.0f;
            t.hook_low  = false;
            L.start(fist(now_h), fc5::hookrope::kLine, true);
            t.hook_tail.start(fist(now_h), fc5::hookrope::kTail, false);
        } else if (t.hook_mode == 1 && now_h < 0) {
            t.hook_mode = 3;
            t.hook_t    = 0.0f;
        }
        t.hook_throws = hv.throws;
        if (t.hook_mode && t.hook_mode != 3) t.hook_at = fist(t.hook_hand);
        if (t.hook_mode == 1) {
            const float out = 0.3f + t.hook_t / 0.35f;
            L.step(t.hook_at, prop_dt, out, false);
            t.hook_tail.step(t.hook_at, prop_dt, out, false);
            const glm::vec3 sw  = L.swing();
            const bool      low = L.p[L.last()].z < t.hook_at.z - 0.6f && glm::length(sw) > 3.5f;
            fc5::hookthrow::note_swing(sw, low && !t.hook_low);
            t.hook_low = low;
        } else if (t.hook_mode == 2) {
            t.hook_fly.step(prop_dt);
            if (t.hook_t > 1.6f) t.hook_mode = 0;   // (the game's own hands with the hook come before)
        } else if (t.hook_mode == 3) {
            L.step(L.p[0], prop_dt, 1.0f, true);
            t.hook_tail.step(t.hook_tail.p[0], prop_dt, 1.0f, true);
            if (t.hook_t > 0.8f) t.hook_mode = 0;
        }
        if (t.hook_mode && t.hook_mode != 2 && (!L.sane() || !t.hook_tail.sane())) {
            spdlog::info("[Hook] the rope went wild: hung straight again");
            L.start(t.hook_at, fc5::hookrope::kLine, true);
            t.hook_tail.start(t.hook_at, fc5::hookrope::kTail, false);
        }
    }
    const bool hooked = t.hook_mode != 0 && !t.hook.empty() && !t.hook_rope.empty();
    // bandage: the arm it goes on (world), the hand with the roll in the arm's axes.
    const auto   bv     = fc5::bandage::view();
    const double b_now  = std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
    const float  b_size = fc5::bandage::size();
    const bool   b_ok   = m_mo.valid && fc5::bandage::on() && !t.band_strip.empty() && !t.band_roll.empty() && !t.band_done.empty();
    auto b_ctrl = [&](int h, glm::mat3& r, glm::vec3& p) {
        const bool weapon = (h == 1) == m_left_handed.load(), off = m_mo.slung || m_mo.kept || m_mo.bow;
        r = !weapon ? m_mo.other_rot_world : off ? m_mo.hand_rot_world : m_mo.ctrl_rot_world;
        p = !weapon ? m_mo.other_pos_world : off ? m_mo.hand_pos_world : m_mo.ctrl_pos_world;
        return weapon ? m_mo.ctrl_valid : m_mo.other_valid;
    };
    auto b_arm = [&](int a, glm::mat3& A, glm::vec3& at) {
        glm::mat3 r{ 1.0f };
        glm::vec3 p{ 0.0f };
        if (!b_ctrl(a, r, p)) return false;
        auto ar = fc5::bandage::arm(a);
        if (!ar.ok) ar.wrist = { 0.0f, 0.0f, 0.08f };
        A  = r * fc5::bandage::axes(ar.to, ar.wide);
        at = p + r * ar.wrist;
        return std::isfinite(at.x + A[0].x + A[1].x);
    };
    auto b_roll = [&](int h, const glm::mat3& A, const glm::vec3& at, glm::vec3& q) {
        glm::mat3 r{ 1.0f };
        glm::vec3 p{ 0.0f };
        if (!b_ctrl(h, r, p)) return false;
        q = glm::transpose(A) * (p + r * fc5::ropehand::usual_fist(h).c - at);
        return std::isfinite(q.x + q.y + q.z) && glm::length(q) < 0.8f;
    };
    if (new_pair) {
        const bool going = b_ok && bv.hand >= 0 && b_now - bv.t < 0.3 && std::abs(bv.turned) > fc5::bandage::kShow;
        glm::mat3  A{ 1.0f };
        glm::vec3  at{ 0.0f }, q{ 0.0f };
        if (!going || !b_arm(1 - bv.hand, A, at) || !b_roll(bv.hand, A, at, q)) t.band_hand = -1;
        else if (t.band_hand != bv.hand) {
            t.band_hand = bv.hand;
            t.band_lay.start(q, bv.turned, b_size);
            static int said = 0;
            if (said++ < 40) spdlog::warn("[Bandage] going round the {} arm: the roll {:.0f} cm up from the wrist, {:.0f} cm from the arm's line; the arm's place {}", bv.hand ? "right" : "left", 100.0f * q.y, 100.0f * std::hypot(q.x, q.z), fc5::bandage::arm(1 - bv.hand).ok ? "as drawn" : "guessed");
        } else t.band_lay.step(q, b_size);
    }
    const bool b_done = b_ok && bv.done_n > 0 && b_now - bv.done_t < fc5::bandage::kKeep;
    const bool band   = b_ok && (t.band_hand >= 0 || b_done);
    if (!main_ok && !pin_out && !chute && !hooked && !band) return;
    const auto& hm = m_hand_map;
    if (!m_mo.valid || !m_mo.chest_valid || m_frame.load() - hm.frame > 1 || in_vehicle() || flat_screen_on() || m_cine_on) return;
    ID3D11Device* dev = nullptr;
    ctx->GetDevice(&dev);
    if (!dev) return;
    for (auto*& s : t.chest_cb) {
        if (s) continue;
        D3D11_BUFFER_DESC d{};
        d.ByteWidth = 128;
        d.Usage     = D3D11_USAGE_DEFAULT;
        d.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
        dev->CreateBuffer(&d, nullptr, &s);
    }
    dev->Release();

    // Save what is changed.
    ID3D11InputLayout*        il = nullptr;
    D3D11_PRIMITIVE_TOPOLOGY  topo{};
    ID3D11Buffer*             vb[kVb]{};
    UINT                      stride[kVb]{}, off[kVb]{};
    ID3D11Buffer*             ib = nullptr;
    DXGI_FORMAT               ib_fmt{};
    UINT                      ib_off = 0;
    ID3D11VertexShader*       vs = nullptr;
    ID3D11ClassInstance*      vs_ci[256]{};
    UINT                      vs_nci = 256;
    ID3D11PixelShader*        ps = nullptr;
    ID3D11ClassInstance*      ps_ci[256]{};
    UINT                      ps_nci = 256;
    ID3D11Buffer*             vcb[5]{};
    ID3D11Buffer*             pcb[kPsCb]{};
    ID3D11ShaderResourceView* srv[kSrv]{};
    ID3D11SamplerState*       smp[kSmp]{};
    ID3D11RasterizerState*    rs = nullptr;
    ID3D11DepthStencilState*  dss = nullptr;
    UINT                      ds_ref = 0;
    ID3D11BlendState*         bs = nullptr;
    float                     bf[4]{};
    UINT                      mask = 0;
    ctx->IAGetInputLayout(&il);
    ctx->IAGetPrimitiveTopology(&topo);
    ctx->IAGetVertexBuffers(0, kVb, vb, stride, off);
    ctx->IAGetIndexBuffer(&ib, &ib_fmt, &ib_off);
    ctx->VSGetShader(&vs, vs_ci, &vs_nci);
    ctx->PSGetShader(&ps, ps_ci, &ps_nci);
    ctx->VSGetConstantBuffers(0, 5, vcb);
    ctx->PSGetConstantBuffers(0, kPsCb, pcb);
    ctx->PSGetShaderResources(0, kSrv, srv);
    ctx->PSGetSamplers(0, kSmp, smp);
    ctx->RSGetState(&rs);
    ctx->OMGetDepthStencilState(&dss, &ds_ref);
    ctx->OMGetBlendState(&bs, bf, &mask);

    // throwstrap: the selected throwable's own turns (kStraps), for a model of the library (its own axes).
    const Strap* sp = t.strap.load() && lib_chest ? strap_of(t.recs_key) : nullptr;
    if (sp && t.strap_said != t.recs_key) {
        t.strap_said = t.recs_key;
        spdlog::info("[Throwable] throwstrap: {} upright on the chest, held by its {} (item {:x})", sp->name, sp->grip.y < -0.2f ? "handle, the blade forward" : "lower end, upright", t.recs_key);
    }
    // The chest's frame: the body's heading (throw_pose), turned by throwrot. throwstrap: the model's own turn onto the chest, then throwrot
    // about it (its default 0 90 0 adds nothing; throwlibflip is for the models standing on their z, not these).
    const glm::mat3 Rc = sp ? m_mo.chest_rot_world * glm::mat3{ glm::rotate(glm::mat4{ 1.0f }, glm::radians(t.rot[0].load()), glm::vec3{ 0, 1, 0 }) *
                                                                glm::rotate(glm::mat4{ 1.0f }, glm::radians(t.rot[1].load() - 90.0f), glm::vec3{ 1, 0, 0 }) *
                                                                glm::rotate(glm::mat4{ 1.0f }, glm::radians(t.rot[2].load()), glm::vec3{ 0, 0, -1 }) } * sp->chest
                            : m_mo.chest_rot_world * glm::mat3{ glm::rotate(glm::mat4{ 1.0f }, glm::radians(t.rot[0].load()), glm::vec3{ 0, 1, 0 }) *
                                                                glm::rotate(glm::mat4{ 1.0f }, glm::radians(t.rot[1].load() + (lib_chest ? t.lib_flip.load() : 0.0f)), glm::vec3{ 1, 0, 0 }) *
                                                                glm::rotate(glm::mat4{ 1.0f }, glm::radians(t.rot[2].load()), glm::vec3{ 0, 0, -1 }) };
    const glm::mat3 rT = glm::transpose(hm.rot);
    const glm::mat3 WT = glm::transpose(hm.w_rot);
    const float     size = fc5::gesture::throw_v2() ? t.hand_scale.load() : 1.0f;   // throwhandscale: the move below keeps F0 at place, so it grows about the point held
    // With the pouch shown, the throwable sticks out of its top (throwpouchup m above the pouch's centre).
    // throwfile: the grab zone on the model shown (its axes on the chest are Rc): the middle of its box, as big as it needs (FarCry5Gesture.cpp).
    if (const auto it = t.file_box.find(t.recs_key); main_ok && lib_chest && !in_hand && it != t.file_box.end()) {
        const auto&     b = it->second;
        // (throwstrap: the zone on the model's middle, put on the chest point; the C4's box reaches up its aerial.)
        const glm::vec3 mid = sp ? glm::vec3{ 0.0f } : size * glm::vec3{ 0.5f * (b[0] + b[3]), 0.5f * (b[1] + b[4]), 0.5f * (b[2] + b[5]) };
        const float     half = size * 0.5f * std::max({ b[3] - b[0], b[4] - b[1], b[5] - b[2] });
        const glm::vec3 off  = glm::transpose(m_mo.chest_rot_world) * Rc * mid + (t.pouch.load() ? glm::vec3{ 0.0f, t.pouch_up.load(), 0.0f } : glm::vec3{ 0.0f });
        const float     r    = std::clamp(0.7f * half, 0.12f, 0.18f);
        fc5::gesture::throw_zone_set(off.x, off.y, off.z, r);
        if (t.zone_said != t.recs_key) {
            t.zone_said = t.recs_key;
            spdlog::info("[Throwable] throwfile: item {:x}'s grab zone: {:.0f} cm right, {:.0f} cm up, {:.0f} cm back of the chest point, {:.0f} cm round", t.recs_key, off.x * 100.0f, off.y * 100.0f, off.z * 100.0f, r * 100.0f);
        }
    } else if (!in_hand && main_ok) {
        fc5::gesture::throw_zone_set(0.0f, 0.0f, 0.0f, 0.0f);
    }
    const glm::vec3 chest_at = m_mo.chest_pos_world + (t.pouch.load() ? m_mo.chest_rot_world * glm::vec3{ 0.0f, t.pouch_up.load(), 0.0f } : glm::vec3{ 0.0f });
    // The first draw's origin goes to the chest point; the others keep their place relative to it.
    if (m_census_frame.load() == m_frame.load()) spdlog::info("[Census] throwable: {} recorded draws drawn on the chest before weapon draw #{} (the gloves), frame {}", t.recs.size(), m_weapon_draws_this_frame, m_frame.load());
    int k = 0;
    // In the hand (throwv2): the same move onto the holding controller, turned by throwhandrot (its axes: x right, y up, -z where it
    // points). (The game's own move from its left hand put the copy ~0.5 m off in the simulator: its hand point was not of that frame.)
    glm::vec3 hp = m_mo.other_pos_world;
    glm::mat3 hr = m_mo.other_rot_world;
    throwable_hold_pose(hp, hr);
    const auto&     hrot = !t.recs.empty() && t.recs.front().count == 2502 ? t.hand_rot : t.hand_rot2;   // the knife, or any other throwable
    // throwstrap: the model's own turn in the hand instead of throwhandrot / throwhandrot2.
    const glm::mat3 Rh = sp ? hr * sp->hand
                            : hr * glm::mat3{ glm::rotate(glm::mat4{ 1.0f }, glm::radians(hrot[0].load()), glm::vec3{ 0, 1, 0 }) *
                                              glm::rotate(glm::mat4{ 1.0f }, glm::radians(hrot[1].load()), glm::vec3{ 1, 0, 0 }) *
                                              glm::rotate(glm::mat4{ 1.0f }, glm::radians(hrot[2].load()), glm::vec3{ 0, 0, -1 }) };
    glm::vec3 place = in_hand ? hp + hr * glm::vec3{ t.hand_off[0].load(), t.hand_off[1].load(), t.hand_off[2].load() } : chest_at;
    // throwstrap: the model's own point there (its grip in the hand, its middle on the chest) instead of its origin.
    if (sp) place -= (in_hand ? Rh : Rc) * (size * (in_hand ? sp->grip : sp->chest_at));
    // One set of draws with its model's axes at R, its origin at at (world), sz times its size; pal: a bone palette instead of the recorded one.
    auto draw_set = [&](std::vector<Rec>& recs, const glm::mat3& R, const glm::vec3& at, float sz, ID3D11Buffer* pal) {
    const glm::vec3 F0 = recs.front().tq;
    const glm::mat3 R0 = orthonormal(recs.front().rq);
    k = 0;
    for (auto& r : recs) {
        if (!t.chest_cb[k]) break;
        // q -> world now (this frame's game camera), then the move that puts q point F0 with axes R0 at the chest with Rc.
        glm::mat4 Oq{ glm::mat3{ rT * r.rq } };
        Oq[3]              = glm::vec4{ hm.cam + rT * r.tq, 1.0f };
        const glm::mat3 LR = R * sz * glm::transpose(R0);
        const glm::mat3 G  = rT * WT * LR * hm.rot;
        const glm::vec3 c  = hm.cam + rT * (hm.grip + WT * (at - hm.w_pos)) - rT * WT * LR * F0;
        glm::mat4       A{ G };
        A[3] = glm::vec4{ c - G * hm.cam, 1.0f };
        float o[32];
        std::memcpy(o, r.obj, sizeof(o));
        to_rows(A * Oq, o);
        call_orig<void>(m_update_sub_hook, 48, ctx, static_cast<ID3D11Resource*>(t.chest_cb[k]), 0u, static_cast<const D3D11_BOX*>(nullptr), static_cast<const void*>(o), 0u, 0u);

        ctx->IASetInputLayout(r.il);
        ctx->IASetPrimitiveTopology(r.topo);
        ctx->IASetVertexBuffers(0, kVb, r.vb, r.stride, r.off);
        ctx->IASetIndexBuffer(r.ib, r.ib_fmt, r.ib_off);
        ctx->VSSetShader(r.vs, nullptr, 0);
        call_orig<void>(m_ps_set_hook, 9, ctx, r.ps, static_cast<ID3D11ClassInstance* const*>(nullptr), 0u);
        ID3D11Buffer* v[5]{ vcb[0], t.chest_cb[k], r.vs_cb2, r.skinned ? (pal ? pal : r.bones[0]) : t.chest_cb[k], r.skinned ? (pal ? pal : r.bones[1]) : vcb[4] };
        call_orig<void>(m_vs_cb_hook, 7, ctx, 0u, 5u, static_cast<ID3D11Buffer* const*>(v));
        ID3D11Buffer* p[kPsCb]{};
        for (int i = 0; i < kPsCb; ++i) p[i] = r.ps_cb_view[i] ? vcb[0] : r.ps_cb[i];
        ctx->PSSetConstantBuffers(0, kPsCb, p);
        ctx->PSSetShaderResources(0, kSrv, r.srv);
        call_orig<void>(m_ps_samplers_hook, 10, ctx, 0u, UINT(kSmp), static_cast<ID3D11SamplerState* const*>(r.smp));
        ctx->RSSetState(r.rs);
        ctx->OMSetDepthStencilState(r.dss, r.ds_ref);
        ctx->OMSetBlendState(r.bs, r.bf, r.mask);
        call_orig<void>(m_draw_idx_hook, 12, ctx, r.count, r.start, r.base);
        fp_eye_again(ctx, r.count, r.start, r.base);   // afwcopies: the held eye's weapon pass too (AFW)
        ++k;
    }
    };
    if (props && (pin || burn) && !t.pin_bones) {
        ID3D11Device* pd = nullptr;
        ctx->GetDevice(&pd);
        for (int s = 0; s < 3 && pd; ++s) {   // identity; without bones 1 and 2; only those
            ID3D11Buffer*& to = s == 0 ? t.file_bones : s == 1 ? t.no_pin_bones : t.pin_bones;
            if (to) continue;
            std::vector<float> bones(3072, 0.0f);
            for (size_t i = 0; i < 256; ++i)
                if (s == 0 || (i == 1 || i == 2) == (s == 2)) bones[i * 12] = bones[i * 12 + 5] = bones[i * 12 + 10] = 1.0f;
            D3D11_BUFFER_DESC bd{};
            bd.ByteWidth = 12288;
            bd.Usage     = D3D11_USAGE_DEFAULT;
            bd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
            D3D11_SUBRESOURCE_DATA bs2{};
            bs2.pSysMem = bones.data();
            pd->CreateBuffer(&bd, &bs2, &to);
        }
        if (pd) pd->Release();
    }
    // The hand that pulls or lights.
    const bool      arm_w = fc5::gesture::throw_hold_hand() != fc5::gesture::kWeaponHand;   // the throwable is in the other hand: the weapon hand does it
    const bool      off_w = m_mo.slung || m_mo.kept;
    const glm::vec3 ap    = !arm_w ? m_mo.other_pos_world : off_w ? m_mo.hand_pos_world : m_mo.ctrl_pos_world;
    const glm::mat3 ar    = !arm_w ? m_mo.other_rot_world : off_w ? m_mo.hand_rot_world : m_mo.ctrl_rot_world;
    if (pin_out && t.pin_bones) {
        const float s = std::chrono::duration<float>(t.prop_now - t.pin_t).count();
        if (t.pin == 1) {
            t.pin_r = Rh;
            t.pin_p = place + Rh * (size * (pin->ring + pin->out * (0.035f * av.prog)));
        } else if (t.pin == 2) {
            // The ring at the fingers, the pin pointing forward, the ring's face to the side.
            const glm::vec3 z{ 0, 0, 1 };
            const glm::mat3 Rm = ar * glm::mat3{ glm::vec3{ 0, 0, 1 }, glm::vec3{ 1, 0, 0 }, glm::vec3{ 0, 1, 0 } } * glm::transpose(glm::mat3{ pin->out, z, glm::cross(pin->out, z) });
            float           u  = std::clamp(s / 0.15f, 0.0f, 1.0f);
            u                  = u * u * (3.0f - 2.0f * u);
            t.pin_p = glm::mix(t.pin_p0, ap + ar * fc5::throwfx::pin_at(), u);
            t.pin_r = glm::mat3_cast(glm::slerp(glm::quat_cast(t.pin_r0), glm::quat_cast(Rm), u));
        } else {
            t.pin_p = t.pin_p0 - glm::vec3{ 0, 0, 4.9f * s * s };
            t.pin_r = glm::mat3{ glm::rotate(glm::mat4{ 1.0f }, 7.0f * s, glm::normalize(glm::vec3{ 1.0f, 0.4f, 0.0f })) } * t.pin_r0;
        }
        draw_set(t.recs, t.pin_r, t.pin_p - t.pin_r * (size * pin->ring), size, t.pin_bones);
    }
    if (burn) {
        // The flames lean back from the hand's motion: their tip follows where the foot was a moment ago.
        auto lean = [&](glm::vec3& lag, const glm::vec3& at) {
            if (glm::length(lag - at) > 0.5f) lag = at;
            if (new_pair) lag += (at - lag) * (1.0f - std::exp(-prop_dt / 0.09f));
            glm::vec3 b = lag - at;
            if (const float l = glm::length(b); l > 0.10f) b *= 0.10f / l;
            return glm::normalize(glm::vec3{ 0, 0, 0.10f } + b);
        };
        const int fr = m_frame.load();
        if (!t.lighter.empty() && (!av.done || (av.grip && av.first))) {
            // Held as a lighter is: its wide side along the pointing direction.
            const glm::mat3 L  = ar * glm::mat3{ glm::vec3{ 0, 0, 1 }, glm::vec3{ 0, 1, 0 }, glm::vec3{ -1, 0, 0 } };
            const glm::vec3 lp = ap + ar * fc5::throwfx::lighter_at();
            draw_set(t.lighter, L, lp, 1.0f, nullptr);
            const glm::vec3 wick = lp + L * glm::vec3{ -0.0025f, 0.0135f, 0.0f };
            const glm::vec3 ax   = lean(t.light_lag, wick);
            if (av.grip) fc5::throwfx::add(fr, fc5::throwfx::kLighterFlame, wick, ax, 0.0050f, 0.032f, 1.0f);
        }
        const glm::vec3 at = place + Rh * (size * burn->at);
        const glm::vec3 ax = lean(t.burn_lag, at);
        const float     u  = t.lit ? std::chrono::duration<float>(t.prop_now - t.lit_t).count() : 0.0f;
        if (burn->fuse) fc5::throwfx::add(fr, fc5::throwfx::kFuse, at, ax, 0.0f, 0.055f, t.lit ? std::min(1.0f, 0.4f + u * 3.0f) : 0.0f);
        else fc5::throwfx::add(fr, fc5::throwfx::kFlame, at, ax, 0.028f, 0.13f, t.lit ? std::min(1.0f, 0.3f + u * 1.5f) : av.taken ? 0.3f * av.prog : 0.0f);
    }
    if (chute) {
        using G = fc5::ladder::ChuteGrip;
        const glm::mat3 C = t.chute_R;
        const bool      lh = m_left_handed.load();
        for (int h = 0; h < 2; ++h) {
            const bool      weapon = (h == 1) == lh;   // this side's controller is the weapon hand's
            const glm::mat3 fr = !weapon ? m_mo.other_rot_world : off_w ? m_mo.hand_rot_world : m_mo.ctrl_rot_world;
            const auto      df = fc5::ropehand::drawn_fist(h);   // the hollow of the fist as drawn: the bar goes through it
            const glm::vec3 fp = (!weapon ? m_mo.other_pos_world : off_w ? m_mo.hand_pos_world : m_mo.ctrl_pos_world) + fr * df.c, fa = fr * df.axis;
            const float     s  = h ? -1.0f : 1.0f, u = t.chute_u[h] * t.chute_u[h] * (3.0f - 2.0f * t.chute_u[h]);
            glm::vec3       rest = m_mo.head_slow_world + C * glm::vec3{ s * G::kSide, G::kAhead, G::kUp };
            // chutelines: the guide ring on this side's riser and the canopy's back edge; not known yet: straight up.
            const glm::vec3 above = m_mo.head_slow_world + C * glm::vec3{ s * G::kSide, G::kAhead, G::kRiser };
            const glm::vec3 guide = t.chute_tied ? hm.cam + C * t.chute_pts.guide[h] : above, edge = t.chute_tied ? hm.cam + C * t.chute_pts.edge[h] : above + glm::vec3{ 0, 0, 1 };
            rest = fc5::chutelines::clear_of(rest, guide);
            // The grip's own axes: y up its line.
            const glm::mat3 hang = fc5::chutelines::along(fc5::chutelines::up_from(rest, guide, edge), C[0], C[1]);
            // Held: the bar along the fist, its lines toward the riser.
            const glm::vec3 bx = glm::dot(fa, C[0]) < 0.0f ? -fa : fa, w = fc5::chutelines::up_from(fp, guide, edge);
            glm::vec3       by = w - bx * glm::dot(w, bx);
            if (glm::length(by) < 0.15f) by = fr[0] - bx * glm::dot(fr[0], bx);   // the fist upright: the lines to its side
            by = glm::normalize(by);
            const glm::mat3 fist{ bx, by, glm::cross(bx, by) };
            const glm::mat3 R = glm::mat3_cast(glm::normalize(glm::slerp(glm::quat_cast(hang), glm::quat_cast(fist), u)));
            const glm::vec3 p = glm::mix(rest, fp, u), foot = p + R[1] * fc5::throwprops::kGripTop;
            if (static bool held[2]{}; held[h] != cv.hold[h]) {
                held[h] = cv.hold[h];
                const glm::vec3 g = glm::transpose(C) * (fp - rest), k = cv.rot_ok ? glm::vec3{ cv.rot[3], cv.rot[4], cv.rot[5] } : C[1];
                if (held[h]) spdlog::info("[Chute] grips: the {} hand took it {:+.0f} cm right, {:+.0f} cm ahead, {:+.0f} cm over where it hung; the canopy heads {:.0f} deg left of the body", h ? "left" : "right", 100.0f * g.x, 100.0f * g.y, 100.0f * g.z,
                                          glm::degrees(std::atan2(-glm::dot(k, C[0]), glm::dot(k, C[1]))));
            }
            draw_set(t.chute_grip, R, p, 1.0f, nullptr);
            draw_set(t.chute_cable, fc5::chutelines::stretched(foot, guide, fc5::throwprops::kCable, C[0], C[1]), foot, 1.0f, nullptr);
            if (t.chute_tied) {
                draw_set(t.chute_cable, fc5::chutelines::stretched(guide, edge, fc5::throwprops::kCable, C[0], C[1]), guide, 1.0f, nullptr);
                draw_set(t.chute_ring, fc5::chutelines::along(glm::normalize(edge - guide), C[0], C[1]), guide, 1.0f, nullptr);
                if (!t.chute_tied_said) {
                    const glm::vec3 a = glm::transpose(C) * (guide - m_mo.head_slow_world), b = glm::transpose(C) * (edge - m_mo.head_slow_world);
                    spdlog::info("[Chute] lines: the {} riser's ring {:+.2f} right, {:+.2f} ahead, {:+.2f} m over the head, the canopy's edge {:+.2f}, {:+.2f}, {:+.2f}; the line {:.0f} cm to the handle", h ? "left" : "right",
                                 a.x, a.y, a.z, b.x, b.y, b.z, 100.0f * glm::length(guide - foot));
                    if (h) t.chute_tied_said = true;
                }
            }
        }
        if (!t.chute_said) {
            t.chute_said = true;
            const glm::vec3 g = glm::transpose(C) * (m_mo.head_slow_world - glm::vec3{ hm.w_pos });
            spdlog::info("[Chute] grips drawn: in front of the body, {:.0f} cm to each side; the head {:+.2f} right, {:+.2f} ahead, {:+.2f} m over the hands' own place", 100.0f * G::kSide, g.x, g.y, g.z);
        }
    }
    if (hooked) {
        using namespace fc5::hookrope;
        glm::vec3 like = t.hook_x;
        auto run = [&](const glm::vec3* q, int n) {
            for (int i = 0; i < n; ++i) {
                const glm::vec3 d = q[i + 1] - q[i];
                if (glm::length(d) < 0.002f) continue;
                const glm::vec3 e = glm::normalize(d) * 0.002f;   // the pieces a little into each other
                const glm::mat3 R = fc5::chutelines::stretched(q[i] - e, q[i + 1] + e, kSeg, like, glm::vec3{ 0, 1, 0 });
                draw_set(t.hook_rope, R, q[i] - e, 1.0f, nullptr);
                like = R[0];
            }
        };
        glm::vec3 foot{ 0.0f }, head{ 0.0f };
        if (t.hook_mode == 2) {
            const glm::vec3 d = glm::length(t.hook_fly.v) > 0.1f ? glm::normalize(t.hook_fly.v) : glm::vec3{ 0, 0, 1 };
            head = t.hook_fly.p;
            foot = head - d * kHead;
            glm::vec3 q[kLine + 1];
            for (int i = 0; i <= kLine; ++i) q[i] = trail(t.hook_at, foot, float(i) / float(kLine));
            run(q, kLine);
        } else {
            head = t.hook_line.p[kLine + 1];
            foot = t.hook_line.p[kLine];
            run(t.hook_line.p, kLine);
            like = t.hook_x;
            run(t.hook_tail.p, kTail);
        }
        const glm::vec3 z = glm::length(head - foot) > 0.01f ? glm::normalize(head - foot) : glm::vec3{ 0, 0, -1 };
        glm::vec3       x = like - z * glm::dot(like, z);
        if (glm::length(x) < 0.1f) x = glm::cross(z, std::abs(z.z) < 0.9f ? glm::vec3{ 0, 0, 1 } : glm::vec3{ 1, 0, 0 });
        x = glm::normalize(x);
        const glm::mat3 R{ x, glm::cross(z, x), z };
        draw_set(t.hook, R, foot - z * kFoot, 1.0f, nullptr);
        if (!t.hook_said) {
            t.hook_said = true;
            spdlog::info("[Hook] drawn in the {} fist: the rope {:.2f} m, the hook's claws {:.2f} m under the hand", t.hook_hand ? "left" : "right", glm::length(foot - t.hook_at), t.hook_at.z - head.z);
        }
    }
    if (band) {
        namespace bd = fc5::bandage;
        glm::mat3 A{ 1.0f };
        glm::vec3 at{ 0.0f }, q{ 0.0f };
        if (t.band_hand >= 0 && b_arm(1 - t.band_hand, A, at) && b_roll(t.band_hand, A, at, q)) {
            glm::vec3       p[bd::kMax + 1];
            int             on   = 0;
            const int       n    = t.band_lay.points(q, b_size, p, on);
            const glm::vec3 like = A[1] * -t.band_lay.dir;   // the pieces' outer side away from the arm
            for (int i = 0; i < n; ++i) {
                const glm::vec3 a = at + A * p[i], b = at + A * p[i + 1];
                if (glm::length(b - a) < 0.0005f) continue;
                const glm::vec3 e = glm::normalize(b - a) * 0.0008f;   // a little into each other: no gaps
                draw_set(t.band_strip, fc5::chutelines::stretched(a - e, b + e, bd::kPiece, like, A[2]), a - e, 1.0f, nullptr);
            }
            const float k = t.band_lay.roll_radius() / bd::kRoll;
            draw_set(t.band_roll, glm::mat3{ A[1], A[2] * k, A[0] * k }, at + A * q, 1.0f, nullptr);
        }
        if (b_done && t.band_hand != 1 - bv.done_arm && b_arm(bv.done_arm, A, at))
            draw_set(t.band_done, glm::mat3{ A[0] * b_size, A[1], A[2] * b_size }, at, 1.0f, nullptr);
    }
    if (main_ok) draw_set(t.recs, in_hand ? Rh : Rc, place, size, !in_hand ? nullptr : pin ? (t.pin ? t.no_pin_bones : t.file_bones) : burn ? t.file_bones : nullptr);
    if (!main_ok) {
    } else if (in_hand ? t.copy_draws++ % 90 == 0 : t.chest_draws++ % 600 == 0)
        spdlog::info("[Throwable] {}: {} recorded draws at ({:.2f}, {:.2f}, {:.2f}) world", in_hand ? "the copy in the hand" : "on the chest", k, place.x, place.y, place.z);

    // Put everything back.
    ctx->IASetInputLayout(il);
    ctx->IASetPrimitiveTopology(topo);
    ctx->IASetVertexBuffers(0, kVb, vb, stride, off);
    ctx->IASetIndexBuffer(ib, ib_fmt, ib_off);
    ctx->VSSetShader(vs, vs_ci, vs_nci);
    call_orig<void>(m_ps_set_hook, 9, ctx, ps, static_cast<ID3D11ClassInstance* const*>(ps_ci), ps_nci);
    call_orig<void>(m_vs_cb_hook, 7, ctx, 0u, 5u, static_cast<ID3D11Buffer* const*>(vcb));
    ctx->PSSetConstantBuffers(0, kPsCb, pcb);
    ctx->PSSetShaderResources(0, kSrv, srv);
    call_orig<void>(m_ps_samplers_hook, 10, ctx, 0u, UINT(kSmp), static_cast<ID3D11SamplerState* const*>(smp));
    ctx->RSSetState(rs);
    ctx->OMSetDepthStencilState(dss, ds_ref);
    ctx->OMSetBlendState(bs, bf, mask);
    auto rel = [](auto* x) { if (x) x->Release(); };
    rel(il); rel(ib); rel(vs); rel(ps); rel(rs); rel(dss); rel(bs);
    for (UINT i = 0; i < vs_nci && i < 256; ++i) rel(vs_ci[i]);
    for (UINT i = 0; i < ps_nci && i < 256; ++i) rel(ps_ci[i]);
    for (auto* x : vb) rel(x);
    for (auto* x : vcb) rel(x);
    for (auto* x : pcb) rel(x);
    for (auto* x : srv) rel(x);
    for (auto* x : smp) rel(x);
}

namespace
{
    bool read_buf(ID3D11DeviceContext* ctx, ID3D11Buffer* b, std::vector<uint8_t>& out)
    {
        D3D11_BUFFER_DESC d{};
        b->GetDesc(&d);
        d.Usage = D3D11_USAGE_STAGING; d.BindFlags = 0; d.CPUAccessFlags = D3D11_CPU_ACCESS_READ; d.MiscFlags = 0; d.StructureByteStride = 0;
        ID3D11Device* dev = nullptr;
        ctx->GetDevice(&dev);
        ID3D11Buffer* st = nullptr;
        if (dev) { dev->CreateBuffer(&d, nullptr, &st); dev->Release(); }
        if (!st) return false;
        ctx->CopyResource(st, b);
        D3D11_MAPPED_SUBRESOURCE m{};
        const bool ok = SUCCEEDED(ctx->Map(st, 0, D3D11_MAP_READ, 0, &m));
        if (ok) {
            out.assign(static_cast<const uint8_t*>(m.pData), static_cast<const uint8_t*>(m.pData) + d.ByteWidth);
            ctx->Unmap(st, 0);
        }
        st->Release();
        return ok;
    }

    // A unit vector in R10G10B10A2_UNORM (v * 0.5 + 0.5), keeping the template's two top bits.
    uint32_t pack_dir(const glm::vec3& v, uint32_t tmpl)
    {
        auto q = [](float f) { return uint32_t(std::clamp(std::lround((f * 0.5f + 0.5f) * 1023.0f), 0L, 1023L)); };
        return q(v.x) | (q(v.y) << 10) | (q(v.z) << 20) | (tmpl & 0xC0000000u);
    }

    // The pouch in the gloves' 40-byte vertex (Position0 R16G16B16A16_SINT at 0, TexCoord0/1 at 8/12, BlendWeight0 at 16,
    // BlendIndices0 at 20, TexCoord6/7 at 24/28, Normal0 and Fog0 (tangent) R10G10B10A2 at 32/36), in metres, x right, y up,
    // z back (towards the body), every vertex on bone 0. Faces are drawn both ways round (the gloves' culling is the game's).
    // 27 Oct (the 18 Oct box "just bad", author): a bag with cut corners (an eight-sided section), a lid wider than the bag, a
    // tab down its front with a press stud; tilted 15 deg with its top forward so the lid shows from above. Bag: tmpl_a's
    // texture place; lid, tab and stud: tmpl_b's.
    // Where the pouch writes in the hands' vertex (offsets; -1: not in this format). 40 bytes with gloves; 36 with bare hands (28 Oct,
    // The author's skin without gloves: TexCoord1 missing, the rest 4 bytes earlier).
    struct PouchFmt { int stride = 40, bw = 16, bi = 20, tc6 = 24, tc7 = 28, nrm = 32, tan = 36; };
    void build_pouch(const uint8_t* tmpl_a, const uint8_t* tmpl_b, float scale, const PouchFmt& f, std::vector<uint8_t>& vb, std::vector<uint16_t>& ib)
    {
        const glm::mat3 tilt = glm::mat3{ glm::rotate(glm::mat4{ 1.0f }, glm::radians(-15.0f), glm::vec3{ 1, 0, 0 }) };   // top towards -z (forward)
        auto put = [&](const glm::vec3& p0, const glm::vec3& n0, const glm::vec3& u0, const uint8_t* tm) {
            const glm::vec3 p = tilt * p0, n = tilt * n0, u = tilt * u0;
            uint8_t vtx[64];
            std::memcpy(vtx, tm, f.stride);
            const int16_t pi[3]{ int16_t(std::lround(p.x / scale)), int16_t(std::lround(p.y / scale)), int16_t(std::lround(p.z / scale)) };
            std::memcpy(vtx, pi, 6);
            for (int o : { f.bw, f.bi, f.tc6, f.tc7 }) if (o >= 0) std::memset(vtx + o, 0, 4);   // blend weights, indices (bone 0), TexCoord6/7
            if (f.bw >= 0) vtx[f.bw + 2] = 255;   // B8G8R8A8: x is the third byte
            for (int k = 0; k < 2; ++k) {
                const int o = k ? f.tan : f.nrm;
                if (o < 0) continue;
                uint32_t d = 0;
                std::memcpy(&d, tm + o, 4);
                d = pack_dir(k ? u : n, d);
                std::memcpy(vtx + o, &d, 4);
            }
            vb.insert(vb.end(), vtx, vtx + f.stride);
        };
        auto tri = [&](uint16_t a, uint16_t b, uint16_t c) {
            for (uint16_t i : { a, b, c, a, c, b }) ib.push_back(i);
        };
        // A prism: an eight-sided section (half width w, half depth d, corners cut by c) from y0 to y1 at z offset z0.
        auto prism = [&](float w, float d, float c, float y0, float y1, float z0, const uint8_t* tm) {
            const glm::vec2 s[8]{ { w - c, -d }, { w, -d + c }, { w, d - c }, { w - c, d }, { -w + c, d }, { -w, d - c }, { -w, -d + c }, { -w + c, -d } };
            for (int i = 0; i < 8; ++i) {
                const glm::vec2 a = s[i], b = s[(i + 1) % 8], e = glm::normalize(b - a);
                const glm::vec3 n{ e.y, 0.0f, -e.x };   // outward (the section runs counter-clockwise seen from +y with z down the page)
                const uint16_t  v0 = uint16_t(vb.size() / f.stride);
                put({ a.x, y0, a.y + z0 }, n, { e.x, 0.0f, e.y }, tm);
                put({ b.x, y0, b.y + z0 }, n, { e.x, 0.0f, e.y }, tm);
                put({ b.x, y1, b.y + z0 }, n, { e.x, 0.0f, e.y }, tm);
                put({ a.x, y1, a.y + z0 }, n, { e.x, 0.0f, e.y }, tm);
                tri(v0, uint16_t(v0 + 1), uint16_t(v0 + 2));
                tri(v0, uint16_t(v0 + 2), uint16_t(v0 + 3));
            }
            for (float y : { y0, y1 }) {
                const uint16_t v0 = uint16_t(vb.size() / f.stride);
                for (const auto& p : s) put({ p.x, y, p.y + z0 }, { 0.0f, y == y1 ? 1.0f : -1.0f, 0.0f }, { 1.0f, 0.0f, 0.0f }, tm);
                for (int i = 1; i < 7; ++i) tri(v0, uint16_t(v0 + i), uint16_t(v0 + i + 1));
            }
        };
        auto box = [&](const glm::vec3& c, const glm::vec3& h, const uint8_t* tm) { prism(h.x, h.z, 0.3f * std::min(h.x, h.z), c.y - h.y, c.y + h.y, c.z, tm); };
        prism(0.060f, 0.026f, 0.012f, -0.060f, 0.034f, 0.0f, tmpl_a);        // the bag (12 x 9.4 x 5.2 cm)
        prism(0.064f, 0.030f, 0.014f, 0.030f, 0.046f, -0.001f, tmpl_b);     // the lid, 4 mm wider all round
        box({ 0.0f, 0.016f, -0.0315f }, { 0.017f, 0.022f, 0.0025f }, tmpl_b);   // the tab down the front
        box({ 0.0f, 0.002f, -0.0350f }, { 0.006f, 0.006f, 0.0015f }, tmpl_b);   // the press stud
    }

    // throwpouchv2 (29 Oct, author): the 27 Oct pouch read as a dark block, flat-shaded and one
    // texel of the hands' texture over every face. This one is a soft bag: a rounded-rectangle section (corners 13 mm,
    // rounded bottom edge) whose front and sides bulge a little, smooth normals; a domed lid over the top with a rounded rim;
    // a flap down the front with rounded corners and 3 mm of edge; a press stud on the flap, a pull tab under it, and a
    // webbing band round the lower bag. Same size and place as before (11 x 9.2 x 5.2 cm, tilted 15 deg, top forward).
    // With throwpouchuv each surface also spreads over a patch of the hands' texture (PouchUV) instead of a single texel,
    // so their weave and normal map show. Bag, bottom, stud and tab: tmpl_a's texture place; lid, flap and band: tmpl_b's.
    //
    // TexCoord0 in the hands' vertex: 0 none (left as the template's, as before), 1 R16G16_FLOAT, 2 a 16-bit signed pair
    // (SNORM or SINT), 3 a 16-bit unsigned pair (UNORM or UINT). c: the window's centre per template, h: its half size,
    // both in the format's own units (the integer value for 2 and 3).
    struct PouchUV { int fmt = 0; float c[2][2]{}; float h[2]{}; };

    float half_to_f(uint16_t v)
    {
        const uint32_t s = uint32_t(v & 0x8000u) << 16, e = (v >> 10) & 0x1Fu, m = v & 0x3FFu;
        uint32_t b;
        if (e == 0) {
            if (m == 0) b = s;
            else {
                int ee = -1;
                uint32_t mm = m;
                do { ++ee; mm <<= 1; } while (!(mm & 0x400u));
                b = s | (uint32_t(127 - 15 - ee) << 23) | ((mm & 0x3FFu) << 13);
            }
        } else if (e == 31) b = s | 0x7F800000u | (m << 13);
        else b = s | ((e + 112u) << 23) | (m << 13);
        float f;
        std::memcpy(&f, &b, 4);
        return f;
    }

    uint16_t f_to_half(float f)
    {
        uint32_t b;
        std::memcpy(&b, &f, 4);
        const uint16_t s = uint16_t((b >> 16) & 0x8000u);
        const int      e = int((b >> 23) & 0xFFu) - 127 + 15;
        const uint32_t m = b & 0x7FFFFFu;
        if (e <= 0) return s;   // a texture coordinate never needs the subnormals
        if (e >= 31) return uint16_t(s | 0x7C00u);
        uint32_t h = (uint32_t(e) << 10) | (m >> 13);
        if ((m & 0x1FFFu) > 0x1000u || ((m & 0x1FFFu) == 0x1000u && (h & 1u))) ++h;   // round to nearest even
        return uint16_t(s | h);
    }

    void uv_get(const uint8_t* v, int fmt, float out[2])
    {
        uint16_t r[2];
        std::memcpy(r, v, 4);
        for (int k = 0; k < 2; ++k) out[k] = fmt == 1 ? half_to_f(r[k]) : fmt == 2 ? float(int16_t(r[k])) : float(r[k]);
    }

    void uv_set(uint8_t* v, int fmt, const float in[2])
    {
        uint16_t r[2];
        for (int k = 0; k < 2; ++k) {
            if (fmt == 1) r[k] = f_to_half(in[k]);
            else if (fmt == 2) r[k] = uint16_t(int16_t(std::clamp(std::lround(in[k]), -32768L, 32767L)));
            else r[k] = uint16_t(std::clamp(std::lround(in[k]), 0L, 65535L));
        }
        std::memcpy(v, r, 4);
    }

    // The texture windows: how many TexCoord0 units one metre of the hands' surface spans (the median over consecutive
    // vertices 2-30 mm apart, which are mostly neighbours on the mesh), then for each template a square window spanning
    // size_m of hand surface round its texture place, kept inside the texture places of the hand vertices round it (within
    // 4 cm and on the same texture island), so it does not run into another island or the texture's empty space.
    // false (and a log line): one texel per part, as before.
    bool pouch_uv_window(const uint8_t* v, size_t nv, int stride, float scale, int uv_off, int fmt, const uint8_t* const tmpl[2], float size_m, PouchUV& out, bool log = true)
    {
        auto pos = [&](const uint8_t* p) {
            int16_t q[3];
            std::memcpy(q, p, 6);
            return glm::vec3{ q[0], q[1], q[2] } * scale;
        };
        auto uv = [&](const uint8_t* p) {
            float t[2];
            uv_get(p + uv_off, fmt, t);
            return glm::vec2{ t[0], t[1] };
        };
        std::vector<float> r;
        for (size_t i = 0; i + 1 < nv; ++i) {
            const uint8_t* a  = v + i * stride;
            const uint8_t* b  = a + stride;
            const float    dp = glm::length(pos(b) - pos(a)), du = glm::length(uv(b) - uv(a));
            if (dp > 0.002f && dp < 0.03f && du > 0.0f && std::isfinite(du)) r.push_back(du / dp);
        }
        if (r.size() < 50) {
            if (log) spdlog::info("[Throwable] pouch texture: {} usable vertex pairs, too few: one texel per part", r.size());
            return false;
        }
        std::nth_element(r.begin(), r.begin() + r.size() / 2, r.end());
        const float dens = r[r.size() / 2];   // units per metre
        out.fmt          = fmt;
        for (int m = 0; m < 2; ++m) {
            const glm::vec3 p0 = pos(tmpl[m]);
            const glm::vec2 c0 = uv(tmpl[m]);
            glm::vec2       lo = c0, hi = c0;
            int             near_n = 0;
            for (size_t i = 0; i < nv; ++i) {
                const uint8_t*  p = v + i * stride;
                const glm::vec2 q = uv(p);
                if (glm::length(pos(p) - p0) < 0.04f && glm::length(q - c0) < dens * 0.06f) {
                    lo = glm::min(lo, q);
                    hi = glm::max(hi, q);
                    ++near_n;
                }
            }
            float h = std::min({ dens * size_m * 0.5f, (hi.x - lo.x) * 0.5f, (hi.y - lo.y) * 0.5f });
            if (near_n < 4 || !(h > 0.0f)) h = 0.0f;
            const glm::vec2 c = h > 0.0f ? glm::clamp(c0, lo + h, hi - h) : c0;
            out.c[m][0] = c.x;
            out.c[m][1] = c.y;
            out.h[m]    = h;
            if (log) spdlog::info("[Throwable] pouch texture {}: {:.4g} units/m ({} pairs), window {:.4g} units ({:.1f} cm of hand) at ({:.4g}, {:.4g}), from {} hand vertices round ({:.4g}, {:.4g})",
                         m ? "flap" : "body", dens, r.size(), 2.0f * h, 200.0f * h / dens, c.x, c.y, near_n, c0.x, c0.y);
        }
        return true;
    }

    void build_pouch2(const uint8_t* tmpl_a, const uint8_t* tmpl_b, float scale, const PouchFmt& f, int uv_off, const PouchUV& uvw, std::vector<uint8_t>& vb, std::vector<uint16_t>& ib)
    {
        constexpr float pi = 3.14159265f, hp = 0.5f * pi;
        const glm::mat3 tilt = glm::mat3{ glm::rotate(glm::mat4{ 1.0f }, glm::radians(-15.0f), glm::vec3{ 1, 0, 0 }) };   // top towards -z (forward)
        const uint8_t*  tm[2]{ tmpl_a, tmpl_b };
        float           hand[2]{ 1.0f, 1.0f };   // each template's tangent handedness (the tangent's top bits)
        if (f.tan >= 0)
            for (int m = 0; m < 2; ++m) {
                uint32_t d = 0;
                std::memcpy(&d, tm[m] + f.tan, 4);
                hand[m] = (d >> 30) >= 2 ? 1.0f : -1.0f;
            }
        auto put = [&](const glm::vec3& p0, const glm::vec3& n0, const glm::vec3& u0, int m, const glm::vec2& w) {
            const glm::vec3 p = tilt * p0, n = tilt * n0, u = tilt * u0;
            uint8_t vtx[64];
            std::memcpy(vtx, tm[m], f.stride);
            const int16_t pi16[3]{ int16_t(std::lround(p.x / scale)), int16_t(std::lround(p.y / scale)), int16_t(std::lround(p.z / scale)) };
            std::memcpy(vtx, pi16, 6);
            for (int o : { f.bw, f.bi, f.tc6, f.tc7 }) if (o >= 0) std::memset(vtx + o, 0, 4);   // blend weights, indices (bone 0), TexCoord6/7
            if (f.bw >= 0) vtx[f.bw + 2] = 255;   // B8G8R8A8: x is the third byte
            for (int k = 0; k < 2; ++k) {
                const int o = k ? f.tan : f.nrm;
                if (o < 0) continue;
                uint32_t d = 0;
                std::memcpy(&d, tm[m] + o, 4);
                d = pack_dir(k ? u : n, d);
                std::memcpy(vtx + o, &d, 4);
            }
            if (uvw.fmt && uv_off >= 0 && uvw.h[m] > 0.0f) {
                const float t[2]{ uvw.c[m][0] + std::clamp(w.x, -1.0f, 1.0f) * uvw.h[m], uvw.c[m][1] + std::clamp(w.y, -1.0f, 1.0f) * uvw.h[m] };
                uv_set(vtx + uv_off, uvw.fmt, t);
            }
            vb.insert(vb.end(), vtx, vtx + f.stride);
        };
        // A surface P(s, t) sampled at ss x ts, both ways round. Normals from the surface, turned to face ref(s, t) (ref itself
        // where the surface folds to a point); the tangent along the texture's u. M(s, t): metric coordinates on the surface,
        // its longer side spanning the texture window; v flipped when the surface's handedness is not the template's.
        auto grid = [&](const std::vector<float>& ss, const std::vector<float>& ts, auto&& P, auto&& M, auto&& ref, int m) {
            glm::vec2 lo{ 1e9f }, hi{ -1e9f };
            for (float s : ss) for (float t : ts) { lo = glm::min(lo, M(s, t)); hi = glm::max(hi, M(s, t)); }
            const glm::vec2 mid  = 0.5f * (lo + hi);
            const float     half = std::max({ 0.5f * (hi.x - lo.x), 0.5f * (hi.y - lo.y), 1e-4f });
            const float     e    = 1e-4f;
            struct Fr { glm::vec3 n, u; float hs; };
            auto frame = [&](float s, float t) {
                const glm::vec3 ps = (P(s + e, t) - P(s - e, t)) / (2 * e), pt = (P(s, t + e) - P(s, t - e)) / (2 * e);
                const glm::vec2 ms = (M(s + e, t) - M(s - e, t)) / (2 * e), mt = (M(s, t + e) - M(s, t - e)) / (2 * e);
                const glm::vec3 r  = ref(s, t);
                glm::vec3       n  = glm::cross(ps, pt);
                if (glm::length(n) < 1e-8f * std::max(1e-6f, glm::length(ps) * glm::length(pt)) || glm::length(n) < 1e-12f) n = r;
                n = glm::normalize(n);
                if (glm::dot(n, r) < 0.0f) n = -n;
                // The surface's directions of texture u and v: [ps pt] = [T B] [ms mt].
                const float det = ms.x * mt.y - mt.x * ms.y;
                glm::vec3   T = ps, B = pt;
                if (std::fabs(det) > 1e-8f) { T = (ps * mt.y - pt * ms.y) / det; B = (pt * ms.x - ps * mt.x) / det; }
                T = T - n * glm::dot(n, T);
                if (glm::length(T) < 1e-8f) T = glm::cross(n, std::fabs(n.y) < 0.9f ? glm::vec3{ 0, 1, 0 } : glm::vec3{ 1, 0, 0 });
                T = glm::normalize(T);
                return Fr{ n, T, glm::dot(glm::cross(n, T), B) >= 0.0f ? 1.0f : -1.0f };
            };
            const float flip = frame(ss[ss.size() / 2], ts[ts.size() / 2]).hs == hand[m] ? 1.0f : -1.0f;
            const uint16_t v0 = uint16_t(vb.size() / f.stride);
            for (float t : ts)
                for (float s : ss) {
                    const Fr  fr = frame(s, t);
                    glm::vec2 w  = (M(s, t) - mid) / half;
                    w.y *= flip;
                    put(P(s, t), fr.n, fr.u, m, w);
                }
            const size_t ns = ss.size();
            for (size_t j = 0; j + 1 < ts.size(); ++j)
                for (size_t i = 0; i + 1 < ns; ++i) {
                    const uint16_t a = uint16_t(v0 + j * ns + i), b = uint16_t(a + 1), c = uint16_t(a + ns), d = uint16_t(c + 1);
                    for (uint16_t k : { a, b, d, a, d, c, a, d, b, a, c, d }) ib.push_back(k);
                }
        };
        auto steps = [](float a, float b, int n) {
            std::vector<float> v;
            for (int i = 0; i <= n; ++i) v.push_back(a + (b - a) * float(i) / float(n));
            return v;
        };
        auto join = [](std::vector<float> a, const std::vector<float>& b) {
            a.insert(a.end(), b.begin() + (a.empty() ? 0 : 1), b.end());
            return a;
        };

        // The section: a rounded rectangle, half width W, half depth D, corners R; s is the arc length round it from the front's
        // middle towards +x, off pushes it out (negative: in; past the corners' radius the corners stay square).
        const float W = 0.055f, D = 0.026f, R = 0.013f, Yb = -0.060f, Yt = 0.032f, Rb = 0.010f, H = Yt - Yb;
        const float sa = W - R, sb = D - R, q = hp * R, L = 4 * sa + 4 * sb + 4 * q;
        auto ring = [=](float s, float off, glm::vec2& n) {
            s = std::fmod(s, L);
            if (s < 0.0f) s += L;
            const float r = std::max(R + off, 0.0f);
            glm::vec2   p;
            if (s < sa) { n = { 0, -1 }; p = { s, -D - off }; }
            else if ((s -= sa) < q) { n = { std::sin(s / R), -std::cos(s / R) }; p = glm::vec2{ sa, -sb } + r * n; }
            else if ((s -= q) < 2 * sb) { n = { 1, 0 }; p = { W + off, -sb + s }; }
            else if ((s -= 2 * sb) < q) { n = { std::cos(s / R), std::sin(s / R) }; p = glm::vec2{ sa, sb } + r * n; }
            else if ((s -= q) < 2 * sa) { n = { 0, 1 }; p = { sa - s, D + off }; }
            else if ((s -= 2 * sa) < q) { n = { -std::sin(s / R), std::cos(s / R) }; p = glm::vec2{ -sa, sb } + r * n; }
            else if ((s -= q) < 2 * sb) { n = { -1, 0 }; p = { -W - off, sb - s }; }
            else if ((s -= 2 * sb) < q) { n = { -std::cos(s / R), -std::sin(s / R) }; p = glm::vec2{ -sa, -sb } + r * n; }
            else { s -= q; n = { 0, -1 }; p = { -sa + s, -D - off }; }
            return glm::clamp(p, -glm::vec2{ W + off, D + off }, glm::vec2{ W + off, D + off });
        };
        // The bag's wall: s round, v up from the bottom's flat (v = 0) over the rounded bottom edge (La) and up the side; above
        // the top it goes on straight up (for the flap). The front and back bulge 4 mm at the middle, the sides 1.5 mm.
        const float La = hp * Rb;
        auto vy = [=](float y) { return La + (y - Yb - Rb); };
        auto body = [=](float s, float v, float extra) {
            float inset = 0.0f, y;
            if (v < La) {
                const float al = hp - v / Rb;
                inset = Rb * (1.0f - std::cos(al));
                y     = Yb + Rb - Rb * std::sin(al);
            } else y = Yb + Rb + (v - La);
            glm::vec2       n;
            const glm::vec2 p  = ring(s, -inset, n);
            const float     tt = std::clamp((y - Yb) / H, 0.0f, 1.0f), fy = 4.0f * tt * (1.0f - tt);
            const float     bu = fy * (0.004f * n.y * n.y * std::max(0.0f, 1.0f - (p.x / W) * (p.x / W)) + 0.0015f * n.x * n.x * std::max(0.0f, 1.0f - (p.y / D) * (p.y / D)));
            const glm::vec2 o  = p + n * (bu + extra);
            return glm::vec3{ o.x, y, o.y };
        };
        const glm::vec3 mid_c{ 0.0f, Yb + 0.5f * H, 0.0f };
        auto out_ref = [&](auto&& P) { return [&, P](float s, float t) { return P(s, t) - mid_c; }; };

        // Four panels round the bag with their seams at the corners' middles (a texture seam where a sewn one would be).
        const float m0 = sa + 0.5f * q, m1 = m0 + 0.5f * q + 2 * sb + 0.5f * q, m2 = m1 + q + 2 * sa, m3 = m2 + q + 2 * sb;
        const float pan[5]{ m3 - L, m0, m1, m2, m3 };
        auto panel_s = [&](float s0, float s1) {
            const float a = s0 + 0.5f * q, b = s1 - 0.5f * q;
            return join(join(steps(s0, a, 3), steps(a, b, std::max(2, int(std::lround((b - a) / 0.012f))))), steps(b, s1, 3));
        };
        std::vector<float> all_s;
        for (int i = 0; i < 4; ++i) all_s = join(all_s, panel_s(pan[i], pan[i + 1]));
        const float Vt = vy(Yt);

        // The bag: wall panels and the bottom (its flat closes by insetting the section to a line).
        for (int i = 0; i < 4; ++i) {
            auto P = [&](float s, float v) { return body(s, v, 0.0f); };
            grid(panel_s(pan[i], pan[i + 1]), join(steps(0.0f, La, 3), steps(La, Vt, 6)), P, [](float s, float v) { return glm::vec2{ s, v }; }, out_ref(P), 0);
        }
        {
            auto P = [&](float s, float k) { glm::vec2 n; const glm::vec2 p = ring(s, -Rb - k, n); return glm::vec3{ p.x, Yb, p.y }; };
            grid(all_s, steps(0.0f, D - Rb, 4), P, [&](float s, float k) { const glm::vec3 p = P(s, k); return glm::vec2{ p.x, p.z }; },
                 [](float, float) { return glm::vec3{ 0, -1, 0 }; }, 0);
        }
        // The webbing band round the lower bag (2.4 cm, 2 mm proud) with its two edges.
        {
            const float y0 = Yb + 0.014f, y1 = Yb + 0.038f, tb = 0.002f;
            for (int i = 0; i < 4; ++i) {
                auto P = [&](float s, float y) { return body(s, vy(y), tb); };
                grid(panel_s(pan[i], pan[i + 1]), steps(y0, y1, 2), P, [](float s, float y) { return glm::vec2{ s, y }; }, out_ref(P), 1);
            }
            for (float y : { y0, y1 }) {
                auto P = [&, y](float s, float k) { return body(s, vy(y), k); };
                grid(all_s, steps(0.0f, tb, 1), P, [](float s, float k) { return glm::vec2{ s, k }; },
                     [y, y1](float, float) { return glm::vec3{ 0, y == y1 ? 1.0f : -1.0f, 0 }; }, 1);
            }
        }
        // The lid: hangs 4 mm over the bag's top edge, 3.5 mm out from it, 3 mm thick above the top, a 2.5 mm round on its rim
        // and a 2 mm dome (the rim's section scaled in to the middle). Rim profile stations (out, height), then the dome.
        const float lo_ = 0.0035f, lip = 0.004f, T = 0.003f, rr = 0.0025f, dome = 0.002f;
        {
            std::vector<glm::vec2> st{ { lo_, Yt - lip }, { lo_, Yt + T - rr } };
            for (int k = 1; k <= 3; ++k) {
                const float b = hp * float(k) / 3.0f;
                st.push_back({ lo_ - rr + rr * std::cos(b), Yt + T - rr + rr * std::sin(b) });
            }
            auto P = [&, st](float s, float t) {
                glm::vec2 n;
                if (t > 4.0f) {
                    const float k = std::max(0.0f, 1.0f - (t - 4.0f) / 6.0f);
                    const glm::vec2 p = ring(s, lo_ - rr, n) * k;
                    return glm::vec3{ p.x, Yt + T + dome * (1.0f - k * k), p.y };
                }
                const int       i = std::clamp(int(std::floor(t)), 0, 3);
                const glm::vec2 a = glm::mix(st[i], st[i + 1], std::clamp(t - float(i), -0.5f, 1.5f));
                const glm::vec2 p = ring(s, a.x, n);
                return glm::vec3{ p.x, a.y, p.y };
            };
            grid(all_s, steps(0.0f, 10.0f, 10), P, [&](float s, float t) { const glm::vec3 p = P(s, t); return glm::vec2{ p.x, p.z }; },
                 [&](float s, float t) { return P(s, t) - glm::vec3{ 0.0f, Yt - 0.03f, 0.0f }; }, 1);
        }
        // The flap: from on the lid over its front rim and down the bag's front (4.5 cm, rounded corners 12 mm, 1.5 mm off the
        // bag, 3 mm thick), across the front's flat part and a little round the corners.
        const float e = 0.001f, g = 0.0015f, Lf = 0.045f, rc = 0.012f, Sf = sa + 0.004f;
        auto yend = [=](float s) {
            const float x = std::fabs(s) - (Sf - rc);
            return x <= 0.0f ? Yt - Lf : Yt - Lf + rc - std::sqrt(std::max(0.0f, rc * rc - x * x));
        };
        {
            const float ytop = Yt + T - rr, k0 = 1.0f - 0.013f / (D + lo_ - rr);
            // Stations 0-4: over the lid (on it, then round its rim); 4 + 0..1: down the front to the edge.
            auto P = [&](float s, float t) {
                if (t >= 4.0f) {
                    const float y = ytop + std::clamp((t - 4.0f) / 6.0f, -0.1f, 1.1f) * (yend(s) - ytop);
                    return body(s, vy(y), g + T);
                }
                glm::vec2 n;
                if (t <= 1.0f) {   // on the lid's dome, 13 mm in from its rim at the front
                    const float     k = glm::mix(k0, 1.0f, t);
                    const glm::vec2 p = ring(s, lo_ - rr, n) * k;
                    return glm::vec3{ p.x, Yt + T + dome * (1.0f - k * k) + e, p.y };
                }
                const float     b = hp * (1.0f - (t - 1.0f) / 3.0f);
                const glm::vec2 p = ring(s, lo_ - rr + (rr + e) * std::cos(b), n);
                return glm::vec3{ p.x, ytop + (rr + e) * std::sin(b), p.y };
            };
            // Texture v: the length down the flap (height on the front, round the rim, then in across the top).
            auto M = [&](float s, float t) {
                const float arc = ytop + (rr + e) * hp;
                if (t >= 4.0f) return glm::vec2{ s, P(s, t).y };
                if (t >= 1.0f) return glm::vec2{ s, ytop + (rr + e) * hp * (1.0f - (t - 1.0f) / 3.0f) };
                return glm::vec2{ s, arc + (1.0f - t) * 0.013f };
            };
            const auto ss = join(join(steps(-Sf, -Sf + rc, 4), steps(-Sf + rc, Sf - rc, 8)), steps(Sf - rc, Sf, 4));
            grid(ss, steps(0.0f, 10.0f, 10), P, M, out_ref(P), 1);
            // Its edge: along the bottom, and up the two sides to the lid's lip.
            auto Pe = [&](float s, float k) { return body(s, vy(yend(s)), k); };
            const glm::vec3 above = body(0.0f, vy(Yt - Lf + rc + 0.01f), 0.0f);
            grid(ss, steps(g, g + T, 1), Pe, [](float s, float k) { return glm::vec2{ s, k }; }, [&](float s, float k) { return Pe(s, k) - above; }, 1);
            for (float sx : { -Sf, Sf }) {
                auto Ps = [&, sx](float y, float k) { return body(sx, vy(y), k); };
                grid(steps(yend(sx), Yt - lip, 4), steps(g, g + T, 1), Ps, [](float y, float k) { return glm::vec2{ y, k }; },
                     [&, sx](float y, float k) { return Ps(y, k) - body(0.0f, vy(y), k); }, 1);
            }
        }
        // The press stud on the flap (12 mm across, 2 mm high, a 1 mm dome).
        {
            const float     ys = Yt - Lf + 0.012f, rs = 0.006f, hs = 0.002f;
            const glm::vec3 b0 = body(0.0f, vy(ys), g + T);
            const glm::vec3 nn = glm::normalize(glm::cross(body(0.0f, vy(ys) + 1e-3f, 0.0f) - body(0.0f, vy(ys) - 1e-3f, 0.0f), glm::vec3{ 1, 0, 0 }));
            const glm::vec3 X{ 1, 0, 0 }, Y = glm::normalize(glm::cross(nn, X));
            const glm::vec3 nf = glm::dot(nn, glm::vec3{ 0, 0, -1 }) < 0.0f ? -nn : nn;   // out of the front
            auto Pside = [&](float th, float h) { return b0 + nf * h + rs * (std::cos(th) * X + std::sin(th) * Y); };
            grid(steps(0.0f, 2 * pi, 16), steps(0.0f, hs, 1), Pside, [&](float th, float h) { return glm::vec2{ th * rs, h }; },
                 [&](float th, float h) { return Pside(th, h) - (b0 + nf * h); }, 0);
            auto Ptop = [&](float th, float k) { return b0 + nf * (hs + 0.001f * (1.0f - k * k)) + k * rs * (std::cos(th) * X + std::sin(th) * Y); };
            grid(steps(0.0f, 2 * pi, 16), steps(1.0f, 0.0f, 3), Ptop, [&](float th, float k) { return glm::vec2{ k * std::cos(th), k * std::sin(th) } * rs; },
                 [&](float, float) { return nf; }, 0);
        }
        // The pull tab: 16 mm wide, from under the flap's edge to 16 mm below it, a round end, 3 mm thick, on the bag.
        {
            const float wt = 0.008f, y0 = Yt - Lf + 0.004f, y1 = Yt - Lf - 0.016f, to = 0.0035f, ti = 0.0005f;
            auto hw = [=](float y) { const float d = y - (y1 + wt); return d >= 0.0f ? wt : std::sqrt(std::max(0.0f, wt * wt - d * d)); };
            auto P  = [&](float u, float t) { const float y = glm::mix(y0, y1, t); return body(u * hw(y), vy(y), to); };
            const glm::vec3 c = body(0.0f, vy(0.5f * (y0 + y1)), 0.0f);
            grid(steps(-1.0f, 1.0f, 4), steps(0.0f, 1.0f, 8), P, [&](float u, float t) { const float y = glm::mix(y0, y1, t); return glm::vec2{ u * hw(y), y }; }, out_ref(P), 0);
            for (float u : { -1.0f, 1.0f }) {
                auto Pe = [&, u](float t, float k) { const float y = glm::mix(y0, y1, t); return body(u * hw(y), vy(y), k); };
                grid(steps(0.0f, 1.0f, 8), steps(ti, to, 1), Pe, [&](float t, float k) { return glm::vec2{ glm::mix(y0, y1, t), k }; },
                     [&](float t, float k) { const glm::vec3 p = Pe(t, k); return glm::vec3{ p.x - c.x, p.y - c.y, 0.0f }; }, 0);
            }
        }
    }
}

// The pouch: drawn just before its host draw with everything that draw has bound (shaders, textures, camera, the object's
// constants) except the mesh and the bone palette, so it gets the host's material and the game's lighting. host 0: the hands'
// draw (gloves or bare hands); host 1: a first-person clothing draw (throwpouchmat cloth), which is hidden with the arms, with
// count/start/base its own (its mesh's vertices are the templates). With cloth, the hands' draw is the fallback when no usable
// clothing draw has been seen for 60 frames.
void FarCry5Stereo::throwable_pouch(ID3D11DeviceContext* ctx, int host, UINT count, UINT start, INT base)
{
    auto& t = *m_th;
    if (t.pouch_rebuild.exchange(false)) {
        for (auto& m : t.pm) { m.release(); m.srv_logged = false; }
        t.cloth_seen = t.cloth_wait = -1;
        t.cloth_fallback_logged = t.cloth_logged = false;
    }
    if (!t.pouch.load() || t.pouch_failed || !fc5::gesture::throw_on()) return;
    if (t.library.load() && !t.recs.empty()) return;   // throwlibrary: its own copy on the chest instead (the clothing draw comes here too: simulator 3 Nov, both showed)
    const auto& hm = m_hand_map;
    if (!m_mo.valid || !m_mo.chest_valid || m_frame.load() - hm.frame > 1 || in_vehicle() || flat_screen_on() || m_cine_on) return;
    const int  frame = m_frame.load();
    const bool cloth = t.pouch_mat.load() == 1;
    if (host == 1 && !cloth) return;
    // Drawn already this frame (the hands' draw as the fallback): a clothing draw is still built and counted as seen, not drawn.
    const bool drawn = t.pouch_frame == frame;
    if (host == 0 && drawn) return;
    if (host == 0 && cloth) {
        // Wait for a clothing draw (they come after the hands' in the frame): only after 60 frames without one is the pouch drawn here.
        if (t.cloth_wait < 0) t.cloth_wait = frame;
        if (frame - (t.cloth_seen >= 0 ? t.cloth_seen : t.cloth_wait) <= 60) return;
        if (!t.cloth_fallback_logged) {
            t.cloth_fallback_logged = true;
            spdlog::info("[Throwable] pouch: no usable first-person clothing draw for 60 frames: drawn in the hands' draw (throwpouchmat cloth)");
        }
    }
    auto& pm = t.pm[host];
    ID3D11InputLayout* il = nullptr;
    ctx->IAGetInputLayout(&il);
    if (il) il->Release();
    if (!il || t.pouch_skip[host].contains(il)) return;
    ID3D11Buffer* vb0 = nullptr;
    UINT          stride = 0, voff = 0;
    ctx->IAGetVertexBuffers(0, 1, &vb0, &stride, &voff);
    if (vb0) vb0->Release();   // compared only
    if (host == 1 && pm.vb && (il != pm.il || vb0 != pm.host)) {
        // Another clothing mesh: the pouch stays with the one it was built from while that is drawn (60 frames).
        if (frame - pm.host_frame <= 60) return;
        pm.release();
        pm.srv_logged = false;
    }
    if (host == 0 && pm.vb && il != pm.il) return;
    ID3D11VertexShader* vs = nullptr;
    ctx->VSGetShader(&vs, nullptr, nullptr);
    if (vs) vs->Release();
    if (host == 1 && !pm.vb) {
        // The clothing draw's vertex shader must read the object, the geometry and the bones where the hands' does (b1, b2, b3/b4).
        if (t.cloth_vs_bad.contains(vs)) return;
        std::string vinfo;
        {
            std::lock_guard _{ m_ps_mtx };
            if (auto it = m_vs_info.find(vs); it != m_vs_info.end()) vinfo = it->second;
        }
        if (vinfo.find("CSceneTransformParameterProvider@b1 ") == std::string::npos || vinfo.find("CSceneGeometry@b2 ") == std::string::npos ||
            vinfo.find("CBlendMatricesCurrentParameterProvider@b3 ") == std::string::npos || vinfo.find("CBlendMatricesPreviousParameterProvider@b4 ") == std::string::npos) {
            t.cloth_vs_bad.insert(vs);
            spdlog::info("[Throwable] pouch: a clothing draw's vertex shader {} reads its constants elsewhere, passed over: {}", (void*)vs, vinfo.substr(0, 400));
            return;
        }
    }
    ID3D11Buffer* cb[3]{};
    ctx->VSGetConstantBuffers(0, 3, cb);
    float obj[12]{}, scale = 0.0f;
    bool  have_obj = false;
    {
        std::lock_guard _{ m_obj_mtx };
        if (cb[1]) if (auto it = m_obj_consts.find(cb[1]); it != m_obj_consts.end()) { std::memcpy(obj, it->second.f, sizeof(obj)); have_obj = true; }
        if (cb[2]) if (auto it = m_obj_consts.find(cb[2]); it != m_obj_consts.end() && it->second.f[5] > 1e-6f && it->second.f[5] < 1e-3f) scale = it->second.f[5];
    }
    for (auto* b : cb) if (b) b->Release();
    if (!have_obj || scale <= 0.0f) return;
    ID3D11Device* dev = nullptr;
    ctx->GetDevice(&dev);
    if (!dev) return;
    if (pm.il != il || !pm.vb) {
        // Built from the host's own vertex buffer and layout (once per layout; cloth: once per clothing mesh).
        pm.release();
        pm.il = il;
        std::vector<LayoutElem> layout;
        {
            std::lock_guard _{ m_ps_mtx };
            if (auto it = m_layouts.find(il); it != m_layouts.end()) layout = it->second;
        }
        auto has = [&](const char* sem, UINT idx, DXGI_FORMAT f, UINT off) {
            return std::any_of(layout.begin(), layout.end(), [&](const LayoutElem& e) { return _stricmp(e.semantic.c_str(), sem) == 0 && e.index == idx && e.format == f && e.offset == off && e.slot == 0; });
        };
        ctx->IAGetVertexBuffers(0, 1, &vb0, &stride, &voff);
        // The pouch's offsets from the layout: the position (R16G16B16A16_SINT at 0), the blend weight and index (bone 0), the normal
        // (R10G10B10A2) needed; TexCoord6/7 (zeroed) and Fog0 (the tangent) where present.
        auto off = [&](const char* sem, UINT idx, DXGI_FORMAT f) {
            for (const auto& e : layout) if (_stricmp(e.semantic.c_str(), sem) == 0 && e.index == idx && (f == DXGI_FORMAT_UNKNOWN || e.format == f) && e.slot == 0) return int(e.offset);   // UNKNOWN: any format
            return -1;
        };
        PouchFmt pf;
        pf.stride = int(stride);
        pf.bw     = off("BLENDWEIGHT", 0, DXGI_FORMAT_B8G8R8A8_UNORM);
        pf.bi     = off("BLENDINDICES", 0, DXGI_FORMAT_R8G8B8A8_UINT);
        pf.tc6    = off("TEXCOORD", 6, DXGI_FORMAT_UNKNOWN);
        pf.tc7    = off("TEXCOORD", 7, DXGI_FORMAT_UNKNOWN);
        pf.nrm    = off("NORMAL", 0, DXGI_FORMAT_R10G10B10A2_UNORM);
        pf.tan    = off("FOG", 0, DXGI_FORMAT_R10G10B10A2_UNORM);
        // throwpouchv2's texture spread: TexCoord0 in a 16-bit pair format it can read and write (4 bytes, inside the vertex).
        const int uv_off = off("TEXCOORD", 0, DXGI_FORMAT_UNKNOWN);
        int       uv_fmt = 0;
        for (const auto& e : layout)
            if (_stricmp(e.semantic.c_str(), "TEXCOORD") == 0 && e.index == 0 && e.slot == 0) {
                if (e.format == DXGI_FORMAT_R16G16_FLOAT) uv_fmt = 1;
                else if (e.format == DXGI_FORMAT_R16G16_SNORM || e.format == DXGI_FORMAT_R16G16_SINT) uv_fmt = 2;
                else if (e.format == DXGI_FORMAT_R16G16_UNORM || e.format == DXGI_FORMAT_R16G16_UINT) uv_fmt = 3;
                if (uv_fmt == 0) spdlog::info("[Throwable] pouch texture: TexCoord0 format {} not read: one texel per part", int(e.format));
                break;
            }
        if (uv_off < 0 || uv_off + 4 > int(stride)) uv_fmt = 0;
        const bool fmt_ok = stride >= 28 && stride <= 64 && has("POSITION", 0, DXGI_FORMAT_R16G16B16A16_SINT, 0) && pf.bw >= 0 && pf.bi >= 0 && pf.nrm >= 0;
        std::vector<uint8_t> data;
        if (!fmt_ok || !vb0 || !read_buf(ctx, vb0, data) || data.size() < size_t(voff) + 80) {
            std::string els;
            for (const auto& e : layout) els += fmt::format(" {}{}@{}:{}", e.semantic, e.index, e.offset, int(e.format));
            spdlog::info("[Throwable] pouch: a {} draw in a vertex format it cannot build from (stride {}:{}) passed over", host ? "clothing" : "hands", stride, els);
            t.pouch_skip[host].insert(il);
            pm.il = nullptr;
            if (vb0) vb0->Release();
            dev->Release();
            return;
        }
        pm.host = vb0;
        if (vb0) vb0->Release();
        size_t nv = (data.size() - voff) / stride, v_lo = 0;
        if (host == 1 && count > 0) {
            // A clothing buffer can hold more than this mesh: the templates and the texture density come from this draw's own vertices.
            ID3D11Buffer* ib = nullptr;
            DXGI_FORMAT   ib_fmt{};
            UINT          ib_off = 0;
            ctx->IAGetIndexBuffer(&ib, &ib_fmt, &ib_off);
            std::vector<uint8_t> idx;
            if (ib && read_buf(ctx, ib, idx)) {
                const size_t w = ib_fmt == DXGI_FORMAT_R32_UINT ? 4 : 2;
                size_t lo = SIZE_MAX, hi = 0;
                for (size_t i = 0; i < count; ++i) {
                    const size_t at = ib_off + (size_t(start) + i) * w;
                    if (at + w > idx.size()) break;
                    uint32_t v = 0;
                    std::memcpy(&v, idx.data() + at, w);
                    const int64_t vi = int64_t(v) + base;
                    if (vi < 0 || size_t(vi) >= nv) continue;
                    lo = std::min(lo, size_t(vi));
                    hi = std::max(hi, size_t(vi));
                }
                if (lo <= hi && hi - lo + 1 >= 64) { v_lo = lo; nv = hi - lo + 1; }
            }
            if (ib) ib->Release();
        }
        const uint8_t* vdata = data.data() + voff + v_lo * stride;
        // Two of the host's vertices as templates: one a quarter of the way into the buffer, one at three quarters.
        const size_t ia = std::min(nv - 1, size_t(nv * t.pouch_tex[0].load()));
        size_t       jb = std::min(nv - 1, size_t(nv * t.pouch_tex[1].load()));
        const uint8_t* ta = vdata + ia * stride;
        const uint8_t* tb = vdata + jb * stride;
        std::vector<uint8_t>  vbd;
        std::vector<uint16_t> ibd;
        PouchUV uvw;
        const bool spread = t.pouch_v2.load() && uv_fmt && t.pouch_uv.load() > 0.0f;
        if (spread) {
            const uint8_t* const tm[2]{ ta, tb };
            if (!pouch_uv_window(vdata, nv, int(stride), scale, uv_off, uv_fmt, tm, t.pouch_uv.load(), uvw, false)) uvw = PouchUV{};
        }
        if (uv_fmt) {
            // Two-tone (30 Oct; the 10:27 gloves run had the body and the flap on the same texture place): the flap's template is stepped
            // through the buffer until its texture place is at least twice the larger window from the body's (with one texel per part:
            // not the same texel).
            auto uv = [&](const uint8_t* p) { float q[2]; uv_get(p + uv_off, uv_fmt, q); return glm::vec2{ q[0], q[1] }; };
            const float need = uvw.fmt ? 2.0f * std::max(2.0f * uvw.h[0], 2.0f * uvw.h[1]) : uv_fmt == 1 ? 1e-3f : 1.0f;
            const float d0   = glm::length(uv(ta) - uv(tb));
            if (d0 < need) {
                const size_t step = std::max<size_t>(1, nv / 64);
                size_t       j = jb, k = 0;
                float        d = d0;
                for (k = 1; k <= 64; ++k) {
                    j = (j + step) % nv;
                    if (j == ia) continue;
                    d = glm::length(uv(ta) - uv(vdata + j * stride));
                    if (d >= need) break;
                }
                if (d >= need) {
                    spdlog::info("[Throwable] pouch texture: the flap's template moved from vertex {} to {} of {} ({} steps): its texture place was {:.4g} units from the body's, now {:.4g} (needs {:.4g})",
                                 jb, j, nv, k, d0, d, need);
                    jb = j;
                    tb = vdata + jb * stride;
                } else
                    spdlog::info("[Throwable] pouch texture: the flap's texture place is {:.4g} units from the body's (needs {:.4g}); no vertex farther found, kept", d0, need);
            }
        }
        if (spread) {
            const uint8_t* const tm[2]{ ta, tb };
            if (!pouch_uv_window(vdata, nv, int(stride), scale, uv_off, uv_fmt, tm, t.pouch_uv.load(), uvw)) uvw = PouchUV{};
        }
        if (t.pouch_v2.load()) build_pouch2(ta, tb, scale, pf, uv_off, uvw, vbd, ibd);
        else build_pouch(ta, tb, scale, pf, vbd, ibd);
        D3D11_BUFFER_DESC     d{};
        D3D11_SUBRESOURCE_DATA s{};
        d.ByteWidth = UINT(vbd.size());
        d.Usage     = D3D11_USAGE_IMMUTABLE;
        d.BindFlags = D3D11_BIND_VERTEX_BUFFER;
        s.pSysMem   = vbd.data();
        dev->CreateBuffer(&d, &s, &pm.vb);
        d.ByteWidth = UINT(ibd.size() * 2);
        d.BindFlags = D3D11_BIND_INDEX_BUFFER;
        s.pSysMem   = ibd.data();
        dev->CreateBuffer(&d, &s, &pm.ib);
        pm.n      = UINT(ibd.size());
        pm.stride = stride;
        std::string psn;
        {
            ID3D11PixelShader* ps = nullptr;
            ctx->PSGetShader(&ps, nullptr, nullptr);
            std::lock_guard _{ m_ps_mtx };
            if (auto it = m_ps_names.find(ps); it != m_ps_names.end()) psn = it->second.substr(0, 9);
            if (ps) ps->Release();
        }
        spdlog::info("[Throwable] pouch built from the {} vertex buffer ({} bytes a vertex; pixel shader {}, {} of its vertices from {}): {} vertices, {} indices, position scale {:.3g} m",
                     host ? "clothing draw's" : "hands'", stride, psn, nv, v_lo, vbd.size() / stride, ibd.size(), scale);
    }
    if (!t.pouch_bones) {
        D3D11_BUFFER_DESC d{};
        d.ByteWidth = 12288;
        d.Usage     = D3D11_USAGE_DEFAULT;
        d.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
        dev->CreateBuffer(&d, nullptr, &t.pouch_bones);
    }
    dev->Release();
    if (!pm.vb || !pm.ib || !t.pouch_bones) return;
    if (host == 1) {
        t.cloth_seen  = frame;
        pm.host_frame = frame;
        if (drawn) return;
        if (!t.cloth_logged) spdlog::info("[Throwable] pouch: drawn in the first-person clothing draw ({} indices; throwpouchmat cloth)", count);
        t.cloth_logged = true;
    }
    if (!pm.srv_logged) {
        // Which texture is where (for a texture of the mod's own later): every pixel-shader texture bound at the host draw, once.
        pm.srv_logged = true;
        ID3D11ShaderResourceView* srv[kSrv]{};
        ctx->PSGetShaderResources(0, kSrv, srv);
        std::string list;
        for (int i = 0; i < kSrv; ++i) {
            if (!srv[i]) continue;
            ID3D11Resource* r = nullptr;
            srv[i]->GetResource(&r);
            D3D11_RESOURCE_DIMENSION dim{};
            if (r) r->GetType(&dim);
            if (r && dim == D3D11_RESOURCE_DIMENSION_TEXTURE2D) {
                D3D11_TEXTURE2D_DESC td{};
                static_cast<ID3D11Texture2D*>(r)->GetDesc(&td);
                list += fmt::format(" t{} {}x{} format {} mips {} array {};", i, td.Width, td.Height, int(td.Format), td.MipLevels, td.ArraySize);
            } else
                list += fmt::format(" t{} dimension {};", i, int(dim));
            if (r) r->Release();
            srv[i]->Release();
        }
        spdlog::info("[Throwable] pouch: textures at the {} draw:{}", host ? "clothing" : "hands'", list.empty() ? " none" : list);
    }

    // Placement: pouch axes (x right, y up, z back) taken as the game camera's axes, then the move that puts that point
    // with those axes at the chest point with the body's axes (as the throwable on the chest). The host's shader draws
    // object * bone * vertex, so bone 0 = inverse(object) * that placement, object being the host draw's own (VS b1): the
    // pouch lands in the same place whichever draw it is drawn in.
    const glm::mat3 rT = glm::transpose(hm.rot);
    const glm::mat3 WT = glm::transpose(hm.w_rot);
    const glm::mat3 LR = m_mo.chest_rot_world;
    const glm::mat3 G  = rT * WT * LR * hm.rot;
    // throwpouchback (author 27 Oct): the pouch only, moved towards the body (the grab zone stays).
    const glm::vec3 at = m_mo.chest_pos_world + LR * glm::vec3{ 0.0f, 0.0f, t.pouch_back.load() };
    const glm::vec3 c  = hm.cam + rT * (hm.grip + WT * (at - hm.w_pos));
    glm::mat4       A{ G };
    A[3] = glm::vec4{ c - G * hm.cam, 1.0f };
    glm::mat4 Oq{ rT };
    Oq[3]             = glm::vec4{ hm.cam, 1.0f };
    glm::mat4 B = glm::inverse(from_rows(obj)) * A * Oq;
    B           = near_bone(G * rT, glm::dvec3{ rT * (hm.grip + WT * (at - hm.w_pos)) }, obj, nullptr, B, 1);   // nearfine: the same from small numbers
    std::vector<float> bones(3072);
    for (int i = 0; i < 256; ++i) to_rows(B, bones.data() + i * 12);
    call_orig<void>(m_update_sub_hook, 48, ctx, static_cast<ID3D11Resource*>(t.pouch_bones), 0u, static_cast<const D3D11_BOX*>(nullptr), static_cast<const void*>(bones.data()), 0u, 0u);

    ID3D11Buffer* vb = nullptr;
    UINT          vstride = 0, off = 0;
    ID3D11Buffer* ib = nullptr;
    DXGI_FORMAT   ib_fmt{};
    UINT          ib_off = 0;
    ID3D11Buffer* bcb[2]{};
    ctx->IAGetVertexBuffers(0, 1, &vb, &vstride, &off);
    ctx->IAGetIndexBuffer(&ib, &ib_fmt, &ib_off);
    ctx->VSGetConstantBuffers(3, 2, bcb);
    const UINT zero = 0;
    ctx->IASetVertexBuffers(0, 1, &pm.vb, &pm.stride, &zero);
    ctx->IASetIndexBuffer(pm.ib, DXGI_FORMAT_R16_UINT, 0);
    ID3D11Buffer* pb[2]{ t.pouch_bones, t.pouch_bones };
    call_orig<void>(m_vs_cb_hook, 7, ctx, 3u, 2u, static_cast<ID3D11Buffer* const*>(pb));
    call_orig<void>(m_draw_idx_hook, 12, ctx, pm.n, 0u, 0);
    fp_eye_again(ctx, pm.n, 0u, 0);   // afwcopies: the held eye's weapon pass too (AFW)
    t.pouch_frame = frame;
    ctx->IASetVertexBuffers(0, 1, &vb, &vstride, &off);
    ctx->IASetIndexBuffer(ib, ib_fmt, ib_off);
    call_orig<void>(m_vs_cb_hook, 7, ctx, 3u, 2u, static_cast<ID3D11Buffer* const*>(bcb));
    if (vb) vb->Release();
    if (ib) ib->Release();
    for (auto* b : bcb) if (b) b->Release();
    if (t.pouch_draws++ % 600 == 0)
        spdlog::info("[Throwable] pouch drawn at ({:.2f}, {:.2f}, {:.2f}) world ({} draw)", m_mo.chest_pos_world.x, m_mo.chest_pos_world.y, m_mo.chest_pos_world.z,
                     host ? "clothing" : "hands'");
}

// throwpouchmat cloth: a first-person draw the arm hider hides (or a non-hand mesh of the gloves' shader). One with a
// Character_Clothing material (not skin, hair or eyes) is a host for the pouch.
void FarCry5Stereo::throwable_pouch_cloth(ID3D11DeviceContext* ctx, UINT count, UINT start, INT base)
{
    if (!m_th || m_th->pouch_mat.load() != 1 || !m_th->pouch.load() || count == 0) return;
    auto& t = *m_th;
    if (t.cloth_seen == m_frame.load()) return;   // this frame's clothing draw has been used
    ID3D11PixelShader* ps = nullptr;
    ctx->PSGetShader(&ps, nullptr, nullptr);
    if (ps) ps->Release();
    if (!ps) return;
    auto it = t.cloth_ps.find(ps);
    if (it == t.cloth_ps.end()) {
        std::string n;
        {
            std::lock_guard _{ m_ps_mtx };
            if (auto jt = m_ps_names.find(ps); jt != m_ps_names.end()) n = jt->second;
        }
        it = t.cloth_ps.emplace(ps, n.find("Character_Clothing") != std::string::npos).first;
        if (it->second) spdlog::info("[Throwable] pouch: clothing material for the pouch: pixel shader {} ({})", (void*)ps, n.substr(0, 9));
    }
    if (it->second) throwable_pouch(ctx, 1, count, start, base);
}

// throwfile: a weapon-pass draw with the Weapon material's textures, opaque, in a vertex format a model file can have: its shaders and states kept.
void FarCry5Stereo::throwfile_note(ID3D11DeviceContext* ctx)
{
    auto&         t      = *m_th;
    ID3D11Buffer* vb0    = nullptr;
    UINT          stride = 0, voff = 0;
    ctx->IAGetVertexBuffers(0, 1, &vb0, &stride, &voff);
    if (vb0) vb0->Release();
    if (stride != 32 || t.tmpl.contains(stride)) return;   // a rigid model (24-byte vertices) is widened to this format: throwfile_step
    ID3D11PixelShader* ps = nullptr;
    ctx->PSGetShader(&ps, nullptr, nullptr);
    if (ps) ps->Release();
    if (!ps) return;
    std::string names;
    bool        skinned = false, pos_ok = false;
    {
        std::lock_guard _{ m_ps_mtx };
        if (auto it = m_ps_names.find(ps); it != m_ps_names.end()) names = it->second;
        ID3D11InputLayout* il = nullptr;
        ctx->IAGetInputLayout(&il);
        if (il) il->Release();
        if (auto it = m_layouts.find(il); it != m_layouts.end())
            for (const auto& e : it->second) {
                if (_stricmp(e.semantic.c_str(), "BLENDINDICES") == 0) skinned = true;
                if (_stricmp(e.semantic.c_str(), "POSITION") == 0 && e.slot == 0 && e.offset == 0 && e.format == DXGI_FORMAT_R16G16B16A16_SINT) pos_ok = true;
            }
    }
    if (!pos_ok || !skinned) return;
    if (names.find("BaseColorTexture") == std::string::npos || names.find("NormalAndSmoothnessTexture") == std::string::npos || names.find("MaterialTexture") == std::string::npos) return;
    ID3D11BlendState* bs0 = nullptr;
    float             bf0[4]{};
    UINT              mask0 = 0;
    ctx->OMGetBlendState(&bs0, bf0, &mask0);
    D3D11_BLEND_DESC bd{};
    if (bs0) { bs0->GetDesc(&bd); bs0->Release(); }
    if (bd.RenderTarget[0].BlendEnable) return;
    ID3D11Buffer* cb[3]{};
    ctx->VSGetConstantBuffers(0, 3, cb);
    Rec  r{};
    bool have = false;
    {
        std::lock_guard _{ m_obj_mtx };
        auto it1 = cb[1] ? m_obj_consts.find(cb[1]) : m_obj_consts.end();
        auto it2 = cb[2] ? m_obj_consts.find(cb[2]) : m_obj_consts.end();
        if (it1 != m_obj_consts.end() && it1->second.size == 128 && it2 != m_obj_consts.end()) {
            std::memcpy(r.obj, it1->second.f, sizeof(r.obj));
            std::memcpy(r.geom, it2->second.f, sizeof(r.geom));
            have = true;
        }
    }
    ID3D11Device* dev = nullptr;
    ctx->GetDevice(&dev);
    if (have && dev) {
        ctx->IAGetInputLayout(&r.il);
        ctx->IAGetPrimitiveTopology(&r.topo);
        ctx->VSGetShader(&r.vs, nullptr, nullptr);
        ctx->PSGetShader(&r.ps, nullptr, nullptr);
        ctx->PSGetShaderResources(0, kSrv, r.srv);
        ctx->PSGetSamplers(0, kSmp, r.smp);
        ctx->RSGetState(&r.rs);
        ctx->OMGetDepthStencilState(&r.dss, &r.ds_ref);
        ctx->OMGetBlendState(&r.bs, r.bf, &r.mask);
        r.skinned = skinned;
        ID3D11Buffer* pcb[kPsCb]{};
        ctx->PSGetConstantBuffers(0, kPsCb, pcb);
        for (int i = 0; i < kPsCb; ++i) {
            r.ps_cb_view[i] = pcb[i] && pcb[i] == cb[0];
            if (pcb[i] && !r.ps_cb_view[i]) r.ps_cb[i] = copy_buffer(dev, ctx, pcb[i]);
            if (pcb[i]) pcb[i]->Release();
        }
        std::string geom;
        for (float f : r.geom) geom += fmt::format(" {:.6g}", f);
        std::string els;
        {
            std::lock_guard _{ m_ps_mtx };
            if (auto it = m_layouts.find(r.il); it != m_layouts.end())
                for (const auto& e : it->second) els += fmt::format(" {}{}@{}:{}", e.semantic, e.index, e.offset, int(e.format));
        }
        spdlog::info("[Throwable] throwfile: the shaders of a weapon draw kept for {}-byte vertices:{}; CSceneGeometry{}; {}", stride, els, geom, names.substr(0, 200));
        t.tmpl.emplace(stride, r);
    }
    if (dev) dev->Release();
    for (auto* b : cb) if (b) b->Release();
}

// throwfile: the selected throwable has no copy yet: read from the game's files (on a thread of its own), then built here, as a recording of its own.
void FarCry5Stereo::throwfile_step(ID3D11DeviceContext* ctx, uint64_t sel)
{
    auto& t = *m_th;
    auto build = [&](fc5::throwfile::Model& m, std::vector<Rec>& out) -> std::string {
    // Every part in the skinned format: a rigid part's 24 bytes (position, texture places, normal, tangent) get one full weight on bone 0 in the middle.
    std::vector<uint8_t> wide;
    std::vector<UINT>    wide_off;
    for (const auto& p : m.parts) {
        wide_off.push_back(UINT(wide.size()));
        uint32_t last = 0;
        for (uint32_t i = 0; i < p.count; ++i) last = std::max<uint32_t>(last, m.ib[p.start + i]);
        for (uint32_t v = 0; v <= last; ++v) {
            const size_t at = size_t(p.vb_off) + size_t(v) * p.stride;
            if (at + p.stride > m.vb.size()) break;
            const uint8_t* src = m.vb.data() + at;
            if (p.stride == 32) {
                wide.insert(wide.end(), src, src + 32);
            } else if (p.stride == 20) {
                // Bait: position, one texture place, normal, tangent. The one place serves as both.
                static const uint8_t kOneBone[8]{ 0xFF, 0, 0, 0, 0, 0, 0, 0 };
                wide.insert(wide.end(), src, src + 12);
                wide.insert(wide.end(), src + 8, src + 12);
                wide.insert(wide.end(), kOneBone, kOneBone + 8);
                wide.insert(wide.end(), src + 12, src + 20);
            } else {
                static const uint8_t kOneBone[8]{ 0xFF, 0, 0, 0, 0, 0, 0, 0 };
                wide.insert(wide.end(), src, src + 16);
                wide.insert(wide.end(), kOneBone, kOneBone + 8);
                wide.insert(wide.end(), src + 16, src + 24);
            }
        }
    }
    ID3D11Device* dev = nullptr;
    ctx->GetDevice(&dev);
    if (!dev) return std::string{};
    ID3D11Buffer*     vb = nullptr;
    ID3D11Buffer*     ib = nullptr;
    D3D11_BUFFER_DESC d{};
    D3D11_SUBRESOURCE_DATA s{};
    d.Usage     = D3D11_USAGE_IMMUTABLE;
    d.ByteWidth = UINT(wide.size());
    d.BindFlags = D3D11_BIND_VERTEX_BUFFER;
    s.pSysMem   = wide.data();
    dev->CreateBuffer(&d, &s, &vb);
    d.ByteWidth = UINT(m.ib.size() * 4);
    d.BindFlags = D3D11_BIND_INDEX_BUFFER;
    s.pSysMem   = m.ib.data();
    dev->CreateBuffer(&d, &s, &ib);
    if (!t.file_bones) {
        std::vector<float> bones(3072, 0.0f);
        for (size_t i = 0; i < 256; ++i) { bones[i * 12] = 1.0f; bones[i * 12 + 5] = 1.0f; bones[i * 12 + 10] = 1.0f; }
        D3D11_BUFFER_DESC bd{};
        bd.ByteWidth = 12288;
        bd.Usage     = D3D11_USAGE_DEFAULT;
        bd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
        D3D11_SUBRESOURCE_DATA bs{};
        bs.pSysMem = bones.data();
        dev->CreateBuffer(&bd, &bs, &t.file_bones);
    }
    // A texture of the file: typeless, as the game's, read through the view its header asks for.
    auto make_srv = [&](const fc5::throwfile::Tex& tx) -> ID3D11ShaderResourceView* {
        DXGI_FORMAT typeless = DXGI_FORMAT_UNKNOWN, unorm = DXGI_FORMAT_UNKNOWN, srgb = DXGI_FORMAT_UNKNOWN;
        size_t      block    = 16;
        switch (tx.dxgi) {
        case DXGI_FORMAT_BC1_UNORM: typeless = DXGI_FORMAT_BC1_TYPELESS; unorm = DXGI_FORMAT_BC1_UNORM; srgb = DXGI_FORMAT_BC1_UNORM_SRGB; block = 8; break;
        case DXGI_FORMAT_BC3_UNORM: typeless = DXGI_FORMAT_BC3_TYPELESS; unorm = DXGI_FORMAT_BC3_UNORM; srgb = DXGI_FORMAT_BC3_UNORM_SRGB; break;
        case DXGI_FORMAT_BC7_UNORM: typeless = DXGI_FORMAT_BC7_TYPELESS; unorm = DXGI_FORMAT_BC7_UNORM; srgb = DXGI_FORMAT_BC7_UNORM_SRGB; break;
        default: spdlog::info("[Throwable] throwfile: texture {} in format {}: not used", tx.name, tx.dxgi); return nullptr;
        }
        std::vector<D3D11_SUBRESOURCE_DATA> sub;
        size_t                              at = 0;
        UINT                                w = tx.w, h = tx.h;
        for (UINT i = 0; i < tx.mips; ++i) {
            const size_t row = size_t(std::max(1u, (w + 3) / 4)) * block, rows = std::max(1u, (h + 3) / 4);
            if (at + row * rows > tx.data.size()) { spdlog::info("[Throwable] throwfile: texture {} is shorter than its {} mips", tx.name, tx.mips); return nullptr; }
            sub.push_back(D3D11_SUBRESOURCE_DATA{ tx.data.data() + at, UINT(row), UINT(row * rows) });
            at += row * rows;
            w = std::max(1u, w / 2);
            h = std::max(1u, h / 2);
        }
        D3D11_TEXTURE2D_DESC td{};
        td.Width            = tx.w;
        td.Height           = tx.h;
        td.MipLevels        = tx.mips;
        td.ArraySize        = 1;
        td.Format           = typeless;
        td.SampleDesc.Count = 1;
        td.Usage            = D3D11_USAGE_IMMUTABLE;
        td.BindFlags        = D3D11_BIND_SHADER_RESOURCE;
        ID3D11Texture2D* tex = nullptr;
        if (FAILED(dev->CreateTexture2D(&td, sub.data(), &tex)) || !tex) return nullptr;
        D3D11_SHADER_RESOURCE_VIEW_DESC vd{};
        vd.Format              = tx.srgb ? srgb : unorm;
        vd.ViewDimension       = D3D11_SRV_DIMENSION_TEXTURE2D;
        vd.Texture2D.MipLevels = tx.mips;
        ID3D11ShaderResourceView* v = nullptr;
        dev->CreateShaderResourceView(tex, &vd, &v);
        tex->Release();
        return v;
    };
    // Where a texture of the file goes, by its name's ending and the slots the shader names.
    auto slot_name = [](const std::string& n) -> const char* {
        auto ends = [&](const char* e) { const size_t l = std::strlen(e); return n.size() >= l && n.compare(n.size() - l, l, e) == 0; };
        if (n.find("atlas") != std::string::npos) return "PatternTexture";
        if (ends("_um")) return "MaskTexture";
        if (ends("_al") || n.find("cus_white") != std::string::npos) return "BaseColorTexture";
        if (ends("_ns") || n.find("neutralnormal") != std::string::npos) return "NormalAndSmoothnessTexture";
        if (ends("_mt")) return "MaterialTexture";
        return nullptr;
    };
    std::string parts;
    if (vb && ib) {
        for (size_t pi = 0; pi < m.parts.size(); ++pi) {
            const auto& p = m.parts[pi];
            if (int(out.size()) >= kMaxRec) break;
            const Rec& tm = t.tmpl.at(32);
            Rec        r{};
            r.key    = Key{ ib, p.start, p.count, 0 };
            r.count  = p.count;
            r.start  = p.start;
            r.base   = 0;
            r.il     = addref(tm.il);
            r.topo   = tm.topo;
            r.vb[0]  = addref(vb);
            r.stride[0] = 32;
            r.off[0] = wide_off[pi];
            r.ib     = addref(ib);
            r.ib_fmt = DXGI_FORMAT_R32_UINT;
            r.vs     = addref(tm.vs);
            r.ps     = addref(tm.ps);
            std::memcpy(r.obj, tm.obj, sizeof(r.obj));
            std::memcpy(r.geom, tm.geom, sizeof(r.geom));
            r.geom[5] = m.pos_scale;   // (the game's own draw of the C4, 3 Nov: exactly its file's PCMP and UCMP)
            r.geom[6] = m.uv_range;
            r.geom[7] = m.uv_scale;
            D3D11_BUFFER_DESC gd{};
            gd.ByteWidth = sizeof(r.geom);
            gd.Usage     = D3D11_USAGE_DEFAULT;
            gd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
            D3D11_SUBRESOURCE_DATA gs{};
            gs.pSysMem = r.geom;
            dev->CreateBuffer(&gd, &gs, &r.vs_cb2);
            for (int i = 0; i < kSrv; ++i) r.srv[i] = addref(tm.srv[i]);
            for (int i = 0; i < kSmp; ++i) r.smp[i] = addref(tm.smp[i]);
            for (int i = 0; i < kPsCb; ++i) { r.ps_cb[i] = addref(tm.ps_cb[i]); r.ps_cb_view[i] = tm.ps_cb_view[i]; }
            r.rs     = addref(tm.rs);
            r.dss    = addref(tm.dss);
            r.ds_ref = tm.ds_ref;
            r.bs     = addref(tm.bs);
            std::memcpy(r.bf, tm.bf, sizeof(r.bf));
            r.mask    = tm.mask;
            r.skinned = tm.skinned;
            if (r.skinned) { r.bones[0] = addref(t.file_bones); r.bones[1] = addref(t.file_bones); }
            std::vector<std::pair<std::string, UINT>> slots;
            {
                std::lock_guard _{ m_ps_mtx };
                if (auto it = m_ps_tex_slots.find(r.ps); it != m_ps_tex_slots.end()) slots = it->second;
            }
            std::string used;
            for (const auto& tx : m.mats[p.mat]) {
                const char* want = slot_name(tx.name);
                if (!want) { used += fmt::format(" {} (unused)", tx.name); continue; }
                const auto it = std::find_if(slots.begin(), slots.end(), [&](const auto& q) { return q.first == want; });
                if (it == slots.end() || it->second >= UINT(kSrv)) { used += fmt::format(" {} (no slot)", tx.name); continue; }
                ID3D11ShaderResourceView* v = make_srv(tx);
                if (!v) continue;
                if (r.srv[it->second]) r.srv[it->second]->Release();
                r.srv[it->second] = v;
                used += fmt::format(" {}=t{}", tx.name, it->second);
            }
            // The material's own Weapon constants in place of the weapon draw's, at the slot the shader names (the 3 Nov run: no bound buffer there is 528 bytes wide).
            int  cb_slot = -1;
            UINT cb_was  = 0;
            if (const auto it = std::find_if(slots.begin(), slots.end(), [](const auto& q) { return q.first == "cb:Weapon"; }); it != slots.end() && it->second < UINT(kPsCb) && !m.weapon_cb[p.mat].empty()) {
                D3D11_BUFFER_DESC nd{};
                nd.ByteWidth = UINT(m.weapon_cb[p.mat].size());
                nd.Usage     = D3D11_USAGE_DEFAULT;
                nd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
                D3D11_SUBRESOURCE_DATA ns{};
                ns.pSysMem = m.weapon_cb[p.mat].data();
                ID3D11Buffer* nb = nullptr;
                if (SUCCEEDED(dev->CreateBuffer(&nd, &ns, &nb)) && nb) {
                    if (auto*& old = r.ps_cb[it->second]) {
                        D3D11_BUFFER_DESC pd{};
                        old->GetDesc(&pd);
                        cb_was = pd.ByteWidth;
                        old->Release();
                    }
                    r.ps_cb[it->second]      = nb;
                    r.ps_cb_view[it->second] = false;
                    cb_slot                  = int(it->second);
                }
            }
            parts += fmt::format(" [{} indices, {}-byte vertices, Weapon constants {}:{}]", p.count, p.stride, cb_slot >= 0 ? fmt::format("b{} (the weapon draw's was {} bytes)", cb_slot, cb_was) : std::string{ "not set" }, used);
            out.push_back(r);
        }
    }
    if (vb) vb->Release();
    if (ib) ib->Release();
    dev->Release();
    return parts;
    };
    // An own shape in the place of the model's: tv one vertex of it (its texture place and the rest are kept).
    auto to_model = [](fc5::throwfile::Model& m, const uint8_t* tv, const std::vector<fc5::throwprops::V>& v, std::vector<uint32_t>& ib) {
        uint8_t tmpl[32];
        std::memcpy(tmpl, tv, 32);
        m.vb.clear();
        for (const auto& q : v) {
            static const uint8_t kOneBone[8]{ 0xFF, 0, 0, 0, 0, 0, 0, 0 };
            uint8_t              o[32];
            std::memcpy(o, tmpl, 32);
            const int16_t p[3]{ int16_t(std::lround(q.p.x / m.pos_scale)), int16_t(std::lround(q.p.y / m.pos_scale)), int16_t(std::lround(q.p.z / m.pos_scale)) };
            std::memcpy(o, p, 6);
            std::memcpy(o + 16, kOneBone, 8);
            for (int k = 0; k < 2; ++k) {
                uint32_t d = 0;
                std::memcpy(&d, tmpl + 24 + 4 * k, 4);
                const glm::vec3 w = glm::normalize(k ? q.u : q.n);
                auto            c = [](float f) { return uint32_t(std::clamp(std::lround((f * 0.5f + 0.5f) * 1023.0f), 0L, 1023L)); };
                d = c(w.x) | (c(w.y) << 10) | (c(w.z) << 20) | (d & 0xC0000000u);
                std::memcpy(o + 24 + 4 * k, &d, 4);
            }
            m.vb.insert(m.vb.end(), o, o + 32);
        }
        const int mat = m.parts.front().mat;
        m.parts       = { fc5::throwfile::Part{ uint32_t(ib.size()), 0, 32, 0, mat } };
        m.ib          = std::move(ib);
    };
    auto pin_vertex = [](const fc5::throwfile::Model& m) -> const uint8_t* {
        if (m.parts.empty() || m.parts.front().stride != 32) return nullptr;
        for (size_t at = m.parts.front().vb_off; at + 32 <= m.vb.size(); at += 32)
            if (m.vb[at + 20] == 1) return m.vb.data() + at;
        return nullptr;
    };
    // chutegrips: read once, before the first jump.
    if (fc5::ladder::chute_grips() && t.chute_grip.empty() && !t.chute_bad && t.tmpl.contains(32)) {
        if (!t.chute_job) {
            auto job    = std::make_shared<ThrowableState::FileJob>();
            job->item   = kPins[0].item;
            t.chute_job = job;
            std::thread([job] {
                job->ok   = fc5::throwfile::load(job->item, job->m);
                job->done = true;
            }).detach();
        } else if (t.chute_job->done.load()) {
            const uint8_t* tv = t.chute_job->ok ? pin_vertex(t.chute_job->m) : nullptr;
            size_t         n  = 0;
            for (int k = 0; k < 3 && tv; ++k) {
                fc5::throwfile::Model           m = t.chute_job->m;
                std::vector<fc5::throwprops::V> v;
                std::vector<uint32_t>           ib;
                if (k == 2) fc5::throwprops::chute_ring(v, ib);
                else if (k) fc5::throwprops::chute_cable(v, ib);
                else fc5::throwprops::chute_grip(v, ib);
                m.pos_scale = (k == 1 ? 2.0f : 0.2f) / 32767.0f;   // its own size in the 16-bit places
                n += v.size();
                to_model(m, tv, v, ib);
                build(m, k == 2 ? t.chute_ring : k ? t.chute_cable : t.chute_grip);
            }
            t.chute_bad = t.chute_grip.empty() || t.chute_cable.empty() || t.chute_ring.empty();
            spdlog::info("[Chute] grips: {}, {} vertices", t.chute_bad ? "not built" : "built", n);
            t.chute_job.reset();
        }
    }
    // hookrope: the game's own hook, read once; the rope our own shape in its material, the game's rope's colours instead of the hook's paint.
    if (fc5::hookthrow::on() && fc5::hookthrow::rope_on() && t.hook.empty() && !t.hook_bad && t.tmpl.contains(32)) {
        if (!t.hook_job) {
            auto job   = std::make_shared<ThrowableState::FileJob>();
            job->item  = 0x68;
            t.hook_job = job;
            std::thread([job] {
                job->ok   = fc5::throwfile::load(job->item, job->m);
                job->done = true;
            }).detach();
        } else if (t.hook_job->done.load()) {
            auto&       m = t.hook_job->m;
            std::string how;
            if (t.hook_job->ok && m.parts.front().stride == 32 && size_t(m.parts.front().vb_off) + 501 * 32 <= m.vb.size()) {
                fc5::throwfile::Model           r = m;
                std::vector<fc5::throwprops::V> v;
                std::vector<uint32_t>           ib;
                fc5::hookrope::piece(v, ib);
                r.pos_scale = 0.2f / 32767.0f;
                for (auto& tx : r.mats[size_t(r.parts.front().mat)]) {
                    const bool al = tx.name.ends_with("_al"), mt = tx.name.ends_with("_mt");
                    if ((!al && !mt) || tx.dxgi != DXGI_FORMAT_BC1_UNORM) continue;
                    if (al) { fc5::hookrope::paint(tx.data, tx.w, tx.h, tx.mips); continue; }
                    const uint8_t b[8]{ 0x85, 0x06, 0, 0, 0, 0, 0, 0 };   // the hook's rubber grip's own (no metal)
                    for (size_t i = 0; i < tx.data.size(); ++i) tx.data[i] = b[i & 7];
                }
                const std::vector<uint8_t> tv(m.vb.begin() + m.parts.front().vb_off + 500 * 32, m.vb.begin() + m.parts.front().vb_off + 501 * 32);   // on its rubber grip
                to_model(r, tv.data(), v, ib);
                for (size_t i = 0; i < v.size() && r.uv_scale > 0.0f; ++i) {
                    const int16_t uv[2]{ int16_t(std::lround(fc5::hookrope::colour_u(v[i].p) / r.uv_scale)), int16_t(std::lround(fc5::hookrope::kPlainV / r.uv_scale)) };
                    std::memcpy(r.vb.data() + i * 32 + 8, uv, 4);
                }
                how = build(m, t.hook);
                build(r, t.hook_rope);
            }
            t.hook_bad = t.hook.empty() || t.hook_rope.empty();
            spdlog::info("[Hook] hookrope: {} {}:{}", m.file, t.hook_bad ? "not built" : "built", how);
            t.hook_job.reset();
        }
    }
    // bandage (v59): our own shapes in the material of the hook's rubber grip, its colours woven cloth, its bumps smoothed away.
    if (fc5::bandage::on() && fc5::acts::wrap_on() && t.band_done.empty() && !t.band_bad && t.tmpl.contains(32)) {
        if (!t.band_job) {
            auto job   = std::make_shared<ThrowableState::FileJob>();
            job->item  = 0x68;
            t.band_job = job;
            std::thread([job] {
                job->ok   = fc5::throwfile::load(job->item, job->m);
                job->done = true;
            }).detach();
        } else if (t.band_job->done.load()) {
            auto& m = t.band_job->m;
            if (t.band_job->ok && m.parts.front().stride == 32 && size_t(m.parts.front().vb_off) + 501 * 32 <= m.vb.size() && m.uv_scale > 0.0f) {
                const std::vector<uint8_t> tv(m.vb.begin() + m.parts.front().vb_off + 500 * 32, m.vb.begin() + m.parts.front().vb_off + 501 * 32);   // on its rubber grip
                for (auto& tx : m.mats[size_t(m.parts.front().mat)]) {
                    const bool bc1 = tx.dxgi == DXGI_FORMAT_BC1_UNORM;
                    if (tx.name.ends_with("_al") && bc1) { fc5::bandage::paint(tx.data, tx.w, tx.h, tx.mips); continue; }
                    if (tx.name.ends_with("_mt") && bc1) {
                        const uint8_t b[8]{ 0x85, 0x06, 0, 0, 0, 0, 0, 0 };   // no metal
                        for (size_t i = 0; i < tx.data.size(); ++i) tx.data[i] = b[i & 7];
                        continue;
                    }
                    if (tx.name.find("atlas") != std::string::npos) continue;
                    // The hook's own bumps and wear: the one block of its plain rubber everywhere.
                    const size_t bs = bc1 || tx.dxgi == DXGI_FORMAT_BC4_UNORM ? 8 : 16, bw = std::max(1u, (tx.w + 3) / 4), bh = std::max(1u, (tx.h + 3) / 4);
                    const size_t at = (size_t(fc5::hookrope::kPlainV * float(bh)) * bw + size_t(fc5::hookrope::kStrandU * float(bw))) * bs;
                    if (at + bs > tx.data.size() || bw * bh * bs > tx.data.size()) continue;   // (not a block format)
                    const std::vector<uint8_t> b(tx.data.begin() + std::ptrdiff_t(at), tx.data.begin() + std::ptrdiff_t(at + bs));
                    for (size_t i = 0; i < tx.data.size(); ++i) tx.data[i] = b[i % bs];
                }
                m.pos_scale = 0.2f / 32767.0f;
                for (int k = 0; k < 3; ++k) {
                    fc5::throwfile::Model r = m;
                    fc5::bandage::Mesh    o;
                    k == 0 ? fc5::bandage::piece(o) : k == 1 ? fc5::bandage::roll(o) : fc5::bandage::done(o);
                    to_model(r, tv.data(), o.v, o.ib);
                    for (size_t i = 0; i < o.v.size(); ++i) {
                        const glm::vec2 c = (o.uv[i] * fc5::bandage::kUv + fc5::bandage::kUv0) / r.uv_scale;
                        const int16_t   uv[2]{ int16_t(std::clamp(std::lround(c.x), -32767L, 32767L)), int16_t(std::clamp(std::lround(c.y), -32767L, 32767L)) };
                        std::memcpy(r.vb.data() + i * 32 + 8, uv, 4);
                    }
                    build(r, k == 0 ? t.band_strip : k == 1 ? t.band_roll : t.band_done);
                }
            }
            t.band_bad = t.band_strip.empty() || t.band_roll.empty() || t.band_done.empty();
            spdlog::warn("[Bandage] {}", t.band_bad ? "not built" : "built");
            t.band_job.reset();
        }
    }
    // throwprops: the lighter, for the throwables that are lit: its own shape in the metal of the grenade's pin (the game's file, its textures and shader).
    if (fc5::throwfx::on() && burn_of(sel) && t.lighter.empty() && !t.lighter_bad && t.tmpl.contains(32)) {
        if (!t.lighter_job) {
            auto job      = std::make_shared<ThrowableState::FileJob>();
            job->item     = kPins[0].item;
            t.lighter_job = job;
            std::thread([job] {
                job->ok   = fc5::throwfile::load(job->item, job->m);
                job->done = true;
            }).detach();
        } else if (t.lighter_job->done.load()) {
            auto&          m  = t.lighter_job->m;
            const uint8_t* tv = nullptr;
            if (t.lighter_job->ok && m.parts.front().stride == 32)
                for (size_t at = m.parts.front().vb_off; at + 32 <= m.vb.size() && !tv; at += 32)
                    if (m.vb[at + 20] == 1) tv = m.vb.data() + at;   // a vertex of the pin
            if (tv) {
                std::vector<fc5::throwprops::V> v;
                std::vector<uint32_t>           ib;
                fc5::throwprops::lighter(v, ib);
                to_model(m, tv, v, ib);
                const std::string how = build(m, t.lighter);
                spdlog::info("[Throwable] throwprops: the lighter built, {} vertices:{}", v.size(), how);
            }
            t.lighter_bad = t.lighter.empty();
            if (t.lighter_bad) spdlog::info("[Throwable] throwprops: no lighter ({})", m.file);
            t.lighter_job.reset();
        }
    }
    if (sel == 0 || !t.recs.empty() || t.recs_key != sel || t.file_bad.contains(sel)) return;
    if (!fc5::throwfile::knows(sel)) {
        t.file_bad.insert(sel);
        spdlog::info("[Throwable] throwfile: item {:x} has no model in the table: the pouch until it is held", sel);
        return;
    }
    if (!t.job || (t.job->done.load() && t.job->item != sel)) {
        auto job  = std::make_shared<ThrowableState::FileJob>();
        job->item = sel;
        t.job     = job;
        std::thread([job] {
            job->ok = fc5::throwfile::load(job->item, job->m);
            job->done = true;
        }).detach();
        return;
    }
    if (t.job->item != sel || !t.job->done.load()) return;
    auto& m = t.job->m;
    if (!t.job->ok) {
        t.file_bad.insert(sel);
        spdlog::info("[Throwable] throwfile: item {:x} not read: {}", sel, m.file);
        t.job.reset();
        return;
    }
    if (!t.tmpl.contains(32)) {
        if (t.file_said.insert(sel).second) spdlog::info("[Throwable] throwfile: {} is read and waits for a weapon to be drawn (the pouch until then)", m.file);
        return;
    }
    const std::string parts = build(m, t.recs);
    t.any = !t.recs.empty();
    if (m.box[3] > m.box[0]) t.file_box[sel] = { m.box[0], m.box[1], m.box[2], m.box[3], m.box[4], m.box[5] };
    spdlog::info("[Throwable] throwfile: {} built from the game's files, item {:x}, position scale {:.4g}, texture range {:.3g} scale {:.4g}{}:{}", m.file, sel, m.pos_scale, m.uv_range, m.uv_scale,
                 m.cut_from ? fmt::format(", alpha cut {} triangles into {}", m.cut_from, m.cut_to) : std::string{}, parts);
    if (t.recs.empty()) t.file_bad.insert(sel);
    t.job.reset();
}

// F11 Gestures > Throwable and pouch > Debug: throwv2 and its choices (each through its command, so it is saved).
// throwhandscale: the throwable's size, one of the rows left on the F11 Gestures > Throwable and pouch section itself (author 6 Nov 14:06:
//).
void FarCry5Stereo::draw_throw_size_menu(const std::function<void(const char*)>& hint)
{
    if (!m_th || !fc5::gesture::throw_v2()) return;   // (as before: with throwv2 on, the default)
    // The value is set while dragging: on the frame the slider is let go it reports no change, so a copy read from the setting would only send the old value back (author 5 Nov: his log has throwhandscale 1.00 at every release).
    float hs = m_th->hand_scale.load() * 100.0f;
    if (ImGui::SliderFloat("Throwable size##throwhandscale", &hs, 30.0f, 200.0f, "%.0f %%")) m_th->hand_scale = hs / 100.0f;
    if (ImGui::IsItemDeactivatedAfterEdit()) m_ui_cmds += fmt::format("throwhandscale {:.2f}\n", m_th->hand_scale.load());
    hint("How big a throwable looks in your hand and on your chest.");
}

void FarCry5Stereo::draw_throw_v2_menu(const std::function<void(const char*, std::string)>&, const std::function<void(const char*)>& hint,
                                       const std::function<void(const char*)>& section)
{
    section("Take, aim with the trajectory, let go to throw");
    // Take, aim with the trajectory, let go (throwv2) is the only throw since the 13 Nov clean-up (the swing-to-throw was the old system);
    // its trajectory stopping where it lands (throwarcstop), aiming while it shows (throwpreaim), the culling kept on the head
    // (throwsplit) and the wind-up of the pouch grab (throwv2rb grab) are fixed too. Their commands still act for a session, never saved.
    const bool v = fc5::gesture::throw_v2();
    // F11 reorganisation (author 13 Nov 19:26Z): the chest always shows the selected throwable's own model (throwlibrary), read from the game's files before
    // the first grab (throwfile), turned 180 deg (throwlibflip); the pouch is the 29 Oct model (throwpouchv2) in the clothes' material
    // (throwpouchmat cloth) with 4 cm of texture (throwpouchuv). Those are no longer settings. One switch is left: throwpouch.
    {
        bool pz = m_th && m_th->pouch.load();
        if (ImGui::Checkbox("When the mod finds no throwable model, it shows a pouch##throwpouch", &pz)) m_ui_cmds += pz ? "throwpouch on\n" : "throwpouch off\n";
        hint("Shows a pouch on your chest while the throwable's model isn't found yet.");
    }
    {
        bool st = m_th && m_th->strap.load();
        if (ImGui::Checkbox("C4 and knife strapped upright on the chest##throwstrap", &st)) m_ui_cmds += st ? "throwstrap on\n" : "throwstrap off\n";
        hint("The C4 and throwing knife are strapped upright on your chest. Command throwstrap.");
    }
    if (m_th && ImGui::Button("Turn the throwable in the hand upside down (all but the knife)##throwhandrot2")) {
        float p = m_th->hand_rot2[1].load() + 180.0f;
        if (p > 180.0f) p -= 360.0f;
        m_ui_cmds += fmt::format("throwhandrot2 {:.0f} {:.0f} {:.0f}\n", m_th->hand_rot2[0].load(), p, m_th->hand_rot2[2].load());
    }
    hint("Flips the throwable in your hand if it's upside down.");
    // (throwhandscale "Throwable size": on the throwable section itself, draw_throw_size_menu above; F11 release clean-up, author 6 Nov.)
    if (!v) return;
    int hand = fc5::gesture::throw_v2_right() ? 1 : 0;
    ImGui::TextUnformatted("Hand that takes it");
    bool ch = ImGui::RadioButton("Left##throwv2hand", &hand, 0);
    ImGui::SameLine();
    ch |= ImGui::RadioButton("Right##throwv2hand", &hand, 1);
    if (ch) m_ui_cmds += hand ? "throwv2hand right\n" : "throwv2hand left\n";
    hint("Which hand takes the throwable from your chest and throws it.");
    bool rk = fc5::gesture::throw_rock();
    if (ImGui::Checkbox("A rock when there is no throwable##throwrock", &rk)) m_ui_cmds += rk ? "throwrock on\n" : "throwrock off\n";
    hint("When you have no throwable, the chest gesture throws a rock.");
}

// throwallprobe S (test): which draw, in any pass, shows the selected throwable while RB is held. For S seconds every indexed draw's
// shape is kept while RB is up (the baseline); while RB is held (from its 6th frame) each shape not in the baseline is logged once with
// its pass (the weapon camera or not), target size and pixel shader. (Only the knife is drawn in the weapon pass, simulator 25 Oct.)
void FarCry5Stereo::throw_all_probe(ID3D11DeviceContext* ctx, UINT count, UINT start, INT base, UINT inst)
{
    if (!m_th || std::chrono::steady_clock::now() >= m_th->ap_until) return;
    auto&     t     = *m_th;
    const int frame = m_frame.load();
    const bool rb   = m_rb_down.load();
    if (frame != t.ap_frame) {
        t.ap_frame     = frame;
        t.ap_rb_frames = rb ? t.ap_rb_frames + 1 : 0;
    }
    const ThrowableState::Shape s{ count, start, base };
    if (!rb) {
        t.ap_base.insert(s);
        return;
    }
    if (t.ap_rb_frames < 6 || t.ap_base.contains(s) || !t.ap_seen.insert(s).second || t.ap_seen.size() > 60) return;
    ID3D11PixelShader* ps = nullptr;
    ctx->PSGetShader(&ps, nullptr, nullptr);
    std::string name;
    {
        std::lock_guard _{ m_ps_mtx };
        if (auto it = m_ps_names.find(ps); it != m_ps_names.end()) name = it->second.substr(0, 120);
    }
    if (ps) ps->Release();
    ID3D11RenderTargetView* rtv = nullptr;
    ctx->OMGetRenderTargets(1, &rtv, nullptr);
    UINT w = 0, h = 0;
    if (rtv) {
        ID3D11Resource* r = nullptr;
        rtv->GetResource(&r);
        if (ID3D11Texture2D* tex = nullptr; r && SUCCEEDED(r->QueryInterface(__uuidof(ID3D11Texture2D), reinterpret_cast<void**>(&tex))) && tex) {
            D3D11_TEXTURE2D_DESC d{};
            tex->GetDesc(&d);
            w = d.Width;
            h = d.Height;
            tex->Release();
        }
        if (r) r->Release();
        rtv->Release();
    }
    const bool wpn = m_vs_cb0 && is_weapon_cb(m_vs_cb0);
    spdlog::info("[ThrowAll] frame {} (RB frame {}): new draw {} indices from {} base {} x{} | weapon pass {} | target {}x{} | ps {} {}", frame, t.ap_rb_frames, count, start, base, inst, wpn,
                 w, h, (void*)ps, name);
}

// hudtexprobe S (test): for S seconds, the textures (pixel shader slot 0..3) of every draw made while the HUD is drawn into the mod's HUD
// panel; at the end one line per texture (size, format, draws). Two runs with different throwables selected show which texture is
// the selected throwable's icon.
void FarCry5Stereo::hud_tex_probe(ID3D11DeviceContext* ctx)
{
    if (!m_th) return;
    auto&      t   = *m_th;
    const auto now = std::chrono::steady_clock::now();
    if (t.hp_until == std::chrono::steady_clock::time_point{}) return;
    if (now >= t.hp_until) {
        t.hp_until = {};
        spdlog::info("[HudTex] {} textures seen in HUD draws:", t.hp.size());
        for (const auto& [res, e] : t.hp) spdlog::info("[HudTex]   {} {}x{} format {} slot {}: {} draws", res, e.w, e.h, e.fmt, e.slot, e.n);
        return;
    }
    if (!m_hud_redirected) return;
    ID3D11ShaderResourceView* srv[4]{};
    ctx->PSGetShaderResources(0, 4, srv);
    for (int i = 0; i < 4; ++i) {
        if (!srv[i]) continue;
        ID3D11Resource* r = nullptr;
        srv[i]->GetResource(&r);
        if (r) {
            auto& e = t.hp[(void*)r];
            if (e.n++ == 0) {
                ID3D11Texture2D* tex = nullptr;
                if (SUCCEEDED(r->QueryInterface(__uuidof(ID3D11Texture2D), reinterpret_cast<void**>(&tex))) && tex) {
                    D3D11_TEXTURE2D_DESC d{};
                    tex->GetDesc(&d);
                    e.w = d.Width; e.h = d.Height; e.fmt = int(d.Format);
                    tex->Release();
                }
                e.slot = i;
            }
            r->Release();
        }
        srv[i]->Release();
    }
}

bool FarCry5Stereo::throwable_recorded() const { return m_th && m_th->any.load(); }

void FarCry5Stereo::throwable_hold_pose(glm::vec3& pos, glm::mat3& rot) const
{
    if (!fc5::gesture::throw_v2() || fc5::gesture::throw_hold_hand() != fc5::gesture::kWeaponHand) return;
    pos = (m_mo.slung || m_mo.kept) ? m_mo.hand_pos_world : m_mo.ctrl_pos_world;
    rot = (m_mo.slung || m_mo.kept) ? m_mo.hand_rot_world : m_mo.ctrl_rot_world;
}

bool FarCry5Stereo::throwable_command(const std::string& cmd, const std::string& arg, float fv, std::istream& rest, bool& persist)
{
    if (!m_th) m_th = new ThrowableState{};
    const bool on = arg == "on" || arg == "1" || arg == "true";
    if (cmd == "throwlibflip") { m_th->lib_flip = std::clamp(fv, -360.0f, 360.0f); persist = true; return true; }
    if (cmd == "throwstrap") {
        m_th->strap = arg.empty() || on;
        persist     = true;
        spdlog::info("[Throwable] throwstrap {}", m_th->strap.load() ? "on: the C4 and the throwing knife upright on the chest as if strapped, held by the knife's handle (blade forward) or the C4's lower end"
                                                                     : "off: they lie as the other throwables do (the model's z up), held by their origin (the knife's tip)");
        return true;
    }
    if (fc5::throwfx::command(cmd, arg, fv, rest, persist)) return true;
    if (cmd == "throwhandscale") { m_th->hand_scale = std::clamp(fv, 0.1f, 3.0f); persist = true; return true; }
    if (cmd == "gamedraw") { fc5::lua::game_draw(std::strtoull(arg.c_str(), nullptr, 16), false); return true; }
    if (cmd == "gameholster") { fc5::lua::game_draw(0, true); return true; }
    if (cmd == "throwlibrary") {
        m_th->library = on || m_th->file.load();   // throwfile needs it
        fc5::lua::throwable_query(m_th->library.load());
        persist = true;
        spdlog::info("[Throwable] throwlibrary {}", on ? "on" : "off");
        return true;
    }
    if (cmd == "throwfileitem") { m_th->file_force = std::strtoull(arg.c_str(), nullptr, 16); return true; }
    if (cmd == "throwfile") {
        m_th->file = on;
        if (on) {
            m_th->library = true;
            fc5::lua::throwable_query(true);
        }
        persist = true;
        spdlog::info("[Throwable] throwfile {}", on ? "on" : "off");
        return true;
    }
    if (cmd == "throwhand") { m_th->hand = on; persist = true; return true; }
    if (cmd == "throwchest") { m_th->chest = on; persist = true; return true; }
    if (cmd == "throwpouch") { m_th->pouch = on; persist = true; return true; }
    if (cmd == "throwpouchup") { m_th->pouch_up = std::clamp(fv, -0.3f, 0.3f); persist = true; return true; }
    if (cmd == "throwpouchback") { m_th->pouch_back = std::clamp(fv, -0.2f, 0.2f); persist = true; return true; }
    if (cmd == "throwpouchtex") {
        float b = m_th->pouch_tex[1].load();
        rest >> b;
        m_th->pouch_tex[0] = std::clamp(fv, 0.0f, 1.0f);
        m_th->pouch_tex[1] = std::clamp(b, 0.0f, 1.0f);
        m_th->pouch_rebuild = true;   // rebuilt at the next draw
        persist = true;
        return true;
    }
    if (cmd == "throwpouchv2" || cmd == "throwpouchuv") {
        if (cmd == "throwpouchv2") m_th->pouch_v2 = on;
        else m_th->pouch_uv = std::clamp(fv, 0.0f, 0.2f);
        m_th->pouch_rebuild = true;   // rebuilt at the next draw
        persist = true;
        return true;
    }
    if (cmd == "throwpouchmat") {
        if (arg != "hands" && arg != "cloth") return false;
        m_th->pouch_mat     = arg == "cloth" ? 1 : 0;
        m_th->pouch_rebuild = true;
        persist             = true;
        return true;
    }
    if (cmd == "throwdrawlog") { m_th->log = arg.empty() ? 4 : (int)fv; return true; }
    if (cmd == "hudtexprobe") {
        m_th->hp.clear();
        m_th->hp_until = std::chrono::steady_clock::now() + std::chrono::milliseconds(int(std::clamp(arg.empty() ? 3.0f : fv, 0.1f, 60.0f) * 1000.0f));
        spdlog::info("[HudTex] HUD draw textures collected for {:.1f} s", arg.empty() ? 3.0f : fv);
        return true;
    }
    if (cmd == "throwallprobe") {
        m_th->ap_base.clear();
        m_th->ap_seen.clear();
        m_th->ap_until = std::chrono::steady_clock::now() + std::chrono::milliseconds(int(std::clamp(arg.empty() ? 8.0f : fv, 0.0f, 60.0f) * 1000.0f));
        spdlog::info("[ThrowAll] every pass's new draws while RB is held logged for {:.1f} s", arg.empty() ? 8.0f : fv);
        return true;
    }
    if (cmd == "throwprobe") {
        m_th->probe_seen.clear();
        m_th->probe_until = std::chrono::steady_clock::now() + std::chrono::milliseconds(int(std::clamp(arg.empty() ? 5.0f : fv, 0.0f, 60.0f) * 1000.0f));
        spdlog::info("[ThrowProbe] new weapon-pass draws logged for {:.1f} s", arg.empty() ? 5.0f : fv);
        return true;
    }
    if (cmd == "throwsplit") { m_throw_split = on; persist = true; return true; }
    if (cmd == "throwarcstop") { m_arc_stop = on; persist = true; return true; }
    if (cmd == "throwhandrot" || cmd == "throwhandrot2" || cmd == "throwhandpos") {
        float b = 0.0f, c = 0.0f;
        rest >> b >> c;
        auto& v = cmd == "throwhandrot" ? m_th->hand_rot : cmd == "throwhandrot2" ? m_th->hand_rot2 : m_th->hand_off;
        const float lim = cmd == "throwhandpos" ? 0.3f : 180.0f;
        v[0] = std::clamp(fv, -lim, lim);
        v[1] = std::clamp(b, -lim, lim);
        v[2] = std::clamp(c, -lim, lim);
        persist = true;
        return true;
    }
    if (cmd == "throwrot") {
        float p = m_th->rot[1].load(), r = m_th->rot[2].load();
        rest >> p >> r;
        m_th->rot[0] = std::clamp(fv, -180.0f, 180.0f);
        m_th->rot[1] = std::clamp(p, -180.0f, 180.0f);
        m_th->rot[2] = std::clamp(r, -180.0f, 180.0f);
        persist      = true;
        return true;
    }
    return false;
}
