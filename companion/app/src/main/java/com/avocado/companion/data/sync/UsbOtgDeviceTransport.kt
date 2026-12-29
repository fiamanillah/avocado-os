package com.avocado.companion.data.sync

import android.content.Context
import android.net.Uri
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

    private fun posHashForRel(relPath: String, posMap: Map<String, ParsedPosRecord>? = null): String {
        val norm = relPath.replace('\\', '/').trimStart('/')
        val relHash = TsvSyncCodec.fnv1a64FilenameHex(norm)
        if (posMap == null || posMap.containsKey(relHash)) return relHash
        val baseHash = TsvSyncCodec.fnv1a64FilenameHex(norm.substringAfterLast('/'))
        return if (posMap.containsKey(baseHash)) baseHash else relHash
    }

    override suspend fun ping(): DeviceStatus? = withContext(Dispatchers.IO) {
        val r = rootDoc() ?: return@withContext null
        val hasBooks = r.findFile("books") != null || r.findFile("metalio") != null
        if (!hasBooks) return@withContext null
        var bookCount = 0
        fun countBooks(dir: DocumentFile) {
            for (c in dir.listFiles()) {
                val nm = c.name ?: continue
                if (nm.startsWith(".")) continue
                if (c.isDirectory) {
                    if (!nm.endsWith(".sdr", true)) countBooks(c)
                } else if (nm.endsWith(".epub", true) || nm.endsWith(".txt", true)) {
                    bookCount++
                }
            }
        }
        r.findFile("books")?.let { countBooks(it) }
        DeviceStatus(
            connected = true,
            transportLabel = "USB OTG · SD Mounted",
            mode = "USB Drive",
            battery = -1,
            booksCount = bookCount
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
        settingsDir?.findFile("books")?.listFiles()?.forEach { f ->
            if (f.name?.endsWith(".pos") == true) {
                readText(f)?.let { txt ->
                    val rec = TsvSyncCodec.parsePosFile(txt)
                    val key = f.name!!.removeSuffix(".pos")
                    posMap[key] = rec
                }
            }
        }

        val booksDir = r.findFile("books")
            ?: return@withContext Result.failure(java.io.IOException("USB OTG books directory unavailable"))
        val allFiles = mutableListOf<Triple<DocumentFile, String, String>>()
        fun collectWalk(dir: DocumentFile, prefix: String) {
            for (child in dir.listFiles()) {
                val nm = child.name ?: continue
                if (nm.startsWith(".")) continue
                val rel = if (prefix.isEmpty()) nm else "$prefix/$nm"
                if (child.isDirectory) {
                    collectWalk(child, rel)
                } else if (nm.endsWith(".epub", true) || nm.endsWith(".txt", true)) {
                    allFiles += Triple(child, nm, rel)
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
                BookEntity(
                    relPath = rel,
                    fileName = nm,
                    title = pos?.bookTitle?.ifBlank { nm.substringBeforeLast('.') } ?: nm.substringBeforeLast('.'),
                    author = "Unknown Author",
                    category = cr?.category ?: rel.substringBefore('/', "Uncategorized").let { if (it == rel) "Uncategorized" else it },
                    series = cr?.series.orEmpty(),
                    seriesIndex = cr?.seriesIndex ?: 0f,
                    genresCsv = cr?.genres.orEmpty(),
                    progressPct = pos?.progressPct ?: 0,
                    chapterIdx = pos?.chapterIdx ?: 0,
                    pageIdx = pos?.pageIdx ?: 0,
                    readingSeconds = pos?.readingSeconds ?: 0L,
                    finished = pos?.finished ?: false,
                    updatedTs = pos?.updatedTs ?: (child.lastModified() / 1000L),
                    bookmarkCount = pos?.bookmarkCount ?: 0,
                    highlightCount = pos?.highlights?.size ?: 0,
                    sizeBytes = child.length(),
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
        for (f in booksPosDir.listFiles()) {
            if (f.name?.endsWith(".pos") != true) continue
            val rec = readText(f)?.let { TsvSyncCodec.parsePosFile(it) } ?: continue
            val rel = rec.bookPath.substringAfter("/books/", rec.bookPath.substringAfterLast('/'))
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
        DeviceSettingsSnapshot(availableFonts = fonts, availableWallpapers = walls, availableDicts = dicts)
    }

    override suspend fun saveSettings(pairs: Map<String, String>): Boolean = false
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
        elfUrl: String
    ): Boolean = withContext(Dispatchers.IO) {
        val r = rootDoc() ?: return@withContext false
        val safeUrl = PosCodec.requireHttpsUnlessLan(elfUrl)
        val elfBytes = runCatching {
            DeviceDiscovery.sharedInternetClient().newCall(Request.Builder().url(safeUrl).build()).execute().use { resp ->
                if (resp.isSuccessful) resp.body?.bytes() else null
            }
        }.getOrNull() ?: return@withContext false
        if (elfBytes.size < 64 || elfBytes[0] != 0x7F.toByte() || elfBytes[1] != 'E'.code.toByte() ||
            elfBytes[2] != 'L'.code.toByte() || elfBytes[3] != 'F'.code.toByte()) {
            return@withContext false
        }
        val appDir = ensureDir(r, "apps/$id") ?: return@withContext false
        val manifest = org.json.JSONObject()
            .put("id", id)
            .put("name", name)
            .put("version", version)
            .put("description", desc)
            .put("entry", "app.elf")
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

    private fun resolveOpfCoverHref(opfXml: String): String {
        val epub3 = Regex("""properties=["'][^"']*cover-image[^"']*["'][^>]*href=["']([^"']+)["']""", RegexOption.IGNORE_CASE)
            .find(opfXml)?.groupValues?.getOrNull(1)
            ?: Regex("""href=["']([^"']+)["'][^>]*properties=["'][^"']*cover-image[^"']*["']""", RegexOption.IGNORE_CASE)
                .find(opfXml)?.groupValues?.getOrNull(1)
        if (!epub3.isNullOrBlank()) return epub3.substringAfterLast('/')
        val coverId = Regex("""<meta[^>]*name=["']cover["'][^>]*content=["']([^"']+)["']""", RegexOption.IGNORE_CASE)
            .find(opfXml)?.groupValues?.getOrNull(1).orEmpty()
        if (coverId.isNotBlank()) {
            val hrefById = Regex("""<item[^>]*id=["']${Regex.escape(coverId)}["'][^>]*href=["']([^"']+)["']""", RegexOption.IGNORE_CASE)
                .find(opfXml)?.groupValues?.getOrNull(1)
                ?: Regex("""<item[^>]*href=["']([^"']+)["'][^>]*id=["']${Regex.escape(coverId)}["']""", RegexOption.IGNORE_CASE)
                    .find(opfXml)?.groupValues?.getOrNull(1)
            if (!hrefById.isNullOrBlank()) return hrefById.substringAfterLast('/')
        }
        return coverId
    }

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
                val images = mutableMapOf<String, ByteArray>()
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
                                    if (e.size <= 1_500_000) images[e.name] = zis.readBytes()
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
            val cover = images.entries.firstOrNull { (k, _) ->
                val kl = k.lowercase()
                (coverHint.isNotBlank() && kl.contains(coverHint.lowercase())) || kl.contains("cover")
            }?.value ?: images.values.maxByOrNull { it.size }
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
