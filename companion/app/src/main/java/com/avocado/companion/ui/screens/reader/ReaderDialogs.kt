package com.avocado.companion.ui.screens.reader

import androidx.compose.foundation.border
import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.items
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.text.selection.SelectionContainer
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.outlined.Bookmark
import androidx.compose.material.icons.outlined.DeleteOutline
import androidx.compose.material.icons.outlined.Search
import androidx.compose.material3.Icon
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Slider
import androidx.compose.material3.SliderDefaults
import androidx.compose.material3.Surface
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.DisposableEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableFloatStateOf
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberCoroutineScope
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.text.font.FontFamily
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import com.avocado.companion.data.local.ClippingEntity
import com.avocado.companion.data.local.ReaderBookmark
import com.avocado.companion.engine.BookSearchHit
import com.avocado.companion.engine.EpubReaderEngine
import com.avocado.companion.engine.ParsedBook
import com.avocado.companion.ui.components.ButtonStyle
import com.avocado.companion.ui.components.Eyebrow
import com.avocado.companion.ui.components.FolioButton
import com.avocado.companion.ui.components.FolioDialog
import com.avocado.companion.ui.components.FolioTextField
import com.avocado.companion.ui.components.IconAction
import com.avocado.companion.ui.components.SearchField
import com.avocado.companion.ui.components.SegmentedControl
import com.avocado.companion.ui.components.Space
import com.avocado.companion.ui.theme.Folio
import kotlinx.coroutines.Job
import kotlinx.coroutines.launch
import kotlin.math.roundToInt

enum class ReaderTheme(val label: String, val bg: Color, val fg: Color, val muted: Color, val bar: Color) {
    PAPER("Paper", Color(0xFFF6F4EE), Color(0xFF171A17), Color(0xFF6B6F68), Color(0xFFEDEAE0)),
    SEPIA("Sepia", Color(0xFFF2E8D5), Color(0xFF2B2116), Color(0xFF7B6B58), Color(0xFFE7DAC2)),
    EINK("Ink", Color(0xFFFFFFFF), Color(0xFF0A0A0A), Color(0xFF555555), Color(0xFFF0F0F0)),
    NIGHT("Night", Color(0xFF141714), Color(0xFFE5EAE4), Color(0xFF939B93), Color(0xFF1D221E));

    companion object {
        fun fromId(id: String): ReaderTheme = entries.firstOrNull { it.name == id } ?: PAPER
    }
}

