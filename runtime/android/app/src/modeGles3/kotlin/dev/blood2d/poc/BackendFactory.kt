package dev.blood2d.poc

object BackendFactory {
    fun selectMode(intentOverride: String?): Boolean = false // GLES 3.0-only build

    fun create(useVulkan: Boolean): RendererBackend = Gles3Renderer()
}
