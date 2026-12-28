package com.avocado.companion.data.sync

import com.avocado.companion.data.local.BookEntity
import com.avocado.companion.data.local.ClippingEntity
import com.avocado.companion.data.local.DailyStatEntity
import java.io.File
import java.io.RandomAccessFile
import java.security.MessageDigest

data class CategoryRow(
    val relPath: String,
    val category: String,
    val series: String = "",
    val seriesIndex: Float = 0f,
    val genres: String = ""
)

data class ParsedPosRecord(
    val bookPath: String = "",
    val bookTitle: String = "",
    val chapterIdx: Int = 0,
    val pageIdx: Int = 0,
    val progressPct: Int = 0,
    val finished: Boolean = false,
    val readingSeconds: Long = 0L,
    val updatedTs: Long = 0L,
    val bookmarkCount: Int = 0,
    val highlights: List<ParsedHighlight> = emptyList()
)

data class ParsedHighlight(
    val chapterIdx: Int,
    val pageIdx: Int,
    val text: String,
    val createdTs: Long = 0L,
    val note: String = ""
)

data class ManifestDiffResult(
    val newRemoteEntries: List<ManifestBookRow>,
    val updatedEntities: List<BookEntity>,
    val removedRelPaths: List<String>,
    val alignedCount: Int,
    val categoriesChanged: List<String>
)

object TsvSyncCodec {

    fun parseSyncManifestTsv(text: String): List<ManifestBookRow> {
        val out = ArrayList<ManifestBookRow>()
        for (raw in text.lineSequence()) {
            val line = raw.trimEnd('\r')
            if (line.isBlank() || line.startsWith("#")) continue
            val cols = line.split('\t')
            if (cols.size < 13 || cols[0].isBlank()) continue
            out += ManifestBookRow(
                relPath = cols[0].trim(),
                bookHash = cols[1].trim(),
                sizeBytes = cols[2].toLongOrNull() ?: 0L,
                mtimeSec = cols[3].toLongOrNull() ?: 0L,
                progressPct = cols[4].toIntOrNull()?.coerceIn(0, 100) ?: 0,
                chapterIdx = cols[5].toIntOrNull() ?: 0,
                pageIdx = cols[6].toIntOrNull() ?: 0,
                finished = (cols[7].toIntOrNull() ?: 0) != 0,
                readingSeconds = cols[8].toLongOrNull() ?: 0L,
                updatedTs = cols[9].toLongOrNull() ?: 0L,
                highlightCount = cols[10].toIntOrNull() ?: 0,
                bookmarkCount = cols[11].toIntOrNull() ?: 0,
                category = cols[12].trim().ifEmpty { "Uncategorized" }
            )
        }
        return out
    }

