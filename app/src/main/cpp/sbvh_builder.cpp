#include "sbvh_builder.h"
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstring>
#include <limits>
#include <numeric>
#include <thread>

namespace cvk {

namespace {

struct F3 {
    float x, y, z;
};

inline F3 f3Min(F3 a, F3 b) { return {std::min(a.x, b.x), std::min(a.y, b.y), std::min(a.z, b.z)}; }
inline F3 f3Max(F3 a, F3 b) { return {std::max(a.x, b.x), std::max(a.y, b.y), std::max(a.z, b.z)}; }
inline float f3Get(F3 v, int axis) { return axis == 0 ? v.x : (axis == 1 ? v.y : v.z); }
inline void f3Set(F3& v, int axis, float val) {
    if (axis == 0) v.x = val;
    else if (axis == 1) v.y = val;
    else v.z = val;
}

struct AABB {
    F3 mn{1e30f, 1e30f, 1e30f};
    F3 mx{-1e30f, -1e30f, -1e30f};

    void expand(F3 p) {
        mn = f3Min(mn, p);
        mx = f3Max(mx, p);
    }
    void expand(const AABB& b) {
        mn = f3Min(mn, b.mn);
        mx = f3Max(mx, b.mx);
    }
    float area() const {
        float dx = std::max(0.0f, mx.x - mn.x);
        float dy = std::max(0.0f, mx.y - mn.y);
        float dz = std::max(0.0f, mx.z - mn.z);
        return 2.0f * (dx * dy + dy * dz + dz * dx);
    }
    AABB intersect(const AABB& o) const {
        AABB r;
        r.mn = f3Max(mn, o.mn);
        r.mx = f3Min(mx, o.mx);
        return r;
    }
    bool valid() const {
        return mn.x <= mx.x && mn.y <= mx.y && mn.z <= mx.z;
    }
};

struct TriRef {
    uint32_t triIdx;
    AABB bounds;
    F3 centroid;
};

inline uint32_t floatBits(float f) {
    uint32_t u;
    std::memcpy(&u, &f, 4);
    return u;
}
inline float uintBitsAsFloat(uint32_t u) {
    float f;
    std::memcpy(&f, &u, 4);
    return f;
}

constexpr int NUM_BINS = 12;
constexpr int MAX_LEAF_TRIS = 4;

struct BuildContext {
    const std::vector<Triangle>& tris;
    float rootArea;
    float sbvhAlpha;
    std::atomic<uint32_t> spatialSplits{0};
};

struct TempNode {
    AABB bounds;
    int left = -1;
    int right = -1;
    int axis = 0;
    bool isSpatial = false;
    std::vector<TriRef> refs;
};

void clipTriAgainstPlane(const Triangle& t, int axis, float pos, const AABB& box, AABB& outLeft, AABB& outRight) {
    F3 v[3] = {
        {t.v0.x, t.v0.y, t.v0.z},
        {t.v0.x + t.e1.x, t.v0.y + t.e1.y, t.v0.z + t.e1.z},
        {t.v0.x + t.e2.x, t.v0.y + t.e2.y, t.v0.z + t.e2.z}
    };
    outLeft = AABB{};
    outRight = AABB{};
    for (int i = 0; i < 3; ++i) {
        F3 a = v[i];
        F3 b = v[(i + 1) % 3];
        float da = f3Get(a, axis) - pos;
        float db = f3Get(b, axis) - pos;
        if (da <= 0.0f) outLeft.expand(a);
        if (da >= 0.0f) outRight.expand(a);
        if ((da < 0.0f && db > 0.0f) || (da > 0.0f && db < 0.0f)) {
            float alpha = da / (da - db);
            F3 p{
                a.x + alpha * (b.x - a.x),
                a.y + alpha * (b.y - a.y),
                a.z + alpha * (b.z - a.z)
            };
            f3Set(p, axis, pos);
            outLeft.expand(p);
            outRight.expand(p);
        }
    }
    outLeft = outLeft.intersect(box);
    outRight = outRight.intersect(box);
}

struct SubtreePool {
    std::vector<TempNode> nodes;
};

int buildSubtree(BuildContext& ctx, SubtreePool& pool, std::vector<TriRef>& refs, int depth, int maxParallelDepth) {
    int nodeIdx = static_cast<int>(pool.nodes.size());
    pool.nodes.emplace_back();

    AABB nodeBox;
    AABB centroidBox;
    for (const auto& r : refs) {
        nodeBox.expand(r.bounds);
        centroidBox.expand(r.centroid);
    }
    pool.nodes[nodeIdx].bounds = nodeBox;

    if (refs.size() <= MAX_LEAF_TRIS || depth >= 28) {
        pool.nodes[nodeIdx].refs = std::move(refs);
        return nodeIdx;
    }

    float parentArea = std::max(1e-8f, nodeBox.area());
    float leafCost = static_cast<float>(refs.size());

    // 1. Object SAH binned split
    float bestCost = leafCost;
    int bestAxis = -1;
    float bestPos = 0.0f;
    bool bestIsSpatial = false;
    AABB bestLeftBox, bestRightBox;

    for (int axis = 0; axis < 3; ++axis) {
        float cMin = f3Get(centroidBox.mn, axis);
        float cMax = f3Get(centroidBox.mx, axis);
        if (cMax - cMin < 1e-6f) continue;

        struct Bin {
            AABB box;
            int count = 0;
        };
        std::array<Bin, NUM_BINS> bins{};
        float scale = NUM_BINS / (cMax - cMin);

        for (const auto& r : refs) {
            int b = static_cast<int>((f3Get(r.centroid, axis) - cMin) * scale);
            b = std::clamp(b, 0, NUM_BINS - 1);
            bins[b].count++;
            bins[b].box.expand(r.bounds);
        }

        std::array<AABB, NUM_BINS - 1> leftBoxes, rightBoxes;
        std::array<int, NUM_BINS - 1> leftCounts, rightCounts;

        AABB curL;
        int cntL = 0;
        for (int i = 0; i < NUM_BINS - 1; ++i) {
            curL.expand(bins[i].box);
            cntL += bins[i].count;
            leftBoxes[i] = curL;
            leftCounts[i] = cntL;
        }
        AABB curR;
        int cntR = 0;
        for (int i = NUM_BINS - 2; i >= 0; --i) {
            curR.expand(bins[i + 1].box);
            cntR += bins[i + 1].count;
            rightBoxes[i] = curR;
            rightCounts[i] = cntR;
        }

        for (int i = 0; i < NUM_BINS - 1; ++i) {
            if (leftCounts[i] == 0 || rightCounts[i] == 0) continue;
            float cost = 1.0f + (leftBoxes[i].area() * leftCounts[i] + rightBoxes[i].area() * rightCounts[i]) / parentArea;
            if (cost < bestCost) {
                bestCost = cost;
                bestAxis = axis;
                bestPos = cMin + (i + 1) * (cMax - cMin) / NUM_BINS;
                bestLeftBox = leftBoxes[i];
                bestRightBox = rightBoxes[i];
            }
        }
    }

    // 2. Spatial split evaluation (SBVH) if overlap exceeds alpha * rootArea
    if (bestAxis >= 0) {
        AABB overlap = bestLeftBox.intersect(bestRightBox);
        float overlapArea = overlap.valid() ? overlap.area() : 0.0f;
        if (overlapArea > ctx.sbvhAlpha * ctx.rootArea) {
            for (int axis = 0; axis < 3; ++axis) {
                float bMin = f3Get(nodeBox.mn, axis);
                float bMax = f3Get(nodeBox.mx, axis);
                if (bMax - bMin < 1e-5f) continue;

                struct SBin {
                    AABB box;
                    int enter = 0;
                    int exit = 0;
                };
                std::array<SBin, NUM_BINS> sbins{};
                float step = (bMax - bMin) / NUM_BINS;
                float invStep = 1.0f / step;

                for (const auto& r : refs) {
                    int b0 = std::clamp(static_cast<int>((f3Get(r.bounds.mn, axis) - bMin) * invStep), 0, NUM_BINS - 1);
                    int b1 = std::clamp(static_cast<int>((f3Get(r.bounds.mx, axis) - bMin) * invStep), 0, NUM_BINS - 1);
                    if (b0 == b1) {
                        sbins[b0].enter++;
                        sbins[b0].exit++;
                        sbins[b0].box.expand(r.bounds);
                    } else {
                        sbins[b0].enter++;
                        sbins[b1].exit++;
                        for (int k = b0; k <= b1; ++k) {
                            AABB sliceBox = r.bounds;
                            float s0 = bMin + k * step;
                            float s1 = bMin + (k + 1) * step;
                            f3Set(sliceBox.mn, axis, std::max(f3Get(sliceBox.mn, axis), s0));
                            f3Set(sliceBox.mx, axis, std::min(f3Get(sliceBox.mx, axis), s1));
                            sbins[k].box.expand(sliceBox);
                        }
                    }
                }

                std::array<AABB, NUM_BINS - 1> lBox, rBox;
                std::array<int, NUM_BINS - 1> lCnt, rCnt;
                AABB accL;
                int cL = 0;
                for (int i = 0; i < NUM_BINS - 1; ++i) {
                    accL.expand(sbins[i].box);
                    cL += sbins[i].enter;
                    lBox[i] = accL;
                    lCnt[i] = cL;
                }
                AABB accR;
                int cR = 0;
                for (int i = NUM_BINS - 2; i >= 0; --i) {
                    accR.expand(sbins[i + 1].box);
                    cR += sbins[i + 1].exit;
                    rBox[i] = accR;
                    rCnt[i] = cR;
                }

                for (int i = 0; i < NUM_BINS - 1; ++i) {
                    if (lCnt[i] == 0 || rCnt[i] == 0) continue;
                    float cost = 1.0f + (lBox[i].area() * lCnt[i] + rBox[i].area() * rCnt[i]) / parentArea;
                    if (cost < bestCost) {
                        bestCost = cost;
                        bestAxis = axis;
                        bestPos = bMin + (i + 1) * step;
                        bestIsSpatial = true;
                    }
                }
            }
        }
    }

    if (bestAxis < 0) {
        pool.nodes[nodeIdx].refs = std::move(refs);
        return nodeIdx;
    }

    std::vector<TriRef> leftRefs, rightRefs;
    leftRefs.reserve(refs.size());
    rightRefs.reserve(refs.size());

    if (bestIsSpatial) {
        for (const auto& r : refs) {
            float mn = f3Get(r.bounds.mn, bestAxis);
            float mx = f3Get(r.bounds.mx, bestAxis);
            if (mx <= bestPos) {
                leftRefs.push_back(r);
            } else if (mn >= bestPos) {
                rightRefs.push_back(r);
            } else {
                AABB lb, rb;
                clipTriAgainstPlane(ctx.tris[r.triIdx], bestAxis, bestPos, r.bounds, lb, rb);
                if (lb.valid()) leftRefs.push_back(TriRef{r.triIdx, lb, r.centroid});
                if (rb.valid()) rightRefs.push_back(TriRef{r.triIdx, rb, r.centroid});
                if (lb.valid() && rb.valid()) {
                    ctx.spatialSplits.fetch_add(1, std::memory_order_relaxed);
                }
            }
        }
    } else {
        for (const auto& r : refs) {
            if (f3Get(r.centroid, bestAxis) < bestPos) leftRefs.push_back(r);
            else rightRefs.push_back(r);
        }
    }

    if (leftRefs.empty() || rightRefs.empty()) {
        std::sort(refs.begin(), refs.end(), [bestAxis](const TriRef& a, const TriRef& b) {
            return f3Get(a.centroid, bestAxis) < f3Get(b.centroid, bestAxis);
        });
        size_t mid = refs.size() / 2;
        leftRefs.assign(refs.begin(), refs.begin() + mid);
        rightRefs.assign(refs.begin() + mid, refs.end());
        bestIsSpatial = false;
    }

    pool.nodes[nodeIdx].axis = bestAxis;
    pool.nodes[nodeIdx].isSpatial = bestIsSpatial;

    if (depth < maxParallelDepth && leftRefs.size() > 256 && rightRefs.size() > 256) {
        SubtreePool rightPool;
        int rightRootLocal = -1;
        std::thread worker([&]() {
            rightRootLocal = buildSubtree(ctx, rightPool, rightRefs, depth + 1, maxParallelDepth);
        });
        int leftIdx = buildSubtree(ctx, pool, leftRefs, depth + 1, maxParallelDepth);
        worker.join();

        int offset = static_cast<int>(pool.nodes.size());
        for (auto& rn : rightPool.nodes) {
            if (rn.left >= 0) rn.left += offset;
            if (rn.right >= 0) rn.right += offset;
            pool.nodes.push_back(std::move(rn));
        }
        pool.nodes[nodeIdx].left = leftIdx;
        pool.nodes[nodeIdx].right = rightRootLocal + offset;
    } else {
        pool.nodes[nodeIdx].left = buildSubtree(ctx, pool, leftRefs, depth + 1, maxParallelDepth);
        pool.nodes[nodeIdx].right = buildSubtree(ctx, pool, rightRefs, depth + 1, maxParallelDepth);
    }

    return nodeIdx;
}

} // namespace

SBVHResult buildSBVH(const std::vector<Triangle>& triangles, float sbvhAlpha, uint32_t maxThreads) {
    auto t0 = std::chrono::steady_clock::now();
    SBVHResult result;
    if (triangles.empty()) return result;

    std::vector<TriRef> refs(triangles.size());
    AABB rootBox;
    for (size_t i = 0; i < triangles.size(); ++i) {
        const auto& t = triangles[i];
        F3 p0{t.v0.x, t.v0.y, t.v0.z};
        F3 p1{t.v0.x + t.e1.x, t.v0.y + t.e1.y, t.v0.z + t.e1.z};
        F3 p2{t.v0.x + t.e2.x, t.v0.y + t.e2.y, t.v0.z + t.e2.z};
        AABB b;
        b.expand(p0);
        b.expand(p1);
        b.expand(p2);
        rootBox.expand(b);
        refs[i] = TriRef{
            static_cast<uint32_t>(i),
            b,
            {(p0.x + p1.x + p2.x) / 3.0f, (p0.y + p1.y + p2.y) / 3.0f, (p0.z + p1.z + p2.z) / 3.0f}
        };
    }

    int maxParDepth = 0;
    uint32_t hw = std::min(maxThreads, std::max(1u, std::thread::hardware_concurrency()));
    while ((1u << maxParDepth) < hw) maxParDepth++;

    BuildContext ctx{triangles, std::max(1e-6f, rootBox.area()), sbvhAlpha};
    SubtreePool pool;
    pool.nodes.reserve(triangles.size() * 2);
    buildSubtree(ctx, pool, refs, 0, maxParDepth);

    result.nodes.resize(pool.nodes.size());
    result.packedTriangles.reserve(triangles.size() + ctx.spatialSplits.load());

    for (size_t i = 0; i < pool.nodes.size(); ++i) {
        const TempNode& tn = pool.nodes[i];
        SBVHNode& sn = result.nodes[i];
        sn.boundsMin = {tn.bounds.mn.x, tn.bounds.mn.y, tn.bounds.mn.z, 0.0f};
        sn.boundsMax = {tn.bounds.mx.x, tn.bounds.mx.y, tn.bounds.mx.z, 0.0f};

        bool isLeaf = (tn.left < 0 && tn.right < 0);
        if (isLeaf) {
            uint32_t triOffset = static_cast<uint32_t>(result.packedTriangles.size());
            uint32_t triCount = static_cast<uint32_t>(tn.refs.size());
            for (const auto& r : tn.refs) {
                result.packedTriangles.push_back(triangles[r.triIdx]);
            }
            sn.boundsMin.w = uintBitsAsFloat(triOffset);
            sn.boundsMax.w = uintBitsAsFloat(triCount);
            sn.meta = {static_cast<uint32_t>(tn.axis), 1u, tn.isSpatial ? 1u : 0u, triCount};
        } else {
            sn.boundsMin.w = uintBitsAsFloat(static_cast<uint32_t>(tn.left));
            sn.boundsMax.w = uintBitsAsFloat(static_cast<uint32_t>(tn.right));
            sn.meta = {static_cast<uint32_t>(tn.axis), 0u, tn.isSpatial ? 1u : 0u, 0u};
        }
    }

    result.spatialSplits = ctx.spatialSplits.load();
    auto t1 = std::chrono::steady_clock::now();
    result.buildTimeMs = std::chrono::duration<double, std::milli>(t1 - t0).count();
    return result;
}

} // namespace cvk
