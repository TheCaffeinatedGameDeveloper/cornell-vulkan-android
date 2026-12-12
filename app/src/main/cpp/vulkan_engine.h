#pragma once
#include "shared_structs.h"
#include "scene_io.h"
#include "sbvh_builder.h"
#include <android/asset_manager.h>
#include <android/native_window.h>
#define VK_USE_PLATFORM_ANDROID_KHR
#include <vulkan/vulkan.h>
#include <atomic>
#include <cstdint>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace cvk {

struct RenderProgress {
    bool isRendering = false;
    int stage = 0;
    float progress = 0.0f;
    float lastGpuMs = 0.0f;
    uint64_t outputHash = 0;
    std::string statusText = "Idle";
};

struct InspectResult {
    bool valid = false;
    int x = 0;
    int y = 0;
    float r = 0.0f, g = 0.0f, b = 0.0f;
    float gradMag = 0.0f;
    int materialId = -1;
    bool isSpecular = false;
};

class VulkanEngine {
public:
    VulkanEngine();
    ~VulkanEngine();

    bool init(AAssetManager* assetManager, const std::string& filesDir);
    void shutdown();

    void onSurfaceCreated(ANativeWindow* window);
    void onSurfaceChanged(int width, int height);
    void onSurfaceDestroyed();

    void loadDefaultScene(float lightPower, float lightSize);
    void updateCornellLight(float lightPower, float lightSize);
    bool importOBJ(const std::string& objText, const std::string& mtlText, std::string& err);
    bool importGLB(const std::vector<uint8_t>& bytes, std::string& err);
    std::string exportCurrentOBJ();

    void updateMaterial(int matId, float r, float g, float b, float roughness, float metallic, float ior);
    void setThermalThrottled(bool throttled);

    void triggerInteractivePreview(const RenderParams& params);
    void startRender(const RenderParams& params, bool refineAccum);
    void cancelRender();

    RenderProgress getProgress() const;
    InspectResult inspectPixel(int viewX, int viewY, int viewW, int viewH);
    bool copyPreviewRGBA8(uint8_t* dstBuffer, size_t maxBytes, int& outW, int& outH);

private:
    bool createDeviceAndQueue();
    bool createDescriptorSetAndPipelines();
    bool createOrResizeBuffers(int res);
    void uploadSceneToGPU();
    bool createSwapchain();
    void destroySwapchain();
    void loadPipelineCache();
    void savePipelineCache();

    bool loadSpv(const char* assetName, std::vector<uint32_t>& outWords);
    bool createComputePipeline(const char* spvName, VkPipeline& outPipeline, bool useSpec);
    uint32_t findMemoryType(uint32_t typeFilter, VkMemoryPropertyFlags props);
    bool createBuffer(VkDeviceSize size, VkBufferUsageFlags usage, VkMemoryPropertyFlags props, VkBuffer& buf, VkDeviceMemory& mem);
    bool createAliasedBuffer(VkDeviceSize size, VkBufferUsageFlags usage, VkDeviceMemory sharedMem, VkDeviceSize offset, VkBuffer& buf);

    void prepareRenderBuffers();
    void runComputeSingle(VkPipeline pipe, const PushConstants& pc, uint32_t gx, uint32_t gy, uint32_t gz, float* outGpuMs = nullptr);
    void runComputeIndirect(VkPipeline pipe, const PushConstants& pc, VkDeviceSize indirectOffset, float* outGpuMs = nullptr);
    void blitPreviewToSwapchain();
    void workerLoop(RenderParams params, bool refineAccum);
    void runPCGSolve(const RenderParams& params, int maxIters);

    AAssetManager* mAssets = nullptr;
    std::string mFilesDir;

