// throwprops on|off (personal build, saved, default on): what the pin and the fuse step (throwarm) look like.
//  - Grenades: the model's own pin and ring slide out as the other hand pulls, stay in that hand until its grip is let go, then fall (FarCry5Throwable.cpp).
//  - Molotov, dynamite, pipe bomb: a lighter in the other hand, lit while its grip is held; then a flame on the cloth or sparks at the fuse's end.
//  - The flames and sparks: here, on a plane through their foot that turns to the eye, added to the finished eye picture (hands do not cover them).
// throwlighterpos / throwpinpos right up back (m, saved): where the lighter and the ring sit in the hand.
#include "FarCry5Stereo.h"
#include "FarCry5Record.h"
#include "FarCry5ThrowFx.h"

#include <d3dcompiler.h>
#include <spdlog/spdlog.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>
#include <vector>

template <typename R, typename... A>
static R fx_call_orig(safetyhook::InlineHook& h, int idx, ID3D11DeviceContext* ctx, A... a)
{
    if (fc5::rec::is_deferred(ctx)) return reinterpret_cast<R(STDMETHODCALLTYPE*)(ID3D11DeviceContext*, A...)>(fc5::rec::deferred_method(idx))(ctx, a...);
    return h.unsafe_call<R>(ctx, a...);
}

namespace
{
    struct Fx { int type; glm::vec3 pos, axis; float w, h, k; };
    std::vector<Fx>    g_fx;            // render thread
    int                g_fx_frame = -100;
    std::atomic<bool>  g_on{ true };
    std::atomic<float> g_lpos[3]{ 0.0f, 0.035f, -0.015f }, g_ppos[3]{ 0.0f, 0.01f, -0.06f };

