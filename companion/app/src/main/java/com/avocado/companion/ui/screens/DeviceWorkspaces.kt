package com.avocado.companion.ui.screens

import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.result.contract.ActivityResultContracts
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.padding
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.automirrored.outlined.InsertDriveFile
import androidx.compose.material.icons.automirrored.outlined.MenuBook
import androidx.compose.material.icons.outlined.CloudDownload
import androidx.compose.material.icons.outlined.CreateNewFolder
import androidx.compose.material.icons.outlined.DeleteOutline
import androidx.compose.material.icons.outlined.Download
import androidx.compose.material.icons.outlined.Extension
import androidx.compose.material.icons.outlined.Folder
import androidx.compose.material.icons.outlined.FontDownload
import androidx.compose.material.icons.outlined.Sync
import androidx.compose.material.icons.outlined.SystemUpdate
import androidx.compose.material.icons.outlined.UploadFile
import androidx.compose.material3.HorizontalDivider
import androidx.compose.material3.Icon
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.text.input.KeyboardType
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import com.avocado.companion.data.sync.DeviceSettingsSnapshot
import com.avocado.companion.data.sync.KoSyncConfig
import com.avocado.companion.data.sync.PluginInfoDto
import com.avocado.companion.data.sync.RemoteFsItem
import com.avocado.companion.ui.MainViewModel
import com.avocado.companion.ui.components.ButtonStyle
import com.avocado.companion.ui.components.CardTone
import com.avocado.companion.ui.components.CategoryPicker
import com.avocado.companion.ui.components.ChipRow
import com.avocado.companion.ui.components.Eyebrow
import com.avocado.companion.ui.components.FolioButton
import com.avocado.companion.ui.components.FolioCard
import com.avocado.companion.ui.components.FolioDialog
import com.avocado.companion.ui.components.FolioTextField
import com.avocado.companion.ui.components.IconAction
import com.avocado.companion.ui.components.ListRow
import com.avocado.companion.ui.components.Notice
import com.avocado.companion.ui.components.SectionLabel
import com.avocado.companion.ui.components.SegmentedControl
import com.avocado.companion.ui.components.Space
import com.avocado.companion.ui.components.Tag
import com.avocado.companion.ui.components.ToggleRow
import com.avocado.companion.ui.theme.Folio

@Composable
internal fun SendBookWorkspace(
    vm: MainViewModel,
    availableCategories: List<String>,
    connected: Boolean
) {
    var category by remember { mutableStateOf("Uncategorized") }
    var optimize by remember { mutableStateOf(true) }
    var stripFonts by remember { mutableStateOf(false) }
    var grayscale by remember { mutableStateOf(true) }

    val picker = rememberLauncherForActivityResult(ActivityResultContracts.OpenDocument()) { uri ->
        if (uri != null) {
            vm.sendBookWithOptimization(uri, category, optimize, stripFonts, grayscale)
        }
    }

    FolioCard(modifier = Modifier.fillMaxWidth()) {
        Eyebrow("E-Ink EPUB Optimizer", color = Folio.Leaf)
        Text(
            "Shrink oversized EPUBs on your phone before uploading so page turns stay fast on ESP32-S31.",
            style = MaterialTheme.typography.bodySmall,
            color = Folio.InkSoft
        )
        CategoryPicker(
            selected = category,
            options = availableCategories,
            onSelect = { category = it },
            onCreate = { vm.createCategory(it) }
        )
        ToggleRow("Optimize EPUB for E-Ink", optimize, { optimize = it })
        if (optimize) {
            ToggleRow("Grayscale covers & illustrations", grayscale, { grayscale = it })
            ToggleRow("Strip embedded fonts", stripFonts, { stripFonts = it })
        }
        if (!connected) {
            Notice("Connect your e-reader over Wi-Fi or USB OTG to upload optimized EPUBs.")
        }
        FolioButton(
            text = "Choose & Upload Book",
            icon = Icons.Outlined.UploadFile,
            enabled = connected,
            onClick = { picker.launch(arrayOf("application/epub+zip", "text/plain", "*/*")) },
            modifier = Modifier.fillMaxWidth()
        )
    }
}

