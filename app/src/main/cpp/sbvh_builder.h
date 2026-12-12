#pragma once
#include "shared_structs.h"
#include <vector>

namespace cvk {

struct SBVHResult {
    std::vector<SBVHNode> nodes;
    std::vector<Triangle> packedTriangles; // ordered/duplicated leaf triangle references
    uint32_t spatialSplits = 0;
    double buildTimeMs = 0.0;
};

SBVHResult buildSBVH(const std::vector<Triangle>& triangles, float sbvhAlpha, uint32_t maxThreads = 8);

} // namespace cvk
