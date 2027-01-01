package com.avocado.companion.ui.screens

import android.content.Intent
import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.result.contract.ActivityResultContracts
import androidx.compose.foundation.BorderStroke
import androidx.compose.foundation.Image
import androidx.compose.foundation.background
import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.aspectRatio
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.outlined.BrokenImage
import androidx.compose.material.icons.outlined.CheckCircle
import androidx.compose.material.icons.outlined.DeleteOutline
import androidx.compose.material.icons.outlined.Download
import androidx.compose.material.icons.outlined.Image
import androidx.compose.material.icons.outlined.Share
import androidx.compose.material.icons.outlined.Shuffle
import androidx.compose.material.icons.outlined.Sync
import androidx.compose.material.icons.outlined.Wallpaper
import androidx.compose.material3.CircularProgressIndicator
import androidx.compose.material3.Icon
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Surface
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.graphics.ImageBitmap
import androidx.compose.ui.layout.ContentScale
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import com.avocado.companion.data.sync.DeviceSettingsSnapshot
import com.avocado.companion.data.sync.RemoteFsItem
import com.avocado.companion.ui.DeviceMediaManager
import com.avocado.companion.ui.MainViewModel
import com.avocado.companion.ui.components.ButtonStyle
import com.avocado.companion.ui.components.EmptyState
import com.avocado.companion.ui.components.Eyebrow
import com.avocado.companion.ui.components.FolioButton
import com.avocado.companion.ui.components.FolioCard
import com.avocado.companion.ui.components.FolioDialog
import com.avocado.companion.ui.components.IconAction
import com.avocado.companion.ui.components.Notice
import com.avocado.companion.ui.components.SectionLabel
import com.avocado.companion.ui.components.Space
import com.avocado.companion.ui.components.ToggleRow
import com.avocado.companion.ui.theme.Folio

@Composable
internal fun WallpapersWorkspace(
    vm: MainViewModel,
    wallpapers: List<RemoteFsItem>,
    settings: DeviceSettingsSnapshot?,
    connected: Boolean
) {
    val ctx = LocalContext.current
    var inspecting by remember { mutableStateOf<RemoteFsItem?>(null) }
    var activateOnUpload by remember { mutableStateOf(true) }

    val wallpaperPicker = rememberLauncherForActivityResult(ActivityResultContracts.OpenDocument()) { uri ->
        if (uri != null) vm.sendOptimizedWallpaper(uri, activateNow = activateOnUpload)
    }

    val activeTarget = inspecting
    if (activeTarget != null) {
        MediaInspectorDialog(
            vm = vm,
            root = "wallpapers",
            item = activeTarget,
            connected = connected,
            isSelectedWallpaper = settings?.sleepStyle == 1 && settings.selectedWallpaper == activeTarget.name,
            onSetWallpaper = {
                vm.applyDeviceSettings(mapOf("selected_wallpaper" to activeTarget.name, "sleep_style" to "1"))
            },
            onSaveToPhone = { vm.saveImageToPhoneGallery("wallpapers", activeTarget.name) },
            onShare = {
                vm.saveImageToPhoneGallery("wallpapers", activeTarget.name) { uri ->
                    val share = Intent(Intent.ACTION_SEND).apply {
                        type = DeviceMediaManager.mimeTypeForFileName(activeTarget.name)
                        putExtra(Intent.EXTRA_STREAM, uri)
                        addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION)
                    }
                    ctx.startActivity(Intent.createChooser(share, "Share ${activeTarget.name}"))
                }
            },
            onDelete = {
                vm.deleteMediaFile("wallpapers", activeTarget.name)
                inspecting = null
            },
            onDismiss = { inspecting = null }
        )
    }

    FolioCard(modifier = Modifier.fillMaxWidth()) {
        Row(
            Modifier.fillMaxWidth(),
            horizontalArrangement = Arrangement.SpaceBetween,
            verticalAlignment = Alignment.CenterVertically
        ) {
            Column(Modifier.weight(1f), verticalArrangement = Arrangement.spacedBy(2.dp)) {
                Eyebrow("Sleep Wallpapers · /wallpapers/", color = Folio.Leaf)
                val styleName = when (settings?.sleepStyle) {
                    1 -> "Active: ${settings.selectedWallpaper.ifBlank { "Custom" }}"
                    2 -> "Active: Minimalist Clock"
                    3 -> "Active: Random Folder"
                    else -> "Active: Current Book Cover"
                }
                Text(styleName, style = MaterialTheme.typography.titleMedium, color = Folio.Ink)
            }
            if (connected) {
                IconAction(Icons.Outlined.Sync, "Refresh wallpapers", { vm.loadWallpapers() })
            }
        }
        Text(
            "Picked photos are cropped & dithered to 684×1216 E-Ink resolution before upload.",
            style = MaterialTheme.typography.bodySmall,
            color = Folio.InkSoft
        )
        ToggleRow(
            title = "Activate immediately on e-reader",
            subtitle = "Set uploaded photo as active lock screen wallpaper right away",
            checked = activateOnUpload,
            onCheckedChange = { activateOnUpload = it }
        )
        Row(Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.spacedBy(Space.sm)) {
            FolioButton(
                text = "Upload Wallpaper",
                icon = Icons.Outlined.Wallpaper,
                enabled = connected,
                onClick = { wallpaperPicker.launch(arrayOf("image/*")) },
                modifier = Modifier.weight(1f),
                compact = true
            )
            FolioButton(
                text = "Random Mode",
                icon = Icons.Outlined.Shuffle,
                style = ButtonStyle.Secondary,
                enabled = connected && wallpapers.isNotEmpty(),
                onClick = { vm.applyDeviceSettings(mapOf("sleep_style" to "3")) },
                modifier = Modifier.weight(1f),
                compact = true
            )
        }
        if (!connected) {
            Notice("Connect via Wi-Fi or USB OTG to upload or activate lock screen wallpapers.")
        }
    }

    SectionLabel("Device Wallpapers (${wallpapers.size})")
    MediaGalleryGrid(
        vm = vm,
        root = "wallpapers",
        items = wallpapers,
        selectedWallpaper = if (settings?.sleepStyle == 1) settings.selectedWallpaper else "",
        emptyIcon = Icons.Outlined.Wallpaper,
        emptyTitle = "No wallpapers yet",
        emptyBody = "Upload a portrait image to dither and display it on your e-reader lock screen.",
        onInspect = { inspecting = it }
    )
}

