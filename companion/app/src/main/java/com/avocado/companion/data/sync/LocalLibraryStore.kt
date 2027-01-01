package com.avocado.companion.data.sync

import android.content.Context
import android.net.Uri
import android.provider.DocumentsContract
import androidx.documentfile.provider.DocumentFile
import com.avocado.companion.data.local.BookDao
import com.avocado.companion.data.local.BookEntity
import com.avocado.companion.data.local.CategoryDao
import com.avocado.companion.data.local.CategoryEntity
import com.avocado.companion.data.local.ClippingDao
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
    val folderLabel: String,
    val updatedCount: Int = 0,
    val deduplicatedCount: Int = 0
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

    private val catalogLock = Any()
    @Volatile
    private var cachedCatalogTreeUri: String? = null
    @Volatile
    private var cachedCatalogMap: MutableMap<String, CatalogEntry>? = null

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
        val uriKey = treeUriProvider()?.toString()
        synchronized(catalogLock) {
            val cached = cachedCatalogMap
            if (cached != null && cachedCatalogTreeUri == uriKey) {
                return LinkedHashMap(cached)
            }
        }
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
        synchronized(catalogLock) {
            cachedCatalogTreeUri = uriKey
            cachedCatalogMap = LinkedHashMap(map)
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
        if (writeBytes(metaDir, CATALOG_FILE_NAME, "text/tab-separated-values", body.toByteArray(Charsets.UTF_8))) {
            synchronized(catalogLock) {
                cachedCatalogTreeUri = treeUriProvider()?.toString()
                cachedCatalogMap = LinkedHashMap(entries)
            }
        }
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

    suspend fun scanAndDiscover(
        bookDao: BookDao,
        categoryDao: CategoryDao,
        onProgress: ((done: Int, total: Int, label: String, etaSec: Int?) -> Unit)? = null,
        onSaveKoHash: ((String, String) -> Unit)? = null,
        clippingDao: ClippingDao? = null,
        onPendingDeviceDeletes: ((Set<String>) -> Unit)? = null
    ): LocalScanResult = withContext(Dispatchers.IO) {
        val root = rootDoc() ?: return@withContext LocalScanResult(0, 0, "")
        val (metaDir, coversDir) = ensureMetadataDirs(root)
            ?: return@withContext LocalScanResult(0, 0, folderDisplayName())

        val catalog = readCatalog(metaDir)
        val prevCatalogBookRels = catalog.values.mapTo(HashSet()) { it.bookRelPath }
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

        val treeUri = treeUriProvider()
        val discoveredFiles = mutableListOf<Triple<SafChild, String, String>>() // child, relDocPath, topFolderCat
        fun walk(dir: DocumentFile, relPrefix: String, topCat: String) {
            for (child in SafFastHelper.listChildrenFast(context, treeUri, dir)) {
                val nm = child.name
                if (nm.startsWith(".") || (relPrefix.isEmpty() && nm.equals(METADATA_DIR_NAME, ignoreCase = true))) continue
                val rel = if (relPrefix.isEmpty()) nm else "$relPrefix/$nm"
                if (child.isDir) {
                    val cat = if (topCat.isEmpty()) nm else topCat
                    val subDoc = child.doc ?: DocumentFile.fromTreeUri(context, child.uri)
                    if (subDoc != null) walk(subDoc, rel, cat)
                } else if (nm.endsWith(".epub", true) || nm.endsWith(".txt", true)) {
                    discoveredFiles += Triple(child, rel, topCat)
                }
            }
        }
        walk(root, "", "")

        var discoveredCount = 0
        var updatedCount = 0
        val nextCatalog = linkedMapOf<String, CatalogEntry>()
        val docByRel = HashMap<String, SafChild>(discoveredFiles.size * 2 + 1)
        val scannedInputs = mutableListOf<BookIdentity.ScannedBookInput>()
        val claimedExistingRels = HashSet<String>(existingBooks.size * 2 + 1)
        val explicitReplacements = mutableListOf<Pair<BookEntity, String>>()
        val existingCatNames = categoryDao.getAll().mapTo(HashSet()) { it.name.lowercase() }
        val newCategories = linkedMapOf<String, CategoryEntity>()
        val existingCoverFiles = SafFastHelper.listChildrenFast(context, treeUri, coversDir).mapTo(HashSet()) { it.name }

        val totalFiles = discoveredFiles.size
        val scanStartedMs = System.currentTimeMillis()
        var processedFiles = 0

        for ((doc, docRel, topCat) in discoveredFiles) {
            currentCoroutineContext().ensureActive()
            processedFiles++
            docByRel[docRel] = doc
            val size = doc.size
            val mtime = doc.lastModified
            val isEpub = doc.name.endsWith(".epub", true)
            val prevCat = catalog[docRel]
            val prevBook = prevCat?.bookRelPath?.let { byRel[it] }
            val fileChanged = prevCat == null || prevCat.size != size || prevCat.mtime != mtime
            val missingCover = isEpub && prevBook != null && (
                prevBook.localCoverPath.isBlank() ||
                    !File(prevBook.localCoverPath).exists() ||
                    !existingCoverFiles.contains("${prevCat.bookHash}.jpg")
                )
            // Never read stale cached bytes when the SAF source file itself changed on disk
            val cachedExistingFile = if (!fileChanged) {
                prevBook?.localFilePath?.takeIf { it.isNotBlank() }?.let { File(it) }?.takeIf { it.exists() && it.length() > 16L }
            } else null
            val needsAutoOpt = isEpub && (prevBook == null || !prevBook.onDevice || fileChanged) &&
                (cachedExistingFile == null || EpubOptimizer.needsReaderOptimization(cachedExistingFile))

            if (!fileChanged && prevBook != null && !missingCover && !needsAutoOpt) {
                nextCatalog[docRel] = prevCat
                scannedInputs += BookIdentity.ScannedBookInput(docRel, mtime, prevBook, dirty = false)
                claimedExistingRels += prevBook.relPath
                continue
            }

            // Copy briefly to tempDir whenever we don't already have an up-to-date cached copy on disk
            val fileName = doc.name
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
                // Auto-optimize newly dropped / updated offline EPUBs for smooth ESP32-S31 reading while preserving full color
                if (isEpub && (prevBook == null || !prevBook.onDevice || fileChanged) && EpubOptimizer.needsReaderOptimization(probeSource)) {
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
                            if (parentDir != null) {
                                writeFileStream(parentDir, fileName, "application/epub+zip", optOut)?.let { w ->
                                    SafChild(
                                        name = w.name ?: fileName,
                                        uri = w.uri,
                                        isDir = false,
                                        size = w.length(),
                                        lastModified = w.lastModified(),
                                        doc = w
                                    )
                                }
                            } else null
                        }
                        if (updatedSafDoc != null) {
                            docByRel[docRel] = updatedSafDoc
                            effectiveSize = optOut.length()
                            effectiveMtime = updatedSafDoc.lastModified.takeIf { it > 0L } ?: System.currentTimeMillis()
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

                val probeCandidate = BookEntity(
                    relPath = docRel,
                    fileName = fileName,
                    title = title,
                    author = author,
                    category = inferredCategory,
                    series = probe?.series.orEmpty(),
                    genresCsv = probe?.genres.orEmpty(),
                    sizeBytes = effectiveSize,
                    bookHash = hash
                )
                fun unclaimed(b: BookEntity?): BookEntity? =
                    b?.takeIf { it.relPath !in claimedExistingRels || it.relPath == prevBook?.relPath }

                val matchedExisting = prevBook
                    ?: unclaimed(byRel[docRel])
                    ?: unclaimed(byHash[hash])
                    ?: unclaimed(byFormatted[docRel.lowercase()])
                    ?: (if (topCat.isBlank()) unclaimed(byRootFile[fileName.lowercase()]) else null)
                    ?: unclaimed(bySizeTitle[effectiveSize to title.lowercase()])
                    ?: existingBooks.firstOrNull { it.relPath !in claimedExistingRels && BookIdentity.isSameBook(it, probeCandidate) }

                val relPath = when {
                    matchedExisting == null -> docRel
                    prevCat != null && prevCat.bookRelPath == matchedExisting.relPath -> matchedExisting.relPath
                    matchedExisting.relPath == docRel -> docRel
                    matchedExisting.onDevice &&
                        (matchedExisting.sizeBytes <= 0L || effectiveSize <= 0L || matchedExisting.sizeBytes == effectiveSize) &&
                        topCat.equals(matchedExisting.relPath.substringBefore('/', ""), ignoreCase = true) -> matchedExisting.relPath
                    else -> docRel
                }
                val relocatedFromOldPath = matchedExisting != null && relPath != matchedExisting.relPath
                if (matchedExisting != null && relPath != matchedExisting.relPath) {
                    explicitReplacements += matchedExisting to relPath
                }

                var localFilePath = matchedExisting?.localFilePath.orEmpty()
                val shouldRefreshCache = fileChanged || relocatedFromOldPath ||
                    localFilePath.isBlank() || !File(localFilePath).exists()
                if (shouldRefreshCache && localCacheDir != null && tmpFile != null) {
                    val safeRel = relPath.replace('\\', '/').trimStart('/').replace("..", "_")
                    val cacheTarget = File(localCacheDir, safeRel)
                    cacheTarget.parentFile?.mkdirs()
                    if (cacheTarget.exists()) cacheTarget.delete()
                    if (tmpFile.renameTo(cacheTarget) || runCatching { tmpFile.copyTo(cacheTarget, overwrite = true); true }.getOrDefault(false)) {
                        localFilePath = cacheTarget.absolutePath
                    }
                }
                val partialSource = localFilePath.takeIf { it.isNotBlank() }?.let { File(it) }?.takeIf { it.exists() } ?: probeSource
                val partialMd5 = TsvSyncCodec.koreaderPartialMd5(partialSource)
                if (partialMd5.isNotBlank()) onSaveKoHash?.invoke(relPath, partialMd5)

                var localCover = matchedExisting?.localCoverPath.orEmpty()
                val coverBytes = probe?.coverBytes
                val effectiveHash = if (relPath == docRel) hash else (matchedExisting?.bookHash?.ifBlank { hash } ?: hash)
                if (coverBytes != null && coverBytes.size > 64 &&
                    (fileChanged || relocatedFromOldPath || localCover.isBlank() || !File(localCover).exists())
                ) {
                    if (!coverCacheDir.exists()) coverCacheDir.mkdirs()
                    val key = TsvSyncCodec.md5Hex(relPath)
                    val coverFile = File(coverCacheDir, "$key.img")
                    coverFile.writeBytes(coverBytes)
                    localCover = coverFile.absolutePath
                    writeBytes(coversDir, "$effectiveHash.jpg", "image/jpeg", coverBytes)
                    existingCoverFiles += "$effectiveHash.jpg"
                }

                val sizeChanged = matchedExisting != null &&
                    matchedExisting.sizeBytes > 0L &&
                    effectiveSize > 0L &&
                    matchedExisting.sizeBytes != effectiveSize
                val contentUpdated = matchedExisting != null && ((prevCat != null && fileChanged) || sizeChanged)
                if (contentUpdated) updatedCount++

                val finalBook = if (matchedExisting != null) {
                    val resolvedExplicitCat = when {
                        topCat.isNotBlank() && !topCat.equals("Uncategorized", true) -> topCat
                        matchedExisting.category != "Uncategorized" -> matchedExisting.category
                        else -> inferredCategory
                    }
                    val nextTitle = if (fileChanged && !probe?.title.isNullOrBlank()) title else matchedExisting.title.ifBlank { title }
                    val nextAuthor = if (fileChanged && !probe?.author.isNullOrBlank() && !probe!!.author.equals("Unknown Author", true)) {
                        author
                    } else if (matchedExisting.author == "Unknown Author" || matchedExisting.author.isBlank()) {
                        author
                    } else {
                        matchedExisting.author
                    }
                    val nextSeries = if (fileChanged && !probe?.series.isNullOrBlank()) probe!!.series else matchedExisting.series.ifBlank { probe?.series.orEmpty() }
                    val nextGenres = if (fileChanged && !probe?.genres.isNullOrBlank()) probe!!.genres else matchedExisting.genresCsv.ifBlank { probe?.genres.orEmpty() }
                    val nextCat = EpubOpfHelper.inferCategory(
                        explicitCategory = resolvedExplicitCat,
                        genresCsv = nextGenres,
                        series = nextSeries
                    )
                    matchedExisting.copy(
                        relPath = relPath,
                        fileName = if (relPath == docRel) fileName else matchedExisting.fileName,
                        title = nextTitle,
                        author = nextAuthor,
                        series = nextSeries,
                        genresCsv = nextGenres,
                        category = nextCat,
                        localCoverPath = localCover.ifBlank { matchedExisting.localCoverPath },
                        localFilePath = localFilePath.ifBlank { matchedExisting.localFilePath },
                        sizeBytes = if (effectiveSize > 0) effectiveSize else matchedExisting.sizeBytes,
                        bookHash = if (relPath == docRel) hash else matchedExisting.bookHash.ifBlank { hash },
                        onDevice = if (relocatedFromOldPath) false else matchedExisting.onDevice,
                        pendingUploadToDevice = matchedExisting.pendingUploadToDevice || contentUpdated || !matchedExisting.onDevice || relocatedFromOldPath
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
                if (matchedExisting != null) claimedExistingRels += matchedExisting.relPath
                claimedExistingRels += finalBook.relPath
                scannedInputs += BookIdentity.ScannedBookInput(docRel, effectiveMtime, finalBook, dirty = true)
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

        // Reconcile duplicates across SAF files and Room DB, keeping one merged canonical copy per book
        val reconciled = BookIdentity.reconcileLibraryState(
            scannedFiles = scannedInputs,
            existingBooks = existingBooks,
            prevCatalogBookRels = prevCatalogBookRels,
            explicitReplacements = explicitReplacements
        )

        for (loserDocRel in reconciled.loserDocRels) {
            runCatching {
                val c = docByRel[loserDocRel]
                val d = c?.doc ?: c?.uri?.let { DocumentFile.fromSingleUri(context, it) }
                d?.delete()
            }
            nextCatalog.remove(loserDocRel)
        }
        for ((docRel, survivingBook) in reconciled.survivingByDocRel) {
            nextCatalog[docRel]?.let { entry ->
                if (entry.bookRelPath != survivingBook.relPath || entry.bookHash != survivingBook.bookHash) {
                    nextCatalog[docRel] = entry.copy(
                        bookRelPath = survivingBook.relPath,
                        bookHash = survivingBook.bookHash
                    )
                }
            }
            val cat = survivingBook.category.trim()
            if (cat.isNotBlank() && existingCatNames.add(cat.lowercase())) {
                newCategories[cat] = CategoryEntity(name = cat)
            }
        }
        for (stalePath in reconciled.staleCachePaths) {
            if (localCacheDir != null && stalePath.startsWith(localCacheDir.absolutePath)) {
                runCatching { File(stalePath).delete() }
            }
        }
        if (clippingDao != null) {
            for ((oldRel, newRel) in reconciled.rekeyPairs) {
                if (oldRel != newRel) clippingDao.rekeyBook(oldRel, newRel)
            }
        }

        // Also ensure every category currently assigned to remaining device books exists in CategoryEntity
        for (b in existingBooks) {
            if (b.relPath in reconciled.deleteRelPaths) continue
            val cat = b.category.trim()
            if (cat.isNotBlank() && existingCatNames.add(cat.lowercase())) {
                newCategories[cat] = CategoryEntity(name = cat)
            }
        }

        if (reconciled.upserts.isNotEmpty()) bookDao.upsertAll(reconciled.upserts)
        if (reconciled.deleteRelPaths.isNotEmpty()) {
            for (chunk in reconciled.deleteRelPaths.toList().chunked(500)) {
                bookDao.deleteByRelPaths(chunk)
            }
        }
        if (newCategories.isNotEmpty()) categoryDao.upsertAll(newCategories.values.toList())
        if (reconciled.deviceCleanupPaths.isNotEmpty()) {
            onPendingDeviceDeletes?.invoke(reconciled.deviceCleanupPaths)
        }
        writeCatalog(metaDir, nextCatalog)
        LocalScanResult(
            discoveredCount = discoveredCount,
            totalFiles = discoveredFiles.size,
            folderLabel = folderDisplayName(),
            updatedCount = updatedCount,
            deduplicatedCount = reconciled.deduplicatedCount
        )
    }
}
