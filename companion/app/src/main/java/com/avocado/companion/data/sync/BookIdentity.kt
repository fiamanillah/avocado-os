package com.avocado.companion.data.sync

import com.avocado.companion.data.local.BookEntity

/**
 * Pure identity matching, conflict ranking, and state merging for deduplicating books
 * across the user's SAF folder, Room database, and connected Metalio e-reader.
 */
object BookIdentity {

    private val COPY_SUFFIX_TITLE_RE = Regex("""(?i)(?:\s*\(\d+\)|\s*[-_]\s*copy(?:\s*\d*)?|\s+copy(?:\s*\d*)?)$""")
    private val COPY_NOISE_FILE_RE = Regex("""(?i).*(\(\d+\)|[\s_-]+copy(\s*\d*)?)\.[^.]+$""")
    private val EXT_SUFFIX_RE = Regex("""(?i)\.(epub|txt|pdf|mobi|fb2)$""")
    private val PUNCT_RE = Regex("""[:;—–_|/,.\-()\[\]{}]+""")
    private val MULTI_SPACE_RE = Regex("""\s+""")
    private val VOLUME_RE = Regex(
        """(?i)\b(?:vol(?:ume)?|part|pt|book|bk|tome)\s*[.\-:#]?\s*(\d+|viii|vii|vi|iv|ix|iii|ii|i|v)\b"""
    )

    private fun romanOrIntToMarker(raw: String): String {
        val norm = raw.trim().lowercase()
        val mapped = when (norm) {
            "i" -> "1"
            "ii" -> "2"
            "iii" -> "3"
            "iv" -> "4"
            "v" -> "5"
            "vi" -> "6"
            "vii" -> "7"
            "viii" -> "8"
            "ix" -> "9"
            else -> norm.trimStart('0').ifEmpty { "0" }
        }
        return "v$mapped"
    }

    /**
     * Extracts an explicit volume/part marker (e.g., "v1", "v2", "v3") so multi-volume
     * editions by the same author are never falsely merged into one book.
     */
    fun extractVolumeTag(title: String, fileName: String = "", seriesIndex: Float = 0f): String? {
        if (seriesIndex > 0f) {
            return if (seriesIndex == seriesIndex.toInt().toFloat()) {
                "v${seriesIndex.toInt()}"
            } else {
                "v$seriesIndex"
            }
        }
        val titleHit = VOLUME_RE.find(title)
        if (titleHit != null) return romanOrIntToMarker(titleHit.groupValues[1])
        val fileHit = VOLUME_RE.find(fileName.substringBeforeLast('.'))
        if (fileHit != null) return romanOrIntToMarker(fileHit.groupValues[1])
        return null
    }

    fun normalizeTitleForMatch(rawTitle: String, fallbackFileName: String = ""): String {
        val base = rawTitle.trim().ifBlank { fallbackFileName.substringBeforeLast('.') }
        if (base.isBlank()) return ""
        val withoutExt = base.replace(EXT_SUFFIX_RE, "")
        val withoutCopy = withoutExt.replace(COPY_SUFFIX_TITLE_RE, "").trim()
        return withoutCopy
            .lowercase()
            .replace(PUNCT_RE, " ")
            .replace(MULTI_SPACE_RE, " ")
            .trim()
    }

    fun normalizeFileNameForMatch(fileName: String): String {
        if (fileName.isBlank()) return ""
        val ext = fileName.substringAfterLast('.', "").lowercase()
        val stem = fileName.substringBeforeLast('.')
            .replace(COPY_SUFFIX_TITLE_RE, "")
            .trim()
            .lowercase()
            .replace(MULTI_SPACE_RE, " ")
        if (stem.isBlank()) return ""
        return if (ext.isNotBlank()) "$stem.$ext" else stem
    }

    fun normalizeAuthorForMatch(author: String): String {
        val trimmed = author.trim()
        if (trimmed.isBlank() ||
            trimmed.equals("Unknown Author", ignoreCase = true) ||
            trimmed.equals("Unknown", ignoreCase = true)
        ) {
            return ""
        }
        return trimmed.lowercase()
            .replace(PUNCT_RE, " ")
            .replace(MULTI_SPACE_RE, " ")
            .trim()
    }

    fun isCategorizedPath(relPath: String): Boolean {
        val norm = relPath.replace('\\', '/').trimStart('/')
        return norm.contains('/') && !norm.startsWith("Uncategorized/", ignoreCase = true)
    }

