#extension GL_KHR_shader_subgroup_arithmetic : enable
#extension GL_KHR_shader_subgroup_shuffle : enable

layout(constant_id = 0) const uint HAS_SUBGROUP_SHUFFLE = 1u;

struct SBVHNode {
    vec4 boundsMin;
    vec4 boundsMax;
    uvec4 meta;
};

struct Triangle {
    vec4 v0;
    vec4 e1;
    vec4 e2;
    vec4 n0;
    vec4 n1;
    vec4 n2;
};

struct Material {
    vec4 albedoRough;
    vec4 emitMetallic;
    vec4 optical;
};

struct LightCDFEntry {
    uint triIndex;
    float cdf;
    float area;
    float power;
};

struct FBPSState {
    uvec4 packedU[2];
    uvec4 packedV[2];
    vec4 meta;
};

struct Reservoir {
    uvec4 seedAndCount;
    vec4 weightData;
};

layout(std430, binding = 0) readonly buffer B_SBVH { SBVHNode nodes[]; };
layout(std430, binding = 1) readonly buffer B_Tris { Triangle tris[]; };
layout(std430, binding = 2) readonly buffer B_Mats { Material mats[]; };
layout(std430, binding = 3) readonly buffer B_LightCDF { LightCDFEntry lightCdf[]; };
layout(std430, binding = 4) buffer B_Params {
    int res;
    int maxBounces;
    int rrStart;
    float rrMax;
    vec4 camPos;
    vec4 camRot;
    vec4 lightCfg;
    int seed;
    int prepassSeeds;
    int restirSpatial;
    int fbpsGlobalSteps;
    float tauMax;
    float gradBeta;
    float refreshRate;
    float memltRough;
    int manifoldIters;
    float lmDamping;
    int guiding2D;
    int fbpsLocalSteps;
    int erptChains;
    float erptQuantumScale;
    float rbDiscThresh;
    float gdptAlpha;
    float gdptGradW;
    int robustGradClamp;
    int pcgMaxIters;
    float pcgTol;
    int spectralDispersion;
    float abbeNumber;
    int debugView;
    int compareAB;
    float splitPos;
    float bGD;
    int triCount;
    int lightCount;
    int refinePass;
    float stageWeight;
    int pad0;
    int pad1;
} params;

layout(std430, binding = 5) buffer B_States { FBPSState states[]; };
layout(std430, binding = 6) buffer B_Reservoirs { Reservoir reservoirs[]; };
layout(std430, binding = 7) buffer B_AccumI { uint accumI[]; };
layout(std430, binding = 8) buffer B_AccumGx { uint accumGx[]; };
layout(std430, binding = 9) buffer B_AccumGy { uint accumGy[]; };
layout(std430, binding = 10) buffer B_GuideTree { uint guideTree[]; };
layout(std430, binding = 11) buffer B_Worklists { uint worklists[]; };
layout(std430, binding = 12) buffer B_PCG { vec4 pcgVecs[]; };
layout(std430, binding = 13) buffer B_Preview { uint previewRGBA[]; };
layout(std430, binding = 14) buffer B_PrevDisplay { uint prevDisplayRGBA[]; };

layout(push_constant) uniform Push {
    uint tileOffsetX;
    uint tileOffsetY;
    uint tileSize;
    uint stageOrIter;
    uint seedOffset;
    uint totalWorkItems;
    uint flags;
    uint pad;
} pc;

const float PI = 3.14159265359;

// Lock-free CAS float atomics for Adreno 613 Vulkan 1.1 compatibility
void atomicAddFloatI(uint idx, float val) {
    if (abs(val) < 1e-12 || isnan(val) || isinf(val)) return;
    uint expected = accumI[idx];
    for (int i = 0; i < 16; ++i) {
        uint next = floatBitsToUint(uintBitsToFloat(expected) + val);
        uint prev = atomicCompSwap(accumI[idx], expected, next);
        if (prev == expected) break;
        expected = prev;
    }
}

