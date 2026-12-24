package dev.blood2d.poc

import android.content.res.AssetManager
import android.util.Log
import java.io.FileNotFoundException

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
 * Low-latency AAudio SFX host driven by [AssetManifest] audio entries and Blood's
 * `FrameSnapshot.sfx_mask` bit flags. Uses native device sample rate and lock-free PCM mixing.
 */
class AudioEngine(assets: AssetManager) {
    private val ready: Boolean = AudioNative.nativeInit()

    init {
        if (ready) {
            loadFromManifest(assets)
        } else {
            Log.w(TAG, "AAudio failed to initialize; SFX disabled")
        }
    }

    private fun loadFromManifest(assets: AssetManager) {
        val manifest = AssetManifest.read(assets)
        for (entry in manifest.audio) {
            if (entry.slot < 0 || entry.slot >= MAX_CLIPS) {
                throw IllegalStateException(
                    "Manifest audio '${entry.path}' has invalid slot=${entry.slot} (must be 0..${MAX_CLIPS - 1})"
                )
            }
            if (entry.kind.equals("music", ignoreCase = true)) {
                Log.i(TAG, "Manifest music registered (streaming playback pending): ${entry.path} slot=${entry.slot}")
                continue
            }
            val bytes = try {
                assets.open(entry.path).use { it.readBytes() }
            } catch (_: FileNotFoundException) {
                throw IllegalStateException(
                    "Manifest references missing audio asset '${entry.path}'. Re-run asset packer."
                )
            }
            if (AudioNative.nativeLoadWav(entry.slot, bytes)) {
                Log.i(TAG, "Loaded SFX ${entry.path} (slot=${entry.slot}, bit=${1 shl entry.slot}, bytes=${bytes.size})")
            } else {
                Log.w(TAG, "Unsupported WAV format for manifest audio: ${entry.path} (slot=${entry.slot})")
            }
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
        private const val MAX_CLIPS = 16
    }
}
