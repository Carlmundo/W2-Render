#include "sprite_loader.h"
#include "w2_abi.h"
#include "gl_loader.h"
#include "config.h"
#include <cstring>
#include <cstdio>
#include <algorithm>

namespace W2Render {

namespace {

// Exact match to worms2.exe sub_401509 (0x401509) LZSS decompressor, preserving raw local indices
void DecompressSpriteBlock(uint8_t* dst, size_t dstCap, const uint8_t* src, size_t srcCap) {
    size_t dp = 0;
    size_t sp = 0;
    while (sp < srcCap) {
        uint8_t b0 = src[sp];
        if (static_cast<int8_t>(b0) >= 0) {
            if (dp < dstCap) dst[dp++] = b0;
            sp += 1;
            continue;
        }
        if (sp + 1 >= srcCap) break;
        uint16_t code = (static_cast<uint16_t>(b0) << 8) | src[sp + 1];
        int dist = static_cast<int>(code & 0x7FF);
        int lenField = (b0 >> 3) & 0x0F;
        if (lenField != 0) {
            size_t back = static_cast<size_t>(dist + 1);
            int count = lenField + 2;
            for (int i = 0; i < count && dp < dstCap; ++i) {
                dst[dp] = (dp >= back) ? dst[dp - back] : 0;
                ++dp;
            }
            sp += 2;
        } else {
            if (dist == 0) break;
            if (sp + 2 >= srcCap) break;
            size_t back = static_cast<size_t>(dist);
            int count = static_cast<int>(src[sp + 2]) + 18;
            for (int i = 0; i < count && dp < dstCap; ++i) {
                dst[dp] = (dp >= back) ? dst[dp - back] : 0;
                ++dp;
            }
            sp += 3;
        }
    }
}

bool ParseSpriteBody(const uint8_t* body, size_t bodySize, int paletteGroup, int bankId, TrueColorSprite& out) {
    out = TrueColorSprite{};
    out.paletteGroup = paletteGroup;
    out.bankId = bankId;

    size_t pos = 0;
    // NUL-terminated ASCII name
    size_t nameStart = pos;
    while (pos < bodySize && body[pos] != 0) ++pos;
    if (pos >= bodySize) return false;
    out.name.assign(reinterpret_cast<const char*>(body + nameStart), pos - nameStart);
    ++pos; // skip NUL

    if (pos + 4 > bodySize) return false;
    std::memcpy(&out.fileFlags, body + pos, 2);
    pos += 2;
    uint16_t numColors = 0;
    std::memcpy(&numColors, body + pos, 2);
    pos += 2;

    if (pos + static_cast<size_t>(numColors) * 3 > bodySize) return false;

    // Index 0 is always transparent
    out.paletteRGBA[0] = 0x00000000u;
    for (uint16_t i = 0; i < numColors; ++i) {
        uint8_t r = body[pos + 0];
        uint8_t g = body[pos + 1];
        uint8_t b = body[pos + 2];
        pos += 3;
        if (i + 1 < 256) {
            out.paletteRGBA[i + 1] =
                (0xFFu << 24) |
                (static_cast<uint32_t>(b) << 16) |
                (static_cast<uint32_t>(g) << 8) |
                static_cast<uint32_t>(r);
        }
    }

    if (out.IsCompressed()) {
        if (pos + 2 > bodySize) return false;
        uint16_t numBlocks = 0;
        std::memcpy(&numBlocks, body + pos, 2);
        pos += 2;
        if (pos + static_cast<size_t>(numBlocks) * 12 > bodySize) return false;
        out.blocks.resize(numBlocks);
        for (uint16_t b = 0; b < numBlocks; ++b) {
            uint32_t srcOff = 0, runtimePtr = 0, uncompSz = 0;
            std::memcpy(&srcOff, body + pos, 4);
            std::memcpy(&runtimePtr, body + pos + 4, 4);
            std::memcpy(&uncompSz, body + pos + 8, 4);
            pos += 12;
            out.blocks[b].srcOffset = srcOff;
            out.blocks[b].uncompressedSize = uncompSz;
        }
    }

    if (pos + 12 > bodySize) return false;
    std::memcpy(&out.speed, body + pos + 0, 4);
    std::memcpy(&out.animFlags, body + pos + 4, 2);
    std::memcpy(&out.baseWidth, body + pos + 6, 2);
    std::memcpy(&out.baseHeight, body + pos + 8, 2);
    std::memcpy(&out.frameCount, body + pos + 10, 2);
    pos += 12;

    if (pos + static_cast<size_t>(out.frameCount) * 12 > bodySize) return false;
    out.frames.resize(out.frameCount);
    for (uint16_t f = 0; f < out.frameCount; ++f) {
        SpriteFrame& fr = out.frames[f];
        std::memcpy(&fr.dataOffset, body + pos + 0, 4);
        std::memcpy(&fr.x0, body + pos + 4, 2);
        std::memcpy(&fr.y0, body + pos + 6, 2);
        std::memcpy(&fr.x1, body + pos + 8, 2);
        std::memcpy(&fr.y1, body + pos + 10, 2);
        pos += 12;
        fr.width = fr.x1 - fr.x0;
        fr.height = fr.y1 - fr.y0;
        fr.ox = (static_cast<int>(out.baseWidth) >> 1) - fr.x0;
        fr.oy = (static_cast<int>(out.baseHeight) >> 1) - fr.y0;
    }

    if (pos < bodySize) {
        out.pixelData.assign(body + pos, body + bodySize);
    }
    return true;
}

} // namespace

int TrueColorSprite::SelectFrameIndex(int frameFp) const {
    if (frameCount == 0) return -1;
    int t = frameFp;
    if ((animFlags & 1) != 0) {
        t = static_cast<uint16_t>(frameFp);
    } else if (frameFp < 0) {
        t = 0;
    } else if (frameFp >= 0x10000) {
        t = 0xFFFF;
    }

    int idx = 0;
    if ((animFlags & 2) != 0) {
        int fc = frameCount;
        idx = (t * (2 * fc - 1)) >> 16;
        if (idx >= fc) idx = 2 * fc - idx - 1;
    } else {
        idx = (t * frameCount) >> 16;
    }

    if (idx < 0) idx = 0;
    if (idx >= frameCount) idx = frameCount - 1;
    return idx;
}

void TrueColorSprite::GetInfo(uint32_t* outSpeed, int* outFlags, int* outFrameCount) const {
    if (outSpeed) *outSpeed = speed;
    if (outFlags) *outFlags = animFlags & 1;
    if (outFrameCount) {
        *outFrameCount = (animFlags & 2) ? (2 * static_cast<int>(frameCount) - 1)
                                         : static_cast<int>(frameCount);
    }
}

static int NextPow2(int v) {
    int p = 1;
    while (p < v && p < 16384) p <<= 1;
    return p;
}

bool TrueColorSprite::DecodeFramePixels(int frameIndex, bool supportsNPOT, bool bgraOrder,
                                        int& outTexW, int& outTexH, std::vector<uint32_t>& outPixels) {
    if (frameIndex < 0 || frameIndex >= static_cast<int>(frames.size())) return false;
    SpriteFrame& fr = frames[frameIndex];
    if (fr.width <= 0 || fr.height <= 0) return false;

    const uint8_t* srcPixels = nullptr;
    size_t availableBytes = 0;

    if (IsCompressed()) {
        uint32_t blockIdx = fr.dataOffset >> 24;
        uint32_t offInBlock = fr.dataOffset & 0x00FFFFFFu;
        if (blockIdx >= blocks.size()) return false;
        SpriteBlock& blk = blocks[blockIdx];
        if (blk.decompressed.empty() && blk.uncompressedSize > 0) {
            blk.decompressed.assign(blk.uncompressedSize, 0);
            if (blk.srcOffset < pixelData.size()) {
                DecompressSpriteBlock(
                    blk.decompressed.data(),
                    blk.decompressed.size(),
                    pixelData.data() + blk.srcOffset,
                    pixelData.size() - blk.srcOffset);
            }
        }
        if (offInBlock >= blk.decompressed.size()) return false;
        srcPixels = blk.decompressed.data() + offInBlock;
        availableBytes = blk.decompressed.size() - offInBlock;
    } else {
        uint32_t off = fr.dataOffset;
        if (off < pixelData.size()) {
            srcPixels = pixelData.data() + off;
            availableBytes = pixelData.size() - off;
        } else {
            return false;
        }
    }

    const int texW = supportsNPOT ? fr.width : NextPow2(fr.width);
    const int texH = supportsNPOT ? fr.height : NextPow2(fr.height);
    fr.texWidth = texW;
    fr.texHeight = texH;
    outTexW = texW;
    outTexH = texH;

    auto convertColor = [&](uint32_t rgba) -> uint32_t {
        if (!bgraOrder) return rgba;
        // RGBA (0xAABBGGRR) -> D3DFMT_A8R8G8B8 (0xAARRGGBB)
        return (rgba & 0xFF00FF00u) | ((rgba & 0x000000FFu) << 16) | ((rgba & 0x00FF0000u) >> 16);
    };

    outPixels.assign(static_cast<size_t>(texW) * static_cast<size_t>(texH), 0);
    if (texW == fr.width && texH == fr.height) {
        const size_t pixelCount = static_cast<size_t>(fr.width) * static_cast<size_t>(fr.height);
        const size_t copyCount = std::min(pixelCount, availableBytes);
        for (size_t i = 0; i < copyCount; ++i) {
            outPixels[i] = convertColor(paletteRGBA[srcPixels[i]]);
        }
    } else {
        for (int row = 0; row < fr.height; ++row) {
            size_t srcOff = static_cast<size_t>(row) * static_cast<size_t>(fr.width);
            if (srcOff >= availableBytes) break;
            size_t cols = std::min<size_t>(static_cast<size_t>(fr.width), availableBytes - srcOff);
            uint32_t* dstRow = outPixels.data() + static_cast<size_t>(row) * static_cast<size_t>(texW);
            for (size_t col = 0; col < cols; ++col) {
                dstRow[col] = convertColor(paletteRGBA[srcPixels[srcOff + col]]);
            }
        }
    }
    return true;
}

bool TrueColorSprite::EnsureFrameUploaded(int frameIndex, GLenum minMagFilter, bool supportsNPOT, GLenum clampWrap) {
    if (frameIndex < 0 || frameIndex >= static_cast<int>(frames.size())) return false;
    SpriteFrame& fr = frames[frameIndex];
    if (fr.uploaded) return fr.texture != 0;
    fr.uploaded = true;

    int texW = 0, texH = 0;
    std::vector<uint32_t> rgba;
    if (!DecodeFramePixels(frameIndex, supportsNPOT, false, texW, texH, rgba)) {
        return false;
    }

    GLuint tex = 0;
    glGenTextures(1, &tex);
    glBindTexture(GL_TEXTURE_2D, tex);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, minMagFilter);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, minMagFilter);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, clampWrap);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, clampWrap);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, texW, texH, 0,
                 GL_RGBA, GL_UNSIGNED_BYTE, rgba.data());
    glBindTexture(GL_TEXTURE_2D, 0);

    fr.texture = tex;
    return tex != 0;
}

