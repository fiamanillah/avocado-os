package com.avocado.companion.data.local

import android.content.Context
import android.net.Uri
import com.avocado.companion.data.sync.DeviceSettingsSnapshot
import com.avocado.companion.data.sync.DeviceStatsSummary
import com.avocado.companion.data.sync.DeviceStatus
import com.avocado.companion.data.sync.KoSyncConfig
import com.avocado.companion.data.sync.PendingClipDelete
import com.avocado.companion.data.sync.RemoteFsItem
import org.json.JSONArray
import org.json.JSONObject

data class ReaderPrefs(
    val themeId: String = "PAPER",
    val fontSizeSp: Float = 18f,
    val lineHeightMult: Float = 1.55f,
    val useSerif: Boolean = true,
    val fontId: String = "SERIF", // SERIF | LITERARY | SANS | MONO
    val marginMode: Int = 1, // 0=Compact, 1=Balanced, 2=Wide
    val justified: Boolean = false,
    val pagedMode: Boolean = true,
    val keepScreenOn: Boolean = true,
    val volumeKeysTurn: Boolean = false,
    val brightness: Float = -1f, // <0 uses system brightness
    val warmTint: Float = 0f, // 0f..0.45f Night Light amber filter
    val showRunningHeader: Boolean = true,
    val showTimeLeft: Boolean = true
)

data class ReaderBookmark(
    val chapterIdx: Int,
    val paraIdx: Int,
    val label: String,
    val createdTs: Long
)

/**
 * Typed SharedPreferences store backing device connection settings, offline caches,
 * reader typography/bookmarks, and queued offline highlight deletions.
 */
class CompanionPrefs(context: Context) {
    private val prefs = context.getSharedPreferences("avocado_prefs", Context.MODE_PRIVATE)

    private fun encryptSecret(plain: String): String? {
        if (plain.isEmpty()) return ""
        return runCatching {
            val alias = "avocado_prefs_secret_v1"
            val ks = java.security.KeyStore.getInstance("AndroidKeyStore").apply { load(null) }
            val key = (ks.getKey(alias, null) as? javax.crypto.SecretKey) ?: run {
                val gen = javax.crypto.KeyGenerator.getInstance(android.security.keystore.KeyProperties.KEY_ALGORITHM_AES, "AndroidKeyStore")
                gen.init(
                    android.security.keystore.KeyGenParameterSpec.Builder(
                        alias,
                        android.security.keystore.KeyProperties.PURPOSE_ENCRYPT or android.security.keystore.KeyProperties.PURPOSE_DECRYPT
                    )
                        .setBlockModes(android.security.keystore.KeyProperties.BLOCK_MODE_GCM)
                        .setEncryptionPaddings(android.security.keystore.KeyProperties.ENCRYPTION_PADDING_NONE)
                        .setKeySize(256)
                        .build()
                )
                gen.generateKey()
            }
            val cipher = javax.crypto.Cipher.getInstance("AES/GCM/NoPadding")
            cipher.init(javax.crypto.Cipher.ENCRYPT_MODE, key)
            val iv = android.util.Base64.encodeToString(cipher.iv, android.util.Base64.NO_WRAP)
            val ct = android.util.Base64.encodeToString(cipher.doFinal(plain.toByteArray(Charsets.UTF_8)), android.util.Base64.NO_WRAP)
            "encv1:$iv:$ct"
        }.getOrNull()
    }

    private fun putEncryptedSecret(ed: android.content.SharedPreferences.Editor, key: String, plain: String) {
        if (plain.isEmpty()) {
            ed.putString(key, "")
            return
        }
        val enc = encryptSecret(plain)
        if (enc != null) ed.putString(key, enc)
        else ed.remove(key)
    }

