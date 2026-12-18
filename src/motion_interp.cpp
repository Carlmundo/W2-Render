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
    uint32_t depth = 0;   // native draw order, separate from projection Z
    int32_t idKey = 0;    // spriteId (type 4), color (type 0/6/7)
    int32_t frameFp = 0;  // animation frame (type 4)
    uintptr_t imageKey = 0; // BitmapImage* (type 2) or native sprite ID and flags (type 4)

    int32_t x = 0;
    int32_t y = 0;
    int32_t x2 = 0;       // type 0 fill3d x2
    int32_t y2 = 0;       // type 0 fill3d y2
    uint32_t ptsOffset = 0;     // offset into TickSnapshot::linePts
    uint32_t prevPtsOffset = 0; // offset into g_prev.linePts when hasPrev
    uint16_t ptsCount = 0;      // type 6 / type 7 polyline point count
    uint16_t prevPtsCount = 0;
    uint8_t xFlip = 0;          // horizontal flip bit (type 4)
    uint8_t hasPrev = 0;

    // Matched previous-tick state (precomputed once per 50 Hz tick)
    int32_t prevX = 0;
    int32_t prevY = 0;
    int32_t prevX2 = 0;
    int32_t prevY2 = 0;
};

struct TickSnapshot {
    CameraState cam;
    bool hasScreenSpace = false;
    std::vector<CapturedItem> items;
    std::vector<LinePt> linePts;
};