void atomicAddFloatGx(uint idx, float val) {
    if (abs(val) < 1e-12 || isnan(val) || isinf(val)) return;
    uint expected = accumGx[idx];
    for (int i = 0; i < 16; ++i) {
        uint next = floatBitsToUint(uintBitsToFloat(expected) + val);
        uint prev = atomicCompSwap(accumGx[idx], expected, next);
        if (prev == expected) break;
        expected = prev;
    }
}

void atomicAddFloatGy(uint idx, float val) {
    if (abs(val) < 1e-12 || isnan(val) || isinf(val)) return;
    uint expected = accumGy[idx];
    for (int i = 0; i < 16; ++i) {
        uint next = floatBitsToUint(uintBitsToFloat(expected) + val);
        uint prev = atomicCompSwap(accumGy[idx], expected, next);
        if (prev == expected) break;
        expected = prev;
    }
}

void splatPrimal(int px, int py, vec3 col) {
    if (px < 0 || py < 0 || px >= params.res || py >= params.res) return;
    uint base = uint(py * params.res + px) * 4u;
    atomicAddFloatI(base + 0u, col.r);
    atomicAddFloatI(base + 1u, col.g);
    atomicAddFloatI(base + 2u, col.b);
    atomicAddFloatI(base + 3u, 1.0);
}

void splatGradX(int px, int py, vec3 g) {
    if (px < 0 || py < 0 || px >= params.res - 1 || py >= params.res) return;
    uint base = uint(py * params.res + px) * 4u;
    atomicAddFloatGx(base + 0u, g.r);
    atomicAddFloatGx(base + 1u, g.g);
    atomicAddFloatGx(base + 2u, g.b);
    atomicAddFloatGx(base + 3u, 1.0);
}

void splatGradY(int px, int py, vec3 g) {
    if (px < 0 || py < 0 || px >= params.res || py >= params.res - 1) return;
    uint base = uint(py * params.res + px) * 4u;
    atomicAddFloatGy(base + 0u, g.r);
    atomicAddFloatGy(base + 1u, g.g);
    atomicAddFloatGy(base + 2u, g.b);
    atomicAddFloatGy(base + 3u, 1.0);
}

// PCG32 + Blue-Noise Cranley-Patterson R2 hash
uint pcgHash(inout uint state) {
    state = state * 747796405u + 2891336453u;
    uint word = ((state >> ((state >> 28u) + 4u)) ^ state) * 277803737u;
    return (word >> 22u) ^ word;
}

float rand01(inout uint state) {
    return float(pcgHash(state)) * (1.0 / 4294967296.0);
}

vec2 r2BlueNoise(uvec2 pix, uint sampleIdx) {
    uint s = (pix.x & 63u) + ((pix.y & 63u) << 6u) + 1337u;
    vec2 cp = vec2(rand01(s), rand01(s));
    return fract(cp + float(sampleIdx + 1u) * vec2(0.754877666, 0.569840291));
}

// TwoSum emulated FP64 for PCG dot reductions
vec2 twoSum(float a, float b) {
    float s = a + b;
    float v = s - a;
    float e = (a - (s - v)) + (b - v);
    return vec2(s, e);
}

vec2 addDF(vec2 a, vec2 b) {
    vec2 s = twoSum(a.x, b.x);
    s.y += a.y + b.y;
    return twoSum(s.x, s.y);
}

