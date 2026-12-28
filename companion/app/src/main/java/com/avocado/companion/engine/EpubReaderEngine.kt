package com.avocado.companion.engine

import android.util.Xml
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.withContext
import org.xmlpull.v1.XmlPullParser
import java.io.File
import java.io.StringReader
import java.net.URLDecoder
import java.util.zip.ZipFile
import kotlin.math.roundToInt

data class ReaderChapter(
    val index: Int,
    val title: String,
    val paragraphs: List<String>,
    val byteLength: Long
)

data class ParsedBook(
    val title: String,
    val author: String,
    val chapters: List<ReaderChapter>,
    val totalBytes: Long
)

object EpubReaderEngine {

    suspend fun loadBook(file: File, fallbackTitle: String = "Book", fallbackAuthor: String = ""): ParsedBook =
        withContext(Dispatchers.IO) {
            if (!file.exists() || !file.isFile) error("Book file not cached locally yet")
            if (file.name.endsWith(".txt", ignoreCase = true)) {
                return@withContext loadTxt(file, fallbackTitle, fallbackAuthor)
            }
            loadEpub(file, fallbackTitle, fallbackAuthor)
        }

    fun computeProgressPct(chapters: List<ReaderChapter>, chapterIdx: Int, paraIdx: Int): Int {
        if (chapters.isEmpty()) return 0
        val ch = chapterIdx.coerceIn(0, chapters.lastIndex)
        val totalBytes = chapters.sumOf { it.byteLength.coerceAtLeast(1L) }.coerceAtLeast(1L)
        var before = 0L
        for (i in 0 until ch) before += chapters[i].byteLength.coerceAtLeast(1L)
        val cur = chapters[ch]
        val paraCount = cur.paragraphs.size.coerceAtLeast(1)
        val fracInChapter = ((paraIdx + 1).toDouble() / paraCount.toDouble()).coerceIn(0.0, 1.0)
        val bytesRead = before + (cur.byteLength.coerceAtLeast(1L) * fracInChapter)
        return ((bytesRead / totalBytes.toDouble()) * 100.0).roundToInt().coerceIn(0, 100)
    }

    fun mapProgressPctToChapterPara(chapters: List<ReaderChapter>, pct: Int): Pair<Int, Int> {
        if (chapters.isEmpty()) return 0 to 0
        val targetBytes = (chapters.sumOf { it.byteLength.coerceAtLeast(1L) } * (pct.coerceIn(0, 100) / 100.0))
        var acc = 0L
        for (c in chapters) {
            val len = c.byteLength.coerceAtLeast(1L)
            if (acc + len >= targetBytes || c.index == chapters.lastIndex) {
                val frac = ((targetBytes - acc) / len.toDouble()).coerceIn(0.0, 1.0)
                val para = (frac * (c.paragraphs.size - 1).coerceAtLeast(0)).roundToInt()
                return c.index to para
            }
            acc += len
        }
        return 0 to 0
    }

    private fun loadTxt(file: File, fallbackTitle: String, fallbackAuthor: String): ParsedBook {
        val raw = file.readText(Charsets.UTF_8)
        val allParas = raw.replace("\r\n", "\n")
            .split(Regex("\n{2,}"))
            .map { it.trim().replace(Regex("[ \t]+"), " ") }
            .filter { it.isNotEmpty() }
            .ifEmpty { listOf("(Empty document)") }

        val chapters = mutableListOf<ReaderChapter>()
        var buf = mutableListOf<String>()
        var bytesAcc = 0L
        var chIdx = 0
        for (p in allParas) {
            buf += p
            bytesAcc += p.length.toLong() + 1L
            if (bytesAcc >= 12000L && buf.size >= 4) {
                chapters += ReaderChapter(chIdx, "Section ${chIdx + 1}", buf.toList(), bytesAcc)
                buf = mutableListOf()
                bytesAcc = 0L
                chIdx++
            }
        }
        if (buf.isNotEmpty() || chapters.isEmpty()) {
            chapters += ReaderChapter(chIdx, "Section ${chIdx + 1}", buf.ifEmpty { listOf("(Empty document)") }, bytesAcc.coerceAtLeast(1L))
        }
        val total = chapters.sumOf { it.byteLength }.coerceAtLeast(1L)
        return ParsedBook(
            title = fallbackTitle.ifBlank { file.nameWithoutExtension },
            author = fallbackAuthor.ifBlank { "Unknown Author" },
            chapters = chapters,
            totalBytes = total
        )
    }

