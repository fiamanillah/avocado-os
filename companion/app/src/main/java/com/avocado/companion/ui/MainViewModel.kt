package com.avocado.companion.ui

import android.app.Application
import android.content.Context
import android.content.Intent
import android.net.Uri
import android.provider.OpenableColumns
import androidx.compose.ui.graphics.ImageBitmap
import androidx.lifecycle.AndroidViewModel
import androidx.lifecycle.viewModelScope
import com.avocado.companion.AvocadoApp
import com.avocado.companion.data.local.BookEntity
import com.avocado.companion.data.local.CategoryEntity
import com.avocado.companion.data.local.ClippingEntity
import com.avocado.companion.data.local.CompanionPrefs
import com.avocado.companion.data.local.DailyStatEntity
import com.avocado.companion.data.local.ReaderBookmark
import com.avocado.companion.data.local.ReaderPrefs
import com.avocado.companion.data.sync.BookSyncRepository
import com.avocado.companion.data.sync.DeviceDiscovery
import com.avocado.companion.data.sync.DeviceSettingsSnapshot
import com.avocado.companion.data.sync.DeviceStatus
import com.avocado.companion.data.sync.DeviceTransport
import com.avocado.companion.data.sync.KoSyncConfig
import com.avocado.companion.data.sync.LocalLibraryStore
import com.avocado.companion.data.sync.PairingTokenRequiredException
import com.avocado.companion.data.sync.PendingClipDelete
import com.avocado.companion.data.sync.PluginInfoDto
import com.avocado.companion.data.sync.RemoteFsItem
import com.avocado.companion.data.sync.TsvSyncCodec
import com.avocado.companion.data.sync.UsbHardwareProbe
import com.avocado.companion.data.sync.UsbOtgDeviceTransport
import com.avocado.companion.data.sync.WifiDeviceTransport
import com.avocado.companion.data.sync.parseWifiUrlAndToken
import com.avocado.companion.engine.EpubOptimizationOptions
import com.avocado.companion.engine.EpubOptimizer
import com.avocado.companion.engine.MediaImageDecoder
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.SharingStarted
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow
import kotlinx.coroutines.flow.stateIn
import kotlinx.coroutines.launch
import kotlinx.coroutines.sync.Mutex
import kotlinx.coroutines.sync.withLock
import kotlinx.coroutines.withContext
import org.json.JSONArray
import org.json.JSONObject
import java.io.File

enum class TransportMode { WIFI, USB_OTG }
enum class BookSort { RECENT, TITLE, PROGRESS, AUTHOR }

class MainViewModel(app: Application) : AndroidViewModel(app) {
    private val avocado = app as AvocadoApp
    private val db = avocado.db
    private val repo: BookSyncRepository = avocado.repo
    private val companionPrefs = CompanionPrefs(app)
    private val progressMutex = Mutex()

    val books: StateFlow<List<BookEntity>> = db.bookDao().observeAll()
        .stateIn(viewModelScope, SharingStarted.WhileSubscribed(5000), emptyList())

    val categories: StateFlow<List<CategoryEntity>> = db.categoryDao().observeAll()
        .stateIn(viewModelScope, SharingStarted.WhileSubscribed(5000), emptyList())

    val clippings: StateFlow<List<ClippingEntity>> = db.clippingDao().observeAll()
        .stateIn(viewModelScope, SharingStarted.WhileSubscribed(5000), emptyList())

    val dailyStats: StateFlow<List<DailyStatEntity>> = db.dailyStatDao().observeAll()
        .stateIn(viewModelScope, SharingStarted.WhileSubscribed(5000), emptyList())

    private val _wifiUrl = MutableStateFlow(companionPrefs.wifiUrl)
    val wifiUrl = _wifiUrl.asStateFlow()

    private val _usbTreeUri = MutableStateFlow(companionPrefs.usbTreeUri)
    val usbTreeUri = _usbTreeUri.asStateFlow()

    private val _localFolderUri = MutableStateFlow(companionPrefs.localFolderUri)
    val localFolderUri = _localFolderUri.asStateFlow()

    private val localLibraryStore = LocalLibraryStore(
        context = app,
        treeUriProvider = { _localFolderUri.value },
        coverCacheDir = avocado.coverCacheDir,
        tempDir = File(app.cacheDir, "local_scan"),
        localCacheDir = File(app.filesDir, "books")
    )

    private val _localFolderLabel = MutableStateFlow(localLibraryStore.folderDisplayName())
    val localFolderLabel = _localFolderLabel.asStateFlow()

    private val _transportMode = MutableStateFlow(TransportMode.WIFI)
    val transportMode = _transportMode.asStateFlow()

    private val _lastSyncTs = MutableStateFlow(companionPrefs.lastSyncTs)
    val lastSyncTs = _lastSyncTs.asStateFlow()

    private val _deviceStatus = MutableStateFlow(companionPrefs.loadCachedDeviceStatus())
    val deviceStatus = _deviceStatus.asStateFlow()

    private val _settings = MutableStateFlow<DeviceSettingsSnapshot?>(companionPrefs.loadCachedSettings())
    val settings = _settings.asStateFlow()

    private val _fsItems = MutableStateFlow<List<RemoteFsItem>>(emptyList())
    val fsItems = _fsItems.asStateFlow()

    private val _screenshots = MutableStateFlow(companionPrefs.loadCachedMediaList("cache_screenshots"))
    val screenshots = _screenshots.asStateFlow()

    private val _wallpapers = MutableStateFlow(companionPrefs.loadCachedMediaList("cache_wallpapers"))
    val wallpapers = _wallpapers.asStateFlow()

    private val _metadataProgress = MutableStateFlow<Pair<Int, Int>?>(null)
    val metadataProgress = _metadataProgress.asStateFlow()

    private val _savedKoSyncUrls = MutableStateFlow(companionPrefs.loadKoSyncUrlHistory())
    val savedKoSyncUrls = _savedKoSyncUrls.asStateFlow()

    private val _fsFolders = MutableStateFlow<List<String>>(emptyList())
    val fsFolders = _fsFolders.asStateFlow()

    private val _busyMessage = MutableStateFlow<String?>(null)
    val busyMessage = _busyMessage.asStateFlow()

    private val _syncStageLabel = MutableStateFlow<String?>(null)
    val syncStageLabel = _syncStageLabel.asStateFlow()

    private val _syncEtaSeconds = MutableStateFlow<Int?>(null)
    val syncEtaSeconds = _syncEtaSeconds.asStateFlow()

    private val _lightSyncOnly = MutableStateFlow(companionPrefs.lightSyncOnly)
    val lightSyncOnly = _lightSyncOnly.asStateFlow()

    private val _toastMessage = MutableStateFlow<String?>(null)
    val toastMessage = _toastMessage.asStateFlow()

    private val _autoDetectNote = MutableStateFlow("Tap Auto-Detect to find your Metalio E-Ink 4 Plus")
    val autoDetectNote = _autoDetectNote.asStateFlow()

    private val _isAutoDetecting = MutableStateFlow(false)
    val isAutoDetecting = _isAutoDetecting.asStateFlow()