// 4-bounce packed FBPS state unpack/pack (16 dimensions U in [0,1)^16, 16D V in R^16)
void unpackFBPS(FBPSState st, out vec4 U[4], out vec4 V[4]) {
    U[0] = vec4(unpackUnorm2x16(st.packedU[0].x), unpackUnorm2x16(st.packedU[0].y));
    U[1] = vec4(unpackUnorm2x16(st.packedU[0].z), unpackUnorm2x16(st.packedU[0].w));
    U[2] = vec4(unpackUnorm2x16(st.packedU[1].x), unpackUnorm2x16(st.packedU[1].y));
    U[3] = vec4(unpackUnorm2x16(st.packedU[1].z), unpackUnorm2x16(st.packedU[1].w));
    V[0] = vec4(unpackHalf2x16(st.packedV[0].x), unpackHalf2x16(st.packedV[0].y));
    V[1] = vec4(unpackHalf2x16(st.packedV[0].z), unpackHalf2x16(st.packedV[0].w));
    V[2] = vec4(unpackHalf2x16(st.packedV[1].x), unpackHalf2x16(st.packedV[1].y));
    V[3] = vec4(unpackHalf2x16(st.packedV[1].z), unpackHalf2x16(st.packedV[1].w));
}

void packFBPS(inout FBPSState st, vec4 U[4], vec4 V[4]) {
    st.packedU[0] = uvec4(packUnorm2x16(U[0].xy), packUnorm2x16(U[0].zw), packUnorm2x16(U[1].xy), packUnorm2x16(U[1].zw));
    st.packedU[1] = uvec4(packUnorm2x16(U[2].xy), packUnorm2x16(U[2].zw), packUnorm2x16(U[3].xy), packUnorm2x16(U[3].zw));
    st.packedV[0] = uvec4(packHalf2x16(V[0].xy), packHalf2x16(V[0].zw), packHalf2x16(V[1].xy), packHalf2x16(V[1].zw));
    st.packedV[1] = uvec4(packHalf2x16(V[2].xy), packHalf2x16(V[2].zw), packHalf2x16(V[3].xy), packHalf2x16(V[3].zw));
}

vec4 reflect01(vec4 x) {
    vec4 m = mod(x, 2.0);
    return mix(m, 2.0 - m, greaterThan(m, vec4(1.0)));
}

// L2-resident 16x16x16 x 4x4 Octahedral Spatial Guiding
vec2 octEncode(vec3 n) {
    n /= (abs(n.x) + abs(n.y) + abs(n.z) + 1e-8);
    if (n.z < 0.0) {
        vec2 s = vec2(n.x >= 0.0 ? 1.0 : -1.0, n.y >= 0.0 ? 1.0 : -1.0);
        n.xy = (1.0 - abs(n.yx)) * s;
    }
    return n.xy * 0.5 + 0.5;
}

vec3 octDecode(vec2 f) {
    f = f * 2.0 - 1.0;
    vec3 n = vec3(f.x, f.y, 1.0 - abs(f.x) - abs(f.y));
    float t = clamp(-n.z, 0.0, 1.0);
    n.x += (n.x >= 0.0) ? -t : t;
    n.y += (n.y >= 0.0) ? -t : t;
    return normalize(n);
}

uint guideCellIndex(vec3 p, vec3 d) {
    ivec3 c = clamp(ivec3(floor((p + 1.0) * 8.0)), ivec3(0), ivec3(15));
    ivec2 o = clamp(ivec2(floor(octEncode(d) * 4.0)), ivec2(0), ivec2(3));
    return uint(((c.z * 16 + c.y) * 16 + c.x) * 16 + (o.y * 4 + o.x));
}

void depositGuide(vec3 p, vec3 d, float lum) {
    if (lum <= 1e-4 || isnan(lum) || isinf(lum)) return;
    uint idx = guideCellIndex(p, d);
    uint q = min(uint(lum * 64.0), 65535u);
    atomicAdd(guideTree[idx], q);
}

