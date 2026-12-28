package com.avocado.companion.ui.screens.reader

import androidx.compose.animation.AnimatedVisibility
import androidx.compose.animation.fadeIn
import androidx.compose.animation.fadeOut
import androidx.compose.animation.slideInVertically
import androidx.compose.animation.slideOutVertically
import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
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
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.verticalScroll
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.automirrored.outlined.ArrowBack
import androidx.compose.material.icons.automirrored.outlined.List
import androidx.compose.material.icons.automirrored.outlined.NavigateBefore
import androidx.compose.material.icons.automirrored.outlined.NavigateNext
import androidx.compose.material.icons.automirrored.outlined.Undo
import androidx.compose.material.icons.filled.Bookmark
import androidx.compose.material.icons.outlined.BookmarkBorder
import androidx.compose.material.icons.outlined.Brightness6
import androidx.compose.material.icons.outlined.Search
import androidx.compose.material.icons.outlined.Sync
import androidx.compose.material.icons.outlined.TextFields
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
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableFloatStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.style.TextAlign
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import com.avocado.companion.data.local.ReaderPrefs
import com.avocado.companion.ui.components.Eyebrow
import com.avocado.companion.ui.components.IconAction
import com.avocado.companion.ui.components.SegmentedControl
import com.avocado.companion.ui.components.Space
import com.avocado.companion.ui.components.ToggleRow
import com.avocado.companion.ui.theme.Folio
import kotlin.math.roundToInt

/**
 * Google Play Books-inspired floating reader bars:
 *  - Auto-hiding translucent top action bar (no text reflow)
 *  - Bottom scrubber bar with live chapter/page readout + return-to-previous-spot pill
 */
