#include <jni.h>
#include <android/log.h>
#include <android/native_window_jni.h>
#include <math.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define VK_USE_PLATFORM_ANDROID_KHR
#include <vulkan/vulkan.h>

#include "vulkan_shaders.h"

namespace {

inline double now_ms() {
    struct timespec ts{};
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return static_cast<double>(ts.tv_sec) * 1000.0 + static_cast<double>(ts.tv_nsec) / 1000000.0;
}

constexpr const char* kTag = "Blood2DVK";
constexpr uint32_t kMaxCommands = 2048;
constexpr uint32_t kVertsPerQuad = 6;
constexpr uint32_t kFloatsPerVert = 8; // x, y, u, v, r, g, b, a
constexpr uint32_t kFloatsPerCmd = 15; // x, y, w, h, u0, v0, u1, v1, r, g, b, a, rotation, pivot_x, pivot_y
constexpr uint32_t kIntsPerCmd = 3;
constexpr uint32_t kFramesInFlight = 2;
constexpr uint32_t kMaxTextureSlots = 32;

struct VkTexture {
    VkImage image = VK_NULL_HANDLE;
    VkDeviceMemory memory = VK_NULL_HANDLE;
    VkImageView view = VK_NULL_HANDLE;
    VkDescriptorSet desc_set = VK_NULL_HANDLE;
    bool valid = false;
};

struct VkState {
    ANativeWindow* window = nullptr;
    VkInstance instance = VK_NULL_HANDLE;
    VkPhysicalDevice phys = VK_NULL_HANDLE;
    VkDevice device = VK_NULL_HANDLE;
    VkQueue queue = VK_NULL_HANDLE;
    uint32_t queue_family = 0;
    VkSurfaceKHR surface = VK_NULL_HANDLE;

    VkSwapchainKHR swapchain = VK_NULL_HANDLE;
    VkFormat swap_format = VK_FORMAT_B8G8R8A8_UNORM;
    VkExtent2D swap_extent{};
    uint32_t swap_count = 0;
    VkImage swap_images[8]{};
    VkImageView swap_views[8]{};
    VkFramebuffer framebuffers[8]{};

    VkRenderPass render_pass = VK_NULL_HANDLE;
    VkDescriptorSetLayout desc_layout = VK_NULL_HANDLE;
    VkPipelineLayout pipeline_layout = VK_NULL_HANDLE;
    VkPipeline pipeline = VK_NULL_HANDLE;
    VkPipeline custom_pipeline = VK_NULL_HANDLE;
    VkDescriptorPool desc_pool = VK_NULL_HANDLE;
    VkSampler sampler = VK_NULL_HANDLE;
    VkSampler sampler_linear = VK_NULL_HANDLE;

    VkCommandPool cmd_pool = VK_NULL_HANDLE;
    VkCommandBuffer cmd_bufs[kFramesInFlight]{};
    VkSemaphore img_avail[kFramesInFlight]{};
    // Presentation-wait semaphores are keyed by acquired swapchain image, not frame slot:
    // the presentation engine may hold a semaphore after the queue fence has signaled.
    VkSemaphore present_done[8]{};
    VkFence in_flight[kFramesInFlight]{};
    VkBuffer vbo[kFramesInFlight]{};
    VkDeviceMemory vbo_mem[kFramesInFlight]{};
    float* vbo_mapped[kFramesInFlight]{};
    uint32_t frame_index = 0;