vec3 sampleGuidedDir(vec3 p, vec3 n, vec2 u, out float pdfGuide) {
    ivec3 c = clamp(ivec3(floor((p + 1.0) * 8.0)), ivec3(0), ivec3(15));
    uint base = uint(((c.z * 16 + c.y) * 16 + c.x) * 16);
    float weights[16];
    float sumW = 0.0;
    for (int i = 0; i < 16; ++i) {
        vec2 uv = (vec2(i & 3, i >> 2) + 0.5) * 0.25;
        vec3 dir = octDecode(uv);
        float w = (dot(dir, n) > 0.0) ? float(guideTree[base + uint(i)]) + 1.0 : 0.0;
        weights[i] = w;
        sumW += w;
    }
    if (sumW <= 1e-5) {
        pdfGuide = 0.0;
        return n;
    }
    float target = u.x * sumW;
    float acc = 0.0;
    int chosen = 0;
    for (int i = 0; i < 16; ++i) {
        acc += weights[i];
        if (target <= acc) { chosen = i; break; }
    }
    vec2 sub = vec2(chosen & 3, chosen >> 2) + vec2(fract(u.x * 16.0), u.y);
    vec3 outDir = octDecode(sub * 0.25);
    pdfGuide = (weights[chosen] / sumW) * (16.0 / (4.0 * PI));
    return normalize(outDir);
}

struct HitRecord {
    float t;
    vec3 p;
    vec3 ng;
    vec3 ns;
    vec2 bary;
    uint matId;
    uint triIdx;
    bool hit;
};

// Woop Watertight Ray-Triangle Intersection
bool intersectTriangleWatertight(vec3 ro, vec3 rd, uint idx, float tMax, out float tHit, out float uOut, out float vOut) {
    Triangle tri = tris[idx];
    vec3 p0 = tri.v0.xyz;
    vec3 p1 = p0 + tri.e1.xyz;
    vec3 p2 = p0 + tri.e2.xyz;

    vec3 absD = abs(rd);
    int kz = (absD.x > absD.y && absD.x > absD.z) ? 0 : (absD.y > absD.z ? 1 : 2);
    int kx = (kz + 1) % 3;
    int ky = (kx + 1) % 3;
    if (rd[kz] < 0.0) { int tmp = kx; kx = ky; ky = tmp; }

    float invDz = 1.0 / rd[kz];
    float Sx = rd[kx] * invDz;
    float Sy = rd[ky] * invDz;
    float Sz = invDz;

    vec3 A = p0 - ro;
    vec3 B = p1 - ro;
    vec3 C = p2 - ro;

    float Ax = A[kx] - Sx * A[kz];
    float Ay = A[ky] - Sy * A[kz];
    float Bx = B[kx] - Sx * B[kz];
    float By = B[ky] - Sy * B[kz];
    float Cx = C[kx] - Sx * C[kz];
    float Cy = C[ky] - Sy * C[kz];

    float U = Cx * By - Cy * Bx;
    float V = Ax * Cy - Ay * Cx;
    float W = Bx * Ay - By * Ax;

    if ((U < 0.0 || V < 0.0 || W < 0.0) && (U > 0.0 || V > 0.0 || W > 0.0)) return false;
    float det = U + V + W;
    if (det == 0.0) return false;

    float Az = Sz * A[kz];
    float Bz = Sz * B[kz];
    float Cz = Sz * C[kz];
    float T = U * Az + V * Bz + W * Cz;

    float invDet = 1.0 / det;
    tHit = T * invDet;
    if (tHit <= 1e-4 || tHit >= tMax) return false;
    uOut = V * invDet;
    vOut = W * invDet;
    return true;
}

bool intersectAABB(vec3 ro, vec3 invD, vec3 mn, vec3 mx, float tMax, out float tNear) {
    vec3 t0 = (mn - ro) * invD;
    vec3 t1 = (mx - ro) * invD;
    vec3 tMin = min(t0, t1);
    vec3 tMaxV = max(t0, t1);
    tNear = max(max(tMin.x, tMin.y), tMin.z);
    float tFar = min(min(tMaxV.x, tMaxV.y), tMaxV.z);
    return tFar >= max(tNear, 0.0) && tNear < tMax;
}

