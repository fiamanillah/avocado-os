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

    fun resolveOpfCoverHref(opfXml: String): String {
        val epub3 = Regex("""properties=["'][^"']*cover-image[^"']*["'][^>]*href=["']([^"']+)["']""", RegexOption.IGNORE_CASE)
            .find(opfXml)?.groupValues?.getOrNull(1)
            ?: Regex("""href=["']([^"']+)["'][^>]*properties=["'][^"']*cover-image[^"']*["']""", RegexOption.IGNORE_CASE)
                .find(opfXml)?.groupValues?.getOrNull(1)
        if (!epub3.isNullOrBlank()) return epub3
        val coverId = Regex("""<meta[^>]*name=["']cover["'][^>]*content=["']([^"']+)["']""", RegexOption.IGNORE_CASE)
            .find(opfXml)?.groupValues?.getOrNull(1).orEmpty()
        if (coverId.isNotBlank()) {
            val hrefById = Regex("""<item[^>]*id=["']${Regex.escape(coverId)}["'][^>]*href=["']([^"']+)["']""", RegexOption.IGNORE_CASE)
                .find(opfXml)?.groupValues?.getOrNull(1)
                ?: Regex("""<item[^>]*href=["']([^"']+)["'][^>]*id=["']${Regex.escape(coverId)}["']""", RegexOption.IGNORE_CASE)
                    .find(opfXml)?.groupValues?.getOrNull(1)
            if (!hrefById.isNullOrBlank()) return hrefById
        }
        return ""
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