@Composable
internal fun KoSyncWorkspace(
    vm: MainViewModel,
    config: KoSyncConfig,
    statusNote: String,
    savedUrls: List<String>
) {
    var serverUrl by remember(config.serverUrl) { mutableStateOf(config.serverUrl) }
    var user by remember(config.user) { mutableStateOf(config.user) }
    var pass by remember(config.pass) { mutableStateOf(config.pass) }
    var matchByFilename by remember(config.matchByFilename) { mutableStateOf(config.matchByFilename) }

    FolioCard(modifier = Modifier.fillMaxWidth()) {
        Eyebrow("KOReader Cross-Sync", color = Folio.Leaf)
        if (savedUrls.isNotEmpty()) {
            ChipRow(
                items = savedUrls,
                selected = serverUrl,
                onSelect = { serverUrl = it },
                contentPadding = androidx.compose.foundation.layout.PaddingValues(0.dp)
            )
        }
        FolioTextField(serverUrl, { serverUrl = it }, label = "Server URL", placeholder = "https://sync.koreader.rocks")
        FolioTextField(user, { user = it }, label = "Username")
        FolioTextField(pass, { pass = it }, label = "Password", isPassword = true)
        ToggleRow("Match books by filename", matchByFilename, { matchByFilename = it })

        Row(Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.spacedBy(Space.sm)) {
            FolioButton(
                text = "Test Login",
                style = ButtonStyle.Secondary,
                onClick = { vm.verifyKoSyncServer(serverUrl, user, pass, registerNew = false) },
                modifier = Modifier.weight(1f),
                compact = true
            )
            FolioButton(
                text = "Register",
                style = ButtonStyle.Secondary,
                onClick = { vm.verifyKoSyncServer(serverUrl, user, pass, registerNew = true) },
                modifier = Modifier.weight(1f),
                compact = true
            )
        }
        Row(Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.spacedBy(Space.sm)) {
            FolioButton(
                text = "Save & Push",
                onClick = { vm.updateAndSyncKoSync(serverUrl, user, pass, true, matchByFilename) },
                modifier = Modifier.weight(1f),
                compact = true
            )
            FolioButton(
                text = "Sync All",
                icon = Icons.Outlined.Sync,
                style = ButtonStyle.Primary,
                onClick = { vm.crossSyncAll() },
                modifier = Modifier.weight(1f),
                compact = true
            )
        }
        if (statusNote.isNotBlank()) {
            Notice(statusNote)
        }
    }
}

