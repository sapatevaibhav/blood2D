package dev.blood2d.poc

import android.app.Activity
import android.graphics.Color
import android.graphics.Typeface
import android.os.Build
import android.os.SystemClock
import android.util.Log
import android.view.Gravity
import android.view.View
import android.view.WindowInsets
import android.widget.FrameLayout
import android.widget.TextView

/**
 * Lightweight debug telemetry overlay and 500 ms frame-stat aggregator.
 * Kept separate from Activity and render-loop code so it stays easy to toggle or strip.
 */
class PerfHud(private val activity: Activity, initialBackend: String) {
    val view: TextView = TextView(activity).apply {
        text = "Blood2D [$initialBackend] — initializing..."
        textSize = 10f
        typeface = Typeface.MONOSPACE
        setTextColor(Color.parseColor("#FFCBD5E1"))
        setBackgroundColor(Color.parseColor("#AA0F1115"))
        setPadding(18, 12, 18, 12)
    }

    private val lp = FrameLayout.LayoutParams(
        FrameLayout.LayoutParams.WRAP_CONTENT,
        FrameLayout.LayoutParams.WRAP_CONTENT,
        Gravity.TOP or Gravity.START,
    ).apply { setMargins(20, 120, 20, 20) }

    private var frames = 0
    private var dtSumMs = 0.0
    private var dtMaxMs = 0.0
    private var submitSumMs = 0.0
    private var submitMaxMs = 0.0
    private var acquireSumMs = 0.0
    private var cpuRecSumMs = 0.0
    private var gpuSumMs = 0.0
    private var lastUpdateMs = 0L

    fun attachTo(root: FrameLayout) {
        root.addView(view, lp)
        root.setOnApplyWindowInsetsListener { _, insets ->
            val topInset = if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.R) {
                insets.getInsets(WindowInsets.Type.systemBars() or WindowInsets.Type.displayCutout()).top
            } else {
                @Suppress("DEPRECATION")
                insets.systemWindowInsetTop
            }
            lp.topMargin = topInset + 10
            view.layoutParams = lp
            insets
        }
    }

    fun recordFrame(
        dtSec: Float,
        submitMs: Double,
        useVulkan: Boolean,
        renderer: RendererBackend,
        state: FrameState,
        cmdCount: Int,
        assetLabel: String,
        stressSprites: Int,
        surfaceCount: Int,
    ) {
        if (!BuildConfig.DEBUG && !BuildConfig.ENABLE_DEBUG_HUD) return
        if (dtSec > 0f) {
            val dtMs = dtSec * 1000.0
            frames += 1
            dtSumMs += dtMs
            if (dtMs > dtMaxMs) dtMaxMs = dtMs
            submitSumMs += submitMs
            if (submitMs > submitMaxMs) submitMaxMs = submitMs
            acquireSumMs += renderer.lastAcquireMs
            cpuRecSumMs += renderer.lastCpuRecordMs
            gpuSumMs += renderer.lastGpuMs
        }

        val nowMs = SystemClock.uptimeMillis()
        if (frames <= 0 || nowMs - lastUpdateMs < 500L) return

        val avgMs = dtSumMs / frames
        val maxMs = dtMaxMs
        val subAvg = submitSumMs / frames
        val subMax = submitMaxMs
        val acqAvg = acquireSumMs / frames
        val recAvg = cpuRecSumMs / frames
        val gpuAvg = gpuSumMs / frames
        val fps = if (avgMs > 0.0) 1000.0 / avgMs else 0.0
        val draws = renderer.lastDrawCalls
        val backend = renderer.backendName
        val touches = state.touchCount
        val bounces = state.bounceCount
        val ticks = state.tickCount

        Log.i(
            PERF_TAG,
            "backend=$backend sprites=$stressSprites fps=${"%.1f".format(fps)} " +
                "avgMs=${"%.2f".format(avgMs)} maxMs=${"%.2f".format(maxMs)} " +
                "submitAvgMs=${"%.2f".format(subAvg)} submitMaxMs=${"%.2f".format(subMax)} " +
                "vkAcquireMs=${"%.2f".format(acqAvg)} vkRecordMs=${"%.2f".format(recAvg)} " +
                "vkGpuMs=${"%.2f".format(gpuAvg)} " +
                "cmds=$cmdCount draws=$draws touches=$touches bounces=$bounces ticks=$ticks surfaces=$surfaceCount"
        )

        if (BuildConfig.ENABLE_DEBUG_HUD) {
            activity.runOnUiThread {
                val timingLine = if (useVulkan) {
                    "vk acq: ${"%.2f".format(acqAvg)}  rec: ${"%.2f".format(recAvg)}  gpu: ${"%.2f".format(gpuAvg)} ms\n"
                } else {
                    "cpu submit: ${"%.2f".format(subAvg)} ms avg  ${"%.2f".format(subMax)} ms max\n"
                }
                view.text = "Blood2D [$backend]  ABI v${BloodBridge.EXPECTED_ABI_VERSION}\n" +
                    "asset: $assetLabel\n" +
                    "fps: ${"%.1f".format(fps)}  avg: ${"%.2f".format(avgMs)} ms  max: ${"%.2f".format(maxMs)} ms\n" +
                    timingLine +
                    "cmds: $cmdCount  draws: $draws  surfaces: $surfaceCount\n" +
                    "touches: $touches  bounces: $bounces  ticks: $ticks"
            }
        }

        frames = 0
        dtSumMs = 0.0
        dtMaxMs = 0.0
        submitSumMs = 0.0
        submitMaxMs = 0.0
        acquireSumMs = 0.0
        cpuRecSumMs = 0.0
        gpuSumMs = 0.0
        lastUpdateMs = nowMs
    }

    companion object {
        private const val PERF_TAG = "Blood2DPerf"
    }
}
