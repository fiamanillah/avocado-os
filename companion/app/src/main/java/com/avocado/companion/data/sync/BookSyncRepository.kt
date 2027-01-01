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
    private val koSyncCoordinator = KoSyncCoordinator(bookDao, koSyncClient, prefs)
    private val metadataEnrichmentService = MetadataEnrichmentService(bookDao, coverCacheDir, metadataClient, koSyncClient)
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
            val (remoteSizeByPath, remoteHashes) = if (manifestRows != null) {
                manifestRows.associate { it.relPath to it.sizeBytes } to
                    manifestRows.map { it.bookHash }.filter { it.isNotBlank() }.toSet()
            } else {
                val existingRemote = transport.fetchLibraryResult(offset = 0, limit = 0).getOrThrow()
                prefetchedRemote = existingRemote
                existingRemote.associate { it.relPath to it.sizeBytes } to
                    existingRemote.map { it.bookHash }.filter { it.isNotBlank() }.toSet()
            }
            val uploadStartMs = System.currentTimeMillis()
            for ((uIdx, b) in pendingUploads.withIndex()) {
                currentCoroutineContext().ensureActive()
                val remoteSizeAtPath = remoteSizeByPath[b.relPath]
                val alreadyUpToDateOnDevice = when {
                    // Explicitly modified in local SAF folder -> must re-upload to overwrite device copy
                    b.onDevice && b.pendingUploadToDevice -> false
                    remoteSizeAtPath != null -> b.sizeBytes <= 0L || remoteSizeAtPath <= 0L || remoteSizeAtPath == b.sizeBytes
                    b.bookHash.isNotBlank() && b.bookHash in remoteHashes -> true
                    else -> false
                }
                if (alreadyUpToDateOnDevice) {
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
                            val updatedSize = uploadFile.length().takeIf { it > 0L } ?: b.sizeBytes
                            val updatedBook = b.copy(
                                sizeBytes = updatedSize,
                                onDevice = true,
                                pendingUploadToDevice = false
                            )
                            bookDao.upsert(updatedBook)
                            if (remoteSizeAtPath != null) {
                                runCatching {
                                    transport.pushBookMetadata(
                                        updatedBook.relPath,
                                        DeviceBookMeta(
                                            title = updatedBook.title,
                                            author = updatedBook.author,
                                            language = updatedBook.language,
                                            publisher = updatedBook.publisher,
                                            publishYear = updatedBook.publishYear,
                                            isbn = updatedBook.isbn,
                                            genresCsv = updatedBook.genresCsv,
                                            series = updatedBook.series,
                                            seriesIndex = updatedBook.seriesIndex,
                                            estimatedPages = updatedBook.pageCount,
                                            description = updatedBook.description
                                        )
                                    )
                                }
                            }
                            uploadedBooks++
                        }
                    }
                } finally {
                    tempUploadFile?.delete()
                }
            }
            if (uploadedBooks > 0) {
                prefetchedRemote = null // Refresh after uploading new or updated books
                pushCategoriesIfChanged(transport, bookDao.getAll())
            }
        }
        val queuedDeviceDeletes = prefs?.loadPendingDeviceBookDeletes().orEmpty()
        if (queuedDeviceDeletes.isNotEmpty()) {
            val currentBooksByRel = bookDao.getAll().associateBy { it.relPath }
            val stillHasPendingUpload = currentBooksByRel.values.any { it.pendingUploadToDevice }
            val handledDeletes = mutableListOf<String>()
            for (dupRel in queuedDeviceDeletes) {
                currentCoroutineContext().ensureActive()
                if (dupRel in currentBooksByRel) {
                    handledDeletes += dupRel
                    continue
                }
                if (stillHasPendingUpload) continue
                runCatching { transport.deleteBookSync(dupRel) }
                val deletedRemote = runCatching { transport.deleteFs("books", dupRel) }.getOrDefault(false)
                if (deletedRemote) {
                    handledDeletes += dupRel
                    uploadedBooks++
                    prefetchedRemote = null
                }
            }
            if (handledDeletes.isNotEmpty()) {
                prefs?.removePendingDeviceBookDeletes(handledDeletes)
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
        val keep = remoteBooks.map { it.relPath }
        val keepSet = keep.toHashSet()
        val removedRels = if (pruneMissing) {
            existing.values.filter { it.onDevice && it.relPath !in keepSet }.map { it.relPath }
        } else {
            emptyList()
        }
        db.withTransaction {
            if (merged.isNotEmpty()) bookDao.upsertAll(merged)
            if (pruneMissing) {
                if (keep.isNotEmpty()) bookDao.deleteMissingDeviceBooks(keep)
                else bookDao.deleteAllDeviceBooks()
                if (removedRels.isNotEmpty()) {
                    for (chunk in removedRels.chunked(500)) {
                        clippingDao.deleteForBooks(chunk)
                    }
                }
            }
            val allAfter = bookDao.getAll()
            val cats = allAfter.map { it.category.ifBlank { "Uncategorized" } }.distinct().mapIndexed { i, nm ->
                CategoryEntity(name = nm, sortOrder = i, isSeries = allAfter.any { it.series == nm })
            }
            categoryDao.upsertAll(cats)
        }
        if (removedRels.isNotEmpty()) {
            removedRels.forEach { prefs?.clearBookSyncPrefs(it) }
        }
        return keep
    }

    private fun mergeDeviceAndLocalBook(old: BookEntity?, rb: BookEntity): BookEntity {
        if (old == null) return rb
        val keepLocalProgress = old.pendingProgressSync && old.updatedTs >= rb.updatedTs
        val pendingLocalReplace = old.pendingUploadToDevice &&
            (old.onDevice || (old.sizeBytes > 0L && rb.sizeBytes > 0L && old.sizeBytes != rb.sizeBytes))
        return rb.copy(
            relPath = if (pendingLocalReplace) old.relPath else rb.relPath,
            fileName = if (pendingLocalReplace) old.fileName else rb.fileName,
            title = if (pendingLocalReplace && old.title.isNotBlank()) old.title else rb.title,
            author = if (pendingLocalReplace && old.author.isNotBlank() && old.author != "Unknown Author") old.author else rb.author,
            sizeBytes = if (pendingLocalReplace && old.sizeBytes > 0L) old.sizeBytes else rb.sizeBytes,
            bookHash = if (pendingLocalReplace && old.bookHash.isNotBlank()) old.bookHash else rb.bookHash,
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
            progressPct = if (keepLocalProgress) old.progressPct else rb.progressPct,
            chapterIdx = if (keepLocalProgress) old.chapterIdx else rb.chapterIdx,
            pageIdx = if (keepLocalProgress) old.pageIdx else rb.pageIdx,
            readingSeconds = if (keepLocalProgress) maxOf(rb.readingSeconds, old.readingSeconds) else rb.readingSeconds,
            finished = if (keepLocalProgress) (rb.finished || old.finished) else rb.finished,
            updatedTs = if (keepLocalProgress) old.updatedTs else rb.updatedTs,
            pendingProgressSync = keepLocalProgress,
            pendingUploadToDevice = pendingLocalReplace,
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
        metadataEnrichmentService.cacheBookCoverOnly(relPath, transport)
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
                prefetchedRemote == null &&
                uploaded == 0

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
                        val nextPct = if (keepLocalProg) old.progressPct else sr.progressPct
                        val nextCh = if (keepLocalProg) old.chapterIdx else sr.chapterIdx
                        val nextPg = if (keepLocalProg) old.pageIdx else sr.pageIdx
                        val nextSec = if (keepLocalProg) maxOf(sr.readingSeconds, old.readingSeconds) else sr.readingSeconds
                        val nextFin = if (keepLocalProg) (sr.finished || old.finished || nextPct >= 100) else (sr.finished || nextPct >= 100)
                        val nextTs = if (keepLocalProg) old.updatedTs else sr.updatedTs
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
                                clippingDao.deleteForBooks(chunk)
                            }
                        }
                        if (newCats.isNotEmpty()) {
                            categoryDao.upsertAll(newCats)
                        }
                        if (diff.categoriesChanged.isNotEmpty()) {
                            categoryDao.deleteOrphaned(keepCats)
                        }
                    }
                    diff.removedRelPaths.forEach { prefs?.clearBookSyncPrefs(it) }
                    reconcileDuplicateBooks(transport)
                    booksTotal = maxOf(booksTotal, manifest.size)
                } else {
                    val remoteList = prefetchedRemote ?: transport.fetchLibraryResult(offset = 0, limit = 0).getOrThrow()
                    if (isUnsafeEmptyFallback(remoteList.size, status.booksCount)) {
                        error("Empty library response while device reports ${status.booksCount} books")
                    }
                    mergeAndPruneLibrary(remoteList, pruneMissing = true)
                    reconcileDuplicateBooks(transport)
                    booksTotal = maxOf(booksTotal, remoteList.size)
                }
            } else {
                reconcileDuplicateBooks(transport)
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
                transport.fetchStatsResult().onSuccess { payload ->
                    statDao.replaceAll(payload.days)
                    prefs?.saveCachedStatsSummary(payload.summary)
                    statsSynced = true
                }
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
        withContext(Dispatchers.IO) { koSyncCoordinator.verify(serverUrl, user, pass) }

    suspend fun registerKoSyncUser(serverUrl: String, user: String, pass: String): Pair<Boolean, String> =
        withContext(Dispatchers.IO) { koSyncCoordinator.register(serverUrl, user, pass) }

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
        val devNote = if (booksSavedToPhone > 0) {
            "$booksSavedToPhone books cached locally"
        } else {
            "Device sync complete"
        }
        val (pulled, pushed, koNote) = koSyncCoordinator.syncBooks(
            allBooks = allBooks,
            koConfig = koConfig,
            transport = transport,
            deviceOk = deviceOk,
            cachedKoHashes = cachedKoHashes,
            onSaveHash = onSaveHash,
            companionDeviceId = companionDeviceId
        )
        val serverNote = koNote ?: devNote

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
                    chapterIdx = 0,
                    pageIdx = 0,
                    readingSeconds = 0L,
                    finished = false,
                    updatedTs = 0L,
                    bookmarkCount = 0,
                    highlightCount = 0,
                    syncedToServer = false,
                    pendingProgressSync = false
                ) else it.copy(category = destCat)
            })
            if (removeSyncRecords) {
                clippingDao.deleteForBooks(affected.map { it.relPath })
                affected.forEach { prefs?.clearBookSyncPrefs(it.relPath) }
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
        metadataEnrichmentService.enrichMetadata(
            relPath = relPath,
            transport = transport,
            allowOnlineFallback = allowOnlineFallback,
            preferReaderCoverRefresh = preferReaderCoverRefresh,
            existingBook = existingBook,
            deferDevicePush = deferDevicePush
        )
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

        internal fun mergeReaderFirstMetadata(
            book: BookEntity,
            dev: DeviceBookMeta?,
            web: PublicBookMetadata?
        ): Pair<BookEntity, Boolean> =
            MetadataEnrichmentService.mergeReaderFirstMetadata(book, dev, web)
    }

    suspend fun enrichAllBooks(
        transport: DeviceTransport?,
        onlyMissing: Boolean = true,
        allowOnlineFallback: Boolean = true,
        onProgress: (done: Int, total: Int) -> Unit = { _, _ -> }
    ): Int = withContext(Dispatchers.IO) {
        metadataEnrichmentService.enrichAllBooks(
            transport = transport,
            onlyMissing = onlyMissing,
            allowOnlineFallback = allowOnlineFallback,
            onProgress = onProgress
        )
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
    suspend fun reconcileDuplicateBooks(transport: DeviceTransport? = null): Int = withContext(Dispatchers.IO) {
        val allBooks = bookDao.getAll()
        if (allBooks.size <= 1) return@withContext 0
        val groups = BookIdentity.groupSameBooks(allBooks)
        val toUpsert = mutableListOf<BookEntity>()
        val toDelete = mutableListOf<String>()
        val rekeyPairs = mutableListOf<Pair<String, String>>()
        val deviceCleanupPairs = mutableListOf<Pair<String, String>>() // dupRel -> winnerRel
        var mergedCount = 0

        for (grp in groups) {
            if (grp.size <= 1) continue
            mergedCount += grp.size - 1
            val outcome = BookIdentity.chooseWinnerAndMerge(grp)
            toUpsert += outcome.winner
            for (loser in outcome.losers) {
                if (loser.relPath != outcome.winner.relPath) {
                    toDelete += loser.relPath
                    rekeyPairs += loser.relPath to outcome.winner.relPath
                    if (loser.onDevice) {
                        deviceCleanupPairs += loser.relPath to outcome.winner.relPath
                    }
                }
            }
        }
        if (toUpsert.isNotEmpty() || toDelete.isNotEmpty()) {
            db.withTransaction {
                if (toUpsert.isNotEmpty()) bookDao.upsertAll(toUpsert)
                if (toDelete.isNotEmpty()) {
                    for (chunk in toDelete.chunked(500)) {
                        bookDao.deleteByRelPaths(chunk)
                    }
                }
                for ((oldRel, newRel) in rekeyPairs) {
                    clippingDao.rekeyBook(oldRel, newRel)
                }
            }
            for ((oldRel, newRel) in rekeyPairs) {
                prefs?.moveCachedKoHash(oldRel, newRel)
            }
        }
        if (deviceCleanupPairs.isNotEmpty()) {
            val winnerByRel = toUpsert.associateBy { it.relPath }
            val deferredDeletes = mutableListOf<String>()
            for ((dupRel, winnerRel) in deviceCleanupPairs) {
                val winner = winnerByRel[winnerRel]
                val safeToDeleteNow = winner == null || (winner.onDevice && !winner.pendingUploadToDevice)
                if (safeToDeleteNow && transport != null) {
                    runCatching { transport.deleteBookSync(dupRel) }
                    val deleted = runCatching { transport.deleteFs("books", dupRel) }.getOrDefault(false)
                    if (!deleted) deferredDeletes += dupRel
                } else {
                    deferredDeletes += dupRel
                }
            }
            if (deferredDeletes.isNotEmpty()) {
                prefs?.enqueuePendingDeviceBookDeletes(deferredDeletes)
            }
        }
        mergedCount
    }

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
        prefs?.clearBookSyncPrefs(bookRelPath)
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
