package com.avocado.companion.engine

import android.graphics.Bitmap
import android.graphics.BitmapFactory
import android.graphics.Canvas
import android.graphics.ColorMatrix
import android.graphics.ColorMatrixColorFilter
import android.graphics.Paint
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.withContext
import java.io.ByteArrayOutputStream
import java.io.File
import java.io.FileInputStream
import java.io.FileOutputStream
import java.util.zip.CRC32
import java.util.zip.ZipEntry
import java.util.zip.ZipInputStream
import java.util.zip.ZipOutputStream

data class EpubOptimizationOptions(
    val downscaleImagesForEink: Boolean = true,
    val grayscaleImages: Boolean = true,
    val stripEmbeddedFonts: Boolean = false,
    val maxWidth: Int = 684,
    val maxHeight: Int = 1216,
    val overrideTitle: String? = null,
    val overrideAuthor: String? = null,
    val overrideSeries: String? = null,
    val overrideSeriesIndex: Float? = null,
    val overrideGenresCsv: String? = null
)

data class EpubProbeResult(
    val title: String,
    val author: String,
    val series: String,
    val genres: String,
    val coverBytes: ByteArray?
)

data class EpubOptimizationResult(
    val outputFile: File,
    val originalBytes: Long,
    val optimizedBytes: Long,
    val imagesOptimized: Int,
    val fontsStripped: Int,
    val probedTitle: String,
    val probedAuthor: String,
    val probedSeries: String,
    val probedGenres: String
)

object EpubOptimizer {

    fun probeMetaAndCover(inputFile: File): EpubProbeResult? = runCatching {
        java.util.zip.ZipFile(inputFile).use { zip ->
            val containerXml = zip.getEntry("META-INF/container.xml")
                ?.let { zip.getInputStream(it).bufferedReader(Charsets.UTF_8).readText() }.orEmpty()
            val opfPath = Regex("""full-path=["']([^"']+)["']""").find(containerXml)?.groupValues?.getOrNull(1)
                ?: zip.entries().asSequence().firstOrNull { it.name.endsWith(".opf", true) }?.name
                ?: return@runCatching null
            val opfEntry = zip.getEntry(opfPath) ?: return@runCatching null
            val opfStr = zip.getInputStream(opfEntry).bufferedReader(Charsets.UTF_8).readText()
            val opfDir = opfPath.substringBeforeLast('/', "")

            val title = extractTag(opfStr, "dc:title").ifBlank { inputFile.nameWithoutExtension }
            val author = extractTag(opfStr, "dc:creator").ifBlank { "Unknown Author" }
            val series = Regex("""name=["']calibre:series["'][^>]*content=["']([^"']+)["']""", RegexOption.IGNORE_CASE)
                .find(opfStr)?.groupValues?.getOrNull(1).orEmpty()
            val genres = Regex("""<dc:subject[^>]*>(.*?)</dc:subject>""", setOf(RegexOption.IGNORE_CASE, RegexOption.DOT_MATCHES_ALL))
                .findAll(opfStr).map { it.groupValues[1].replace(Regex("<[^>]+>"), "").trim() }
                .filter { it.isNotBlank() }.distinct().take(4).joinToString(", ")

            val coverId = Regex("""name=["']cover["'][^>]*content=["']([^"']+)["']""", RegexOption.IGNORE_CASE)
                .find(opfStr)?.groupValues?.getOrNull(1)
            val coverHref = Regex("""<item\b[^>]*properties=["'][^"']*cover-image[^"']*["'][^>]*href=["']([^"']+)["']""", RegexOption.IGNORE_CASE)
                .find(opfStr)?.groupValues?.getOrNull(1)
                ?: coverId?.let { cid ->
                    Regex("""<item\b[^>]*id=["']${Regex.escape(cid)}["'][^>]*href=["']([^"']+)["']""", RegexOption.IGNORE_CASE)
                        .find(opfStr)?.groupValues?.getOrNull(1)
                        ?: Regex("""<item\b[^>]*href=["']([^"']+)["'][^>]*id=["']${Regex.escape(cid)}["']""", RegexOption.IGNORE_CASE)
                            .find(opfStr)?.groupValues?.getOrNull(1)
                }
            val coverBytes = coverHref?.let { rawHref ->
                val cleanHref = EpubReaderEngine.decodeHref(rawHref.substringBefore('#'))
                val full = EpubReaderEngine.resolveZipPath(opfDir, cleanHref)
                val ent = zip.getEntry(full) ?: zip.getEntry(cleanHref)
                ent?.takeIf { it.size <= 6L * 1024L * 1024L }?.let { ce ->
                    zip.getInputStream(ce).use { inp ->
                        val data = inp.readBytes()
                        data.takeIf { it.size <= 6 * 1024 * 1024 }
                    }
                }
            }
            EpubProbeResult(title, author, series, genres, coverBytes)
        }
    }.getOrNull()