@Composable
internal fun FilesAndFontsWorkspace(
    vm: MainViewModel,
    fsItems: List<RemoteFsItem>,
    settings: DeviceSettingsSnapshot?,
    connected: Boolean
) {
    val roots = listOf("books", "fonts", "dict", "apps")
    var rootIdx by remember { mutableIntStateOf(0) }
    val root = roots[rootIdx]
    var currentDir by remember { mutableStateOf("") }
    var showNewFolder by remember { mutableStateOf(false) }
    var newFolderName by remember { mutableStateOf("") }

    val fontPicker = rememberLauncherForActivityResult(ActivityResultContracts.OpenDocument()) { uri ->
        if (uri != null) vm.uploadGenericAsset(uri, "fonts")
    }
    val dictPicker = rememberLauncherForActivityResult(ActivityResultContracts.OpenDocument()) { uri ->
        if (uri != null) vm.uploadGenericAsset(uri, "dict")
    }

    LaunchedEffect(root, currentDir, connected) {
        if (connected) vm.loadFs(root, currentDir)
    }

    if (showNewFolder) {
        FolioDialog(
            title = "New Folder",
            eyebrow = "/$root/$currentDir",
            onDismiss = { showNewFolder = false; newFolderName = "" },
            confirmLabel = "Create",
            confirmEnabled = newFolderName.isNotBlank(),
            onConfirm = {
                val clean = newFolderName.trim().replace("/", "_")
                val path = if (currentDir.isBlank()) clean else "$currentDir/$clean"
                if (clean.isNotEmpty()) vm.mkdirFs(root, path, currentDir)
                newFolderName = ""
                showNewFolder = false
            }
        ) {
            FolioTextField(newFolderName, { newFolderName = it }, label = "Folder Name")
        }
    }

    FolioCard(modifier = Modifier.fillMaxWidth()) {
        Eyebrow("SD Card Browser", color = Folio.Leaf)
        SegmentedControl(
            options = listOf("Books", "Fonts", "Dict", "Apps"),
            selectedIndex = rootIdx,
            onSelect = { rootIdx = it; currentDir = "" }
        )
        Row(Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.spacedBy(Space.sm)) {
            FolioButton(
                text = "Upload Font",
                icon = Icons.Outlined.FontDownload,
                style = ButtonStyle.Secondary,
                enabled = connected,
                onClick = { fontPicker.launch(arrayOf("*/*")) },
                modifier = Modifier.weight(1f),
                compact = true
            )
            FolioButton(
                text = "Upload Dict",
                icon = Icons.AutoMirrored.Outlined.MenuBook,
                style = ButtonStyle.Secondary,
                enabled = connected,
                onClick = { dictPicker.launch(arrayOf("*/*")) },
                modifier = Modifier.weight(1f),
                compact = true
            )
        }
        if (!connected) {
            Notice("Connect via Wi-Fi or USB OTG to browse or modify e-reader folders.")
        }
        Row(Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.SpaceBetween, verticalAlignment = Alignment.CenterVertically) {
            Eyebrow("/$root/${currentDir}", color = Folio.InkSoft, modifier = Modifier.weight(1f))
            Row(horizontalArrangement = Arrangement.spacedBy(Space.xs)) {
                if (currentDir.isNotBlank()) {
                    FolioButton(
                        text = "Up",
                        style = ButtonStyle.Ghost,
                        compact = true,
                        onClick = { currentDir = currentDir.substringBeforeLast('/', "") }
                    )
                }
                if (connected) {
                    IconAction(Icons.Outlined.CreateNewFolder, "New folder", { showNewFolder = true })
                }
            }
        }
    }

    if (settings != null && settings.availableFonts.isNotEmpty() && root == "fonts") {
        SectionLabel("Active Reading Font")
        ChipRow(
            items = settings.availableFonts,
            selected = settings.readingFont,
            onSelect = { f -> if (connected) vm.applyDeviceSettings(mapOf("reading_font" to f)) },
            contentPadding = androidx.compose.foundation.layout.PaddingValues(0.dp)
        )
        SectionLabel("System UI Font")
        ChipRow(
            items = settings.availableFonts,
            selected = settings.uiFont,
            onSelect = { f -> if (connected) vm.applyDeviceSettings(mapOf("ui_font" to f)) },
            contentPadding = androidx.compose.foundation.layout.PaddingValues(0.dp)
        )
    }

    SectionLabel("Entries (${fsItems.size})")
    FolioCard(modifier = Modifier.fillMaxWidth()) {
        if (!connected) {
            Text("Device offline — connect to list /$root/ files.", style = MaterialTheme.typography.bodySmall, color = Folio.InkFaint)
        } else if (fsItems.isEmpty()) {
            Text("Directory is empty.", style = MaterialTheme.typography.bodySmall, color = Folio.InkFaint)
        } else {
            fsItems.forEachIndexed { idx, item ->
                if (idx > 0) HorizontalDivider(color = Folio.Rule)
                val rel = if (currentDir.isBlank()) item.name else "$currentDir/${item.name}"
                ListRow(
                    title = item.name,
                    subtitle = if (item.isDir) "Folder" else "${item.kb} KB",
                    icon = if (item.isDir) Icons.Outlined.Folder else Icons.AutoMirrored.Outlined.InsertDriveFile,
                    onClick = if (item.isDir) {
                        { currentDir = rel }
                    } else null,
                    trailing = {
                        Row(horizontalArrangement = Arrangement.spacedBy(2.dp), verticalAlignment = Alignment.CenterVertically) {
                            if (!item.isDir) {
                                IconAction(
                                    icon = Icons.Outlined.Download,
                                    contentDescription = "Download",
                                    tint = Folio.Leaf,
                                    onClick = { vm.downloadFsFileToPhone(root, rel) }
                                )
                            }
                            IconAction(
                                icon = Icons.Outlined.DeleteOutline,
                                contentDescription = "Delete",
                                tint = Folio.Clay,
                                onClick = { vm.deleteFs(root, rel, currentDir) }
                            )
                        }
                    }
                )
            }
        }
    }
}

