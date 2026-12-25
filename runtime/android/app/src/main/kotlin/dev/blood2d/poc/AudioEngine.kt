package dev.blood2d.poc

import android.content.res.AssetManager
import android.media.MediaPlayer
import android.util.Log
import java.io.FileNotFoundException

object AudioNative {
    init {
        System.loadLibrary("blood_game")
        System.loadLibrary("blood2d_jni")
    }

    @JvmStatic external fun nativeInit(): Boolean
    @JvmStatic external fun nativeLoadWav(slot: Int, wavBytes: ByteArray): Boolean
    @JvmStatic external fun nativeApplyState(
        masterVol: Float,
        musicVol: Float,
        sfxVol: Float,
        muted: Int,
        musicSlot: Int,
        musicCmd: Int,
        musicLoop: Int,
    )
    @JvmStatic external fun nativePlayMask(mask: Int)
    @JvmStatic external fun nativePause()
    @JvmStatic external fun nativeResume()
    @JvmStatic external fun nativeRelease()
}

/**
 * Low-latency AAudio SFX + music host driven by [AssetManifest] and Blood's batched
 * [FrameState] audio fields (volumes, mute, SFX bitmask, and music transport commands).
 *
 * `.wav` music tracks mix lock-free inside AAudio for sample-accurate looping and zero-click
 * fades; `.ogg`/`.mp3` music tracks fall back to Android [MediaPlayer].
 */
class AudioEngine(private val assets: AssetManager) {
    private val ready: Boolean = AudioNative.nativeInit()
    private val compressedMusicPaths = HashMap<Int, String>()
    private var mediaPlayer: MediaPlayer? = null
    private var activeMediaSlot: Int = -1
    private var mediaPausedByGame: Boolean = false
    private var hostPaused: Boolean = false

    private var lastMasterVol = -1f
    private var lastMusicVol = -1f
    private var lastSfxVol = -1f
    private var lastMuted = -1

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
            val lower = entry.path.lowercase()
            if (entry.kind.equals("music", ignoreCase = true) && !lower.endsWith(".wav")) {
                compressedMusicPaths[entry.slot] = entry.path
                Log.i(TAG, "Registered streaming music ${entry.path} (slot=${entry.slot}, MediaPlayer)")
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
                val label = if (entry.kind.equals("music", ignoreCase = true)) "music WAV" else "SFX"
                Log.i(TAG, "Loaded $label ${entry.path} (slot=${entry.slot}, bit=${1 shl entry.slot}, bytes=${bytes.size})")
            } else {
                Log.w(TAG, "Unsupported WAV format for manifest audio: ${entry.path} (slot=${entry.slot})")
            }
        }
    }

    fun applyFrame(state: FrameState) {
        if (!ready) return
        val mutedInt = if (state.muted) 1 else 0
        val paramsChanged = state.masterVolume != lastMasterVol ||
            state.musicVolume != lastMusicVol ||
            state.sfxVolume != lastSfxVol ||
            mutedInt != lastMuted
        val hasMusicCmd = state.musicCmd != MUSIC_CMD_NONE

        if (paramsChanged || hasMusicCmd) {
            lastMasterVol = state.masterVolume
            lastMusicVol = state.musicVolume
            lastSfxVol = state.sfxVolume
            lastMuted = mutedInt

            val isCompressedTarget = hasMusicCmd && compressedMusicPaths.containsKey(state.musicSlot)
            val nativeMusicCmd = if (isCompressedTarget) MUSIC_CMD_NONE else state.musicCmd
            AudioNative.nativeApplyState(
                state.masterVolume,
                state.musicVolume,
                state.sfxVolume,
                mutedInt,
                state.musicSlot,
                nativeMusicCmd,
                if (state.musicLoop) 1 else 0,
            )
            handleCompressedMusic(state, hasMusicCmd)
        }
        if (state.sfxMask != 0) {
            AudioNative.nativePlayMask(state.sfxMask)
        }
    }

    private fun handleCompressedMusic(state: FrameState, hasMusicCmd: Boolean) {
        val gain = if (state.muted) 0f else (state.masterVolume * state.musicVolume).coerceIn(0f, 1f)
        if (hasMusicCmd) {
            when (state.musicCmd) {
                MUSIC_CMD_PLAY -> {
                    val path = compressedMusicPaths[state.musicSlot]
                    if (path != null) {
                        startMediaPlayer(state.musicSlot, path, state.musicLoop, gain)
                    } else {
                        releaseMediaPlayer()
                    }
                }
                MUSIC_CMD_STOP -> releaseMediaPlayer()
                MUSIC_CMD_PAUSE -> {
                    mediaPausedByGame = true
                    mediaPlayer?.let { if (it.isPlaying) it.pause() }
                }
                MUSIC_CMD_RESUME -> {
                    mediaPausedByGame = false
                    if (!hostPaused) {
                        mediaPlayer?.let { if (!it.isPlaying) it.start() }
                    }
                }
            }
        }
        mediaPlayer?.setVolume(gain, gain)
    }

    private fun startMediaPlayer(slot: Int, path: String, loop: Boolean, gain: Float) {
        releaseMediaPlayer()
        try {
            val mp = MediaPlayer()
            assets.openFd(path).use { afd ->
                mp.setDataSource(afd.fileDescriptor, afd.startOffset, afd.length)
            }
            mp.isLooping = loop
            mp.setVolume(gain, gain)
            mp.prepare()
            if (!hostPaused) mp.start()
            mediaPlayer = mp
            activeMediaSlot = slot
            mediaPausedByGame = false
        } catch (t: Throwable) {
            Log.w(TAG, "Failed to start streaming music '$path': ${t.message}")
        }
    }

    private fun releaseMediaPlayer() {
        mediaPlayer?.runCatching {
            if (isPlaying) stop()
            release()
        }
        mediaPlayer = null
        activeMediaSlot = -1
        mediaPausedByGame = false
    }

    fun playMask(mask: Int) {
        if (ready && mask != 0) {
            AudioNative.nativePlayMask(mask)
        }
    }

    fun pause() {
        hostPaused = true
        if (ready) AudioNative.nativePause()
        mediaPlayer?.let { if (it.isPlaying) it.pause() }
    }

    fun resume() {
        hostPaused = false
        if (ready) AudioNative.nativeResume()
        if (!mediaPausedByGame) {
            mediaPlayer?.let { if (!it.isPlaying) it.start() }
        }
    }

    fun release() {
        releaseMediaPlayer()
        if (ready) AudioNative.nativeRelease()
    }

    companion object {
        private const val TAG = "Blood2DAudio"
        private const val MAX_CLIPS = 16
        private const val MUSIC_CMD_NONE = 0
        private const val MUSIC_CMD_PLAY = 1
        private const val MUSIC_CMD_STOP = 2
        private const val MUSIC_CMD_PAUSE = 3
        private const val MUSIC_CMD_RESUME = 4
    }
}