    /**
     * Performs an O(N) HashMap delta diff on the phone CPU between Room's local index
     * and the compact e-reader TSV manifest, identifying new/changed/removed books without
     * asking the e-reader for full JSON or EPUB ZIP parses.
     */
    fun diffManifestBooks(
        localBooks: List<BookEntity>,
        manifest: List<ManifestBookRow>
    ): ManifestDiffResult {
        val remotePaths = HashSet<String>(manifest.size * 2 + 1)
        for (row in manifest) {
            remotePaths += row.relPath
        }
        val localByPath = HashMap<String, BookEntity>(localBooks.size * 2 + 1)
        val localByHash = HashMap<String, BookEntity>(localBooks.size * 2 + 1)
        for (b in localBooks) {
            localByPath[b.relPath] = b
            if (b.bookHash.isNotBlank() && b.relPath !in remotePaths) {
                localByHash[b.bookHash] = b
            }
        }
        val newEntries = mutableListOf<ManifestBookRow>()
        val updated = mutableListOf<BookEntity>()
        val cats = linkedSetOf<String>()
        var aligned = 0

        for (row in manifest) {
            val cat = row.category.ifBlank { "Uncategorized" }
            cats += cat
            val old = localByPath[row.relPath]
                ?: row.bookHash.takeIf { it.isNotBlank() }?.let { localByHash.remove(it) }
            if (old == null) {
                newEntries += row
                continue
            }
            val keepLocalProg = old.pendingProgressSync && old.updatedTs >= row.updatedTs
            val useRemote = !keepLocalProg && (
                row.updatedTs > old.updatedTs ||
                    (!old.pendingProgressSync && (row.progressPct != old.progressPct || row.chapterIdx != old.chapterIdx))
                )
            val nextPct = if (useRemote) row.progressPct else old.progressPct
            val nextCh = if (useRemote) row.chapterIdx else old.chapterIdx
            val nextPg = if (useRemote) row.pageIdx else old.pageIdx
            val nextSec = maxOf(row.readingSeconds, old.readingSeconds)
            val nextFin = row.finished || old.finished || nextPct >= 100
            val nextTs = maxOf(row.updatedTs, old.updatedTs)
            val nextCat = if (old.category != "Uncategorized" && cat == "Uncategorized") old.category else cat
            val movedRel = old.relPath != row.relPath

            val isDirty = movedRel ||
                !old.onDevice ||
                old.pendingUploadToDevice ||
                nextPct != old.progressPct ||
                nextCh != old.chapterIdx ||
                nextPg != old.pageIdx ||
                nextSec != old.readingSeconds ||
                nextFin != old.finished ||
                nextTs != old.updatedTs ||
                row.highlightCount != old.highlightCount ||
                row.bookmarkCount != old.bookmarkCount ||
                nextCat != old.category ||
                (row.bookHash.isNotBlank() && old.bookHash != row.bookHash) ||
                (row.sizeBytes > 0L && old.sizeBytes != row.sizeBytes)

            if (!isDirty) {
                aligned++
            } else {
                updated += old.copy(
                    relPath = row.relPath,
                    fileName = row.relPath.substringAfterLast('/'),
                    bookHash = row.bookHash.ifBlank { old.bookHash },
                    sizeBytes = if (row.sizeBytes > 0L) row.sizeBytes else old.sizeBytes,
                    onDevice = true,
                    pendingUploadToDevice = false,
                    pendingProgressSync = keepLocalProg,
                    progressPct = nextPct,
                    chapterIdx = nextCh,
                    pageIdx = nextPg,
                    readingSeconds = nextSec,
                    finished = nextFin,
                    updatedTs = nextTs,
                    highlightCount = row.highlightCount,
                    bookmarkCount = row.bookmarkCount,
                    category = nextCat
                )
            }
        }
        val removed = localBooks.filter { it.onDevice && it.relPath !in remotePaths }.map { it.relPath }
        return ManifestDiffResult(
            newRemoteEntries = newEntries,
            updatedEntities = updated,
            removedRelPaths = removed,
            alignedCount = aligned,
            categoriesChanged = cats.toList()
        )
    }

    private fun sanitizeTsv(s: String): String =
        s.replace('\t', ' ').replace('\r', ' ').replace('\n', ' ').trim()

    fun parseCategoriesTsv(text: String): List<CategoryRow> {
        val out = mutableListOf<CategoryRow>()
        for (raw in text.lineSequence()) {
            val line = raw.trimEnd('\r')
            if (line.isBlank() || line.startsWith("#")) continue
            val cols = line.split('\t')
            if (cols.size < 2 || cols[0].isBlank()) continue
            out += CategoryRow(
                relPath = cols[0].trim(),
                category = cols[1].trim().ifEmpty { "Uncategorized" },
                series = cols.getOrNull(2)?.trim().orEmpty(),
                seriesIndex = cols.getOrNull(3)?.toFloatOrNull() ?: 0f,
                genres = cols.getOrNull(4)?.trim().orEmpty()
            )
        }
        return out
    }

    fun serializeCategoriesTsv(books: List<BookEntity>): String = buildString {
        append("# avocado categories v1\n")
        for (b in books) {
            append(sanitizeTsv(b.relPath)).append('\t')
                .append(sanitizeTsv(b.category.ifBlank { "Uncategorized" })).append('\t')
                .append(sanitizeTsv(b.series)).append('\t')
                .append(b.seriesIndex).append('\t')
                .append(sanitizeTsv(b.genresCsv)).append('\n')
        }
    }

