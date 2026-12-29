package com.avocado.companion.engine

import android.graphics.Bitmap
import android.graphics.BitmapFactory
import android.util.LruCache
import android.util.Xml
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.ensureActive
import kotlinx.coroutines.withContext
import org.xmlpull.v1.XmlPullParser
import java.io.File
import java.io.StringReader
import java.net.URLDecoder
import java.util.zip.ZipEntry
import java.util.zip.ZipFile
import kotlin.math.roundToInt

enum class BlockKind { HEADING, BODY, QUOTE, LIST_ITEM, SCENE_BREAK, IMAGE }

data class ReaderBlock(
    val text: String,
    val kind: BlockKind = BlockKind.BODY,
    val imagePath: String = "",
    val imageRatio: Float = 0f
)

data class ReaderChapter(
    val index: Int,
    val title: String,
    val paragraphs: List<String> = emptyList(),
    val byteLength: Long = 1L,
    val zipEntryPath: String = "",
    val blocks: List<ReaderBlock> = emptyList()
)

data class BookSearchHit(
    val chapterIdx: Int,
    val chapterTitle: String,
    val paraIdx: Int,
    val snippet: String
)

data class ReaderPage(
    val pageIndex: Int,
    val firstParaIdx: Int,
    val lastParaIdx: Int,
    val segments: List<Pair<Int, String>> // (origParaIdx, textChunk)
)

data class ParsedBook(
    val title: String,
    val author: String,
    val chapters: List<ReaderChapter>,
    val totalBytes: Long,
    val sourceFile: File? = null
)

object EpubReaderEngine {

    private val CONTAINER_OPF_RE = Regex("""full-path=["']([^"']+)["']""")
    private val NAV_LINK_RE = Regex("""<a\b[^>]*href=["']([^"'#]+)(?:#[^"']*)?["'][^>]*>(.*?)</a>""", setOf(RegexOption.IGNORE_CASE, RegexOption.DOT_MATCHES_ALL))
    private val NCX_LABEL_CONTENT_RE = Regex("""<navLabel\b[^>]*>\s*<text[^>]*>(.*?)</text>\s*</navLabel>\s*<content\b[^>]*src=["']([^"'#]+)(?:#[^"']*)?["']""", setOf(RegexOption.IGNORE_CASE, RegexOption.DOT_MATCHES_ALL))
    private val BODY_RE = Regex("""<body\b[^>]*>(.*)</body>""", setOf(RegexOption.IGNORE_CASE, RegexOption.DOT_MATCHES_ALL))
    private val NONTEXT_BLOCK_RE = Regex("""<(script|style|head|svg|title)\b[^>]*>.*?</\1>""", setOf(RegexOption.IGNORE_CASE, RegexOption.DOT_MATCHES_ALL))
    private val BR_RE = Regex("""<br\s*/?>""", RegexOption.IGNORE_CASE)
    private val HR_RE = Regex("""<hr\b[^>]*>""", RegexOption.IGNORE_CASE)
    private val SVG_IMAGE_RE = Regex("""<svg\b[^>]*>.*?<image\b[^>]*(?:xlink:href|href)=["']([^"']+)["'][^>]*>.*?</svg>""", setOf(RegexOption.IGNORE_CASE, RegexOption.DOT_MATCHES_ALL))
    private val IMG_TAG_RE = Regex("""<(?:img|image)\b[^>]*>""", setOf(RegexOption.IGNORE_CASE, RegexOption.DOT_MATCHES_ALL))
    private val SRC_ATTR_RE = Regex("""\b(?:src|xlink:href|href)=["']([^"']+)["']""", RegexOption.IGNORE_CASE)
    private val ALT_ATTR_RE = Regex("""\balt=["']([^"']*)["']""", RegexOption.IGNORE_CASE)
    private val HEADING_BLOCK_RE = Regex("""<h[1-4]\b[^>]*>(.*?)</h[1-4]>""", setOf(RegexOption.IGNORE_CASE, RegexOption.DOT_MATCHES_ALL))
    private val QUOTE_BLOCK_RE = Regex("""<blockquote\b[^>]*>(.*?)</blockquote>""", setOf(RegexOption.IGNORE_CASE, RegexOption.DOT_MATCHES_ALL))
    private val LI_BLOCK_RE = Regex("""<li\b[^>]*>(.*?)</li>""", setOf(RegexOption.IGNORE_CASE, RegexOption.DOT_MATCHES_ALL))
    private val BLOCK_END_RE = Regex("""</(p|div|h[1-6]|li|blockquote|section|article|tr|pre)>""", RegexOption.IGNORE_CASE)
    private val BLOCK_START_RE = Regex("""<(p|div|h[1-6]|li|blockquote|section|article|tr|pre)\b[^>]*>""", RegexOption.IGNORE_CASE)
    private val PARA_SPLIT_RE = Regex("\n{2,}")
    private val HTML_TAG_RE = Regex("<[^>]+>")
    private val MULTI_WS_RE = Regex("[ \\t\\r\\n]+")
    private val DEC_ENTITY_RE = Regex("&#(\\d+);")
    private val HEX_ENTITY_RE = Regex("&#x([0-9a-fA-F]+);")
    private val TXT_SPACE_RE = Regex("[ \t]+")
    private val SCENE_DIVIDER_RE = Regex("""^[*\-—–~•·.\s]{3,24}$""")