    suspend fun optimizeEpub(
        inputFile: File,
        outputFile: File,
        opts: EpubOptimizationOptions
    ): EpubOptimizationResult = withContext(Dispatchers.IO) {
        val origSize = inputFile.length()
        var imagesOptimized = 0
        var fontsStripped = 0
        var opfPath = ""
        var title = inputFile.nameWithoutExtension
        var author = "Unknown Author"
        var series = opts.overrideSeries.orEmpty()
        var genres = opts.overrideGenresCsv.orEmpty()

        // Pass 1: discover OPF path from META-INF/container.xml
        ZipInputStream(FileInputStream(inputFile)).use { zis ->
            var e = zis.nextEntry
            while (e != null) {
                if (e.name == "META-INF/container.xml") {
                    val xml = zis.readBytes().toString(Charsets.UTF_8)
                    val m = Regex("""full-path=["']([^"']+)["']""").find(xml)
                    if (m != null) opfPath = m.groupValues[1]
                    break
                }
                e = zis.nextEntry
            }
        }

        // Pass 2: stream entries straight to output ZIP (zero full-EPUB RAM buffering pool)
        val tmpOut = File(outputFile.parentFile, outputFile.name + ".tmp")
        val preMimetypeHold = mutableListOf<Pair<String, ByteArray>>()
        var mimetypeWritten = false
        val copyBuf = ByteArray(16384)

        fun writeStoredMimetype(zos: ZipOutputStream, mt: ByteArray) {
            val mtEntry = ZipEntry("mimetype").apply {
                method = ZipEntry.STORED
                size = mt.size.toLong()
                compressedSize = mt.size.toLong()
                crc = CRC32().apply { update(mt) }.value
            }
            zos.putNextEntry(mtEntry)
            zos.write(mt)
            zos.closeEntry()
            mimetypeWritten = true
            for ((hn, hbytes) in preMimetypeHold) {
                zos.putNextEntry(ZipEntry(hn))
                zos.write(hbytes)
                zos.closeEntry()
            }
            preMimetypeHold.clear()
        }

        ZipOutputStream(FileOutputStream(tmpOut)).use { zos ->
            ZipInputStream(FileInputStream(inputFile)).use { zis ->
                var entry = zis.nextEntry
                while (entry != null) {
                    val name = entry.name
                    val lower = name.lowercase()
                    if (!entry.isDirectory) {
                        val isFont = opts.stripEmbeddedFonts &&
                            (lower.endsWith(".ttf") || lower.endsWith(".otf") || lower.endsWith(".woff") || lower.endsWith(".woff2"))
                        val isOpf = name == opfPath || (opfPath.isEmpty() && lower.endsWith(".opf"))
                        val isImg = opts.downscaleImagesForEink &&
                            (lower.endsWith(".jpg") || lower.endsWith(".jpeg") || lower.endsWith(".png"))

                        when {
                            name == "mimetype" -> {
                                val mt = zis.readBytes()
                                if (!mimetypeWritten) writeStoredMimetype(zos, mt)
                            }
                            isFont -> {
                                fontsStripped++
                            }
                            isOpf || isImg || !mimetypeWritten -> {
                                val raw = zis.readBytes()
                                val outData: ByteArray = when {
                                    isOpf -> {
                                        val opfStr = raw.toString(Charsets.UTF_8)
                                        title = extractTag(opfStr, "dc:title").ifBlank { title }
                                        author = extractTag(opfStr, "dc:creator").ifBlank { author }
                                        if (series.isBlank()) {
                                            series = Regex("""name=["']calibre:series["'][^>]*content=["']([^"']+)["']""", RegexOption.IGNORE_CASE)
                                                .find(opfStr)?.groupValues?.getOrNull(1).orEmpty()
                                        }
                                        patchOpfMetadata(opfStr, opts).toByteArray(Charsets.UTF_8)
                                    }
                                    isImg -> {
                                        val reencoded = optimizeImageBytes(raw, opts.maxWidth, opts.maxHeight, opts.grayscaleImages, lower.endsWith(".png"))
                                        if (reencoded != null && reencoded.size < raw.size) {
                                            imagesOptimized++
                                            reencoded
                                        } else raw
                                    }
                                    else -> raw
                                }
                                if (mimetypeWritten) {
                                    zos.putNextEntry(ZipEntry(name))
                                    zos.write(outData)
                                    zos.closeEntry()
                                } else {
                                    preMimetypeHold += name to outData
                                }
                            }
                            else -> {
                                zos.putNextEntry(ZipEntry(name))
                                while (true) {
                                    val n = zis.read(copyBuf)
                                    if (n <= 0) break
                                    zos.write(copyBuf, 0, n)
                                }
                                zos.closeEntry()
                            }
                        }
                    }
                    entry = zis.nextEntry
                }
            }
            if (!mimetypeWritten) {
                writeStoredMimetype(zos, "application/epub+zip".toByteArray(Charsets.US_ASCII))
            }
        }
        if (!tmpOut.renameTo(outputFile)) {
            tmpOut.copyTo(outputFile, overwrite = true)
            tmpOut.delete()
        }

        EpubOptimizationResult(
            outputFile = outputFile,
            originalBytes = origSize,
            optimizedBytes = outputFile.length(),
            imagesOptimized = imagesOptimized,
            fontsStripped = fontsStripped,
            probedTitle = opts.overrideTitle?.takeIf { it.isNotBlank() } ?: title,
            probedAuthor = opts.overrideAuthor?.takeIf { it.isNotBlank() } ?: author,
            probedSeries = series,
            probedGenres = genres
        )
    }