    private fun decryptSecret(stored: String?): String {
        val raw = stored.orEmpty()
        if (!raw.startsWith("encv1:")) return raw
        val parts = raw.split(':', limit = 3)
        if (parts.size != 3) return ""
        return runCatching {
            val ks = java.security.KeyStore.getInstance("AndroidKeyStore").apply { load(null) }
            val key = ks.getKey("avocado_prefs_secret_v1", null) as? javax.crypto.SecretKey ?: return@runCatching ""
            val cipher = javax.crypto.Cipher.getInstance("AES/GCM/NoPadding")
            val iv = android.util.Base64.decode(parts[1], android.util.Base64.NO_WRAP)
            val ct = android.util.Base64.decode(parts[2], android.util.Base64.NO_WRAP)
            cipher.init(javax.crypto.Cipher.DECRYPT_MODE, key, javax.crypto.spec.GCMParameterSpec(128, iv))
            String(cipher.doFinal(ct), Charsets.UTF_8)
        }.getOrDefault("")
    }

    var wifiUrl: String
        get() = prefs.getString("wifi_url", "http://192.168.4.1:8080") ?: "http://192.168.4.1:8080"
        set(v) = prefs.edit().putString("wifi_url", v).apply()

    var wifiToken: String
        get() = decryptSecret(prefs.getString("wifi_token", ""))
        set(v) {
            val ed = prefs.edit()
            putEncryptedSecret(ed, "wifi_token", v)
            ed.apply()
        }

    var usbTreeUri: Uri?
        get() = prefs.getString("usb_tree_uri", null)?.let { Uri.parse(it) }
        set(v) = prefs.edit().putString("usb_tree_uri", v?.toString()).apply()

    var localFolderUri: Uri?
        get() = prefs.getString("local_library_tree_uri", null)?.let { Uri.parse(it) }
        set(v) = prefs.edit().putString("local_library_tree_uri", v?.toString()).apply()

    var lastSyncTs: Long
        get() = prefs.getLong("cache_last_sync_ts", 0L)
        set(v) = prefs.edit().putLong("cache_last_sync_ts", v).apply()

    var lastSyncRev: Int
        get() = prefs.getInt("cache_sync_rev", 0)
        set(v) = prefs.edit().putInt("cache_sync_rev", v).apply()

    var lastBootId: Long
        get() = prefs.getLong("cache_boot_id", 0L)
        set(v) = prefs.edit().putLong("cache_boot_id", v).apply()

    var lastBooksSig: String
        get() = prefs.getString("cache_books_sig", "") ?: ""
        set(v) = prefs.edit().putString("cache_books_sig", v).apply()

    var lastStateSig: String
        get() = prefs.getString("cache_state_sig", "") ?: ""
        set(v) = prefs.edit().putString("cache_state_sig", v).apply()

    var lastClipSig: String
        get() = prefs.getString("cache_clip_sig", "") ?: ""
        set(v) = prefs.edit().putString("cache_clip_sig", v).apply()

    var lastStatsSig: String
        get() = prefs.getString("cache_stats_sig", "") ?: ""
        set(v) = prefs.edit().putString("cache_stats_sig", v).apply()

    var lastPushedCategoriesSig: String
        get() = prefs.getString("cache_pushed_cats_sig", "") ?: ""
        set(v) = prefs.edit().putString("cache_pushed_cats_sig", v).apply()

    var lightSyncOnly: Boolean
        get() = prefs.getBoolean("sync_light_only", true)
        set(v) = prefs.edit().putBoolean("sync_light_only", v).apply()

    var lastDeviceWorkspace: String
        get() = prefs.getString("ui_device_workspace", "Books & Sync") ?: "Books & Sync"
        set(v) = prefs.edit().putString("ui_device_workspace", v).apply()

    val companionDeviceId: String
        get() {
            val existing = prefs.getString("companion_device_id", null)
            if (!existing.isNullOrBlank()) return existing
            val id = java.util.UUID.randomUUID().toString().replace("-", "").take(16)
            prefs.edit().putString("companion_device_id", id).apply()
            return id
        }

    fun loadKoSyncConfig(): KoSyncConfig = KoSyncConfig(
        enabled = prefs.getBoolean("kosync_enabled", false),
        serverUrl = prefs.getString("kosync_url", "https://sync.koreader.rocks") ?: "https://sync.koreader.rocks",
        user = prefs.getString("kosync_user", "").orEmpty(),
        pass = decryptSecret(prefs.getString("kosync_pass", "")),
        matchByFilename = prefs.getBoolean("kosync_match_filename", false)
    )

