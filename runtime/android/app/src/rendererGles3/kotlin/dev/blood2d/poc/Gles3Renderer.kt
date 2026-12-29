package dev.blood2d.poc

import android.graphics.Bitmap
import android.opengl.GLES30
import android.opengl.GLUtils
import android.util.Log
import java.nio.ByteBuffer
import java.nio.ByteOrder
import java.nio.FloatBuffer
import kotlin.math.cos
import kotlin.math.sin

/**
 * Batched OpenGL ES 3.0 sprite and quad renderer.
 *
 * Uses a 1x1 white fallback texture for solid quads (slot 0), alpha blending,
 * nearest-neighbor sampling for crisp pixel art, and one draw call per contiguous
 * texture run inside Blood's [DrawBatch].
 */
class Gles3Renderer(maxCommands: Int = DrawBatch.MAX_COMMANDS) : RendererBackend {
    override val backendName: String = "GLES 3.0"
    override var lastDrawCalls: Int = 0
        private set

    private var program: Int = 0
    private var customProgram: Int = 0
    private var customLocScreen: Int = -1
    private var customLocTex: Int = -1
    private var customLocMode: Int = -1
    private var vao: Int = 0
    private var vbo: Int = 0
    private var locScreen: Int = -1
    private var locTex: Int = -1
    private var locMode: Int = -1
    private var whiteTex: Int = 0
    private val textures = HashMap<Int, Int>()

    private val vertexData = FloatArray(maxCommands * VERTS_PER_QUAD * FLOATS_PER_VERT)
    private val vertexBuffer: FloatBuffer = ByteBuffer
        .allocateDirect(vertexData.size * 4)
        .order(ByteOrder.nativeOrder())
        .asFloatBuffer()

    override fun onSurfaceCreated() {
        val vert = compileShader(GLES30.GL_VERTEX_SHADER, VERTEX_SHADER)
        val frag = compileShader(GLES30.GL_FRAGMENT_SHADER, FRAGMENT_SHADER)
        program = linkProgram(vert, frag)
        GLES30.glDeleteShader(vert)
        GLES30.glDeleteShader(frag)

        locScreen = GLES30.glGetUniformLocation(program, "uScreen")
        locTex = GLES30.glGetUniformLocation(program, "uTex")
        locMode = GLES30.glGetUniformLocation(program, "uMode")

        val vaos = IntArray(1)
        val vbos = IntArray(1)
        GLES30.glGenVertexArrays(1, vaos, 0)
        GLES30.glGenBuffers(1, vbos, 0)
        vao = vaos[0]
        vbo = vbos[0]

        val stride = FLOATS_PER_VERT * 4
        GLES30.glBindVertexArray(vao)
        GLES30.glBindBuffer(GLES30.GL_ARRAY_BUFFER, vbo)
        GLES30.glBufferData(
            GLES30.GL_ARRAY_BUFFER,
            vertexData.size * 4,
            null,
            GLES30.GL_DYNAMIC_DRAW,
        )
        // aPos (vec2)
        GLES30.glEnableVertexAttribArray(0)
        GLES30.glVertexAttribPointer(0, 2, GLES30.GL_FLOAT, false, stride, 0)
        // aUv (vec2)
        GLES30.glEnableVertexAttribArray(1)
        GLES30.glVertexAttribPointer(1, 2, GLES30.GL_FLOAT, false, stride, 2 * 4)
        // aColor (vec4)
        GLES30.glEnableVertexAttribArray(2)
        GLES30.glVertexAttribPointer(2, 4, GLES30.GL_FLOAT, false, stride, 4 * 4)
        GLES30.glBindVertexArray(0)
        GLES30.glBindBuffer(GLES30.GL_ARRAY_BUFFER, 0)

        whiteTex = createWhiteTexture()
        textures.clear()
        textures[0] = whiteTex

        GLES30.glEnable(GLES30.GL_BLEND)
        GLES30.glBlendFunc(GLES30.GL_SRC_ALPHA, GLES30.GL_ONE_MINUS_SRC_ALPHA)
        GLES30.glClearColor(0.059f, 0.067f, 0.082f, 1.0f) // #0F1115

        Log.i(
            TAG,
            "Surface created: vendor=${GLES30.glGetString(GLES30.GL_VENDOR)} " +
                "renderer=${GLES30.glGetString(GLES30.GL_RENDERER)} " +
                "version=${GLES30.glGetString(GLES30.GL_VERSION)}"
        )
    }

