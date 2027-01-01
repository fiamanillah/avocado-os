package com.avocado.companion.ui.screens

import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.result.contract.ActivityResultContracts
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.outlined.AutoAwesome
import androidx.compose.material.icons.outlined.CleaningServices
import androidx.compose.material.icons.outlined.Folder
import androidx.compose.material.icons.outlined.Radar
import androidx.compose.material.icons.outlined.Sync
import androidx.compose.material.icons.outlined.Usb
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.collectAsState
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.text.input.KeyboardType
import androidx.compose.ui.unit.dp
import com.avocado.companion.data.local.BookEntity
import com.avocado.companion.data.local.CategoryEntity
import com.avocado.companion.data.sync.DeviceSettingsSnapshot
import com.avocado.companion.data.sync.DeviceStatus
import com.avocado.companion.data.sync.KoSyncConfig
import com.avocado.companion.data.sync.RemoteFsItem
import com.avocado.companion.data.sync.UsbHardwareProbe
import com.avocado.companion.ui.MainViewModel
import com.avocado.companion.ui.TransportMode
import com.avocado.companion.ui.components.ButtonStyle
import com.avocado.companion.ui.components.CardTone
import com.avocado.companion.ui.components.ChipRow
import com.avocado.companion.ui.components.Eyebrow
import com.avocado.companion.ui.components.FolioButton
import com.avocado.companion.ui.components.FolioCard
import com.avocado.companion.ui.components.FolioTextField
import com.avocado.companion.ui.components.Notice
import com.avocado.companion.ui.components.ScreenHeader
import com.avocado.companion.ui.components.ScreenPadding
import com.avocado.companion.ui.components.SegmentedControl
import com.avocado.companion.ui.components.Space
import com.avocado.companion.ui.components.StatTile
import com.avocado.companion.ui.components.StatusPill
import com.avocado.companion.ui.components.ToggleRow
import com.avocado.companion.ui.theme.Folio
import java.text.SimpleDateFormat
import java.util.Date
import java.util.Locale

private val Workspaces = listOf(
    "Books & Sync",
    "Power & Goals",
    "Files & Fonts",
    "Wallpapers",
    "Screenshots",
    "Plugins & System"
)

