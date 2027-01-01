package com.avocado.companion.data.sync

import com.avocado.companion.data.local.BookEntity
import com.avocado.companion.data.local.ClippingEntity
import com.avocado.companion.data.local.DailyStatEntity
import java.io.File

data class DeviceStatus(
    val connected: Boolean = false,
    val transportLabel: String = "Offline",
    val mode: String = "",
    val battery: Int = -1,
    val booksCount: Int = 0,
    val todayMin: Int = 0,
    val streak: Int = 0,
    val syncRev: Int = 0,
    val bootId: Long = 0L,
    val booksSig: String = "",
    val stateSig: String = "",
    val clipSig: String = "",
    val statsSig: String = ""
)

data class SyncStateBookRow(
    val relPath: String,
    val bookHash: String,
    val progressPct: Int,
    val chapterIdx: Int,
    val pageIdx: Int,
    val finished: Boolean,
    val readingSeconds: Long,
    val updatedTs: Long,
    val highlightCount: Int,
    val bookmarkCount: Int,
    val hlSig: String
)

data class DeviceSyncStateSnapshot(
    val syncRev: Int = 0,
    val bootId: Long = 0L,
    val booksSig: String = "",
    val stateSig: String = "",
    val clipSig: String = "",
    val statsSig: String = "",
    val books: List<SyncStateBookRow> = emptyList()
)

data class ManifestBookRow(
    val relPath: String,
    val bookHash: String,
    val sizeBytes: Long,
    val mtimeSec: Long,
    val progressPct: Int,
    val chapterIdx: Int,
    val pageIdx: Int,
    val finished: Boolean,
    val readingSeconds: Long,
    val updatedTs: Long,
    val highlightCount: Int,
    val bookmarkCount: Int,
    val category: String
)

data class DeviceStatsSummary(
    val todayMinutes: Int = 0,
    val todayPages: Int = 0,
    val weekMinutes: Int = 0,
    val monthMinutes: Int = 0,
    val totalMinutes: Int = 0,
    val totalPages: Int = 0,
    val avgWeekMinutes: Int = 0,
    val currentStreak: Int = 0,
    val longestStreak: Int = 0,
    val activeDays: Int = 0,
    val booksFinishedYear: Int = 0,
    val booksFinishedTotal: Int = 0,
    val dailyGoalMin: Int = 30,
    val yearlyBookGoal: Int = 24
)