    fun saveKoSyncConfig(cfg: KoSyncConfig): List<String> {
        val hist = loadKoSyncUrlHistory()
        val updatedHist = (listOf(cfg.serverUrl.trim().trimEnd('/')) + hist)
            .filter { it.isNotBlank() }
            .distinct()
            .take(5)
        val ed = prefs.edit()
            .putBoolean("kosync_enabled", cfg.enabled)
            .putString("kosync_url", cfg.serverUrl)
            .putString("kosync_user", cfg.user)
            .putBoolean("kosync_match_filename", cfg.matchByFilename)
            .putString("kosync_url_history", updatedHist.joinToString("\n"))
        putEncryptedSecret(ed, "kosync_pass", cfg.pass)
        ed.apply()
        return updatedHist
    }

    fun loadKoSyncUrlHistory(): List<String> =
        prefs.getString("kosync_url_history", "https://sync.koreader.rocks")
            .orEmpty().split("\n").map { it.trim() }.filter { it.isNotEmpty() }.distinct()

    fun loadCachedKoHashes(): MutableMap<String, String> {
        val map = mutableMapOf<String, String>()
        prefs.all.forEach { (k, v) ->
            if (k.startsWith("kh_") && v is String && v.isNotBlank()) {
                map[k.removePrefix("kh_")] = v
            }
        }
        return map
    }

    fun getCachedKoHash(relPath: String): String =
        prefs.getString("kh_$relPath", "").orEmpty()

    fun saveCachedKoHash(relPath: String, hash: String) {
        prefs.edit().putString("kh_$relPath", hash).apply()
    }

    fun moveCachedKoHash(oldRelPath: String, newRelPath: String) {
        if (oldRelPath == newRelPath) return
        val existing = getCachedKoHash(oldRelPath)
        if (existing.isNotBlank()) {
            prefs.edit()
                .putString("kh_$newRelPath", existing)
                .remove("kh_$oldRelPath")
                .apply()
        }
    }

    fun loadPendingDeviceBookDeletes(): Set<String> {
        val raw = prefs.getString("pending_device_book_deletes", "").orEmpty()
        if (raw.isBlank()) return emptySet()
        return raw.lineSequence().map { it.trim() }.filter { it.isNotBlank() }.toCollection(linkedSetOf())
    }

    fun enqueuePendingDeviceBookDeletes(relPaths: Collection<String>) {
        if (relPaths.isEmpty()) return
        val cur = loadPendingDeviceBookDeletes().toMutableSet()
        cur.addAll(relPaths.map { it.trim() }.filter { it.isNotBlank() })
        prefs.edit().putString("pending_device_book_deletes", cur.joinToString("\n")).apply()
    }

    fun removePendingDeviceBookDeletes(relPaths: Collection<String>) {
        if (relPaths.isEmpty()) return
        val cur = loadPendingDeviceBookDeletes().toMutableSet()
        if (cur.removeAll(relPaths.toSet())) {
            prefs.edit().putString("pending_device_book_deletes", cur.joinToString("\n")).apply()
        }
    }

    // ---- Reader Position & Preferences ----

    fun saveReaderPosition(relPath: String, chapterIdx: Int, pct: Int, paraIdx: Int, chapterFrac: Float) {
        prefs.edit().putString("reader_pos_$relPath", "$chapterIdx|$pct|$paraIdx|$chapterFrac").apply()
    }

    fun getSavedReaderParagraphIfCurrent(relPath: String, ch: Int, pct: Int): Int? {
        val raw = prefs.getString("reader_pos_$relPath", null) ?: return null
        val parts = raw.split('|')
        if (parts.size < 3) return null
        val savedCh = parts[0].toIntOrNull() ?: return null
        val savedPct = parts[1].toIntOrNull() ?: return null
        val savedPara = parts[2].toIntOrNull() ?: return null
        return if (savedCh == ch && savedPct == pct) savedPara else null
    }

