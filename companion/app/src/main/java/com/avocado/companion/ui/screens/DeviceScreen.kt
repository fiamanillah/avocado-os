package com.avocado.companion.ui.screens

import android.content.Intent
import com.avocado.companion.data.sync.PluginInfoDto
import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.result.contract.ActivityResultContracts
import androidx.compose.animation.AnimatedVisibility
import androidx.compose.foundation.BorderStroke
import androidx.compose.foundation.Image
import androidx.compose.foundation.background
import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.*
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.LazyRow
import androidx.compose.foundation.lazy.items
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.automirrored.outlined.ArrowBack
import androidx.compose.material.icons.automirrored.outlined.Send
import androidx.compose.material.icons.outlined.*
import androidx.compose.material3.*
import androidx.compose.runtime.*
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.graphics.Brush
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.ImageBitmap
import androidx.compose.ui.graphics.vector.ImageVector
import androidx.compose.ui.layout.ContentScale
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.text.font.FontFamily
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.input.PasswordVisualTransformation
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import androidx.compose.ui.window.Dialog
import androidx.compose.ui.window.DialogProperties
import com.avocado.companion.data.local.BookEntity
import com.avocado.companion.data.local.CategoryEntity
import com.avocado.companion.data.sync.DeviceSettingsSnapshot
import com.avocado.companion.data.sync.DeviceStatus
import com.avocado.companion.data.sync.KoSyncConfig
import com.avocado.companion.data.sync.RemoteFsItem
import com.avocado.companion.data.sync.UsbHardwareProbe
import com.avocado.companion.ui.MainViewModel
import com.avocado.companion.ui.TransportMode
import com.avocado.companion.ui.theme.*
import java.io.File
import java.text.SimpleDateFormat
import java.util.Date
import java.util.Locale