    suspend fun optimizeWallpaperForEink(inputBytes: ByteArray, isPng: Boolean = false): ByteArray =
        withContext(Dispatchers.IO) {
            val opts = BitmapFactory.Options().apply { inPreferredConfig = Bitmap.Config.ARGB_8888 }
            val src = BitmapFactory.decodeByteArray(inputBytes, 0, inputBytes.size, opts)
                ?: return@withContext inputBytes
            val targetW = 684
            val targetH = 1216
            val scale = maxOf(targetW.toFloat() / src.width, targetH.toFloat() / src.height)
            val scaledW = (src.width * scale).toInt().coerceAtLeast(targetW)
            val scaledH = (src.height * scale).toInt().coerceAtLeast(targetH)
            val scaled = Bitmap.createScaledBitmap(src, scaledW, scaledH, true)
            val xOff = ((scaledW - targetW) / 2).coerceAtLeast(0)
            val yOff = ((scaledH - targetH) / 2).coerceAtLeast(0)
            val cropped = Bitmap.createBitmap(scaled, xOff, yOff, targetW, targetH)
            val gray = toGrayscaleBitmap(cropped)
            if (scaled != src) scaled.recycle()
            if (cropped != scaled) cropped.recycle()
            src.recycle()
            ByteArrayOutputStream().use { bos ->
                gray.compress(if (isPng) Bitmap.CompressFormat.PNG else Bitmap.CompressFormat.JPEG, 86, bos)
                gray.recycle()
                bos.toByteArray()
            }
        }