    fun getSavedReaderFracIfCurrent(relPath: String, ch: Int, pct: Int): Float? {
        val raw = prefs.getString("reader_pos_$relPath", null) ?: return null
        val parts = raw.split('|')
        if (parts.size < 4) return null
        val savedCh = parts[0].toIntOrNull() ?: return null
        val savedPct = parts[1].toIntOrNull() ?: return null
        val savedFrac = parts[3].toFloatOrNull() ?: return null
        return if (savedCh == ch && savedPct == pct) savedFrac else null
    }

    fun clearReaderPosition(relPath: String) {
        prefs.edit().remove("reader_pos_$relPath").apply()
    }

    fun clearBookSyncPrefs(relPath: String) {
        prefs.edit()
            .remove("reader_pos_$relPath")
            .remove("rbmk_$relPath")
            .remove("hlc_$relPath")
            .apply()
    }

    fun loadReaderPrefs(): ReaderPrefs {
        val serif = prefs.getBoolean("rp_serif", true)
        return ReaderPrefs(
            themeId = prefs.getString("rp_theme", "PAPER") ?: "PAPER",
            fontSizeSp = prefs.getFloat("rp_font_sp", 18f),
            lineHeightMult = prefs.getFloat("rp_line_h", 1.55f),
            useSerif = serif,
            fontId = prefs.getString("rp_font_id", if (serif) "SERIF" else "SANS") ?: "SERIF",
            marginMode = prefs.getInt("rp_margin", 1),
            justified = prefs.getBoolean("rp_justify", false),
            pagedMode = prefs.getBoolean("rp_paged", true),
            keepScreenOn = prefs.getBoolean("rp_keep_on", true),
            volumeKeysTurn = prefs.getBoolean("rp_vol_turn", false),
            brightness = prefs.getFloat("rp_bright", -1f),
            warmTint = prefs.getFloat("rp_warm_tint", 0f),
            showRunningHeader = prefs.getBoolean("rp_running_hdr", true),
            showTimeLeft = prefs.getBoolean("rp_time_left", true)
        )
    }

    fun saveReaderPrefs(rp: ReaderPrefs) {
        prefs.edit()
            .putString("rp_theme", rp.themeId)
            .putFloat("rp_font_sp", rp.fontSizeSp)
            .putFloat("rp_line_h", rp.lineHeightMult)
            .putBoolean("rp_serif", rp.useSerif)
            .putString("rp_font_id", rp.fontId)
            .putInt("rp_margin", rp.marginMode)
            .putBoolean("rp_justify", rp.justified)
            .putBoolean("rp_paged", rp.pagedMode)
            .putBoolean("rp_keep_on", rp.keepScreenOn)
            .putBoolean("rp_vol_turn", rp.volumeKeysTurn)
            .putFloat("rp_bright", rp.brightness)
            .putFloat("rp_warm_tint", rp.warmTint)
            .putBoolean("rp_running_hdr", rp.showRunningHeader)
            .putBoolean("rp_time_left", rp.showTimeLeft)
            .apply()
    }

    fun loadHighlightInks(relPath: String): Map<String, String> {
        val raw = prefs.getString("hlc_$relPath", null) ?: return emptyMap()
        return runCatching {
            val obj = JSONObject(raw)
            val map = LinkedHashMap<String, String>()
            obj.keys().forEach { k ->
                val v = obj.optString(k, "")
                if (v.isNotBlank()) map[k] = v
            }
            map
        }.getOrDefault(emptyMap())
    }

    fun saveHighlightInk(relPath: String, cleanText: String, inkId: String) {
        val normKey = cleanText.trim().take(48)
        if (normKey.isBlank()) return
        val existing = loadHighlightInks(relPath).toMutableMap()
        existing[normKey] = inkId
        // Keep bounded per book
        while (existing.size > 200) {
            val firstKey = existing.keys.firstOrNull() ?: break
            existing.remove(firstKey)
        }
        val obj = JSONObject()
        existing.forEach { (k, v) -> obj.put(k, v) }
        prefs.edit().putString("hlc_$relPath", obj.toString()).apply()
    }