    override fun onSurfaceChanged(width: Int, height: Int) {
        GLES30.glViewport(0, 0, width, height)
    }

    override fun uploadTexture(slot: Int, bitmap: Bitmap) {
        val ids = IntArray(1)
        GLES30.glGenTextures(1, ids, 0)
        val texId = ids[0]
        GLES30.glBindTexture(GLES30.GL_TEXTURE_2D, texId)
        GLES30.glTexParameteri(GLES30.GL_TEXTURE_2D, GLES30.GL_TEXTURE_MIN_FILTER, GLES30.GL_NEAREST)
        GLES30.glTexParameteri(GLES30.GL_TEXTURE_2D, GLES30.GL_TEXTURE_MAG_FILTER, GLES30.GL_NEAREST)
        GLES30.glTexParameteri(GLES30.GL_TEXTURE_2D, GLES30.GL_TEXTURE_WRAP_S, GLES30.GL_CLAMP_TO_EDGE)
        GLES30.glTexParameteri(GLES30.GL_TEXTURE_2D, GLES30.GL_TEXTURE_WRAP_T, GLES30.GL_CLAMP_TO_EDGE)
        GLUtils.texImage2D(GLES30.GL_TEXTURE_2D, 0, bitmap, 0)
        GLES30.glBindTexture(GLES30.GL_TEXTURE_2D, 0)
        textures[slot] = texId
        Log.i(TAG, "Uploaded texture slot=$slot size=${bitmap.width}x${bitmap.height} glId=$texId")
    }

    override fun uploadRgba(slot: Int, width: Int, height: Int, rgba: ByteArray, linear: Boolean): Boolean {
        val ids = IntArray(1)
        GLES30.glGenTextures(1, ids, 0)
        val texId = ids[0]
        val buf = ByteBuffer.allocateDirect(rgba.size).order(ByteOrder.nativeOrder()).apply {
            put(rgba)
            position(0)
        }
        val filter = if (linear) GLES30.GL_LINEAR else GLES30.GL_NEAREST
        GLES30.glBindTexture(GLES30.GL_TEXTURE_2D, texId)
        GLES30.glTexParameteri(GLES30.GL_TEXTURE_2D, GLES30.GL_TEXTURE_MIN_FILTER, filter)
        GLES30.glTexParameteri(GLES30.GL_TEXTURE_2D, GLES30.GL_TEXTURE_MAG_FILTER, filter)
        GLES30.glTexParameteri(GLES30.GL_TEXTURE_2D, GLES30.GL_TEXTURE_WRAP_S, GLES30.GL_CLAMP_TO_EDGE)
        GLES30.glTexParameteri(GLES30.GL_TEXTURE_2D, GLES30.GL_TEXTURE_WRAP_T, GLES30.GL_CLAMP_TO_EDGE)
        GLES30.glTexImage2D(
            GLES30.GL_TEXTURE_2D,
            0,
            GLES30.GL_RGBA,
            width,
            height,
            0,
            GLES30.GL_RGBA,
            GLES30.GL_UNSIGNED_BYTE,
            buf,
        )
        GLES30.glBindTexture(GLES30.GL_TEXTURE_2D, 0)
        textures[slot] = texId
        Log.i(TAG, "Uploaded RGBA texture slot=$slot size=${width}x${height} glId=$texId")
        return true
    }

