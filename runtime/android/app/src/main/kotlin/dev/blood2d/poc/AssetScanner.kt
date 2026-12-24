package dev.blood2d.poc

import android.content.res.AssetManager
import android.graphics.Bitmap
import android.util.Log
import java.nio.ByteBuffer

/**
 * Discovers all image/sprite assets under `assets/`, shelf-packs compatible sprites into a
 * single power-of-two RGBA8 texture atlas on GPU slot 1 (with 1 px edge extrusion), and
 * spills oversized images into standalone slots 2..31. Slot 0 stays the 1x1 white quad texture.
 *
 * `.ase` / `.aseprite` files are decoded directly by Blood; standard image formats
 * (PNG, JPEG, WebP, GIF, BMP, HEIF) go through Android BitmapFactory.
 */
object AssetScanner {
    private const val TAG = "Blood2D"
    private const val MAX_TEXTURE_SLOTS = 32
    private const val ATLAS_SLOT = 1
    private const val ATLAS_PADDING = 1
    private const val MAX_ATLAS_DIM = 2048
    private const val MAX_PACKABLE_DIM = 1024
    private val SYSTEM_ASSET_DIRS = setOf("images", "webkit", "sfx")
    private val IMAGE_EXTENSIONS = listOf(
        ".aseprite", ".ase", ".png", ".jpg", ".jpeg", ".webp", ".gif", ".bmp", ".heif", ".heic"
    )

    private class LoadedSprite(
        val path: String,
        val stripWidth: Int,
        val frameWidth: Int,
        val height: Int,
        val frameCount: Int,
        val frameDurationMs: Int,
        val loopMode: Int,
        val rgba: ByteArray,
    )

    private class Placement(val sprite: LoadedSprite, val x: Int, val y: Int)