    private val imageMemCache: LruCache<String, Bitmap> by lazy {
        object : LruCache<String, Bitmap>(16 * 1024 * 1024) {
            override fun sizeOf(key: String, value: Bitmap): Int = value.byteCount.coerceAtLeast(1024)
        }
    }

    fun clearImageCache() {
        imageMemCache.evictAll()
    }

    private fun findZipEntry(zip: ZipFile, path: String): ZipEntry? {
        if (path.isBlank()) return null
        zip.getEntry(path)?.let { return it }
        val fname = path.substringAfterLast('/')
        return zip.entries().asSequence().firstOrNull { ent ->
            !ent.isDirectory && (ent.name.equals(path, ignoreCase = true) || ent.name.endsWith("/$fname", ignoreCase = true))
        }
    }

    suspend fun loadChapterImage(file: File, imagePath: String, maxWidthPx: Int = 1200): Bitmap? =
        withContext(Dispatchers.IO) {
            if (!file.exists() || imagePath.isBlank()) return@withContext null
            val key = "${file.absolutePath}|$imagePath|$maxWidthPx"
            imageMemCache.get(key)?.let { return@withContext it }
            runCatching {
                ZipFile(file).use { zip ->
                    val ent = findZipEntry(zip, imagePath) ?: return@use null
                    val bounds = BitmapFactory.Options().apply { inJustDecodeBounds = true }
                    zip.getInputStream(ent).use { BitmapFactory.decodeStream(it, null, bounds) }
                    if (bounds.outWidth <= 0 || bounds.outHeight <= 0) return@use null
                    var sample = 1
                    val reqW = maxWidthPx.coerceIn(240, 2048)
                    while ((bounds.outWidth / sample) > reqW * 2) sample *= 2
                    val opts = BitmapFactory.Options().apply {
                        inSampleSize = sample
                        inPreferredConfig = Bitmap.Config.ARGB_8888
                    }
                    val bmp = zip.getInputStream(ent).use { BitmapFactory.decodeStream(it, null, opts) }
                    if (bmp != null) imageMemCache.put(key, bmp)
                    bmp
                }
            }.getOrNull()
        }

    suspend fun loadBook(file: File, fallbackTitle: String = "Book", fallbackAuthor: String = ""): ParsedBook =
        withContext(Dispatchers.IO) {
            if (!file.exists() || !file.isFile) error("Book file not cached locally yet")
            if (file.name.endsWith(".txt", ignoreCase = true)) {
                return@withContext loadTxt(file, fallbackTitle, fallbackAuthor)
            }
            loadEpub(file, fallbackTitle, fallbackAuthor)
        }

