#pragma once
#include <cstdint>

namespace W2Render {

using NativeSceneRenderFn = void (__thiscall*)(void* scene, void* display, void* camera);

// Sync-safe render-only 50 Hz -> high-FPS motion interpolation.
// Never mutates Worms 2 simulation state; all temporary draw-command adjustments
// are restored immediately after nativeRender returns.
void RenderInterpolatedWorldScene(void* scene, void* display, void* camera,
                                  void* const* worldCalls, int worldCount,
                                  NativeSceneRenderFn nativeRender, bool isCavern = false);

void ResetMotionInterpolator();

} // namespace W2Render