    fun hasCopyNoise(fileName: String): Boolean = COPY_NOISE_FILE_RE.matches(fileName)

    /**
     * Returns true when [a] and [b] represent the same book (matching path, hash, cleaned filename,
     * or normalized title + author + volume tag). Multi-volume editions remain distinct.
     */
    fun isSameBook(a: BookEntity, b: BookEntity): Boolean {
        if (a.relPath == b.relPath) return true
        if (a.bookHash.isNotBlank() && a.bookHash == b.bookHash) return true

        val volA = extractVolumeTag(a.title, a.fileName, a.seriesIndex)
        val volB = extractVolumeTag(b.title, b.fileName, b.seriesIndex)
        if (volA != null && volB != null && volA != volB) return false

        val authA = normalizeAuthorForMatch(a.author)
        val authB = normalizeAuthorForMatch(b.author)
        if (authA.isNotBlank() && authB.isNotBlank() &&
            authA != authB && !authA.contains(authB) && !authB.contains(authA)
        ) {
            return false
        }

        val titleA = normalizeTitleForMatch(a.title, a.fileName)
        val titleB = normalizeTitleForMatch(b.title, b.fileName)
        if ((volA == null) != (volB == null) && titleA != titleB) return false

        val fileA = normalizeFileNameForMatch(a.fileName)
        val fileB = normalizeFileNameForMatch(b.fileName)
        if (fileA.isNotBlank() && fileA == fileB) {
            val stemA = normalizeTitleForMatch("", a.fileName)
            val stemB = normalizeTitleForMatch("", b.fileName)
            val untitledA = titleA.isBlank() || titleA == stemA
            val untitledB = titleB.isBlank() || titleB == stemB
            if (titleA == titleB || untitledA || untitledB) return true
        }

        if (titleA.isNotBlank() && titleA == titleB) {
            if (authA.isNotBlank() && authB.isNotBlank()) return true
            val sameSize = a.sizeBytes > 0L && a.sizeBytes == b.sizeBytes
            val specificMultiWord = titleA.length >= 12 && titleA.contains(' ')
            if (sameSize || fileA == fileB || specificMultiWord) return true
        }

        return false
    }

    /**
     * Partitions [books] into equivalence classes of duplicate copies.
     * Uses transitive single-linkage closure so `(A ~ B && B ~ C)` lands in one group,
     * while preventing accidental merges across different explicit volumes.
     */
    fun groupSameBooks(books: List<BookEntity>): List<List<BookEntity>> {
        if (books.size <= 1) return books.map { listOf(it) }
        val groups = mutableListOf<MutableList<BookEntity>>()
        for (book in books) {
            val hit = groups.firstOrNull { grp -> grp.any { existing -> isSameBook(existing, book) } }
            if (hit != null) {
                hit += book
            } else {
                groups += mutableListOf(book)
            }
        }
        return groups
    }

    private fun pickBetterWinner(
        a: BookEntity,
        b: BookEntity,
        inSafPaths: Set<String>,
        fileMtimes: Map<String, Long>
    ): Int {
        // Positive => prefer a; Negative => prefer b
        val aSaf = a.relPath in inSafPaths
        val bSaf = b.relPath in inSafPaths
        if (aSaf != bSaf) return if (aSaf) 1 else -1

        val aMtime = fileMtimes[a.relPath] ?: 0L
        val bMtime = fileMtimes[b.relPath] ?: 0L
        if (aMtime != bMtime) return if (aMtime > bMtime) 1 else -1

        if (a.pendingUploadToDevice != b.pendingUploadToDevice) {
            return if (a.pendingUploadToDevice) 1 else -1
        }

        val aCat = isCategorizedPath(a.relPath)
        val bCat = isCategorizedPath(b.relPath)
        if (aCat != bCat) return if (aCat) 1 else -1

        val aClean = !hasCopyNoise(a.fileName)
        val bClean = !hasCopyNoise(b.fileName)
        if (aClean != bClean) return if (aClean) 1 else -1

        if (a.onDevice != b.onDevice) return if (a.onDevice) 1 else -1

        val aHasFile = a.localFilePath.isNotBlank()
        val bHasFile = b.localFilePath.isNotBlank()
        if (aHasFile != bHasFile) return if (aHasFile) 1 else -1

        val aHasProg = a.progressPct > 0 || a.finished || a.readingSeconds > 0L
        val bHasProg = b.progressPct > 0 || b.finished || b.readingSeconds > 0L
        if (aHasProg != bHasProg) return if (aHasProg) 1 else -1

        if (a.sizeBytes != b.sizeBytes) return if (a.sizeBytes > b.sizeBytes) 1 else -1

        return b.relPath.compareTo(a.relPath)
    }