    fun loadBookmarks(relPath: String): List<ReaderBookmark> {
        val raw = prefs.getString("rbmk_$relPath", null) ?: return emptyList()
        return runCatching {
            val arr = JSONArray(raw)
            (0 until arr.length()).map { i ->
                val o = arr.getJSONObject(i)
                ReaderBookmark(
                    chapterIdx = o.optInt("ch", 0),
                    paraIdx = o.optInt("p", 0),
                    label = o.optString("lbl", ""),
                    createdTs = o.optLong("ts", 0L)
                )
            }
        }.getOrDefault(emptyList())
    }

    fun saveBookmarks(relPath: String, list: List<ReaderBookmark>) {
        val arr = JSONArray()
        list.forEach { b ->
            arr.put(JSONObject().apply {
                put("ch", b.chapterIdx)
                put("p", b.paraIdx)
                put("lbl", b.label)
                put("ts", b.createdTs)
            })
        }
        prefs.edit().putString("rbmk_$relPath", arr.toString()).apply()
    }

    // ---- Offline Clipping Deletes Queue ----

    private val clipDeleteLock = Any()

    fun loadPendingClipDeletes(): MutableList<PendingClipDelete> = synchronized(clipDeleteLock) {
        val raw = prefs.getString("pending_clip_deletes", null) ?: return mutableListOf()
        return runCatching {
            val arr = JSONArray(raw)
            MutableList(arr.length()) { i ->
                val o = arr.getJSONObject(i)
                PendingClipDelete(
                    bookRelPath = o.optString("rel"),
                    chapterIdx = o.optInt("ch", -1),
                    text = o.optString("text"),
                    highlightIdx = o.optInt("idx", 0)
                )
            }
        }.getOrDefault(mutableListOf())
    }

    fun savePendingClipDeletes(list: List<PendingClipDelete>) = synchronized(clipDeleteLock) {
        val arr = JSONArray()
        for (d in list) {
            arr.put(JSONObject().apply {
                put("rel", d.bookRelPath)
                put("ch", d.chapterIdx)
                put("text", d.text)
                put("idx", d.highlightIdx)
            })
        }
        prefs.edit().putString("pending_clip_deletes", arr.toString()).apply()
    }

    fun enqueuePendingClipDelete(item: PendingClipDelete) = synchronized(clipDeleteLock) {
        val list = loadPendingClipDeletes()
        if (list.none { it.bookRelPath == item.bookRelPath && it.chapterIdx == item.chapterIdx && it.text == item.text }) {
            list += item
            savePendingClipDeletes(list)
        }
    }

    fun removePendingClipDeletes(completed: Collection<PendingClipDelete>) = synchronized(clipDeleteLock) {
        if (completed.isEmpty()) return@synchronized
        val current = loadPendingClipDeletes()
        val remaining = current.filterNot { item ->
            completed.any { it.bookRelPath == item.bookRelPath && it.chapterIdx == item.chapterIdx && it.text == item.text }
        }
        savePendingClipDeletes(remaining)
    }

    // ---- Cached Device State / Settings / Media ----

    fun saveCachedDeviceStatus(st: DeviceStatus, ts: Long) {
        prefs.edit()
            .putLong("cache_last_sync_ts", ts)
            .putInt("cache_battery", st.battery)
            .putInt("cache_books_count", st.booksCount)
            .putInt("cache_today_min", st.todayMin)
            .putInt("cache_streak", st.streak)
            .putString("cache_mode", st.mode)
            .apply()
    }

    fun loadCachedDeviceStatus(): DeviceStatus {
        if (lastSyncTs == 0L) return DeviceStatus()
        return DeviceStatus(
            connected = false,
            transportLabel = "Offline · Cached Snapshot",
            mode = prefs.getString("cache_mode", "").orEmpty(),
            battery = prefs.getInt("cache_battery", -1),
            booksCount = prefs.getInt("cache_books_count", 0),
            todayMin = prefs.getInt("cache_today_min", 0),
            streak = prefs.getInt("cache_streak", 0)
        )
    }