@Composable
internal fun PluginsAndOtaWorkspace(vm: MainViewModel, connected: Boolean, isWifiMode: Boolean) {
    var catalog by remember { mutableStateOf<List<PluginInfoDto>>(emptyList()) }
    var installed by remember { mutableStateOf<Set<String>>(emptySet()) }
    var catalogNote by remember { mutableStateOf("Tap Refresh to load SD-card plugins from GitHub.") }
    var otaMsg by remember { mutableStateOf("") }

    FolioCard(modifier = Modifier.fillMaxWidth()) {
        Row(Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.SpaceBetween, verticalAlignment = Alignment.CenterVertically) {
            Column(Modifier.weight(1f)) {
                Eyebrow("SD-Card Plugins", color = Folio.Leaf)
                Text("RISC-V App Catalog", style = MaterialTheme.typography.titleMedium, color = Folio.Ink)
            }
            FolioButton(
                text = "Refresh",
                icon = Icons.Outlined.CloudDownload,
                style = ButtonStyle.Secondary,
                enabled = connected,
                compact = true,
                onClick = {
                    catalogNote = "Loading catalog…"
                    vm.refreshPluginsCatalog { cat, inst, msg ->
                        catalog = cat
                        installed = inst
                        catalogNote = msg
                    }
                }
            )
        }
        Text(
            if (connected) catalogNote else "Connect over Wi-Fi or USB OTG to manage plugins.",
            style = MaterialTheme.typography.bodySmall,
            color = Folio.InkFaint
        )
        catalog.forEach { item ->
            val isInst = installed.contains(item.id)
            FolioCard(tone = CardTone.Sunken, modifier = Modifier.fillMaxWidth()) {
                Row(
                    Modifier.fillMaxWidth(),
                    horizontalArrangement = Arrangement.SpaceBetween,
                    verticalAlignment = Alignment.CenterVertically
                ) {
                    Column(Modifier.weight(1f), verticalArrangement = Arrangement.spacedBy(2.dp)) {
                        Row(horizontalArrangement = Arrangement.spacedBy(Space.xs), verticalAlignment = Alignment.CenterVertically) {
                            Icon(Icons.Outlined.Extension, null, tint = Folio.Leaf)
                            Text(item.name, style = MaterialTheme.typography.titleSmall, color = Folio.Ink, maxLines = 1, overflow = TextOverflow.Ellipsis)
                            Tag("v${item.version}")
                        }
                        if (item.description.isNotBlank()) {
                            Text(item.description, style = MaterialTheme.typography.bodySmall, color = Folio.InkSoft)
                        }
                    }
                    FolioButton(
                        text = if (isInst) "Remove" else "Install",
                        style = if (isInst) ButtonStyle.Danger else ButtonStyle.Primary,
                        enabled = connected,
                        compact = true,
                        onClick = {
                            if (isInst) {
                                vm.removeDevicePlugin(item.id) { ok ->
                                    if (ok) installed = installed - item.id
                                }
                            } else {
                                vm.installGithubPlugin(item) { ok, msg ->
                                    if (ok) installed = installed + item.id
                                    catalogNote = msg
                                }
                            }
                        }
                    )
                }
            }
        }
    }

    FolioCard(modifier = Modifier.fillMaxWidth()) {
        Eyebrow("Firmware OTA", color = Folio.Leaf)
        Text("Push Latest GitHub Release", style = MaterialTheme.typography.titleMedium, color = Folio.Ink)
        Text(
            "Downloads the latest ESP32-S31 release binary from GitHub and pushes it directly to your e-reader over Wi-Fi.",
            style = MaterialTheme.typography.bodySmall,
            color = Folio.InkSoft
        )
        if (!connected || !isWifiMode) {
            Notice(
                if (!connected) "Connect your e-reader in Wi-Fi mode to push firmware OTA updates."
                else "Switch to Wi-Fi mode to push firmware OTA (unavailable in USB OTG mode)."
            )
        }
        FolioButton(
            text = "Push Latest Firmware to E-Reader",
            icon = Icons.Outlined.SystemUpdate,
            enabled = connected && isWifiMode,
            onClick = {
                otaMsg = "Checking GitHub…"
                vm.pushFirmwareOta(onStep = { otaMsg = it }) { _, msg -> otaMsg = msg }
            },
            modifier = Modifier.fillMaxWidth()
        )
        if (otaMsg.isNotBlank()) {
            Notice(otaMsg)
        }
    }
}

