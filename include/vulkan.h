#ifndef VULKAN_H
#define VULKAN_H

#include <vector>
#include <array>
#include "render.h"
#include <vulkan/vulkan.h>

//
// Context for Vulkan rendering
//
struct VulkanContext
{
    VkInstance instance{};
    VkPhysicalDevice physicalDevice{};
    VkDevice device{};
    VkQueue graphicsQueue{};
    VkCommandPool commandPool{};
    VkSurfaceKHR surface{};
    VkSwapchainKHR swapchain{};
    std::vector<VkImage> swapchainImages;
    VkFormat swapchainFormat{};
    VkExtent2D swapchainExtent{};
    // Per-frame synchronization and command buffers
    static constexpr uint32_t MAX_FRAMES_IN_FLIGHT = 2;
    VkSemaphore imageAvailableSemaphores[MAX_FRAMES_IN_FLIGHT]{};
    // Presentation lifetime follows acquired swapchain images, not frame fences.
    std::vector<VkSemaphore> renderFinishedSemaphores;
    VkFence inFlightFences[MAX_FRAMES_IN_FLIGHT]{};
    VkCommandBuffer commandBuffers[MAX_FRAMES_IN_FLIGHT]{};
    // Optional completion tracking; WSI acquire/present remain binary.
    VkSemaphore graphicsTimeline{};
    PFN_vkWaitSemaphoresKHR waitSemaphores{};
    uint64_t submittedTimelineValue = 0;
    uint64_t frameTimelineValues[MAX_FRAMES_IN_FLIGHT]{};
    VkQueue transferQueue{};
    uint32_t transferQueueFamily = 0;
    VkCommandPool transferCommandPool{};
    VkCommandBuffer transferCommandBuffers[MAX_FRAMES_IN_FLIGHT]{};
    VkSemaphore transferFinished[MAX_FRAMES_IN_FLIGHT]{};
    bool transferPending[MAX_FRAMES_IN_FLIGHT]{};
    bool dedicatedTransfer = false;
    // Optional presentation telemetry, in nanoseconds; no scheduled pacing.
    PFN_vkGetPastPresentationTimingGOOGLE getPastPresentationTiming{};
    PFN_vkGetRefreshCycleDurationGOOGLE getRefreshCycleDuration{};
    uint32_t nextPresentId = 1;
    uint64_t refreshDurationNs = 0;
    uint64_t lastActualPresentNs = 0;
    uint64_t lastPresentIntervalNs = 0;
    uint64_t lastPresentMarginNs = 0;
    uint32_t currentFrame = 0;
    uint32_t acquiredImageIndex = 0;
    bool swapchainNeedsRebuild = false;
    VkPhysicalDeviceMemoryProperties memoryProperties{};

    // Device-local RGBA8 texture; CPU fallback staging is allocated on demand
    VkImage textureImage{};                 // device-local, optimal tiling
    VkDeviceMemory textureImageMemory{};    // device-local
    VkImageView textureImageView{};
    VkBuffer stagingBuffer{};               // host-visible, persistent map
    VkDeviceMemory stagingBufferMemory{};
    void *mappedStagingData{};
    VkDeviceSize stagingRowPitch{};
    VkImageLayout textureImageLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    uint32_t graphicsQueueFamily = 0;
    std::vector<uint8_t> previousFrameData[MAX_FRAMES_IN_FLIGHT];
    bool forceFullUpdate[MAX_FRAMES_IN_FLIGHT] = {true, true};
    bool indexedInput[MAX_FRAMES_IN_FLIGHT]{};
    std::array<uint32_t, 256> previousPalettes[MAX_FRAMES_IN_FLIGHT]{};
    VideoUploadState indexedUploads[MAX_FRAMES_IN_FLIGHT];
    uint32_t textureWidth = 0;
    uint32_t textureHeight = 0;
    // Prepared copy regions for this frame (row-batched when possible)
    std::vector<VkBufferImageCopy> pendingCopyRegions;

    // --- GPU compute pipeline for RGB24 -> RGBA8 ---
    VkDescriptorSetLayout computeDescSetLayout{};
    VkPipelineLayout computePipelineLayout{};
    VkPipeline computePipeline{};
    VkDescriptorPool computeDescPool{};
    VkDescriptorSet computeDescSets[MAX_FRAMES_IN_FLIGHT]{};
    VkBuffer rgbInputBuffer{};               // host-visible storage buffer (RGB24)
    VkDeviceMemory rgbInputBufferMemory{};
    void* mappedRGBInput{};
    VkDeviceSize rgbInputBufferSize{};
    VkDeviceSize rgbInputFrameStride{};
    bool inputBufferIndexed = false;
    bool doCompute = false;                 // set per-frame if compute should run
    
    // --- GPU raycasting pipeline ---
    VkDescriptorSetLayout raycastDescSetLayout{};
    VkPipelineLayout raycastPipelineLayout{};
    VkPipeline raycastPipeline{};
    VkDescriptorPool raycastDescPool{};
    VkDescriptorSet raycastDescSets[MAX_FRAMES_IN_FLIGHT]{};
    // Each upload/descriptor slot retires with its graphics completion value.
    // Transfer writes can overlap the other slot's compute reads.
    struct RaycastSlot {
        VkBuffer tileMapBuffer{};
        VkDeviceMemory tileMapBufferMemory{};
        VkDeviceSize tileMapBufferSize{};
        VkBuffer edgeOffsetsBuffer{};
        VkDeviceMemory edgeOffsetsBufferMemory{};
        VkDeviceSize edgeOffsetsBufferSize{};
        uint32_t lastMapWidth = 0, lastMapHeight = 0;
        uint64_t uploadedExploredRevision = 0;
        const void *uploadedMap = nullptr;
        bool raycastIntroWasActive = false;
        bool descriptorsDirty = true;
    } raycastSlots[MAX_FRAMES_IN_FLIGHT];
    VkBuffer raycastUploadBuffer{};
    VkDeviceMemory raycastUploadMemory{};
    void *mappedRaycastUpload{};
    VkDeviceSize raycastUploadStride{};

};

extern VulkanContext vkCtx;

//==========================================================

// Function prototypes

void initializeVulkan();
void resizeVulkanTexture(uint32_t width, uint32_t height);
void recreateSwapchain(uint32_t width, uint32_t height);
void renderFrameVk();
void renderFrameRaycastVk();
void renderFrameRaycastVkGPU();
void presentFrame();
void cleanupVulkan();

// Renderer-specific resize entry (called from window.cpp)
void handleResizeVulkan(uint32_t newW, uint32_t newH);

#endif
