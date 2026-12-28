package com.avocado.companion.data.sync

import android.content.Context
import android.net.Uri
import androidx.documentfile.provider.DocumentFile
import com.avocado.companion.data.local.BookEntity
import com.avocado.companion.data.local.ClippingEntity
import com.avocado.companion.data.local.DailyStatEntity
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.withContext
import kotlinx.serialization.Serializable
import kotlinx.serialization.json.Json
import kotlinx.serialization.json.JsonPrimitive
import kotlinx.serialization.json.booleanOrNull
import kotlinx.serialization.json.contentOrNull
import kotlinx.serialization.json.floatOrNull
import kotlinx.serialization.json.intOrNull
import kotlinx.serialization.json.jsonArray
import kotlinx.serialization.json.jsonObject
import kotlinx.serialization.json.jsonPrimitive
import kotlinx.serialization.json.longOrNull
import okhttp3.MediaType.Companion.toMediaType
import okhttp3.OkHttpClient
import okhttp3.Request
import okhttp3.RequestBody.Companion.asRequestBody
import okhttp3.RequestBody.Companion.toRequestBody
import java.io.File
import java.net.URLEncoder
import java.util.concurrent.TimeUnit

data class DeviceStatus(
    val connected: Boolean = false,
    val transportLabel: String = "Offline",
    val mode: String = "",
    val battery: Int = -1,
    val booksCount: Int = 0,
    val todayMin: Int = 0,
    val streak: Int = 0
)

data class DeviceSettingsSnapshot(
    val flEnabled: Boolean = true,
    val flBrightness: Int = 35,
    val flWarmth: Int = 45,
    val refreshMode: Int = 1,
    val fullRefreshInterval: Int = 8,
    val sleepStyle: Int = 0,
    val selectedWallpaper: String = "",
    val lockShowClock: Boolean = true,
    val lockShowProgress: Boolean = true,
    val lockShowOwner: Boolean = false,
    val lockShowBattery: Boolean = true,
    val ownerName: String = "",
    val ownerContact: String = "",
    val ownerMessage: String = "",
    val readingFont: String = "UnifiedReader-AllInOne.ttf",
    val uiFont: String = "NotoSans-Regular.ttf",
    val dailyGoalMin: Int = 30,
    val yearlyBookGoal: Int = 24,
    val standbyMin: Int = 5,
    val poweroffMin: Int = 60,
    val faceDownSleep: Boolean = true,
    val cpuMode: Int = 0,
    val kosyncEnabled: Boolean = false,
    val kosyncUrl: String = "https://sync.koreader.rocks",
    val kosyncUser: String = "",
    val kosyncMatchFilename: Boolean = false,
    val availableFonts: List<String> = emptyList(),
    val availableWallpapers: List<String> = emptyList(),
    val availableDicts: List<String> = emptyList()
)

data class RemoteFsItem(
    val name: String,
    val isDir: Boolean,
    val kb: Long
)

data class DeviceBookMeta(
    val title: String = "",
    val author: String = "",
    val language: String = "",
    val publisher: String = "",
    val publishYear: String = "",
    val isbn: String = "",
    val genresCsv: String = "",
    val series: String = "",
    val seriesIndex: Float = 0f,
    val estimatedPages: Int = 0,
    val description: String = ""
)

@Serializable
data class PluginInfoDto(
    val id: String = "",
    val name: String = "",
    val version: String = "1.0.0",
    val description: String = "",
    val elf_url: String = ""
)

fun parseWifiUrlAndToken(raw: String): Pair<String, String> {
    val trimmed = raw.trim()
    val qIdx = trimmed.indexOf('?')
    val base = (if (qIdx >= 0) trimmed.substring(0, qIdx) else trimmed).trimEnd('/')
    var tok = ""
    if (qIdx >= 0) {
        for (part in trimmed.substring(qIdx + 1).split('&')) {
            if (part.startsWith("token=")) {
                tok = part.removePrefix("token=").trim()
                break
            }
        }
    }
    return base to tok
}

class PairingTokenRequiredException : java.io.IOException("Pairing token required")