data class StatsSyncPayload(
    val summary: DeviceStatsSummary? = null,
    val days: List<DailyStatEntity> = emptyList()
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

@kotlinx.serialization.Serializable
data class PluginInfoDto(
    val id: String = "",
    val name: String = "",
    val version: String = "1.0.0",
    val description: String = "",
    val icon: String = "",
    val elf_url: String = "",
    val sha256: String = ""
)

data class PendingClipDelete(
    val bookRelPath: String,
    val chapterIdx: Int,
    val text: String,
    val highlightIdx: Int
)

fun parseWifiUrlAndToken(raw: String): Pair<String, String> {
    val trimmed = raw.trim()
    val qIdx = trimmed.indexOf('?')
    val base = (if (qIdx >= 0) trimmed.substring(0, qIdx) else trimmed).trimEnd('/')
    var token = ""
    if (qIdx >= 0 && qIdx + 1 < trimmed.length) {
        for (part in trimmed.substring(qIdx + 1).split('&')) {
            val eq = part.indexOf('=')
            if (eq > 0 && part.substring(0, eq).equals("token", ignoreCase = true)) {
                token = part.substring(eq + 1).trim()
                break
            }
        }
    }
    return base to token
}

class PairingTokenRequiredException(
    message: String = "Enter the 6-digit pairing PIN shown on your e-reader"
) : Exception(message)

class TooManyRequestsException(
    message: String = "E-reader is temporarily rate-limiting requests"
) : Exception(message)

sealed class CoverFetchOutcome {
    data class Bytes(val data: ByteArray) : CoverFetchOutcome()
    data object Missing : CoverFetchOutcome()
    data class Error(val cause: Throwable) : CoverFetchOutcome()
}

interface DeviceTransport {
    val label: String
    suspend fun ping(): DeviceStatus?
    suspend fun pingResult(): Result<DeviceStatus> =
        ping()?.let { Result.success(it) } ?: Result.failure(java.io.IOException("Device not reachable via $label"))
    suspend fun fetchSyncState(): DeviceSyncStateSnapshot? = null
    suspend fun fetchSyncManifest(): List<ManifestBookRow>? = null
    suspend fun fetchLibrary(offset: Int = 0, limit: Int = 20): List<BookEntity>
    suspend fun fetchLibraryResult(offset: Int = 0, limit: Int = 20): Result<List<BookEntity>> =
        runCatching { fetchLibrary(offset, limit) }
    suspend fun fetchClippings(): List<ClippingEntity>
    suspend fun fetchClippingsForBook(relPath: String): List<ClippingEntity> =
        fetchClippings().filter { it.bookRelPath == relPath }
    suspend fun fetchClippingsResult(): Result<List<ClippingEntity>> = Result.success(fetchClippings())
    suspend fun fetchStats(): List<DailyStatEntity> = emptyList()
    suspend fun fetchStatsResult(): Result<StatsSyncPayload> =
        runCatching { StatsSyncPayload(summary = null, days = fetchStats()) }
    suspend fun pushCategories(books: List<BookEntity>): Boolean
    suspend fun deleteClipping(
        bookRelPath: String,
        highlightIdx: Int,
        chapterIdx: Int = -1,
        text: String = ""
    ): Boolean
    suspend fun deleteBookSync(bookRelPath: String): Boolean
    suspend fun uploadFile(dest: String, subdir: String, fileName: String, file: File): Pair<Boolean, String>
    suspend fun listFs(root: String, dir: String): Pair<List<RemoteFsItem>, List<String>>
    suspend fun downloadFsBytes(root: String, path: String): ByteArray?
    suspend fun downloadFsToFile(root: String, path: String, destFile: File): Boolean
    suspend fun mkdir(root: String, dir: String): Boolean
    suspend fun deleteFs(root: String, path: String): Boolean
    suspend fun fetchSettings(): DeviceSettingsSnapshot?
    suspend fun saveSettings(pairs: Map<String, String>): Boolean
    suspend fun fetchBookKoSyncHashes(relPath: String): Pair<String, String>? = null
    suspend fun pushBookProgress(
        bookRelPath: String,
        pct: Int,
        ch: Int? = null,
        pg: Int? = null,
        ts: Long,
        readingSeconds: Long = 0L,
        finished: Boolean = false,
        force: Boolean = false,
        chapterFrac: Float? = null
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
    suspend fun fetchBookMetadataResult(relPath: String): Result<DeviceBookMeta?> =
        runCatching { fetchBookMetadata(relPath) }
    suspend fun pushBookMetadata(relPath: String, meta: DeviceBookMeta): Boolean = false
    suspend fun pushBookMetadataBatch(items: List<Pair<String, DeviceBookMeta>>): Boolean {
        var allOk = true
        for ((rel, meta) in items) {
            if (!pushBookMetadata(rel, meta)) allOk = false
        }
        return allOk
    }
    suspend fun fetchBookCoverBytes(relPath: String): ByteArray? = null
    suspend fun fetchBookCoverOutcome(relPath: String): CoverFetchOutcome {
        val bytes = runCatching { fetchBookCoverBytes(relPath) }.getOrElse { return CoverFetchOutcome.Error(it) }
        return if (bytes != null && bytes.size > 64) CoverFetchOutcome.Bytes(bytes) else CoverFetchOutcome.Missing
    }
    suspend fun fetchBookMetadataAndCover(relPath: String): Pair<DeviceBookMeta?, ByteArray?> =
        fetchBookMetadata(relPath) to fetchBookCoverBytes(relPath)
    suspend fun fetchPlugins(): List<PluginInfoDto> = emptyList()
    suspend fun installPluginFromUrl(
        id: String,
        name: String,
        version: String,
        desc: String,
        elfUrl: String,
        expectedSha256: String = "",
        icon: String = ""
    ): Boolean = false
    suspend fun removePlugin(id: String): Boolean = false
    suspend fun pairDevice(deviceId: String, deviceName: String): String? = null
    suspend fun forgetPairing(): Boolean = false
}
