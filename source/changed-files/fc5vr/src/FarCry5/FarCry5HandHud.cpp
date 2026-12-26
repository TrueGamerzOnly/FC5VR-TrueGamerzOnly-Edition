// handhud (personal build, 23 Dec): the HUD's fixed readouts (weapon and ammo at the bottom right, the compass, the objective at the top left) on the
// back of the free hand instead of on the panel before the head. Everything else (subtitles, prompts, pickups, the weapon wheel) stays on the panel,
// the pings and markers in the world.
//  - Each eye picture's HUD image: the three areas are copied out, drawn on a plane at the hand through this eye's camera, then cleared on the panel.
//  - The plane lies on the back of the hand (the controller's own sideways axis), level with the view, and fades as the back turns away.
//  - The game draws its 2560x1440 HUD over the whole eye picture (squeezed to half its width); here it has its own proportions.
//  - Not in a vehicle, on a mounted gun, in a scene or with the weapon wheel open: the HUD is then on the panel as before.
//  - Only without DLSS upscaling (DLAA or none): with it the panel is already in the eye picture when the overlays are drawn.
#include "FarCry5Stereo.h"
#include "FarCry5HandHud.h"
#include "FarCry5Record.h"

#include <d3d11_1.h>
#include <d3dcompiler.h>
#include <imgui.h>
#include <spdlog/spdlog.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>
#include <istream>
#include <string>

template <typename R, typename... A>
static R hh_call_orig(safetyhook::InlineHook& h, int idx, ID3D11DeviceContext* ctx, A... a)
{
    if (fc5::rec::is_deferred(ctx)) return reinterpret_cast<R(STDMETHODCALLTYPE*)(ID3D11DeviceContext*, A...)>(fc5::rec::deferred_method(idx))(ctx, a...);
    return h.unsafe_call<R>(ctx, a...);
}

namespace fc5::handhud
{
    namespace
    {
        std::atomic<bool>  g_on{ true };
        std::atomic<float> g_pos[3]{ 0.055f, 0.0f, 0.0f };   // m: out of the back of the hand, up (the thumb's side), back towards the elbow
        std::atomic<float> g_size{ 0.15f };                  // m: the panel's width
    }
    bool on() { return g_on.load(); }

    bool command(const std::string& cmd, const std::string& arg, float fv, std::istream& rest, bool& persist)
    {
        if (cmd.rfind("handhud", 0) != 0) return false;
        persist = true;
        if (cmd == "handhud") g_on = arg.empty() || arg == "on" || arg == "1" || arg == "true";
        else if (cmd == "handhudpos") {
            float y = 0.0f, z = 0.0f;
            rest >> y >> z;
            g_pos[0] = std::clamp(fv, -0.10f, 0.30f);
            g_pos[1] = std::clamp(y, -0.30f, 0.30f);
            g_pos[2] = std::clamp(z, -0.30f, 0.40f);
        } else if (cmd == "handhudsize") g_size = std::clamp(fv, 0.05f, 0.40f);
        else {
            persist = false;
            return false;
        }
        return true;
    }

    void draw_menu(std::string& cmds)
    {
        bool v = g_on.load();
        if (ImGui::Checkbox("HUD on the back of your left hand##handhud", &v)) cmds += v ? "handhud on\n" : "handhud off\n";
        if (!v) return;
        float p[3]{ g_pos[0].load() * 100.0f, g_pos[1].load() * 100.0f, g_pos[2].load() * 100.0f };
        if (ImGui::SliderFloat3("Hand HUD: off the hand, to the thumb, to the elbow (cm)##handhudpos", p, -10.0f, 30.0f, "%.1f"))
            cmds += fmt::format("handhudpos {:.3f} {:.3f} {:.3f}\n", p[0] * 0.01f, p[1] * 0.01f, p[2] * 0.01f);
        float s = g_size.load() * 100.0f;
        if (ImGui::SliderFloat("Hand HUD: width (cm)##handhudsize", &s, 5.0f, 40.0f, "%.1f")) cmds += fmt::format("handhudsize {:.3f}\n", s * 0.01f);
    }
}

