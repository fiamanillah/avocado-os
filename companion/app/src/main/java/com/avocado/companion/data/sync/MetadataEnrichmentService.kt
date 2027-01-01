package com.avocado.companion.data.sync

import com.avocado.companion.data.local.BookDao
import com.avocado.companion.data.local.BookEntity
import com.avocado.companion.data.remote.MetadataClient
import com.avocado.companion.data.remote.PublicBookMetadata
import java.io.File

/**
 * Handles reader-first cover caching and metadata enrichment with online fallback.
 */
internal class MetadataEnrichmentService(
    private val bookDao: BookDao,
    private val coverCacheDir: File?,
    private val metadataClient: MetadataClient,
    private val koSyncClient: KoSyncClient
) {
    suspend fun cacheBookCoverOnly(
        relPath: String,
        transport: DeviceTransport?
    ): BookEntity? {
        val book = bookDao.getByRelPath(relPath) ?: return null
        if (book.localCoverPath.isNotBlank() && File(book.localCoverPath).let { it.exists() && it.length() > 64L }) {
            return book
        }
        val tr = transport ?: return book
        val dir = coverCacheDir ?: return book
        if (!dir.exists()) dir.mkdirs()
        val key = TsvSyncCodec.md5Hex(relPath)
        val outFile = File(dir, "$key.img")
        if (outFile.exists() && outFile.length() > 64L) {
            val updated = book.copy(localCoverPath = outFile.absolutePath)
            bookDao.upsert(updated)
            return updated
        }
        when (val cov = tr.fetchBookCoverOutcome(relPath)) {
            is CoverFetchOutcome.Bytes -> {
                writeCoverAtomic(outFile, cov.data)
                if (outFile.exists() && outFile.length() > 64L) {
                    val updated = book.copy(localCoverPath = outFile.absolutePath)
                    bookDao.upsert(updated)
                    return updated
                }
            }
            is CoverFetchOutcome.Missing -> {
                if (book.metadataFetchedAt == 0L) {
                    val marked = book.copy(metadataFetchedAt = System.currentTimeMillis())
                    bookDao.upsert(marked)
                    return marked
                }
            }
            is CoverFetchOutcome.Error -> Unit
        }
        return book
    }

    suspend fun enrichMetadata(
        relPath: String,
        transport: DeviceTransport? = null,
        allowOnlineFallback: Boolean = true,
        preferReaderCoverRefresh: Boolean = false,
        existingBook: BookEntity? = null,
        deferDevicePush: MutableList<Pair<String, DeviceBookMeta>>? = null
    ): BookEntity? {
        val book = existingBook ?: bookDao.getByRelPath(relPath) ?: return null
        var dev: DeviceBookMeta? = null
        var localCover = book.localCoverPath
        val hasValidCover = localCover.isNotBlank() && File(localCover).let { it.exists() && it.length() > 64L }
        if (transport != null) {
            val needCover = preferReaderCoverRefresh || !hasValidCover
            if (needCover) {
                val (m, cBytes) = runCatching { transport.fetchBookMetadataAndCover(book.relPath) }.getOrDefault(null to null)
                dev = m
                if (cBytes != null && cBytes.size > 64 && coverCacheDir != null) {
                    val outFile = coverFileForRel(book.relPath)
                    if (outFile != null) {
                        writeCoverAtomic(outFile, cBytes)
                        if (outFile.exists() && outFile.length() > 64L) localCover = outFile.absolutePath
                    }
                }
            } else {
                dev = runCatching { transport.fetchBookMetadata(book.relPath) }.getOrNull()
            }
        }
        if (localCover.isBlank() || !File(localCover).let { it.exists() && it.length() > 64L }) {
            coverFileForRel(book.relPath)?.takeIf { it.exists() && it.length() > 64L }?.let {
                localCover = it.absolutePath
            }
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

        val missingAny = readerAuthor.isBlank() || rPages <= 0 || rIsbn.isBlank() ||
            rPublisher.isBlank() || rYear.isBlank() || rLang.isBlank() ||
            rGenres.isBlank() || rDesc.isBlank() || localCover.isBlank()

        val web = if (allowOnlineFallback && missingAny) {
            metadataClient.fetchMetadata(rTitle.ifBlank { book.title }, readerAuthor.ifBlank { book.author })
        } else null

        if (dev == null && web == null && localCover == book.localCoverPath) return book

        val merged = mergeReaderFirstMetadata(book, dev, web)
        val finalCoverUrl = merged.first.coverUrl

        if (localCover.isBlank() && finalCoverUrl.isNotBlank()) {
            val outFile = coverFileForRel(book.relPath)
            val webBytes = koSyncClient.downloadBytes(finalCoverUrl)
            if (outFile != null && webBytes != null) {
                writeCoverAtomic(outFile, webBytes)
                if (outFile.exists() && outFile.length() > 64L) localCover = outFile.absolutePath
            }
        }

        val updated = merged.first.copy(
            localCoverPath = localCover,
            metadataFetchedAt = System.currentTimeMillis()
        )
        bookDao.upsert(updated)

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
        return updated
    }

    suspend fun enrichAllBooks(
        transport: DeviceTransport?,
        onlyMissing: Boolean = true,
        allowOnlineFallback: Boolean = true,
        onProgress: (done: Int, total: Int) -> Unit = { _, _ -> }
    ): Int {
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
        if (total == 0) return 0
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
        return enrichedCount
    }

    private fun coverFileForRel(relPath: String): File? {
        val dir = coverCacheDir ?: return null
        if (!dir.exists()) dir.mkdirs()
        return File(dir, "${TsvSyncCodec.md5Hex(relPath)}.img")
    }

    private fun writeCoverAtomic(outFile: File, data: ByteArray) {
        runCatching {
            val tmp = File(outFile.parentFile, "${outFile.name}.tmp")
            tmp.writeBytes(data)
            if (!tmp.renameTo(outFile)) {
                tmp.copyTo(outFile, overwrite = true)
                tmp.delete()
            }
        }
    }

    companion object {
        fun mergeReaderFirstMetadata(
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
}