    override fun uploadCompressed(
        slot: Int,
        width: Int,
        height: Int,
        format: String,
        blocks: ByteArray,
        linear: Boolean,
    ): Boolean {
        val glFormat = when (format.lowercase()) {
            "etc2_rgba8", "etc2" -> 0x9278 // GL_COMPRESSED_RGBA8_ETC2_EAC (core ES 3.0)
            "astc_4x4", "astc" -> {
                val exts = GLES30.glGetString(GLES30.GL_EXTENSIONS) ?: ""
                if (!exts.contains("GL_KHR_texture_compression_astc_ldr")) {
                    Log.w(TAG, "ASTC 4x4 not supported on this GLES3 driver")
                    return false
                }
                0x93B0 // GL_COMPRESSED_RGBA_ASTC_4x4_KHR
            }
            else -> return false
        }
        val ids = IntArray(1)
        GLES30.glGenTextures(1, ids, 0)
        val texId = ids[0]
        val buf = ByteBuffer.allocateDirect(blocks.size).order(ByteOrder.nativeOrder()).apply {
            put(blocks)
            position(0)
        }
        val filter = if (linear) GLES30.GL_LINEAR else GLES30.GL_NEAREST
        GLES30.glBindTexture(GLES30.GL_TEXTURE_2D, texId)
        GLES30.glTexParameteri(GLES30.GL_TEXTURE_2D, GLES30.GL_TEXTURE_MIN_FILTER, filter)
        GLES30.glTexParameteri(GLES30.GL_TEXTURE_2D, GLES30.GL_TEXTURE_MAG_FILTER, filter)
        GLES30.glTexParameteri(GLES30.GL_TEXTURE_2D, GLES30.GL_TEXTURE_WRAP_S, GLES30.GL_CLAMP_TO_EDGE)
        GLES30.glTexParameteri(GLES30.GL_TEXTURE_2D, GLES30.GL_TEXTURE_WRAP_T, GLES30.GL_CLAMP_TO_EDGE)
        GLES30.glCompressedTexImage2D(GLES30.GL_TEXTURE_2D, 0, glFormat, width, height, 0, blocks.size, buf)
        val err = GLES30.glGetError()
        GLES30.glBindTexture(GLES30.GL_TEXTURE_2D, 0)
        if (err != GLES30.GL_NO_ERROR) {
            GLES30.glDeleteTextures(1, intArrayOf(texId), 0)
            Log.w(TAG, "glCompressedTexImage2D failed err=$err format=$format")
            return false
        }
        textures[slot] = texId
        Log.i(TAG, "Uploaded compressed texture slot=$slot ${width}x${height} format=$format bytes=${blocks.size}")
        return true
    }

    override fun releaseTexture(slot: Int) {
        if (slot <= 0) return
        val id = textures.remove(slot) ?: return
        GLES30.glDeleteTextures(1, intArrayOf(id), 0)
    }

    override fun setCustomFragmentShader(source: String): Boolean {
        if (program == 0 || source.isBlank()) return false
        return try {
            val vert = compileShader(GLES30.GL_VERTEX_SHADER, VERTEX_SHADER)
            val frag = compileShader(GLES30.GL_FRAGMENT_SHADER, source)
            val next = linkProgram(vert, frag)
            GLES30.glDeleteShader(vert)
            GLES30.glDeleteShader(frag)
            if (customProgram != 0) GLES30.glDeleteProgram(customProgram)
            customProgram = next
            customLocScreen = GLES30.glGetUniformLocation(next, "uScreen")
            customLocTex = GLES30.glGetUniformLocation(next, "uTex")
            customLocMode = GLES30.glGetUniformLocation(next, "uMode")
            true
        } catch (t: Throwable) {
            Log.w(TAG, "Custom GLES3 fragment shader failed: ${t.message}")
            false
        }
    }