    private fun loadEpub(file: File, fallbackTitle: String, fallbackAuthor: String): ParsedBook {
        ZipFile(file).use { zip ->
            val containerEntry = zip.getEntry("META-INF/container.xml")
            val containerXml = containerEntry?.let { zip.getInputStream(it).bufferedReader(Charsets.UTF_8).readText() }.orEmpty()
            val opfPath = Regex("""full-path=["']([^"']+)["']""").find(containerXml)?.groupValues?.getOrNull(1)
                ?: zip.entries().asSequence().firstOrNull { it.name.endsWith(".opf", true) }?.name
                ?: error("EPUB missing OPF package")

            val opfDir = opfPath.substringBeforeLast('/', "")
            val opfEntry = zip.getEntry(opfPath) ?: error("OPF entry unreadable")
            val opfXml = zip.getInputStream(opfEntry).bufferedReader(Charsets.UTF_8).readText()

            val parsedOpf = parseOpf(opfXml)
            val tocTitles = parseTocTitles(zip, opfDir, parsedOpf.ncxHref, parsedOpf.navHref)

            val chapters = mutableListOf<ReaderChapter>()
            for ((idx, href) in parsedOpf.spineHrefs.withIndex()) {
                val cleanHref = href.substringBefore('#')
                val fullPath = resolveZipPath(opfDir, cleanHref)
                val entry = zip.getEntry(fullPath)
                    ?: zip.getEntry(cleanHref)
                    ?: continue
                val xhtml = zip.getInputStream(entry).bufferedReader(Charsets.UTF_8).readText()
                val paras = extractParagraphsFromXhtml(xhtml)
                if (paras.isEmpty()) continue
                val tocTitle = tocTitles[fullPath]
                    ?: tocTitles[cleanHref]
                    ?: extractFirstHeading(xhtml)
                    ?: "Chapter ${chapters.size + 1}"
                val bytes = paras.sumOf { it.length.toLong() + 1L }.coerceAtLeast(1L)
                chapters += ReaderChapter(
                    index = chapters.size,
                    title = tocTitle,
                    paragraphs = paras,
                    byteLength = bytes
                )
            }
            if (chapters.isEmpty()) {
                chapters += ReaderChapter(0, "Chapter 1", listOf("No readable text chapters found in this EPUB."), 48L)
            }
            return ParsedBook(
                title = parsedOpf.title.ifBlank { fallbackTitle.ifBlank { file.nameWithoutExtension } },
                author = parsedOpf.author.ifBlank { fallbackAuthor.ifBlank { "Unknown Author" } },
                chapters = chapters,
                totalBytes = chapters.sumOf { it.byteLength }.coerceAtLeast(1L)
            )
        }
    }

    private data class OpfPackage(
        val title: String,
        val author: String,
        val spineHrefs: List<String>,
        val ncxHref: String?,
        val navHref: String?
    )

    private fun parseOpf(xml: String): OpfPackage {
        var title = ""
        var author = ""
        var ncxId = ""
        var navHref: String? = null
        val manifest = linkedMapOf<String, String>()
        val spine = mutableListOf<String>()

        runCatching {
            val p = Xml.newPullParser()
            p.setFeature(XmlPullParser.FEATURE_PROCESS_NAMESPACES, true)
            p.setInput(StringReader(xml))
            var event = p.eventType
            while (event != XmlPullParser.END_DOCUMENT) {
                if (event == XmlPullParser.START_TAG) {
                    val name = p.name.orEmpty().lowercase()
                    when (name) {
                        "title" -> if (title.isBlank()) title = p.nextText().trim()
                        "creator" -> if (author.isBlank()) author = p.nextText().trim()
                        "item" -> {
                            val id = p.getAttributeValue(null, "id").orEmpty()
                            val href = decodeHref(p.getAttributeValue(null, "href").orEmpty())
                            val props = p.getAttributeValue(null, "properties").orEmpty()
                            val mt = p.getAttributeValue(null, "media-type").orEmpty()
                            if (id.isNotBlank() && href.isNotBlank()) manifest[id] = href
                            if ("nav" in props.split(' ') && navHref == null) navHref = href
                            if (mt.contains("dtbncx", true) && ncxId.isBlank()) ncxId = id
                        }
                        "spine" -> {
                            val toc = p.getAttributeValue(null, "toc").orEmpty()
                            if (toc.isNotBlank()) ncxId = toc
                        }
                        "itemref" -> {
                            val idref = p.getAttributeValue(null, "idref").orEmpty()
                            val linear = p.getAttributeValue(null, "linear").orEmpty()
                            if (idref.isNotBlank() && !linear.equals("no", true)) {
                                manifest[idref]?.let { spine += it }
                            }
                        }
                    }
                }
                event = p.next()
            }
        }
        return OpfPackage(title, author, spine, manifest[ncxId], navHref)
    }

