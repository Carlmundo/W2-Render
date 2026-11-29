#include "motion_interp.h"
#include "config.h"
#include "renderer.h"
#include "w2_abi.h"
#include <windows.h>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

namespace W2Render {

namespace {

struct CameraState {
    int32_t x = 0;
    int32_t y = 0;
    int32_t z = 0;
    int32_t focal = 0;
};

struct LinePt {
    int32_t x = 0;
    int32_t y = 0;
    int32_t z = 0;
};

struct CapturedItem {
    int32_t type = -1;
    int32_t zFp = 0;
    int32_t idKey = 0;    // spriteId (type 4), color (type 0/6/7)
    int32_t frameFp = 0;  // animation frame (type 4)
    bool xFlip = false;   // horizontal flip bit (type 4)
    uintptr_t ptrKey = 0; // BitmapImage* (type 2)

    int32_t x = 0;
    int32_t y = 0;
    int32_t x2 = 0;       // type 0 fill3d x2
    int32_t y2 = 0;       // type 0 fill3d y2
    std::vector<LinePt> pts; // type 6 / type 7 polylines

    // Matched previous-tick state (precomputed once per 50 Hz tick)
    bool hasPrev = false;
    int32_t prevX = 0;
    int32_t prevY = 0;
    int32_t prevX2 = 0;
    int32_t prevY2 = 0;
    std::vector<LinePt> prevPts;
};

struct TickSnapshot {
    CameraState cam;
    std::vector<CapturedItem> items;
};

struct MatchCandidate {
    double distSq;
    int currIdx;
    int prevIdx;
};

struct SavedField {
    int32_t* ptr;
    int32_t origVal;
};

// Persistent interpolator state (render-thread only)
bool g_initialized = false;
bool g_qpcReady = false;
LARGE_INTEGER g_qpcFreq = {};
uint32_t g_lastTickMs = 0;
double g_lastTickQpc = 0.0;
double g_tickPeriodSec = 0.020; // Worms 2 fixed 50 Hz (20 ms) simulation tick

TickSnapshot g_prev;
TickSnapshot g_curr;
std::vector<SavedField> g_restoreBuf;
bool g_loggedOnce = false;

inline double ToPx(int32_t fp) {
    return static_cast<double>(fp) / 65536.0;
}

inline int32_t LerpFp(int32_t a, int32_t b, double t) {
    double da = static_cast<double>(a);
    double db = static_cast<double>(b);
    return static_cast<int32_t>(std::llround(da + (db - da) * t));
}

void CaptureCommand(void* cmd, CapturedItem& out) {
    out.type = W2::Field<int32_t>(cmd, 0);
    out.hasPrev = false;
    out.pts.clear();
    out.prevPts.clear();

    switch (out.type) {
        case 0: // fill3d (water fill rect)
            out.x = W2::Field<int32_t>(cmd, 0x0C);
            out.y = W2::Field<int32_t>(cmd, 0x10);
            out.x2 = W2::Field<int32_t>(cmd, 0x14);
            out.y2 = W2::Field<int32_t>(cmd, 0x18);
            out.zFp = W2::Field<int32_t>(cmd, 0x1C);
            out.idKey = W2::Field<int32_t>(cmd, 0x20);
            break;

        case 2: // bitmap3d (floating worm names, health tags, damage popups)
            out.x = W2::Field<int32_t>(cmd, 0x0C);
            out.y = W2::Field<int32_t>(cmd, 0x10);
            out.zFp = W2::Field<int32_t>(cmd, 0x14);
            out.ptrKey = reinterpret_cast<uintptr_t>(W2::Field<void*>(cmd, 0x1C));
            break;

        case 4: { // sprite3d (worms, projectiles, crates, mines, clouds, water waves, particles)
            out.x = W2::Field<int32_t>(cmd, 0x0C);
            out.y = W2::Field<int32_t>(cmd, 0x10);
            out.zFp = W2::Field<int32_t>(cmd, 0x14);
            int32_t idAndFlags = W2::Field<int32_t>(cmd, 0x1C);
            out.idKey = idAndFlags & 0xFFFF;
            out.xFlip = (idAndFlags & 0x40000) != 0;
            out.frameFp = W2::Field<int32_t>(cmd, 0x20);
            break;
        }

        case 6: { // line0 (3D polyline)
            int count = W2::Field<int32_t>(cmd, 0x08);
            out.idKey = W2::Field<int32_t>(cmd, 0x0C);
            if (count > 0 && count <= 256) {
                out.pts.resize(static_cast<size_t>(count));
                auto* raw = reinterpret_cast<const int32_t*>(static_cast<const uint8_t*>(cmd) + 0x10);
                for (int i = 0; i < count; ++i) {
                    out.pts[i] = { raw[i * 3 + 0], raw[i * 3 + 1], raw[i * 3 + 2] };
                }
                out.x = out.pts[0].x;
                out.y = out.pts[0].y;
                out.zFp = out.pts[0].z;
            }
            break;
        }

        case 7: { // line (outlined 3D polyline: ninja rope, bungee)
            int count = W2::Field<int32_t>(cmd, 0x08);
            out.idKey = W2::Field<int32_t>(cmd, 0x0C) ^ (W2::Field<int32_t>(cmd, 0x10) << 8);
            if (count > 0 && count <= 256) {
                out.pts.resize(static_cast<size_t>(count));
                auto* raw = reinterpret_cast<const int32_t*>(static_cast<const uint8_t*>(cmd) + 0x14);
                for (int i = 0; i < count; ++i) {
                    out.pts[i] = { raw[i * 3 + 0], raw[i * 3 + 1], raw[i * 3 + 2] };
                }
                out.x = out.pts[0].x;
                out.y = out.pts[0].y;
                out.zFp = out.pts[0].z;
            }
            break;
        }

        case 8: // gradient (sky)
            out.y = W2::Field<int32_t>(cmd, 0x08);
            out.zFp = W2::Field<int32_t>(cmd, 0x0C);
            break;

        case 9: // landscape
            out.x = W2::Field<int32_t>(cmd, 0x0C);
            out.y = W2::Field<int32_t>(cmd, 0x10);
            out.zFp = W2::Field<int32_t>(cmd, 0x14);
            break;

        default:
            break;
    }
}

void CaptureSnapshot(void* camera, void* const* worldCalls, int worldCount, TickSnapshot& out) {
    out.cam.x = W2::Field<int32_t>(camera, 0x00);
    out.cam.y = W2::Field<int32_t>(camera, 0x04);
    out.cam.z = W2::Field<int32_t>(camera, 0x08);
    out.cam.focal = W2::Field<int32_t>(camera, 0x0C);

    out.items.resize(static_cast<size_t>(worldCount));
    for (int i = 0; i < worldCount; ++i) {
        CaptureCommand(worldCalls[i], out.items[i]);
    }
}

void MatchSnapshots(const TickSnapshot& prev, TickSnapshot& curr) {
    const int nPrev = static_cast<int>(prev.items.size());
    const int nCurr = static_cast<int>(curr.items.size());
    if (nPrev == 0 || nCurr == 0) return;

    std::vector<uint8_t> usedPrev(static_cast<size_t>(nPrev), 0);
    std::vector<uint8_t> usedCurr(static_cast<size_t>(nCurr), 0);
    std::vector<MatchCandidate> cands;
    cands.reserve(static_cast<size_t>(nCurr) * 2);

    auto assignBest = [&](const std::vector<MatchCandidate>& list) {
        for (const MatchCandidate& c : list) {
            if (usedCurr[c.currIdx] || usedPrev[c.prevIdx]) continue;
            usedCurr[c.currIdx] = 1;
            usedPrev[c.prevIdx] = 1;
            CapturedItem& ci = curr.items[c.currIdx];
            const CapturedItem& pi = prev.items[c.prevIdx];
            ci.hasPrev = true;
            ci.prevX = pi.x;
            ci.prevY = pi.y;
            ci.prevX2 = pi.x2;
            ci.prevY2 = pi.y2;
            if (!pi.pts.empty() && pi.pts.size() == ci.pts.size()) {
                ci.prevPts = pi.pts;
            }
        }
    };

    // Pass 1: Strict identity match (same type, same z layer, same spriteId / BitmapImage* / color)
    // Max single-tick displacement: 48 px (covers fast bazooka/grenade/flying worms while rejecting teleports/wraps)
    constexpr double kMaxDist1Sq = 48.0 * 48.0;
    for (int ci = 0; ci < nCurr; ++ci) {
        const CapturedItem& c = curr.items[ci];
        if (c.type != 0 && c.type != 2 && c.type != 4 && c.type != 6 && c.type != 7) continue;

        for (int pi = 0; pi < nPrev; ++pi) {
            const CapturedItem& p = prev.items[pi];
            if (p.type != c.type) continue;

            if (c.type == 2) {
                // bitmap3d: exact BitmapImage* pointer + same z plane
                if (p.ptrKey != c.ptrKey || p.zFp != c.zFp) continue;
            } else if (c.type == 4) {
                // sprite3d: exact spriteId, same z plane, and same facing direction.
                // Skip interpolation on animation loop wrap-around (e.g. inchworm walk stride reset,
                // where x jumps forward on the exact tick frameFp wraps back to 0 to keep body continuous).
                if (p.idKey != c.idKey || p.zFp != c.zFp || p.xFlip != c.xFlip) continue;
                uint16_t prevPhase = static_cast<uint16_t>(p.frameFp);
                uint16_t currPhase = static_cast<uint16_t>(c.frameFp);
                if (static_cast<int>(currPhase) + 0x4000 < static_cast<int>(prevPhase)) continue;
            } else if (c.type == 0) {
                // fill3d: exact color + same z plane
                if (p.idKey != c.idKey || p.zFp != c.zFp) continue;
            } else {
                // polylines (type 6 / 7): exact point count & color
                if (p.idKey != c.idKey || p.pts.size() != c.pts.size() || c.pts.empty()) continue;
            }

            double distSq = 0.0;
            if (c.type == 6 || c.type == 7) {
                double maxPtSq = 0.0;
                double sumSq = 0.0;
                for (size_t k = 0; k < c.pts.size(); ++k) {
                    double dx = ToPx(c.pts[k].x - p.pts[k].x);
                    double dy = ToPx(c.pts[k].y - p.pts[k].y);
                    double d2 = dx * dx + dy * dy;
                    sumSq += d2;
                    if (d2 > maxPtSq) maxPtSq = d2;
                }
                if (maxPtSq > kMaxDist1Sq) continue;
                distSq = sumSq / static_cast<double>(c.pts.size());
            } else {
                double dx = ToPx(c.x - p.x);
                double dy = ToPx(c.y - p.y);
                distSq = dx * dx + dy * dy;
                if (distSq > kMaxDist1Sq) continue;
            }
            cands.push_back({ distSq, ci, pi });
        }
    }

    std::sort(cands.begin(), cands.end(), [](const MatchCandidate& a, const MatchCandidate& b) {
        return a.distSq < b.distSq;
    });
    assignBest(cands);
}

inline void PatchTemp(int32_t* ptr, int32_t newVal) {
    if (*ptr != newVal) {
        g_restoreBuf.push_back({ ptr, *ptr });
        *ptr = newVal;
    }
}

} // namespace

void ResetMotionInterpolator() {
    g_initialized = false;
    g_lastTickMs = 0;
    g_lastTickQpc = 0.0;
    g_prev.items.clear();
    g_curr.items.clear();
    g_restoreBuf.clear();
    GetRenderer().SetWorldSubpixelOffset(0.0f, 0.0f);
}

void RenderInterpolatedWorldScene(void* scene, void* display, void* camera,
                                  void* const* worldCalls, int worldCount,
                                  NativeSceneRenderFn nativeRender) {
    if (!GetConfig().motionInterpolation || !camera || worldCount <= 0) {
        GetRenderer().SetWorldSubpixelOffset(0.0f, 0.0f);
        nativeRender(scene, display, camera);
        return;
    }

    if (!g_qpcReady) {
        QueryPerformanceFrequency(&g_qpcFreq);
        g_qpcReady = true;
    }
    if (g_qpcFreq.QuadPart <= 0) {
        nativeRender(scene, display, camera);
        return;
    }

    LARGE_INTEGER nowLi = {};
    QueryPerformanceCounter(&nowLi);
    const double nowQpc = static_cast<double>(nowLi.QuadPart);
    const double freq = static_cast<double>(g_qpcFreq.QuadPart);

    // Read Worms 2's 50 Hz simulation clock ([game + 0x48]), updated exclusively when a 20 ms tick runs
    void* game = *W2::PtrAt<void*>(W2::VA_GLOBAL_GAME_PTR);
    const uint32_t tickMs = game ? W2::Field<uint32_t>(game, 0x48) : 0;

    if (!g_initialized) {
        g_initialized = true;
        g_lastTickMs = tickMs;
        g_lastTickQpc = nowQpc;
        CaptureSnapshot(camera, worldCalls, worldCount, g_curr);
        g_prev = g_curr;
        if (!g_loggedOnce) {
            g_loggedOnce = true;
            Log("MotionInterpolation active (50 Hz render-only interpolation, worldItems=%d)", worldCount);
        }
    } else if (tickMs != g_lastTickMs) {
        uint32_t dtMs = tickMs - g_lastTickMs;
        g_lastTickMs = tickMs;
        g_lastTickQpc = nowQpc;

        if (dtMs == 0 || dtMs > 60) {
            // Pause / stall / level transition: snap cleanly without streaking
            CaptureSnapshot(camera, worldCalls, worldCount, g_curr);
            g_prev = g_curr;
        } else {
            g_tickPeriodSec = std::clamp(static_cast<double>(dtMs) / 1000.0, 0.020, 0.040);
            g_prev = std::move(g_curr);
            CaptureSnapshot(camera, worldCalls, worldCount, g_curr);
            MatchSnapshots(g_prev, g_curr);

            // Detect instant camera cuts (turn switch / teleport) and snap camera cleanly
            double camDx = std::fabs(ToPx(g_curr.cam.x - g_prev.cam.x));
            double camDy = std::fabs(ToPx(g_curr.cam.y - g_prev.cam.y));
            if (camDx > 256.0 || camDy > 256.0) {
                g_prev.cam = g_curr.cam;
            }
        }
    }

    const double elapsedSec = (nowQpc - g_lastTickQpc) / freq;
    const double alpha = std::clamp(elapsedSec / g_tickPeriodSec, 0.0, 1.0);

    // Compute interpolated camera on a stack-local copy (never modifies Worms 2's camera struct)
    int32_t interpCam[4];
    int32_t camX = LerpFp(g_prev.cam.x, g_curr.cam.x, alpha);
    int32_t camY = LerpFp(g_prev.cam.y, g_curr.cam.y, alpha);
    int32_t camZ = LerpFp(g_prev.cam.z, g_curr.cam.z, alpha);
    interpCam[0] = camX;
    interpCam[1] = camY;
    interpCam[2] = camZ;
    interpCam[3] = g_curr.cam.focal;

    // GameScene::render rounds camera X/Y via ((c + 0x8000) & 0xFFFF0000).
    // Split out the sub-pixel camera remainder so camera pans stay smooth even at 1 px/tick.
    const int32_t camRoundX = (camX + 0x8000) & static_cast<int32_t>(0xFFFF0000u);
    const int32_t camRoundY = (camY + 0x8000) & static_cast<int32_t>(0xFFFF0000u);
    const int32_t camFracX = camX - camRoundX;
    const int32_t camFracY = camY - camRoundY;

    const bool usesOffscreen = GetRenderer().UsesWorldOffscreenTarget();
    if (usesOffscreen) {
        // Keep integer camera inside 1:1 World FBO/RT (zero sprite shimmer) and apply
        // sub-pixel camera shift cleanly during the 5-tap Catmull-Rom upscale pass.
        GetRenderer().SetWorldSubpixelOffset(
            static_cast<float>(camFracX) / 65536.0f,
            static_cast<float>(camFracY) / 65536.0f);
    } else {
        GetRenderer().SetWorldSubpixelOffset(0.0f, 0.0f);
    }

    const int32_t subShiftX = usesOffscreen ? 0 : camFracX;
    const int32_t subShiftY = usesOffscreen ? 0 : camFracY;

    // Temporarily write interpolated positions into world commands, then restore verbatim after nativeRender
    g_restoreBuf.clear();
    const bool listMatches = (worldCount == static_cast<int>(g_curr.items.size()));

    for (int i = 0; i < worldCount; ++i) {
        void* cmd = worldCalls[i];
        int32_t type = W2::Field<int32_t>(cmd, 0);

        const CapturedItem* ci = (listMatches && g_curr.items[i].type == type) ? &g_curr.items[i] : nullptr;

        switch (type) {
            case 0: { // fill3d
                int32_t x1 = W2::Field<int32_t>(cmd, 0x0C);
                int32_t y1 = W2::Field<int32_t>(cmd, 0x10);
                int32_t x2 = W2::Field<int32_t>(cmd, 0x14);
                int32_t y2 = W2::Field<int32_t>(cmd, 0x18);
                if (ci && ci->hasPrev && ci->x == x1 && ci->y == y1) {
                    x1 = LerpFp(ci->prevX, ci->x, alpha);
                    y1 = LerpFp(ci->prevY, ci->y, alpha);
                    x2 = LerpFp(ci->prevX2, ci->x2, alpha);
                    y2 = LerpFp(ci->prevY2, ci->y2, alpha);
                }
                PatchTemp(&W2::Field<int32_t>(cmd, 0x0C), x1 - subShiftX);
                PatchTemp(&W2::Field<int32_t>(cmd, 0x10), y1 - subShiftY);
                PatchTemp(&W2::Field<int32_t>(cmd, 0x14), x2 - subShiftX);
                PatchTemp(&W2::Field<int32_t>(cmd, 0x18), y2 - subShiftY);
                break;
            }

            case 2: // bitmap3d (floating worm names / health)
            case 4: { // sprite3d (worms, projectiles, crates, particles, clouds, water waves)
                int32_t x = W2::Field<int32_t>(cmd, 0x0C);
                int32_t y = W2::Field<int32_t>(cmd, 0x10);
                if (ci && ci->hasPrev && ci->x == x && ci->y == y) {
                    x = LerpFp(ci->prevX, ci->x, alpha);
                    y = LerpFp(ci->prevY, ci->y, alpha);
                }
                PatchTemp(&W2::Field<int32_t>(cmd, 0x0C), x - subShiftX);
                PatchTemp(&W2::Field<int32_t>(cmd, 0x10), y - subShiftY);
                break;
            }

            case 6:
            case 7: { // 3D polylines (ninja rope, bungee, laser)
                int count = W2::Field<int32_t>(cmd, 0x08);
                size_t baseOff = (type == 6) ? 0x10 : 0x14;
                if (count > 0 && count <= 256) {
                    auto* raw = reinterpret_cast<int32_t*>(static_cast<uint8_t*>(cmd) + baseOff);
                    bool canInterpPts = ci && ci->hasPrev &&
                                        ci->pts.size() == static_cast<size_t>(count) &&
                                        ci->prevPts.size() == static_cast<size_t>(count) &&
                                        raw[0] == ci->pts[0].x && raw[1] == ci->pts[0].y;
                    for (int k = 0; k < count; ++k) {
                        int32_t px = raw[k * 3 + 0];
                        int32_t py = raw[k * 3 + 1];
                        if (canInterpPts) {
                            px = LerpFp(ci->prevPts[k].x, ci->pts[k].x, alpha);
                            py = LerpFp(ci->prevPts[k].y, ci->pts[k].y, alpha);
                        }
                        PatchTemp(&raw[k * 3 + 0], px - subShiftX);
                        PatchTemp(&raw[k * 3 + 1], py - subShiftY);
                    }
                }
                break;
            }

            case 8: { // sky gradient
                if (subShiftY != 0) {
                    int32_t y = W2::Field<int32_t>(cmd, 0x08);
                    PatchTemp(&W2::Field<int32_t>(cmd, 0x08), y - subShiftY);
                }
                break;
            }

            case 9: { // landscape
                if (subShiftX != 0 || subShiftY != 0) {
                    int32_t x = W2::Field<int32_t>(cmd, 0x0C);
                    int32_t y = W2::Field<int32_t>(cmd, 0x10);
                    PatchTemp(&W2::Field<int32_t>(cmd, 0x0C), x - subShiftX);
                    PatchTemp(&W2::Field<int32_t>(cmd, 0x10), y - subShiftY);
                }
                break;
            }

            default:
                break;
        }
    }

    nativeRender(scene, display, interpCam);

    // Restore every modified field in GameScene verbatim
    for (size_t i = g_restoreBuf.size(); i > 0; --i) {
        const SavedField& sf = g_restoreBuf[i - 1];
        *sf.ptr = sf.origVal;
    }
    g_restoreBuf.clear();
}

} // namespace W2Render
