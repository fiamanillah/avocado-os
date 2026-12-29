package com.avocado.companion.engine

import java.io.ByteArrayOutputStream
import java.io.InputStream

/**
 * Shared OPF metadata / cover-href extractor and bounded ZIP stream reader
 * used across USB OTG probing and EPUB optimization.
 */
object EpubOpfHelper {

    data class OpfMetadata(
        val title: String,
        val author: String,
        val language: String,
        val publisher: String,
        val publishYear: String,
        val isbn: String,
        val genresCsv: String,
        val series: String,
        val seriesIndex: Float,
        val description: String,
        val coverHref: String
    )

    fun readBounded(inp: InputStream, maxBytes: Int): ByteArray? {
        val baos = ByteArrayOutputStream(minOf(maxBytes, 8192))
        val buf = ByteArray(4096)
        var total = 0
        while (true) {
            val n = inp.read(buf)
            if (n <= 0) break
            total += n
            if (total > maxBytes) return null
            baos.write(buf, 0, n)
        }
        return baos.toByteArray()
    }

    fun parseContainerOpfPath(containerXml: String): String =
        Regex("""full-path=["']([^"']+)["']""")
            .find(containerXml)?.groupValues?.getOrNull(1).orEmpty()

    fun extractTag(xml: String, tag: String): String =
        Regex("""<$tag\b[^>]*>(.*?)</$tag>""", setOf(RegexOption.IGNORE_CASE, RegexOption.DOT_MATCHES_ALL))
            .find(xml)?.groupValues?.getOrNull(1)
            ?.replace(Regex("<[^>]+>"), "")
            ?.replace(Regex("\\s+"), " ")
            ?.trim().orEmpty()

    fun extractSeries(opfXml: String): Pair<String, Float> {
        val s1 = Regex("""name=["']calibre:series["'][^>]*content=["']([^"']+)["']""", RegexOption.IGNORE_CASE)
            .find(opfXml)?.groupValues?.getOrNull(1)?.trim().orEmpty()
        val s2 = s1.ifBlank {
            Regex("""content=["']([^"']+)["'][^>]*name=["']calibre:series["']""", RegexOption.IGNORE_CASE)
                .find(opfXml)?.groupValues?.getOrNull(1)?.trim().orEmpty()
        }
        val idxStr = Regex("""name=["']calibre:series_index["'][^>]*content=["']([^"']+)["']""", RegexOption.IGNORE_CASE)
            .find(opfXml)?.groupValues?.getOrNull(1)
            ?: Regex("""content=["']([^"']+)["'][^>]*name=["']calibre:series_index["']""", RegexOption.IGNORE_CASE)
                .find(opfXml)?.groupValues?.getOrNull(1)
        return s2 to (idxStr?.toFloatOrNull() ?: 0f)
    }

    fun extractSubjects(opfXml: String, maxCount: Int = 5): String =
        Regex("""<dc:subject(?:\s[^>]*)?>(.*?)</dc:subject>""", setOf(RegexOption.IGNORE_CASE, RegexOption.DOT_MATCHES_ALL))
            .findAll(opfXml)
            .map { it.groupValues[1].replace(Regex("<[^>]+>"), "").trim() }
            .filter { it.isNotBlank() }
            .distinct()
            .take(maxCount)
            .joinToString(", ")

    const val OPTIMIZED_META_NAME = "avocado:optimized"

    fun hasOptimizedMarker(opfXml: String): Boolean =
        opfXml.contains(OPTIMIZED_META_NAME, ignoreCase = true)

    fun inferCategory(explicitCategory: String, genresCsv: String, series: String): String {
        val explicit = explicitCategory.trim()
        if (explicit.isNotBlank() && !explicit.equals("Uncategorized", ignoreCase = true)) {
            return explicit
        }
        val fromGenre = genresCsv.split(',', ';', '/')
            .map { it.trim() }
            .firstOrNull { it.length in 2..32 && !it.equals("general", ignoreCase = true) }
        if (!fromGenre.isNullOrBlank()) return fromGenre
        val fromSeries = series.trim().takeIf { it.length in 2..32 }
        if (!fromSeries.isNullOrBlank()) return fromSeries
        return "Uncategorized"
    }

    private fun isImageHref(href: String): Boolean {
        val low = href.substringBefore('#').substringBefore('?').lowercase()
        return low.endsWith(".jpg") || low.endsWith(".jpeg") || low.endsWith(".png") || low.endsWith(".webp") || low.endsWith(".gif")
    }