HitRecord traceSBVH(vec3 ro, vec3 rd) {
    HitRecord best;
    best.t = 1e30;
    best.hit = false;
    best.matId = 0u;
    best.triIdx = 0u;
    best.bary = vec2(0.0);
    if (params.triCount <= 0) return best;

    vec3 invD = 1.0 / vec3(
        abs(rd.x) > 1e-8 ? rd.x : 1e-8,
        abs(rd.y) > 1e-8 ? rd.y : 1e-8,
        abs(rd.z) > 1e-8 ? rd.z : 1e-8
    );

    uint stack[16];
    int sp = 0;
    stack[sp++] = 0u;

    while (sp > 0) {
        uint idx = stack[--sp];
        SBVHNode n = nodes[idx];
        float tBox;
        if (!intersectAABB(ro, invD, n.boundsMin.xyz, n.boundsMax.xyz, best.t, tBox)) continue;

        if (n.meta.y != 0u) {
            uint off = floatBitsToUint(n.boundsMin.w);
            uint cnt = floatBitsToUint(n.boundsMax.w);
            for (uint i = 0u; i < cnt; ++i) {
                float th, u, v;
                if (intersectTriangleWatertight(ro, rd, off + i, best.t, th, u, v)) {
                    best.t = th;
                    best.hit = true;
                    best.triIdx = off + i;
                    best.bary = vec2(u, v);
                    Triangle tr = tris[best.triIdx];
                    best.matId = floatBitsToUint(tr.v0.w);
                    best.p = ro + rd * th;
                    best.ng = normalize(cross(tr.e1.xyz, tr.e2.xyz));
                    float w = 1.0 - u - v;
                    best.ns = normalize(tr.n0.xyz * w + tr.n1.xyz * u + tr.n2.xyz * v);
                    if (dot(best.ng, rd) > 0.0) best.ng = -best.ng;
                }
            }
        } else {
            uint l = floatBitsToUint(n.boundsMin.w);
            uint r = floatBitsToUint(n.boundsMax.w);
            float tl, trT;
            bool hl = intersectAABB(ro, invD, nodes[l].boundsMin.xyz, nodes[l].boundsMax.xyz, best.t, tl);
            bool hr = intersectAABB(ro, invD, nodes[r].boundsMin.xyz, nodes[r].boundsMax.xyz, best.t, trT);
            if (hl && hr) {
                if (tl < trT) {
                    if (sp < 16) stack[sp++] = r;
                    if (sp < 16) stack[sp++] = l;
                } else {
                    if (sp < 16) stack[sp++] = l;
                    if (sp < 16) stack[sp++] = r;
                }
            } else if (hl && sp < 16) {
                stack[sp++] = l;
            } else if (hr && sp < 16) {
                stack[sp++] = r;
            }
        }
    }
    return best;
}

bool isOccluded(vec3 ro, vec3 rd, float maxDist) {
    HitRecord h = traceSBVH(ro, rd);
    return h.hit && h.t < maxDist - 1e-3;
}

void buildCameraRay(uvec2 pix, vec2 jitter, int rSize, out vec3 ro, out vec3 rd) {
    vec2 uv = (vec2(pix) + jitter) / float(rSize) * 2.0 - 1.0;
    uv.y = -uv.y;
    float tanHalf = tan(radians(params.camPos.w) * 0.5);
    vec3 dirLocal = normalize(vec3(uv.x * tanHalf, uv.y * tanHalf, -1.0));

    float rx = radians(params.camRot.x);
    float ry = radians(params.camRot.y);
    float rz = radians(params.camRot.z);

    float cx = cos(rx), sx = sin(rx);
    float cy = cos(ry), sy = sin(ry);
    float cz = cos(rz), sz = sin(rz);

    vec3 d1 = vec3(dirLocal.x * cz - dirLocal.y * sz, dirLocal.x * sz + dirLocal.y * cz, dirLocal.z);
    vec3 d2 = vec3(d1.x, d1.y * cx - d1.z * sx, d1.y * sx + d1.z * cx);
    rd = normalize(vec3(d2.x * cy + d2.z * sy, d2.y, -d2.x * sy + d2.z * cy));
    ro = params.camPos.xyz;
}

