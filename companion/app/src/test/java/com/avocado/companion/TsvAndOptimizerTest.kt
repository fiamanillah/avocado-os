package com.avocado.companion

import com.avocado.companion.data.local.BookEntity
import com.avocado.companion.data.local.ClippingEntity
import com.avocado.companion.data.remote.PublicBookMetadata
import com.avocado.companion.data.sync.BookSyncRepository
import com.avocado.companion.data.sync.DeviceBookMeta
import com.avocado.companion.data.sync.DeviceStatus
import com.avocado.companion.data.sync.ManifestBookRow
import com.avocado.companion.data.sync.PluginInfoDto
import com.avocado.companion.data.sync.PosCodec
import com.avocado.companion.data.sync.TsvSyncCodec
import com.avocado.companion.data.sync.parseWifiUrlAndToken
import kotlinx.serialization.json.Json
import com.avocado.companion.engine.EpubOpfHelper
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
        val (fCh, fFrac) = EpubReaderEngine.mapProgressPctToChapterAndFrac(chs, 75)
        assertEquals(1, fCh)
        assertEquals(0.5f, fFrac, 0.05f)
        assertEquals(75, EpubReaderEngine.computeProgressPct(chs.map { it.copy(paragraphs = emptyList()) }, 1, 0, 2))
    }

    @Test
    fun parsePosPreservesHighlightNote() {
        val raw = """
            path=/sdcard/books/test.epub
            title=Test
            chapter=2
            page=5
            progress=40
            highlight_c=2|5|0|-1|-1|1700000000|Highlighted sentence
            highlight_note=0|My study note
        """.trimIndent()
        val parsed = TsvSyncCodec.parsePosFile(raw)
        assertEquals(1, parsed.highlights.size)
        assertEquals("Highlighted sentence", parsed.highlights[0].text)
        assertEquals("My study note", parsed.highlights[0].note)
    }

    @Test
    fun formatStructuredSubpathSanitizesTitleAuthorCategory() {
        val (cat, name) = com.avocado.companion.data.sync.LocalLibraryStore.formatStructuredSubpath(
            category = "Sci:Fi/Classics",
            title = "Dune: Messiah?",
            author = "Frank Herbert",
            fallbackFileName = "dune.epub"
        )
        assertEquals("Sci Fi Classics", cat)
        assertEquals("Dune Messiah - Frank Herbert.epub", name)
    }

    @Test
    fun removeHighlightFromPosShiftsSubsequentNotes() {
        val raw = """
            path=/sdcard/books/Dune.epub
            progress=35
            highlight_c=1|2|0|0|4|1700000001|First quote
            highlight_c=2|4|0|0|4|1700000002|Second quote
            highlight_c=3|8|0|0|4|1700000003|Third quote
            highlight_note=0|Note A
            highlight_note=2|Note C
        """.trimIndent()
        val (ok, updated) = TsvSyncCodec.removeHighlightFromPos(raw, 0, 1, "First quote")
        assertTrue(ok)
        val parsed = TsvSyncCodec.parsePosFile(updated)
        assertEquals(2, parsed.highlights.size)
        assertEquals("Second quote", parsed.highlights[0].text)
        assertEquals("", parsed.highlights[0].note)
        assertEquals("Third quote", parsed.highlights[1].text)
        assertEquals("Note C", parsed.highlights[1].note)
    }

    @Test
    fun nestedNcxTocAndClipParagraphMatching() {
        val ncx = """
            <ncx><navMap>
              <navPoint id="p1"><navLabel><text>Part One</text></navLabel><content src="text/part1.xhtml"/>
                <navPoint id="c1"><navLabel><text>Chapter 1</text></navLabel><content src="../text/ch1.xhtml#s1"/></navPoint>
              </navPoint>
            </navMap></ncx>
        """.trimIndent()
        val toc = EpubReaderEngine.parseNcxTocMap(ncx, "OEBPS/toc")
        assertEquals("Part One", toc["OEBPS/toc/text/part1.xhtml"])
        assertEquals("Chapter 1", toc["OEBPS/text/ch1.xhtml"])

        val paras = listOf("Opening line.", "This specific passage contains the quote.", "Closing line.")
        assertEquals(1, EpubReaderEngine.findParagraphMatchingClip(paras, "contains  the\nquote", 0))

        val chs = listOf(ReaderChapter(0, "One", byteLength = 100L), ReaderChapter(1, "Two", byteLength = 100L))
        assertEquals(75, EpubReaderEngine.computeProgressPctFromFrac(chs, 1, 0.5f))
    }

    @Test
    fun probeMetaAndCoverResolvesRelativeParentHref() {
        val tmp = java.io.File.createTempFile("rel_cover_test", ".epub")
        try {
            java.util.zip.ZipOutputStream(tmp.outputStream()).use { zos ->
                zos.putNextEntry(java.util.zip.ZipEntry("META-INF/container.xml"))
                zos.write("""<container><rootfiles><rootfile full-path="OEBPS/content.opf"/></rootfiles></container>""".toByteArray())
                zos.closeEntry()
                zos.putNextEntry(java.util.zip.ZipEntry("OEBPS/content.opf"))
                zos.write("""
                    <package><metadata>
                      <dc:title>Relative Cover Book</dc:title>
                      <dc:creator>Test Author</dc:creator>
                      <meta name="cover" content="cov"/>
                    </metadata><manifest>
                      <item id="cov" href="../Images/cover%20art.jpg" media-type="image/jpeg"/>
                    </manifest></package>
                """.trimIndent().toByteArray())
                zos.closeEntry()
                zos.putNextEntry(java.util.zip.ZipEntry("Images/cover art.jpg"))
                zos.write(ByteArray(128) { 0x55 })
                zos.closeEntry()
            }
            val probe = EpubOptimizer.probeMetaAndCover(tmp)!!
            assertEquals("Relative Cover Book", probe.title)
            assertEquals("Test Author", probe.author)
            assertEquals(128, probe.coverBytes?.size)
        } finally {
            tmp.delete()
        }
    }

    @Test
    fun extractStructuredXhtmlPreservesHeadingsQuotesAndBreaks() {
        val xhtml = """
            <html><body>
              <h2>Section Title</h2>
              <p>Body paragraph.</p>
              <hr/>
              <blockquote><p>Quoted wisdom one.</p><p>Quoted wisdom two.</p></blockquote>
              <ul><li>First bullet</li></ul>
              <p><img src="../images/map.png" alt="Map plate"/></p>
              <svg><image xlink:href="plate2.jpg"/></svg>
            </body></html>
        """.trimIndent()
        val blks = EpubReaderEngine.extractStructuredFromXhtml(xhtml, chapterDir = "OEBPS/Text")
        assertEquals(8, blks.size)
        assertEquals(com.avocado.companion.engine.BlockKind.HEADING, blks[0].kind)
        assertEquals("Section Title", blks[0].text)
        assertEquals(com.avocado.companion.engine.BlockKind.BODY, blks[1].kind)
        assertEquals(com.avocado.companion.engine.BlockKind.SCENE_BREAK, blks[2].kind)
        assertEquals(com.avocado.companion.engine.BlockKind.QUOTE, blks[3].kind)
        assertEquals(com.avocado.companion.engine.BlockKind.QUOTE, blks[4].kind)
        assertEquals(com.avocado.companion.engine.BlockKind.LIST_ITEM, blks[5].kind)
        assertEquals(com.avocado.companion.engine.BlockKind.IMAGE, blks[6].kind)
        assertEquals("OEBPS/images/map.png", blks[6].imagePath)
        assertEquals("Map plate", blks[6].text)
        assertEquals(com.avocado.companion.engine.BlockKind.IMAGE, blks[7].kind)
        assertEquals("OEBPS/Text/plate2.jpg", blks[7].imagePath)
    }

    @Test
    fun removeHighlightFromPosUsesPrefixAndDoesNotFallbackOnTextMiss() {
        val raw = "highlight=0|1|10|This is a fairly long highlighted passage that exceeds forty eight characters cleanly.\n"
        val (missed, unchanged) = TsvSyncCodec.removeHighlightFromPos(raw, 0, 0, "Completely different quote")
        assertTrue(!missed)
        assertEquals(raw, unchanged)

        val (prefixOk, updated) = TsvSyncCodec.removeHighlightFromPos(
            raw,
            99,
            0,
            "This is a fairly long highlighted passage that exceeds"
        )
        assertTrue(prefixOk)
        assertTrue(!updated.contains("highlight="))
    }

    @Test
    fun parseSyncManifestAndHashMapDiffHandlesAlignedMovedNewAndRemoved() {
        val rawTsv = """
            # header comment
            Dune.epub	aaaa111122223333	2048	1700000000	40	2	5	0	300	1700000050	1	0	Sci-Fi
            Fantasy/Mistborn.epub	bbbb111122223333	4096	1700000000	75	8	1	0	900	1700000900	4	2	Fantasy
            NewBook.epub	cccc111122223333	1024	1700000100	0	0	0	0	0	0	0	0	Uncategorized
        """.trimIndent()

        val manifest = TsvSyncCodec.parseSyncManifestTsv(rawTsv)
        assertEquals(3, manifest.size)
        assertEquals("Fantasy/Mistborn.epub", manifest[1].relPath)
        assertEquals(75, manifest[1].progressPct)

        val local = listOf(
            BookEntity(
                relPath = "Dune.epub",
                fileName = "Dune.epub",
                title = "Dune",
                author = "Frank Herbert",
                category = "Sci-Fi",
                progressPct = 40,
                chapterIdx = 2,
                pageIdx = 5,
                readingSeconds = 300,
                updatedTs = 1700000050,
                highlightCount = 1,
                bookmarkCount = 0,
                sizeBytes = 2048,
                bookHash = "aaaa111122223333",
                onDevice = true
            ),
            // Moved on device from root to Fantasy/, matched via bookHash + progress updated
            BookEntity(
                relPath = "Mistborn.epub",
                fileName = "Mistborn.epub",
                title = "Mistborn",
                author = "Brandon Sanderson",
                category = "Uncategorized",
                progressPct = 50,
                chapterIdx = 5,
                pageIdx = 2,
                readingSeconds = 600,
                updatedTs = 1700000100,
                highlightCount = 2,
                bookmarkCount = 1,
                sizeBytes = 4096,
                bookHash = "bbbb111122223333",
                onDevice = true
            ),
            // Deleted on device
            BookEntity(
                relPath = "OldRemoved.epub",
                fileName = "OldRemoved.epub",
                title = "Old",
                author = "Someone",
                bookHash = "dddd111122223333",
                onDevice = true
            ),
            // Phone-only local book must NEVER be marked removed
            BookEntity(
                relPath = "PhoneOnly.epub",
                fileName = "PhoneOnly.epub",
                title = "Local",
                author = "Phone",
                bookHash = "eeee111122223333",
                onDevice = false
            )
        )

        val diff = TsvSyncCodec.diffManifestBooks(local, manifest)
        assertEquals(1, diff.alignedCount)
        assertEquals(listOf("NewBook.epub"), diff.newRemoteEntries.map { it.relPath })
        assertEquals(1, diff.updatedEntities.size)
        assertEquals("Fantasy/Mistborn.epub", diff.updatedEntities[0].relPath)
        assertEquals(75, diff.updatedEntities[0].progressPct)
        assertEquals("Fantasy", diff.updatedEntities[0].category)
        assertEquals(listOf("Mistborn.epub", "OldRemoved.epub"), diff.removedRelPaths)
        assertEquals(listOf("Sci-Fi", "Fantasy", "Uncategorized"), diff.categoriesChanged)
    }

    @Test
    fun diffManifestBooksDoesNotStealPresentBookOnHashCollision() {
        val rawTsv = """
            B/readme.txt	sharedhash123456	512	1700000100	0	0	0	0	0	0	0	0	Docs
            A/readme.txt	sharedhash123456	512	1700000000	55	3	2	0	420	1700000050	1	0	Notes
        """.trimIndent()
        val manifest = TsvSyncCodec.parseSyncManifestTsv(rawTsv)
        val local = listOf(
            BookEntity(
                relPath = "A/readme.txt",
                fileName = "readme.txt",
                title = "Readme A",
                author = "Author A",
                category = "Notes",
                progressPct = 55,
                chapterIdx = 3,
                pageIdx = 2,
                readingSeconds = 420,
                updatedTs = 1700000050,
                highlightCount = 1,
                sizeBytes = 512,
                bookHash = "sharedhash123456",
                localCoverPath = "/covers/a.img",
                onDevice = true
            )
        )
        val diff = TsvSyncCodec.diffManifestBooks(local, manifest)
        assertEquals(1, diff.alignedCount)
        assertEquals(listOf("B/readme.txt"), diff.newRemoteEntries.map { it.relPath })
        assertTrue(diff.updatedEntities.isEmpty())
        assertTrue(diff.removedRelPaths.isEmpty())
    }

    @Test
    fun digestAlignmentRequiresMatchingClipSigAndEmptyFallbackAbortsPrune() {
        val status = DeviceStatus(
            connected = true,
            booksCount = 12,
            booksSig = "1111111111111111",
            stateSig = "2222222222222222",
            clipSig = "3333333333333333"
        )
        assertTrue(
            BookSyncRepository.isDigestAligned(
                status = status,
                deviceBookCount = 12,
                totalLocalBooks = 12,
                lastBooksSig = "1111111111111111",
                lastStateSig = "2222222222222222",
                lastClipSig = "3333333333333333",
                pushedLocal = false
            )
        )
        // Stale clipSig MUST NOT skip clipping sync even when booksSig + stateSig match
        assertTrue(
            !BookSyncRepository.isDigestAligned(
                status = status,
                deviceBookCount = 12,
                totalLocalBooks = 12,
                lastBooksSig = "1111111111111111",
                lastStateSig = "2222222222222222",
                lastClipSig = "staleclip00000000",
                pushedLocal = false
            )
        )
        // Empty fallback library list while device status claims booksCount > 0 MUST abort prune
        assertTrue(BookSyncRepository.isUnsafeEmptyFallback(remoteCount = 0, statusBooksCount = 12))
        assertTrue(!BookSyncRepository.isUnsafeEmptyFallback(remoteCount = 0, statusBooksCount = 0))
    }

    @Test
    fun diffManifestMatchesMovedBooksAndEnforcesHttps() {
        val local = listOf(
            BookEntity(
                relPath = "Dune.epub",
                fileName = "Dune.epub",
                title = "Dune",
                author = "Frank Herbert",
                sizeBytes = 123456L,
                bookHash = "",
                progressPct = 42,
                onDevice = true
            )
        )
        val manifest = listOf(
            ManifestBookRow(
                relPath = "SciFi/Dune.epub",
                bookHash = TsvSyncCodec.fnv1a64FilenameHex("SciFi/Dune.epub"),
                sizeBytes = 123456L,
                mtimeSec = 1000L,
                progressPct = 42,
                chapterIdx = 3,
                pageIdx = 2,
                finished = false,
                readingSeconds = 600L,
                updatedTs = 1700000000L,
                highlightCount = 1,
                bookmarkCount = 0,
                category = "Sci-Fi"
            )
        )
        val diff = TsvSyncCodec.diffManifestBooks(local, manifest)
        assertEquals(0, diff.newRemoteEntries.size)
        assertEquals(1, diff.updatedEntities.size)
        assertEquals("SciFi/Dune.epub", diff.updatedEntities[0].relPath)
        assertEquals(42, diff.updatedEntities[0].progressPct)
        assertEquals(listOf("Dune.epub"), diff.removedRelPaths)

        // Public HTTP upgrades to HTTPS; local LAN HTTP stays intact
        assertEquals("https://sync.koreader.rocks", PosCodec.requireHttpsUnlessLan("http://sync.koreader.rocks/"))
        assertEquals("http://192.168.4.1:8080", PosCodec.requireHttpsUnlessLan("http://192.168.4.1:8080"))
        assertEquals("http://10.0.0.5:8080", PosCodec.requireHttpsUnlessLan("http://10.0.0.5:8080"))
        assertEquals(
            "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad",
            PosCodec.sha256Hex("abc".toByteArray())
        )

        // Strict OPF subject + series parsing
        val opf = """
            <metadata>
              <dc:title>Foundation</dc:title>
              <dc:creator>Isaac Asimov</dc:creator>
              <dc:subjectivity>ignored</dc:subjectivity>
              <dc:subject>Sci-Fi</dc:subject>
              <dc:subject lang="en">Space Opera</dc:subject>
              <meta name="calibre:series" content="Foundation Series"/>
              <meta name="calibre:series_index" content="2.0"/>
            </metadata>
        """.trimIndent()
        val parsed = EpubOpfHelper.parseOpfMetadata(opf, "Fallback")
        assertEquals("Foundation", parsed.title)
        assertEquals("Isaac Asimov", parsed.author)
        assertEquals("Sci-Fi, Space Opera", parsed.genresCsv)
        assertEquals("Foundation Series", parsed.series)
        assertEquals(2.0f, parsed.seriesIndex)
    }
}