private enum class DeviceSection(val title: String, val subtitle: String, val icon: ImageVector) {
    SEND_BOOK("Send & Optimize Books", "Transfer EPUB/TXT with E-Ink optimization", Icons.AutoMirrored.Outlined.Send),
    KOSYNC("KoSync & Cross-Sync", "Server credentials & bidirectional sync", Icons.Outlined.CloudSync),
    MEDIA("Sleep Screens & Captures", "Wallpapers & E-Ink BMP screenshots", Icons.Outlined.PhotoLibrary),
    FILES("Files, Fonts & Dicts", "SD card browser, fonts & dictionaries", Icons.Outlined.FolderOpen),
    GOALS("Goals, Sleep & Power", "Reading goals, lock overlays & power", Icons.Outlined.Tune)
}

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
    val ctx = LocalContext.current
    var activeSection by remember { mutableStateOf<DeviceSection?>(null) }
    var showConnDrawer by remember { mutableStateOf(false) }
    var urlInput by remember(wifiUrl) { mutableStateOf(wifiUrl) }
    val wifiToken by vm.wifiToken.collectAsState()
    var tokenInput by remember(wifiToken) { mutableStateOf(wifiToken) }

    val usbPicker = rememberLauncherForActivityResult(ActivityResultContracts.OpenDocumentTree()) { uri ->
        if (uri != null) {
            runCatching {
                ctx.contentResolver.takePersistableUriPermission(
                    uri,
                    Intent.FLAG_GRANT_READ_URI_PERMISSION or Intent.FLAG_GRANT_WRITE_URI_PERMISSION
                )
            }
            vm.setUsbTreeUri(uri)
        }
    }

    val availableCategories = remember(categories, books) {
        (listOf("Uncategorized") + categories.map { it.name } + books.map { it.category })
            .filter { it.isNotBlank() }
            .distinct()
            .sorted()
    }

    val cachedCoversCount = remember(books) {
        books.count { it.localCoverPath.isNotBlank() && File(it.localCoverPath).exists() }
    }

    // Focused Workspace Sub-Screen (when user opens a workspace from the Hub)
    val section = activeSection
    if (section != null) {
        Column(modifier = Modifier.fillMaxSize().padding(horizontal = 14.dp, vertical = 8.dp)) {
            Surface(shape = RoundedCornerShape(16.dp), modifier = Modifier.fillMaxWidth()) {
                Row(
                    modifier = Modifier
                        .background(Brush.horizontalGradient(listOf(ObsidianHud, AvocadoRindDark)))
                        .padding(horizontal = 10.dp, vertical = 10.dp),
                    verticalAlignment = Alignment.CenterVertically,
                    horizontalArrangement = Arrangement.spacedBy(8.dp)
                ) {
                    IconButton(onClick = { activeSection = null }, modifier = Modifier.size(34.dp)) {
                        Icon(Icons.AutoMirrored.Outlined.ArrowBack, contentDescription = "Back to Hub", tint = Color.White)
                    }
                    Column(modifier = Modifier.weight(1f)) {
                        Text(section.title, style = MaterialTheme.typography.titleMedium, color = Color.White)
                        Text(section.subtitle, style = MaterialTheme.typography.labelSmall, color = CyberGlow, maxLines = 1, overflow = TextOverflow.Ellipsis)
                    }
                    StatusDotPill(connected = status.connected)
                }
            }
            Spacer(Modifier.height(10.dp))
            Box(modifier = Modifier.weight(1f)) {
                when (section) {
                    DeviceSection.SEND_BOOK -> SendBookWorkspace(vm, availableCategories)
                    DeviceSection.KOSYNC -> KoSyncWorkspace(vm, koSyncConfig, koSyncStatus, savedKoSyncUrls)
                    DeviceSection.MEDIA -> MediaWorkspace(vm, settings, wallpapers, screenshots)
                    DeviceSection.FILES -> FilesAndFontsWorkspace(vm, settings, fsItems)
                    DeviceSection.GOALS -> GoalsAndPowerWorkspace(vm, settings)
                }
            }
        }
        return
    }

    // --- Main Redesigned Avocado Device Control Hub ---
    LazyColumn(
        modifier = Modifier.fillMaxSize().padding(horizontal = 14.dp, vertical = 8.dp),
        verticalArrangement = Arrangement.spacedBy(12.dp),
        contentPadding = PaddingValues(bottom = 24.dp)
    ) {
        // 1. Live / Offline-Cached E-Reader Hero Card
        item {
            Surface(shape = RoundedCornerShape(20.dp), modifier = Modifier.fillMaxWidth()) {
                Box(
                    modifier = Modifier
                        .background(Brush.linearGradient(listOf(ObsidianHud, AvocadoRindDark)))
                        .padding(16.dp)
                ) {
                    Column(verticalArrangement = Arrangement.spacedBy(12.dp)) {
                        Row(
                            modifier = Modifier.fillMaxWidth(),
                            verticalAlignment = Alignment.CenterVertically,
                            horizontalArrangement = Arrangement.SpaceBetween
                        ) {
                            Row(
                                verticalAlignment = Alignment.CenterVertically,
                                horizontalArrangement = Arrangement.spacedBy(12.dp),
                                modifier = Modifier.weight(1f)
                            ) {
                                AvocadoLogoBadge(sizeDp = 44)
                                Column {
                                    Text(
                                        "Metalio E-Ink 4 Plus",
                                        style = MaterialTheme.typography.titleMedium.copy(fontFamily = FontFamily.Serif),
                                        color = Color.White
                                    )
                                    Text(
                                        when {
                                            status.connected -> status.transportLabel
                                            lastSyncTs > 0L -> "Offline Cache · Synced ${formatSyncTime(lastSyncTs)}"
                                            else -> "Not yet connected"
                                        },
                                        style = MonoMetricStyle,
                                        color = CyberGlow,
                                        maxLines = 1,
                                        overflow = TextOverflow.Ellipsis
                                    )
                                }
                            }
                            StatusDotPill(connected = status.connected)
                        }

                        // Compact Device Telemetry Strip (works both live & offline-cached)
                        Row(modifier = Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                            HubMetricTile(
                                label = "BATTERY",
                                value = if (status.battery >= 0) "${status.battery}%" else "—",
                                modifier = Modifier.weight(1f)
                            )
                            HubMetricTile(
                                label = "BOOKS",
                                value = "${maxOf(books.size, status.booksCount)}",
                                modifier = Modifier.weight(1f)
                            )
                            HubMetricTile(
                                label = "COVERS",
                                value = "$cachedCoversCount/${books.size}",
                                modifier = Modifier.weight(1f)
                            )
                            HubMetricTile(
                                label = "STREAK",
                                value = "${status.streak}d",
                                modifier = Modifier.weight(1f)
                            )
                        }

                        // Primary Actions: Auto-Detect, Full Sync, Connection Drawer Toggle
                        Row(modifier = Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                            Button(
                                onClick = { vm.autoDetectDevice() },
                                enabled = !isAutoDetecting,
                                colors = ButtonDefaults.buttonColors(containerColor = CyberGlow, contentColor = InkBlack),
                                shape = RoundedCornerShape(11.dp),
                                modifier = Modifier.weight(1.1f)
                            ) {
                                if (isAutoDetecting) {
                                    CircularProgressIndicator(modifier = Modifier.size(15.dp), strokeWidth = 2.dp, color = InkBlack)
                                } else {
                                    Icon(Icons.Outlined.Radar, contentDescription = null, modifier = Modifier.size(16.dp))
                                }
                                Spacer(Modifier.width(5.dp))
                                Text(if (isAutoDetecting) "Scanning" else "Auto-Detect", maxLines = 1)
                            }
                            OutlinedButton(
                                onClick = { vm.connectAndSync() },
                                border = BorderStroke(1.dp, CyberGlow.copy(alpha = 0.6f)),
                                shape = RoundedCornerShape(11.dp),
                                modifier = Modifier.weight(1f)
                            ) {
                                Icon(Icons.Outlined.Sync, contentDescription = null, tint = Color.White, modifier = Modifier.size(16.dp))
                                Spacer(Modifier.width(5.dp))
                                Text("Sync All", color = Color.White, maxLines = 1)
                            }
                            Surface(
                                onClick = { showConnDrawer = !showConnDrawer },
                                shape = RoundedCornerShape(11.dp),
                                color = if (showConnDrawer) CyberGlow.copy(alpha = 0.25f) else Color.White.copy(alpha = 0.1f),
                                border = BorderStroke(1.dp, Color.White.copy(alpha = 0.2f))
                            ) {
                                Icon(
                                    if (showConnDrawer) Icons.Outlined.ExpandLess else Icons.Outlined.SettingsEthernet,
                                    contentDescription = "Connection Options",
                                    tint = Color.White,
                                    modifier = Modifier.padding(10.dp).size(18.dp)
                                )
                            }
                        }

                        // Collapsible Connection Setup (Wi-Fi / Hotspot / USB OTG)
                        AnimatedVisibility(visible = showConnDrawer || !status.connected) {
                            Surface(
                                shape = RoundedCornerShape(14.dp),
                                color = Color.Black.copy(alpha = 0.24f),
                                border = BorderStroke(1.dp, Color.White.copy(alpha = 0.14f)),
                                modifier = Modifier.fillMaxWidth()
                            ) {
                                Column(modifier = Modifier.padding(12.dp), verticalArrangement = Arrangement.spacedBy(8.dp)) {
                                    Text(autoDetectNote, style = MaterialTheme.typography.labelSmall, color = Color.White.copy(alpha = 0.85f))
                                    Row(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                                        TransportPill(
                                            label = "Wi-Fi / Hotspot",
                                            selected = transportMode == TransportMode.WIFI,
                                            modifier = Modifier.weight(1f),
                                            onClick = { vm.setTransportMode(TransportMode.WIFI) }
                                        )
                                        TransportPill(
                                            label = "USB OTG Drive",
                                            selected = transportMode == TransportMode.USB_OTG,
                                            modifier = Modifier.weight(1f),
                                            onClick = { vm.setTransportMode(TransportMode.USB_OTG) }
                                        )
                                    }
                                    if (transportMode == TransportMode.WIFI) {
                                        Row(horizontalArrangement = Arrangement.spacedBy(6.dp), verticalAlignment = Alignment.CenterVertically) {
                                            OutlinedTextField(
                                                value = urlInput,
                                                onValueChange = { urlInput = it },
                                                placeholder = { Text("http://192.168.4.1:8080", color = Color.White.copy(alpha = 0.5f)) },
                                                singleLine = true,
                                                colors = OutlinedTextFieldDefaults.colors(
                                                    focusedTextColor = Color.White,
                                                    unfocusedTextColor = Color.White,
                                                    focusedBorderColor = CyberGlow,
                                                    unfocusedBorderColor = Color.White.copy(alpha = 0.35f)
                                                ),
                                                modifier = Modifier.weight(1f)
                                            )
                                            Button(
                                                onClick = {
                                                    vm.setWifiToken(tokenInput)
                                                    vm.setWifiUrl(urlInput)
                                                },
                                                colors = ButtonDefaults.buttonColors(containerColor = CyberGlow, contentColor = InkBlack),
                                                shape = RoundedCornerShape(10.dp)
                                            ) { Text("Connect") }
                                        }
                                        OutlinedTextField(
                                            value = tokenInput,
                                            onValueChange = { tokenInput = it },
                                            placeholder = { Text("6-digit Pairing Token (from Transfer screen)", color = Color.White.copy(alpha = 0.5f)) },
                                            singleLine = true,
                                            colors = OutlinedTextFieldDefaults.colors(
                                                focusedTextColor = Color.White,
                                                unfocusedTextColor = Color.White,
                                                focusedBorderColor = CyberGlow,
                                                unfocusedBorderColor = Color.White.copy(alpha = 0.35f)
                                            ),
                                            modifier = Modifier.fillMaxWidth()
                                        )
                                    } else {
                                        Text(
                                            usbHardware.label.ifBlank {
                                                if (usbHardware.detected) "USB device attached — pick Metalio SD root"
                                                else "Connect Metalio via USB-C OTG & enable USB Drive mode"
                                            },
                                            style = MaterialTheme.typography.labelSmall,
                                            color = CyberGlow
                                        )
                                        Button(
                                            onClick = { usbPicker.launch(null) },
                                            colors = ButtonDefaults.buttonColors(containerColor = CyberGlow, contentColor = InkBlack),
                                            shape = RoundedCornerShape(10.dp),
                                            modifier = Modifier.fillMaxWidth()
                                        ) {
                                            Icon(Icons.Outlined.Usb, contentDescription = null, modifier = Modifier.size(16.dp))
                                            Spacer(Modifier.width(6.dp))
                                            Text("Select Metalio USB SD Root")
                                        }
                                    }
                                }
                            }
                        }
                    }
                }
            }
        }

        // 2. Clean 2x2 Workspace Bento Grid
        item {
            Text("Device Workspaces", style = MaterialTheme.typography.titleMedium, color = InkBlack)
        }

        item {
            Column(verticalArrangement = Arrangement.spacedBy(10.dp)) {
                Row(modifier = Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.spacedBy(10.dp)) {
                    WorkspaceHubCard(
                        section = DeviceSection.SEND_BOOK,
                        badge = "${availableCategories.size} categories",
                        accent = AvocadoSage,
                        modifier = Modifier.weight(1f),
                        onClick = { activeSection = DeviceSection.SEND_BOOK }
                    )
                    WorkspaceHubCard(
                        section = DeviceSection.KOSYNC,
                        badge = if (koSyncConfig.isReady) "Ready · ${koSyncConfig.user}" else "Setup Server",
                        accent = OchreAccent,
                        modifier = Modifier.weight(1f),
                        onClick = { activeSection = DeviceSection.KOSYNC }
                    )
                }
                Row(modifier = Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.spacedBy(10.dp)) {
                    WorkspaceHubCard(
                        section = DeviceSection.MEDIA,
                        badge = "${wallpapers.size} sleep · ${screenshots.size} shots",
                        accent = AvocadoRindDark,
                        modifier = Modifier.weight(1f),
                        onClick = {
                            vm.loadMediaLists()
                            activeSection = DeviceSection.MEDIA
                        }
                    )
                    WorkspaceHubCard(
                        section = DeviceSection.FILES,
                        badge = "${settings?.availableFonts?.size ?: 0} fonts · ${settings?.availableDicts?.size ?: 0} dicts",
                        accent = AvocadoSage,
                        modifier = Modifier.weight(1f),
                        onClick = {
                            vm.loadFs("books", "")
                            activeSection = DeviceSection.FILES
                        }
                    )
                }
            }
        }

        // 3. Goals & Power Compact Row
        item {
            Surface(
                onClick = { activeSection = DeviceSection.GOALS },
                shape = RoundedCornerShape(16.dp),
                color = CardWhite,
                border = BorderStroke(1.dp, BorderGray),
                modifier = Modifier.fillMaxWidth()
            ) {
                Row(
                    modifier = Modifier.padding(14.dp),
                    verticalAlignment = Alignment.CenterVertically,
                    horizontalArrangement = Arrangement.spacedBy(12.dp)
                ) {
                    Surface(shape = RoundedCornerShape(12.dp), color = AvocadoSoft) {
                        Icon(
                            Icons.Outlined.Tune,
                            contentDescription = null,
                            tint = InkBlack,
                            modifier = Modifier.padding(10.dp).size(22.dp)
                        )
                    }
                    Column(modifier = Modifier.weight(1f)) {
                        Text("Goals, Sleep Screen & Power", style = MaterialTheme.typography.titleSmall, color = InkBlack)
                        Text(
                            if (settings != null) "Daily ${settings.dailyGoalMin}m · Yearly ${settings.yearlyBookGoal} books · Standby ${settings.standbyMin}m"
                            else "Manage daily goals, lock screen widgets & power profile",
                            style = MaterialTheme.typography.bodySmall,
                            color = MutedGray
                        )
                    }
                    Icon(Icons.Outlined.ChevronRight, contentDescription = null, tint = MutedGray)
                }
            }
        }

        // 4. Local Offline Cache Control Card
        item {
            Surface(
                shape = RoundedCornerShape(16.dp),
                color = CardWhite,
                border = BorderStroke(1.dp, BorderGray),
                modifier = Modifier.fillMaxWidth()
            ) {
                Column(modifier = Modifier.padding(14.dp), verticalArrangement = Arrangement.spacedBy(10.dp)) {
                    Row(
                        modifier = Modifier.fillMaxWidth(),
                        horizontalArrangement = Arrangement.SpaceBetween,
                        verticalAlignment = Alignment.CenterVertically
                    ) {
                        Row(verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                            Icon(Icons.Outlined.OfflinePin, contentDescription = null, tint = AvocadoSage)
                            Column {
                                Text("Local Offline Cache", style = MaterialTheme.typography.titleSmall, color = InkBlack)
                                Text(
                                    "${books.size} books · $cachedCoversCount reader covers · ${wallpapers.size + screenshots.size} media cached",
                                    style = MaterialTheme.typography.labelSmall,
                                    color = MutedGray
                                )
                            }
                        }
                    }
                    Text(
                        "One-time sync saves your e-reader covers, reader-first metadata, categories, clippings & stats locally for instant offline browsing.",
                        style = MaterialTheme.typography.bodySmall,
                        color = MutedGray
                    )
                    Row(horizontalArrangement = Arrangement.spacedBy(8.dp), modifier = Modifier.fillMaxWidth()) {
                        Button(
                            onClick = { vm.fetchAllBooksMetadata(onlyMissing = false) },
                            colors = ButtonDefaults.buttonColors(containerColor = InkBlack),
                            shape = RoundedCornerShape(10.dp),
                            modifier = Modifier.weight(1.3f)
                        ) {
                            Icon(Icons.Outlined.DownloadForOffline, contentDescription = null, modifier = Modifier.size(16.dp))
                            Spacer(Modifier.width(5.dp))
                            Text("Cache Covers & Meta")
                        }
                        OutlinedButton(
                            onClick = { vm.clearLocalMediaCache() },
                            shape = RoundedCornerShape(10.dp),
                            modifier = Modifier.weight(0.9f)
                        ) {
                            Text("Clear Cache")
                        }
                    }
                }
            }
        }
    }
}

