// Dear ImGui: standalone example application for SDL3 + Vulkan

// Learn about Dear ImGui:
// - FAQ                  https://dearimgui.com/faq
// - Getting Started      https://dearimgui.com/getting-started
// - Documentation        https://dearimgui.com/docs (same as your local docs/ folder).
// - Introduction, links and more at the top of imgui.cpp

// Important note to the reader who wish to integrate imgui_impl_vulkan.cpp/.h in their own engine/app.
// - Common ImGui_ImplVulkan_XXX functions and structures are used to interface with imgui_impl_vulkan.cpp/.h.
//   You will use those if you want to use this rendering backend in your engine/app.
// - Helper ImGui_ImplVulkanH_XXX functions and structures are only used by this example (main.cpp) and by
//   the backend itself (imgui_impl_vulkan.cpp), but should PROBABLY NOT be used by your own engine/app code.
// Read comments in imgui_impl_vulkan.h.

#include "imgui.h"
#include "imgui_impl_sdl3.h"
#include "imgui_impl_vulkan.h"
#ifdef IMGUI_IMPL_VULKAN_USE_VOLK
#include <volk.h>
#endif
#include <Aether/Core/CelestialMath.h>
#include <Aether/Renderer/PlanetaryProjection.h>
#include <Aether/World/CelestialCamera.h>
#include <Aether/Renderer/VulkanBootstrap.h>
#include <vk_mem_alloc.h>
#include <vector>
#include <functional>
#include <stdio.h>          // printf, fprintf
#include <stdlib.h>         // abort
#include <SDL3/SDL.h>
#include <SDL3/SDL_vulkan.h>
#include <cstring>
#include <cmath>
#include <fstream>
#include <algorithm>
#include <array>
#include <cstddef>
#include <unordered_map>
#include <unordered_set>
#include <limits>
#include <utility>
#include <glm/glm.hpp>

// This example doesn't compile with Emscripten yet! Awaiting SDL3 support.
#ifdef __EMSCRIPTEN__
#include "../libs/emscripten/emscripten_mainloop_stub.h"
#endif

//#define APP_USE_UNLIMITED_FRAME_RATE
#ifndef NDEBUG
#define APP_USE_VULKAN_DEBUG_REPORT
static VkDebugReportCallbackEXT g_DebugReport = VK_NULL_HANDLE;
#endif

// Data
static VkAllocationCallbacks*   g_Allocator = nullptr;
static VkInstance               g_Instance = VK_NULL_HANDLE;
static VkPhysicalDevice         g_PhysicalDevice = VK_NULL_HANDLE;
static VkDevice                 g_Device = VK_NULL_HANDLE;
static uint32_t                 g_QueueFamily = (uint32_t)-1;
static VkQueue                  g_Queue = VK_NULL_HANDLE;
static VkPipelineCache          g_PipelineCache = VK_NULL_HANDLE;
static VkDescriptorPool         g_DescriptorPool = VK_NULL_HANDLE;
static VmaAllocator              g_VmaAllocator = VK_NULL_HANDLE;

static ImGui_ImplVulkanH_Window g_MainWindowData;
static uint32_t                 g_MinImageCount = 2;
static bool                     g_SwapChainRebuild = false;

struct TerrainGpuPatch {
    /// Latest geomorph weight for this patch. Updated every frame from the
    /// scene, so it is kept next to the buffers rather than in the patch struct.
    float morph_weight = 0.0f;
    VkBuffer vertex_buffer = VK_NULL_HANDLE;
    VmaAllocation vertex_allocation = VK_NULL_HANDLE;
    VkBuffer index_buffer = VK_NULL_HANDLE;
    VmaAllocation index_allocation = VK_NULL_HANDLE;
    uint32_t index_count = 0;
    uint64_t id = 0;
    uint64_t last_used_frame = 0;
    std::array<double, 3> origin_body_m{};
    uint64_t body_id = 0;
    /// Bounding radius of the patch in metres, for far-plane rejection. Filled in
    /// when the patch is uploaded, from the extent of its vertices.
    float radius_m = 0.0f;
};

struct TerrainPushConstants {
    glm::mat4 view_projection{1.0f};
    glm::vec4 patch_origin_relative_m{0.0f};
    glm::vec4 light_direction_and_height_scale{0.0f};
    /// Body rotation as (x, y, z, w). A quaternion keeps the push-constant
    /// block under Vulkan's 128-byte guaranteed minimum.
    glm::vec4 body_rotation_xyzw{0.0f, 0.0f, 0.0f, 1.0f};
    /// `.x` is the geomorph weight in [0, 1]; 1 draws the parent LOD shape.
    /// The block is exactly 128 bytes, the guaranteed minimum, so any addition
    /// needs a uniform buffer instead of a push constant.
    glm::vec4 morph{0.0f};
};
static_assert(sizeof(TerrainPushConstants) == 128,
              "terrain push constants must fit Vulkan's 128-byte guarantee");

struct SkyPushConstants {
    glm::mat4 inverse_view_projection{1.0f};
    glm::vec4 sun_direction_angular_radius{0.0f, 0.0f, -1.0f, 0.00465f};
    glm::vec4 sun_color_intensity{1.0f, 0.96f, 0.9f, 3.0f};
};

static VkPipeline g_TerrainPipeline = VK_NULL_HANDLE;
static VkPipelineLayout g_TerrainPipelineLayout = VK_NULL_HANDLE;
static std::unordered_map<uint64_t, TerrainGpuPatch> g_TerrainGpuPatches;
static std::unordered_map<uint64_t, aether::render::VulkanCelestialTransform> g_TerrainBodies;
static aether::render::VulkanCelestialTransform g_TerrainPrimaryBody;
static aether::DVec3 g_TerrainSunDirection{0.0, 0.0, -1.0};
static std::vector<uint64_t> g_TerrainDrawPatchIds;
static std::vector<uint64_t> g_TerrainUploadCompletions;
static bool g_CameraMouseLook = false;
static uint64_t g_TerrainFrameSerial = 0;
static float g_TerrainCameraDistanceM = 0.0f;
static float g_TerrainPlanetRadiusM = 0.0f;
static float g_TerrainReliefM = 1.0f;
static float g_TerrainSunAngularRadiusRad = 0.00465f;
static glm::vec3 g_TerrainSunColor{1.0f, 0.96f, 0.9f};
static float g_TerrainSunIntensity = 3.0f;
static VkPipeline g_SkyPipeline = VK_NULL_HANDLE;
static VkPipelineLayout g_SkyPipelineLayout = VK_NULL_HANDLE;
/// True when the app drives the camera itself (walk mode, a vehicle, a scripted
/// path) and the free-fly camera must not also move it. Without this the two
/// controllers add up: the walker would be pushed by collision and then shoved
/// sideways again by the fly camera every frame.
static bool g_AppOwnsCamera = false;
/// Set when the app supplies a camera pose. A frame where the app owns the camera
/// normally also overrides it; but on the frame the player *boards* the ship the app
/// stops overriding and the engine's fly controller has to resume from the pose the
/// app just wrote. Without this, `UpdatePlanetCamera` runs before the app callback
/// and moves the stale pose first, so the ship re-appears one fly-step away from
/// where it was parked.
static bool g_AppSuppliedCamera = false;

static aether::render::VulkanCameraState g_CameraState;
// Surface-clearance policy from the last scene, applied after input movement.
static bool g_ClampToSurface = false;
static double g_MinimumClearanceM = 2.0;
static std::function<bool(std::uint64_t, const std::array<double, 3>&, double&)>
    g_SampleSurfaceHeight;

// Depth attachment owned by the engine, not by the ImGui helper: the helper
// builds a color-only render pass, so the pass is rebuilt here with a D32
// depth attachment that terrain depth-tests and depth-writes against.
static const VkFormat g_DepthFormat = VK_FORMAT_D32_SFLOAT;
static VkClearValue g_ClearValues[2]{};
static VkImage g_DepthImage = VK_NULL_HANDLE;
static VmaAllocation g_DepthAllocation = VK_NULL_HANDLE;
static VkImageView g_DepthImageView = VK_NULL_HANDLE;
static VkExtent2D g_DepthExtent{0, 0};
// Kept so the ImGui main pipeline can be recreated against the rebuilt render
// pass; the backend copies this struct into its own init info.
static ImGui_ImplVulkan_PipelineInfo g_ImGuiPipelineInfo;

#ifdef APP_USE_VULKAN_DEBUG_REPORT
static bool                     g_DebugReportEnabled = false;
#endif

static void check_vk_result(VkResult err)
{
    if (err == VK_SUCCESS)
        return;
    fprintf(stderr, "[vulkan] Error: VkResult = %d\n", err);
    if (err < 0)
        abort();
}

#ifdef APP_USE_VULKAN_DEBUG_REPORT
static VKAPI_ATTR VkBool32 VKAPI_CALL debug_report(VkDebugReportFlagsEXT flags, VkDebugReportObjectTypeEXT objectType, uint64_t object, size_t location, int32_t messageCode, const char* pLayerPrefix, const char* pMessage, void* pUserData)
{
    (void)flags; (void)object; (void)location; (void)messageCode; (void)pUserData; (void)pLayerPrefix; // Unused arguments
    fprintf(stderr, "[vulkan] Debug report from ObjectType: %i\nMessage: %s\n\n", objectType, pMessage);
    return VK_FALSE;
}
#endif // APP_USE_VULKAN_DEBUG_REPORT

static bool IsExtensionAvailable(const ImVector<VkExtensionProperties>& properties, const char* extension)
{
    for (const VkExtensionProperties& p : properties)
        if (strcmp(p.extensionName, extension) == 0)
            return true;
    return false;
}