@Composable
internal fun ScreenshotsWorkspace(
    vm: MainViewModel,
    screenshots: List<RemoteFsItem>,
    connected: Boolean
) {
    val ctx = LocalContext.current
    var inspecting by remember { mutableStateOf<RemoteFsItem?>(null) }

    val activeTarget = inspecting
    if (activeTarget != null) {
        MediaInspectorDialog(
            vm = vm,
            root = "screenshots",
            item = activeTarget,
            connected = connected,
            isSelectedWallpaper = false,
            onSetWallpaper = null,
            onSaveToPhone = { vm.saveImageToPhoneGallery("screenshots", activeTarget.name) },
            onShare = {
                vm.saveImageToPhoneGallery("screenshots", activeTarget.name) { uri ->
                    val share = Intent(Intent.ACTION_SEND).apply {
                        type = DeviceMediaManager.mimeTypeForFileName(activeTarget.name)
                        putExtra(Intent.EXTRA_STREAM, uri)
                        addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION)
                    }
                    ctx.startActivity(Intent.createChooser(share, "Share ${activeTarget.name}"))
                }
            },
            onDelete = {
                vm.deleteMediaFile("screenshots", activeTarget.name)
                inspecting = null
            },
            onDismiss = { inspecting = null }
        )
    }

    FolioCard(modifier = Modifier.fillMaxWidth()) {
        Row(
            Modifier.fillMaxWidth(),
            horizontalArrangement = Arrangement.SpaceBetween,
            verticalAlignment = Alignment.CenterVertically
        ) {
            Column(Modifier.weight(1f), verticalArrangement = Arrangement.spacedBy(2.dp)) {
                Eyebrow("E-Reader Captures · /screenshots/", color = Folio.Leaf)
                Text("Captured E-Ink Screens (${screenshots.size})", style = MaterialTheme.typography.titleMedium, color = Folio.Ink)
            }
            if (connected) {
                IconAction(Icons.Outlined.Sync, "Refresh screenshots", { vm.loadScreenshots() })
            }
        }
        Text(
            "Tap any screenshot to view full resolution, save to Pictures/AvocadoCompanion, share, or delete.",
            style = MaterialTheme.typography.bodySmall,
            color = Folio.InkSoft
        )
        if (!connected) {
            Notice("Showing cached screenshots. Connect to fetch newly captured SHOT_*.bmp files.")
        }
    }

    SectionLabel("Screenshots (${screenshots.size})")
    MediaGalleryGrid(
        vm = vm,
        root = "screenshots",
        items = screenshots,
        selectedWallpaper = "",
        emptyIcon = Icons.Outlined.Image,
        emptyTitle = "No screenshots synced yet",
        emptyBody = "Capture a screenshot on your Metalio E-Ink 4 Plus and tap refresh.",
        onInspect = { inspecting = it }
    )
}

