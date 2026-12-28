package com.avocado.companion

import com.avocado.companion.data.local.BookEntity
import com.avocado.companion.data.local.ClippingEntity
import com.avocado.companion.data.remote.PublicBookMetadata
import com.avocado.companion.data.sync.BookSyncRepository
import com.avocado.companion.data.sync.DeviceBookMeta
import com.avocado.companion.data.sync.PluginInfoDto
import com.avocado.companion.data.sync.TsvSyncCodec
import com.avocado.companion.data.sync.parseWifiUrlAndToken
import kotlinx.serialization.json.Json
import com.avocado.companion.engine.EpubOptimizationOptions
import com.avocado.companion.engine.EpubOptimizer
import com.avocado.companion.engine.EpubReaderEngine
import com.avocado.companion.engine.MediaImageDecoder
import com.avocado.companion.engine.ReaderChapter
import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.junit.Test

class TsvAndOptimizerTest {
    @Test
    fun categoriesRoundTrip() {
        val books = listOf(
            BookEntity(
                relPath = "SciFi/Dune.epub",
                fileName = "Dune.epub",
                title = "Dune",
                author = "Frank Herbert",
                category = "Dune",
                series = "Dune",
                seriesIndex = 1f,
                genresCsv = "Sci-Fi, Classic"
            )
        )
        val tsv = TsvSyncCodec.serializeCategoriesTsv(books)
        val parsed = TsvSyncCodec.parseCategoriesTsv(tsv)
        assertEquals(1, parsed.size)
        assertEquals("SciFi/Dune.epub", parsed[0].relPath)
        assertEquals("Dune", parsed[0].category)
        assertEquals(1f, parsed[0].seriesIndex)
    }

    @Test
    fun parsePosAndFormatClippings() {
        val raw = """
            version=1
            path=/sdcard/books/Dune.epub
            title=Dune
            progress=42
            seconds=3600
            highlight_c=2|5|1|0|4|1735200000|Fear is the mind-killer.
        """.trimIndent()
        val rec = TsvSyncCodec.parsePosFile(raw)
        assertEquals(42, rec.progressPct)
        assertEquals(3600L, rec.readingSeconds)
        assertEquals(1, rec.highlights.size)
        assertEquals("Fear is the mind-killer.", rec.highlights[0].text)

        val txt = TsvSyncCodec.formatMyClippingsTxt(
            listOf(ClippingEntity(bookRelPath = "Dune.epub", bookTitle = "Dune", chapterIdx = 2, pageIdx = 5, highlightIdx = 0, text = "Fear is the mind-killer."))
        )
        assertTrue(txt.contains("Dune"))
        assertTrue(txt.contains("Fear is the mind-killer."))
    }

    @Test
    fun parseWifiUrlTokenAndPluginDto() {
        val (base, tok) = parseWifiUrlAndToken("http://192.168.4.1:8080/?token=281974")
        assertEquals("http://192.168.4.1:8080", base)
        assertEquals("281974", tok)

        val json = Json { ignoreUnknownKeys = true }
        val dto = json.decodeFromString<PluginInfoDto>(
            """{"id":"calculator","name":"Calculator","version":"1.0.0","description":"Math","elf_url":"https://example.com/app.elf"}"""
        )
        assertEquals("calculator", dto.id)
        assertEquals("Calculator", dto.name)
    }

    @Test
    fun patchOpfInjectsSeriesAndSubjects() {
        val opf = """<package><metadata><dc:title>Dune</dc:title><dc:creator>Frank Herbert</dc:creator></metadata></package>"""
        val patched = EpubOptimizer.patchOpfMetadata(
            opf,
            EpubOptimizationOptions(overrideSeries = "Dune", overrideSeriesIndex = 1f, overrideGenresCsv = "Sci-Fi, Classic")
        )
        assertTrue(patched.contains("calibre:series"))
        assertTrue(patched.contains("<dc:subject>Sci-Fi</dc:subject>"))
    }

    @Test
    fun partialMd5MatchesKoreaderSpec() {
        val tmp = java.io.File.createTempFile("kosync_test", ".epub")
        try {
            tmp.writeBytes("PK\u0003\u0004avocado-sample-book-content".toByteArray())
            val h1 = TsvSyncCodec.koreaderPartialMd5(tmp)
            val h2 = TsvSyncCodec.md5Hex("PK\u0003\u0004avocado-sample-book-content")
            assertEquals(32, h1.length)
            assertEquals(h2, h1)
        } finally {
            tmp.delete()
        }
    }