static void SetupVulkan(ImVector<const char*> instance_extensions)
{
    VkResult err;
#ifdef IMGUI_IMPL_VULKAN_USE_VOLK
    err = volkInitialize();
    // volkInitialize reports -3 (VK_ERROR_INITIALIZATION_FAILED) when no Vulkan
    // runtime is installed at all. check_vk_result would abort() on that, so the
    // user saw a bare crash with a numeric code and no explanation. Name the
    // problem and exit cleanly instead.
    if (err != VK_SUCCESS) {
        fprintf(stderr,
                "\n[vulkan] Could not load the Vulkan runtime (VkResult = %d).\n"
                "  The planetary sandbox needs a Vulkan-capable GPU driver.\n"
                "  * Windows: install the graphics driver from your GPU vendor;\n"
                "    the loader is vulkan-1.dll in the system directory.\n"
                "  * Linux: install the vendor driver package, for example\n"
                "        mesa-vulkan-drivers  (Intel/AMD)\n"
                "        nvidia-driver-<version>  (NVIDIA)\n"
                "  * Verify with: vulkaninfo --summary\n"
                "\n", static_cast<int>(err));
        std::exit(EXIT_FAILURE);
    }
#endif

    // Create Vulkan Instance
    {
        VkApplicationInfo application_info = {};
        application_info.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO;
        application_info.pApplicationName = "AETHER Planetary Sandbox";
        application_info.applicationVersion = VK_MAKE_API_VERSION(0, 0, 1, 0);
        application_info.pEngineName = "AETHER Engine";
        application_info.engineVersion = VK_MAKE_API_VERSION(0, 0, 1, 0);
        application_info.apiVersion = VK_API_VERSION_1_1;

        VkInstanceCreateInfo create_info = {};
        create_info.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO;
        create_info.pApplicationInfo = &application_info;

        // Enumerate available extensions
        uint32_t properties_count;
        ImVector<VkExtensionProperties> properties;
        vkEnumerateInstanceExtensionProperties(nullptr, &properties_count, nullptr);
        properties.resize(properties_count);
        err = vkEnumerateInstanceExtensionProperties(nullptr, &properties_count, properties.Data);
        check_vk_result(err);

        // Enable required extensions
        if (IsExtensionAvailable(properties, VK_KHR_GET_PHYSICAL_DEVICE_PROPERTIES_2_EXTENSION_NAME))
            instance_extensions.push_back(VK_KHR_GET_PHYSICAL_DEVICE_PROPERTIES_2_EXTENSION_NAME);
#ifdef VK_KHR_PORTABILITY_ENUMERATION_EXTENSION_NAME
        if (IsExtensionAvailable(properties, VK_KHR_PORTABILITY_ENUMERATION_EXTENSION_NAME))
        {
            instance_extensions.push_back(VK_KHR_PORTABILITY_ENUMERATION_EXTENSION_NAME);
            create_info.flags |= VK_INSTANCE_CREATE_ENUMERATE_PORTABILITY_BIT_KHR;
        }
#endif

        // Validation is enabled only when both the Khronos layer and debug-report
        // extension are available; release/dev machines without them still boot.
#ifdef APP_USE_VULKAN_DEBUG_REPORT
        uint32_t layer_count = 0;
        ImVector<VkLayerProperties> layers;
        vkEnumerateInstanceLayerProperties(&layer_count, nullptr);
        layers.resize(layer_count);
        vkEnumerateInstanceLayerProperties(&layer_count, layers.Data);
        bool validation_layer_available = false;
        for (const VkLayerProperties& layer : layers)
            if (strcmp(layer.layerName, "VK_LAYER_KHRONOS_validation") == 0)
                validation_layer_available = true;
        if (validation_layer_available && IsExtensionAvailable(properties, VK_EXT_DEBUG_REPORT_EXTENSION_NAME))
        {
            static const char* validation_layers[] = { "VK_LAYER_KHRONOS_validation" };
            create_info.enabledLayerCount = 1;
            create_info.ppEnabledLayerNames = validation_layers;
            instance_extensions.push_back(VK_EXT_DEBUG_REPORT_EXTENSION_NAME);
            g_DebugReportEnabled = true;
            fprintf(stdout, "[vulkan] Khronos validation enabled\n");
        }
        else
        {
            fprintf(stdout, "[vulkan] validation layer unavailable; continuing without it\n");
        }
#endif

        // Create Vulkan Instance
        create_info.enabledExtensionCount = (uint32_t)instance_extensions.Size;
        create_info.ppEnabledExtensionNames = instance_extensions.Data;
        err = vkCreateInstance(&create_info, g_Allocator, &g_Instance);
        check_vk_result(err);
#ifdef IMGUI_IMPL_VULKAN_USE_VOLK
        volkLoadInstance(g_Instance);
#endif

        // Setup the debug report callback
#ifdef APP_USE_VULKAN_DEBUG_REPORT
        if (g_DebugReportEnabled)
        {
        auto f_vkCreateDebugReportCallbackEXT = (PFN_vkCreateDebugReportCallbackEXT)vkGetInstanceProcAddr(g_Instance, "vkCreateDebugReportCallbackEXT");
        IM_ASSERT(f_vkCreateDebugReportCallbackEXT != nullptr);
        VkDebugReportCallbackCreateInfoEXT debug_report_ci = {};
        debug_report_ci.sType = VK_STRUCTURE_TYPE_DEBUG_REPORT_CALLBACK_CREATE_INFO_EXT;
        debug_report_ci.flags = VK_DEBUG_REPORT_ERROR_BIT_EXT | VK_DEBUG_REPORT_WARNING_BIT_EXT | VK_DEBUG_REPORT_PERFORMANCE_WARNING_BIT_EXT;
        debug_report_ci.pfnCallback = debug_report;
        debug_report_ci.pUserData = nullptr;
        err = f_vkCreateDebugReportCallbackEXT(g_Instance, &debug_report_ci, g_Allocator, &g_DebugReport);
        check_vk_result(err);
        }
#endif
    }

    // Select Physical Device (GPU)
    g_PhysicalDevice = ImGui_ImplVulkanH_SelectPhysicalDevice(g_Instance);
    IM_ASSERT(g_PhysicalDevice != VK_NULL_HANDLE);

    // Select graphics queue family
    g_QueueFamily = ImGui_ImplVulkanH_SelectQueueFamilyIndex(g_PhysicalDevice);
    IM_ASSERT(g_QueueFamily != (uint32_t)-1);

    // Create Logical Device (with 1 queue)
    {
        ImVector<const char*> device_extensions;
        device_extensions.push_back("VK_KHR_swapchain");

        // Enumerate physical device extension
        uint32_t properties_count;
        ImVector<VkExtensionProperties> properties;
        vkEnumerateDeviceExtensionProperties(g_PhysicalDevice, nullptr, &properties_count, nullptr);
        properties.resize(properties_count);
        vkEnumerateDeviceExtensionProperties(g_PhysicalDevice, nullptr, &properties_count, properties.Data);
        if (!IsExtensionAvailable(properties, VK_KHR_SWAPCHAIN_EXTENSION_NAME))
        {
            fprintf(stderr, "Selected Vulkan device does not support VK_KHR_swapchain.\\n");
            exit(EXIT_FAILURE);
        }
#ifdef VK_KHR_PORTABILITY_SUBSET_EXTENSION_NAME
        if (IsExtensionAvailable(properties, VK_KHR_PORTABILITY_SUBSET_EXTENSION_NAME))
            device_extensions.push_back(VK_KHR_PORTABILITY_SUBSET_EXTENSION_NAME);
#endif

        const float queue_priority[] = { 1.0f };
        VkDeviceQueueCreateInfo queue_info[1] = {};
        queue_info[0].sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO;
        queue_info[0].queueFamilyIndex = g_QueueFamily;
        queue_info[0].queueCount = 1;
        queue_info[0].pQueuePriorities = queue_priority;
        VkDeviceCreateInfo create_info = {};
        create_info.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO;
        create_info.queueCreateInfoCount = sizeof(queue_info) / sizeof(queue_info[0]);
        create_info.pQueueCreateInfos = queue_info;
        create_info.enabledExtensionCount = (uint32_t)device_extensions.Size;
        create_info.ppEnabledExtensionNames = device_extensions.Data;
        err = vkCreateDevice(g_PhysicalDevice, &create_info, g_Allocator, &g_Device);
        check_vk_result(err);
        volkLoadDevice(g_Device);
        vkGetDeviceQueue(g_Device, g_QueueFamily, 0, &g_Queue);

        VmaAllocatorCreateInfo allocator_info = {};
        allocator_info.instance = g_Instance;
        allocator_info.physicalDevice = g_PhysicalDevice;
        allocator_info.device = g_Device;
        allocator_info.vulkanApiVersion = VK_API_VERSION_1_1;
        VmaVulkanFunctions vma_functions{};
        err = vmaImportVulkanFunctionsFromVolk(&allocator_info, &vma_functions);
        check_vk_result(err);
        allocator_info.pVulkanFunctions = &vma_functions;
        err = vmaCreateAllocator(&allocator_info, &g_VmaAllocator);
        check_vk_result(err);
    }

    // Create Descriptor Pool
    // If you wish to load e.g. additional textures you may need to alter pools sizes and maxSets.
    {
        VkDescriptorPoolSize pool_sizes[] =
        {
            { VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, IMGUI_IMPL_VULKAN_MINIMUM_SAMPLED_IMAGE_POOL_SIZE },
            { VK_DESCRIPTOR_TYPE_SAMPLER, IMGUI_IMPL_VULKAN_MINIMUM_SAMPLER_POOL_SIZE },
        };
        VkDescriptorPoolCreateInfo pool_info = {};
        pool_info.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
        pool_info.flags = VK_DESCRIPTOR_POOL_CREATE_FREE_DESCRIPTOR_SET_BIT;
        pool_info.maxSets = 0;
        for (VkDescriptorPoolSize& pool_size : pool_sizes)
            pool_info.maxSets += pool_size.descriptorCount;
        pool_info.poolSizeCount = (uint32_t)IM_COUNTOF(pool_sizes);
        pool_info.pPoolSizes = pool_sizes;
        err = vkCreateDescriptorPool(g_Device, &pool_info, g_Allocator, &g_DescriptorPool);
        check_vk_result(err);
    }
}

// All the ImGui_ImplVulkanH_XXX structures/functions are optional helpers used by the demo.
// Your real engine/app may not use them.
static void SetupVulkanWindow(ImGui_ImplVulkanH_Window* wd, VkSurfaceKHR surface, int width, int height)
{
    // Check for WSI support
    VkBool32 res;
    vkGetPhysicalDeviceSurfaceSupportKHR(g_PhysicalDevice, g_QueueFamily, surface, &res);
    if (res != VK_TRUE)
    {
        fprintf(stderr, "Error no WSI support on physical device 0\n");
        exit(-1);
    }

    // Select Surface Format
    const VkFormat requestSurfaceImageFormat[] = { VK_FORMAT_B8G8R8A8_UNORM, VK_FORMAT_R8G8B8A8_UNORM, VK_FORMAT_B8G8R8_UNORM, VK_FORMAT_R8G8B8_UNORM };
    const VkColorSpaceKHR requestSurfaceColorSpace = VK_COLORSPACE_SRGB_NONLINEAR_KHR;
    wd->Surface = surface;
    wd->SurfaceFormat = ImGui_ImplVulkanH_SelectSurfaceFormat(g_PhysicalDevice, wd->Surface, requestSurfaceImageFormat, (size_t)IM_COUNTOF(requestSurfaceImageFormat), requestSurfaceColorSpace);

    // Select Present Mode
#ifdef APP_USE_UNLIMITED_FRAME_RATE
    VkPresentModeKHR present_modes[] = { VK_PRESENT_MODE_MAILBOX_KHR, VK_PRESENT_MODE_IMMEDIATE_KHR, VK_PRESENT_MODE_FIFO_KHR };
#else
    VkPresentModeKHR present_modes[] = { VK_PRESENT_MODE_FIFO_KHR };
#endif
    wd->PresentMode = ImGui_ImplVulkanH_SelectPresentMode(g_PhysicalDevice, wd->Surface, &present_modes[0], IM_COUNTOF(present_modes));
    //printf("[vulkan] Selected PresentMode = %d\n", wd->PresentMode);

    // Create SwapChain, RenderPass, Framebuffer, etc.
    IM_ASSERT(g_MinImageCount >= 2);
    ImGui_ImplVulkanH_CreateOrResizeWindow(g_Instance, g_PhysicalDevice, g_Device, wd, g_QueueFamily, g_Allocator, width, height, g_MinImageCount, 0);
}

// ---------------------------------------------------------------------------
// Depth attachment and the planetary render pass.
//
// The ImGui helper builds a color-only render pass and framebuffers. Terrain
// needs a depth buffer, so the pass is rebuilt here with a D32 attachment and
// the framebuffers are recreated against it. Everything that depends on the
// pass (ImGui's main pipeline, the sky pipeline, the terrain pipeline) is
// recreated after every rebuild, including on swap-chain resize.
// ---------------------------------------------------------------------------
static void DestroyDepthAttachment()
{
    if (g_DepthImageView != VK_NULL_HANDLE) {
        vkDestroyImageView(g_Device, g_DepthImageView, g_Allocator);
        g_DepthImageView = VK_NULL_HANDLE;
    }
    if (g_DepthImage != VK_NULL_HANDLE) {
        vmaDestroyImage(g_VmaAllocator, g_DepthImage, g_DepthAllocation);
        g_DepthImage = VK_NULL_HANDLE;
        g_DepthAllocation = VK_NULL_HANDLE;
    }
    g_DepthExtent = {0, 0};
}