@Composable
private fun MediaGalleryGrid(
    vm: MainViewModel,
    root: String,
    items: List<RemoteFsItem>,
    selectedWallpaper: String,
    emptyIcon: androidx.compose.ui.graphics.vector.ImageVector,
    emptyTitle: String,
    emptyBody: String,
    onInspect: (RemoteFsItem) -> Unit
) {
    if (items.isEmpty()) {
        EmptyState(emptyIcon, emptyTitle, emptyBody)
        return
    }
    Column(verticalArrangement = Arrangement.spacedBy(Space.md)) {
        items.chunked(2).forEach { pair ->
            Row(Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.spacedBy(Space.md)) {
                pair.forEach { item ->
                    MediaPreviewCard(
                        vm = vm,
                        root = root,
                        item = item,
                        isActiveWallpaper = selectedWallpaper.isNotBlank() && selectedWallpaper == item.name,
                        modifier = Modifier.weight(1f),
                        onClick = { onInspect(item) }
                    )
                }
                if (pair.size == 1) Box(Modifier.weight(1f))
            }
        }
    }
}

@Composable
private fun MediaPreviewCard(
    vm: MainViewModel,
    root: String,
    item: RemoteFsItem,
    isActiveWallpaper: Boolean,
    modifier: Modifier = Modifier,
    onClick: () -> Unit
) {
    var bmp by remember(root, item.name) { mutableStateOf<ImageBitmap?>(null) }
    var failed by remember(root, item.name) { mutableStateOf(false) }

    LaunchedEffect(root, item.name) {
        failed = false
        bmp = vm.loadMediaPreviewBitmap(root, item.name, sizeHintKb = item.kb, maxDim = 480)
        if (bmp == null) failed = true
    }

    FolioCard(
        modifier = modifier
            .clip(MaterialTheme.shapes.large)
            .clickable(onClick = onClick),
        spacing = Space.sm
    ) {
        Box(
            modifier = Modifier
                .fillMaxWidth()
                .aspectRatio(9f / 16f)
                .clip(RoundedCornerShape(8.dp))
                .background(Folio.PaperSunken),
            contentAlignment = Alignment.Center
        ) {
            val loaded = bmp
            when {
                loaded != null -> Image(
                    bitmap = loaded,
                    contentDescription = item.name,
                    contentScale = ContentScale.Crop,
                    modifier = Modifier.fillMaxSize()
                )
                failed -> Icon(Icons.Outlined.BrokenImage, null, tint = Folio.InkFaint, modifier = Modifier.size(28.dp))
                else -> CircularProgressIndicator(Modifier.size(22.dp), strokeWidth = 2.dp, color = Folio.Leaf)
            }
            if (isActiveWallpaper) {
                Surface(
                    shape = RoundedCornerShape(999.dp),
                    color = Folio.Leaf,
                    border = BorderStroke(1.dp, Folio.Paper),
                    modifier = Modifier
                        .align(Alignment.TopEnd)
                        .padding(6.dp)
                ) {
                    Row(
                        modifier = Modifier.padding(horizontal = 7.dp, vertical = 3.dp),
                        verticalAlignment = Alignment.CenterVertically,
                        horizontalArrangement = Arrangement.spacedBy(3.dp)
                    ) {
                        Icon(Icons.Outlined.CheckCircle, null, tint = Folio.Paper, modifier = Modifier.size(12.dp))
                        Text("Active", style = MaterialTheme.typography.labelSmall, color = Folio.Paper)
                    }
                }
            }
        }
        Text(
            text = item.name,
            style = MaterialTheme.typography.titleSmall,
            color = Folio.Ink,
            maxLines = 1,
            overflow = TextOverflow.Ellipsis
        )
        Row(Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.SpaceBetween, verticalAlignment = Alignment.CenterVertically) {
            Eyebrow("${item.kb} KB", color = Folio.InkFaint)
            if (isActiveWallpaper) Eyebrow("LOCK SCREEN", color = Folio.Leaf)
        }
    }
}