    override fun renderBatch(screenWidth: Int, screenHeight: Int, batch: DrawBatch) {
        GLES30.glClear(GLES30.GL_COLOR_BUFFER_BIT)
        val count = batch.count
        if (count <= 0 || screenWidth <= 0 || screenHeight <= 0) {
            lastDrawCalls = 0
            return
        }

        // Pack all drawable commands into the dynamic vertex buffer once (skipping clip controls).
        val f = batch.floats
        val ints = batch.ints
        var out = 0
        for (i in 0 until count) {
            val kind = ints[i * DrawBatch.INTS_PER_CMD + 1]
            if (kind == 3 || kind == 4) continue
            val base = i * DrawBatch.FLOATS_PER_CMD
            val x0 = f[base + 0]
            val y0 = f[base + 1]
            val w = f[base + 2]
            val h = f[base + 3]
            val u0 = f[base + 4]
            val v0 = f[base + 5]
            val u1 = f[base + 6]
            val v1 = f[base + 7]
            val r = f[base + 8]
            val g = f[base + 9]
            val b = f[base + 10]
            val a = f[base + 11]
            val rot = f[base + 12]
            val flags = batch.ints[i * DrawBatch.INTS_PER_CMD + 2]
            val flipX = (flags and DrawBatch.UV_FLAG_FLIP_X) != 0
            val flipY = (flags and DrawBatch.UV_FLAG_FLIP_Y) != 0
            val tx0 = if (flipX) 1f else 0f
            val tx1 = if (flipX) 0f else 1f
            val ty0 = if (flipY) 1f else 0f
            val ty1 = if (flipY) 0f else 1f

            val tlU: Float
            val tlV: Float
            val trU: Float
            val trV: Float
            val blU: Float
            val blV: Float
            val brU: Float
            val brV: Float
            if ((flags and DrawBatch.UV_FLAG_ROTATED_CW) != 0) {
                // Stored 90° clockwise: source x maps to atlas -v and source y maps to atlas +u.
                val uTop = u1 + (u0 - u1) * ty0
                val uBot = u1 + (u0 - u1) * ty1
                val vLeft = v0 + (v1 - v0) * tx0
                val vRight = v0 + (v1 - v0) * tx1
                tlU = uTop; tlV = vLeft
                trU = uTop; trV = vRight
                blU = uBot; blV = vLeft
                brU = uBot; brV = vRight
            } else {
                val uLeft = u0 + (u1 - u0) * tx0
                val uRight = u0 + (u1 - u0) * tx1
                val vTop = v0 + (v1 - v0) * ty0
                val vBot = v0 + (v1 - v0) * ty1
                tlU = uLeft; tlV = vTop
                trU = uRight; trV = vTop
                blU = uLeft; blV = vBot
                brU = uRight; brV = vBot
            }

            if (rot == 0f) {
                val x1 = x0 + w
                val y1 = y0 + h
                out = putVert(out, x0, y0, tlU, tlV, r, g, b, a)
                out = putVert(out, x1, y0, trU, trV, r, g, b, a)
                out = putVert(out, x0, y1, blU, blV, r, g, b, a)

                out = putVert(out, x1, y0, trU, trV, r, g, b, a)
                out = putVert(out, x1, y1, brU, brV, r, g, b, a)
                out = putVert(out, x0, y1, blU, blV, r, g, b, a)
            } else {
                val px = f[base + 13]
                val py = f[base + 14]
                val cx = x0 + w * px
                val cy = y0 + h * py
                val lx0 = -w * px
                val lx1 = lx0 + w
                val ly0 = -h * py
                val ly1 = ly0 + h
                val cs = cos(rot)
                val sn = sin(rot)
                val tlx = cx + lx0 * cs - ly0 * sn
                val tly = cy + lx0 * sn + ly0 * cs
                val trx = cx + lx1 * cs - ly0 * sn
                val tryY = cy + lx1 * sn + ly0 * cs
                val blx = cx + lx0 * cs - ly1 * sn
                val bly = cy + lx0 * sn + ly1 * cs
                val brx = cx + lx1 * cs - ly1 * sn
                val bry = cy + lx1 * sn + ly1 * cs

                out = putVert(out, tlx, tly, tlU, tlV, r, g, b, a)
                out = putVert(out, trx, tryY, trU, trV, r, g, b, a)
                out = putVert(out, blx, bly, blU, blV, r, g, b, a)

                out = putVert(out, trx, tryY, trU, trV, r, g, b, a)
                out = putVert(out, brx, bry, brU, brV, r, g, b, a)
                out = putVert(out, blx, bly, blU, blV, r, g, b, a)
            }
        }

        vertexBuffer.position(0)
        vertexBuffer.put(vertexData, 0, out)
        vertexBuffer.position(0)

        GLES30.glUseProgram(program)
        GLES30.glUniform2f(locScreen, screenWidth.toFloat(), screenHeight.toFloat())
        GLES30.glUniform1i(locTex, 0)
        GLES30.glActiveTexture(GLES30.GL_TEXTURE0)

        GLES30.glBindVertexArray(vao)
        GLES30.glBindBuffer(GLES30.GL_ARRAY_BUFFER, vbo)
        GLES30.glBufferSubData(GLES30.GL_ARRAY_BUFFER, 0, out * 4, vertexBuffer)

        // Emit one GL draw call per contiguous (texture, mode) run, applying scissor clip commands.
        var drawCalls = 0
        var runStart = 0
        var vertCursor = 0
        var scissorEnabled = false
        while (runStart < count) {
            val kind = ints[runStart * DrawBatch.INTS_PER_CMD + 1]
            if (kind == 3) {
                val b = runStart * DrawBatch.FLOATS_PER_CMD
                var sx = f[b + 0].toInt()
                var sy = f[b + 1].toInt()
                var sw = f[b + 2].toInt()
                var sh = f[b + 3].toInt()
                if (sx < 0) { sw += sx; sx = 0 }
                if (sy < 0) { sh += sy; sy = 0 }
                if (sx > screenWidth) sx = screenWidth
                if (sy > screenHeight) sy = screenHeight
                if (sw < 0) sw = 0
                if (sh < 0) sh = 0
                if (sx + sw > screenWidth) sw = screenWidth - sx
                if (sy + sh > screenHeight) sh = screenHeight - sy
                if (!scissorEnabled) {
                    GLES30.glEnable(GLES30.GL_SCISSOR_TEST)
                    scissorEnabled = true
                }
                GLES30.glScissor(sx, screenHeight - sy - sh, sw, sh)
                runStart += 1
                continue
            }
            if (kind == 4) {
                if (scissorEnabled) {
                    GLES30.glDisable(GLES30.GL_SCISSOR_TEST)
                    scissorEnabled = false
                }
                runStart += 1
                continue
            }
            val slot = ints[runStart * DrawBatch.INTS_PER_CMD + 0]
            val isSdf = kind == 2
            val isCustom = kind >= 16
            var runEnd = runStart + 1
            while (runEnd < count
                && ints[runEnd * DrawBatch.INTS_PER_CMD + 1] != 3
                && ints[runEnd * DrawBatch.INTS_PER_CMD + 1] != 4
                && ints[runEnd * DrawBatch.INTS_PER_CMD + 0] == slot
                && ints[runEnd * DrawBatch.INTS_PER_CMD + 1] == kind
            ) {
                runEnd += 1
            }
            if (isCustom && customProgram != 0) {
                GLES30.glUseProgram(customProgram)
                GLES30.glUniform2f(customLocScreen, screenWidth.toFloat(), screenHeight.toFloat())
                GLES30.glUniform1i(customLocTex, 0)
                GLES30.glUniform1f(customLocMode, (kind - 16).toFloat())
            } else {
                GLES30.glUseProgram(program)
                GLES30.glUniform2f(locScreen, screenWidth.toFloat(), screenHeight.toFloat())
                GLES30.glUniform1i(locTex, 0)
                GLES30.glUniform1f(locMode, if (isSdf) 1f else 0f)
            }
            val glTex = textures[slot] ?: whiteTex
            GLES30.glBindTexture(GLES30.GL_TEXTURE_2D, glTex)
            val vertCount = (runEnd - runStart) * VERTS_PER_QUAD
            GLES30.glDrawArrays(GLES30.GL_TRIANGLES, vertCursor, vertCount)
            vertCursor += vertCount
            drawCalls += 1
            runStart = runEnd
        }
        if (scissorEnabled) {
            GLES30.glDisable(GLES30.GL_SCISSOR_TEST)
        }

        GLES30.glBindVertexArray(0)
        GLES30.glBindBuffer(GLES30.GL_ARRAY_BUFFER, 0)
        lastDrawCalls = drawCalls
    }