    private val _usbHardware = MutableStateFlow(UsbHardwareProbe())
    val usbHardware = _usbHardware.asStateFlow()

    private val _koSyncConfig = MutableStateFlow(companionPrefs.loadKoSyncConfig())
    val koSyncConfig = _koSyncConfig.asStateFlow()

    private val _koSyncStatus = MutableStateFlow("")
    val koSyncStatus = _koSyncStatus.asStateFlow()

    private val _wifiToken = MutableStateFlow(companionPrefs.wifiToken)
    val wifiToken = _wifiToken.asStateFlow()

    private val _readerPrefs = MutableStateFlow(companionPrefs.loadReaderPrefs())
    val readerPrefs = _readerPrefs.asStateFlow()

    private val wifiTransport = WifiDeviceTransport(
        baseUrlProvider = { _wifiUrl.value },
        tokenProvider = { _wifiToken.value },
        clientProvider = { avocado.sharedDeviceClient() },
        onUnauthorized = {
            viewModelScope.launch {
                cancelBackgroundSync(silent = true)
                if (_wifiToken.value.trim().length >= 16) {
                    setWifiToken("")
                }
                _deviceStatus.value = _deviceStatus.value.copy(
                    connected = false,
                    transportLabel = "Pairing PIN required"
                )
            }
        }
    )
    private val usbTransport = UsbOtgDeviceTransport(app) { _usbTreeUri.value }

    private var connectJob: kotlinx.coroutines.Job? = null
    private var backgroundSyncJob: kotlinx.coroutines.Job? = null
    private var autoDetectJob: kotlinx.coroutines.Job? = null
    private var etaTickerJob: kotlinx.coroutines.Job? = null
    private val safScanMutex = kotlinx.coroutines.sync.Mutex()
    private val clipDeleteMutex = kotlinx.coroutines.sync.Mutex()
    @Volatile private var lastSafScanMs = 0L
    @Volatile private var lastEnrichAllAtMs = 0L

    init {
        (app as? com.avocado.companion.AvocadoApp)?.let { a ->
            a.wifiTokenProvider = { _wifiToken.value }
            a.wifiHostProvider = {
                runCatching { java.net.URI(parseWifiUrlAndToken(_wifiUrl.value).first).host.orEmpty() }.getOrDefault("")
            }
        }
        viewModelScope.launch(Dispatchers.IO) {
            _usbHardware.value = DeviceDiscovery.probeUsbHardware(app, _usbTreeUri.value)
            if (_localFolderUri.value != null) {
                safScanMutex.withLock {
                    try {
                        localLibraryStore.scanAndDiscover(
                            bookDao = db.bookDao(),
                            categoryDao = db.categoryDao(),
                            onProgress = ::setSyncProgress,
                            onSaveKoHash = { rel, h -> companionPrefs.saveCachedKoHash(rel, h) }
                        )
                        lastSafScanMs = System.currentTimeMillis()
                    } finally {
                        clearSyncProgress()
                    }
                }
            }
        }
        autoDetectDevice(silentIfNotFound = true)
    }

    fun activeTransport(): DeviceTransport =
        if (_transportMode.value == TransportMode.USB_OTG) usbTransport else wifiTransport

    fun coverUrlForBook(book: BookEntity): Any? {
        // 1. Always prefer locally cached cover (saved reader-first for instant offline access).
        // Do NOT expose live ESP32 /api/book/cover URLs directly to Coil scrolling grids (prevents burst ZIP stalls).
        if (book.localCoverPath.isNotBlank() && File(book.localCoverPath).let { it.exists() && it.length() > 64 }) {
            return File(book.localCoverPath)
        }
        // 2. Fallback to online cover only if no local cache is present
        if (book.coverUrl.isNotBlank()) return book.coverUrl
        return null
    }

    fun setLightSyncOnly(enabled: Boolean) {
        _lightSyncOnly.value = enabled
        companionPrefs.lightSyncOnly = enabled
        _toastMessage.value = if (enabled) {
            "Light Sync enabled (progress & metadata only)"
        } else {
            "Full Sync enabled (covers & EPUBs cached slowly in background)"
        }
    }

    private fun setSyncProgress(done: Int, total: Int, label: String, etaSec: Int?) {
        _syncStageLabel.value = label
        _metadataProgress.value = if (total > 0) done.coerceIn(0, total) to total else null
        if (etaSec != null && etaSec > 0) {
            _syncEtaSeconds.value = etaSec
            if (etaTickerJob?.isActive != true) {
                etaTickerJob = viewModelScope.launch {
                    while (_syncEtaSeconds.value != null && (_syncStageLabel.value != null || _busyMessage.value != null)) {
                        kotlinx.coroutines.delay(1000L)
                        val cur = _syncEtaSeconds.value ?: break
                        if (cur > 1) _syncEtaSeconds.value = cur - 1
                    }
                    etaTickerJob = null
                }
            }
        } else if (etaSec == 0) {
            etaTickerJob?.cancel()
            etaTickerJob = null
            _syncEtaSeconds.value = null
        }
    }

    private fun clearSyncProgress() {
        etaTickerJob?.cancel()
        etaTickerJob = null
        _syncStageLabel.value = null
        _metadataProgress.value = null
        _syncEtaSeconds.value = null
    }

    fun cancelBackgroundSync(silent: Boolean = false) {
        val hadActive = connectJob?.isActive == true || backgroundSyncJob?.isActive == true
        connectJob?.cancel()
        connectJob = null
        backgroundSyncJob?.cancel()
        backgroundSyncJob = null
        _busyMessage.value = null
        clearSyncProgress()
        if (!silent && hadActive) {
            _toastMessage.value = "Background sync stopped"
        }
    }

    private fun clearSyncDigests() {
        companionPrefs.lastBooksSig = ""
        companionPrefs.lastStateSig = ""
        companionPrefs.lastClipSig = ""
        companionPrefs.lastStatsSig = ""
        companionPrefs.lastSyncRev = 0
        companionPrefs.lastBootId = 0L
        companionPrefs.saveCachedHlSigs(emptyMap())
    }

    fun ensureBookCoverIfMissing(book: BookEntity) {
        if (book.localCoverPath.isNotBlank() || !_deviceStatus.value.connected) return
        viewModelScope.launch {
            repo.cacheBookCoverOnly(book.relPath, activeTransport())
        }
    }

    fun previewModelForFs(root: String, fileName: String): Any? {
        if (_transportMode.value == TransportMode.USB_OTG) {
            return usbTransport.resolveDocumentUri(root, fileName)
        }
        if (_deviceStatus.value.connected) {
            val (base, _) = parseWifiUrlAndToken(_wifiUrl.value)
            val rEnc = java.net.URLEncoder.encode(root, "UTF-8")
            val pEnc = java.net.URLEncoder.encode(fileName, "UTF-8")
            return "$base/api/fs/download?root=$rEnc&path=$pEnc"
        }
        return null
    }

    fun clearToast() { _toastMessage.value = null }

