#include "../shared_structs.h"
#include "../sbvh_builder.h"
#include "../scene_io.h"
#include "../logger.h"
#include <cassert>
#include <iostream>

int main() {
    using namespace cvk;
    Logger::instance().log(LogLevel::INFO, "test", "Running host std430 & SBVH parity test...");

    SceneData scene = createDefaultCornellBox(40.0f, 0.55f);
    std::cout << "Default Cornell Box triangles: " << scene.triangles.size() << "\n";
    std::cout << "Materials: " << scene.materials.size() << ", LightCDF entries: " << scene.lightCDF.size() << "\n";
    assert(scene.triangles.size() == 5144);
    assert(scene.lightCDF.size() == 2);

    SBVHResult sbvh = buildSBVH(scene.triangles, 0.00001f, 4);
    std::cout << "SBVH nodes: " << sbvh.nodes.size()
              << ", packed tris: " << sbvh.packedTriangles.size()
              << ", spatial splits: " << sbvh.spatialSplits
              << ", time: " << sbvh.buildTimeMs << " ms\n";
    assert(!sbvh.nodes.empty());
    assert(sbvh.packedTriangles.size() >= scene.triangles.size());

    // Test OBJ roundtrip
    std::string objOut = exportSceneToOBJ(scene);
    SceneData reloaded;
    std::string err;
    bool ok = loadOBJFromMemory(objOut, "", reloaded, err);
    assert(ok);
    assert(reloaded.triangles.size() == scene.triangles.size());

    // Test lossless PNG encoder
    uint8_t dummyRGBA[4 * 4 * 4] = {};
    auto png = encodeLosslessPNG(4, 4, dummyRGBA);
    assert(png.size() > 8 && png[0] == 137 && png[1] == 80 && png[2] == 78 && png[3] == 71);

    std::cout << "HOST_TEST_PASSED\n";
    return 0;
}
