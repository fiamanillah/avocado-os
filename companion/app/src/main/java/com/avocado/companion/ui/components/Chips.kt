package com.avocado.companion.ui.components

import androidx.compose.foundation.BorderStroke
import androidx.compose.foundation.horizontalScroll
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.PaddingValues
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Surface
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.text.style.TextAlign
import androidx.compose.ui.unit.dp
import com.avocado.companion.ui.theme.EyebrowStyle
import com.avocado.companion.ui.theme.Folio

/** Single selectable pill. Selected = ink fill with optional count badge. */
@Composable
fun FolioChip(label: String, selected: Boolean, onClick: () -> Unit, modifier: Modifier = Modifier, count: Int? = null) {
    Surface(
        onClick = onClick,
        modifier = modifier.height(36.dp),
        shape = RoundedCornerShape(50),
        color = if (selected) Folio.Ink else Folio.PaperRaised,
        contentColor = if (selected) Folio.OnInk else Folio.Ink,
        border = if (selected) null else BorderStroke(1.dp, Folio.Rule)
    ) {
        Row(Modifier.padding(horizontal = 14.dp), verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(6.dp)) {
            Text(label, style = MaterialTheme.typography.labelLarge, maxLines = 1)
            if (count != null) {
                Text(count.toString(), style = EyebrowStyle, color = if (selected) Folio.Lime else Folio.InkFaint)
            }
        }
    }
}

/** Horizontally scrolling chip row, edge-to-edge with gutter padding. */
@Composable
fun ChipRow(
    items: List<String>,
    selected: String,
    onSelect: (String) -> Unit,
    modifier: Modifier = Modifier,
    counts: Map<String, Int> = emptyMap(),
    contentPadding: PaddingValues = PaddingValues(horizontal = Space.gutter)
) {
    Row(
        modifier.fillMaxWidth().horizontalScroll(rememberScrollState()).padding(contentPadding),
        horizontalArrangement = Arrangement.spacedBy(Space.sm)
    ) {
        items.forEach { FolioChip(it, it == selected, { onSelect(it) }, count = counts[it]) }
    }
}

/** Segmented control (2–4 options), sunken track with raised ink thumb. */
@Composable
fun SegmentedControl(options: List<String>, selectedIndex: Int, onSelect: (Int) -> Unit, modifier: Modifier = Modifier) {
    Surface(modifier = modifier.fillMaxWidth(), shape = RoundedCornerShape(50), color = Folio.PaperSunken) {
        Row(Modifier.padding(4.dp), horizontalArrangement = Arrangement.spacedBy(4.dp)) {
            options.forEachIndexed { i, opt ->
                val sel = i == selectedIndex
                Surface(
                    onClick = { onSelect(i) },
                    modifier = Modifier.weight(1f).height(38.dp),
                    shape = RoundedCornerShape(50),
                    color = if (sel) Folio.Ink else Folio.PaperSunken,
                    contentColor = if (sel) Folio.OnInk else Folio.InkSoft
                ) {
                    Row(verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.Center) {
                        Text(opt, style = MaterialTheme.typography.labelLarge, textAlign = TextAlign.Center, maxLines = 1)
                    }
                }
            }
        }
    }
}