@Composable
fun DeviceScreen(
    vm: MainViewModel,
    status: DeviceStatus,
    lastSyncTs: Long,
    transportMode: TransportMode,
    wifiUrl: String,
    settings: DeviceSettingsSnapshot?,
    categories: List<CategoryEntity>,
    books: List<BookEntity>,
    fsItems: List<RemoteFsItem>,
    wallpapers: List<RemoteFsItem>,
    screenshots: List<RemoteFsItem>,
    autoDetectNote: String,
    isAutoDetecting: Boolean,
    usbHardware: UsbHardwareProbe,
    koSyncConfig: KoSyncConfig,
    koSyncStatus: String,
    savedKoSyncUrls: List<String>
) {
    val wifiToken by vm.wifiToken.collectAsState()
    val localFolderLabel by vm.localFolderLabel.collectAsState()
    val lightSyncOnly by vm.lightSyncOnly.collectAsState()
    val activeWorkspaceRaw by vm.activeDeviceWorkspace.collectAsState()
    val activeWorkspace = remember(activeWorkspaceRaw) {
        if (activeWorkspaceRaw in Workspaces) activeWorkspaceRaw else Workspaces.first()
    }
    var urlInput by remember(wifiUrl) { mutableStateOf(wifiUrl) }
    var tokenInput by remember(wifiToken) { mutableStateOf(if (wifiToken.length >= 16) "" else wifiToken) }

    LaunchedEffect(status.connected, activeWorkspace) {
        if (status.connected) {
            when (activeWorkspace) {
                "Wallpapers" -> vm.loadWallpapers()
                "Screenshots" -> vm.loadScreenshots()
                "Files & Fonts" -> vm.loadFs("books", "")
            }
        }
    }

    val usbFolderPicker = rememberLauncherForActivityResult(ActivityResultContracts.OpenDocumentTree()) { uri ->
        if (uri != null) vm.setUsbTreeUri(uri)
    }
    val localFolderPicker = rememberLauncherForActivityResult(ActivityResultContracts.OpenDocumentTree()) { uri ->
        if (uri != null) vm.setLocalLibraryFolder(uri)
    }

    val availableCategories = remember(categories, books) {
        val fromStore = categories.map { it.name.trim() }.filter { it.isNotEmpty() }
        val fromBooks = books.map { it.category.trim() }.filter { it.isNotEmpty() }
        (listOf("Uncategorized") + fromStore + fromBooks).distinct().sorted()
    }

    Column(Modifier.fillMaxSize()) {
        ScreenHeader(
            title = "Device",
            eyebrow = "Metalio E-Ink 4 Plus",
            trailing = {
                StatusPill(
                    connected = status.connected,
                    label = if (status.connected) "Connected" else "Offline"
                )
            }
        )

        LazyColumn(
            modifier = Modifier.fillMaxSize(),
            contentPadding = ScreenPadding,
            verticalArrangement = Arrangement.spacedBy(Space.md)
        ) {
            // Connection Hub
            item {
                FolioCard(tone = CardTone.Ink, modifier = Modifier.fillMaxWidth()) {
                    Row(
                        Modifier.fillMaxWidth(),
                        horizontalArrangement = Arrangement.SpaceBetween,
                        verticalAlignment = Alignment.CenterVertically
                    ) {
                        Column(Modifier.weight(1f), verticalArrangement = Arrangement.spacedBy(2.dp)) {
                            Eyebrow("Connection", color = Folio.Lime)
                            Text(
                                text = status.transportLabel,
                                style = MaterialTheme.typography.titleMedium,
                                color = Folio.OnInk
                            )
                            Text(
                                text = "Last sync: ${formatSyncTime(lastSyncTs)}",
                                style = MaterialTheme.typography.bodySmall,
                                color = Folio.OnInkFaint
                            )
                        }
                    }

                    Row(Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.spacedBy(Space.md)) {
                        StatTile("Battery", if (status.battery >= 0) "${status.battery}%" else "—", Modifier.weight(1f), onInk = true)
                        StatTile("Books", "${status.booksCount}", Modifier.weight(1f), onInk = true)
                        StatTile("Today", "${status.todayMin}m", Modifier.weight(1f), onInk = true)
                    }

                    Row(Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.spacedBy(Space.sm)) {
                        FolioButton(
                            text = if (isAutoDetecting) "Scanning…" else "Auto-Detect",
                            icon = Icons.Outlined.Radar,
                            style = ButtonStyle.Accent,
                            loading = isAutoDetecting,
                            onClick = { vm.autoDetectDevice() },
                            modifier = Modifier.weight(1f),
                            compact = true
                        )
                        FolioButton(
                            text = "Sync Now",
                            icon = Icons.Outlined.Sync,
                            style = ButtonStyle.Secondary,
                            onClick = { vm.connectAndSync() },
                            modifier = Modifier.weight(1f),
                            compact = true
                        )
                    }
                }
            }

            // Transport & Pairing
            item {
                FolioCard(modifier = Modifier.fillMaxWidth()) {
                    SegmentedControl(
                        options = listOf("Wi-Fi LAN / AP", "USB-C OTG"),
                        selectedIndex = if (transportMode == TransportMode.WIFI) 0 else 1,
                        onSelect = { idx ->
                            vm.setTransportMode(if (idx == 0) TransportMode.WIFI else TransportMode.USB_OTG)
                        }
                    )

                    if (transportMode == TransportMode.WIFI) {
                        val isPaired = wifiToken.length >= 16
                        Row(Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.spacedBy(Space.sm)) {
                            FolioTextField(
                                value = urlInput,
                                onValueChange = { urlInput = it },
                                label = "Device URL",
                                placeholder = "http://192.168.4.1:8080",
                                modifier = Modifier.weight(1.7f)
                            )
                            FolioTextField(
                                value = tokenInput,
                                onValueChange = { tokenInput = it },
                                label = if (isPaired) "Remembered (PIN optional)" else "6-Digit PIN",
                                placeholder = if (isPaired) "Auto-paired" else "123456",
                                keyboardType = KeyboardType.Number,
                                modifier = Modifier.weight(1f)
                            )
                        }
                        Row(Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.spacedBy(Space.sm)) {
                            FolioButton(
                                text = "Connect & Sync",
                                onClick = {
                                    if (tokenInput.isNotBlank()) vm.setWifiToken(tokenInput)
                                    vm.setWifiUrl(urlInput)
                                },
                                modifier = Modifier.weight(1f)
                            )
                            if (isPaired) {
                                FolioButton(
                                    text = "Forget",
                                    style = ButtonStyle.Secondary,
                                    onClick = {
                                        tokenInput = ""
                                        vm.forgetDevicePairing()
                                    }
                                )
                            }
                        }
                    } else {
                        if (usbHardware.detected) {
                            Notice("USB Mass Storage detected: ${usbHardware.label}")
                        }
                        FolioButton(
                            text = if (usbHardware.hasMountedTree) "Change Mounted SD Folder" else "Mount E-Reader SD Drive",
                            icon = Icons.Outlined.Usb,
                            onClick = { usbFolderPicker.launch(null) },
                            modifier = Modifier.fillMaxWidth()
                        )
                    }

                    if (autoDetectNote.isNotBlank()) {
                        Text(autoDetectNote, style = MaterialTheme.typography.bodySmall, color = Folio.InkFaint)
                    }
                }
            }

            // Workspace switcher
            item {
                ChipRow(
                    items = Workspaces,
                    selected = activeWorkspace,
                    onSelect = { ws ->
                        vm.setActiveDeviceWorkspace(ws)
                    },
                    contentPadding = androidx.compose.foundation.layout.PaddingValues(0.dp)
                )
            }

            // Active workspace body
            item {
                Column(verticalArrangement = Arrangement.spacedBy(Space.md)) {
                    when (activeWorkspace) {
                        "Books & Sync" -> {
                            FolioCard(modifier = Modifier.fillMaxWidth()) {
                                Eyebrow("Phone Library Folder", color = Folio.Leaf)
                                Text(
                                    text = if (localFolderLabel.isBlank()) {
                                        "Choose a folder on your phone to store synced EPUBs (<Category>/<Title - Author>.epub) and keep cached metadata/covers in Metadata/."
                                    } else {
                                        "Active folder: $localFolderLabel (metadata & covers cached in Metadata/)"
                                    },
                                    style = MaterialTheme.typography.bodySmall,
                                    color = Folio.InkSoft
                                )
                                Row(Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.spacedBy(Space.sm)) {
                                    FolioButton(
                                        text = if (localFolderLabel.isBlank()) "Choose Folder" else "Change Folder",
                                        icon = Icons.Outlined.Folder,
                                        style = ButtonStyle.Primary,
                                        onClick = { localFolderPicker.launch(null) },
                                        modifier = Modifier.weight(1f),
                                        compact = true
                                    )
                                    if (localFolderLabel.isNotBlank()) {
                                        FolioButton(
                                            text = "Scan New Books",
                                            icon = Icons.Outlined.Sync,
                                            style = ButtonStyle.Secondary,
                                            onClick = { vm.scanLocalLibraryFolder(syncIfConnected = true) },
                                            modifier = Modifier.weight(1f),
                                            compact = true
                                        )
                                    }
                                }
                            }
                            SendBookWorkspace(
                                vm = vm,
                                availableCategories = availableCategories,
                                connected = status.connected
                            )
                            FolioCard(modifier = Modifier.fillMaxWidth()) {
                                Eyebrow("Maintenance", color = Folio.InkSoft)
                                ToggleRow(
                                    title = "Light Background Sync",
                                    subtitle = "Only sync progress, highlights & index on connect (saves e-reader battery)",
                                    checked = lightSyncOnly,
                                    onCheckedChange = { vm.setLightSyncOnly(it) }
                                )
                                Row(Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.spacedBy(Space.sm)) {
                                    FolioButton(
                                        text = "Enrich All",
                                        icon = Icons.Outlined.AutoAwesome,
                                        style = ButtonStyle.Secondary,
                                        onClick = { vm.fetchAllBooksMetadata(onlyMissing = false) },
                                        modifier = Modifier.weight(1f),
                                        compact = true
                                    )
                                    FolioButton(
                                        text = "Clear Cache",
                                        icon = Icons.Outlined.CleaningServices,
                                        style = ButtonStyle.Secondary,
                                        onClick = { vm.clearLocalMediaCache() },
                                        modifier = Modifier.weight(1f),
                                        compact = true
                                    )
                                }
                            }
                        }
                        "Power & Goals" -> {
                            GoalsAndPowerWorkspace(
                                vm = vm,
                                settings = settings,
                                connected = status.connected,
                                isUsbOtg = transportMode == TransportMode.USB_OTG
                            )
                            LockScreenWorkspace(
                                vm = vm,
                                settings = settings,
                                connected = status.connected
                            )
                            KoSyncWorkspace(vm = vm, config = koSyncConfig, statusNote = koSyncStatus, savedUrls = savedKoSyncUrls)
                        }
                        "Files & Fonts" -> FilesAndFontsWorkspace(
                            vm = vm,
                            fsItems = fsItems,
                            settings = settings,
                            connected = status.connected
                        )
                        "Wallpapers" -> WallpapersWorkspace(
                            vm = vm,
                            wallpapers = wallpapers,
                            settings = settings,
                            connected = status.connected
                        )
                        "Screenshots" -> ScreenshotsWorkspace(
                            vm = vm,
                            screenshots = screenshots,
                            connected = status.connected
                        )
                        else -> PluginsAndOtaWorkspace(
                            vm = vm,
                            connected = status.connected,
                            isWifiMode = transportMode == TransportMode.WIFI
                        )
                    }
                }
            }
        }
    }
}

private fun formatSyncTime(ts: Long): String {
    if (ts <= 0L) return "Never"
    return SimpleDateFormat("MMM d, HH:mm", Locale.getDefault()).format(Date(ts))
}
