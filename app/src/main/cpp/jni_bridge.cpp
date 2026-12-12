#include "vulkan_engine.h"
#include "logger.h"
#include <android/asset_manager_jni.h>
#include <android/native_window_jni.h>
#include <jni.h>
#include <sstream>
#include <vector>

namespace {
cvk::VulkanEngine gEngine;

cvk::RenderParams parseParamsFromFloatArray(const float* f, int len) {
    cvk::RenderParams p{};
    if (len < 34) return p;
    p.res = static_cast<int32_t>(f[0]);
    p.maxBounces = static_cast<int32_t>(f[1]);
    p.rrStart = static_cast<int32_t>(f[2]);
    p.rrMax = f[3];
    p.camPos = {f[4], f[5], f[6], f[7]};
    p.camRot = {f[8], f[9], f[10], f[11]};
    p.lightCfg = {f[12], f[13], f[14], f[15]};
    p.seed = static_cast<int32_t>(f[16]);
    p.prepassSeeds = static_cast<int32_t>(f[17]);
    p.restirSpatial = static_cast<int32_t>(f[18]);
    p.fbpsGlobalSteps = static_cast<int32_t>(f[19]);
    p.tauMax = f[20];
    p.gradBeta = f[21];
    p.refreshRate = f[22];
    p.memltRough = f[23];
    p.manifoldIters = static_cast<int32_t>(f[24]);
    p.lmDamping = f[25];
    p.guiding2D = static_cast<int32_t>(f[26]);
    p.fbpsLocalSteps = static_cast<int32_t>(f[27]);
    p.erptChains = static_cast<int32_t>(f[28]);
    p.erptQuantumScale = f[29];
    p.rbDiscThresh = f[30];
    p.gdptAlpha = f[31];
    p.gdptGradW = f[32];
    p.robustGradClamp = static_cast<int32_t>(f[33]);
    if (len >= 40) {
        p.pcgMaxIters = static_cast<int32_t>(f[34]);
        p.pcgTol = f[35];
        p.spectralDispersion = static_cast<int32_t>(f[36]);
        p.abbeNumber = f[37];
        p.debugView = static_cast<int32_t>(f[38]);
        p.compareAB = static_cast<int32_t>(f[39]);
        if (len >= 41) p.splitPos = f[40];
    }
    return p;
}
} // namespace

