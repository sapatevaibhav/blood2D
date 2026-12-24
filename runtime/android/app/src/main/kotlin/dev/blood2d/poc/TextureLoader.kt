package dev.blood2d.poc

import android.content.res.AssetManager
import android.graphics.Bitmap
import android.graphics.BitmapFactory

/**
 * Decodes PNG, JPEG, WebP, GIF, BMP, HEIF, and other Android-supported image assets
 * into ARGB_8888 bitmaps preserving straight alpha for crisp pixel-art sprite rendering.
 */
object TextureLoader {
    fun loadAsset(assets: AssetManager, path: String): Bitmap {
        val options = BitmapFactory.Options().apply {
            inPreferredConfig = Bitmap.Config.ARGB_8888
            inPremultiplied = false
            inScaled = false
        }
        return assets.open(path).use { stream ->
            BitmapFactory.decodeStream(stream, null, options)
                ?: throw IllegalStateException("Failed to decode image asset: $path")
        }
    }
}
