#include "scene_io.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <map>
#include <sstream>

namespace cvk {

namespace {

struct V3 {
    float x, y, z;
};
inline V3 operator+(V3 a, V3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
inline V3 operator-(V3 a, V3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
inline V3 operator*(V3 a, float s) { return {a.x * s, a.y * s, a.z * s}; }
inline V3 cross(V3 a, V3 b) {
    return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}
inline float dot(V3 a, V3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline float length(V3 a) { return std::sqrt(dot(a, a)); }
inline V3 normalize(V3 a) {
    float l = length(a);
    return l > 1e-8f ? a * (1.0f / l) : V3{0.0f, 1.0f, 0.0f};
}

inline float uintBitsAsFloat(uint32_t u) {
    float f;
    std::memcpy(&f, &u, 4);
    return f;
}

void pushTriangle(std::vector<Triangle>& tris, V3 p0, V3 p1, V3 p2, V3 n0, V3 n1, V3 n2, uint32_t matId) {
    V3 e1 = p1 - p0;
    V3 e2 = p2 - p0;
    float area = 0.5f * length(cross(e1, e2));
    Triangle t{};
    t.v0 = {p0.x, p0.y, p0.z, uintBitsAsFloat(matId)};
    t.e1 = {e1.x, e1.y, e1.z, area};
    t.e2 = {e2.x, e2.y, e2.z, 0.0f};
    t.n0 = {n0.x, n0.y, n0.z, 0.0f};
    t.n1 = {n1.x, n1.y, n1.z, 0.0f};
    t.n2 = {n2.x, n2.y, n2.z, 0.0f};
    tris.push_back(t);
}

void pushQuad(std::vector<Triangle>& tris, V3 a, V3 b, V3 c, V3 d, uint32_t matId) {
    V3 n = normalize(cross(b - a, c - a));
    pushTriangle(tris, a, b, c, n, n, n, matId);
    pushTriangle(tris, a, c, d, n, n, n, matId);
}

void pushCuboid(std::vector<Triangle>& tris, V3 center, V3 halfExtents, float yawDeg, uint32_t matId) {
    float rad = yawDeg * 3.14159265359f / 180.0f;
    float cs = std::cos(rad), sn = std::sin(rad);
    auto rot = [&](V3 p) -> V3 {
        return {
            center.x + p.x * cs - p.z * sn,
            center.y + p.y,
            center.z + p.x * sn + p.z * cs
        };
    };
    float hx = halfExtents.x, hy = halfExtents.y, hz = halfExtents.z;
    V3 c[8] = {
        rot({-hx, -hy, -hz}), rot({+hx, -hy, -hz}), rot({+hx, +hy, -hz}), rot({-hx, +hy, -hz}),
        rot({-hx, -hy, +hz}), rot({+hx, -hy, +hz}), rot({+hx, +hy, +hz}), rot({-hx, +hy, +hz})
    };
    pushQuad(tris, c[0], c[3], c[2], c[1], matId); // -Z
    pushQuad(tris, c[4], c[5], c[6], c[7], matId); // +Z
    pushQuad(tris, c[0], c[4], c[7], c[3], matId); // -X
    pushQuad(tris, c[1], c[2], c[6], c[5], matId); // +X
    pushQuad(tris, c[0], c[1], c[5], c[4], matId); // -Y
    pushQuad(tris, c[3], c[7], c[6], c[2], matId); // +Y
}

void pushSubdivIcosphere(std::vector<Triangle>& tris, V3 center, float radius, int subdiv, uint32_t matId) {
    const float t = (1.0f + std::sqrt(5.0f)) * 0.5f;
    std::vector<V3> verts = {
        normalize({-1,  t,  0}), normalize({ 1,  t,  0}), normalize({-1, -t,  0}), normalize({ 1, -t,  0}),
        normalize({ 0, -1,  t}), normalize({ 0,  1,  t}), normalize({ 0, -1, -t}), normalize({ 0,  1, -t}),
        normalize({ t,  0, -1}), normalize({ t,  0,  1}), normalize({-t,  0, -1}), normalize({-t,  0,  1})
    };
    struct Face { uint32_t a, b, c; };
    std::vector<Face> faces = {
        {0,11,5}, {0,5,1}, {0,1,7}, {0,7,10}, {0,10,11},
        {1,5,9}, {5,11,4}, {11,10,2}, {10,7,6}, {7,1,8},
        {3,9,4}, {3,4,2}, {3,2,6}, {3,6,8}, {3,8,9},
        {4,9,5}, {2,4,11}, {6,2,10}, {8,6,7}, {9,8,1}
    };

    for (int s = 0; s < subdiv; ++s) {
        std::map<uint64_t, uint32_t> midCache;
        auto getMid = [&](uint32_t i0, uint32_t i1) -> uint32_t {
            uint64_t key = i0 < i1 ? ((uint64_t(i0) << 32) | i1) : ((uint64_t(i1) << 32) | i0);
            auto it = midCache.find(key);
            if (it != midCache.end()) return it->second;
            V3 m = normalize((verts[i0] + verts[i1]) * 0.5f);
            uint32_t idx = static_cast<uint32_t>(verts.size());
            verts.push_back(m);
            midCache[key] = idx;
            return idx;
        };
        std::vector<Face> next;
        next.reserve(faces.size() * 4);
        for (const auto& f : faces) {
            uint32_t ab = getMid(f.a, f.b);
            uint32_t bc = getMid(f.b, f.c);
            uint32_t ca = getMid(f.c, f.a);
            next.push_back({f.a, ab, ca});
            next.push_back({f.b, bc, ab});
            next.push_back({f.c, ca, bc});
            next.push_back({ab, bc, ca});
        }
        faces = std::move(next);
    }

    for (const auto& f : faces) {
        V3 n0 = verts[f.a], n1 = verts[f.b], n2 = verts[f.c];
        pushTriangle(tris,
                     center + n0 * radius,
                     center + n1 * radius,
                     center + n2 * radius,
                     n0, n1, n2, matId);
    }
}

uint32_t triMatId(const Triangle& t) {
    uint32_t u;
    std::memcpy(&u, &t.v0.w, 4);
    return u;
}

} // namespace

void rebuildLightCDF(SceneData& scene) {
    scene.lightCDF.clear();
    float totalPower = 0.0f;
    for (uint32_t i = 0; i < static_cast<uint32_t>(scene.triangles.size()); ++i) {
        const auto& t = scene.triangles[i];
        uint32_t mid = triMatId(t);
        if (mid >= scene.materials.size()) continue;
        const auto& m = scene.materials[mid];
        float lum = 0.2126f * m.emitMetallic.x + 0.7152f * m.emitMetallic.y + 0.0722f * m.emitMetallic.z;
        if (lum > 1e-5f && t.e1.w > 1e-8f) {
            float p = lum * t.e1.w;
            totalPower += p;
            scene.lightCDF.push_back({i, totalPower, t.e1.w, p});
        }
    }
    if (totalPower > 0.0f) {
        for (auto& e : scene.lightCDF) {
            e.cdf /= totalPower;
        }
        scene.lightCDF.back().cdf = 1.0f;
    }
}

SceneData createDefaultCornellBox(float lightPower, float lightSize) {
    SceneData s;
    s.isExternalScene = false;
    s.sceneName = "CornellBox_Default";

    // 0: White Wall (r=1)
    s.materials.push_back({{0.78f, 0.78f, 0.78f, 1.0f}, {0, 0, 0, 0}, {1.5f, 0.0f, 50.0f, 0}});
    // 1: Red Left Wall (r=1)
    s.materials.push_back({{0.82f, 0.12f, 0.10f, 1.0f}, {0, 0, 0, 0}, {1.5f, 0.0f, 50.0f, 0}});
    // 2: Green Right Wall (r=1)
    s.materials.push_back({{0.14f, 0.76f, 0.16f, 1.0f}, {0, 0, 0, 0}, {1.5f, 0.0f, 50.0f, 0}});
    // 3: Checkerboard Back Wall (r=0.25, 8x8)
    s.materials.push_back({{0.80f, 0.80f, 0.80f, 0.25f}, {0, 0, 0, 0}, {1.5f, 2.0f, 50.0f, 0}});
    // 4: Ceiling Area Light
    s.materials.push_back({{1.0f, 1.0f, 1.0f, 1.0f}, {lightPower, lightPower * 0.94f, lightPower * 0.82f, 0}, {1.0f, 0.0f, 50.0f, 0}});
    // 5: Metallic Golden Cuboid (r=0.5, metallic=1.0)
    s.materials.push_back({{0.92f, 0.72f, 0.26f, 0.50f}, {0, 0, 0, 1.0f}, {1.5f, 0.0f, 50.0f, 0}});
    // 6: Dielectric Icosphere (r=0, IOR=2.0)
    s.materials.push_back({{0.98f, 0.99f, 1.0f, 0.00f}, {0, 0, 0, 0.0f}, {2.0f, 1.0f, 42.0f, 0}});

    // Box [-1, 1]^3
    pushQuad(s.triangles, {-1,-1,-1}, {-1,-1, 1}, {-1, 1, 1}, {-1, 1,-1}, 1); // Left (-X)
    pushQuad(s.triangles, { 1,-1, 1}, { 1,-1,-1}, { 1, 1,-1}, { 1, 1, 1}, 2); // Right (+X)
    pushQuad(s.triangles, {-1,-1, 1}, { 1,-1, 1}, { 1,-1,-1}, {-1,-1,-1}, 0); // Floor (-Y)
    pushQuad(s.triangles, {-1, 1,-1}, { 1, 1,-1}, { 1, 1, 1}, {-1, 1, 1}, 0); // Ceiling (+Y)
    pushQuad(s.triangles, {-1,-1,-1}, { 1,-1,-1}, { 1, 1,-1}, {-1, 1,-1}, 3); // Back (-Z, Checkerboard)

    float hs = std::clamp(lightSize, 0.1f, 0.95f);
    pushQuad(s.triangles, {-hs, 0.996f, -hs}, {hs, 0.996f, -hs}, {hs, 0.996f, hs}, {-hs, 0.996f, hs}, 4);

    // Rotated golden cuboid on left-back
    pushCuboid(s.triangles, {-0.38f, -0.45f, -0.28f}, {0.28f, 0.55f, 0.28f}, 24.0f, 5);

    // Subdiv-4 smooth-shaded dielectric icosphere (5,120 tris) on right-front
    pushSubdivIcosphere(s.triangles, {0.36f, -0.62f, 0.18f}, 0.38f, 4, 6);

    rebuildLightCDF(s);
    return s;
}

bool loadOBJFromMemory(const std::string& objText, const std::string& mtlText, SceneData& outScene, std::string& err) {
    std::map<std::string, uint32_t> matMap;
    outScene.materials.clear();
    outScene.triangles.clear();
    outScene.isExternalScene = true;
    outScene.sceneName = "Imported_OBJ";

    // Default material 0
    outScene.materials.push_back({{0.8f, 0.8f, 0.8f, 0.4f}, {0, 0, 0, 0}, {1.5f, 0, 50, 0}});
    matMap["default"] = 0;

    if (!mtlText.empty()) {
        std::istringstream mss(mtlText);
        std::string line;
        int curMat = -1;
        while (std::getline(mss, line)) {
            std::istringstream ls(line);
            std::string kw;
            ls >> kw;
            if (kw == "newmtl") {
                std::string name;
                ls >> name;
                curMat = static_cast<int>(outScene.materials.size());
                outScene.materials.push_back({{0.8f, 0.8f, 0.8f, 0.4f}, {0, 0, 0, 0}, {1.5f, 0, 50, 0}});
                matMap[name] = static_cast<uint32_t>(curMat);
            } else if (curMat >= 0) {
                auto& m = outScene.materials[curMat];
                if (kw == "Kd") ls >> m.albedoRough.x >> m.albedoRough.y >> m.albedoRough.z;
                else if (kw == "Ke") ls >> m.emitMetallic.x >> m.emitMetallic.y >> m.emitMetallic.z;
                else if (kw == "Ni") ls >> m.optical.x;
                else if (kw == "Ns") {
                    float ns = 100.0f;
                    ls >> ns;
                    m.albedoRough.w = std::clamp(std::sqrt(2.0f / (ns + 2.0f)), 0.0f, 1.0f);
                }
            }
        }
    }

    std::vector<V3> pos, norm;
    std::istringstream oss(objText);
    std::string line;
    uint32_t activeMat = 0;

    while (std::getline(oss, line)) {
        if (line.empty() || line[0] == '#') continue;
        std::istringstream ls(line);
        std::string kw;
        ls >> kw;
        if (kw == "v") {
            V3 p{};
            ls >> p.x >> p.y >> p.z;
            pos.push_back(p);
        } else if (kw == "vn") {
            V3 n{};
            ls >> n.x >> n.y >> n.z;
            norm.push_back(normalize(n));
        } else if (kw == "usemtl") {
            std::string name;
            ls >> name;
            auto it = matMap.find(name);
            activeMat = (it != matMap.end()) ? it->second : 0;
        } else if (kw == "f") {
            std::vector<int> vIdx, nIdx;
            std::string tok;
            while (ls >> tok) {
                int vi = 0, ti = 0, ni = 0;
                size_t s1 = tok.find('/');
                if (s1 == std::string::npos) {
                    vi = std::stoi(tok);
                } else {
                    vi = std::stoi(tok.substr(0, s1));
                    size_t s2 = tok.find('/', s1 + 1);
                    if (s2 == std::string::npos) {
                        if (s1 + 1 < tok.size()) ti = std::stoi(tok.substr(s1 + 1));
                    } else {
                        if (s2 > s1 + 1) ti = std::stoi(tok.substr(s1 + 1, s2 - s1 - 1));
                        if (s2 + 1 < tok.size()) ni = std::stoi(tok.substr(s2 + 1));
                    }
                }
                (void)ti;
                if (vi < 0) vi = static_cast<int>(pos.size()) + vi + 1;
                if (ni < 0) ni = static_cast<int>(norm.size()) + ni + 1;
                vIdx.push_back(vi - 1);
                nIdx.push_back(ni - 1);
            }
            for (size_t k = 1; k + 1 < vIdx.size(); ++k) {
                int i0 = vIdx[0], i1 = vIdx[k], i2 = vIdx[k + 1];
                if (i0 < 0 || i1 < 0 || i2 < 0 ||
                    i0 >= static_cast<int>(pos.size()) ||
                    i1 >= static_cast<int>(pos.size()) ||
                    i2 >= static_cast<int>(pos.size())) continue;
                V3 fn = normalize(cross(pos[i1] - pos[i0], pos[i2] - pos[i0]));
                V3 n0 = (nIdx[0] >= 0 && nIdx[0] < static_cast<int>(norm.size())) ? norm[nIdx[0]] : fn;
                V3 n1 = (nIdx[k] >= 0 && nIdx[k] < static_cast<int>(norm.size())) ? norm[nIdx[k]] : fn;
                V3 n2 = (nIdx[k + 1] >= 0 && nIdx[k + 1] < static_cast<int>(norm.size())) ? norm[nIdx[k + 1]] : fn;
                pushTriangle(outScene.triangles, pos[i0], pos[i1], pos[i2], n0, n1, n2, activeMat);
            }
        }
    }

    if (outScene.triangles.empty()) {
        err = "OBJ contained 0 valid triangles.";
        return false;
    }
    rebuildLightCDF(outScene);
    return true;
}

bool loadGLBFromBytes(const std::vector<uint8_t>& glbBytes, SceneData& outScene, std::string& err) {
    if (glbBytes.size() < 20) {
        err = "GLB file too small.";
        return false;
    }
    uint32_t magic = 0, version = 0;
    std::memcpy(&magic, glbBytes.data(), 4);
    std::memcpy(&version, glbBytes.data() + 4, 4);
    if (magic != 0x46546C67u || version != 2) {
        err = "Unsupported GLB header (expected glTF 2.0 binary).";
        return false;
    }

    size_t off = 12;
    std::string jsonStr;
    const uint8_t* binPtr = nullptr;
    size_t binSize = 0;

    while (off + 8 <= glbBytes.size()) {
        uint32_t chunkLen = 0, chunkType = 0;
        std::memcpy(&chunkLen, glbBytes.data() + off, 4);
        std::memcpy(&chunkType, glbBytes.data() + off + 4, 4);
        off += 8;
        if (off + chunkLen > glbBytes.size()) break;
        if (chunkType == 0x4E4F534Au) { // JSON
            jsonStr.assign(reinterpret_cast<const char*>(glbBytes.data() + off), chunkLen);
        } else if (chunkType == 0x004E4942u) { // BIN
            binPtr = glbBytes.data() + off;
            binSize = chunkLen;
        }
        off += chunkLen;
    }

    if (jsonStr.empty() || !binPtr) {
        err = "GLB missing JSON or BIN chunk.";
        return false;
    }

    // Minimal robust JSON extraction for bufferViews, accessors, and first mesh primitives
    auto findArray = [&](const std::string& key) -> std::string {
        auto pos = jsonStr.find("\"" + key + "\"");
        if (pos == std::string::npos) return {};
        auto lb = jsonStr.find('[', pos);
        if (lb == std::string::npos) return {};
        int depth = 0;
        for (size_t i = lb; i < jsonStr.size(); ++i) {
            if (jsonStr[i] == '[') depth++;
            else if (jsonStr[i] == ']') {
                depth--;
                if (depth == 0) return jsonStr.substr(lb, i - lb + 1);
            }
        }
        return {};
    };

    auto splitObjects = [](const std::string& arr) {
        std::vector<std::string> objs;
        int depth = 0;
        size_t start = 0;
        for (size_t i = 0; i < arr.size(); ++i) {
            if (arr[i] == '{') {
                if (depth == 0) start = i;
                depth++;
            } else if (arr[i] == '}') {
                depth--;
                if (depth == 0) objs.push_back(arr.substr(start, i - start + 1));
            }
        }
        return objs;
    };

    auto getInt = [](const std::string& obj, const std::string& key, int defVal) -> int {
        auto p = obj.find("\"" + key + "\"");
        if (p == std::string::npos) return defVal;
        auto c = obj.find(':', p);
        if (c == std::string::npos) return defVal;
        return std::atoi(obj.c_str() + c + 1);
    };

    struct BView { int offset = 0; int length = 0; int stride = 0; };
    struct Acc { int bv = -1; int offset = 0; int compType = 5126; int count = 0; };

    std::vector<BView> bvs;
    for (const auto& o : splitObjects(findArray("bufferViews"))) {
        bvs.push_back({getInt(o, "byteOffset", 0), getInt(o, "byteLength", 0), getInt(o, "byteStride", 0)});
    }
    std::vector<Acc> accs;
    for (const auto& o : splitObjects(findArray("accessors"))) {
        accs.push_back({getInt(o, "bufferView", -1), getInt(o, "byteOffset", 0), getInt(o, "componentType", 5126), getInt(o, "count", 0)});
    }

    outScene.materials.clear();
    outScene.triangles.clear();
    outScene.isExternalScene = true;
    outScene.sceneName = "Imported_GLB";
    outScene.materials.push_back({{0.82f, 0.82f, 0.82f, 0.35f}, {0, 0, 0, 0}, {1.5f, 0, 50, 0}});

    auto meshes = splitObjects(findArray("meshes"));
    for (const auto& m : meshes) {
        auto primPos = m.find("\"primitives\"");
        if (primPos == std::string::npos) continue;
        auto lb = m.find('[', primPos);
        auto rb = m.find(']', lb);
        if (lb == std::string::npos || rb == std::string::npos) continue;
        for (const auto& prim : splitObjects(m.substr(lb, rb - lb + 1))) {
            int posAccIdx = getInt(prim, "POSITION", -1);
            int normAccIdx = getInt(prim, "NORMAL", -1);
            int indAccIdx = getInt(prim, "indices", -1);
            if (posAccIdx < 0 || posAccIdx >= static_cast<int>(accs.size())) continue;

            const Acc& pa = accs[posAccIdx];
            if (pa.bv < 0 || pa.bv >= static_cast<int>(bvs.size())) continue;
            const BView& pbv = bvs[pa.bv];
            size_t pStride = pbv.stride > 0 ? static_cast<size_t>(pbv.stride) : 12;
            size_t pBase = static_cast<size_t>(pbv.offset + pa.offset);
            if (pBase + pa.count * pStride > binSize) continue;

            auto readPos = [&](int idx) -> V3 {
                V3 v{};
                std::memcpy(&v, binPtr + pBase + idx * pStride, 12);
                return v;
            };
            auto readNorm = [&](int idx, V3 fallback) -> V3 {
                if (normAccIdx < 0 || normAccIdx >= static_cast<int>(accs.size())) return fallback;
                const Acc& na = accs[normAccIdx];
                if (na.bv < 0 || na.bv >= static_cast<int>(bvs.size())) return fallback;
                const BView& nbv = bvs[na.bv];
                size_t nStride = nbv.stride > 0 ? static_cast<size_t>(nbv.stride) : 12;
                size_t nBase = static_cast<size_t>(nbv.offset + na.offset);
                if (nBase + (idx + 1) * nStride > binSize) return fallback;
                V3 n{};
                std::memcpy(&n, binPtr + nBase + idx * nStride, 12);
                return normalize(n);
            };

            if (indAccIdx >= 0 && indAccIdx < static_cast<int>(accs.size())) {
                const Acc& ia = accs[indAccIdx];
                if (ia.bv < 0 || ia.bv >= static_cast<int>(bvs.size())) continue;
                const BView& ibv = bvs[ia.bv];
                size_t iBase = static_cast<size_t>(ibv.offset + ia.offset);
                auto readIdx = [&](int k) -> int {
                    if (ia.compType == 5123) {
                        uint16_t u = 0;
                        if (iBase + (k + 1) * 2 <= binSize) std::memcpy(&u, binPtr + iBase + k * 2, 2);
                        return u;
                    } else if (ia.compType == 5125) {
                        uint32_t u = 0;
                        if (iBase + (k + 1) * 4 <= binSize) std::memcpy(&u, binPtr + iBase + k * 4, 4);
                        return static_cast<int>(u);
                    }
                    return 0;
                };
                for (int k = 0; k + 2 < ia.count; k += 3) {
                    int i0 = readIdx(k), i1 = readIdx(k + 1), i2 = readIdx(k + 2);
                    if (i0 >= pa.count || i1 >= pa.count || i2 >= pa.count) continue;
                    V3 p0 = readPos(i0), p1 = readPos(i1), p2 = readPos(i2);
                    V3 fn = normalize(cross(p1 - p0, p2 - p0));
                    pushTriangle(outScene.triangles, p0, p1, p2, readNorm(i0, fn), readNorm(i1, fn), readNorm(i2, fn), 0);
                }
            } else {
                for (int k = 0; k + 2 < pa.count; k += 3) {
                    V3 p0 = readPos(k), p1 = readPos(k + 1), p2 = readPos(k + 2);
                    V3 fn = normalize(cross(p1 - p0, p2 - p0));
                    pushTriangle(outScene.triangles, p0, p1, p2, readNorm(k, fn), readNorm(k + 1, fn), readNorm(k + 2, fn), 0);
                }
            }
        }
    }

    if (outScene.triangles.empty()) {
        err = "GLB contained 0 valid triangles.";
        return false;
    }
    rebuildLightCDF(outScene);
    return true;
}

std::string exportSceneToOBJ(const SceneData& scene) {
    std::ostringstream oss;
    oss << "# Exported by Cornell Vulkan\n";
    uint32_t vIdx = 1;
    for (const auto& t : scene.triangles) {
        V3 p0{t.v0.x, t.v0.y, t.v0.z};
        V3 p1{t.v0.x + t.e1.x, t.v0.y + t.e1.y, t.v0.z + t.e1.z};
        V3 p2{t.v0.x + t.e2.x, t.v0.y + t.e2.y, t.v0.z + t.e2.z};
        oss << "v " << p0.x << " " << p0.y << " " << p0.z << "\n";
        oss << "v " << p1.x << " " << p1.y << " " << p1.z << "\n";
        oss << "v " << p2.x << " " << p2.y << " " << p2.z << "\n";
        oss << "f " << vIdx << " " << (vIdx + 1) << " " << (vIdx + 2) << "\n";
        vIdx += 3;
    }
    return oss.str();
}

// Self-contained lossless RGBA PNG encoder (zlib stored deflate blocks + CRC32 + Adler32)
std::vector<uint8_t> encodeLosslessPNG(int width, int height, const uint8_t* rgba8) {
    auto writeBE32 = [](std::vector<uint8_t>& out, uint32_t v) {
        out.push_back((v >> 24) & 0xFF);
        out.push_back((v >> 16) & 0xFF);
        out.push_back((v >> 8) & 0xFF);
        out.push_back(v & 0xFF);
    };
    auto crc32 = [](const uint8_t* data, size_t len) -> uint32_t {
        uint32_t crc = 0xFFFFFFFFu;
        for (size_t i = 0; i < len; ++i) {
            crc ^= data[i];
            for (int b = 0; b < 8; ++b) {
                crc = (crc & 1) ? ((crc >> 1) ^ 0xEDB88320u) : (crc >> 1);
            }
        }
        return ~crc;
    };
    auto writeChunk = [&](std::vector<uint8_t>& out, const char tag[4], const std::vector<uint8_t>& payload) {
        writeBE32(out, static_cast<uint32_t>(payload.size()));
        size_t tagPos = out.size();
        out.insert(out.end(), tag, tag + 4);
        out.insert(out.end(), payload.begin(), payload.end());
        uint32_t c = crc32(out.data() + tagPos, 4 + payload.size());
        writeBE32(out, c);
    };

    std::vector<uint8_t> png = {137, 80, 78, 71, 13, 10, 26, 10};

    std::vector<uint8_t> ihdr;
    writeBE32(ihdr, static_cast<uint32_t>(width));
    writeBE32(ihdr, static_cast<uint32_t>(height));
    ihdr.push_back(8); // bit depth
    ihdr.push_back(6); // RGBA
    ihdr.push_back(0);
    ihdr.push_back(0);
    ihdr.push_back(0);
    writeChunk(png, "IHDR", ihdr);

    // Raw scanlines with filter byte 0
    size_t rowBytes = static_cast<size_t>(width) * 4 + 1;
    std::vector<uint8_t> raw(rowBytes * height);
    for (int y = 0; y < height; ++y) {
        raw[y * rowBytes] = 0;
        std::memcpy(raw.data() + y * rowBytes + 1, rgba8 + y * width * 4, static_cast<size_t>(width) * 4);
    }

    // Zlib wrapper around uncompressed deflate blocks (max 65535 bytes per block)
    std::vector<uint8_t> zdata;
    zdata.push_back(0x78);
    zdata.push_back(0x01);
    uint32_t s1 = 1, s2 = 0;
    for (uint8_t b : raw) {
        s1 = (s1 + b) % 65521u;
        s2 = (s2 + s1) % 65521u;
    }
    size_t pos = 0;
    while (pos < raw.size()) {
        size_t chunk = std::min<size_t>(65535, raw.size() - pos);
        bool isLast = (pos + chunk == raw.size());
        zdata.push_back(isLast ? 0x01 : 0x00);
        uint16_t len = static_cast<uint16_t>(chunk);
        uint16_t nlen = static_cast<uint16_t>(~len);
        zdata.push_back(len & 0xFF);
        zdata.push_back((len >> 8) & 0xFF);
        zdata.push_back(nlen & 0xFF);
        zdata.push_back((nlen >> 8) & 0xFF);
        zdata.insert(zdata.end(), raw.begin() + pos, raw.begin() + pos + chunk);
        pos += chunk;
    }
    writeBE32(zdata, (s2 << 16) | s1);
    writeChunk(png, "IDAT", zdata);
    writeChunk(png, "IEND", {});
    return png;
}

} // namespace cvk
