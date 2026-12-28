package com.avocado.companion.ui.screens

import android.content.ClipData
import android.content.ClipboardManager
import android.content.Context
import android.content.Intent
import androidx.compose.foundation.BorderStroke
import androidx.compose.foundation.background
import androidx.compose.foundation.layout.*
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.LazyRow
import androidx.compose.foundation.lazy.items
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.outlined.*
import androidx.compose.material3.*
import androidx.compose.runtime.*
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.text.font.FontFamily
import androidx.compose.ui.text.font.FontStyle
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import com.avocado.companion.data.local.ClippingEntity
import com.avocado.companion.ui.MainViewModel
import com.avocado.companion.ui.theme.*

@Composable
fun ClippingsScreen(vm: MainViewModel, clippings: List<ClippingEntity>) {
    val ctx = LocalContext.current
    var query by remember { mutableStateOf("") }
    var selectedBook by remember { mutableStateOf("All") }

    val books = remember(clippings) {
        listOf("All") + clippings.map { it.bookTitle.ifBlank { it.bookRelPath } }.distinct().sorted()
    }

    val filtered = remember(clippings, query, selectedBook) {
        clippings.filter { c ->
            val bName = c.bookTitle.ifBlank { c.bookRelPath }
            (selectedBook == "All" || bName == selectedBook) &&
                (query.isBlank() || c.text.contains(query, true) || bName.contains(query, true))
        }
    }

    Column(modifier = Modifier.fillMaxSize().padding(horizontal = 14.dp, vertical = 10.dp)) {
        Row(
            modifier = Modifier.fillMaxWidth(),
            horizontalArrangement = Arrangement.SpaceBetween,
            verticalAlignment = Alignment.CenterVertically
        ) {
            Column {
                Text("HIGHLIGHT ARCHIVE", style = MonoMetricStyle.copy(fontSize = 10.5.sp), color = AvocadoSage)
                Text("Clippings", style = MaterialTheme.typography.headlineSmall)
                Text("${filtered.size} synced excerpts", style = MonoMetricStyle, color = MutedGray)
            }
            Row(horizontalArrangement = Arrangement.spacedBy(6.dp), verticalAlignment = Alignment.CenterVertically) {
                OutlinedButton(
                    onClick = {
                        val txt = vm.exportClippingsText(filtered)
                        val send = Intent(Intent.ACTION_SEND).apply {
                            type = "text/plain"
                            putExtra(Intent.EXTRA_SUBJECT, "My Clippings.txt")
                            putExtra(Intent.EXTRA_TEXT, txt)
                        }
                        ctx.startActivity(Intent.createChooser(send, "Export My Clippings.txt"))
                    },
                    shape = RoundedCornerShape(10.dp),
                    contentPadding = PaddingValues(horizontal = 12.dp, vertical = 0.dp),
                    modifier = Modifier.height(36.dp)
                ) {
                    Icon(Icons.Outlined.Share, contentDescription = null, modifier = Modifier.size(16.dp))
                    Spacer(Modifier.width(4.dp))
                    Text("Export", style = MaterialTheme.typography.labelMedium)
                }
                IconButton(onClick = { vm.crossSyncAll() }, modifier = Modifier.size(36.dp)) {
                    Icon(Icons.Outlined.Sync, contentDescription = "Sync Clippings", modifier = Modifier.size(19.dp))
                }
            }
        }

        Spacer(Modifier.height(10.dp))

        CompactSearchBar(
            value = query,
            onValueChange = { query = it },
            placeholder = "Search highlights or book title...",
            modifier = Modifier.fillMaxWidth()
        )

        Spacer(Modifier.height(8.dp))

        LazyRow(horizontalArrangement = Arrangement.spacedBy(6.dp)) {
            items(books) { b ->
                FilterChip(
                    selected = selectedBook == b,
                    onClick = { selectedBook = b },
                    label = { Text(b, style = MaterialTheme.typography.labelMedium) },
                    shape = RoundedCornerShape(8.dp),
                    colors = FilterChipDefaults.filterChipColors(
                        selectedContainerColor = ObsidianHud,
                        selectedLabelColor = CyberGlow
                    )
                )
            }
        }

        Spacer(Modifier.height(8.dp))

        if (filtered.isEmpty()) {
            Box(modifier = Modifier.fillMaxSize(), contentAlignment = Alignment.Center) {
                Column(horizontalAlignment = Alignment.CenterHorizontally, modifier = Modifier.padding(24.dp)) {
                    Icon(Icons.Outlined.FormatQuote, contentDescription = null, modifier = Modifier.size(44.dp), tint = MutedGray)
                    Spacer(Modifier.height(8.dp))
                    Text("No clippings synced yet", style = MaterialTheme.typography.titleMedium)
                    Spacer(Modifier.height(4.dp))
                    Text(
                        "Highlight text on your Metalio E-Ink 4 Plus and tap Clip — synced here and exported to My Clippings.txt.",
                        style = MaterialTheme.typography.bodySmall,
                        color = MutedGray
                    )
                }
            }
        } else {
            LazyColumn(
                verticalArrangement = Arrangement.spacedBy(10.dp),
                modifier = Modifier.fillMaxSize(),
                contentPadding = PaddingValues(bottom = 14.dp)
            ) {
                items(filtered, key = { it.id }) { clip ->
                    Card(
                        shape = RoundedCornerShape(12.dp),
                        border = BorderStroke(1.dp, BorderGray),
                        colors = CardDefaults.cardColors(containerColor = CardWhite)
                    ) {
                        Column(modifier = Modifier.padding(14.dp)) {
                            Row(modifier = Modifier.fillMaxWidth()) {
                                Box(
                                    modifier = Modifier
                                        .width(3.dp)
                                        .heightIn(min = 24.dp)
                                        .align(Alignment.CenterVertically)
                                        .clip(RoundedCornerShape(2.dp))
                                        .background(AvocadoSage)
                                )
                                Spacer(Modifier.width(10.dp))
                                Text(
                                    "\"${clip.text}\"",
                                    style = MaterialTheme.typography.bodyMedium.copy(fontFamily = FontFamily.Serif),
                                    color = InkBlack,
                                    modifier = Modifier.weight(1f)
                                )
                            }
                            if (clip.note.isNotBlank()) {
                                Spacer(Modifier.height(6.dp))
                                Surface(shape = RoundedCornerShape(8.dp), color = OchreSoft) {
                                    Text(
                                        "Note: ${clip.note}",
                                        style = MaterialTheme.typography.bodySmall,
                                        fontStyle = FontStyle.Italic,
                                        color = OchreAccent,
                                        modifier = Modifier.padding(horizontal = 10.dp, vertical = 6.dp)
                                    )
                                }
                            }
                            Spacer(Modifier.height(8.dp))
                            Row(
                                modifier = Modifier.fillMaxWidth(),
                                horizontalArrangement = Arrangement.SpaceBetween,
                                verticalAlignment = Alignment.CenterVertically
                            ) {
                                Column(modifier = Modifier.weight(1f)) {
                                    Text(
                                        clip.bookTitle.ifBlank { clip.bookRelPath },
                                        fontWeight = FontWeight.SemiBold,
                                        style = MaterialTheme.typography.labelMedium,
                                        color = InkBlack
                                    )
                                    Text(
                                        "CH ${clip.chapterIdx + 1} · P.${clip.pageIdx + 1}",
                                        style = MonoMetricStyle,
                                        color = AvocadoSage
                                    )
                                }
                                Row {
                                    IconButton(onClick = {
                                        val cm = ctx.getSystemService(Context.CLIPBOARD_SERVICE) as ClipboardManager
                                        cm.setPrimaryClip(ClipData.newPlainText("Clipping", clip.text))
                                    }, modifier = Modifier.size(34.dp)) {
                                        Icon(Icons.Outlined.ContentCopy, contentDescription = "Copy", modifier = Modifier.size(18.dp), tint = MutedGray)
                                    }
                                    IconButton(onClick = { vm.deleteClipping(clip) }, modifier = Modifier.size(34.dp)) {
                                        Icon(Icons.Outlined.Delete, contentDescription = "Delete", modifier = Modifier.size(18.dp), tint = MutedGray)
                                    }
                                }
                            }
                        }
                    }
                }
            }
        }
    }
}
