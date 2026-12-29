package com.avocado.companion.ui.screens.reader

import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.verticalScroll
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.automirrored.outlined.FormatAlignLeft
import androidx.compose.material.icons.outlined.Brightness6
import androidx.compose.material.icons.outlined.FormatAlignJustify
import androidx.compose.material.icons.outlined.NightsStay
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
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.dp
import com.avocado.companion.data.local.ReaderPrefs
import com.avocado.companion.ui.components.Eyebrow
import com.avocado.companion.ui.components.SegmentedControl
import com.avocado.companion.ui.components.Space
import com.avocado.companion.ui.components.ToggleRow
import com.avocado.companion.ui.theme.Folio
import kotlin.math.roundToInt

/**
 * Play Books-style docked Display Options sheet: updates typography, theme, night light warmth,
 * spacing, and page mode live on the reading surface above it without clutter.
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
                .padding(horizontal = Space.gutter, vertical = Space.xs),
            verticalArrangement = Arrangement.spacedBy(Space.sm)
        ) {
            Text("Display Options", style = MaterialTheme.typography.titleMedium, color = Folio.Ink)

            // 1. Theme Swatches (Paper / Sepia / Ink / Night)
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

            // 2. Brightness & Night Light Warmth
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

            Row(
                modifier = Modifier.fillMaxWidth(),
                verticalAlignment = Alignment.CenterVertically,
                horizontalArrangement = Arrangement.spacedBy(Space.sm)
            ) {
                Icon(Icons.Outlined.NightsStay, null, tint = Folio.InkSoft, modifier = Modifier.size(18.dp))
                Slider(
                    value = prefs.warmTint.coerceIn(0f, 0.45f),
                    onValueChange = { onUpdate(prefs.copy(warmTint = it.coerceIn(0f, 0.45f))) },
                    valueRange = 0f..0.45f,
                    modifier = Modifier.weight(1f),
                    colors = SliderDefaults.colors(thumbColor = HighlightInk.AMBER.tint, activeTrackColor = HighlightInk.AMBER.tint)
                )
                Text(
                    if (prefs.warmTint < 0.02f) "Warm Off" else "${((prefs.warmTint / 0.45f) * 100).roundToInt()}%",
                    style = MaterialTheme.typography.labelSmall,
                    color = Folio.InkSoft
                )
            }

            // 3. Font Family + Size Stepper + Alignment
            Column(verticalArrangement = Arrangement.spacedBy(6.dp)) {
                Eyebrow("Typeface", color = Folio.InkSoft)
                val fontIdx = ReaderFontChoice.entries.indexOfFirst { it.name == prefs.fontId }.coerceAtLeast(0)
                SegmentedControl(
                    options = ReaderFontChoice.entries.map { it.label },
                    selectedIndex = fontIdx,
                    onSelect = { idx ->
                        val choice = ReaderFontChoice.entries[idx]
                        onUpdate(prefs.copy(fontId = choice.name, useSerif = choice == ReaderFontChoice.SERIF))
                    }
                )
            }

            Row(
                modifier = Modifier.fillMaxWidth(),
                verticalAlignment = Alignment.CenterVertically,
                horizontalArrangement = Arrangement.spacedBy(Space.sm)
            ) {
                Eyebrow("${prefs.fontSizeSp.toInt()}pt", color = Folio.InkSoft, modifier = Modifier.weight(1f))
                Surface(
                    onClick = { onUpdate(prefs.copy(fontSizeSp = (prefs.fontSizeSp - 1.5f).coerceAtLeast(13f))) },
                    shape = RoundedCornerShape(10.dp),
                    color = Folio.PaperSunken
                ) {
                    Text("A−", modifier = Modifier.padding(horizontal = 16.dp, vertical = 8.dp), fontWeight = FontWeight.SemiBold)
                }
                Surface(
                    onClick = { onUpdate(prefs.copy(fontSizeSp = (prefs.fontSizeSp + 1.5f).coerceAtMost(28f))) },
                    shape = RoundedCornerShape(10.dp),
                    color = Folio.PaperSunken
                ) {
                    Text("A+", modifier = Modifier.padding(horizontal = 16.dp, vertical = 8.dp), fontWeight = FontWeight.SemiBold)
                }
                Surface(
                    onClick = { onUpdate(prefs.copy(justified = !prefs.justified)) },
                    shape = RoundedCornerShape(10.dp),
                    color = if (prefs.justified) Folio.LeafWash else Folio.PaperSunken
                ) {
                    Icon(
                        imageVector = if (prefs.justified) Icons.Outlined.FormatAlignJustify else Icons.AutoMirrored.Outlined.FormatAlignLeft,
                        contentDescription = if (prefs.justified) "Justified alignment" else "Left alignment",
                        tint = if (prefs.justified) Folio.Leaf else Folio.Ink,
                        modifier = Modifier.padding(horizontal = 12.dp, vertical = 8.dp).size(18.dp)
                    )
                }
            }

            // 4. Spacing, Margins, and Mode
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
                Eyebrow("Page Margins", color = Folio.InkSoft)
                SegmentedControl(
                    options = listOf("Compact", "Balanced", "Wide"),
                    selectedIndex = prefs.marginMode.coerceIn(0, 2),
                    onSelect = { onUpdate(prefs.copy(marginMode = it)) }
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

            ToggleRow(
                title = "Running Chapter Header",
                subtitle = "Show stationary title & time remaining",
                checked = prefs.showRunningHeader && prefs.showTimeLeft,
                onCheckedChange = { onUpdate(prefs.copy(showRunningHeader = it, showTimeLeft = it)) }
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