    fun saveCachedSettings(s: DeviceSettingsSnapshot) {
        runCatching {
            val o = JSONObject().apply {
                put("fl_enabled", s.flEnabled)
                put("fl_brightness", s.flBrightness)
                put("fl_warmth", s.flWarmth)
                put("refresh_mode", s.refreshMode)
                put("full_refresh_interval", s.fullRefreshInterval)
                put("sleep_style", s.sleepStyle)
                put("selected_wallpaper", s.selectedWallpaper)
                put("lock_show_clock", s.lockShowClock)
                put("lock_show_progress", s.lockShowProgress)
                put("lock_show_owner", s.lockShowOwner)
                put("lock_show_battery", s.lockShowBattery)
                put("owner_name", s.ownerName)
                put("owner_contact", s.ownerContact)
                put("owner_message", s.ownerMessage)
                put("reading_font", s.readingFont)
                put("ui_font", s.uiFont)
                put("daily_goal_min", s.dailyGoalMin)
                put("yearly_book_goal", s.yearlyBookGoal)
                put("standby_min", s.standbyMin)
                put("poweroff_min", s.poweroffMin)
                put("face_down_sleep", s.faceDownSleep)
                put("cpu_mode", s.cpuMode)
                put("kosync_enabled", s.kosyncEnabled)
                put("kosync_url", s.kosyncUrl)
                put("kosync_user", s.kosyncUser)
                put("kosync_match_filename", s.kosyncMatchFilename)
                put("available_fonts", JSONArray(s.availableFonts))
                put("available_wallpapers", JSONArray(s.availableWallpapers))
                put("available_dicts", JSONArray(s.availableDicts))
            }
            prefs.edit().putString("cache_settings_json", o.toString()).apply()
        }
    }

    fun loadCachedSettings(): DeviceSettingsSnapshot? {
        val raw = prefs.getString("cache_settings_json", null) ?: return null
        return runCatching {
            val o = JSONObject(raw)
            fun arr(key: String): List<String> {
                val a = o.optJSONArray(key) ?: return emptyList()
                return (0 until a.length()).mapNotNull { a.optString(it).takeIf(String::isNotBlank) }
            }
            DeviceSettingsSnapshot(
                flEnabled = o.optBoolean("fl_enabled", true),
                flBrightness = o.optInt("fl_brightness", 35),
                flWarmth = o.optInt("fl_warmth", 45),
                refreshMode = o.optInt("refresh_mode", 1),
                fullRefreshInterval = o.optInt("full_refresh_interval", 8),
                sleepStyle = o.optInt("sleep_style", 0),
                selectedWallpaper = o.optString("selected_wallpaper", ""),
                lockShowClock = o.optBoolean("lock_show_clock", true),
                lockShowProgress = o.optBoolean("lock_show_progress", true),
                lockShowOwner = o.optBoolean("lock_show_owner", false),
                lockShowBattery = o.optBoolean("lock_show_battery", true),
                ownerName = o.optString("owner_name", ""),
                ownerContact = o.optString("owner_contact", ""),
                ownerMessage = o.optString("owner_message", ""),
                readingFont = o.optString("reading_font", "UnifiedReader-AllInOne.ttf"),
                uiFont = o.optString("ui_font", "NotoSans-Regular.ttf"),
                dailyGoalMin = o.optInt("daily_goal_min", 30),
                yearlyBookGoal = o.optInt("yearly_book_goal", 24),
                standbyMin = o.optInt("standby_min", 5),
                poweroffMin = o.optInt("poweroff_min", 60),
                faceDownSleep = o.optBoolean("face_down_sleep", true),
                cpuMode = o.optInt("cpu_mode", 0),
                kosyncEnabled = o.optBoolean("kosync_enabled", false),
                kosyncUrl = o.optString("kosync_url", "https://sync.koreader.rocks"),
                kosyncUser = o.optString("kosync_user", ""),
                kosyncMatchFilename = o.optBoolean("kosync_match_filename", false),
                availableFonts = arr("available_fonts"),
                availableWallpapers = arr("available_wallpapers"),
                availableDicts = arr("available_dicts")
            )
        }.getOrNull()
    }