    fun uploadAll(assets: AssetManager, renderer: RendererBackend): String {
        val discovered = ArrayList<String>()
        collect(assets, "", discovered)
        discovered.sort()

        val loaded = ArrayList<LoadedSprite>()
        for (path in discovered) {
            val lower = path.lowercase()
            if (lower.endsWith(".aseprite") || lower.endsWith(".ase")) {
                val aseBytes = assets.open(path).use { it.readBytes() }
                val decoded = BloodBridge.decodeAseprite(aseBytes)
                if (decoded != null) {
                    loaded.add(
                        LoadedSprite(
                            path = path,
                            stripWidth = decoded.stripWidth,
                            frameWidth = decoded.frameWidth,
                            height = decoded.height,
                            frameCount = decoded.frameCount,
                            frameDurationMs = decoded.frameDurationMs,
                            loopMode = decoded.loopMode,
                            rgba = decoded.rgba,
                        )
                    )
                } else {
                    Log.w(TAG, "Failed to decode Aseprite asset: $path")
                }
            } else {
                val bitmap = TextureLoader.loadAsset(assets, path)
                val rgba = bitmapToRgba(bitmap)
                loaded.add(
                    LoadedSprite(
                        path = path,
                        stripWidth = bitmap.width,
                        frameWidth = bitmap.width,
                        height = bitmap.height,
                        frameCount = 1,
                        frameDurationMs = 0,
                        loopMode = 0,
                        rgba = rgba,
                    )
                )
                bitmap.recycle()
            }
        }

        if (loaded.isEmpty()) return "none"

        val isLinearAsset = { p: String ->
            val l = p.lowercase()
            l.endsWith("_sdf.png") || l.endsWith(".sdf.png")
        }

        val candidates = loaded
            .filter { !isLinearAsset(it.path) && it.stripWidth <= MAX_PACKABLE_DIM && it.height <= MAX_PACKABLE_DIM }
            .sortedWith(compareByDescending<LoadedSprite> { it.height }.thenBy { it.path })

        val overflow = ArrayList<LoadedSprite>(
            loaded.filter { isLinearAsset(it.path) || it.stripWidth > MAX_PACKABLE_DIM || it.height > MAX_PACKABLE_DIM }
        )

        var atlasW = 0
        var atlasH = 0
        var packed = emptyList<Placement>()
        if (candidates.size >= 2) {
            val plan = tryPackSmallest(candidates)
            if (plan != null) {
                atlasW = plan.first
                atlasH = plan.second
                packed = plan.third
            } else {
                // Pack as many as fit into MAX_ATLAS_DIM; spill the rest to standalone slots.
                val partial = packInto(candidates, MAX_ATLAS_DIM, MAX_ATLAS_DIM)
                if (partial.placed.size >= 2) {
                    atlasW = MAX_ATLAS_DIM
                    atlasH = MAX_ATLAS_DIM
                    packed = partial.placed
                    overflow.addAll(partial.skipped)
                } else {
                    overflow.addAll(candidates)
                }
            }
        } else {
            overflow.addAll(candidates)
        }

        var nextSlot = ATLAS_SLOT
        var summary = "none"
        if (packed.isNotEmpty()) {
            val atlas = ByteArray(atlasW * atlasH * 4)
            for (pl in packed) {
                blitWithExtrude(atlas, atlasW, atlasH, pl.x, pl.y, pl.sprite.rgba, pl.sprite.stripWidth, pl.sprite.height)
            }
            renderer.uploadRgba(ATLAS_SLOT, atlasW, atlasH, atlas)
            for (pl in packed) {
                val s = pl.sprite
                val u0 = pl.x.toFloat() / atlasW.toFloat()
                val v0 = pl.y.toFloat() / atlasH.toFloat()
                val u1 = (pl.x + s.stripWidth).toFloat() / atlasW.toFloat()
                val v1 = (pl.y + s.height).toFloat() / atlasH.toFloat()
                val rc = BloodBridge.registerAsset(
                    path = s.path,
                    slot = ATLAS_SLOT,
                    width = s.frameWidth,
                    height = s.height,
                    frameCount = s.frameCount,
                    frameDurationMs = s.frameDurationMs,
                    loopMode = s.loopMode,
                    u0 = u0,
                    v0 = v0,
                    u1 = u1,
                    v1 = v1,
                )
                Log.i(
                    TAG,
                    "Atlas slot=$ATLAS_SLOT -> ${s.path} (${pl.x},${pl.y} ${s.stripWidth}x${s.height} " +
                        "frames=${s.frameCount} durMs=${s.frameDurationMs} reg=$rc)"
                )
            }
            Log.i(TAG, "Packed ${packed.size} sprites into ${atlasW}x${atlasH} atlas (${atlas.size / 1024} KB)")
            summary = "atlas ${atlasW}x${atlasH} (${packed.size} sprites)"
            nextSlot = ATLAS_SLOT + 1
        }

        for (s in overflow.sortedBy { it.path }) {
            if (nextSlot >= MAX_TEXTURE_SLOTS) {
                Log.w(TAG, "Texture slot limit ($MAX_TEXTURE_SLOTS) reached; skipping ${s.path}")
                break
            }
            val linear = isLinearAsset(s.path)
            renderer.uploadRgba(nextSlot, s.stripWidth, s.height, s.rgba, linear = linear)
            val rc = BloodBridge.registerAsset(
                path = s.path,
                slot = nextSlot,
                width = s.frameWidth,
                height = s.height,
                frameCount = s.frameCount,
                frameDurationMs = s.frameDurationMs,
                loopMode = s.loopMode,
            )
            Log.i(TAG, "Asset slot=$nextSlot -> ${s.path} (${s.stripWidth}x${s.height} frames=${s.frameCount} linear=$linear reg=$rc)")
            if (summary == "none") summary = "${s.path} (${s.frameCount}f)"
            nextSlot += 1
        }

        return if (overflow.isNotEmpty() && packed.isNotEmpty()) "$summary + ${overflow.size}" else summary
    }