    override fun onSurfaceLost() {
        program = 0
        customProgram = 0
        customLocScreen = -1
        customLocTex = -1
        customLocMode = -1
        vao = 0
        vbo = 0
        locScreen = -1
        locTex = -1
        locMode = -1
        whiteTex = 0
        textures.clear()
        lastDrawCalls = 0
    }

    private fun putVert(
        offset: Int,
        x: Float,
        y: Float,
        u: Float,
        v: Float,
        r: Float,
        g: Float,
        b: Float,
        a: Float,
    ): Int {
        vertexData[offset + 0] = x
        vertexData[offset + 1] = y
        vertexData[offset + 2] = u
        vertexData[offset + 3] = v
        vertexData[offset + 4] = r
        vertexData[offset + 5] = g
        vertexData[offset + 6] = b
        vertexData[offset + 7] = a
        return offset + FLOATS_PER_VERT
    }

    private fun createWhiteTexture(): Int {
        val ids = IntArray(1)
        GLES30.glGenTextures(1, ids, 0)
        val texId = ids[0]
        val pixel = ByteBuffer.allocateDirect(4).apply {
            put(0xFF.toByte())
            put(0xFF.toByte())
            put(0xFF.toByte())
            put(0xFF.toByte())
            position(0)
        }
        GLES30.glBindTexture(GLES30.GL_TEXTURE_2D, texId)
        GLES30.glTexParameteri(GLES30.GL_TEXTURE_2D, GLES30.GL_TEXTURE_MIN_FILTER, GLES30.GL_NEAREST)
        GLES30.glTexParameteri(GLES30.GL_TEXTURE_2D, GLES30.GL_TEXTURE_MAG_FILTER, GLES30.GL_NEAREST)
        GLES30.glTexImage2D(
            GLES30.GL_TEXTURE_2D,
            0,
            GLES30.GL_RGBA,
            1,
            1,
            0,
            GLES30.GL_RGBA,
            GLES30.GL_UNSIGNED_BYTE,
            pixel,
        )
        GLES30.glBindTexture(GLES30.GL_TEXTURE_2D, 0)
        return texId
    }