    fun parseReadingStatsTsv(text: String): List<DailyStatEntity> {
        val out = mutableListOf<DailyStatEntity>()
        for (raw in text.lineSequence()) {
            val line = raw.trimEnd('\r')
            if (line.isBlank() || line.startsWith("#") || line.startsWith("DONE\t")) continue
            val cols = line.split('\t')
            if (cols.size < 3 || cols[0].length != 10) continue
            out += DailyStatEntity(
                dateKey = cols[0],
                minutes = cols[1].toIntOrNull() ?: 0,
                pages = cols[2].toIntOrNull() ?: 0,
                booksFinished = cols.getOrNull(3)?.toIntOrNull() ?: 0
            )
        }
        return out
    }

    fun parsePosFile(text: String): ParsedPosRecord {
        var path = ""
        var title = ""
        var chapter = 0
        var page = 0
        var pct = 0
        var fin = false
        var secs = 0L
        var ts = 0L
        var bmk = 0
        val hls = mutableListOf<ParsedHighlight>()
        for (raw in text.lineSequence()) {
            val line = raw.trimEnd('\r')
            val eq = line.indexOf('=')
            if (eq <= 0) continue
            val k = line.substring(0, eq)
            val v = line.substring(eq + 1)
            when (k) {
                "path" -> path = v
                "title" -> title = v
                "chapter" -> chapter = v.toIntOrNull() ?: 0
                "page" -> page = v.toIntOrNull() ?: 0
                "progress" -> pct = v.toIntOrNull() ?: 0
                "finished" -> fin = (v.toIntOrNull() ?: 0) != 0
                "seconds" -> secs = v.toLongOrNull() ?: 0L
                "updated_ts" -> ts = v.toLongOrNull() ?: 0L
                "bookmark" -> bmk++
                "highlight_c" -> {
                    val parts = v.split('|', limit = 7)
                    if (parts.size == 7) {
                        hls += ParsedHighlight(
                            chapterIdx = parts[0].toIntOrNull() ?: 0,
                            pageIdx = parts[1].toIntOrNull() ?: 0,
                            createdTs = parts[5].toLongOrNull() ?: 0L,
                            text = parts[6]
                        )
                    }
                }
                "highlight_w" -> {
                    val parts = v.split('|', limit = 6)
                    if (parts.size == 6) {
                        hls += ParsedHighlight(
                            chapterIdx = parts[0].toIntOrNull() ?: 0,
                            pageIdx = parts[1].toIntOrNull() ?: 0,
                            text = parts[5]
                        )
                    }
                }
                "highlight" -> {
                    val parts = v.split('|', limit = 4)
                    if (parts.size == 4) {
                        hls += ParsedHighlight(
                            chapterIdx = parts[0].toIntOrNull() ?: 0,
                            pageIdx = parts[1].toIntOrNull() ?: 0,
                            text = parts[3]
                        )
                    }
                }
                "highlight_note" -> {
                    val parts = v.split('|', limit = 2)
                    val hi = parts.getOrNull(0)?.toIntOrNull()
                    if (hi != null && hi in hls.indices && parts.size == 2) {
                        hls[hi] = hls[hi].copy(note = parts[1])
                    }
                }
            }
        }
        return ParsedPosRecord(path, title, chapter, page, pct, fin || pct >= 100, secs, ts, bmk, hls)
    }

