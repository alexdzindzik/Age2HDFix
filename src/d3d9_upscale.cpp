#include "d3d9_upscale.h"
#include "config.h"
#include "logger.h"
#include "memory.h"
#include "upscale_shaders.h"

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <d3d9.h>
#include <windows.h>

namespace Age2HDFix::D3D9Upscale {

namespace {

struct QuadVertex {
    float x;
    float y;
    float z;
    float rhw;
    float u;
    float v;
};

using PFN_OnLostDevice = void(__thiscall*)(void* renderer);
PFN_OnLostDevice Orig_OnLostDevice = nullptr;

bool g_hooksInstalled = false;
IDirect3DDevice9* g_activeDevice = nullptr;

IDirect3DTexture9* g_sceneTex = nullptr;
IDirect3DSurface9* g_sceneSurf = nullptr;
int g_texW = 0;
int g_texH = 0;

IDirect3DPixelShader9* g_sharpBilinearPS = nullptr;
IDirect3DPixelShader9* g_sharpCasPS = nullptr;
bool g_shadersAttempted = false;

bool g_filterInitialized = false;
UpscaleFilter g_activeFilter = UpscaleFilter::SharpCAS;

bool g_upscaleActive = false;
bool g_rtRedirected = false;

IDirect3DSurface9* g_savedBackBuffer = nullptr;
IDirect3DSurface9* g_savedDepthStencil = nullptr;

int g_frameVirtualW = 0;
int g_frameVirtualH = 0;
int g_frameVpLeft = 0;
int g_frameVpTop = 0;
int g_frameVpRight = 0;
int g_frameVpBottom = 0;

bool g_loggedFirstBlit = false;
bool g_loggedRtRedirect = false;
bool g_loggedRtError = false;
bool g_loggedDrawRedirect = false;
bool g_loggedBlitError = false;

void BuildQuad(QuadVertex* outVerts, float left, float top, float right, float bottom) {
    const float l = left - 0.5f;
    const float t = top - 0.5f;
    const float r = right - 0.5f;
    const float b = bottom - 0.5f;

    outVerts[0] = {l, t, 0.0f, 1.0f, 0.0f, 0.0f};
    outVerts[1] = {r, t, 0.0f, 1.0f, 1.0f, 0.0f};
    outVerts[2] = {l, b, 0.0f, 1.0f, 0.0f, 1.0f};
    outVerts[3] = {r, t, 0.0f, 1.0f, 1.0f, 0.0f};
    outVerts[4] = {r, b, 0.0f, 1.0f, 1.0f, 1.0f};
    outVerts[5] = {l, b, 0.0f, 1.0f, 0.0f, 1.0f};
}

void ReleaseSavedTargets() {
    if (g_savedDepthStencil) {
        g_savedDepthStencil->Release();
        g_savedDepthStencil = nullptr;
    }
    if (g_savedBackBuffer) {
        g_savedBackBuffer->Release();
        g_savedBackBuffer = nullptr;
    }
}

void ReleaseSceneTarget() {
    ReleaseSavedTargets();
    if (g_sceneSurf) {
        g_sceneSurf->Release();
        g_sceneSurf = nullptr;
    }
    if (g_sceneTex) {
        g_sceneTex->Release();
        g_sceneTex = nullptr;
    }
    g_texW = 0;
    g_texH = 0;
    g_rtRedirected = false;
    g_upscaleActive = false;
}

void ReleaseShaders() {
    if (g_sharpBilinearPS) {
        g_sharpBilinearPS->Release();
        g_sharpBilinearPS = nullptr;
    }
    if (g_sharpCasPS) {
        g_sharpCasPS->Release();
        g_sharpCasPS = nullptr;
    }
    g_shadersAttempted = false;
}

void EnsureShadersCreated(IDirect3DDevice9* dev) {
    if (g_shadersAttempted || !dev) {
        return;
    }
    g_shadersAttempted = true;

    HRESULT hr1 = dev->CreatePixelShader(
        reinterpret_cast<const DWORD*>(Shaders::kSharpBilinearPS),
        &g_sharpBilinearPS);
    if (FAILED(hr1)) {
        Logger::Warn("D3D9Upscale: CreatePixelShader(SharpBilinear) failed (0x%08lX).", hr1);
        g_sharpBilinearPS = nullptr;
    }

    HRESULT hr2 = dev->CreatePixelShader(
        reinterpret_cast<const DWORD*>(Shaders::kSharpCASPS),
        &g_sharpCasPS);
    if (FAILED(hr2)) {
        Logger::Warn("D3D9Upscale: CreatePixelShader(SharpCAS) failed (0x%08lX).", hr2);
        g_sharpCasPS = nullptr;
    }

    if (g_sharpBilinearPS && g_sharpCasPS) {
        Logger::Info("D3D9Upscale: ps_2_0 SharpBilinear and SharpCAS shaders created.");
    }
}

bool EnsureSceneTarget(IDirect3DDevice9* dev, int width, int height) {
    if (!dev || width <= 0 || height <= 0) {
        return false;
    }
    if (g_sceneTex && g_sceneSurf && g_texW == width && g_texH == height) {
        return true;
    }

    ReleaseSceneTarget();

    HRESULT hr = dev->CreateTexture(
        static_cast<UINT>(width),
        static_cast<UINT>(height),
        1,
        D3DUSAGE_RENDERTARGET,
        D3DFMT_A8R8G8B8,
        D3DPOOL_DEFAULT,
        &g_sceneTex,
        nullptr);
    if (FAILED(hr) || !g_sceneTex) {
        Logger::Warn("D3D9Upscale: CreateTexture(%dx%d, RENDERTARGET) failed (0x%08lX).", width, height, hr);
        g_sceneTex = nullptr;
        return false;
    }

    hr = g_sceneTex->GetSurfaceLevel(0, &g_sceneSurf);
    if (FAILED(hr) || !g_sceneSurf) {
        Logger::Warn("D3D9Upscale: GetSurfaceLevel(0) failed (0x%08lX).", hr);
        ReleaseSceneTarget();
        return false;
    }

    g_texW = width;
    g_texH = height;
    Logger::Info("D3D9Upscale: offscreen 1:1 target created (%dx%d).", width, height);
    return true;
}

void EnsureFilterInitialized() {
    if (!g_filterInitialized) {
        g_activeFilter = Config::Get().upscaleFilter;
        g_filterInitialized = true;
    }
}

void PerformSharpBlit(IDirect3DDevice9* dev) {
    if (!g_savedBackBuffer || !g_sceneTex) {
        return;
    }

    HRESULT hr = dev->SetRenderTarget(0, g_savedBackBuffer);
    if (FAILED(hr)) {
        if (!g_loggedBlitError) {
            g_loggedBlitError = true;
            Logger::Warn("D3D9Upscale: failed to restore backbuffer RT (0x%08lX).", hr);
        }
        if (g_savedDepthStencil) {
            dev->SetDepthStencilSurface(g_savedDepthStencil);
            g_savedDepthStencil->Release();
            g_savedDepthStencil = nullptr;
        }
        return;
    }

    if (g_savedDepthStencil) {
        dev->SetDepthStencilSurface(g_savedDepthStencil);
        g_savedDepthStencil->Release();
        g_savedDepthStencil = nullptr;
    }

    D3DSURFACE_DESC bbDesc{};
    if (FAILED(g_savedBackBuffer->GetDesc(&bbDesc))) {
        return;
    }

    D3DVIEWPORT9 fullVp{};
    fullVp.X = 0;
    fullVp.Y = 0;
    fullVp.Width = bbDesc.Width;
    fullVp.Height = bbDesc.Height;
    fullVp.MinZ = 0.0f;
    fullVp.MaxZ = 1.0f;
    dev->SetViewport(&fullVp);

    if (g_frameVpLeft > 0 || g_frameVpTop > 0 ||
        g_frameVpRight < static_cast<int>(bbDesc.Width) ||
        g_frameVpBottom < static_cast<int>(bbDesc.Height)) {
        dev->Clear(0, nullptr, D3DCLEAR_TARGET, D3DCOLOR_XRGB(0, 0, 0), 1.0f, 0);
    }

    IDirect3DBaseTexture9* prevTex0 = nullptr;
    IDirect3DPixelShader9* prevPS = nullptr;
    IDirect3DVertexShader9* prevVS = nullptr;
    IDirect3DVertexDeclaration9* prevDecl = nullptr;
    IDirect3DVertexBuffer9* prevVB = nullptr;
    UINT prevVbOffset = 0;
    UINT prevVbStride = 0;
    DWORD prevFvf = 0;

    DWORD prevAlphaBlend = 0;
    DWORD prevAlphaTest = 0;
    DWORD prevZEnable = 0;
    DWORD prevCull = 0;
    DWORD prevScissor = 0;
    DWORD prevSrgbWrite = 0;
    DWORD prevMag = 0;
    DWORD prevMin = 0;
    DWORD prevMip = 0;
    DWORD prevAddrU = 0;
    DWORD prevAddrV = 0;
    DWORD prevSrgbTex = 0;
    DWORD prevColorOp = 0;
    DWORD prevColorArg1 = 0;
    DWORD prevAlphaOp = 0;
    float prevC0[4] = {};
    float prevC1[4] = {};

    dev->GetTexture(0, &prevTex0);
    dev->GetPixelShader(&prevPS);
    dev->GetVertexShader(&prevVS);
    dev->GetVertexDeclaration(&prevDecl);
    dev->GetStreamSource(0, &prevVB, &prevVbOffset, &prevVbStride);
    dev->GetFVF(&prevFvf);

    dev->GetRenderState(D3DRS_ALPHABLENDENABLE, &prevAlphaBlend);
    dev->GetRenderState(D3DRS_ALPHATESTENABLE, &prevAlphaTest);
    dev->GetRenderState(D3DRS_ZENABLE, &prevZEnable);
    dev->GetRenderState(D3DRS_CULLMODE, &prevCull);
    dev->GetRenderState(D3DRS_SCISSORTESTENABLE, &prevScissor);
    dev->GetRenderState(D3DRS_SRGBWRITEENABLE, &prevSrgbWrite);

    dev->GetSamplerState(0, D3DSAMP_MAGFILTER, &prevMag);
    dev->GetSamplerState(0, D3DSAMP_MINFILTER, &prevMin);
    dev->GetSamplerState(0, D3DSAMP_MIPFILTER, &prevMip);
    dev->GetSamplerState(0, D3DSAMP_ADDRESSU, &prevAddrU);
    dev->GetSamplerState(0, D3DSAMP_ADDRESSV, &prevAddrV);
    dev->GetSamplerState(0, D3DSAMP_SRGBTEXTURE, &prevSrgbTex);

    dev->GetTextureStageState(0, D3DTSS_COLOROP, &prevColorOp);
    dev->GetTextureStageState(0, D3DTSS_COLORARG1, &prevColorArg1);
    dev->GetTextureStageState(0, D3DTSS_ALPHAOP, &prevAlphaOp);

    dev->GetPixelShaderConstantF(0, prevC0, 1);
    dev->GetPixelShaderConstantF(1, prevC1, 1);

    dev->SetVertexShader(nullptr);
    dev->SetFVF(D3DFVF_XYZRHW | D3DFVF_TEX1);

    dev->SetRenderState(D3DRS_ALPHABLENDENABLE, FALSE);
    dev->SetRenderState(D3DRS_ALPHATESTENABLE, FALSE);
    dev->SetRenderState(D3DRS_ZENABLE, D3DZB_FALSE);
    dev->SetRenderState(D3DRS_CULLMODE, D3DCULL_NONE);
    dev->SetRenderState(D3DRS_SCISSORTESTENABLE, FALSE);
    dev->SetRenderState(D3DRS_SRGBWRITEENABLE, FALSE);

    dev->SetTexture(0, g_sceneTex);
    dev->SetSamplerState(0, D3DSAMP_MIPFILTER, D3DTEXF_NONE);
    dev->SetSamplerState(0, D3DSAMP_ADDRESSU, D3DTADDRESS_CLAMP);
    dev->SetSamplerState(0, D3DSAMP_ADDRESSV, D3DTADDRESS_CLAMP);
    dev->SetSamplerState(0, D3DSAMP_SRGBTEXTURE, FALSE);

    UpscaleFilter effectiveFilter = g_activeFilter;
    if (effectiveFilter == UpscaleFilter::SharpCAS && !g_sharpCasPS) {
        effectiveFilter = g_sharpBilinearPS ? UpscaleFilter::SharpBilinear : UpscaleFilter::Point;
    } else if (effectiveFilter == UpscaleFilter::SharpBilinear && !g_sharpBilinearPS) {
        effectiveFilter = UpscaleFilter::Point;
    }

    const float texW = static_cast<float>(g_frameVirtualW);
    const float texH = static_cast<float>(g_frameVirtualH);
    const float vpW = static_cast<float>(g_frameVpRight - g_frameVpLeft);
    const float vpH = static_cast<float>(g_frameVpBottom - g_frameVpTop);
    const float scaleX = std::max(1.0f, vpW / texW);
    const float scaleY = std::max(1.0f, vpH / texH);

    if (effectiveFilter == UpscaleFilter::Point) {
        dev->SetSamplerState(0, D3DSAMP_MAGFILTER, D3DTEXF_POINT);
        dev->SetSamplerState(0, D3DSAMP_MINFILTER, D3DTEXF_POINT);
        dev->SetPixelShader(nullptr);
        dev->SetTextureStageState(0, D3DTSS_COLOROP, D3DTOP_SELECTARG1);
        dev->SetTextureStageState(0, D3DTSS_COLORARG1, D3DTA_TEXTURE);
        dev->SetTextureStageState(0, D3DTSS_ALPHAOP, D3DTOP_DISABLE);
    } else {
        dev->SetSamplerState(0, D3DSAMP_MAGFILTER, D3DTEXF_LINEAR);
        dev->SetSamplerState(0, D3DSAMP_MINFILTER, D3DTEXF_LINEAR);

        const float c0[4] = {texW, texH, 1.0f / texW, 1.0f / texH};
        const float c1[4] = {
            scaleX,
            scaleY,
            (effectiveFilter == UpscaleFilter::SharpCAS) ? Config::Get().sharpenStrength : 0.0f,
            0.0f
        };
        dev->SetPixelShaderConstantF(0, c0, 1);
        dev->SetPixelShaderConstantF(1, c1, 1);
        dev->SetPixelShader(
            (effectiveFilter == UpscaleFilter::SharpCAS) ? g_sharpCasPS : g_sharpBilinearPS);
    }

    QuadVertex vpQuad[6];
    BuildQuad(vpQuad,
              static_cast<float>(g_frameVpLeft),
              static_cast<float>(g_frameVpTop),
              static_cast<float>(g_frameVpRight),
              static_cast<float>(g_frameVpBottom));
    HRESULT blitHr = dev->DrawPrimitiveUP(D3DPT_TRIANGLELIST, 2, vpQuad, sizeof(QuadVertex));
    if (FAILED(blitHr) && !g_loggedBlitError) {
        g_loggedBlitError = true;
        Logger::Warn("D3D9Upscale: DrawPrimitiveUP blit failed (0x%08lX).", blitHr);
    }

    if (!g_loggedFirstBlit) {
        g_loggedFirstBlit = true;
        Logger::Info("D3D9Upscale: active (%dx%d -> [%d,%d,%d,%d], filter=%s, strength=%.2f).",
                     g_frameVirtualW, g_frameVirtualH,
                     g_frameVpLeft, g_frameVpTop, g_frameVpRight, g_frameVpBottom,
                     Config::FilterToString(effectiveFilter),
                     Config::Get().sharpenStrength);
    }

    dev->SetTexture(0, prevTex0);
    if (prevTex0) {
        prevTex0->Release();
    }
    dev->SetPixelShaderConstantF(0, prevC0, 1);
    dev->SetPixelShaderConstantF(1, prevC1, 1);
    dev->SetPixelShader(prevPS);
    if (prevPS) {
        prevPS->Release();
    }
    dev->SetVertexShader(prevVS);
    if (prevVS) {
        prevVS->Release();
    }
    if (prevDecl) {
        dev->SetVertexDeclaration(prevDecl);
        prevDecl->Release();
    } else if (prevFvf != 0) {
        dev->SetFVF(prevFvf);
    }
    if (prevVB) {
        dev->SetStreamSource(0, prevVB, prevVbOffset, prevVbStride);
        prevVB->Release();
    }

    dev->SetTextureStageState(0, D3DTSS_COLOROP, prevColorOp);
    dev->SetTextureStageState(0, D3DTSS_COLORARG1, prevColorArg1);
    dev->SetTextureStageState(0, D3DTSS_ALPHAOP, prevAlphaOp);

    dev->SetSamplerState(0, D3DSAMP_MAGFILTER, prevMag);
    dev->SetSamplerState(0, D3DSAMP_MINFILTER, prevMin);
    dev->SetSamplerState(0, D3DSAMP_MIPFILTER, prevMip);
    dev->SetSamplerState(0, D3DSAMP_ADDRESSU, prevAddrU);
    dev->SetSamplerState(0, D3DSAMP_ADDRESSV, prevAddrV);
    dev->SetSamplerState(0, D3DSAMP_SRGBTEXTURE, prevSrgbTex);

    dev->SetRenderState(D3DRS_ALPHABLENDENABLE, prevAlphaBlend);
    dev->SetRenderState(D3DRS_ALPHATESTENABLE, prevAlphaTest);
    dev->SetRenderState(D3DRS_ZENABLE, prevZEnable);
    dev->SetRenderState(D3DRS_CULLMODE, prevCull);
    dev->SetRenderState(D3DRS_SCISSORTESTENABLE, prevScissor);
    dev->SetRenderState(D3DRS_SRGBWRITEENABLE, prevSrgbWrite);
}

HRESULT __stdcall CallSite_SetRenderTarget(
    IDirect3DDevice9* dev,
    DWORD idx,
    IDirect3DSurface9* pRenderTarget
) {
    if (!dev) {
        return D3DERR_INVALIDCALL;
    }

    if (g_upscaleActive && idx == 0 && g_sceneSurf) {
        ReleaseSavedTargets();

        if (pRenderTarget) {
            g_savedBackBuffer = pRenderTarget;
            g_savedBackBuffer->AddRef();
        } else {
            if (FAILED(dev->GetRenderTarget(0, &g_savedBackBuffer)) || !g_savedBackBuffer) {
                dev->GetBackBuffer(0, 0, D3DBACKBUFFER_TYPE_MONO, &g_savedBackBuffer);
            }
        }

        if (!g_savedBackBuffer) {
            if (!g_loggedRtError) {
                g_loggedRtError = true;
                Logger::Warn("D3D9Upscale: failed to obtain backbuffer surface (pRT=0x%p).", pRenderTarget);
            }
            g_rtRedirected = false;
            g_upscaleActive = false;
            return dev->SetRenderTarget(idx, pRenderTarget);
        }

        if (SUCCEEDED(dev->GetDepthStencilSurface(&g_savedDepthStencil)) && g_savedDepthStencil) {
            dev->SetDepthStencilSurface(nullptr);
        } else {
            g_savedDepthStencil = nullptr;
        }

        HRESULT hr = dev->SetRenderTarget(0, g_sceneSurf);
        if (SUCCEEDED(hr)) {
            D3DVIEWPORT9 vp{};
            vp.X = 0;
            vp.Y = 0;
            vp.Width = static_cast<DWORD>(g_frameVirtualW);
            vp.Height = static_cast<DWORD>(g_frameVirtualH);
            vp.MinZ = 0.0f;
            vp.MaxZ = 1.0f;
            dev->SetViewport(&vp);
            g_rtRedirected = true;
            if (!g_loggedRtRedirect) {
                g_loggedRtRedirect = true;
                Logger::Info("D3D9Upscale: SetRenderTarget(0, pRT=0x%p) redirected to 1:1 target (savedBB=0x%p).",
                             pRenderTarget, g_savedBackBuffer);
            }
            return hr;
        }

        if (!g_loggedRtError) {
            g_loggedRtError = true;
            Logger::Warn("D3D9Upscale: SetRenderTarget(g_sceneSurf) failed (0x%08lX); falling back to backbuffer.", hr);
        }
        if (g_savedDepthStencil) {
            dev->SetDepthStencilSurface(g_savedDepthStencil);
        }
        ReleaseSavedTargets();
        g_rtRedirected = false;
        g_upscaleActive = false;
    }

    return dev->SetRenderTarget(idx, pRenderTarget);
}

HRESULT __stdcall CallSite_DrawPrimitive(
    IDirect3DDevice9* dev,
    D3DPRIMITIVETYPE type,
    UINT startVertex,
    UINT primCount
) {
    if (!dev) {
        return D3DERR_INVALIDCALL;
    }

    if (g_rtRedirected && type == D3DPT_TRIANGLELIST && startVertex == 0 && primCount == 2) {
        IDirect3DVertexBuffer9* prevVB = nullptr;
        UINT prevOffset = 0;
        UINT prevStride = 0;
        const bool hadVB = SUCCEEDED(dev->GetStreamSource(0, &prevVB, &prevOffset, &prevStride));

        QuadVertex virtualQuad[6];
        BuildQuad(virtualQuad,
                  0.0f,
                  0.0f,
                  static_cast<float>(g_frameVirtualW),
                  static_cast<float>(g_frameVirtualH));

        HRESULT hr = dev->DrawPrimitiveUP(D3DPT_TRIANGLELIST, 2, virtualQuad, sizeof(QuadVertex));
        if (!g_loggedDrawRedirect) {
            g_loggedDrawRedirect = true;
            Logger::Info("D3D9Upscale: DrawPrimitive(0, 2) redirected 1:1 (%dx%d) -> hr=0x%08lX.",
                         g_frameVirtualW, g_frameVirtualH, hr);
        }

        if (hadVB && prevVB) {
            dev->SetStreamSource(0, prevVB, prevOffset, prevStride);
            prevVB->Release();
        }
        return hr;
    }

    return dev->DrawPrimitive(type, startVertex, primCount);
}

HRESULT __stdcall CallSite_EndScene(IDirect3DDevice9* dev) {
    if (!dev) {
        return D3DERR_INVALIDCALL;
    }

    if (g_rtRedirected) {
        g_rtRedirected = false;
        g_upscaleActive = false;
        PerformSharpBlit(dev);
        ReleaseSavedTargets();
    }

    return dev->EndScene();
}

void __fastcall CallSite_OnLostDevice(void* renderer, void* /*edx*/) {
    Logger::Info("D3D9Upscale: OnLostDevice called; releasing D3DPOOL_DEFAULT upscale resources.");
    ReleaseSceneTarget();
    ReleaseShaders();
    if (Orig_OnLostDevice) {
        Orig_OnLostDevice(renderer);
    }
}

} // namespace

bool Install(HMODULE hostExe, const uint8_t* renderFrameAddr) {
    if (!hostExe || !renderFrameAddr) {
        return false;
    }

    uint8_t* textBase = nullptr;
    size_t textSize = 0;
    if (!Memory::GetModuleTextSection(hostExe, textBase, textSize)) {
        Logger::Error("D3D9Upscale: failed to locate .text section in host executable.");
        return false;
    }

    // Call Site 1: RenderFrame + 0x08F (SetRenderTarget)
    static constexpr uint8_t kSetRtBytes[] = {0xFF, 0x90, 0x94, 0x00, 0x00, 0x00};
    void* setRtSite = const_cast<uint8_t*>(renderFrameAddr + 0x08F);
    if (!Memory::PatchCallSite(setRtSite, sizeof(kSetRtBytes), kSetRtBytes,
                               reinterpret_cast<void*>(CallSite_SetRenderTarget))) {
        Logger::Error("D3D9Upscale: SetRenderTarget call site mismatch at 0x%p.", setRtSite);
        return false;
    }

    // Call Site 2: RenderFrame + 0x1C8 (DrawPrimitive in CombineTerrainSprite pass)
    static constexpr uint8_t kDrawPrimBytes[] = {0xFF, 0x91, 0x44, 0x01, 0x00, 0x00};
    void* drawPrimSite1 = const_cast<uint8_t*>(renderFrameAddr + 0x1C8);
    if (!Memory::PatchCallSite(drawPrimSite1, sizeof(kDrawPrimBytes), kDrawPrimBytes,
                               reinterpret_cast<void*>(CallSite_DrawPrimitive))) {
        Logger::Error("D3D9Upscale: RenderFrame DrawPrimitive call site mismatch at 0x%p.", drawPrimSite1);
        return false;
    }

    // Call Site 3: RenderFrame + 0x1F9 (EndScene)
    static constexpr uint8_t kEndSceneBytes[] = {0xFF, 0x91, 0xA8, 0x00, 0x00, 0x00};
    void* endSceneSite = const_cast<uint8_t*>(renderFrameAddr + 0x1F9);
    if (!Memory::PatchCallSite(endSceneSite, sizeof(kEndSceneBytes), kEndSceneBytes,
                               reinterpret_cast<void*>(CallSite_EndScene))) {
        Logger::Error("D3D9Upscale: EndScene call site mismatch at 0x%p.", endSceneSite);
        return false;
    }

    // Call Site 4: DrawUIOverlay + 0x0BE (DrawPrimitive in UIOverlay pass)
    static constexpr uint8_t kDrawUIOverlaySig[] = {
        0x55, 0x8B, 0xEC, 0x83, 0xEC, 0x08, 0xA1, 0x00,
        0x00, 0x00, 0x00, 0x33, 0xC5, 0x89, 0x45, 0xFC,
        0x53, 0x8B, 0xD9, 0x56, 0x57, 0x8B, 0x43, 0x18,
        0x8B, 0xB3, 0x4C, 0x02, 0x00, 0x00
    };
    static constexpr char kDrawUIOverlayMask[] = "xxxxxxx????xxxxxxxxxxxxxxxxxxx";
    const uint8_t* drawUiOverlayAddr = Memory::FindPattern(textBase, textSize, kDrawUIOverlaySig, kDrawUIOverlayMask);
    if (!drawUiOverlayAddr) {
        Logger::Error("D3D9Upscale: DrawUIOverlay AoB signature not found.");
        return false;
    }
    void* drawPrimSite2 = const_cast<uint8_t*>(drawUiOverlayAddr + 0x0BE);
    if (!Memory::PatchCallSite(drawPrimSite2, sizeof(kDrawPrimBytes), kDrawPrimBytes,
                               reinterpret_cast<void*>(CallSite_DrawPrimitive))) {
        Logger::Error("D3D9Upscale: DrawUIOverlay DrawPrimitive call site mismatch at 0x%p.", drawPrimSite2);
        return false;
    }

    // Call Site 5: ResetDevice + 0x004 (call OnLostDevice before dev->Reset)
    static constexpr uint8_t kResetDeviceSig[] = {
        0x56, 0x57, 0x8B, 0xF9, 0xE8, 0x00, 0x00, 0x00,
        0x00, 0x8B, 0x57, 0x48, 0x8D, 0x87, 0x04, 0x02,
        0x00, 0x00, 0x50, 0x52, 0x8B, 0x32, 0xFF, 0x56,
        0x40
    };
    static constexpr char kResetDeviceMask[] = "xxxx?????xxxxxxxxxxxxxxxx";
    const uint8_t* resetDeviceAddr = Memory::FindPattern(textBase, textSize, kResetDeviceSig, kResetDeviceMask);
    void* onLostSite = nullptr;
    if (resetDeviceAddr && resetDeviceAddr[4] == 0xE8) {
        onLostSite = const_cast<uint8_t*>(resetDeviceAddr + 4);
        uintptr_t origTarget = 0;
        if (Memory::PatchCallSite(onLostSite, 5, nullptr,
                                  reinterpret_cast<void*>(CallSite_OnLostDevice),
                                  &origTarget)) {
            Orig_OnLostDevice = reinterpret_cast<PFN_OnLostDevice>(origTarget);
        } else {
            Logger::Warn("D3D9Upscale: failed to patch OnLostDevice call site at 0x%p.", onLostSite);
            onLostSite = nullptr;
        }
    } else {
        Logger::Warn("D3D9Upscale: ResetDevice AoB signature not found; OnLostDevice hook skipped.");
    }

    g_hooksInstalled = true;
    Logger::Info("D3D9Upscale: call-site hooks installed (SetRT=0x%p, Draw1=0x%p, Draw2=0x%p, EndScene=0x%p, OnLost=0x%p).",
                 setRtSite, drawPrimSite1, drawPrimSite2, endSceneSite, onLostSite);
    return true;
}

void OnBeforeRenderFrame(void* renderer) {
    g_upscaleActive = false;
    g_rtRedirected = false;
    if (!g_hooksInstalled || !renderer) {
        return;
    }

    EnsureFilterInitialized();
    if (g_activeFilter == UpscaleFilter::Linear) {
        return;
    }

    auto* rb = static_cast<const uint8_t*>(renderer);
    auto* dev = *reinterpret_cast<IDirect3DDevice9* const*>(rb + 0x48);
    if (!dev) {
        return;
    }

    if (g_activeDevice && g_activeDevice != dev) {
        Logger::Info("D3D9Upscale: IDirect3DDevice9 changed (0x%p -> 0x%p); recreating upscale resources.",
                     g_activeDevice, dev);
        ReleaseSceneTarget();
        ReleaseShaders();
    }
    g_activeDevice = dev;

    const int virtualW = *reinterpret_cast<const int*>(rb + 0x50);
    const int virtualH = *reinterpret_cast<const int*>(rb + 0x54);
    const int vpLeft = *reinterpret_cast<const int*>(rb + 0x64);
    const int vpRight = *reinterpret_cast<const int*>(rb + 0x68);
    const int vpTop = *reinterpret_cast<const int*>(rb + 0x6C);
    const int vpBottom = *reinterpret_cast<const int*>(rb + 0x70);

    const int vpW = vpRight - vpLeft;
    const int vpH = vpBottom - vpTop;
    if (virtualW <= 0 || virtualH <= 0 || vpW <= 0 || vpH <= 0) {
        return;
    }
    if (virtualW >= vpW && virtualH >= vpH) {
        return;
    }

    if (g_activeFilter == UpscaleFilter::SharpCAS || g_activeFilter == UpscaleFilter::SharpBilinear) {
        EnsureShadersCreated(dev);
    }

    if (!EnsureSceneTarget(dev, virtualW, virtualH)) {
        return;
    }

    g_frameVirtualW = virtualW;
    g_frameVirtualH = virtualH;
    g_frameVpLeft = vpLeft;
    g_frameVpTop = vpTop;
    g_frameVpRight = vpRight;
    g_frameVpBottom = vpBottom;
    g_upscaleActive = true;
}

void OnAfterRenderFrame() {
    g_upscaleActive = false;
    g_rtRedirected = false;
    ReleaseSavedTargets();
}

UpscaleFilter CycleFilter() {
    EnsureFilterInitialized();
    switch (g_activeFilter) {
    case UpscaleFilter::SharpCAS:      g_activeFilter = UpscaleFilter::SharpBilinear; break;
    case UpscaleFilter::SharpBilinear: g_activeFilter = UpscaleFilter::Point; break;
    case UpscaleFilter::Point:         g_activeFilter = UpscaleFilter::Linear; break;
    case UpscaleFilter::Linear:        g_activeFilter = UpscaleFilter::SharpCAS; break;
    default:                           g_activeFilter = UpscaleFilter::SharpCAS; break;
    }
    g_loggedFirstBlit = false;
    return g_activeFilter;
}

UpscaleFilter GetActiveFilter() {
    EnsureFilterInitialized();
    return g_activeFilter;
}

void Shutdown() {
    ReleaseSceneTarget();
    ReleaseShaders();
    g_activeDevice = nullptr;
    g_hooksInstalled = false;
}

} // namespace Age2HDFix::D3D9Upscale