    private fun parseChapterBlocksFromZip(zip: ZipFile, ch: ReaderChapter): List<ReaderBlock> {
        val ent = zip.getEntry(ch.zipEntryPath) ?: return emptyList()
        val xhtml = zip.getInputStream(ent).bufferedReader(Charsets.UTF_8).readText()
        val chDir = ch.zipEntryPath.substringBeforeLast('/', "")
        val rawBlocks = extractStructuredFromXhtml(xhtml, chDir)
        val resolvedBlocks = rawBlocks.mapNotNull { blk ->
            if (blk.kind != BlockKind.IMAGE) {
                blk
            } else {
                val imgEnt = findZipEntry(zip, blk.imagePath) ?: return@mapNotNull null
                val bounds = BitmapFactory.Options().apply { inJustDecodeBounds = true }
                runCatching { zip.getInputStream(imgEnt).use { BitmapFactory.decodeStream(it, null, bounds) } }
                if (bounds.outWidth <= 0 || bounds.outHeight <= 0) {
                    if (blk.text.isNotBlank()) ReaderBlock(blk.text, BlockKind.QUOTE) else null
                } else {
                    val ratio = (bounds.outWidth.toFloat() / bounds.outHeight.toFloat()).coerceIn(0.25f, 4.0f)
                    blk.copy(imagePath = imgEnt.name, imageRatio = ratio)
                }
            }
        }
        val trimmed = if (resolvedBlocks.isNotEmpty() && resolvedBlocks.first().kind != BlockKind.IMAGE) {
            val first = resolvedBlocks.first().text.replace(MULTI_WS_RE, " ").trim().lowercase()
            val hdr = ch.title.replace(MULTI_WS_RE, " ").trim().lowercase()
            if (first.isNotEmpty() && (first == hdr || first == "chapter ${ch.index + 1}: $hdr")) {
                resolvedBlocks.drop(1)
            } else resolvedBlocks
        } else resolvedBlocks
        return trimmed.ifEmpty { listOf(ReaderBlock("(Blank section)", BlockKind.BODY)) }
    }

    suspend fun loadChapterBlocks(book: ParsedBook, chapterIdx: Int): List<ReaderBlock> = withContext(Dispatchers.IO) {
        val ch = book.chapters.getOrNull(chapterIdx) ?: return@withContext emptyList()
        if (ch.blocks.isNotEmpty()) return@withContext ch.blocks
        if (ch.paragraphs.isNotEmpty() || ch.zipEntryPath.isBlank()) {
            return@withContext ch.paragraphs.map { ReaderBlock(it, BlockKind.BODY) }
        }
        val src = book.sourceFile ?: return@withContext emptyList()
        if (!src.exists()) return@withContext emptyList()
        ZipFile(src).use { zip -> parseChapterBlocksFromZip(zip, ch) }
    }

    suspend fun loadChapterParagraphs(book: ParsedBook, chapterIdx: Int): List<String> = withContext(Dispatchers.IO) {
        loadChapterBlocks(book, chapterIdx).map { it.text }
    }

