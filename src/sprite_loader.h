#pragma once
#include <windows.h>
#include <cstdint>
#include <vector>
#include <string>
#include <GL/gl.h>

namespace W2Render {

struct SpriteFrame {
    uint32_t dataOffset = 0; // compressed: (blockIdx << 24) | offsetInBlock; uncompressed: offset in pixelData
    int16_t x0 = 0;
    int16_t y0 = 0;
    int16_t x1 = 0;
    int16_t y1 = 0;
    int width = 0;
    int height = 0;
    int texWidth = 0;
    int texHeight = 0;
    int ox = 0; // origin X
    int oy = 0; // origin Y
    GLuint texture = 0;
    void* d3dTexture = nullptr; // IDirect3DTexture9* when using Direct3D 9
    bool uploaded = false;
};

struct SpriteBlock {
    uint32_t srcOffset = 0;
    uint32_t uncompressedSize = 0;
    std::vector<uint8_t> decompressed;
};

// True-color OpenGL sprite: retains its own 24-bit RGB palette (no 256-color global limit)
struct TrueColorSprite {
    int paletteGroup = 1; // 1, 2, or 3 (determines fade / lightning flash group)
    int bankId = 0;
    std::string name;

    uint16_t fileFlags = 0; // 0x4000 = LZSS compressed
    uint32_t speed = 0;
    uint16_t animFlags = 0; // bit 0 = loop, bit 1 = ping-pong
    uint16_t baseWidth = 0;
    uint16_t baseHeight = 0;
    uint16_t frameCount = 0;

    // Full 24-bit RGBA palette (index 0 = transparent 0x00000000, 1..255 = 0xFFBBGGRR)
    uint32_t paletteRGBA[256] = {};

    std::vector<SpriteBlock> blocks;
    std::vector<SpriteFrame> frames;
    std::vector<uint8_t> pixelData;

    bool IsCompressed() const { return (fileFlags & 0x4000) != 0; }

    int SelectFrameIndex(int frameFp) const;
    void GetInfo(uint32_t* outSpeed, int* outFlags, int* outFrameCount) const;
    bool DecodeFramePixels(int frameIndex, bool supportsNPOT, bool bgraOrder,
                           int& outTexW, int& outTexH, std::vector<uint32_t>& outPixels);
    bool EnsureFrameUploaded(int frameIndex, GLenum minMagFilter, bool supportsNPOT, GLenum clampWrap);
    void ReleaseTextures();
};

// Load a Worms 2 .spr from a Worms 2 CRT FILE* stream (using worms2.exe's fread)
bool LoadSpriteFromW2Stream(void* w2FileStream, int paletteGroup, int bankId, TrueColorSprite& out);

// Load a Worms 2 .spr from disk path
bool LoadSpriteFromDiskFile(const char* filePath, int paletteGroup, int bankId, TrueColorSprite& out);

} // namespace W2Render