static bool CreateDepthAttachment(VkExtent2D extent)
{
    DestroyDepthAttachment();
    if (extent.width == 0 || extent.height == 0) return false;
    VkImageCreateInfo image_info{};
    image_info.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
    image_info.imageType = VK_IMAGE_TYPE_2D;
    image_info.format = g_DepthFormat;
    image_info.extent = {extent.width, extent.height, 1};
    image_info.mipLevels = 1;
    image_info.arrayLayers = 1;
    image_info.samples = VK_SAMPLE_COUNT_1_BIT;
    image_info.tiling = VK_IMAGE_TILING_OPTIMAL;
    image_info.usage = VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT;
    image_info.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    image_info.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    VmaAllocationCreateInfo allocation_info{};
    allocation_info.usage = VMA_MEMORY_USAGE_AUTO;
    allocation_info.flags = VMA_ALLOCATION_CREATE_DEDICATED_MEMORY_BIT;
    VkResult result = vmaCreateImage(g_VmaAllocator, &image_info, &allocation_info,
                                     &g_DepthImage, &g_DepthAllocation, nullptr);
    if (result != VK_SUCCESS) {
        g_DepthImage = VK_NULL_HANDLE;
        g_DepthAllocation = VK_NULL_HANDLE;
        return false;
    }
    VkImageViewCreateInfo view_info{};
    view_info.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
    view_info.image = g_DepthImage;
    view_info.viewType = VK_IMAGE_VIEW_TYPE_2D;
    view_info.format = g_DepthFormat;
    view_info.subresourceRange = {VK_IMAGE_ASPECT_DEPTH_BIT, 0, 1, 0, 1};
    result = vkCreateImageView(g_Device, &view_info, g_Allocator, &g_DepthImageView);
    if (result != VK_SUCCESS) {
        g_DepthImageView = VK_NULL_HANDLE;
        DestroyDepthAttachment();
        return false;
    }
    g_DepthExtent = extent;
    return true;
}

// Replaces wd->RenderPass (created color-only by the ImGui helper) with a pass
// that also carries the depth attachment, and recreates the framebuffers.
static bool RebuildDepthRenderPass(ImGui_ImplVulkanH_Window* wd)
{
    if (wd->RenderPass != VK_NULL_HANDLE) {
        vkDestroyRenderPass(g_Device, wd->RenderPass, g_Allocator);
        wd->RenderPass = VK_NULL_HANDLE;
    }
    VkAttachmentDescription attachments[2]{};
    attachments[0] = wd->AttachmentDesc;
    if (attachments[0].format == VK_FORMAT_UNDEFINED)
        attachments[0].format = wd->SurfaceFormat.format;
    attachments[0].finalLayout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;
    attachments[1].format = g_DepthFormat;
    attachments[1].samples = VK_SAMPLE_COUNT_1_BIT;
    attachments[1].loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
    attachments[1].storeOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
    attachments[1].stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
    attachments[1].stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
    attachments[1].initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    attachments[1].finalLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;

    VkAttachmentReference color_reference{};
    color_reference.attachment = 0;
    color_reference.layout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    VkAttachmentReference depth_reference{};
    depth_reference.attachment = 1;
    depth_reference.layout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
    VkSubpassDescription subpass{};
    subpass.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
    subpass.colorAttachmentCount = 1;
    subpass.pColorAttachments = &color_reference;
    subpass.pDepthStencilAttachment = &depth_reference;

    VkSubpassDependency dependencies[2]{};
    dependencies[0].srcSubpass = VK_SUBPASS_EXTERNAL;
    dependencies[0].dstSubpass = 0;
    dependencies[0].srcStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
    dependencies[0].dstStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
    dependencies[0].srcAccessMask = 0;
    dependencies[0].dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
    dependencies[1].srcSubpass = VK_SUBPASS_EXTERNAL;
    dependencies[1].dstSubpass = 0;
    dependencies[1].srcStageMask = VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT |
                                   VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT;
    dependencies[1].dstStageMask = VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT |
                                   VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT;
    dependencies[1].srcAccessMask = 0;
    dependencies[1].dstAccessMask = VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT |
                                    VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT;

    VkRenderPassCreateInfo pass_info{};
    pass_info.sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO;
    pass_info.attachmentCount = 2;
    pass_info.pAttachments = attachments;
    pass_info.subpassCount = 1;
    pass_info.pSubpasses = &subpass;
    pass_info.dependencyCount = 2;
    pass_info.pDependencies = dependencies;
    VkResult result = vkCreateRenderPass(g_Device, &pass_info, g_Allocator, &wd->RenderPass);
    if (result != VK_SUCCESS) {
        wd->RenderPass = VK_NULL_HANDLE;
        return false;
    }

    const VkImageView depth_view = g_DepthImageView;
    for (uint32_t i = 0; i < wd->ImageCount; ++i) {
        ImGui_ImplVulkanH_Frame* frame = &wd->Frames[i];
        if (frame->Framebuffer != VK_NULL_HANDLE) {
            vkDestroyFramebuffer(g_Device, frame->Framebuffer, g_Allocator);
            frame->Framebuffer = VK_NULL_HANDLE;
        }
        const VkImageView views[2] = {frame->BackbufferView, depth_view};
        VkFramebufferCreateInfo framebuffer_info{};
        framebuffer_info.sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO;
        framebuffer_info.renderPass = wd->RenderPass;
        framebuffer_info.attachmentCount = 2;
        framebuffer_info.pAttachments = views;
        framebuffer_info.width = static_cast<uint32_t>(wd->Width);
        framebuffer_info.height = static_cast<uint32_t>(wd->Height);
        framebuffer_info.layers = 1;
        result = vkCreateFramebuffer(g_Device, &framebuffer_info, g_Allocator,
                                     &frame->Framebuffer);
        if (result != VK_SUCCESS) {
            frame->Framebuffer = VK_NULL_HANDLE;
            return false;
        }
    }
    return true;
}

// Rebuilds depth image, render pass, and framebuffers together; callers then
// recreate every pipeline built against the pass.
static bool RebuildPlanetaryRenderTargets(ImGui_ImplVulkanH_Window* wd)
{
    const VkExtent2D extent{static_cast<uint32_t>(wd->Width),
                            static_cast<uint32_t>(wd->Height)};
    if (!CreateDepthAttachment(extent)) return false;
    return RebuildDepthRenderPass(wd);
}

static void CleanupVulkan()
{
    vkDestroyDescriptorPool(g_Device, g_DescriptorPool, g_Allocator);

#ifdef APP_USE_VULKAN_DEBUG_REPORT
    // Remove the debug report callback
    if (g_DebugReportEnabled)
    {
    auto f_vkDestroyDebugReportCallbackEXT = (PFN_vkDestroyDebugReportCallbackEXT)vkGetInstanceProcAddr(g_Instance, "vkDestroyDebugReportCallbackEXT");
    f_vkDestroyDebugReportCallbackEXT(g_Instance, g_DebugReport, g_Allocator);
    }
#endif // APP_USE_VULKAN_DEBUG_REPORT

    if (g_VmaAllocator != VK_NULL_HANDLE)
        vmaDestroyAllocator(g_VmaAllocator);
    vkDestroyDevice(g_Device, g_Allocator);
    vkDestroyInstance(g_Instance, g_Allocator);
}

static void CleanupVulkanWindow(ImGui_ImplVulkanH_Window* wd)
{
    ImGui_ImplVulkanH_DestroyWindow(g_Instance, g_Device, wd, g_Allocator);
    vkDestroySurfaceKHR(g_Instance, wd->Surface, g_Allocator);
}

static std::vector<char> ReadShaderFile(const char* path)
{
    std::ifstream file(path, std::ios::binary | std::ios::ate);
    if (!file) return {};
    const std::streamsize size = file.tellg();
    if (size <= 0 || size % 4 != 0) return {};
    std::vector<char> bytes(static_cast<size_t>(size));
    file.seekg(0);
    if (!file.read(bytes.data(), size)) return {};
    return bytes;
}

static VkShaderModule CreateShaderModule(const std::vector<char>& bytes)
{
    if (bytes.empty()) return VK_NULL_HANDLE;
    VkShaderModuleCreateInfo info{};
    info.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO;
    info.codeSize = bytes.size();
    info.pCode = reinterpret_cast<const uint32_t*>(bytes.data());
    VkShaderModule module = VK_NULL_HANDLE;
    if (vkCreateShaderModule(g_Device, &info, g_Allocator, &module) != VK_SUCCESS)
        return VK_NULL_HANDLE;
    return module;
}

static bool CreateTerrainGpuBuffer(const void* data, VkDeviceSize bytes,
                                   VkBufferUsageFlags usage,
                                   VkBuffer* buffer, VmaAllocation* allocation)
{
    if (bytes == 0 || data == nullptr) return false;
    VkBufferCreateInfo buffer_info{};
    buffer_info.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
    buffer_info.size = bytes;
    buffer_info.usage = usage;
    buffer_info.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    VmaAllocationCreateInfo allocation_info{};
    allocation_info.usage = VMA_MEMORY_USAGE_AUTO;
    allocation_info.flags = VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT |
                            VMA_ALLOCATION_CREATE_MAPPED_BIT;
    VmaAllocationInfo mapped{};
    if (vmaCreateBuffer(g_VmaAllocator, &buffer_info, &allocation_info,
                        buffer, allocation, &mapped) != VK_SUCCESS)
        return false;
    if (mapped.pMappedData == nullptr) {
        vmaDestroyBuffer(g_VmaAllocator, *buffer, *allocation);
        *buffer = VK_NULL_HANDLE;
        *allocation = VK_NULL_HANDLE;
        return false;
    }
    std::memcpy(mapped.pMappedData, data, static_cast<size_t>(bytes));
    vmaFlushAllocation(g_VmaAllocator, *allocation, 0, bytes);
    return true;
}

// The terrain pipeline and its layout are recreated whenever the render pass is
// rebuilt (swap-chain resize or the depth attachment being re-created), so they
// are owned separately from the uploaded patch buffers.
static void DestroyTerrainPipeline()
{
    if (g_TerrainPipeline != VK_NULL_HANDLE)
        vkDestroyPipeline(g_Device, g_TerrainPipeline, g_Allocator);
    if (g_TerrainPipelineLayout != VK_NULL_HANDLE)
        vkDestroyPipelineLayout(g_Device, g_TerrainPipelineLayout, g_Allocator);
    g_TerrainPipeline = VK_NULL_HANDLE;
    g_TerrainPipelineLayout = VK_NULL_HANDLE;
}

