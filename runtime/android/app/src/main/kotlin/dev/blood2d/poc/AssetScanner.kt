package dev.blood2d.poc

import android.content.res.AssetManager
import android.util.Log

/**
 * Discovers and uploads all image/sprite assets under `assets/` into texture slots 1..N
 * (sorted deterministically by path; slot 0 stays the 1x1 white texture for solid quads).
 *
 * `.ase` / `.aseprite` files are decoded directly by Blood; standard image formats
 * (PNG, JPEG, WebP, GIF, BMP, HEIF) go through Android BitmapFactory.
 */
object AssetScanner {
    private const val TAG = "Blood2D"
    private const val MAX_TEXTURE_SLOTS = 32
    private val SYSTEM_ASSET_DIRS = setOf("images", "webkit", "sfx")
    private val IMAGE_EXTENSIONS = listOf(
        ".aseprite", ".ase", ".png", ".jpg", ".jpeg", ".webp", ".gif", ".bmp", ".heif", ".heic"
    )

    fun uploadAll(assets: AssetManager, renderer: RendererBackend): String {
        val discovered = ArrayList<String>()
        collect(assets, "", discovered)
        discovered.sort()

        var nextSlot = 1
        var firstSummary = "none"
        for (path in discovered) {
            if (nextSlot >= MAX_TEXTURE_SLOTS) {
                Log.w(TAG, "Texture slot limit ($MAX_TEXTURE_SLOTS) reached; skipping $path")
                break
            }
            val lower = path.lowercase()
            if (lower.endsWith(".aseprite") || lower.endsWith(".ase")) {
                val aseBytes = assets.open(path).use { it.readBytes() }
                val decoded = BloodBridge.decodeAseprite(aseBytes)
                if (decoded != null) {
                    renderer.uploadRgba(nextSlot, decoded.stripWidth, decoded.height, decoded.rgba)
                    val regRc = BloodBridge.registerAsset(
                        path = path,
                        slot = nextSlot,
                        width = decoded.frameWidth,
                        height = decoded.height,
                        frameCount = decoded.frameCount,
                        frameDurationMs = decoded.frameDurationMs,
                        loopMode = decoded.loopMode,
                    )
                    val summary = "$path (${decoded.frameCount}f ${decoded.frameDurationMs}ms)"
                    if (nextSlot == 1) firstSummary = summary
                    Log.i(
                        TAG,
                        "Asset slot=$nextSlot -> $path (Blood Aseprite ${decoded.stripWidth}x${decoded.height} " +
                            "frames=${decoded.frameCount} durMs=${decoded.frameDurationMs} loop=${decoded.loopMode} reg=$regRc)"
                    )
                    nextSlot += 1
                } else {
                    Log.w(TAG, "Failed to decode Aseprite asset: $path")
                }
            } else {
                val bitmap = TextureLoader.loadAsset(assets, path)
                renderer.uploadTexture(nextSlot, bitmap)
                val regRc = BloodBridge.registerAsset(
                    path = path,
                    slot = nextSlot,
                    width = bitmap.width,
                    height = bitmap.height,
                )
                val summary = "$path (${bitmap.width}x${bitmap.height})"
                if (nextSlot == 1) firstSummary = summary
                Log.i(TAG, "Asset slot=$nextSlot -> $path (Bitmap ${bitmap.width}x${bitmap.height} reg=$regRc)")
                bitmap.recycle()
                nextSlot += 1
            }
        }
        val count = nextSlot - 1
        return if (count <= 1) firstSummary else "$count assets ($firstSummary, ...)"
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