@Composable
private fun WorkspaceHubCard(
    section: DeviceSection,
    badge: String,
    accent: Color,
    modifier: Modifier = Modifier,
    onClick: () -> Unit
) {
    Surface(
        onClick = onClick,
        shape = RoundedCornerShape(16.dp),
        color = CardWhite,
        border = BorderStroke(1.dp, BorderGray),
        modifier = modifier
    ) {
        Column(
            modifier = Modifier.padding(14.dp),
            verticalArrangement = Arrangement.spacedBy(10.dp)
        ) {
            Row(
                modifier = Modifier.fillMaxWidth(),
                horizontalArrangement = Arrangement.SpaceBetween,
                verticalAlignment = Alignment.CenterVertically
            ) {
                Surface(shape = RoundedCornerShape(11.dp), color = accent.copy(alpha = 0.14f)) {
                    Icon(
                        section.icon,
                        contentDescription = null,
                        tint = accent,
                        modifier = Modifier.padding(9.dp).size(22.dp)
                    )
                }
                Icon(Icons.Outlined.ArrowOutward, contentDescription = null, tint = MutedGray, modifier = Modifier.size(16.dp))
            }
            Column(verticalArrangement = Arrangement.spacedBy(3.dp)) {
                Text(section.title, style = MaterialTheme.typography.titleSmall, color = InkBlack, maxLines = 2)
                Surface(shape = RoundedCornerShape(6.dp), color = AvocadoSoft) {
                    Text(
                        badge,
                        style = MonoMetricStyle.copy(fontSize = 10.sp),
                        color = InkBlack,
                        maxLines = 1,
                        overflow = TextOverflow.Ellipsis,
                        modifier = Modifier.padding(horizontal = 6.dp, vertical = 2.dp)
                    )
                }
            }
        }
    }
}

@Composable
private fun HubMetricTile(label: String, value: String, modifier: Modifier = Modifier) {
    Surface(
        modifier = modifier,
        shape = RoundedCornerShape(10.dp),
        color = Color.White.copy(alpha = 0.09f),
        border = BorderStroke(1.dp, Color.White.copy(alpha = 0.14f))
    ) {
        Column(
            modifier = Modifier.padding(horizontal = 6.dp, vertical = 6.dp),
            horizontalAlignment = Alignment.CenterHorizontally
        ) {
            Text(label, style = MonoMetricStyle.copy(fontSize = 9.sp), color = Color.White.copy(alpha = 0.65f))
            Text(value, style = MonoMetricStyle.copy(fontSize = 12.sp), color = CyberGlow, maxLines = 1)
        }
    }
}