@Composable
internal fun ReaderMarksDialog(
    pb: ParsedBook,
    currentChapterIdx: Int,
    currentPct: Int,
    bookmarks: List<ReaderBookmark>,
    clippings: List<ClippingEntity>,
    onSelectChapter: (Int) -> Unit,
    onJumpBookmark: (ReaderBookmark) -> Unit,
    onDeleteBookmark: (ReaderBookmark) -> Unit,
    onJumpClipping: (ClippingEntity) -> Unit,
    onDeleteClipping: (ClippingEntity) -> Unit,
    onJumpPercent: (Int) -> Unit,
    onDismiss: () -> Unit
) {
    var tab by remember { mutableIntStateOf(0) } // 0=Contents, 1=Bookmarks, 2=Highlights
    var scrubPct by remember(currentPct) { mutableFloatStateOf(currentPct.toFloat()) }

    FolioDialog(
        title = "Reader Navigation",
        eyebrow = "${pb.chapters.size} Chapters · $currentPct%",
        onDismiss = onDismiss,
        confirmLabel = "Close",
        onConfirm = onDismiss
    ) {
        // Quick progress jump scrubber
        Column(verticalArrangement = Arrangement.spacedBy(2.dp)) {
            Row(Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.SpaceBetween) {
                Eyebrow("Jump to Progress", color = Folio.InkSoft)
                Eyebrow("${scrubPct.roundToInt()}%", color = Folio.Leaf)
            }
            Slider(
                value = scrubPct,
                onValueChange = { scrubPct = it },
                onValueChangeFinished = {
                    onJumpPercent(scrubPct.roundToInt())
                    onDismiss()
                },
                valueRange = 0f..100f,
                colors = SliderDefaults.colors(thumbColor = Folio.Leaf, activeTrackColor = Folio.Leaf)
            )
        }

        SegmentedControl(
            options = listOf("Contents", "Bookmarks (${bookmarks.size})", "Highlights (${clippings.size})"),
            selectedIndex = tab,
            onSelect = { tab = it }
        )

        LazyColumn(modifier = Modifier.heightIn(max = 320.dp), verticalArrangement = Arrangement.spacedBy(Space.xs)) {
            when (tab) {
                0 -> items(pb.chapters, key = { it.index }) { ch ->
                    val active = ch.index == currentChapterIdx
                    Surface(
                        onClick = { onSelectChapter(ch.index); onDismiss() },
                        shape = RoundedCornerShape(10.dp),
                        color = if (active) Folio.LeafWash else Color.Transparent
                    ) {
                        Row(
                            Modifier.fillMaxWidth().padding(horizontal = 12.dp, vertical = 10.dp),
                            horizontalArrangement = Arrangement.SpaceBetween,
                            verticalAlignment = Alignment.CenterVertically
                        ) {
                            Text(
                                text = ch.title,
                                style = MaterialTheme.typography.bodyMedium,
                                fontWeight = if (active) FontWeight.SemiBold else FontWeight.Normal,
                                color = if (active) Folio.Leaf else Folio.Ink,
                                maxLines = 1,
                                overflow = TextOverflow.Ellipsis,
                                modifier = Modifier.weight(1f)
                            )
                            Eyebrow("CH ${ch.index + 1}", color = if (active) Folio.Leaf else Folio.InkFaint)
                        }
                    }
                }
                1 -> if (bookmarks.isEmpty()) {
                    item {
                        Text(
                            "No bookmarks yet. Tap the bookmark icon in the top bar while reading to save a spot.",
                            style = MaterialTheme.typography.bodySmall,
                            color = Folio.InkFaint,
                            modifier = Modifier.padding(Space.sm)
                        )
                    }
                } else {
                    items(bookmarks, key = { "${it.chapterIdx}_${it.paraIdx}_${it.createdTs}" }) { bm ->
                        Surface(
                            shape = RoundedCornerShape(10.dp),
                            color = Folio.PaperSunken,
                            modifier = Modifier.fillMaxWidth().clickable { onJumpBookmark(bm); onDismiss() }
                        ) {
                            Row(
                                Modifier.fillMaxWidth().padding(horizontal = 12.dp, vertical = 8.dp),
                                verticalAlignment = Alignment.CenterVertically,
                                horizontalArrangement = Arrangement.spacedBy(Space.sm)
                            ) {
                                Icon(Icons.Outlined.Bookmark, null, tint = Folio.Leaf)
                                Column(Modifier.weight(1f)) {
                                    Text(bm.label.ifBlank { "Chapter ${bm.chapterIdx + 1}" }, style = MaterialTheme.typography.bodyMedium, maxLines = 1, overflow = TextOverflow.Ellipsis)
                                    Eyebrow("CH ${bm.chapterIdx + 1} · PARA ${bm.paraIdx + 1}", color = Folio.InkFaint)
                                }
                                IconAction(Icons.Outlined.DeleteOutline, "Remove bookmark", tint = Folio.Clay, onClick = { onDeleteBookmark(bm) })
                            }
                        }
                    }
                }
                else -> if (clippings.isEmpty()) {
                    item {
                        Text(
                            "No highlights in this book yet. Long-press any paragraph to highlight & add a note.",
                            style = MaterialTheme.typography.bodySmall,
                            color = Folio.InkFaint,
                            modifier = Modifier.padding(Space.sm)
                        )
                    }
                } else {
                    items(clippings, key = { it.id }) { clip ->
                        Surface(
                            shape = RoundedCornerShape(10.dp),
                            color = Folio.PaperSunken,
                            modifier = Modifier.fillMaxWidth().clickable { onJumpClipping(clip); onDismiss() }
                        ) {
                            Row(
                                Modifier.fillMaxWidth().padding(horizontal = 12.dp, vertical = 8.dp),
                                verticalAlignment = Alignment.CenterVertically,
                                horizontalArrangement = Arrangement.spacedBy(Space.sm)
                            ) {
                                Column(Modifier.weight(1f), verticalArrangement = Arrangement.spacedBy(2.dp)) {
                                    Text("“${clip.text}”", style = MaterialTheme.typography.bodySmall, maxLines = 2, overflow = TextOverflow.Ellipsis)
                                    if (clip.note.isNotBlank()) {
                                        Text(clip.note, style = MaterialTheme.typography.labelSmall, color = Folio.Leaf, maxLines = 1, overflow = TextOverflow.Ellipsis)
                                    }
                                    Eyebrow("CH ${clip.chapterIdx + 1} · P.${clip.pageIdx + 1}", color = Folio.InkFaint)
                                }
                                IconAction(Icons.Outlined.DeleteOutline, "Delete highlight", tint = Folio.Clay, onClick = { onDeleteClipping(clip) })
                            }
                        }
                    }
                }
            }
        }
    }
}