    fun autoDetectDevice(silentIfNotFound: Boolean = false) {
        if (_isAutoDetecting.value) return
        autoDetectJob?.cancel()
        autoDetectJob = viewModelScope.launch {
            _isAutoDetecting.value = true
            _autoDetectNote.value = "Scanning Hotspot, Wi-Fi LAN & USB..."
            try {
                val ctx = getApplication<Application>()
                val found = DeviceDiscovery.autoDetect(ctx, _wifiUrl.value, _usbTreeUri.value)
                _usbHardware.value = found.usbHardware
                _autoDetectNote.value = found.statusNote
                _isAutoDetecting.value = false

                when {
                    found.wifiUrl != null -> {
                        if (_wifiUrl.value != found.wifiUrl) clearSyncDigests()
                        _wifiUrl.value = found.wifiUrl
                        companionPrefs.wifiUrl = found.wifiUrl
                        _transportMode.value = TransportMode.WIFI
                        connectAndSync()
                    }
                    found.usbReady -> {
                        if (_transportMode.value != TransportMode.USB_OTG) clearSyncDigests()
                        _transportMode.value = TransportMode.USB_OTG
                        connectAndSync(found.usbStatus)
                    }
                    !silentIfNotFound -> {
                        _toastMessage.value = found.statusNote
                    }
                }
            } finally {
                _isAutoDetecting.value = false
            }
        }
    }

    fun refreshUsbHardwareProbe() {
        _usbHardware.value = DeviceDiscovery.probeUsbHardware(getApplication(), _usbTreeUri.value)
    }

    fun setTransportMode(mode: TransportMode) {
        autoDetectJob?.cancel()
        _isAutoDetecting.value = false
        clearSyncDigests()
        _transportMode.value = mode
        refreshUsbHardwareProbe()
        connectAndSync()
    }

    fun setWifiToken(token: String) {
        val clean = token.trim()
        _wifiToken.value = clean
        companionPrefs.wifiToken = clean
    }

    fun forgetDevicePairing() {
        viewModelScope.launch {
            if (_deviceStatus.value.connected && _transportMode.value == TransportMode.WIFI) {
                wifiTransport.forgetPairing()
            }
            setWifiToken("")
            _toastMessage.value = "Cleared remembered device pairing"
        }
    }

    fun setWifiUrl(url: String) {
        val (rawBase, tok) = parseWifiUrlAndToken(url)
        val trimmed = rawBase.trim()
        if (trimmed.isBlank()) return
        val withScheme = when {
            trimmed.startsWith("http://", ignoreCase = true) -> "http://" + trimmed.substring(7)
            trimmed.startsWith("https://", ignoreCase = true) -> "https://" + trimmed.substring(8)
            else -> "http://$trimmed"
        }
        val uri = runCatching { java.net.URI(withScheme) }.getOrNull()
        val host = uri?.host.orEmpty()
        if (host.isBlank()) return
        val port = if (uri != null && uri.port == -1 && withScheme.startsWith("http://")) ":8080"
        else if (uri != null && uri.port != -1) ":${uri.port}"
        else ""
        val path = uri?.rawPath.orEmpty().trimEnd('/')
        val base = "${uri?.scheme ?: "http"}://$host$port$path"
        autoDetectJob?.cancel()
        _isAutoDetecting.value = false
        clearSyncDigests()
        _wifiUrl.value = base
        companionPrefs.wifiUrl = base
        if (tok.isNotBlank()) setWifiToken(tok)
        avocado.evictDevicePool()
        _transportMode.value = TransportMode.WIFI
        connectAndSync()
    }

    fun setUsbTreeUri(uri: Uri) {
        runCatching {
            getApplication<Application>().contentResolver.takePersistableUriPermission(
                uri,
                Intent.FLAG_GRANT_READ_URI_PERMISSION or Intent.FLAG_GRANT_WRITE_URI_PERMISSION
            )
        }
        autoDetectJob?.cancel()
        _isAutoDetecting.value = false
        clearSyncDigests()
        _usbTreeUri.value = uri
        companionPrefs.usbTreeUri = uri
        _transportMode.value = TransportMode.USB_OTG
        refreshUsbHardwareProbe()
        connectAndSync()
    }

    fun setLocalLibraryFolder(uri: Uri) {
        runCatching {
            getApplication<Application>().contentResolver.takePersistableUriPermission(
                uri,
                Intent.FLAG_GRANT_READ_URI_PERMISSION or Intent.FLAG_GRANT_WRITE_URI_PERMISSION
            )
        }
        _localFolderUri.value = uri
        companionPrefs.localFolderUri = uri
        _localFolderLabel.value = localLibraryStore.folderDisplayName()
        scanLocalLibraryFolder(syncIfConnected = true)
    }

    fun scanLocalLibraryFolder(syncIfConnected: Boolean = true) {
        if (_localFolderUri.value == null) {
            _toastMessage.value = "Choose a local library folder first"
            return
        }
        viewModelScope.launch {
            _busyMessage.value = "Scanning ${_localFolderLabel.value}..."
            try {
                val res = safScanMutex.withLock {
                    localLibraryStore.scanAndDiscover(
                        bookDao = db.bookDao(),
                        categoryDao = db.categoryDao(),
                        onProgress = ::setSyncProgress,
                        onSaveKoHash = { rel, h -> companionPrefs.saveCachedKoHash(rel, h) }
                    )
                }
                lastSafScanMs = System.currentTimeMillis()
                _toastMessage.value = if (res.discoveredCount > 0) {
                    "Found ${res.discoveredCount} new books in ${res.folderLabel}"
                } else {
                    "Scanned ${res.totalFiles} files in ${res.folderLabel}"
                }
                if (syncIfConnected && _deviceStatus.value.connected) {
                    repo.pushPendingChangesToDevice(
                        transport = activeTransport(),
                        lookupChapterFrac = ::getSavedReaderFracIfCurrent,
                        localLibraryStore = localLibraryStore,
                        drainPendingClipDeletes = ::drainPendingClipDeletes,
                        onProgress = ::setSyncProgress
                    )
                }
            } finally {
                _busyMessage.value = null
                clearSyncProgress()
            }
        }
    }

    private fun enqueuePendingClipDelete(item: PendingClipDelete) =
        companionPrefs.enqueuePendingClipDelete(item)

    private suspend fun drainPendingClipDeletes(deleteFn: suspend (PendingClipDelete) -> Boolean) {
        clipDeleteMutex.lock()
        try {
            val list = companionPrefs.loadPendingClipDeletes()
            if (list.isEmpty()) return
            val completed = mutableListOf<PendingClipDelete>()
            for (d in list) {
                if (deleteFn(d)) completed += d
            }
            if (completed.isNotEmpty()) {
                companionPrefs.removePendingClipDeletes(completed)
            }
        } finally {
            clipDeleteMutex.unlock()
        }
    }

    private fun runBusy(label: String, block: suspend () -> Unit) {
        viewModelScope.launch {
            _busyMessage.value = label
            try {
                block()
            } catch (e: kotlinx.coroutines.CancellationException) {
                throw e
            } catch (e: Throwable) {
                _toastMessage.value = e.message ?: "Operation failed"
            } finally {
                _busyMessage.value = null
            }
        }
    }