@Composable
private fun StatusDotPill(connected: Boolean) {
    Surface(
        shape = RoundedCornerShape(999.dp),
        color = if (connected) CyberGlow.copy(alpha = 0.22f) else Color.White.copy(alpha = 0.1f),
        border = BorderStroke(1.dp, if (connected) CyberGlow else Color.White.copy(alpha = 0.25f))
    ) {
        Row(
            modifier = Modifier.padding(horizontal = 8.dp, vertical = 4.dp),
            verticalAlignment = Alignment.CenterVertically,
            horizontalArrangement = Arrangement.spacedBy(5.dp)
        ) {
            Box(
                modifier = Modifier
                    .size(7.dp)
                    .clip(CircleShape)
                    .background(if (connected) CyberGlow else Color(0xFFD97706))
            )
            Text(
                if (connected) "LIVE" else "CACHED",
                style = MonoMetricStyle.copy(fontSize = 10.sp),
                color = Color.White
            )
        }
    }
}

@Composable
private fun TransportPill(label: String, selected: Boolean, modifier: Modifier = Modifier, onClick: () -> Unit) {
    Surface(
        onClick = onClick,
        shape = RoundedCornerShape(10.dp),
        color = if (selected) CyberGlow else Color.White.copy(alpha = 0.08f),
        border = BorderStroke(1.dp, if (selected) CyberGlow else Color.White.copy(alpha = 0.2f)),
        modifier = modifier
    ) {
        Box(modifier = Modifier.padding(vertical = 8.dp), contentAlignment = Alignment.Center) {
            Text(
                label,
                style = MaterialTheme.typography.labelMedium,
                color = if (selected) InkBlack else Color.White
            )
        }
    }
}

@Composable
private fun SendBookWorkspace(vm: MainViewModel, availableCategories: List<String>) {
    var category by remember { mutableStateOf("Uncategorized") }
    var optimize by remember { mutableStateOf(true) }
    var grayscale by remember { mutableStateOf(true) }
    var stripFonts by remember { mutableStateOf(false) }

    val picker = rememberLauncherForActivityResult(ActivityResultContracts.OpenDocument()) { uri ->
        if (uri != null) {
            vm.sendBookWithOptimization(uri, category, optimize, stripFonts, grayscale)
        }
    }

    LazyColumn(verticalArrangement = Arrangement.spacedBy(12.dp), contentPadding = PaddingValues(bottom = 24.dp)) {
        item {
            Surface(
                shape = RoundedCornerShape(16.dp),
                color = CardWhite,
                border = BorderStroke(1.dp, BorderGray),
                modifier = Modifier.fillMaxWidth()
            ) {
                Column(modifier = Modifier.padding(14.dp), verticalArrangement = Arrangement.spacedBy(12.dp)) {
                    Text("Send & Optimize for Metalio E-Ink 4 Plus", style = MaterialTheme.typography.titleMedium)
                    CategoryDropdownSelector(
                        selectedCategory = category,
                        availableCategories = availableCategories,
                        onSelectCategory = { category = it },
                        onCreateCategory = { vm.createCategory(it) },
                        label = "Assign Category on Transfer"
                    )
                    Surface(shape = RoundedCornerShape(12.dp), color = SurfaceWarm) {
                        Column(modifier = Modifier.padding(10.dp), verticalArrangement = Arrangement.spacedBy(4.dp)) {
                            ToggleRow("Optimize EPUB locally before upload", optimize) { optimize = it }
                            if (optimize) {
                                ToggleRow("Convert images to 4-bit E-Ink grayscale", grayscale) { grayscale = it }
                                ToggleRow("Strip embedded fonts (faster page turns)", stripFonts) { stripFonts = it }
                            }
                        }
                    }
                    Button(
                        onClick = { picker.launch(arrayOf("application/epub+zip", "text/plain", "application/octet-stream")) },
                        colors = ButtonDefaults.buttonColors(containerColor = InkBlack),
                        shape = RoundedCornerShape(12.dp),
                        modifier = Modifier.fillMaxWidth()
                    ) {
                        Icon(Icons.AutoMirrored.Outlined.Send, contentDescription = null, modifier = Modifier.size(18.dp))
                        Spacer(Modifier.width(8.dp))
                        Text("Pick EPUB / TXT & Send to Reader")
                    }
                }
            }
        }
    }
}

