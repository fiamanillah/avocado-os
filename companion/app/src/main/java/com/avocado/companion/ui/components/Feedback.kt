package com.avocado.companion.ui.components

import androidx.compose.foundation.background
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material3.Icon
import androidx.compose.material3.LinearProgressIndicator
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Surface
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.StrokeCap
import androidx.compose.ui.graphics.vector.ImageVector
import androidx.compose.ui.text.style.TextAlign
import androidx.compose.ui.unit.dp
import com.avocado.companion.ui.theme.Folio
import com.avocado.companion.ui.theme.MetricStyle

/** Thin rounded progress bar. Null progress = indeterminate. */
@Composable
fun ProgressLine(progress: Float?, modifier: Modifier = Modifier, onInk: Boolean = false) {
    val track = if (onInk) Folio.OnInk.copy(alpha = 0.15f) else Folio.PaperSunken
    val bar = if (onInk) Folio.Lime else Folio.Leaf
    if (progress == null) {
        LinearProgressIndicator(modifier.fillMaxWidth().height(4.dp).clip(CircleShape), color = bar, trackColor = track, strokeCap = StrokeCap.Round)
    } else {
        LinearProgressIndicator(
            progress = { progress.coerceIn(0f, 1f) },
            modifier = modifier.fillMaxWidth().height(4.dp).clip(CircleShape),
            color = bar, trackColor = track, strokeCap = StrokeCap.Round, gapSize = 0.dp, drawStopIndicator = {}
        )
    }
}

/** Live/offline status pill with a dot. */
@Composable
fun StatusPill(connected: Boolean, label: String, modifier: Modifier = Modifier, onClick: (() -> Unit)? = null) {
    val body: @Composable () -> Unit = {
        Row(Modifier.padding(horizontal = 12.dp, vertical = 7.dp), verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(8.dp)) {
            Box(Modifier.size(8.dp).clip(CircleShape).background(if (connected) Folio.Leaf else Folio.InkFaint))
            Text(label, style = MaterialTheme.typography.labelMedium, color = Folio.Ink, maxLines = 1)
        }
    }
    val bg = if (connected) Folio.LeafWash else Folio.PaperSunken
    if (onClick != null) Surface(onClick = onClick, modifier = modifier, shape = RoundedCornerShape(50), color = bg, content = body)
    else Surface(modifier = modifier, shape = RoundedCornerShape(50), color = bg, content = body)
}

/** Big serif number with mono label. */
@Composable
fun StatTile(label: String, value: String, modifier: Modifier = Modifier, unit: String? = null, onInk: Boolean = false) {
    Column(modifier, verticalArrangement = Arrangement.spacedBy(4.dp)) {
        Eyebrow(label, color = if (onInk) Folio.OnInkFaint else Folio.InkFaint)
        Row(verticalAlignment = Alignment.Bottom, horizontalArrangement = Arrangement.spacedBy(4.dp)) {
            Text(value, style = MetricStyle, color = if (onInk) Folio.OnInk else Folio.Ink, maxLines = 1)
            if (unit != null) Text(unit, style = MaterialTheme.typography.bodySmall, color = if (onInk) Folio.OnInkFaint else Folio.InkFaint, modifier = Modifier.padding(bottom = 3.dp))
        }
    }
}

/** Centered empty/placeholder state with optional action. */
@Composable
fun EmptyState(
    icon: ImageVector,
    title: String,
    body: String,
    modifier: Modifier = Modifier,
    actionLabel: String? = null,
    onAction: (() -> Unit)? = null
) {
    Column(
        modifier.fillMaxWidth().padding(horizontal = Space.xl, vertical = Space.xxl),
        horizontalAlignment = Alignment.CenterHorizontally,
        verticalArrangement = Arrangement.spacedBy(Space.md)
    ) {
        Surface(shape = CircleShape, color = Folio.PaperSunken, modifier = Modifier.size(64.dp)) {
            Icon(icon, null, Modifier.padding(18.dp), tint = Folio.InkSoft)
        }
        Text(title, style = MaterialTheme.typography.titleLarge, color = Folio.Ink, textAlign = TextAlign.Center)
        Text(body, style = MaterialTheme.typography.bodyMedium, color = Folio.InkFaint, textAlign = TextAlign.Center)
        if (actionLabel != null && onAction != null) {
            FolioButton(actionLabel, onAction, Modifier.padding(top = Space.sm))
        }
    }
}

/** Inline notice banner (info/warn). */
@Composable
fun Notice(text: String, modifier: Modifier = Modifier, warning: Boolean = false, icon: ImageVector? = null) {
    Surface(modifier.fillMaxWidth(), shape = MaterialTheme.shapes.small, color = if (warning) Folio.ClayWash else Folio.LeafWash) {
        Row(Modifier.padding(horizontal = 14.dp, vertical = 12.dp), horizontalArrangement = Arrangement.spacedBy(10.dp), verticalAlignment = Alignment.CenterVertically) {
            if (icon != null) Icon(icon, null, Modifier.size(18.dp), tint = if (warning) Folio.Clay else Folio.Leaf)
            Text(text, style = MaterialTheme.typography.bodySmall, color = if (warning) Folio.Clay else Folio.Ink)
        }
    }
}

/** Small rounded tag (e.g. "EPUB", "Finished"). */
@Composable
fun Tag(text: String, modifier: Modifier = Modifier, color: Color = Folio.InkSoft, bg: Color = Folio.PaperSunken) {
    Surface(modifier, shape = RoundedCornerShape(6.dp), color = bg) {
        Eyebrow(text, Modifier.padding(horizontal = 7.dp, vertical = 3.dp), color = color)
    }
}
