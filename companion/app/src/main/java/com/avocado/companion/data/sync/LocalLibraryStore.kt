package com.avocado.companion.data.sync

import android.content.Context
import android.net.Uri
import android.provider.DocumentsContract
import androidx.documentfile.provider.DocumentFile
import com.avocado.companion.data.local.BookDao
import com.avocado.companion.data.local.BookEntity
import com.avocado.companion.data.local.CategoryDao
import com.avocado.companion.data.local.CategoryEntity
import com.avocado.companion.engine.EpubOpfHelper
import com.avocado.companion.engine.EpubOptimizationOptions
import com.avocado.companion.engine.EpubOptimizer
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.currentCoroutineContext
import kotlinx.coroutines.ensureActive
import kotlinx.coroutines.withContext
import org.json.JSONObject
import java.io.File

data class LocalScanResult(
    val discoveredCount: Int,
    val totalFiles: Int,
    val folderLabel: String
)

/**
 * Manages the user-chosen shared library folder via Android SAF:
 *  - Books stored cleanly under <UserFolder>/<Category>/<Title - Author>.<ext>
 *  - Metadata, catalog index & cover cache stored separately in <UserFolder>/Metadata/
 *  - Auto-discovers any newly added EPUB/TXT files dropped into <UserFolder>
 */