namespace
{
    constexpr int kRows = 3;
    // The HUD areas (parts of its picture: left, top, right, bottom), top to bottom on the hand. From the draw lists of 23 Dec 19:22-19:27. The first
    // starts at 0.80, right of the subtitles.
    constexpr float kArea[kRows][4]{ { 0.80f, 0.80f, 1.0f, 1.0f }, { 0.32f, 0.0f, 0.68f, 0.075f }, { 0.0f, 0.0f, 0.30f, 0.13f } };
    constexpr float kGap = 0.04f;   // between them, in panel widths

    struct HandCb
    {
        UINT  w, h, x0, y0;
        float pic[4];           // the eye picture's size
        float inv[16];          // clip -> direction from the eye (rows)
        float c[4];             // the panel's middle from the eye, its opacity
        float r[4], u[4], n[4]; // its axes (r, u: w = 1 / half size)
        float area[kRows][4];
        float row[kRows][4];    // top, bottom on the panel (0..1)
        float hud[4];           // the HUD picture's size
    };
    const char* kHandHud = R"(
Texture2D<float4>   g_src : register(t0);   // the eye picture's box
Texture2D<float4>   g_hud : register(t1);   // the HUD's areas, premultiplied
SamplerState        g_lin : register(s0);
RWTexture2D<float4> g_dst : register(u0);
cbuffer P : register(b0)
{
    uint   w; uint h; uint x0; uint y0;
    float4 pic;
    float4 inv[4];
    float4 C, R, U, N;
    float4 area[3];
    float4 row[3];
    float4 hud;
};
// The panel point (0..1, y down) under an eye pixel.
bool at(float2 px, out float2 q)
{
    q = 0.0f;
    float4 v = float4(px.x / pic.x * 2.0f - 1.0f, 1.0f - px.y / pic.y * 2.0f, 0.5f, 1.0f);
    float4 e = float4(dot(inv[0], v), dot(inv[1], v), dot(inv[2], v), dot(inv[3], v));
    float3 d = e.xyz / e.w;
    float  k = dot(d, N.xyz);
    if (abs(k) < 1e-6f) return false;
    float t = dot(C.xyz, N.xyz) / k;
    if (t <= 0.0f) return false;
    float3 p = d * t - C.xyz;
    q = float2(0.5f + 0.5f * dot(p, R.xyz) * R.w, 0.5f - 0.5f * dot(p, U.xyz) * U.w);
    return true;
}
float4 hud_at(float2 uv, float4 a)
{
    float2 m = 0.5f / hud.xy;
    return g_hud.SampleLevel(g_lin, clamp(uv, a.xy + m, a.zw - m), 0);
}
[numthreads(8, 8, 1)]
void main(uint2 p : SV_DispatchThreadID)
{
    if (p.x >= w || p.y >= h) return;
    float4 c  = g_src.Load(int3(p, 0));
    float2 px = float2(p + uint2(x0, y0)) + 0.5f;
    float2 q, qx, qy;
    if (at(px, q) && at(px + float2(1.0f, 0.0f), qx) && at(px + float2(0.0f, 1.0f), qy) && all(q > 0.0f) && all(q < 1.0f)) {
        for (int i = 0; i < 3; ++i) {
            if (q.y < row[i].x || q.y >= row[i].y) continue;
            float2 k  = float2(area[i].z - area[i].x, (area[i].w - area[i].y) / (row[i].y - row[i].x));
            float2 uv = area[i].xy + float2(q.x, q.y - row[i].x) * k;
            float2 dx = (qx - q) * k, dy = (qy - q) * k;   // one eye pixel in the HUD's picture
            float4 s  = 0.25f * (hud_at(uv + 0.25f * (dx + dy), area[i]) + hud_at(uv + 0.25f * (dx - dy), area[i]) +
                                 hud_at(uv - 0.25f * (dx + dy), area[i]) + hud_at(uv - 0.25f * (dx - dy), area[i]));
            // A soft dark edge, so white text reads on a bright glove or the sky.
            float  o  = 0.0f;
            for (int j = 0; j < 8; ++j) {
                float2 a;
                sincos(j * 0.7853982f, a.y, a.x);
                o += saturate(hud_at(uv + 1.8f * (a.x * dx + a.y * dy), area[i]).a);
            }
            o = saturate(o * 0.30f);
            c.rgb *= 1.0f - 0.70f * o * C.w;
            c.rgb  = s.rgb * C.w + c.rgb * (1.0f - saturate(s.a) * C.w);
            break;
        }
    }
    g_dst[p] = c;
}
)";

    DXGI_FORMAT hh_typeless(DXGI_FORMAT f)
    {
        switch (f) {
        case DXGI_FORMAT_R8G8B8A8_UNORM:
        case DXGI_FORMAT_R8G8B8A8_UNORM_SRGB: return DXGI_FORMAT_R8G8B8A8_TYPELESS;
        case DXGI_FORMAT_B8G8R8A8_UNORM:
        case DXGI_FORMAT_B8G8R8A8_UNORM_SRGB: return DXGI_FORMAT_B8G8R8A8_TYPELESS;
        case DXGI_FORMAT_R10G10B10A2_UNORM: return DXGI_FORMAT_R10G10B10A2_TYPELESS;
        case DXGI_FORMAT_R16G16B16A16_FLOAT: return DXGI_FORMAT_R16G16B16A16_TYPELESS;
        default: return f;
        }
    }
    DXGI_FORMAT hh_view(DXGI_FORMAT f)
    {
        switch (f) {
        case DXGI_FORMAT_R8G8B8A8_UNORM_SRGB:
        case DXGI_FORMAT_R8G8B8A8_TYPELESS: return DXGI_FORMAT_R8G8B8A8_UNORM;
        case DXGI_FORMAT_B8G8R8A8_UNORM_SRGB:
        case DXGI_FORMAT_B8G8R8A8_TYPELESS: return DXGI_FORMAT_B8G8R8A8_UNORM;
        case DXGI_FORMAT_R10G10B10A2_TYPELESS: return DXGI_FORMAT_R10G10B10A2_UNORM;
        case DXGI_FORMAT_R16G16B16A16_TYPELESS: return DXGI_FORMAT_R16G16B16A16_FLOAT;
        default: return f;
        }
    }

    template <typename T> void drop(T*& p)
    {
        if (p) p->Release();
        p = nullptr;
    }

    struct Gpu
    {
        ID3D11ComputeShader*       cs{ nullptr };
        ID3D11Buffer*              cb{ nullptr };
        ID3D11SamplerState*        lin{ nullptr };
        ID3D11Texture2D *          hud{ nullptr }, *src{ nullptr }, *dst{ nullptr };
        ID3D11ShaderResourceView * hud_srv{ nullptr }, *src_srv{ nullptr };
        ID3D11UnorderedAccessView* dst_uav{ nullptr };
        D3D11_TEXTURE2D_DESC       hd{};
        DXGI_FORMAT                fmt{ DXGI_FORMAT_UNKNOWN };
        UINT                       tw{ 0 }, th{ 0 };
        bool                       failed{ false };
    } g;

    bool ready(ID3D11Device* dev, const D3D11_TEXTURE2D_DESC& hd, DXGI_FORMAT eye, UINT w, UINT h)
    {
        if (g.failed) return false;
        g.failed = true;   // unless all of it is made
        if (!g.cs) {
            using CompileFn = HRESULT(WINAPI*)(LPCVOID, SIZE_T, LPCSTR, const D3D_SHADER_MACRO*, ID3DInclude*, LPCSTR, LPCSTR, UINT, UINT, ID3DBlob**, ID3DBlob**);
            static auto fn  = reinterpret_cast<CompileFn>(GetProcAddress(LoadLibraryA("d3dcompiler_47.dll"), "D3DCompile"));
            ID3DBlob *  code = nullptr, *err = nullptr;
            if (!fn || FAILED(fn(kHandHud, strlen(kHandHud), "handhud", nullptr, nullptr, "main", "cs_5_0", 0, 0, &code, &err))) {
                spdlog::error("[HandHud] the shader failed, off: {}", err ? static_cast<const char*>(err->GetBufferPointer()) : "no D3DCompile");
                drop(err);
                return false;
            }
            drop(err);
            dev->CreateComputeShader(code->GetBufferPointer(), code->GetBufferSize(), nullptr, &g.cs);
            code->Release();
            D3D11_BUFFER_DESC bd{};
            bd.ByteWidth = sizeof(HandCb); bd.Usage = D3D11_USAGE_DEFAULT; bd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
            dev->CreateBuffer(&bd, nullptr, &g.cb);
            D3D11_SAMPLER_DESC sd{};
            sd.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR; sd.AddressU = sd.AddressV = sd.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP; sd.MaxLOD = D3D11_FLOAT32_MAX;
            dev->CreateSamplerState(&sd, &g.lin);
            if (!g.cs || !g.cb || !g.lin) return false;
        }
        if (!g.hud || hd.Width != g.hd.Width || hd.Height != g.hd.Height || hd.Format != g.hd.Format) {
            drop(g.hud_srv);
            drop(g.hud);
            g.hd = hd;
            D3D11_TEXTURE2D_DESC nd = hd;
            nd.MipLevels = 1; nd.ArraySize = 1; nd.Usage = D3D11_USAGE_DEFAULT; nd.CPUAccessFlags = 0; nd.MiscFlags = 0;
            nd.Format = hh_typeless(hd.Format); nd.BindFlags = D3D11_BIND_SHADER_RESOURCE;
            D3D11_SHADER_RESOURCE_VIEW_DESC sd{};
            sd.Format = hh_view(hd.Format); sd.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D; sd.Texture2D.MipLevels = 1;
            if (SUCCEEDED(dev->CreateTexture2D(&nd, nullptr, &g.hud))) dev->CreateShaderResourceView(g.hud, &sd, &g.hud_srv);
            if (!g.hud_srv) return false;
        }
        if (!g.src || eye != g.fmt || w > g.tw || h > g.th) {
            const UINT tw = (std::max<UINT>({ w, eye == g.fmt ? g.tw : 0u, 640u }) + 63u) & ~63u, th = (std::max<UINT>({ h, eye == g.fmt ? g.th : 0u, 640u }) + 63u) & ~63u;
            drop(g.src_srv); drop(g.src); drop(g.dst_uav); drop(g.dst);
            g.fmt = eye; g.tw = tw; g.th = th;
            D3D11_TEXTURE2D_DESC nd{};
            nd.Width = tw; nd.Height = th; nd.MipLevels = 1; nd.ArraySize = 1; nd.SampleDesc = { 1, 0 }; nd.Usage = D3D11_USAGE_DEFAULT;
            nd.Format = hh_typeless(eye); nd.BindFlags = D3D11_BIND_SHADER_RESOURCE;
            D3D11_SHADER_RESOURCE_VIEW_DESC sd{};
            sd.Format = hh_view(eye); sd.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D; sd.Texture2D.MipLevels = 1;
            if (SUCCEEDED(dev->CreateTexture2D(&nd, nullptr, &g.src))) dev->CreateShaderResourceView(g.src, &sd, &g.src_srv);
            nd.BindFlags = D3D11_BIND_UNORDERED_ACCESS;
            D3D11_UNORDERED_ACCESS_VIEW_DESC ud{};
            ud.Format = hh_view(eye); ud.ViewDimension = D3D11_UAV_DIMENSION_TEXTURE2D;
            if (SUCCEEDED(dev->CreateTexture2D(&nd, nullptr, &g.dst))) dev->CreateUnorderedAccessView(g.dst, &ud, &g.dst_uav);
            if (!g.src_srv || !g.dst_uav) return false;
            spdlog::info("[HandHud] ready: HUD {}x{}, box {}x{} format {}", hd.Width, hd.Height, tw, th, (int)eye);
        }
        g.failed = false;
        return true;
    }

    // The hand as last seen, from the eye's camera (a picture whose hand pose is another frame's keeps it, as wristammo).
    glm::vec3 g_rel{ 0.0f };
    glm::mat3 g_rot{ 1.0f };
    int       g_rel_frame = -1000;
    uint64_t  g_drawn     = 0;
}