    fun saveCachedStatsSummary(s: DeviceStatsSummary?) {
        if (s == null) {
            prefs.edit().remove("cache_stats_summary").apply()
            return
        }
        runCatching {
            val o = JSONObject().apply {
                put("today_minutes", s.todayMinutes)
                put("today_pages", s.todayPages)
                put("week_minutes", s.weekMinutes)
                put("month_minutes", s.monthMinutes)
                put("total_minutes", s.totalMinutes)
                put("total_pages", s.totalPages)
                put("avg_week_minutes", s.avgWeekMinutes)
                put("current_streak", s.currentStreak)
                put("longest_streak", s.longestStreak)
                put("active_days", s.activeDays)
                put("books_finished_year", s.booksFinishedYear)
                put("books_finished_total", s.booksFinishedTotal)
                put("daily_goal_min", s.dailyGoalMin)
                put("yearly_book_goal", s.yearlyBookGoal)
            }
            prefs.edit().putString("cache_stats_summary", o.toString()).apply()
        }
    }

    fun loadCachedStatsSummary(): DeviceStatsSummary? {
        val raw = prefs.getString("cache_stats_summary", null) ?: return null
        return runCatching {
            val o = JSONObject(raw)
            DeviceStatsSummary(
                todayMinutes = o.optInt("today_minutes", 0),
                todayPages = o.optInt("today_pages", 0),
                weekMinutes = o.optInt("week_minutes", 0),
                monthMinutes = o.optInt("month_minutes", 0),
                totalMinutes = o.optInt("total_minutes", 0),
                totalPages = o.optInt("total_pages", 0),
                avgWeekMinutes = o.optInt("avg_week_minutes", 0),
                currentStreak = o.optInt("current_streak", 0),
                longestStreak = o.optInt("longest_streak", 0),
                activeDays = o.optInt("active_days", 0),
                booksFinishedYear = o.optInt("books_finished_year", 0),
                booksFinishedTotal = o.optInt("books_finished_total", 0),
                dailyGoalMin = o.optInt("daily_goal_min", 30),
                yearlyBookGoal = o.optInt("yearly_book_goal", 24)
            )
        }.getOrNull()
    }

    fun saveCachedMediaList(key: String, list: List<RemoteFsItem>) {
        runCatching {
            val a = JSONArray()
            list.forEach { item ->
                a.put(JSONObject().apply {
                    put("name", item.name)
                    put("isDir", item.isDir)
                    put("kb", item.kb)
                })
            }
            prefs.edit().putString(key, a.toString()).apply()
        }
    }

    fun loadCachedHlSigs(): MutableMap<String, String> {
        val raw = prefs.getString("cache_book_hl_sigs", null) ?: return mutableMapOf()
        return runCatching {
            val o = JSONObject(raw)
            val map = mutableMapOf<String, String>()
            o.keys().forEach { k ->
                val v = o.optString(k, "")
                if (v.isNotBlank()) map[k] = v
            }
            map
        }.getOrDefault(mutableMapOf())
    }

    fun saveCachedHlSigs(map: Map<String, String>) {
        val o = JSONObject()
        map.forEach { (k, v) -> if (v.isNotBlank()) o.put(k, v) }
        prefs.edit().putString("cache_book_hl_sigs", o.toString()).apply()
    }

    fun loadCachedMediaList(key: String): List<RemoteFsItem> {
        val raw = prefs.getString(key, null) ?: return emptyList()
        return runCatching {
            val a = JSONArray(raw)
            (0 until a.length()).map { i ->
                val o = a.getJSONObject(i)
                RemoteFsItem(
                    name = o.optString("name", ""),
                    isDir = o.optBoolean("isDir", false),
                    kb = o.optLong("kb", 0L)
                )
            }.filter { it.name.isNotBlank() }
        }.getOrDefault(emptyList())
    }
}
