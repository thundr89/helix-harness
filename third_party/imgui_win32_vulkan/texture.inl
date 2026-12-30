// Included from imgui_window.cpp to keep device and queue ownership in the platform layer.
namespace imgui_window {
namespace {
struct Image final : Texture {
    VkImage image{};
    VkDeviceMemory memory{};
    VkImageView view{};
    VkSampler sampler{};
    VkDescriptorSet descriptor{};
    ~Image() override {
        if (descriptor) {
            vkQueueWaitIdle(g_Queue);
            ImGui_ImplVulkan_RemoveTexture(descriptor);
        }
        vkDestroySampler(g_Device, sampler, nullptr);
        vkDestroyImageView(g_Device, view, nullptr);
        vkDestroyImage(g_Device, image, nullptr);
        vkFreeMemory(g_Device, memory, nullptr);
    }
};
struct Upload {
    VkBuffer buffer{};
    VkDeviceMemory memory{};
    VkCommandPool pool{};
    ~Upload() {
        vkDestroyCommandPool(g_Device, pool, nullptr);
        vkDestroyBuffer(g_Device, buffer, nullptr);
        vkFreeMemory(g_Device, memory, nullptr);
    }
};
bool allocate(const VkMemoryRequirements &req, VkMemoryPropertyFlags flags, VkDeviceMemory &out) {
    VkPhysicalDeviceMemoryProperties props{};
    vkGetPhysicalDeviceMemoryProperties(g_PhysicalDevice, &props);
    for (uint32_t i = 0; i < props.memoryTypeCount; ++i) {
        if ((req.memoryTypeBits & (1u << i)) && (props.memoryTypes[i].propertyFlags & flags) == flags) {
            VkMemoryAllocateInfo a{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
            a.allocationSize = req.size;
            a.memoryTypeIndex = i;
            return vkAllocateMemory(g_Device, &a, nullptr, &out) == VK_SUCCESS;
        }
    }
    return false;
}
} // namespace
std::unique_ptr<Texture> upload_rgba(const void *pixels, uint32_t width, uint32_t height) {
    if (!pixels || !width || !height || width > 4096 || height > 4096)
        return {};
    auto dst = std::make_unique<Image>();
    Upload src;
    VkBufferCreateInfo b{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
    b.size = width * height * 4;
    b.usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT;
    if (vkCreateBuffer(g_Device, &b, nullptr, &src.buffer))
        return {};
    VkMemoryRequirements req{};
    vkGetBufferMemoryRequirements(g_Device, src.buffer, &req);
    if (!allocate(req, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                  src.memory) ||
        vkBindBufferMemory(g_Device, src.buffer, src.memory, 0))
        return {};
    void *data = nullptr;
    if (vkMapMemory(g_Device, src.memory, 0, b.size, 0, &data))
        return {};
    memcpy(data, pixels, b.size);
    vkUnmapMemory(g_Device, src.memory);

    VkImageCreateInfo image{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
    image.imageType = VK_IMAGE_TYPE_2D;
    image.format = VK_FORMAT_R8G8B8A8_UNORM;
    image.extent = {width, height, 1};
    image.mipLevels = image.arrayLayers = 1;
    image.samples = VK_SAMPLE_COUNT_1_BIT;
    image.tiling = VK_IMAGE_TILING_OPTIMAL;
    image.usage = VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
    if (vkCreateImage(g_Device, &image, nullptr, &dst->image))
        return {};
    vkGetImageMemoryRequirements(g_Device, dst->image, &req);
    if (!allocate(req, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, dst->memory) ||
        vkBindImageMemory(g_Device, dst->image, dst->memory, 0))
        return {};

    VkCommandPoolCreateInfo pool{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
    pool.queueFamilyIndex = g_QueueFamily;
    if (vkCreateCommandPool(g_Device, &pool, nullptr, &src.pool))
        return {};
    VkCommandBufferAllocateInfo alloc{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
    alloc.commandPool = src.pool;
    alloc.commandBufferCount = 1;
    VkCommandBuffer cmd{};
    if (vkAllocateCommandBuffers(g_Device, &alloc, &cmd))
        return {};
    VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    begin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    if (vkBeginCommandBuffer(cmd, &begin))
        return {};
    VkImageMemoryBarrier barrier{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
    barrier.srcQueueFamilyIndex = barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    barrier.image = dst->image;
    barrier.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    barrier.newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    barrier.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0,
                         nullptr, 0, nullptr, 1, &barrier);
    VkBufferImageCopy copy{};
    copy.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    copy.imageExtent = image.extent;
    vkCmdCopyBufferToImage(cmd, src.buffer, dst->image, barrier.newLayout, 1, &copy);
    barrier.oldLayout = barrier.newLayout;
    barrier.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    barrier.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    barrier.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
    vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, 0, 0,
                         nullptr, 0, nullptr, 1, &barrier);
    if (vkEndCommandBuffer(cmd))
        return {};
    VkSubmitInfo submit{VK_STRUCTURE_TYPE_SUBMIT_INFO};
    submit.commandBufferCount = 1;
    submit.pCommandBuffers = &cmd;
    if (vkQueueSubmit(g_Queue, 1, &submit, VK_NULL_HANDLE) || vkQueueWaitIdle(g_Queue))
        return {};

    VkImageViewCreateInfo v{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
    v.image = dst->image;
    v.viewType = VK_IMAGE_VIEW_TYPE_2D;
    v.format = image.format;
    v.subresourceRange = barrier.subresourceRange;
    if (vkCreateImageView(g_Device, &v, nullptr, &dst->view))
        return {};
    VkSamplerCreateInfo s{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
    s.magFilter = s.minFilter = VK_FILTER_LINEAR;
    s.addressModeU = s.addressModeV = s.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    if (vkCreateSampler(g_Device, &s, nullptr, &dst->sampler))
        return {};
    dst->descriptor = ImGui_ImplVulkan_AddTexture(dst->sampler, dst->view, barrier.newLayout);
    if (!dst->descriptor)
        return {};
    dst->id = (uint64_t)dst->descriptor;
    return dst;
}
} // namespace imgui_window