@Composable
internal fun ReaderSearchDialog(
    pb: ParsedBook,
    onJumpHit: (BookSearchHit) -> Unit,
    onDismiss: () -> Unit
) {
    var query by remember { mutableStateOf("") }
    var searching by remember { mutableStateOf(false) }
    var hits by remember { mutableStateOf<List<BookSearchHit>>(emptyList()) }
    var searchedOnce by remember { mutableStateOf(false) }
    var searchJob by remember { mutableStateOf<Job?>(null) }
    val scope = rememberCoroutineScope()

    DisposableEffect(Unit) {
        onDispose { searchJob?.cancel() }
    }

    fun runSearch() {
        val q = query.trim()
        if (q.length < 2) return
        searchJob?.cancel()
        searching = true
        searchJob = scope.launch {
            runCatching {
                hits = EpubReaderEngine.searchBook(pb, q)
                searchedOnce = true
            }
            searching = false
        }
    }

    FolioDialog(
        title = "Search in Book",
        eyebrow = pb.title,
        onDismiss = onDismiss,
        confirmLabel = "Search",
        onConfirm = ::runSearch,
        dismissLabel = "Close"
    ) {
        SearchField(
            value = query,
            onValueChange = { query = it },
            placeholder = "Enter phrase (min 2 chars)…",
            modifier = Modifier.fillMaxWidth()
        )
        FolioButton(
            text = if (searching) "Searching…" else "Find Matches",
            icon = Icons.Outlined.Search,
            loading = searching,
            compact = true,
            enabled = query.trim().length >= 2,
            onClick = ::runSearch,
            modifier = Modifier.fillMaxWidth()
        )
        if (searchedOnce && hits.isEmpty() && !searching) {
            Text("No matches found for \"$query\".", style = MaterialTheme.typography.bodySmall, color = Folio.InkFaint)
        } else if (hits.isNotEmpty()) {
            LazyColumn(modifier = Modifier.heightIn(max = 260.dp), verticalArrangement = Arrangement.spacedBy(Space.xs)) {
                items(hits) { hit ->
                    Surface(
                        onClick = { onJumpHit(hit); onDismiss() },
                        shape = RoundedCornerShape(10.dp),
                        color = Folio.PaperSunken
                    ) {
                        Column(Modifier.fillMaxWidth().padding(horizontal = 12.dp, vertical = 8.dp), verticalArrangement = Arrangement.spacedBy(2.dp)) {
                            Eyebrow("${hit.chapterTitle} · PARA ${hit.paraIdx + 1}", color = Folio.Leaf)
                            Text(
                                hit.snippet,
                                style = MaterialTheme.typography.bodySmall.copy(fontFamily = FontFamily.Serif),
                                color = Folio.Ink,
                                maxLines = 3,
                                overflow = TextOverflow.Ellipsis
                            )
                        }
                    }
                }
            }
        }
    }
}

@Composable
internal fun ReaderHighlightDialog(
    chapterIdx: Int,
    paraIdx: Int,
    paraText: String,
    existingClip: ClippingEntity?,
    onSaveHighlight: (String) -> Unit,
    onDeleteHighlight: (ClippingEntity) -> Unit,
    onCopyText: (String) -> Unit,
    onDismiss: () -> Unit
) {
    var note by remember(paraText, existingClip) { mutableStateOf(existingClip?.note.orEmpty()) }

    FolioDialog(
        title = if (existingClip != null) "Highlighted Passage" else "Highlight & Note",
        eyebrow = "Chapter ${chapterIdx + 1} · Paragraph ${paraIdx + 1}",
        onDismiss = onDismiss,
        confirmLabel = if (existingClip != null) "Add / Update" else "Save Highlight",
        onConfirm = { onSaveHighlight(note.trim()); onDismiss() }
    ) {
        Surface(shape = RoundedCornerShape(10.dp), color = Folio.PaperSunken) {
            SelectionContainer {
                Text(
                    "“${paraText.take(260)}${if (paraText.length > 260) "…" else ""}”",
                    style = MaterialTheme.typography.bodySmall.copy(fontFamily = FontFamily.Serif),
                    color = Folio.Ink,
                    modifier = Modifier.padding(Space.md)
                )
            }
        }
        FolioTextField(
            value = note,
            onValueChange = { note = it },
            label = "Note (optional)"
        )
        Row(Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.spacedBy(Space.sm)) {
            FolioButton(
                text = "Copy Text",
                style = ButtonStyle.Secondary,
                compact = true,
                onClick = { onCopyText(paraText); onDismiss() },
                modifier = Modifier.weight(1f)
            )
            if (existingClip != null) {
                FolioButton(
                    text = "Remove",
                    style = ButtonStyle.Danger,
                    compact = true,
                    onClick = { onDeleteHighlight(existingClip); onDismiss() },
                    modifier = Modifier.weight(1f)
                )
            }
        }
    }
}