@Composable
private fun KoSyncWorkspace(
    vm: MainViewModel,
    koSyncConfig: KoSyncConfig,
    koSyncStatus: String,
    savedKoSyncUrls: List<String>
) {
    var serverUrl by remember(koSyncConfig.serverUrl) { mutableStateOf(koSyncConfig.serverUrl) }
    var user by remember(koSyncConfig.user) { mutableStateOf(koSyncConfig.user) }
    var pass by remember(koSyncConfig.pass) { mutableStateOf(koSyncConfig.pass) }
    var matchByFilename by remember(koSyncConfig.matchByFilename) { mutableStateOf(koSyncConfig.matchByFilename) }
    var credsExpanded by remember(koSyncConfig.isReady) { mutableStateOf(!koSyncConfig.isReady) }
    var urlDropdownOpen by remember { mutableStateOf(false) }

    LazyColumn(verticalArrangement = Arrangement.spacedBy(12.dp), contentPadding = PaddingValues(bottom = 24.dp)) {
        item {
            Surface(
                shape = RoundedCornerShape(16.dp),
                color = CardWhite,
                border = BorderStroke(1.dp, BorderGray),
                modifier = Modifier.fillMaxWidth()
            ) {
                Column(modifier = Modifier.padding(14.dp), verticalArrangement = Arrangement.spacedBy(10.dp)) {
                    Row(
                        modifier = Modifier.fillMaxWidth().clickable { credsExpanded = !credsExpanded },
                        horizontalArrangement = Arrangement.SpaceBetween,
                        verticalAlignment = Alignment.CenterVertically
                    ) {
                        Column(modifier = Modifier.weight(1f)) {
                            Text("Co-Sync Reader Server Credentials", style = MaterialTheme.typography.titleMedium)
                            Text(
                                if (koSyncConfig.isReady) "${koSyncConfig.user} · ${koSyncConfig.serverUrl}"
                                else "Tap to configure server URL & credentials",
                                style = MonoMetricStyle,
                                color = if (koSyncConfig.isReady) AvocadoSage else MutedGray,
                                maxLines = 1,
                                overflow = TextOverflow.Ellipsis
                            )
                        }
                        Icon(
                            if (credsExpanded) Icons.Outlined.ExpandLess else Icons.Outlined.ExpandMore,
                            contentDescription = "Toggle Credentials",
                            tint = InkBlack
                        )
                    }

                    AnimatedVisibility(visible = credsExpanded) {
                        Column(verticalArrangement = Arrangement.spacedBy(8.dp)) {
                            HorizontalDivider(color = BorderGray)
                            Box {
                                OutlinedTextField(
                                    value = serverUrl,
                                    onValueChange = { serverUrl = it },
                                    label = { Text("KoSync Server Address") },
                                    singleLine = true,
                                    trailingIcon = {
                                        IconButton(onClick = { urlDropdownOpen = true }) {
                                            Icon(Icons.Outlined.ArrowDropDown, contentDescription = "Saved URLs")
                                        }
                                    },
                                    modifier = Modifier.fillMaxWidth()
                                )
                                DropdownMenu(expanded = urlDropdownOpen, onDismissRequest = { urlDropdownOpen = false }) {
                                    (savedKoSyncUrls + "https://sync.koreader.rocks").distinct().forEach { preset ->
                                        DropdownMenuItem(
                                            text = { Text(preset, style = MonoMetricStyle) },
                                            onClick = { serverUrl = preset; urlDropdownOpen = false }
                                        )
                                    }
                                }
                            }
                            Row(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                                OutlinedTextField(
                                    value = user,
                                    onValueChange = { user = it },
                                    label = { Text("Username") },
                                    singleLine = true,
                                    modifier = Modifier.weight(1f)
                                )
                                OutlinedTextField(
                                    value = pass,
                                    onValueChange = { pass = it },
                                    label = { Text("Password") },
                                    singleLine = true,
                                    visualTransformation = PasswordVisualTransformation(),
                                    modifier = Modifier.weight(1f)
                                )
                            }
                            ToggleRow("Match books by filename MD5", matchByFilename) { matchByFilename = it }
                            Row(horizontalArrangement = Arrangement.spacedBy(8.dp), modifier = Modifier.fillMaxWidth()) {
                                OutlinedButton(
                                    onClick = { vm.verifyKoSyncServer(serverUrl, user, pass, registerNew = false) },
                                    modifier = Modifier.weight(1f)
                                ) { Text("Verify") }
                                OutlinedButton(
                                    onClick = { vm.verifyKoSyncServer(serverUrl, user, pass, registerNew = true) },
                                    modifier = Modifier.weight(1f)
                                ) { Text("Register") }
                                Button(
                                    onClick = {
                                        vm.updateAndSyncKoSync(serverUrl, user, pass, true, matchByFilename)
                                        credsExpanded = false
                                    },
                                    colors = ButtonDefaults.buttonColors(containerColor = InkBlack),
                                    modifier = Modifier.weight(1f)
                                ) { Text("Save") }
                            }
                        }
                    }
                }
            }
        }

        item {
            Surface(
                shape = RoundedCornerShape(16.dp),
                color = CardWhite,
                border = BorderStroke(1.dp, BorderGray),
                modifier = Modifier.fillMaxWidth()
            ) {
                Column(modifier = Modifier.padding(14.dp), verticalArrangement = Arrangement.spacedBy(10.dp)) {
                    Text("Bidirectional Cross-Sync", style = MaterialTheme.typography.titleMedium)
                    Text(
                        "Reconciles reading progress, categories, and clippings across Metalio E-Ink 4 Plus, this Android app's offline cache, and your KoSync server.",
                        style = MaterialTheme.typography.bodySmall,
                        color = MutedGray
                    )
                    if (koSyncStatus.isNotBlank()) {
                        Surface(shape = RoundedCornerShape(10.dp), color = AvocadoSoft) {
                            Text(koSyncStatus, style = MonoMetricStyle, color = InkBlack, modifier = Modifier.padding(10.dp))
                        }
                    }
                    Button(
                        onClick = { vm.crossSyncAll() },
                        colors = ButtonDefaults.buttonColors(containerColor = AvocadoSage),
                        shape = RoundedCornerShape(12.dp),
                        modifier = Modifier.fillMaxWidth()
                    ) {
                        Icon(Icons.Outlined.CloudSync, contentDescription = null, modifier = Modifier.size(18.dp))
                        Spacer(Modifier.width(8.dp))
                        Text("Cross-Sync Reader ↔ App ↔ Server")
                    }
                }
            }
        }
    }
}

@Composable
private fun MediaWorkspace(
    vm: MainViewModel,
    settings: DeviceSettingsSnapshot?,
    wallpapers: List<RemoteFsItem>,
    screenshots: List<RemoteFsItem>
) {
    val ctx = LocalContext.current
    var inspectTarget by remember { mutableStateOf<Pair<String, RemoteFsItem>?>(null) }
    val wallpaperPicker = rememberLauncherForActivityResult(ActivityResultContracts.GetContent()) { uri ->
        if (uri != null) vm.sendOptimizedWallpaper(uri, activateNow = true)
    }

    val activeTarget = inspectTarget
    if (activeTarget != null) {
        MediaInspectorDialog(
            vm = vm,
            root = activeTarget.first,
            item = activeTarget.second,
            onSetAsSleep = if (activeTarget.first == "wallpapers") {
                { vm.applyDeviceSettings(mapOf("selected_wallpaper" to activeTarget.second.name, "sleep_style" to "1")) }
            } else null,
            onSaveToPhone = { vm.saveImageToPhoneGallery(activeTarget.first, activeTarget.second.name) },
            onShare = {
                vm.saveImageToPhoneGallery(activeTarget.first, activeTarget.second.name) { uri ->
                    val shareIntent = Intent(Intent.ACTION_SEND).apply {
                        type = "image/*"
                        putExtra(Intent.EXTRA_STREAM, uri)
                        addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION)
                    }
                    ctx.startActivity(Intent.createChooser(shareIntent, "Share ${activeTarget.second.name}"))
                }
            },
            onDelete = {
                vm.deleteMediaFile(activeTarget.first, activeTarget.second.name)
                inspectTarget = null
            },
            onDismiss = { inspectTarget = null }
        )
    }

    LazyColumn(verticalArrangement = Arrangement.spacedBy(12.dp), contentPadding = PaddingValues(bottom = 24.dp)) {
        item {
            Row(horizontalArrangement = Arrangement.spacedBy(8.dp), modifier = Modifier.fillMaxWidth()) {
                Button(
                    onClick = { wallpaperPicker.launch("image/*") },
                    colors = ButtonDefaults.buttonColors(containerColor = InkBlack),
                    shape = RoundedCornerShape(11.dp),
                    modifier = Modifier.weight(1.3f)
                ) {
                    Icon(Icons.Outlined.AddPhotoAlternate, contentDescription = null, modifier = Modifier.size(17.dp))
                    Spacer(Modifier.width(6.dp))
                    Text("Upload Sleep Screen")
                }
                OutlinedButton(
                    onClick = { vm.loadMediaLists() },
                    shape = RoundedCornerShape(11.dp),
                    modifier = Modifier.weight(0.7f)
                ) {
                    Icon(Icons.Outlined.Refresh, contentDescription = null, modifier = Modifier.size(16.dp))
                    Spacer(Modifier.width(4.dp))
                    Text("Refresh")
                }
            }
        }

        // Wallpapers Section
        item {
            Text("Sleep Wallpapers (${wallpapers.size})", style = MaterialTheme.typography.titleSmall, color = InkBlack)
        }
        if (wallpapers.isEmpty()) {
            item {
                Surface(shape = RoundedCornerShape(12.dp), color = SurfaceWarm, modifier = Modifier.fillMaxWidth()) {
                    Text("No wallpapers cached yet. Upload one or tap Refresh while connected.", style = MaterialTheme.typography.bodySmall, color = MutedGray, modifier = Modifier.padding(12.dp))
                }
            }
        } else {
            items(wallpapers.chunked(2)) { pair ->
                Row(horizontalArrangement = Arrangement.spacedBy(10.dp), modifier = Modifier.fillMaxWidth()) {
                    pair.forEach { item ->
                        val isActive = settings?.selectedWallpaper == item.name
                        MediaPreviewCard(
                            vm = vm,
                            root = "wallpapers",
                            item = item,
                            badge = if (isActive) "ACTIVE" else "${item.kb}KB",
                            modifier = Modifier.weight(1f),
                            onClick = { inspectTarget = "wallpapers" to item }
                        )
                    }
                    if (pair.size == 1) Spacer(Modifier.weight(1f))
                }
            }
        }

        // E-Ink Screenshots Section
        item {
            Text("E-Ink Screenshots (${screenshots.size})", style = MaterialTheme.typography.titleSmall, color = InkBlack)
        }
        if (screenshots.isEmpty()) {
            item {
                Surface(shape = RoundedCornerShape(12.dp), color = SurfaceWarm, modifier = Modifier.fillMaxWidth()) {
                    Text("No screenshots found. Capture a screen on Metalio and tap Refresh.", style = MaterialTheme.typography.bodySmall, color = MutedGray, modifier = Modifier.padding(12.dp))
                }
            }
        } else {
            items(screenshots.chunked(2)) { pair ->
                Row(horizontalArrangement = Arrangement.spacedBy(10.dp), modifier = Modifier.fillMaxWidth()) {
                    pair.forEach { item ->
                        MediaPreviewCard(
                            vm = vm,
                            root = "screenshots",
                            item = item,
                            badge = "${item.kb}KB",
                            modifier = Modifier.weight(1f),
                            onClick = { inspectTarget = "screenshots" to item }
                        )
                    }
                    if (pair.size == 1) Spacer(Modifier.weight(1f))
                }
            }
        }
    }
}