void FarCry5Stereo::hand_hud_draw(ID3D11DeviceContext* ctx, ID3D11Texture2D* eye)
{
    const int fr = m_frame.load();
    if (!fc5::handhud::on() || g.failed || !ctx || !eye || !m_motion.load() || m_menu_screen_on || m_cine_on || m_hud_mode.load() != 1 || !m_hud_tex || !m_hud_rtv ||
        m_hud_cleared_frame != fr || m_hud_steady_frames <= 90 || m_wheel_open.load() || in_vehicle() || mounted_now() || m_bomb_hud_now.load(std::memory_order_relaxed)) return;
    const float side = left_handed() ? 1.0f : -1.0f;   // the back of the free hand: its controller's -x (left), +x (right)
    if (m_mo.frame == fr && m_mo.other_valid) {
        g_rot           = m_mo.other_rot_world;
        const glm::vec3 off = g_rot * glm::vec3{ side * fc5::handhud::g_pos[0].load(), fc5::handhud::g_pos[1].load(), fc5::handhud::g_pos[2].load() };
        g_rel           = m_mo.other_pos_world + off - m_hist[0].cur_cam;
        if (m_cam_fine.load() && m_mo.other_rel_frame == fr && m_cf_eye_rel_frame == fr) {   // camfine, as wristammo
            const glm::vec3 fine = m_mo.other_rel + m_mo.draw_shift + off - m_cf_eye_rel;
            if (glm::length(fine - g_rel) < 0.002f) g_rel = fine;
        }
        g_rel_frame = fr;
    }
    if (fr - g_rel_frame < 0 || fr - g_rel_frame > 30) return;   // no left controller: the HUD stays on the panel

    D3D11_TEXTURE2D_DESC hd{}, d{};
    m_hud_tex->GetDesc(&hd);
    eye->GetDesc(&d);
    if (d.SampleDesc.Count != 1 || d.ArraySize != 1) return;
    HandCb cb{};
    // The rows, in the HUD's own 16:9 proportions.
    float total = 0.0f, tall[kRows]{};
    for (int i = 0; i < kRows; ++i) {
        tall[i] = (kArea[i][3] - kArea[i][1]) * 9.0f / ((kArea[i][2] - kArea[i][0]) * 16.0f);
        total += tall[i] + (i ? kGap : 0.0f);
    }
    for (float y = 0.0f; const int i : { 0, 1, 2 }) {
        cb.row[i][0] = y / total;
        cb.row[i][1] = (y + tall[i]) / total;
        y += tall[i] + kGap;
        std::memcpy(cb.area[i], kArea[i], sizeof kArea[i]);
    }
    const glm::mat4 inv  = glm::inverse(m_hist[0].cur_vrp);
    auto            ray  = [&](float x, float y) {
        const glm::vec4 q = inv * glm::vec4{ x, y, 0.5f, 1.0f };
        return glm::normalize(glm::vec3{ q } / q.w);
    };
    const glm::vec3 n     = glm::normalize(g_rot * glm::vec3{ side, 0.0f, 0.0f });
    const float     dist  = glm::length(g_rel);
    const float     face  = dist > 0.05f ? -glm::dot(n, g_rel) / dist : 0.0f;
    const float     t     = std::clamp((face - 0.25f) / 0.25f, 0.0f, 1.0f);
    const float     alpha = t * t * (3.0f - 2.0f * t);
    glm::vec3       up    = ray(0.0f, 0.5f) - ray(0.0f, -0.5f);   // the view's up, laid into the panel
    up -= n * glm::dot(up, n);
    bool drawn = false, off_picture = false;
    if (m_hist[0].cur_frame == fr && fr - g_rel_frame <= 3 && alpha > 0.01f && glm::length(up) > 1e-3f) {
        up                    = glm::normalize(up);
        const glm::vec3 right = glm::cross(up, n);
        const float     hw = 0.5f * fc5::handhud::g_size.load(), hh = hw * total;
        // Its box in the eye picture.
        const float W = float(d.Width), H = float(d.Height);
        float       lo[2]{ 1e9f, 1e9f }, hi[2]{ -1e9f, -1e9f };
        bool        front = true;
        for (int k = 0; k < 4; ++k) {
            const glm::vec3 p = g_rel + right * (k & 1 ? hw : -hw) + up * (k & 2 ? hh : -hh);
            const glm::vec4 c = m_hist[0].cur_vrp * glm::vec4{ p, 1.0f };
            if (c.w <= 0.03f) { front = false; break; }
            const float x = (c.x / c.w * 0.5f + 0.5f) * W, y = (0.5f - c.y / c.w * 0.5f) * H;
            lo[0] = std::min(lo[0], x); lo[1] = std::min(lo[1], y);
            hi[0] = std::max(hi[0], x); hi[1] = std::max(hi[1], y);
        }
        const LONG X0 = LONG(std::clamp(std::floor(lo[0]), 0.0f, W)), Y0 = LONG(std::clamp(std::floor(lo[1]), 0.0f, H));
        const LONG X1 = LONG(std::clamp(std::ceil(hi[0]), 0.0f, W)), Y1 = LONG(std::clamp(std::ceil(hi[1]), 0.0f, H));
        off_picture   = !front || X1 <= X0 || Y1 <= Y0;
        if (!off_picture) {
            ID3D11Device* dev = nullptr;
            ctx->GetDevice(&dev);
            const bool ok = dev && ready(dev, hd, d.Format, UINT(X1 - X0), UINT(Y1 - Y0));
            if (dev) dev->Release();
            if (!ok) return;   // the panel keeps it all
            cb.w = UINT(X1 - X0); cb.h = UINT(Y1 - Y0); cb.x0 = UINT(X0); cb.y0 = UINT(Y0);
            cb.pic[0] = W; cb.pic[1] = H;
            for (int r = 0; r < 4; ++r)
                for (int c = 0; c < 4; ++c) cb.inv[r * 4 + c] = inv[c][r];
            for (int k = 0; k < 3; ++k) { cb.c[k] = g_rel[k]; cb.r[k] = right[k]; cb.u[k] = up[k]; cb.n[k] = n[k]; }
            cb.c[3] = alpha; cb.r[3] = 1.0f / hw; cb.u[3] = 1.0f / hh;
            cb.hud[0] = float(hd.Width); cb.hud[1] = float(hd.Height);
            for (const auto& a : kArea) {
                const D3D11_BOX b{ UINT(a[0] * hd.Width), UINT(a[1] * hd.Height), 0, UINT(a[2] * hd.Width), UINT(a[3] * hd.Height), 1 };
                ctx->CopySubresourceRegion(g.hud, 0, b.left, b.top, 0, m_hud_tex, 0, &b);
            }
            const D3D11_BOX box{ cb.x0, cb.y0, 0, UINT(X1), UINT(Y1), 1 };
            ctx->CopySubresourceRegion(g.src, 0, 0, 0, 0, eye, 0, &box);
            hh_call_orig<void>(m_update_sub_hook, 48, ctx, static_cast<ID3D11Resource*>(g.cb), 0u, static_cast<const D3D11_BOX*>(nullptr), static_cast<const void*>(&cb), 0u, 0u);
            ID3D11ComputeShader*       pcs = nullptr;
            ID3D11ShaderResourceView*  psrv[2]{};
            ID3D11UnorderedAccessView* puav = nullptr;
            ID3D11Buffer*              pcb  = nullptr;
            ID3D11SamplerState*        ps   = nullptr;
            ctx->CSGetShader(&pcs, nullptr, nullptr);
            ctx->CSGetShaderResources(0, 2, psrv);
            ctx->CSGetUnorderedAccessViews(0, 1, &puav);
            ctx->CSGetConstantBuffers(0, 1, &pcb);
            ctx->CSGetSamplers(0, 1, &ps);
            ID3D11ShaderResourceView* srv[2]{ g.src_srv, g.hud_srv };
            ctx->CSSetShader(g.cs, nullptr, 0);
            ctx->CSSetShaderResources(0, 2, srv);
            ctx->CSSetUnorderedAccessViews(0, 1, &g.dst_uav, nullptr);
            ctx->CSSetConstantBuffers(0, 1, &g.cb);
            ctx->CSSetSamplers(0, 1, &g.lin);
            ctx->Dispatch((cb.w + 7) / 8, (cb.h + 7) / 8, 1);
            ID3D11ShaderResourceView*  nsrv[2]{};
            ID3D11UnorderedAccessView* nuav = nullptr;
            ctx->CSSetShaderResources(0, 2, nsrv);
            ctx->CSSetUnorderedAccessViews(0, 1, &nuav, nullptr);
            ctx->CSSetShader(pcs, nullptr, 0);
            ctx->CSSetShaderResources(0, 2, psrv);
            ctx->CSSetUnorderedAccessViews(0, 1, &puav, nullptr);
            ctx->CSSetConstantBuffers(0, 1, &pcb);
            ctx->CSSetSamplers(0, 1, &ps);
            drop(pcs); drop(psrv[0]); drop(psrv[1]); drop(puav); drop(pcb); drop(ps);
            const D3D11_BOX back{ 0, 0, 0, cb.w, cb.h, 1 };
            ctx->CopySubresourceRegion(eye, 0, cb.x0, cb.y0, 0, g.dst, 0, &back);
            drawn = true;
        }
    }
    // Off the panel before the head, shown on the hand or not (the hand turned away).
    ID3D11DeviceContext1* ctx1 = nullptr;
    if (SUCCEEDED(ctx->QueryInterface(__uuidof(ID3D11DeviceContext1), reinterpret_cast<void**>(&ctx1))) && ctx1) {
        D3D11_RECT  rc[kRows];
        const float zero[4]{};
        for (int i = 0; i < kRows; ++i)
            rc[i] = { LONG(kArea[i][0] * hd.Width), LONG(kArea[i][1] * hd.Height), LONG(kArea[i][2] * hd.Width), LONG(kArea[i][3] * hd.Height) };
        ctx1->ClearView(m_hud_rtv, zero, rc, kRows);
        ctx1->Release();
    }
    if (g_drawn++ % 900 == 0)
        spdlog::info("[HandHud] {}: back of the hand {:.0f} deg from facing the eye, {:.2f} m away, opacity {:.2f}, width {:.2f} m", drawn ? "drawn" : off_picture ? "off this eye's picture" : "not drawn",
                     glm::degrees(std::acos(std::clamp(face, -1.0f, 1.0f))), dist, alpha, fc5::handhud::g_size.load());
}
