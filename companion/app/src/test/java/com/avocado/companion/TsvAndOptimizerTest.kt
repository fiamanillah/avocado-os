package com.avocado.companion

import com.avocado.companion.data.local.BookEntity
import com.avocado.companion.data.local.ClippingEntity
import com.avocado.companion.data.local.DailyStatEntity
import com.avocado.companion.data.remote.PublicBookMetadata
import com.avocado.companion.data.sync.BookIdentity
import com.avocado.companion.data.sync.BookSyncRepository
import com.avocado.companion.data.sync.DeviceBookMeta
import com.avocado.companion.data.sync.DeviceStatsSummary
import com.avocado.companion.data.sync.DeviceStatus
import com.avocado.companion.data.sync.DeviceTransport
import com.avocado.companion.data.sync.ManifestBookRow
import com.avocado.companion.data.sync.PluginInfoDto
import com.avocado.companion.data.sync.PosCodec
import com.avocado.companion.data.sync.StatsSyncPayload
import com.avocado.companion.data.sync.TsvSyncCodec
import com.avocado.companion.data.sync.WifiDeviceTransport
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
            """{"id":"calculator","name":"Calculator","version":"1.0.0","icon":"calculator","description":"Math","elf_url":"https://example.com/app.elf"}"""
        )
        assertEquals("calculator", dto.id)
        assertEquals("Calculator", dto.name)
        assertEquals("calculator", dto.icon)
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
        assertEquals(25, EpubReaderEngine.computeProgressPctFromFrac(chs, 0, 0.5f))
        assertEquals(75, EpubReaderEngine.computeProgressPctFromFrac(chs, 1, 0.5f))
        val (fCh, fFrac) = EpubReaderEngine.mapProgressPctToChapterAndFrac(chs, 75)
        assertEquals(1, fCh)
        assertEquals(0.5f, fFrac, 0.05f)
        assertEquals(75, EpubReaderEngine.computeProgressPctFromFrac(chs.map { it.copy(paragraphs = emptyList()) }, 1, 0.5f))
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

    @Test
    fun epubReaderInlineSpansLinksAndTimeLeft() {
        val xhtml = """
            <html><body>
              <p>Hello <b>bold</b> and <i>italic</i> <a href="notes.xhtml#fn1"><sup>1</sup></a> end.</p>
              <pre>val x = 1</pre>
            </body></html>
        """.trimIndent()
        val blocks = EpubReaderEngine.extractStructuredFromXhtml(xhtml, "OEBPS/text")
        assertEquals(2, blocks.size)
        val p = blocks[0]
        assertEquals("Hello bold and italic 1 end.", p.text)
        assertEquals(3, p.spans.size)
        assertEquals("bold", p.text.substring(p.spans[0].start, p.spans[0].end))
        assertEquals("italic", p.text.substring(p.spans[1].start, p.spans[1].end))
        assertEquals("1", p.text.substring(p.spans[2].start, p.spans[2].end))
        assertEquals(1, p.links.size)
        assertEquals("OEBPS/text/notes.xhtml#fn1", p.links[0].href)
        assertEquals("1", p.text.substring(p.links[0].start, p.links[0].end))
        assertEquals(com.avocado.companion.engine.BlockKind.CODE_BLOCK, blocks[1].kind)
        assertEquals("val x = 1", blocks[1].text)

        val chs = listOf(
            ReaderChapter(0, "One", byteLength = 2600L),
            ReaderChapter(1, "Two", byteLength = 1300L)
        )
        val (chMin, bookMin) = EpubReaderEngine.estimateMinutesLeft(chs, 0, 0.5f)
        assertEquals(1, chMin)
        assertEquals(2, bookMin)
    }

    @Test
    fun opfCoverHrefSupportsReversedMetaAndGuideFallbacks() {
        val reversedMetaOpf = """
            <package><metadata>
              <meta content="cover-image" name="cover"/>
            </metadata><manifest>
              <item href="images/9780316092791.jpg" id="cover-image" media-type="image/jpeg"/>
            </manifest></package>
        """.trimIndent()
        assertEquals("images/9780316092791.jpg", EpubOpfHelper.resolveOpfCoverHref(reversedMetaOpf))

        val guideCoverOpf = """
            <package><metadata><dc:title>6 Glasses</dc:title></metadata><manifest>
              <item href="images/cover.jpg" id="Image45" media-type="image/jpeg"/>
            </manifest><guide>
              <reference href="images/cover.jpg" title="Cover Page" type="cover"/>
            </guide></package>
        """.trimIndent()
        assertEquals("images/cover.jpg", EpubOpfHelper.resolveOpfCoverHref(guideCoverOpf))

        // Verify probeMetaAndCover extracts cover.html -> <img src="..."> too
        val tmp = java.io.File.createTempFile("guide_html_cover", ".epub")
        try {
            java.util.zip.ZipOutputStream(java.io.FileOutputStream(tmp)).use { z ->
                z.putNextEntry(java.util.zip.ZipEntry("META-INF/container.xml"))
                z.write("""<container><rootfiles><rootfile full-path="OEBPS/content.opf"/></rootfiles></container>""".toByteArray())
                z.closeEntry()
                z.putNextEntry(java.util.zip.ZipEntry("OEBPS/content.opf"))
                z.write(
                    """<package><metadata><dc:title>Note Cover</dc:title></metadata><manifest><item href="cover.html" id="c" media-type="application/xhtml+xml"/><item href="images/front.jpg" id="img" media-type="image/jpeg"/></manifest><guide><reference href="cover.html" type="cover"/></guide></package>""".toByteArray()
                )
                z.closeEntry()
                z.putNextEntry(java.util.zip.ZipEntry("OEBPS/cover.html"))
                z.write("""<html><body><img src="images/front.jpg"/></body></html>""".toByteArray())
                z.closeEntry()
                z.putNextEntry(java.util.zip.ZipEntry("OEBPS/images/front.jpg"))
                z.write(ByteArray(128) { 0x5A })
                z.closeEntry()
            }
            val probe = EpubOptimizer.probeMetaAndCover(tmp)!!
            assertEquals("Note Cover", probe.title)
            assertEquals(128, probe.coverBytes?.size)
        } finally {
            tmp.delete()
        }
    }

    @Test
    fun colorOptimizerDetectionCategoryInferenceAndEta() {
        // Default optimizer options preserve color and strip embedded fonts
        val defaults = EpubOptimizationOptions()
        assertTrue(!defaults.grayscaleImages)
        assertTrue(defaults.stripEmbeddedFonts)
        assertTrue(defaults.downscaleImagesForEink)

        // Category inference picks primary genre or series when explicit category is missing
        assertEquals("Sci-Fi", EpubOpfHelper.inferCategory("Uncategorized", "Sci-Fi, Classic", "Dune"))
        assertEquals("Dune", EpubOpfHelper.inferCategory("", "", "Dune"))
        assertEquals("History", EpubOpfHelper.inferCategory("History", "Nonfiction", ""))
        assertEquals("Uncategorized", EpubOpfHelper.inferCategory("", "", ""))

        // ETA estimator uses observed pace when done > 0 and fallback before first completion
        assertEquals(6, BookSyncRepository.estimateRemainingSeconds(0, 4, 0L, fallbackPerItemMs = 1500L))
        assertEquals(6, BookSyncRepository.estimateRemainingSeconds(2, 5, 4000L))
        assertEquals(0, BookSyncRepository.estimateRemainingSeconds(5, 5, 5000L))

        // needsReaderOptimization triggers for embedded fonts and clears once optimized marker is patched
        val rawEpub = java.io.File.createTempFile("raw_book", ".epub")
        val optEpub = java.io.File.createTempFile("opt_book", ".epub")
        try {
            java.util.zip.ZipOutputStream(java.io.FileOutputStream(rawEpub)).use { z ->
                z.putNextEntry(java.util.zip.ZipEntry("META-INF/container.xml"))
                z.write("""<container><rootfiles><rootfile full-path="content.opf"/></rootfiles></container>""".toByteArray())
                z.closeEntry()
                z.putNextEntry(java.util.zip.ZipEntry("content.opf"))
                z.write("""<package><metadata><dc:title>Book</dc:title><dc:subject>Physics</dc:subject></metadata><manifest><item href="font.ttf" id="f" media-type="application/x-font-ttf"/></manifest></package>""".toByteArray())
                z.closeEntry()
                z.putNextEntry(java.util.zip.ZipEntry("OEBPS/Fonts/Lora.ttf"))
                z.write(ByteArray(256) { 1 })
                z.closeEntry()
            }
            assertTrue(EpubOptimizer.needsReaderOptimization(rawEpub))

            java.util.zip.ZipOutputStream(java.io.FileOutputStream(optEpub)).use { z ->
                z.putNextEntry(java.util.zip.ZipEntry("META-INF/container.xml"))
                z.write("""<container><rootfiles><rootfile full-path="content.opf"/></rootfiles></container>""".toByteArray())
                z.closeEntry()
                z.putNextEntry(java.util.zip.ZipEntry("content.opf"))
                val patched = EpubOptimizer.patchOpfMetadata(
                    """<package><metadata><dc:title>Book</dc:title></metadata></package>""",
                    EpubOptimizationOptions(stripEmbeddedFonts = true)
                )
                assertTrue(EpubOpfHelper.hasOptimizedMarker(patched))
                z.write(patched.toByteArray())
                z.closeEntry()
            }
            assertTrue(!EpubOptimizer.needsReaderOptimization(optEpub))
        } finally {
            rawEpub.delete()
            optEpub.delete()
        }
    }

    @Test
    fun lanHostUserinfoBypassBlockedAndMediaRelKeyMatchesFirmware() {
        assertTrue(!PosCodec.isLocalOrLanHost("http://192.168.1.1@evil.com/path"))
        assertTrue(!PosCodec.isLocalOrLanHost("http://sync.koreader.rocks"))
        assertTrue(PosCodec.isLocalOrLanHost("http://192.168.4.1:8080/api/status"))
        assertTrue(PosCodec.isLocalOrLanHost("http://172.16.0.5:8080"))
        assertTrue(!PosCodec.isLocalOrLanHost("http://172.32.0.5:8080"))
        assertEquals(
            "Classics/books/Dune.epub",
            PosCodec.normalizeMediaRelKey("/sdcard/books/Classics/books/Dune.epub")
        )
        assertEquals(
            "SciFi/Dune.epub",
            PosCodec.normalizeMediaRelKey("/metalio/e-ink/books/SciFi/Dune.epub")
        )
    }

    @Test
    fun bookIdentitySeparatesVolumesAndMergesDuplicatesKeepingProgress() {
        val vol1 = BookEntity(
            relPath = "Islam & Quran/The Biography of Prophet Muhammad (Vol. 1 - Makkah).epub",
            fileName = "The Biography of Prophet Muhammad (Vol. 1 - Makkah).epub",
            title = "The Biography of Prophet Muhammad — Vol. 1: Makkah",
            author = "Mohammed Thajammul Hussain Manna",
            category = "Islam & Quran",
            series = "The Biography of Prophet Muhammad",
            seriesIndex = 1f,
            sizeBytes = 1_200_000L,
            bookHash = "hash_v1"
        )
        val vol2 = BookEntity(
            relPath = "Islam & Quran/The Biography of Prophet Muhammad (Vol. 2 - Madinah).epub",
            fileName = "The Biography of Prophet Muhammad (Vol. 2 - Madinah).epub",
            title = "The Biography of Prophet Muhammad — Vol. 2: Madinah",
            author = "Mohammed Thajammul Hussain Manna",
            category = "Islam & Quran",
            series = "The Biography of Prophet Muhammad",
            seriesIndex = 2f,
            sizeBytes = 1_300_000L,
            bookHash = "hash_v2"
        )
        // Separate volumes must never collide
        assertTrue(!BookIdentity.isSameBook(vol1, vol2))

        // Duplicate copy of Vol 1 (old uncategorized file on device vs newer categorized SAF update)
        val oldDeviceVol1 = vol1.copy(
            relPath = "Uncategorized/The Biography of Prophet Muhammad (Vol. 1 - Makkah) (1).epub",
            fileName = "The Biography of Prophet Muhammad (Vol. 1 - Makkah) (1).epub",
            category = "Uncategorized",
            bookHash = "hash_v1_old",
            onDevice = true,
            progressPct = 42,
            chapterIdx = 18,
            pageIdx = 7,
            readingSeconds = 5400L,
            updatedTs = 1700000000L,
            highlightCount = 4
        )
        val newLocalVol1 = vol1.copy(
            sizeBytes = 1_450_000L,
            onDevice = false,
            pendingUploadToDevice = true,
            progressPct = 0,
            updatedTs = 1798708000L // newer file mtime from updated EPUB
        )
        assertTrue(BookIdentity.isSameBook(oldDeviceVol1, newLocalVol1))

        val merged = BookIdentity.chooseWinnerAndMerge(
            group = listOf(oldDeviceVol1, newLocalVol1),
            inSafPaths = setOf(newLocalVol1.relPath),
            fileMtimes = mapOf(newLocalVol1.relPath to 1798708000_000L)
        )
        assertEquals(newLocalVol1.relPath, merged.winner.relPath)
        assertEquals(listOf(oldDeviceVol1.relPath), merged.losers.map { it.relPath })
        // Active reading progress & stats from the older duplicate MUST survive on the updated file!
        assertEquals(42, merged.winner.progressPct)
        assertEquals(18, merged.winner.chapterIdx)
        assertEquals(7, merged.winner.pageIdx)
        assertEquals(5400L, merged.winner.readingSeconds)
        assertEquals(4, merged.winner.highlightCount)
        assertEquals(true, merged.winner.pendingUploadToDevice)
        assertEquals("Islam & Quran", merged.winner.category)
    }

    @Test
    fun reconcileLibraryStateDeduplicatesSafAndDbAndPrunesMissingLocal() {
        val staleSaf = BookEntity(
            relPath = "The Biography (1).epub",
            fileName = "The Biography (1).epub",
            title = "The Biography",
            author = "Manna",
            category = "Uncategorized",
            bookHash = "h_old",
            sizeBytes = 500_000L,
            onDevice = true,
            progressPct = 35,
            readingSeconds = 900L,
            updatedTs = 1000L
        )
        val freshSaf = BookEntity(
            relPath = "Islam & Quran/The Biography.epub",
            fileName = "The Biography.epub",
            title = "The Biography",
            author = "Manna",
            category = "Islam & Quran",
            bookHash = "h_new",
            sizeBytes = 620_000L,
            onDevice = false,
            pendingUploadToDevice = true,
            updatedTs = 2000L
        )
        val deletedLocal = BookEntity(
            relPath = "Removed.epub",
            fileName = "Removed.epub",
            title = "Removed Book",
            author = "Someone",
            onDevice = false
        )
        val deviceOnlyDb = BookEntity(
            relPath = "OldFolder/The Biography.epub",
            fileName = "The Biography.epub",
            title = "The Biography",
            author = "Manna",
            bookHash = "h_dev",
            onDevice = true,
            bookmarkCount = 3
        )

        val res = BookIdentity.reconcileLibraryState(
            scannedFiles = listOf(
                BookIdentity.ScannedBookInput(staleSaf.relPath, 1000L, staleSaf, dirty = false),
                BookIdentity.ScannedBookInput(freshSaf.relPath, 2000L, freshSaf, dirty = true)
            ),
            existingBooks = listOf(staleSaf, freshSaf, deletedLocal, deviceOnlyDb),
            prevCatalogBookRels = setOf(staleSaf.relPath, deletedLocal.relPath)
        )

        assertEquals(listOf(freshSaf.relPath), res.survivingByDocRel.keys.toList())
        assertEquals(listOf(staleSaf.relPath), res.loserDocRels)
        assertTrue(res.deleteRelPaths.contains(staleSaf.relPath))
        assertTrue(res.deleteRelPaths.contains(deletedLocal.relPath))
        assertTrue(res.deleteRelPaths.contains(deviceOnlyDb.relPath))
        assertTrue(res.deviceCleanupPaths.contains(staleSaf.relPath))
        assertTrue(res.deviceCleanupPaths.contains(deviceOnlyDb.relPath))

        val winner = res.survivingByDocRel[freshSaf.relPath]!!
        assertEquals(35, winner.progressPct)
        assertEquals(900L, winner.readingSeconds)
        assertEquals(3, winner.bookmarkCount)
        assertEquals(true, winner.pendingUploadToDevice)
    }

    @Test
    fun diffManifestPreservesPendingUploadWhenLocalFileSizeDiffers() {
        val modifiedLocal = BookEntity(
            relPath = "Islam & Quran/Vol1.epub",
            fileName = "Vol1.epub",
            title = "Vol 1",
            author = "Manna",
            category = "Islam & Quran",
            sizeBytes = 2_450_000L,
            bookHash = "abc",
            onDevice = true,
            pendingUploadToDevice = true,
            progressPct = 10,
            updatedTs = 1000L
        )
        val staleRemoteRow = ManifestBookRow(
            relPath = "Islam & Quran/Vol1.epub",
            bookHash = "abc",
            sizeBytes = 2_100_000L,
            mtimeSec = 900L,
            progressPct = 25,
            chapterIdx = 5,
            pageIdx = 2,
            finished = false,
            readingSeconds = 400L,
            updatedTs = 1200L,
            highlightCount = 1,
            bookmarkCount = 0,
            category = "Islam & Quran"
        )
        val diff = TsvSyncCodec.diffManifestBooks(listOf(modifiedLocal), listOf(staleRemoteRow))
        assertEquals(1, diff.updatedEntities.size)
        val updated = diff.updatedEntities.first()
        // Reading progress merges from reader, while pendingUploadToDevice + new size stay intact!
        assertEquals(25, updated.progressPct)
        assertEquals(2_450_000L, updated.sizeBytes)
        assertEquals(true, updated.pendingUploadToDevice)
    }

    @Test
    fun diffManifestPrefersEreaderProgressWhenNotPendingLocalPush() {
        val localStalePreview = BookEntity(
            relPath = "Fiction/Dune.epub",
            fileName = "Dune.epub",
            title = "Dune",
            author = "Frank Herbert",
            sizeBytes = 1_000_000L,
            bookHash = "h1",
            onDevice = true,
            pendingProgressSync = false,
            progressPct = 60,
            chapterIdx = 8,
            pageIdx = 12,
            readingSeconds = 4000L,
            finished = false,
            updatedTs = 5000L // even if phone preview timestamp looked newer
        )
        val eReaderPrimary = ManifestBookRow(
            relPath = "Fiction/Dune.epub",
            bookHash = "h1",
            sizeBytes = 1_000_000L,
            mtimeSec = 1000L,
            progressPct = 35,
            chapterIdx = 4,
            pageIdx = 3,
            finished = false,
            readingSeconds = 2200L,
            updatedTs = 2000L,
            highlightCount = 0,
            bookmarkCount = 0,
            category = "Fiction"
        )
        val diff = TsvSyncCodec.diffManifestBooks(listOf(localStalePreview), listOf(eReaderPrimary))
        assertEquals(1, diff.updatedEntities.size)
        val updated = diff.updatedEntities.first()
        assertEquals(35, updated.progressPct)
        assertEquals(4, updated.chapterIdx)
        assertEquals(3, updated.pageIdx)
        assertEquals(2200L, updated.readingSeconds)
        assertEquals(2000L, updated.updatedTs)
    }

    @Test
    fun findParagraphMatchingClipFindsExactPrefixAndFallsBack() {
        val paras = listOf(
            "Opening sentence of chapter.",
            "I must not fear. Fear is the mind-killer. Fear is the little-death.",
            "Closing thought."
        )
        assertEquals(
            1,
            EpubReaderEngine.findParagraphMatchingClip(paras, "Fear is the mind-killer.", fallbackIdx = 0)
        )
        assertEquals(
            1,
            EpubReaderEngine.findParagraphMatchingClip(paras, "   I must not fear. Fear is the mind-killer.  ", fallbackIdx = 2)
        )
        assertEquals(
            2,
            EpubReaderEngine.findParagraphMatchingClip(paras, "Nonexistent quote", fallbackIdx = 2)
        )
    }

    @Test
    fun posCodecAndCorruptPosOrImageSafe() {
        val corrupt = "corrupt_line_without_equals\nchapter=notanumber\nprogress=999\nhighlight_c=bad|parts\n"
        val rec = TsvSyncCodec.parsePosFile(corrupt)
        assertEquals(0, rec.chapterIdx)
        assertEquals(100, rec.progressPct)
        assertTrue(rec.highlights.isEmpty())

        assertTrue(MediaImageDecoder.decodeBmpToArgbPixels(ByteArray(4)) == null)
    }

    @Test
    fun deviceTransportFetchStatsResultPropagatesFailuresAndSummary() {
        val failing = WifiDeviceTransport(
            baseUrlProvider = { "http://127.0.0.1:1" },
            tokenProvider = { "" }
        )
        val res = kotlinx.coroutines.runBlocking { failing.fetchStatsResult() }
        assertTrue(res.isFailure)

        val payload = StatsSyncPayload(
            summary = DeviceStatsSummary(todayMinutes = 25, weekMinutes = 140, currentStreak = 5, booksFinishedYear = 3),
            days = listOf(DailyStatEntity("2026-12-31", minutes = 25, pages = 40))
        )
        assertEquals(140, payload.summary?.weekMinutes)
        assertEquals(1, payload.days.size)
    }
}