static bool CreateTerrainPipeline(VkRenderPass render_pass)
{
    DestroyTerrainPipeline();
    const auto vert_bytes = ReadShaderFile(AETHER_TERRAIN_VERT_SPV);
    const auto frag_bytes = ReadShaderFile(AETHER_TERRAIN_FRAG_SPV);
    VkShaderModule vert = CreateShaderModule(vert_bytes);
    VkShaderModule frag = CreateShaderModule(frag_bytes);
    if (vert == VK_NULL_HANDLE || frag == VK_NULL_HANDLE) {
        fprintf(stderr, "AETHER: failed to load compiled terrain SPIR-V shaders.\n");
        if (vert != VK_NULL_HANDLE) vkDestroyShaderModule(g_Device, vert, g_Allocator);
        if (frag != VK_NULL_HANDLE) vkDestroyShaderModule(g_Device, frag, g_Allocator);
        return false;
    }

    VkPushConstantRange push_range{};
    push_range.stageFlags = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;
    push_range.offset = 0;
    push_range.size = sizeof(TerrainPushConstants);
    VkPipelineLayoutCreateInfo layout_info{};
    layout_info.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
    layout_info.pushConstantRangeCount = 1;
    layout_info.pPushConstantRanges = &push_range;
    VkResult result = vkCreatePipelineLayout(g_Device, &layout_info, g_Allocator,
                                             &g_TerrainPipelineLayout);
    if (result != VK_SUCCESS) {
        vkDestroyShaderModule(g_Device, vert, g_Allocator);
        vkDestroyShaderModule(g_Device, frag, g_Allocator);
        return false;
    }

    VkPipelineShaderStageCreateInfo stages[2]{};
    stages[0].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    stages[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
    stages[0].module = vert;
    stages[0].pName = "main";
    stages[1].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    stages[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
    stages[1].module = frag;
    stages[1].pName = "main";

    VkVertexInputBindingDescription binding{};
    binding.binding = 0;
    binding.stride = sizeof(aether::render::VulkanTerrainVertex);
    binding.inputRate = VK_VERTEX_INPUT_RATE_VERTEX;
    VkVertexInputAttributeDescription attributes[9]{};
    attributes[0] = {0, 0, VK_FORMAT_R32G32B32_SFLOAT,
                     static_cast<uint32_t>(offsetof(aether::render::VulkanTerrainVertex, position_local_m))};
    attributes[1] = {1, 0, VK_FORMAT_R32G32B32_SFLOAT,
                     static_cast<uint32_t>(offsetof(aether::render::VulkanTerrainVertex, normal))};
    attributes[2] = {2, 0, VK_FORMAT_R32G32B32_SFLOAT,
                     static_cast<uint32_t>(offsetof(aether::render::VulkanTerrainVertex, direction))};
    attributes[3] = {3, 0, VK_FORMAT_R32_SFLOAT,
                     static_cast<uint32_t>(offsetof(aether::render::VulkanTerrainVertex, normalized_height))};
    attributes[4] = {4, 0, VK_FORMAT_R32G32B32A32_SFLOAT,
                     static_cast<uint32_t>(offsetof(aether::render::VulkanTerrainVertex, albedo))};
    attributes[5] = {5, 0, VK_FORMAT_R32_SFLOAT,
                     static_cast<uint32_t>(offsetof(aether::render::VulkanTerrainVertex, roughness))};
    attributes[6] = {6, 0, VK_FORMAT_R32_SFLOAT,
                     static_cast<uint32_t>(offsetof(aether::render::VulkanTerrainVertex, water))};
    attributes[7] = {7, 0, VK_FORMAT_R32G32B32_SFLOAT,
                     static_cast<uint32_t>(offsetof(aether::render::VulkanTerrainVertex, morph_offset_m))};
    attributes[8] = {8, 0, VK_FORMAT_R32G32B32_SFLOAT,
                     static_cast<uint32_t>(offsetof(aether::render::VulkanTerrainVertex, parent_normal))};
    VkPipelineVertexInputStateCreateInfo vertex_input{};
    vertex_input.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO;
    vertex_input.vertexBindingDescriptionCount = 1;
    vertex_input.pVertexBindingDescriptions = &binding;
    vertex_input.vertexAttributeDescriptionCount = 9;
    vertex_input.pVertexAttributeDescriptions = attributes;

    VkPipelineInputAssemblyStateCreateInfo assembly{};
    assembly.sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO;
    assembly.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    VkPipelineViewportStateCreateInfo viewport{};
    viewport.sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO;
    viewport.viewportCount = 1;
    viewport.scissorCount = 1;
    VkPipelineRasterizationStateCreateInfo raster{};
    raster.sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO;
    raster.polygonMode = VK_POLYGON_MODE_FILL;
    raster.cullMode = VK_CULL_MODE_BACK_BIT;
    // COUNTER_CLOCKWISE, not clockwise. make_planetary_projection already flips Y
    // (projection[1][1] = -f) for Vulkan's framebuffer origin, so the outward,
    // counter-clockwise-wound triangles come out counter-clockwise in framebuffer
    // space as well. The previous CLOCKWISE value treated every front face as back
    // facing: the entire terrain surface was culled and only the skirt walls along
    // patch borders survived, which rendered as a glowing wireframe globe. Verified
    // numerically over a patch: 128/128 triangles had negative framebuffer signed
    // area before this change, 128/128 positive after.
    raster.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
    raster.lineWidth = 1.0f;
    VkPipelineMultisampleStateCreateInfo multisample{};
    multisample.sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO;
    multisample.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
    VkPipelineColorBlendAttachmentState blend_attachment{};
    blend_attachment.colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT |
                                      VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;
    VkPipelineColorBlendStateCreateInfo blend{};
    blend.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO;
    blend.attachmentCount = 1;
    blend.pAttachments = &blend_attachment;
    // The render pass carries a D32 depth attachment, so terrain is depth-tested
    // and depth-written instead of relying on painter order alone. The projection is
    // reversed-Z (see `make_planetary_projection`): near maps to 1 and far to 0, so a
    // closer fragment has a *larger* value.
    VkPipelineDepthStencilStateCreateInfo depth_stencil{};
    depth_stencil.sType = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO;
    depth_stencil.depthTestEnable = VK_TRUE;
    depth_stencil.depthWriteEnable = VK_TRUE;
    depth_stencil.depthCompareOp = VK_COMPARE_OP_GREATER_OR_EQUAL;
    depth_stencil.depthBoundsTestEnable = VK_FALSE;
    depth_stencil.stencilTestEnable = VK_FALSE;
    depth_stencil.minDepthBounds = 0.0f;
    depth_stencil.maxDepthBounds = 1.0f;
    VkDynamicState dynamic_states[] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
    VkPipelineDynamicStateCreateInfo dynamic{};
    dynamic.sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO;
    dynamic.dynamicStateCount = 2;
    dynamic.pDynamicStates = dynamic_states;
    VkGraphicsPipelineCreateInfo pipeline_info{};
    pipeline_info.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO;
    pipeline_info.stageCount = 2;
    pipeline_info.pStages = stages;
    pipeline_info.pVertexInputState = &vertex_input;
    pipeline_info.pInputAssemblyState = &assembly;
    pipeline_info.pViewportState = &viewport;
    pipeline_info.pRasterizationState = &raster;
    pipeline_info.pMultisampleState = &multisample;
    pipeline_info.pDepthStencilState = &depth_stencil;
    pipeline_info.pColorBlendState = &blend;
    pipeline_info.pDynamicState = &dynamic;
    pipeline_info.layout = g_TerrainPipelineLayout;
    pipeline_info.renderPass = render_pass;
    pipeline_info.subpass = 0;
    result = vkCreateGraphicsPipelines(g_Device, g_PipelineCache, 1, &pipeline_info,
                                       g_Allocator, &g_TerrainPipeline);
    vkDestroyShaderModule(g_Device, vert, g_Allocator);
    vkDestroyShaderModule(g_Device, frag, g_Allocator);
    return result == VK_SUCCESS;
}

static bool CreateTerrainResources(const aether::render::VulkanTerrainScene& scene,
                                   VkRenderPass render_pass)
{
    if (!CreateTerrainPipeline(render_pass)) return false;

    g_TerrainCameraDistanceM = scene.camera_distance_m;
    g_CameraState = scene.camera;
    g_TerrainPlanetRadiusM = scene.planet_radius_m;
    g_TerrainReliefM = std::max(scene.relief_m, 1.0f);
    // Publish the initial body transforms before the first input update; the
    // per-frame sync refreshes them, but the camera clamp needs them on frame 0.
    g_TerrainBodies.clear();
    for (const auto& body : scene.bodies) g_TerrainBodies[body.id] = body;
    if (!scene.bodies.empty()) g_TerrainPrimaryBody = scene.bodies.front();
    g_TerrainSunDirection = aether::DVec3(scene.sun_direction_world[0],
                                          scene.sun_direction_world[1],
                                          scene.sun_direction_world[2]);
    for (const auto& patch : scene.patches) {
        TerrainGpuPatch gpu{};
        gpu.index_count = static_cast<uint32_t>(patch.indices.size());
        gpu.id = patch.id;
        gpu.last_used_frame = g_TerrainFrameSerial;
        gpu.origin_body_m = patch.origin_body_m;
        gpu.body_id = patch.body_id;
        if (!CreateTerrainGpuBuffer(patch.vertices.data(),
                                    patch.vertices.size() * sizeof(aether::render::VulkanTerrainVertex),
                                    VK_BUFFER_USAGE_VERTEX_BUFFER_BIT,
                                    &gpu.vertex_buffer, &gpu.vertex_allocation) ||
            !CreateTerrainGpuBuffer(patch.indices.data(),
                                    patch.indices.size() * sizeof(uint32_t),
                                    VK_BUFFER_USAGE_INDEX_BUFFER_BIT,
                                    &gpu.index_buffer, &gpu.index_allocation)) {
            if (gpu.vertex_buffer != VK_NULL_HANDLE)
                vmaDestroyBuffer(g_VmaAllocator, gpu.vertex_buffer, gpu.vertex_allocation);
            if (gpu.index_buffer != VK_NULL_HANDLE)
                vmaDestroyBuffer(g_VmaAllocator, gpu.index_buffer, gpu.index_allocation);
            return false;
        }
        g_TerrainGpuPatches.insert_or_assign(gpu.id, gpu);
        g_TerrainDrawPatchIds.push_back(gpu.id);
    }
    return true;
}

/// Reads and clears the "the app handed us a camera pose" latch.
///
/// The latch is produced in `SyncTerrainUploads` (at the end of the previous frame)
/// and consumed here, before the fly controller might run. It has to be consumed
/// rather than merely read, or the fly camera would stay disabled forever after the
/// first time the app supplied a pose.
static bool ConsumeAppSuppliedCamera()
{
    const bool supplied = g_AppSuppliedCamera;
    g_AppSuppliedCamera = false;
    return supplied;
}

static void SyncTerrainUploads(const aether::render::VulkanTerrainScene& scene)
{
    g_TerrainBodies.clear();
    for (const auto& body : scene.bodies) g_TerrainBodies[body.id] = body;
    if (!scene.bodies.empty()) g_TerrainPrimaryBody = scene.bodies.front();
    g_TerrainSunDirection = aether::DVec3(scene.sun_direction_world[0],
                                          scene.sun_direction_world[1],
                                          scene.sun_direction_world[2]);
    if (glm::length2(g_TerrainSunDirection) < 1e-12)
        g_TerrainSunDirection = aether::DVec3(0.0, 0.0, -1.0);
    g_TerrainSunAngularRadiusRad = scene.sun_angular_radius_rad;
    g_TerrainSunColor = glm::vec3(scene.sun_color[0], scene.sun_color[1], scene.sun_color[2]);
    g_TerrainSunIntensity = scene.sun_intensity;
    // Per frame: the app decides whether it drives the camera (walking) or the
    // engine's fly controller does. This has to be published here and not in
    // `CreateTerrainResources`, which only runs once at startup - a flag set only
    // there would never change when the player disembarked, and the fly camera
    // would keep shoving the walking player around.
    g_SceneFarPlaneM = std::isfinite(scene.camera_far_m) && scene.camera_far_m > 0.0f
                           ? scene.camera_far_m
                           : 0.0f;
    g_AppOwnsCamera = scene.app_owns_camera;
    // Any app-supplied pose counts, including a one-off hand-back on boarding.
    g_AppSuppliedCamera = scene.override_camera || scene.app_owns_camera;
    g_ClampToSurface = scene.clamp_to_surface &&
                       static_cast<bool>(scene.sample_surface_height) &&
                       std::isfinite(scene.camera_minimum_clearance_m) &&
                       scene.camera_minimum_clearance_m > 0.0;
    g_MinimumClearanceM = scene.camera_minimum_clearance_m;
    g_SampleSurfaceHeight = scene.sample_surface_height;
    if (scene.override_camera) {
        const auto& c = scene.camera;
        if (std::isfinite(c.position_world_m[0]) && std::isfinite(c.position_world_m[1]) &&
            std::isfinite(c.position_world_m[2]) && std::isfinite(c.yaw_radians) &&
            std::isfinite(c.pitch_radians)) {
            g_CameraState = c;
        }
    }
    ++g_TerrainFrameSerial;
    // Walking streams two rings and can legitimately exceed the flight budget, so
    // the resident cap follows the scene's request rather than a fixed 512. The cap
    // still exists: it bounds VRAM, and eviction waits for the GPU rather than
    // freeing buffers in flight.
    const size_t kMaxResidentGpuPatches =
        std::max<size_t>(512, scene.visible_patch_ids.size() + 64);
    std::unordered_set<uint64_t> visible(scene.visible_patch_ids.begin(), scene.visible_patch_ids.end());
    bool waited_for_gpu = false;

    for (const auto& patch : scene.patches) {
        if (patch.id == 0) continue;
        auto existing = g_TerrainGpuPatches.find(patch.id);
        if (existing != g_TerrainGpuPatches.end()) {
            g_TerrainUploadCompletions.push_back(patch.id);
            continue;
        }
        // A patch with no vertices is a weight-only update for a patch that is
        // not resident yet; the geometry arrives with its own entry later.
        if (patch.vertices.empty() || patch.indices.empty()) continue;
        if (g_TerrainGpuPatches.size() >= kMaxResidentGpuPatches) {
            auto victim = g_TerrainGpuPatches.end();
            for (auto it = g_TerrainGpuPatches.begin(); it != g_TerrainGpuPatches.end(); ++it) {
                if (visible.contains(it->first) ||
                    std::find(g_TerrainDrawPatchIds.begin(), g_TerrainDrawPatchIds.end(), it->first) !=
                        g_TerrainDrawPatchIds.end()) continue;
                if (victim == g_TerrainGpuPatches.end() ||
                    it->second.last_used_frame < victim->second.last_used_frame) victim = it;
            }
            if (victim == g_TerrainGpuPatches.end()) continue;
            // GPU buffers referenced by submitted command buffers may not be
            // destroyed until every swapchain frame fence that could reference
            // them has signaled. This path is only reached after the cache fills.
            if (!waited_for_gpu) {
                for (uint32_t i = 0; i < g_MainWindowData.ImageCount; ++i) {
                    ImGui_ImplVulkanH_Frame& frame = g_MainWindowData.Frames[i];
                    if (frame.Fence != VK_NULL_HANDLE)
                        check_vk_result(vkWaitForFences(g_Device, 1, &frame.Fence, VK_TRUE, UINT64_MAX));
                }
                waited_for_gpu = true;
            }
            vmaDestroyBuffer(g_VmaAllocator, victim->second.vertex_buffer, victim->second.vertex_allocation);
            vmaDestroyBuffer(g_VmaAllocator, victim->second.index_buffer, victim->second.index_allocation);
            g_TerrainGpuPatches.erase(victim);
        }

        TerrainGpuPatch gpu{};
        gpu.id = patch.id;
        gpu.last_used_frame = g_TerrainFrameSerial;
        gpu.index_count = static_cast<uint32_t>(patch.indices.size());
        gpu.origin_body_m = patch.origin_body_m;
        gpu.body_id = patch.body_id;
        gpu.morph_weight = std::clamp(patch.morph_weight, 0.0f, 1.0f);
        // Bounding radius about the patch origin, for far-plane rejection.
        for (const auto& vertex : patch.vertices) {
            const float dx = vertex.position_local_m[0];
            const float dy = vertex.position_local_m[1];
            const float dz = vertex.position_local_m[2];
            gpu.radius_m = std::max(gpu.radius_m, std::sqrt(dx * dx + dy * dy + dz * dz));
        }
        if (!CreateTerrainGpuBuffer(patch.vertices.data(),
                patch.vertices.size() * sizeof(aether::render::VulkanTerrainVertex),
                VK_BUFFER_USAGE_VERTEX_BUFFER_BIT, &gpu.vertex_buffer, &gpu.vertex_allocation) ||
            !CreateTerrainGpuBuffer(patch.indices.data(), patch.indices.size() * sizeof(uint32_t),
                VK_BUFFER_USAGE_INDEX_BUFFER_BIT, &gpu.index_buffer, &gpu.index_allocation)) {
            if (gpu.vertex_buffer != VK_NULL_HANDLE)
                vmaDestroyBuffer(g_VmaAllocator, gpu.vertex_buffer, gpu.vertex_allocation);
            if (gpu.index_buffer != VK_NULL_HANDLE)
                vmaDestroyBuffer(g_VmaAllocator, gpu.index_buffer, gpu.index_allocation);
            fprintf(stderr, "AETHER: failed to upload streamed terrain patch %llu.\\n",
                    static_cast<unsigned long long>(patch.id));
            continue;
        }
        g_TerrainGpuPatches.emplace(gpu.id, gpu);
        g_TerrainUploadCompletions.push_back(gpu.id);
    }

    // Morph weights change every frame as the camera moves, so refresh them for
    // resident patches even when their geometry is not re-uploaded. A patch that
    // is not mentioned this frame keeps its previous weight and therefore does
    // not pop back to full detail while it waits for a fresh scene.
    for (const auto& patch : scene.patches) {
        auto found = g_TerrainGpuPatches.find(patch.id);
        if (found != g_TerrainGpuPatches.end())
            found->second.morph_weight = std::clamp(patch.morph_weight, 0.0f, 1.0f);
    }

    bool complete_visible_set = !scene.visible_patch_ids.empty();
    for (const uint64_t id : scene.visible_patch_ids) {
        const auto found = g_TerrainGpuPatches.find(id);
        if (found == g_TerrainGpuPatches.end()) {
            complete_visible_set = false;
            break;
        }
        found->second.last_used_frame = g_TerrainFrameSerial;
    }
    // Atomically replace the prior complete draw set only when every visible
    // patch is resident. A new LOD level therefore cannot cause holes mid-upload.
    if (complete_visible_set)
        g_TerrainDrawPatchIds = scene.visible_patch_ids;
    else if (g_TerrainDrawPatchIds.empty() && scene.visible_patch_ids.empty()) {
        for (const auto& [id, gpu] : g_TerrainGpuPatches) {
            (void)gpu;
            g_TerrainDrawPatchIds.push_back(id);
        }
    }
}

static const aether::render::VulkanCelestialTransform& ActiveTerrainBody(
    const aether::DVec3& camera_world)
{
    const aether::render::VulkanCelestialTransform* nearest = &g_TerrainPrimaryBody;
    double nearest_altitude = std::numeric_limits<double>::infinity();
    for (const auto& [id, body] : g_TerrainBodies) {
        (void)id;
        const aether::DVec3 position(body.position_world_m[0], body.position_world_m[1],
                                     body.position_world_m[2]);
        const double altitude = glm::length(camera_world - position) - body.radius_m;
        if (altitude < nearest_altitude) {
            nearest_altitude = altitude;
            nearest = &body;
        }
    }
    return *nearest;
}

/// Far plane used by the projection this frame, cached so the draw loop can cull
/// against exactly the same value the projection used.
static float g_TerrainFarPlaneM = 2.0e5f;
/// Far plane requested by the app for this frame; 0 means the engine decides.
static float g_SceneFarPlaneM = 0.0f;

static glm::mat4 BuildPlanetaryViewProjection(uint32_t width, uint32_t height)
{
    const aether::DVec3 camera_world(g_CameraState.position_world_m[0],
                                     g_CameraState.position_world_m[1],
                                     g_CameraState.position_world_m[2]);
    // Near-plane precision follows the body the camera is actually above, not
    // the first body in the list; otherwise landing on the moon would use the
    // planet's altitude and lose depth precision.
    const auto& active_body = ActiveTerrainBody(camera_world);
    const aether::DVec3 primary_position(active_body.position_world_m[0],
                                         active_body.position_world_m[1],
                                         active_body.position_world_m[2]);
    const double primary_distance = glm::length(camera_world - primary_position);
    const float altitude = std::max(0.1f, static_cast<float>(
        primary_distance - active_body.radius_m - active_body.relief_m));
    double far_extent = primary_distance + active_body.radius_m +
                        active_body.relief_m * 2.0;
    for (const auto& [id, body] : g_TerrainBodies) {
        (void)id;
        const aether::DVec3 body_position(body.position_world_m[0],
                                          body.position_world_m[1],
                                          body.position_world_m[2]);
        far_extent = std::max(far_extent,
                              glm::length(camera_world - body_position) + body.radius_m +
                                  body.relief_m * 2.0);
    }

    // The depth convention lives in a plain header so it can be unit-tested
    // without a GPU; this renderer has no Vulkan ICD on CI.
    aether::render::PlanetaryProjectionSettings projection_settings;
    projection_settings.width = width;
    projection_settings.height = height;
    projection_settings.surface_altitude_m = altitude;
    // Far plane. Near the surface it must serve the terrain only: a ground camera
    // sees to the horizon, a few km away, and stretching the depth range to the whole
    // solar system leaves the entire visible ground inside the top fraction of a
    // percent of it - which is what made the surface z-fight and appear to tear.
    //
    // From altitude this does not apply, and must not: an orbital camera has to see
    // the whole body, which is tens of thousands of km away. So the tight policy is
    // applied only when the camera is close enough for the ground to be the thing
    // being looked at. (The orbital case has its own depth-range problem, which needs
    // a reversed-Z buffer rather than a far-plane tweak; see ADR-0041.)
    constexpr float kGroundCameraCeiling = 5000.0f;
    double terrain_extent_m = far_extent;
    if (g_SceneFarPlaneM > 0.0f) {
        // The app culls against its own far distance (walking does this so nothing is
        // clipped without being culled), so the projection must match it exactly.
        terrain_extent_m = static_cast<double>(g_SceneFarPlaneM);
    } else if (altitude < kGroundCameraCeiling) {
        const double horizon_m = aether::render::horizon_distance_m(
            static_cast<double>(altitude), active_body.radius_m);
        terrain_extent_m = std::max(horizon_m, static_cast<double>(altitude) + 1000.0);
    }
    projection_settings.far_extent_m = static_cast<float>(terrain_extent_m);
    g_TerrainFarPlaneM = aether::render::planetary_far_plane(
        aether::render::planetary_near_plane(altitude),
        static_cast<float>(terrain_extent_m));
    // View orientation. The yaw/pitch convention hard-codes world +Y as up, which is
    // fine for a flying camera and wrong for a walking one, where up is the radial
    // surface normal. The camera state carries that normal explicitly.
    const float cp = std::cos(g_CameraState.pitch_radians);
    const glm::vec3 camera_forward(
        std::sin(g_CameraState.yaw_radians) * cp,
        std::sin(g_CameraState.pitch_radians),
        -std::cos(g_CameraState.yaw_radians) * cp);
    const glm::vec3 camera_up(static_cast<float>(g_CameraState.up_world[0]),
                              static_cast<float>(g_CameraState.up_world[1]),
                              static_cast<float>(g_CameraState.up_world[2]));
    const glm::vec3 safe_up = glm::length2(camera_up) > 1e-12f ? camera_up
                                                               : glm::vec3(0.0f, 1.0f, 0.0f);
    return aether::render::make_planetary_projection(projection_settings) *
           aether::render::make_view_rotation_from_basis(camera_forward, safe_up);
}

static void RenderTerrain(VkCommandBuffer command_buffer, uint32_t width, uint32_t height)
{
    if (g_TerrainPipeline == VK_NULL_HANDLE || width == 0 || height == 0) return;
    const aether::DVec3 camera_world(g_CameraState.position_world_m[0],
                                     g_CameraState.position_world_m[1],
                                     g_CameraState.position_world_m[2]);
    const glm::mat4 view_projection = BuildPlanetaryViewProjection(width, height);
    const VkViewport vk_viewport{0.0f, 0.0f, static_cast<float>(width),
                                 static_cast<float>(height), 0.0f, 1.0f};
    const VkRect2D scissor{{0, 0}, {width, height}};
    vkCmdSetViewport(command_buffer, 0, 1, &vk_viewport);
    vkCmdSetScissor(command_buffer, 0, 1, &scissor);
    vkCmdBindPipeline(command_buffer, VK_PIPELINE_BIND_POINT_GRAPHICS, g_TerrainPipeline);
    // Depth testing against the D32 attachment resolves occlusion, so the sort
    // only affects performance: near-to-far lets early depth rejection discard
    // hidden fragments. Ties break on the id to keep frames reproducible.
    std::vector<std::pair<double, uint64_t>> draw_order;
    draw_order.reserve(g_TerrainDrawPatchIds.size());
    for (const uint64_t id : g_TerrainDrawPatchIds) {
        const auto found = g_TerrainGpuPatches.find(id);
        if (found == g_TerrainGpuPatches.end()) continue;
        const TerrainGpuPatch& patch = found->second;
        aether::DVec3 body_position(0.0);
        aether::DQuat body_rotation(1.0, 0.0, 0.0, 0.0);
        const auto body_found = g_TerrainBodies.find(patch.body_id);
        if (body_found != g_TerrainBodies.end()) {
            body_position = aether::DVec3(body_found->second.position_world_m[0],
                                          body_found->second.position_world_m[1],
                                          body_found->second.position_world_m[2]);
            const auto& q = body_found->second.rotation_xyzw;
            body_rotation = aether::DQuat(q[3], q[0], q[1], q[2]);
        }
        const aether::DVec3 patch_origin(patch.origin_body_m[0], patch.origin_body_m[1],
                                         patch.origin_body_m[2]);
        const aether::DVec3 origin_world = body_position + body_rotation * patch_origin;
        const aether::DVec3 delta = origin_world - camera_world;
        const double distance = glm::length(delta);
        // The projection's far plane is tight (the horizon, not the solar system), so
        // anything past it has to be skipped here or it would be clipped anyway - and
        // any fragment beyond the far plane is discarded, which would leave holes.
        // The margin covers a patch whose origin is just inside the plane while its
        // far corners are just outside.
        const double patch_radius = patch.radius_m > 0.0f ? patch.radius_m : 0.0;
        if (distance - patch_radius > static_cast<double>(g_TerrainFarPlaneM)) continue;
        draw_order.emplace_back(distance * distance, id);
    }
    std::sort(draw_order.begin(), draw_order.end(),
              [](const auto& a, const auto& b) {
                  if (a.first != b.first) return a.first < b.first;
                  return a.second < b.second;
              });
    for (const auto& [distance2, id] : draw_order) {
        (void)distance2;
        const auto found = g_TerrainGpuPatches.find(id);
        if (found == g_TerrainGpuPatches.end()) continue;
        const TerrainGpuPatch& patch = found->second;
        const VkDeviceSize offset = 0;
        vkCmdBindVertexBuffers(command_buffer, 0, 1, &patch.vertex_buffer, &offset);
        vkCmdBindIndexBuffer(command_buffer, patch.index_buffer, 0, VK_INDEX_TYPE_UINT32);
        aether::DVec3 body_position(0.0);
        aether::DQuat body_rotation(1.0, 0.0, 0.0, 0.0);
        const auto body_found = g_TerrainBodies.find(patch.body_id);
        if (body_found != g_TerrainBodies.end()) {
            body_position = aether::DVec3(body_found->second.position_world_m[0],
                                          body_found->second.position_world_m[1],
                                          body_found->second.position_world_m[2]);
            const auto& q = body_found->second.rotation_xyzw;
            body_rotation = aether::DQuat(q[3], q[0], q[1], q[2]);
        }
        const aether::DVec3 patch_origin_body(patch.origin_body_m[0],
                                              patch.origin_body_m[1],
                                              patch.origin_body_m[2]);
        const aether::DVec3 origin_world = body_position + body_rotation * patch_origin_body;
        const aether::DVec3 relative = origin_world - camera_world;
        TerrainPushConstants constants{};
        constants.view_projection = view_projection;
        constants.patch_origin_relative_m = glm::vec4(static_cast<float>(relative.x),
                                                      static_cast<float>(relative.y),
                                                      static_cast<float>(relative.z), 0.0f);
        // Height is normalized per owning body, so a moon with a different
        // relief budget still uses the full shader palette.
        const float relief_m = body_found != g_TerrainBodies.end()
                                   ? static_cast<float>(std::max(body_found->second.relief_m, 1.0))
                                   : g_TerrainReliefM;
        constants.light_direction_and_height_scale = glm::vec4(
            static_cast<float>(g_TerrainSunDirection.x),
            static_cast<float>(g_TerrainSunDirection.y),
            static_cast<float>(g_TerrainSunDirection.z), 1.0f / relief_m);
        constants.body_rotation_xyzw = glm::vec4(static_cast<float>(body_rotation.x),
                                                  static_cast<float>(body_rotation.y),
                                                  static_cast<float>(body_rotation.z),
                                                  static_cast<float>(body_rotation.w));
        constants.morph = glm::vec4(std::clamp(patch.morph_weight, 0.0f, 1.0f), 0.0f, 0.0f, 0.0f);
        vkCmdPushConstants(command_buffer, g_TerrainPipelineLayout,
            VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0,
            sizeof(constants), &constants);
        vkCmdDrawIndexed(command_buffer, patch.index_count, 1, 0, 0, 0);
    }
}

static void DestroyTerrainResources()
{
    for (const auto& [id, patch] : g_TerrainGpuPatches) {
        (void)id;
        if (patch.vertex_buffer != VK_NULL_HANDLE)
            vmaDestroyBuffer(g_VmaAllocator, patch.vertex_buffer, patch.vertex_allocation);
        if (patch.index_buffer != VK_NULL_HANDLE)
            vmaDestroyBuffer(g_VmaAllocator, patch.index_buffer, patch.index_allocation);
    }
    g_TerrainGpuPatches.clear();
    g_TerrainDrawPatchIds.clear();
    g_TerrainUploadCompletions.clear();
    DestroyTerrainPipeline();
}


static void DestroySkyPipeline()
{
    if (g_SkyPipeline != VK_NULL_HANDLE) vkDestroyPipeline(g_Device, g_SkyPipeline, g_Allocator);
    if (g_SkyPipelineLayout != VK_NULL_HANDLE)
        vkDestroyPipelineLayout(g_Device, g_SkyPipelineLayout, g_Allocator);
    g_SkyPipeline = VK_NULL_HANDLE;
    g_SkyPipelineLayout = VK_NULL_HANDLE;
}

static bool CreateSkyPipeline(VkRenderPass render_pass)
{
    DestroySkyPipeline();
    const auto vert_bytes = ReadShaderFile(AETHER_SKY_VERT_SPV);
    const auto frag_bytes = ReadShaderFile(AETHER_SKY_FRAG_SPV);
    VkShaderModule vert = CreateShaderModule(vert_bytes);
    VkShaderModule frag = CreateShaderModule(frag_bytes);
    if (vert == VK_NULL_HANDLE || frag == VK_NULL_HANDLE) {
        fprintf(stderr, "AETHER: failed to load compiled sky SPIR-V shaders.\n");
        if (vert != VK_NULL_HANDLE) vkDestroyShaderModule(g_Device, vert, g_Allocator);
        if (frag != VK_NULL_HANDLE) vkDestroyShaderModule(g_Device, frag, g_Allocator);
        return false;
    }

    VkPushConstantRange push_range{};
    push_range.stageFlags = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;
    push_range.offset = 0;
    push_range.size = sizeof(SkyPushConstants);
    VkPipelineLayoutCreateInfo layout_info{};
    layout_info.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
    layout_info.pushConstantRangeCount = 1;
    layout_info.pPushConstantRanges = &push_range;
    VkResult result = vkCreatePipelineLayout(g_Device, &layout_info, g_Allocator,
                                             &g_SkyPipelineLayout);
    if (result != VK_SUCCESS) {
        vkDestroyShaderModule(g_Device, vert, g_Allocator);
        vkDestroyShaderModule(g_Device, frag, g_Allocator);
        return false;
    }

    VkPipelineShaderStageCreateInfo stages[2]{};
    stages[0].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    stages[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
    stages[0].module = vert;
    stages[0].pName = "main";
    stages[1].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    stages[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
    stages[1].module = frag;
    stages[1].pName = "main";

    VkPipelineVertexInputStateCreateInfo vertex_input{};
    vertex_input.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO;
    VkPipelineInputAssemblyStateCreateInfo assembly{};
    assembly.sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO;
    assembly.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    VkPipelineViewportStateCreateInfo viewport{};
    viewport.sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO;
    viewport.viewportCount = 1;
    viewport.scissorCount = 1;
    VkPipelineRasterizationStateCreateInfo raster{};
    raster.sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO;
    raster.polygonMode = VK_POLYGON_MODE_FILL;
    raster.cullMode = VK_CULL_MODE_NONE;
    raster.frontFace = VK_FRONT_FACE_CLOCKWISE;
    raster.lineWidth = 1.0f;
    VkPipelineMultisampleStateCreateInfo multisample{};
    multisample.sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO;
    multisample.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
    VkPipelineDepthStencilStateCreateInfo depth_stencil{};
    depth_stencil.sType = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO;
    depth_stencil.depthTestEnable = VK_FALSE;
    depth_stencil.depthWriteEnable = VK_FALSE;
    VkPipelineColorBlendAttachmentState blend_attachment{};
    blend_attachment.colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT |
                                      VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;
    VkPipelineColorBlendStateCreateInfo blend{};
    blend.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO;
    blend.attachmentCount = 1;
    blend.pAttachments = &blend_attachment;
    VkDynamicState dynamic_states[] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
    VkPipelineDynamicStateCreateInfo dynamic{};
    dynamic.sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO;
    dynamic.dynamicStateCount = 2;
    dynamic.pDynamicStates = dynamic_states;
    VkGraphicsPipelineCreateInfo pipeline_info{};
    pipeline_info.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO;
    pipeline_info.stageCount = 2;
    pipeline_info.pStages = stages;
    pipeline_info.pVertexInputState = &vertex_input;
    pipeline_info.pInputAssemblyState = &assembly;
    pipeline_info.pViewportState = &viewport;
    pipeline_info.pRasterizationState = &raster;
    pipeline_info.pMultisampleState = &multisample;
    pipeline_info.pDepthStencilState = &depth_stencil;
    pipeline_info.pColorBlendState = &blend;
    pipeline_info.pDynamicState = &dynamic;
    pipeline_info.layout = g_SkyPipelineLayout;
    pipeline_info.renderPass = render_pass;
    pipeline_info.subpass = 0;
    result = vkCreateGraphicsPipelines(g_Device, g_PipelineCache, 1, &pipeline_info,
                                       g_Allocator, &g_SkyPipeline);
    vkDestroyShaderModule(g_Device, vert, g_Allocator);
    vkDestroyShaderModule(g_Device, frag, g_Allocator);
    return result == VK_SUCCESS;
}

static bool CreateSkyResources(VkRenderPass render_pass)
{
    return CreateSkyPipeline(render_pass);
}

static void DestroySkyResources()
{
    DestroySkyPipeline();
}

static void RenderSky(VkCommandBuffer command_buffer, uint32_t width, uint32_t height)
{
    if (g_SkyPipeline == VK_NULL_HANDLE || width == 0 || height == 0) return;
    const VkViewport vk_viewport{0.0f, 0.0f, static_cast<float>(width),
                                 static_cast<float>(height), 0.0f, 1.0f};
    const VkRect2D scissor{{0, 0}, {width, height}};
    vkCmdSetViewport(command_buffer, 0, 1, &vk_viewport);
    vkCmdSetScissor(command_buffer, 0, 1, &scissor);
    vkCmdBindPipeline(command_buffer, VK_PIPELINE_BIND_POINT_GRAPHICS, g_SkyPipeline);
    SkyPushConstants constants{};
    constants.inverse_view_projection =
        glm::inverse(BuildPlanetaryViewProjection(width, height));
    constants.sun_direction_angular_radius = glm::vec4(
        static_cast<float>(g_TerrainSunDirection.x),
        static_cast<float>(g_TerrainSunDirection.y),
        static_cast<float>(g_TerrainSunDirection.z), g_TerrainSunAngularRadiusRad);
    constants.sun_color_intensity =
        glm::vec4(g_TerrainSunColor, g_TerrainSunIntensity);
    vkCmdPushConstants(command_buffer, g_SkyPipelineLayout,
        VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0,
        sizeof(constants), &constants);
    vkCmdDraw(command_buffer, 3, 1, 0, 0);
}

static void FrameRender(ImGui_ImplVulkanH_Window* wd, ImDrawData* draw_data)
{
    // Attachment 0 is the swap-chain image, attachment 1 the depth buffer. The
    // color value is filled in by the caller; depth clears to the far plane.
    g_ClearValues[0] = wd->ClearValue;
    // Reversed-Z clears to 0, which is the far plane.
    g_ClearValues[1].depthStencil.depth = 0.0f;
    g_ClearValues[1].depthStencil.stencil = 0;
    VkSemaphore image_acquired_semaphore  = wd->FrameSemaphores[wd->SemaphoreIndex].ImageAcquiredSemaphore;
    VkSemaphore render_complete_semaphore = wd->FrameSemaphores[wd->SemaphoreIndex].RenderCompleteSemaphore;
    VkResult err = vkAcquireNextImageKHR(g_Device, wd->Swapchain, UINT64_MAX, image_acquired_semaphore, VK_NULL_HANDLE, &wd->FrameIndex);
    if (err == VK_ERROR_OUT_OF_DATE_KHR || err == VK_SUBOPTIMAL_KHR)
        g_SwapChainRebuild = true;
    if (err == VK_ERROR_OUT_OF_DATE_KHR)
        return;
    if (err != VK_SUBOPTIMAL_KHR)
        check_vk_result(err);

    ImGui_ImplVulkanH_Frame* fd = &wd->Frames[wd->FrameIndex];
    {
        err = vkWaitForFences(g_Device, 1, &fd->Fence, VK_TRUE, UINT64_MAX);    // wait indefinitely instead of periodically checking
        check_vk_result(err);

        err = vkResetFences(g_Device, 1, &fd->Fence);
        check_vk_result(err);
    }
    {
        err = vkResetCommandPool(g_Device, fd->CommandPool, 0);
        check_vk_result(err);
        VkCommandBufferBeginInfo info = {};
        info.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
        info.flags |= VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
        err = vkBeginCommandBuffer(fd->CommandBuffer, &info);
        check_vk_result(err);
    }
    {
        VkRenderPassBeginInfo info = {};
        info.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
        info.renderPass = wd->RenderPass;
        info.framebuffer = fd->Framebuffer;
        info.renderArea.extent.width = wd->Width;
        info.renderArea.extent.height = wd->Height;
        info.clearValueCount = 2;
        info.pClearValues = g_ClearValues;
        vkCmdBeginRenderPass(fd->CommandBuffer, &info, VK_SUBPASS_CONTENTS_INLINE);
    }

    // Space background (stars + sun disk) first, then opaque planet geometry.
    RenderSky(fd->CommandBuffer, wd->Width, wd->Height);
    RenderTerrain(fd->CommandBuffer, wd->Width, wd->Height);

    // Record dear imgui primitives into command buffer
    ImGui_ImplVulkan_RenderDrawData(draw_data, fd->CommandBuffer);

    // Submit command buffer
    vkCmdEndRenderPass(fd->CommandBuffer);
    {
        VkPipelineStageFlags wait_stage = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
        VkSubmitInfo info = {};
        info.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
        info.waitSemaphoreCount = 1;
        info.pWaitSemaphores = &image_acquired_semaphore;
        info.pWaitDstStageMask = &wait_stage;
        info.commandBufferCount = 1;
        info.pCommandBuffers = &fd->CommandBuffer;
        info.signalSemaphoreCount = 1;
        info.pSignalSemaphores = &render_complete_semaphore;

        err = vkEndCommandBuffer(fd->CommandBuffer);
        check_vk_result(err);
        err = vkQueueSubmit(g_Queue, 1, &info, fd->Fence);
        check_vk_result(err);
    }
}

static void FramePresent(ImGui_ImplVulkanH_Window* wd)
{
    if (g_SwapChainRebuild)
        return;
    VkSemaphore render_complete_semaphore = wd->FrameSemaphores[wd->SemaphoreIndex].RenderCompleteSemaphore;
    VkPresentInfoKHR info = {};
    info.sType = VK_STRUCTURE_TYPE_PRESENT_INFO_KHR;
    info.waitSemaphoreCount = 1;
    info.pWaitSemaphores = &render_complete_semaphore;
    info.swapchainCount = 1;
    info.pSwapchains = &wd->Swapchain;
    info.pImageIndices = &wd->FrameIndex;
    VkResult err = vkQueuePresentKHR(g_Queue, &info);
    if (err == VK_ERROR_OUT_OF_DATE_KHR || err == VK_SUBOPTIMAL_KHR)
        g_SwapChainRebuild = true;
    if (err == VK_ERROR_OUT_OF_DATE_KHR)
        return;
    if (err != VK_SUBOPTIMAL_KHR)
        check_vk_result(err);
    wd->SemaphoreIndex = (wd->SemaphoreIndex + 1) % wd->SemaphoreCount; // Now we can use the next set of semaphores
}

static void UpdatePlanetCamera(double delta_seconds) {
    if (delta_seconds <= 0.0) return;
    if (g_AppOwnsCamera) return;
    const bool* keys = SDL_GetKeyboardState(nullptr);
    const float cp = std::cos(g_CameraState.pitch_radians);
    const glm::vec3 forward = glm::normalize(glm::vec3(std::sin(g_CameraState.yaw_radians) * cp,
        std::sin(g_CameraState.pitch_radians), -std::cos(g_CameraState.yaw_radians) * cp));
    const glm::vec3 right = glm::normalize(glm::cross(forward, glm::vec3(0.0f, 1.0f, 0.0f)));
    const glm::vec3 up = glm::normalize(glm::cross(right, forward));
    glm::vec3 move(0.0f);
    if (keys[SDL_SCANCODE_W]) move += forward;
    if (keys[SDL_SCANCODE_S]) move -= forward;
    if (keys[SDL_SCANCODE_D]) move += right;
    if (keys[SDL_SCANCODE_A]) move -= right;
    if (keys[SDL_SCANCODE_E]) move += up;
    if (keys[SDL_SCANCODE_Q]) move -= up;
    if (glm::dot(move, move) < 1e-8f) return;
    move = glm::normalize(move);
    const aether::DVec3 camera_before(g_CameraState.position_world_m[0],
                                      g_CameraState.position_world_m[1],
                                      g_CameraState.position_world_m[2]);
    const auto& active_body = ActiveTerrainBody(camera_before);
    const aether::DVec3 body_position(active_body.position_world_m[0],
                                      active_body.position_world_m[1],
                                      active_body.position_world_m[2]);
    const aether::DVec3 relative = camera_before - body_position;
    const double altitude = std::max(1.0, glm::length(relative) -
                                              active_body.radius_m -
                                              active_body.relief_m);
    double speed = std::max(10.0, altitude * 0.015);
    if (keys[SDL_SCANCODE_LSHIFT] || keys[SDL_SCANCODE_RSHIFT]) speed *= 4.0;
    const double travel = speed * std::min(delta_seconds, 0.05);
    for (int axis = 0; axis < 3; ++axis)
        g_CameraState.position_world_m[axis] += static_cast<double>(move[axis]) * travel;
}

/// Applies the scene's surface-clearance policy to the authoritative camera.
/// Runs after the game callback, because the callback is what applies the
/// body-anchoring delta; clamping first would push the camera out using a
/// pose that is about to be replaced.
static void ApplySurfaceClearance() {
    const aether::DVec3 camera_world(g_CameraState.position_world_m[0],
                                     g_CameraState.position_world_m[1],
                                     g_CameraState.position_world_m[2]);
    const auto& active_body = ActiveTerrainBody(camera_world);
    const aether::DVec3 body_position(active_body.position_world_m[0],
                                      active_body.position_world_m[1],
                                      active_body.position_world_m[2]);
    const aether::DVec3 after = camera_world - body_position;

    if (g_ClampToSurface && g_SampleSurfaceHeight) {
        // Follow the sampled height field instead of the worst-case relief bound,
        // so valleys are reachable and the camera cannot sink into a ridge. The
        // geometry decision itself lives in CelestialCamera.h and is unit tested;
        // this code only converts between world and body-local space and limits
        // the per-frame correction distance.
        const auto& q = active_body.rotation_xyzw;
        const aether::DQuat body_rotation(q[3], q[0], q[1], q[2]);
        const aether::DQuat inverse_rotation = glm::conjugate(body_rotation);
        const auto sampler = [body_id = active_body.id](
                                 const aether::DVec3& local_direction, aether::f64& height) {
            const std::array<double, 3> direction{local_direction.x, local_direction.y,
                                                  local_direction.z};
            return g_SampleSurfaceHeight(body_id, direction, height);
        };
        aether::DVec3 local_after = inverse_rotation * after;
        aether::f64 clearance = 0.0;
        if (aether::camera_surface_clearance(local_after, active_body.radius_m,
                                             g_MinimumClearanceM, sampler, clearance)) {
            if (clearance < g_MinimumClearanceM) {
                // One small radial step per frame: on a cliff the sampled surface
                // changes faster than a single jump can account for, and a large
                // jump would tunnel through the ridge. The camera converges within
                // a few frames instead of snapping somewhere unvalidated.
                constexpr aether::f64 kMaxStepM = 8.0;
                const aether::f64 wanted = g_MinimumClearanceM - clearance;
                const aether::f64 step = std::min(std::max(0.0, wanted), kMaxStepM);
                const aether::f64 radius = glm::length(local_after);
                if (radius > 1e-9) {
                    const aether::DVec3 moved = local_after + (local_after / radius) * step;
                    const aether::DVec3 world_moved = body_rotation * moved;
                    const aether::DVec3 clamped = body_position + world_moved;
                    g_CameraState.position_world_m = {clamped.x, clamped.y, clamped.z};
                }
            }
        } else {
            // No usable sample: fall back to the conservative relief bound.
            const double radius = glm::length(after);
            const double minimum = active_body.radius_m + active_body.relief_m + 2.0;
            if (radius < minimum && radius > 1e-6) {
                const aether::DVec3 clamped = body_position + after * (minimum / radius);
                g_CameraState.position_world_m = {clamped.x, clamped.y, clamped.z};
            }
        }
        return;
    }

    const double radius = glm::length(after);
    const double minimum = active_body.radius_m + active_body.relief_m + 2.0;
    if (radius < minimum && radius > 1e-6) {
        const aether::DVec3 clamped = body_position + after * (minimum / radius);
        g_CameraState.position_world_m = {clamped.x, clamped.y, clamped.z};
    }
}

// Main code
int aether::render::run_vulkan_window(
    const char* title,
    aether::render::VulkanTerrainScene terrain_scene,
    const std::function<void(const aether::render::VulkanFrameStats&,
        const aether::render::VulkanCameraState&, aether::render::VulkanTerrainScene&)>& draw_game_ui)
{
    // Setup SDL
    // [If using SDL_MAIN_USE_CALLBACKS: all code below until the main loop starts would likely be your SDL_AppInit() function]
    if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_GAMEPAD))
    {
        // The most common cause on a headless machine or an SSH session with no X
        // display is simply that there is no video device to open.
        fprintf(stderr,
                "\n[sdl] Could not initialise video: %s\n"
                "  The planetary sandbox opens a window, so it needs a display.\n"
                "  * Desktop session: run it from the machine with the monitor.\n"
                "  * Headless / SSH: use 'ssh -X' or set DISPLAY, or run the\n"
                "    headless targets (AetherGame --render) instead.\n"
                "\n", SDL_GetError());
        return 1;
    }

    // Create window with Vulkan graphics context
    float main_scale = SDL_GetDisplayContentScale(SDL_GetPrimaryDisplay());
    if (!std::isfinite(main_scale) || main_scale <= 0.0f) main_scale = 1.0f;
    SDL_WindowFlags window_flags = SDL_WINDOW_VULKAN | SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIDDEN | SDL_WINDOW_HIGH_PIXEL_DENSITY;
    SDL_Window* window = SDL_CreateWindow(title, (int)(1280 * main_scale), (int)(800 * main_scale), window_flags);
    if (window == nullptr)
    {
        // A window that asks for a Vulkan surface fails here when the video driver
        // reports no Vulkan support - which is what happens before volkInitialize is
        // ever reached, so the message has to stand on its own.
        fprintf(stderr,
                "\n[sdl] Could not create a Vulkan window: %s\n"
                "  The selected video driver reports no Vulkan support, or no\n"
                "  Vulkan-capable GPU driver is installed.\n"
                "  * Check the driver with: vulkaninfo --summary\n"
                "  * Do not set SDL_VIDEODRIVER=dummy; the sandbox needs a real one.\n"
                "\n", SDL_GetError());
        return 1;
    }

    ImVector<const char*> extensions;
    {
        uint32_t sdl_extensions_count = 0;
        const char* const* sdl_extensions = SDL_Vulkan_GetInstanceExtensions(&sdl_extensions_count);
        for (uint32_t n = 0; n < sdl_extensions_count; n++)
            extensions.push_back(sdl_extensions[n]);
    }
    SetupVulkan(extensions);

    // Create Window Surface
    VkSurfaceKHR surface;
    VkResult err;
    if (SDL_Vulkan_CreateSurface(window, g_Instance, g_Allocator, &surface) == 0)
    {
        printf("Failed to create Vulkan surface.\n");
        return 1;
    }

    // Create Framebuffers
    int w, h;
    SDL_GetWindowSizeInPixels(window, &w, &h);
    ImGui_ImplVulkanH_Window* wd = &g_MainWindowData;
    SetupVulkanWindow(wd, surface, w, h);
    SDL_SetWindowPosition(window, SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED);
    SDL_ShowWindow(window);

    // Setup Dear ImGui context
    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO(); (void)io;
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;     // Enable Keyboard Controls
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableGamepad;      // Enable Gamepad Controls

    // Setup Dear ImGui style
    ImGuiStyle& style = ImGui::GetStyle();
    ImGui::StyleColorsDark();
    //ImGui::StyleColorsLight();
    //style.FontSizeBase = 16.0f;           // Default to 13.0f when unspecified, which allows crisp legacy font for non-4K screens.
    style.FrameRounding = 3.0f;
    style.GrabRounding = 3.0f;

    // Setup scaling
    style.ScaleAllSizes(main_scale);        // Bake a fixed style scale. (until we have a solution for dynamic style scaling, changing this requires resetting Style + calling this again)
    style.FontScaleDpi = main_scale;        // Set initial font scale. (in docking branch: using io.ConfigDpiScaleFonts=true automatically overrides this for every window depending on the current monitor)

    // Replace the color-only pass from the ImGui helper with the depth-capable
    // one before any pipeline is built against it.
    if (!RebuildPlanetaryRenderTargets(wd))
    {
        fprintf(stderr, "AETHER: could not create the depth attachment or render pass.\n");
        return 1;
    }

    // Setup Platform/Renderer backends
    ImGui_ImplSDL3_InitForVulkan(window);
    ImGui_ImplVulkan_InitInfo init_info = {};
    //init_info.ApiVersion = VK_API_VERSION_1_3;              // Pass in your value of VkApplicationInfo::apiVersion, otherwise will default to header version.
    init_info.Instance = g_Instance;
    init_info.PhysicalDevice = g_PhysicalDevice;
    init_info.Device = g_Device;
    init_info.QueueFamily = g_QueueFamily;
    init_info.Queue = g_Queue;
    init_info.PipelineCache = g_PipelineCache;
    init_info.DescriptorPool = g_DescriptorPool;
    init_info.MinImageCount = g_MinImageCount;
    init_info.ImageCount = wd->ImageCount;
    init_info.Allocator = g_Allocator;
    init_info.PipelineInfoMain.RenderPass = wd->RenderPass;
    init_info.PipelineInfoMain.Subpass = 0;
    init_info.PipelineInfoMain.MSAASamples = VK_SAMPLE_COUNT_1_BIT;
    init_info.CheckVkResultFn = check_vk_result;
    // Remember the ImGui pipeline description so it can be recreated after a
    // swap-chain rebuild (the render pass handle changes).
    g_ImGuiPipelineInfo = init_info.PipelineInfoMain;
    ImGui_ImplVulkan_Init(&init_info);
    if (!CreateSkyResources(wd->RenderPass))
        fprintf(stderr, "AETHER: sky pipeline unavailable; continuing without it.\n");
    if (!CreateTerrainResources(terrain_scene, wd->RenderPass))
        fprintf(stderr, "AETHER: planetary terrain pipeline or mesh upload failed; continuing with diagnostics UI.\n");

    // Load Fonts
    // - If fonts are not explicitly loaded, Dear ImGui will select an embedded font: either AddFontDefaultVector() or AddFontDefaultBitmap().
    //   This selection is based on (style.FontSizeBase * style.FontScaleMain * style.FontScaleDpi) reaching a threshold.
    // - You can load multiple fonts and use ImGui::PushFont()/PopFont() to select them.
    // - If a file cannot be loaded, AddFont functions will return a nullptr. Please handle those errors in your code (e.g. use an assertion, display an error and quit).
    // - Read 'docs/FONTS.md' for more instructions and details.
    // - Use '#define IMGUI_ENABLE_FREETYPE' in your imconfig file to use FreeType for higher quality font rendering.
    // - Remember that in C/C++ if you want to include a backslash \ in a string literal you need to write a double backslash \\ !
    //io.Fonts->AddFontDefaultVector();
    //io.Fonts->AddFontDefaultBitmap();
    //io.Fonts->AddFontFromFileTTF("c:\\Windows\\Fonts\\segoeui.ttf");
    //io.Fonts->AddFontFromFileTTF("../../misc/fonts/DroidSans.ttf");
    //io.Fonts->AddFontFromFileTTF("../../misc/fonts/Roboto-Medium.ttf");
    //io.Fonts->AddFontFromFileTTF("../../misc/fonts/Cousine-Regular.ttf");
    //ImFont* font = io.Fonts->AddFontFromFileTTF("c:\\Windows\\Fonts\\ArialUni.ttf");
    //IM_ASSERT(font != nullptr);

    VkPhysicalDeviceProperties gpu_properties{};
    vkGetPhysicalDeviceProperties(g_PhysicalDevice, &gpu_properties);

    // Main loop
    bool done = false;
    while (!done)
    {
        // Poll and handle events (inputs, window resize, etc.)
        // You can read the io.WantCaptureMouse, io.WantCaptureKeyboard flags to tell if dear imgui wants to use your inputs.
        // - When io.WantCaptureMouse is true, do not dispatch mouse input data to your main application, or clear/overwrite your copy of the mouse data.
        // - When io.WantCaptureKeyboard is true, do not dispatch keyboard input data to your main application, or clear/overwrite your copy of the keyboard data.
        // Generally you may always pass all inputs to dear imgui, and hide them from your application based on those two flags.
        // [If using SDL_MAIN_USE_CALLBACKS: call ImGui_ImplSDL3_ProcessEvent() from your SDL_AppEvent() function]
        SDL_Event event;
        while (SDL_PollEvent(&event))
        {
            ImGui_ImplSDL3_ProcessEvent(&event);
            if (event.type == SDL_EVENT_QUIT)
                done = true;
            if (event.type == SDL_EVENT_WINDOW_CLOSE_REQUESTED && event.window.windowID == SDL_GetWindowID(window))
                done = true;
            if (event.type == SDL_EVENT_MOUSE_BUTTON_DOWN && event.button.button == SDL_BUTTON_RIGHT) {
                g_CameraMouseLook = true;
                SDL_SetWindowRelativeMouseMode(window, true);
            }
            if (event.type == SDL_EVENT_MOUSE_BUTTON_UP && event.button.button == SDL_BUTTON_RIGHT) {
                g_CameraMouseLook = false;
                SDL_SetWindowRelativeMouseMode(window, false);
            }
            if (event.type == SDL_EVENT_MOUSE_MOTION && g_CameraMouseLook && !ImGui::GetIO().WantCaptureMouse) {
                g_CameraState.yaw_radians += static_cast<float>(event.motion.xrel) * 0.0025f;
                g_CameraState.pitch_radians -= static_cast<float>(event.motion.yrel) * 0.0025f;
                g_CameraState.pitch_radians = std::clamp(g_CameraState.pitch_radians, -1.52f, 1.52f);
            }
        }
        static uint64_t last_counter = SDL_GetPerformanceCounter();
        const uint64_t current_counter = SDL_GetPerformanceCounter();
        const double delta_seconds = static_cast<double>(current_counter - last_counter) /
            static_cast<double>(SDL_GetPerformanceFrequency());
        last_counter = current_counter;
        // The fly controller resumes only when the app is not driving the camera and
        // did not just hand one back this frame. A frame delta that the app produced
        // is handled by the app itself, so `delta_seconds` here is a plain frame step.
        const bool app_supplied_camera = ConsumeAppSuppliedCamera();
        if (!ImGui::GetIO().WantCaptureKeyboard && !g_AppOwnsCamera &&
            !app_supplied_camera) {
            UpdatePlanetCamera(delta_seconds);
        }
        // The app picks its own camera controller (free flight or walking) each
        // frame; this only decides whether the engine's fly camera runs.

        // [If using SDL_MAIN_USE_CALLBACKS: all code below would likely be your SDL_AppIterate() function]
        if (SDL_GetWindowFlags(window) & SDL_WINDOW_MINIMIZED)
        {
            SDL_Delay(10);
            continue;
        }

        // Resize swap chain?
        int fb_width, fb_height;
        SDL_GetWindowSizeInPixels(window, &fb_width, &fb_height);
        if (fb_width > 0 && fb_height > 0 && (g_SwapChainRebuild || g_MainWindowData.Width != fb_width || g_MainWindowData.Height != fb_height))
        {
            ImGui_ImplVulkan_SetMinImageCount(g_MinImageCount);
            ImGui_ImplVulkanH_CreateOrResizeWindow(g_Instance, g_PhysicalDevice, g_Device, wd, g_QueueFamily, g_Allocator, fb_width, fb_height, g_MinImageCount, 0);
            g_MainWindowData.FrameIndex = 0;
            // The helper rebuilt the pass and framebuffers color-only; restore the
            // depth attachment and recreate every pipeline against the new pass.
            if (RebuildPlanetaryRenderTargets(wd))
            {
                g_ImGuiPipelineInfo.RenderPass = wd->RenderPass;
                ImGui_ImplVulkan_CreateMainPipeline(&g_ImGuiPipelineInfo);
                if (!CreateSkyPipeline(wd->RenderPass))
                    fprintf(stderr, "AETHER: sky pipeline unavailable after resize.\n");
                if (!CreateTerrainPipeline(wd->RenderPass))
                    fprintf(stderr, "AETHER: terrain pipeline unavailable after resize.\n");
            }
            else
            {
                fprintf(stderr, "AETHER: depth attachment rebuild failed; stopping.\n");
                done = true;
            }
            g_SwapChainRebuild = false;
        }

        // Start the Dear ImGui frame
        ImGui_ImplVulkan_NewFrame();
        ImGui_ImplSDL3_NewFrame();
        ImGui::NewFrame();

        VulkanFrameStats frame_stats{
            gpu_properties.deviceName,
            io.Framerate > 0.0f ? 1000.0f / io.Framerate : 0.0f,
            io.Framerate,
            std::move(g_TerrainUploadCompletions)};
        g_TerrainUploadCompletions.clear();
        aether::render::VulkanTerrainScene frame_terrain;
        if (draw_game_ui) draw_game_ui(frame_stats, g_CameraState, frame_terrain);
        SyncTerrainUploads(frame_terrain);
        // Order matters: the callback first applies body anchoring, the engine then
        // enforces surface clearance on the resulting authoritative pose.
        ApplySurfaceClearance();

        // Rendering
        ImGui::Render();
        ImDrawData* draw_data = ImGui::GetDrawData();
        const bool is_minimized = (draw_data->DisplaySize.x <= 0.0f || draw_data->DisplaySize.y <= 0.0f);
        if (!is_minimized)
        {
            wd->ClearValue.color.float32[0] = 0.015f;
            wd->ClearValue.color.float32[1] = 0.025f;
            wd->ClearValue.color.float32[2] = 0.045f;
            wd->ClearValue.color.float32[3] = 1.0f;
            FrameRender(wd, draw_data);
            FramePresent(wd);
        }
    }

    // Cleanup
    // [If using SDL_MAIN_USE_CALLBACKS: all code below would likely be your SDL_AppQuit() function]
    err = vkDeviceWaitIdle(g_Device);
    check_vk_result(err);
    DestroyTerrainResources();
    DestroySkyResources();
    DestroyDepthAttachment();
    ImGui_ImplVulkan_Shutdown();
    ImGui_ImplSDL3_Shutdown();
    ImGui::DestroyContext();

    CleanupVulkanWindow(&g_MainWindowData);
    CleanupVulkan();

    SDL_DestroyWindow(window);
    SDL_Quit();

    return 0;
}
