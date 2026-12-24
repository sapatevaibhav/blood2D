package dev.blood2d.poc

import android.content.res.AssetManager
import android.util.Log

object AudioNative {
    init {
        System.loadLibrary("blood_game")
        System.loadLibrary("blood2d_jni")
    }

    @JvmStatic external fun nativeInit(): Boolean
    @JvmStatic external fun nativeLoadWav(slot: Int, wavBytes: ByteArray): Boolean
    @JvmStatic external fun nativePlayMask(mask: Int)
    @JvmStatic external fun nativePause()
    @JvmStatic external fun nativeResume()
    @JvmStatic external fun nativeRelease()
}

/**
 * Low-latency AAudio SFX host driven by Blood's `FrameSnapshot.sfx_mask` bit flags.
 * Uses native device sample rate and lock-free PCM mixing (no SoundPool resampling lag).
 */
class AudioEngine(assets: AssetManager) {
    private val ready: Boolean = AudioNative.nativeInit()

    init {
        if (ready) {
            loadOptional(assets, 0, "sfx/tap.wav")
            loadOptional(assets, 1, "sfx/bounce.wav")
            loadOptional(assets, 2, "sfx/score.wav")
            loadOptional(assets, 3, "sfx/hit.wav")
            loadOptional(assets, 4, "sfx/jump.wav")
        } else {
            Log.w(TAG, "AAudio failed to initialize; SFX disabled")
        }
    }

    private fun loadOptional(assets: AssetManager, slot: Int, path: String) {
        try {
            val bytes = assets.open(path).use { it.readBytes() }
            if (AudioNative.nativeLoadWav(slot, bytes)) {
                Log.i(TAG, "Loaded SFX $path (bit=${1 shl slot}, bytes=${bytes.size})")
            } else {
                Log.w(TAG, "Unsupported WAV format: $path")
            }
        } catch (_: Throwable) {
            // Optional asset absent for this game.
        }
    }

    fun playMask(mask: Int) {
        if (ready && mask != 0) {
            AudioNative.nativePlayMask(mask)
        }
    }

    fun pause() {
        if (ready) AudioNative.nativePause()
    }

    fun resume() {
        if (ready) AudioNative.nativeResume()
    }

    fun release() {
        if (ready) AudioNative.nativeRelease()
    }

    companion object {
        private const val TAG = "Blood2DAudio"
    }
}