    suspend fun searchBook(book: ParsedBook, query: String, maxResults: Int = 40): List<BookSearchHit> =
        withContext(Dispatchers.IO) {
            val q = query.trim()
            if (q.length < 2) return@withContext emptyList()
            val hits = mutableListOf<BookSearchHit>()
            val src = book.sourceFile
            val zip = if (src != null && src.exists() && book.chapters.any { it.paragraphs.isEmpty() && it.zipEntryPath.isNotBlank() }) {
                runCatching { ZipFile(src) }.getOrNull()
            } else null
            try {
                for (ch in book.chapters) {
                    coroutineContext.ensureActive()
                    val paras = when {
                        ch.paragraphs.isNotEmpty() -> ch.paragraphs
                        ch.blocks.isNotEmpty() -> ch.blocks.filter { it.kind != BlockKind.IMAGE && it.kind != BlockKind.SCENE_BREAK }.map { it.text }
                        zip != null && ch.zipEntryPath.isNotBlank() ->
                            parseChapterBlocksFromZip(zip, ch).filter { it.kind != BlockKind.IMAGE && it.kind != BlockKind.SCENE_BREAK }.map { it.text }
                        else -> emptyList()
                    }
                    for ((pIdx, p) in paras.withIndex()) {
                        val pos = p.indexOf(q, ignoreCase = true)
                        if (pos >= 0) {
                            val start = (pos - 36).coerceAtLeast(0)
                            val end = (pos + q.length + 72).coerceAtMost(p.length)
                            val snip = buildString {
                                if (start > 0) append("…")
                                append(p.substring(start, end))
                                if (end < p.length) append("…")
                            }
                            hits += BookSearchHit(ch.index, ch.title, pIdx, snip)
                            if (hits.size >= maxResults) return@withContext hits
                        }
                    }
                }
            } finally {
                runCatching { zip?.close() }
            }
            hits
        }

    fun paginateChapter(paragraphs: List<String>, maxCharsPerPage: Int = 1150): List<ReaderPage> {
        if (paragraphs.isEmpty()) return listOf(ReaderPage(0, 0, 0, emptyList()))
        val pages = mutableListOf<ReaderPage>()
        var curSegs = mutableListOf<Pair<Int, String>>()
        var curChars = 0

        fun flushPage() {
            if (curSegs.isEmpty()) return
            pages += ReaderPage(
                pageIndex = pages.size,
                firstParaIdx = curSegs.first().first,
                lastParaIdx = curSegs.last().first,
                segments = curSegs.toList()
            )
            curSegs = mutableListOf()
            curChars = 0
        }

        val limit = maxCharsPerPage.coerceIn(450, 2200)
        for ((idx, raw) in paragraphs.withIndex()) {
            val p = raw.trim()
            if (p.isEmpty()) continue
            if (p.length <= limit) {
                if (curChars > 0 && curChars + p.length + 24 > limit) flushPage()
                curSegs += idx to p
                curChars += p.length + 40
            } else {
                // Split long paragraphs cleanly along word boundaries
                var start = 0
                while (start < p.length) {
                    val room = (limit - curChars).coerceAtLeast(limit / 2)
                    var end = (start + room).coerceAtMost(p.length)
                    if (end < p.length) {
                        val sp = p.lastIndexOf(' ', end)
                        if (sp > start + 80) end = sp
                    }
                    val chunk = p.substring(start, end).trim()
                    if (chunk.isNotEmpty()) {
                        if (curChars > 0 && curChars + chunk.length > limit) flushPage()
                        curSegs += idx to chunk
                        curChars += chunk.length + 20
                        if (end < p.length) flushPage()
                    }
                    start = end
                    while (start < p.length && p[start] == ' ') start++
                }
            }
        }
        flushPage()
        return if (pages.isEmpty()) listOf(ReaderPage(0, 0, 0, emptyList())) else pages
    }

    fun computeProgressPct(
        chapters: List<ReaderChapter>,
        chapterIdx: Int,
        paraIdx: Int,
        curChapterParaCount: Int = -1
    ): Int {
        if (chapters.isEmpty()) return 0
        val ch = chapterIdx.coerceIn(0, chapters.lastIndex)
        val cur = chapters[ch]
        val rawCount = if (curChapterParaCount > 0) curChapterParaCount else cur.paragraphs.size
        val paraCount = rawCount.coerceAtLeast(1)
        val fracInChapter = ((paraIdx + 1).toDouble() / paraCount.toDouble()).coerceIn(0.0, 1.0).toFloat()
        return computeProgressPctFromFrac(chapters, ch, fracInChapter)
    }