    VkTexture textures[kMaxTextureSlots]{};
    VkQueryPool query_pool = VK_NULL_HANDLE;
    VkDebugUtilsMessengerEXT debug_messenger = VK_NULL_HANDLE;
    double timestamp_period_ns = 0.0;
    uint32_t ts_valid_bits = 0;
    bool ts_enabled = false;
    bool ts_primed[kFramesInFlight]{};
    bool validation_enabled = false;
    int32_t last_draw_calls = 0;
    double last_acquire_ms = 0.0;
    double last_record_submit_ms = 0.0;
    double last_gpu_ms = 0.0;
    bool initialized = false;
    bool surface_ready = false;
    char device_name[VK_MAX_PHYSICAL_DEVICE_NAME_SIZE]{};
    uint32_t api_version = 0;
};

VkState g_vk{};

uint32_t find_memory_type(uint32_t type_bits, VkMemoryPropertyFlags want) {
    VkPhysicalDeviceMemoryProperties props{};
    vkGetPhysicalDeviceMemoryProperties(g_vk.phys, &props);
    for (uint32_t i = 0; i < props.memoryTypeCount; ++i) {
        if ((type_bits & (1u << i)) && (props.memoryTypes[i].propertyFlags & want) == want) {
            return i;
        }
    }
    return UINT32_MAX;
}

bool create_buffer(
    VkDeviceSize size,
    VkBufferUsageFlags usage,
    VkMemoryPropertyFlags props,
    VkBuffer* out_buf,
    VkDeviceMemory* out_mem
) {
    VkBufferCreateInfo bi{};
    bi.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
    bi.size = size;
    bi.usage = usage;
    bi.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    if (vkCreateBuffer(g_vk.device, &bi, nullptr, out_buf) != VK_SUCCESS) {
        return false;
    }
    VkMemoryRequirements req{};
    vkGetBufferMemoryRequirements(g_vk.device, *out_buf, &req);
    uint32_t mem_idx = find_memory_type(req.memoryTypeBits, props);
    if (mem_idx == UINT32_MAX) {
        vkDestroyBuffer(g_vk.device, *out_buf, nullptr);
        *out_buf = VK_NULL_HANDLE;
        return false;
    }
    VkMemoryAllocateInfo ai{};
    ai.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
    ai.allocationSize = req.size;
    ai.memoryTypeIndex = mem_idx;
    if (vkAllocateMemory(g_vk.device, &ai, nullptr, out_mem) != VK_SUCCESS) {
        vkDestroyBuffer(g_vk.device, *out_buf, nullptr);
        *out_buf = VK_NULL_HANDLE;
        return false;
    }
    vkBindBufferMemory(g_vk.device, *out_buf, *out_mem, 0);
    return true;
}

VkCommandBuffer begin_one_shot() {
    VkCommandBufferAllocateInfo ai{};
    ai.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
    ai.commandPool = g_vk.cmd_pool;
    ai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    ai.commandBufferCount = 1;
    VkCommandBuffer cb = VK_NULL_HANDLE;
    vkAllocateCommandBuffers(g_vk.device, &ai, &cb);
    VkCommandBufferBeginInfo bi{};
    bi.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
    bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    vkBeginCommandBuffer(cb, &bi);
    return cb;
}

void end_one_shot(VkCommandBuffer cb) {
    vkEndCommandBuffer(cb);
    VkSubmitInfo si{};
    si.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
    si.commandBufferCount = 1;
    si.pCommandBuffers = &cb;
    vkQueueSubmit(g_vk.queue, 1, &si, VK_NULL_HANDLE);
    vkQueueWaitIdle(g_vk.queue);
    vkFreeCommandBuffers(g_vk.device, g_vk.cmd_pool, 1, &cb);
}

void destroy_texture(uint32_t slot) {
    if (slot >= kMaxTextureSlots) return;
    VkTexture& t = g_vk.textures[slot];
    if (t.view != VK_NULL_HANDLE) vkDestroyImageView(g_vk.device, t.view, nullptr);
    if (t.image != VK_NULL_HANDLE) vkDestroyImage(g_vk.device, t.image, nullptr);
    if (t.memory != VK_NULL_HANDLE) vkFreeMemory(g_vk.device, t.memory, nullptr);
    t = VkTexture{};
}

bool upload_texture_formatted(
    uint32_t slot,
    uint32_t width,
    uint32_t height,
    VkFormat vk_format,
    const uint8_t* pixels,
    size_t byte_size,
    bool linear = false
) {
    if (!g_vk.initialized || slot >= kMaxTextureSlots || width == 0 || height == 0 || !pixels || byte_size == 0) {
        return false;
    }
    if (vk_format != VK_FORMAT_R8G8B8A8_UNORM) {
        VkFormatProperties props{};
        vkGetPhysicalDeviceFormatProperties(g_vk.phys, vk_format, &props);
        if ((props.optimalTilingFeatures & VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT) == 0) {
            return false;
        }
    }
    vkDeviceWaitIdle(g_vk.device);
    destroy_texture(slot);

    VkBuffer staging = VK_NULL_HANDLE;
    VkDeviceMemory staging_mem = VK_NULL_HANDLE;
    if (!create_buffer(
            static_cast<VkDeviceSize>(byte_size),
            VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
            VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
            &staging,
            &staging_mem)) {
        return false;
    }
    void* mapped = nullptr;
    vkMapMemory(g_vk.device, staging_mem, 0, static_cast<VkDeviceSize>(byte_size), 0, &mapped);
    memcpy(mapped, pixels, byte_size);
    vkUnmapMemory(g_vk.device, staging_mem);

    VkTexture& tex = g_vk.textures[slot];
    VkImageCreateInfo ii{};
    ii.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
    ii.imageType = VK_IMAGE_TYPE_2D;
    ii.format = vk_format;
    ii.extent = {width, height, 1};
    ii.mipLevels = 1;
    ii.arrayLayers = 1;
    ii.samples = VK_SAMPLE_COUNT_1_BIT;
    ii.tiling = VK_IMAGE_TILING_OPTIMAL;
    ii.usage = VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
    ii.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    ii.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    if (vkCreateImage(g_vk.device, &ii, nullptr, &tex.image) != VK_SUCCESS) {
        vkDestroyBuffer(g_vk.device, staging, nullptr);
        vkFreeMemory(g_vk.device, staging_mem, nullptr);
        return false;
    }
    VkMemoryRequirements req{};
    vkGetImageMemoryRequirements(g_vk.device, tex.image, &req);
    VkMemoryAllocateInfo ai{};
    ai.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
    ai.allocationSize = req.size;
    ai.memoryTypeIndex = find_memory_type(req.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    if (ai.memoryTypeIndex == UINT32_MAX ||
        vkAllocateMemory(g_vk.device, &ai, nullptr, &tex.memory) != VK_SUCCESS) {
        destroy_texture(slot);
        vkDestroyBuffer(g_vk.device, staging, nullptr);
        vkFreeMemory(g_vk.device, staging_mem, nullptr);
        return false;
    }
    vkBindImageMemory(g_vk.device, tex.image, tex.memory, 0);

    VkCommandBuffer cb = begin_one_shot();
    VkImageMemoryBarrier b1{};
    b1.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
    b1.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    b1.newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    b1.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    b1.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    b1.image = tex.image;
    b1.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    b1.srcAccessMask = 0;
    b1.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    vkCmdPipelineBarrier(
        cb,
        VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,
        VK_PIPELINE_STAGE_TRANSFER_BIT,
        0, 0, nullptr, 0, nullptr, 1, &b1);

    VkBufferImageCopy region{};
    region.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    region.imageExtent = {width, height, 1};
    vkCmdCopyBufferToImage(cb, staging, tex.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region);

    VkImageMemoryBarrier b2 = b1;
    b2.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    b2.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    b2.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    b2.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
    vkCmdPipelineBarrier(
        cb,
        VK_PIPELINE_STAGE_TRANSFER_BIT,
        VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
        0, 0, nullptr, 0, nullptr, 1, &b2);
    end_one_shot(cb);

    vkDestroyBuffer(g_vk.device, staging, nullptr);
    vkFreeMemory(g_vk.device, staging_mem, nullptr);

    VkImageViewCreateInfo vi{};
    vi.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
    vi.image = tex.image;
    vi.viewType = VK_IMAGE_VIEW_TYPE_2D;
    vi.format = vk_format;
    vi.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    if (vkCreateImageView(g_vk.device, &vi, nullptr, &tex.view) != VK_SUCCESS) {
        destroy_texture(slot);
        return false;
    }

    VkDescriptorSetAllocateInfo dsa{};
    dsa.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
    dsa.descriptorPool = g_vk.desc_pool;
    dsa.descriptorSetCount = 1;
    dsa.pSetLayouts = &g_vk.desc_layout;
    if (vkAllocateDescriptorSets(g_vk.device, &dsa, &tex.desc_set) != VK_SUCCESS) {
        destroy_texture(slot);
        return false;
    }
    VkDescriptorImageInfo dii{};
    dii.sampler = linear ? g_vk.sampler_linear : g_vk.sampler;
    dii.imageView = tex.view;
    dii.imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    VkWriteDescriptorSet w{};
    w.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    w.dstSet = tex.desc_set;
    w.dstBinding = 0;
    w.descriptorCount = 1;
    w.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    w.pImageInfo = &dii;
    vkUpdateDescriptorSets(g_vk.device, 1, &w, 0, nullptr);
    tex.valid = true;
    __android_log_print(ANDROID_LOG_INFO, kTag, "Uploaded Vulkan texture slot=%u (%ux%u)", slot, width, height);
    return true;
}

void destroy_swapchain() {
    if (g_vk.device == VK_NULL_HANDLE) return;
    vkDeviceWaitIdle(g_vk.device);
    for (uint32_t i = 0; i < g_vk.swap_count; ++i) {
        if (g_vk.framebuffers[i] != VK_NULL_HANDLE) {
            vkDestroyFramebuffer(g_vk.device, g_vk.framebuffers[i], nullptr);
            g_vk.framebuffers[i] = VK_NULL_HANDLE;
        }
        if (g_vk.swap_views[i] != VK_NULL_HANDLE) {
            vkDestroyImageView(g_vk.device, g_vk.swap_views[i], nullptr);
            g_vk.swap_views[i] = VK_NULL_HANDLE;
        }
        if (g_vk.present_done[i] != VK_NULL_HANDLE) {
            vkDestroySemaphore(g_vk.device, g_vk.present_done[i], nullptr);
            g_vk.present_done[i] = VK_NULL_HANDLE;
        }
    }
    g_vk.swap_count = 0;
    if (g_vk.custom_pipeline != VK_NULL_HANDLE) {
        vkDestroyPipeline(g_vk.device, g_vk.custom_pipeline, nullptr);
        g_vk.custom_pipeline = VK_NULL_HANDLE;
    }
    if (g_vk.pipeline != VK_NULL_HANDLE) {
        vkDestroyPipeline(g_vk.device, g_vk.pipeline, nullptr);
        g_vk.pipeline = VK_NULL_HANDLE;
    }
    if (g_vk.pipeline_layout != VK_NULL_HANDLE) {
        vkDestroyPipelineLayout(g_vk.device, g_vk.pipeline_layout, nullptr);
        g_vk.pipeline_layout = VK_NULL_HANDLE;
    }
    if (g_vk.render_pass != VK_NULL_HANDLE) {
        vkDestroyRenderPass(g_vk.device, g_vk.render_pass, nullptr);
        g_vk.render_pass = VK_NULL_HANDLE;
    }
    if (g_vk.swapchain != VK_NULL_HANDLE) {
        vkDestroySwapchainKHR(g_vk.device, g_vk.swapchain, nullptr);
        g_vk.swapchain = VK_NULL_HANDLE;
    }
    g_vk.surface_ready = false;
}

bool create_pipeline() {
    VkShaderModuleCreateInfo vci{};
    vci.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO;
    vci.codeSize = sizeof(kBatchVertSpv);
    vci.pCode = kBatchVertSpv;
    VkShaderModule vert_mod = VK_NULL_HANDLE;
    if (vkCreateShaderModule(g_vk.device, &vci, nullptr, &vert_mod) != VK_SUCCESS) return false;

    VkShaderModuleCreateInfo fci{};
    fci.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO;
    fci.codeSize = sizeof(kBatchFragSpv);
    fci.pCode = kBatchFragSpv;
    VkShaderModule frag_mod = VK_NULL_HANDLE;
    if (vkCreateShaderModule(g_vk.device, &fci, nullptr, &frag_mod) != VK_SUCCESS) {
        vkDestroyShaderModule(g_vk.device, vert_mod, nullptr);
        return false;
    }

    VkPipelineShaderStageCreateInfo stages[2]{};
    stages[0].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    stages[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
    stages[0].module = vert_mod;
    stages[0].pName = "main";
    stages[1].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    stages[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
    stages[1].module = frag_mod;
    stages[1].pName = "main";

    VkVertexInputBindingDescription binding{};
    binding.binding = 0;
    binding.stride = kFloatsPerVert * sizeof(float);
    binding.inputRate = VK_VERTEX_INPUT_RATE_VERTEX;

    VkVertexInputAttributeDescription attrs[3]{};
    attrs[0] = {0, 0, VK_FORMAT_R32G32_SFLOAT, 0};
    attrs[1] = {1, 0, VK_FORMAT_R32G32_SFLOAT, 2 * sizeof(float)};
    attrs[2] = {2, 0, VK_FORMAT_R32G32B32A32_SFLOAT, 4 * sizeof(float)};

    VkPipelineVertexInputStateCreateInfo vi{};
    vi.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO;
    vi.vertexBindingDescriptionCount = 1;
    vi.pVertexBindingDescriptions = &binding;
    vi.vertexAttributeDescriptionCount = 3;
    vi.pVertexAttributeDescriptions = attrs;

    VkPipelineInputAssemblyStateCreateInfo ia{};
    ia.sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO;
    ia.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;

    VkViewport vp{0.0f, 0.0f, static_cast<float>(g_vk.swap_extent.width), static_cast<float>(g_vk.swap_extent.height), 0.0f, 1.0f};
    VkRect2D sc{{0, 0}, g_vk.swap_extent};
    VkPipelineViewportStateCreateInfo vps{};
    vps.sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO;
    vps.viewportCount = 1;
    vps.pViewports = &vp;
    vps.scissorCount = 1;
    vps.pScissors = &sc;

    VkPipelineRasterizationStateCreateInfo rs{};
    rs.sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO;
    rs.polygonMode = VK_POLYGON_MODE_FILL;
    rs.cullMode = VK_CULL_MODE_NONE;
    rs.frontFace = VK_FRONT_FACE_CLOCKWISE;
    rs.lineWidth = 1.0f;

    VkPipelineMultisampleStateCreateInfo ms{};
    ms.sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO;
    ms.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;

    VkPipelineColorBlendAttachmentState cba{};
    cba.blendEnable = VK_TRUE;
    cba.srcColorBlendFactor = VK_BLEND_FACTOR_SRC_ALPHA;
    cba.dstColorBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
    cba.colorBlendOp = VK_BLEND_OP_ADD;
    cba.srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
    cba.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
    cba.alphaBlendOp = VK_BLEND_OP_ADD;
    cba.colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT | VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;

    VkPipelineColorBlendStateCreateInfo cb{};
    cb.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO;
    cb.attachmentCount = 1;
    cb.pAttachments = &cba;

    VkPushConstantRange pcr{};
    pcr.stageFlags = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;
    pcr.offset = 0;
    pcr.size = sizeof(float) * 4;

    VkPipelineLayoutCreateInfo pli{};
    pli.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
    pli.setLayoutCount = 1;
    pli.pSetLayouts = &g_vk.desc_layout;
    pli.pushConstantRangeCount = 1;
    pli.pPushConstantRanges = &pcr;
    if (vkCreatePipelineLayout(g_vk.device, &pli, nullptr, &g_vk.pipeline_layout) != VK_SUCCESS) {
        vkDestroyShaderModule(g_vk.device, vert_mod, nullptr);
        vkDestroyShaderModule(g_vk.device, frag_mod, nullptr);
        return false;
    }

    const VkDynamicState dyn_states[] = {VK_DYNAMIC_STATE_SCISSOR};
    VkPipelineDynamicStateCreateInfo dyn{};
    dyn.sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO;
    dyn.dynamicStateCount = 1;
    dyn.pDynamicStates = dyn_states;

    VkGraphicsPipelineCreateInfo pci{};
    pci.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO;
    pci.stageCount = 2;
    pci.pStages = stages;
    pci.pVertexInputState = &vi;
    pci.pInputAssemblyState = &ia;
    pci.pViewportState = &vps;
    pci.pRasterizationState = &rs;
    pci.pMultisampleState = &ms;
    pci.pColorBlendState = &cb;
    pci.pDynamicState = &dyn;
    pci.layout = g_vk.pipeline_layout;
    pci.renderPass = g_vk.render_pass;
    pci.subpass = 0;
    VkResult res = vkCreateGraphicsPipelines(g_vk.device, VK_NULL_HANDLE, 1, &pci, nullptr, &g_vk.pipeline);
#if defined(BLOOD2D_HAS_CUSTOM_SHADER) && BLOOD2D_HAS_CUSTOM_SHADER
    if (res == VK_SUCCESS) {
        VkShaderModuleCreateInfo cfci{};
        cfci.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO;
        cfci.codeSize = sizeof(kCustomFragSpv);
        cfci.pCode = kCustomFragSpv;
        VkShaderModule cfrag = VK_NULL_HANDLE;
        if (vkCreateShaderModule(g_vk.device, &cfci, nullptr, &cfrag) == VK_SUCCESS) {
            stages[1].module = cfrag;
            vkCreateGraphicsPipelines(g_vk.device, VK_NULL_HANDLE, 1, &pci, nullptr, &g_vk.custom_pipeline);
            vkDestroyShaderModule(g_vk.device, cfrag, nullptr);
        }
    }
#endif
    vkDestroyShaderModule(g_vk.device, vert_mod, nullptr);
    vkDestroyShaderModule(g_vk.device, frag_mod, nullptr);
    return res == VK_SUCCESS;
}

bool create_swapchain(uint32_t req_w, uint32_t req_h) {
    destroy_swapchain();

    VkSurfaceCapabilitiesKHR caps{};
    if (vkGetPhysicalDeviceSurfaceCapabilitiesKHR(g_vk.phys, g_vk.surface, &caps) != VK_SUCCESS) {
        return false;
    }
    uint32_t fmt_count = 0;
    vkGetPhysicalDeviceSurfaceFormatsKHR(g_vk.phys, g_vk.surface, &fmt_count, nullptr);
    VkSurfaceFormatKHR fmts[32]{};
    if (fmt_count > 32) fmt_count = 32;
    vkGetPhysicalDeviceSurfaceFormatsKHR(g_vk.phys, g_vk.surface, &fmt_count, fmts);

    VkSurfaceFormatKHR chosen = fmts[0];
    for (uint32_t i = 0; i < fmt_count; ++i) {
        if (fmts[i].format == VK_FORMAT_R8G8B8A8_UNORM || fmts[i].format == VK_FORMAT_B8G8R8A8_UNORM) {
            chosen = fmts[i];
            break;
        }
    }
    g_vk.swap_format = chosen.format;

    if (caps.currentExtent.width != UINT32_MAX && caps.currentExtent.width > 0) {
        g_vk.swap_extent = caps.currentExtent;
    } else {
        g_vk.swap_extent = {req_w, req_h};
    }

    // Use minImageCount to avoid extra swapchain buffering that adds input-to-photon latency.
    uint32_t img_count = caps.minImageCount;
    if (caps.maxImageCount > 0 && img_count > caps.maxImageCount) {
        img_count = caps.maxImageCount;
    }
    if (img_count > 8) img_count = 8;

    // Prefer MAILBOX unless BLOOD2D_VK_PRESENT_FIFO is enabled (info.json "present_mode": "fifo").
    VkPresentModeKHR present_mode = VK_PRESENT_MODE_FIFO_KHR;
#ifndef BLOOD2D_VK_PRESENT_FIFO
    uint32_t pm_count = 0;
    vkGetPhysicalDeviceSurfacePresentModesKHR(g_vk.phys, g_vk.surface, &pm_count, nullptr);
    VkPresentModeKHR pms[16]{};
    if (pm_count > 16) pm_count = 16;
    vkGetPhysicalDeviceSurfacePresentModesKHR(g_vk.phys, g_vk.surface, &pm_count, pms);
    for (uint32_t i = 0; i < pm_count; ++i) {
        if (pms[i] == VK_PRESENT_MODE_MAILBOX_KHR) {
            present_mode = VK_PRESENT_MODE_MAILBOX_KHR;
            break;
        }
    }
#endif

    VkSwapchainCreateInfoKHR sci{};
    sci.sType = VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR;
    sci.surface = g_vk.surface;
    sci.minImageCount = img_count;
    sci.imageFormat = chosen.format;
    sci.imageColorSpace = chosen.colorSpace;
    sci.imageExtent = g_vk.swap_extent;
    sci.imageArrayLayers = 1;
    sci.imageUsage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
    sci.imageSharingMode = VK_SHARING_MODE_EXCLUSIVE;
    sci.preTransform = VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR;
    sci.compositeAlpha = VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR;
    if (!(caps.supportedCompositeAlpha & VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR)) {
        sci.compositeAlpha = VK_COMPOSITE_ALPHA_INHERIT_BIT_KHR;
    }
    sci.presentMode = present_mode;
    sci.clipped = VK_TRUE;
    if (vkCreateSwapchainKHR(g_vk.device, &sci, nullptr, &g_vk.swapchain) != VK_SUCCESS) {
        return false;
    }

    vkGetSwapchainImagesKHR(g_vk.device, g_vk.swapchain, &g_vk.swap_count, nullptr);
    if (g_vk.swap_count > 8) g_vk.swap_count = 8;
    vkGetSwapchainImagesKHR(g_vk.device, g_vk.swapchain, &g_vk.swap_count, g_vk.swap_images);

    VkAttachmentDescription att{};
    att.format = g_vk.swap_format;
    att.samples = VK_SAMPLE_COUNT_1_BIT;
    att.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
    att.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    att.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
    att.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
    att.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    att.finalLayout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;

    VkAttachmentReference ref{0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};
    VkSubpassDescription sp{};
    sp.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
    sp.colorAttachmentCount = 1;
    sp.pColorAttachments = &ref;

    VkSubpassDependency dep{};
    dep.srcSubpass = VK_SUBPASS_EXTERNAL;
    dep.dstSubpass = 0;
    dep.srcStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
    dep.dstStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
    dep.dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;

    VkRenderPassCreateInfo rpi{};
    rpi.sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO;
    rpi.attachmentCount = 1;
    rpi.pAttachments = &att;
    rpi.subpassCount = 1;
    rpi.pSubpasses = &sp;
    rpi.dependencyCount = 1;
    rpi.pDependencies = &dep;
    if (vkCreateRenderPass(g_vk.device, &rpi, nullptr, &g_vk.render_pass) != VK_SUCCESS) {
        return false;
    }

    if (!create_pipeline()) {
        return false;
    }

    VkSemaphoreCreateInfo smi{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO, nullptr, 0};
    for (uint32_t i = 0; i < g_vk.swap_count; ++i) {
        if (vkCreateSemaphore(g_vk.device, &smi, nullptr, &g_vk.present_done[i]) != VK_SUCCESS) {
            return false;
        }
        VkImageViewCreateInfo iv{};
        iv.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
        iv.image = g_vk.swap_images[i];
        iv.viewType = VK_IMAGE_VIEW_TYPE_2D;
        iv.format = g_vk.swap_format;
        iv.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        if (vkCreateImageView(g_vk.device, &iv, nullptr, &g_vk.swap_views[i]) != VK_SUCCESS) {
            return false;
        }
        VkFramebufferCreateInfo fb{};
        fb.sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO;
        fb.renderPass = g_vk.render_pass;
        fb.attachmentCount = 1;
        fb.pAttachments = &g_vk.swap_views[i];
        fb.width = g_vk.swap_extent.width;
        fb.height = g_vk.swap_extent.height;
        fb.layers = 1;
        if (vkCreateFramebuffer(g_vk.device, &fb, nullptr, &g_vk.framebuffers[i]) != VK_SUCCESS) {
            return false;
        }
    }

    g_vk.surface_ready = true;
    __android_log_print(
        ANDROID_LOG_INFO, kTag,
        "Swapchain ready: %ux%u images=%u min=%u mode=%s format=%d gpu=%s vk=%u.%u",
        g_vk.swap_extent.width, g_vk.swap_extent.height, g_vk.swap_count, caps.minImageCount,
        (present_mode == VK_PRESENT_MODE_MAILBOX_KHR) ? "MAILBOX" : "FIFO",
        static_cast<int>(g_vk.swap_format), g_vk.device_name,
        VK_API_VERSION_MAJOR(g_vk.api_version), VK_API_VERSION_MINOR(g_vk.api_version));
    return true;
}

void destroy_all() {
    destroy_swapchain();
    if (g_vk.device != VK_NULL_HANDLE) {
        vkDeviceWaitIdle(g_vk.device);
        for (uint32_t i = 0; i < kMaxTextureSlots; ++i) destroy_texture(i);
        for (uint32_t i = 0; i < kFramesInFlight; ++i) {
            if (g_vk.vbo_mapped[i]) vkUnmapMemory(g_vk.device, g_vk.vbo_mem[i]);
            if (g_vk.vbo[i]) vkDestroyBuffer(g_vk.device, g_vk.vbo[i], nullptr);
            if (g_vk.vbo_mem[i]) vkFreeMemory(g_vk.device, g_vk.vbo_mem[i], nullptr);
            if (g_vk.img_avail[i]) vkDestroySemaphore(g_vk.device, g_vk.img_avail[i], nullptr);
            if (g_vk.in_flight[i]) vkDestroyFence(g_vk.device, g_vk.in_flight[i], nullptr);
        }
        if (g_vk.query_pool) vkDestroyQueryPool(g_vk.device, g_vk.query_pool, nullptr);
        if (g_vk.cmd_pool) vkDestroyCommandPool(g_vk.device, g_vk.cmd_pool, nullptr);
        if (g_vk.sampler_linear) vkDestroySampler(g_vk.device, g_vk.sampler_linear, nullptr);
        if (g_vk.sampler) vkDestroySampler(g_vk.device, g_vk.sampler, nullptr);
        if (g_vk.desc_pool) vkDestroyDescriptorPool(g_vk.device, g_vk.desc_pool, nullptr);
        if (g_vk.desc_layout) vkDestroyDescriptorSetLayout(g_vk.device, g_vk.desc_layout, nullptr);
        vkDestroyDevice(g_vk.device, nullptr);
    }
    if (g_vk.surface && g_vk.instance) vkDestroySurfaceKHR(g_vk.instance, g_vk.surface, nullptr);
    if (g_vk.debug_messenger && g_vk.instance) {
        auto destroy_fn = reinterpret_cast<PFN_vkDestroyDebugUtilsMessengerEXT>(
            vkGetInstanceProcAddr(g_vk.instance, "vkDestroyDebugUtilsMessengerEXT"));
        if (destroy_fn) destroy_fn(g_vk.instance, g_vk.debug_messenger, nullptr);
    }
    if (g_vk.instance) vkDestroyInstance(g_vk.instance, nullptr);
    if (g_vk.window) ANativeWindow_release(g_vk.window);
    g_vk = VkState{};
}

#ifndef NDEBUG
VKAPI_ATTR VkBool32 VKAPI_CALL debug_utils_callback(
    VkDebugUtilsMessageSeverityFlagBitsEXT severity,
    VkDebugUtilsMessageTypeFlagsEXT /* type */,
    const VkDebugUtilsMessengerCallbackDataEXT* data,
    void* /* user_data */
) {
    const int prio = (severity >= VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT)
        ? ANDROID_LOG_ERROR
        : (severity >= VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT ? ANDROID_LOG_WARN : ANDROID_LOG_INFO);
    const char* label = (severity >= VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT)
        ? "Validation Error"
        : (severity >= VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT
            ? "Validation Warning"
            : "Validation Info");
    __android_log_print(prio, "Blood2DVKVal", "%s: %s", label, data && data->pMessage ? data->pMessage : "(null)");
    return VK_FALSE;
}

bool has_instance_layer(const char* name) {
    uint32_t count = 0;
    vkEnumerateInstanceLayerProperties(&count, nullptr);
    if (count == 0) return false;
    VkLayerProperties props[64]{};
    if (count > 64) count = 64;
    vkEnumerateInstanceLayerProperties(&count, props);
    for (uint32_t i = 0; i < count; ++i) {
        if (strcmp(props[i].layerName, name) == 0) return true;
    }
    return false;
}

bool has_instance_extension(const char* name) {
    uint32_t count = 0;
    vkEnumerateInstanceExtensionProperties(nullptr, &count, nullptr);
    if (count == 0) return false;
    VkExtensionProperties props[64]{};
    if (count > 64) count = 64;
    vkEnumerateInstanceExtensionProperties(nullptr, &count, props);
    for (uint32_t i = 0; i < count; ++i) {
        if (strcmp(props[i].extensionName, name) == 0) return true;
    }
    return false;
}
#endif

void put_vert(float* dst, uint32_t off, float x, float y, float u, float v, float r, float g, float b, float a) {
    dst[off + 0] = x; dst[off + 1] = y;
    dst[off + 2] = u; dst[off + 3] = v;
    dst[off + 4] = r; dst[off + 5] = g; dst[off + 6] = b; dst[off + 7] = a;
}

} // namespace

extern "C" {

JNIEXPORT jboolean JNICALL
Java_dev_blood2d_poc_VulkanNative_nativeInit(JNIEnv* env, jclass /* clazz */, jobject surface, jint width, jint height) {
    destroy_all();
    g_vk.window = ANativeWindow_fromSurface(env, surface);
    if (!g_vk.window) return JNI_FALSE;

    VkApplicationInfo ai{};
    ai.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO;
    ai.pApplicationName = "Blood2D";
    ai.apiVersion = VK_API_VERSION_1_1;

    const char* inst_exts[3] = {VK_KHR_SURFACE_EXTENSION_NAME, VK_KHR_ANDROID_SURFACE_EXTENSION_NAME, nullptr};
    uint32_t inst_ext_count = 2;
    const char* inst_layers[1] = {nullptr};
    uint32_t inst_layer_count = 0;

#ifndef NDEBUG
    bool use_debug_utils = false;
    constexpr const char* kValidationLayer = "VK_LAYER_KHRONOS_validation";
    if (has_instance_layer(kValidationLayer)) {
        inst_layers[inst_layer_count++] = kValidationLayer;
        g_vk.validation_enabled = true;
        if (has_instance_extension(VK_EXT_DEBUG_UTILS_EXTENSION_NAME)) {
            inst_exts[inst_ext_count++] = VK_EXT_DEBUG_UTILS_EXTENSION_NAME;
            use_debug_utils = true;
        }
        __android_log_print(ANDROID_LOG_INFO, kTag, "Vulkan validation layer enabled (%s)", kValidationLayer);
    } else {
        __android_log_print(ANDROID_LOG_INFO, kTag, "Vulkan validation layer unavailable (%s not installed)", kValidationLayer);
    }
#endif

    VkInstanceCreateInfo ici{};
    ici.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO;
    ici.pApplicationInfo = &ai;
    ici.enabledExtensionCount = inst_ext_count;
    ici.ppEnabledExtensionNames = inst_exts;
    ici.enabledLayerCount = inst_layer_count;
    ici.ppEnabledLayerNames = inst_layer_count > 0 ? inst_layers : nullptr;
    if (vkCreateInstance(&ici, nullptr, &g_vk.instance) != VK_SUCCESS) {
        destroy_all();
        return JNI_FALSE;
    }

#ifndef NDEBUG
    if (use_debug_utils) {
        auto create_fn = reinterpret_cast<PFN_vkCreateDebugUtilsMessengerEXT>(
            vkGetInstanceProcAddr(g_vk.instance, "vkCreateDebugUtilsMessengerEXT"));
        if (create_fn) {
            VkDebugUtilsMessengerCreateInfoEXT dmi{};
            dmi.sType = VK_STRUCTURE_TYPE_DEBUG_UTILS_MESSENGER_CREATE_INFO_EXT;
            dmi.messageSeverity = VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT
                | VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT;
            dmi.messageType = VK_DEBUG_UTILS_MESSAGE_TYPE_GENERAL_BIT_EXT
                | VK_DEBUG_UTILS_MESSAGE_TYPE_VALIDATION_BIT_EXT
                | VK_DEBUG_UTILS_MESSAGE_TYPE_PERFORMANCE_BIT_EXT;
            dmi.pfnUserCallback = debug_utils_callback;
            create_fn(g_vk.instance, &dmi, nullptr, &g_vk.debug_messenger);
        }
    }
#endif

    VkAndroidSurfaceCreateInfoKHR asci{};
    asci.sType = VK_STRUCTURE_TYPE_ANDROID_SURFACE_CREATE_INFO_KHR;
    asci.window = g_vk.window;
    if (vkCreateAndroidSurfaceKHR(g_vk.instance, &asci, nullptr, &g_vk.surface) != VK_SUCCESS) {
        destroy_all();
        return JNI_FALSE;
    }

    uint32_t gpu_count = 0;
    vkEnumeratePhysicalDevices(g_vk.instance, &gpu_count, nullptr);
    if (gpu_count == 0) {
        destroy_all();
        return JNI_FALSE;
    }
    VkPhysicalDevice gpus[8]{};
    if (gpu_count > 8) gpu_count = 8;
    vkEnumeratePhysicalDevices(g_vk.instance, &gpu_count, gpus);

    bool found = false;
    for (uint32_t i = 0; i < gpu_count && !found; ++i) {
        uint32_t qcount = 0;
        vkGetPhysicalDeviceQueueFamilyProperties(gpus[i], &qcount, nullptr);
        VkQueueFamilyProperties qprops[16]{};
        if (qcount > 16) qcount = 16;
        vkGetPhysicalDeviceQueueFamilyProperties(gpus[i], &qcount, qprops);
        for (uint32_t q = 0; q < qcount; ++q) {
            VkBool32 present = VK_FALSE;
            vkGetPhysicalDeviceSurfaceSupportKHR(gpus[i], q, g_vk.surface, &present);
            if ((qprops[q].queueFlags & VK_QUEUE_GRAPHICS_BIT) && present) {
                g_vk.phys = gpus[i];
                g_vk.queue_family = q;
                g_vk.ts_valid_bits = qprops[q].timestampValidBits;
                found = true;
                break;
            }
        }
    }
    if (!found) {
        destroy_all();
        return JNI_FALSE;
    }

    VkPhysicalDeviceProperties props{};
    vkGetPhysicalDeviceProperties(g_vk.phys, &props);
    strncpy(g_vk.device_name, props.deviceName, sizeof(g_vk.device_name) - 1);
    g_vk.api_version = props.apiVersion;
    g_vk.timestamp_period_ns = static_cast<double>(props.limits.timestampPeriod);

    float qprio = 1.0f;
    VkDeviceQueueCreateInfo qci{};
    qci.sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO;
    qci.queueFamilyIndex = g_vk.queue_family;
    qci.queueCount = 1;
    qci.pQueuePriorities = &qprio;

    const char* dev_exts[] = {VK_KHR_SWAPCHAIN_EXTENSION_NAME};
    VkDeviceCreateInfo dci{};
    dci.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO;
    dci.queueCreateInfoCount = 1;
    dci.pQueueCreateInfos = &qci;
    dci.enabledExtensionCount = 1;
    dci.ppEnabledExtensionNames = dev_exts;
    if (vkCreateDevice(g_vk.phys, &dci, nullptr, &g_vk.device) != VK_SUCCESS) {
        destroy_all();
        return JNI_FALSE;
    }
    vkGetDeviceQueue(g_vk.device, g_vk.queue_family, 0, &g_vk.queue);

    VkDescriptorSetLayoutBinding binding{};
    binding.binding = 0;
    binding.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    binding.descriptorCount = 1;
    binding.stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
    VkDescriptorSetLayoutCreateInfo dsl{};
    dsl.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
    dsl.bindingCount = 1;
    dsl.pBindings = &binding;
    if (vkCreateDescriptorSetLayout(g_vk.device, &dsl, nullptr, &g_vk.desc_layout) != VK_SUCCESS) {
        destroy_all();
        return JNI_FALSE;
    }

    VkDescriptorPoolSize pool_size{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, kMaxTextureSlots};
    VkDescriptorPoolCreateInfo dpi{};
    dpi.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
    dpi.maxSets = kMaxTextureSlots;
    dpi.poolSizeCount = 1;
    dpi.pPoolSizes = &pool_size;
    if (vkCreateDescriptorPool(g_vk.device, &dpi, nullptr, &g_vk.desc_pool) != VK_SUCCESS) {
        destroy_all();
        return JNI_FALSE;
    }

    VkSamplerCreateInfo si{};
    si.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
    si.magFilter = VK_FILTER_NEAREST;
    si.minFilter = VK_FILTER_NEAREST;
    si.addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    si.addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    si.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    if (vkCreateSampler(g_vk.device, &si, nullptr, &g_vk.sampler) != VK_SUCCESS) {
        destroy_all();
        return JNI_FALSE;
    }
    VkSamplerCreateInfo sil = si;
    sil.magFilter = VK_FILTER_LINEAR;
    sil.minFilter = VK_FILTER_LINEAR;
    if (vkCreateSampler(g_vk.device, &sil, nullptr, &g_vk.sampler_linear) != VK_SUCCESS) {
        destroy_all();
        return JNI_FALSE;
    }

    VkCommandPoolCreateInfo cpi{};
    cpi.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
    cpi.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
    cpi.queueFamilyIndex = g_vk.queue_family;
    if (vkCreateCommandPool(g_vk.device, &cpi, nullptr, &g_vk.cmd_pool) != VK_SUCCESS) {
        destroy_all();
        return JNI_FALSE;
    }

    if (g_vk.timestamp_period_ns > 0.0 && g_vk.ts_valid_bits > 0) {
        VkQueryPoolCreateInfo qpi{};
        qpi.sType = VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO;
        qpi.queryType = VK_QUERY_TYPE_TIMESTAMP;
        qpi.queryCount = kFramesInFlight * 2;
        if (vkCreateQueryPool(g_vk.device, &qpi, nullptr, &g_vk.query_pool) == VK_SUCCESS) {
            g_vk.ts_enabled = true;
            __android_log_print(
                ANDROID_LOG_INFO, kTag,
                "Vulkan GPU timestamps enabled (period=%.2f ns, validBits=%u)",
                g_vk.timestamp_period_ns, g_vk.ts_valid_bits);
        }
    }
    if (!g_vk.ts_enabled) {
        __android_log_print(ANDROID_LOG_INFO, kTag, "Vulkan GPU timestamps unavailable on this device");
    }

    const VkDeviceSize vbo_size = static_cast<VkDeviceSize>(kMaxCommands) * kVertsPerQuad * kFloatsPerVert * sizeof(float);
    for (uint32_t i = 0; i < kFramesInFlight; ++i) {
        VkCommandBufferAllocateInfo cba{};
        cba.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
        cba.commandPool = g_vk.cmd_pool;
        cba.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
        cba.commandBufferCount = 1;
        vkAllocateCommandBuffers(g_vk.device, &cba, &g_vk.cmd_bufs[i]);

        VkSemaphoreCreateInfo smi{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO, nullptr, 0};
        vkCreateSemaphore(g_vk.device, &smi, nullptr, &g_vk.img_avail[i]);
        VkFenceCreateInfo fi{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO, nullptr, VK_FENCE_CREATE_SIGNALED_BIT};
        vkCreateFence(g_vk.device, &fi, nullptr, &g_vk.in_flight[i]);

        if (!create_buffer(
                vbo_size,
                VK_BUFFER_USAGE_VERTEX_BUFFER_BIT,
                VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                &g_vk.vbo[i],
                &g_vk.vbo_mem[i])) {
            destroy_all();
            return JNI_FALSE;
        }
        vkMapMemory(g_vk.device, g_vk.vbo_mem[i], 0, vbo_size, 0, reinterpret_cast<void**>(&g_vk.vbo_mapped[i]));
    }

    g_vk.initialized = true;
    const uint8_t white[4] = {255, 255, 255, 255};
    if (!upload_texture_formatted(0, 1, 1, VK_FORMAT_R8G8B8A8_UNORM, white, 4)) {
        destroy_all();
        return JNI_FALSE;
    }
    if (!create_swapchain(static_cast<uint32_t>(width), static_cast<uint32_t>(height))) {
        destroy_all();
        return JNI_FALSE;
    }
    return JNI_TRUE;
}

JNIEXPORT void JNICALL
Java_dev_blood2d_poc_VulkanNative_nativeResize(JNIEnv* /* env */, jclass /* clazz */, jint width, jint height) {
    if (!g_vk.initialized || width <= 0 || height <= 0) return;
    create_swapchain(static_cast<uint32_t>(width), static_cast<uint32_t>(height));
}

JNIEXPORT jboolean JNICALL
Java_dev_blood2d_poc_VulkanNative_nativeUploadTexture(
    JNIEnv* env,
    jclass /* clazz */,
    jint slot,
    jint width,
    jint height,
    jbyteArray rgba_bytes,
    jboolean linear
) {
    if (!rgba_bytes || width <= 0 || height <= 0 || slot < 0) return JNI_FALSE;
    jbyte* elems = env->GetByteArrayElements(rgba_bytes, nullptr);
    if (!elems) return JNI_FALSE;
    const jsize byte_len = env->GetArrayLength(rgba_bytes);
    const bool ok = upload_texture_formatted(
        static_cast<uint32_t>(slot),
        static_cast<uint32_t>(width),
        static_cast<uint32_t>(height),
        VK_FORMAT_R8G8B8A8_UNORM,
        reinterpret_cast<const uint8_t*>(elems),
        byte_len > 0 ? static_cast<size_t>(byte_len) : 0u,
        linear == JNI_TRUE);
    env->ReleaseByteArrayElements(rgba_bytes, elems, JNI_ABORT);
    return ok ? JNI_TRUE : JNI_FALSE;
}

JNIEXPORT jboolean JNICALL
Java_dev_blood2d_poc_VulkanNative_nativeUploadCompressed(
    JNIEnv* env,
    jclass /* clazz */,
    jint slot,
    jint width,
    jint height,
    jint format_code,
    jbyteArray block_bytes,
    jboolean linear
) {
    if (!g_vk.initialized || !block_bytes || width <= 0 || height <= 0 || slot <= 0) return JNI_FALSE;
    VkFormat fmt = VK_FORMAT_UNDEFINED;
    if (format_code == 1) fmt = VK_FORMAT_ASTC_4x4_UNORM_BLOCK;
    else if (format_code == 2) fmt = VK_FORMAT_ETC2_R8G8B8A8_UNORM_BLOCK;
    else return JNI_FALSE;
    const jsize byte_len = env->GetArrayLength(block_bytes);
    if (byte_len <= 0) return JNI_FALSE;
    jbyte* elems = env->GetByteArrayElements(block_bytes, nullptr);
    if (!elems) return JNI_FALSE;
    const bool ok = upload_texture_formatted(
        static_cast<uint32_t>(slot),
        static_cast<uint32_t>(width),
        static_cast<uint32_t>(height),
        fmt,
        reinterpret_cast<const uint8_t*>(elems),
        static_cast<size_t>(byte_len),
        linear == JNI_TRUE);
    env->ReleaseByteArrayElements(block_bytes, elems, JNI_ABORT);
    return ok ? JNI_TRUE : JNI_FALSE;
}

JNIEXPORT void JNICALL
Java_dev_blood2d_poc_VulkanNative_nativeReleaseTexture(
    JNIEnv* /* env */,
    jclass /* clazz */,
    jint slot
) {
    if (!g_vk.initialized || slot <= 0 || static_cast<uint32_t>(slot) >= kMaxTextureSlots) return;
    vkDeviceWaitIdle(g_vk.device);
    destroy_texture(static_cast<uint32_t>(slot));
}

JNIEXPORT jint JNICALL
Java_dev_blood2d_poc_VulkanNative_nativeRenderBatch(
    JNIEnv* env,
    jclass /* clazz */,
    jint screen_w,
    jint screen_h,
    jfloatArray cmd_floats,
    jintArray cmd_ints,
    jint count
) {
    if (!g_vk.initialized || !g_vk.surface_ready || count < 0) return 0;
    const uint32_t fidx = g_vk.frame_index;
    const double t_acq_start = now_ms();
    vkWaitForFences(g_vk.device, 1, &g_vk.in_flight[fidx], VK_TRUE, UINT64_MAX);
    if (g_vk.ts_enabled && g_vk.ts_primed[fidx]) {
        uint64_t ts[2]{0, 0};
        const VkResult qr = vkGetQueryPoolResults(
            g_vk.device, g_vk.query_pool, fidx * 2, 2,
            sizeof(ts), ts, sizeof(uint64_t), VK_QUERY_RESULT_64_BIT);
        if (qr == VK_SUCCESS) {
            const uint64_t mask = (g_vk.ts_valid_bits >= 64)
                ? UINT64_MAX
                : ((1ULL << g_vk.ts_valid_bits) - 1ULL);
            const uint64_t delta = (ts[1] - ts[0]) & mask;
            g_vk.last_gpu_ms = (static_cast<double>(delta) * g_vk.timestamp_period_ns) / 1000000.0;
        }
    }

    uint32_t img_idx = 0;
    VkResult acq = vkAcquireNextImageKHR(g_vk.device, g_vk.swapchain, UINT64_MAX, g_vk.img_avail[fidx], VK_NULL_HANDLE, &img_idx);
    g_vk.last_acquire_ms = now_ms() - t_acq_start;
    if (acq == VK_ERROR_OUT_OF_DATE_KHR) {
        create_swapchain(static_cast<uint32_t>(screen_w), static_cast<uint32_t>(screen_h));
        return 0;
    }
    if (acq != VK_SUCCESS && acq != VK_SUBOPTIMAL_KHR) return 0;

    const double t_cpu_start = now_ms();
    vkResetFences(g_vk.device, 1, &g_vk.in_flight[fidx]);

    uint32_t n = static_cast<uint32_t>(count);
    if (n > kMaxCommands) n = kMaxCommands;
    jfloat* f = env->GetFloatArrayElements(cmd_floats, nullptr);
    jint* k = env->GetIntArrayElements(cmd_ints, nullptr);
    float* dst = g_vk.vbo_mapped[fidx];
    uint32_t out = 0;
    for (uint32_t i = 0; i < n; ++i) {
        const uint32_t kind = static_cast<uint32_t>(k[i * kIntsPerCmd + 1]);
        if (kind == 3u || kind == 4u) continue; // Control commands (CMD_CLIP_SET / CMD_CLIP_RESET) emit zero vertices.
        const uint32_t b = i * kFloatsPerCmd;
        const float x0 = f[b + 0], y0 = f[b + 1], w = f[b + 2], h = f[b + 3];
        const float u0 = f[b + 4], v0 = f[b + 5], u1 = f[b + 6], v1 = f[b + 7];
        const float r = f[b + 8], g = f[b + 9], bl = f[b + 10], a = f[b + 11];
        const float rot = f[b + 12];
        const uint32_t flags = static_cast<uint32_t>(k[i * kIntsPerCmd + 2]);
        const bool rot_cw = (flags & 1u) != 0;
        const bool flip_x = (flags & 2u) != 0;
        const bool flip_y = (flags & 4u) != 0;
        const float tx0 = flip_x ? 1.0f : 0.0f;
        const float tx1 = flip_x ? 0.0f : 1.0f;
        const float ty0 = flip_y ? 1.0f : 0.0f;
        const float ty1 = flip_y ? 0.0f : 1.0f;
        float tl_u, tl_v, tr_u, tr_v, bl_u, bl_v, br_u, br_v;
        if (rot_cw) {
            // Stored 90 degrees clockwise: source x maps to atlas -v and source y maps to atlas +u.
            const float u_top = u1 + (u0 - u1) * ty0;
            const float u_bot = u1 + (u0 - u1) * ty1;
            const float v_left = v0 + (v1 - v0) * tx0;
            const float v_right = v0 + (v1 - v0) * tx1;
            tl_u = u_top; tl_v = v_left;
            tr_u = u_top; tr_v = v_right;
            bl_u = u_bot; bl_v = v_left;
            br_u = u_bot; br_v = v_right;
        } else {
            const float u_left = u0 + (u1 - u0) * tx0;
            const float u_right = u0 + (u1 - u0) * tx1;
            const float v_top = v0 + (v1 - v0) * ty0;
            const float v_bot = v0 + (v1 - v0) * ty1;
            tl_u = u_left; tl_v = v_top;
            tr_u = u_right; tr_v = v_top;
            bl_u = u_left; bl_v = v_bot;
            br_u = u_right; br_v = v_bot;
        }
        if (rot == 0.0f) {
            const float x1 = x0 + w, y1 = y0 + h;
            put_vert(dst, out, x0, y0, tl_u, tl_v, r, g, bl, a); out += kFloatsPerVert;
            put_vert(dst, out, x1, y0, tr_u, tr_v, r, g, bl, a); out += kFloatsPerVert;
            put_vert(dst, out, x0, y1, bl_u, bl_v, r, g, bl, a); out += kFloatsPerVert;
            put_vert(dst, out, x1, y0, tr_u, tr_v, r, g, bl, a); out += kFloatsPerVert;
            put_vert(dst, out, x1, y1, br_u, br_v, r, g, bl, a); out += kFloatsPerVert;
            put_vert(dst, out, x0, y1, bl_u, bl_v, r, g, bl, a); out += kFloatsPerVert;
        } else {
            const float px = f[b + 13], py = f[b + 14];
            const float cx = x0 + w * px;
            const float cy = y0 + h * py;
            const float lx0 = -w * px, lx1 = lx0 + w;
            const float ly0 = -h * py, ly1 = ly0 + h;
            const float cs = cosf(rot), sn = sinf(rot);
            const float tlx = cx + lx0 * cs - ly0 * sn, tly = cy + lx0 * sn + ly0 * cs;
            const float trx = cx + lx1 * cs - ly0 * sn, try_ = cy + lx1 * sn + ly0 * cs;
            const float blx = cx + lx0 * cs - ly1 * sn, bly = cy + lx0 * sn + ly1 * cs;
            const float brx = cx + lx1 * cs - ly1 * sn, bry = cy + lx1 * sn + ly1 * cs;
            put_vert(dst, out, tlx, tly, tl_u, tl_v, r, g, bl, a); out += kFloatsPerVert;
            put_vert(dst, out, trx, try_, tr_u, tr_v, r, g, bl, a); out += kFloatsPerVert;
            put_vert(dst, out, blx, bly, bl_u, bl_v, r, g, bl, a); out += kFloatsPerVert;
            put_vert(dst, out, trx, try_, tr_u, tr_v, r, g, bl, a); out += kFloatsPerVert;
            put_vert(dst, out, brx, bry, br_u, br_v, r, g, bl, a); out += kFloatsPerVert;
            put_vert(dst, out, blx, bly, bl_u, bl_v, r, g, bl, a); out += kFloatsPerVert;
        }
    }

    VkCommandBuffer cb = g_vk.cmd_bufs[fidx];
    vkResetCommandBuffer(cb, 0);
    VkCommandBufferBeginInfo bi{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO, nullptr, 0, nullptr};
    vkBeginCommandBuffer(cb, &bi);

    if (g_vk.ts_enabled) {
        vkCmdResetQueryPool(cb, g_vk.query_pool, fidx * 2, 2);
        vkCmdWriteTimestamp(cb, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, g_vk.query_pool, fidx * 2);
    }

    VkClearValue clear{};
    clear.color = {{0.059f, 0.067f, 0.082f, 1.0f}};
    VkRenderPassBeginInfo rbi{};
    rbi.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
    rbi.renderPass = g_vk.render_pass;
    rbi.framebuffer = g_vk.framebuffers[img_idx];
    rbi.renderArea = {{0, 0}, g_vk.swap_extent};
    rbi.clearValueCount = 1;
    rbi.pClearValues = &clear;
    vkCmdBeginRenderPass(cb, &rbi, VK_SUBPASS_CONTENTS_INLINE);

    int32_t draw_calls = 0;
    if (n > 0) {
        vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, g_vk.pipeline);
        VkDeviceSize offset = 0;
        vkCmdBindVertexBuffers(cb, 0, 1, &g_vk.vbo[fidx], &offset);
        VkRect2D full_sc{{0, 0}, g_vk.swap_extent};
        vkCmdSetScissor(cb, 0, 1, &full_sc);

        uint32_t run_start = 0;
        uint32_t vert_cursor = 0;
        while (run_start < n) {
            const uint32_t kind = static_cast<uint32_t>(k[run_start * kIntsPerCmd + 1]);
            if (kind == 3u) {
                const uint32_t b = run_start * kFloatsPerCmd;
                int32_t sx = static_cast<int32_t>(f[b + 0]);
                int32_t sy = static_cast<int32_t>(f[b + 1]);
                int32_t sw = static_cast<int32_t>(f[b + 2]);
                int32_t sh = static_cast<int32_t>(f[b + 3]);
                const int32_t max_w = static_cast<int32_t>(g_vk.swap_extent.width);
                const int32_t max_h = static_cast<int32_t>(g_vk.swap_extent.height);
                if (sx < 0) { sw += sx; sx = 0; }
                if (sy < 0) { sh += sy; sy = 0; }
                if (sx > max_w) sx = max_w;
                if (sy > max_h) sy = max_h;
                if (sw < 0) sw = 0;
                if (sh < 0) sh = 0;
                if (sx + sw > max_w) sw = max_w - sx;
                if (sy + sh > max_h) sh = max_h - sy;
                VkRect2D sc{{sx, sy}, {static_cast<uint32_t>(sw), static_cast<uint32_t>(sh)}};
                vkCmdSetScissor(cb, 0, 1, &sc);
                run_start += 1;
                continue;
            }
            if (kind == 4u) {
                vkCmdSetScissor(cb, 0, 1, &full_sc);
                run_start += 1;
                continue;
            }
            const uint32_t raw_slot = static_cast<uint32_t>(k[run_start * kIntsPerCmd + 0]);
            const bool is_sdf = (kind == 2u);
            const bool is_custom = (kind >= 16u);
            uint32_t run_end = run_start + 1;
            while (run_end < n
                   && static_cast<uint32_t>(k[run_end * kIntsPerCmd + 1]) != 3u
                   && static_cast<uint32_t>(k[run_end * kIntsPerCmd + 1]) != 4u
                   && static_cast<uint32_t>(k[run_end * kIntsPerCmd + 0]) == raw_slot
                   && static_cast<uint32_t>(k[run_end * kIntsPerCmd + 1]) == kind) {
                run_end += 1;
            }
            const bool use_custom = is_custom && g_vk.custom_pipeline != VK_NULL_HANDLE;
            vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, use_custom ? g_vk.custom_pipeline : g_vk.pipeline);
            const float pc[4] = {
                static_cast<float>(screen_w),
                static_cast<float>(screen_h),
                use_custom ? static_cast<float>(kind - 16u) : (is_sdf ? 1.0f : 0.0f),
                0.0f,
            };
            vkCmdPushConstants(
                cb, g_vk.pipeline_layout,
                VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
                0, sizeof(pc), pc);
            const uint32_t slot = (raw_slot < kMaxTextureSlots && g_vk.textures[raw_slot].valid) ? raw_slot : 0;
            vkCmdBindDescriptorSets(
                cb, VK_PIPELINE_BIND_POINT_GRAPHICS, g_vk.pipeline_layout,
                0, 1, &g_vk.textures[slot].desc_set, 0, nullptr);
            const uint32_t vert_count = (run_end - run_start) * kVertsPerQuad;
            vkCmdDraw(cb, vert_count, 1, vert_cursor, 0);
            vert_cursor += vert_count;
            draw_calls += 1;
            run_start = run_end;
        }
    }

    env->ReleaseFloatArrayElements(cmd_floats, f, JNI_ABORT);
    env->ReleaseIntArrayElements(cmd_ints, k, JNI_ABORT);

    vkCmdEndRenderPass(cb);
    if (g_vk.ts_enabled) {
        vkCmdWriteTimestamp(cb, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, g_vk.query_pool, fidx * 2 + 1);
        g_vk.ts_primed[fidx] = true;
    }
    vkEndCommandBuffer(cb);

    VkPipelineStageFlags wait_stage = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
    VkSubmitInfo si{};
    si.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
    si.waitSemaphoreCount = 1;
    si.pWaitSemaphores = &g_vk.img_avail[fidx];
    si.pWaitDstStageMask = &wait_stage;
    si.commandBufferCount = 1;
    si.pCommandBuffers = &cb;
    si.signalSemaphoreCount = 1;
    si.pSignalSemaphores = &g_vk.present_done[img_idx];
    vkQueueSubmit(g_vk.queue, 1, &si, g_vk.in_flight[fidx]);
    g_vk.last_record_submit_ms = now_ms() - t_cpu_start;

    VkPresentInfoKHR pi{};
    pi.sType = VK_STRUCTURE_TYPE_PRESENT_INFO_KHR;
    pi.waitSemaphoreCount = 1;
    pi.pWaitSemaphores = &g_vk.present_done[img_idx];
    pi.swapchainCount = 1;
    pi.pSwapchains = &g_vk.swapchain;
    pi.pImageIndices = &img_idx;
    VkResult pres = vkQueuePresentKHR(g_vk.queue, &pi);
    if (pres == VK_ERROR_OUT_OF_DATE_KHR || pres == VK_SUBOPTIMAL_KHR) {
        create_swapchain(static_cast<uint32_t>(screen_w), static_cast<uint32_t>(screen_h));
    }

    g_vk.frame_index = (fidx + 1) % kFramesInFlight;
    g_vk.last_draw_calls = draw_calls;
    return draw_calls;
}

JNIEXPORT jdouble JNICALL
Java_dev_blood2d_poc_VulkanNative_nativeLastAcquireMs(JNIEnv* /* env */, jclass /* clazz */) {
    return g_vk.last_acquire_ms;
}

JNIEXPORT jdouble JNICALL
Java_dev_blood2d_poc_VulkanNative_nativeLastRecordSubmitMs(JNIEnv* /* env */, jclass /* clazz */) {
    return g_vk.last_record_submit_ms;
}

JNIEXPORT jdouble JNICALL
Java_dev_blood2d_poc_VulkanNative_nativeLastGpuMs(JNIEnv* /* env */, jclass /* clazz */) {
    return g_vk.last_gpu_ms;
}

JNIEXPORT void JNICALL
Java_dev_blood2d_poc_VulkanNative_nativeDestroy(JNIEnv* /* env */, jclass /* clazz */) {
    destroy_all();
}

} // extern "C"