    fun connectAndSync(precheckedStatus: DeviceStatus? = null) {
        cancelBackgroundSync(silent = true)
        connectJob = viewModelScope.launch {
            val tr = activeTransport()
            val pingRes = if (precheckedStatus != null) {
                Result.success(precheckedStatus)
            } else {
                _busyMessage.value = "Connecting to Metalio E-Ink 4 Plus..."
                try {
                    tr.pingResult()
                } finally {
                    _busyMessage.value = null
                }
            }

            val st = pingRes.getOrElse { err ->
                val cached = companionPrefs.loadCachedDeviceStatus()
                _deviceStatus.value = cached.copy(
                    connected = false,
                    transportLabel = if (_lastSyncTs.value > 0L) "Offline · Cached Snapshot" else "Disconnected"
                )
                val msg = if (err is PairingTokenRequiredException) {
                    if (_wifiToken.value.trim().length >= 16) setWifiToken("")
                    _autoDetectNote.value = "Pairing PIN required once — enter the 6-digit PIN shown on the e-reader"
                    "Pairing PIN required — enter the 6-digit PIN from your e-reader"
                } else {
                    err.message ?: "Could not connect to e-reader (showing cached data)"
                }
                _toastMessage.value = msg
                return@launch
            }

            // Stage 0: Instant connect complete — keep UI clickable while Priority 1 -> 2 -> 3 run sequentially.
            _deviceStatus.value = st
            val now = System.currentTimeMillis()
            _lastSyncTs.value = now
            companionPrefs.saveCachedDeviceStatus(st, now)
            _autoDetectNote.value = "Connected via ${st.transportLabel}"

            // Remember device permanently after first 6-digit PIN connect so PIN is not asked again
            val tok = _wifiToken.value.trim()
            if (_transportMode.value == TransportMode.WIFI && tok.length in 4..8) {
                val modelName = android.os.Build.MODEL.orEmpty().ifBlank { "Android" }
                val durableTok = tr.pairDevice(companionPrefs.companionDeviceId, modelName)
                if (!durableTok.isNullOrBlank()) {
                    setWifiToken(durableTok)
                } else {
                    _toastMessage.value = "Connected, but auto-remember pairing failed (PIN may be needed next time)"
                }
            }

            backgroundSyncJob = viewModelScope.launch {
                try {
                    _syncStageLabel.value = "Checking priority delta…"
                    tr.fetchSettings()?.let { devSettings ->
                        _settings.value = devSettings
                        companionPrefs.saveCachedSettings(devSettings)
                        adoptDeviceKoSyncDefaultsIfEmpty(devSettings)
                    }

                    val deltaRes = repo.syncStagedPriorityDelta(
                        transport = tr,
                        status = st,
                        lookupChapterFrac = ::getSavedReaderFracIfCurrent,
                        localLibraryStore = localLibraryStore,
                        drainPendingClipDeletes = ::drainPendingClipDeletes,
                        lastBooksSig = companionPrefs.lastBooksSig,
                        lastStateSig = companionPrefs.lastStateSig,
                        lastClipSig = companionPrefs.lastClipSig,
                        lastStatsSig = companionPrefs.lastStatsSig,
                        onStage = { _syncStageLabel.value = it },
                        onProgress = ::setSyncProgress
                    )
                    val outcome = deltaRes.getOrElse { err ->
                        if (err is kotlinx.coroutines.CancellationException) throw err
                        if (err is PairingTokenRequiredException && _wifiToken.value.trim().length >= 16) {
                            setWifiToken("")
                        }
                        _deviceStatus.value = _deviceStatus.value.copy(
                            connected = false,
                            transportLabel = if (err is PairingTokenRequiredException) "Pairing PIN required" else "Sync failed · Reconnect"
                        )
                        _toastMessage.value = err.message ?: "Background sync interrupted"
                        return@launch
                    }

                    val finalSt = if (outcome.pushedLocalChanges) tr.ping() else st
                    val syncNow = System.currentTimeMillis()
                    val activeSt = (finalSt ?: st).copy(booksCount = outcome.booksCount)
                    _deviceStatus.value = activeSt
                    _lastSyncTs.value = syncNow
                    companionPrefs.saveCachedDeviceStatus(activeSt, syncNow)
                    if (finalSt != null) {
                        if (finalSt.booksSig.isNotBlank()) companionPrefs.lastBooksSig = finalSt.booksSig
                        if (finalSt.stateSig.isNotBlank()) companionPrefs.lastStateSig = finalSt.stateSig
                        if (finalSt.clipSig.isNotBlank() && (outcome.clippingsSynced || finalSt.clipSig == companionPrefs.lastClipSig)) {
                            companionPrefs.lastClipSig = finalSt.clipSig
                        }
                        if (finalSt.statsSig.isNotBlank() && (outcome.statsSynced || finalSt.statsSig == companionPrefs.lastStatsSig)) {
                            companionPrefs.lastStatsSig = finalSt.statsSig
                        }
                        if (finalSt.syncRev > 0 && finalSt.bootId > 0L) {
                            companionPrefs.lastSyncRev = finalSt.syncRev
                            companionPrefs.lastBootId = finalSt.bootId
                        }
                    } else {
                        clearSyncDigests()
                    }
                    _toastMessage.value = if (outcome.skippedAligned) {
                        "Connected (${outcome.booksCount} books · up to date)"
                    } else {
                        "Synced via ${tr.label}"
                    }

                    if (_localFolderUri.value != null && (System.currentTimeMillis() - lastSafScanMs) >= 15_000L) {
                        _syncStageLabel.value = "Checking local library folder…"
                        safScanMutex.withLock {
                            if ((System.currentTimeMillis() - lastSafScanMs) >= 15_000L) {
                                localLibraryStore.scanAndDiscover(
                                    bookDao = db.bookDao(),
                                    categoryDao = db.categoryDao(),
                                    onProgress = ::setSyncProgress,
                                    onSaveKoHash = { rel, h -> companionPrefs.saveCachedKoHash(rel, h) }
                                )
                                lastSafScanMs = System.currentTimeMillis()
                            }
                        }
                    }

                    repo.syncPriorityCoversAndEpubs(
                        transport = tr,
                        booksCacheDir = booksCacheDir,
                        localLibraryStore = localLibraryStore,
                        downloadEpubs = !_lightSyncOnly.value,
                        onlyUntriedCovers = _lightSyncOnly.value,
                        throttleMs = 350L,
                        onStage = { _syncStageLabel.value = it },
                        onProgress = ::setSyncProgress
                    )
                } finally {
                    clearSyncProgress()
                }
            }
        }
    }

    private fun adoptDeviceKoSyncDefaultsIfEmpty(s: DeviceSettingsSnapshot) {
        val cur = _koSyncConfig.value
        val nextUrl = if (cur.serverUrl == "https://sync.koreader.rocks" && s.kosyncUrl.isNotBlank()) s.kosyncUrl else cur.serverUrl
        val nextUser = cur.user.ifBlank { s.kosyncUser }
        if (nextUrl != cur.serverUrl || nextUser != cur.user) {
            saveKoSyncConfigInternal(
                KoSyncConfig(
                    enabled = cur.enabled || s.kosyncEnabled,
                    serverUrl = nextUrl,
                    user = nextUser,
                    pass = cur.pass,
                    matchByFilename = cur.matchByFilename || s.kosyncMatchFilename
                )
            )
        }
    }

