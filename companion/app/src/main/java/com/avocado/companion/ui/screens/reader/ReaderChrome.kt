package com.avocado.companion.ui.screens.reader

import androidx.compose.animation.AnimatedVisibility
import androidx.compose.animation.fadeIn
import androidx.compose.animation.fadeOut
import androidx.compose.animation.slideInVertically
import androidx.compose.animation.slideOutVertically
import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.BoxScope
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.navigationBarsPadding
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.statusBarsPadding
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.automirrored.outlined.ArrowBack
import androidx.compose.material.icons.automirrored.outlined.List
import androidx.compose.material.icons.automirrored.outlined.NavigateBefore
import androidx.compose.material.icons.automirrored.outlined.NavigateNext
import androidx.compose.material.icons.automirrored.outlined.Undo
import androidx.compose.material.icons.automirrored.outlined.VolumeUp
import androidx.compose.material.icons.filled.Bookmark
import androidx.compose.material.icons.outlined.BookmarkBorder
import androidx.compose.material.icons.outlined.Close
import androidx.compose.material.icons.outlined.Pause
import androidx.compose.material.icons.outlined.PlayArrow
import androidx.compose.material.icons.outlined.Search
import androidx.compose.material.icons.outlined.SkipNext
import androidx.compose.material.icons.outlined.SkipPrevious
import androidx.compose.material.icons.outlined.Sync
import androidx.compose.material.icons.outlined.TextFields
import androidx.compose.material3.Icon
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Slider
import androidx.compose.material3.SliderDefaults
import androidx.compose.material3.Surface
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableFloatStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import com.avocado.companion.engine.EpubReaderEngine
import com.avocado.companion.engine.ReaderChapter
import com.avocado.companion.ui.components.IconAction
import com.avocado.companion.ui.components.Space
import com.avocado.companion.ui.theme.Folio
import kotlin.math.roundToInt

/**
 * Floating Google Play Books-style top bar, bottom chapter scrubber (with live chapter preview pill),
 * return-to-spot chip, and minimal Read Aloud mini-bar.
 */