vec3 evalAlbedo(HitRecord h, Material m) {
    if (m.optical.y > 1.5) {
        int cx = int(floor((h.p.x + 1.0) * 4.0));
        int cy = int(floor((h.p.y + 1.0) * 4.0));
        return (((cx + cy) & 1) == 0) ? vec3(0.86) : vec3(0.14);
    }
    return m.albedoRough.rgb;
}

vec3 sampleCosineHemisphere(vec3 n, vec2 u) {
    float r = sqrt(u.x);
    float phi = 2.0 * PI * u.y;
    vec3 up = abs(n.z) < 0.999 ? vec3(0, 0, 1) : vec3(1, 0, 0);
    vec3 t = normalize(cross(up, n));
    vec3 b = cross(n, t);
    return normalize(t * (r * cos(phi)) + b * (r * sin(phi)) + n * sqrt(max(0.0, 1.0 - u.x)));
}

float fresnelDielectric(float cosI, float etaI, float etaT) {
    cosI = clamp(cosI, -1.0, 1.0);
    if (cosI < 0.0) {
        float tmp = etaI; etaI = etaT; etaT = tmp;
        cosI = -cosI;
    }
    float sinT = etaI / etaT * sqrt(max(0.0, 1.0 - cosI * cosI));
    if (sinT >= 1.0) return 1.0;
    float cosT = sqrt(max(0.0, 1.0 - sinT * sinT));
    float rPar = ((etaT * cosI) - (etaI * cosT)) / ((etaT * cosI) + (etaI * cosT));
    float rPer = ((etaI * cosI) - (etaT * cosT)) / ((etaI * cosI) + (etaT * cosT));
    return 0.5 * (rPar * rPar + rPer * rPer);
}

vec3 evalBRDF(HitRecord h, vec3 wo, vec3 wi, Material m) {
    vec3 alb = evalAlbedo(h, m);
    float rough = clamp(m.albedoRough.w, 0.02, 1.0);
    vec3 H = normalize(wo + wi);
    float ndh = max(0.0, dot(h.ns, H));
    float a2 = rough * rough * rough * rough;
    float denom = ndh * ndh * (a2 - 1.0) + 1.0;
    float D = a2 / max(PI * denom * denom, 1e-5);
    vec3 F0 = mix(vec3(0.04), alb, m.emitMetallic.w);
    vec3 F = F0 + (1.0 - F0) * pow(1.0 - max(0.0, dot(H, wo)), 5.0);
    return (1.0 - m.emitMetallic.w) * (alb / PI) + (D * F * 0.25);
}

vec3 evalDirectNEE(HitRecord h, vec3 wo, Material m, vec2 uLight, float uPick) {
    if (params.lightCount <= 0) return vec3(0.0);
    int chosen = 0;
    for (int i = 0; i < params.lightCount; ++i) {
        if (uPick <= lightCdf[i].cdf) { chosen = i; break; }
    }
    LightCDFEntry le = lightCdf[chosen];
    Triangle lt = tris[le.triIndex];
    float su = sqrt(uLight.x);
    vec2 bary = vec2(1.0 - su, uLight.y * su);
    vec3 lp = lt.v0.xyz + lt.e1.xyz * bary.x + lt.e2.xyz * bary.y;
    vec3 ln = normalize(cross(lt.e1.xyz, lt.e2.xyz));

    vec3 toL = lp - h.p;
    float dist2 = dot(toL, toL);
    float dist = sqrt(dist2);
    vec3 wi = toL / max(dist, 1e-5);
    float cosSurf = max(0.0, dot(h.ns, wi));
    float cosLight = max(0.0, dot(ln, -wi));
    if (cosSurf <= 0.0 || cosLight <= 0.0) return vec3(0.0);
    if (isOccluded(h.p + h.ng * 1e-3, wi, dist)) return vec3(0.0);

    Material lm = mats[floatBitsToUint(lt.v0.w)];
    vec3 brdf = evalBRDF(h, wo, wi, m);
    float pdfArea = 1.0 / max(le.area, 1e-6);
    float G = (cosSurf * cosLight) / max(dist2, 1e-4);
    return lm.emitMetallic.rgb * brdf * G / pdfArea;
}