@Composable
internal fun BoxScope.ReaderOverlayChrome(
    visible: Boolean,
    theme: ReaderTheme,
    chapterTitle: String,
    bookTitle: String,
    chapterIdx: Int,
    chaptersCount: Int,
    pageInChapter: Int,
    totalPagesInChapter: Int,
    livePct: Int,
    isBookmarkedHere: Boolean,
    isConnected: Boolean,
    canUndoJump: Boolean,
    onBack: () -> Unit,
    onToggleBookmark: () -> Unit,
    onOpenSearch: () -> Unit,
    onOpenMarks: () -> Unit,
    onOpenAppearance: () -> Unit,
    onSyncNow: () -> Unit,
    onPrevChapter: () -> Unit,
    onNextChapter: () -> Unit,
    onScrubPercent: (Int) -> Unit,
    onUndoJump: () -> Unit
) {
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
                        text = "$bookTitle · $livePct%",
                        style = MaterialTheme.typography.labelSmall,
                        color = theme.muted,
                        maxLines = 1,
                        overflow = TextOverflow.Ellipsis
                    )
                }
                IconAction(
                    icon = if (isBookmarkedHere) Icons.Filled.Bookmark else Icons.Outlined.BookmarkBorder,
                    contentDescription = "Bookmark",
                    tint = if (isBookmarkedHere) Folio.Leaf else theme.fg,
                    onClick = onToggleBookmark
                )
                IconAction(Icons.Outlined.Search, "Search", tint = theme.fg, onClick = onOpenSearch)
                IconAction(Icons.AutoMirrored.Outlined.List, "Contents", tint = theme.fg, onClick = onOpenMarks)
                IconAction(Icons.Outlined.TextFields, "Display options", tint = theme.fg, onClick = onOpenAppearance)
                IconAction(Icons.Outlined.Sync, "Sync progress", tint = if (isConnected) Folio.Leaf else theme.muted, onClick = onSyncNow)
            }
        }
    }

    AnimatedVisibility(
        visible = visible,
        enter = slideInVertically { it } + fadeIn(),
        exit = slideOutVertically { it } + fadeOut(),
        modifier = Modifier.align(Alignment.BottomCenter)
    ) {
        var scrubValue by remember(livePct) { mutableFloatStateOf(livePct.toFloat()) }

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
                        onValueChange = { scrubValue = it },
                        onValueChangeFinished = { onScrubPercent(scrubValue.roundToInt()) },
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

/**
 * Play Books-style docked Display Options sheet: lets the user see typography, theme,
 * and brightness update live on the reading surface above it.
 */
@OptIn(ExperimentalMaterial3Api::class)
@Composable
internal fun ReaderAppearanceSheet(
    prefs: ReaderPrefs,
    onUpdate: (ReaderPrefs) -> Unit,
    onDismiss: () -> Unit
) {
    val sheetState = rememberModalBottomSheetState(skipPartiallyExpanded = true)
    ModalBottomSheet(
        onDismissRequest = onDismiss,
        sheetState = sheetState,
        containerColor = Folio.Paper,
        scrimColor = Color.Black.copy(alpha = 0.22f)
    ) {
        Column(
            modifier = Modifier
                .fillMaxWidth()
                .verticalScroll(rememberScrollState())
                .padding(horizontal = Space.gutter, vertical = Space.xs)
                .navigationBarsPadding(),
            verticalArrangement = Arrangement.spacedBy(Space.sm)
        ) {
            Text("Display Options", style = MaterialTheme.typography.titleMedium, color = Folio.Ink)

            // Play Books swatch circles for Paper / Sepia / Ink / Night
            Row(
                modifier = Modifier.fillMaxWidth(),
                horizontalArrangement = Arrangement.spacedBy(Space.sm),
                verticalAlignment = Alignment.CenterVertically
            ) {
                ReaderTheme.entries.forEach { t ->
                    val active = prefs.themeId == t.name
                    Column(
                        modifier = Modifier
                            .weight(1f)
                            .clip(RoundedCornerShape(12.dp))
                            .clickable { onUpdate(prefs.copy(themeId = t.name)) }
                            .padding(vertical = 4.dp),
                        horizontalAlignment = Alignment.CenterHorizontally,
                        verticalArrangement = Arrangement.spacedBy(4.dp)
                    ) {
                        Box(
                            modifier = Modifier
                                .size(38.dp)
                                .clip(CircleShape)
                                .background(t.bg)
                                .border(if (active) 2.5.dp else 1.dp, if (active) Folio.Leaf else Folio.Rule, CircleShape),
                            contentAlignment = Alignment.Center
                        ) {
                            Text("Aa", color = t.fg, style = MaterialTheme.typography.labelMedium, fontWeight = FontWeight.SemiBold)
                        }
                        Text(
                            t.label,
                            style = MaterialTheme.typography.labelSmall,
                            color = if (active) Folio.Leaf else Folio.InkSoft
                        )
                    }
                }
            }

            // Brightness slider (auto <0 or 5%..100%)
            Row(
                modifier = Modifier.fillMaxWidth(),
                verticalAlignment = Alignment.CenterVertically,
                horizontalArrangement = Arrangement.spacedBy(Space.sm)
            ) {
                Icon(Icons.Outlined.Brightness6, null, tint = Folio.InkSoft, modifier = Modifier.size(18.dp))
                val sliderVal = if (prefs.brightness < 0f) 0.5f else prefs.brightness.coerceIn(0.05f, 1f)
                Slider(
                    value = sliderVal,
                    onValueChange = { onUpdate(prefs.copy(brightness = it.coerceIn(0.05f, 1f))) },
                    valueRange = 0.05f..1f,
                    modifier = Modifier.weight(1f),
                    colors = SliderDefaults.colors(thumbColor = Folio.Leaf, activeTrackColor = Folio.Leaf)
                )
                Surface(
                    onClick = { onUpdate(prefs.copy(brightness = -1f)) },
                    shape = RoundedCornerShape(8.dp),
                    color = if (prefs.brightness < 0f) Folio.LeafWash else Folio.PaperSunken
                ) {
                    Text(
                        "Auto",
                        style = MaterialTheme.typography.labelSmall,
                        color = if (prefs.brightness < 0f) Folio.Leaf else Folio.InkSoft,
                        modifier = Modifier.padding(horizontal = 8.dp, vertical = 5.dp)
                    )
                }
            }

            // Quick A- / A+ font size row
            Row(
                modifier = Modifier.fillMaxWidth(),
                verticalAlignment = Alignment.CenterVertically,
                horizontalArrangement = Arrangement.spacedBy(Space.sm)
            ) {
                Eyebrow("Size · ${prefs.fontSizeSp.toInt()}pt", color = Folio.InkSoft, modifier = Modifier.weight(1f))
                Surface(
                    onClick = { onUpdate(prefs.copy(fontSizeSp = (prefs.fontSizeSp - 1.5f).coerceAtLeast(13f))) },
                    shape = RoundedCornerShape(10.dp),
                    color = Folio.PaperSunken
                ) {
                    Text("A−", modifier = Modifier.padding(horizontal = 18.dp, vertical = 8.dp), fontWeight = FontWeight.SemiBold)
                }
                Surface(
                    onClick = { onUpdate(prefs.copy(fontSizeSp = (prefs.fontSizeSp + 1.5f).coerceAtMost(28f))) },
                    shape = RoundedCornerShape(10.dp),
                    color = Folio.PaperSunken
                ) {
                    Text("A+", modifier = Modifier.padding(horizontal = 18.dp, vertical = 8.dp), fontWeight = FontWeight.SemiBold)
                }
            }

            Column {
                Eyebrow("Line Spacing · ${String.format("%.2f", prefs.lineHeightMult)}x", color = Folio.InkSoft)
                Slider(
                    value = prefs.lineHeightMult,
                    onValueChange = { onUpdate(prefs.copy(lineHeightMult = it)) },
                    valueRange = 1.20f..2.00f,
                    colors = SliderDefaults.colors(thumbColor = Folio.Leaf, activeTrackColor = Folio.Leaf)
                )
            }

            Column(verticalArrangement = Arrangement.spacedBy(4.dp)) {
                Eyebrow("Page Turn Style", color = Folio.InkSoft)
                SegmentedControl(
                    options = listOf("Paged (Swipe/Tap)", "Continuous Scroll"),
                    selectedIndex = if (prefs.pagedMode) 0 else 1,
                    onSelect = { onUpdate(prefs.copy(pagedMode = it == 0)) }
                )
            }

            Column(verticalArrangement = Arrangement.spacedBy(4.dp)) {
                Eyebrow("Page Margins", color = Folio.InkSoft)
                SegmentedControl(
                    options = listOf("Compact", "Balanced", "Wide"),
                    selectedIndex = prefs.marginMode.coerceIn(0, 2),
                    onSelect = { onUpdate(prefs.copy(marginMode = it)) }
                )
            }

            ToggleRow(
                title = "Editorial Serif Font",
                subtitle = "Book serif vs clean sans-serif",
                checked = prefs.useSerif,
                onCheckedChange = { onUpdate(prefs.copy(useSerif = it)) }
            )
            ToggleRow(
                title = "Justified Text",
                subtitle = "Align both left and right edges",
                checked = prefs.justified,
                onCheckedChange = { onUpdate(prefs.copy(justified = it)) }
            )
            ToggleRow(
                title = "Volume Keys Turn Pages",
                subtitle = "Use hardware volume buttons in Paged mode",
                checked = prefs.volumeKeysTurn,
                onCheckedChange = { onUpdate(prefs.copy(volumeKeysTurn = it)) }
            )
            ToggleRow(
                title = "Keep Screen On",
                subtitle = "Prevent sleep while reading",
                checked = prefs.keepScreenOn,
                onCheckedChange = { onUpdate(prefs.copy(keepScreenOn = it)) }
            )
            Spacer(Modifier.height(Space.sm))
        }
    }
}
