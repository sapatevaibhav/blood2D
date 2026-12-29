package dev.blood2d.poc

/**
 * Reusable zero-allocation telemetry snapshot matching Blood's `blood2d_core_FrameSnapshot`.
 */
class FrameState {
    val floats = FloatArray(12)
    val ints = IntArray(12)

    val x: Float get() = floats[0]
    val y: Float get() = floats[1]
    val size: Float get() = floats[2]
    val vx: Float get() = floats[3]
    val r: Float get() = floats[4]
    val g: Float get() = floats[5]
    val b: Float get() = floats[6]
    val width: Float get() = floats[7]
    val height: Float get() = floats[8]
    val masterVolume: Float get() = floats[9]
    val musicVolume: Float get() = floats[10]
    val sfxVolume: Float get() = floats[11]

    val paused: Boolean get() = ints[0] != 0
    val initialized: Boolean get() = ints[1] != 0
    val touchCount: Int get() = ints[2]
    val bounceCount: Int get() = ints[3]
    val tickCount: Int get() = ints[4]
    val drawCount: Int get() = ints[5]
    val scene: Int get() = ints[6]
    val sfxMask: Int get() = ints[7]
    val musicSlot: Int get() = ints[8]
    val musicCmd: Int get() = ints[9]
    val musicLoop: Boolean get() = ints[10] != 0
    val muted: Boolean get() = ints[11] != 0
}

/**
 * Decoded Aseprite sprite sheet returned directly by Blood.
 */
data class DecodedAseprite(
    val stripWidth: Int,
    val frameWidth: Int,
    val height: Int,
    val frameCount: Int,
    val frameDurationMs: Int,
    val loopMode: Int,
    val rgba: ByteArray,
)

/**
 * Pre-allocated batch of Blood `blood2d_graphics_DrawCmd` entries fetched in one JNI call.
 */
class DrawBatch(val maxCommands: Int = MAX_COMMANDS) {
    val floats = FloatArray(maxCommands * FLOATS_PER_CMD)
    val ints = IntArray(maxCommands * INTS_PER_CMD)
    var count: Int = 0

    companion object {
        const val MAX_COMMANDS: Int = 2048
        const val FLOATS_PER_CMD: Int = 15
        const val INTS_PER_CMD: Int = 3

        // UV orientation bits matching `blood2d.graphics.UV_FLAG_*`.
        const val UV_FLAG_ROTATED_CW: Int = 1
        const val UV_FLAG_FLIP_X: Int = 2
        const val UV_FLAG_FLIP_Y: Int = 4
    }
}

object BloodBridge {
    const val EXPECTED_ABI_VERSION: Int = 12
    const val SAVE_MAX_BYTES: Int = 396

    init {
        System.loadLibrary("blood_game")
        System.loadLibrary("blood2d_jni")
    }

    @JvmStatic external fun nativeThreadEnter(): Int
    @JvmStatic external fun nativeThreadLeave()
    @JvmStatic external fun nativeAbiVersion(): Int
    @JvmStatic external fun nativeInit(width: Int, height: Int): Int
    @JvmStatic external fun nativeUpdate(deltaSeconds: Float)
    @JvmStatic external fun nativeTouch(action: Int, pointerId: Int, x: Float, y: Float)
    @JvmStatic external fun nativeSetSafeInsets(left: Float, top: Float, right: Float, bottom: Float)
    @JvmStatic external fun nativeSetStressCount(count: Int)
    @JvmStatic external fun nativeRegisterAsset(
        slot: Int,
        pathBytes: ByteArray,
        width: Int,
        height: Int,
        frameCount: Int,
        frameDurationMs: Int,
        loopMode: Int,
        u0: Float,
        v0: Float,
        u1: Float,
        v1: Float,
    ): Int
    @JvmStatic external fun nativeRegisterFrame(
        slot: Int,
        pathBytes: ByteArray,
        width: Int,
        height: Int,
        frameCount: Int,
        frameDurationMs: Int,
        loopMode: Int,
        frameIndex: Int,
        u0: Float,
        v0: Float,
        u1: Float,
        v1: Float,
        trimX: Float,
        trimY: Float,
        trimW: Float,
        trimH: Float,
        frameFlags: Int,
    ): Int
    @JvmStatic external fun nativeRegisterFont(
        pathBytes: ByteArray,
        cols: Int,
        rows: Int,
        firstChar: Int,
        charCount: Int,
        cellW: Float,
        cellH: Float,
        lineGap: Float,
        isSdf: Int,
        advances: ShortArray,
        offsets: ShortArray,
    ): Int
    @JvmStatic external fun nativeRegisterTag(
        pathBytes: ByteArray,
        tagBytes: ByteArray,
        fromFrame: Int,
        toFrame: Int,
        direction: Int,
    ): Int
    @JvmStatic external fun nativeSaveLoad(data: ByteArray): Int
    @JvmStatic external fun nativeSaveExport(out: ByteArray): Int
    @JvmStatic external fun nativeDecodeAseprite(aseBytes: ByteArray, outMeta: IntArray): ByteArray?
    @JvmStatic external fun nativeSnapshot(outFloats: FloatArray, outInts: IntArray)
    @JvmStatic external fun nativeRenderCommands(outFloats: FloatArray, outInts: IntArray): Int
    @JvmStatic external fun nativePause()
    @JvmStatic external fun nativeResume()
    @JvmStatic external fun nativeShutdown()