float luminance(vec3 c) {
    return dot(c, vec3(0.2126, 0.7152, 0.0722));
}

// Primary-sample-driven path tracer capturing reconnection state (x1, x2, h1, rough1)
struct PathInfo {
    vec3 L;
    vec4 bounceThru;
    vec3 x1;
    vec3 n1;
    vec3 x2;
    vec3 n2;
    vec3 L_from_x2;
    float rough1;
    bool hasX2;
    bool isSpec;
};

PathInfo tracePathFromRay(vec3 ro, vec3 rd, vec3 initBeta, vec4 U[4], int startBounce, uint tailSeed) {
    PathInfo info;
    info.L = vec3(0.0);
    info.bounceThru = vec4(0.0);
    info.hasX2 = false;
    info.isSpec = false;
    info.rough1 = 1.0;

    vec3 beta = initBeta;
    uint rng = tailSeed;

    for (int b = startBounce; b < params.maxBounces; ++b) {
        vec4 ub = (b < 4) ? U[b] : vec4(rand01(rng), rand01(rng), rand01(rng), rand01(rng));
        HitRecord h = traceSBVH(ro, rd);
        if (!h.hit) break;

        Material m = mats[h.matId];
        if (b == 0) {
            info.x1 = h.p;
            info.n1 = h.ns;
            info.rough1 = m.albedoRough.w;
            info.isSpec = (m.albedoRough.w <= params.memltRough);
        } else if (b == 1 && m.albedoRough.w > params.memltRough) {
            info.x2 = h.p;
            info.n2 = h.ns;
            info.hasX2 = true;
        }

        if (b == 0 && luminance(m.emitMetallic.rgb) > 0.0) {
            info.L += beta * m.emitMetallic.rgb;
            break;
        }

        if (m.optical.y > 0.5 && m.optical.y < 1.5) {
            float ior = m.optical.x;
            if (params.spectralDispersion != 0) {
                ior += (ub.z - 0.5) * (0.08 / max(params.abbeNumber * 0.02, 0.2));
            }
            bool entering = dot(rd, h.ns) < 0.0;
            vec3 n = entering ? h.ns : -h.ns;
            float eta = entering ? (1.0 / ior) : ior;
            float F = fresnelDielectric(max(0.0, dot(-rd, n)), 1.0, ior);
            if (ub.x < F) {
                rd = reflect(rd, n);
                ro = h.p + n * 1e-3;
            } else {
                vec3 refr = refract(rd, n, eta);
                if (dot(refr, refr) < 1e-4) {
                    rd = reflect(rd, n);
                    ro = h.p + n * 1e-3;
                } else {
                    rd = normalize(refr);
                    ro = h.p - n * 1e-3;
                }
            }
            beta *= m.albedoRough.rgb;
        } else {
            vec3 nee = evalDirectNEE(h, -rd, m, ub.zw, fract(ub.x + ub.y));
            vec3 contrib = beta * nee;
            info.L += contrib;
            if (b >= 1) info.L_from_x2 += contrib;
            if (params.guiding2D != 0 && b == 0) {
                depositGuide(h.p, rd, luminance(nee));
            }

            vec3 alb = evalAlbedo(h, m);
            vec3 nextD = sampleCosineHemisphere(h.ns, ub.xy);
            if (params.guiding2D != 0 && b > 0 && ub.w < 0.5) {
                float pdfG;
                vec3 gd = sampleGuidedDir(h.p, h.ns, ub.xy, pdfG);
                if (pdfG > 1e-4) {
                    float pdfCos = max(0.0, dot(h.ns, gd)) / PI;
                    float mis = pdfG / max(pdfG + pdfCos, 1e-4);
                    nextD = gd;
                    beta *= mis;
                }
            }
            if (m.emitMetallic.w > 0.5) {
                vec3 refl = reflect(rd, h.ns);
                nextD = normalize(mix(refl, nextD, m.albedoRough.w * m.albedoRough.w));
            }
            beta *= alb;
            ro = h.p + h.ng * 1e-3;
            rd = nextD;
        }

        if (b < 4) info.bounceThru[b] = length(info.L);
        if (b >= params.rrStart) {
            float pSurv = clamp(max(beta.r, max(beta.g, beta.b)), 0.05, params.rrMax);
            if (ub.w > pSurv) break;
            beta /= pSurv;
        }
    }
    info.L = clamp(info.L, vec3(0.0), vec3(500.0));
    return info;
}

