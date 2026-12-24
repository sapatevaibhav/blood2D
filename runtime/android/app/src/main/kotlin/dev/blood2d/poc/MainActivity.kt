package dev.blood2d.poc

import android.app.Activity
import android.os.Bundle
import android.util.Log
import android.widget.FrameLayout

/**
 * Thin Android Activity shell wiring the selected [RendererBackend], [AudioEngine],
 * [SurfaceHost], and [PerfHud]. All game logic lives in Blood.
 */
class MainActivity : Activity() {
    private lateinit var host: SurfaceHost

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)

        val useVulkan = BackendFactory.selectMode(intent?.getStringExtra("backend"))
        val stressSprites = intent?.getIntExtra("sprites", 0)?.coerceIn(0, DrawBatch.MAX_COMMANDS) ?: 0
        val renderer = BackendFactory.create(useVulkan)
        val audio = AudioEngine(assets)
        val hud = PerfHud(this, renderer.backendName)

        host = SurfaceHost(
            context = this,
            assets = assets,
            useVulkan = useVulkan,
            renderer = renderer,
            audio = audio,
            hud = hud,
            stressSprites = stressSprites,
        )

        val root = FrameLayout(this).apply {
            addView(
                host.view,
                FrameLayout.LayoutParams(
                    FrameLayout.LayoutParams.MATCH_PARENT,
                    FrameLayout.LayoutParams.MATCH_PARENT,
                ),
            )
            if (BuildConfig.ENABLE_DEBUG_HUD) {
                hud.attachTo(this)
            }
        }
        setContentView(root)
        Log.i("Blood2D", "Started with backend=${renderer.backendName} sprites=$stressSprites")
    }

    override fun onResume() {
        super.onResume()
        host.resume()
    }

    override fun onPause() {
        host.pause()
        super.onPause()
    }

    override fun onDestroy() {
        host.destroy(isFinishing)
        super.onDestroy()
    }
}
