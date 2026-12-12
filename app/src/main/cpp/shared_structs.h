#pragma once
#include <cstdint>
#include <cstddef>

namespace cvk {

struct alignas(16) Vec4 {
    float x, y, z, w;
};

struct alignas(16) UVec4 {
    uint32_t x, y, z, w;
};

// 48 bytes: matches GLSL std430 SBVHNode (3 x 16 bytes)
struct alignas(16) SBVHNode {
    Vec4 boundsMin; // w = float-bits of leftChild (inner) or triOffset (leaf)
    Vec4 boundsMax; // w = float-bits of rightChild (inner) or triCount (leaf)
    UVec4 meta;     // x: splitAxis, y: isLeaf, z: isSpatialSplit, w: triRefCount
};
static_assert(sizeof(SBVHNode) == 48, "SBVHNode must be 48 bytes");
static_assert(offsetof(SBVHNode, boundsMax) == 16);
static_assert(offsetof(SBVHNode, meta) == 32);

// 96 bytes: matches GLSL std430 Triangle
struct alignas(16) Triangle {
    Vec4 v0; // w = matId (floatBitsToUint)
    Vec4 e1; // v1 - v0, w = area
    Vec4 e2; // v2 - v0, w = pad
    Vec4 n0; // w = u0
    Vec4 n1; // w = u1
    Vec4 n2; // w = v0_uv
};
static_assert(sizeof(Triangle) == 96, "Triangle must be 96 bytes");
static_assert(offsetof(Triangle, e1) == 16);
static_assert(offsetof(Triangle, n0) == 48);

// 48 bytes: matches GLSL std430 Material
struct alignas(16) Material {
    Vec4 albedoRough;  // rgb = albedo, w = roughness [0..1]
    Vec4 emitMetallic; // rgb = emission, w = metallic [0..1]
    Vec4 optical;      // x = ior, y = type (0:diffuse/ggx, 1:dielectric, 2:checker), z = abbe, w = pad
};
static_assert(sizeof(Material) == 48, "Material must be 48 bytes");

// 16 bytes: LightCDF entry for emissive triangles
struct alignas(16) LightCDFEntry {
    uint32_t triIndex;
    float cdf;
    float area;
    float power;
};
static_assert(sizeof(LightCDFEntry) == 16, "LightCDFEntry must be 16 bytes");

// 80 bytes per pixel packed FBPS state
struct alignas(16) FBPSState {
    UVec4 packedU[2]; // 4 bounces x 4 dims packed as unorm2x16
    UVec4 packedV[2]; // 4 bounces x 4 dims packed as half2x16
    Vec4  meta;       // x = pHatGD, y = primalLum, z = isSpecular (0/1), w = trajectoryWeight
};
static_assert(sizeof(FBPSState) == 80, "FBPSState must be 80 bytes");

// 32 bytes per pixel ReSTIR Reservoir
struct alignas(16) Reservoir {
    UVec4 seedAndCount; // x = rngSeed, y = M, z = bounceMask, w = flags
    Vec4  weightData;   // x = wSum, y = pHat, z = W, w = pad
};
static_assert(sizeof(Reservoir) == 32, "Reservoir must be 32 bytes");

// 48 bytes atomic DebugStats SSBO
struct alignas(16) DebugStats {
    uint32_t nanSanitized;
    uint32_t manifoldDiverged;
    uint32_t sbvhStackOverflow;
    uint32_t atomicCasRetries;
    uint32_t fbpsBounces;
    uint32_t fbpsRefreshes;
    uint32_t rbFallbacks;
    uint32_t specWorklistCount;
    uint32_t erptWorklistCount;
    uint32_t pad0;
    uint32_t pad1;
    uint32_t pad2;
};
static_assert(sizeof(DebugStats) == 48, "DebugStats must be 48 bytes");

// RenderParams uniform/SSBO block
struct alignas(16) RenderParams {
    int32_t  res;
    int32_t  maxBounces;
    int32_t  rrStart;
    float    rrMax;

    Vec4     camPos;    // xyz, w = fovDeg
    Vec4     camRot;    // xyz (pitch, yaw, roll deg), w = exposure
    Vec4     lightCfg;  // x = power, y = size, z = autoLocked (0/1), w = sbvhAlpha

    int32_t  seed;
    int32_t  prepassSeeds;
    int32_t  restirSpatial;
    int32_t  fbpsGlobalSteps;

    float    tauMax;
    float    gradBeta;
    float    refreshRate;
    float    memltRough;

    int32_t  manifoldIters;
    float    lmDamping;
    int32_t  guiding2D;
    int32_t  fbpsLocalSteps;

    int32_t  erptChains;
    float    erptQuantumScale;
    float    rbDiscThresh;
    float    gdptAlpha;

    float    gdptGradW;
    int32_t  robustGradClamp;
    int32_t  pcgMaxIters;
    float    pcgTol;

    int32_t  spectralDispersion;
    float    abbeNumber;
    int32_t  debugView;   // 0=Final, 1=Primal, 2=|Grad|, 3=SpecularMask
    int32_t  compareAB;   // 0=Off, 1=Split

    float    splitPos;    // [0..1]
    float    bGD;         // global normalization constant
    int32_t  triCount;
    int32_t  lightCount;

    int32_t  refinePass;  // 0 = fresh render, >0 = accumulation pass index
    float    stageWeight; // MIS/budget weight for current stage
    int32_t  pad0;
    int32_t  pad1;
};
static_assert(sizeof(RenderParams) % 16 == 0, "RenderParams must be 16-byte aligned");

struct alignas(16) PushConstants {
    uint32_t tileOffsetX;
    uint32_t tileOffsetY;
    uint32_t tileSize;
    uint32_t stageOrIter;
    uint32_t seedOffset;
    uint32_t totalWorkItems;
    uint32_t flags;
    uint32_t pad;
};
static_assert(sizeof(PushConstants) == 32, "PushConstants must be 32 bytes");

} // namespace cvk