PathInfo tracePathFromU(uvec2 pix, vec4 U[4], uint tailSeed) {
    vec3 ro, rd;
    buildCameraRay(pix, r2BlueNoise(pix, 0u), params.res, ro, rd);
    return tracePathFromRay(ro, rd, vec3(1.0), U, 0, tailSeed);
}

// Hybrid Reconnection + Half-Vector Copy Shift Operator T_k
vec3 evalHybridShiftMIS(uvec2 centerPix, uvec2 nbPix, PathInfo centerInfo, vec4 U[4], uint tailSeed) {
    if (nbPix.x >= uint(params.res) || nbPix.y >= uint(params.res)) return vec3(0.0);

    // 1. Try fast geometric reconnection at x2 if both vertices are non-specular
    if (centerInfo.hasX2 && !centerInfo.isSpec) {
        vec3 ro, rd;
        buildCameraRay(nbPix, r2BlueNoise(nbPix, 0u), params.res, ro, rd);
        HitRecord y1 = traceSBVH(ro, rd);
        if (y1.hit) {
            Material my1 = mats[y1.matId];
            if (my1.albedoRough.w > params.memltRough) {
                vec3 dirC = centerInfo.x2 - centerInfo.x1;
                vec3 dirN = centerInfo.x2 - y1.p;
                float dC2 = dot(dirC, dirC);
                float dN2 = dot(dirN, dirN);
                float dN = sqrt(max(dN2, 1e-8));
                vec3 wiN = dirN / dN;
                vec3 wiC = normalize(dirC);

                if (!isOccluded(y1.p + y1.ng * 1e-3, wiN, dN)) {
                    float cosY = max(0.0, dot(y1.ns, wiN));
                    float cosX2_N = max(0.0, dot(centerInfo.n2, -wiN));
                    float cosX2_C = max(0.0, dot(centerInfo.n2, -wiC));
                    float J = (cosX2_N * max(dC2, 1e-6)) / max(cosX2_C * dN2, 1e-6);
                    J = clamp(J, 0.0, 10.0);

                    vec3 fShift = evalDirectNEE(y1, -rd, my1, U[0].zw, fract(U[0].x + U[0].y))
                                + evalBRDF(y1, -rd, wiN, my1) * cosY * centerInfo.L_from_x2;
                    float p0 = max(length(centerInfo.L), 1e-5);
                    float p1 = max(length(fShift) * J, 1e-5);
                    float wFwd = p0 / (p0 + p1);
                    float wRev = p1 / (p0 + p1);
                    return wFwd * centerInfo.L - wRev * fShift * J;
                }
            }
        }
    }

    // 2. Fallback: Half-Vector / Primary-Sample Replay for specular chains
    PathInfo shiftInfo = tracePathFromU(nbPix, U, tailSeed);
    return 0.5 * (centerInfo.L - shiftInfo.L);
}