    /**
     * Deletes a matching highlight from a `.pos` file and shifts any subsequent
     * `highlight_note=<idx>|...` ordinals down, mirroring firmware `remove_highlight_match`.
     */
    fun removeHighlightFromPos(
        rawPos: String,
        highlightIdx: Int,
        chapterIdx: Int,
        text: String
    ): Pair<Boolean, String> {
        val targetText = text.replace('\r', ' ').replace('\n', ' ').replace('|', ' ').trim()
        val lines = rawPos.lineSequence().filter { it.isNotBlank() }.toList()
        val hlLineIndices = mutableListOf<Int>()
        val hlEntries = mutableListOf<Pair<Int, String>>()
        for ((li, line) in lines.withIndex()) {
            val payload = when {
                line.startsWith("highlight_c=") -> line.removePrefix("highlight_c=").split('|', limit = 7)
                line.startsWith("highlight_w=") -> line.removePrefix("highlight_w=").split('|', limit = 6)
                line.startsWith("highlight=") -> line.removePrefix("highlight=").split('|', limit = 4)
                else -> continue
            }
            hlLineIndices += li
            val ch = payload.firstOrNull()?.toIntOrNull() ?: -1
            val expectedParts = when {
                line.startsWith("highlight_c=") -> 7
                line.startsWith("highlight_w=") -> 6
                else -> 4
            }
            val tail = if (payload.size == expectedParts) payload.last().trim() else line.substringAfterLast('|', "").trim()
            hlEntries += (ch to tail)
        }
        var matchedOrdinal = -1
        if (targetText.isNotEmpty()) {
            for ((ord, entry) in hlEntries.withIndex()) {
                val (ch, tail) = entry
                if (tail == targetText && (chapterIdx < 0 || ch == chapterIdx)) {
                    matchedOrdinal = ord
                    break
                }
            }
            if (matchedOrdinal < 0 && targetText.length >= 48) {
                val pref = targetText.take(48)
                for ((ord, entry) in hlEntries.withIndex()) {
                    val (ch, tail) = entry
                    if ((chapterIdx < 0 || ch == chapterIdx) &&
                        tail.length >= 48 &&
                        (tail.startsWith(pref) || targetText.startsWith(tail.take(48)))) {
                        matchedOrdinal = ord
                        break
                    }
                }
            }
            if (matchedOrdinal < 0) return false to rawPos
        } else if (highlightIdx in hlLineIndices.indices) {
            matchedOrdinal = highlightIdx
        }
        if (matchedOrdinal < 0) return false to rawPos
        val dropLineIdx = hlLineIndices[matchedOrdinal]
        val outLines = ArrayList<String>(lines.size)
        for ((li, line) in lines.withIndex()) {
            if (li == dropLineIdx) continue
            if (line.startsWith("highlight_note=")) {
                val v = line.removePrefix("highlight_note=")
                val ni = v.substringBefore('|').toIntOrNull()
                val noteBody = v.substringAfter('|', "")
                if (ni == matchedOrdinal) continue
                if (ni != null && ni > matchedOrdinal) {
                    outLines += "highlight_note=${ni - 1}|$noteBody"
                    continue
                }
            }
            outLines += line
        }
        return true to (outLines.joinToString("\n") + "\n")
    }

    fun formatMyClippingsTxt(clippings: List<ClippingEntity>): String = buildString {
        if (clippings.isEmpty()) {
            append("# No highlights or clippings yet.\r\n")
            return@buildString
        }
        for (c in clippings) {
            append(c.bookTitle.ifBlank { "Book" }).append("\r\n")
            append("- Your Highlight on Chapter ").append(c.chapterIdx + 1)
                .append(" | Page ").append(c.pageIdx + 1).append("\r\n\r\n")
            append(c.text).append("\r\n==========\r\n")
        }
    }

    /** Exact FNV-1a 64-bit filename hash matching Avocado C++ BookProgressStore::hash_book_filename. */
    fun fnv1a64FilenameHex(fileName: String): String {
        var h = -0x340d631b7bdddcdbL // 14695981039346656037ULL unsigned
        val bytes = fileName.toByteArray(Charsets.UTF_8)
        for (b in bytes) {
            h = h xor (b.toLong() and 0xFFL)
            h *= 1099511628211L
        }
        return "%016x".format(h)
    }

    /** Exact KOReader partialMD5 algorithm matching KoSyncClient::document_partial_md5. */
    fun koreaderPartialMd5(file: File): String {
        if (!file.exists()) return ""
        val md = MessageDigest.getInstance("MD5")
        val buf = ByteArray(1024)
        RandomAccessFile(file, "r").use { raf ->
            val len = raf.length()
            for (i in -1..10) {
                val off = if (i < 0) 0L else (1024L shl (2 * i))
                if (off >= len) break
                raf.seek(off)
                val got = raf.read(buf)
                if (got <= 0) break
                md.update(buf, 0, got)
            }
        }
        return md.digest().joinToString("") { "%02x".format(it) }
    }

    fun md5Hex(input: String): String {
        val md = MessageDigest.getInstance("MD5")
        return md.digest(input.toByteArray(Charsets.UTF_8)).joinToString("") { "%02x".format(it) }
    }
}
