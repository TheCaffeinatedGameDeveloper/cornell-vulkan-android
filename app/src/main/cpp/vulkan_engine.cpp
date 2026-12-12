#include "vulkan_engine.h"
#include "logger.h"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <fstream>
#include <sstream>

namespace cvk {

#define VK_CHECK(call)                                                                 \
    do {                                                                               \
        VkResult _res = (call);                                                        \
        if (_res != VK_SUCCESS) {                                                      \
            std::ostringstream _oss;                                                   \
            _oss << #call << " failed with VkResult=" << static_cast<int>(_res)        \
                 << " at " << __FILE__ << ":" << __LINE__;                             \
            LOGE("vk-err", _oss.str());                                                \
            return false;                                                              \
        }                                                                              \
    } while (0)

VulkanEngine::VulkanEngine() = default;

VulkanEngine::~VulkanEngine() {
    shutdown();
}

bool VulkanEngine::init(AAssetManager* assetManager, const std::string& filesDir) {
    mAssets = assetManager;
    mFilesDir = filesDir;
    Logger::instance().initCrashHandler(filesDir);
    LOGI("boot", "Initializing Pure Vulkan 1.1.128 Compute Engine...");

    if (!createDeviceAndQueue()) return false;
    loadPipelineCache();
    if (!createDescriptorSetAndPipelines()) return false;

    loadDefaultScene(40.0f, 0.55f);
    if (!createOrResizeBuffers(256)) return false;

    LOGOK("boot", "Vulkan 1.1 engine ready.");
    return true;
}

void VulkanEngine::shutdown() {
    cancelRender();
    if (mWorker.joinable()) mWorker.join();

    if (mDevice != VK_NULL_HANDLE) {
        vkDeviceWaitIdle(mDevice);
        savePipelineCache();
        destroySwapchain();

        if (mPreviewImage) vkDestroyImage(mDevice, mPreviewImage, nullptr);
        if (mPreviewImageMem) vkFreeMemory(mDevice, mPreviewImageMem, nullptr);
        mPreviewImage = VK_NULL_HANDLE;
        mPreviewImageMem = VK_NULL_HANDLE;

        auto freeAlloc = [&](BufferAlloc& a) {
            if (a.mapped) vkUnmapMemory(mDevice, a.mem);
            if (a.buf) vkDestroyBuffer(mDevice, a.buf, nullptr);
            if (a.mem) vkFreeMemory(mDevice, a.mem, nullptr);
            a = {};
        };
        freeAlloc(mBufSBVH);
        freeAlloc(mBufTris);
        freeAlloc(mBufMats);
        freeAlloc(mBufLightCDF);
        freeAlloc(mBufParams);
        freeAlloc(mBufAccumI);
        freeAlloc(mBufAccumGx);
        freeAlloc(mBufAccumGy);
        freeAlloc(mBufGuideTree);
        freeAlloc(mBufWorklists);
        freeAlloc(mBufDebugStats);
        freeAlloc(mBufPreviewRGBA);
        freeAlloc(mBufPrevDisplay);

        if (mBufState) vkDestroyBuffer(mDevice, mBufState, nullptr);
        if (mBufReservoir) vkDestroyBuffer(mDevice, mBufReservoir, nullptr);
        if (mBufPCG) vkDestroyBuffer(mDevice, mBufPCG, nullptr);
        if (mSharedAliasMem) vkFreeMemory(mDevice, mSharedAliasMem, nullptr);
        if (mBufStagingReadback) vkDestroyBuffer(mDevice, mBufStagingReadback, nullptr);
        if (mMemStagingReadback) vkFreeMemory(mDevice, mMemStagingReadback, nullptr);

        auto destroyPipe = [&](VkPipeline& p) {
            if (p) vkDestroyPipeline(mDevice, p, nullptr);
            p = VK_NULL_HANDLE;
        };
        destroyPipe(mPipePreview);
        destroyPipe(mPipeStage0);
        destroyPipe(mPipeStage1);
        destroyPipe(mPipeStage2A);
        destroyPipe(mPipeStage2B);
        destroyPipe(mPipeStage3);
        destroyPipe(mPipeStage4);
        destroyPipe(mPipeTonemap);

        if (mPipeLayout) vkDestroyPipelineLayout(mDevice, mPipeLayout, nullptr);
        if (mDescPool) vkDestroyDescriptorPool(mDevice, mDescPool, nullptr);
        if (mDescLayout) vkDestroyDescriptorSetLayout(mDevice, mDescLayout, nullptr);
        if (mPipelineCache) vkDestroyPipelineCache(mDevice, mPipelineCache, nullptr);
        if (mTimestampPool) vkDestroyQueryPool(mDevice, mTimestampPool, nullptr);
        if (mFence) vkDestroyFence(mDevice, mFence, nullptr);
        if (mImgAvailSem) vkDestroySemaphore(mDevice, mImgAvailSem, nullptr);
        if (mRenderDoneSem) vkDestroySemaphore(mDevice, mRenderDoneSem, nullptr);
        if (mCmdPool) vkDestroyCommandPool(mDevice, mCmdPool, nullptr);
        vkDestroyDevice(mDevice, nullptr);
        mDevice = VK_NULL_HANDLE;
    }
    if (mWindow) {
        ANativeWindow_release(mWindow);
        mWindow = nullptr;
    }
    if (mSurface) vkDestroySurfaceKHR(mInstance, mSurface, nullptr);
    if (mInstance) vkDestroyInstance(mInstance, nullptr);
    mSurface = VK_NULL_HANDLE;
    mInstance = VK_NULL_HANDLE;
}

bool VulkanEngine::createDeviceAndQueue() {
    VkApplicationInfo appInfo{VK_STRUCTURE_TYPE_APPLICATION_INFO};
    appInfo.pApplicationName = "CornellVulkan";
    appInfo.applicationVersion = VK_MAKE_VERSION(1, 0, 0);
    appInfo.pEngineName = "GDFBPS_Vulkan";
    appInfo.engineVersion = VK_MAKE_VERSION(1, 0, 0);
    appInfo.apiVersion = VK_API_VERSION_1_1;

    const char* instExts[] = {
        VK_KHR_SURFACE_EXTENSION_NAME,
        "VK_KHR_android_surface"
    };

    VkInstanceCreateInfo ici{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
    ici.pApplicationInfo = &appInfo;
    ici.enabledExtensionCount = 2;
    ici.ppEnabledExtensionNames = instExts;
    VK_CHECK(vkCreateInstance(&ici, nullptr, &mInstance));

    uint32_t devCount = 0;
    vkEnumeratePhysicalDevices(mInstance, &devCount, nullptr);
    if (devCount == 0) {
        LOGE("boot", "No Vulkan physical devices found.");
        return false;
    }
    std::vector<VkPhysicalDevice> devs(devCount);
    vkEnumeratePhysicalDevices(mInstance, &devCount, devs.data());
    mPhysDevice = devs[0];

        VkPhysicalDeviceSubgroupProperties subProps{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SUBGROUP_PROPERTIES};
    VkPhysicalDeviceProperties2 props2{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2};
    props2.pNext = &subProps;
    auto fnGetProps2 = reinterpret_cast<PFN_vkGetPhysicalDeviceProperties2>(
        vkGetInstanceProcAddr(mInstance, "vkGetPhysicalDeviceProperties2"));
    if (!fnGetProps2) {
        fnGetProps2 = reinterpret_cast<PFN_vkGetPhysicalDeviceProperties2>(
            vkGetInstanceProcAddr(mInstance, "vkGetPhysicalDeviceProperties2KHR"));
    }
    if (fnGetProps2) {
        fnGetProps2(mPhysDevice, &props2);
        mSubgroupSize = subProps.subgroupSize;
        mHasSubgroupArithmetic = (subProps.supportedOperations & VK_SUBGROUP_FEATURE_ARITHMETIC_BIT) != 0;
        mHasSubgroupShuffle = (subProps.supportedOperations & VK_SUBGROUP_FEATURE_SHUFFLE_BIT) != 0;
    } else {
        vkGetPhysicalDeviceProperties(mPhysDevice, &props2.properties);
        mSubgroupSize = 0;
        mHasSubgroupArithmetic = false;
        mHasSubgroupShuffle = false;
    }
    mTimestampPeriodNs = props2.properties.limits.timestampPeriod;
    
    std::ostringstream bootLog;
    bootLog << "GPU: " << props2.properties.deviceName
            << " | API: " << VK_VERSION_MAJOR(props2.properties.apiVersion) << "."
            << VK_VERSION_MINOR(props2.properties.apiVersion) << "."
            << VK_VERSION_PATCH(props2.properties.apiVersion)
            << " | Driver: " << props2.properties.driverVersion
            << " | WaveSize: " << mSubgroupSize
            << " | Shuffle=" << (mHasSubgroupShuffle ? "YES" : "NO")
            << " | Arith=" << (mHasSubgroupArithmetic ? "YES" : "NO");
    LOGI("boot", bootLog.str());

    uint32_t qfCount = 0;
    vkGetPhysicalDeviceQueueFamilyProperties(mPhysDevice, &qfCount, nullptr);
    std::vector<VkQueueFamilyProperties> qfs(qfCount);
    vkGetPhysicalDeviceQueueFamilyProperties(mPhysDevice, &qfCount, qfs.data());
    for (uint32_t i = 0; i < qfCount; ++i) {
        if ((qfs[i].queueFlags & VK_QUEUE_COMPUTE_BIT) && (qfs[i].queueFlags & VK_QUEUE_GRAPHICS_BIT)) {
            mQueueFamily = i;
            break;
        }
    }

    float prio = 1.0f;
    VkDeviceQueueCreateInfo qci{VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO};
    qci.queueFamilyIndex = mQueueFamily;
    qci.queueCount = 1;
    qci.pQueuePriorities = &prio;

    const char* devExts[] = {VK_KHR_SWAPCHAIN_EXTENSION_NAME};
    VkDeviceCreateInfo dci{VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO};
    dci.queueCreateInfoCount = 1;
    dci.pQueueCreateInfos = &qci;
    dci.enabledExtensionCount = 1;
    dci.ppEnabledExtensionNames = devExts;
    VK_CHECK(vkCreateDevice(mPhysDevice, &dci, nullptr, &mDevice));

    vkGetDeviceQueue(mDevice, mQueueFamily, 0, &mQueue);

    VkCommandPoolCreateInfo cpci{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
    cpci.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
    cpci.queueFamilyIndex = mQueueFamily;
    VK_CHECK(vkCreateCommandPool(mDevice, &cpci, nullptr, &mCmdPool));

    VkCommandBufferAllocateInfo cbai{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
    cbai.commandPool = mCmdPool;
    cbai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    cbai.commandBufferCount = 1;
    VK_CHECK(vkAllocateCommandBuffers(mDevice, &cbai, &mCmdBuf));

    VkFenceCreateInfo fci{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
    VK_CHECK(vkCreateFence(mDevice, &fci, nullptr, &mFence));

    VkSemaphoreCreateInfo sci{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
    VK_CHECK(vkCreateSemaphore(mDevice, &sci, nullptr, &mImgAvailSem));
    VK_CHECK(vkCreateSemaphore(mDevice, &sci, nullptr, &mRenderDoneSem));

    VkQueryPoolCreateInfo qpci{VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO};
    qpci.queryType = VK_QUERY_TYPE_TIMESTAMP;
    qpci.queryCount = 16;
    VK_CHECK(vkCreateQueryPool(mDevice, &qpci, nullptr, &mTimestampPool));

    return true;
}

void VulkanEngine::loadPipelineCache() {
    std::string path = mFilesDir + "/adreno_pipeline_cache.bin";
    std::vector<uint8_t> data;
    std::ifstream ifs(path, std::ios::binary | std::ios::ate);
    if (ifs) {
        size_t sz = static_cast<size_t>(ifs.tellg());
        ifs.seekg(0);
        data.resize(sz);
        ifs.read(reinterpret_cast<char*>(data.data()), sz);
    }
    VkPipelineCacheCreateInfo pcci{VK_STRUCTURE_TYPE_PIPELINE_CACHE_CREATE_INFO};
    pcci.initialDataSize = data.size();
    pcci.pInitialData = data.empty() ? nullptr : data.data();
    if (vkCreatePipelineCache(mDevice, &pcci, nullptr, &mPipelineCache) == VK_SUCCESS && !data.empty()) {
        LOGI("boot", "Loaded serialized VkPipelineCache (" + std::to_string(data.size()) + " bytes).");
    }
}

void VulkanEngine::savePipelineCache() {
    if (!mPipelineCache || mFilesDir.empty()) return;
    size_t sz = 0;
    vkGetPipelineCacheData(mDevice, mPipelineCache, &sz, nullptr);
    if (sz == 0) return;
    std::vector<uint8_t> data(sz);
    if (vkGetPipelineCacheData(mDevice, mPipelineCache, &sz, data.data()) == VK_SUCCESS) {
        std::ofstream ofs(mFilesDir + "/adreno_pipeline_cache.bin", std::ios::binary);
        ofs.write(reinterpret_cast<const char*>(data.data()), sz);
    }
}

bool VulkanEngine::loadSpv(const char* assetName, std::vector<uint32_t>& outWords) {
    if (!mAssets) return false;
    std::string full = std::string("shaders/") + assetName;
    AAsset* asset = AAssetManager_open(mAssets, full.c_str(), AASSET_MODE_BUFFER);
    if (!asset) {
        LOGE("shader", std::string("Missing SPIR-V asset: ") + full);
        return false;
    }
    size_t len = static_cast<size_t>(AAsset_getLength(asset));
    outWords.resize(len / 4);
    AAsset_read(asset, outWords.data(), len);
    AAsset_close(asset);
    return true;
}

bool VulkanEngine::createComputePipeline(const char* spvName, VkPipeline& outPipeline, bool useSpec) {
    std::vector<uint32_t> code;
    if (!loadSpv(spvName, code)) return false;

    VkShaderModuleCreateInfo smci{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
    smci.codeSize = code.size() * 4;
    smci.pCode = code.data();
    VkShaderModule mod = VK_NULL_HANDLE;
    VK_CHECK(vkCreateShaderModule(mDevice, &smci, nullptr, &mod));

    uint32_t specVal = (mHasSubgroupShuffle && mHasSubgroupArithmetic) ? 1u : 0u;
    VkSpecializationMapEntry entry{0, 0, sizeof(uint32_t)};
    VkSpecializationInfo specInfo{1, &entry, sizeof(uint32_t), &specVal};

    VkComputePipelineCreateInfo cpci{VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO};
    cpci.stage.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    cpci.stage.stage = VK_SHADER_STAGE_COMPUTE_BIT;
    cpci.stage.module = mod;
    cpci.stage.pName = "main";
    if (useSpec) cpci.stage.pSpecializationInfo = &specInfo;
    cpci.layout = mPipeLayout;

    VkResult r = vkCreateComputePipelines(mDevice, mPipelineCache, 1, &cpci, nullptr, &outPipeline);
    vkDestroyShaderModule(mDevice, mod, nullptr);
    if (r != VK_SUCCESS) {
        LOGE("shader", std::string("Pipeline compile failed: ") + spvName);
        return false;
    }
    return true;
}

bool VulkanEngine::createDescriptorSetAndPipelines() {
    std::vector<VkDescriptorSetLayoutBinding> bindings(15);
    for (uint32_t i = 0; i < 15; ++i) {
        bindings[i] = {i, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr};
    }
    VkDescriptorSetLayoutCreateInfo dslci{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
    dslci.bindingCount = static_cast<uint32_t>(bindings.size());
    dslci.pBindings = bindings.data();
    VK_CHECK(vkCreateDescriptorSetLayout(mDevice, &dslci, nullptr, &mDescLayout));

    VkPushConstantRange pcr{VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(PushConstants)};
    VkPipelineLayoutCreateInfo plci{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
    plci.setLayoutCount = 1;
    plci.pSetLayouts = &mDescLayout;
    plci.pushConstantRangeCount = 1;
    plci.pPushConstantRanges = &pcr;
    VK_CHECK(vkCreatePipelineLayout(mDevice, &plci, nullptr, &mPipeLayout));

    VkDescriptorPoolSize poolSize{VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 15};
    VkDescriptorPoolCreateInfo dpci{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
    dpci.maxSets = 1;
    dpci.poolSizeCount = 1;
    dpci.pPoolSizes = &poolSize;
    VK_CHECK(vkCreateDescriptorPool(mDevice, &dpci, nullptr, &mDescPool));

    VkDescriptorSetAllocateInfo dsai{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
    dsai.descriptorPool = mDescPool;
    dsai.descriptorSetCount = 1;
    dsai.pSetLayouts = &mDescLayout;
    VK_CHECK(vkAllocateDescriptorSets(mDevice, &dsai, &mDescSet));

    if (!createComputePipeline("present_preview.spv", mPipePreview, false)) return false;
    if (!createComputePipeline("stage0_prepass_restir.spv", mPipeStage0, true)) return false;
    if (!createComputePipeline("stage1_gdfbps_global.spv", mPipeStage1, false)) return false;
    if (!createComputePipeline("stage2a_manifold_fbps.spv", mPipeStage2A, false)) return false;
    if (!createComputePipeline("stage2b_local_fbps.spv", mPipeStage2B, false)) return false;
    if (!createComputePipeline("stage3_erpt.spv", mPipeStage3, true)) return false;
    if (!createComputePipeline("stage4_pcg_poisson.spv", mPipeStage4, true)) return false;
    if (!createComputePipeline("present_tonemap.spv", mPipeTonemap, false)) return false;

    return true;
}

uint32_t VulkanEngine::findMemoryType(uint32_t typeFilter, VkMemoryPropertyFlags props) {
    VkPhysicalDeviceMemoryProperties memProps;
    vkGetPhysicalDeviceMemoryProperties(mPhysDevice, &memProps);
    for (uint32_t i = 0; i < memProps.memoryTypeCount; ++i) {
        if ((typeFilter & (1u << i)) && (memProps.memoryTypes[i].propertyFlags & props) == props) {
            return i;
        }
    }
    for (uint32_t i = 0; i < memProps.memoryTypeCount; ++i) {
        if (typeFilter & (1u << i)) return i;
    }
    return 0;
}

bool VulkanEngine::createBuffer(VkDeviceSize size, VkBufferUsageFlags usage, VkMemoryPropertyFlags props, VkBuffer& buf, VkDeviceMemory& mem) {
    VkBufferCreateInfo bci{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
    bci.size = std::max<VkDeviceSize>(size, 64);
    bci.usage = usage;
    bci.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    VK_CHECK(vkCreateBuffer(mDevice, &bci, nullptr, &buf));

    VkMemoryRequirements req;
    vkGetBufferMemoryRequirements(mDevice, buf, &req);

    VkMemoryAllocateInfo mai{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    mai.allocationSize = req.size;
    mai.memoryTypeIndex = findMemoryType(req.memoryTypeBits, props);
    VK_CHECK(vkAllocateMemory(mDevice, &mai, nullptr, &mem));
    VK_CHECK(vkBindBufferMemory(mDevice, buf, mem, 0));
    return true;
}

bool VulkanEngine::createAliasedBuffer(VkDeviceSize size, VkBufferUsageFlags usage, VkDeviceMemory sharedMem, VkDeviceSize offset, VkBuffer& buf) {
    VkBufferCreateInfo bci{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
    bci.size = std::max<VkDeviceSize>(size, 64);
    bci.usage = usage;
    bci.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    VK_CHECK(vkCreateBuffer(mDevice, &bci, nullptr, &buf));
    VK_CHECK(vkBindBufferMemory(mDevice, buf, sharedMem, offset));
    return true;
}

bool VulkanEngine::createOrResizeBuffers(int res) {
    if (mAllocatedRes == res && mBufAccumI.buf != VK_NULL_HANDLE) return true;
    vkDeviceWaitIdle(mDevice);

    if (mPreviewImage) vkDestroyImage(mDevice, mPreviewImage, nullptr);
    if (mPreviewImageMem) vkFreeMemory(mDevice, mPreviewImageMem, nullptr);
    mPreviewImage = VK_NULL_HANDLE;
    mPreviewImageMem = VK_NULL_HANDLE;

    auto freeAlloc = [&](BufferAlloc& a) {
        if (a.mapped) vkUnmapMemory(mDevice, a.mem);
        if (a.buf) vkDestroyBuffer(mDevice, a.buf, nullptr);
        if (a.mem) vkFreeMemory(mDevice, a.mem, nullptr);
        a = {};
    };
    freeAlloc(mBufAccumI);
    freeAlloc(mBufAccumGx);
    freeAlloc(mBufAccumGy);
    freeAlloc(mBufGuideTree);
    freeAlloc(mBufWorklists);
    freeAlloc(mBufDebugStats);
    freeAlloc(mBufPreviewRGBA);
    freeAlloc(mBufPrevDisplay);

    if (mBufState) vkDestroyBuffer(mDevice, mBufState, nullptr);
    if (mBufReservoir) vkDestroyBuffer(mDevice, mBufReservoir, nullptr);
    if (mBufPCG) vkDestroyBuffer(mDevice, mBufPCG, nullptr);
    if (mSharedAliasMem) vkFreeMemory(mDevice, mSharedAliasMem, nullptr);
    mBufState = VK_NULL_HANDLE;
    mBufReservoir = VK_NULL_HANDLE;
    mBufPCG = VK_NULL_HANDLE;
    mSharedAliasMem = VK_NULL_HANDLE;

    VkDeviceSize px = static_cast<VkDeviceSize>(res) * static_cast<VkDeviceSize>(res);
    auto makeDev = [&](BufferAlloc& a, VkDeviceSize sz, VkBufferUsageFlags extra = 0) -> bool {
        a.size = sz;
        return createBuffer(sz, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT | extra,
                            VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, a.buf, a.mem);
    };

    if (!makeDev(mBufAccumI, px * 16) ||
        !makeDev(mBufAccumGx, px * 16) ||
        !makeDev(mBufAccumGy, px * 16) ||
        !makeDev(mBufGuideTree, 16 * 16 * 16 * 16 * 4) ||
        !makeDev(mBufWorklists, (px * 2 + 16) * 4, VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT) ||
        !makeDev(mBufDebugStats, sizeof(DebugStats)) ||
        !makeDev(mBufPreviewRGBA, px * 4) ||
        !makeDev(mBufPrevDisplay, px * 4)) {
        LOGE("mem", "Device memory allocation failed for resolution " + std::to_string(res));
        return false;
    }

    VkImageCreateInfo ici{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
    ici.imageType = VK_IMAGE_TYPE_2D;
    ici.format = VK_FORMAT_R8G8B8A8_UNORM;
    ici.extent = {static_cast<uint32_t>(res), static_cast<uint32_t>(res), 1};
    ici.mipLevels = 1;
    ici.arrayLayers = 1;
    ici.samples = VK_SAMPLE_COUNT_1_BIT;
    ici.tiling = VK_IMAGE_TILING_OPTIMAL;
    ici.usage = VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
    ici.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    VK_CHECK(vkCreateImage(mDevice, &ici, nullptr, &mPreviewImage));

    VkMemoryRequirements imgReq;
    vkGetImageMemoryRequirements(mDevice, mPreviewImage, &imgReq);
    VkMemoryAllocateInfo imgMai{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    imgMai.allocationSize = imgReq.size;
    imgMai.memoryTypeIndex = findMemoryType(imgReq.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    VK_CHECK(vkAllocateMemory(mDevice, &imgMai, nullptr, &mPreviewImageMem));
    VK_CHECK(vkBindImageMemory(mDevice, mPreviewImage, mPreviewImageMem, 0));

    // VRAM Aliasing: State (80B/px) + Reservoir (32B/px) vs PCG (5 * vec4 * px = 80B/px)
    VkDeviceSize stateSz = px * sizeof(FBPSState);
    VkDeviceSize resSz = px * sizeof(Reservoir);
    VkDeviceSize pcgSz = px * 80 + 1024;
    VkDeviceSize alignedState = ((stateSz + 255) / 256) * 256;
    mSharedAliasSize = std::max(alignedState + resSz, pcgSz);

    VkBufferCreateInfo tmpBci{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
    tmpBci.size = mSharedAliasSize;
    tmpBci.usage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT;
    VkBuffer tmpBuf = VK_NULL_HANDLE;
    vkCreateBuffer(mDevice, &tmpBci, nullptr, &tmpBuf);
    VkMemoryRequirements req;
    vkGetBufferMemoryRequirements(mDevice, tmpBuf, &req);
    vkDestroyBuffer(mDevice, tmpBuf, nullptr);

    VkMemoryAllocateInfo mai{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    mai.allocationSize = req.size;
    mai.memoryTypeIndex = findMemoryType(req.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    VK_CHECK(vkAllocateMemory(mDevice, &mai, nullptr, &mSharedAliasMem));

    if (!createAliasedBuffer(stateSz, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, mSharedAliasMem, 0, mBufState) ||
        !createAliasedBuffer(resSz, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, mSharedAliasMem, alignedState, mBufReservoir) ||
        !createAliasedBuffer(pcgSz, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, mSharedAliasMem, 0, mBufPCG)) {
        return false;
    }

    if (mStagingSize < px * 4) {
        if (mBufStagingReadback) vkDestroyBuffer(mDevice, mBufStagingReadback, nullptr);
        if (mMemStagingReadback) vkFreeMemory(mDevice, mMemStagingReadback, nullptr);
        mStagingSize = px * 4;
        if (!createBuffer(mStagingSize, VK_BUFFER_USAGE_TRANSFER_DST_BIT,
                          VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                          mBufStagingReadback, mMemStagingReadback)) {
            return false;
        }
    }

    VkBuffer bufs[15] = {
        mBufSBVH.buf, mBufTris.buf, mBufMats.buf, mBufLightCDF.buf, mBufParams.buf,
        mBufState, mBufReservoir, mBufAccumI.buf, mBufAccumGx.buf, mBufAccumGy.buf,
        mBufGuideTree.buf, mBufWorklists.buf, mBufPCG, mBufPreviewRGBA.buf, mBufPrevDisplay.buf
    };
    VkDescriptorBufferInfo dbis[15]{};
    VkWriteDescriptorSet writes[15]{};
    for (uint32_t i = 0; i < 15; ++i) {
        dbis[i] = {bufs[i], 0, VK_WHOLE_SIZE};
        writes[i] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, mDescSet, i, 0, 1, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, nullptr, &dbis[i], nullptr};
    }
    vkUpdateDescriptorSets(mDevice, 15, writes, 0, nullptr);

    mAllocatedRes = res;
    LOGI("mem", "Allocated buffers for " + std::to_string(res) + "x" + std::to_string(res) +
                " (VRAM alias saved " + std::to_string(pcgSz / (1024 * 1024)) + " MB)");
    return true;
}

void VulkanEngine::uploadSceneToGPU() {
    auto uploadHost = [&](BufferAlloc& a, const void* data, VkDeviceSize sz) {
        if (a.mapped) vkUnmapMemory(mDevice, a.mem);
        if (a.buf) vkDestroyBuffer(mDevice, a.buf, nullptr);
        if (a.mem) vkFreeMemory(mDevice, a.mem, nullptr);
        a = {};
        a.size = std::max<VkDeviceSize>(sz, 64);
        createBuffer(a.size, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT,
                     VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT, a.buf, a.mem);
        vkMapMemory(mDevice, a.mem, 0, a.size, 0, &a.mapped);
        if (data && sz > 0) std::memcpy(a.mapped, data, sz);
    };

    uploadHost(mBufSBVH, mSBVH.nodes.data(), mSBVH.nodes.size() * sizeof(SBVHNode));
    uploadHost(mBufTris, mSBVH.packedTriangles.data(), mSBVH.packedTriangles.size() * sizeof(Triangle));
    uploadHost(mBufMats, mScene.materials.data(), mScene.materials.size() * sizeof(Material));
    uploadHost(mBufLightCDF, mScene.lightCDF.data(), mScene.lightCDF.size() * sizeof(LightCDFEntry));
    if (mBufParams.buf == VK_NULL_HANDLE) {
        uploadHost(mBufParams, nullptr, sizeof(RenderParams));
    }

    if (mDescSet != VK_NULL_HANDLE && mBufAccumI.buf != VK_NULL_HANDLE) {
        VkBuffer bufs[5] = {mBufSBVH.buf, mBufTris.buf, mBufMats.buf, mBufLightCDF.buf, mBufParams.buf};
        VkDescriptorBufferInfo dbis[5]{};
        VkWriteDescriptorSet writes[5]{};
        for (uint32_t i = 0; i < 5; ++i) {
            dbis[i] = {bufs[i], 0, VK_WHOLE_SIZE};
            writes[i] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, mDescSet, i, 0, 1, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, nullptr, &dbis[i], nullptr};
        }
        vkUpdateDescriptorSets(mDevice, 5, writes, 0, nullptr);
    }
}

void VulkanEngine::loadDefaultScene(float lightPower, float lightSize) {
    std::lock_guard<std::mutex> lock(mSceneMutex);
    mScene = createDefaultCornellBox(lightPower, lightSize);
    mSBVH = buildSBVH(mScene.triangles, 0.00001f, 8);
    uploadSceneToGPU();

    std::ostringstream oss;
    oss << "SBVH ready in " << mSBVH.buildTimeMs << " ms: " << mSBVH.nodes.size()
        << " nodes, " << mSBVH.spatialSplits << " spatial splits, "
        << mSBVH.packedTriangles.size() << " tri refs.";
    LOGOK("sbvh", oss.str());
}

void VulkanEngine::updateCornellLight(float lightPower, float lightSize) {
    if (mIsRendering.load()) return;
    {
        std::lock_guard<std::mutex> lock(mSceneMutex);
        if (mScene.isExternalScene) return;
    }
    loadDefaultScene(lightPower, lightSize);
}

bool VulkanEngine::importOBJ(const std::string& objText, const std::string& mtlText, std::string& err) {
    SceneData next;
    if (!loadOBJFromMemory(objText, mtlText, next, err)) {
        LOGE("io", err);
        return false;
    }
    std::lock_guard<std::mutex> lock(mSceneMutex);
    mScene = std::move(next);
    mSBVH = buildSBVH(mScene.triangles, 0.00001f, 8);
    uploadSceneToGPU();
    LOGOK("io", "Imported OBJ: " + std::to_string(mScene.triangles.size()) + " tris, " +
                std::to_string(mSBVH.nodes.size()) + " SBVH nodes.");
    return true;
}

bool VulkanEngine::importGLB(const std::vector<uint8_t>& bytes, std::string& err) {
    SceneData next;
    if (!loadGLBFromBytes(bytes, next, err)) {
        LOGE("io", err);
        return false;
    }
    std::lock_guard<std::mutex> lock(mSceneMutex);
    mScene = std::move(next);
    mSBVH = buildSBVH(mScene.triangles, 0.00001f, 8);
    uploadSceneToGPU();
    LOGOK("io", "Imported GLB: " + std::to_string(mScene.triangles.size()) + " tris, " +
                std::to_string(mSBVH.nodes.size()) + " SBVH nodes.");
    return true;
}

std::string VulkanEngine::exportCurrentOBJ() {
    std::lock_guard<std::mutex> lock(mSceneMutex);
    return exportSceneToOBJ(mScene);
}

void VulkanEngine::updateMaterial(int matId, float r, float g, float b, float roughness, float metallic, float ior) {
    std::lock_guard<std::mutex> lock(mSceneMutex);
    if (matId < 0 || matId >= static_cast<int>(mScene.materials.size())) return;
    auto& m = mScene.materials[matId];
    m.albedoRough = {r, g, b, roughness};
    m.emitMetallic.w = metallic;
    m.optical.x = ior;
    if (mBufMats.mapped) {
        std::memcpy(mBufMats.mapped, mScene.materials.data(), mScene.materials.size() * sizeof(Material));
    }
}

void VulkanEngine::setThermalThrottled(bool throttled) {
    bool prev = mThermalThrottled.exchange(throttled);
    if (throttled && !prev) {
        LOGW("thermal", "Device throttling detected; inserting inter-batch cooldown.");
    }
}

void VulkanEngine::onSurfaceCreated(ANativeWindow* window) {
    std::lock_guard<std::mutex> lock(mSurfaceMutex);
    if (mWindow && mWindow != window) {
        ANativeWindow_release(mWindow);
    }
    mWindow = window;
    createSwapchain();
}

void VulkanEngine::onSurfaceChanged(int width, int height) {
    std::lock_guard<std::mutex> lock(mSurfaceMutex);
    (void)width;
    (void)height;
    destroySwapchain();
    createSwapchain();
}

void VulkanEngine::onSurfaceDestroyed() {
    std::lock_guard<std::mutex> lock(mSurfaceMutex);
    destroySwapchain();
    if (mWindow) {
        ANativeWindow_release(mWindow);
        mWindow = nullptr;
    }
}

bool VulkanEngine::createSwapchain() {
    if (!mWindow || !mInstance) return false;
    if (mSurface) vkDestroySurfaceKHR(mInstance, mSurface, nullptr);

    VkAndroidSurfaceCreateInfoKHR asci{VK_STRUCTURE_TYPE_ANDROID_SURFACE_CREATE_INFO_KHR};
    asci.window = mWindow;
    if (vkCreateAndroidSurfaceKHR(mInstance, &asci, nullptr, &mSurface) != VK_SUCCESS) return false;

    VkSurfaceCapabilitiesKHR caps;
    vkGetPhysicalDeviceSurfaceCapabilitiesKHR(mPhysDevice, mSurface, &caps);
    mSwapExtent = caps.currentExtent;
    if (mSwapExtent.width == 0 || mSwapExtent.height == 0) return false;

    VkSwapchainCreateInfoKHR sci{VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR};
    sci.surface = mSurface;
    sci.minImageCount = std::min(caps.maxImageCount > 0 ? caps.maxImageCount : 3u, caps.minImageCount + 1);
    sci.imageFormat = VK_FORMAT_R8G8B8A8_UNORM;
    sci.imageColorSpace = VK_COLOR_SPACE_SRGB_NONLINEAR_KHR;
    sci.imageExtent = mSwapExtent;
    sci.imageArrayLayers = 1;
    sci.imageUsage = VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
    sci.imageSharingMode = VK_SHARING_MODE_EXCLUSIVE;
    sci.preTransform = caps.currentTransform;
    sci.compositeAlpha = VK_COMPOSITE_ALPHA_INHERIT_BIT_KHR;
    sci.presentMode = VK_PRESENT_MODE_FIFO_KHR;
    sci.clipped = VK_TRUE;

    if (vkCreateSwapchainKHR(mDevice, &sci, nullptr, &mSwapchain) != VK_SUCCESS) {
        return false;
    }

    uint32_t imgCount = 0;
    vkGetSwapchainImagesKHR(mDevice, mSwapchain, &imgCount, nullptr);
    mSwapImages.resize(imgCount);
    vkGetSwapchainImagesKHR(mDevice, mSwapchain, &imgCount, mSwapImages.data());
    return true;
}

void VulkanEngine::destroySwapchain() {
    if (mDevice && mSwapchain) {
        vkDeviceWaitIdle(mDevice);
        vkDestroySwapchainKHR(mDevice, mSwapchain, nullptr);
    }
    mSwapchain = VK_NULL_HANDLE;
    mSwapImages.clear();
}

void VulkanEngine::prepareRenderBuffers() {
    vkResetFences(mDevice, 1, &mFence);
    vkResetCommandBuffer(mCmdBuf, 0);

    VkCommandBufferBeginInfo bi{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    vkBeginCommandBuffer(mCmdBuf, &bi);

    // Save previous render for A/B split-screen comparison
    VkBufferCopy prevCopy{0, 0, static_cast<VkDeviceSize>(mAllocatedRes) * mAllocatedRes * 4};
    vkCmdCopyBuffer(mCmdBuf, mBufPreviewRGBA.buf, mBufPrevDisplay.buf, 1, &prevCopy);

    // Clear worklists & debug stats, set indirect dispatch y=1, z=1
    vkCmdFillBuffer(mCmdBuf, mBufWorklists.buf, 0, mBufWorklists.size, 0);
    vkCmdFillBuffer(mCmdBuf, mBufDebugStats.buf, 0, mBufDebugStats.size, 0);
    uint32_t one = 1u;
    vkCmdUpdateBuffer(mCmdBuf, mBufWorklists.buf, 4, 4, &one);   // worklists[1] = 1
    vkCmdUpdateBuffer(mCmdBuf, mBufWorklists.buf, 8, 4, &one);   // worklists[2] = 1
    vkCmdUpdateBuffer(mCmdBuf, mBufWorklists.buf, 20, 4, &one);  // worklists[5] = 1
    vkCmdUpdateBuffer(mCmdBuf, mBufWorklists.buf, 24, 4, &one);  // worklists[6] = 1

    VkMemoryBarrier mb{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
    mb.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    mb.dstAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT;
    vkCmdPipelineBarrier(mCmdBuf, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                         0, 1, &mb, 0, nullptr, 0, nullptr);
    vkEndCommandBuffer(mCmdBuf);

    VkSubmitInfo si{VK_STRUCTURE_TYPE_SUBMIT_INFO};
    si.commandBufferCount = 1;
    si.pCommandBuffers = &mCmdBuf;
    vkQueueSubmit(mQueue, 1, &si, mFence);
    vkWaitForFences(mDevice, 1, &mFence, VK_TRUE, UINT64_MAX);
}

void VulkanEngine::runComputeSingle(VkPipeline pipe, const PushConstants& pc, uint32_t gx, uint32_t gy, uint32_t gz, float* outGpuMs) {
    vkResetFences(mDevice, 1, &mFence);
    vkResetCommandBuffer(mCmdBuf, 0);

    VkCommandBufferBeginInfo bi{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    vkBeginCommandBuffer(mCmdBuf, &bi);
    vkCmdResetQueryPool(mCmdBuf, mTimestampPool, 0, 2);
    vkCmdWriteTimestamp(mCmdBuf, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, mTimestampPool, 0);

    vkCmdBindPipeline(mCmdBuf, VK_PIPELINE_BIND_POINT_COMPUTE, pipe);
    vkCmdBindDescriptorSets(mCmdBuf, VK_PIPELINE_BIND_POINT_COMPUTE, mPipeLayout, 0, 1, &mDescSet, 0, nullptr);
    vkCmdPushConstants(mCmdBuf, mPipeLayout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(PushConstants), &pc);
    vkCmdDispatch(mCmdBuf, gx, gy, gz);

    vkCmdWriteTimestamp(mCmdBuf, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, mTimestampPool, 1);
    vkEndCommandBuffer(mCmdBuf);

    VkSubmitInfo si{VK_STRUCTURE_TYPE_SUBMIT_INFO};
    si.commandBufferCount = 1;
    si.pCommandBuffers = &mCmdBuf;
    vkQueueSubmit(mQueue, 1, &si, mFence);
    vkWaitForFences(mDevice, 1, &mFence, VK_TRUE, UINT64_MAX);

    if (outGpuMs) {
        uint64_t ts[2] = {};
        if (vkGetQueryPoolResults(mDevice, mTimestampPool, 0, 2, sizeof(ts), ts, sizeof(uint64_t),
                                  VK_QUERY_RESULT_64_BIT | VK_QUERY_RESULT_WAIT_BIT) == VK_SUCCESS) {
            *outGpuMs = static_cast<float>((ts[1] - ts[0]) * double(mTimestampPeriodNs) / 1e6);
        }
    }
}

void VulkanEngine::runComputeIndirect(VkPipeline pipe, const PushConstants& pc, VkDeviceSize indirectOffset, float* outGpuMs) {
    vkResetFences(mDevice, 1, &mFence);
    vkResetCommandBuffer(mCmdBuf, 0);

    VkCommandBufferBeginInfo bi{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    vkBeginCommandBuffer(mCmdBuf, &bi);
    vkCmdResetQueryPool(mCmdBuf, mTimestampPool, 0, 2);
    vkCmdWriteTimestamp(mCmdBuf, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, mTimestampPool, 0);

    vkCmdBindPipeline(mCmdBuf, VK_PIPELINE_BIND_POINT_COMPUTE, pipe);
    vkCmdBindDescriptorSets(mCmdBuf, VK_PIPELINE_BIND_POINT_COMPUTE, mPipeLayout, 0, 1, &mDescSet, 0, nullptr);
    vkCmdPushConstants(mCmdBuf, mPipeLayout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(PushConstants), &pc);
    vkCmdDispatchIndirect(mCmdBuf, mBufWorklists.buf, indirectOffset);

    vkCmdWriteTimestamp(mCmdBuf, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, mTimestampPool, 1);
    vkEndCommandBuffer(mCmdBuf);

    VkSubmitInfo si{VK_STRUCTURE_TYPE_SUBMIT_INFO};
    si.commandBufferCount = 1;
    si.pCommandBuffers = &mCmdBuf;
    vkQueueSubmit(mQueue, 1, &si, mFence);
    vkWaitForFences(mDevice, 1, &mFence, VK_TRUE, UINT64_MAX);

    if (outGpuMs) {
        uint64_t ts[2] = {};
        if (vkGetQueryPoolResults(mDevice, mTimestampPool, 0, 2, sizeof(ts), ts, sizeof(uint64_t),
                                  VK_QUERY_RESULT_64_BIT | VK_QUERY_RESULT_WAIT_BIT) == VK_SUCCESS) {
            *outGpuMs = static_cast<float>((ts[1] - ts[0]) * double(mTimestampPeriodNs) / 1e6);
        }
    }
}

void VulkanEngine::blitPreviewToSwapchain() {
    std::lock_guard<std::mutex> lock(mSurfaceMutex);
    if (!mSwapchain || !mPreviewImage || mAllocatedRes <= 0) return;

    uint32_t imgIdx = 0;
    VkResult acq = vkAcquireNextImageKHR(mDevice, mSwapchain, 50000000ULL, mImgAvailSem, VK_NULL_HANDLE, &imgIdx);
    if (acq != VK_SUCCESS && acq != VK_SUBOPTIMAL_KHR) return;

    vkResetFences(mDevice, 1, &mFence);
    vkResetCommandBuffer(mCmdBuf, 0);
    VkCommandBufferBeginInfo bi{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    vkBeginCommandBuffer(mCmdBuf, &bi);

    VkImage dstImg = mSwapImages[imgIdx];

    VkImageMemoryBarrier prevToDst{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
    prevToDst.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    prevToDst.newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    prevToDst.image = mPreviewImage;
    prevToDst.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    prevToDst.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    vkCmdPipelineBarrier(mCmdBuf, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT,
                         0, 0, nullptr, 0, nullptr, 1, &prevToDst);

    VkBufferImageCopy imgCopy{};
    imgCopy.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    imgCopy.imageExtent = {static_cast<uint32_t>(mAllocatedRes), static_cast<uint32_t>(mAllocatedRes), 1};
    vkCmdCopyBufferToImage(mCmdBuf, mBufPreviewRGBA.buf, mPreviewImage, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &imgCopy);

    VkBufferCopy copyRegion{0, 0, static_cast<VkDeviceSize>(mAllocatedRes) * mAllocatedRes * 4};
    vkCmdCopyBuffer(mCmdBuf, mBufPreviewRGBA.buf, mBufStagingReadback, 1, &copyRegion);

    VkImageMemoryBarrier barriers[2]{};
    barriers[0].sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
    barriers[0].oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    barriers[0].newLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
    barriers[0].image = mPreviewImage;
    barriers[0].subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    barriers[0].srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    barriers[0].dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;

    barriers[1].sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
    barriers[1].oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    barriers[1].newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    barriers[1].image = dstImg;
    barriers[1].subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    barriers[1].dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;

    vkCmdPipelineBarrier(mCmdBuf, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT,
                         0, 0, nullptr, 0, nullptr, 2, barriers);

    VkImageBlit blit{};
    blit.srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    blit.srcOffsets[1] = {mAllocatedRes, mAllocatedRes, 1};
    blit.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    blit.dstOffsets[1] = {static_cast<int32_t>(mSwapExtent.width), static_cast<int32_t>(mSwapExtent.height), 1};
    vkCmdBlitImage(mCmdBuf, mPreviewImage, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                   dstImg, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &blit, VK_FILTER_LINEAR);

    VkImageMemoryBarrier toPresent{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
    toPresent.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    toPresent.newLayout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;
    toPresent.image = dstImg;
    toPresent.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    toPresent.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    vkCmdPipelineBarrier(mCmdBuf, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT,
                         0, 0, nullptr, 0, nullptr, 1, &toPresent);

    vkEndCommandBuffer(mCmdBuf);

    VkPipelineStageFlags waitStage = VK_PIPELINE_STAGE_TRANSFER_BIT;
    VkSubmitInfo si{VK_STRUCTURE_TYPE_SUBMIT_INFO};
    si.waitSemaphoreCount = 1;
    si.pWaitSemaphores = &mImgAvailSem;
    si.pWaitDstStageMask = &waitStage;
    si.commandBufferCount = 1;
    si.pCommandBuffers = &mCmdBuf;
    si.signalSemaphoreCount = 1;
    si.pSignalSemaphores = &mRenderDoneSem;
    vkQueueSubmit(mQueue, 1, &si, mFence);
    vkWaitForFences(mDevice, 1, &mFence, VK_TRUE, UINT64_MAX);

    VkPresentInfoKHR pi{VK_STRUCTURE_TYPE_PRESENT_INFO_KHR};
    pi.waitSemaphoreCount = 1;
    pi.pWaitSemaphores = &mRenderDoneSem;
    pi.swapchainCount = 1;
    pi.pSwapchains = &mSwapchain;
    pi.pImageIndices = &imgIdx;
    vkQueuePresentKHR(mQueue, &pi);

    void* ptr = nullptr;
    if (vkMapMemory(mDevice, mMemStagingReadback, 0, copyRegion.size, 0, &ptr) == VK_SUCCESS) {
        std::lock_guard<std::mutex> pLock(mProgressMutex);
        mCpuPreviewW = mAllocatedRes;
        mCpuPreviewH = mAllocatedRes;
        mCpuPreviewCopy.resize(copyRegion.size);
        std::memcpy(mCpuPreviewCopy.data(), ptr, copyRegion.size);
        vkUnmapMemory(mDevice, mMemStagingReadback);
    }
}

void VulkanEngine::triggerInteractivePreview(const RenderParams& params) {
    if (mIsRendering.load()) return;
    int prevRes = std::max(16, params.res / 2);
    if (!createOrResizeBuffers(params.res)) return;

    RenderParams p = params;
    p.triCount = static_cast<int32_t>(mSBVH.packedTriangles.size());
    p.lightCount = static_cast<int32_t>(mScene.lightCDF.size());
    if (mBufParams.mapped) std::memcpy(mBufParams.mapped, &p, sizeof(RenderParams));

    uint32_t g = static_cast<uint32_t>((prevRes + 7) / 8);
    PushConstants pc{0, 0, static_cast<uint32_t>(prevRes), 0, static_cast<uint32_t>(params.seed), 0, 0, 0};
    runComputeSingle(mPipePreview, pc, g, g, 1, nullptr);
    blitPreviewToSwapchain();
}

void VulkanEngine::startRender(const RenderParams& params, bool refineAccum) {
    if (mIsRendering.load()) return;
    if (mWorker.joinable()) mWorker.join();
    mCancelRequested = false;
    mIsRendering = true;
    mWorker = std::thread(&VulkanEngine::workerLoop, this, params, refineAccum);
}

void VulkanEngine::cancelRender() {
    if (mIsRendering.load()) {
        mCancelRequested = true;
        LOGW("render", "Cancel requested; running partial PCG solve on accumulated samples...");
    }
}

void VulkanEngine::runPCGSolve(const RenderParams& params, int maxIters) {
    uint32_t g = static_cast<uint32_t>((params.res + 7) / 8);

    auto barrierTransferToCompute = [&]() {
        VkMemoryBarrier mb{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
        mb.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        mb.dstAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT;
        vkCmdPipelineBarrier(mCmdBuf, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                             0, 1, &mb, 0, nullptr, 0, nullptr);
    };
    auto barrierComputeToCompute = [&]() {
        VkMemoryBarrier mb{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
        mb.srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT;
        mb.dstAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT;
        vkCmdPipelineBarrier(mCmdBuf, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                             0, 1, &mb, 0, nullptr, 0, nullptr);
    };
    auto barrierComputeToTransfer = [&]() {
        VkMemoryBarrier mb{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
        mb.srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT;
        mb.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT | VK_ACCESS_TRANSFER_WRITE_BIT;
        vkCmdPipelineBarrier(mCmdBuf, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT,
                             0, 1, &mb, 0, nullptr, 0, nullptr);
    };

    PushConstants pc{0, 0, static_cast<uint32_t>(params.res), 0, 0, 0, 0, 0};

    // Phase 0: Clear dot slots and init r, z, p, rzOld in one submission
    vkResetFences(mDevice, 1, &mFence);
    vkResetCommandBuffer(mCmdBuf, 0);
    VkCommandBufferBeginInfo bi{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    vkBeginCommandBuffer(mCmdBuf, &bi);
    vkCmdFillBuffer(mCmdBuf, mBufWorklists.buf, 40, 16, 0);
    barrierTransferToCompute();
    vkCmdBindPipeline(mCmdBuf, VK_PIPELINE_BIND_POINT_COMPUTE, mPipeStage4);
    vkCmdBindDescriptorSets(mCmdBuf, VK_PIPELINE_BIND_POINT_COMPUTE, mPipeLayout, 0, 1, &mDescSet, 0, nullptr);
    vkCmdPushConstants(mCmdBuf, mPipeLayout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(PushConstants), &pc);
    vkCmdDispatch(mCmdBuf, g, g, 1);
    vkEndCommandBuffer(mCmdBuf);
    VkSubmitInfo si{VK_STRUCTURE_TYPE_SUBMIT_INFO};
    si.commandBufferCount = 1;
    si.pCommandBuffers = &mCmdBuf;
    vkQueueSubmit(mQueue, 1, &si, mFence);
    vkWaitForFences(mDevice, 1, &mFence, VK_TRUE, UINT64_MAX);

    // Batch 4 PCG iterations per submission to minimize CPU-GPU sync overhead while updating preview smoothly
    for (int baseIt = 0; baseIt < maxIters; baseIt += 4) {
        int endIt = std::min(baseIt + 4, maxIters);
        vkResetFences(mDevice, 1, &mFence);
        vkResetCommandBuffer(mCmdBuf, 0);
        vkBeginCommandBuffer(mCmdBuf, &bi);
        vkCmdBindPipeline(mCmdBuf, VK_PIPELINE_BIND_POINT_COMPUTE, mPipeStage4);
        vkCmdBindDescriptorSets(mCmdBuf, VK_PIPELINE_BIND_POINT_COMPUTE, mPipeLayout, 0, 1, &mDescSet, 0, nullptr);

        for (int it = baseIt; it < endIt; ++it) {
            if (it > baseIt) barrierComputeToTransfer();
            vkCmdFillBuffer(mCmdBuf, mBufWorklists.buf, 44, 8, 0);
            barrierTransferToCompute();

            pc.stageOrIter = static_cast<uint32_t>(it);
            pc.flags = 1u;
            vkCmdPushConstants(mCmdBuf, mPipeLayout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(PushConstants), &pc);
            vkCmdDispatch(mCmdBuf, g, g, 1);
            barrierComputeToCompute();

            pc.flags = 2u;
            vkCmdPushConstants(mCmdBuf, mPipeLayout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(PushConstants), &pc);
            vkCmdDispatch(mCmdBuf, g, g, 1);
            barrierComputeToCompute();

            pc.flags = 3u;
            vkCmdPushConstants(mCmdBuf, mPipeLayout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(PushConstants), &pc);
            vkCmdDispatch(mCmdBuf, g, g, 1);
            barrierComputeToTransfer();

            VkBufferCopy cpy{48, 40, 4};
            vkCmdCopyBuffer(mCmdBuf, mBufWorklists.buf, mBufWorklists.buf, 1, &cpy);
            barrierTransferToCompute();
        }

        vkEndCommandBuffer(mCmdBuf);
        vkQueueSubmit(mQueue, 1, &si, mFence);
        vkWaitForFences(mDevice, 1, &mFence, VK_TRUE, UINT64_MAX);

        PushConstants pcTone = pc;
        pcTone.flags = 0u;
        runComputeSingle(mPipeTonemap, pcTone, g, g, 1, nullptr);
        blitPreviewToSwapchain();
    }
}

void VulkanEngine::workerLoop(RenderParams params, bool refineAccum) {
    auto tStart = std::chrono::steady_clock::now();
    createOrResizeBuffers(params.res);
    prepareRenderBuffers();

    params.triCount = static_cast<int32_t>(mSBVH.packedTriangles.size());
    params.lightCount = static_cast<int32_t>(mScene.lightCDF.size());
    params.refinePass = refineAccum ? (params.refinePass + 1) : 0;
    if (mBufParams.mapped) std::memcpy(mBufParams.mapped, &params, sizeof(RenderParams));

    std::ostringstream pss;
    pss << "PARAMS: {\"res\":" << params.res << ",\"maxBounces\":" << params.maxBounces
        << ",\"prepassSeeds\":" << params.prepassSeeds << ",\"fbpsGlobalSteps\":" << params.fbpsGlobalSteps
        << ",\"memltRough\":" << params.memltRough << ",\"manifoldIters\":" << params.manifoldIters
        << ",\"erptChains\":" << params.erptChains << ",\"gdptAlpha\":" << params.gdptAlpha
        << ",\"pcgMaxIters\":" << params.pcgMaxIters << ",\"refinePass\":" << params.refinePass << "}";
    LOGPARAM("render", pss.str());

    uint32_t g = static_cast<uint32_t>((params.res + 7) / 8);
    float gpuMs = 0.0f;

    auto updateProg = [&](int st, float pr, const std::string& txt) {
        std::lock_guard<std::mutex> lock(mProgressMutex);
        mProgress.isRendering = true;
        mProgress.stage = st;
        mProgress.progress = pr;
        mProgress.lastGpuMs = gpuMs;
        mProgress.statusText = txt;
    };

    updateProg(0, 0.1f, "Stage 0: Wave64 ReSTIR Pre-Pass");
    PushConstants pc0{0, 0, static_cast<uint32_t>(params.res), 0, static_cast<uint32_t>(params.seed + params.refinePass * 997), 0, 0, 0};
    runComputeSingle(mPipeStage0, pc0, g, g, 1, &gpuMs);
    LOGPERF("stage0", "Stage 0 ReSTIR done (" + std::to_string(gpuMs) + " ms GPU)");
    PushConstants pcTone0 = pc0;
    pcTone0.flags = 1u; // Read accumI before Stage 4 populates aliased pcgVecs
    runComputeSingle(mPipeTonemap, pcTone0, g, g, 1, nullptr);
    blitPreviewToSwapchain();

    if (!mCancelRequested.load()) {
        updateProg(1, 0.35f, "Stage 1: Global GD-FBPS");
        int tileBatch = 64;
        for (int ty = 0; ty < params.res && !mCancelRequested.load(); ) {
            int rowH = std::min(tileBatch, params.res - ty);
            for (int tx = 0; tx < params.res && !mCancelRequested.load(); ) {
                int bw = std::min(tileBatch, params.res - tx);
                int bh = rowH;
                uint32_t gx = static_cast<uint32_t>((bw + 7) / 8);
                uint32_t gy = static_cast<uint32_t>((bh + 7) / 8);
                PushConstants pc1{static_cast<uint32_t>(tx), static_cast<uint32_t>(ty), static_cast<uint32_t>(params.res), 1, pc0.seedOffset, 0, 0, 0};
                runComputeSingle(mPipeStage1, pc1, gx, gy, 1, &gpuMs);
                tx += bw;
                if (gpuMs > 1500.0f && tileBatch > 16) {
                    tileBatch /= 2;
                    LOGW("pacer", "Batch slow (" + std::to_string(gpuMs) + " ms); shrinking tileBatch=" + std::to_string(tileBatch));
                }
                if (mThermalThrottled.load()) {
                    std::this_thread::sleep_for(std::chrono::milliseconds(2));
                }
            }
            ty += rowH;
        }
        LOGPERF("stage1", "Stage 1 Global GD-FBPS done (" + std::to_string(gpuMs) + " ms GPU)");
    }

    if (!mCancelRequested.load()) {
        updateProg(2, 0.60f, "Stage 2: Manifold + Guided Local GD-FBPS");
        float ms2a = 0.0f, ms2b = 0.0f;
        runComputeIndirect(mPipeStage2A, pc0, 0, &ms2a);
        runComputeSingle(mPipeStage2B, pc0, g, g, 1, &ms2b);
        gpuMs = ms2a + ms2b;
        LOGPERF("stage2", "Stage 2 Manifold (" + std::to_string(ms2a) + " ms) + Local (" + std::to_string(ms2b) + " ms)");
    }

    if (!mCancelRequested.load()) {
        updateProg(3, 0.80f, "Stage 3: Rejection-Free FBPS-ERPT");
        runComputeIndirect(mPipeStage3, pc0, 16, &gpuMs);
        LOGPERF("stage3", "Stage 3 Rejection-Free FBPS-ERPT done (" + std::to_string(gpuMs) + " ms GPU)");
    }

    int iters = mCancelRequested.load() ? std::min(6, params.pcgMaxIters) : params.pcgMaxIters;
    updateProg(4, 0.92f, "Stage 4: TwoSum Jacobi-PCG Poisson");
    runPCGSolve(params, iters);

    uint64_t hash = 14695981039346656037ULL;
    {
        std::lock_guard<std::mutex> lock(mProgressMutex);
        for (uint8_t b : mCpuPreviewCopy) {
            hash ^= b;
            hash *= 1099511628211ULL;
        }
        mProgress.isRendering = false;
        mProgress.progress = 1.0f;
        mProgress.outputHash = hash;
        mProgress.statusText = mCancelRequested.load() ? "Cancelled (Partial)" : "Complete";
    }

    auto tEnd = std::chrono::steady_clock::now();
    double wallMs = std::chrono::duration<double, std::milli>(tEnd - tStart).count();
    std::ostringstream done;
    done << "Render complete in " << wallMs << " ms | Hash=0x" << std::hex << hash;
    LOGOK("render", done.str());
    mIsRendering = false;
}

RenderProgress VulkanEngine::getProgress() const {
    std::lock_guard<std::mutex> lock(mProgressMutex);
    return mProgress;
}

InspectResult VulkanEngine::inspectPixel(int viewX, int viewY, int viewW, int viewH) {
    InspectResult res;
    std::lock_guard<std::mutex> lock(mProgressMutex);
    if (mCpuPreviewCopy.empty() || viewW <= 0 || viewH <= 0) return res;
    int px = std::clamp((viewX * mCpuPreviewW) / viewW, 0, mCpuPreviewW - 1);
    int py = std::clamp((viewY * mCpuPreviewH) / viewH, 0, mCpuPreviewH - 1);
    size_t idx = (static_cast<size_t>(py) * mCpuPreviewW + px) * 4;
    if (idx + 3 < mCpuPreviewCopy.size()) {
        res.valid = true;
        res.x = px;
        res.y = py;
        res.r = mCpuPreviewCopy[idx] / 255.0f;
        res.g = mCpuPreviewCopy[idx + 1] / 255.0f;
        res.b = mCpuPreviewCopy[idx + 2] / 255.0f;
        LOGI("inspect", "Pixel(" + std::to_string(px) + "," + std::to_string(py) + ") RGB=(" +
                        std::to_string(mCpuPreviewCopy[idx]) + "," +
                        std::to_string(mCpuPreviewCopy[idx + 1]) + "," +
                        std::to_string(mCpuPreviewCopy[idx + 2]) + ")");
    }
    return res;
}

bool VulkanEngine::copyPreviewRGBA8(uint8_t* dstBuffer, size_t maxBytes, int& outW, int& outH) {
    std::lock_guard<std::mutex> lock(mProgressMutex);
    if (mCpuPreviewCopy.empty() || mCpuPreviewCopy.size() > maxBytes) return false;
    std::memcpy(dstBuffer, mCpuPreviewCopy.data(), mCpuPreviewCopy.size());
    outW = mCpuPreviewW;
    outH = mCpuPreviewH;
    return true;
}

} // namespace cvk