    private fun parseTocTitles(zip: ZipFile, opfDir: String, ncxHref: String?, navHref: String?): Map<String, String> {
        val map = linkedMapOf<String, String>()
        if (!navHref.isNullOrBlank()) {
            val navPath = resolveZipPath(opfDir, navHref)
            val navDir = navPath.substringBeforeLast('/', "")
            zip.getEntry(navPath)?.let { ent ->
                val html = zip.getInputStream(ent).bufferedReader(Charsets.UTF_8).readText()
                Regex("""<a\b[^>]*href=["']([^"'#]+)(?:#[^"']*)?["'][^>]*>(.*?)</a>""", setOf(RegexOption.IGNORE_CASE, RegexOption.DOT_MATCHES_ALL))
                    .findAll(html)
                    .forEach { m ->
                        val href = resolveZipPath(navDir, decodeHref(m.groupValues[1]))
                        val label = stripTagsAndDecode(m.groupValues[2])
                        if (href.isNotBlank() && label.isNotBlank() && !map.containsKey(href)) map[href] = label
                    }
            }
        }
        if (map.isEmpty() && !ncxHref.isNullOrBlank()) {
            val ncxPath = resolveZipPath(opfDir, ncxHref)
            val ncxDir = ncxPath.substringBeforeLast('/', "")
            zip.getEntry(ncxPath)?.let { ent ->
                val ncx = zip.getInputStream(ent).bufferedReader(Charsets.UTF_8).readText()
                Regex("""<navPoint\b[^>]*>.*?<text>(.*?)</text>.*?<content\b[^>]*src=["']([^"'#]+)(?:#[^"']*)?["']""", setOf(RegexOption.IGNORE_CASE, RegexOption.DOT_MATCHES_ALL))
                    .findAll(ncx)
                    .forEach { m ->
                        val label = stripTagsAndDecode(m.groupValues[1])
                        val href = resolveZipPath(ncxDir, decodeHref(m.groupValues[2]))
                        if (href.isNotBlank() && label.isNotBlank() && !map.containsKey(href)) map[href] = label
                    }
            }
        }
        return map
    }

    internal fun extractParagraphsFromXhtml(xhtml: String): List<String> {
        val body = Regex("""<body\b[^>]*>(.*)</body>""", setOf(RegexOption.IGNORE_CASE, RegexOption.DOT_MATCHES_ALL))
            .find(xhtml)?.groupValues?.getOrNull(1) ?: xhtml
        val noHead = body
            .replace(Regex("""<(script|style|head)\b[^>]*>.*?</\1>""", setOf(RegexOption.IGNORE_CASE, RegexOption.DOT_MATCHES_ALL)), " ")
            .replace(Regex("""<br\s*/?>""", RegexOption.IGNORE_CASE), "\n")
            .replace(Regex("""</(p|div|h[1-6]|li|blockquote|section|tr|pre)>""", RegexOption.IGNORE_CASE), "\n\n")
            .replace(Regex("""<(p|div|h[1-6]|li|blockquote|tr)\b[^>]*>""", RegexOption.IGNORE_CASE), "\n\n")
        return noHead.split(Regex("\n{2,}"))
            .map { stripTagsAndDecode(it) }
            .filter { it.isNotBlank() }
    }

    private fun extractFirstHeading(xhtml: String): String? {
        val m = Regex("""<h[1-3]\b[^>]*>(.*?)</h[1-3]>""", setOf(RegexOption.IGNORE_CASE, RegexOption.DOT_MATCHES_ALL)).find(xhtml)
            ?: return null
        return stripTagsAndDecode(m.groupValues[1]).takeIf { it.isNotBlank() }
    }

    private fun stripTagsAndDecode(s: String): String {
        val noTags = s.replace(Regex("<[^>]+>"), " ")
        val decoded = decodeHtmlEntities(noTags)
        return decoded.replace(Regex("\\s+"), " ").trim()
    }

    private fun decodeHtmlEntities(s: String): String {
        var out = s
            .replace("&nbsp;", " ")
            .replace("&amp;", "&")
            .replace("&lt;", "<")
            .replace("&gt;", ">")
            .replace("&quot;", "\"")
            .replace("&apos;", "'")
            .replace("&#39;", "'")
            .replace("&mdash;", "—")
            .replace("&ndash;", "–")
            .replace("&hellip;", "…")
            .replace("&lsquo;", "‘")
            .replace("&rsquo;", "’")
            .replace("&ldquo;", "“")
            .replace("&rdquo;", "”")
        out = Regex("&#(\\d+);").replace(out) { m ->
            m.groupValues[1].toIntOrNull()?.let { String(Character.toChars(it)) } ?: m.value
        }
        out = Regex("&#x([0-9a-fA-F]+);").replace(out) { m ->
            m.groupValues[1].toIntOrNull(16)?.let { String(Character.toChars(it)) } ?: m.value
        }
        return out
    }

    private fun resolveZipPath(baseDir: String, rel: String): String {
        val combined = if (baseDir.isBlank()) rel else "$baseDir/$rel"
        val stack = ArrayDeque<String>()
        for (part in combined.replace('\\', '/').split('/')) {
            when (part) {
                "", "." -> Unit
                ".." -> if (stack.isNotEmpty()) stack.removeLast()
                else -> stack.addLast(part)
            }
        }
        return stack.joinToString("/")
    }

    private fun decodeHref(href: String): String =
        runCatching { URLDecoder.decode(href, "UTF-8") }.getOrDefault(href)
}
