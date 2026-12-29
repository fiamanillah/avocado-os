package com.avocado.companion.ui.screens.reader

import androidx.compose.foundation.background
import androidx.compose.foundation.clickable
import androidx.compose.foundation.interaction.MutableInteractionSource
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.ExperimentalLayoutApi
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.WindowInsets
import androidx.compose.foundation.layout.WindowInsetsSides
import androidx.compose.foundation.layout.asPaddingValues
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.navigationBarsIgnoringVisibility
import androidx.compose.foundation.layout.only
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.safeDrawing
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.statusBarsIgnoringVisibility
import androidx.compose.foundation.layout.widthIn
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.filled.Bookmark
import androidx.compose.material.icons.outlined.BookmarkBorder
import androidx.compose.material3.Icon
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.remember
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.Dp
import androidx.compose.ui.unit.dp
import com.avocado.companion.ui.components.ProgressLine
import com.avocado.companion.ui.theme.Folio

/**
 * Stationary Google Play Books running header anchored outside the horizontal page slider
 * and vertical scroll area so it NEVER moves or slides with page turns.
 */
@OptIn(ExperimentalLayoutApi::class)
@Composable
internal fun ReaderRunningHeader(
    theme: ReaderTheme,
    bookTitle: String,
    chapterTitle: String,
    showRunningHeader: Boolean,
    isBookmarked: Boolean,
    horizPadDp: Dp,
    onToggleBookmark: () -> Unit,
    onToggleChrome: () -> Unit
) {
    val statusTop = WindowInsets.statusBarsIgnoringVisibility.asPaddingValues().calculateTopPadding()
    val safeHoriz = WindowInsets.safeDrawing.only(WindowInsetsSides.Horizontal).asPaddingValues()

    Box(
        modifier = Modifier
            .fillMaxWidth()
            .background(theme.bg)
            .padding(top = statusTop)
            .padding(safeHoriz)
            .clickable(
                interactionSource = remember { MutableInteractionSource() },
                indication = null,
                onClick = onToggleChrome
            ),
        contentAlignment = Alignment.Center
    ) {
        Row(
            modifier = Modifier
                .widthIn(max = 620.dp)
                .fillMaxWidth()
                .height(34.dp)
                .padding(horizontal = horizPadDp),
            verticalAlignment = Alignment.CenterVertically,
            horizontalArrangement = Arrangement.SpaceBetween
        ) {
            Text(
                text = if (showRunningHeader) chapterTitle.ifBlank { bookTitle } else "",
                style = MaterialTheme.typography.labelSmall,
                color = theme.muted.copy(alpha = 0.85f),
                maxLines = 1,
                overflow = TextOverflow.Ellipsis,
                modifier = Modifier.weight(1f).padding(end = 12.dp)
            )
            Box(
                modifier = Modifier
                    .size(28.dp)
                    .clickable(
                        interactionSource = remember { MutableInteractionSource() },
                        indication = null,
                        onClick = onToggleBookmark
                    ),
                contentAlignment = Alignment.CenterEnd
            ) {
                Icon(
                    imageVector = if (isBookmarked) Icons.Filled.Bookmark else Icons.Outlined.BookmarkBorder,
                    contentDescription = if (isBookmarked) "Remove bookmark" else "Bookmark page",
                    tint = if (isBookmarked) Folio.Leaf else theme.muted.copy(alpha = 0.55f),
                    modifier = Modifier.size(16.dp)
                )
            }
        }
    }
}

/**
 * Stationary Google Play Books margin footer anchored outside HorizontalPager / LazyColumn so
 * chapter readout, page count, time-remaining, and progress track remain fixed across page turns.
 */
@OptIn(ExperimentalLayoutApi::class)
@Composable
internal fun ReaderStationaryFooter(
    theme: ReaderTheme,
    chapterTitle: String,
    chapterIdx: Int,
    chaptersCount: Int,
    pageInChapter: Int,
    totalPagesInChapter: Int,
    livePct: Int,
    chMinutesLeft: Int,
    bookMinutesLeft: Int,
    pagedMode: Boolean,
    showTimeLeft: Boolean,
    horizPadDp: Dp,
    onToggleChrome: () -> Unit
) {
    val navBottom = WindowInsets.navigationBarsIgnoringVisibility.asPaddingValues().calculateBottomPadding()
    val safeHoriz = WindowInsets.safeDrawing.only(WindowInsetsSides.Horizontal).asPaddingValues()

    Box(
        modifier = Modifier
            .fillMaxWidth()
            .background(theme.bg)
            .padding(bottom = navBottom)
            .padding(safeHoriz)
            .clickable(
                interactionSource = remember { MutableInteractionSource() },
                indication = null,
                onClick = onToggleChrome
            ),
        contentAlignment = Alignment.Center
    ) {
        Column(
            modifier = Modifier
                .widthIn(max = 620.dp)
                .fillMaxWidth()
                .padding(horizontal = horizPadDp, vertical = 8.dp)
        ) {
            val leftLabel = if (pagedMode) {
                "${chapterTitle.ifBlank { "Ch ${chapterIdx + 1}" }} · Pg ${pageInChapter + 1} of $totalPagesInChapter"
            } else {
                "${chapterTitle.ifBlank { "Section ${chapterIdx + 1}" }} · Ch ${chapterIdx + 1}/$chaptersCount"
            }
            val rightLabel = if (showTimeLeft) {
                "${formatTimeRemainingLabel(chMinutesLeft, bookMinutesLeft)} · $livePct%"
            } else {
                "$livePct%"
            }
            Row(
                modifier = Modifier.fillMaxWidth(),
                horizontalArrangement = Arrangement.SpaceBetween,
                verticalAlignment = Alignment.CenterVertically
            ) {
                Text(
                    text = leftLabel,
                    style = MaterialTheme.typography.labelSmall,
                    color = theme.muted,
                    maxLines = 1,
                    overflow = TextOverflow.Ellipsis,
                    modifier = Modifier.weight(1f).padding(end = 10.dp)
                )
                Text(
                    text = rightLabel,
                    style = MaterialTheme.typography.labelSmall,
                    color = theme.muted,
                    maxLines = 1
                )
            }
            Spacer(Modifier.height(5.dp))
            ProgressLine(
                progress = (livePct / 100f).coerceIn(0f, 1f),
                modifier = Modifier.fillMaxWidth()
            )
        }
    }
}
