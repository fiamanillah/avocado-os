package com.avocado.companion.data.sync

import androidx.room.withTransaction
import com.avocado.companion.data.local.AppDatabase
import com.avocado.companion.data.local.BookEntity
import com.avocado.companion.data.local.CategoryEntity
import com.avocado.companion.data.local.ClippingEntity
import com.avocado.companion.data.remote.PublicBookMetadata
import com.avocado.companion.data.remote.MetadataClient
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.withContext
import kotlinx.serialization.json.Json
import kotlinx.serialization.json.floatOrNull
import kotlinx.serialization.json.jsonObject
import kotlinx.serialization.json.jsonPrimitive
import kotlinx.serialization.json.longOrNull
import okhttp3.MediaType.Companion.toMediaType
import okhttp3.OkHttpClient
import okhttp3.Request
import okhttp3.RequestBody.Companion.toRequestBody
import java.io.File
import java.util.concurrent.TimeUnit
import kotlin.math.roundToInt

data class KoSyncConfig(
    val enabled: Boolean = false,
    val serverUrl: String = "https://sync.koreader.rocks",
    val user: String = "",
    val pass: String = "",
    val matchByFilename: Boolean = false
) {
    val isReady: Boolean
        get() = serverUrl.isNotBlank() && user.isNotBlank() && pass.isNotBlank()
}

data class CrossSyncResult(
    val deviceSynced: Boolean,
    val booksCount: Int,
    val serverPulled: Int,
    val serverPushed: Int,
    val clippingsCount: Int,
    val serverNote: String
)