    fun computeProgressPctFromFrac(
        chapters: List<ReaderChapter>,
        chapterIdx: Int,
        chapterFrac: Float
    ): Int {
        if (chapters.isEmpty()) return 0
        val ch = chapterIdx.coerceIn(0, chapters.lastIndex)
        val totalBytes = chapters.sumOf { it.byteLength.coerceAtLeast(1L) }.coerceAtLeast(1L)
        var before = 0L
        for (i in 0 until ch) before += chapters[i].byteLength.coerceAtLeast(1L)
        val cur = chapters[ch]
        val bytesRead = before + (cur.byteLength.coerceAtLeast(1L) * chapterFrac.coerceIn(0f, 1f).toDouble())
        return ((bytesRead / totalBytes.toDouble()) * 100.0).roundToInt().coerceIn(0, 100)
    }

    fun findParagraphMatchingClip(paragraphs: List<String>, clipText: String, fallbackIdx: Int = 0): Int {
        if (paragraphs.isEmpty()) return 0
        fun norm(s: String) = s.replace(MULTI_WS_RE, " ").trim()
        val needle = norm(clipText)
        if (needle.length >= 6) {
            val exact = paragraphs.indexOfFirst { p ->
                val np = norm(p)
                np.contains(needle, ignoreCase = true) ||
                    (np.length >= 24 && needle.contains(np.take(40), ignoreCase = true))
            }
            if (exact >= 0) return exact
            val shortNeedle = needle.take(32)
            val prefixHit = paragraphs.indexOfFirst { norm(it).contains(shortNeedle, ignoreCase = true) }
            if (prefixHit >= 0) return prefixHit
        }
        return fallbackIdx.coerceIn(0, paragraphs.lastIndex)
    }

    fun mapProgressPctToChapterAndFrac(chapters: List<ReaderChapter>, pct: Int): Pair<Int, Float> {
        if (chapters.isEmpty()) return 0 to 0f
        val targetBytes = (chapters.sumOf { it.byteLength.coerceAtLeast(1L) } * (pct.coerceIn(0, 100) / 100.0))
        var acc = 0L
        for (c in chapters) {
            val len = c.byteLength.coerceAtLeast(1L)
            if (acc + len >= targetBytes || c.index == chapters.lastIndex) {
                val frac = ((targetBytes - acc) / len.toDouble()).coerceIn(0.0, 1.0).toFloat()
                return c.index to frac
            }
            acc += len
        }
        return 0 to 0f
    }

    fun mapProgressPctToChapterPara(chapters: List<ReaderChapter>, pct: Int): Pair<Int, Int> {
        val (ch, frac) = mapProgressPctToChapterAndFrac(chapters, pct)
        val c = chapters.getOrNull(ch) ?: return ch to 0
        val para = (frac * (c.paragraphs.size - 1).coerceAtLeast(0)).roundToInt()
        return ch to para
    }

    private fun loadTxt(file: File, fallbackTitle: String, fallbackAuthor: String): ParsedBook {
        val chapters = mutableListOf<ReaderChapter>()
        var buf = mutableListOf<String>()
        var bytesAcc = 0L
        var chIdx = 0
        val paraBuf = StringBuilder()

        fun flushPara() {
            val clean = paraBuf.toString().trim().replace(TXT_SPACE_RE, " ")
            paraBuf.setLength(0)
            if (clean.isEmpty()) return
            buf += clean
            bytesAcc += clean.length.toLong() + 1L
            if (bytesAcc >= 12000L && buf.size >= 4) {
                chapters += ReaderChapter(chIdx, "Section ${chIdx + 1}", buf.toList(), bytesAcc)
                buf = mutableListOf()
                bytesAcc = 0L
                chIdx++
            }
        }

        file.bufferedReader(Charsets.UTF_8).use { reader ->
            while (true) {
                val line = reader.readLine() ?: break
                if (line.isBlank()) {
                    flushPara()
                } else {
                    if (paraBuf.isNotEmpty()) paraBuf.append(' ')
                    paraBuf.append(line.trim())
                }
            }
        }
        flushPara()
        if (buf.isNotEmpty() || chapters.isEmpty()) {
            chapters += ReaderChapter(chIdx, "Section ${chIdx + 1}", buf.ifEmpty { listOf("(Empty document)") }, bytesAcc.coerceAtLeast(1L))
        }
        val total = chapters.sumOf { it.byteLength }.coerceAtLeast(1L)
        return ParsedBook(
            title = fallbackTitle.ifBlank { file.nameWithoutExtension },
            author = fallbackAuthor.ifBlank { "Unknown Author" },
            chapters = chapters,
            totalBytes = total,
            sourceFile = file
        )
    }