    private fun optimizeImageBytes(
        raw: ByteArray,
        maxW: Int,
        maxH: Int,
        grayscale: Boolean,
        isPng: Boolean
    ): ByteArray? {
        if (raw.size < 40_000) return null
        val bounds = BitmapFactory.Options().apply { inJustDecodeBounds = true }
        BitmapFactory.decodeByteArray(raw, 0, raw.size, bounds)
        if (bounds.outWidth <= 0 || bounds.outHeight <= 0) return null
        if (bounds.outWidth <= maxW && bounds.outHeight <= maxH && raw.size <= 160_000 && !grayscale) return null

        var sample = 1
        while ((bounds.outWidth / sample) > maxW * 2 || (bounds.outHeight / sample) > maxH * 2) {
            sample *= 2
        }
        val decOpts = BitmapFactory.Options().apply { inSampleSize = sample }
        val bmp = BitmapFactory.decodeByteArray(raw, 0, raw.size, decOpts) ?: return null

        val ratio = minOf(maxW.toFloat() / bmp.width, maxH.toFloat() / bmp.height, 1f)
        val nw = (bmp.width * ratio).toInt().coerceAtLeast(1)
        val nh = (bmp.height * ratio).toInt().coerceAtLeast(1)
        val resized = if (nw != bmp.width || nh != bmp.height) {
            Bitmap.createScaledBitmap(bmp, nw, nh, true).also { bmp.recycle() }
        } else bmp

        val finalBmp = if (grayscale) toGrayscaleBitmap(resized).also { resized.recycle() } else resized
        return ByteArrayOutputStream().use { bos ->
            finalBmp.compress(if (isPng) Bitmap.CompressFormat.PNG else Bitmap.CompressFormat.JPEG, 82, bos)
            finalBmp.recycle()
            bos.toByteArray()
        }
    }

    private fun toGrayscaleBitmap(src: Bitmap): Bitmap {
        val out = Bitmap.createBitmap(src.width, src.height, Bitmap.Config.ARGB_8888)
        val canvas = Canvas(out)
        val cm = ColorMatrix().apply { setSaturation(0f) }
        val paint = Paint().apply { colorFilter = ColorMatrixColorFilter(cm) }
        canvas.drawBitmap(src, 0f, 0f, paint)
        return out
    }

    private fun extractTag(xml: String, tag: String): String {
        val m = Regex("""<$tag[^>]*>(.*?)</$tag>""", setOf(RegexOption.IGNORE_CASE, RegexOption.DOT_MATCHES_ALL))
            .find(xml) ?: return ""
        return m.groupValues[1].replace(Regex("<[^>]+>"), "").trim()
    }

    private fun escapeXml(s: String): String =
        s.replace("&", "&amp;").replace("<", "&lt;").replace(">", "&gt;").replace("\"", "&quot;")

    fun patchOpfMetadata(opf: String, opts: EpubOptimizationOptions): String {
        var out = opf
        if (!opts.overrideTitle.isNullOrBlank()) {
            val t = escapeXml(opts.overrideTitle)
            out = if (out.contains("<dc:title", ignoreCase = true)) {
                out.replace(Regex("""<dc:title([^>]*)>.*?</dc:title>""", setOf(RegexOption.IGNORE_CASE, RegexOption.DOT_MATCHES_ALL)), "<dc:title$1>$t</dc:title>")
            } else {
                out.replace("</metadata>", "  <dc:title>$t</dc:title>\n  </metadata>", ignoreCase = true)
            }
        }
        if (!opts.overrideAuthor.isNullOrBlank()) {
            val a = escapeXml(opts.overrideAuthor)
            out = if (out.contains("<dc:creator", ignoreCase = true)) {
                out.replace(Regex("""<dc:creator([^>]*)>.*?</dc:creator>""", setOf(RegexOption.IGNORE_CASE, RegexOption.DOT_MATCHES_ALL)), "<dc:creator$1>$a</dc:creator>")
            } else {
                out.replace("</metadata>", "  <dc:creator>$a</dc:creator>\n  </metadata>", ignoreCase = true)
            }
        }
        val extraMeta = buildString {
            if (!opts.overrideSeries.isNullOrBlank() && !out.contains("calibre:series", ignoreCase = true)) {
                append("    <meta name=\"calibre:series\" content=\"${escapeXml(opts.overrideSeries)}\"/>\n")
                if (opts.overrideSeriesIndex != null && opts.overrideSeriesIndex > 0f) {
                    append("    <meta name=\"calibre:series_index\" content=\"${opts.overrideSeriesIndex}\"/>\n")
                }
            }
            if (!opts.overrideGenresCsv.isNullOrBlank()) {
                for (g in opts.overrideGenresCsv.split(",").map { it.trim() }.filter { it.isNotEmpty() }.take(4)) {
                    if (!out.contains(g, ignoreCase = true)) {
                        append("    <dc:subject>${escapeXml(g)}</dc:subject>\n")
                    }
                }
            }
        }
        if (extraMeta.isNotEmpty()) {
            out = out.replace("</metadata>", "$extraMeta  </metadata>", ignoreCase = true)
        }
        return out
    }
}
