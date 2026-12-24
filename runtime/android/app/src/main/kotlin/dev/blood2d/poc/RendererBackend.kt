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
    fun renderBatch(screenWidth: Int, screenHeight: Int, batch: DrawBatch)
    fun onSurfaceLost()
}
