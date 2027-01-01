package com.avocado.companion.engine

import android.content.Context
import android.graphics.Bitmap
import android.graphics.BitmapFactory
import android.util.LruCache
import androidx.compose.ui.graphics.ImageBitmap
import androidx.compose.ui.graphics.asImageBitmap
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.withContext
import java.io.File

/**
 * Reliable cached decoder for E-Ink wallpapers and 4-bit/8-bit/24-bit BMP screenshots.
 * Falls back to a pure-Kotlin BMP decoder if Android BitmapFactory rejects 4bpp palettes.
 */
object MediaImageDecoder {

    private val memCache = object : LruCache<String, Bitmap>(24 * 1024 * 1024) {
        override fun sizeOf(key: String, value: Bitmap): Int = value.byteCount.coerceAtLeast(1024)
    }

    suspend fun loadOrDecode(
        context: Context,
        cacheKey: String,
        sizeHintKb: Long = 0L,
        maxDim: Int = 1600,
        forceRefresh: Boolean = false,
        fetcher: suspend () -> ByteArray?
    ): ImageBitmap? = withContext(Dispatchers.IO) {
        val dir = File(context.filesDir, "media_cache").apply { mkdirs() }
        val safeKey = "${cacheKey}_s$sizeHintKb".replace(Regex("[^a-zA-Z0-9._-]"), "_")
        val memKey = "${safeKey}_$maxDim"
        if (!forceRefresh) {
            memCache.get(memKey)?.let { return@withContext it.asImageBitmap() }
        }
        val cachedFile = File(dir, safeKey)

        var bytes: ByteArray? = if (!forceRefresh && cachedFile.exists() && cachedFile.length() > 16) {
            runCatching { cachedFile.readBytes() }.getOrNull()
        } else null

        if (bytes == null) {
            bytes = fetcher() ?: return@withContext null
            if (bytes.isNotEmpty()) {
                runCatching { cachedFile.writeBytes(bytes) }
            }
        }
        val decoded = decodeBytes(bytes, maxDim = maxDim) ?: return@withContext null
        memCache.put(memKey, decoded)
        decoded.asImageBitmap()
    }

    fun evict(context: Context, cacheKey: String) {
        val dir = File(context.filesDir, "media_cache")
        val prefix = cacheKey.replace(Regex("[^a-zA-Z0-9._-]"), "_")
        dir.listFiles()?.forEach { f ->
            if (f.name == prefix || f.name.startsWith("${prefix}_s")) f.delete()
        }
        memCache.snapshot().keys.filter { it.startsWith(prefix) }.forEach { memCache.remove(it) }
    }

    fun clearMemoryCache() {
        memCache.evictAll()
    }

    internal data class DecodedBmp(val width: Int, val height: Int, val argbPixels: IntArray)

    fun decodeBytes(bytes: ByteArray, maxDim: Int = 1600): Bitmap? {
        if (bytes.isEmpty()) return null
        val bounds = BitmapFactory.Options().apply { inJustDecodeBounds = true }
        runCatching { BitmapFactory.decodeByteArray(bytes, 0, bytes.size, bounds) }
        if (bounds.outWidth > 0 && bounds.outHeight > 0) {
            var sample = 1
            while ((bounds.outWidth / sample) > maxDim || (bounds.outHeight / sample) > maxDim) {
                sample *= 2
            }
            val opts = BitmapFactory.Options().apply {
                inSampleSize = sample
                inPreferredConfig = Bitmap.Config.RGB_565
            }
            val standard = runCatching { BitmapFactory.decodeByteArray(bytes, 0, bytes.size, opts) }.getOrNull()
            if (standard != null) return standard
        }
        val decoded = decodeBmpToArgbPixels(bytes) ?: return null
        return runCatching {
            val raw = Bitmap.createBitmap(decoded.argbPixels, decoded.width, decoded.height, Bitmap.Config.ARGB_8888)
            if (decoded.width <= maxDim && decoded.height <= maxDim) {
                raw
            } else {
                val scale = minOf(maxDim.toFloat() / decoded.width, maxDim.toFloat() / decoded.height)
                val sw = (decoded.width * scale).toInt().coerceAtLeast(1)
                val sh = (decoded.height * scale).toInt().coerceAtLeast(1)
                Bitmap.createScaledBitmap(raw, sw, sh, true).also { if (it !== raw) raw.recycle() }
            }
        }.getOrNull()
    }