@Composable
internal fun GoalsAndPowerWorkspace(
    vm: MainViewModel,
    settings: DeviceSettingsSnapshot?,
    connected: Boolean,
    isUsbOtg: Boolean
) {
    var dailyGoal by remember(settings?.dailyGoalMin) { mutableStateOf((settings?.dailyGoalMin ?: 30).toString()) }
    var yearlyGoal by remember(settings?.yearlyBookGoal) { mutableStateOf((settings?.yearlyBookGoal ?: 24).toString()) }
    var standbyMinVal by remember(settings?.standbyMin) { mutableIntStateOf(settings?.standbyMin ?: 5) }
    var poweroffMinVal by remember(settings?.poweroffMin) { mutableIntStateOf(settings?.poweroffMin ?: 60) }
    var faceDownSleep by remember(settings?.faceDownSleep) { mutableStateOf(settings?.faceDownSleep ?: true) }

    val standbyOptions = remember(standbyMinVal) { (listOf(0, 2, 5, 10, 15, 30) + standbyMinVal).distinct().sorted() }
    val poweroffOptions = remember(poweroffMinVal) { (listOf(0, 30, 60, 120, 240) + poweroffMinVal).distinct().sorted() }
    fun fmtMin(m: Int) = when {
        m <= 0 -> "Off"
        m % 60 == 0 -> "${m / 60}h"
        else -> "${m}m"
    }

    FolioCard(modifier = Modifier.fillMaxWidth()) {
        Eyebrow("Reading Goals & Power", color = Folio.Leaf)
        Row(Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.spacedBy(Space.sm)) {
            FolioTextField(dailyGoal, { dailyGoal = it }, label = "Daily (min)", keyboardType = KeyboardType.Number, modifier = Modifier.weight(1f))
            FolioTextField(yearlyGoal, { yearlyGoal = it }, label = "Yearly (books)", keyboardType = KeyboardType.Number, modifier = Modifier.weight(1f))
        }
        SectionLabel("Auto-Sleep Timeout")
        ChipRow(
            items = standbyOptions.map { fmtMin(it) },
            selected = fmtMin(standbyMinVal),
            onSelect = { lbl ->
                standbyMinVal = standbyOptions.firstOrNull { fmtMin(it) == lbl } ?: standbyMinVal
            },
            contentPadding = androidx.compose.foundation.layout.PaddingValues(0.dp)
        )
        SectionLabel("Auto Power-Off Timeout")
        ChipRow(
            items = poweroffOptions.map { fmtMin(it) },
            selected = fmtMin(poweroffMinVal),
            onSelect = { lbl ->
                poweroffMinVal = poweroffOptions.firstOrNull { fmtMin(it) == lbl } ?: poweroffMinVal
            },
            contentPadding = androidx.compose.foundation.layout.PaddingValues(0.dp)
        )
        ToggleRow(
            title = "Face-Down Auto-Sleep",
            subtitle = "Sleep immediately when placed face-down to stop pocket taps",
            checked = faceDownSleep,
            onCheckedChange = { faceDownSleep = it }
        )
        if (!connected) {
            Notice("Connect via Wi-Fi or USB OTG to sync settings with your e-reader.")
        } else if (isUsbOtg) {
            Notice("USB OTG writes to sys_config.json on SD card (takes effect after exiting USB mode).")
        }
        FolioButton(
            text = "Apply Settings to E-Reader",
            enabled = connected,
            onClick = {
                val cleanDaily = (dailyGoal.trim().toIntOrNull() ?: 30).coerceIn(5, 240)
                val cleanYearly = (yearlyGoal.trim().toIntOrNull() ?: 24).coerceIn(1, 365)
                vm.applyDeviceSettings(
                    mapOf(
                        "daily_goal_min" to cleanDaily.toString(),
                        "yearly_book_goal" to cleanYearly.toString(),
                        "standby_min" to standbyMinVal.toString(),
                        "poweroff_min" to poweroffMinVal.toString(),
                        "face_down_sleep" to if (faceDownSleep) "1" else "0"
                    )
                )
            },
            modifier = Modifier.fillMaxWidth()
        )
    }
}