    data class DedupOutcome(
        val winner: BookEntity,
        val losers: List<BookEntity>
    )

    /**
     * Selects the single best copy in [group] as the canonical book and merges reading progress,
     * reading time, finished flag, category, and non-blank metadata from all duplicate copies.
     */
    fun chooseWinnerAndMerge(
        group: List<BookEntity>,
        inSafPaths: Set<String> = emptySet(),
        fileMtimes: Map<String, Long> = emptyMap()
    ): DedupOutcome {
        require(group.isNotEmpty())
        if (group.size == 1) return DedupOutcome(group.first(), emptyList())

        val sorted = group.sortedWith { x, y ->
            // Sort descending (best first)
            -pickBetterWinner(x, y, inSafPaths, fileMtimes)
        }
        val winner = sorted.first()
        val losers = sorted.drop(1)

        // Pick reading position from the copy with actual reading activity (never let an unread
        // duplicate's file mtime wipe out active reading progress from an older copy).
        val activeReaders = group.filter {
            it.progressPct > 0 || it.chapterIdx > 0 || it.pageIdx > 0 || it.finished || it.readingSeconds > 0L
        }
        val bestProgSource = activeReaders.maxWithOrNull(
            compareBy<BookEntity> { it.updatedTs }
                .thenBy { it.progressPct }
                .thenBy { it.readingSeconds }
                .thenBy { it.chapterIdx }
                .thenBy { it.pageIdx }
        )

        val nextPct = bestProgSource?.progressPct ?: winner.progressPct
        val nextCh = bestProgSource?.chapterIdx ?: winner.chapterIdx
        val nextPg = bestProgSource?.pageIdx ?: winner.pageIdx
        val nextSec = group.maxOf { it.readingSeconds }
        val nextFin = group.any { it.finished } || nextPct >= 100
        val nextUpdatedTs = bestProgSource?.updatedTs?.takeIf { it > 0L }
            ?: group.maxOf { it.updatedTs }

        val nextCategory = group.firstOrNull {
            it.relPath == winner.relPath && it.category.isNotBlank() && !it.category.equals("Uncategorized", true)
        }?.category ?: group.firstOrNull {
            it.category.isNotBlank() && !it.category.equals("Uncategorized", true)
        }?.category ?: "Uncategorized"

        val bestAuthor = group.firstOrNull {
            it.relPath == winner.relPath && normalizeAuthorForMatch(it.author).isNotBlank()
        }?.author ?: group.firstOrNull {
            normalizeAuthorForMatch(it.author).isNotBlank()
        }?.author ?: winner.author

        val progressChangedOnWinner = bestProgSource != null &&
            bestProgSource.relPath != winner.relPath &&
            (nextPct != winner.progressPct || nextCh != winner.chapterIdx || nextPg != winner.pageIdx || nextFin != winner.finished)

        val anyLoserOnDeviceDifferentPath = losers.any { it.onDevice && it.relPath != winner.relPath }
        val needsUpload = winner.pendingUploadToDevice ||
            (!winner.onDevice && (anyLoserOnDeviceDifferentPath || losers.any { it.pendingUploadToDevice }))

        val merged = winner.copy(
            title = winner.title.ifBlank { losers.firstNotNullOfOrNull { it.title.takeIf(String::isNotBlank) } ?: winner.fileName.substringBeforeLast('.') },
            author = bestAuthor,
            category = nextCategory,
            series = winner.series.ifBlank { losers.firstNotNullOfOrNull { it.series.takeIf(String::isNotBlank) }.orEmpty() },
            seriesIndex = if (winner.seriesIndex > 0f) winner.seriesIndex else losers.firstOrNull { it.seriesIndex > 0f }?.seriesIndex ?: 0f,
            genresCsv = winner.genresCsv.ifBlank { losers.firstNotNullOfOrNull { it.genresCsv.takeIf(String::isNotBlank) }.orEmpty() },
            language = winner.language.ifBlank { losers.firstNotNullOfOrNull { it.language.takeIf(String::isNotBlank) }.orEmpty() },
            publisher = winner.publisher.ifBlank { losers.firstNotNullOfOrNull { it.publisher.takeIf(String::isNotBlank) }.orEmpty() },
            publishYear = winner.publishYear.ifBlank { losers.firstNotNullOfOrNull { it.publishYear.takeIf(String::isNotBlank) }.orEmpty() },
            isbn = winner.isbn.ifBlank { losers.firstNotNullOfOrNull { it.isbn.takeIf(String::isNotBlank) }.orEmpty() },
            pageCount = if (winner.pageCount > 0) winner.pageCount else losers.maxOf { it.pageCount },
            description = winner.description.ifBlank { losers.firstNotNullOfOrNull { it.description.takeIf(String::isNotBlank) }.orEmpty() },
            coverUrl = winner.coverUrl.ifBlank { losers.firstNotNullOfOrNull { it.coverUrl.takeIf(String::isNotBlank) }.orEmpty() },
            localCoverPath = winner.localCoverPath.ifBlank { losers.firstNotNullOfOrNull { it.localCoverPath.takeIf(String::isNotBlank) }.orEmpty() },
            localFilePath = winner.localFilePath.ifBlank { losers.firstNotNullOfOrNull { it.localFilePath.takeIf(String::isNotBlank) }.orEmpty() },
            progressPct = nextPct,
            chapterIdx = nextCh,
            pageIdx = nextPg,
            readingSeconds = nextSec,
            finished = nextFin,
            updatedTs = nextUpdatedTs,
            bookmarkCount = group.maxOf { it.bookmarkCount },
            highlightCount = group.maxOf { it.highlightCount },
            syncedToServer = group.any { it.syncedToServer },
            pendingProgressSync = group.any { it.pendingProgressSync } || progressChangedOnWinner,
            pendingUploadToDevice = needsUpload,
            metadataFetchedAt = maxOf(winner.metadataFetchedAt, losers.maxOf { it.metadataFetchedAt })
        )
        return DedupOutcome(merged, losers)
    }

