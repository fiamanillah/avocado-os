package com.avocado.companion.ui.components

import androidx.compose.foundation.BorderStroke
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.PaddingValues
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.defaultMinSize
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material3.CircularProgressIndicator
import androidx.compose.material3.Icon
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Surface
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.vector.ImageVector
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import com.avocado.companion.ui.theme.Folio

enum class ButtonStyle { Primary, Secondary, Ghost, Danger, Accent }

/**
 * Pill button. 48dp tall (touch target). Primary = ink fill; Accent = lime on ink for the one
 * "hero" action per screen; Secondary = hairline; Ghost = text only; Danger = clay outline.
 */
@Composable
fun FolioButton(
    text: String,
    onClick: () -> Unit,
    modifier: Modifier = Modifier,
    style: ButtonStyle = ButtonStyle.Primary,
    icon: ImageVector? = null,
    enabled: Boolean = true,
    loading: Boolean = false,
    compact: Boolean = false
) {
    val (bg, fg, border) = when (style) {
        ButtonStyle.Primary -> Triple(Folio.Ink, Folio.OnInk, null)
        ButtonStyle.Accent -> Triple(Folio.Lime, Folio.Ink, null)
        ButtonStyle.Secondary -> Triple(Folio.PaperRaised, Folio.Ink, BorderStroke(1.dp, Folio.Rule))
        ButtonStyle.Ghost -> Triple(Color.Transparent, Folio.Ink, null)
        ButtonStyle.Danger -> Triple(Folio.ClayWash, Folio.Clay, null)
    }
    val active = enabled && !loading
    Surface(
        onClick = onClick,
        enabled = active,
        modifier = modifier.defaultMinSize(minHeight = if (compact) 38.dp else 48.dp),
        shape = RoundedCornerShape(50),
        color = if (active) bg else bg.copy(alpha = 0.45f),
        contentColor = if (active) fg else fg.copy(alpha = 0.5f),
        border = border
    ) {
        Row(
            Modifier.padding(PaddingValues(horizontal = if (compact) 14.dp else 20.dp, vertical = if (compact) 8.dp else 12.dp)),
            horizontalArrangement = Arrangement.spacedBy(Space.sm, Alignment.CenterHorizontally),
            verticalAlignment = Alignment.CenterVertically
        ) {
            if (loading) {
                CircularProgressIndicator(Modifier.size(16.dp), strokeWidth = 2.dp, color = fg)
            } else if (icon != null) {
                Icon(icon, null, Modifier.size(18.dp))
            }
            Text(text, style = MaterialTheme.typography.labelLarge, maxLines = 1, overflow = TextOverflow.Ellipsis)
        }
    }
}

/** 40dp round hairline icon button for headers & rows. */
@Composable
fun IconAction(
    icon: ImageVector,
    contentDescription: String,
    onClick: () -> Unit,
    modifier: Modifier = Modifier,
    filled: Boolean = false,
    tint: Color = if (filled) Folio.OnInk else Folio.Ink,
    enabled: Boolean = true
) {
    Surface(
        onClick = onClick,
        enabled = enabled,
        modifier = modifier.size(40.dp),
        shape = CircleShape,
        color = if (filled) Folio.Ink else Folio.PaperRaised,
        border = if (filled) null else BorderStroke(1.dp, Folio.Rule)
    ) {
        Icon(icon, contentDescription, Modifier.padding(10.dp), tint = if (enabled) tint else tint.copy(alpha = 0.4f))
    }
}

/** Inline text link in accent color (for "See all", "Edit", etc.). */
@Composable
fun GhostLink(text: String, onClick: () -> Unit, modifier: Modifier = Modifier, color: Color = Folio.Leaf) {
    Surface(onClick = onClick, modifier = modifier, color = Color.Transparent, shape = RoundedCornerShape(6.dp)) {
        Text(text, style = MaterialTheme.typography.labelLarge, color = color, modifier = Modifier.padding(horizontal = 6.dp, vertical = 4.dp))
    }
}