    private class PackResult(val placed: List<Placement>, val skipped: List<LoadedSprite>)

    private fun tryPackSmallest(sprites: List<LoadedSprite>): Triple<Int, Int, List<Placement>>? {
        val dims = intArrayOf(64, 128, 256, 512, 1024, 2048)
        for (h in dims) {
            for (w in dims) {
                if (w < h / 2 || h < w / 2) continue
                val res = packInto(sprites, w, h)
                if (res.skipped.isEmpty()) {
                    return Triple(w, h, res.placed)
                }
            }
        }
        return null
    }

    private fun packInto(sprites: List<LoadedSprite>, atlasW: Int, atlasH: Int): PackResult {
        val placed = ArrayList<Placement>(sprites.size)
        val skipped = ArrayList<LoadedSprite>()
        var cx = ATLAS_PADDING
        var cy = ATLAS_PADDING
        var rowH = 0
        for (s in sprites) {
            val w = s.stripWidth
            val h = s.height
            if (w + ATLAS_PADDING * 2 > atlasW || h + ATLAS_PADDING * 2 > atlasH) {
                skipped.add(s)
                continue
            }
            if (cx + w + ATLAS_PADDING > atlasW) {
                cx = ATLAS_PADDING
                cy += rowH + ATLAS_PADDING
                rowH = 0
            }
            if (cy + h + ATLAS_PADDING > atlasH) {
                skipped.add(s)
                continue
            }
            placed.add(Placement(s, cx, cy))
            cx += w + ATLAS_PADDING
            if (h > rowH) rowH = h
        }
        return PackResult(placed, skipped)
    }

    private fun blitWithExtrude(
        dst: ByteArray,
        atlasW: Int,
        atlasH: Int,
        dstX: Int,
        dstY: Int,
        src: ByteArray,
        srcW: Int,
        srcH: Int,
    ) {
        val rowBytes = srcW * 4
        for (y in 0 until srcH) {
            val si = y * rowBytes
            val di = ((dstY + y) * atlasW + dstX) * 4
            System.arraycopy(src, si, dst, di, rowBytes)
        }
        if (dstY > 0) {
            System.arraycopy(src, 0, dst, ((dstY - 1) * atlasW + dstX) * 4, rowBytes)
        }
        if (dstY + srcH < atlasH) {
            System.arraycopy(src, (srcH - 1) * rowBytes, dst, ((dstY + srcH) * atlasW + dstX) * 4, rowBytes)
        }
        for (y in 0 until srcH) {
            if (dstX > 0) {
                val si = y * rowBytes
                val di = ((dstY + y) * atlasW + dstX - 1) * 4
                System.arraycopy(src, si, dst, di, 4)
            }
            if (dstX + srcW < atlasW) {
                val si = y * rowBytes + (srcW - 1) * 4
                val di = ((dstY + y) * atlasW + dstX + srcW) * 4
                System.arraycopy(src, si, dst, di, 4)
            }
        }
    }

    private fun bitmapToRgba(bitmap: Bitmap): ByteArray {
        val argb = if (bitmap.config == Bitmap.Config.ARGB_8888) bitmap else bitmap.copy(Bitmap.Config.ARGB_8888, false)
        val out = ByteArray(argb.width * argb.height * 4)
        argb.copyPixelsToBuffer(ByteBuffer.wrap(out))
        if (argb !== bitmap) argb.recycle()
        return out
    }

    private fun collect(assets: AssetManager, dir: String, out: MutableList<String>) {
        val entries = assets.list(dir) ?: return
        for (name in entries) {
            if (dir.isEmpty() && name in SYSTEM_ASSET_DIRS) continue
            val path = if (dir.isEmpty()) name else "$dir/$name"
            val children = assets.list(path)
            if (children != null && children.isNotEmpty()) {
                collect(assets, path, out)
            } else if (IMAGE_EXTENSIONS.any { name.lowercase().endsWith(it) }) {
                out.add(path)
            }
        }
    }
}