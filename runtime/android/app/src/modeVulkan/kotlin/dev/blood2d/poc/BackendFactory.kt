package dev.blood2d.poc

object BackendFactory {
    fun selectMode(intentOverride: String?): Boolean = true // Vulkan-only build

    fun create(useVulkan: Boolean): RendererBackend = VulkanRenderer()
}