    private fun saveKoSyncConfigInternal(cfg: KoSyncConfig) {
        _koSyncConfig.value = cfg
        _savedKoSyncUrls.value = companionPrefs.saveKoSyncConfig(cfg)
    }

    fun updateAndSyncKoSync(
        serverUrl: String,
        user: String,
        pass: String,
        enabled: Boolean,
        matchByFilename: Boolean,
        pushToDevice: Boolean = true
    ) {
        val cleanUrl = serverUrl.trim().let {
            if (it.isBlank()) "https://sync.koreader.rocks"
            else if (it.startsWith("http://") || it.startsWith("https://")) it
            else if (it.startsWith("192.168.") || it.startsWith("10.") || it.startsWith("127.") || it.startsWith("localhost")) "http://$it"
            else "https://$it"
        }
        val cfg = KoSyncConfig(
            enabled = enabled,
            serverUrl = cleanUrl,
            user = user.trim(),
            pass = pass,
            matchByFilename = matchByFilename
        )
        saveKoSyncConfigInternal(cfg)
        viewModelScope.launch {
            if (pushToDevice && _deviceStatus.value.connected) {
                val map = mutableMapOf(
                    "kosync_enabled" to if (cfg.enabled) "1" else "0",
                    "kosync_url" to cfg.serverUrl,
                    "kosync_user" to cfg.user,
                    "kosync_match_filename" to if (cfg.matchByFilename) "1" else "0"
                )
                if (cfg.pass.isNotBlank()) map["kosync_pass"] = cfg.pass
                activeTransport().saveSettings(map)
            }
            _koSyncStatus.value = "Saved KoSync server: ${cfg.serverUrl}"
            _toastMessage.value = "Saved KoSync server settings"
        }
    }

    fun verifyKoSyncServer(serverUrl: String, user: String, pass: String, registerNew: Boolean = false) {
        viewModelScope.launch {
            _busyMessage.value = if (registerNew) "Registering KoSync account..." else "Testing KoSync server..."
            val (ok, msg) = if (registerNew) {
                repo.registerKoSyncUser(serverUrl, user, pass)
            } else {
                repo.verifyKoSyncServer(serverUrl, user, pass)
            }
            _busyMessage.value = null
            _koSyncStatus.value = msg
            _toastMessage.value = msg
            if (ok) {
                updateAndSyncKoSync(
                    serverUrl = serverUrl,
                    user = user,
                    pass = pass,
                    enabled = true,
                    matchByFilename = _koSyncConfig.value.matchByFilename,
                    pushToDevice = true
                )
            }
        }
    }

    fun crossSyncAll() {
        cancelBackgroundSync(silent = true)
        viewModelScope.launch {
            _busyMessage.value = "Scanning & cross-syncing Device ↔ Phone..."
            try {
                if (_localFolderUri.value != null) {
                    safScanMutex.withLock {
                        localLibraryStore.scanAndDiscover(
                            bookDao = db.bookDao(),
                            categoryDao = db.categoryDao(),
                            onProgress = ::setSyncProgress,
                            onSaveKoHash = { rel, h -> companionPrefs.saveCachedKoHash(rel, h) }
                        )
                        lastSafScanMs = System.currentTimeMillis()
                    }
                }
                val cfg = _koSyncConfig.value
                val cachedMap = companionPrefs.loadCachedKoHashes()
                val tr = activeTransport()
                val res = repo.crossSyncAll(
                    transport = tr,
                    koConfig = cfg,
                    cachedKoHashes = cachedMap,
                    onSaveHash = { rel, h -> companionPrefs.saveCachedKoHash(rel, h) },
                    lookupChapterFrac = ::getSavedReaderFracIfCurrent,
                    booksCacheDir = booksCacheDir,
                    localLibraryStore = localLibraryStore,
                    drainPendingClipDeletes = ::drainPendingClipDeletes,
                    lastBooksSig = companionPrefs.lastBooksSig,
                    lastStateSig = companionPrefs.lastStateSig,
                    lastClipSig = companionPrefs.lastClipSig,
                    lastStatsSig = companionPrefs.lastStatsSig,
                    companionDeviceId = companionPrefs.companionDeviceId,
                    onBookSyncProgress = { done, total, title, eta ->
                        _busyMessage.value = if (total > 1) "Syncing ($done/$total): $title" else title
                        setSyncProgress(done, total, title, eta)
                    }
                )
                if (res.deviceSynced) {
                    tr.ping()?.let { st ->
                        _deviceStatus.value = st.copy(booksCount = res.booksCount)
                        if (st.booksSig.isNotBlank()) companionPrefs.lastBooksSig = st.booksSig
                        if (st.stateSig.isNotBlank()) companionPrefs.lastStateSig = st.stateSig
                        if (st.clipSig.isNotBlank()) companionPrefs.lastClipSig = st.clipSig
                        if (st.statsSig.isNotBlank()) companionPrefs.lastStatsSig = st.statsSig
                        if (st.syncRev > 0 && st.bootId > 0L) {
                            companionPrefs.lastSyncRev = st.syncRev
                            companionPrefs.lastBootId = st.bootId
                        }
                    }
                    tr.fetchSettings()?.let { _settings.value = it }
                }
                val summary = buildString {
                    if (res.deviceSynced) append("Device synced (${res.booksCount} books). ")
                    append(res.serverNote)
                }
                _koSyncStatus.value = summary
                _toastMessage.value = summary
            } finally {
                _busyMessage.value = null
                clearSyncProgress()
            }
        }
    }

    fun assignCategory(relPath: String, category: String, series: String = "", seriesIndex: Float = 0f) {
        viewModelScope.launch {
            repo.assignCategory(relPath, category, series, seriesIndex, activeTransport())
            _toastMessage.value = "Category '$category' saved & synced"
        }
    }

    fun createCategory(name: String) {
        val clean = name.trim()
        if (clean.isBlank()) return
        viewModelScope.launch {
            db.categoryDao().upsert(CategoryEntity(name = clean))
            _toastMessage.value = "Created category '$clean'"
        }
    }

    fun renameCategory(oldName: String, newName: String) {
        viewModelScope.launch {
            repo.renameCategory(oldName, newName, activeTransport())
            _toastMessage.value = "Renamed '$oldName' to '$newName'"
        }
    }

    fun deleteCategoryWithAction(name: String, moveToCategory: String?, removeSyncRecords: Boolean) {
        runBusy("Updating category '$name'...") {
            repo.deleteCategoryWithAction(name, moveToCategory, removeSyncRecords, activeTransport())
            _toastMessage.value = "Removed '$name' & reorganized books"
        }
    }

    fun refreshPluginsCatalog(onResult: (List<PluginInfoDto>, Set<String>, String) -> Unit) {
        viewModelScope.launch {
            val installed = activeTransport().fetchPlugins().map { it.id }.toSet()
            val cat = wifiTransport.fetchGithubCatalog()
            onResult(cat, installed, if (cat.isEmpty()) "Could not fetch GitHub catalog." else "")
        }
    }