    private fun loadEpub(file: File, fallbackTitle: String, fallbackAuthor: String): ParsedBook {
        ZipFile(file).use { zip ->
            val containerEntry = zip.getEntry("META-INF/container.xml")
            val containerXml = containerEntry?.let { zip.getInputStream(it).bufferedReader(Charsets.UTF_8).readText() }.orEmpty()
            val opfPath = CONTAINER_OPF_RE.find(containerXml)?.groupValues?.getOrNull(1)
                ?: zip.entries().asSequence().firstOrNull { it.name.endsWith(".opf", true) }?.name
                ?: error("EPUB missing OPF package")

            val opfDir = opfPath.substringBeforeLast('/', "")
            val opfEntry = zip.getEntry(opfPath) ?: error("OPF entry unreadable")
            val opfXml = zip.getInputStream(opfEntry).bufferedReader(Charsets.UTF_8).readText()

            val parsedOpf = parseOpf(opfXml)
            val tocTitles = parseTocTitles(zip, opfDir, parsedOpf.ncxHref, parsedOpf.navHref)

            val chapters = mutableListOf<ReaderChapter>()
            for (href in parsedOpf.spineHrefs) {
                val cleanHref = decodeHref(href.substringBefore('#'))
                val fullPath = resolveZipPath(opfDir, cleanHref)
                val entry = zip.getEntry(fullPath)
                    ?: zip.getEntry(cleanHref)
                    ?: continue
                val readableBytes = runCatching {
                    zip.getInputStream(entry).use { countPlainTextBytes(it) }
                }.getOrElse {
                    when {
                        entry.size > 0L -> entry.size
                        entry.compressedSize > 0L -> entry.compressedSize * 2L
                        else -> 2048L
                    }
                }
                val tocTitle = tocTitles[fullPath]
                    ?: tocTitles[cleanHref]
                    ?: "Chapter ${chapters.size + 1}"
                chapters += ReaderChapter(
                    index = chapters.size,
                    title = tocTitle,
                    paragraphs = emptyList(),
                    byteLength = readableBytes.coerceAtLeast(128L),
                    zipEntryPath = entry.name
                )
            }
            if (chapters.isEmpty()) {
                chapters += ReaderChapter(0, "Chapter 1", listOf("No readable text chapters found in this EPUB."), 48L)
            }
            return ParsedBook(
                title = parsedOpf.title.ifBlank { fallbackTitle.ifBlank { file.nameWithoutExtension } },
                author = parsedOpf.author.ifBlank { fallbackAuthor.ifBlank { "Unknown Author" } },
                chapters = chapters,
                totalBytes = chapters.sumOf { it.byteLength }.coerceAtLeast(1L),
                sourceFile = file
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

    internal fun parseNcxTocMap(ncxXml: String, ncxDir: String): Map<String, String> {
        val map = linkedMapOf<String, String>()
        NCX_LABEL_CONTENT_RE.findAll(ncxXml).forEach { m ->
            val label = stripTagsAndDecode(m.groupValues[1])
            val href = resolveZipPath(ncxDir, decodeHref(m.groupValues[2]))
            if (href.isNotBlank() && label.isNotBlank() && !map.containsKey(href)) map[href] = label
        }
        return map
    }

    private fun countPlainTextBytes(inp: java.io.InputStream): Long {
        val buf = ByteArray(4096)
        var inTag = false
        var prevSpace = true
        var count = 0L
        while (true) {
            val n = inp.read(buf)
            if (n <= 0) break
            for (i in 0 until n) {
                val c = buf[i].toInt() and 0xFF
                when {
                    c == '<'.code -> inTag = true
                    c == '>'.code -> { inTag = false; prevSpace = false }
                    inTag -> Unit
                    c <= ' '.code -> if (!prevSpace) { count++; prevSpace = true }
                    else -> { count++; prevSpace = false }
                }
            }
        }
        return count
    }

    private fun parseTocTitles(zip: ZipFile, opfDir: String, ncxHref: String?, navHref: String?): Map<String, String> {
        val map = linkedMapOf<String, String>()
        if (!navHref.isNullOrBlank()) {
            val navPath = resolveZipPath(opfDir, decodeHref(navHref))
            val navDir = navPath.substringBeforeLast('/', "")
            zip.getEntry(navPath)?.let { ent ->
                val html = zip.getInputStream(ent).bufferedReader(Charsets.UTF_8).readText()
                NAV_LINK_RE
                    .findAll(html)
                    .forEach { m ->
                        val href = resolveZipPath(navDir, decodeHref(m.groupValues[1]))
                        val label = stripTagsAndDecode(m.groupValues[2])
                        if (href.isNotBlank() && label.isNotBlank() && !map.containsKey(href)) map[href] = label
                    }
            }
        }
        if (map.isEmpty() && !ncxHref.isNullOrBlank()) {
            val ncxPath = resolveZipPath(opfDir, decodeHref(ncxHref))
            val ncxDir = ncxPath.substringBeforeLast('/', "")
            zip.getEntry(ncxPath)?.let { ent ->
                val ncx = zip.getInputStream(ent).bufferedReader(Charsets.UTF_8).readText()
                map.putAll(parseNcxTocMap(ncx, ncxDir))
            }
        }
        return map
    }

    internal fun extractStructuredFromXhtml(xhtml: String, chapterDir: String = ""): List<ReaderBlock> {
        fun imgMarker(rawHref: String, altRaw: String = ""): String {
            val href = decodeHref(rawHref.substringBefore('#')).trim()
            if (href.isBlank() || href.startsWith("data:", ignoreCase = true) ||
                href.startsWith("http://", ignoreCase = true) || href.startsWith("https://", ignoreCase = true)) {
                return " "
            }
            val resolved = resolveZipPath(chapterDir, href)
            if (resolved.isBlank()) return " "
            val alt = decodeHtmlEntities(altRaw).replace(MULTI_WS_RE, " ").trim()
            return "\n\n<<<AV_IMG>>>$resolved<<<AV_ALT>>>$alt\n\n"
        }

        fun tagMarkedInner(inner: String, marker: String): String {
            val tagged = inner
                .replace(BR_RE, "\n\n$marker")
                .replace(BLOCK_END_RE, "\n\n$marker")
                .replace(BLOCK_START_RE, "\n\n$marker")
            return "\n\n$marker$tagged\n\n"
        }

        val withImgs = (BODY_RE.find(xhtml)?.groupValues?.getOrNull(1) ?: xhtml)
            .replace("\u00AD", "")
            .let { s ->
                SVG_IMAGE_RE.replace(s) { m -> imgMarker(m.groupValues[1]) }
            }
            .let { s ->
                IMG_TAG_RE.replace(s) { m ->
                    val tag = m.value
                    val src = SRC_ATTR_RE.find(tag)?.groupValues?.getOrNull(1).orEmpty()
                    val alt = ALT_ATTR_RE.find(tag)?.groupValues?.getOrNull(1).orEmpty()
                    imgMarker(src, alt)
                }
            }

        val body = withImgs
            .replace(NONTEXT_BLOCK_RE, " ")
            .replace(HR_RE, "\n\n<<<AV_BRK>>>\n\n")
            .let { s ->
                HEADING_BLOCK_RE.replace(s) { m -> tagMarkedInner(m.groupValues[1], "<<<AV_H>>>") }
            }
            .let { s ->
                QUOTE_BLOCK_RE.replace(s) { m -> tagMarkedInner(m.groupValues[1], "<<<AV_Q>>>") }
            }
            .let { s ->
                LI_BLOCK_RE.replace(s) { m -> tagMarkedInner(m.groupValues[1], "<<<AV_LI>>>") }
            }
            .replace(BR_RE, "\n")
            .replace(BLOCK_END_RE, "\n\n")
            .replace(BLOCK_START_RE, "\n\n")

        val out = ArrayList<ReaderBlock>()
        for (rawPart in body.split(PARA_SPLIT_RE)) {
            val part = rawPart.trim()
            if (part.isEmpty()) continue
            when {
                part == "<<<AV_BRK>>>" -> out += ReaderBlock("•  •  •", BlockKind.SCENE_BREAK)
                part.startsWith("<<<AV_IMG>>>") -> {
                    val payload = part.removePrefix("<<<AV_IMG>>>")
                    val path = payload.substringBefore("<<<AV_ALT>>>").trim()
                    val alt = payload.substringAfter("<<<AV_ALT>>>", "").trim()
                    if (path.isNotBlank()) {
                        out += ReaderBlock(alt, BlockKind.IMAGE, imagePath = path, imageRatio = 1.33f)
                    }
                }
                part.startsWith("<<<AV_H>>>") -> {
                    val clean = stripTagsAndDecode(part.removePrefix("<<<AV_H>>>"))
                    if (clean.isNotBlank()) out += ReaderBlock(clean, BlockKind.HEADING)
                }
                part.startsWith("<<<AV_Q>>>") -> {
                    val clean = stripTagsAndDecode(part.removePrefix("<<<AV_Q>>>"))
                    if (clean.isNotBlank()) out += ReaderBlock(clean, BlockKind.QUOTE)
                }
                part.startsWith("<<<AV_LI>>>") -> {
                    val clean = stripTagsAndDecode(part.removePrefix("<<<AV_LI>>>"))
                    if (clean.isNotBlank()) out += ReaderBlock(clean, BlockKind.LIST_ITEM)
                }
                else -> {
                    val clean = stripTagsAndDecode(part)
                    if (clean.isNotBlank()) {
                        val kind = if (SCENE_DIVIDER_RE.matches(clean) && clean.any { !it.isLetterOrDigit() && !it.isWhitespace() }) {
                            BlockKind.SCENE_BREAK
                        } else BlockKind.BODY
                        out += ReaderBlock(if (kind == BlockKind.SCENE_BREAK) "•  •  •" else clean, kind)
                    }
                }
            }
        }
        return out
    }

    internal fun extractParagraphsFromXhtml(xhtml: String): List<String> =
        extractStructuredFromXhtml(xhtml)
            .filter { it.kind != BlockKind.SCENE_BREAK && it.kind != BlockKind.IMAGE }
            .map { it.text }

    private fun stripTagsAndDecode(s: String): String {
        val noTags = s.replace(HTML_TAG_RE, " ")
        val decoded = decodeHtmlEntities(noTags)
        return decoded.replace(MULTI_WS_RE, " ").trim()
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
        out = DEC_ENTITY_RE.replace(out) { m ->
            m.groupValues[1].toIntOrNull()?.let { String(Character.toChars(it)) } ?: m.value
        }
        out = HEX_ENTITY_RE.replace(out) { m ->
            m.groupValues[1].toIntOrNull(16)?.let { String(Character.toChars(it)) } ?: m.value
        }
        return out
    }

    internal fun resolveZipPath(baseDir: String, rel: String): String {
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

    internal fun decodeHref(href: String): String =
        runCatching { URLDecoder.decode(href, "UTF-8") }.getOrDefault(href)
}
