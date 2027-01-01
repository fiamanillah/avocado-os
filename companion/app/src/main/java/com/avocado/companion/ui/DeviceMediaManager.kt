package com.avocado.companion.ui

import android.content.ContentValues
import android.content.Context
import android.net.Uri
import android.os.Environment
import android.provider.MediaStore
import android.provider.OpenableColumns
import androidx.compose.ui.graphics.ImageBitmap
import com.avocado.companion.data.local.BookDao
import com.avocado.companion.data.sync.DeviceSettingsSnapshot
import com.avocado.companion.data.sync.DeviceTransport
import com.avocado.companion.engine.EpubOptimizer
import com.avocado.companion.engine.MediaImageDecoder
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.delay
import kotlinx.coroutines.sync.Mutex
import kotlinx.coroutines.sync.withLock
import kotlinx.coroutines.withContext
import java.io.File

/**
 * Manages e-reader wallpapers, screenshots, generic asset uploads, thumbnail decoding,
 * and downloads/shares to Android storage while throttling concurrent ESP32 downloads.
 */
internal class DeviceMediaManager(
    private val context: Context,
    private val transportProvider: () -> DeviceTransport
) {
    private val mediaFetchMutex = Mutex()

    suspend fun loadMediaPreviewBitmap(
        root: String,
        fileName: String,
        sizeHintKb: Long = 0L,
        maxDim: Int = 720,
        forceRefresh: Boolean = false
    ): ImageBitmap? {
        return MediaImageDecoder.loadOrDecode(
            context = context,
            cacheKey = "${root}_$fileName",
            sizeHintKb = sizeHintKb,
            maxDim = maxDim,
            forceRefresh = forceRefresh
        ) {
            mediaFetchMutex.withLock {
                val bytes = transportProvider().downloadFsBytes(root, fileName)
                delay(40L)
                bytes
            }
        }
    }

    suspend fun sendOptimizedWallpaper(
        uri: Uri,
        activateNow: Boolean,
        isConnected: Boolean,
        onBusy: (String?) -> Unit,
        onSettingsUpdated: (DeviceSettingsSnapshot) -> Unit,
        onRefreshWallpapers: () -> Unit,
        onToast: (String) -> Unit
    ) {
        if (!isConnected) {
            onToast("Connect to Metalio E-Ink 4 Plus before uploading wallpaper")
            return
        }
        onBusy("Optimizing sleep screen (684×1216 E-Ink)...")
        val origName = queryDisplayName(context, uri) ?: "sleep_${System.currentTimeMillis()}.jpg"
        val isPng = origName.endsWith(".png", ignoreCase = true)
        val ext = if (isPng) ".png" else ".jpg"
        val rawName = origName.substringBeforeLast('.') + ext
        val tmpSrc = File(context.cacheDir, "src_${System.currentTimeMillis()}_$origName")
        val tmpFile = File(context.cacheDir, "${System.currentTimeMillis()}_$rawName")
        try {
            withContext(Dispatchers.IO) {
                context.contentResolver.openInputStream(uri)?.use { inp ->
                    tmpSrc.outputStream().use { out -> inp.copyTo(out) }
                } ?: error("Cannot read image")
            }
            val optBytes = EpubOptimizer.optimizeWallpaperFileForEink(tmpSrc, isPng = isPng)
            withContext(Dispatchers.IO) { tmpFile.writeBytes(optBytes) }
            val tr = transportProvider()
            val (ok, msg) = tr.uploadFile("wallpapers", "", rawName, tmpFile)
            if (ok && activateNow) {
                tr.saveSettings(mapOf("selected_wallpaper" to rawName, "sleep_style" to "1"))
                delay(250L)
            }
            if (ok) {
                MediaImageDecoder.evict(context, "wallpapers_$rawName")
                onRefreshWallpapers()
            }
            tr.fetchSettings()?.let(onSettingsUpdated)
            onToast(if (ok) "Sleep screen uploaded: $rawName" else "Upload failed: $msg")
        } finally {
            tmpSrc.delete()
            tmpFile.delete()
            onBusy(null)
        }
    }

    suspend fun uploadGenericAsset(
        uri: Uri,
        dest: String,
        onBusy: (String?) -> Unit,
        onSettingsUpdated: (DeviceSettingsSnapshot) -> Unit,
        onRefreshWallpapers: () -> Unit,
        onRefreshScreenshots: () -> Unit,
        onToast: (String) -> Unit
    ) {
        val name = queryDisplayName(context, uri) ?: "asset_${System.currentTimeMillis()}"
        onBusy("Uploading $name to /$dest/...")
        val tmpFile = File(context.cacheDir, "${System.currentTimeMillis()}_$name")
        try {
            runCatching {
                withContext(Dispatchers.IO) {
                    context.contentResolver.openInputStream(uri)?.use { inp ->
                        tmpFile.outputStream().use { out -> inp.copyTo(out) }
                    } ?: error("Cannot open file")
                }
                val tr = transportProvider()
                val (ok, msg) = tr.uploadFile(dest, "", name, tmpFile)
                if (ok) {
                    if (dest == "wallpapers") {
                        MediaImageDecoder.evict(context, "wallpapers_$name")
                        onRefreshWallpapers()
                    } else if (dest == "screenshots") {
                        MediaImageDecoder.evict(context, "screenshots_$name")
                        onRefreshScreenshots()
                    }
                    delay(200L)
                }
                tr.fetchSettings()?.let(onSettingsUpdated)
                onToast(if (ok) "Uploaded $name" else "Failed: $msg")
            }.onFailure {
                onToast("Upload error: ${it.message}")
            }
        } finally {
            tmpFile.delete()
            onBusy(null)
        }
    }

    suspend fun saveImageToPhoneGallery(
        root: String,
        fileName: String,
        onBusy: (String?) -> Unit,
        onToast: (String) -> Unit,
        onSavedUri: ((Uri) -> Unit)? = null
    ) {
        onBusy("Saving $fileName to Phone Gallery...")
        val bytes = mediaFetchMutex.withLock {
            transportProvider().downloadFsBytes(root, fileName)
        }
        if (bytes == null || bytes.isEmpty()) {
            onBusy(null)
            onToast("Failed to download $fileName")
            return
        }
        val mime = mimeTypeForFileName(fileName)
        val savedUri = withContext(Dispatchers.IO) {
            runCatching {
                val values = ContentValues().apply {
                    put(MediaStore.Images.Media.DISPLAY_NAME, fileName)
                    put(MediaStore.Images.Media.MIME_TYPE, mime)
                    put(MediaStore.Images.Media.RELATIVE_PATH, "${Environment.DIRECTORY_PICTURES}/AvocadoCompanion")
                }
                val uri = context.contentResolver.insert(MediaStore.Images.Media.EXTERNAL_CONTENT_URI, values)
                    ?: return@runCatching null
                context.contentResolver.openOutputStream(uri)?.use { it.write(bytes) }
                uri
            }.getOrNull()
        }
        onBusy(null)
        if (savedUri != null) {
            onToast("Saved to Pictures/AvocadoCompanion/$fileName")
            onSavedUri?.invoke(savedUri)
        } else {
            onToast("Failed saving image to MediaStore")
        }
    }

    suspend fun saveFileToDownloads(
        root: String,
        remotePath: String,
        onBusy: (String?) -> Unit,
        onToast: (String) -> Unit
    ) {
        val fileName = remotePath.substringAfterLast('/').ifBlank { "download.bin" }
        onBusy("Downloading $fileName...")
        val bytes = mediaFetchMutex.withLock {
            transportProvider().downloadFsBytes(root, remotePath)
        }
        if (bytes == null || bytes.isEmpty()) {
            onBusy(null)
            onToast("Failed to download $fileName")
            return
        }
        val saved = withContext(Dispatchers.IO) {
            runCatching {
                val values = ContentValues().apply {
                    put(MediaStore.Downloads.DISPLAY_NAME, fileName)
                    put(MediaStore.Downloads.MIME_TYPE, mimeTypeForFileName(fileName))
                    put(MediaStore.Downloads.RELATIVE_PATH, "${Environment.DIRECTORY_DOWNLOADS}/AvocadoCompanion")
                }
                val uri = context.contentResolver.insert(MediaStore.Downloads.EXTERNAL_CONTENT_URI, values)
                    ?: return@runCatching false
                context.contentResolver.openOutputStream(uri)?.use { it.write(bytes) }
                true
            }.getOrDefault(false)
        }
        onBusy(null)
        onToast(if (saved) "Saved to Downloads/AvocadoCompanion/$fileName" else "Failed to save $fileName")
    }

    suspend fun clearLocalMediaCache(bookDao: BookDao) = withContext(Dispatchers.IO) {
        MediaImageDecoder.clearMemoryCache()
        File(context.filesDir, "media_cache").deleteRecursively()
        File(context.filesDir, "book_covers").deleteRecursively()
        val all = bookDao.getAll()
        if (all.isNotEmpty()) {
            bookDao.upsertAll(all.map { it.copy(localCoverPath = "") })
        }
    }

    companion object {
        fun mimeTypeForFileName(fileName: String): String {
            val lower = fileName.lowercase()
            return when {
                lower.endsWith(".png") -> "image/png"
                lower.endsWith(".bmp") -> "image/bmp"
                lower.endsWith(".jpg") || lower.endsWith(".jpeg") -> "image/jpeg"
                lower.endsWith(".epub") -> "application/epub+zip"
                lower.endsWith(".ttf") || lower.endsWith(".otf") -> "font/ttf"
                lower.endsWith(".txt") || lower.endsWith(".tsv") || lower.endsWith(".md") -> "text/plain"
                lower.endsWith(".json") -> "application/json"
                else -> "application/octet-stream"
            }
        }

        fun queryDisplayName(ctx: Context, uri: Uri): String? =
            ctx.contentResolver.query(uri, arrayOf(OpenableColumns.DISPLAY_NAME), null, null, null)?.use { c ->
                if (!c.moveToFirst()) return@use null
                val raw = c.getString(0)?.trim().orEmpty()
                val leaf = raw.substringAfterLast('/').substringAfterLast('\\')
                leaf.replace(Regex("[^a-zA-Z0-9._ -]"), "_").takeIf { it.isNotBlank() && it != "." && it != ".." }
            }
    }
}
