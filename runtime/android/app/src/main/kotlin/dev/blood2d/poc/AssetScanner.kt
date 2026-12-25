package dev.blood2d.poc

import android.content.res.AssetManager
import android.graphics.Bitmap
import android.util.Log
import java.io.FileNotFoundException
import java.nio.ByteBuffer

/**
 * Loads the offline-packed `assets/manifest.json` bundle via [AssetManifest],
 * uploads each atlas page directly to its deterministic GPU slot, and registers per-frame
 * UV/trim/rotation metadata plus proportional font metrics into Blood's `AssetTable`.
 *
 * No on-device directory scanning or texture re-packing occurs at launch.
 */
object AssetScanner {
    private const val TAG = "Blood2D"
    private const val MAX_TEXTURE_SLOTS = 32

    fun uploadAll(
        assets: AssetManager,
        renderer: RendererBackend,
        onProgress: ((completed: Int, total: Int, label: String) -> Unit)? = null,
    ): String {
        val manifest = AssetManifest.read(assets)
        val totalSteps = manifest.pages.size + manifest.assets.size + manifest.fonts.size
        if (totalSteps == 0) {
            Log.i(TAG, "Manifest loaded: no image, font, or atlas entries")
            return "none"
        }

        var done = 0
        var totalFrames = 0

        // 1. Upload deterministic atlas pages to their assigned GPU slots (slot 0 stays white quad).
        for (p in manifest.pages) {
            if (p.slot <= 0 || p.slot >= MAX_TEXTURE_SLOTS) {
                throw IllegalStateException(
                    "Manifest page '${p.file}' has invalid GPU slot=${p.slot} (must be 1..${MAX_TEXTURE_SLOTS - 1})"
                )
            }
            val linear = p.filter.equals("linear", ignoreCase = true)
            val bitmap = try {
                TextureLoader.loadAsset(assets, p.file)
            } catch (_: FileNotFoundException) {
                throw IllegalStateException("Manifest references missing atlas page '${p.file}'. Re-run asset packer.")
            }
            if (bitmap.width != p.width || bitmap.height != p.height) {
                val actual = "${bitmap.width}x${bitmap.height}"
                bitmap.recycle()
                throw IllegalStateException(
                    "Atlas page '${p.file}' dimensions mismatch: decoded $actual, manifest expects ${p.width}x${p.height}"
                )
            }
            val rgba = bitmapToRgba(bitmap)
            bitmap.recycle()
            if (!renderer.uploadRgba(p.slot, p.width, p.height, rgba, linear = linear)) {
                throw IllegalStateException("Failed to upload atlas page '${p.file}' to GPU slot=${p.slot}")
            }
            done += 1
            onProgress?.invoke(done, totalSteps, p.file)
        }

        // 2. Register every packed asset frame (UV rect + trim offset/size + rotation flags).
        for (a in manifest.assets) {
            if (a.slot <= 0 || a.slot >= MAX_TEXTURE_SLOTS) {
                throw IllegalStateException("Manifest asset '${a.path}' has invalid GPU slot=${a.slot}")
            }
            for (fi in 0 until a.frameCount) {
                val fr = a.frames[fi]
                val rc = BloodBridge.registerFrame(
                    path = a.path,
                    slot = a.slot,
                    width = a.width,
                    height = a.height,
                    frameCount = a.frameCount,
                    frameDurationMs = a.frameDurationMs,
                    loopMode = a.loopMode,
                    frameIndex = fi,
                    u0 = fr.u0,
                    v0 = fr.v0,
                    u1 = fr.u1,
                    v1 = fr.v1,
                    trimX = fr.x,
                    trimY = fr.y,
                    trimW = fr.w,
                    trimH = fr.h,
                    frameFlags = fr.flags,
                )
                if (rc != 0) {
                    throw IllegalStateException(
                        "Failed to register frame $fi of '${a.path}' (slot=${a.slot}, rc=$rc). Check AssetTable limits."
                    )
                }
            }
            for (tg in a.tags) {
                val trc = BloodBridge.registerTag(a.path, tg.name, tg.from, tg.to, tg.direction)
                if (trc != 0) {
                    Log.w(TAG, "Failed to register tag '${tg.name}' for '${a.path}' (rc=$trc)")
                }
            }
            totalFrames += a.frameCount
            done += 1
            onProgress?.invoke(done, totalSteps, a.path)
        }

        // 3. Register offline-computed proportional font metrics.
        for (fm in manifest.fonts) {
            val rc = BloodBridge.registerFont(
                path = fm.path,
                cols = fm.cols,
                rows = fm.rows,
                firstChar = fm.firstChar,
                charCount = fm.charCount,
                cellW = fm.cellW,
                cellH = fm.cellH,
                lineGap = fm.lineGap,
                isSdf = fm.isSdf,
                advances = fm.advances,
            )
            if (rc != 0) {
                throw IllegalStateException(
                    "Failed to register font metrics for '${fm.path}' (rc=$rc). Check MAX_FONTS limit."
                )
            }
            done += 1
            onProgress?.invoke(done, totalSteps, fm.path)
        }

        val summary = if (manifest.pages.size == 1) {
            val p0 = manifest.pages[0]
            "atlas ${p0.width}x${p0.height} (${manifest.assets.size}a/${totalFrames}f)"
        } else {
            "atlas ${manifest.pages.size}p (${manifest.assets.size}a/${totalFrames}f)"
        }
        Log.i(TAG, "Manifest preload complete: $summary fonts=${manifest.fonts.size}")
        return summary
    }

    private fun bitmapToRgba(bitmap: Bitmap): ByteArray {
        val argb = if (bitmap.config == Bitmap.Config.ARGB_8888) bitmap else bitmap.copy(Bitmap.Config.ARGB_8888, false)
        val out = ByteArray(argb.width * argb.height * 4)
        argb.copyPixelsToBuffer(ByteBuffer.wrap(out))
        if (argb !== bitmap) argb.recycle()
        return out
    }
}