extern "C" {

JNIEXPORT jboolean JNICALL
Java_com_cornell_vulkan_EngineBridge_nativeInit(JNIEnv* env, jobject, jobject assetManager, jstring filesDir) {
    AAssetManager* mgr = AAssetManager_fromJava(env, assetManager);
    const char* dirStr = env->GetStringUTFChars(filesDir, nullptr);
    bool ok = gEngine.init(mgr, dirStr ? dirStr : "");
    env->ReleaseStringUTFChars(filesDir, dirStr);
    return ok ? JNI_TRUE : JNI_FALSE;
}

JNIEXPORT void JNICALL
Java_com_cornell_vulkan_EngineBridge_nativeShutdown(JNIEnv*, jobject) {
    gEngine.shutdown();
}

JNIEXPORT void JNICALL
Java_com_cornell_vulkan_EngineBridge_nativeOnSurfaceCreated(JNIEnv* env, jobject, jobject surface) {
    ANativeWindow* win = ANativeWindow_fromSurface(env, surface);
    gEngine.onSurfaceCreated(win);
}

JNIEXPORT void JNICALL
Java_com_cornell_vulkan_EngineBridge_nativeOnSurfaceChanged(JNIEnv*, jobject, jint w, jint h) {
    gEngine.onSurfaceChanged(w, h);
}

JNIEXPORT void JNICALL
Java_com_cornell_vulkan_EngineBridge_nativeOnSurfaceDestroyed(JNIEnv*, jobject) {
    gEngine.onSurfaceDestroyed();
}

JNIEXPORT void JNICALL
Java_com_cornell_vulkan_EngineBridge_nativeStartRender(JNIEnv* env, jobject, jfloatArray paramsArr, jboolean refine) {
    jsize len = env->GetArrayLength(paramsArr);
    jfloat* ptr = env->GetFloatArrayElements(paramsArr, nullptr);
    cvk::RenderParams p = parseParamsFromFloatArray(ptr, len);
    env->ReleaseFloatArrayElements(paramsArr, ptr, JNI_ABORT);
    gEngine.startRender(p, refine == JNI_TRUE);
}

JNIEXPORT void JNICALL
Java_com_cornell_vulkan_EngineBridge_nativePreview(JNIEnv* env, jobject, jfloatArray paramsArr) {
    jsize len = env->GetArrayLength(paramsArr);
    jfloat* ptr = env->GetFloatArrayElements(paramsArr, nullptr);
    cvk::RenderParams p = parseParamsFromFloatArray(ptr, len);
    env->ReleaseFloatArrayElements(paramsArr, ptr, JNI_ABORT);
    gEngine.triggerInteractivePreview(p);
}

JNIEXPORT void JNICALL
Java_com_cornell_vulkan_EngineBridge_nativeCancel(JNIEnv*, jobject) {
    gEngine.cancelRender();
}

JNIEXPORT void JNICALL
Java_com_cornell_vulkan_EngineBridge_nativeUpdateLight(JNIEnv*, jobject, jfloat power, jfloat size) {
    gEngine.updateCornellLight(power, size);
}

JNIEXPORT void JNICALL
Java_com_cornell_vulkan_EngineBridge_nativeSetThermalThrottled(JNIEnv*, jobject, jboolean throttled) {
    gEngine.setThermalThrottled(throttled == JNI_TRUE);
}

JNIEXPORT jstring JNICALL
Java_com_cornell_vulkan_EngineBridge_nativeGetLogs(JNIEnv* env, jobject) {
    return env->NewStringUTF(cvk::Logger::instance().formatAll().c_str());
}

JNIEXPORT void JNICALL
Java_com_cornell_vulkan_EngineBridge_nativeClearLogs(JNIEnv*, jobject) {
    cvk::Logger::instance().clear();
}

JNIEXPORT jstring JNICALL
Java_com_cornell_vulkan_EngineBridge_nativeGetStatusJson(JNIEnv* env, jobject) {
    auto pr = gEngine.getProgress();
    std::ostringstream oss;
    oss << "{\"rendering\":" << (pr.isRendering ? "true" : "false")
        << ",\"stage\":" << pr.stage
        << ",\"progress\":" << pr.progress
        << ",\"gpuMs\":" << pr.lastGpuMs
        << ",\"hash\":\"" << std::hex << pr.outputHash << std::dec << "\""
        << ",\"text\":\"" << pr.statusText << "\"}";
    return env->NewStringUTF(oss.str().c_str());
}

JNIEXPORT jbyteArray JNICALL
Java_com_cornell_vulkan_EngineBridge_nativeExportPNG(JNIEnv* env, jobject, jobject directBuf) {
    void* bufPtr = env->GetDirectBufferAddress(directBuf);
    jlong cap = env->GetDirectBufferCapacity(directBuf);
    int w = 0, h = 0;
    if (!bufPtr || !gEngine.copyPreviewRGBA8(static_cast<uint8_t*>(bufPtr), static_cast<size_t>(cap), w, h)) {
        return nullptr;
    }
    auto png = cvk::encodeLosslessPNG(w, h, static_cast<const uint8_t*>(bufPtr));
    jbyteArray out = env->NewByteArray(static_cast<jsize>(png.size()));
    env->SetByteArrayRegion(out, 0, static_cast<jsize>(png.size()), reinterpret_cast<const jbyte*>(png.data()));
    return out;
}

JNIEXPORT jboolean JNICALL
Java_com_cornell_vulkan_EngineBridge_nativeImportMesh(JNIEnv* env, jobject, jstring ext, jbyteArray data) {
    const char* extStr = env->GetStringUTFChars(ext, nullptr);
    jsize len = env->GetArrayLength(data);
    std::vector<uint8_t> bytes(static_cast<size_t>(len));
    env->GetByteArrayRegion(data, 0, len, reinterpret_cast<jbyte*>(bytes.data()));
    std::string err;
    bool ok = false;
    if (extStr && (std::string(extStr) == "glb" || std::string(extStr) == "GLB")) {
        ok = gEngine.importGLB(bytes, err);
    } else {
        std::string objText(bytes.begin(), bytes.end());
        ok = gEngine.importOBJ(objText, "", err);
    }
    env->ReleaseStringUTFChars(ext, extStr);
    return ok ? JNI_TRUE : JNI_FALSE;
}

JNIEXPORT jstring JNICALL
Java_com_cornell_vulkan_EngineBridge_nativeExportOBJ(JNIEnv* env, jobject) {
    return env->NewStringUTF(gEngine.exportCurrentOBJ().c_str());
}

JNIEXPORT void JNICALL
Java_com_cornell_vulkan_EngineBridge_nativeInspectPixel(JNIEnv*, jobject, jint x, jint y, jint w, jint h) {
    gEngine.inspectPixel(x, y, w, h);
}

JNIEXPORT void JNICALL
Java_com_cornell_vulkan_EngineBridge_nativeUpdateMaterial(JNIEnv*, jobject, jint id, jfloat r, jfloat g, jfloat b, jfloat rough, jfloat metal, jfloat ior) {
    gEngine.updateMaterial(id, r, g, b, rough, metal, ior);
}

} // extern "C"