void TrueColorSprite::ReleaseTextures() {
    for (SpriteFrame& fr : frames) {
        if (fr.texture) {
            glDeleteTextures(1, &fr.texture);
            fr.texture = 0;
        }
        fr.uploaded = false;
    }
}

bool LoadSpriteFromW2Stream(void* w2FileStream, int paletteGroup, int bankId, TrueColorSprite& out) {
    if (!w2FileStream) return false;
    auto w2fread = reinterpret_cast<W2::W2FReadFn>(W2::ResolveVA(W2::VA_FREAD));

    char magic[4] = {};
    uint32_t chunkSize = 0;
    if (w2fread(magic, 4, 1, w2FileStream) != 1) return false;
    if (w2fread(&chunkSize, 4, 1, w2FileStream) != 1) return false;
    if (chunkSize <= 8 || chunkSize > 64 * 1024 * 1024) return false;

    std::vector<uint8_t> body(chunkSize - 8);
    if (w2fread(body.data(), body.size(), 1, w2FileStream) != 1) return false;

    return ParseSpriteBody(body.data(), body.size(), paletteGroup, bankId, out);
}

bool LoadSpriteFromDiskFile(const char* filePath, int paletteGroup, int bankId, TrueColorSprite& out) {
    if (!filePath) return false;
    FILE* f = fopen(filePath, "rb");
    if (!f) return false;

    char magic[4] = {};
    uint32_t chunkSize = 0;
    bool ok = (fread(magic, 4, 1, f) == 1) && (fread(&chunkSize, 4, 1, f) == 1);
    if (!ok || chunkSize <= 8 || chunkSize > 64 * 1024 * 1024) {
        fclose(f);
        return false;
    }

    std::vector<uint8_t> body(chunkSize - 8);
    ok = (fread(body.data(), body.size(), 1, f) == 1);
    fclose(f);
    if (!ok) return false;

    return ParseSpriteBody(body.data(), body.size(), paletteGroup, bankId, out);
}

} // namespace W2Render