    struct FxCb
    {
        UINT  w, h, x0, y0;
        float pic[4];
        float inv[16];
        float c[4];   // the foot from the eye, type
        float s[4];   // sideways, half width
        float a[4];   // along the flame, height
        float n[4];   // the plane's normal, strength
        float t[4];   // seconds, seed
    };
    const char* kThrowFx = R"(
Texture2D<float4>   g_src : register(t0);
RWTexture2D<float4> g_dst : register(u0);
cbuffer P : register(b0)
{
    uint w; uint h; uint x0; uint y0;
    float4 pic;
    float4 inv[4];
    float4 C, S, A, N, T;
};
float hash(float2 p) { p = frac(p * float2(123.34f, 345.45f)); p += dot(p, p + 34.345f); return frac(p.x * p.y); }
float noise(float2 p)
{
    float2 i = floor(p), f = frac(p);
    f = f * f * (3.0f - 2.0f * f);
    return lerp(lerp(hash(i), hash(i + float2(1, 0)), f.x), lerp(hash(i + float2(0, 1)), hash(i + float2(1, 1)), f.x), f.y);
}
float fbm(float2 p) { return noise(p) * 0.55f + noise(p * 2.1f + 3.7f) * 0.30f + noise(p * 4.3f + 9.1f) * 0.15f; }
// The light to add (rgb) and how much of the picture behind it covers (a), at q metres from the foot (sideways, along).
float4 flame(float2 q, bool small)
{
    float t = T.x, sd = T.y, k = N.w;
    float H = A.w * (0.35f + 0.65f * k), W = S.w * (0.5f + 0.5f * k);
    float y = q.y / H, x = q.x / W, up = saturate(y);
    float speed = small ? 1.6f : 1.0f;
    x += (fbm(float2(sd + 7.0f, y * 1.3f - t * 2.4f * speed)) - 0.5f) * (small ? 0.7f : 1.7f) * up;
    float n    = fbm(float2(x * 1.4f + sd, y * 2.4f - t * 3.4f * speed));
    float prof = pow(saturate(1.0f - y), 0.7f) * smoothstep(-0.08f, 0.22f, y);
    float i    = smoothstep(0.0f, 0.5f, prof - abs(x) + (n - 0.55f) * (small ? 0.25f : 0.95f) * smoothstep(0.05f, 0.7f, y)) * step(-0.08f, y);
    float3 col = lerp(float3(1.0f, 0.30f, 0.04f), float3(1.0f, 0.80f, 0.36f), smoothstep(0.25f, 0.95f, i));
    col        = lerp(col, float3(0.20f, 0.38f, 1.0f), (small ? 0.75f : 0.35f) * (1.0f - smoothstep(0.02f, 0.22f, y)));
    float2 g   = float2(q.x / (2.6f * W), (q.y - 0.4f * H) / (1.15f * H));
    float  gl  = saturate(1.0f - dot(g, g));
    float  fl  = 0.85f + 0.3f * noise(float2(t * 9.0f, sd));
    return float4(col * i * 1.05f + float3(1.0f, 0.42f, 0.12f) * gl * gl * 0.16f * fl, i * 0.75f) * smoothstep(0.0f, 0.15f, k);
}
float4 fuse(float2 q)
{
    float t = T.x, R = A.w;
    float3 c = 0.0f;
    float  r = length(q), fl = 0.7f + 0.6f * noise(float2(t * 23.0f, T.y));
    c += float3(1.0f, 0.86f, 0.55f) * exp(-r * r / (0.0035f * 0.0035f)) * 1.4f * fl;
    float gl = saturate(1.0f - r / R);
    c += float3(1.0f, 0.50f, 0.18f) * gl * gl * gl * 0.30f * fl;
    for (int j = 0; j < 22; ++j) {
        float  life = 0.14f + 0.16f * hash(float2(j, 1.7f));
        float  u = t / life + hash(float2(j, 5.3f)), cyc = floor(u), ph = u - cyc;
        float2 rnd = float2(hash(float2(j + 0.5f, cyc)), hash(float2(cyc + 0.3f, j)));
        float2 d; sincos(rnd.x * 6.2831853f, d.y, d.x);
        float  len = R * (0.25f + 0.65f * rnd.y);
        float2 a = d * len * ph + float2(0.0f, -0.35f * R * ph * ph), b = d * len * max(0.0f, ph - 0.16f);
        float2 ab = b - a;
        float  s = saturate(dot(q - a, ab) / max(dot(ab, ab), 1e-9f)), e = length(q - a - ab * s) / 0.0006f;
        c += lerp(float3(1.0f, 0.92f, 0.70f), float3(1.0f, 0.42f, 0.10f), ph) * exp(-e * e) * (1.0f - ph * ph);
    }
    return float4(c * N.w, saturate(max(c.r, c.g)) * 0.5f * N.w);
}
[numthreads(8, 8, 1)]
void main(uint2 p : SV_DispatchThreadID)
{
    if (p.x >= w || p.y >= h) return;
    float4 c  = g_src.Load(int3(p, 0));
    float2 px = float2(p + uint2(x0, y0)) + 0.5f;
    float4 v  = float4(px.x / pic.x * 2.0f - 1.0f, 1.0f - px.y / pic.y * 2.0f, 0.5f, 1.0f);
    float4 e  = float4(dot(inv[0], v), dot(inv[1], v), dot(inv[2], v), dot(inv[3], v));
    float3 d  = e.xyz / e.w;
    float  k  = dot(d, N.xyz);
    if (abs(k) > 1e-6f) {
        float s = dot(C.xyz, N.xyz) / k;
        if (s > 0.0f) {
            float3 q = d * s - C.xyz;
            float2 m = float2(dot(q, S.xyz), dot(q, A.xyz));
            float4 f = C.w > 2.5f ? fuse(m) : flame(m, C.w > 1.5f);
            c.rgb = c.rgb * (1.0f - f.a) + f.rgb;
        }
    }
    g_dst[p] = c;
}
)";

    template <typename T> void drop(T*& p)
    {
        if (p) p->Release();
        p = nullptr;
    }
    // {typeless, view} of an eye picture's format.
    std::pair<DXGI_FORMAT, DXGI_FORMAT> formats(DXGI_FORMAT f)
    {
        switch (f) {
        case DXGI_FORMAT_R8G8B8A8_UNORM: case DXGI_FORMAT_R8G8B8A8_UNORM_SRGB: case DXGI_FORMAT_R8G8B8A8_TYPELESS: return { DXGI_FORMAT_R8G8B8A8_TYPELESS, DXGI_FORMAT_R8G8B8A8_UNORM };
        case DXGI_FORMAT_B8G8R8A8_UNORM: case DXGI_FORMAT_B8G8R8A8_UNORM_SRGB: case DXGI_FORMAT_B8G8R8A8_TYPELESS: return { DXGI_FORMAT_B8G8R8A8_TYPELESS, DXGI_FORMAT_B8G8R8A8_UNORM };
        case DXGI_FORMAT_R10G10B10A2_UNORM: case DXGI_FORMAT_R10G10B10A2_TYPELESS: return { DXGI_FORMAT_R10G10B10A2_TYPELESS, DXGI_FORMAT_R10G10B10A2_UNORM };
        case DXGI_FORMAT_R16G16B16A16_FLOAT: case DXGI_FORMAT_R16G16B16A16_TYPELESS: return { DXGI_FORMAT_R16G16B16A16_TYPELESS, DXGI_FORMAT_R16G16B16A16_FLOAT };
        default: return { f, f };
        }
    }
    struct Gpu
    {
        ID3D11ComputeShader*       cs{ nullptr };
        ID3D11Buffer*              cb{ nullptr };
        ID3D11Texture2D *          src{ nullptr }, *dst{ nullptr };
        ID3D11ShaderResourceView*  srv{ nullptr };
        ID3D11UnorderedAccessView* uav{ nullptr };
        DXGI_FORMAT                fmt{ DXGI_FORMAT_UNKNOWN };
        UINT                       tw{ 0 }, th{ 0 };
        bool                       failed{ false };
    } g;

    bool ready(ID3D11Device* dev, DXGI_FORMAT eye, UINT w, UINT h)
    {
        if (g.failed) return false;
        g.failed = true;   // unless all of it is made
        if (!g.cs) {
            using CompileFn = HRESULT(WINAPI*)(LPCVOID, SIZE_T, LPCSTR, const D3D_SHADER_MACRO*, ID3DInclude*, LPCSTR, LPCSTR, UINT, UINT, ID3DBlob**, ID3DBlob**);
            static auto fn  = reinterpret_cast<CompileFn>(GetProcAddress(LoadLibraryA("d3dcompiler_47.dll"), "D3DCompile"));
            ID3DBlob *  code = nullptr, *err = nullptr;
            if (!fn || FAILED(fn(kThrowFx, strlen(kThrowFx), "throwfx", nullptr, nullptr, "main", "cs_5_0", 0, 0, &code, &err))) {
                spdlog::error("[ThrowFx] the shader failed, no flames: {}", err ? static_cast<const char*>(err->GetBufferPointer()) : "no D3DCompile");
                drop(err);
                return false;
            }
            drop(err);
            dev->CreateComputeShader(code->GetBufferPointer(), code->GetBufferSize(), nullptr, &g.cs);
            code->Release();
            D3D11_BUFFER_DESC bd{};
            bd.ByteWidth = sizeof(FxCb); bd.Usage = D3D11_USAGE_DEFAULT; bd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
            dev->CreateBuffer(&bd, nullptr, &g.cb);
            if (!g.cs || !g.cb) return false;
        }
        if (!g.src || eye != g.fmt || w > g.tw || h > g.th) {
            const UINT tw = (std::max<UINT>({ w, eye == g.fmt ? g.tw : 0u, 512u }) + 63u) & ~63u, th = (std::max<UINT>({ h, eye == g.fmt ? g.th : 0u, 512u }) + 63u) & ~63u;
            drop(g.srv); drop(g.src); drop(g.uav); drop(g.dst);
            g.fmt = eye; g.tw = tw; g.th = th;
            const auto [typeless, view] = formats(eye);
            D3D11_TEXTURE2D_DESC nd{};
            nd.Width = tw; nd.Height = th; nd.MipLevels = 1; nd.ArraySize = 1; nd.SampleDesc = { 1, 0 }; nd.Usage = D3D11_USAGE_DEFAULT;
            nd.Format = typeless; nd.BindFlags = D3D11_BIND_SHADER_RESOURCE;
            D3D11_SHADER_RESOURCE_VIEW_DESC sd{};
            sd.Format = view; sd.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D; sd.Texture2D.MipLevels = 1;
            if (SUCCEEDED(dev->CreateTexture2D(&nd, nullptr, &g.src))) dev->CreateShaderResourceView(g.src, &sd, &g.srv);
            nd.BindFlags = D3D11_BIND_UNORDERED_ACCESS;
            D3D11_UNORDERED_ACCESS_VIEW_DESC ud{};
            ud.Format = view; ud.ViewDimension = D3D11_UAV_DIMENSION_TEXTURE2D;
            if (SUCCEEDED(dev->CreateTexture2D(&nd, nullptr, &g.dst))) dev->CreateUnorderedAccessView(g.dst, &ud, &g.uav);
            if (!g.srv || !g.uav) return false;
            spdlog::info("[ThrowFx] ready: box {}x{} format {}", tw, th, int(eye));
        }
        g.failed = false;
        return true;
    }
}