    fun installGithubPlugin(p: PluginInfoDto, onResult: (Boolean, String) -> Unit) {
        viewModelScope.launch {
            val ok = activeTransport().installPluginFromUrl(p.id, p.name, p.version, p.description, p.elf_url, p.sha256, p.icon)
            onResult(ok, if (ok) "Installed ${p.name} to /apps/${p.id}" else "Install failed (check Wi-Fi/USB & token)")
        }
    }

    fun removeDevicePlugin(id: String, onResult: (Boolean) -> Unit) {
        viewModelScope.launch {
            onResult(activeTransport().removePlugin(id))
        }
    }

    fun pushFirmwareOta(onStep: (String) -> Unit, onDone: (Boolean, String) -> Unit) {
        viewModelScope.launch {
            if (_transportMode.value != TransportMode.WIFI) {
                onDone(false, "Switch to Wi-Fi mode to push firmware OTA.")
                return@launch
            }
            val (ok, msg) = wifiTransport.pushGithubOtaToDevice(onStep)
            onDone(ok, msg)
        }
    }

    fun batchAssignCategory(relPaths: List<String>, category: String) {
        if (relPaths.isEmpty()) return
        runBusy("Assigning ${relPaths.size} books to '$category'...") {
            repo.batchAssignCategory(
                relPaths = relPaths,
                category = category,
                transport = if (_deviceStatus.value.connected) activeTransport() else null
            )
            _toastMessage.value = "Moved ${relPaths.size} books to '$category'"
        }
    }

    fun setCategoryBooks(categoryName: String, memberRelPaths: Set<String>) {
        runBusy("Updating books in '$categoryName'...") {
            repo.setCategoryBooks(categoryName, memberRelPaths, activeTransport())
            _toastMessage.value = "Updated '$categoryName' (${memberRelPaths.size} books) & synced"
        }
    }

    fun saveBookMetadata(
        relPath: String,
        title: String,
        author: String,
        category: String,
        series: String,
        seriesIndex: Float,
        publisher: String,
        publishYear: String,
        isbn: String,
        language: String,
        pageCount: Int,
        genresCsv: String,
        description: String
    ) {
        runBusy("Saving metadata to app & e-reader...") {
            val updated = repo.saveManualBookMetadata(
                relPath = relPath,
                title = title,
                author = author,
                category = category,
                series = series,
                seriesIndex = seriesIndex,
                publisher = publisher,
                publishYear = publishYear,
                isbn = isbn,
                language = language,
                pageCount = pageCount,
                genresCsv = genresCsv,
                description = description,
                transport = activeTransport()
            )
            _toastMessage.value = if (updated != null) {
                "Metadata saved & synced for ${updated.title}"
            } else "Failed to save metadata"
        }
    }

    fun deleteCategory(name: String) {
        deleteCategoryWithAction(name, "Uncategorized", false)
    }

    fun syncCategoriesNow() {
        runBusy("Pushing categories to device...") {
            val ok = repo.pushAllCategories(activeTransport())
            _toastMessage.value = if (ok) "Categories synced to Metalio Library" else "Connect device to sync categories"
        }
    }

    fun enrichMetadata(relPath: String, preferReaderRefresh: Boolean = true) {
        runBusy("Syncing E-Reader metadata & cover (online fallback for gaps)...") {
            val updated = repo.enrichMetadata(
                relPath = relPath,
                transport = activeTransport(),
                allowOnlineFallback = true,
                preferReaderCoverRefresh = preferReaderRefresh
            )
            _toastMessage.value = if (updated != null && (updated.localCoverPath.isNotBlank() || updated.description.isNotBlank() || updated.isbn.isNotBlank() || updated.pageCount > 0)) {
                "Reader-first metadata & cover cached for ${updated.title}"
            } else {
                "No additional metadata found"
            }
        }
    }

    fun fetchAllBooksMetadata(onlyMissing: Boolean = false) {
        val nowMs = System.currentTimeMillis()
        if (_metadataProgress.value != null) return
        if (onlyMissing && (nowMs - lastEnrichAllAtMs) < 5000L) return
        lastEnrichAllAtMs = nowMs
        viewModelScope.launch {
            val tr = activeTransport()
            _metadataProgress.value = 0 to 1
            val updatedCount = repo.enrichAllBooks(tr, onlyMissing = onlyMissing, allowOnlineFallback = true) { done, total ->
                _metadataProgress.value = done to total
            }
            _metadataProgress.value = null
            _toastMessage.value = "Cached reader-first metadata & covers ($updatedCount books)"
        }
    }

    fun deleteClipping(clip: ClippingEntity) {
        viewModelScope.launch {
            val ok = repo.deleteClipping(
                clip = clip,
                transport = activeTransport(),
                localLibraryStore = localLibraryStore,
                enqueuePendingDelete = ::enqueuePendingClipDelete
            )
            _toastMessage.value = if (ok) "Highlight deleted" else "Deleted locally (will sync deletion on connect)"
        }
    }

    fun deleteBookSync(book: BookEntity, koUrl: String = "", koUser: String = "", koPass: String = "") {
        runBusy("Removing book sync...") {
            val cfg = _koSyncConfig.value
            val cachedHash = companionPrefs.getCachedKoHash(book.relPath)
            val koDocHash = cachedHash.ifBlank {
                if (!cfg.matchByFilename && book.localFilePath.isNotBlank()) {
                    File(book.localFilePath).takeIf { it.exists() }?.let { TsvSyncCodec.koreaderPartialMd5(it) }.orEmpty()
                } else ""
            }.ifBlank { TsvSyncCodec.md5Hex(book.fileName) }
            val ok = repo.deleteBookSync(
                bookRelPath = book.relPath,
                transport = activeTransport(),
                kosyncUrl = koUrl.ifBlank { cfg.serverUrl },
                kosyncUser = koUser.ifBlank { cfg.user },
                kosyncPass = koPass.ifBlank { cfg.pass },
                docHash = koDocHash
            )
            _toastMessage.value = if (ok) "Book sync removed from server & device" else "Cleared local sync"
        }
    }

    private val booksCacheDir: File by lazy {
        File(getApplication<Application>().filesDir, "books").apply { mkdirs() }
    }

    suspend fun ensureBookCachedLocally(book: BookEntity): File? {
        val tr = if (_deviceStatus.value.connected) activeTransport() else null
        return repo.downloadBookToCache(book, booksCacheDir, tr, localLibraryStore)
    }

    fun updateReaderPrefs(next: ReaderPrefs) {
        _readerPrefs.value = next
        companionPrefs.saveReaderPrefs(next)
    }

    fun getBookBookmarks(relPath: String): List<ReaderBookmark> =
        companionPrefs.loadBookmarks(relPath)

    fun saveBookBookmarks(relPath: String, list: List<ReaderBookmark>) =
        companionPrefs.saveBookmarks(relPath, list)

    fun getHighlightInks(relPath: String): Map<String, String> =
        companionPrefs.loadHighlightInks(relPath)

    fun setHighlightInk(relPath: String, text: String, inkId: String) =
        companionPrefs.saveHighlightInk(relPath, text, inkId)

