package dev.blood2d.poc

import android.graphics.Bitmap
import android.view.Surface

/**
 * Swappable GPU renderer contract.
 *
 * Keeps MainActivity decoupled from concrete Vulkan / GLES 3.0 classes so build-time
 * selection via `info.json` (`"renderer": "vulkan" | "gles3" | "auto"`) compiles only
 * the enabled backend(s).
 */
interface RendererBackend {
    val backendName: String
    val lastDrawCalls: Int
    val lastAcquireMs: Double get() = 0.0
    val lastCpuRecordMs: Double get() = 0.0
    val lastGpuMs: Double get() = 0.0

    fun attachSurface(surface: Surface, width: Int, height: Int): Boolean = true
    fun onSurfaceCreated()
    fun onSurfaceChanged(width: Int, height: Int)
    fun uploadTexture(slot: Int, bitmap: Bitmap)
    fun uploadRgba(slot: Int, width: Int, height: Int, rgba: ByteArray, linear: Boolean = false): Boolean
    /** Uploads pre-compressed ASTC 4x4 or ETC2 RGBA8 block payload; returns false if unsupported. */
    fun uploadCompressed(
        slot: Int,
        width: Int,
        height: Int,
        format: String,
        blocks: ByteArray,
        linear: Boolean = false,
    ): Boolean = false
    /** Releases a previously uploaded texture slot (used by multi-page streaming). */
    fun releaseTexture(slot: Int) = Unit
    /** Optionally sets a custom GLSL fragment shader source for `CMD_CUSTOM_BASE..+3` runs (GLES3). */
    fun setCustomFragmentShader(source: String): Boolean = false
    fun renderBatch(screenWidth: Int, screenHeight: Int, batch: DrawBatch)
    fun onSurfaceLost()
}