namespace fc5::throwfx
{
    bool      on() { return g_on.load(); }
    void      set_on(bool v) { g_on = v; }
    glm::vec3 lighter_at() { return { g_lpos[0].load(), g_lpos[1].load(), g_lpos[2].load() }; }
    glm::vec3 pin_at() { return { g_ppos[0].load(), g_ppos[1].load(), g_ppos[2].load() }; }
    void      add(int frame, int type, const glm::vec3& pos, const glm::vec3& axis, float half_w, float h, float k)
    {
        if (frame != g_fx_frame) g_fx.clear();
        g_fx_frame = frame;
        if (k > 0.001f && g_fx.size() < 4) g_fx.push_back({ type, pos, axis, half_w, h, std::min(k, 1.0f) });
    }
    bool command(const std::string& cmd, const std::string& arg, float fv, std::istream& rest, bool& persist)
    {
        if (cmd == "throwprops") {
            g_on    = arg.empty() || arg == "on" || arg == "1" || arg == "true";
            persist = true;
            return true;
        }
        if (cmd != "throwlighterpos" && cmd != "throwpinpos") return false;
        auto& p = cmd == "throwpinpos" ? g_ppos : g_lpos;
        float y = 0.0f, z = 0.0f;
        rest >> y >> z;
        p[0] = std::clamp(fv, -0.3f, 0.3f);
        p[1] = std::clamp(y, -0.3f, 0.3f);
        p[2] = std::clamp(z, -0.3f, 0.3f);
        persist = true;
        return true;
    }
}