    @Test
    fun decodes4bppEinkBmpScreenshot() {
        // Minimal 2x2 uncompressed 4bpp bottom-up BMP matching Metalio save_screenshot_bmp()
        val dataOff = 14 + 40 + 16 * 4
        val rowStride = 4 // 2 pixels * 4bpp padded to 4-byte boundary
        val bmp = ByteArray(dataOff + rowStride * 2)
        bmp[0] = 'B'.code.toByte()
        bmp[1] = 'M'.code.toByte()
        bmp[10] = dataOff.toByte()
        bmp[14] = 40 // BITMAPINFOHEADER
        bmp[18] = 2  // width = 2
        bmp[22] = 2  // height = 2 (bottom-up)
        bmp[26] = 1  // planes
        bmp[28] = 4  // 4bpp
        // Palette entry 0 = black (0,0,0), entry 15 = white (255,255,255), entry 8 = mid gray (128,128,128)
        val p15 = 14 + 40 + 15 * 4
        bmp[p15] = 0xFF.toByte(); bmp[p15 + 1] = 0xFF.toByte(); bmp[p15 + 2] = 0xFF.toByte()
        val p8 = 14 + 40 + 8 * 4
        bmp[p8] = 0x80.toByte(); bmp[p8 + 1] = 0x80.toByte(); bmp[p8 + 2] = 0x80.toByte()
        // Bottom row (visual row y=1): pixel(0,1)=15, pixel(1,1)=8 -> 0xF8
        bmp[dataOff] = 0xF8.toByte()
        // Top row (visual row y=0): pixel(0,0)=0, pixel(1,0)=15 -> 0x0F
        bmp[dataOff + rowStride] = 0x0F.toByte()

        val decoded = MediaImageDecoder.decodeBmpToArgbPixels(bmp)!!
        assertEquals(2, decoded.width)
        assertEquals(2, decoded.height)
        assertEquals(0xFF000000.toInt(), decoded.argbPixels[0])
        assertEquals(0xFFFFFFFF.toInt(), decoded.argbPixels[1])
        assertEquals(0xFFFFFFFF.toInt(), decoded.argbPixels[2])
        assertEquals(0xFF808080.toInt(), decoded.argbPixels[3])
    }

    @Test
    fun readerMetadataWinsAndOnlineFillsMissingGaps() {
        val base = BookEntity(relPath = "Dune.epub", fileName = "Dune.epub", title = "Dune", author = "Unknown Author")
        val readerMeta = DeviceBookMeta(
            title = "Dune (Reader Edition)",
            author = "Frank Herbert",
            publisher = "Chilton Books",
            publishYear = "1965",
            estimatedPages = 412,
            isbn = "",
            description = ""
        )
        val onlineFallback = PublicBookMetadata(
            title = "Dune Online",
            author = "F. Herbert",
            publisher = "Ace",
            publishYear = "1990",
            pageCount = 688,
            isbn = "9780441172719",
            description = "Desert planet Arrakis."
        )
        val (merged, shouldWriteBack) = BookSyncRepository.mergeReaderFirstMetadata(base, readerMeta, onlineFallback)
        // Reader fields MUST win over online
        assertEquals("Dune (Reader Edition)", merged.title)
        assertEquals("Frank Herbert", merged.author)
        assertEquals("Chilton Books", merged.publisher)
        assertEquals("1965", merged.publishYear)
        assertEquals(412, merged.pageCount)
        // Missing reader fields MUST be filled from online & flagged for reader sync
        assertEquals("9780441172719", merged.isbn)
        assertEquals("Desert planet Arrakis.", merged.description)
        assertTrue(shouldWriteBack)
    }

    @Test
    fun subfolderFnv1aHashMatchesFirmware() {
        val hSub = TsvSyncCodec.fnv1a64FilenameHex("Fantasy/Mistborn.epub")
        val hBase = TsvSyncCodec.fnv1a64FilenameHex("Mistborn.epub")
        assertEquals(16, hSub.length)
        assertTrue(hSub != hBase)
        assertEquals("2f4720c7471022b4", hSub)
    }

    @Test
    fun parsePosIncludesChapterAndPage() {
        val raw = "version=1\npath=/sdcard/books/Dune.epub\nchapter=4\npage=11\nprogress=65\nupdated_ts=1735400000\n"
        val rec = TsvSyncCodec.parsePosFile(raw)
        assertEquals(4, rec.chapterIdx)
        assertEquals(11, rec.pageIdx)
        assertEquals(65, rec.progressPct)
    }

    @Test
    fun epubReaderEngineExtractsParagraphsAndComputesProgress() {
        val html = "<html><body><h1>Chapter One</h1><p>First &ldquo;paragraph&rdquo; text.</p><p>Second &mdash; line.</p></body></html>"
        val paras = EpubReaderEngine.extractParagraphsFromXhtml(html)
        assertEquals(3, paras.size)
        assertEquals("Chapter One", paras[0])
        assertEquals("First “paragraph” text.", paras[1])
        assertEquals("Second — line.", paras[2])

        val chs = listOf(
            ReaderChapter(0, "One", listOf("a", "b"), 100L),
            ReaderChapter(1, "Two", listOf("c", "d"), 100L)
        )
        assertEquals(25, EpubReaderEngine.computeProgressPct(chs, 0, 0))
        assertEquals(75, EpubReaderEngine.computeProgressPct(chs, 1, 0))
        val mapped = EpubReaderEngine.mapProgressPctToChapterPara(chs, 75)
        assertEquals(1, mapped.first)
    }
}