interface DeviceTransport {
    val label: String
    suspend fun ping(): DeviceStatus?
    suspend fun pingResult(): Result<DeviceStatus> =
        ping()?.let { Result.success(it) } ?: Result.failure(java.io.IOException("Device not reachable via $label"))
    suspend fun fetchLibrary(offset: Int = 0, limit: Int = 20): List<BookEntity>
    suspend fun fetchClippings(): List<ClippingEntity>
    suspend fun fetchClippingsResult(): Result<List<ClippingEntity>> = Result.success(fetchClippings())
    suspend fun fetchStats(): List<DailyStatEntity>
    suspend fun pushCategories(books: List<BookEntity>): Boolean
    suspend fun deleteClipping(bookRelPath: String, highlightIdx: Int): Boolean
    suspend fun deleteBookSync(bookRelPath: String): Boolean
    suspend fun uploadFile(dest: String, subdir: String, fileName: String, file: File): Pair<Boolean, String>
    suspend fun listFs(root: String, dir: String): Pair<List<RemoteFsItem>, List<String>>
    suspend fun downloadFsBytes(root: String, path: String): ByteArray?
    suspend fun mkdir(root: String, dir: String): Boolean
    suspend fun moveFs(root: String, src: String, dst: String): Boolean
    suspend fun deleteFs(root: String, path: String): Boolean
    suspend fun fetchSettings(): DeviceSettingsSnapshot?
    suspend fun saveSettings(pairs: Map<String, String>): Boolean
    suspend fun precacheAll(): Boolean
    suspend fun fetchBookKoSyncHashes(relPath: String): Pair<String, String>? = null
    suspend fun pushBookProgress(
        bookRelPath: String,
        pct: Int,
        ch: Int,
        pg: Int,
        ts: Long,
        readingSeconds: Long = 0L,
        finished: Boolean = false,
        force: Boolean = false
    ): Boolean = false
    suspend fun addClipping(
        bookRelPath: String,
        chapterIdx: Int,
        pageIdx: Int,
        text: String,
        note: String = "",
        createdTs: Long = System.currentTimeMillis() / 1000L
    ): Boolean = false
    suspend fun fetchBookMetadata(relPath: String): DeviceBookMeta? = null
    suspend fun pushBookMetadata(relPath: String, meta: DeviceBookMeta): Boolean = false
    suspend fun pushBookMetadataBatch(items: List<Pair<String, DeviceBookMeta>>): Boolean {
        var allOk = true
        for ((rel, meta) in items) {
            if (!pushBookMetadata(rel, meta)) allOk = false
        }
        return allOk
    }
    suspend fun fetchBookCoverBytes(relPath: String): ByteArray? = null
    suspend fun fetchBookMetadataAndCover(relPath: String): Pair<DeviceBookMeta?, ByteArray?> =
        fetchBookMetadata(relPath) to fetchBookCoverBytes(relPath)
    suspend fun fetchPlugins(): List<PluginInfoDto> = emptyList()
    suspend fun installPluginFromUrl(id: String, name: String, version: String, desc: String, elfUrl: String): Boolean = false
    suspend fun removePlugin(id: String): Boolean = false
}