    VkInstance mInstance = VK_NULL_HANDLE;
    VkPhysicalDevice mPhysDevice = VK_NULL_HANDLE;
    VkDevice mDevice = VK_NULL_HANDLE;
    VkQueue mQueue = VK_NULL_HANDLE;
    uint32_t mQueueFamily = 0;
    VkCommandPool mCmdPool = VK_NULL_HANDLE;
    VkCommandBuffer mCmdBuf = VK_NULL_HANDLE;
    VkFence mFence = VK_NULL_HANDLE;
    VkQueryPool mTimestampPool = VK_NULL_HANDLE;
    VkPipelineCache mPipelineCache = VK_NULL_HANDLE;

    float mTimestampPeriodNs = 1.0f;
    bool mHasSubgroupShuffle = false;
    bool mHasSubgroupArithmetic = false;
    uint32_t mSubgroupSize = 64;

    std::mutex mSurfaceMutex;
    ANativeWindow* mWindow = nullptr;
    VkSurfaceKHR mSurface = VK_NULL_HANDLE;
    VkSwapchainKHR mSwapchain = VK_NULL_HANDLE;
    VkExtent2D mSwapExtent{0, 0};
    std::vector<VkImage> mSwapImages;
    VkSemaphore mImgAvailSem = VK_NULL_HANDLE;
    VkSemaphore mRenderDoneSem = VK_NULL_HANDLE;

    VkImage mPreviewImage = VK_NULL_HANDLE;
    VkDeviceMemory mPreviewImageMem = VK_NULL_HANDLE;

    VkDescriptorSetLayout mDescLayout = VK_NULL_HANDLE;
    VkDescriptorPool mDescPool = VK_NULL_HANDLE;
    VkDescriptorSet mDescSet = VK_NULL_HANDLE;
    VkPipelineLayout mPipeLayout = VK_NULL_HANDLE;

    VkPipeline mPipePreview = VK_NULL_HANDLE;
    VkPipeline mPipeStage0 = VK_NULL_HANDLE;
    VkPipeline mPipeStage1 = VK_NULL_HANDLE;
    VkPipeline mPipeStage2A = VK_NULL_HANDLE;
    VkPipeline mPipeStage2B = VK_NULL_HANDLE;
    VkPipeline mPipeStage3 = VK_NULL_HANDLE;
    VkPipeline mPipeStage4 = VK_NULL_HANDLE;
    VkPipeline mPipeTonemap = VK_NULL_HANDLE;

    std::mutex mSceneMutex;
    SceneData mScene;
    SBVHResult mSBVH;
    int mAllocatedRes = 0;

    struct BufferAlloc {
        VkBuffer buf = VK_NULL_HANDLE;
        VkDeviceMemory mem = VK_NULL_HANDLE;
        VkDeviceSize size = 0;
        void* mapped = nullptr;
    };
    BufferAlloc mBufSBVH, mBufTris, mBufMats, mBufLightCDF, mBufParams;
    BufferAlloc mBufAccumI, mBufAccumGx, mBufAccumGy, mBufGuideTree;
    BufferAlloc mBufWorklists, mBufDebugStats, mBufPreviewRGBA, mBufPrevDisplay;
    VkDeviceMemory mSharedAliasMem = VK_NULL_HANDLE;
    VkDeviceSize mSharedAliasSize = 0;
    VkBuffer mBufState = VK_NULL_HANDLE;
    VkBuffer mBufReservoir = VK_NULL_HANDLE;
    VkBuffer mBufPCG = VK_NULL_HANDLE;
    VkBuffer mBufStagingReadback = VK_NULL_HANDLE;
    VkDeviceMemory mMemStagingReadback = VK_NULL_HANDLE;
    VkDeviceSize mStagingSize = 0;

    std::thread mWorker;
    std::atomic<bool> mIsRendering{false};
    std::atomic<bool> mCancelRequested{false};
    std::atomic<bool> mThermalThrottled{false};
    mutable std::mutex mProgressMutex;
    RenderProgress mProgress;
    std::vector<uint8_t> mCpuPreviewCopy;
    int mCpuPreviewW = 0, mCpuPreviewH = 0;
};

} // namespace cvk