@Composable
private fun MediaPreviewCard(
    vm: MainViewModel,
    root: String,
    item: RemoteFsItem,
    badge: String,
    modifier: Modifier = Modifier,
    onClick: () -> Unit
) {
    var bmp by remember(root, item.name) { mutableStateOf<ImageBitmap?>(null) }
    var loading by remember(root, item.name) { mutableStateOf(true) }

    LaunchedEffect(root, item.name) {
        loading = true
        bmp = vm.loadMediaPreviewBitmap(root, item.name)
        loading = false
    }

    Surface(
        onClick = onClick,
        shape = RoundedCornerShape(13.dp),
        color = CardWhite,
        border = BorderStroke(1.dp, BorderGray),
        modifier = modifier
    ) {
        Column {
            Box(
                modifier = Modifier
                    .fillMaxWidth()
                    .aspectRatio(9f / 16f)
                    .background(ObsidianHud),
                contentAlignment = Alignment.Center
            ) {
                if (bmp != null) {
                    Image(
                        bitmap = bmp!!,
                        contentDescription = item.name,
                        contentScale = ContentScale.Crop,
                        modifier = Modifier.fillMaxSize()
                    )
                } else if (loading) {
                    CircularProgressIndicator(modifier = Modifier.size(22.dp), strokeWidth = 2.dp, color = CyberGlow)
                } else {
                    Icon(Icons.Outlined.BrokenImage, contentDescription = null, tint = Color.White.copy(alpha = 0.5f))
                }
                Surface(
                    modifier = Modifier.align(Alignment.TopEnd).padding(6.dp),
                    shape = RoundedCornerShape(6.dp),
                    color = ObsidianHud.copy(alpha = 0.82f)
                ) {
                    Text(badge, style = MonoMetricStyle.copy(fontSize = 9.5.sp), color = CyberGlow, modifier = Modifier.padding(horizontal = 6.dp, vertical = 2.dp))
                }
            }
            Text(
                item.name,
                style = MaterialTheme.typography.labelSmall,
                maxLines = 1,
                overflow = TextOverflow.Ellipsis,
                modifier = Modifier.padding(horizontal = 8.dp, vertical = 6.dp)
            )
        }
    }
}

@Composable
private fun MediaInspectorDialog(
    vm: MainViewModel,
    root: String,
    item: RemoteFsItem,
    onSetAsSleep: (() -> Unit)?,
    onSaveToPhone: () -> Unit,
    onShare: () -> Unit,
    onDelete: () -> Unit,
    onDismiss: () -> Unit
) {
    var bmp by remember(root, item.name) { mutableStateOf<ImageBitmap?>(null) }
    LaunchedEffect(root, item.name) {
        bmp = vm.loadMediaPreviewBitmap(root, item.name)
    }

    Dialog(onDismissRequest = onDismiss, properties = DialogProperties(usePlatformDefaultWidth = false)) {
        Surface(
            shape = RoundedCornerShape(20.dp),
            color = ObsidianHud,
            modifier = Modifier.fillMaxWidth(0.92f).padding(vertical = 24.dp)
        ) {
            Column(modifier = Modifier.padding(14.dp), verticalArrangement = Arrangement.spacedBy(10.dp)) {
                Row(
                    modifier = Modifier.fillMaxWidth(),
                    horizontalArrangement = Arrangement.SpaceBetween,
                    verticalAlignment = Alignment.CenterVertically
                ) {
                    Column(modifier = Modifier.weight(1f)) {
                        Text(item.name, style = MaterialTheme.typography.titleSmall, color = Color.White, maxLines = 1, overflow = TextOverflow.Ellipsis)
                        val dims = bmp?.let { "${it.width}×${it.height}px · ${item.kb} KB" } ?: "${item.kb} KB"
                        Text(dims, style = MonoMetricStyle, color = CyberGlow)
                    }
                    IconButton(onClick = onDismiss) {
                        Icon(Icons.Outlined.Close, contentDescription = "Close", tint = Color.White)
                    }
                }
                Box(
                    modifier = Modifier
                        .fillMaxWidth()
                        .heightIn(min = 240.dp, max = 420.dp)
                        .clip(RoundedCornerShape(12.dp))
                        .background(Color.Black),
                    contentAlignment = Alignment.Center
                ) {
                    if (bmp != null) {
                        Image(bitmap = bmp!!, contentDescription = item.name, contentScale = ContentScale.Fit, modifier = Modifier.fillMaxSize())
                    } else {
                        CircularProgressIndicator(color = CyberGlow)
                    }
                }
                Row(horizontalArrangement = Arrangement.spacedBy(8.dp), modifier = Modifier.fillMaxWidth()) {
                    if (onSetAsSleep != null) {
                        Button(
                            onClick = onSetAsSleep,
                            colors = ButtonDefaults.buttonColors(containerColor = CyberGlow, contentColor = InkBlack),
                            modifier = Modifier.weight(1f)
                        ) { Text("Set Sleep") }
                    }
                    Button(
                        onClick = onSaveToPhone,
                        colors = ButtonDefaults.buttonColors(containerColor = AvocadoSage),
                        modifier = Modifier.weight(1f)
                    ) { Text("Save") }
                    OutlinedButton(onClick = onShare, modifier = Modifier.weight(0.85f)) {
                        Text("Share", color = Color.White)
                    }
                }
                TextButton(onClick = onDelete, modifier = Modifier.align(Alignment.End)) {
                    Icon(Icons.Outlined.DeleteOutline, contentDescription = null, tint = Color(0xFFF87171), modifier = Modifier.size(16.dp))
                    Spacer(Modifier.width(4.dp))
                    Text("Delete from Reader", color = Color(0xFFF87171))
                }
            }
        }
    }
}

