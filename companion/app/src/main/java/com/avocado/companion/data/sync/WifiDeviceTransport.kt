package com.avocado.companion.data.sync

import android.net.Uri
import com.avocado.companion.data.local.BookEntity
import com.avocado.companion.data.local.ClippingEntity
import com.avocado.companion.data.local.DailyStatEntity
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.withContext
import kotlinx.serialization.json.Json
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

/**
 * HTTP transport speaking directly to the Metalio E-Ink 4 Plus local Web Manager API.
 */
class WifiDeviceTransport(
    private val baseUrlProvider: () -> String,
    private val tokenProvider: () -> String = { "" },
    private val clientProvider: () -> OkHttpClient = { DeviceDiscovery.sharedInternetClient() },
    private val onUnauthorized: () -> Unit = {}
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
                if (resp.code == 401) {
                    onUnauthorized()
                    throw PairingTokenRequiredException()
                }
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
                    streak = obj["streak"]?.jsonPrimitive?.intOrNull ?: 0,
                    syncRev = obj["sync_rev"]?.jsonPrimitive?.intOrNull ?: 0,
                    bootId = obj["boot_id"]?.jsonPrimitive?.longOrNull ?: 0L,
                    booksSig = obj["books_sig"]?.jsonPrimitive?.contentOrNull.orEmpty(),
                    stateSig = obj["state_sig"]?.jsonPrimitive?.contentOrNull.orEmpty(),
                    clipSig = obj["clip_sig"]?.jsonPrimitive?.contentOrNull.orEmpty(),
                    statsSig = obj["stats_sig"]?.jsonPrimitive?.contentOrNull.orEmpty()
                )
            }
        }
    }

    override suspend fun pairDevice(deviceId: String, deviceName: String): String? = withContext(Dispatchers.IO) {
        val url = "${baseUrl()}/api/pair?id=${enc(deviceId)}&name=${enc(deviceName)}"
        val body = postText(url, "") ?: return@withContext null
        val obj = runCatching { json.parseToJsonElement(body).jsonObject }.getOrNull() ?: return@withContext null
        obj["token"]?.jsonPrimitive?.contentOrNull?.takeIf { it.isNotBlank() }
    }

    override suspend fun forgetPairing(): Boolean = withContext(Dispatchers.IO) {
        postText("${baseUrl()}/api/pair/forget", "") != null
    }

    override suspend fun ping(): DeviceStatus? = pingResult().getOrNull()

    override suspend fun fetchSyncState(): DeviceSyncStateSnapshot? = withContext(Dispatchers.IO) {
        val body = getResult("${baseUrl()}/api/sync/state").getOrNull() ?: return@withContext null
        runCatching {
            val obj = json.parseToJsonElement(body).jsonObject
            val rows = obj["books"]?.jsonArray?.mapNotNull { el ->
                val o = el.jsonObject
                val rel = o["rel_path"]?.jsonPrimitive?.contentOrNull ?: return@mapNotNull null
                SyncStateBookRow(
                    relPath = rel,
                    bookHash = o["hash"]?.jsonPrimitive?.contentOrNull.orEmpty(),
                    progressPct = o["pct"]?.jsonPrimitive?.intOrNull ?: 0,
                    chapterIdx = o["ch"]?.jsonPrimitive?.intOrNull ?: 0,
                    pageIdx = o["pg"]?.jsonPrimitive?.intOrNull ?: 0,
                    finished = o["fin"]?.jsonPrimitive?.booleanOrNull ?: false,
                    readingSeconds = o["rsec"]?.jsonPrimitive?.longOrNull ?: 0L,
                    updatedTs = o["ts"]?.jsonPrimitive?.longOrNull ?: 0L,
                    highlightCount = o["hl"]?.jsonPrimitive?.intOrNull ?: 0,
                    bookmarkCount = o["bmk"]?.jsonPrimitive?.intOrNull ?: 0,
                    hlSig = o["hl_sig"]?.jsonPrimitive?.contentOrNull.orEmpty()
                )
            }.orEmpty()
            DeviceSyncStateSnapshot(
                syncRev = obj["sync_rev"]?.jsonPrimitive?.intOrNull ?: 0,
                bootId = obj["boot_id"]?.jsonPrimitive?.longOrNull ?: 0L,
                booksSig = obj["books_sig"]?.jsonPrimitive?.contentOrNull.orEmpty(),
                stateSig = obj["state_sig"]?.jsonPrimitive?.contentOrNull.orEmpty(),
                clipSig = obj["clip_sig"]?.jsonPrimitive?.contentOrNull.orEmpty(),
                statsSig = obj["stats_sig"]?.jsonPrimitive?.contentOrNull.orEmpty(),
                books = rows
            )
        }.getOrNull()
    }

    override suspend fun fetchSyncManifest(): List<ManifestBookRow>? = withContext(Dispatchers.IO) {
        val body = getResult("${baseUrl()}/api/sync/manifest").getOrNull() ?: return@withContext null
        TsvSyncCodec.parseSyncManifestTsv(body)
    }

    private fun parseLibraryJsonArray(body: String): List<BookEntity> {
        val arr = json.parseToJsonElement(body).jsonArray
        return arr.mapNotNull { el ->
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

    override suspend fun fetchLibraryResult(offset: Int, limit: Int): Result<List<BookEntity>> =
        withContext(Dispatchers.IO) {
            if (limit > 0) {
                val url = "${baseUrl()}/api/library?offset=$offset&limit=$limit"
                val body = getResult(url).getOrElse { return@withContext Result.failure(it) }
                return@withContext runCatching { parseLibraryJsonArray(body) }
            }
            // Page large full-library fetches so single requests do not hold device locks for seconds.
            val chunkSize = 40
            val out = ArrayList<BookEntity>()
            var curOff = offset.coerceAtLeast(0)
            while (true) {
                val url = "${baseUrl()}/api/library?offset=$curOff&limit=$chunkSize"
                val body = getResult(url).getOrElse { return@withContext Result.failure(it) }
                val page = runCatching { parseLibraryJsonArray(body) }.getOrElse { return@withContext Result.failure(it) }
                out += page
                if (page.size < chunkSize) break
                curOff += page.size
            }
            Result.success(out)
        }

    override suspend fun fetchLibrary(offset: Int, limit: Int): List<BookEntity> =
        fetchLibraryResult(offset, limit).getOrDefault(emptyList())

    private fun parseClippingsJson(body: String): List<ClippingEntity> {
        val arr = json.parseToJsonElement(body).jsonArray
        return arr.mapNotNull { el ->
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

    override suspend fun fetchClippingsResult(): Result<List<ClippingEntity>> = withContext(Dispatchers.IO) {
        val body = getResult("${baseUrl()}/api/clippings").getOrElse { return@withContext Result.failure(it) }
        runCatching { parseClippingsJson(body) }
    }

    override suspend fun fetchClippingsForBook(relPath: String): List<ClippingEntity> = withContext(Dispatchers.IO) {
        val body = getResult("${baseUrl()}/api/clippings?book=${enc(relPath)}").getOrNull()
            ?: return@withContext emptyList()
        runCatching { parseClippingsJson(body) }.getOrDefault(emptyList())
    }

    override suspend fun fetchClippings(): List<ClippingEntity> = fetchClippingsResult().getOrDefault(emptyList())

    override suspend fun fetchStatsResult(): Result<StatsSyncPayload> = withContext(Dispatchers.IO) {
        val body = getResult("${baseUrl()}/api/stats").getOrElse { return@withContext Result.failure(it) }
        runCatching {
            val obj = json.parseToJsonElement(body).jsonObject
            val days = obj["days"]?.jsonArray?.mapNotNull { el ->
                val o = el.jsonObject
                val dk = o["date"]?.jsonPrimitive?.contentOrNull ?: return@mapNotNull null
                DailyStatEntity(
                    dateKey = dk,
                    minutes = o["minutes"]?.jsonPrimitive?.intOrNull ?: 0,
                    pages = o["pages"]?.jsonPrimitive?.intOrNull ?: 0,
                    booksFinished = o["finished"]?.jsonPrimitive?.intOrNull ?: 0
                )
            }.orEmpty()
            val summary = DeviceStatsSummary(
                todayMinutes = obj["today_minutes"]?.jsonPrimitive?.intOrNull ?: 0,
                todayPages = obj["today_pages"]?.jsonPrimitive?.intOrNull ?: 0,
                weekMinutes = obj["week_minutes"]?.jsonPrimitive?.intOrNull ?: 0,
                monthMinutes = obj["month_minutes"]?.jsonPrimitive?.intOrNull ?: 0,
                totalMinutes = obj["total_minutes"]?.jsonPrimitive?.intOrNull ?: 0,
                totalPages = obj["total_pages"]?.jsonPrimitive?.intOrNull ?: 0,
                avgWeekMinutes = obj["avg_week_minutes"]?.jsonPrimitive?.intOrNull ?: 0,
                currentStreak = obj["current_streak"]?.jsonPrimitive?.intOrNull ?: 0,
                longestStreak = obj["longest_streak"]?.jsonPrimitive?.intOrNull ?: 0,
                activeDays = obj["active_days"]?.jsonPrimitive?.intOrNull ?: 0,
                booksFinishedYear = obj["books_finished_year"]?.jsonPrimitive?.intOrNull ?: 0,
                booksFinishedTotal = obj["books_finished_total"]?.jsonPrimitive?.intOrNull ?: 0,
                dailyGoalMin = obj["daily_goal_min"]?.jsonPrimitive?.intOrNull ?: 30,
                yearlyBookGoal = obj["yearly_book_goal"]?.jsonPrimitive?.intOrNull ?: 24
            )
            StatsSyncPayload(summary = summary, days = days)
        }
    }

    override suspend fun fetchStats(): List<DailyStatEntity> =
        fetchStatsResult().getOrNull()?.days.orEmpty()

    override suspend fun pushCategories(books: List<BookEntity>): Boolean = withContext(Dispatchers.IO) {
        val tsv = TsvSyncCodec.serializeCategoriesTsv(books)
        postText("${baseUrl()}/api/categories", tsv) != null
    }

    override suspend fun deleteClipping(
        bookRelPath: String,
        highlightIdx: Int,
        chapterIdx: Int,
        text: String
    ): Boolean =
        withContext(Dispatchers.IO) {
            val cleanText = text.replace('\r', ' ').replace('\n', ' ').replace('|', ' ').trim()
            val body = buildString {
                append("book=").append(bookRelPath).append('\n')
                append("idx=").append(highlightIdx).append('\n')
                if (chapterIdx >= 0) append("ch=").append(chapterIdx).append('\n')
                if (cleanText.isNotBlank()) append("text=").append(cleanText).append('\n')
            }
            runCatching {
                val req = reqBuilder("${baseUrl()}/api/clippings/delete")
                    .post(body.toRequestBody("text/plain; charset=utf-8".toMediaType()))
                    .build()
                http.newCall(req).execute().use { r ->
                    if (r.code == 401) onUnauthorized()
                    // 404 means the highlight is already absent on the device, so stop retrying.
                    r.isSuccessful || r.code == 404
                }
            }.getOrDefault(false)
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
                if (r.code == 401) onUnauthorized()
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
                if (r.code == 401) onUnauthorized()
                if (r.isSuccessful) r.body?.bytes() else null
            }
        }.getOrNull()
    }

    override suspend fun downloadFsToFile(root: String, path: String, destFile: File): Boolean = withContext(Dispatchers.IO) {
        runCatching {
            val url = "${baseUrl()}/api/fs/download?root=${enc(root)}&path=${enc(path)}"
            http.newCall(reqBuilder(url).build()).execute().use { r ->
                if (r.code == 401) onUnauthorized()
                if (!r.isSuccessful) return@use false
                val inp = r.body?.byteStream() ?: return@use false
                destFile.parentFile?.mkdirs()
                inp.use { src -> destFile.outputStream().use { dst -> src.copyTo(dst) } }
                destFile.exists() && destFile.length() > 0L
            }
        }.getOrDefault(false)
    }

    override suspend fun mkdir(root: String, dir: String): Boolean = withContext(Dispatchers.IO) {
        postText("${baseUrl()}/api/fs/mkdir?root=${enc(root)}&dir=${enc(dir)}", "") != null
    }

    override suspend fun deleteFs(root: String, path: String): Boolean = withContext(Dispatchers.IO) {
        postText("${baseUrl()}/api/fs/delete?root=${enc(root)}&path=${enc(path)}", "") != null
    }

    override suspend fun fetchSettings(): DeviceSettingsSnapshot? = withContext(Dispatchers.IO) {
        val body = getResult("${baseUrl()}/api/settings").getOrNull() ?: return@withContext null
        val obj = runCatching { json.parseToJsonElement(body).jsonObject }.getOrNull() ?: return@withContext null
        fun arr(k: String) = obj[k]?.jsonArray?.mapNotNull { it.jsonPrimitive.contentOrNull }.orEmpty()
        DeviceSettingsSnapshot(
            flEnabled = obj["fl_enabled"]?.jsonPrimitive?.booleanOrNull ?: true,
            flBrightness = obj["fl_brightness"]?.jsonPrimitive?.intOrNull ?: 35,
            flWarmth = obj["fl_warmth"]?.jsonPrimitive?.intOrNull ?: 45,
            refreshMode = obj["refresh_mode"]?.jsonPrimitive?.intOrNull ?: 1,
            fullRefreshInterval = obj["full_refresh_interval"]?.jsonPrimitive?.intOrNull ?: 8,
            sleepStyle = obj["sleep_style"]?.jsonPrimitive?.intOrNull ?: 0,
            selectedWallpaper = obj["selected_wallpaper"]?.jsonPrimitive?.contentOrNull.orEmpty(),
            lockShowClock = obj["lock_show_clock"]?.jsonPrimitive?.booleanOrNull ?: true,
            lockShowProgress = obj["lock_show_progress"]?.jsonPrimitive?.booleanOrNull ?: true,
            lockShowOwner = obj["lock_show_owner"]?.jsonPrimitive?.booleanOrNull ?: false,
            lockShowBattery = obj["lock_show_battery"]?.jsonPrimitive?.booleanOrNull ?: true,
            ownerName = obj["owner_name"]?.jsonPrimitive?.contentOrNull.orEmpty(),
            ownerContact = obj["owner_contact"]?.jsonPrimitive?.contentOrNull.orEmpty(),
            ownerMessage = obj["owner_message"]?.jsonPrimitive?.contentOrNull.orEmpty(),
            readingFont = obj["reading_font"]?.jsonPrimitive?.contentOrNull.orEmpty().ifBlank { "UnifiedReader-AllInOne.ttf" },
            uiFont = obj["ui_font"]?.jsonPrimitive?.contentOrNull.orEmpty().ifBlank { "NotoSans-Regular.ttf" },
            dailyGoalMin = obj["daily_goal_min"]?.jsonPrimitive?.intOrNull ?: 30,
            yearlyBookGoal = obj["yearly_book_goal"]?.jsonPrimitive?.intOrNull ?: 24,
            standbyMin = obj["standby_min"]?.jsonPrimitive?.intOrNull ?: 5,
            poweroffMin = obj["poweroff_min"]?.jsonPrimitive?.intOrNull ?: 60,
            faceDownSleep = obj["face_down_sleep"]?.jsonPrimitive?.booleanOrNull ?: true,
            cpuMode = obj["cpu_mode"]?.jsonPrimitive?.intOrNull ?: 0,
            kosyncEnabled = obj["kosync_enabled"]?.jsonPrimitive?.booleanOrNull ?: false,
            kosyncUrl = obj["kosync_url"]?.jsonPrimitive?.contentOrNull.orEmpty(),
            kosyncUser = obj["kosync_user"]?.jsonPrimitive?.contentOrNull.orEmpty(),
            kosyncMatchFilename = obj["kosync_match_filename"]?.jsonPrimitive?.booleanOrNull ?: false,
            availableFonts = arr("available_fonts"),
            availableWallpapers = arr("available_wallpapers"),
            availableDicts = arr("available_dicts")
        )
    }

    override suspend fun saveSettings(pairs: Map<String, String>): Boolean = withContext(Dispatchers.IO) {
        val body = pairs.entries.joinToString("\n") {
            val clean = it.value.replace('\r', ' ').replace('\n', ' ')
            "${it.key}=$clean"
        }
        postText("${baseUrl()}/api/settings", body) != null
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
        ch: Int?,
        pg: Int?,
        ts: Long,
        readingSeconds: Long,
        finished: Boolean,
        force: Boolean,
        chapterFrac: Float?
    ): Boolean = withContext(Dispatchers.IO) {
        val finVal = if (finished || pct >= 100) 1 else 0
        val fVal = if (force) 1 else 0
        val url = buildString {
            append("${baseUrl()}/api/sync/progress?book=${enc(bookRelPath)}&pct=$pct")
            if (ch != null) append("&ch=$ch")
            if (pg != null) append("&pg=$pg")
            if (chapterFrac != null) append("&cfrac=${String.format(java.util.Locale.US, "%.4f", chapterFrac.coerceIn(0f, 1f))}")
            append("&ts=$ts&rsec=$readingSeconds&fin=$finVal&force=$fVal")
        }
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

    override suspend fun fetchBookMetadataResult(relPath: String): Result<DeviceBookMeta?> =
        withContext(Dispatchers.IO) {
            val res = getResult("${baseUrl()}/api/book/meta?path=${enc(relPath)}")
            val body = res.getOrElse { return@withContext Result.failure(it) }
            val o = runCatching { json.parseToJsonElement(body).jsonObject }.getOrNull()
                ?: return@withContext Result.success(null)
            Result.success(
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
            )
        }

    override suspend fun fetchBookMetadata(relPath: String): DeviceBookMeta? =
        fetchBookMetadataResult(relPath).getOrNull()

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

    override suspend fun fetchBookCoverOutcome(relPath: String): CoverFetchOutcome = withContext(Dispatchers.IO) {
        runCatching {
            val url = "${baseUrl()}/api/book/cover?path=${enc(relPath)}"
            http.newCall(reqBuilder(url).build()).execute().use { r ->
                when {
                    r.code == 401 -> {
                        onUnauthorized()
                        CoverFetchOutcome.Error(PairingTokenRequiredException())
                    }
                    r.code == 429 -> CoverFetchOutcome.Error(TooManyRequestsException())
                    r.code == 404 -> CoverFetchOutcome.Missing
                    r.isSuccessful -> {
                        val bytes = r.body?.bytes()?.takeIf { it.size > 64 }
                        if (bytes != null) CoverFetchOutcome.Bytes(bytes) else CoverFetchOutcome.Missing
                    }
                    else -> CoverFetchOutcome.Error(java.io.IOException("HTTP ${r.code}"))
                }
            }
        }.getOrElse { CoverFetchOutcome.Error(it) }
    }

    override suspend fun fetchBookCoverBytes(relPath: String): ByteArray? =
        (fetchBookCoverOutcome(relPath) as? CoverFetchOutcome.Bytes)?.data

    private fun getResult(url: String): Result<String> = runCatching {
        http.newCall(reqBuilder(url).build()).execute().use { r ->
            when {
                r.code == 401 -> {
                    onUnauthorized()
                    throw PairingTokenRequiredException()
                }
                r.code == 429 -> throw TooManyRequestsException()
                !r.isSuccessful -> throw java.io.IOException("HTTP ${r.code}")
                else -> r.body?.string().orEmpty()
            }
        }
    }

    private fun get(url: String): String? = getResult(url).getOrNull()

    private fun postText(url: String, body: String): String? = runCatching {
        val req = reqBuilder(url)
            .post(body.toRequestBody("text/plain; charset=utf-8".toMediaType()))
            .build()
        http.newCall(req).execute().use { r ->
            if (r.code == 401) onUnauthorized()
            if (r.isSuccessful) r.body?.string().orEmpty() else null
        }
    }.getOrNull()

    override suspend fun fetchPlugins(): List<PluginInfoDto> = withContext(Dispatchers.IO) {
        val body = get("${baseUrl()}/api/plugins") ?: return@withContext emptyList()
        runCatching { json.decodeFromString<List<PluginInfoDto>>(body) }.getOrDefault(emptyList())
    }

    override suspend fun installPluginFromUrl(
        id: String,
        name: String,
        version: String,
        desc: String,
        elfUrl: String,
        expectedSha256: String,
        icon: String
    ): Boolean =
        withContext(Dispatchers.IO) {
            val cleanExpect = expectedSha256.trim().lowercase()
            val safeElfUrl = PosCodec.requireHttpsUnlessLan(elfUrl)
            if (safeElfUrl.isBlank()) return@withContext false
            if (!safeElfUrl.startsWith("https://", ignoreCase = true) && cleanExpect.length != 64) {
                return@withContext false
            }
            val elfBytes = runCatching {
                internetHttp.newCall(Request.Builder().url(safeElfUrl).build()).execute().use { r ->
                    if (r.isSuccessful) r.body?.bytes() else null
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
            val url = "${baseUrl()}/api/plugins/install?id=${enc(id)}&name=${enc(name)}&version=${enc(version)}&description=${enc(desc)}&icon=${enc(icon)}"
            runCatching {
                val req = reqBuilder(url)
                    .header("X-Avocado-Sha256", sha)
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
        val safeDlUrl = PosCodec.requireHttpsUnlessLan(dlUrl)
        if (safeDlUrl.isBlank()) return@withContext false to "Missing download URL"

        onStep("Downloading $tag…")
        val binBytes = runCatching {
            internetHttp.newCall(Request.Builder().url(safeDlUrl).build()).execute().use { r ->
                if (r.isSuccessful) r.body?.bytes() else null
            }
        }.getOrNull() ?: return@withContext false to "Firmware download failed"
        if (binBytes.size < 64 || binBytes[0] != 0xE9.toByte()) {
            return@withContext false to "Invalid ESP32 firmware binary"
        }
        val sha = PosCodec.sha256Hex(binBytes)

        onStep("Flashing $tag to e-reader…")
        val ok = runCatching {
            val req = reqBuilder("${baseUrl()}/api/ota?name=${enc("avocado-app-$tag.bin")}")
                .header("X-Avocado-Sha256", sha)
                .post(binBytes.toRequestBody("application/octet-stream".toMediaType()))
                .build()
            http.newCall(req).execute().use { r -> r.isSuccessful }
        }.getOrDefault(false)
        if (ok) true to "Staged $tag! Device rebooting." else false to "OTA upload rejected (check token/Wi-Fi)"
    }
}
