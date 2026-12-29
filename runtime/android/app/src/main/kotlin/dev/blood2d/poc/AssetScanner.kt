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
    private val deferredPages = HashMap<Int, ManifestPage>()
    private val loadedSlots = HashSet<Int>()

    private fun uploadPage(assets: AssetManager, renderer: RendererBackend, p: ManifestPage): Boolean {
        val linear = p.filter.equals("linear", ignoreCase = true)
        if (p.format.equals("astc_4x4", ignoreCase = true) || p.format.equals("etc2_rgba8", ignoreCase = true)) {
            val ktx = try {
                assets.open(p.file).use { it.readBytes() }
            } catch (_: FileNotFoundException) {
                null
            }
            if (ktx != null) {
                val payload = stripKtx1Header(ktx)
                if (payload != null && renderer.uploadCompressed(p.slot, p.width, p.height, p.format, payload, linear = linear)) {
                    loadedSlots.add(p.slot)
                    Log.i(TAG, "Uploaded compressed page '${p.file}' (${p.format}, ${payload.size} B) slot=${p.slot}")
                    return true
                }
            }
            val fb = p.fallback
            if (fb != null) {
                Log.w(TAG, "Falling back to PNG '$fb' for page slot=${p.slot} (format=${p.format} unavailable)")
                return uploadPngPage(assets, renderer, p.slot, fb, p.width, p.height, linear)
            }
            throw IllegalStateException("Compressed page '${p.file}' (${p.format}) failed and has no PNG fallback.")
        }
        return uploadPngPage(assets, renderer, p.slot, p.file, p.width, p.height, linear)
    }

    private fun uploadPngPage(
        assets: AssetManager,
        renderer: RendererBackend,
        slot: Int,
        file: String,
        expectedW: Int,
        expectedH: Int,
        linear: Boolean,
    ): Boolean {
        val bitmap = try {
            TextureLoader.loadAsset(assets, file)
        } catch (_: FileNotFoundException) {
            throw IllegalStateException("Manifest references missing atlas page '$file'. Re-run asset packer.")
        }
        if (bitmap.width != expectedW || bitmap.height != expectedH) {
            val actual = "${bitmap.width}x${bitmap.height}"
            bitmap.recycle()
            throw IllegalStateException(
                "Atlas page '$file' dimensions mismatch: decoded $actual, manifest expects ${expectedW}x${expectedH}"
            )
        }
        val rgba = bitmapToRgba(bitmap)
        bitmap.recycle()
        if (!renderer.uploadRgba(slot, expectedW, expectedH, rgba, linear = linear)) {
            throw IllegalStateException("Failed to upload atlas page '$file' to GPU slot=$slot")
        }
        loadedSlots.add(slot)
        return true
    }

    /** Loads a deferred (`"preload": false`) atlas page on demand (multi-page streaming). */
    fun ensurePageLoaded(assets: AssetManager, renderer: RendererBackend, slot: Int): Boolean {
        if (loadedSlots.contains(slot)) return true
        val page = deferredPages[slot] ?: return false
        return uploadPage(assets, renderer, page)
    }

    /** Releases a loaded page slot so memory can be reclaimed on multi-page worlds. */
    fun unloadPage(renderer: RendererBackend, slot: Int) {
        if (loadedSlots.remove(slot)) {
            renderer.releaseTexture(slot)
        }
    }

    private fun stripKtx1Header(data: ByteArray): ByteArray? {
        if (data.size < 68) return null
        val magic = byteArrayOf(0xAB.toByte(), 0x4B, 0x54, 0x58, 0x20, 0x31, 0x31, 0xBB.toByte(), 0x0D, 0x0A, 0x1A, 0x0A)
        for (i in magic.indices) {
            if (data[i] != magic[i]) return null
        }
        val bb = ByteBuffer.wrap(data).order(java.nio.ByteOrder.LITTLE_ENDIAN)
        val bytesOfKeyValue = bb.getInt(60)
        val imageSizeOff = 64 + bytesOfKeyValue
        if (imageSizeOff + 4 > data.size) return null
        val imageSize = bb.getInt(imageSizeOff)
        val start = imageSizeOff + 4
        if (imageSize <= 0 || start + imageSize > data.size) return null
        return data.copyOfRange(start, start + imageSize)
    }

    fun uploadAll(
        assets: AssetManager,
        renderer: RendererBackend,
        onProgress: ((completed: Int, total: Int, label: String) -> Unit)? = null,
    ): String {
        val manifest = AssetManifest.read(assets)
        deferredPages.clear()
        loadedSlots.clear()
        val totalSteps = manifest.pages.size + manifest.assets.size + manifest.fonts.size
        if (totalSteps == 0) {
            Log.i(TAG, "Manifest loaded: no image, font, or atlas entries")
            return "none"
        }

        // Optionally load a bundled GLES3 custom fragment shader when present.
        try {
            val customFrag = assets.open("shaders/custom.gles3.frag").bufferedReader().use { it.readText() }
            if (renderer.setCustomFragmentShader(customFrag)) {
                Log.i(TAG, "Loaded custom GLES3 fragment shader")
            }
        } catch (_: FileNotFoundException) {
            // Optional hook — ignore when not bundled.
        }

        var done = 0
        var totalFrames = 0

        // 1. Upload preloaded atlas pages to their assigned GPU slots (slot 0 stays white quad).
        //    Pages with `"preload": false` are kept in `deferredPages` for on-demand streaming.
        var deferredCount = 0
        for (p in manifest.pages) {
            if (p.slot <= 0 || p.slot >= MAX_TEXTURE_SLOTS) {
                throw IllegalStateException(
                    "Manifest page '${p.file}' has invalid GPU slot=${p.slot} (must be 1..${MAX_TEXTURE_SLOTS - 1})"
                )
            }
            if (p.preload) {
                uploadPage(assets, renderer, p)
            } else {
                deferredPages[p.slot] = p
                deferredCount += 1
                Log.i(TAG, "Deferred atlas page '${p.file}' slot=${p.slot} for on-demand streaming")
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

        // 3. Register offline-computed proportional font metrics (advances + horizontal offsets).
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
                offsets = fm.offsets,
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
            val suffix = if (deferredCount > 0) ", ${deferredCount} streamed" else ""
            "atlas ${manifest.pages.size}p (${manifest.assets.size}a/${totalFrames}f$suffix)"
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