@Composable
internal fun LockScreenWorkspace(
    vm: MainViewModel,
    settings: DeviceSettingsSnapshot?,
    connected: Boolean
) {
    var sleepStyle by remember(settings?.sleepStyle) { mutableIntStateOf(settings?.sleepStyle ?: 0) }
    var showClock by remember(settings?.lockShowClock) { mutableStateOf(settings?.lockShowClock ?: true) }
    var showProgress by remember(settings?.lockShowProgress) { mutableStateOf(settings?.lockShowProgress ?: true) }
    var showBattery by remember(settings?.lockShowBattery) { mutableStateOf(settings?.lockShowBattery ?: true) }
    var showOwner by remember(settings?.lockShowOwner) { mutableStateOf(settings?.lockShowOwner ?: false) }
    var ownerName by remember(settings?.ownerName) { mutableStateOf(settings?.ownerName.orEmpty()) }
    var ownerContact by remember(settings?.ownerContact) { mutableStateOf(settings?.ownerContact.orEmpty()) }
    var ownerMessage by remember(settings?.ownerMessage) { mutableStateOf(settings?.ownerMessage.orEmpty()) }

    val styleLabels = listOf("Book Cover", "Wallpaper", "Clock", "Random")

    FolioCard(modifier = Modifier.fillMaxWidth()) {
        Eyebrow("Sleep & Lock Screen", color = Folio.Leaf)
        SegmentedControl(
            options = styleLabels,
            selectedIndex = sleepStyle.coerceIn(0, 3),
            onSelect = { sleepStyle = it }
        )
        ToggleRow("Show Clock on Sleep Screen", showClock, { showClock = it })
        ToggleRow("Show Reading Progress", showProgress, { showProgress = it })
        ToggleRow("Show Battery Percentage", showBattery, { showBattery = it })
        ToggleRow("Show Owner Card", showOwner, { showOwner = it })
        if (showOwner) {
            FolioTextField(ownerName, { ownerName = it }, label = "Owner Name")
            FolioTextField(ownerContact, { ownerContact = it }, label = "Phone / Email")
            FolioTextField(ownerMessage, { ownerMessage = it }, label = "If-Found Message")
        }
        FolioButton(
            text = "Save Lock Screen Layout",
            enabled = connected,
            onClick = {
                vm.applyDeviceSettings(
                    mapOf(
                        "sleep_style" to sleepStyle.toString(),
                        "lock_show_clock" to if (showClock) "1" else "0",
                        "lock_show_progress" to if (showProgress) "1" else "0",
                        "lock_show_battery" to if (showBattery) "1" else "0",
                        "lock_show_owner" to if (showOwner) "1" else "0",
                        "owner_name" to ownerName.trim(),
                        "owner_contact" to ownerContact.trim(),
                        "owner_message" to ownerMessage.trim()
                    )
                )
            },
            modifier = Modifier.fillMaxWidth()
        )
    }
}
