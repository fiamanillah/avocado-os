package com.avocado.companion.data.sync

import com.avocado.companion.data.local.BookDao
import com.avocado.companion.data.local.BookEntity
import com.avocado.companion.data.local.CompanionPrefs
import com.avocado.companion.engine.EpubReaderEngine
import java.io.File
import kotlin.math.abs
import kotlin.math.roundToInt

/**
 * Coordinates KOReader Sync (KoSync) credential verification, hash resolution,
 * and safe progress pull/push without clobbering e-reader chapter/page state.
 */
internal class KoSyncCoordinator(
    private val bookDao: BookDao,
    private val koSyncClient: KoSyncClient,
    private val prefs: CompanionPrefs? = null
) {
    fun verify(serverUrl: String, user: String, pass: String): Pair<Boolean, String> =
        koSyncClient.verify(serverUrl, user, pass)

    fun register(serverUrl: String, user: String, pass: String): Pair<Boolean, String> =
        koSyncClient.register(serverUrl, user, pass)

    suspend fun syncBooks(
        allBooks: List<BookEntity>,
        koConfig: KoSyncConfig,
        transport: DeviceTransport?,
        deviceOk: Boolean,
        cachedKoHashes: MutableMap<String, String>,
        onSaveHash: (String, String) -> Unit,
        companionDeviceId: String
    ): Triple<Int, Int, String?> {
        val base = koSyncClient.normalizeServerUrl(koConfig.serverUrl)
        if (base.isBlank() || koConfig.user.isBlank() || koConfig.pass.isBlank()) {
            return Triple(0, 0, null)
        }
        val auth = koSyncClient.verify(base, koConfig.user, koConfig.pass)
        if (!auth.first) {
            return Triple(0, 0, auth.second)
        }
        var pulled = 0
        var pushed = 0
        val authKey = TsvSyncCodec.md5Hex(koConfig.pass)
        for (book in allBooks) {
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

            val pctDelta = abs(remotePct - book.progressPct)
            val remoteIsMeaningfullyNewer = remote != null &&
                pctDelta >= 2 &&
                remoteTs > book.updatedTs + 60L

            when {
                remoteIsMeaningfullyNewer -> {
                    val mergedTs = maxOf(remoteTs, book.updatedTs)
                    val mappedPos = resolveMappedChapterAndFrac(book.localFilePath, remotePct)
                    val nextCh = mappedPos?.first ?: book.chapterIdx
                    val nextFrac = mappedPos?.second
                    prefs?.clearReaderPosition(book.relPath)
                    bookDao.upsert(
                        book.copy(
                            progressPct = remotePct,
                            chapterIdx = nextCh,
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
                            ch = nextCh,
                            pg = 0,
                            ts = mergedTs,
                            readingSeconds = book.readingSeconds,
                            finished = remotePct >= 100,
                            chapterFrac = nextFrac
                        )
                    }
                    pulled++
                }
                book.progressPct > 0 && pctDelta >= 1 &&
                    (remote == null || book.progressPct > remotePct || book.updatedTs > remoteTs + 60L) -> {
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
        return Triple(pulled, pushed, "KoSync: $pulled pulled, $pushed pushed")
    }

    private suspend fun resolveMappedChapterAndFrac(localFilePath: String, pct: Int): Pair<Int, Float>? {
        val f = localFilePath.takeIf { it.isNotBlank() }?.let(::File)?.takeIf { it.exists() } ?: return null
        return runCatching {
            val pb = EpubReaderEngine.loadBook(f)
            EpubReaderEngine.mapProgressPctToChapterAndFrac(pb.chapters, pct)
        }.getOrNull()
    }
}