@Composable
private fun FilesAndFontsWorkspace(
    vm: MainViewModel,
    settings: DeviceSettingsSnapshot?,
    fsItems: List<RemoteFsItem>
) {
    var root by remember { mutableStateOf("books") }
    var currentDir by remember { mutableStateOf("") }
    var newFolderName by remember { mutableStateOf("") }
    var showNewFolder by remember { mutableStateOf(false) }

    val fontPicker = rememberLauncherForActivityResult(ActivityResultContracts.OpenDocument()) { uri ->
        if (uri != null) vm.uploadGenericAsset(uri, "fonts")
    }
    val dictPicker = rememberLauncherForActivityResult(ActivityResultContracts.OpenDocument()) { uri ->
        if (uri != null) vm.uploadGenericAsset(uri, "dict")
    }

    LaunchedEffect(root, currentDir) { vm.loadFs(root, currentDir) }

    if (showNewFolder) {
        AlertDialog(
            onDismissRequest = { showNewFolder = false },
            title = { Text("Create Folder in /$root/") },
            text = {
                OutlinedTextField(value = newFolderName, onValueChange = { newFolderName = it }, label = { Text("Folder Name") }, singleLine = true)
            },
            confirmButton = {
                Button(onClick = {
                    val path = if (currentDir.isBlank()) newFolderName.trim() else "$currentDir/${newFolderName.trim()}"
                    if (newFolderName.isNotBlank()) vm.mkdirFs(root, path, currentDir)
                    newFolderName = ""
                    showNewFolder = false
                }) { Text("Create") }
            },
            dismissButton = { TextButton(onClick = { showNewFolder = false }) { Text("Cancel") } }
        )
    }

    LazyColumn(verticalArrangement = Arrangement.spacedBy(10.dp), contentPadding = PaddingValues(bottom = 24.dp)) {
        item {
            Surface(shape = RoundedCornerShape(14.dp), color = CardWhite, border = BorderStroke(1.dp, BorderGray), modifier = Modifier.fillMaxWidth()) {
                Column(modifier = Modifier.padding(12.dp), verticalArrangement = Arrangement.spacedBy(8.dp)) {
                    Text("Fonts & Dictionaries", style = MaterialTheme.typography.titleSmall)
                    Text(
                        "Reading Font: ${settings?.readingFont ?: "Default"} · ${settings?.availableFonts?.size ?: 0} fonts · ${settings?.availableDicts?.size ?: 0} dicts",
                        style = MaterialTheme.typography.labelSmall,
                        color = MutedGray
                    )
                    Row(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                        Button(
                            onClick = { fontPicker.launch(arrayOf("*/*")) },
                            colors = ButtonDefaults.buttonColors(containerColor = InkBlack),
                            modifier = Modifier.weight(1f)
                        ) { Text("Upload Font") }
                        OutlinedButton(
                            onClick = { dictPicker.launch(arrayOf("*/*")) },
                            modifier = Modifier.weight(1f)
                        ) { Text("Upload Dict") }
                    }
                    if (!settings?.availableFonts.isNullOrEmpty()) {
                        LazyRow(horizontalArrangement = Arrangement.spacedBy(6.dp)) {
                            items(settings!!.availableFonts) { f ->
                                val active = settings.readingFont == f
                                FilterChip(
                                    selected = active,
                                    onClick = { vm.applyDeviceSettings(mapOf("reading_font" to f)) },
                                    label = { Text(f, maxLines = 1) }
                                )
                            }
                        }
                    }
                }
            }
        }

        item {
            LazyRow(horizontalArrangement = Arrangement.spacedBy(6.dp)) {
                listOf("books", "fonts", "wallpapers", "dict", "screenshots").forEach { r ->
                    item {
                        FilterChip(
                            selected = root == r,
                            onClick = { root = r; currentDir = "" },
                            label = { Text("/$r") }
                        )
                    }
                }
            }
        }

        item {
            Row(modifier = Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.SpaceBetween, verticalAlignment = Alignment.CenterVertically) {
                Text("/$root/${currentDir}", style = MonoMetricStyle, color = AvocadoSage)
                Row(horizontalArrangement = Arrangement.spacedBy(6.dp)) {
                    if (currentDir.isNotBlank()) {
                        TextButton(onClick = { currentDir = currentDir.substringBeforeLast('/', "") }) { Text("Up") }
                    }
                    TextButton(onClick = { showNewFolder = true }) { Text("+ Folder") }
                }
            }
        }

        items(fsItems, key = { "${it.isDir}_${it.name}" }) { f ->
            Surface(
                shape = RoundedCornerShape(11.dp),
                color = CardWhite,
                border = BorderStroke(1.dp, BorderGray),
                modifier = Modifier.fillMaxWidth().clickable {
                    if (f.isDir) currentDir = if (currentDir.isBlank()) f.name else "$currentDir/${f.name}"
                }
            ) {
                Row(
                    modifier = Modifier.padding(horizontal = 12.dp, vertical = 9.dp),
                    verticalAlignment = Alignment.CenterVertically,
                    horizontalArrangement = Arrangement.spacedBy(10.dp)
                ) {
                    Icon(
                        if (f.isDir) Icons.Outlined.Folder else Icons.Outlined.Description,
                        contentDescription = null,
                        tint = if (f.isDir) AvocadoSage else MutedGray
                    )
                    Column(modifier = Modifier.weight(1f)) {
                        Text(f.name, style = MaterialTheme.typography.bodyMedium, maxLines = 1, overflow = TextOverflow.Ellipsis)
                        if (!f.isDir) Text("${f.kb} KB", style = MonoMetricStyle, color = MutedGray)
                    }
                    IconButton(onClick = {
                        val rel = if (currentDir.isBlank()) f.name else "$currentDir/${f.name}"
                        vm.deleteFs(root, rel, currentDir)
                    }) {
                        Icon(Icons.Outlined.DeleteOutline, contentDescription = "Delete", tint = MaterialTheme.colorScheme.error, modifier = Modifier.size(18.dp))
                    }
                }
            }
        }
    }
}

