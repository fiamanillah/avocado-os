package com.avocado.companion.ui.screens

import android.content.ClipData
import android.content.ClipboardManager
import android.content.Context
import android.content.Intent
import androidx.compose.foundation.background
import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.PaddingValues
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.items
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.outlined.ContentCopy
import androidx.compose.material.icons.outlined.DeleteOutline
import androidx.compose.material.icons.outlined.FormatQuote
import androidx.compose.material.icons.outlined.Share
import androidx.compose.material.icons.outlined.Sync
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Surface
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.text.font.FontFamily
import androidx.compose.ui.text.font.FontStyle
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import com.avocado.companion.data.local.ClippingEntity
import com.avocado.companion.ui.MainViewModel
import com.avocado.companion.ui.components.ChipRow
import com.avocado.companion.ui.components.EmptyState
import com.avocado.companion.ui.components.Eyebrow
import com.avocado.companion.ui.components.FolioCard
import com.avocado.companion.ui.components.IconAction
import com.avocado.companion.ui.components.ScreenHeader
import com.avocado.companion.ui.components.SearchField
import com.avocado.companion.ui.components.Space
import com.avocado.companion.ui.theme.Folio

@Composable
fun ClippingsScreen(
    vm: MainViewModel,
    clippings: List<ClippingEntity>,
    onOpenClip: (ClippingEntity) -> Unit = {}
) {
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
                (query.isBlank() || c.text.contains(query, true) || bName.contains(query, true) || c.note.contains(query, true))
        }
    }

    Column(modifier = Modifier.fillMaxSize()) {
        ScreenHeader(
            title = "Clippings",
            eyebrow = "${filtered.size} Highlight${if (filtered.size == 1) "" else "s"}",
            trailing = {
                if (filtered.isNotEmpty()) {
                    IconAction(
                        icon = Icons.Outlined.Share,
                        contentDescription = "Export My Clippings.txt",
                        onClick = {
                            val txt = vm.exportClippingsText(filtered)
                            val send = Intent(Intent.ACTION_SEND).apply {
                                type = "text/plain"
                                putExtra(Intent.EXTRA_SUBJECT, "My Clippings.txt")
                                putExtra(Intent.EXTRA_TEXT, txt)
                            }
                            ctx.startActivity(Intent.createChooser(send, "Export My Clippings.txt"))
                        }
                    )
                }
                IconAction(
                    icon = Icons.Outlined.Sync,
                    contentDescription = "Sync Clippings",
                    onClick = { vm.crossSyncAll() }
                )
            }
        )

        Column(
            modifier = Modifier.padding(horizontal = Space.gutter),
            verticalArrangement = Arrangement.spacedBy(Space.md)
        ) {
            SearchField(
                value = query,
                onValueChange = { query = it },
                placeholder = "Search highlights, notes, or book…"
            )
        }

        if (books.size > 2) {
            ChipRow(
                items = books,
                selected = selectedBook,
                onSelect = { selectedBook = it },
                modifier = Modifier.padding(top = Space.md)
            )
        }

        if (filtered.isEmpty()) {
            Box(Modifier.fillMaxSize(), contentAlignment = Alignment.Center) {
                EmptyState(
                    icon = Icons.Outlined.FormatQuote,
                    title = if (clippings.isEmpty()) "No clippings synced yet" else "No matching highlights",
                    body = if (clippings.isEmpty()) {
                        "Highlight passages on your Metalio E-Ink 4 Plus and tap Clip — they sync here and export to My Clippings.txt."
                    } else {
                        "Try clearing your search or selecting All books."
                    },
                    actionLabel = if (clippings.isEmpty()) "Sync Device" else null,
                    onAction = if (clippings.isEmpty()) ({ vm.crossSyncAll() }) else null
                )
            }
        } else {
            LazyColumn(
                modifier = Modifier.fillMaxSize(),
                contentPadding = PaddingValues(start = Space.gutter, end = Space.gutter, top = Space.md, bottom = Space.navClearance),
                verticalArrangement = Arrangement.spacedBy(Space.md)
            ) {
                items(filtered, key = { it.id }) { clip ->
                    FolioCard(
                        modifier = Modifier
                            .fillMaxWidth()
                            .clip(MaterialTheme.shapes.large)
                            .clickable { onOpenClip(clip) }
                    ) {
                        Row(
                            modifier = Modifier.fillMaxWidth(),
                            horizontalArrangement = Arrangement.spacedBy(Space.md)
                        ) {
                            Box(
                                modifier = Modifier
                                    .width(3.dp)
                                    .heightIn(min = 28.dp)
                                    .clip(RoundedCornerShape(2.dp))
                                    .background(Folio.Leaf)
                            )
                            Text(
                                text = "“${clip.text}”",
                                style = MaterialTheme.typography.bodyLarge.copy(fontFamily = FontFamily.Serif),
                                color = Folio.Ink,
                                modifier = Modifier.weight(1f)
                            )
                        }

                        if (clip.note.isNotBlank()) {
                            Surface(
                                shape = MaterialTheme.shapes.small,
                                color = Folio.LeafWash,
                                modifier = Modifier.fillMaxWidth()
                            ) {
                                Text(
                                    text = clip.note,
                                    style = MaterialTheme.typography.bodySmall,
                                    fontStyle = FontStyle.Italic,
                                    color = Folio.InkSoft,
                                    modifier = Modifier.padding(horizontal = Space.md, vertical = Space.sm)
                                )
                            }
                        }

                        Row(
                            modifier = Modifier.fillMaxWidth(),
                            horizontalArrangement = Arrangement.SpaceBetween,
                            verticalAlignment = Alignment.CenterVertically
                        ) {
                            Column(modifier = Modifier.weight(1f), verticalArrangement = Arrangement.spacedBy(2.dp)) {
                                Text(
                                    text = clip.bookTitle.ifBlank { clip.bookRelPath },
                                    style = MaterialTheme.typography.titleSmall,
                                    color = Folio.Ink,
                                    maxLines = 1,
                                    overflow = TextOverflow.Ellipsis
                                )
                                Eyebrow("CH ${clip.chapterIdx + 1} · P.${clip.pageIdx + 1} · TAP TO OPEN", color = Folio.Leaf)
                            }
                            Row(horizontalArrangement = Arrangement.spacedBy(Space.xs)) {
                                IconAction(
                                    icon = Icons.Outlined.ContentCopy,
                                    contentDescription = "Copy highlight",
                                    onClick = {
                                        val cm = ctx.getSystemService(Context.CLIPBOARD_SERVICE) as ClipboardManager
                                        cm.setPrimaryClip(ClipData.newPlainText("Clipping", clip.text))
                                    }
                                )
                                IconAction(
                                    icon = Icons.Outlined.DeleteOutline,
                                    contentDescription = "Delete highlight",
                                    tint = Folio.Clay,
                                    onClick = { vm.deleteClipping(clip) }
                                )
                            }
                        }
                    }
                }
            }
        }
    }
}