    fun updateReaderHighlightNote(clip: ClippingEntity, note: String) {
        viewModelScope.launch(Dispatchers.IO) {
            val nowSec = System.currentTimeMillis() / 1000L
            db.clippingDao().insertAll(listOf(clip.copy(note = note.trim(), updatedTs = nowSec)))
            _toastMessage.value = "Highlight note updated"
        }
    }

    fun getSavedReaderParagraphIfCurrent(book: BookEntity): Int? =
        companionPrefs.getSavedReaderParagraphIfCurrent(book.relPath, book.chapterIdx, book.progressPct)

    fun getSavedReaderFracIfCurrent(book: BookEntity): Float? =
        companionPrefs.getSavedReaderFracIfCurrent(book.relPath, book.chapterIdx, book.progressPct)

    private fun getSavedReaderFracIfCurrent(relPath: String, ch: Int, pct: Int): Float? =
        companionPrefs.getSavedReaderFracIfCurrent(relPath, ch, pct)

    fun updateReaderProgress(
        relPath: String,
        pct: Int,
        chapterIdx: Int,
        pageIdx: Int,
        addSeconds: Long,
        pushToDevice: Boolean,
        chapterFrac: Float? = null
    ) {
        viewModelScope.launch(Dispatchers.IO) {
            progressMutex.withLock {
                val cur = db.bookDao().getByRelPath(relPath) ?: return@withLock
                val nowSec = System.currentTimeMillis() / 1000L
                val nextPct = pct.coerceIn(0, 100)
                val nextFin = cur.finished || nextPct >= 100
                val totalSec = cur.readingSeconds + addSeconds.coerceAtLeast(0L)
                if (chapterFrac != null) {
                    companionPrefs.saveReaderPosition(relPath, chapterIdx, nextPct, pageIdx, chapterFrac)
                }
                var pending = true
                if (pushToDevice && _deviceStatus.value.connected) {
                    val pushed = activeTransport().pushBookProgress(
                        bookRelPath = relPath,
                        pct = nextPct,
                        ch = chapterIdx,
                        pg = pageIdx,
                        ts = nowSec,
                        readingSeconds = totalSec,
                        finished = nextFin,
                        force = false,
                        chapterFrac = chapterFrac
                    )
                    if (pushed) pending = false
                }
                db.bookDao().updateProgress(relPath, nextPct, chapterIdx, pageIdx, totalSec, nextFin, nowSec, pending)
            }
        }
    }

    fun addReaderHighlight(book: BookEntity, chapterIdx: Int, pageIdx: Int, text: String, note: String) {
        viewModelScope.launch(Dispatchers.IO) {
            val nowSec = System.currentTimeMillis() / 1000L
            val cleanText = text.replace('\r', ' ').replace('\n', ' ').replace('|', ' ').trim()
            if (cleanText.isBlank()) return@launch
            val curBook = db.bookDao().getByRelPath(book.relPath) ?: book
            val tr = activeTransport()
            val pushed = if (_deviceStatus.value.connected) {
                tr.addClipping(book.relPath, chapterIdx, pageIdx, cleanText, note, nowSec)
            } else false
            db.clippingDao().insertAll(
                listOf(
                    ClippingEntity(
                        bookRelPath = book.relPath,
                        bookTitle = curBook.title,
                        chapterIdx = chapterIdx,
                        pageIdx = pageIdx,
                        highlightIdx = curBook.highlightCount,
                        text = cleanText,
                        note = note,
                        createdTs = nowSec,
                        updatedTs = nowSec,
                        source = "local",
                        pendingSync = !pushed
                    )
                )
            )
            db.bookDao().adjustHighlightCount(book.relPath, +1)
            _toastMessage.value = if (pushed) "Highlight saved & synced to e-reader" else "Highlight saved (will sync on connect)"
        }
    }

