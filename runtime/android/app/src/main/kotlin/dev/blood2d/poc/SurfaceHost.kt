package dev.blood2d.poc

import android.content.Context
import android.content.res.AssetManager
import android.opengl.GLSurfaceView
import android.os.Build
import android.os.Handler
import android.os.HandlerThread
import android.os.SystemClock
import android.util.Log
import android.view.Choreographer
import android.view.MotionEvent
import android.view.SurfaceHolder
import android.view.SurfaceView
import android.view.View
import android.view.WindowInsets
import java.util.concurrent.ConcurrentLinkedQueue
import java.util.concurrent.CountDownLatch
import java.util.concurrent.atomic.AtomicBoolean
import javax.microedition.khronos.egl.EGLConfig
import javax.microedition.khronos.opengles.GL10

/**
 * Owns the single serialized render/Blood thread for either Vulkan (`SurfaceView` +
 * `Choreographer`) or GLES 3.0 (`GLSurfaceView`), low-latency touch draining, and
 * Blood thread registration.
 */
class SurfaceHost(
    context: Context,
    private val assets: AssetManager,
    private val useVulkan: Boolean,
    private val renderer: RendererBackend,
    private val audio: AudioEngine,
    private val hud: PerfHud,
    private val stressSprites: Int,
) : GLSurfaceView.Renderer {

    private data class PendingTouch(
        val action: Int,
        val pointerId: Int,
        val x: Float,
        val y: Float,
        val eventUptimeMs: Long,
    )

    private val frameState = FrameState()
    private val drawBatch = DrawBatch()
    private val bloodEntered = ThreadLocal<Boolean>()
    private val pendingTouches = ConcurrentLinkedQueue<PendingTouch>()
    private val vkFramePending = AtomicBoolean(false)
    private val choreographer by lazy { Choreographer.getInstance() }

    private var glView: GLSurfaceView? = null
    private var vkThread: HandlerThread? = null
    private var vkHandler: Handler? = null
    private var vkRunning = false
    private var vkSurfaceActive = false
    private var surfaceWidth = 0
    private var surfaceHeight = 0
    @Volatile private var safeLeft = 0f
    @Volatile private var safeTop = 0f
    @Volatile private var safeRight = 0f
    @Volatile private var safeBottom = 0f
    @Volatile private var safeInsetsDirty = false
    private var lastFrameNanos = 0L
    private var surfaceCount = 0
    private var assetLabel = "loading..."
    private val saveFile = java.io.File(context.filesDir, "blood2d_save.bin")
    private val saveTmpFile = java.io.File(context.filesDir, "blood2d_save.tmp")
    private val saveBuf = ByteArray(BloodBridge.SAVE_MAX_BYTES)
    private var saveLoaded = false
    @Volatile private var lastPhase = "created"
    @Volatile private var slowFrameWarnedAtMs = 0L

    private val vkFrameCallback = object : Choreographer.FrameCallback {
        override fun doFrame(frameTimeNanos: Long) {
            if (!vkRunning) return
            choreographer.postFrameCallback(this)
            val h = vkHandler ?: return
            if (!vkFramePending.compareAndSet(false, true)) return
            h.post {
                try {
                    if (vkRunning && vkSurfaceActive) stepAndRender(System.nanoTime())
                } catch (t: Throwable) {
                    Log.e(
                        CRASH_TAG,
                        "Fatal error on ${Thread.currentThread().name} phase=$lastPhase " +
                            "backend=${renderer.backendName} surface=${surfaceWidth}x${surfaceHeight} " +
                            "abi=${BloodBridge.EXPECTED_ABI_VERSION}: ${t.message}",
                        t,
                    )
                    throw t
                } finally {
                    vkFramePending.set(false)
                }
            }
        }
    }

    val view: View = (if (useVulkan) buildVulkanView(context) else buildGlesView(context)).also { v ->
        v.setOnApplyWindowInsetsListener { _, insets ->
            if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.R) {
                val r = insets.getInsets(WindowInsets.Type.systemBars() or WindowInsets.Type.displayCutout())
                safeLeft = r.left.toFloat()
                safeTop = r.top.toFloat()
                safeRight = r.right.toFloat()
                safeBottom = r.bottom.toFloat()
            } else {
                @Suppress("DEPRECATION")
                safeLeft = insets.systemWindowInsetLeft.toFloat()
                @Suppress("DEPRECATION")
                safeTop = insets.systemWindowInsetTop.toFloat()
                @Suppress("DEPRECATION")
                safeRight = insets.systemWindowInsetRight.toFloat()
                @Suppress("DEPRECATION")
                safeBottom = insets.systemWindowInsetBottom.toFloat()
            }
            safeInsetsDirty = true
            insets
        }
    }

    fun resume() {
        audio.resume()
        if (useVulkan) {
            vkRunning = true
            choreographer.postFrameCallback(vkFrameCallback)
        } else {
            val g = glView ?: return
            g.onResume()
            g.queueEvent {
                ensureBloodEntered()
                BloodBridge.nativeResume()
                lastFrameNanos = 0L
            }
        }
    }

    fun pause() {
        audio.pause()
        if (useVulkan) {
            vkRunning = false
            choreographer.removeFrameCallback(vkFrameCallback)
            vkHandler?.post {
                if (bloodEntered.get() == true) {
                    flushSaveData()
                    BloodBridge.nativePause()
                }
            }
        } else {
            val g = glView ?: return
            g.queueEvent {
                if (bloodEntered.get() == true) {
                    flushSaveData()
                    BloodBridge.nativePause()
                }
            }
            g.onPause()
            renderer.onSurfaceLost()
        }
    }

    fun destroy(isFinishing: Boolean) {
        if (useVulkan) {
            val h = vkHandler
            if (isFinishing && h != null) {
                val latch = CountDownLatch(1)
                h.post {
                    shutdownBlood()
                    renderer.onSurfaceLost()
                    latch.countDown()
                }
                latch.await()
            }
            vkThread?.quitSafely()
            vkThread = null
            vkHandler = null
        } else if (isFinishing) {
            glView?.queueEvent { shutdownBlood() }
        }
        audio.release()
    }

    private fun buildGlesView(context: Context): GLSurfaceView {
        val g = object : GLSurfaceView(context) {
            override fun onTouchEvent(event: MotionEvent): Boolean {
                enqueueTouch(event)
                return true
            }

            override fun performClick(): Boolean = super.performClick()
        }.apply {
            setEGLContextClientVersion(3)
            preserveEGLContextOnPause = false
            setRenderer(this@SurfaceHost)
            renderMode = GLSurfaceView.RENDERMODE_CONTINUOUSLY
        }
        glView = g
        return g
    }

    private fun buildVulkanView(context: Context): SurfaceView {
        val thread = HandlerThread("blood2d-vk").apply { start() }
        vkThread = thread
        val handler = Handler(thread.looper)
        vkHandler = handler

        return object : SurfaceView(context) {
            override fun onTouchEvent(event: MotionEvent): Boolean {
                enqueueTouch(event)
                return true
            }

            override fun performClick(): Boolean = super.performClick()
        }.also { sv ->
            sv.holder.addCallback(object : SurfaceHolder.Callback {
                override fun surfaceCreated(holder: SurfaceHolder) {
                    val frame = holder.surfaceFrame
                    val w = frame.width().coerceAtLeast(1)
                    val h = frame.height().coerceAtLeast(1)
                    handler.post {
                        surfaceCount += 1
                        ensureBloodEntered()
                        checkAbi()
                        if (!renderer.attachSurface(holder.surface, w, h)) {
                            throw IllegalStateException("Vulkan initialization failed")
                        }
                        loadAssets()
                        surfaceWidth = w
                        surfaceHeight = h
                        BloodBridge.nativeSetStressCount(stressSprites)
                        BloodBridge.nativeInit(w, h)
                        loadSaveDataOnce()
                        pushSafeInsets()
                        BloodBridge.nativeResume()
                        lastFrameNanos = 0L
                        vkSurfaceActive = true
                        Log.i(TAG, "onSurfaceCreated #$surfaceCount backend=${renderer.backendName} ${w}x${h}")
                    }
                }

                override fun surfaceChanged(holder: SurfaceHolder, format: Int, width: Int, height: Int) {
                    handler.post {
                        if (!vkSurfaceActive) return@post
                        surfaceWidth = width
                        surfaceHeight = height
                        renderer.onSurfaceChanged(width, height)
                        BloodBridge.nativeInit(width, height)
                        pushSafeInsets()
                        Log.i(TAG, "onSurfaceChanged ${width}x${height} backend=${renderer.backendName}")
                    }
                }

                override fun surfaceDestroyed(holder: SurfaceHolder) {
                    val latch = CountDownLatch(1)
                    handler.post {
                        vkSurfaceActive = false
                        if (bloodEntered.get() == true) BloodBridge.nativePause()
                        renderer.onSurfaceLost()
                        latch.countDown()
                    }
                    latch.await()
                }
            })
        }
    }

    override fun onSurfaceCreated(gl: GL10?, config: EGLConfig?) {
        surfaceCount += 1
        ensureBloodEntered()
        checkAbi()
        renderer.onSurfaceCreated()
        loadAssets()
        BloodBridge.nativeSetStressCount(stressSprites)
        lastFrameNanos = 0L
        Log.i(TAG, "onSurfaceCreated #$surfaceCount backend=${renderer.backendName} abi=${BloodBridge.EXPECTED_ABI_VERSION}")
    }

    override fun onSurfaceChanged(gl: GL10?, width: Int, height: Int) {
        ensureBloodEntered()
        surfaceWidth = width
        surfaceHeight = height
        val rc = BloodBridge.nativeInit(width, height)
        if (rc != 0) throw IllegalStateException("game_init($width, $height) failed with rc=$rc")
        loadSaveDataOnce()
        pushSafeInsets()
        renderer.onSurfaceChanged(width, height)
        Log.i(TAG, "onSurfaceChanged ${width}x${height} -> game_init rc=$rc")
    }

    override fun onDrawFrame(gl: GL10?) {
        stepAndRender(System.nanoTime())
    }

    private fun stepAndRender(nowNanos: Long) {
        val dtSec = if (lastFrameNanos == 0L) 0f else ((nowNanos - lastFrameNanos) / 1_000_000_000.0).toFloat()
        lastFrameNanos = nowNanos

        val submitStart = System.nanoTime()
        if (safeInsetsDirty) {
            lastPhase = "set_safe_insets"
            pushSafeInsets()
        }
        lastPhase = "touch_drain"
        while (true) {
            val t = pendingTouches.poll() ?: break
            BloodBridge.nativeTouch(t.action, t.pointerId, t.x, t.y)
            if (t.action == MotionEvent.ACTION_DOWN) {
                val lagMs = SystemClock.uptimeMillis() - t.eventUptimeMs
                Log.i(TAG, "Touch handled in Blood: lagMs=$lagMs ptr=${t.pointerId}")
            }
        }
        lastPhase = "game_update"
        BloodBridge.nativeUpdate(dtSec)
        lastPhase = "read_batch"
        val cmdCount = BloodBridge.readDrawBatch(drawBatch)
        lastPhase = "read_snapshot"
        BloodBridge.readSnapshot(frameState)
        if (stressSprites == 0) {
            lastPhase = "audio_apply"
            audio.applyFrame(frameState)
        }
        lastPhase = "render_batch"
        renderer.renderBatch(surfaceWidth, surfaceHeight, drawBatch)
        lastPhase = "idle"
        val submitMs = (System.nanoTime() - submitStart) / 1_000_000.0
        if (submitMs > SLOW_FRAME_WARN_MS) {
            val nowMs = SystemClock.uptimeMillis()
            if (nowMs - slowFrameWarnedAtMs > SLOW_FRAME_LOG_COOLDOWN_MS) {
                slowFrameWarnedAtMs = nowMs
                Log.w(
                    TAG,
                    "Slow frame: submitMs=${"%.1f".format(submitMs)} cmds=$cmdCount " +
                        "backend=${renderer.backendName} surface=${surfaceWidth}x${surfaceHeight}",
                )
            }
        }

        hud.recordFrame(
            dtSec = dtSec,
            submitMs = submitMs,
            useVulkan = useVulkan,
            renderer = renderer,
            state = frameState,
            cmdCount = cmdCount,
            assetLabel = assetLabel,
            stressSprites = stressSprites,
            surfaceCount = surfaceCount,
        )
    }

    private fun loadAssets() {
        assetLabel = "loading assets..."
        assetLabel = AssetScanner.uploadAll(assets, renderer) { done, total, detail ->
            val progress = "loading $done/$total: $detail"
            assetLabel = progress
            Log.i(TAG, "Asset loading $done/$total: $detail")
        }
        Log.i(TAG, "Assets ready: $assetLabel")
    }

    private fun enqueueTouch(event: MotionEvent) {
        val now = event.eventTime
        when (event.actionMasked) {
            MotionEvent.ACTION_DOWN, MotionEvent.ACTION_POINTER_DOWN -> {
                val idx = event.actionIndex
                pendingTouches.add(
                    PendingTouch(MotionEvent.ACTION_DOWN, event.getPointerId(idx), event.getX(idx), event.getY(idx), now)
                )
            }
            MotionEvent.ACTION_MOVE -> {
                for (i in 0 until event.pointerCount) {
                    pendingTouches.add(
                        PendingTouch(MotionEvent.ACTION_MOVE, event.getPointerId(i), event.getX(i), event.getY(i), now)
                    )
                }
            }
            MotionEvent.ACTION_UP, MotionEvent.ACTION_POINTER_UP -> {
                val idx = event.actionIndex
                pendingTouches.add(
                    PendingTouch(MotionEvent.ACTION_UP, event.getPointerId(idx), event.getX(idx), event.getY(idx), now)
                )
            }
            MotionEvent.ACTION_CANCEL -> {
                pendingTouches.add(PendingTouch(MotionEvent.ACTION_CANCEL, -1, 0f, 0f, now))
            }
        }
    }

    private fun pushSafeInsets() {
        safeInsetsDirty = false
        BloodBridge.nativeSetSafeInsets(safeLeft, safeTop, safeRight, safeBottom)
    }

    private fun checkAbi() {
        val abi = BloodBridge.nativeAbiVersion()
        if (abi != BloodBridge.EXPECTED_ABI_VERSION) {
            throw IllegalStateException("Blood2D ABI mismatch: got $abi, expected ${BloodBridge.EXPECTED_ABI_VERSION}")
        }
    }

    private fun ensureBloodEntered() {
        if (bloodEntered.get() != true) {
            val rc = BloodBridge.nativeThreadEnter()
            bloodEntered.set(true)
            Log.i(TAG, "blood_thread_enter() on ${Thread.currentThread().name} -> $rc")
        }
    }

    private fun loadSaveDataOnce() {
        if (saveLoaded) return
        saveLoaded = true
        if (!saveFile.exists()) return
        try {
            val bytes = saveFile.readBytes()
            val rc = BloodBridge.nativeSaveLoad(bytes)
            Log.i(TAG, "Save loaded (${bytes.size} bytes) -> rc=$rc")
        } catch (t: Throwable) {
            Log.w(TAG, "Failed to read save file: ${t.message}")
        }
    }

    private fun flushSaveData() {
        try {
            val written = BloodBridge.nativeSaveExport(saveBuf)
            if (written > 0) {
                java.io.FileOutputStream(saveTmpFile).use { fos ->
                    fos.write(saveBuf, 0, written)
                    fos.fd.sync()
                }
                if (!saveTmpFile.renameTo(saveFile)) {
                    saveTmpFile.copyTo(saveFile, overwrite = true)
                    saveTmpFile.delete()
                }
                Log.i(TAG, "Save persisted ($written bytes -> ${saveFile.name})")
            }
        } catch (t: Throwable) {
            Log.w(TAG, "Failed to persist save file: ${t.message}")
        }
    }

    private fun shutdownBlood() {
        if (bloodEntered.get() == true) {
            flushSaveData()
            BloodBridge.nativeShutdown()
            BloodBridge.nativeThreadLeave()
            bloodEntered.remove()
        }
    }

    companion object {
        private const val TAG = "Blood2D"
        private const val CRASH_TAG = "Blood2DCrash"
        private const val SLOW_FRAME_WARN_MS = 200.0
        private const val SLOW_FRAME_LOG_COOLDOWN_MS = 2000L
    }
}
