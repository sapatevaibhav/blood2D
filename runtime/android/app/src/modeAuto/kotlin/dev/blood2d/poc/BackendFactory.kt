package dev.blood2d.poc

object BackendFactory {
    fun selectMode(intentOverride: String?): Boolean {
        return !intentOverride.equals("gles3", ignoreCase = true)
    }

    fun create(useVulkan: Boolean): RendererBackend {
        return if (useVulkan) VulkanRenderer() else Gles3Renderer()
    }
}
