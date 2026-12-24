package dev.blood2d.poc

import android.graphics.Bitmap
import android.view.Surface
import java.nio.ByteBuffer

object VulkanNative {
    @JvmStatic external fun nativeInit(surface: Surface, width: Int, height: Int): Boolean
    @JvmStatic external fun nativeResize(width: Int, height: Int)
    @JvmStatic external fun nativeUploadTexture(
        slot: Int,
        width: Int,
        height: Int,
        rgbaBytes: ByteArray,
        linear: Boolean,
    ): Boolean
    @JvmStatic external fun nativeRenderBatch(
        screenWidth: Int,
        screenHeight: Int,
        cmdFloats: FloatArray,
        cmdInts: IntArray,
        count: Int,
    ): Int
    @JvmStatic external fun nativeLastAcquireMs(): Double
    @JvmStatic external fun nativeLastRecordSubmitMs(): Double
    @JvmStatic external fun nativeLastGpuMs(): Double
    @JvmStatic external fun nativeDestroy()
}

/**
 * Vulkan 1.1+ backend implementing [RendererBackend] using a C++ NDK Vulkan swapchain
 * and SPIR-V shaders compiled with glslc.
 */
class VulkanRenderer : RendererBackend {
    override val backendName: String = "Vulkan 1.1"
    override var lastDrawCalls: Int = 0
        private set
    override var lastAcquireMs: Double = 0.0
        private set
    override var lastCpuRecordMs: Double = 0.0
        private set
    override var lastGpuMs: Double = 0.0
        private set

    override fun attachSurface(surface: Surface, width: Int, height: Int): Boolean {
        return VulkanNative.nativeInit(surface, width, height)
    }

    override fun onSurfaceCreated() = Unit

    override fun onSurfaceChanged(width: Int, height: Int) {
        VulkanNative.nativeResize(width, height)
    }

    override fun uploadTexture(slot: Int, bitmap: Bitmap) {
        val buf = ByteBuffer.allocateDirect(bitmap.byteCount)
        bitmap.copyPixelsToBuffer(buf)
        val bytes = ByteArray(bitmap.byteCount)
        buf.rewind()
        buf.get(bytes)
        VulkanNative.nativeUploadTexture(slot, bitmap.width, bitmap.height, bytes, false)
    }

    override fun uploadRgba(slot: Int, width: Int, height: Int, rgba: ByteArray, linear: Boolean): Boolean {
        return VulkanNative.nativeUploadTexture(slot, width, height, rgba, linear)
    }

    override fun renderBatch(screenWidth: Int, screenHeight: Int, batch: DrawBatch) {
        lastDrawCalls = VulkanNative.nativeRenderBatch(
            screenWidth,
            screenHeight,
            batch.floats,
            batch.ints,
            batch.count,
        )
        lastAcquireMs = VulkanNative.nativeLastAcquireMs()
        lastCpuRecordMs = VulkanNative.nativeLastRecordSubmitMs()
        lastGpuMs = VulkanNative.nativeLastGpuMs()
    }

    override fun onSurfaceLost() {
        VulkanNative.nativeDestroy()
        lastDrawCalls = 0
    }
}
