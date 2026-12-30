package com.avocado.companion.data.sync

import android.content.Context
import android.net.Uri
import android.provider.DocumentsContract
import androidx.documentfile.provider.DocumentFile
import com.avocado.companion.data.local.BookEntity
import com.avocado.companion.data.local.ClippingEntity
import com.avocado.companion.data.local.DailyStatEntity
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.withContext
import kotlinx.serialization.json.Json
import okhttp3.OkHttpClient
import okhttp3.Request
import java.io.File

/**
 * USB OTG Storage Access Framework transport directly targeting the Metalio E-Ink 4 Plus
 * SD card mounted via TinyUSB HS MSC (`/books`, `/fonts`, `/wallpapers`, `/dict`,
 * `/metalio/e-ink/settings/`, `/My Clippings.txt`).
 */
class UsbOtgDeviceTransport(
    private val context: Context,
    private val treeUriProvider: () -> Uri?
) : DeviceTransport {

    override val label: String get() = "USB OTG Drive"

    private fun rootDoc(): DocumentFile? {
        val uri = treeUriProvider() ?: return null
        val doc = DocumentFile.fromTreeUri(context, uri)
        return if (doc != null && doc.exists() && doc.isDirectory) doc else null
    }

    private fun findPath(root: DocumentFile, relPath: String, createDirs: Boolean = false): DocumentFile? {
        var cur: DocumentFile = root
        val parts = relPath.split('/').filter { it.isNotBlank() }
        for ((idx, part) in parts.withIndex()) {
            val isLast = idx == parts.lastIndex
            var next = cur.findFile(part)
            if (next == null && createDirs && !isLast) {
                next = cur.createDirectory(part)
            }
            cur = next ?: return null
        }
        return cur
    }

    private fun ensureDir(root: DocumentFile, relDir: String): DocumentFile? {
        var cur: DocumentFile = root
        for (part in relDir.split('/').filter { it.isNotBlank() }) {
            cur = cur.findFile(part) ?: cur.createDirectory(part) ?: return null
        }
        return cur
    }

    private fun readText(doc: DocumentFile?): String? {
        if (doc == null || !doc.isFile) return null
        return runCatching {
            context.contentResolver.openInputStream(doc.uri)?.bufferedReader()?.use { it.readText() }
        }.getOrNull()
    }

    private fun writeText(dir: DocumentFile, fileName: String, text: String): Boolean {
        return runCatching {
            val tmpName = "$fileName.tmp"
            dir.findFile(tmpName)?.delete()
            val tmp = dir.createFile("application/octet-stream", tmpName) ?: return false
            val out = context.contentResolver.openOutputStream(tmp.uri) ?: run {
                tmp.delete()
                return false
            }
            out.use { it.write(text.toByteArray(Charsets.UTF_8)) }
            dir.findFile(fileName)?.delete()
            if (!tmp.renameTo(fileName)) {
                val f = dir.createFile("application/octet-stream", fileName) ?: return false
                val out2 = context.contentResolver.openOutputStream(f.uri) ?: return false
                out2.use { it.write(text.toByteArray(Charsets.UTF_8)) }
                tmp.delete()
            }
            true
        }.getOrDefault(false)
    }

    private data class SafChild(
        val name: String,
        val uri: Uri,
        val isDir: Boolean,
        val size: Long,
        val lastModified: Long,
        val doc: DocumentFile? = null
    )

    private fun listChildrenFast(dir: DocumentFile): List<SafChild> {
        val treeUri = treeUriProvider()
        if (treeUri != null) {
            val queried = runCatching {
                val dirId = DocumentsContract.getDocumentId(dir.uri)
                val childrenUri = DocumentsContract.buildChildDocumentsUriUsingTree(treeUri, dirId)
                val proj = arrayOf(
                    DocumentsContract.Document.COLUMN_DOCUMENT_ID,
                    DocumentsContract.Document.COLUMN_DISPLAY_NAME,
                    DocumentsContract.Document.COLUMN_MIME_TYPE,
                    DocumentsContract.Document.COLUMN_SIZE,
                    DocumentsContract.Document.COLUMN_LAST_MODIFIED
                )
                val out = mutableListOf<SafChild>()
                context.contentResolver.query(childrenUri, proj, null, null, null)?.use { c ->
                    val iId = c.getColumnIndex(DocumentsContract.Document.COLUMN_DOCUMENT_ID)
                    val iName = c.getColumnIndex(DocumentsContract.Document.COLUMN_DISPLAY_NAME)
                    val iMime = c.getColumnIndex(DocumentsContract.Document.COLUMN_MIME_TYPE)
                    val iSize = c.getColumnIndex(DocumentsContract.Document.COLUMN_SIZE)
                    val iMod = c.getColumnIndex(DocumentsContract.Document.COLUMN_LAST_MODIFIED)
                    while (c.moveToNext()) {
                        val cid = if (iId >= 0) c.getString(iId) else continue
                        val nm = (if (iName >= 0) c.getString(iName) else null)?.takeIf { it.isNotBlank() } ?: continue
                        val mime = if (iMime >= 0) c.getString(iMime) else ""
                        val sz = if (iSize >= 0 && !c.isNull(iSize)) c.getLong(iSize) else 0L
                        val mod = if (iMod >= 0 && !c.isNull(iMod)) c.getLong(iMod) else 0L
                        val childUri = DocumentsContract.buildDocumentUriUsingTree(treeUri, cid)
                        out += SafChild(
                            name = nm,
                            uri = childUri,
                            isDir = mime == DocumentsContract.Document.MIME_TYPE_DIR,
                            size = sz,
                            lastModified = mod
                        )
                    }
                }
                out
            }.getOrNull()
            if (queried != null) return queried
        }
        return dir.listFiles().mapNotNull { c ->
            val nm = c.name ?: return@mapNotNull null
            SafChild(
                name = nm,
                uri = c.uri,
                isDir = c.isDirectory,
                size = c.length(),
                lastModified = c.lastModified(),
                doc = c
            )
        }
    }

    private fun readText(uri: Uri): String? = runCatching {
        context.contentResolver.openInputStream(uri)?.bufferedReader()?.use { it.readText() }
    }.getOrNull()

    private fun posHashForRel(relPath: String, posMap: Map<String, ParsedPosRecord>? = null): String {
        val norm = relPath.replace('\\', '/').trimStart('/')
        val relHash = TsvSyncCodec.fnv1a64FilenameHex(norm)
        if (posMap == null || posMap.containsKey(relHash)) return relHash
        val baseHash = TsvSyncCodec.fnv1a64FilenameHex(norm.substringAfterLast('/'))
        return if (posMap.containsKey(baseHash)) baseHash else relHash
    }

    override suspend fun ping(): DeviceStatus? = withContext(Dispatchers.IO) {
        val r = rootDoc() ?: return@withContext null
        val topChildren = listChildrenFast(r)
        val booksRoot = topChildren.firstOrNull { it.isDir && it.name == "books" }
        val metalioRoot = topChildren.firstOrNull { it.isDir && it.name == "metalio" }
        if (booksRoot == null && metalioRoot == null) return@withContext null

        var bookCount = 0
        val bookRows = ArrayList<String>()
        fun walkMeta(dir: DocumentFile, prefix: String) {
            for (c in listChildrenFast(dir)) {
                if (c.name.startsWith(".")) continue
                val rel = if (prefix.isEmpty()) c.name else "$prefix/${c.name}"
                if (c.isDir) {
                    if (!c.name.endsWith(".sdr", true)) {
                        val subDoc = c.doc ?: DocumentFile.fromTreeUri(context, c.uri)
                        if (subDoc != null) walkMeta(subDoc, rel)
                    }
                } else if (c.name.endsWith(".epub", true) || c.name.endsWith(".txt", true)) {
                    bookCount++
                    bookRows += "$rel|${c.size}|${c.lastModified}"
                }
            }
        }
        booksRoot?.let {
            val bDoc = it.doc ?: DocumentFile.fromTreeUri(context, it.uri)
            if (bDoc != null) walkMeta(bDoc, "")
        }

        val stateRows = ArrayList<String>()
        val clipRows = ArrayList<String>()
        var statsRaw = ""
        val settingsDoc = findPath(r, "metalio/e-ink/settings")
        if (settingsDoc != null) {
            for (c in listChildrenFast(settingsDoc)) {
                if (c.name == "categories.tsv") {
                    stateRows += "cat|${c.size}|${c.lastModified}"
                } else if (c.name == "reading_stats.tsv") {
                    statsRaw = "usb:" + TsvSyncCodec.fnv1a64FilenameHex("${c.size}|${c.lastModified}")
                } else if (c.isDir && c.name == "books") {
                    val posDirDoc = c.doc ?: DocumentFile.fromTreeUri(context, c.uri)
                    if (posDirDoc != null) {
                        for (pf in listChildrenFast(posDirDoc)) {
                            if (pf.name.endsWith(".pos")) {
                                val row = "${pf.name}|${pf.size}|${pf.lastModified}"
                                stateRows += row
                                clipRows += row
                            }
                        }
                    }
                }
            }
        }
        bookRows.sort()
        stateRows.sort()
        clipRows.sort()
        val booksSig = "usb:" + TsvSyncCodec.fnv1a64FilenameHex(bookRows.joinToString("\n"))
        val stateSig = "usb:" + TsvSyncCodec.fnv1a64FilenameHex(stateRows.joinToString("\n"))
        val clipSig = "usb:" + TsvSyncCodec.fnv1a64FilenameHex(clipRows.joinToString("\n"))
        DeviceStatus(
            connected = true,
            transportLabel = "USB OTG · SD Mounted",
            mode = "USB Drive",
            battery = -1,
            booksCount = bookCount,
            booksSig = booksSig,
            stateSig = stateSig,
            clipSig = clipSig,
            statsSig = statsRaw.ifBlank { "usb:0000000000000000" }
        )
    }

    override suspend fun fetchLibraryResult(offset: Int, limit: Int): Result<List<BookEntity>> = withContext(Dispatchers.IO) {
        val r = rootDoc() ?: return@withContext Result.failure(java.io.IOException("USB OTG drive disconnected"))
        val settingsDir = findPath(r, "metalio/e-ink/settings")
        val catRows = readText(settingsDir?.findFile("categories.tsv"))
            ?.let { TsvSyncCodec.parseCategoriesTsv(it) }
            ?.associateBy { it.relPath }
            .orEmpty()

        val posMap = mutableMapOf<String, ParsedPosRecord>()
        settingsDir?.findFile("books")?.let { posDir ->
            for (f in listChildrenFast(posDir)) {
                if (!f.isDir && f.name.endsWith(".pos")) {
                    readText(f.uri)?.let { txt ->
                        posMap[f.name.removeSuffix(".pos")] = TsvSyncCodec.parsePosFile(txt)
                    }
                }
            }
        }
        val metaMap = mutableMapOf<String, List<String>>()
        readText(settingsDir?.findFile("book_meta.tsv"))?.lineSequence()?.forEach { raw ->
            val line = raw.trimEnd('\r')
            if (line.isBlank() || line.startsWith("#")) return@forEach
            val cols = line.split('\t')
            val key = cols.getOrNull(0)?.trim().orEmpty()
            if (key.isNotEmpty()) metaMap[key] = cols
        }

        val booksDir = r.findFile("books")
            ?: return@withContext Result.failure(java.io.IOException("USB OTG books directory unavailable"))
        val allFiles = mutableListOf<Triple<SafChild, String, String>>()
        fun collectWalk(dir: DocumentFile, prefix: String) {
            for (child in listChildrenFast(dir)) {
                if (child.name.startsWith(".")) continue
                val rel = if (prefix.isEmpty()) child.name else "$prefix/${child.name}"
                if (child.isDir) {
                    val subDoc = child.doc ?: DocumentFile.fromTreeUri(context, child.uri)
                    if (subDoc != null) collectWalk(subDoc, rel)
                } else if (child.name.endsWith(".epub", true) || child.name.endsWith(".txt", true)) {
                    allFiles += Triple(child, child.name, rel)
                }
            }
        }
        collectWalk(booksDir, "")
        val sliced = allFiles.sortedBy { it.third.lowercase() }
            .let { list -> if (limit > 0) list.drop(offset.coerceAtLeast(0)).take(limit) else list }

        Result.success(
            sliced.map { (child, nm, rel) ->
                val normRel = rel.replace('\\', '/').trimStart('/')
                val relHash = TsvSyncCodec.fnv1a64FilenameHex(normRel)
                val posKey = posHashForRel(rel, posMap)
                val pos = posMap[posKey]
                val cr = catRows[rel]
                val meta = metaMap[rel]
                val fallbackTitle = nm.substringBeforeLast('.')
                val resolvedTitle = meta?.getOrNull(1)?.trim()?.ifBlank { null }
                    ?: pos?.bookTitle?.ifBlank { null }
                    ?: fallbackTitle
                val resolvedAuthor = meta?.getOrNull(2)?.trim()?.ifBlank { null } ?: "Unknown Author"
                BookEntity(
                    relPath = rel,
                    fileName = nm,
                    title = resolvedTitle,
                    author = resolvedAuthor,
                    category = cr?.category ?: rel.substringBefore('/', "Uncategorized").let { if (it == rel) "Uncategorized" else it },
                    series = meta?.getOrNull(8)?.trim()?.ifBlank { cr?.series.orEmpty() } ?: cr?.series.orEmpty(),
                    seriesIndex = meta?.getOrNull(9)?.trim()?.toFloatOrNull() ?: cr?.seriesIndex ?: 0f,
                    genresCsv = meta?.getOrNull(7)?.trim()?.ifBlank { cr?.genres.orEmpty() } ?: cr?.genres.orEmpty(),
                    language = meta?.getOrNull(3)?.trim().orEmpty(),
                    publisher = meta?.getOrNull(4)?.trim().orEmpty(),
                    publishYear = meta?.getOrNull(5)?.trim().orEmpty(),
                    isbn = meta?.getOrNull(6)?.trim().orEmpty(),
                    pageCount = meta?.getOrNull(10)?.trim()?.toIntOrNull() ?: 0,
                    description = meta?.getOrNull(11)?.trim().orEmpty(),
                    progressPct = pos?.progressPct ?: 0,
                    chapterIdx = pos?.chapterIdx ?: 0,
                    pageIdx = pos?.pageIdx ?: 0,
                    readingSeconds = pos?.readingSeconds ?: 0L,
                    finished = pos?.finished ?: false,
                    updatedTs = pos?.updatedTs ?: (child.lastModified / 1000L),
                    bookmarkCount = pos?.bookmarkCount ?: 0,
                    highlightCount = pos?.highlights?.size ?: 0,
                    sizeBytes = child.size,
                    bookHash = relHash,
                    onDevice = true
                )
            }
        )
    }

    override suspend fun fetchLibrary(offset: Int, limit: Int): List<BookEntity> =
        fetchLibraryResult(offset, limit).getOrDefault(emptyList())

    override suspend fun fetchClippings(): List<ClippingEntity> = withContext(Dispatchers.IO) {
        val r = rootDoc() ?: return@withContext emptyList()
        val booksPosDir = findPath(r, "metalio/e-ink/settings/books") ?: return@withContext emptyList()
        val out = mutableListOf<ClippingEntity>()
        for (f in listChildrenFast(booksPosDir)) {
            if (f.isDir || !f.name.endsWith(".pos")) continue
            val rec = readText(f.uri)?.let { TsvSyncCodec.parsePosFile(it) } ?: continue
            val rawPath = rec.bookPath.trim()
            val rel = if (rawPath.isNotEmpty()) PosCodec.normalizeMediaRelKey(rawPath) else ""
            if (rel.isBlank()) continue
            rec.highlights.forEachIndexed { idx, hl ->
                out += ClippingEntity(
                    bookRelPath = rel,
                    bookTitle = rec.bookTitle.ifBlank { rel.substringBeforeLast('.') },
                    chapterIdx = hl.chapterIdx,
                    pageIdx = hl.pageIdx,
                    highlightIdx = idx,
                    text = hl.text,
                    note = hl.note,
                    createdTs = hl.createdTs,
                    updatedTs = if (hl.createdTs > 0) hl.createdTs else rec.updatedTs,
                    source = "device"
                )
            }
        }
        out
    }

    override suspend fun fetchStats(): List<DailyStatEntity> = withContext(Dispatchers.IO) {
        val r = rootDoc() ?: return@withContext emptyList()
        val f = findPath(r, "metalio/e-ink/settings/reading_stats.tsv") ?: return@withContext emptyList()
        readText(f)?.let { TsvSyncCodec.parseReadingStatsTsv(it) }.orEmpty()
    }

    override suspend fun pushCategories(books: List<BookEntity>): Boolean = withContext(Dispatchers.IO) {
        val r = rootDoc() ?: return@withContext false
        val dir = ensureDir(r, "metalio/e-ink/settings") ?: return@withContext false
        writeText(dir, "categories.tsv", TsvSyncCodec.serializeCategoriesTsv(books))
    }

    private fun resolvePosFileForRel(
        root: DocumentFile,
        bookRelPath: String,
        createBooksDir: Boolean = false
    ): Triple<DocumentFile?, DocumentFile?, String> {
        val norm = bookRelPath.replace('\\', '/').trimStart('/')
        val fname = norm.substringAfterLast('/')
        val relHash = TsvSyncCodec.fnv1a64FilenameHex(norm)
        val baseHash = TsvSyncCodec.fnv1a64FilenameHex(fname)
        val booksDir = if (createBooksDir) {
            ensureDir(root, "metalio/e-ink/settings/books")
        } else {
            findPath(root, "metalio/e-ink/settings/books")
        }
        val relDoc = booksDir?.findFile("$relHash.pos")
        if (relDoc != null) return Triple(booksDir, relDoc, relHash)
        if (baseHash != relHash) {
            val legDoc = booksDir?.findFile("$baseHash.pos")
            if (legDoc != null) {
                val rec = readText(legDoc)?.let { PosCodec.parsePosFile(it) }
                if (rec == null || rec.bookPath.isBlank() ||
                    rec.bookPath.endsWith("/$norm") || rec.bookPath == "/sdcard/books/$norm") {
                    return Triple(booksDir, legDoc, baseHash)
                }
            }
        }
        return Triple(booksDir, null, relHash)
    }

    override suspend fun deleteClipping(
        bookRelPath: String,
        highlightIdx: Int,
        chapterIdx: Int,
        text: String
    ): Boolean = withContext(Dispatchers.IO) {
        val r = rootDoc() ?: return@withContext false
        val (dir, posDoc, hash) = resolvePosFileForRel(r, bookRelPath, createBooksDir = false)
        if (dir == null || posDoc == null) return@withContext true
        val raw = readText(posDoc) ?: return@withContext false
        val (removed, updatedPos) = PosCodec.removeHighlightFromPos(raw, highlightIdx, chapterIdx, text)
        if (!removed) return@withContext true
        writeText(dir, "$hash.pos", updatedPos)
    }

    override suspend fun deleteBookSync(bookRelPath: String): Boolean = withContext(Dispatchers.IO) {
        val r = rootDoc() ?: return@withContext false
        val norm = bookRelPath.replace('\\', '/').trimStart('/')
        val relHash = TsvSyncCodec.fnv1a64FilenameHex(norm)
        val baseHash = TsvSyncCodec.fnv1a64FilenameHex(norm.substringAfterLast('/'))
        var ok = false
        if (findPath(r, "metalio/e-ink/settings/books/$relHash.pos")?.delete() == true) ok = true
        if (baseHash != relHash) {
            findPath(r, "metalio/e-ink/settings/books/$baseHash.pos")?.let { leg ->
                val rec = readText(leg)?.let { PosCodec.parsePosFile(it) }
                if (rec == null || rec.bookPath.isBlank() ||
                    rec.bookPath.endsWith("/$norm") || rec.bookPath == "/sdcard/books/$norm") {
                    if (leg.delete()) ok = true
                }
            }
        }
        val sdrDir = bookRelPath.substringBeforeLast('.') + ".sdr"
        findPath(r, "books/$sdrDir")?.let { sdr ->
            sdr.listFiles().forEach { it.delete() }
            if (sdr.delete()) ok = true
        }
        ok
    }

    override suspend fun uploadFile(
        dest: String,
        subdir: String,
        fileName: String,
        file: File
    ): Pair<Boolean, String> = withContext(Dispatchers.IO) {
        val r = rootDoc() ?: return@withContext false to "USB drive not mounted"
        val targetPath = if (subdir.isBlank()) dest else "$dest/$subdir"
        val dir = ensureDir(r, targetPath) ?: return@withContext false to "Cannot create $targetPath"
        runCatching {
            val tmpName = "$fileName.tmp"
            dir.findFile(tmpName)?.delete()
            val tmpDoc = dir.createFile("application/octet-stream", tmpName)
                ?: return@withContext false to "Failed creating file"
            val out = context.contentResolver.openOutputStream(tmpDoc.uri) ?: run {
                tmpDoc.delete()
                return@withContext false to "Failed opening USB output stream"
            }
            out.use { o -> file.inputStream().use { it.copyTo(o) } }
            dir.findFile(fileName)?.delete()
            if (!tmpDoc.renameTo(fileName)) {
                val doc = dir.createFile("application/octet-stream", fileName)
                    ?: return@withContext false to "Failed finalizing file"
                val out2 = context.contentResolver.openOutputStream(doc.uri)
                    ?: return@withContext false to "Failed opening final USB stream"
                out2.use { o -> file.inputStream().use { it.copyTo(o) } }
                tmpDoc.delete()
            }
            true to "Copied to /$targetPath/$fileName via USB"
        }.getOrElse { false to (it.message ?: "USB copy failed") }
    }

    override suspend fun listFs(root: String, dir: String): Pair<List<RemoteFsItem>, List<String>> =
        withContext(Dispatchers.IO) {
            val r = rootDoc() ?: return@withContext emptyList<RemoteFsItem>() to emptyList()
            val base = if (root == "clippings") r else findPath(r, root)
                ?: return@withContext emptyList<RemoteFsItem>() to emptyList()
            if (root == "clippings") {
                val clip = r.findFile("My Clippings.txt")
                val list = if (clip != null) listOf(RemoteFsItem("My Clippings.txt", false, (clip.length() + 1023) / 1024)) else emptyList()
                return@withContext list to emptyList()
            }
            val cur = if (dir.isBlank()) base else findPath(base, dir)
                ?: return@withContext emptyList<RemoteFsItem>() to emptyList()
            val items = cur.listFiles().mapNotNull { c ->
                val nm = c.name ?: return@mapNotNull null
                if (nm.startsWith(".")) return@mapNotNull null
                RemoteFsItem(nm, c.isDirectory, if (c.isDirectory) 0 else (c.length() + 1023) / 1024)
            }
            val folders = mutableListOf<String>()
            fun collect(d: DocumentFile, p: String) {
                for (c in d.listFiles()) {
                    val nm = c.name ?: continue
                    if (c.isDirectory && !nm.startsWith(".")) {
                        val rel = if (p.isEmpty()) nm else "$p/$nm"
                        folders += rel
                        if (folders.size < 64) collect(c, rel)
                    }
                }
            }
            collect(base, "")
            items to folders.sorted()
        }

    override suspend fun downloadFsBytes(root: String, path: String): ByteArray? = withContext(Dispatchers.IO) {
        val r = rootDoc() ?: return@withContext null
        val rel = if (root == "clippings") "My Clippings.txt" else "$root/$path"
        val doc = findPath(r, rel) ?: return@withContext null
        runCatching { context.contentResolver.openInputStream(doc.uri)?.use { it.readBytes() } }.getOrNull()
    }

    override suspend fun downloadFsToFile(root: String, path: String, destFile: File): Boolean = withContext(Dispatchers.IO) {
        val r = rootDoc() ?: return@withContext false
        val rel = if (root == "clippings") "My Clippings.txt" else "$root/$path"
        val doc = findPath(r, rel) ?: return@withContext false
        runCatching {
            val inp = context.contentResolver.openInputStream(doc.uri) ?: return@runCatching false
            destFile.parentFile?.mkdirs()
            inp.use { src -> destFile.outputStream().use { dst -> src.copyTo(dst) } }
            destFile.exists() && destFile.length() > 0L
        }.getOrDefault(false)
    }

    fun resolveDocumentUri(root: String, path: String): Uri? {
        val r = rootDoc() ?: return null
        val rel = if (root == "clippings") "My Clippings.txt" else "$root/$path"
        return findPath(r, rel)?.uri
    }

    override suspend fun mkdir(root: String, dir: String): Boolean = withContext(Dispatchers.IO) {
        val r = rootDoc() ?: return@withContext false
        ensureDir(r, "$root/$dir") != null
    }

    override suspend fun moveFs(root: String, src: String, dst: String): Boolean = withContext(Dispatchers.IO) {
        val r = rootDoc() ?: return@withContext false
        val srcNorm = src.replace('\\', '/').trim('/')
        val dstNorm = dst.replace('\\', '/').trim('/')
        val doc = findPath(r, "$root/$srcNorm") ?: return@withContext false
        val srcDir = srcNorm.substringBeforeLast('/', "")
        val dstDir = dstNorm.substringBeforeLast('/', "")
        val newName = dstNorm.substringAfterLast('/')
        if (srcDir == dstDir) return@withContext doc.renameTo(newName)
        if (!doc.isFile) return@withContext false
        val targetDir = ensureDir(r, if (dstDir.isEmpty()) root else "$root/$dstDir") ?: return@withContext false
        targetDir.findFile(newName)?.delete()
        val dstDoc = targetDir.createFile("application/octet-stream", newName) ?: return@withContext false
        val ok = runCatching {
            val inp = context.contentResolver.openInputStream(doc.uri) ?: return@runCatching false
            val out = context.contentResolver.openOutputStream(dstDoc.uri) ?: run { inp.close(); return@runCatching false }
            inp.use { i -> out.use { o -> i.copyTo(o) } }
            true
        }.getOrDefault(false)
        if (ok) doc.delete() else dstDoc.delete()
        ok
    }

    override suspend fun deleteFs(root: String, path: String): Boolean = withContext(Dispatchers.IO) {
        val r = rootDoc() ?: return@withContext false
        findPath(r, "$root/$path")?.delete() == true
    }

    override suspend fun fetchSettings(): DeviceSettingsSnapshot? = withContext(Dispatchers.IO) {
        val r = rootDoc() ?: return@withContext null
        val fonts = r.findFile("fonts")?.listFiles()?.mapNotNull { it.name }.orEmpty()
        val walls = r.findFile("wallpapers")?.listFiles()?.mapNotNull { it.name }.orEmpty()
        val dicts = r.findFile("dict")?.listFiles()?.mapNotNull { it.name }?.filter { it.endsWith(".ifo") }.orEmpty()
        val cfgText = readText(findPath(r, "metalio/e-ink/settings/sys_config.json"))
        val obj = cfgText?.let { runCatching { org.json.JSONObject(it) }.getOrNull() }
        if (obj == null) {
            return@withContext DeviceSettingsSnapshot(
                availableFonts = fonts,
                availableWallpapers = walls,
                availableDicts = dicts
            )
        }
        val standbySec = obj.optInt("standby_timeout_sec", 300)
        DeviceSettingsSnapshot(
            flEnabled = obj.optBoolean("fl_enabled", true),
            flBrightness = obj.optInt("fl_brightness", 35),
            flWarmth = obj.optInt("fl_warmth", 45),
            refreshMode = obj.optInt("refresh_mode", 1),
            fullRefreshInterval = obj.optInt("full_refresh_interval", 8),
            sleepStyle = obj.optInt("sleep_style", 0),
            selectedWallpaper = obj.optString("selected_wallpaper", ""),
            lockShowClock = obj.optBoolean("lock_show_clock", true),
            lockShowProgress = obj.optBoolean("lock_show_progress", true),
            lockShowOwner = obj.optBoolean("lock_show_owner", false),
            lockShowBattery = obj.optBoolean("lock_show_battery", true),
            ownerName = obj.optString("owner_name", ""),
            ownerContact = obj.optString("owner_contact", ""),
            ownerMessage = obj.optString("owner_message", ""),
            readingFont = obj.optString("reading_font", "UnifiedReader-AllInOne.ttf"),
            uiFont = obj.optString("ui_font", "NotoSans-Regular.ttf"),
            dailyGoalMin = obj.optInt("daily_goal_min", 30),
            yearlyBookGoal = obj.optInt("yearly_book_goal", 24),
            standbyMin = if (standbySec <= 0) 0 else (standbySec / 60).coerceAtLeast(2),
            poweroffMin = obj.optInt("poweroff_timeout_min", 60),
            faceDownSleep = obj.optBoolean("face_down_sleep", true),
            cpuMode = obj.optInt("cpu_mode", 0),
            kosyncEnabled = obj.optBoolean("kosync_enabled", false),
            kosyncUrl = obj.optString("kosync_url", "https://sync.koreader.rocks"),
            kosyncUser = obj.optString("kosync_user", ""),
            kosyncMatchFilename = obj.optBoolean("kosync_match_filename", false),
            availableFonts = fonts,
            availableWallpapers = walls,
            availableDicts = dicts
        )
    }

    override suspend fun saveSettings(pairs: Map<String, String>): Boolean = withContext(Dispatchers.IO) {
        if (pairs.isEmpty()) return@withContext true
        val r = rootDoc() ?: return@withContext false
        val settingsDir = ensureDir(r, "metalio/e-ink/settings") ?: return@withContext false
        val existing = readText(settingsDir.findFile("sys_config.json"))
        val obj = existing?.let { runCatching { org.json.JSONObject(it) }.getOrNull() } ?: org.json.JSONObject()
        fun asBool(v: String) = v == "1" || v.equals("true", ignoreCase = true) || v.equals("on", ignoreCase = true)
        for ((k, v) in pairs) {
            when (k) {
                "daily_goal_min" -> obj.put("daily_goal_min", (v.toIntOrNull() ?: 30).coerceIn(5, 240))
                "yearly_book_goal" -> obj.put("yearly_book_goal", (v.toIntOrNull() ?: 24).coerceIn(1, 365))
                "standby_min" -> {
                    val m = v.toIntOrNull() ?: 5
                    obj.put("standby_timeout_sec", if (m <= 0) 0 else m.coerceIn(2, 60) * 60)
                }
                "poweroff_min" -> {
                    val m = v.toIntOrNull() ?: 60
                    obj.put("poweroff_timeout_min", if (m <= 0) 0 else m.coerceIn(5, 480))
                }
                "face_down_sleep" -> obj.put("face_down_sleep", asBool(v))
                "sleep_style" -> obj.put("sleep_style", (v.toIntOrNull() ?: 0).coerceIn(0, 3))
                "selected_wallpaper" -> obj.put("selected_wallpaper", v)
                "reading_font" -> obj.put("reading_font", v)
                "ui_font" -> obj.put("ui_font", v)
                "fl_enabled" -> obj.put("fl_enabled", asBool(v))
                "fl_brightness" -> obj.put("fl_brightness", (v.toIntOrNull() ?: 35).coerceIn(0, 100))
                "fl_warmth" -> obj.put("fl_warmth", (v.toIntOrNull() ?: 45).coerceIn(0, 100))
                "lock_show_clock" -> obj.put("lock_show_clock", asBool(v))
                "lock_show_progress" -> obj.put("lock_show_progress", asBool(v))
                "lock_show_owner" -> obj.put("lock_show_owner", asBool(v))
                "lock_show_battery" -> obj.put("lock_show_battery", asBool(v))
                "owner_name" -> obj.put("owner_name", v)
                "owner_contact" -> obj.put("owner_contact", v)
                "owner_message" -> obj.put("owner_message", v)
                "kosync_enabled" -> obj.put("kosync_enabled", asBool(v))
                "kosync_url" -> if (PosCodec.requireHttpsUnlessLan(v).isNotBlank()) obj.put("kosync_url", v)
                "kosync_user" -> obj.put("kosync_user", v)
                "kosync_match_filename" -> obj.put("kosync_match_filename", asBool(v))
                "cpu_mode" -> obj.put("cpu_mode", (v.toIntOrNull() ?: 0).coerceIn(0, 2))
            }
        }
        writeText(settingsDir, "sys_config.json", obj.toString(2) + "\n")
    }
    override suspend fun precacheAll(): Boolean = false

    override suspend fun fetchPlugins(): List<PluginInfoDto> = withContext(Dispatchers.IO) {
        val r = rootDoc() ?: return@withContext emptyList()
        val appsDir = r.findFile("apps") ?: return@withContext emptyList()
        val json = Json { ignoreUnknownKeys = true }
        appsDir.listFiles().mapNotNull { dir ->
            if (!dir.isDirectory) return@mapNotNull null
            val mf = dir.findFile("manifest.json") ?: return@mapNotNull null
            val text = runCatching {
                context.contentResolver.openInputStream(mf.uri)?.bufferedReader()?.use { it.readText() }
            }.getOrNull() ?: return@mapNotNull null
            runCatching { json.decodeFromString<PluginInfoDto>(text) }.getOrNull()
        }
    }

    override suspend fun installPluginFromUrl(
        id: String,
        name: String,
        version: String,
        desc: String,
        elfUrl: String,
        expectedSha256: String,
        icon: String
    ): Boolean = withContext(Dispatchers.IO) {
        val r = rootDoc() ?: return@withContext false
        val cleanExpect = expectedSha256.trim().lowercase()
        val safeUrl = PosCodec.requireHttpsUnlessLan(elfUrl)
        if (safeUrl.isBlank()) return@withContext false
        if (!safeUrl.startsWith("https://", ignoreCase = true) && cleanExpect.length != 64) {
            return@withContext false
        }
        val elfBytes = runCatching {
            DeviceDiscovery.sharedInternetClient().newCall(Request.Builder().url(safeUrl).build()).execute().use { resp ->
                if (resp.isSuccessful) resp.body?.bytes() else null
            }
        }.getOrNull() ?: return@withContext false
        if (elfBytes.size < 64 || elfBytes[0] != 0x7F.toByte() || elfBytes[1] != 'E'.code.toByte() ||
            elfBytes[2] != 'L'.code.toByte() || elfBytes[3] != 'F'.code.toByte()) {
            return@withContext false
        }
        val sha = PosCodec.sha256Hex(elfBytes)
        if (cleanExpect.isNotEmpty() && !sha.equals(cleanExpect, ignoreCase = true)) {
            return@withContext false
        }
        val appDir = ensureDir(r, "apps/$id") ?: return@withContext false
        val manifest = org.json.JSONObject()
            .put("id", id)
            .put("name", name)
            .put("version", version)
            .put("description", desc)
            .put("icon", icon)
            .put("entry", "app.elf")
            .put("sha256", sha)
            .toString()
        val tmpElf = File.createTempFile("plugin_", ".elf", context.cacheDir)
        try {
            tmpElf.writeBytes(elfBytes)
            val okElf = uploadFile("apps", id, "app.elf", tmpElf).first
            val okMan = writeText(appDir, "manifest.json", manifest)
            okElf && okMan
        } finally {
            tmpElf.delete()
        }
    }

    override suspend fun removePlugin(id: String): Boolean = withContext(Dispatchers.IO) {
        val r = rootDoc() ?: return@withContext false
        r.findFile("apps")?.findFile(id)?.delete() == true
    }

    override suspend fun pushBookProgress(
        bookRelPath: String,
        pct: Int,
        ch: Int?,
        pg: Int?,
        ts: Long,
        readingSeconds: Long,
        finished: Boolean,
        force: Boolean,
        chapterFrac: Float?
    ): Boolean = withContext(Dispatchers.IO) {
        val r = rootDoc() ?: return@withContext false
        val norm = bookRelPath.replace('\\', '/').trimStart('/')
        val fname = norm.substringAfterLast('/')
        val (booksDir, posDoc, hash) = resolvePosFileForRel(r, bookRelPath, createBooksDir = true)
        if (booksDir == null) return@withContext false
        val lines = readText(posDoc)?.lines()?.toMutableList() ?: mutableListOf(
            "path=/sdcard/books/$bookRelPath",
            "title=${fname.substringBeforeLast('.')}"
        )
        fun setKey(k: String, v: String) {
            val idx = lines.indexOfFirst { it.startsWith("$k=") }
            if (idx >= 0) lines[idx] = "$k=$v" else lines.add("$k=$v")
        }
        setKey("progress", pct.coerceIn(0, 100).toString())
        if (ch != null) setKey("chapter", ch.coerceAtLeast(0).toString())
        if (pg != null) setKey("page", pg.coerceAtLeast(0).toString())
        if (chapterFrac != null) {
            setKey("cfrac", String.format(java.util.Locale.US, "%.4f", chapterFrac.coerceIn(0f, 1f)))
        } else {
            lines.removeAll { it.startsWith("cfrac=") }
        }
        if (readingSeconds > 0L) setKey("seconds", readingSeconds.toString())
        if (finished || pct >= 100) setKey("finished", "1")
        if (ts > 0) setKey("updated_ts", ts.toString())
        writeText(booksDir, "$hash.pos", lines.filter { it.isNotBlank() }.joinToString("\n") + "\n")
    }

    override suspend fun addClipping(
        bookRelPath: String,
        chapterIdx: Int,
        pageIdx: Int,
        text: String,
        note: String,
        createdTs: Long
    ): Boolean = withContext(Dispatchers.IO) {
        val r = rootDoc() ?: return@withContext false
        val norm = bookRelPath.replace('\\', '/').trimStart('/')
        val fname = norm.substringAfterLast('/')
        val (booksDir, posDoc, hash) = resolvePosFileForRel(r, bookRelPath, createBooksDir = true)
        if (booksDir == null) return@withContext false
        val lines = readText(posDoc)?.lines()?.toMutableList() ?: mutableListOf(
            "path=/sdcard/books/$bookRelPath",
            "title=${fname.substringBeforeLast('.')}"
        )
        val cleanText = text.replace('\r', ' ').replace('\n', ' ').replace('|', ' ').trim()
        if (cleanText.isBlank()) return@withContext false
        val existingHlCount = lines.count { it.startsWith("highlight=") || it.startsWith("highlight_w=") || it.startsWith("highlight_c=") }
        val dup = lines.any { (it.startsWith("highlight=") || it.startsWith("highlight_w=") || it.startsWith("highlight_c=")) && it.endsWith("|$cleanText") }
        if (!dup) {
            lines.add("highlight_c=$chapterIdx|$pageIdx|0|-1|-1|$createdTs|$cleanText")
            val cleanNote = note.replace('\r', ' ').replace('\n', ' ').trim()
            if (cleanNote.isNotBlank()) {
                lines.add("highlight_note=$existingHlCount|$cleanNote")
            }
        }
        writeText(booksDir, "$hash.pos", lines.filter { it.isNotBlank() }.joinToString("\n") + "\n")
    }

    private fun countEntryBytes(zis: java.util.zip.ZipInputStream): Long {
        val buf = ByteArray(4096)
        var total = 0L
        while (true) {
            val n = zis.read(buf)
            if (n <= 0) break
            total += n
        }
        return total
    }

    private fun resolveOpfCoverHref(opfXml: String): String =
        com.avocado.companion.engine.EpubOpfHelper.resolveOpfCoverHref(opfXml).substringAfterLast('/')

    override suspend fun fetchBookMetadataAndCover(relPath: String): Pair<DeviceBookMeta?, ByteArray?> =
        withContext(Dispatchers.IO) {
            val r = rootDoc() ?: return@withContext null to null
            val doc = findPath(r, "books/$relPath") ?: return@withContext null to null
            if (!relPath.endsWith(".epub", ignoreCase = true)) {
                val estPages = ((doc.length() + 1399L) / 1400L).toInt().coerceAtLeast(1)
                return@withContext DeviceBookMeta(title = relPath.substringAfterLast('/').substringBeforeLast('.'), estimatedPages = estPages) to null
            }
            runCatching {
                var opfPath = ""
                var opfXml = ""
                var totalHtmlBytes = 0L
                var matchedCover: ByteArray? = null
                var largestImg: ByteArray? = null
                var coverHint = ""
                context.contentResolver.openInputStream(doc.uri)?.use { inp ->
                    java.util.zip.ZipInputStream(inp).use { zis ->
                        var e = zis.nextEntry
                        while (e != null) {
                            val nm = e.name.lowercase()
                            when {
                                e.name == "META-INF/container.xml" -> {
                                    val xml = zis.readBytes().toString(Charsets.UTF_8)
                                    opfPath = Regex("""full-path=["']([^"']+)["']""").find(xml)?.groupValues?.getOrNull(1).orEmpty()
                                }
                                (opfPath.isNotEmpty() && e.name == opfPath) || (opfPath.isEmpty() && nm.endsWith(".opf")) -> {
                                    opfXml = zis.readBytes().toString(Charsets.UTF_8)
                                    coverHint = resolveOpfCoverHref(opfXml)
                                }
                                nm.endsWith(".html") || nm.endsWith(".xhtml") || nm.endsWith(".htm") -> {
                                    val sz = e.size
                                    totalHtmlBytes += if (sz > 0) sz else countEntryBytes(zis)
                                }
                                nm.endsWith(".jpg") || nm.endsWith(".jpeg") || nm.endsWith(".png") -> {
                                    if (e.size <= 1_500_000) {
                                        val isCoverHint = (coverHint.isNotBlank() && nm.contains(coverHint.lowercase())) || nm.contains("cover")
                                        if (isCoverHint && matchedCover == null) {
                                            matchedCover = zis.readBytes()
                                        } else if (matchedCover == null && (e.size < 0 || e.size > (largestImg?.size ?: 0))) {
                                            val bytes = zis.readBytes()
                                            if (bytes.size > (largestImg?.size ?: 0)) largestImg = bytes
                                        }
                                    }
                                }
                            }
                            e = zis.nextEntry
                        }
                    }
                }
            val opfMeta = com.avocado.companion.engine.EpubOpfHelper.parseOpfMetadata(
                opfXml,
                relPath.substringAfterLast('/').substringBeforeLast('.')
            )
            val meta = DeviceBookMeta(
                title = opfMeta.title,
                author = opfMeta.author,
                language = opfMeta.language,
                publisher = opfMeta.publisher,
                publishYear = opfMeta.publishYear,
                isbn = opfMeta.isbn,
                genresCsv = opfMeta.genresCsv,
                series = opfMeta.series,
                seriesIndex = opfMeta.seriesIndex,
                estimatedPages = ((totalHtmlBytes + 1399L) / 1400L).toInt().coerceAtLeast(1),
                description = opfMeta.description
            )
            val cover = matchedCover ?: largestImg
            meta to cover
            }.getOrDefault(null to null)
        }

    override suspend fun fetchBookMetadata(relPath: String): DeviceBookMeta? =
        fetchBookMetadataAndCover(relPath).first

    override suspend fun pushBookMetadataBatch(items: List<Pair<String, DeviceBookMeta>>): Boolean =
        withContext(Dispatchers.IO) {
            if (items.isEmpty()) return@withContext true
            val r = rootDoc() ?: return@withContext false
            val settingsDir = ensureDir(r, "metalio/e-ink/settings") ?: return@withContext false
            fun clean(s: String) = s.replace('\t', ' ').replace('\r', ' ').replace('\n', ' ').trim()
            val byRel = linkedMapOf<String, String>()
            readText(settingsDir.findFile("book_meta.tsv"))?.lines().orEmpty()
                .filter { it.isNotBlank() && !it.startsWith("#") }
                .forEach { line ->
                    val key = line.substringBefore('\t')
                    if (key.isNotBlank()) byRel[key] = line
                }
            for ((relPath, meta) in items) {
                byRel[clean(relPath)] = listOf(
                    clean(relPath), clean(meta.title), clean(meta.author), clean(meta.language),
                    clean(meta.publisher), clean(meta.publishYear), clean(meta.isbn), clean(meta.genresCsv),
                    clean(meta.series), meta.seriesIndex.toString(), meta.estimatedPages.toString(),
                    clean(meta.description).take(1400)
                ).joinToString("\t")
            }
            val header = "# rel_path\ttitle\tauthor\tlanguage\tpublisher\tpublish_year\tisbn\tgenres\tseries\tseries_index\tpage_count\tdescription"
            writeText(settingsDir, "book_meta.tsv", (listOf(header) + byRel.values).joinToString("\n") + "\n")
        }

    override suspend fun pushBookMetadata(relPath: String, meta: DeviceBookMeta): Boolean =
        pushBookMetadataBatch(listOf(relPath to meta))

    override suspend fun fetchBookCoverBytes(relPath: String): ByteArray? = withContext(Dispatchers.IO) {
        if (!relPath.endsWith(".epub", ignoreCase = true)) return@withContext null
        val r = rootDoc() ?: return@withContext null
        val doc = findPath(r, "books/$relPath") ?: return@withContext null
        runCatching {
            val images = mutableMapOf<String, ByteArray>()
            var coverHint = ""
            context.contentResolver.openInputStream(doc.uri)?.use { inp ->
                java.util.zip.ZipInputStream(inp).use { zis ->
                    var e = zis.nextEntry
                    while (e != null) {
                        val nm = e.name
                        val low = nm.lowercase()
                        when {
                            low.endsWith(".opf") -> {
                                val xml = zis.readBytes().toString(Charsets.UTF_8)
                                coverHint = resolveOpfCoverHref(xml)
                            }
                            (low.endsWith(".jpg") || low.endsWith(".jpeg") || low.endsWith(".png")) && low.contains("cover") -> {
                                val bytes = zis.readBytes()
                                if (bytes.size in 128..3_000_000) images[nm] = bytes
                            }
                        }
                        e = zis.nextEntry
                    }
                }
            }
            val hintName = coverHint.substringAfterLast('/')
            if (hintName.isNotBlank()) {
                images.entries.firstOrNull { it.key.endsWith(hintName, ignoreCase = true) }?.value
            } else null ?: images.values.firstOrNull()
        }.getOrNull()
    }
}