class WifiDeviceTransport(
    private val baseUrlProvider: () -> String,
    private val tokenProvider: () -> String = { "" },
    private val clientProvider: () -> OkHttpClient = { DeviceDiscovery.sharedInternetClient() }
) : DeviceTransport {

    private val json = Json { ignoreUnknownKeys = true }
    private val http: OkHttpClient get() = clientProvider()
    private val internetHttp: OkHttpClient get() = DeviceDiscovery.sharedInternetClient()
    override val label: String get() = "Wi-Fi (${baseUrl()})"

    private fun baseUrl(): String = parseWifiUrlAndToken(baseUrlProvider()).first
    private fun activeToken(): String =
        tokenProvider().trim().ifBlank { parseWifiUrlAndToken(baseUrlProvider()).second }

    private fun reqBuilder(url: String): Request.Builder {
        val b = Request.Builder().url(url)
        val tok = activeToken()
        if (tok.isNotBlank()) b.header("X-Avocado-Token", tok)
        return b
    }
    private fun enc(s: String): String = URLEncoder.encode(s, "UTF-8")

    override suspend fun pingResult(): Result<DeviceStatus> = withContext(Dispatchers.IO) {
        runCatching {
            val req = reqBuilder("${baseUrl()}/api/status").get().build()
            http.newCall(req).execute().use { resp ->
                if (resp.code == 401) throw PairingTokenRequiredException()
                if (!resp.isSuccessful) error("HTTP ${resp.code} from ${baseUrl()}")
                val body = resp.body?.string().orEmpty()
                val obj = json.parseToJsonElement(body).jsonObject
                DeviceStatus(
                    connected = true,
                    transportLabel = "Wi-Fi · ${baseUrl()}",
                    mode = obj["mode"]?.jsonPrimitive?.contentOrNull.orEmpty(),
                    battery = obj["battery"]?.jsonPrimitive?.intOrNull ?: -1,
                    booksCount = obj["books"]?.jsonPrimitive?.intOrNull ?: 0,
                    todayMin = obj["today_min"]?.jsonPrimitive?.intOrNull ?: 0,
                    streak = obj["streak"]?.jsonPrimitive?.intOrNull ?: 0
                )
            }
        }
    }

    override suspend fun ping(): DeviceStatus? = pingResult().getOrNull()

    override suspend fun fetchLibrary(offset: Int, limit: Int): List<BookEntity> = withContext(Dispatchers.IO) {
        val url = if (limit > 0) "${baseUrl()}/api/library?offset=$offset&limit=$limit" else "${baseUrl()}/api/library"
        val body = get(url) ?: return@withContext emptyList()
        val arr = runCatching { json.parseToJsonElement(body).jsonArray }.getOrNull() ?: return@withContext emptyList()
        arr.mapNotNull { el ->
            val o = el.jsonObject
            val rel = o["rel_path"]?.jsonPrimitive?.contentOrNull ?: return@mapNotNull null
            BookEntity(
                relPath = rel,
                fileName = rel.substringAfterLast('/'),
                title = o["title"]?.jsonPrimitive?.contentOrNull.orEmpty().ifBlank { rel.substringAfterLast('/') },
                author = o["author"]?.jsonPrimitive?.contentOrNull.orEmpty().ifBlank { "Unknown Author" },
                category = o["category"]?.jsonPrimitive?.contentOrNull.orEmpty().ifBlank { "Uncategorized" },
                series = o["series"]?.jsonPrimitive?.contentOrNull.orEmpty(),
                seriesIndex = o["series_index"]?.jsonPrimitive?.floatOrNull ?: 0f,
                genresCsv = o["genres"]?.jsonPrimitive?.contentOrNull.orEmpty(),
                progressPct = o["progress_pct"]?.jsonPrimitive?.intOrNull ?: 0,
                chapterIdx = o["chapter_idx"]?.jsonPrimitive?.intOrNull ?: 0,
                pageIdx = o["page_idx"]?.jsonPrimitive?.intOrNull ?: 0,
                readingSeconds = o["reading_seconds"]?.jsonPrimitive?.longOrNull ?: 0L,
                finished = o["finished"]?.jsonPrimitive?.booleanOrNull ?: false,
                updatedTs = o["updated_ts"]?.jsonPrimitive?.longOrNull ?: 0L,
                bookmarkCount = o["bookmark_count"]?.jsonPrimitive?.intOrNull ?: 0,
                highlightCount = o["highlight_count"]?.jsonPrimitive?.intOrNull ?: 0,
                sizeBytes = o["size_bytes"]?.jsonPrimitive?.longOrNull ?: 0L,
                bookHash = o["hash"]?.jsonPrimitive?.contentOrNull.orEmpty(),
                onDevice = true
            )
        }
    }

    override suspend fun fetchClippingsResult(): Result<List<ClippingEntity>> = withContext(Dispatchers.IO) {
        val body = get("${baseUrl()}/api/clippings")
            ?: return@withContext Result.failure(java.io.IOException("Failed to fetch clippings"))
        runCatching {
            val arr = json.parseToJsonElement(body).jsonArray
            arr.mapNotNull { el ->
                val o = el.jsonObject
                val txt = o["text"]?.jsonPrimitive?.contentOrNull ?: return@mapNotNull null
                ClippingEntity(
                    bookRelPath = o["rel_path"]?.jsonPrimitive?.contentOrNull.orEmpty(),
                    bookTitle = o["book_title"]?.jsonPrimitive?.contentOrNull.orEmpty(),
                    chapterIdx = o["chapter_idx"]?.jsonPrimitive?.intOrNull ?: 0,
                    pageIdx = o["page_idx"]?.jsonPrimitive?.intOrNull ?: 0,
                    highlightIdx = o["highlight_idx"]?.jsonPrimitive?.intOrNull ?: 0,
                    text = txt,
                    note = o["note"]?.jsonPrimitive?.contentOrNull.orEmpty(),
                    createdTs = o["created_ts"]?.jsonPrimitive?.longOrNull ?: 0L,
                    updatedTs = o["updated_ts"]?.jsonPrimitive?.longOrNull ?: 0L,
                    source = "device"
                )
            }
        }
    }

    override suspend fun fetchClippings(): List<ClippingEntity> = fetchClippingsResult().getOrDefault(emptyList())

    override suspend fun fetchStats(): List<DailyStatEntity> = withContext(Dispatchers.IO) {
        val body = get("${baseUrl()}/api/stats") ?: return@withContext emptyList()
        val obj = runCatching { json.parseToJsonElement(body).jsonObject }.getOrNull() ?: return@withContext emptyList()
        val days = obj["days"]?.jsonArray ?: return@withContext emptyList()
        days.mapNotNull { el ->
            val o = el.jsonObject
            val dk = o["date"]?.jsonPrimitive?.contentOrNull ?: return@mapNotNull null
            DailyStatEntity(
                dateKey = dk,
                minutes = o["minutes"]?.jsonPrimitive?.intOrNull ?: 0,
                pages = o["pages"]?.jsonPrimitive?.intOrNull ?: 0,
                booksFinished = o["finished"]?.jsonPrimitive?.intOrNull ?: 0
            )
        }
    }

    override suspend fun pushCategories(books: List<BookEntity>): Boolean = withContext(Dispatchers.IO) {
        val tsv = TsvSyncCodec.serializeCategoriesTsv(books)
        postText("${baseUrl()}/api/categories", tsv) != null
    }

    override suspend fun deleteClipping(bookRelPath: String, highlightIdx: Int): Boolean =
        withContext(Dispatchers.IO) {
            postText("${baseUrl()}/api/clippings/delete?book=${enc(bookRelPath)}&idx=$highlightIdx", "") != null
        }

    override suspend fun deleteBookSync(bookRelPath: String): Boolean =
        withContext(Dispatchers.IO) {
            postText("${baseUrl()}/api/sync/delete-book-sync?book=${enc(bookRelPath)}", "") != null
        }

    override suspend fun uploadFile(
        dest: String,
        subdir: String,
        fileName: String,
        file: File
    ): Pair<Boolean, String> = withContext(Dispatchers.IO) {
        runCatching {
            val url = "${baseUrl()}/upload?dest=${enc(dest)}&subdir=${enc(subdir)}&name=${enc(fileName)}"
            val req = reqBuilder(url)
                .post(file.asRequestBody("application/octet-stream".toMediaType()))
                .build()
            http.newCall(req).execute().use { r ->
                r.isSuccessful to (r.body?.string().orEmpty())
            }
        }.getOrElse { false to (it.message ?: "Upload failed") }
    }

    override suspend fun listFs(root: String, dir: String): Pair<List<RemoteFsItem>, List<String>> =
        withContext(Dispatchers.IO) {
            val body = get("${baseUrl()}/api/fs/list?root=${enc(root)}&dir=${enc(dir)}")
                ?: return@withContext emptyList<RemoteFsItem>() to emptyList()
            val obj = runCatching { json.parseToJsonElement(body).jsonObject }.getOrNull()
                ?: return@withContext emptyList<RemoteFsItem>() to emptyList()
            val items = obj["items"]?.jsonArray?.mapNotNull { el ->
                val o = el.jsonObject
                RemoteFsItem(
                    name = o["name"]?.jsonPrimitive?.contentOrNull ?: return@mapNotNull null,
                    isDir = o["is_dir"]?.jsonPrimitive?.booleanOrNull ?: false,
                    kb = o["kb"]?.jsonPrimitive?.longOrNull ?: 0L
                )
            }.orEmpty()
            val folders = obj["all_folders"]?.jsonArray?.mapNotNull { it.jsonPrimitive.contentOrNull }.orEmpty()
            items to folders
        }

    override suspend fun downloadFsBytes(root: String, path: String): ByteArray? = withContext(Dispatchers.IO) {
        runCatching {
            val url = "${baseUrl()}/api/fs/download?root=${enc(root)}&path=${enc(path)}"
            http.newCall(reqBuilder(url).build()).execute().use { r ->
                if (r.isSuccessful) r.body?.bytes() else null
            }
        }.getOrNull()
    }

    override suspend fun mkdir(root: String, dir: String): Boolean = withContext(Dispatchers.IO) {
        postText("${baseUrl()}/api/fs/mkdir?root=${enc(root)}&dir=${enc(dir)}", "") != null
    }

    override suspend fun moveFs(root: String, src: String, dst: String): Boolean = withContext(Dispatchers.IO) {
        postText("${baseUrl()}/api/fs/move?root=${enc(root)}&src=${enc(src)}&dst=${enc(dst)}", "") != null
    }

    override suspend fun deleteFs(root: String, path: String): Boolean = withContext(Dispatchers.IO) {
        postText("${baseUrl()}/api/fs/delete?root=${enc(root)}&path=${enc(path)}", "") != null
    }

    override suspend fun fetchSettings(): DeviceSettingsSnapshot? = withContext(Dispatchers.IO) {
        val body = get("${baseUrl()}/api/settings") ?: return@withContext null
        val o = runCatching { json.parseToJsonElement(body).jsonObject }.getOrNull() ?: return@withContext null
        DeviceSettingsSnapshot(
            flEnabled = o["fl_enabled"]?.jsonPrimitive?.booleanOrNull ?: true,
            flBrightness = o["fl_brightness"]?.jsonPrimitive?.intOrNull ?: 35,
            flWarmth = o["fl_warmth"]?.jsonPrimitive?.intOrNull ?: 45,
            refreshMode = o["refresh_mode"]?.jsonPrimitive?.intOrNull ?: 1,
            fullRefreshInterval = o["full_refresh_interval"]?.jsonPrimitive?.intOrNull ?: 8,
            sleepStyle = o["sleep_style"]?.jsonPrimitive?.intOrNull ?: 0,
            selectedWallpaper = o["selected_wallpaper"]?.jsonPrimitive?.contentOrNull.orEmpty(),
            lockShowClock = o["lock_show_clock"]?.jsonPrimitive?.booleanOrNull ?: true,
            lockShowProgress = o["lock_show_progress"]?.jsonPrimitive?.booleanOrNull ?: true,
            lockShowOwner = o["lock_show_owner"]?.jsonPrimitive?.booleanOrNull ?: false,
            lockShowBattery = o["lock_show_battery"]?.jsonPrimitive?.booleanOrNull ?: true,
            ownerName = o["owner_name"]?.jsonPrimitive?.contentOrNull.orEmpty(),
            ownerContact = o["owner_contact"]?.jsonPrimitive?.contentOrNull.orEmpty(),
            ownerMessage = o["owner_message"]?.jsonPrimitive?.contentOrNull.orEmpty(),
            readingFont = o["reading_font"]?.jsonPrimitive?.contentOrNull.orEmpty(),
            uiFont = o["ui_font"]?.jsonPrimitive?.contentOrNull.orEmpty(),
            dailyGoalMin = o["daily_goal_min"]?.jsonPrimitive?.intOrNull ?: 30,
            yearlyBookGoal = o["yearly_book_goal"]?.jsonPrimitive?.intOrNull ?: 24,
            standbyMin = o["standby_min"]?.jsonPrimitive?.intOrNull ?: 5,
            poweroffMin = o["poweroff_min"]?.jsonPrimitive?.intOrNull ?: 60,
            faceDownSleep = o["face_down_sleep"]?.jsonPrimitive?.booleanOrNull ?: true,
            cpuMode = o["cpu_mode"]?.jsonPrimitive?.intOrNull ?: 0,
            kosyncEnabled = o["kosync_enabled"]?.jsonPrimitive?.booleanOrNull ?: false,
            kosyncUrl = o["kosync_url"]?.jsonPrimitive?.contentOrNull.orEmpty(),
            kosyncUser = o["kosync_user"]?.jsonPrimitive?.contentOrNull.orEmpty(),
            kosyncMatchFilename = o["kosync_match_filename"]?.jsonPrimitive?.booleanOrNull ?: false,
            availableFonts = o["available_fonts"]?.jsonArray?.mapNotNull { it.jsonPrimitive.contentOrNull }.orEmpty(),
            availableWallpapers = o["available_wallpapers"]?.jsonArray?.mapNotNull { it.jsonPrimitive.contentOrNull }.orEmpty(),
            availableDicts = o["available_dicts"]?.jsonArray?.mapNotNull { it.jsonPrimitive.contentOrNull }.orEmpty()
        )
    }

    override suspend fun saveSettings(pairs: Map<String, String>): Boolean = withContext(Dispatchers.IO) {
        val body = pairs.entries.joinToString("\n") { "${it.key}=${it.value.replace('\n', ' ')}" }
        postText("${baseUrl()}/api/settings", body) != null
    }

    override suspend fun precacheAll(): Boolean = withContext(Dispatchers.IO) {
        postText("${baseUrl()}/api/precache", "") != null
    }

    override suspend fun fetchBookKoSyncHashes(relPath: String): Pair<String, String>? =
        withContext(Dispatchers.IO) {
            val body = get("${baseUrl()}/api/book/hash?path=${enc(relPath)}") ?: return@withContext null
            val o = runCatching { json.parseToJsonElement(body).jsonObject }.getOrNull() ?: return@withContext null
            val pmd5 = o["partial_md5"]?.jsonPrimitive?.contentOrNull.orEmpty()
            val fmd5 = o["fn_md5"]?.jsonPrimitive?.contentOrNull.orEmpty()
            if (pmd5.isBlank() && fmd5.isBlank()) null else (pmd5 to fmd5)
        }

    override suspend fun pushBookProgress(
        bookRelPath: String,
        pct: Int,
        ch: Int,
        pg: Int,
        ts: Long,
        readingSeconds: Long,
        finished: Boolean,
        force: Boolean
    ): Boolean = withContext(Dispatchers.IO) {
        val finVal = if (finished || pct >= 100) 1 else 0
        val fVal = if (force) 1 else 0
        val url = "${baseUrl()}/api/sync/progress?book=${enc(bookRelPath)}&pct=$pct&ch=$ch&pg=$pg&ts=$ts&rsec=$readingSeconds&fin=$finVal&force=$fVal"
        postText(url, "") != null
    }

    override suspend fun addClipping(
        bookRelPath: String,
        chapterIdx: Int,
        pageIdx: Int,
        text: String,
        note: String,
        createdTs: Long
    ): Boolean = withContext(Dispatchers.IO) {
        fun flat(s: String) = s.replace('\r', ' ').replace('\n', ' ').trim()
        val body = buildString {
            append("book=").append(flat(bookRelPath)).append('\n')
            append("ch=").append(chapterIdx.coerceAtLeast(0)).append('\n')
            append("pg=").append(pageIdx.coerceAtLeast(0)).append('\n')
            append("ts=").append(createdTs.coerceAtLeast(1L)).append('\n')
            append("text=").append(flat(text)).append('\n')
            if (note.isNotBlank()) append("note=").append(flat(note)).append('\n')
        }
        postText("${baseUrl()}/api/clippings/add", body) != null
    }

    override suspend fun fetchBookMetadata(relPath: String): DeviceBookMeta? =
        withContext(Dispatchers.IO) {
            val body = get("${baseUrl()}/api/book/meta?path=${enc(relPath)}") ?: return@withContext null
            val o = runCatching { json.parseToJsonElement(body).jsonObject }.getOrNull() ?: return@withContext null
            DeviceBookMeta(
                title = o["title"]?.jsonPrimitive?.contentOrNull.orEmpty(),
                author = o["author"]?.jsonPrimitive?.contentOrNull.orEmpty(),
                language = o["language"]?.jsonPrimitive?.contentOrNull.orEmpty(),
                publisher = o["publisher"]?.jsonPrimitive?.contentOrNull.orEmpty(),
                publishYear = o["publish_year"]?.jsonPrimitive?.contentOrNull.orEmpty(),
                isbn = o["isbn"]?.jsonPrimitive?.contentOrNull.orEmpty(),
                genresCsv = o["genres"]?.jsonPrimitive?.contentOrNull.orEmpty(),
                series = o["series"]?.jsonPrimitive?.contentOrNull.orEmpty(),
                seriesIndex = o["series_index"]?.jsonPrimitive?.floatOrNull ?: 0f,
                estimatedPages = o["estimated_pages"]?.jsonPrimitive?.intOrNull ?: 0,
                description = o["description"]?.jsonPrimitive?.contentOrNull.orEmpty()
            )
        }

    override suspend fun pushBookMetadata(relPath: String, meta: DeviceBookMeta): Boolean =
        withContext(Dispatchers.IO) {
            fun clean(s: String) = s.replace('\n', ' ').replace('\r', ' ').replace('\t', ' ').trim()
            val lines = buildList {
                if (meta.title.isNotBlank()) add("title=${clean(meta.title)}")
                if (meta.author.isNotBlank() && meta.author != "Unknown Author") add("author=${clean(meta.author)}")
                if (meta.language.isNotBlank()) add("language=${clean(meta.language)}")
                if (meta.publisher.isNotBlank()) add("publisher=${clean(meta.publisher)}")
                if (meta.publishYear.isNotBlank()) add("publish_year=${clean(meta.publishYear)}")
                if (meta.isbn.isNotBlank()) add("isbn=${clean(meta.isbn)}")
                if (meta.genresCsv.isNotBlank()) add("genres=${clean(meta.genresCsv)}")
                if (meta.series.isNotBlank()) add("series=${clean(meta.series)}")
                if (meta.seriesIndex > 0f) add("series_index=${meta.seriesIndex}")
                if (meta.estimatedPages > 0) add("page_count=${meta.estimatedPages}")
                if (meta.description.isNotBlank()) add("description=${clean(meta.description).take(1400)}")
            }
            if (lines.isEmpty()) return@withContext true
            postText("${baseUrl()}/api/book/meta?path=${enc(relPath)}", lines.joinToString("\n")) != null
        }

    override suspend fun fetchBookCoverBytes(relPath: String): ByteArray? = withContext(Dispatchers.IO) {
        runCatching {
            val url = "${baseUrl()}/api/book/cover?path=${enc(relPath)}"
            http.newCall(reqBuilder(url).build()).execute().use { r ->
                if (r.isSuccessful) r.body?.bytes()?.takeIf { it.size > 64 } else null
            }
        }.getOrNull()
    }

    private fun get(url: String): String? = runCatching {
        http.newCall(reqBuilder(url).build()).execute().use { r ->
            if (r.isSuccessful) r.body?.string() else null
        }
    }.getOrNull()

    private fun postText(url: String, body: String): String? = runCatching {
        val req = reqBuilder(url)
            .post(body.toRequestBody("text/plain; charset=utf-8".toMediaType()))
            .build()
        http.newCall(req).execute().use { r ->
            if (r.isSuccessful) r.body?.string().orEmpty() else null
        }
    }.getOrNull()

    override suspend fun fetchPlugins(): List<PluginInfoDto> = withContext(Dispatchers.IO) {
        val body = get("${baseUrl()}/api/plugins") ?: return@withContext emptyList()
        runCatching { json.decodeFromString<List<PluginInfoDto>>(body) }.getOrDefault(emptyList())
    }

    override suspend fun installPluginFromUrl(id: String, name: String, version: String, desc: String, elfUrl: String): Boolean =
        withContext(Dispatchers.IO) {
            val elfBytes = runCatching {
                internetHttp.newCall(Request.Builder().url(elfUrl).build()).execute().use { r ->
                    if (r.isSuccessful) r.body?.bytes() else null
                }
            }.getOrNull() ?: return@withContext false
            val url = "${baseUrl()}/api/plugins/install?id=${enc(id)}&name=${enc(name)}&version=${enc(version)}&description=${enc(desc)}"
            runCatching {
                val req = reqBuilder(url)
                    .post(elfBytes.toRequestBody("application/octet-stream".toMediaType()))
                    .build()
                http.newCall(req).execute().use { r -> r.isSuccessful }
            }.getOrDefault(false)
        }

    override suspend fun removePlugin(id: String): Boolean = withContext(Dispatchers.IO) {
        postText("${baseUrl()}/api/plugins/remove?id=${enc(id)}", "") != null
    }

    suspend fun fetchGithubCatalog(): List<PluginInfoDto> = withContext(Dispatchers.IO) {
        val body = runCatching {
            internetHttp.newCall(
                Request.Builder().url("https://raw.githubusercontent.com/fiamanillah/avocado-os/main/plugins/plugins.json").build()
            ).execute().use { r -> if (r.isSuccessful) r.body?.string() else null }
        }.getOrNull() ?: return@withContext emptyList()
        val obj = runCatching { json.parseToJsonElement(body).jsonObject }.getOrNull() ?: return@withContext emptyList()
        val arr = obj["plugins"] ?: return@withContext emptyList()
        runCatching { json.decodeFromString<List<PluginInfoDto>>(arr.toString()) }.getOrDefault(emptyList())
    }

    suspend fun pushGithubOtaToDevice(onStep: (String) -> Unit): Pair<Boolean, String> = withContext(Dispatchers.IO) {
        onStep("Checking GitHub releases…")
        val relJson = runCatching {
            internetHttp.newCall(
                Request.Builder()
                    .url("https://api.github.com/repos/fiamanillah/avocado-os/releases/latest")
                    .header("User-Agent", "AvocadoCompanion")
                    .build()
            ).execute().use { r -> if (r.isSuccessful) r.body?.string() else null }
        }.getOrNull() ?: return@withContext false to "GitHub release check failed"
        val relObj = runCatching { json.parseToJsonElement(relJson).jsonObject }.getOrNull()
            ?: return@withContext false to "Invalid GitHub response"
        val tag = relObj["tag_name"]?.jsonPrimitive?.contentOrNull.orEmpty()
        val assets = relObj["assets"]?.jsonArray ?: return@withContext false to "No release assets"
        val appAsset = assets.firstOrNull {
            it.jsonObject["name"]?.jsonPrimitive?.contentOrNull.orEmpty().startsWith("avocado-app-")
        }?.jsonObject ?: return@withContext false to "No avocado-app-*.bin in $tag"
        val dlUrl = appAsset["browser_download_url"]?.jsonPrimitive?.contentOrNull.orEmpty()
        if (dlUrl.isBlank()) return@withContext false to "Missing download URL"

        onStep("Downloading $tag…")
        val binBytes = runCatching {
            internetHttp.newCall(Request.Builder().url(dlUrl).build()).execute().use { r ->
                if (r.isSuccessful) r.body?.bytes() else null
            }
        }.getOrNull() ?: return@withContext false to "Firmware download failed"

        onStep("Flashing $tag to e-reader…")
        val ok = runCatching {
            val req = reqBuilder("${baseUrl()}/api/ota?name=${enc("avocado-app-$tag.bin")}")
                .post(binBytes.toRequestBody("application/octet-stream".toMediaType()))
                .build()
            http.newCall(req).execute().use { r -> r.isSuccessful }
        }.getOrDefault(false)
        if (ok) true to "Staged $tag! Device rebooting." else false to "OTA upload rejected (check token/Wi-Fi)"
    }
}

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
        val bookCount = r.findFile("books")?.listFiles()?.count { it.isFile } ?: 0
        DeviceStatus(
            connected = true,
            transportLabel = "USB OTG · SD Mounted",
            mode = "USB Drive",
            battery = -1,
            booksCount = bookCount
        )
    }

    override suspend fun fetchLibrary(offset: Int, limit: Int): List<BookEntity> = withContext(Dispatchers.IO) {
        val r = rootDoc() ?: return@withContext emptyList()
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

        val booksDir = r.findFile("books") ?: return@withContext emptyList()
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

        sliced.map { (child, nm, rel) ->
            val hash = posHashForRel(rel, posMap)
            val pos = posMap[hash]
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
                bookHash = hash,
                onDevice = true
            )
        }
    }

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

    override suspend fun deleteClipping(bookRelPath: String, highlightIdx: Int): Boolean =
        withContext(Dispatchers.IO) {
            val r = rootDoc() ?: return@withContext false
            val norm = bookRelPath.replace('\\', '/').trimStart('/')
            val relHash = TsvSyncCodec.fnv1a64FilenameHex(norm)
            val baseHash = TsvSyncCodec.fnv1a64FilenameHex(norm.substringAfterLast('/'))
            val hash = if (findPath(r, "metalio/e-ink/settings/books/$relHash.pos") != null) relHash else baseHash
            val posDoc = findPath(r, "metalio/e-ink/settings/books/$hash.pos") ?: return@withContext false
            val raw = readText(posDoc) ?: return@withContext false
            var seen = 0
            val filtered = raw.lineSequence().filter { line ->
                val isHl = line.startsWith("highlight=") || line.startsWith("highlight_w=") || line.startsWith("highlight_c=")
                if (!isHl) true else (seen++ != highlightIdx)
            }.joinToString("\n") + "\n"
            val dir = findPath(r, "metalio/e-ink/settings/books") ?: return@withContext false
            writeText(dir, "$hash.pos", filtered)
        }

    override suspend fun deleteBookSync(bookRelPath: String): Boolean = withContext(Dispatchers.IO) {
        val r = rootDoc() ?: return@withContext false
        val norm = bookRelPath.replace('\\', '/').trimStart('/')
        val relHash = TsvSyncCodec.fnv1a64FilenameHex(norm)
        val baseHash = TsvSyncCodec.fnv1a64FilenameHex(norm.substringAfterLast('/'))
        var ok = false
        if (findPath(r, "metalio/e-ink/settings/books/$relHash.pos")?.delete() == true) ok = true
        if (baseHash != relHash && findPath(r, "metalio/e-ink/settings/books/$baseHash.pos")?.delete() == true) ok = true
        val sdrDir = bookRelPath.substringBeforeLast('.') + ".sdr"
        if (findPath(r, "books/$sdrDir")?.delete() == true) ok = true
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
        val safeId = id.filter { it.isLetterOrDigit() || it == '-' || it == '_' }
        if (safeId.isBlank()) return@withContext false
        val elfBytes = runCatching {
            DeviceDiscovery.sharedInternetClient().newCall(Request.Builder().url(elfUrl).build()).execute().use { resp ->
                if (resp.isSuccessful) resp.body?.bytes() else null
            }
        }.getOrNull() ?: return@withContext false
        if (elfBytes.size < 64 ||
            elfBytes[0] != 0x7f.toByte() || elfBytes[1] != 'E'.code.toByte() ||
            elfBytes[2] != 'L'.code.toByte() || elfBytes[3] != 'F'.code.toByte()
        ) return@withContext false
        val pdir = ensureDir(r, "apps/$safeId") ?: return@withContext false
        val mj = """{"id":${JsonPrimitive(safeId)},"name":${JsonPrimitive(name)},"version":${JsonPrimitive(version)},"description":${JsonPrimitive(desc)},"entry":"app.elf"}"""
        val okElf = runCatching {
            pdir.findFile("app.elf")?.delete()
            val ef = pdir.createFile("application/octet-stream", "app.elf") ?: return@runCatching false
            val out = context.contentResolver.openOutputStream(ef.uri) ?: return@runCatching false
            out.use { it.write(elfBytes) }
            true
        }.getOrDefault(false)
        okElf && writeText(pdir, "manifest.json", mj)
    }

    override suspend fun removePlugin(id: String): Boolean = withContext(Dispatchers.IO) {
        val r = rootDoc() ?: return@withContext false
        val safeId = id.filter { it.isLetterOrDigit() || it == '-' || it == '_' }
        if (safeId.isBlank()) return@withContext false
        findPath(r, "apps/$safeId")?.delete() == true
    }

    override suspend fun fetchBookKoSyncHashes(relPath: String): Pair<String, String>? =
        withContext(Dispatchers.IO) {
            val r = rootDoc() ?: return@withContext null
            val fileDoc = findPath(r, "books/$relPath") ?: return@withContext null
            val fnMd5 = TsvSyncCodec.md5Hex(fileDoc.name ?: relPath.substringAfterLast('/'))
            val partialMd5 = runCatching {
                context.contentResolver.openFileDescriptor(fileDoc.uri, "r")?.use { pfd ->
                    java.io.FileInputStream(pfd.fileDescriptor).channel.use { ch ->
                        val md = java.security.MessageDigest.getInstance("MD5")
                        val bb = java.nio.ByteBuffer.allocate(1024)
                        val size = ch.size()
                        for (i in -1..10) {
                            val off = if (i < 0) 0L else (1024L shl (2 * i))
                            if (off >= size) break
                            bb.clear()
                            ch.position(off)
                            val read = ch.read(bb)
                            if (read <= 0) break
                            md.update(bb.array(), 0, read)
                        }
                        md.digest().joinToString("") { "%02x".format(it) }
                    }
                }.orEmpty()
            }.getOrDefault("")
            partialMd5 to fnMd5
        }

    override suspend fun pushBookProgress(
        bookRelPath: String,
        pct: Int,
        ch: Int,
        pg: Int,
        ts: Long,
        readingSeconds: Long,
        finished: Boolean,
        force: Boolean
    ): Boolean = withContext(Dispatchers.IO) {
        val r = rootDoc() ?: return@withContext false
        val norm = bookRelPath.replace('\\', '/').trimStart('/')
        val fname = norm.substringAfterLast('/')
        val relHash = TsvSyncCodec.fnv1a64FilenameHex(norm)
        val baseHash = TsvSyncCodec.fnv1a64FilenameHex(fname)
        val booksDir = ensureDir(r, "metalio/e-ink/settings/books") ?: return@withContext false
        val hash = if (booksDir.findFile("$relHash.pos") != null || booksDir.findFile("$baseHash.pos") == null) relHash else baseHash
        val posDoc = booksDir.findFile("$hash.pos")
        val lines = readText(posDoc)?.lines()?.toMutableList() ?: mutableListOf(
            "path=/sdcard/books/$bookRelPath",
            "title=${fname.substringBeforeLast('.')}"
        )
        fun setKey(k: String, v: String) {
            val idx = lines.indexOfFirst { it.startsWith("$k=") }
            if (idx >= 0) lines[idx] = "$k=$v" else lines.add("$k=$v")
        }
        setKey("progress", pct.coerceIn(0, 100).toString())
        setKey("chapter", ch.coerceAtLeast(0).toString())
        setKey("page", pg.coerceAtLeast(0).toString())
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
        val relHash = TsvSyncCodec.fnv1a64FilenameHex(norm)
        val baseHash = TsvSyncCodec.fnv1a64FilenameHex(fname)
        val booksDir = ensureDir(r, "metalio/e-ink/settings/books") ?: return@withContext false
        val hash = if (booksDir.findFile("$relHash.pos") != null || booksDir.findFile("$baseHash.pos") == null) relHash else baseHash
        val posDoc = booksDir.findFile("$hash.pos")
        val lines = readText(posDoc)?.lines()?.toMutableList() ?: mutableListOf(
            "path=/sdcard/books/$bookRelPath",
            "title=${fname.substringBeforeLast('.')}"
        )
        val cleanText = text.replace('\r', ' ').replace('\n', ' ').replace('|', ' ').trim()
        if (cleanText.isBlank()) return@withContext false
        val dup = lines.any { it.startsWith("highlight") && it.endsWith("|$cleanText") }
        if (!dup) {
            lines.add("highlight_c=$chapterIdx|$pageIdx|0|-1|-1|$createdTs|$cleanText")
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
                                    coverHint = Regex("""<meta[^>]*name=["']cover["'][^>]*content=["']([^"']+)["']""", RegexOption.IGNORE_CASE)
                                        .find(opfXml)?.groupValues?.getOrNull(1).orEmpty()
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
                fun tag(t: String): String =
                    Regex("""<$t[^>]*>(.*?)</$t>""", setOf(RegexOption.IGNORE_CASE, RegexOption.DOT_MATCHES_ALL))
                        .find(opfXml)?.groupValues?.getOrNull(1)
                        ?.replace(Regex("<[^>]+>"), "")?.trim().orEmpty()
                val subjects = Regex("""<dc:subject[^>]*>(.*?)</dc:subject>""", setOf(RegexOption.IGNORE_CASE, RegexOption.DOT_MATCHES_ALL))
                    .findAll(opfXml).mapNotNull { it.groupValues[1].replace(Regex("<[^>]+>"), "").trim().takeIf(String::isNotBlank) }
                    .distinct().take(5).joinToString(", ")
                val rawId = tag("dc:identifier").removePrefix("urn:isbn:").removePrefix("isbn:")
                val meta = DeviceBookMeta(
                    title = tag("dc:title"),
                    author = tag("dc:creator"),
                    language = tag("dc:language"),
                    publisher = tag("dc:publisher"),
                    publishYear = tag("dc:date").take(4),
                    isbn = rawId,
                    genresCsv = subjects,
                    estimatedPages = ((totalHtmlBytes + 1399L) / 1400L).toInt().coerceAtLeast(1),
                    description = tag("dc:description").take(1400)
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
                                coverHint = Regex("""properties=["'][^"']*cover-image[^"']*["'][^>]*href=["']([^"']+)["']""", RegexOption.IGNORE_CASE)
                                    .find(xml)?.groupValues?.getOrNull(1)
                                    ?: Regex("""href=["']([^"']+)["'][^>]*properties=["'][^"']*cover-image[^"']*["']""", RegexOption.IGNORE_CASE)
                                        .find(xml)?.groupValues?.getOrNull(1)
                                    ?: ""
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