    data class ScannedBookInput(
        val docRel: String,
        val mtime: Long,
        val book: BookEntity,
        val dirty: Boolean
    )

    data class LibraryReconcileResult(
        val survivingByDocRel: Map<String, BookEntity>,
        val upserts: List<BookEntity>,
        val deleteRelPaths: Set<String>,
        val rekeyPairs: List<Pair<String, String>>,
        val loserDocRels: List<String>,
        val staleCachePaths: Set<String>,
        val deviceCleanupPaths: Set<String>,
        val deduplicatedCount: Int
    )

    /**
     * Reconciles all scanned SAF files against existing Room database entries in one pass:
     * - Merges duplicate SAF files (keeping newest/cleanest, marking older SAF copies for deletion)
     * - Merges stale/relocated DB rows matching surviving SAF files (preserving reading state & highlights)
     * - Prunes deleted local-only (`!onDevice`) books that vanished from the SAF folder
     * - Deduplicates any duplicate DB-only entries
     */
    fun reconcileLibraryState(
        scannedFiles: List<ScannedBookInput>,
        existingBooks: List<BookEntity>,
        prevCatalogBookRels: Set<String>,
        explicitReplacements: List<Pair<BookEntity, String>> = emptyList()
    ): LibraryReconcileResult {
        val survivingByRel = linkedMapOf<String, BookEntity>()
        val relToDocRel = linkedMapOf<String, String>()
        val mtimesByRel = hashMapOf<String, Long>()
        val dirtyRels = hashSetOf<String>()
        val claimedRels = hashSetOf<String>()
        val deleteRelPaths = linkedSetOf<String>()
        val rekeyPairs = mutableListOf<Pair<String, String>>()
        val loserDocRels = mutableListOf<String>()
        val staleCachePaths = linkedSetOf<String>()
        val deviceCleanupPaths = linkedSetOf<String>()
        var deduplicatedCount = 0

        // Record explicit relocations discovered while matching SAF files
        for ((oldBook, newRel) in explicitReplacements) {
            if (oldBook.relPath != newRel) {
                claimedRels += oldBook.relPath
                deleteRelPaths += oldBook.relPath
                rekeyPairs += oldBook.relPath to newRel
                if (oldBook.onDevice) deviceCleanupPaths += oldBook.relPath
            }
        }

        // 1. Cluster SAF files representing the same book
        val safClusters = mutableListOf<MutableList<ScannedBookInput>>()
        for (item in scannedFiles) {
            val hit = safClusters.firstOrNull { grp -> grp.any { isSameBook(it.book, item.book) } }
            if (hit != null) hit += item else safClusters += mutableListOf(item)
        }

        for (cluster in safClusters) {
            val inSaf = cluster.mapTo(HashSet()) { it.book.relPath }
            val clusterMtimes = cluster.associate { it.book.relPath to it.mtime }
            val outcome = chooseWinnerAndMerge(cluster.map { it.book }, inSaf, clusterMtimes)
            val winnerInput = cluster.first { it.book.relPath == outcome.winner.relPath }
            val winner = outcome.winner

            survivingByRel[winner.relPath] = winner
            relToDocRel[winner.relPath] = winnerInput.docRel
            mtimesByRel[winner.relPath] = winnerInput.mtime
            claimedRels += winner.relPath
            if (cluster.size > 1 || cluster.any { it.dirty }) {
                dirtyRels += winner.relPath
            }

            if (cluster.size > 1) {
                for (item in cluster) {
                    if (item === winnerInput) continue
                    deduplicatedCount++
                    loserDocRels += item.docRel
                    val loser = item.book
                    claimedRels += loser.relPath
                    if (loser.localFilePath.isNotBlank() && loser.localFilePath != winner.localFilePath) {
                        staleCachePaths += loser.localFilePath
                    }
                    if (loser.relPath != winner.relPath) {
                        deleteRelPaths += loser.relPath
                        rekeyPairs += loser.relPath to winner.relPath
                        if (loser.onDevice) deviceCleanupPaths += loser.relPath
                    }
                }
            }
        }

        // 2. Match untouched existing DB rows against surviving SAF books (handles moved/renamed/device dups)
        val untouchedDb = mutableListOf<BookEntity>()
        val inSafRels = survivingByRel.keys.toSet()
        for (dbBook in existingBooks) {
            if (dbBook.relPath in claimedRels || dbBook.relPath in survivingByRel) continue
            val matchEntry = survivingByRel.values.firstOrNull { isSameBook(it, dbBook) }
            if (matchEntry != null) {
                deduplicatedCount++
                val merged = chooseWinnerAndMerge(
                    group = listOf(matchEntry, dbBook),
                    inSafPaths = inSafRels,
                    fileMtimes = mtimesByRel
                )
                survivingByRel[merged.winner.relPath] = merged.winner
                dirtyRels += merged.winner.relPath
                if (dbBook.relPath != merged.winner.relPath) {
                    deleteRelPaths += dbBook.relPath
                    rekeyPairs += dbBook.relPath to merged.winner.relPath
                    if (dbBook.onDevice) deviceCleanupPaths += dbBook.relPath
                }
                if (dbBook.localFilePath.isNotBlank() && dbBook.localFilePath != merged.winner.localFilePath) {
                    staleCachePaths += dbBook.localFilePath
                }
            } else if (!dbBook.onDevice && dbBook.relPath in prevCatalogBookRels) {
                deleteRelPaths += dbBook.relPath
            } else {
                untouchedDb += dbBook
            }
        }

        // 3. Deduplicate any remaining DB-only entries
        for (grp in groupSameBooks(untouchedDb)) {
            if (grp.size <= 1) continue
            deduplicatedCount += grp.size - 1
            val outcome = chooseWinnerAndMerge(grp)
            survivingByRel[outcome.winner.relPath] = outcome.winner
            dirtyRels += outcome.winner.relPath
            for (loser in outcome.losers) {
                if (loser.relPath != outcome.winner.relPath) {
                    deleteRelPaths += loser.relPath
                    rekeyPairs += loser.relPath to outcome.winner.relPath
                    if (loser.onDevice) deviceCleanupPaths += loser.relPath
                }
            }
        }

        deleteRelPaths.removeAll(survivingByRel.keys)
        deviceCleanupPaths.removeAll(survivingByRel.keys)

        val survivingByDocRel = linkedMapOf<String, BookEntity>()
        for ((rel, docRel) in relToDocRel) {
            survivingByRel[rel]?.let { survivingByDocRel[docRel] = it }
        }
        val upserts = dirtyRels.mapNotNull { survivingByRel[it] }

        return LibraryReconcileResult(
            survivingByDocRel = survivingByDocRel,
            upserts = upserts,
            deleteRelPaths = deleteRelPaths,
            rekeyPairs = rekeyPairs,
            loserDocRels = loserDocRels,
            staleCachePaths = staleCachePaths,
            deviceCleanupPaths = deviceCleanupPaths,
            deduplicatedCount = deduplicatedCount
        )
    }
}