    private fun compileShader(type: Int, source: String): Int {
        val shader = GLES30.glCreateShader(type)
        GLES30.glShaderSource(shader, source)
        GLES30.glCompileShader(shader)
        val status = IntArray(1)
        GLES30.glGetShaderiv(shader, GLES30.GL_COMPILE_STATUS, status, 0)
        if (status[0] == 0) {
            val info = GLES30.glGetShaderInfoLog(shader)
            GLES30.glDeleteShader(shader)
            throw IllegalStateException("Shader compile failed: $info")
        }
        return shader
    }

    private fun linkProgram(vert: Int, frag: Int): Int {
        val prog = GLES30.glCreateProgram()
        GLES30.glAttachShader(prog, vert)
        GLES30.glAttachShader(prog, frag)
        GLES30.glLinkProgram(prog)
        val status = IntArray(1)
        GLES30.glGetProgramiv(prog, GLES30.GL_LINK_STATUS, status, 0)
        if (status[0] == 0) {
            val info = GLES30.glGetProgramInfoLog(prog)
            GLES30.glDeleteProgram(prog)
            throw IllegalStateException("Program link failed: $info")
        }
        return prog
    }

    companion object {
        private const val TAG = "Blood2DGL"
        private const val VERTS_PER_QUAD = 6
        private const val FLOATS_PER_VERT = 8

        private const val VERTEX_SHADER = """#version 300 es
layout(location = 0) in vec2 aPos;
layout(location = 1) in vec2 aUv;
layout(location = 2) in vec4 aColor;
uniform vec2 uScreen;
out vec2 vUv;
out vec4 vColor;
void main() {
    vec2 ndc = (aPos / uScreen) * 2.0 - 1.0;
    gl_Position = vec4(ndc.x, -ndc.y, 0.0, 1.0);
    vUv = aUv;
    vColor = aColor;
}
"""

        private const val FRAGMENT_SHADER = """#version 300 es
precision mediump float;
in vec2 vUv;
in vec4 vColor;
uniform sampler2D uTex;
uniform float uMode;
out vec4 fragColor;
void main() {
    if (uMode > 0.5) {
        float dist = texture(uTex, vUv).a;
        float w = max(fwidth(dist) * 0.75, 0.004);
        float alpha = smoothstep(0.5 - w, 0.5 + w, dist);
        fragColor = vec4(vColor.rgb, vColor.a * alpha);
    } else {
        fragColor = texture(uTex, vUv) * vColor;
    }
}
"""
    }
}