struct MatchCandidate {
    uint32_t distSq;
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
constexpr uint32_t kTickMs = 20; // Worms 2 fixed 50 Hz simulation
uint32_t g_snapshotSpanMs = kTickMs;

TickSnapshot g_prev;
TickSnapshot g_curr;
std::vector<SavedField> g_restoreBuf;
std::vector<uint8_t> g_usedPrev;
std::vector<uint8_t> g_usedCurr;
std::vector<MatchCandidate> g_cands;
std::vector<int> g_gridHeads;
std::vector<uint16_t> g_bucketCounts;
std::vector<int> g_gridNext;
std::vector<int> g_crowdedCurr;
bool g_loggedOnce = false;

constexpr int kCellSizePx = 48;
constexpr int64_t kMaxDistFp = static_cast<int64_t>(kCellSizePx) * 65536;
constexpr uint32_t kMaxDistScaledSq = (kCellSizePx * 16) * (kCellSizePx * 16);
constexpr uint16_t kCrowdedBucketThreshold = 32;
constexpr int kMaxTopCandsPerItem = 4;
constexpr int kMaxCrowdedCenterProbes = 24;
constexpr int kMaxCrowdedNeighborProbes = 8;

inline int32_t RoundPixelFp(int32_t fp) {
    return static_cast<int32_t>((static_cast<uint32_t>(fp) + 0x8000u) & 0xFFFF0000u);
}

inline int32_t LerpFp(int32_t a, int32_t b, int32_t alphaFp) {
    const int64_t diff = static_cast<int64_t>(b) - static_cast<int64_t>(a);
    return static_cast<int32_t>(a + ((diff * alphaFp + 32768) >> 16));
}

// GameSceneCamera::confine corrects the rounded pixel, leaving up to half
// a pixel of residual motion even when tracking against a stationary wall.
int32_t PinCameraAxis(int32_t pos, int32_t minFp, int32_t maxFp, int viewportPx) {
    if (viewportPx <= 0 || maxFp <= minFp) return pos;
    const int32_t halfView = viewportPx * 0x8000;
    const int32_t low = minFp + halfView;
    const int32_t high = maxFp - halfView;
    if (low >= high) return minFp + (maxFp - minFp) / 2;
    if (pos < low + 0x8000) return low;
    if (pos >= high - 0x8000) return high;
    return pos;
}

inline int FloorDivCell(int32_t fp) {
    const int px = fp >> 16;
    return (px >= 0) ? (px / kCellSizePx) : -(((-px) + (kCellSizePx - 1)) / kCellSizePx);
}

bool IsMissile(const CapturedItem& item) {
    // Task_Missile draws at depth 0x50001 + 2 * index.
    return item.type == 4 && (item.depth & 0xFFFF0001u) == 0x50001;
}

bool IsWormSprite(const CapturedItem& item) {
    // Task_Worm draws its body at depth 0xB0000 + 4 * zOrder.
    return item.type == 4 && (item.depth & 0xFFFF0003u) == 0xB0000;
}

bool IsStrideAnchoredWorm(const CapturedItem& item) {
    // Walking (37..39) and blowtorch (115..117) pin cmd.x to a stride anchor
    // ([worm+0x1E4]) during each 0x10000 animation cycle and jump it forward
    // by one stride when the sprite wraps back to frame 0, while cmd.y tracks
    // the worm's continuous physics height. Interpolating cmd.x pulls frame 0
    // back to the previous anchor for one tick and causes a walking flicker.
    return IsWormSprite(item) && (item.idKey == 37 || item.idKey == 115);
}

void NormalizeSpriteKey(CapturedItem& item) {
    // These actors switch art during continuous movement. Group their matching
    // keys only. The native sprite, facing and animation frame are drawn as-is.
    if (IsMissile(item)) {
        if (item.idKey >= 462 && item.idKey <= 465) { // pigeon speed and direction
            item.idKey = 462;
            item.xFlip = 0;
        } else if (item.idKey == 467) {
            item.idKey = 466; // alternating Super Sheep flight sprites
        } else if (item.idKey == 477) {
            item.idKey = 476; // homing animation change
        }
    } else if (IsWormSprite(item)) {
        if (item.idKey >= 18 && item.idKey <= 20) item.idKey = 18;    // flying worm
        if (item.idKey >= 37 && item.idKey <= 39) item.idKey = 37;    // walking on slopes
        if (item.idKey >= 115 && item.idKey <= 117) item.idKey = 115; // blowtorch angles
    }
}

constexpr int kMaxRopePoints = 256 + 1; // 256 segments plus the worm endpoint

bool IsAttachedRope(const CapturedItem& item) {
    // The flying hook uses a separate two-point line on the same layer.
    return item.type == 7 && item.depth == 0xC0000 && item.ptsCount > 2;
}

int PreviousPoint(int k, int count, int prevCount) {
    // Rope points start at the anchor and are spaced every 8 px. The last
    // point is always the worm. New segments grow from its old position.
    return k == count - 1 ? prevCount - 1 : std::min(k, prevCount - 1);
}

inline uint32_t HashSpatialKey(const CapturedItem& item, int cellX, int cellY) {
    uint32_t h = static_cast<uint32_t>(item.type) * 0x9E3779B1u;
    if (item.type == 2) {
        h ^= static_cast<uint32_t>(item.imageKey) * 0x85EBCA77u;
        h ^= static_cast<uint32_t>(item.zFp) * 0xC2B2AE3Du;
    } else if (item.type == 4) {
        h ^= static_cast<uint32_t>(item.idKey) * 0x85EBCA77u;
        h ^= static_cast<uint32_t>(item.zFp) * 0xC2B2AE3Du;
        h ^= static_cast<uint32_t>(item.xFlip) * 0x27D4EB2Fu;
    } else if (item.type == 0) {
        h ^= static_cast<uint32_t>(item.idKey) * 0x85EBCA77u;
        h ^= static_cast<uint32_t>(item.zFp) * 0xC2B2AE3Du;
        h ^= item.depth;
    } else {
        h ^= static_cast<uint32_t>(item.idKey) * 0x85EBCA77u;
        if (!IsAttachedRope(item)) h ^= static_cast<uint32_t>(item.ptsCount) * 0xC2B2AE3Du;
    }
    h ^= static_cast<uint32_t>(cellX) * 0x165667B1u;
    h ^= static_cast<uint32_t>(cellY) * 0xD3A2646Cu;
    h ^= h >> 16;
    h *= 0x7FEB352Du;
    h ^= h >> 15;
    return h;
}

inline bool ItemsCompatible(const CapturedItem& c, const CapturedItem& p) {
    if (p.type != c.type) return false;
    if (c.type == 2) {
        return p.imageKey == c.imageKey && p.zFp == c.zFp;
    }
    if (c.type == 4) {
        if (p.idKey != c.idKey || p.zFp != c.zFp || p.xFlip != c.xFlip) return false;
        // Each wave layer and piece of wind-blown debris has a fixed draw slot.
        if (c.idKey == 1 || c.idKey == 6) return p.depth == c.depth;
        // Projectile headings and crate animations wrap in the low 16 bits.
        if (p.depth == c.depth && (IsMissile(c) || (c.depth & 0xFFFF0001u) == 0x90001)) return true;
        // Other looping animations (e.g. aircraft) advance a full 16.16 counter.
        // Reject actual restarts, not the transition from 0xC000 to 0x10000.
        return static_cast<int64_t>(c.frameFp) + 0x4000 >= p.frameFp;
    }
    if (c.type == 0) {
        return p.idKey == c.idKey && p.zFp == c.zFp && p.depth == c.depth;
    }
    if (p.idKey != c.idKey || !c.ptsCount || !p.ptsCount) return false;
    if (IsAttachedRope(c) || IsAttachedRope(p)) {
        return IsAttachedRope(c) && IsAttachedRope(p) && c.x == p.x && c.y == p.y && c.zFp == p.zFp;
    }
    return p.ptsCount == c.ptsCount;
}

inline bool PointDistSq(int32_t x, int32_t y, int32_t prevX, int32_t prevY, uint32_t& distSq) {
    const int64_t dxFp = static_cast<int64_t>(x) - prevX;
    if (dxFp < -kMaxDistFp || dxFp > kMaxDistFp) return false;
    const int64_t dyFp = static_cast<int64_t>(y) - prevY;
    if (dyFp < -kMaxDistFp || dyFp > kMaxDistFp) return false;
    const int32_t dx = static_cast<int32_t>(dxFp >> 12);
    const int32_t dy = static_cast<int32_t>(dyFp >> 12);
    distSq = static_cast<uint32_t>(dx * dx + dy * dy);
    return distSq <= kMaxDistScaledSq;
}

inline bool ComputeMatchDistSq(const TickSnapshot& prev, const TickSnapshot& curr,
                               const CapturedItem& c, const CapturedItem& p,
                               uint32_t& outDistSq) {
    if (c.type == 6 || c.type == 7) {
        uint64_t sumSq = 0;
        const LinePt* cPts = curr.linePts.data() + c.ptsOffset;
        const LinePt* pPts = prev.linePts.data() + p.ptsOffset;
        for (uint16_t k = 0; k < c.ptsCount; ++k) {
            const LinePt& old = pPts[PreviousPoint(k, c.ptsCount, p.ptsCount)];
            uint32_t d2;
            if (!PointDistSq(cPts[k].x, cPts[k].y, old.x, old.y, d2)) return false;
            sumSq += d2;
        }
        outDistSq = static_cast<uint32_t>(sumSq / c.ptsCount);
        return true;
    }

    if (!PointDistSq(c.x, c.y, p.x, p.y, outDistSq)) return false;
    if (c.type == 0) {
        uint32_t second;
        if (!PointDistSq(c.x2, c.y2, p.x2, p.y2, second)) return false;
        outDistSq = (outDistSq + second) / 2;
    }
    return true;
}

void CaptureCommand(void* cmd, CapturedItem& out, std::vector<LinePt>& linePts) {
    out.type = W2::Field<int32_t>(cmd, 0);
    out.zFp = 0;
    out.depth = W2::Field<uint32_t>(cmd, 0x04);
    out.idKey = 0;
    out.frameFp = 0;
    out.imageKey = 0;
    out.x = 0;
    out.y = 0;
    out.x2 = 0;
    out.y2 = 0;
    out.ptsOffset = 0;
    out.prevPtsOffset = 0;
    out.ptsCount = 0;
    out.prevPtsCount = 0;
    out.xFlip = 0;
    out.hasPrev = 0;

    switch (out.type) {
        case 0: // fill3d (water fill rect)
            out.x = W2::Field<int32_t>(cmd, 0x0C);
            out.y = W2::Field<int32_t>(cmd, 0x10);
            out.x2 = W2::Field<int32_t>(cmd, 0x14);
            out.y2 = W2::Field<int32_t>(cmd, 0x18);
            out.zFp = W2::Field<int32_t>(cmd, 0x1C);
            out.idKey = W2::Field<int32_t>(cmd, 0x08);
            break;

        case 2: // bitmap3d (floating worm names, health tags, damage popups)
            out.x = W2::Field<int32_t>(cmd, 0x0C);
            out.y = W2::Field<int32_t>(cmd, 0x10);
            out.zFp = W2::Field<int32_t>(cmd, 0x14);
            out.imageKey = W2::Field<uintptr_t>(cmd, 0x1C);
            break;

        case 4: { // sprite3d (worms, projectiles, crates, mines, clouds, water waves, particles)
            out.x = W2::Field<int32_t>(cmd, 0x0C);
            out.y = W2::Field<int32_t>(cmd, 0x10);
            out.zFp = W2::Field<int32_t>(cmd, 0x14);
            out.imageKey = W2::Field<uint32_t>(cmd, 0x1C);
            out.idKey = out.imageKey & 0xFFFF;
            out.xFlip = (out.imageKey & 0x40000) != 0 ? 1 : 0;
            out.frameFp = W2::Field<int32_t>(cmd, 0x20);
            NormalizeSpriteKey(out);
            break;
        }

        case 6:   // line0 (3D polyline)
        case 7: { // line (outlined 3D polyline: ninja rope, bungee)
            int count = W2::Field<int32_t>(cmd, 0x08);
            out.idKey = W2::Field<int32_t>(cmd, 0x0C);
            if (out.type == 7) out.idKey ^= W2::Field<int32_t>(cmd, 0x10) << 8;
            if (count > 0 && count <= (out.type == 7 ? kMaxRopePoints : 256)) {
                out.ptsOffset = static_cast<uint32_t>(linePts.size());
                out.ptsCount = static_cast<uint16_t>(count);
                const size_t baseOff = out.type == 6 ? 0x10 : 0x14;
                auto* raw = reinterpret_cast<const int32_t*>(static_cast<const uint8_t*>(cmd) + baseOff);
                for (int i = 0; i < count; ++i) {
                    linePts.push_back({ raw[i * 3 + 0], raw[i * 3 + 1], raw[i * 3 + 2] });
                }
                out.x = linePts[out.ptsOffset].x;
                out.y = linePts[out.ptsOffset].y;
                out.zFp = linePts[out.ptsOffset].z;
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

void CaptureCommands(void* const* worldCalls, int worldCount, TickSnapshot& out) {
    out.hasScreenSpace = false;
    out.linePts.clear();
    out.items.resize(static_cast<size_t>(worldCount));
    for (int i = 0; i < worldCount; ++i) {
        CaptureCommand(worldCalls[i], out.items[i], out.linePts);
        const int type = out.items[i].type;
        if (type == 1 || type == 3 || type == 5) out.hasScreenSpace = true;
    }
}

void CaptureSnapshot(void* camera, void* const* worldCalls, int worldCount, TickSnapshot& out) {
    out.cam.x = W2::Field<int32_t>(camera, 0x00);
    out.cam.y = W2::Field<int32_t>(camera, 0x04);
    out.cam.z = W2::Field<int32_t>(camera, 0x08);
    out.cam.focal = W2::Field<int32_t>(camera, 0x0C);
    CaptureCommands(worldCalls, worldCount, out);
}

bool SameDrawOrder(void* const* calls, int count, const TickSnapshot& snapshot) {
    if (static_cast<size_t>(count) != snapshot.items.size()) return false;
    for (int i = 0; i < count; ++i) {
        const auto& item = snapshot.items[i];
        if (item.type != W2::Field<int32_t>(calls[i], 0) ||
            item.depth != W2::Field<uint32_t>(calls[i], 0x04)) return false;
        if ((item.type == 2 || item.type == 4) && item.imageKey != W2::Field<uintptr_t>(calls[i], 0x1C)) {
            return false;
        }
    }
    return true;
}

inline void AssignMatch(const TickSnapshot& prev, TickSnapshot& curr, int ciIdx, int piIdx) {
    CapturedItem& ci = curr.items[ciIdx];
    const CapturedItem& pi = prev.items[piIdx];
    ci.hasPrev = 1;
    ci.prevX = IsStrideAnchoredWorm(ci) ? ci.x : pi.x;
    ci.prevY = pi.y;
    ci.prevX2 = pi.x2;
    ci.prevY2 = pi.y2;
    ci.prevPtsOffset = pi.ptsOffset;
    ci.prevPtsCount = pi.ptsCount;
}

bool IsProjectileTrail(const CapturedItem& item) {
    // On the shared animation layer, sprites 628-633 are the five exhausts and the feather.
    return item.type == 4 && item.depth == 0x60000 && item.idKey >= 628 && item.idKey <= 633;
}

void MatchSnapshots(const TickSnapshot& prev, TickSnapshot& curr) {
    const int nPrev = static_cast<int>(prev.items.size());
    const int nCurr = static_cast<int>(curr.items.size());
    if (nPrev == 0 || nCurr == 0) return;

    g_usedPrev.assign(static_cast<size_t>(nPrev), 0);
    g_usedCurr.assign(static_cast<size_t>(nCurr), 0);
    g_cands.clear();
    g_crowdedCurr.clear();

    // Build flat spatial hash table over previous-tick items (cell size = 48 px = max match radius).
    size_t tableSize = 1024;
    const size_t minTable = static_cast<size_t>(nPrev) * 2;
    while (tableSize < minTable && tableSize < (1u << 20)) {
        tableSize <<= 1;
    }
    const uint32_t tableMask = static_cast<uint32_t>(tableSize - 1);

    g_gridHeads.assign(tableSize, -1);
    g_bucketCounts.assign(tableSize, 0);
    g_gridNext.resize(static_cast<size_t>(nPrev));

    for (int pi = 0; pi < nPrev; ++pi) {
        const CapturedItem& p = prev.items[pi];
        if (p.type != 0 && p.type != 2 && p.type != 4 && p.type != 6 && p.type != 7) continue;
        if ((p.type == 6 || p.type == 7) && p.ptsCount == 0) continue;
        const int cx = FloorDivCell(p.x);
        const int cy = FloorDivCell(p.y);
        const uint32_t h = HashSpatialKey(p, cx, cy) & tableMask;
        g_gridNext[pi] = g_gridHeads[h];
        g_gridHeads[h] = pi;
        if (g_bucketCounts[h] < 0xFFFFu) {
            ++g_bucketCounts[h];
        }
    }

    // Center cell first, then the 8 surrounding cells (guaranteed to cover all pairs within 48 px).
    static constexpr int kCellOffsets[9][2] = {
        {  0,  0 }, { -1,  0 }, {  1,  0 }, {  0, -1 }, {  0,  1 },
        { -1, -1 }, {  1, -1 }, { -1,  1 }, {  1,  1 }
    };

    // Task_Animations holds at most 64 effects, including multiple puffs per projectile.
    constexpr int kMaxAnimations = 64;
    int trailCandidates[kMaxAnimations];
    int trailCount = 0;

    // Pass 1: Exact top-K candidate collection for normal-density buckets; defer crowded
    // particle bursts (e.g. 255-cluster explosions) to Pass 3 to prevent O(K^2) blowups.
    for (int ci = 0; ci < nCurr; ++ci) {
        const CapturedItem& c = curr.items[ci];
        if (c.type != 0 && c.type != 2 && c.type != 4 && c.type != 6 && c.type != 7) continue;
        if ((c.type == 6 || c.type == 7) && c.ptsCount == 0) continue;

        // A frame-zero exhaust or feather is new. Don't let it take an older
        // puff's match, but keep it in the snapshot for the next tick.
        if (IsProjectileTrail(c) && c.frameFp == 0) {
            if (trailCount < kMaxAnimations) trailCandidates[trailCount++] = ci;
            continue;
        }

        const int cx = FloorDivCell(c.x);
        const int cy = FloorDivCell(c.y);

        bool crowded = false;
        uint32_t cellHashes[9];
        for (int n = 0; n < 9; ++n) {
            const uint32_t h = HashSpatialKey(c, cx + kCellOffsets[n][0], cy + kCellOffsets[n][1]) & tableMask;
            cellHashes[n] = h;
            if (g_bucketCounts[h] > kCrowdedBucketThreshold) {
                crowded = true;
            }
        }
        if (crowded) {
            g_crowdedCurr.push_back(ci);
            continue;
        }

        MatchCandidate top[kMaxTopCandsPerItem];
        int topCount = 0;
        uint32_t worstTopDist = UINT32_MAX;
        int worstTopIdx = 0;

        for (int n = 0; n < 9; ++n) {
            for (int pi = g_gridHeads[cellHashes[n]]; pi != -1; pi = g_gridNext[pi]) {
                const CapturedItem& p = prev.items[pi];
                if (!ItemsCompatible(c, p)) continue;
                uint32_t distSq = 0;
                if (!ComputeMatchDistSq(prev, curr, c, p, distSq)) continue;

                if (topCount < kMaxTopCandsPerItem) {
                    top[topCount++] = { distSq, ci, pi };
                    if (topCount == kMaxTopCandsPerItem) {
                        worstTopDist = top[0].distSq;
                        worstTopIdx = 0;
                        for (int k = 1; k < kMaxTopCandsPerItem; ++k) {
                            if (top[k].distSq > worstTopDist) {
                                worstTopDist = top[k].distSq;
                                worstTopIdx = k;
                            }
                        }
                    }
                } else if (distSq < worstTopDist) {
                    top[worstTopIdx] = { distSq, ci, pi };
                    worstTopDist = top[0].distSq;
                    worstTopIdx = 0;
                    for (int k = 1; k < kMaxTopCandsPerItem; ++k) {
                        if (top[k].distSq > worstTopDist) {
                            worstTopDist = top[k].distSq;
                            worstTopIdx = k;
                        }
                    }
                }
            }
        }

        for (int k = 0; k < topCount; ++k) {
            g_cands.push_back(top[k]);
        }
    }

    // Pass 2: Global nearest-first greedy assignment for normal-density items.
    std::sort(g_cands.begin(), g_cands.end(), [](const MatchCandidate& a, const MatchCandidate& b) {
        return a.distSq < b.distSq;
    });
    for (const MatchCandidate& mc : g_cands) {
        if (g_usedCurr[mc.currIdx] || g_usedPrev[mc.prevIdx]) continue;
        g_usedCurr[mc.currIdx] = 1;
        g_usedPrev[mc.prevIdx] = 1;
        AssignMatch(prev, curr, mc.currIdx, mc.prevIdx);
    }

    // Pass 3: Bounded O(N) greedy assignment with O(1) lazy bucket unlinking for crowded cells.
    for (int ci : g_crowdedCurr) {
        if (g_usedCurr[ci]) continue;
        const CapturedItem& c = curr.items[ci];
        const int cx = FloorDivCell(c.x);
        const int cy = FloorDivCell(c.y);

        int bestPi = -1;
        int* bestPrevLink = nullptr;
        uint32_t bestDistSq = UINT32_MAX;

        for (int n = 0; n < 9; ++n) {
            const uint32_t h = HashSpatialKey(c, cx + kCellOffsets[n][0], cy + kCellOffsets[n][1]) & tableMask;
            const int maxProbes = (n == 0) ? kMaxCrowdedCenterProbes : kMaxCrowdedNeighborProbes;
            int probes = 0;
            int* link = &g_gridHeads[h];
            while (*link != -1 && probes < maxProbes) {
                const int pi = *link;
                if (g_usedPrev[pi]) {
                    *link = g_gridNext[pi];
                    continue;
                }
                ++probes;
                const CapturedItem& p = prev.items[pi];
                uint32_t distSq = 0;
                if (ItemsCompatible(c, p) && ComputeMatchDistSq(prev, curr, c, p, distSq)) {
                    if (distSq < bestDistSq) {
                        bestDistSq = distSq;
                        bestPi = pi;
                        bestPrevLink = link;
                        if (distSq == 0) break;
                    }
                }
                link = &g_gridNext[pi];
            }
            if (bestDistSq <= 16u * 16u) {
                // Within 1 pixel: no need to probe neighboring cells.
                break;
            }
        }

        if (bestPi >= 0) {
            g_usedCurr[ci] = 1;
            g_usedPrev[bestPi] = 1;
            if (bestPrevLink && *bestPrevLink == bestPi) {
                *bestPrevLink = g_gridNext[bestPi];
            }
            AssignMatch(prev, curr, ci, bestPi);
        }
    }

    // Only the newest tick's puffs need to follow their emitter, even after
    // missed renders. Older particles have already been left behind.
    for (int i = 0; i < trailCount; ++i) {
        CapturedItem& trail = curr.items[trailCandidates[i]];
        for (const CapturedItem& missile : curr.items) {
            if (!IsMissile(missile) || !missile.hasPrev || missile.zFp != trail.zFp ||
                missile.x != trail.x || missile.y != trail.y) continue;
            trail.prevX = missile.prevX;
            trail.prevY = missile.prevY;
            trail.hasPrev = 1;
            break;
        }
    }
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
    g_snapshotSpanMs = kTickMs;
    g_prev.items.clear();
    g_prev.linePts.clear();
    g_curr.items.clear();
    g_curr.linePts.clear();
    g_restoreBuf.clear();
    g_usedPrev.clear();
    g_usedCurr.clear();
    g_cands.clear();
    g_gridHeads.clear();
    g_bucketCounts.clear();
    g_gridNext.clear();
    g_crowdedCurr.clear();
    GetRenderer().SetWorldSubpixelOffset(0.0f, 0.0f);
}

void RenderInterpolatedWorldScene(void* scene, void* display, void* camera,
                                  void* const* worldCalls, int worldCount,
                                  NativeSceneRenderFn nativeRender, bool isCavern) {
    if (!GetConfig().smoothMotion || !camera || worldCount <= 0) {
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
            Log("SmoothMotion active (50 Hz render-only interpolation, worldItems=%d)", worldCount);
        }
    } else if (tickMs != g_lastTickMs) {
        const uint32_t dtMs = tickMs - g_lastTickMs;
        g_lastTickMs = tickMs;

        if (dtMs > 3 * kTickMs || dtMs % kTickMs != 0) {
            // Pause / stall / level transition: snap cleanly without streaking
            g_lastTickQpc = nowQpc;
            g_snapshotSpanMs = kTickMs;
            CaptureSnapshot(camera, worldCalls, worldCount, g_curr);
            g_prev = g_curr;
        } else {
            // A render can arrive partway through a simulation tick. Advance
            // the tick boundary on the game clock, preserving that remainder.
            g_snapshotSpanMs = dtMs;
            g_lastTickQpc += dtMs * freq / 1000.0;
            if (nowQpc < g_lastTickQpc || nowQpc - g_lastTickQpc >= kTickMs * freq / 1000.0) {
                g_lastTickQpc = nowQpc;
            }
            std::swap(g_prev, g_curr);
            CaptureSnapshot(camera, worldCalls, worldCount, g_curr);
            MatchSnapshots(g_prev, g_curr);

            // Detect instant camera cuts (turn switch / teleport) and snap camera cleanly
            const int64_t camDx = static_cast<int64_t>(g_curr.cam.x) - g_prev.cam.x;
            const int64_t camDy = static_cast<int64_t>(g_curr.cam.y) - g_prev.cam.y;
            if (std::abs(camDx) > 256 * 65536 || std::abs(camDy) > 256 * 65536) {
                g_prev.cam = g_curr.cam;
            }
        }
    } else if (!SameDrawOrder(worldCalls, worldCount, g_curr)) {
        // UI and other render-only commands can appear between simulation
        // ticks. Rematch the live queue without advancing the camera or clock.
        CaptureCommands(worldCalls, worldCount, g_curr);
        MatchSnapshots(g_prev, g_curr);
    }

    // Stay one tick behind simulation even if two or three ticks elapsed
    // between rendered frames. Never extrapolate past the current snapshot.
    const double elapsedMs = (nowQpc - g_lastTickQpc) * 1000.0 / freq;
    const double alpha = std::clamp(1.0 + (elapsedMs - kTickMs) / g_snapshotSpanMs, 0.0, 1.0);
    const int32_t alphaFp = static_cast<int32_t>(std::lround(alpha * 65536.0));

    // Compute interpolated camera on a stack-local copy (never modifies Worms 2's camera struct)
    int32_t interpCam[4];
    CameraState prev = g_prev.cam;
    CameraState curr = g_curr.cam;
    // Closing chat expands the viewport and moves the display focus immediately.
    // Confine both endpoints to the live height on every map so the old camera
    // can't pull the world past the bottom edge between ticks.
    void* global = game ? W2::Field<void*>(game, W2::OFF_GAME_GLOBAL) : nullptr;
    if (global && prev.z == 0 && curr.z == 0) {
        for (CameraState* cam : { &prev, &curr }) {
            if (isCavern) {
                cam->x = PinCameraAxis(cam->x, W2::Field<int32_t>(global, W2::OFF_MIN_X_FP),
                                       W2::Field<int32_t>(global, W2::OFF_MAX_X_FP),
                                       W2::Field<int>(global, W2::OFF_VIEWPORT_WIDTH));
            }
            cam->y = PinCameraAxis(cam->y, W2::Field<int32_t>(global, W2::OFF_MIN_Y_FP),
                                   W2::Field<int32_t>(global, W2::OFF_MAX_Y_FP),
                                   W2::Field<int>(global, W2::OFF_VIEWPORT_HEIGHT));
        }
    }
    int32_t camX = LerpFp(prev.x, curr.x, alphaFp);
    int32_t camY = LerpFp(prev.y, curr.y, alphaFp);
    int32_t camZ = LerpFp(prev.z, curr.z, alphaFp);
    interpCam[0] = camX;
    interpCam[1] = camY;
    interpCam[2] = camZ;
    interpCam[3] = curr.focal;

    // GameScene::render rounds camera X/Y via ((c + 0x8000) & 0xFFFF0000).
    // Split out the sub-pixel camera remainder so camera pans stay smooth even at 1 px/tick.
    const int32_t camFracX = static_cast<int32_t>(static_cast<uint32_t>(camX) - RoundPixelFp(camX));
    const int32_t camFracY = static_cast<int32_t>(static_cast<uint32_t>(camY) - RoundPixelFp(camY));

    // With zoom disabled the HUD shares the world target. Shifting the whole
    // image would also shift the HUD, so use per-command offsets in that case.
    const bool usesOffscreen = !g_curr.hasScreenSpace && GetRenderer().UsesWorldOffscreenTarget();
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
    for (int i = 0; i < worldCount; ++i) {
        void* cmd = worldCalls[i];
        int32_t type = W2::Field<int32_t>(cmd, 0);

        const CapturedItem* ci = &g_curr.items[i];

        switch (type) {
            case 0: { // fill3d
                int32_t x1 = W2::Field<int32_t>(cmd, 0x0C);
                int32_t y1 = W2::Field<int32_t>(cmd, 0x10);
                int32_t x2 = W2::Field<int32_t>(cmd, 0x14);
                int32_t y2 = W2::Field<int32_t>(cmd, 0x18);
                if (ci->hasPrev && ci->x == x1 && ci->y == y1 && ci->x2 == x2 && ci->y2 == y2) {
                    x1 = LerpFp(ci->prevX, ci->x, alphaFp);
                    y1 = LerpFp(ci->prevY, ci->y, alphaFp);
                    x2 = LerpFp(ci->prevX2, ci->x2, alphaFp);
                    y2 = LerpFp(ci->prevY2, ci->y2, alphaFp);
                }
                // GameScene truncates fills to whole pixels. At 1:1 projection
                // round them like the wave sprites to avoid one-pixel seams.
                auto edge = [&](int32_t value) {
                    return ci->zFp == camZ ? RoundPixelFp(value) : value;
                };
                PatchTemp(&W2::Field<int32_t>(cmd, 0x0C), edge(x1 - subShiftX));
                PatchTemp(&W2::Field<int32_t>(cmd, 0x10), edge(y1 - subShiftY));
                PatchTemp(&W2::Field<int32_t>(cmd, 0x14), edge(x2 - subShiftX));
                PatchTemp(&W2::Field<int32_t>(cmd, 0x18), edge(y2 - subShiftY));
                break;
            }

            case 2: // bitmap3d (floating worm names / health)
            case 4: { // sprite3d (worms, projectiles, crates, particles, clouds, water waves)
                int32_t x = W2::Field<int32_t>(cmd, 0x0C);
                int32_t y = W2::Field<int32_t>(cmd, 0x10);
                if (ci->hasPrev && ci->x == x && ci->y == y) {
                    x = LerpFp(ci->prevX, ci->x, alphaFp);
                    y = LerpFp(ci->prevY, ci->y, alphaFp);
                }
                PatchTemp(&W2::Field<int32_t>(cmd, 0x0C), x - subShiftX);
                PatchTemp(&W2::Field<int32_t>(cmd, 0x10), y - subShiftY);
                break;
            }

            case 6:
            case 7: { // 3D polylines (ninja rope, bungee, laser)
                int count = W2::Field<int32_t>(cmd, 0x08);
                size_t baseOff = (type == 6) ? 0x10 : 0x14;
                if (count > 0 && count <= (type == 7 ? kMaxRopePoints : 256)) {
                    auto* raw = reinterpret_cast<int32_t*>(static_cast<uint8_t*>(cmd) + baseOff);
                    const bool canInterpPts = ci->hasPrev &&
                                              ci->ptsCount == static_cast<uint16_t>(count) &&
                                              ci->ptsOffset + count <= g_curr.linePts.size() &&
                                              ci->prevPtsCount > 0 &&
                                              ci->prevPtsOffset + ci->prevPtsCount <= g_prev.linePts.size() &&
                                              raw[0] == g_curr.linePts[ci->ptsOffset].x &&
                                              raw[1] == g_curr.linePts[ci->ptsOffset].y;
                    const LinePt* cPts = canInterpPts ? (g_curr.linePts.data() + ci->ptsOffset) : nullptr;
                    const LinePt* pPts = canInterpPts ? (g_prev.linePts.data() + ci->prevPtsOffset) : nullptr;
                    for (int k = 0; k < count; ++k) {
                        int32_t px = raw[k * 3 + 0];
                        int32_t py = raw[k * 3 + 1];
                        if (canInterpPts) {
                            const LinePt& old = pPts[PreviousPoint(k, count, ci->prevPtsCount)];
                            px = LerpFp(old.x, cPts[k].x, alphaFp);
                            py = LerpFp(old.y, cPts[k].y, alphaFp);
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
