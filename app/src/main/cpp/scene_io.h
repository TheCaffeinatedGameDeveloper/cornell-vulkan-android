#pragma once
#include "shared_structs.h"
#include <string>
#include <vector>

namespace cvk {

struct SceneData {
    std::vector<Triangle> triangles;
    std::vector<Material> materials;
    std::vector<LightCDFEntry> lightCDF;
    bool isExternalScene = false;
    std::string sceneName = "CornellBox_Default";
};

SceneData createDefaultCornellBox(float lightPower, float lightSize);
void rebuildLightCDF(SceneData& scene);
bool loadOBJFromMemory(const std::string& objText, const std::string& mtlText, SceneData& outScene, std::string& err);
bool loadGLBFromBytes(const std::vector<uint8_t>& glbBytes, SceneData& outScene, std::string& err);
std::string exportSceneToOBJ(const SceneData& scene);
std::vector<uint8_t> encodeLosslessPNG(int width, int height, const uint8_t* rgba8);

} // namespace cvk
