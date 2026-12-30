package com.avocado.companion.data.sync

import androidx.room.withTransaction
import com.avocado.companion.data.local.AppDatabase
import com.avocado.companion.data.local.BookEntity
import com.avocado.companion.data.local.CategoryEntity
import com.avocado.companion.data.local.ClippingEntity
import com.avocado.companion.data.remote.MetadataClient
import com.avocado.companion.data.remote.PublicBookMetadata
import com.avocado.companion.engine.EpubOpfHelper
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.currentCoroutineContext
import kotlinx.coroutines.ensureActive
import kotlinx.coroutines.withContext
import java.io.File
import kotlin.math.roundToInt

data class CrossSyncResult(
    val deviceSynced: Boolean,
    val booksCount: Int,
    val booksSavedToPhone: Int = 0,
    val serverPulled: Int,
    val serverPushed: Int,
    val clippingsCount: Int,
    val serverNote: String
)

class BookSyncRepository(
    private val db: AppDatabase,
    private val coverCacheDir: File? = null,
    private val metadataClient: MetadataClient = MetadataClient(),
    private val koSyncClient: KoSyncClient = KoSyncClient(),
    private val prefs: com.avocado.companion.data.local.CompanionPrefs? = null
) {
    private val bookDao = db.bookDao()
    private val categoryDao = db.categoryDao()
    private val clippingDao = db.clippingDao()
    private val statDao = db.dailyStatDao()
    @Volatile
    private var lastPushedCategoriesSig: String = ""
    suspend fun pushPendingChangesToDevice(
        transport: DeviceTransport,
        lookupChapterFrac: ((String, Int, Int) -> Float?)? = null,
        localLibraryStore: LocalLibraryStore? = null,
        drainPendingClipDeletes: (suspend (suspend (PendingClipDelete) -> Boolean) -> Unit)? = null,
        onProgress: ((done: Int, total: Int, label: String, etaSec: Int?) -> Unit)? = null
    ): Pair<Int, Int> {
        val r = pushPendingChangesToDeviceInternal(
            transport, lookupChapterFrac, localLibraryStore, drainPendingClipDeletes, onProgress
        )
        return r.uploadedBooks to r.syncedProgress
    }

    private data class PushChangesResult(
        val uploadedBooks: Int,
        val syncedProgress: Int,
        val prefetchedRemote: List<BookEntity>?,
        val mutatedClips: Boolean
    )

    private suspend fun pushPendingChangesToDeviceInternal(
        transport: DeviceTransport,
        lookupChapterFrac: ((String, Int, Int) -> Float?)? = null,
        localLibraryStore: LocalLibraryStore? = null,
        drainPendingClipDeletes: (suspend (suspend (PendingClipDelete) -> Boolean) -> Unit)? = null,
        onProgress: ((done: Int, total: Int, label: String, etaSec: Int?) -> Unit)? = null
    ): PushChangesResult = withContext(Dispatchers.IO) {
        var mutatedClips = false
        drainPendingClipDeletes?.invoke { d ->
            val ok = transport.deleteClipping(d.bookRelPath, d.highlightIdx, d.chapterIdx, d.text)
            if (ok) mutatedClips = true
            ok
        }
        var uploadedBooks = 0
        var syncedProgress = 0
        var prefetchedRemote: List<BookEntity>? = null
        val pendingUploads = bookDao.getPendingUploads()
        if (pendingUploads.isNotEmpty()) {
            val manifestRows = transport.fetchSyncManifest()
            val (remotePaths, remoteHashes) = if (manifestRows != null) {
                manifestRows.map { it.relPath }.toSet() to manifestRows.map { it.bookHash }.filter { it.isNotBlank() }.toSet()
            } else {
                val existingRemote = transport.fetchLibraryResult(offset = 0, limit = 0).getOrThrow()
                prefetchedRemote = existingRemote
                existingRemote.map { it.relPath }.toSet() to existingRemote.map { it.bookHash }.filter { it.isNotBlank() }.toSet()
            }
            val uploadStartMs = System.currentTimeMillis()
            for ((uIdx, b) in pendingUploads.withIndex()) {
                currentCoroutineContext().ensureActive()
                val alreadyThere = b.relPath in remotePaths || (b.bookHash.isNotBlank() && b.bookHash in remoteHashes)
                if (alreadyThere) {
                    bookDao.upsert(b.copy(onDevice = true, pendingUploadToDevice = false))
                    continue
                }
                onProgress?.invoke(
                    uIdx + 1,
                    pendingUploads.size,
                    "Uploading ${uIdx + 1}/${pendingUploads.size}: ${b.title}",
                    estimateRemainingSeconds(uIdx, pendingUploads.size, System.currentTimeMillis() - uploadStartMs, 2500L)
                )
                var uploadFile = b.localFilePath.takeIf { it.isNotBlank() }?.let { File(it) }?.takeIf { it.exists() }
                var tempUploadFile: File? = null
                if (uploadFile == null && localLibraryStore != null && coverCacheDir != null) {
                    val tmp = File(coverCacheDir.parentFile, "tmp_up_${b.fileName}")
                    if (localLibraryStore.copyBookOut(b, tmp)) {
                        uploadFile = tmp
                        tempUploadFile = tmp
                    }
                }
                try {
                    if (uploadFile != null && uploadFile.exists()) {
                        val subdir = b.relPath.substringBeforeLast('/', "").let { if (it == b.relPath) "" else it }
                        val (ok, _) = transport.uploadFile("books", subdir, b.fileName, uploadFile)
                        if (ok) {
                            bookDao.upsert(b.copy(onDevice = true, pendingUploadToDevice = false))
                            uploadedBooks++
                        }
                    }
                } finally {
                    tempUploadFile?.delete()
                }
            }
            if (uploadedBooks > 0) {
                prefetchedRemote = null // Refresh after uploading new books
                pushCategoriesIfChanged(transport, bookDao.getAll())
            }
        }
        val updatedProgBooks = mutableListOf<BookEntity>()
        for (b in bookDao.getPendingProgress()) {
            currentCoroutineContext().ensureActive()
            if (!b.onDevice && b.pendingUploadToDevice) continue
            val cfrac = lookupChapterFrac?.invoke(b.relPath, b.chapterIdx, b.progressPct)
            val ok = transport.pushBookProgress(
                bookRelPath = b.relPath,
                pct = b.progressPct,
                ch = b.chapterIdx,
                pg = b.pageIdx,
                ts = b.updatedTs,
                readingSeconds = b.readingSeconds,
                finished = b.finished,
                force = false,
                chapterFrac = cfrac
            )
            if (ok) {
                updatedProgBooks += b.copy(pendingProgressSync = false)
                syncedProgress++
            }
        }
        if (updatedProgBooks.isNotEmpty()) {
            db.withTransaction { bookDao.upsertAll(updatedProgBooks) }
        }
        val pendingClips = clippingDao.getPendingSync()
        if (pendingClips.isNotEmpty()) {
            val syncedIds = mutableListOf<Long>()
            for (c in pendingClips) {
                currentCoroutineContext().ensureActive()
                if (transport.addClipping(c.bookRelPath, c.chapterIdx, c.pageIdx, c.text, c.note, c.createdTs)) {
                    syncedIds += c.id
                }
            }
            if (syncedIds.isNotEmpty()) {
                clippingDao.markSynced(syncedIds)
                mutatedClips = true
            }
        }
        PushChangesResult(uploadedBooks, syncedProgress, prefetchedRemote, mutatedClips)
    }

    suspend fun downloadBookToCache(
        book: BookEntity,
        booksCacheDir: File,
        transport: DeviceTransport?,
        localLibraryStore: LocalLibraryStore? = null,
        deferredCatalog: MutableMap<String, LocalLibraryStore.CatalogEntry>? = null
    ): File? = withContext(Dispatchers.IO) {
        val existing = book.localFilePath.takeIf { it.isNotBlank() }?.let { File(it) }
        if (existing != null && existing.exists() && existing.length() > 16L) return@withContext existing
        val safeRel = book.relPath.replace('\\', '/').trimStart('/').replace("..", "_")
        val target = File(booksCacheDir, safeRel)
        if (target.exists() && target.length() > 16L) {
            bookDao.updateLocalFilePath(book.relPath, target.absolutePath)
            return@withContext target
        }
        if (localLibraryStore != null && localLibraryStore.copyBookOut(book, target)) {
            bookDao.updateLocalFilePath(book.relPath, target.absolutePath)
            return@withContext target
        }
        val tr = transport ?: return@withContext null
        target.parentFile?.mkdirs()
        val tmp = File(target.parentFile, target.name + ".tmp")
        if (!tr.downloadFsToFile("books", book.relPath, tmp)) {
            tmp.delete()
            return@withContext null
        }
        if (target.exists()) target.delete()
        if (!tmp.renameTo(target)) tmp.copyTo(target, overwrite = true).also { tmp.delete() }
        bookDao.updateLocalFilePath(book.relPath, target.absolutePath)
        val cover = book.localCoverPath.takeIf { it.isNotBlank() }?.let { File(it) }
        localLibraryStore?.saveBookAndMetadata(book, target, cover, deferredCatalog)
        target
    }

    private suspend fun ensureCategoriesAndNormalizeUncategorized() {
        val allBooks = bookDao.getAll()
        if (allBooks.isEmpty()) return
        val normalized = mutableListOf<BookEntity>()
        val finalCats = linkedSetOf<String>()
        val seriesSet = hashSetOf<String>()
        for (b in allBooks) {
            if (b.series.isNotBlank()) seriesSet += b.series
            val cat = EpubOpfHelper.inferCategory(b.category, b.genresCsv, b.series)
            if (cat != b.category && b.category.let { it.isBlank() || it.equals("Uncategorized", ignoreCase = true) }) {
                normalized += b.copy(category = cat)
            }
            if (cat.isNotBlank()) finalCats += cat
        }
        val existingCats = categoryDao.getAll().associateBy { it.name.lowercase() }
        val toInsertCats = finalCats.filter { it.lowercase() !in existingCats }.mapIndexed { idx, nm ->
            CategoryEntity(name = nm, sortOrder = existingCats.size + idx, isSeries = nm in seriesSet)
        }
        if (normalized.isEmpty() && toInsertCats.isEmpty()) return
        db.withTransaction {
            if (normalized.isNotEmpty()) bookDao.upsertAll(normalized)
            if (toInsertCats.isNotEmpty()) categoryDao.upsertAll(toInsertCats)
        }
    }

    private suspend fun pushCategoriesIfChanged(transport: DeviceTransport, books: List<BookEntity>) {
        val sig = PosCodec.sha256Hex(TsvSyncCodec.serializeCategoriesTsv(books).toByteArray(Charsets.UTF_8))
        val prev = prefs?.lastPushedCategoriesSig?.ifBlank { lastPushedCategoriesSig } ?: lastPushedCategoriesSig
        if (sig == prev) return
        if (transport.pushCategories(books)) {
            lastPushedCategoriesSig = sig
            prefs?.lastPushedCategoriesSig = sig
        }
    }

    private suspend fun mergeAndPruneLibrary(remoteBooks: List<BookEntity>, pruneMissing: Boolean): List<String> {
        val existing = bookDao.getAll().associateBy { it.relPath }
        val merged = remoteBooks.map { rb ->
            val m = mergeDeviceAndLocalBook(existing[rb.relPath], rb)
            val inferred = EpubOpfHelper.inferCategory(m.category, m.genresCsv, m.series)
            if (inferred != m.category) m.copy(category = inferred) else m
        }
        db.withTransaction {
            if (merged.isNotEmpty()) bookDao.upsertAll(merged)
            if (pruneMissing) {
                val keep = remoteBooks.map { it.relPath }
                if (keep.isNotEmpty()) bookDao.deleteMissingDeviceBooks(keep)
                else bookDao.deleteAllDeviceBooks()
            }
            val allAfter = bookDao.getAll()
            val cats = allAfter.map { it.category.ifBlank { "Uncategorized" } }.distinct().mapIndexed { i, nm ->
                CategoryEntity(name = nm, sortOrder = i, isSeries = allAfter.any { it.series == nm })
            }
            categoryDao.upsertAll(cats)
        }
        return remoteBooks.map { it.relPath }
    }

    private fun mergeDeviceAndLocalBook(old: BookEntity?, rb: BookEntity): BookEntity {
        if (old == null) return rb
        val keepLocalProgress = old.pendingProgressSync && old.updatedTs >= rb.updatedTs
        val useRemote = !keepLocalProgress && (rb.updatedTs > old.updatedTs ||
            (!old.pendingProgressSync && (rb.progressPct != old.progressPct || rb.chapterIdx != old.chapterIdx)))
        return rb.copy(
            description = old.description,
            isbn = old.isbn,
            publisher = old.publisher,
            publishYear = old.publishYear,
            pageCount = old.pageCount,
            coverUrl = old.coverUrl,
            localCoverPath = old.localCoverPath,
            localFilePath = old.localFilePath,
            metadataFetchedAt = old.metadataFetchedAt,
            syncedToServer = old.syncedToServer,
            progressPct = if (useRemote) rb.progressPct else old.progressPct,
            chapterIdx = if (useRemote) rb.chapterIdx else old.chapterIdx,
            pageIdx = if (useRemote) rb.pageIdx else old.pageIdx,
            readingSeconds = maxOf(rb.readingSeconds, old.readingSeconds),
            finished = rb.finished || old.finished,
            updatedTs = maxOf(rb.updatedTs, old.updatedTs),
            pendingProgressSync = keepLocalProgress,
            pendingUploadToDevice = false,
            genresCsv = rb.genresCsv.ifBlank { old.genresCsv },
            category = if (old.category != "Uncategorized" && rb.category == "Uncategorized") old.category else rb.category
        )
    }

    data class PrioritySyncDeltaOutcome(
        val skippedAligned: Boolean,
        val booksCount: Int,
        val pulledFullLibrary: Boolean,
        val clippingsSynced: Boolean,
        val pushedLocalChanges: Boolean = false,
        val statsSynced: Boolean = false
    )

    suspend fun cacheBookCoverOnly(
        relPath: String,
        transport: DeviceTransport?
    ): BookEntity? = withContext(Dispatchers.IO) {
        val book = bookDao.getByRelPath(relPath) ?: return@withContext null
        if (book.localCoverPath.isNotBlank() && File(book.localCoverPath).let { it.exists() && it.length() > 64L }) {
            return@withContext book
        }
        val tr = transport ?: return@withContext book
        val dir = coverCacheDir ?: return@withContext book
        if (!dir.exists()) dir.mkdirs()
        val key = TsvSyncCodec.md5Hex(relPath)
        val outFile = File(dir, "$key.img")
        if (outFile.exists() && outFile.length() > 64L) {
            val updated = book.copy(localCoverPath = outFile.absolutePath)
            bookDao.upsert(updated)
            return@withContext updated
        }
        when (val cov = tr.fetchBookCoverOutcome(relPath)) {
            is CoverFetchOutcome.Bytes -> {
                runCatching { outFile.writeBytes(cov.data) }
                if (outFile.exists() && outFile.length() > 64L) {
                    val updated = book.copy(localCoverPath = outFile.absolutePath)
                    bookDao.upsert(updated)
                    return@withContext updated
                }
            }
            is CoverFetchOutcome.Missing -> {
                if (book.metadataFetchedAt == 0L) {
                    val marked = book.copy(metadataFetchedAt = System.currentTimeMillis())
                    bookDao.upsert(marked)
                    return@withContext marked
                }
            }
            is CoverFetchOutcome.Error -> Unit
        }
        book
    }

    /**
     * Priority 1 & 2 low-pressure sync:
     * 1) Pushes pending phone progress/highlights first,
     * 2) Compares deterministic firmware fingerprints (books_sig + state_sig + clip_sig) to skip
     *    completely when aligned,
     * 3) Fetches compact TSV manifest and computes the entire HashMap diff on Android's CPU,
     *    fetching full metadata ONLY for genuinely new books and clippings ONLY if clip_sig changed.
     */
    suspend fun syncStagedPriorityDelta(
        transport: DeviceTransport,
        status: DeviceStatus,
        lookupChapterFrac: ((String, Int, Int) -> Float?)? = null,
        localLibraryStore: LocalLibraryStore? = null,
        drainPendingClipDeletes: (suspend (suspend (PendingClipDelete) -> Boolean) -> Unit)? = null,
        lastBooksSig: String = "",
        lastStateSig: String = "",
        lastClipSig: String = "",
        lastStatsSig: String = "",
        onStage: (String) -> Unit = {},
        onProgress: ((done: Int, total: Int, label: String, etaSec: Int?) -> Unit)? = null
    ): Result<PrioritySyncDeltaOutcome> = withContext(Dispatchers.IO) {
        runCatching {
            ensureCategoriesAndNormalizeUncategorized()
            onStage("Syncing local progress & highlights…")
            val (uploaded, pushedProg, prefetchedRemote, mutatedClips) = pushPendingChangesToDeviceInternal(
                transport, lookupChapterFrac, localLibraryStore, drainPendingClipDeletes, onProgress
            )
            val pushedLocal = uploaded > 0 || pushedProg > 0 || mutatedClips
            val localBooks = bookDao.getAll()
            val deviceCount = localBooks.count { it.onDevice }
            val statsAligned = (status.statsSig.isNotBlank() && status.statsSig == lastStatsSig)
            val alignedDigests = isDigestAligned(
                status = status,
                deviceBookCount = deviceCount,
                totalLocalBooks = localBooks.size,
                lastBooksSig = lastBooksSig,
                lastStateSig = lastStateSig,
                lastClipSig = lastClipSig,
                pushedLocal = pushedLocal
            ) && statsAligned

            if (alignedDigests) {
                pushCategoriesIfChanged(transport, localBooks)
                return@runCatching PrioritySyncDeltaOutcome(
                    skippedAligned = true,
                    booksCount = maxOf(status.booksCount, localBooks.size),
                    pulledFullLibrary = true,
                    clippingsSynced = false,
                    pushedLocalChanges = false,
                    statsSynced = false
                )
            }

            var booksTotal = status.booksCount
            val fullLib = true
            var stateHandled = false
            var dirtyClipBooks: List<String>? = null
            val cachedHlSigs = prefs?.loadCachedHlSigs() ?: mutableMapOf()
            var latestStateHlSigs: Map<String, String>? = null
            val booksAligned = status.booksSig.isNotBlank() &&
                status.booksSig == lastBooksSig &&
                status.booksCount == deviceCount &&
                deviceCount > 0 &&
                prefetchedRemote == null

            if (booksAligned) {
                val syncState = transport.fetchSyncState()
                if (syncState != null && syncState.books.size == deviceCount) {
                    stateHandled = true
                    onStage("Syncing lightweight reading state…")
                    val localByRel = localBooks.associateBy { it.relPath }
                    val updatedRows = mutableListOf<BookEntity>()
                    val dirtyClips = mutableListOf<String>()
                    val nextHlMap = mutableMapOf<String, String>()
                    for (sr in syncState.books) {
                        if (sr.hlSig.isNotBlank()) nextHlMap[sr.relPath] = sr.hlSig
                        val old = localByRel[sr.relPath] ?: continue
                        val keepLocalProg = old.pendingProgressSync && old.updatedTs >= sr.updatedTs
                        val useRemote = !keepLocalProg && (
                            sr.updatedTs > old.updatedTs ||
                                (!old.pendingProgressSync && (sr.progressPct != old.progressPct || sr.chapterIdx != old.chapterIdx))
                            )
                        val nextPct = if (useRemote) sr.progressPct else old.progressPct
                        val nextCh = if (useRemote) sr.chapterIdx else old.chapterIdx
                        val nextPg = if (useRemote) sr.pageIdx else old.pageIdx
                        val nextSec = maxOf(sr.readingSeconds, old.readingSeconds)
                        val nextFin = sr.finished || old.finished || nextPct >= 100
                        val nextTs = maxOf(sr.updatedTs, old.updatedTs)
                        if (nextPct != old.progressPct || nextCh != old.chapterIdx || nextPg != old.pageIdx ||
                            nextSec != old.readingSeconds || nextFin != old.finished || nextTs != old.updatedTs ||
                            sr.highlightCount != old.highlightCount || sr.bookmarkCount != old.bookmarkCount) {
                            updatedRows += old.copy(
                                pendingProgressSync = keepLocalProg,
                                progressPct = nextPct,
                                chapterIdx = nextCh,
                                pageIdx = nextPg,
                                readingSeconds = nextSec,
                                finished = nextFin,
                                updatedTs = nextTs,
                                highlightCount = sr.highlightCount,
                                bookmarkCount = sr.bookmarkCount
                            )
                        }
                        val hlChanged = (sr.hlSig.isNotBlank() && cachedHlSigs[sr.relPath] != sr.hlSig)
                        if (sr.highlightCount != old.highlightCount || hlChanged ||
                            (status.clipSig != lastClipSig && sr.updatedTs > old.updatedTs)) {
                            dirtyClips += sr.relPath
                        }
                    }
                    latestStateHlSigs = nextHlMap
                    if (updatedRows.isNotEmpty()) {
                        db.withTransaction { bookDao.upsertAll(updatedRows) }
                    }
                    if (dirtyClips.isNotEmpty() && dirtyClips.size <= 6) {
                        dirtyClipBooks = dirtyClips
                    }
                    booksTotal = maxOf(booksTotal, syncState.books.size)
                }
            }

            if (!stateHandled) {
                onStage("Comparing library index…")
                val manifest = if (prefetchedRemote == null) transport.fetchSyncManifest() else null
                if (manifest != null) {
                    val diff = TsvSyncCodec.diffManifestBooks(localBooks, manifest)
                    val newEntities = mutableListOf<BookEntity>()
                    if (diff.newRemoteEntries.isNotEmpty()) {
                        if (diff.newRemoteEntries.size <= 3) {
                            for (row in diff.newRemoteEntries) {
                                currentCoroutineContext().ensureActive()
                                kotlinx.coroutines.delay(100)
                                val dm = transport.fetchBookMetadataResult(row.relPath).getOrThrow()
                                newEntities += BookEntity(
                                    relPath = row.relPath,
                                    fileName = row.relPath.substringAfterLast('/'),
                                    title = dm?.title?.ifBlank { row.relPath.substringAfterLast('/').substringBeforeLast('.') }
                                        ?: row.relPath.substringAfterLast('/').substringBeforeLast('.'),
                                    author = dm?.author?.ifBlank { "Unknown Author" } ?: "Unknown Author",
                                    category = row.category,
                                    series = dm?.series.orEmpty(),
                                    seriesIndex = dm?.seriesIndex ?: 0f,
                                    genresCsv = dm?.genresCsv.orEmpty(),
                                    language = dm?.language.orEmpty(),
                                    publisher = dm?.publisher.orEmpty(),
                                    publishYear = dm?.publishYear.orEmpty(),
                                    isbn = dm?.isbn.orEmpty(),
                                    pageCount = dm?.estimatedPages ?: 0,
                                    description = dm?.description.orEmpty(),
                                    progressPct = row.progressPct,
                                    chapterIdx = row.chapterIdx,
                                    pageIdx = row.pageIdx,
                                    readingSeconds = row.readingSeconds,
                                    finished = row.finished,
                                    updatedTs = row.updatedTs,
                                    bookmarkCount = row.bookmarkCount,
                                    highlightCount = row.highlightCount,
                                    sizeBytes = row.sizeBytes,
                                    bookHash = row.bookHash,
                                    onDevice = true
                                )
                            }
                        } else {
                            val remoteAll = transport.fetchLibraryResult(offset = 0, limit = 0).getOrThrow()
                            val newSet = diff.newRemoteEntries.mapTo(HashSet()) { it.relPath }
                            newEntities += remoteAll.filter { it.relPath in newSet }
                            if (newEntities.isEmpty()) {
                                error("Device returned empty metadata for ${diff.newRemoteEntries.size} new books")
                            }
                        }
                    }
                    val toUpsert = (diff.updatedEntities + newEntities).map { ent ->
                        val cat = EpubOpfHelper.inferCategory(ent.category, ent.genresCsv, ent.series)
                        if (cat != ent.category) ent.copy(category = cat) else ent
                    }
                    val keepCats = (diff.categoriesChanged +
                        toUpsert.map { it.category.ifBlank { "Uncategorized" } } +
                        localBooks.filter { !it.onDevice && it.relPath !in diff.removedRelPaths }
                            .map { it.category.ifBlank { "Uncategorized" } }
                        ).distinct()
                    val existingCatNames = categoryDao.getAll().mapTo(HashSet()) { it.name.lowercase() }
                    val newCats = keepCats
                        .filter { existingCatNames.add(it.lowercase()) }
                        .map { CategoryEntity(name = it) }
                    db.withTransaction {
                        if (toUpsert.isNotEmpty()) bookDao.upsertAll(toUpsert)
                        if (diff.removedRelPaths.isNotEmpty()) {
                            for (chunk in diff.removedRelPaths.chunked(500)) {
                                bookDao.deleteByRelPaths(chunk)
                            }
                        }
                        if (newCats.isNotEmpty()) {
                            categoryDao.upsertAll(newCats)
                        }
                        if (diff.categoriesChanged.isNotEmpty()) {
                            categoryDao.deleteOrphaned(keepCats)
                        }
                    }
                    booksTotal = maxOf(booksTotal, manifest.size)
                } else {
                    val remoteList = prefetchedRemote ?: transport.fetchLibraryResult(offset = 0, limit = 0).getOrThrow()
                    if (isUnsafeEmptyFallback(remoteList.size, status.booksCount)) {
                        error("Empty library response while device reports ${status.booksCount} books")
                    }
                    mergeAndPruneLibrary(remoteList, pruneMissing = true)
                    booksTotal = maxOf(booksTotal, remoteList.size)
                }
            }

            // Priority 2: Clippings (per-book scoped when only a few books changed) & reading stats
            var clipsSynced = false
            val needClippings = status.clipSig.isBlank() || status.clipSig != lastClipSig || mutatedClips
            if (needClippings) {
                currentCoroutineContext().ensureActive()
                onStage("Syncing highlights…")
                kotlinx.coroutines.delay(150)
                val scopedBooks = dirtyClipBooks
                if (!scopedBooks.isNullOrEmpty()) {
                    for (rel in scopedBooks) {
                        currentCoroutineContext().ensureActive()
                        val bookClips = transport.fetchClippingsForBook(rel)
                        db.withTransaction {
                            val pendingTexts = clippingDao.getPendingSync()
                                .filter { it.bookRelPath == rel }
                                .mapTo(HashSet()) { "${it.bookRelPath}|${it.chapterIdx}|${it.text.trim()}" }
                            clippingDao.deleteForBook(rel)
                            val ins = bookClips.filter { "${it.bookRelPath}|${it.chapterIdx}|${it.text.trim()}" !in pendingTexts }
                            if (ins.isNotEmpty()) clippingDao.insertAll(ins)
                        }
                    }
                    clipsSynced = true
                } else {
                    transport.fetchClippingsResult().onSuccess { clips ->
                        mergeClippingsFromDevice(clips)
                        clipsSynced = true
                    }
                }
                if (clipsSynced && latestStateHlSigs != null) {
                    prefs?.saveCachedHlSigs(latestStateHlSigs)
                }
            }
            var statsSynced = false
            val needStats = status.statsSig.isBlank() || status.statsSig != lastStatsSig
            if (needStats) {
                currentCoroutineContext().ensureActive()
                onStage("Updating reading stats…")
                kotlinx.coroutines.delay(150)
                val stats = transport.fetchStats()
                if (stats.isNotEmpty()) statDao.upsertAll(stats)
                statsSynced = true
            }

            pushCategoriesIfChanged(transport, bookDao.getAll())

            PrioritySyncDeltaOutcome(
                skippedAligned = false,
                booksCount = booksTotal,
                pulledFullLibrary = fullLib,
                clippingsSynced = clipsSynced,
                pushedLocalChanges = pushedLocal,
                statsSynced = statsSynced
            )
        }
    }

    /**
     * Priority 3 background cache: trickles missing covers (one-time per book) and, when opted in,
     * caches EPUB files sequentially with a breather so the E-Ink UI stays responsive.
     */
    suspend fun syncPriorityCoversAndEpubs(
        transport: DeviceTransport,
        booksCacheDir: File,
        localLibraryStore: LocalLibraryStore?,
        downloadEpubs: Boolean = true,
        onlyUntriedCovers: Boolean = false,
        throttleMs: Long = 350L,
        onStage: (String) -> Unit = {},
        onProgress: ((done: Int, total: Int, label: String, etaSec: Int?) -> Unit)? = null
    ): Pair<Int, Int> = withContext(Dispatchers.IO) {
        val candidates = bookDao.getAll().filter { it.onDevice }
        if (candidates.isEmpty()) return@withContext 0 to 0
        var coversCached = 0
        var epubsCached = 0
        var consecutiveFailures = 0
        var workDone = 0
        val startMs = System.currentTimeMillis()
        val deferredCatalog = linkedMapOf<String, LocalLibraryStore.CatalogEntry>()
        val (knownRels, knownHashes) = localLibraryStore?.loadCatalogKeys() ?: (emptySet<String>() to emptySet())
        val pendingCoverUpdates = mutableListOf<BookEntity>()
        suspend fun flushCoverBatch() {
            if (pendingCoverUpdates.isNotEmpty()) {
                val snap = pendingCoverUpdates.toList()
                pendingCoverUpdates.clear()
                bookDao.upsertAll(snap)
            }
        }
        try {
            for ((idx, b) in candidates.withIndex()) {
                currentCoroutineContext().ensureActive()
                if (consecutiveFailures >= 2) break

                var currentBook = b
                val hasLocalCover = currentBook.localCoverPath.isNotBlank() &&
                    File(currentBook.localCoverPath).let { it.exists() && it.length() > 64L }
                val shouldFetchCover = !hasLocalCover && (!onlyUntriedCovers || currentBook.metadataFetchedAt == 0L)
                var coverTransportFailed = false

                if (shouldFetchCover) {
                    val label = "Caching cover ${idx + 1}/${candidates.size}: ${currentBook.title}"
                    onStage(label)
                    onProgress?.invoke(
                        idx + 1,
                        candidates.size,
                        label,
                        estimateRemainingSeconds(workDone, candidates.size - idx + workDone, System.currentTimeMillis() - startMs, 900L)
                    )
                    workDone++
                    val dir = coverCacheDir
                    val outFile = dir?.let {
                        if (!it.exists()) it.mkdirs()
                        File(it, "${TsvSyncCodec.md5Hex(currentBook.relPath)}.img")
                    }
                    if (outFile != null && outFile.exists() && outFile.length() > 64L) {
                        currentBook = currentBook.copy(
                            localCoverPath = outFile.absolutePath,
                            metadataFetchedAt = maxOf(currentBook.metadataFetchedAt, System.currentTimeMillis())
                        )
                        pendingCoverUpdates += currentBook
                        coversCached++
                    } else {
                        when (val cov = transport.fetchBookCoverOutcome(currentBook.relPath)) {
                            is CoverFetchOutcome.Bytes -> {
                                if (outFile != null) {
                                    runCatching { outFile.writeBytes(cov.data) }
                                    if (outFile.exists() && outFile.length() > 64L) {
                                        currentBook = currentBook.copy(
                                            localCoverPath = outFile.absolutePath,
                                            metadataFetchedAt = System.currentTimeMillis()
                                        )
                                        pendingCoverUpdates += currentBook
                                        coversCached++
                                    }
                                }
                                consecutiveFailures = 0
                            }
                            is CoverFetchOutcome.Missing -> {
                                if (currentBook.metadataFetchedAt == 0L) {
                                    currentBook = currentBook.copy(metadataFetchedAt = System.currentTimeMillis())
                                    pendingCoverUpdates += currentBook
                                }
                                consecutiveFailures = 0
                            }
                            is CoverFetchOutcome.Error -> {
                                if (cov.cause is PairingTokenRequiredException) throw cov.cause
                                coverTransportFailed = true
                                consecutiveFailures++
                                if (cov.cause is TooManyRequestsException) kotlinx.coroutines.delay(800L)
                            }
                        }
                        kotlinx.coroutines.delay(throttleMs)
                    }
                    if (pendingCoverUpdates.size >= 8) flushCoverBatch()
                }

                if (coverTransportFailed || consecutiveFailures >= 2) continue

                val cachedEpub = currentBook.localFilePath.takeIf { it.isNotBlank() }?.let { File(it) }
                    ?.takeIf { it.exists() && it.length() > 16L }
                val hasUserEpub = currentBook.relPath in knownRels ||
                    (currentBook.bookHash.isNotBlank() && currentBook.bookHash in knownHashes)

                if (downloadEpubs && !hasUserEpub) {
                    currentCoroutineContext().ensureActive()
                    val label = "Caching EPUB ${idx + 1}/${candidates.size}: ${currentBook.title}"
                    onStage(label)
                    onProgress?.invoke(
                        idx + 1,
                        candidates.size,
                        label,
                        estimateRemainingSeconds(workDone, candidates.size - idx + workDone, System.currentTimeMillis() - startMs, 1800L)
                    )
                    workDone++
                    val coverFile = currentBook.localCoverPath.takeIf { it.isNotBlank() }?.let { File(it) }
                        ?.takeIf { it.exists() && it.length() > 64L }
                    if (cachedEpub != null) {
                        if (localLibraryStore?.saveBookAndMetadata(currentBook, cachedEpub, coverFile, deferredCatalog) == true) {
                            epubsCached++
                        }
                    } else {
                        val downloaded = downloadBookToCache(currentBook, booksCacheDir, transport, localLibraryStore, deferredCatalog)
                        if (downloaded != null) {
                            epubsCached++
                            consecutiveFailures = 0
                        } else {
                            consecutiveFailures++
                        }
                        kotlinx.coroutines.delay(throttleMs)
                    }
                }
            }
        } finally {
            flushCoverBatch()
            localLibraryStore?.flushCatalogEntries(deferredCatalog)
        }
        coversCached to epubsCached
    }

    private suspend fun mergeClippingsFromDevice(deviceClips: List<ClippingEntity>) {
        // Deduplicate by (bookRelPath, chapterIdx, pageIdx, text) while keeping unsynced local highlights intact
        val byKey = linkedMapOf<String, ClippingEntity>()
        deviceClips.forEach { c ->
            val k = "${c.bookRelPath}|${c.chapterIdx}|${c.pageIdx}|${c.text.trim()}"
            byKey[k] = c
        }
        db.withTransaction {
            clippingDao.deleteAllSynced()
            if (byKey.isNotEmpty()) {
                val pendingTexts = clippingDao.getPendingSync()
                    .map { "${it.bookRelPath}|${it.chapterIdx}|${it.text.trim()}" }.toSet()
                val toInsert = byKey.values.filter { "${it.bookRelPath}|${it.chapterIdx}|${it.text.trim()}" !in pendingTexts }
                if (toInsert.isNotEmpty()) clippingDao.insertAll(toInsert)
            }
        }
    }

    suspend fun verifyKoSyncServer(serverUrl: String, user: String, pass: String): Pair<Boolean, String> =
        withContext(Dispatchers.IO) { koSyncClient.verify(serverUrl, user, pass) }

    suspend fun registerKoSyncUser(serverUrl: String, user: String, pass: String): Pair<Boolean, String> =
        withContext(Dispatchers.IO) { koSyncClient.register(serverUrl, user, pass) }

    /**
     * Bidirectional Cross-Sync: Device <-> Local Room Archive <-> KoSync Reader Server.
     */
    suspend fun crossSyncAll(
        transport: DeviceTransport?,
        koConfig: KoSyncConfig,
        cachedKoHashes: MutableMap<String, String>,
        onSaveHash: (String, String) -> Unit,
        lookupChapterFrac: ((String, Int, Int) -> Float?)? = null,
        booksCacheDir: File? = null,
        localLibraryStore: LocalLibraryStore? = null,
        drainPendingClipDeletes: (suspend (suspend (PendingClipDelete) -> Boolean) -> Unit)? = null,
        lastBooksSig: String = "",
        lastStateSig: String = "",
        lastClipSig: String = "",
        lastStatsSig: String = "",
        companionDeviceId: String = "",
        onBookSyncProgress: ((Int, Int, String, Int?) -> Unit)? = null
    ): CrossSyncResult = withContext(Dispatchers.IO) {
        ensureCategoriesAndNormalizeUncategorized()
        var deviceOk = false
        var booksSavedToPhone = 0
        if (transport != null) {
            val status = transport.ping()
            if (status != null) {
                val delta = syncStagedPriorityDelta(
                    transport = transport,
                    status = status,
                    lookupChapterFrac = lookupChapterFrac,
                    localLibraryStore = localLibraryStore,
                    drainPendingClipDeletes = drainPendingClipDeletes,
                    lastBooksSig = lastBooksSig.ifBlank { prefs?.lastBooksSig.orEmpty() },
                    lastStateSig = lastStateSig.ifBlank { prefs?.lastStateSig.orEmpty() },
                    lastClipSig = lastClipSig.ifBlank { prefs?.lastClipSig.orEmpty() },
                    lastStatsSig = lastStatsSig.ifBlank { prefs?.lastStatsSig.orEmpty() },
                    onProgress = { d, t, lbl, eta -> onBookSyncProgress?.invoke(d, t, lbl, eta) }
                )
                deviceOk = delta.isSuccess
                if (deviceOk) {
                    pushCategoriesIfChanged(transport, bookDao.getAll())
                    if (booksCacheDir != null) {
                        val (_, savedEpubs) = syncPriorityCoversAndEpubs(
                            transport = transport,
                            booksCacheDir = booksCacheDir,
                            localLibraryStore = localLibraryStore,
                            downloadEpubs = true,
                            throttleMs = 250L,
                            onStage = { msg -> onBookSyncProgress?.invoke(0, 1, msg, null) },
                            onProgress = { d, t, lbl, eta -> onBookSyncProgress?.invoke(d, t, lbl, eta) }
                        )
                        booksSavedToPhone = savedEpubs
                    }
                }
            }
        }

        val allBooks = bookDao.getAll()
        var pulled = 0
        var pushed = 0
        var serverNote = if (booksSavedToPhone > 0) {
            "$booksSavedToPhone books cached locally"
        } else {
            "Device sync complete"
        }

        val base = koSyncClient.normalizeServerUrl(koConfig.serverUrl)
        if (base.isNotBlank() && koConfig.user.isNotBlank() && koConfig.pass.isNotBlank()) {
            val auth = koSyncClient.verify(base, koConfig.user, koConfig.pass)
            if (!auth.first) {
                serverNote = auth.second
            } else {
                val authKey = TsvSyncCodec.md5Hex(koConfig.pass)
                for (book in allBooks) {
                    // Skip unread books lacking both local cache & cached hash to avoid sequential HTTP/hash storms
                    val hasCachedHash = !cachedKoHashes[book.relPath].isNullOrBlank()
                    if (book.progressPct == 0 && !book.syncedToServer && book.localFilePath.isBlank() && !hasCachedHash) {
                        continue
                    }
                    val docHash = koSyncClient.resolveHash(
                        relPath = book.relPath,
                        fileName = book.fileName,
                        localFilePath = book.localFilePath,
                        matchByFilename = koConfig.matchByFilename,
                        transport = if (deviceOk) transport else null,
                        cachedKoHashes = cachedKoHashes,
                        onSaveHash = onSaveHash
                    )
                    if (docHash.isBlank()) continue

                    val remote = koSyncClient.pullProgress(base, koConfig.user.trim(), authKey, docHash)
                    val remotePct = ((remote?.first ?: 0f) * 100f).roundToInt().coerceIn(0, 100)
                    val remoteTs = remote?.second ?: 0L

                    when {
                        remote != null && ((remotePct > book.progressPct && remoteTs >= book.updatedTs - 60) ||
                            (remoteTs > book.updatedTs + 5 && remotePct != book.progressPct)) -> {
                            val mergedTs = maxOf(remoteTs, book.updatedTs)
                            bookDao.upsert(
                                book.copy(
                                    progressPct = remotePct,
                                    chapterIdx = 0,
                                    pageIdx = 0,
                                    finished = remotePct >= 100,
                                    updatedTs = mergedTs,
                                    syncedToServer = true
                                )
                            )
                            if (deviceOk) {
                                transport?.pushBookProgress(
                                    bookRelPath = book.relPath,
                                    pct = remotePct,
                                    ts = mergedTs,
                                    readingSeconds = book.readingSeconds,
                                    finished = remotePct >= 100
                                )
                            }
                            pulled++
                        }
                        book.progressPct > 0 && book.progressPct != remotePct &&
                            (remote == null || book.progressPct > remotePct || book.updatedTs > remoteTs + 5) -> {
                            val devId = companionDeviceId.ifBlank { prefs?.companionDeviceId.orEmpty() }
                            if (koSyncClient.pushProgress(base, koConfig.user.trim(), authKey, docHash, book.progressPct, devId)) {
                                bookDao.upsert(book.copy(syncedToServer = true))
                                pushed++
                            }
                        }
                        remote != null && book.progressPct > 0 && !book.syncedToServer -> {
                            bookDao.upsert(book.copy(syncedToServer = true))
                        }
                    }
                }
                serverNote = "KoSync: $pulled pulled, $pushed pushed"
            }
        }

        val clipsTotal = allBooks.sumOf { it.highlightCount }
        CrossSyncResult(
            deviceSynced = deviceOk,
            booksCount = allBooks.size,
            booksSavedToPhone = booksSavedToPhone,
            serverPulled = pulled,
            serverPushed = pushed,
            clippingsCount = clipsTotal,
            serverNote = serverNote
        )
    }

    suspend fun assignCategory(
        relPath: String,
        category: String,
        series: String = "",
        seriesIndex: Float = 0f,
        transport: DeviceTransport? = null
    ) = withContext(Dispatchers.IO) {
        val cleanCat = category.trim().ifBlank { "Uncategorized" }
        categoryDao.upsert(CategoryEntity(name = cleanCat, isSeries = series.isNotBlank()))
        bookDao.updateCategory(relPath, cleanCat, series.trim(), seriesIndex)
        if (transport != null && transport.ping() != null) {
            transport.pushCategories(bookDao.getAll())
        }
    }

    suspend fun batchAssignCategory(relPaths: List<String>, category: String, transport: DeviceTransport? = null) =
        withContext(Dispatchers.IO) {
            if (relPaths.isEmpty()) return@withContext
            val clean = category.trim().ifBlank { "Uncategorized" }
            categoryDao.upsert(CategoryEntity(name = clean))
            bookDao.updateCategoryBatch(relPaths, clean)
            if (transport != null && transport.ping() != null) {
                transport.pushCategories(bookDao.getAll())
            }
        }

    suspend fun pushAllCategories(transport: DeviceTransport): Boolean = withContext(Dispatchers.IO) {
        transport.pushCategories(bookDao.getAll())
    }

    suspend fun renameCategory(oldName: String, newName: String, transport: DeviceTransport? = null) =
        withContext(Dispatchers.IO) {
            val cleanNew = newName.trim().ifBlank { return@withContext }
            val allBooks = bookDao.getAll()
            val moved = allBooks.filter { it.category.equals(oldName, ignoreCase = true) }
                .map { it.copy(category = cleanNew) }
            if (moved.isNotEmpty()) bookDao.upsertAll(moved)
            categoryDao.delete(oldName)
            categoryDao.upsert(CategoryEntity(name = cleanNew))
            if (transport != null && transport.ping() != null) {
                transport.pushCategories(bookDao.getAll())
            }
        }

    suspend fun deleteCategoryWithAction(
        name: String,
        moveToCategory: String?,
        removeSyncRecords: Boolean,
        transport: DeviceTransport? = null
    ) = withContext(Dispatchers.IO) {
        if (name.equals("Uncategorized", ignoreCase = true)) return@withContext
        val destCat = moveToCategory?.trim()?.ifBlank { "Uncategorized" } ?: "Uncategorized"
        val allBooks = bookDao.getAll()
        val affected = allBooks.filter { it.category.equals(name, ignoreCase = true) }
        if (affected.isNotEmpty()) {
            bookDao.upsertAll(affected.map {
                if (removeSyncRecords) it.copy(
                    category = destCat,
                    progressPct = 0,
                    readingSeconds = 0L,
                    finished = false,
                    bookmarkCount = 0,
                    highlightCount = 0,
                    syncedToServer = false
                ) else it.copy(category = destCat)
            })
            if (removeSyncRecords) {
                clippingDao.deleteForBooks(affected.map { it.relPath })
                if (transport != null && transport.ping() != null) {
                    for (b in affected) {
                        transport.deleteBookSync(b.relPath)
                    }
                }
            }
        }
        categoryDao.delete(name)
        if (destCat.isNotBlank()) categoryDao.upsert(CategoryEntity(name = destCat))
        if (transport != null && transport.ping() != null) {
            transport.pushCategories(bookDao.getAll())
        }
    }

    suspend fun setCategoryBooks(
        categoryName: String,
        memberRelPaths: Set<String>,
        transport: DeviceTransport? = null
    ) = withContext(Dispatchers.IO) {
        val cleanCat = categoryName.trim().ifBlank { "Uncategorized" }
        categoryDao.upsert(CategoryEntity(name = cleanCat))
        val allBooks = bookDao.getAll()
        val updated = allBooks.mapNotNull { b ->
            val shouldBelong = b.relPath in memberRelPaths
            val currentlyBelongs = b.category.equals(cleanCat, ignoreCase = true)
            when {
                shouldBelong && !currentlyBelongs -> b.copy(category = cleanCat)
                !shouldBelong && currentlyBelongs && !cleanCat.equals("Uncategorized", true) -> b.copy(category = "Uncategorized")
                else -> null
            }
        }
        if (updated.isNotEmpty()) bookDao.upsertAll(updated)
        if (transport != null && transport.ping() != null) {
            transport.pushCategories(bookDao.getAll())
        }
    }

    suspend fun saveManualBookMetadata(
        relPath: String,
        title: String,
        author: String,
        category: String,
        series: String,
        seriesIndex: Float,
        publisher: String,
        publishYear: String,
        isbn: String,
        language: String,
        pageCount: Int,
        genresCsv: String,
        description: String,
        transport: DeviceTransport? = null
    ): BookEntity? = withContext(Dispatchers.IO) {
        val old = bookDao.getByRelPath(relPath) ?: return@withContext null
        val cleanCat = category.trim().ifBlank { "Uncategorized" }
        categoryDao.upsert(CategoryEntity(name = cleanCat, isSeries = series.isNotBlank()))
        val updated = old.copy(
            title = title.trim().ifBlank { old.title },
            author = author.trim().ifBlank { "Unknown Author" },
            category = cleanCat,
            series = series.trim(),
            seriesIndex = seriesIndex.coerceAtLeast(0f),
            publisher = publisher.trim(),
            publishYear = publishYear.trim(),
            isbn = isbn.trim(),
            language = language.trim(),
            pageCount = pageCount.coerceAtLeast(0),
            genresCsv = genresCsv.trim(),
            description = description.trim(),
            metadataFetchedAt = System.currentTimeMillis()
        )
        bookDao.upsert(updated)
        if (transport != null && transport.ping() != null) {
            transport.pushCategories(bookDao.getAll())
            transport.pushBookMetadata(
                relPath,
                DeviceBookMeta(
                    title = updated.title,
                    author = updated.author,
                    language = updated.language,
                    publisher = updated.publisher,
                    publishYear = updated.publishYear,
                    isbn = updated.isbn,
                    genresCsv = updated.genresCsv,
                    series = updated.series,
                    seriesIndex = updated.seriesIndex,
                    estimatedPages = updated.pageCount,
                    description = updated.description
                )
            )
        }
        updated
    }

    private suspend fun cacheCoverFile(
        relPath: String,
        existingPath: String,
        transport: DeviceTransport?,
        fallbackCoverUrl: String = "",
        preferReaderRefresh: Boolean = false
    ): String {
        val dir = coverCacheDir ?: return existingPath
        if (!dir.exists()) dir.mkdirs()
        val key = TsvSyncCodec.md5Hex(relPath)
        val outFile = File(dir, "$key.img")

        // 1. Always prefer the cover directly from the e-reader when available
        if (transport != null && (preferReaderRefresh || !outFile.exists() || outFile.length() < 64)) {
            val readerBytes = runCatching { transport.fetchBookCoverBytes(relPath) }.getOrNull()
            if (readerBytes != null && readerBytes.size > 64) {
                runCatching { outFile.writeBytes(readerBytes) }
                if (outFile.exists() && outFile.length() > 64) return outFile.absolutePath
            }
        }
        if (existingPath.isNotBlank() && File(existingPath).let { it.exists() && it.length() > 64 }) {
            return existingPath
        }
        if (outFile.exists() && outFile.length() > 64) {
            return outFile.absolutePath
        }
        // 2. Fallback to online cover only if e-reader had no embedded cover
        if (fallbackCoverUrl.isNotBlank()) {
            val webBytes = koSyncClient.downloadBytes(fallbackCoverUrl)
            if (webBytes != null) {
                runCatching { outFile.writeBytes(webBytes) }
                if (outFile.exists() && outFile.length() > 64) return outFile.absolutePath
            }
        }
        return existingPath
    }

    /**
     * Reader-first metadata & cover enrichment:
     * 1) Reads cover & metadata directly from the Metalio e-reader FIRST.
     * 2) Falls back to Open Library / Google Books ONLY for fields still missing on the e-reader.
     * 3) Pushes any newly filled missing metadata back to the e-reader (`book_meta.tsv`) and persists everything in Room + local cover cache.
     */
    suspend fun enrichMetadata(
        relPath: String,
        transport: DeviceTransport? = null,
        allowOnlineFallback: Boolean = true,
        preferReaderCoverRefresh: Boolean = false,
        existingBook: BookEntity? = null,
        deferDevicePush: MutableList<Pair<String, DeviceBookMeta>>? = null
    ): BookEntity? = withContext(Dispatchers.IO) {
        val book = existingBook ?: bookDao.getByRelPath(relPath) ?: return@withContext null

        // Step 1: E-Reader metadata & cover FIRST (single ZIP pass when USB OTG)
        var dev: DeviceBookMeta? = null
        var localCover = book.localCoverPath
        if (transport != null) {
            val needCover = preferReaderCoverRefresh || localCover.isBlank() || !File(localCover).let { it.exists() && it.length() > 64 }
            if (needCover) {
                val (m, cBytes) = runCatching { transport.fetchBookMetadataAndCover(book.relPath) }.getOrDefault(null to null)
                dev = m
                if (cBytes != null && cBytes.size > 64 && coverCacheDir != null) {
                    if (!coverCacheDir.exists()) coverCacheDir.mkdirs()
                    val key = TsvSyncCodec.md5Hex(book.relPath)
                    val outFile = File(coverCacheDir, "$key.img")
                    val tmp = File(coverCacheDir, "$key.img.tmp")
                    tmp.writeBytes(cBytes)
                    if (!tmp.renameTo(outFile)) { tmp.copyTo(outFile, overwrite = true); tmp.delete() }
                    localCover = outFile.absolutePath
                }
            } else {
                dev = runCatching { transport.fetchBookMetadata(book.relPath) }.getOrNull()
            }
        }
        if (localCover.isBlank() || !File(localCover).let { it.exists() && it.length() > 64 }) {
            localCover = cacheCoverFile(
                relPath = book.relPath,
                existingPath = book.localCoverPath,
                transport = null,
                preferReaderRefresh = preferReaderCoverRefresh
            )
        }

        fun pick(vararg vals: String?): String =
            vals.firstOrNull { !it.isNullOrBlank() }.orEmpty()

        val readerAuthor = listOfNotNull(
            dev?.author?.takeIf { it.isNotBlank() && it != "Unknown Author" },
            book.author.takeIf { it.isNotBlank() && it != "Unknown Author" }
        ).firstOrNull().orEmpty()

        val rTitle = pick(dev?.title, book.title)
        val rDesc = pick(dev?.description, book.description)
        val rGenres = pick(dev?.genresCsv, book.genresCsv)
        val rIsbn = pick(dev?.isbn, book.isbn)
        val rPublisher = pick(dev?.publisher, book.publisher)
        val rYear = pick(dev?.publishYear, book.publishYear)
        val rLang = pick(dev?.language, book.language)
        val rPages = dev?.estimatedPages?.takeIf { it > 0 } ?: book.pageCount
        val rSeries = pick(dev?.series, book.series)
        val rSeriesIdx = dev?.seriesIndex?.takeIf { it > 0f } ?: book.seriesIndex

        // Step 2: Check whether any metadata or cover is still missing from the e-reader
        val missingAny = readerAuthor.isBlank() || rPages <= 0 || rIsbn.isBlank() ||
            rPublisher.isBlank() || rYear.isBlank() || rLang.isBlank() ||
            rGenres.isBlank() || rDesc.isBlank() || localCover.isBlank()

        val web = if (allowOnlineFallback && missingAny) {
            metadataClient.fetchMetadata(rTitle.ifBlank { book.title }, readerAuthor.ifBlank { book.author })
        } else null

        if (dev == null && web == null && localCover == book.localCoverPath) return@withContext book

        val merged = mergeReaderFirstMetadata(book, dev, web)
        val finalCoverUrl = merged.first.coverUrl

        // Download online cover to local offline cache ONLY if e-reader had no cover
        if (localCover.isBlank() && finalCoverUrl.isNotBlank()) {
            localCover = cacheCoverFile(
                relPath = book.relPath,
                existingPath = localCover,
                transport = null,
                fallbackCoverUrl = finalCoverUrl
            )
        }

        val updated = merged.first.copy(
            localCoverPath = localCover,
            metadataFetchedAt = System.currentTimeMillis()
        )
        bookDao.upsert(updated)

        // Step 4: If online filled fields missing on the e-reader, sync them back to the e-reader
        if (merged.second && transport != null) {
            val dMeta = DeviceBookMeta(
                title = updated.title,
                author = updated.author,
                language = updated.language,
                publisher = updated.publisher,
                publishYear = updated.publishYear,
                isbn = updated.isbn,
                genresCsv = updated.genresCsv,
                series = updated.series,
                seriesIndex = updated.seriesIndex,
                estimatedPages = updated.pageCount,
                description = updated.description
            )
            if (deferDevicePush != null) {
                deferDevicePush += (book.relPath to dMeta)
            } else {
                runCatching { transport.pushBookMetadata(book.relPath, dMeta) }
            }
        }
        updated
    }

    companion object {
        internal fun estimateRemainingSeconds(
            done: Int,
            total: Int,
            elapsedMs: Long,
            fallbackPerItemMs: Long = 1500L
        ): Int? {
            if (total <= 0) return null
            val remaining = (total - done).coerceAtLeast(0)
            if (remaining == 0) return 0
            val perItemMs = if (done > 0 && elapsedMs >= 200L) {
                elapsedMs.toDouble() / done.toDouble()
            } else {
                fallbackPerItemMs.toDouble()
            }
            return kotlin.math.ceil((perItemMs * remaining) / 1000.0).toInt().coerceAtLeast(1)
        }

        internal fun isDigestAligned(
            status: DeviceStatus,
            deviceBookCount: Int,
            totalLocalBooks: Int,
            lastBooksSig: String,
            lastStateSig: String,
            lastClipSig: String,
            pushedLocal: Boolean
        ): Boolean =
            status.booksSig.isNotBlank() &&
                status.stateSig.isNotBlank() &&
                status.clipSig.isNotBlank() &&
                status.booksSig == lastBooksSig &&
                status.stateSig == lastStateSig &&
                status.clipSig == lastClipSig &&
                status.booksCount == deviceBookCount &&
                totalLocalBooks > 0 &&
                !pushedLocal

        internal fun isUnsafeEmptyFallback(remoteCount: Int, statusBooksCount: Int): Boolean =
            remoteCount == 0 && statusBooksCount > 0

        /**
         * Pure reader-first merge: prefers e-reader fields whenever present, fills ONLY missing fields
         * from online fallback, and returns (mergedBook, filledMissingForReader).
         */
        internal fun mergeReaderFirstMetadata(
            book: BookEntity,
            dev: DeviceBookMeta?,
            web: PublicBookMetadata?
        ): Pair<BookEntity, Boolean> {
            fun pick(vararg vals: String?): String =
                vals.firstOrNull { !it.isNullOrBlank() }.orEmpty()

            val readerAuthor = listOfNotNull(
                dev?.author?.takeIf { it.isNotBlank() && it != "Unknown Author" },
                book.author.takeIf { it.isNotBlank() && it != "Unknown Author" }
            ).firstOrNull().orEmpty()

            val rTitle = pick(dev?.title, book.title)
            val rDesc = pick(dev?.description, book.description)
            val rGenres = pick(dev?.genresCsv, book.genresCsv)
            val rIsbn = pick(dev?.isbn, book.isbn)
            val rPublisher = pick(dev?.publisher, book.publisher)
            val rYear = pick(dev?.publishYear, book.publishYear)
            val rLang = pick(dev?.language, book.language)
            val rPages = dev?.estimatedPages?.takeIf { it > 0 } ?: book.pageCount
            val rSeries = pick(dev?.series, book.series)
            val rSeriesIdx = dev?.seriesIndex?.takeIf { it > 0f } ?: book.seriesIndex

            val finalAuthor = readerAuthor.ifBlank {
                web?.author?.takeIf { it.isNotBlank() && it != "Unknown Author" } ?: book.author
            }
            val finalDesc = rDesc.ifBlank { web?.description.orEmpty() }
            val finalGenres = rGenres.ifBlank { web?.genresCsv.orEmpty() }
            val finalIsbn = rIsbn.ifBlank { web?.isbn.orEmpty() }
            val finalPublisher = rPublisher.ifBlank { web?.publisher.orEmpty() }
            val finalYear = rYear.ifBlank { web?.publishYear.orEmpty() }
            val finalLang = rLang.ifBlank { web?.language.orEmpty() }
            val finalPages = if (rPages > 0) rPages else (web?.pageCount ?: 0)
            val finalCoverUrl = pick(book.coverUrl, web?.coverUrl)

            val updated = book.copy(
                title = rTitle.ifBlank { book.title },
                author = finalAuthor,
                description = finalDesc,
                genresCsv = finalGenres,
                isbn = finalIsbn,
                publisher = finalPublisher,
                publishYear = finalYear,
                language = finalLang,
                pageCount = finalPages,
                series = rSeries,
                seriesIndex = rSeriesIdx,
                coverUrl = finalCoverUrl
            )
            val filledMissingForReader = dev != null && web != null && (
                ((dev.author.isBlank() || dev.author == "Unknown Author") && finalAuthor.isNotBlank() && finalAuthor != "Unknown Author") ||
                    (dev.publisher.isBlank() && finalPublisher.isNotBlank()) ||
                    (dev.publishYear.isBlank() && finalYear.isNotBlank()) ||
                    (dev.isbn.isBlank() && finalIsbn.isNotBlank()) ||
                    (dev.language.isBlank() && finalLang.isNotBlank()) ||
                    (dev.genresCsv.isBlank() && finalGenres.isNotBlank()) ||
                    (dev.description.isBlank() && finalDesc.isNotBlank()) ||
                    (dev.estimatedPages <= 0 && finalPages > 0)
                )
            return updated to filledMissingForReader
        }
    }

    suspend fun enrichAllBooks(
        transport: DeviceTransport?,
        onlyMissing: Boolean = true,
        allowOnlineFallback: Boolean = true,
        onProgress: (done: Int, total: Int) -> Unit = { _, _ -> }
    ): Int = withContext(Dispatchers.IO) {
        val all = bookDao.getAll()
        val targets = if (onlyMissing) {
            all.filter {
                it.metadataFetchedAt == 0L ||
                    it.localCoverPath.isBlank() ||
                    !File(it.localCoverPath).exists() ||
                    it.pageCount <= 0 ||
                    it.isbn.isBlank() ||
                    it.description.isBlank()
            }
        } else all
        val total = targets.size
        if (total == 0) return@withContext 0
        val activeTr = if (transport != null && transport.ping() != null) transport else null
        var enrichedCount = 0
        val pendingPushes = mutableListOf<Pair<String, DeviceBookMeta>>()
        targets.forEachIndexed { idx, b ->
            onProgress(idx + 1, total)
            val res = enrichMetadata(
                relPath = b.relPath,
                transport = activeTr,
                allowOnlineFallback = allowOnlineFallback,
                preferReaderCoverRefresh = !onlyMissing,
                existingBook = b,
                deferDevicePush = pendingPushes
            )
            if (res != null && (res.localCoverPath.isNotBlank() || res.description.isNotBlank() || res.isbn.isNotBlank() || res.pageCount > 0)) {
                enrichedCount++
            }
        }
        if (activeTr != null && pendingPushes.isNotEmpty()) {
            runCatching { activeTr.pushBookMetadataBatch(pendingPushes) }
        }
        enrichedCount
    }

    suspend fun deleteClipping(
        clip: ClippingEntity,
        transport: DeviceTransport?,
        localLibraryStore: LocalLibraryStore? = null,
        enqueuePendingDelete: (PendingClipDelete) -> Unit = {}
    ): Boolean = withContext(Dispatchers.IO) {
        val clean = clip.text.replace('\r', ' ').replace('\n', ' ').replace('|', ' ').trim()
        val escapedPrefix = if (clean.length >= 48) {
            clean.take(48)
                .replace("\\", "\\\\")
                .replace("%", "\\%")
                .replace("_", "\\_")
        } else ""
        clippingDao.deleteMatching(clip.bookRelPath, clip.chapterIdx, clip.text, escapedPrefix)
        if (clean != clip.text) {
            clippingDao.deleteMatching(clip.bookRelPath, clip.chapterIdx, clean, escapedPrefix)
        }
        clippingDao.deleteById(clip.id)
        bookDao.adjustHighlightCount(clip.bookRelPath, -1)
        val synced = if (transport != null) {
            runCatching {
                transport.deleteClipping(clip.bookRelPath, clip.highlightIdx, clip.chapterIdx, clean)
            }.getOrDefault(false)
        } else false
        if (!synced && !clip.pendingSync) {
            enqueuePendingDelete(
                PendingClipDelete(
                    bookRelPath = clip.bookRelPath,
                    chapterIdx = clip.chapterIdx,
                    text = clip.text,
                    highlightIdx = clip.highlightIdx
                )
            )
        }
        synced || clip.pendingSync
    }

    /**
     * Deletes a particular book's sync record from the device (and KoSync server if configured)
     * plus local Room sync state, leaving the book file itself intact unless deleted separately.
     */
    suspend fun deleteBookSync(
        bookRelPath: String,
        transport: DeviceTransport?,
        kosyncUrl: String = "",
        kosyncUser: String = "",
        kosyncPass: String = "",
        docHash: String = ""
    ): Boolean = withContext(Dispatchers.IO) {
        bookDao.clearSyncState(bookRelPath)
        clippingDao.deleteForBook(bookRelPath)
        var ok = true
        if (transport != null && transport.ping() != null) {
            ok = transport.deleteBookSync(bookRelPath)
        }
        val base = koSyncClient.normalizeServerUrl(kosyncUrl)
        if (base.isNotBlank() && kosyncUser.isNotBlank() && kosyncPass.isNotBlank() && docHash.isNotBlank()) {
            koSyncClient.pushProgress(base, kosyncUser.trim(), TsvSyncCodec.md5Hex(kosyncPass), docHash, 0)
        }
        ok
    }
}