void FarCry5Stereo::throw_fx_draw(ID3D11DeviceContext* ctx, ID3D11Texture2D* eye)
{
    const int fr = m_frame.load();
    if (g_fx.empty() || g_fx_frame != fr || g.failed || !ctx || !eye || !m_motion.load() || m_menu_screen_on || m_cine_on || m_hist[0].cur_frame != fr) return;
    // One time for both eyes of a pair.
    static const auto t0   = std::chrono::steady_clock::now();
    static float      secs = 0.0f;
    static int        pair = -1;
    if ((fr & ~1) != pair) {
        pair = fr & ~1;
        secs = std::fmod(std::chrono::duration<float>(std::chrono::steady_clock::now() - t0).count(), 600.0f);
    }
    D3D11_TEXTURE2D_DESC d{};
    eye->GetDesc(&d);
    if (d.SampleDesc.Count != 1 || d.ArraySize != 1) return;
    const glm::mat4 inv = glm::inverse(m_hist[0].cur_vrp);
    const float     W = float(d.Width), H = float(d.Height);
    int             drawn = 0;
    for (const Fx& f : g_fx) {
        const glm::vec3 rel  = f.pos - m_hist[0].cur_cam;
        const float     dist = glm::length(rel);
        glm::vec3       side = glm::cross(rel, f.axis);
        if (dist < 0.05f || glm::length(side) < 1e-4f) continue;
        side              = glm::normalize(side);
        const glm::vec3 n = glm::cross(side, f.axis);
        const bool      fuse = f.type == fc5::throwfx::kFuse;
        const float     sx = fuse ? f.h : 2.7f * f.w, y0 = fuse ? -f.h : -0.8f * f.h, y1 = fuse ? f.h : 1.6f * f.h;
        float           lo[2]{ 1e9f, 1e9f }, hi[2]{ -1e9f, -1e9f };
        bool            front = true;
        for (int k = 0; k < 4; ++k) {
            const glm::vec4 c = m_hist[0].cur_vrp * glm::vec4{ rel + side * (k & 1 ? sx : -sx) + f.axis * (k & 2 ? y1 : y0), 1.0f };
            if (c.w <= 0.03f) { front = false; break; }
            const float x = (c.x / c.w * 0.5f + 0.5f) * W, y = (0.5f - c.y / c.w * 0.5f) * H;
            lo[0] = std::min(lo[0], x); lo[1] = std::min(lo[1], y);
            hi[0] = std::max(hi[0], x); hi[1] = std::max(hi[1], y);
        }
        if (!front) continue;
        const UINT X0 = UINT(std::clamp(std::floor(lo[0]), 0.0f, W)), Y0 = UINT(std::clamp(std::floor(lo[1]), 0.0f, H));
        const UINT X1 = UINT(std::clamp(std::ceil(hi[0]), 0.0f, W)), Y1 = UINT(std::clamp(std::ceil(hi[1]), 0.0f, H));
        if (X1 <= X0 || Y1 <= Y0) continue;
        ID3D11Device* dev = nullptr;
        ctx->GetDevice(&dev);
        const bool ok = dev && ready(dev, d.Format, X1 - X0, Y1 - Y0);
        if (dev) dev->Release();
        if (!ok) return;
        FxCb cb{};
        cb.w = X1 - X0; cb.h = Y1 - Y0; cb.x0 = X0; cb.y0 = Y0;
        cb.pic[0] = W; cb.pic[1] = H;
        for (int r = 0; r < 4; ++r) for (int c = 0; c < 4; ++c) cb.inv[r * 4 + c] = inv[c][r];
        for (int k = 0; k < 3; ++k) { cb.c[k] = rel[k]; cb.s[k] = side[k]; cb.a[k] = f.axis[k]; cb.n[k] = n[k]; }
        cb.c[3] = float(f.type); cb.s[3] = f.w; cb.a[3] = f.h; cb.n[3] = f.k;
        cb.t[0] = secs; cb.t[1] = 3.1f * float(f.type);
        const D3D11_BOX box{ X0, Y0, 0, X1, Y1, 1 };
        ctx->CopySubresourceRegion(g.src, 0, 0, 0, 0, eye, 0, &box);
        fx_call_orig<void>(m_update_sub_hook, 48, ctx, static_cast<ID3D11Resource*>(g.cb), 0u, static_cast<const D3D11_BOX*>(nullptr), static_cast<const void*>(&cb), 0u, 0u);
        ID3D11ComputeShader*       pcs  = nullptr;
        ID3D11ShaderResourceView * psrv = nullptr, *nsrv = nullptr;
        ID3D11UnorderedAccessView *puav = nullptr, *nuav = nullptr;
        ID3D11Buffer*              pcb  = nullptr;
        ctx->CSGetShader(&pcs, nullptr, nullptr);
        ctx->CSGetShaderResources(0, 1, &psrv);
        ctx->CSGetUnorderedAccessViews(0, 1, &puav);
        ctx->CSGetConstantBuffers(0, 1, &pcb);
        ctx->CSSetShader(g.cs, nullptr, 0);
        ctx->CSSetShaderResources(0, 1, &g.srv);
        ctx->CSSetUnorderedAccessViews(0, 1, &g.uav, nullptr);
        ctx->CSSetConstantBuffers(0, 1, &g.cb);
        ctx->Dispatch((cb.w + 7) / 8, (cb.h + 7) / 8, 1);
        ctx->CSSetShaderResources(0, 1, &nsrv);
        ctx->CSSetUnorderedAccessViews(0, 1, &nuav, nullptr);
        ctx->CSSetShader(pcs, nullptr, 0);
        ctx->CSSetShaderResources(0, 1, &psrv);
        ctx->CSSetUnorderedAccessViews(0, 1, &puav, nullptr);
        ctx->CSSetConstantBuffers(0, 1, &pcb);
        drop(pcs); drop(psrv); drop(puav); drop(pcb);
        const D3D11_BOX back{ 0, 0, 0, cb.w, cb.h, 1 };
        ctx->CopySubresourceRegion(eye, 0, X0, Y0, 0, g.dst, 0, &back);
        ++drawn;
    }
    static int said = 0;
    if (drawn && said++ % 900 == 0) spdlog::info("[ThrowFx] {} drawn, the first {:.2f} m away", drawn, glm::length(g_fx.front().pos - m_hist[0].cur_cam));
}