    fun registerAsset(
        path: String,
        slot: Int,
        width: Int,
        height: Int,
        frameCount: Int = 1,
        frameDurationMs: Int = 0,
        loopMode: Int = 0,
        u0: Float = 0f,
        v0: Float = 0f,
        u1: Float = 1f,
        v1: Float = 1f,
    ): Int {
        return nativeRegisterAsset(
            slot,
            path.toByteArray(Charsets.UTF_8),
            width,
            height,
            frameCount,
            frameDurationMs,
            loopMode,
            u0,
            v0,
            u1,
            v1,
        )
    }

    fun registerFrame(
        path: String,
        slot: Int,
        width: Int,
        height: Int,
        frameCount: Int,
        frameDurationMs: Int,
        loopMode: Int,
        frameIndex: Int,
        u0: Float,
        v0: Float,
        u1: Float,
        v1: Float,
        trimX: Float,
        trimY: Float,
        trimW: Float,
        trimH: Float,
        frameFlags: Int,
    ): Int {
        return nativeRegisterFrame(
            slot,
            path.toByteArray(Charsets.UTF_8),
            width,
            height,
            frameCount,
            frameDurationMs,
            loopMode,
            frameIndex,
            u0,
            v0,
            u1,
            v1,
            trimX,
            trimY,
            trimW,
            trimH,
            frameFlags,
        )
    }

    fun registerFont(
        path: String,
        cols: Int,
        rows: Int,
        firstChar: Int,
        charCount: Int,
        cellW: Float,
        cellH: Float,
        lineGap: Float,
        isSdf: Int,
        advances: ShortArray,
        offsets: ShortArray,
    ): Int {
        return nativeRegisterFont(
            path.toByteArray(Charsets.UTF_8),
            cols,
            rows,
            firstChar,
            charCount,
            cellW,
            cellH,
            lineGap,
            isSdf,
            advances,
            offsets,
        )
    }

    fun registerTag(path: String, tagName: String, fromFrame: Int, toFrame: Int, direction: Int): Int {
        return nativeRegisterTag(
            path.toByteArray(Charsets.UTF_8),
            tagName.toByteArray(Charsets.UTF_8),
            fromFrame,
            toFrame,
            direction,
        )
    }

    fun decodeAseprite(aseBytes: ByteArray): DecodedAseprite? {
        val meta = IntArray(5)
        val rgba = nativeDecodeAseprite(aseBytes, meta) ?: return null
        val stripW = meta[0]
        val frames = meta[2]
        return DecodedAseprite(
            stripWidth = stripW,
            frameWidth = if (frames > 0) stripW / frames else stripW,
            height = meta[1],
            frameCount = frames,
            frameDurationMs = meta[3],
            loopMode = meta[4],
            rgba = rgba,
        )
    }

    fun readSnapshot(out: FrameState) {
        nativeSnapshot(out.floats, out.ints)
    }

    fun readDrawBatch(out: DrawBatch): Int {
        val n = nativeRenderCommands(out.floats, out.ints)
        out.count = n
        return n
    }
}