@Composable
internal fun BoxScope.ReaderOverlayChrome(
    visible: Boolean,
    theme: ReaderTheme,
    chapters: List<ReaderChapter>,
    chapterTitle: String,
    bookTitle: String,
    chapterIdx: Int,
    pageInChapter: Int,
    totalPagesInChapter: Int,
    livePct: Int,
    isBookmarkedHere: Boolean,
    isConnected: Boolean,
    canUndoJump: Boolean,
    ttsActive: Boolean,
    ttsSpeaking: Boolean,
    ttsSpeed: Float,
    onBack: () -> Unit,
    onToggleBookmark: () -> Unit,
    onOpenSearch: () -> Unit,
    onOpenMarks: () -> Unit,
    onOpenAppearance: () -> Unit,
    onToggleReadAloud: () -> Unit,
    onTtsPlayPause: () -> Unit,
    onTtsPrev: () -> Unit,
    onTtsNext: () -> Unit,
    onTtsCycleSpeed: () -> Unit,
    onTtsStop: () -> Unit,
    onPrevChapter: () -> Unit,
    onNextChapter: () -> Unit,
    onScrubPercent: (Int) -> Unit,
    onUndoJump: () -> Unit,
    onPushSpotToReader: (() -> Unit)? = null
) {
    val chaptersCount = chapters.size.coerceAtLeast(1)

    AnimatedVisibility(
        visible = visible,
        enter = slideInVertically { -it } + fadeIn(),
        exit = slideOutVertically { -it } + fadeOut(),
        modifier = Modifier.align(Alignment.TopCenter)
    ) {
        Surface(
            color = theme.bar.copy(alpha = 0.96f),
            shadowElevation = 6.dp
        ) {
            Row(
                modifier = Modifier
                    .fillMaxWidth()
                    .statusBarsPadding()
                    .padding(horizontal = Space.sm, vertical = Space.xs),
                verticalAlignment = Alignment.CenterVertically,
                horizontalArrangement = Arrangement.spacedBy(2.dp)
            ) {
                IconAction(Icons.AutoMirrored.Outlined.ArrowBack, "Back", tint = theme.fg, onClick = onBack)
                Column(Modifier.weight(1f).clickable(onClick = onOpenMarks)) {
                    Text(
                        text = chapterTitle.ifBlank { bookTitle },
                        style = MaterialTheme.typography.titleSmall,
                        color = theme.fg,
                        maxLines = 1,
                        overflow = TextOverflow.Ellipsis
                    )
                    Text(
                        text = "$bookTitle · $livePct%${if (isConnected) " · Linked" else ""}",
                        style = MaterialTheme.typography.labelSmall,
                        color = theme.muted,
                        maxLines = 1,
                        overflow = TextOverflow.Ellipsis
                    )
                }
                IconAction(
                    icon = Icons.AutoMirrored.Outlined.VolumeUp,
                    contentDescription = "Read aloud",
                    tint = if (ttsActive) Folio.Leaf else theme.fg,
                    onClick = onToggleReadAloud
                )
                IconAction(
                    icon = if (isBookmarkedHere) Icons.Filled.Bookmark else Icons.Outlined.BookmarkBorder,
                    contentDescription = "Bookmark",
                    tint = if (isBookmarkedHere) Folio.Leaf else theme.fg,
                    onClick = onToggleBookmark
                )
                IconAction(Icons.Outlined.Search, "Search", tint = theme.fg, onClick = onOpenSearch)
                IconAction(Icons.AutoMirrored.Outlined.List, "Contents", tint = theme.fg, onClick = onOpenMarks)
                IconAction(Icons.Outlined.TextFields, "Display options", tint = theme.fg, onClick = onOpenAppearance)
            }
        }
    }

    AnimatedVisibility(
        visible = visible || ttsActive,
        enter = slideInVertically { it } + fadeIn(),
        exit = slideOutVertically { it } + fadeOut(),
        modifier = Modifier.align(Alignment.BottomCenter)
    ) {
        var scrubValue by remember(livePct) { mutableFloatStateOf(livePct.toFloat()) }
        var isDragging by remember { mutableStateOf(false) }

        Column(
            modifier = Modifier.fillMaxWidth(),
            horizontalAlignment = Alignment.CenterHorizontally
        ) {
            // Play Books live scrub preview bubble while dragging the slider
            if (visible && isDragging && chapters.isNotEmpty()) {
                val scrubPct = scrubValue.roundToInt().coerceIn(0, 100)
                val (previewChIdx, _) = remember(scrubPct, chapters) {
                    EpubReaderEngine.mapProgressPctToChapterAndFrac(chapters, scrubPct)
                }
                val previewTitle = chapters.getOrNull(previewChIdx)?.title.orEmpty().ifBlank { "Chapter ${previewChIdx + 1}" }
                Surface(
                    shape = RoundedCornerShape(999.dp),
                    color = theme.fg,
                    shadowElevation = 6.dp,
                    modifier = Modifier.padding(bottom = Space.sm, start = Space.md, end = Space.md)
                ) {
                    Text(
                        text = "Ch ${previewChIdx + 1}: $previewTitle · $scrubPct%",
                        style = MaterialTheme.typography.labelMedium,
                        fontWeight = FontWeight.Medium,
                        color = theme.bg,
                        maxLines = 1,
                        overflow = TextOverflow.Ellipsis,
                        modifier = Modifier.padding(horizontal = 14.dp, vertical = 7.dp)
                    )
                }
            }

            if (ttsActive) {
                Surface(
                    color = theme.bar.copy(alpha = 0.98f),
                    shadowElevation = 6.dp,
                    shape = RoundedCornerShape(topStart = 14.dp, topEnd = 14.dp),
                    modifier = Modifier
                        .fillMaxWidth()
                        .then(if (!visible) Modifier.navigationBarsPadding() else Modifier)
                ) {
                    Row(
                        modifier = Modifier
                            .fillMaxWidth()
                            .padding(horizontal = Space.md, vertical = 4.dp),
                        verticalAlignment = Alignment.CenterVertically,
                        horizontalArrangement = Arrangement.spacedBy(4.dp)
                    ) {
                        IconAction(Icons.Outlined.SkipPrevious, "Previous sentence", tint = theme.fg, onClick = onTtsPrev)
                        IconAction(
                            icon = if (ttsSpeaking) Icons.Outlined.Pause else Icons.Outlined.PlayArrow,
                            contentDescription = if (ttsSpeaking) "Pause read aloud" else "Resume read aloud",
                            tint = Folio.Leaf,
                            onClick = onTtsPlayPause
                        )
                        IconAction(Icons.Outlined.SkipNext, "Next sentence", tint = theme.fg, onClick = onTtsNext)
                        Text(
                            text = if (ttsSpeaking) "Reading aloud" else "Paused",
                            style = MaterialTheme.typography.labelMedium,
                            color = theme.fg,
                            maxLines = 1,
                            modifier = Modifier.weight(1f).padding(start = 4.dp)
                        )
                        Surface(
                            onClick = onTtsCycleSpeed,
                            shape = RoundedCornerShape(999.dp),
                            color = Folio.Leaf.copy(alpha = 0.14f)
                        ) {
                            Text(
                                text = "${String.format("%.2g", ttsSpeed)}x",
                                style = MaterialTheme.typography.labelSmall,
                                fontWeight = FontWeight.SemiBold,
                                color = Folio.Leaf,
                                modifier = Modifier.padding(horizontal = 10.dp, vertical = 5.dp)
                            )
                        }
                        IconAction(Icons.Outlined.Close, "Stop read aloud", tint = theme.muted, onClick = onTtsStop)
                    }
                }
            }

            if (visible) {
                Surface(
                    color = theme.bar.copy(alpha = 0.96f),
                    shadowElevation = 8.dp
                ) {
                    Column(
                        modifier = Modifier
                            .fillMaxWidth()
                            .navigationBarsPadding()
                            .padding(horizontal = Space.md, vertical = Space.xs)
                    ) {
                        Row(
                            modifier = Modifier.fillMaxWidth(),
                            horizontalArrangement = Arrangement.SpaceBetween,
                            verticalAlignment = Alignment.CenterVertically
                        ) {
                            Text(
                                text = "Ch ${chapterIdx + 1}/$chaptersCount · Pg ${pageInChapter + 1}/$totalPagesInChapter",
                                style = MaterialTheme.typography.labelSmall,
                                color = theme.muted
                            )
                            Row(
                                verticalAlignment = Alignment.CenterVertically,
                                horizontalArrangement = Arrangement.spacedBy(8.dp)
                            ) {
                                if (onPushSpotToReader != null) {
                                    Surface(
                                        onClick = onPushSpotToReader,
                                        shape = RoundedCornerShape(999.dp),
                                        color = Folio.Leaf.copy(alpha = 0.14f)
                                    ) {
                                        Row(
                                            modifier = Modifier.padding(horizontal = 9.dp, vertical = 3.dp),
                                            verticalAlignment = Alignment.CenterVertically,
                                            horizontalArrangement = Arrangement.spacedBy(4.dp)
                                        ) {
                                            Icon(Icons.Outlined.Sync, null, tint = Folio.Leaf, modifier = Modifier.size(13.dp))
                                            Text("Push spot", style = MaterialTheme.typography.labelSmall, color = Folio.Leaf)
                                        }
                                    }
                                }
                                if (canUndoJump) {
                                    Surface(
                                        onClick = onUndoJump,
                                        shape = RoundedCornerShape(999.dp),
                                        color = Folio.Leaf.copy(alpha = 0.16f)
                                    ) {
                                        Row(
                                            modifier = Modifier.padding(horizontal = 10.dp, vertical = 3.dp),
                                            verticalAlignment = Alignment.CenterVertically,
                                            horizontalArrangement = Arrangement.spacedBy(4.dp)
                                        ) {
                                            Icon(Icons.AutoMirrored.Outlined.Undo, null, tint = Folio.Leaf, modifier = Modifier.size(14.dp))
                                            Text("Back to spot", style = MaterialTheme.typography.labelSmall, color = Folio.Leaf)
                                        }
                                    }
                                } else {
                                    Text(
                                        text = "${scrubValue.roundToInt()}%",
                                        style = MaterialTheme.typography.labelMedium,
                                        fontWeight = FontWeight.SemiBold,
                                        color = Folio.Leaf
                                    )
                                }
                            }
                        }
                        Row(
                            modifier = Modifier.fillMaxWidth(),
                            verticalAlignment = Alignment.CenterVertically,
                            horizontalArrangement = Arrangement.spacedBy(4.dp)
                        ) {
                            IconAction(
                                Icons.AutoMirrored.Outlined.NavigateBefore,
                                "Previous chapter",
                                onClick = onPrevChapter,
                                tint = if (chapterIdx > 0) theme.fg else theme.muted.copy(alpha = 0.4f)
                            )
                            Slider(
                                value = scrubValue,
                                onValueChange = {
                                    isDragging = true
                                    scrubValue = it
                                },
                                onValueChangeFinished = {
                                    isDragging = false
                                    onScrubPercent(scrubValue.roundToInt())
                                },
                                valueRange = 0f..100f,
                                modifier = Modifier.weight(1f),
                                colors = SliderDefaults.colors(
                                    thumbColor = Folio.Leaf,
                                    activeTrackColor = Folio.Leaf,
                                    inactiveTrackColor = theme.muted.copy(alpha = 0.28f)
                                )
                            )
                            IconAction(
                                Icons.AutoMirrored.Outlined.NavigateNext,
                                "Next chapter",
                                onClick = onNextChapter,
                                tint = if (chapterIdx < chaptersCount - 1) theme.fg else theme.muted.copy(alpha = 0.4f)
                            )
                        }
                    }
                }
            }
        }
    }
}
