package com.avocado.companion.ui.screens

import android.content.Intent
import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.result.contract.ActivityResultContracts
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
import androidx.compose.material.icons.outlined.DeleteOutline
import androidx.compose.material.icons.outlined.Download
import androidx.compose.material.icons.outlined.Image
import androidx.compose.material.icons.outlined.Share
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
import com.avocado.companion.data.sync.RemoteFsItem
import com.avocado.companion.ui.MainViewModel
import com.avocado.companion.ui.components.ButtonStyle
import com.avocado.companion.ui.components.EmptyState
import com.avocado.companion.ui.components.Eyebrow
import com.avocado.companion.ui.components.FolioButton
import com.avocado.companion.ui.components.FolioCard
import com.avocado.companion.ui.components.FolioDialog
import com.avocado.companion.ui.components.IconAction
import com.avocado.companion.ui.components.SectionLabel
import com.avocado.companion.ui.components.Space
import com.avocado.companion.ui.theme.Folio

@Composable
internal fun MediaWorkspace(
    vm: MainViewModel,
    wallpapers: List<RemoteFsItem>,
    screenshots: List<RemoteFsItem>,
    connected: Boolean
) {
    val ctx = LocalContext.current
    var inspecting by remember { mutableStateOf<Pair<String, RemoteFsItem>?>(null) }

    val wallpaperPicker = rememberLauncherForActivityResult(ActivityResultContracts.OpenDocument()) { uri ->
        if (uri != null) vm.sendOptimizedWallpaper(uri, activateNow = true)
    }

    val activeTarget = inspecting
    if (activeTarget != null) {
        MediaInspectorDialog(
            vm = vm,
            root = activeTarget.first,
            item = activeTarget.second,
            onSetWallpaper = {
                vm.applyDeviceSettings(mapOf("selected_wallpaper" to activeTarget.second.name, "sleep_style" to "1"))
            },
            onSaveToPhone = { vm.saveImageToPhoneGallery(activeTarget.first, activeTarget.second.name) },
            onShare = {
                vm.saveImageToPhoneGallery(activeTarget.first, activeTarget.second.name) { uri ->
                    val share = Intent(Intent.ACTION_SEND).apply {
                        type = "image/png"
                        putExtra(Intent.EXTRA_STREAM, uri)
                        addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION)
                    }
                    ctx.startActivity(Intent.createChooser(share, "Share ${activeTarget.second.name}"))
                }
            },
            onDelete = {
                vm.deleteMediaFile(activeTarget.first, activeTarget.second.name)
                inspecting = null
            },
            onDismiss = { inspecting = null }
        )
    }

    FolioCard(modifier = Modifier.fillMaxWidth()) {
        Row(Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.SpaceBetween, verticalAlignment = Alignment.CenterVertically) {
            Column(Modifier.weight(1f), verticalArrangement = Arrangement.spacedBy(2.dp)) {
                Eyebrow("E-Ink Media Studio", color = Folio.Leaf)
                Text("Wallpapers & Screenshots", style = MaterialTheme.typography.titleMedium, color = Folio.Ink)
            }
            if (connected) {
                IconAction(Icons.Outlined.Sync, "Refresh media", { vm.loadMediaLists() })
            }
        }

        FolioButton(
            text = "Upload & Dither Wallpaper",
            icon = Icons.Outlined.Wallpaper,
            enabled = connected,
            onClick = { wallpaperPicker.launch(arrayOf("image/*")) },
            modifier = Modifier.fillMaxWidth()
        )
    }

    SectionLabel("Wallpapers (${wallpapers.size})")
    if (wallpapers.isEmpty()) {
        EmptyState(Icons.Outlined.Wallpaper, "No wallpapers cached", "Upload an image or sync with your e-reader.")
    } else {
        wallpapers.chunked(2).forEach { pair ->
            Row(Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.spacedBy(Space.md)) {
                pair.forEach { item ->
                    MediaPreviewCard(
                        vm = vm,
                        root = "wallpapers",
                        item = item,
                        modifier = Modifier.weight(1f),
                        onClick = { inspecting = "wallpapers" to item }
                    )
                }
                if (pair.size == 1) Box(Modifier.weight(1f))
            }
        }
    }

    SectionLabel("Screenshots (${screenshots.size})")
    if (screenshots.isEmpty()) {
        EmptyState(Icons.Outlined.Image, "No screenshots yet", "Capture a screenshot on your e-reader to view it here.")
    } else {
        screenshots.chunked(2).forEach { pair ->
            Row(Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.spacedBy(Space.md)) {
                pair.forEach { item ->
                    MediaPreviewCard(
                        vm = vm,
                        root = "screenshots",
                        item = item,
                        modifier = Modifier.weight(1f),
                        onClick = { inspecting = "screenshots" to item }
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
    modifier: Modifier = Modifier,
    onClick: () -> Unit
) {
    var bmp by remember(root, item.name) { mutableStateOf<ImageBitmap?>(null) }
    var failed by remember(root, item.name) { mutableStateOf(false) }

    LaunchedEffect(root, item.name) {
        failed = false
        bmp = vm.loadMediaPreviewBitmap(root, item.name)
        if (bmp == null) failed = true
    }

    FolioCard(
        modifier = modifier.clickable(onClick = onClick),
        spacing = Space.sm
    ) {
        Box(
            modifier = Modifier
                .fillMaxWidth()
                .aspectRatio(3f / 4f)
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
        }
        Text(
            text = item.name,
            style = MaterialTheme.typography.titleSmall,
            color = Folio.Ink,
            maxLines = 1,
            overflow = TextOverflow.Ellipsis
        )
        Eyebrow("${item.kb} KB", color = Folio.InkFaint)
    }
}

@Composable
private fun MediaInspectorDialog(
    vm: MainViewModel,
    root: String,
    item: RemoteFsItem,
    onSetWallpaper: () -> Unit,
    onSaveToPhone: () -> Unit,
    onShare: () -> Unit,
    onDelete: () -> Unit,
    onDismiss: () -> Unit
) {
    var bmp by remember(root, item.name) { mutableStateOf<ImageBitmap?>(null) }
    LaunchedEffect(root, item.name) {
        bmp = vm.loadMediaPreviewBitmap(root, item.name, forceRefresh = true)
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
            modifier = Modifier.fillMaxWidth().aspectRatio(3f / 4f)
        ) {
            Box(Modifier.fillMaxSize(), contentAlignment = Alignment.Center) {
                val loaded = bmp
                if (loaded != null) {
                    Image(loaded, item.name, contentScale = ContentScale.Fit, modifier = Modifier.fillMaxSize())
                } else {
                    CircularProgressIndicator(Modifier.size(28.dp), strokeWidth = 2.dp, color = Folio.Leaf)
                }
            }
        }

        if (root == "wallpapers") {
            FolioButton(
                text = "Set as Lock Screen",
                icon = Icons.Outlined.Wallpaper,
                onClick = onSetWallpaper,
                modifier = Modifier.fillMaxWidth()
            )
        }
        Row(Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.spacedBy(Space.sm)) {
            FolioButton(
                text = "Save",
                icon = Icons.Outlined.Download,
                style = ButtonStyle.Secondary,
                onClick = onSaveToPhone,
                modifier = Modifier.weight(1f),
                compact = true
            )
            FolioButton(
                text = "Share",
                icon = Icons.Outlined.Share,
                style = ButtonStyle.Secondary,
                onClick = onShare,
                modifier = Modifier.weight(1f),
                compact = true
            )
            FolioButton(
                text = "Delete",
                icon = Icons.Outlined.DeleteOutline,
                style = ButtonStyle.Danger,
                onClick = onDelete,
                modifier = Modifier.weight(1f),
                compact = true
            )
        }
    }
}