class BookSyncRepository(
    private val db: AppDatabase,
    private val coverCacheDir: File? = null,
    private val metadataClient: MetadataClient = MetadataClient(),
    private val koHttp: OkHttpClient = OkHttpClient.Builder()
        .connectTimeout(8, TimeUnit.SECONDS)
        .readTimeout(12, TimeUnit.SECONDS)
        .build()
) {
    private val bookDao = db.bookDao()
    private val categoryDao = db.categoryDao()
    private val clippingDao = db.clippingDao()
    private val statDao = db.dailyStatDao()
    private val json = Json { ignoreUnknownKeys = true }

    private fun normalizeServerUrl(raw: String): String {
        val s = raw.trim().trimEnd('/')
        if (s.isEmpty()) return ""
        return if (s.startsWith("http://") || s.startsWith("https://")) s else "https://$s"
    }

    suspend fun syncFromTransport(transport: DeviceTransport, pageSize: Int = 20): Result<DeviceStatus> =
        withContext(Dispatchers.IO) {
            runCatching {
                val status = transport.pingResult().getOrThrow()
                pushPendingChangesToDevice(transport)
                val pageCount = syncLibraryPage(transport, offset = 0, limit = pageSize).getOrDefault(0)

                transport.fetchClippingsResult().onSuccess { clips ->
                    mergeClippingsFromDevice(clips)
                }

                val stats = transport.fetchStats()
                if (stats.isNotEmpty()) statDao.upsertAll(stats)

                status.copy(booksCount = maxOf(status.booksCount, pageCount))
            }
        }

    suspend fun pushPendingChangesToDevice(transport: DeviceTransport): Pair<Int, Int> = withContext(Dispatchers.IO) {
        var uploadedBooks = 0
        var syncedProgress = 0
        val pendingUploads = bookDao.getPendingUploads()
        if (pendingUploads.isNotEmpty()) {
            val existingRemote = transport.fetchLibrary(offset = 0, limit = 0)
            val remotePaths = existingRemote.map { it.relPath }.toSet()
            val remoteHashes = existingRemote.map { it.bookHash }.filter { it.isNotBlank() }.toSet()
            for (b in pendingUploads) {
                val alreadyThere = b.relPath in remotePaths || (b.bookHash.isNotBlank() && b.bookHash in remoteHashes)
                if (alreadyThere) {
                    bookDao.upsert(b.copy(onDevice = true, pendingUploadToDevice = false))
                    continue
                }
                val f = b.localFilePath.takeIf { it.isNotBlank() }?.let { File(it) }
                if (f != null && f.exists()) {
                    val subdir = b.relPath.substringBeforeLast('/', "").let { if (it == b.relPath) "" else it }
                    val (ok, _) = transport.uploadFile("books", subdir, b.fileName, f)
                    if (ok) {
                        bookDao.upsert(b.copy(onDevice = true, pendingUploadToDevice = false))
                        uploadedBooks++
                    }
                }
            }
            if (uploadedBooks > 0) {
                transport.pushCategories(bookDao.getAll())
                transport.precacheAll()
            }
        }
        for (b in bookDao.getPendingProgress()) {
            if (!b.onDevice && b.pendingUploadToDevice) continue
            val ok = transport.pushBookProgress(
                bookRelPath = b.relPath,
                pct = b.progressPct,
                ch = b.chapterIdx,
                pg = b.pageIdx,
                ts = b.updatedTs,
                readingSeconds = b.readingSeconds,
                finished = b.finished,
                force = true
            )
            if (ok) {
                bookDao.upsert(b.copy(pendingProgressSync = false))
                syncedProgress++
            }
        }
        val pendingClips = clippingDao.getPendingSync()
        if (pendingClips.isNotEmpty()) {
            val syncedIds = mutableListOf<Long>()
            for (c in pendingClips) {
                if (transport.addClipping(c.bookRelPath, c.chapterIdx, c.pageIdx, c.text, c.note, c.createdTs)) {
                    syncedIds += c.id
                }
            }
            if (syncedIds.isNotEmpty()) clippingDao.markSynced(syncedIds)
        }
        uploadedBooks to syncedProgress
    }

    suspend fun downloadBookToCache(
        book: BookEntity,
        booksCacheDir: File,
        transport: DeviceTransport?
    ): File? = withContext(Dispatchers.IO) {
        val existing = book.localFilePath.takeIf { it.isNotBlank() }?.let { File(it) }
        if (existing != null && existing.exists() && existing.length() > 16L) return@withContext existing
        val safeRel = book.relPath.replace('\\', '/').trimStart('/').replace("..", "_")
        val target = File(booksCacheDir, safeRel)
        if (target.exists() && target.length() > 16L) {
            bookDao.updateLocalFilePath(book.relPath, target.absolutePath)
            return@withContext target
        }
        val tr = transport ?: return@withContext null
        val bytes = tr.downloadFsBytes("books", book.relPath) ?: return@withContext null
        target.parentFile?.mkdirs()
        val tmp = File(target.parentFile, target.name + ".tmp")
        tmp.writeBytes(bytes)
        if (target.exists()) target.delete()
        if (!tmp.renameTo(target)) tmp.copyTo(target, overwrite = true).also { tmp.delete() }
        bookDao.updateLocalFilePath(book.relPath, target.absolutePath)
        target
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

    suspend fun syncLibraryPagePaths(transport: DeviceTransport, offset: Int, limit: Int): Result<List<String>> =
        withContext(Dispatchers.IO) {
            runCatching {
                val remoteBooks = transport.fetchLibrary(offset = offset, limit = limit)
                val existing = bookDao.getAll().associateBy { it.relPath }
                val merged = remoteBooks.map { rb -> mergeDeviceAndLocalBook(existing[rb.relPath], rb) }
                if (merged.isNotEmpty()) {
                    bookDao.upsertAll(merged)
                    val cats = merged.map { it.category }.distinct().mapIndexed { i, nm ->
                        CategoryEntity(name = nm, sortOrder = i, isSeries = merged.any { it.series == nm })
                    }
                    categoryDao.upsertAll(cats)
                }
                remoteBooks.map { it.relPath }
            }
        }

    suspend fun pruneMissingDeviceBooks(keepRelPaths: List<String>) = withContext(Dispatchers.IO) {
        if (keepRelPaths.isNotEmpty()) bookDao.deleteMissingDeviceBooks(keepRelPaths)
    }

    suspend fun syncLibraryPage(transport: DeviceTransport, offset: Int, limit: Int): Result<Int> =
        syncLibraryPagePaths(transport, offset, limit).map { it.size }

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
        withContext(Dispatchers.IO) {
            val base = normalizeServerUrl(serverUrl)
            if (base.isBlank() || user.isBlank() || pass.isBlank()) {
                return@withContext false to "Enter Server URL, username & password"
            }
            runCatching {
                val req = Request.Builder()
                    .url("$base/users/auth")
                    .header("Accept", "application/vnd.koreader.v1+json")
                    .header("x-auth-user", user.trim())
                    .header("x-auth-key", TsvSyncCodec.md5Hex(pass))
                    .get()
                    .build()
                koHttp.newCall(req).execute().use { resp ->
                    when {
                        resp.isSuccessful -> true to "Authorized on $base"
                        resp.code == 401 || resp.code == 403 -> false to "Invalid username or password (HTTP ${resp.code})"
                        else -> false to "Server returned HTTP ${resp.code}"
                    }
                }
            }.getOrElse { false to (it.message ?: "Could not reach KoSync server") }
        }

    suspend fun registerKoSyncUser(serverUrl: String, user: String, pass: String): Pair<Boolean, String> =
        withContext(Dispatchers.IO) {
            val base = normalizeServerUrl(serverUrl)
            if (base.isBlank() || user.isBlank() || pass.isBlank()) {
                return@withContext false to "Enter Server URL, username & password"
            }
            runCatching {
                val payload = """{"username":"${user.trim().replace("\"", "\\\"")}","password":"${TsvSyncCodec.md5Hex(pass)}"}"""
                val req = Request.Builder()
                    .url("$base/users/create")
                    .header("Accept", "application/vnd.koreader.v1+json")
                    .post(payload.toRequestBody("application/json".toMediaType()))
                    .build()
                koHttp.newCall(req).execute().use { resp ->
                    if (resp.isSuccessful) true to "Account registered & ready on $base"
                    else false to "Register failed (HTTP ${resp.code})"
                }
            }.getOrElse { false to (it.message ?: "Register request failed") }
        }

    /**
     * Bidirectional Cross-Sync: Device <-> Local Room Archive <-> KoSync Reader Server.
     */
    suspend fun crossSyncAll(
        transport: DeviceTransport?,
        koConfig: KoSyncConfig,
        cachedKoHashes: MutableMap<String, String>,
        onSaveHash: (String, String) -> Unit
    ): CrossSyncResult = withContext(Dispatchers.IO) {
        var deviceOk = false
        var deviceReachable = false
        if (transport != null) {
            val res = syncFromTransport(transport)
            deviceOk = res.isSuccess
            deviceReachable = deviceOk
            if (deviceOk) {
                transport.pushCategories(bookDao.getAll())
            }
        }

        val allBooks = bookDao.getAll()
        var pulled = 0
        var pushed = 0
        var serverNote = "Local sync only (add KoSync server credentials to cross-sync)"

        val base = normalizeServerUrl(koConfig.serverUrl)
        if (base.isNotBlank() && koConfig.user.isNotBlank() && koConfig.pass.isNotBlank()) {
            val auth = verifyKoSyncServer(base, koConfig.user, koConfig.pass)
            if (!auth.first) {
                serverNote = auth.second
            } else {
                val authKey = TsvSyncCodec.md5Hex(koConfig.pass)
                for (book in allBooks) {
                    val docHash = resolveKoSyncHash(
                        book = book,
                        matchByFilename = koConfig.matchByFilename,
                        transport = if (deviceOk) transport else null,
                        cachedKoHashes = cachedKoHashes,
                        onSaveHash = onSaveHash
                    )
                    if (docHash.isBlank()) continue

                    val remote = pullSingleKoSyncProgress(base, koConfig.user.trim(), authKey, docHash)
                    val remotePct = ((remote?.first ?: 0f) * 100f).roundToInt().coerceIn(0, 100)
                    val remoteTs = remote?.second ?: 0L

                    when {
                        remote != null && ((remotePct > book.progressPct && remoteTs >= book.updatedTs - 60) ||
                            (remoteTs > book.updatedTs + 5 && remotePct != book.progressPct)) -> {
                            val mergedTs = maxOf(remoteTs, book.updatedTs)
                            bookDao.upsert(
                                book.copy(
                                    progressPct = remotePct,
                                    finished = remotePct >= 100,
                                    updatedTs = mergedTs,
                                    syncedToServer = true
                                )
                            )
                            if (deviceOk) {
                                transport?.pushBookProgress(book.relPath, remotePct, 0, 0, mergedTs)
                            }
                            pulled++
                        }
                        book.progressPct > 0 && (remote == null || book.progressPct > remotePct || book.updatedTs > remoteTs + 5) -> {
                            if (pushSingleKoSyncProgress(base, koConfig.user.trim(), authKey, docHash, book.progressPct)) {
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
            serverPulled = pulled,
            serverPushed = pushed,
            clippingsCount = clipsTotal,
            serverNote = serverNote
        )
    }

    private suspend fun resolveKoSyncHash(
        book: BookEntity,
        matchByFilename: Boolean,
        transport: DeviceTransport?,
        cachedKoHashes: MutableMap<String, String>,
        onSaveHash: (String, String) -> Unit
    ): String {
        if (matchByFilename) {
            return TsvSyncCodec.md5Hex(book.fileName)
        }
        cachedKoHashes[book.relPath]?.takeIf { it.isNotBlank() }?.let { return it }
        val remoteHashes = transport?.fetchBookKoSyncHashes(book.relPath)
        val partial = remoteHashes?.first.orEmpty()
        if (partial.isNotBlank()) {
            cachedKoHashes[book.relPath] = partial
            onSaveHash(book.relPath, partial)
            return partial
        }
        return TsvSyncCodec.md5Hex(book.fileName)
    }

    private fun pullSingleKoSyncProgress(
        baseUrl: String,
        user: String,
        authKey: String,
        docHash: String
    ): Pair<Float, Long>? = runCatching {
        val req = Request.Builder()
            .url("$baseUrl/syncs/progress/$docHash")
            .header("Accept", "application/vnd.koreader.v1+json")
            .header("x-auth-user", user)
            .header("x-auth-key", authKey)
            .get()
            .build()
        koHttp.newCall(req).execute().use { resp ->
            if (!resp.isSuccessful) return@use null
            val body = resp.body?.string().orEmpty()
            val obj = json.parseToJsonElement(body).jsonObject
            val pct = obj["percentage"]?.jsonPrimitive?.floatOrNull ?: return@use null
            val ts = obj["timestamp"]?.jsonPrimitive?.longOrNull ?: 0L
            pct to ts
        }
    }.getOrNull()

    private fun pushSingleKoSyncProgress(
        baseUrl: String,
        user: String,
        authKey: String,
        docHash: String,
        pct: Int
    ): Boolean = runCatching {
        val frac = (pct.coerceIn(0, 100) / 100.0)
        val body = """{"document":"$docHash","progress":"${pct}%","percentage":$frac,"device":"avocado-companion","device_id":"android-companion"}"""
        val req = Request.Builder()
            .url("$baseUrl/syncs/progress")
            .header("Accept", "application/vnd.koreader.v1+json")
            .header("x-auth-user", user)
            .header("x-auth-key", authKey)
            .put(body.toRequestBody("application/json".toMediaType()))
            .build()
        koHttp.newCall(req).execute().use { it.isSuccessful }
    }.getOrDefault(false)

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

    suspend fun deleteCategory(name: String, transport: DeviceTransport? = null) =
        withContext(Dispatchers.IO) {
            if (name.equals("Uncategorized", ignoreCase = true)) return@withContext
            val allBooks = bookDao.getAll()
            val reassigned = allBooks.filter { it.category.equals(name, ignoreCase = true) }
                .map { it.copy(category = "Uncategorized") }
            if (reassigned.isNotEmpty()) bookDao.upsertAll(reassigned)
            categoryDao.delete(name)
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
            val webBytes = runCatching {
                koHttp.newCall(Request.Builder().url(fallbackCoverUrl).build()).execute().use { r ->
                    if (r.isSuccessful) r.body?.bytes()?.takeIf { it.size > 64 } else null
                }
            }.getOrNull()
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
        clippingId: Long,
        bookRelPath: String,
        highlightIdx: Int,
        transport: DeviceTransport?
    ): Boolean = withContext(Dispatchers.IO) {
        clippingDao.deleteById(clippingId)
        if (transport != null && transport.ping() != null) {
            transport.deleteClipping(bookRelPath, highlightIdx)
        } else true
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
        val base = normalizeServerUrl(kosyncUrl)
        if (base.isNotBlank() && kosyncUser.isNotBlank() && kosyncPass.isNotBlank() && docHash.isNotBlank()) {
            pushSingleKoSyncProgress(base, kosyncUser.trim(), TsvSyncCodec.md5Hex(kosyncPass), docHash, 0)
        }
        ok
    }
}
