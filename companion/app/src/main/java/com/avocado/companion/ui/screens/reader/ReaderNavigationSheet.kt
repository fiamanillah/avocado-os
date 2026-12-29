package com.avocado.companion.ui.screens.reader

import androidx.compose.foundation.background
import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.items
import androidx.compose.foundation.lazy.rememberLazyListState
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.outlined.Bookmark
import androidx.compose.material.icons.outlined.DeleteOutline
import androidx.compose.material3.ExperimentalMaterial3Api
import androidx.compose.material3.Icon
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.ModalBottomSheet
import androidx.compose.material3.Slider
import androidx.compose.material3.SliderDefaults
import androidx.compose.material3.Surface
import androidx.compose.material3.Text
import androidx.compose.material3.rememberModalBottomSheetState
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableFloatStateOf
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import com.avocado.companion.data.local.ClippingEntity
import com.avocado.companion.data.local.ReaderBookmark
import com.avocado.companion.engine.EpubReaderEngine
import com.avocado.companion.engine.ParsedBook
import com.avocado.companion.ui.components.Eyebrow
import com.avocado.companion.ui.components.IconAction
import com.avocado.companion.ui.components.SegmentedControl
import com.avocado.companion.ui.components.Space
import com.avocado.companion.ui.theme.Folio
import kotlin.math.ceil
import kotlin.math.roundToInt

/**
 * Play Books-style Reader Navigation sheet: Contents (with active-chapter focus & min estimates),
 * Bookmarks, and Notes & Highlights (with ink swatch indicators).
 */
@OptIn(ExperimentalMaterial3Api::class)
@Composable
internal fun ReaderNavigationSheet(
    pb: ParsedBook,
    currentChapterIdx: Int,
    currentPct: Int,
    bookmarks: List<ReaderBookmark>,
    clippings: List<ClippingEntity>,
    highlightInks: Map<String, String>,
    onSelectChapter: (Int) -> Unit,
    onJumpBookmark: (ReaderBookmark) -> Unit,
    onDeleteBookmark: (ReaderBookmark) -> Unit,
    onJumpClipping: (ClippingEntity) -> Unit,
    onDeleteClipping: (ClippingEntity) -> Unit,
    onJumpPercent: (Int) -> Unit,
    onDismiss: () -> Unit
) {
    val sheetState = rememberModalBottomSheetState(skipPartiallyExpanded = true)
    var tab by remember { mutableIntStateOf(0) } // 0=Contents, 1=Bookmarks, 2=Highlights
    var scrubPct by remember(currentPct) { mutableFloatStateOf(currentPct.toFloat()) }
    val tocListState = rememberLazyListState()

    LaunchedEffect(tab) {
        if (tab == 0 && currentChapterIdx in pb.chapters.indices) {
            tocListState.scrollToItem((currentChapterIdx - 2).coerceAtLeast(0))
        }
    }

    ModalBottomSheet(
        onDismissRequest = onDismiss,
        sheetState = sheetState,
        containerColor = Folio.Paper,
        scrimColor = Color.Black.copy(alpha = 0.25f)
    ) {
        Column(
            modifier = Modifier
                .fillMaxWidth()
                .padding(horizontal = Space.gutter, vertical = Space.xs),
            verticalArrangement = Arrangement.spacedBy(Space.sm)
        ) {
            Row(Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.SpaceBetween, verticalAlignment = Alignment.CenterVertically) {
                Column(Modifier.weight(1f)) {
                    Text(pb.title, style = MaterialTheme.typography.titleMedium, color = Folio.Ink, maxLines = 1, overflow = TextOverflow.Ellipsis)
                    Eyebrow("${pb.chapters.size} Chapters · ${pb.author.ifBlank { "EPUB" }} · $currentPct%", color = Folio.InkSoft)
                }
            }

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

            LazyColumn(
                state = tocListState,
                modifier = Modifier.fillMaxWidth().heightIn(min = 180.dp, max = 420.dp),
                verticalArrangement = Arrangement.spacedBy(Space.xs)
            ) {
                when (tab) {
                    0 -> items(pb.chapters, key = { it.index }) { ch ->
                        val active = ch.index == currentChapterIdx
                        val mins = ceil(ch.byteLength.toDouble() / 1300.0).toInt().coerceAtLeast(1)
                        Surface(
                            onClick = { onSelectChapter(ch.index); onDismiss() },
                            shape = RoundedCornerShape(10.dp),
                            color = if (active) Folio.LeafWash else Color.Transparent
                        ) {
                            Row(
                                Modifier.fillMaxWidth().padding(horizontal = 12.dp, vertical = 11.dp),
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
                                    modifier = Modifier.weight(1f).padding(end = 10.dp)
                                )
                                Eyebrow(
                                    text = "CH ${ch.index + 1} · ~${mins}m",
                                    color = if (active) Folio.Leaf else Folio.InkFaint
                                )
                            }
                        }
                    }
                    1 -> if (bookmarks.isEmpty()) {
                        item {
                            Text(
                                "No bookmarks yet. Tap the bookmark ribbon in the top header while reading to save your spot.",
                                style = MaterialTheme.typography.bodySmall,
                                color = Folio.InkFaint,
                                modifier = Modifier.padding(Space.md)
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
                                "No highlights in this book yet. Long-press any paragraph to highlight with color, define words, or add a note.",
                                style = MaterialTheme.typography.bodySmall,
                                color = Folio.InkFaint,
                                modifier = Modifier.padding(Space.md)
                            )
                        }
                    } else {
                        items(clippings, key = { it.id }) { clip ->
                            val ink = HighlightInk.fromId(highlightInks[clip.text.trim().take(48)])
                            Surface(
                                shape = RoundedCornerShape(10.dp),
                                color = Folio.PaperSunken,
                                modifier = Modifier.fillMaxWidth().clickable { onJumpClipping(clip); onDismiss() }
                            ) {
                                Row(
                                    Modifier.fillMaxWidth().padding(horizontal = 12.dp, vertical = 9.dp),
                                    verticalAlignment = Alignment.CenterVertically,
                                    horizontalArrangement = Arrangement.spacedBy(Space.sm)
                                ) {
                                    Box(Modifier.size(10.dp).clip(CircleShape).background(ink.tint))
                                    Column(Modifier.weight(1f), verticalArrangement = Arrangement.spacedBy(2.dp)) {
                                        Text("“${clip.text}”", style = MaterialTheme.typography.bodySmall, maxLines = 2, overflow = TextOverflow.Ellipsis)
                                        if (clip.note.isNotBlank()) {
                                            Text(clip.note, style = MaterialTheme.typography.labelSmall, color = ink.tint, maxLines = 2, overflow = TextOverflow.Ellipsis)
                                        }
                                        val chLabel = pb.chapters.getOrNull(clip.chapterIdx)?.title ?: "Ch ${clip.chapterIdx + 1}"
                                        Eyebrow("$chLabel · P.${clip.pageIdx + 1}", color = Folio.InkFaint)
                                    }
                                    IconAction(Icons.Outlined.DeleteOutline, "Delete highlight", tint = Folio.Clay, onClick = { onDeleteClipping(clip) })
                                }
                            }
                        }
                    }
                }
            }
            Spacer(Modifier.height(Space.sm))
        }
    }
}