    fun resolveOpfCoverHref(opfXml: String): String {
        val epub3 = Regex("""properties=["'][^"']*cover-image[^"']*["'][^>]*href=["']([^"']+)["']""", RegexOption.IGNORE_CASE)
            .find(opfXml)?.groupValues?.getOrNull(1)
            ?: Regex("""href=["']([^"']+)["'][^>]*properties=["'][^"']*cover-image[^"']*["']""", RegexOption.IGNORE_CASE)
                .find(opfXml)?.groupValues?.getOrNull(1)
        if (!epub3.isNullOrBlank()) return epub3

        val coverId = Regex("""<meta\b[^>]*\bname=["']cover["'][^>]*\bcontent=["']([^"']+)["']""", RegexOption.IGNORE_CASE)
            .find(opfXml)?.groupValues?.getOrNull(1)
            ?: Regex("""<meta\b[^>]*\bcontent=["']([^"']+)["'][^>]*\bname=["']cover["']""", RegexOption.IGNORE_CASE)
                .find(opfXml)?.groupValues?.getOrNull(1)
            ?: ""
        if (coverId.isNotBlank()) {
            val hrefById = Regex("""<item\b[^>]*\bid=["']${Regex.escape(coverId)}["'][^>]*\bhref=["']([^"']+)["']""", RegexOption.IGNORE_CASE)
                .find(opfXml)?.groupValues?.getOrNull(1)
                ?: Regex("""<item\b[^>]*\bhref=["']([^"']+)["'][^>]*\bid=["']${Regex.escape(coverId)}["']""", RegexOption.IGNORE_CASE)
                    .find(opfXml)?.groupValues?.getOrNull(1)
            if (!hrefById.isNullOrBlank()) return hrefById
            if (isImageHref(coverId)) return coverId
        }

        // Fallback 1: OPF <guide><reference type="cover" href="..."/> (image or cover.html)
        val guideHref = Regex("""<reference\b[^>]*\btype=["']cover(?:-image)?["'][^>]*\bhref=["']([^"']+)["']""", RegexOption.IGNORE_CASE)
            .find(opfXml)?.groupValues?.getOrNull(1)
            ?: Regex("""<reference\b[^>]*\bhref=["']([^"']+)["'][^>]*\btype=["']cover(?:-image)?["']""", RegexOption.IGNORE_CASE)
                .find(opfXml)?.groupValues?.getOrNull(1)
        if (!guideHref.isNullOrBlank()) return guideHref

        // Fallback 2: manifest image item with id="cover" / "cover-image" / "coverimg"
        val itemByCoverId = Regex("""<item\b[^>]*\bid=["']cover(?:[-_]?image|img)?["'][^>]*\bhref=["']([^"']+)["']""", RegexOption.IGNORE_CASE)
            .find(opfXml)?.groupValues?.getOrNull(1)
            ?: Regex("""<item\b[^>]*\bhref=["']([^"']+)["'][^>]*\bid=["']cover(?:[-_]?image|img)?["']""", RegexOption.IGNORE_CASE)
                .find(opfXml)?.groupValues?.getOrNull(1)
        if (!itemByCoverId.isNullOrBlank() && isImageHref(itemByCoverId)) return itemByCoverId

        // Fallback 3: manifest image whose href ends cleanly with cover.(jpg|jpeg|png|webp)
        val imgItemRe = Regex("""<item\b[^>]*\bhref=["']([^"']+\.(?:jpe?g|png|webp))["'][^>]*>""", RegexOption.IGNORE_CASE)
        val imgMatch = imgItemRe.findAll(opfXml)
            .map { it.groupValues[1] }
            .firstOrNull { h ->
                val base = h.substringAfterLast('/').lowercase()
                base.startsWith("cover.") || (base.contains("cover") && !base.contains("thumb"))
            }
        return imgMatch.orEmpty()
    }

    fun parseOpfMetadata(opfXml: String, fallbackTitle: String): OpfMetadata {
        val (series, seriesIdx) = extractSeries(opfXml)
        val rawId = extractTag(opfXml, "dc:identifier").removePrefix("urn:isbn:").removePrefix("isbn:")
        return OpfMetadata(
            title = extractTag(opfXml, "dc:title").ifBlank { fallbackTitle },
            author = extractTag(opfXml, "dc:creator").ifBlank { "Unknown Author" },
            language = extractTag(opfXml, "dc:language"),
            publisher = extractTag(opfXml, "dc:publisher"),
            publishYear = extractTag(opfXml, "dc:date").take(4),
            isbn = rawId,
            genresCsv = extractSubjects(opfXml, maxCount = 5),
            series = series,
            seriesIndex = seriesIdx,
            description = extractTag(opfXml, "dc:description").take(1400),
            coverHref = resolveOpfCoverHref(opfXml)
        )
    }
}