@Composable
private fun GoalsAndPowerWorkspace(vm: MainViewModel, settings: DeviceSettingsSnapshot?) {
    val s = settings ?: DeviceSettingsSnapshot()
    var dailyGoal by remember(s.dailyGoalMin) { mutableStateOf(s.dailyGoalMin.toString()) }
    var yearlyGoal by remember(s.yearlyBookGoal) { mutableStateOf(s.yearlyBookGoal.toString()) }
    var standbyMin by remember(s.standbyMin) { mutableStateOf(s.standbyMin.toString()) }
    var poweroffMin by remember(s.poweroffMin) { mutableStateOf(s.poweroffMin.toString()) }
    var ownerName by remember(s.ownerName) { mutableStateOf(s.ownerName) }
    var ownerContact by remember(s.ownerContact) { mutableStateOf(s.ownerContact) }
    var showClock by remember(s.lockShowClock) { mutableStateOf(s.lockShowClock) }
    var showProgress by remember(s.lockShowProgress) { mutableStateOf(s.lockShowProgress) }
    var showBattery by remember(s.lockShowBattery) { mutableStateOf(s.lockShowBattery) }
    var showOwner by remember(s.lockShowOwner) { mutableStateOf(s.lockShowOwner) }
    var faceDownSleep by remember(s.faceDownSleep) { mutableStateOf(s.faceDownSleep) }

    LazyColumn(verticalArrangement = Arrangement.spacedBy(12.dp), contentPadding = PaddingValues(bottom = 24.dp)) {
        item {
            Surface(shape = RoundedCornerShape(16.dp), color = CardWhite, border = BorderStroke(1.dp, BorderGray), modifier = Modifier.fillMaxWidth()) {
                Column(modifier = Modifier.padding(14.dp), verticalArrangement = Arrangement.spacedBy(10.dp)) {
                    Text("Reading Goals & Power", style = MaterialTheme.typography.titleMedium)
                    Row(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                        OutlinedTextField(value = dailyGoal, onValueChange = { dailyGoal = it.filter(Char::isDigit) }, label = { Text("Daily Min") }, singleLine = true, modifier = Modifier.weight(1f))
                        OutlinedTextField(value = yearlyGoal, onValueChange = { yearlyGoal = it.filter(Char::isDigit) }, label = { Text("Yearly Books") }, singleLine = true, modifier = Modifier.weight(1f))
                    }
                    Row(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                        OutlinedTextField(value = standbyMin, onValueChange = { standbyMin = it.filter(Char::isDigit) }, label = { Text("Standby (min)") }, singleLine = true, modifier = Modifier.weight(1f))
                        OutlinedTextField(value = poweroffMin, onValueChange = { poweroffMin = it.filter(Char::isDigit) }, label = { Text("Power-off (min)") }, singleLine = true, modifier = Modifier.weight(1f))
                    }
                    HorizontalDivider(color = BorderGray)
                    ToggleRow("Face-Down Auto-Sleep", faceDownSleep) { faceDownSleep = it }
                    Text("Sleep Screen Overlays", style = MaterialTheme.typography.titleSmall)
                    ToggleRow("Show Clock", showClock) { showClock = it }
                    ToggleRow("Show Book Progress", showProgress) { showProgress = it }
                    ToggleRow("Show Battery", showBattery) { showBattery = it }
                    ToggleRow("Show Owner Info", showOwner) { showOwner = it }
                    if (showOwner) {
                        OutlinedTextField(value = ownerName, onValueChange = { ownerName = it }, label = { Text("Owner Name") }, singleLine = true, modifier = Modifier.fillMaxWidth())
                        OutlinedTextField(value = ownerContact, onValueChange = { ownerContact = it }, label = { Text("Owner Contact") }, singleLine = true, modifier = Modifier.fillMaxWidth())
                    }
                    Button(
                        onClick = {
                            vm.applyDeviceSettings(
                                mapOf(
                                    "daily_goal_min" to (dailyGoal.toIntOrNull() ?: 30).toString(),
                                    "yearly_book_goal" to (yearlyGoal.toIntOrNull() ?: 24).toString(),
                                    "standby_min" to (standbyMin.toIntOrNull() ?: 5).toString(),
                                    "poweroff_min" to (poweroffMin.toIntOrNull() ?: 60).toString(),
                                    "lock_show_clock" to if (showClock) "1" else "0",
                                    "lock_show_progress" to if (showProgress) "1" else "0",
                                    "lock_show_battery" to if (showBattery) "1" else "0",
                                    "lock_show_owner" to if (showOwner) "1" else "0",
                                    "face_down_sleep" to if (faceDownSleep) "1" else "0",
                                    "owner_name" to ownerName,
                                    "owner_contact" to ownerContact
                                )
                            )
                        },
                        colors = ButtonDefaults.buttonColors(containerColor = InkBlack),
                        shape = RoundedCornerShape(11.dp),
                        modifier = Modifier.fillMaxWidth()
                    ) { Text("Apply to Metalio E-Ink 4 Plus") }
                }
            }
        }
        item {
            Surface(shape = RoundedCornerShape(16.dp), color = CardWhite, border = BorderStroke(1.dp, BorderGray), modifier = Modifier.fillMaxWidth()) {
                Column(modifier = Modifier.padding(14.dp), verticalArrangement = Arrangement.spacedBy(8.dp)) {
                    Text("SD Plugins (GitHub)", style = MaterialTheme.typography.titleMedium)
                    Text("Install Calculator & extra apps to /sdcard/apps/ without firmware bloat.", style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant)
                    var pluginMsg by remember { mutableStateOf("") }
                    var catalog by remember { mutableStateOf<List<PluginInfoDto>>(emptyList()) }
                    var installedIds by remember { mutableStateOf<Set<String>>(emptySet()) }
                    OutlinedButton(
                        onClick = {
                            pluginMsg = "Fetching GitHub catalog…"
                            vm.refreshPluginsCatalog { cat, inst, msg ->
                                catalog = cat
                                installedIds = inst
                                pluginMsg = msg.ifEmpty { "${cat.size} plugin(s) available" }
                            }
                        },
                        shape = RoundedCornerShape(10.dp),
                        modifier = Modifier.fillMaxWidth()
                    ) { Text("Load GitHub Plugins") }
                    catalog.forEach { item ->
                        val isInst = installedIds.contains(item.id)
                        Row(
                            modifier = Modifier.fillMaxWidth(),
                            verticalAlignment = Alignment.CenterVertically,
                            horizontalArrangement = Arrangement.SpaceBetween
                        ) {
                            Column(modifier = Modifier.weight(1f)) {
                                Text("${item.name} v${item.version}", style = MaterialTheme.typography.bodyMedium, color = InkBlack)
                                Text(item.description, style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant)
                            }
                            OutlinedButton(
                                onClick = {
                                    if (isInst) {
                                        vm.removeDevicePlugin(item.id) { ok ->
                                            if (ok) installedIds = installedIds - item.id
                                            pluginMsg = if (ok) "Removed ${item.name}" else "Remove failed"
                                        }
                                    } else {
                                        pluginMsg = "Installing ${item.name}…"
                                        vm.installGithubPlugin(item) { ok, msg ->
                                            if (ok) installedIds = installedIds + item.id
                                            pluginMsg = msg
                                        }
                                    }
                                },
                                shape = RoundedCornerShape(10.dp)
                            ) { Text(if (isInst) "Remove" else "Install") }
                        }
                    }
                    if (pluginMsg.isNotEmpty()) {
                        Text(pluginMsg, style = MaterialTheme.typography.bodySmall, color = InkBlack)
                    }
                }
            }
        }
        item {
            Surface(shape = RoundedCornerShape(16.dp), color = CardWhite, border = BorderStroke(1.dp, BorderGray), modifier = Modifier.fillMaxWidth()) {
                Column(modifier = Modifier.padding(14.dp), verticalArrangement = Arrangement.spacedBy(8.dp)) {
                    Text("Firmware Update (GitHub -> Wi-Fi OTA)", style = MaterialTheme.typography.titleMedium)
                    var otaMsg by remember { mutableStateOf("") }
                    OutlinedButton(
                        onClick = {
                            vm.pushFirmwareOta(onStep = { otaMsg = it }) { _, msg -> otaMsg = msg }
                        },
                        shape = RoundedCornerShape(10.dp),
                        modifier = Modifier.fillMaxWidth()
                    ) { Text("Push Latest GitHub Firmware to E-Reader") }
                    if (otaMsg.isNotEmpty()) {
                        Text(otaMsg, style = MaterialTheme.typography.bodySmall, color = InkBlack)
                    }
                }
            }
        }
    }
}

@Composable
private fun ToggleRow(label: String, checked: Boolean, onChange: (Boolean) -> Unit) {
    Row(
        modifier = Modifier.fillMaxWidth(),
        verticalAlignment = Alignment.CenterVertically,
        horizontalArrangement = Arrangement.SpaceBetween
    ) {
        Text(label, style = MaterialTheme.typography.bodySmall, color = InkBlack, modifier = Modifier.weight(1f))
        Switch(checked = checked, onCheckedChange = onChange)
    }
}

private fun formatSyncTime(ts: Long): String {
    if (ts <= 0L) return "never"
    return SimpleDateFormat("MMM d, HH:mm", Locale.getDefault()).format(Date(ts))
}
