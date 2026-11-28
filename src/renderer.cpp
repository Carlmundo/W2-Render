#include "renderer.h"
#include "gl_renderer.h"
#include "d3d9_renderer.h"
#include "config.h"
#include <cstring>

namespace W2Render {

namespace {

IRenderer* g_activeRenderer = nullptr;

IRenderer* DefaultRendererForConfig() {
    if (GetConfig().rendererApi == RendererAPI::OpenGL ||
        (GetConfig().rendererApi == RendererAPI::Auto && GetConfig().preferredBackend != GLBackendPref::Auto)) {
        return &GLRenderer::Instance();
    }
    return &D3D9Renderer::Instance();
}

} // namespace

IRenderer& GetRenderer() {
    if (!g_activeRenderer) {
        g_activeRenderer = DefaultRendererForConfig();
    }
    return *g_activeRenderer;
}

bool InitializeRenderer(HWND hwnd, int renderWidth, int renderHeight) {
    const RendererAPI pref = GetConfig().rendererApi;

    if (pref == RendererAPI::OpenGL ||
        (pref == RendererAPI::Auto && GetConfig().preferredBackend != GLBackendPref::Auto)) {
        g_activeRenderer = &GLRenderer::Instance();
        if (GLRenderer::Instance().Initialize(hwnd, renderWidth, renderHeight)) {
            return true;
        }
        Log("OpenGL initialization failed; falling back to Direct3D 9...");
        g_activeRenderer = &D3D9Renderer::Instance();
        return D3D9Renderer::Instance().Initialize(hwnd, renderWidth, renderHeight);
    }

    // Direct3D9 or Auto: prefer Direct3D 9 (9Ex on Vista+, 9 on XP), fall back to OpenGL (3.3 -> 2.0 -> 1.1)
    g_activeRenderer = &D3D9Renderer::Instance();
    if (D3D9Renderer::Instance().Initialize(hwnd, renderWidth, renderHeight)) {
        return true;
    }

    Log("Direct3D 9 initialization failed; falling back to OpenGL...");
    g_activeRenderer = &GLRenderer::Instance();
    return GLRenderer::Instance().Initialize(hwnd, renderWidth, renderHeight);
}

} // namespace W2Render
