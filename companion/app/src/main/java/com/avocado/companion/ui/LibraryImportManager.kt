package com.avocado.companion.ui

import android.content.Context
import android.net.Uri
import com.avocado.companion.data.local.AppDatabase
import com.avocado.companion.data.local.BookEntity
import com.avocado.companion.data.local.CategoryEntity
import com.avocado.companion.data.local.CompanionPrefs
import com.avocado.companion.data.sync.DeviceTransport
import com.avocado.companion.data.sync.LocalLibraryStore
import com.avocado.companion.data.sync.TsvSyncCodec
import com.avocado.companion.engine.EpubOpfHelper
import com.avocado.companion.engine.EpubOptimizationOptions
import com.avocado.companion.engine.EpubOptimizer
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.withContext
import java.io.File

/**
 * Handles importing/optimizing new e-books onto phone storage and pushing to the e-reader.
 */
internal class LibraryImportManager(
    private val context: Context,
    private val db: AppDatabase,
    private val companionPrefs: CompanionPrefs,
    private val localLibraryStore: LocalLibraryStore,
    private val booksCacheDir: File,
    private val transportProvider: () -> DeviceTransport
) {
    suspend fun sendBookWithOptimization(
        uri: Uri,
        category: String,
        optimizeEpub: Boolean,
        stripFonts: Boolean,
        grayscale: Boolean,
        isConnected: Boolean,
        onBusy: (String?) -> Unit,
        onToast: (String) -> Unit
    ) {
        onBusy(if (optimizeEpub) "Preparing & optimizing e-book..." else "Importing e-book...")
        val rawName = DeviceMediaManager.queryDisplayName(context, uri) ?: "book_${System.currentTimeMillis()}.epub"
        val fileName = rawName.replace('\\', '/').substringAfterLast('/').replace("..", "_")
            .ifBlank { "book_${System.currentTimeMillis()}.epub" }
        val tmpIn = File(context.cacheDir, "in_${System.currentTimeMillis()}_$fileName")
        val tmpOut = File(context.cacheDir, "opt_${System.currentTimeMillis()}_$fileName")
        try {
            runCatching {
                withContext(Dispatchers.IO) {
                    context.contentResolver.openInputStream(uri)?.use { inp ->
                        tmpIn.outputStream().use { out -> inp.copyTo(out) }
                    } ?: error("Unable to read selected file")
                }

                val isEpub = fileName.endsWith(".epub", ignoreCase = true)
                var finalFile = tmpIn
                var title = fileName.substringBeforeLast('.')
                var author = "Unknown Author"
                var series = ""
                var genres = ""

                if (isEpub && optimizeEpub) {
                    val res = EpubOptimizer.optimizeEpub(
                        tmpIn, tmpOut,
                        EpubOptimizationOptions(
                            downscaleImagesForEink = true,
                            grayscaleImages = grayscale,
                            stripEmbeddedFonts = stripFonts,
                            overrideSeries = category.takeIf { it != "Uncategorized" }
                        )
                    )
                    finalFile = res.outputFile
                    title = res.probedTitle
                    author = res.probedAuthor
                    series = res.probedSeries
                    genres = res.probedGenres
                } else if (isEpub) {
                    EpubOptimizer.probeMetaAndCover(tmpIn)?.let { meta ->
                        if (meta.title.isNotBlank()) title = meta.title
                        if (meta.author.isNotBlank()) author = meta.author
                        if (meta.series.isNotBlank()) series = meta.series
                        if (meta.genres.isNotBlank()) genres = meta.genres
                    }
                }

                val finalCat = EpubOpfHelper.inferCategory(category, genres, series)
                val subdir = if (finalCat == "Uncategorized" || finalCat.isBlank()) "" else finalCat.replace('/', '_')
                val relPath = if (subdir.isBlank()) fileName else "$subdir/$fileName"
                val localDest = File(booksCacheDir, relPath.replace("..", "_"))
                withContext(Dispatchers.IO) {
                    localDest.parentFile?.mkdirs()
                    finalFile.copyTo(localDest, overwrite = true)
                }

                val partialMd5 = withContext(Dispatchers.IO) { TsvSyncCodec.koreaderPartialMd5(localDest) }
                if (partialMd5.isNotBlank()) companionPrefs.saveCachedKoHash(relPath, partialMd5)

                var onDevice = false
                var msg = "Saved locally (will auto-sync to e-reader when connected)"
                if (isConnected) {
                    onBusy("Syncing $fileName to e-reader...")
                    val tr = transportProvider()
                    val (ok, upMsg) = tr.uploadFile("books", subdir, fileName, localDest)
                    if (ok) {
                        onDevice = true
                        msg = "Sent & cached for reading: $upMsg"
                    } else {
                        msg = "Saved locally · upload queued ($upMsg)"
                    }
                }
                val hash = TsvSyncCodec.fnv1a64FilenameHex(relPath)
                val inserted = BookEntity(
                    relPath = relPath,
                    fileName = fileName,
                    title = title,
                    author = author,
                    category = finalCat,
                    series = series,
                    genresCsv = genres,
                    sizeBytes = localDest.length(),
                    bookHash = hash,
                    onDevice = onDevice,
                    localFilePath = localDest.absolutePath,
                    pendingUploadToDevice = !onDevice,
                    updatedTs = System.currentTimeMillis() / 1000L
                )
                db.bookDao().upsert(inserted)
                localLibraryStore.saveBookAndMetadata(inserted, localDest)
                if (finalCat.isNotBlank()) {
                    db.categoryDao().upsert(CategoryEntity(name = finalCat, isSeries = series.isNotBlank() && finalCat == series))
                }
                if (onDevice) {
                    transportProvider().pushCategories(db.bookDao().getAll())
                }
                onToast(msg)
            }.onFailure {
                onToast("Error: ${it.message}")
            }
        } finally {
            tmpIn.delete()
            tmpOut.delete()
            onBusy(null)
        }
    }
}