@Composable
private fun MediaInspectorDialog(
    vm: MainViewModel,
    root: String,
    item: RemoteFsItem,
    connected: Boolean,
    isSelectedWallpaper: Boolean,
    onSetWallpaper: (() -> Unit)?,
    onSaveToPhone: () -> Unit,
    onShare: () -> Unit,
    onDelete: () -> Unit,
    onDismiss: () -> Unit
) {
    var bmp by remember(root, item.name) { mutableStateOf<ImageBitmap?>(null) }
    var failed by remember(root, item.name) { mutableStateOf(false) }

    LaunchedEffect(root, item.name) {
        failed = false
        bmp = vm.loadMediaPreviewBitmap(root, item.name, sizeHintKb = item.kb, maxDim = 1280, forceRefresh = connected)
        if (bmp == null) failed = true
    }

    FolioDialog(
        title = item.name,
        eyebrow = "$root · ${item.kb} KB",
        onDismiss = onDismiss,
        dismissLabel = "Close"
    ) {
        Surface(
            shape = MaterialTheme.shapes.small,
            color = Folio.PaperSunken,
            modifier = Modifier
                .fillMaxWidth()
                .aspectRatio(9f / 16f)
        ) {
            Box(Modifier.fillMaxSize(), contentAlignment = Alignment.Center) {
                val loaded = bmp
                when {
                    loaded != null -> Image(loaded, item.name, contentScale = ContentScale.Fit, modifier = Modifier.fillMaxSize())
                    failed -> Column(horizontalAlignment = Alignment.CenterHorizontally, verticalArrangement = Arrangement.spacedBy(Space.xs)) {
                        Icon(Icons.Outlined.BrokenImage, null, tint = Folio.InkFaint, modifier = Modifier.size(36.dp))
                        Text(
                            if (connected) "Could not decode image preview" else "Offline — cached preview unavailable",
                            style = MaterialTheme.typography.bodySmall,
                            color = Folio.InkFaint
                        )
                    }
                    else -> CircularProgressIndicator(Modifier.size(28.dp), strokeWidth = 2.dp, color = Folio.Leaf)
                }
            }
        }

        if (onSetWallpaper != null) {
            FolioButton(
                text = if (isSelectedWallpaper) "Active Lock Screen Wallpaper" else "Set as Lock Screen",
                icon = if (isSelectedWallpaper) Icons.Outlined.CheckCircle else Icons.Outlined.Wallpaper,
                style = if (isSelectedWallpaper) ButtonStyle.Secondary else ButtonStyle.Primary,
                enabled = connected,
                onClick = onSetWallpaper,
                modifier = Modifier.fillMaxWidth()
            )
        }
        Row(Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.spacedBy(Space.sm)) {
            FolioButton(
                text = "Save",
                icon = Icons.Outlined.Download,
                style = ButtonStyle.Secondary,
                enabled = connected,
                onClick = onSaveToPhone,
                modifier = Modifier.weight(1f),
                compact = true
            )
            FolioButton(
                text = "Share",
                icon = Icons.Outlined.Share,
                style = ButtonStyle.Secondary,
                enabled = connected,
                onClick = onShare,
                modifier = Modifier.weight(1f),
                compact = true
            )
            FolioButton(
                text = "Delete",
                icon = Icons.Outlined.DeleteOutline,
                style = ButtonStyle.Danger,
                enabled = connected,
                onClick = onDelete,
                modifier = Modifier.weight(1f),
                compact = true
            )
        }
    }
}