    private fun le16(b: ByteArray, off: Int): Int =
        (b[off].toInt() and 0xFF) or ((b[off + 1].toInt() and 0xFF) shl 8)

    private fun le32(b: ByteArray, off: Int): Int =
        (b[off].toInt() and 0xFF) or
            ((b[off + 1].toInt() and 0xFF) shl 8) or
            ((b[off + 2].toInt() and 0xFF) shl 16) or
            ((b[off + 3].toInt() and 0xFF) shl 24)

    internal fun decodeBmpToArgbPixels(b: ByteArray): DecodedBmp? = runCatching {
        if (b.size < 54 || b[0] != 'B'.code.toByte() || b[1] != 'M'.code.toByte()) return null
        val dataOff = le32(b, 10)
        val dibSize = le32(b, 14)
        val w = le32(b, 18)
        val rawH = le32(b, 22)
        val topDown = rawH < 0
        val h = kotlin.math.abs(rawH)
        val bpp = le16(b, 28)
        val comp = le32(b, 30)
        if (w <= 0 || h <= 0 || w > 4096 || h > 4096 || comp != 0) return null

        val rowStride = ((w * bpp + 31) / 32) * 4
        if (dataOff + rowStride * h > b.size) return null

        val pixels = IntArray(w * h)
        when (bpp) {
            4 -> {
                val palOff = 14 + dibSize
                val pal = IntArray(16) { idx ->
                    val po = palOff + idx * 4
                    if (po + 3 < b.size) {
                        val bl = b[po].toInt() and 0xFF
                        val gr = b[po + 1].toInt() and 0xFF
                        val rd = b[po + 2].toInt() and 0xFF
                        (0xFF shl 24) or (rd shl 16) or (gr shl 8) or bl
                    } else {
                        val g = idx * 17
                        (0xFF shl 24) or (g shl 16) or (g shl 8) or g
                    }
                }
                for (y in 0 until h) {
                    val srcY = if (topDown) y else (h - 1 - y)
                    val rowStart = dataOff + srcY * rowStride
                    val dstRow = y * w
                    var x = 0
                    while (x < w) {
                        val byteVal = b[rowStart + (x ushr 1)].toInt() and 0xFF
                        pixels[dstRow + x] = pal[(byteVal ushr 4) and 0x0F]
                        if (x + 1 < w) {
                            pixels[dstRow + x + 1] = pal[byteVal and 0x0F]
                        }
                        x += 2
                    }
                }
            }
            8 -> {
                val palOff = 14 + dibSize
                val pal = IntArray(256) { idx ->
                    val po = palOff + idx * 4
                    if (po + 3 < b.size) {
                        val bl = b[po].toInt() and 0xFF
                        val gr = b[po + 1].toInt() and 0xFF
                        val rd = b[po + 2].toInt() and 0xFF
                        (0xFF shl 24) or (rd shl 16) or (gr shl 8) or bl
                    } else {
                        (0xFF shl 24) or (idx shl 16) or (idx shl 8) or idx
                    }
                }
                for (y in 0 until h) {
                    val srcY = if (topDown) y else (h - 1 - y)
                    val rowStart = dataOff + srcY * rowStride
                    val dstRow = y * w
                    for (x in 0 until w) {
                        pixels[dstRow + x] = pal[b[rowStart + x].toInt() and 0xFF]
                    }
                }
            }
            24 -> {
                for (y in 0 until h) {
                    val srcY = if (topDown) y else (h - 1 - y)
                    val rowStart = dataOff + srcY * rowStride
                    val dstRow = y * w
                    for (x in 0 until w) {
                        val o = rowStart + x * 3
                        val bl = b[o].toInt() and 0xFF
                        val gr = b[o + 1].toInt() and 0xFF
                        val rd = b[o + 2].toInt() and 0xFF
                        pixels[dstRow + x] = (0xFF shl 24) or (rd shl 16) or (gr shl 8) or bl
                    }
                }
            }
            else -> return null
        }
        DecodedBmp(w, h, pixels)
    }.getOrNull()
}