    fun sendBookWithOptimization(
        uri: Uri,
        category: String,
        optimizeEpub: Boolean,
        stripFonts: Boolean,
        grayscale: Boolean
    ) {
        viewModelScope.launch {
            _busyMessage.value = if (optimizeEpub) "Preparing & optimizing e-book..." else "Importing e-book..."
            val ctx = getApplication<Application>()
            val rawName = queryDisplayName(ctx, uri) ?: "book_${System.currentTimeMillis()}.epub"
            val fileName = rawName.replace('\\', '/').substringAfterLast('/').replace("..", "_")
                .ifBlank { "book_${System.currentTimeMillis()}.epub" }
            val tmpIn = File(ctx.cacheDir, "in_${System.currentTimeMillis()}_$fileName")
            val tmpOut = File(ctx.cacheDir, "opt_${System.currentTimeMillis()}_$fileName")
            try {
                runCatching {
                withContext(Dispatchers.IO) {
                    ctx.contentResolver.openInputStream(uri)?.use { inp ->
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

                val finalCat = com.avocado.companion.engine.EpubOpfHelper.inferCategory(category, genres, series)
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
                if (_deviceStatus.value.connected) {
                    _busyMessage.value = "Syncing $fileName to e-reader..."
                    val tr = activeTransport()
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
                    val tr = activeTransport()
                    tr.pushCategories(db.bookDao().getAll())
                }
                _toastMessage.value = msg
            }.onFailure {
                _toastMessage.value = "Error: ${it.message}"
            }
            } finally {
                tmpIn.delete()
                tmpOut.delete()
                _busyMessage.value = null
            }
        }
    }

    fun sendOptimizedWallpaper(uri: Uri, activateNow: Boolean) {
        viewModelScope.launch {
            _busyMessage.value = "Optimizing sleep screen (684×1216 E-Ink)..."
            val ctx = getApplication<Application>()
            val rawName = (queryDisplayName(ctx, uri) ?: "sleep_${System.currentTimeMillis()}.jpg")
                .substringBeforeLast('.') + ".jpg"
            val tmpSrc = File(ctx.cacheDir, "src_$rawName")
            val tmpFile = File(ctx.cacheDir, rawName)
            try {
                withContext(Dispatchers.IO) {
                    ctx.contentResolver.openInputStream(uri)?.use { inp ->
                        tmpSrc.outputStream().use { out -> inp.copyTo(out) }
                    } ?: error("Cannot read image")
                }
                val optBytes = EpubOptimizer.optimizeWallpaperFileForEink(tmpSrc, isPng = false)
                withContext(Dispatchers.IO) { tmpFile.writeBytes(optBytes) }
                val tr = activeTransport()
                val (ok, msg) = tr.uploadFile("wallpapers", "", rawName, tmpFile)
                if (ok && activateNow) {
                    tr.saveSettings(mapOf("selected_wallpaper" to rawName, "sleep_style" to "1"))
                }
                _settings.value = tr.fetchSettings()
                _toastMessage.value = if (ok) "Sleep screen uploaded: $rawName" else "Upload failed: $msg"
            } catch (e: kotlinx.coroutines.CancellationException) {
                throw e
            } catch (t: Throwable) {
                _toastMessage.value = "Wallpaper error: ${t.message}"
            } finally {
                tmpSrc.delete()
                tmpFile.delete()
                _busyMessage.value = null
            }
        }
    }

    fun uploadGenericAsset(uri: Uri, dest: String) {
        viewModelScope.launch {
            val ctx = getApplication<Application>()
            val name = queryDisplayName(ctx, uri) ?: "asset_${System.currentTimeMillis()}"
            _busyMessage.value = "Uploading $name to /$dest/..."
            val tmpFile = File(ctx.cacheDir, name)
            runCatching {
                withContext(Dispatchers.IO) {
                    ctx.contentResolver.openInputStream(uri)?.use { inp ->
                        tmpFile.outputStream().use { out -> inp.copyTo(out) }
                    } ?: error("Cannot open file")
                }
                val tr = activeTransport()
                val (ok, msg) = tr.uploadFile(dest, "", name, tmpFile)
                _settings.value = tr.fetchSettings()
                _toastMessage.value = if (ok) "Uploaded $name" else "Failed: $msg"
            }.onFailure {
                _toastMessage.value = "Upload error: ${it.message}"
            }
            tmpFile.delete()
            _busyMessage.value = null
        }
    }

    fun applyDeviceSettings(pairs: Map<String, String>) {
        viewModelScope.launch {
            val tr = activeTransport()
            val ok = tr.saveSettings(pairs)
            if (ok) _settings.value = tr.fetchSettings()
            _toastMessage.value = if (ok) "Settings applied to Metalio E-Ink 4 Plus" else "Settings require Wi-Fi connection"
        }
    }

    fun loadFs(root: String, dir: String) {
        viewModelScope.launch {
            val (items, folders) = activeTransport().listFs(root, dir)
            _fsItems.value = items.sortedWith(compareByDescending<RemoteFsItem> { it.isDir }.thenBy { it.name.lowercase() })
            _fsFolders.value = folders
        }
    }

    fun loadScreenshots() {
        viewModelScope.launch {
            val (items, _) = activeTransport().listFs("screenshots", "")
            val sorted = items.filter { !it.isDir }.sortedByDescending { it.name.lowercase() }
            if (sorted.isNotEmpty() || _deviceStatus.value.connected) {
                _screenshots.value = sorted
                companionPrefs.saveCachedMediaList("cache_screenshots", sorted)
            }
        }
    }

    fun loadWallpapers() {
        viewModelScope.launch {
            val (items, _) = activeTransport().listFs("wallpapers", "")
            val sorted = items.filter { !it.isDir }.sortedBy { it.name.lowercase() }
            if (sorted.isNotEmpty() || _deviceStatus.value.connected) {
                _wallpapers.value = sorted
                companionPrefs.saveCachedMediaList("cache_wallpapers", sorted)
            }
        }
    }

    fun clearLocalMediaCache() {
        viewModelScope.launch(Dispatchers.IO) {
            val ctx = getApplication<Application>()
            File(ctx.filesDir, "media_cache").deleteRecursively()
            File(ctx.filesDir, "book_covers").deleteRecursively()
            val all = db.bookDao().getAll()
            if (all.isNotEmpty()) {
                db.bookDao().upsertAll(all.map { it.copy(localCoverPath = "") })
            }
            _toastMessage.value = "Cleared local cover & media cache"
        }
    }

    fun loadMediaLists() {
        loadWallpapers()
        loadScreenshots()
    }

    suspend fun loadMediaPreviewBitmap(root: String, fileName: String, forceRefresh: Boolean = false): ImageBitmap? {
        val ctx = getApplication<Application>()
        return MediaImageDecoder.loadOrDecode(ctx, "${root}_$fileName", forceRefresh) {
            activeTransport().downloadFsBytes(root, fileName)
        }
    }

    fun saveImageToPhoneGallery(root: String, fileName: String, onSavedUri: ((Uri) -> Unit)? = null) {
        viewModelScope.launch {
            _busyMessage.value = "Saving $fileName to Phone Gallery..."
            val ctx = getApplication<Application>()
            val bytes = activeTransport().downloadFsBytes(root, fileName)
            if (bytes == null || bytes.isEmpty()) {
                _busyMessage.value = null
                _toastMessage.value = "Failed to download $fileName"
                return@launch
            }
            val savedUri = withContext(Dispatchers.IO) {
                runCatching {
                    val lower = fileName.lowercase()
                    val mime = when {
                        lower.endsWith(".png") -> "image/png"
                        lower.endsWith(".bmp") -> "image/bmp"
                        else -> "image/jpeg"
                    }
                    val values = android.content.ContentValues().apply {
                        put(android.provider.MediaStore.Images.Media.DISPLAY_NAME, fileName)
                        put(android.provider.MediaStore.Images.Media.MIME_TYPE, mime)
                        put(android.provider.MediaStore.Images.Media.RELATIVE_PATH, "${android.os.Environment.DIRECTORY_PICTURES}/AvocadoCompanion")
                    }
                    val uri = ctx.contentResolver.insert(android.provider.MediaStore.Images.Media.EXTERNAL_CONTENT_URI, values)
                        ?: return@runCatching null
                    ctx.contentResolver.openOutputStream(uri)?.use { it.write(bytes) }
                    uri
                }.getOrNull()
            }
            _busyMessage.value = null
            if (savedUri != null) {
                _toastMessage.value = "Saved to Pictures/AvocadoCompanion/$fileName"
                onSavedUri?.invoke(savedUri)
            } else {
                _toastMessage.value = "Failed saving image to MediaStore"
            }
        }
    }

    fun deleteMediaFile(root: String, fileName: String) {
        viewModelScope.launch {
            val tr = activeTransport()
            if (tr.deleteFs(root, fileName)) {
                MediaImageDecoder.evict(getApplication(), "${root}_$fileName")
                if (root == "screenshots") loadScreenshots()
                if (root == "wallpapers") loadWallpapers()
                _settings.value = tr.fetchSettings()
                _toastMessage.value = "Deleted $fileName"
            } else {
                _toastMessage.value = "Failed to delete $fileName"
            }
        }
    }

    fun mkdirFs(root: String, dir: String, reloadDir: String) {
        viewModelScope.launch {
            if (activeTransport().mkdir(root, dir)) {
                loadFs(root, reloadDir)
                _toastMessage.value = "Created folder"
            }
        }
    }

    fun deleteFs(root: String, path: String, reloadDir: String) {
        viewModelScope.launch {
            if (activeTransport().deleteFs(root, path)) {
                loadFs(root, reloadDir)
                _toastMessage.value = "Deleted $path"
            } else {
                _toastMessage.value = "Delete failed (folder may not be empty)"
            }
        }
    }

    fun exportClippingsText(list: List<ClippingEntity>): String = TsvSyncCodec.formatMyClippingsTxt(list)

    private fun queryDisplayName(ctx: Context, uri: Uri): String? =
        ctx.contentResolver.query(uri, arrayOf(OpenableColumns.DISPLAY_NAME), null, null, null)?.use { c ->
            if (!c.moveToFirst()) return@use null
            val raw = c.getString(0)?.trim().orEmpty()
            val leaf = raw.substringAfterLast('/').substringAfterLast('\\')
            leaf.replace(Regex("[^a-zA-Z0-9._ -]"), "_").takeIf { it.isNotBlank() && it != "." && it != ".." }
        }
}