class LocalLibraryStore(
    private val context: Context,
    private val treeUriProvider: () -> Uri?,
    private val coverCacheDir: File,
    private val tempDir: File,
    private val localCacheDir: File? = null
) {
    companion object {
        const val METADATA_DIR_NAME = "Metadata"
        private const val COVERS_DIR_NAME = "covers"
        private const val CATALOG_FILE_NAME = "catalog.tsv"

        private val ILLEGAL_FS_CHARS = Regex("""[\\/:*?"<>|\u0000-\u001F]""")

        fun sanitizeName(raw: String): String =
            raw.replace(ILLEGAL_FS_CHARS, " ").replace(Regex("\\s+"), " ").trim().take(90)

        /**
         * Formats book path in the user folder:
         * <Category>/<Title> - <Author>.<ext> (or <Title>.<ext> if author unknown)
         */
        fun formatStructuredSubpath(
            category: String,
            title: String,
            author: String,
            fallbackFileName: String
        ): Pair<String, String> {
            val ext = fallbackFileName.substringAfterLast('.', "epub").lowercase().ifBlank { "epub" }
            val cleanTitle = sanitizeName(title).ifBlank {
                sanitizeName(fallbackFileName.substringBeforeLast('.')).ifBlank { "Book" }
            }
            val cleanAuthor = sanitizeName(author).takeIf {
                it.isNotBlank() && !it.equals("Unknown Author", ignoreCase = true) && !it.equals("Unknown", ignoreCase = true)
            }
            val cleanCat = sanitizeName(category.ifBlank { "Uncategorized" }).ifBlank { "Uncategorized" }
            val fileName = if (cleanAuthor != null) "$cleanTitle - $cleanAuthor.$ext" else "$cleanTitle.$ext"
            return cleanCat to fileName
        }
    }

    private fun rootDoc(): DocumentFile? {
        val uri = treeUriProvider() ?: return null
        return runCatching { DocumentFile.fromTreeUri(context, uri) }.getOrNull()?.takeIf { it.exists() && it.isDirectory }
    }

    fun folderDisplayName(): String {
        val uri = treeUriProvider() ?: return ""
        return runCatching {
            DocumentFile.fromTreeUri(context, uri)?.name
                ?: DocumentsContract.getTreeDocumentId(uri).substringAfterLast(':').substringAfterLast('/').ifBlank { "Selected Folder" }
        }.getOrDefault("Selected Folder")
    }

    private fun ensureDir(parent: DocumentFile, name: String): DocumentFile? {
        parent.findFile(name)?.takeIf { it.isDirectory }?.let { return it }
        return runCatching { parent.createDirectory(name) }.getOrNull()
    }

    private fun ensureMetadataDirs(root: DocumentFile): Pair<DocumentFile, DocumentFile>? {
        val meta = ensureDir(root, METADATA_DIR_NAME) ?: return null
        if (meta.findFile(".nomedia") == null) {
            runCatching { meta.createFile("application/octet-stream", ".nomedia")?.let { context.contentResolver.openOutputStream(it.uri)?.close() } }
        }
        val covers = ensureDir(meta, COVERS_DIR_NAME) ?: return null
        return meta to covers
    }

    private fun readText(doc: DocumentFile?): String? {
        if (doc == null || !doc.isFile) return null
        return runCatching { context.contentResolver.openInputStream(doc.uri)?.bufferedReader()?.use { it.readText() } }.getOrNull()
    }

    private fun writeBytes(dir: DocumentFile, name: String, mime: String, bytes: ByteArray): Boolean = runCatching {
        dir.findFile(name)?.delete()
        val f = dir.createFile(mime, name) ?: return@runCatching false
        context.contentResolver.openOutputStream(f.uri)?.use { it.write(bytes) } ?: return@runCatching false
        true
    }.getOrDefault(false)

    private fun writeFileStream(dir: DocumentFile, name: String, mime: String, srcFile: File): DocumentFile? = runCatching {
        dir.findFile(name)?.delete()
        val dst = dir.createFile(mime, name) ?: return@runCatching null
        val ok = srcFile.inputStream().use { inp ->
            context.contentResolver.openOutputStream(dst.uri)?.use { out -> inp.copyTo(out); true } ?: false
        }
        if (ok) dst else { dst.delete(); null }
    }.getOrNull()

    private fun readCatalog(metaDir: DocumentFile): MutableMap<String, CatalogEntry> {
        val map = linkedMapOf<String, CatalogEntry>()
        val txt = readText(metaDir.findFile(CATALOG_FILE_NAME)) ?: return map
        for (line in txt.lineSequence()) {
            val cols = line.split('\t')
            if (cols.size < 5) continue
            map[cols[0]] = CatalogEntry(
                docRelPath = cols[0],
                size = cols[1].toLongOrNull() ?: 0L,
                mtime = cols[2].toLongOrNull() ?: 0L,
                bookRelPath = cols[3],
                bookHash = cols[4]
            )
        }
        return map
    }

    private fun writeCatalog(metaDir: DocumentFile, entries: Map<String, CatalogEntry>) {
        val body = buildString {
            entries.values.sortedBy { it.docRelPath }.forEach { e ->
                append(e.docRelPath).append('\t')
                    .append(e.size).append('\t')
                    .append(e.mtime).append('\t')
                    .append(e.bookRelPath).append('\t')
                    .append(e.bookHash).append('\n')
            }
        }
        writeBytes(metaDir, CATALOG_FILE_NAME, "text/tab-separated-values", body.toByteArray(Charsets.UTF_8))
    }

    data class CatalogEntry(
        val docRelPath: String,
        val size: Long,
        val mtime: Long,
        val bookRelPath: String,
        val bookHash: String
    )

    private fun findDocByRel(root: DocumentFile, rel: String): DocumentFile? {
        var cur: DocumentFile = root
        for (seg in rel.replace('\\', '/').trim('/').split('/').filter { it.isNotEmpty() }) {
            cur = cur.findFile(seg) ?: return null
        }
        return cur
    }

    /** Reads indexed relPaths & hashes once so batch sync avoids O(N²) SAF catalog lookups. */
    suspend fun loadCatalogKeys(): Pair<Set<String>, Set<String>> = withContext(Dispatchers.IO) {
        val root = rootDoc() ?: return@withContext emptySet<String>() to emptySet()
        val metaDir = root.findFile(METADATA_DIR_NAME) ?: return@withContext emptySet<String>() to emptySet()
        val cat = readCatalog(metaDir)
        val rels = HashSet<String>(cat.size * 2)
        val hashes = HashSet<String>(cat.size * 2)
        cat.values.forEach {
            if (it.bookRelPath.isNotBlank()) rels += it.bookRelPath
            if (it.docRelPath.isNotBlank()) rels += it.docRelPath
            if (it.bookHash.isNotBlank()) hashes += it.bookHash
        }
        rels to hashes
    }

    suspend fun flushCatalogEntries(updates: Map<String, CatalogEntry>) = withContext(Dispatchers.IO) {
        if (updates.isEmpty()) return@withContext
        val root = rootDoc() ?: return@withContext
        val (metaDir, _) = ensureMetadataDirs(root) ?: return@withContext
        val catalog = readCatalog(metaDir)
        catalog.putAll(updates)
        writeCatalog(metaDir, catalog)
    }

    suspend fun hasBook(book: BookEntity): Boolean = withContext(Dispatchers.IO) {
        val root = rootDoc() ?: return@withContext false
        val metaDir = root.findFile(METADATA_DIR_NAME)
        if (metaDir != null) {
            val cat = readCatalog(metaDir)
            val hit = cat.values.firstOrNull {
                it.bookRelPath == book.relPath || (book.bookHash.isNotBlank() && it.bookHash == book.bookHash)
            }
            if (hit != null && findDocByRel(root, hit.docRelPath)?.exists() == true) return@withContext true
        }
        val (catDir, formattedName) = formatStructuredSubpath(book.category, book.title, book.author, book.fileName)
        findDocByRel(root, "$catDir/$formattedName")?.exists() == true ||
            findDocByRel(root, book.relPath)?.exists() == true
    }

    suspend fun copyBookOut(book: BookEntity, destFile: File): Boolean = withContext(Dispatchers.IO) {
        val root = rootDoc() ?: return@withContext false
        val metaDir = root.findFile(METADATA_DIR_NAME)
        var doc: DocumentFile? = null
        if (metaDir != null) {
            val hit = readCatalog(metaDir).values.firstOrNull {
                it.bookRelPath == book.relPath || (book.bookHash.isNotBlank() && it.bookHash == book.bookHash)
            }
            if (hit != null) doc = findDocByRel(root, hit.docRelPath)
        }
        if (doc == null) {
            val (catDir, formattedName) = formatStructuredSubpath(book.category, book.title, book.author, book.fileName)
            doc = findDocByRel(root, "$catDir/$formattedName") ?: findDocByRel(root, book.relPath)
        }
        val src = doc ?: return@withContext false
        runCatching {
            destFile.parentFile?.mkdirs()
            val inp = context.contentResolver.openInputStream(src.uri) ?: return@runCatching false
            inp.use { s -> destFile.outputStream().use { o -> s.copyTo(o) } }
            destFile.exists() && destFile.length() > 16L
        }.getOrDefault(false)
    }

    suspend fun saveBookAndMetadata(
        book: BookEntity,
        sourceFile: File,
        coverFile: File? = null,
        deferredCatalog: MutableMap<String, CatalogEntry>? = null
    ): Boolean = withContext(Dispatchers.IO) {
        val root = rootDoc() ?: return@withContext false
        if (!sourceFile.exists() || sourceFile.length() <= 16L) return@withContext false
        val (metaDir, coversDir) = ensureMetadataDirs(root) ?: return@withContext false
        val (catDir, formattedName) = formatStructuredSubpath(book.category, book.title, book.author, book.fileName)
        val targetFolder = ensureDir(root, catDir) ?: return@withContext false
        val docRel = "$catDir/$formattedName"
        val mime = if (formattedName.endsWith(".txt", true)) "text/plain" else "application/epub+zip"
        val written = writeFileStream(targetFolder, formattedName, mime, sourceFile) ?: return@withContext false

        val hash = book.bookHash.ifBlank { TsvSyncCodec.fnv1a64FilenameHex(book.relPath) }
        if (coverFile != null && coverFile.exists() && coverFile.length() > 64L) {
            writeFileStream(coversDir, "$hash.jpg", "image/jpeg", coverFile)
        }

        val entry = CatalogEntry(
            docRelPath = docRel,
            size = written.length(),
            mtime = written.lastModified(),
            bookRelPath = book.relPath,
            bookHash = hash
        )
        if (deferredCatalog != null) {
            deferredCatalog[docRel] = entry
        } else {
            val catalog = readCatalog(metaDir)
            catalog[docRel] = entry
            writeCatalog(metaDir, catalog)
        }
        true
    }

    suspend fun saveMetadataSnapshot(book: BookEntity, coverFile: File? = null): Unit = withContext(Dispatchers.IO) {
        if (coverFile == null || !coverFile.exists() || coverFile.length() <= 64L) return@withContext
        val root = rootDoc() ?: return@withContext
        val (_, coversDir) = ensureMetadataDirs(root) ?: return@withContext
        val hash = book.bookHash.ifBlank { TsvSyncCodec.fnv1a64FilenameHex(book.relPath) }
        if (coversDir.findFile("$hash.jpg") == null) {
            writeFileStream(coversDir, "$hash.jpg", "image/jpeg", coverFile)
        }
    }

    suspend fun scanAndDiscover(
        bookDao: BookDao,
        categoryDao: CategoryDao,
        onProgress: ((done: Int, total: Int, label: String, etaSec: Int?) -> Unit)? = null,
        onSaveKoHash: ((String, String) -> Unit)? = null
    ): LocalScanResult = withContext(Dispatchers.IO) {
        val root = rootDoc() ?: return@withContext LocalScanResult(0, 0, "")
        val (metaDir, coversDir) = ensureMetadataDirs(root)
            ?: return@withContext LocalScanResult(0, 0, folderDisplayName())

        val catalog = readCatalog(metaDir)
        val existingBooks = bookDao.getAll()
        val byRel = existingBooks.associateBy { it.relPath }
        val byHash = existingBooks.filter { it.bookHash.isNotBlank() }.associateBy { it.bookHash }
        val byFormatted = HashMap<String, BookEntity>(existingBooks.size * 2 + 1)
        val byRootFile = HashMap<String, BookEntity>()
        val bySizeTitle = HashMap<Pair<Long, String>, BookEntity>()
        for (it in existingBooks) {
            val (bCat, bFmt) = formatStructuredSubpath(it.category, it.title, it.author, it.fileName)
            byFormatted["$bCat/$bFmt".lowercase()] = it
            if (it.relPath.equals(it.fileName, ignoreCase = true)) {
                byRootFile[it.fileName.lowercase()] = it
            }
            if (it.sizeBytes > 0L && it.title.isNotBlank()) {
                bySizeTitle[it.sizeBytes to it.title.lowercase()] = it
            }
        }

        val discoveredFiles = mutableListOf<Triple<DocumentFile, String, String>>() // doc, relDocPath, topFolderCat
        fun walk(dir: DocumentFile, relPrefix: String, topCat: String) {
            for (child in dir.listFiles()) {
                val nm = child.name ?: continue
                if (nm.startsWith(".") || (relPrefix.isEmpty() && nm.equals(METADATA_DIR_NAME, ignoreCase = true))) continue
                val rel = if (relPrefix.isEmpty()) nm else "$relPrefix/$nm"
                if (child.isDirectory) {
                    val cat = if (topCat.isEmpty()) nm else topCat
                    walk(child, rel, cat)
                } else if (nm.endsWith(".epub", true) || nm.endsWith(".txt", true)) {
                    discoveredFiles += Triple(child, rel, topCat)
                }
            }
        }
        walk(root, "", "")

        var discoveredCount = 0
        val nextCatalog = linkedMapOf<String, CatalogEntry>()
        val pendingBooks = mutableListOf<BookEntity>()
        val existingCatNames = categoryDao.getAll().mapTo(HashSet()) { it.name.lowercase() }
        val newCategories = linkedMapOf<String, CategoryEntity>()
        val existingCoverFiles = coversDir.listFiles().mapNotNullTo(HashSet()) { it.name }

        val totalFiles = discoveredFiles.size
        val scanStartedMs = System.currentTimeMillis()
        var processedFiles = 0

        for ((doc, docRel, topCat) in discoveredFiles) {
            currentCoroutineContext().ensureActive()
            processedFiles++
            val size = doc.length()
            val mtime = doc.lastModified()
            val isEpub = (doc.name ?: "").endsWith(".epub", true)
            val prevCat = catalog[docRel]
            val prevBook = prevCat?.bookRelPath?.let { byRel[it] }
            val missingCover = isEpub && prevBook != null && (
                prevBook.localCoverPath.isBlank() ||
                    !File(prevBook.localCoverPath).exists() ||
                    !existingCoverFiles.contains("${prevCat.bookHash}.jpg")
                )
            val cachedExistingFile = prevBook?.localFilePath?.takeIf { it.isNotBlank() }?.let { File(it) }?.takeIf { it.exists() && it.length() > 16L }
            val needsAutoOpt = isEpub && (prevBook == null || !prevBook.onDevice) &&
                (cachedExistingFile == null || EpubOptimizer.needsReaderOptimization(cachedExistingFile))

            if (prevCat != null && prevCat.size == size && prevCat.mtime == mtime && prevBook != null && !missingCover && !needsAutoOpt) {
                nextCatalog[docRel] = prevCat
                continue
            }

            // Copy briefly to tempDir only if we don't already have the cached local copy on disk
            val fileName = doc.name ?: "book.epub"
            val elapsedMs = (System.currentTimeMillis() - scanStartedMs).coerceAtLeast(1L)
            val etaSec = if (processedFiles >= 2 && totalFiles > processedFiles) {
                ((elapsedMs / processedFiles.toDouble()) * (totalFiles - processedFiles) / 1000.0).toInt().coerceAtLeast(1)
            } else null
            onProgress?.invoke(processedFiles, totalFiles, "Optimizing & scanning: $fileName", etaSec)

            var tmpFile: File? = null
            var tmpOptFile: File? = null
            var probeSource: File
            if (cachedExistingFile != null) {
                probeSource = cachedExistingFile
            } else {
                if (!tempDir.exists()) tempDir.mkdirs()
                val dstTmp = File(tempDir, "scan_${System.currentTimeMillis()}_$fileName")
                val copied = runCatching {
                    val inp = context.contentResolver.openInputStream(doc.uri) ?: return@runCatching false
                    inp.use { s -> dstTmp.outputStream().use { o -> s.copyTo(o) } }
                    dstTmp.exists() && dstTmp.length() > 16L
                }.getOrDefault(false)
                if (!copied) {
                    dstTmp.delete()
                    continue
                }
                tmpFile = dstTmp
                probeSource = dstTmp
            }

            try {
                var effectiveSize = size
                var effectiveMtime = mtime
                // Auto-optimize newly dropped / offline EPUBs for smooth ESP32-S31 reading while preserving full color
                if (isEpub && (prevBook == null || !prevBook.onDevice) && EpubOptimizer.needsReaderOptimization(probeSource)) {
                    if (!tempDir.exists()) tempDir.mkdirs()
                    val optOut = File(tempDir, "opt_${System.currentTimeMillis()}_$fileName")
                    tmpOptFile = optOut
                    val optRes = runCatching {
                        EpubOptimizer.optimizeEpub(
                            inputFile = probeSource,
                            outputFile = optOut,
                            opts = EpubOptimizationOptions(
                                downscaleImagesForEink = true,
                                grayscaleImages = false,
                                stripEmbeddedFonts = true,
                                overrideSeries = topCat.takeIf { it.isNotBlank() && !it.equals("Uncategorized", true) }
                            )
                        )
                    }.getOrNull()
                    if (optRes != null && optOut.exists() && optOut.length() > 16L &&
                        (optOut.length() < probeSource.length() || optRes.fontsStripped > 0 || optRes.imagesOptimized > 0)
                    ) {
                        val wroteSaf = runCatching {
                            context.contentResolver.openOutputStream(doc.uri, "wt")?.use { out ->
                                optOut.inputStream().use { inp -> inp.copyTo(out) }
                                true
                            } ?: false
                        }.getOrDefault(false)
                        val updatedSafDoc = if (wroteSaf) {
                            doc
                        } else {
                            val parentRel = docRel.substringBeforeLast('/', "")
                            val parentDir = if (parentRel == docRel || parentRel.isBlank()) root else findDocByRel(root, parentRel)
                            if (parentDir != null) writeFileStream(parentDir, fileName, "application/epub+zip", optOut) else null
                        }
                        if (updatedSafDoc != null) {
                            effectiveSize = optOut.length()
                            effectiveMtime = updatedSafDoc.lastModified().takeIf { it > 0L } ?: System.currentTimeMillis()
                            if (cachedExistingFile != null) {
                                runCatching { optOut.copyTo(cachedExistingFile, overwrite = true) }
                                probeSource = cachedExistingFile
                            } else {
                                tmpFile?.delete()
                                tmpFile = optOut
                                tmpOptFile = null
                                probeSource = optOut
                            }
                        }
                    }
                }

                val probe = if (isEpub) EpubOptimizer.probeMetaAndCover(probeSource) else null
                val title = probe?.title?.takeIf { it.isNotBlank() } ?: fileName.substringBeforeLast('.')
                val author = probe?.author?.takeIf { it.isNotBlank() } ?: "Unknown Author"
                val inferredCategory = EpubOpfHelper.inferCategory(
                    explicitCategory = topCat,
                    genresCsv = probe?.genres.orEmpty(),
                    series = probe?.series.orEmpty()
                )
                val hash = TsvSyncCodec.fnv1a64FilenameHex(docRel)

                val matchedExisting = prevBook
                    ?: byRel[docRel]
                    ?: byHash[hash]
                    ?: byFormatted[docRel.lowercase()]
                    ?: (if (topCat.isBlank()) byRootFile[fileName.lowercase()] else null)
                    ?: bySizeTitle[effectiveSize to title.lowercase()]

                val relPath = matchedExisting?.relPath ?: docRel
                var localFilePath = matchedExisting?.localFilePath.orEmpty()
                if ((localFilePath.isBlank() || !File(localFilePath).exists()) && localCacheDir != null && tmpFile != null) {
                    val safeRel = relPath.replace('\\', '/').trimStart('/').replace("..", "_")
                    val cacheTarget = File(localCacheDir, safeRel)
                    cacheTarget.parentFile?.mkdirs()
                    if (tmpFile.renameTo(cacheTarget) || runCatching { tmpFile.copyTo(cacheTarget, overwrite = true); true }.getOrDefault(false)) {
                        localFilePath = cacheTarget.absolutePath
                    }
                }
                val partialSource = localFilePath.takeIf { it.isNotBlank() }?.let { File(it) }?.takeIf { it.exists() } ?: probeSource
                val partialMd5 = TsvSyncCodec.koreaderPartialMd5(partialSource)
                if (partialMd5.isNotBlank()) onSaveKoHash?.invoke(relPath, partialMd5)

                var localCover = matchedExisting?.localCoverPath.orEmpty()
                val coverBytes = probe?.coverBytes
                if (coverBytes != null && coverBytes.size > 64) {
                    if (!coverCacheDir.exists()) coverCacheDir.mkdirs()
                    val key = TsvSyncCodec.md5Hex(relPath)
                    val coverFile = File(coverCacheDir, "$key.img")
                    coverFile.writeBytes(coverBytes)
                    localCover = coverFile.absolutePath
                    writeBytes(coversDir, "$hash.jpg", "image/jpeg", coverBytes)
                    existingCoverFiles += "$hash.jpg"
                }

                val finalBook = if (matchedExisting != null) {
                    val nextCat = EpubOpfHelper.inferCategory(
                        explicitCategory = if (matchedExisting.category != "Uncategorized") matchedExisting.category else inferredCategory,
                        genresCsv = matchedExisting.genresCsv.ifBlank { probe?.genres.orEmpty() },
                        series = matchedExisting.series.ifBlank { probe?.series.orEmpty() }
                    )
                    matchedExisting.copy(
                        title = matchedExisting.title.ifBlank { title },
                        author = if (matchedExisting.author == "Unknown Author" || matchedExisting.author.isBlank()) author else matchedExisting.author,
                        series = matchedExisting.series.ifBlank { probe?.series.orEmpty() },
                        genresCsv = matchedExisting.genresCsv.ifBlank { probe?.genres.orEmpty() },
                        category = nextCat,
                        localCoverPath = localCover.ifBlank { matchedExisting.localCoverPath },
                        localFilePath = localFilePath.ifBlank { matchedExisting.localFilePath },
                        sizeBytes = if (effectiveSize > 0) effectiveSize else matchedExisting.sizeBytes,
                        bookHash = matchedExisting.bookHash.ifBlank { hash }
                    )
                } else {
                    discoveredCount++
                    BookEntity(
                        relPath = relPath,
                        fileName = fileName,
                        title = title,
                        author = author,
                        category = inferredCategory,
                        series = probe?.series.orEmpty(),
                        genresCsv = probe?.genres.orEmpty(),
                        sizeBytes = effectiveSize,
                        bookHash = hash,
                        onDevice = false,
                        localCoverPath = localCover,
                        localFilePath = localFilePath,
                        pendingUploadToDevice = true,
                        updatedTs = (effectiveMtime / 1000L).takeIf { it > 0L } ?: (System.currentTimeMillis() / 1000L)
                    )
                }
                pendingBooks += finalBook
                if (finalBook.category.isNotBlank() && existingCatNames.add(finalBook.category.lowercase())) {
                    newCategories[finalBook.category] = CategoryEntity(name = finalBook.category)
                }
                nextCatalog[docRel] = CatalogEntry(
                    docRelPath = docRel,
                    size = effectiveSize,
                    mtime = effectiveMtime,
                    bookRelPath = finalBook.relPath,
                    bookHash = finalBook.bookHash
                )
            } finally {
                tmpFile?.delete()
                tmpOptFile?.delete()
            }
        }

        // Also ensure every category currently assigned to any book in the app exists in CategoryEntity
        for (b in existingBooks) {
            val cat = b.category.trim()
            if (cat.isNotBlank() && existingCatNames.add(cat.lowercase())) {
                newCategories[cat] = CategoryEntity(name = cat)
            }
        }

        if (pendingBooks.isNotEmpty()) bookDao.upsertAll(pendingBooks)
        if (newCategories.isNotEmpty()) categoryDao.upsertAll(newCategories.values.toList())
        writeCatalog(metaDir, nextCatalog)
        LocalScanResult(discoveredCount, discoveredFiles.size, folderDisplayName())
    }
}
