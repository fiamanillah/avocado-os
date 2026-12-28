package com.avocado.companion.ui.components

import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.PaddingValues
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.RowScope
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.padding
import androidx.compose.material3.HorizontalDivider
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import com.avocado.companion.ui.theme.EyebrowStyle
import com.avocado.companion.ui.theme.Folio

/** 4-pt spacing scale. Use these, never raw dp, for gaps & paddings. */
object Space {
    val xs = 4.dp
    val sm = 8.dp
    val md = 12.dp
    val lg = 16.dp
    val xl = 24.dp
    val xxl = 32.dp
    /** Horizontal screen gutter. */
    val gutter = 20.dp
    /** Bottom inset so content clears the floating nav bar. */
    val navClearance = 104.dp
}

/** Standard content padding for scrolling screens. */
val ScreenPadding = PaddingValues(start = Space.gutter, end = Space.gutter, top = Space.sm, bottom = Space.navClearance)

/** Mono, uppercase, tracked micro-label — the Folio "voice". */
@Composable
fun Eyebrow(text: String, modifier: Modifier = Modifier, color: Color = Folio.InkFaint) {
    Text(text.uppercase(), style = EyebrowStyle, color = color, modifier = modifier, maxLines = 1, overflow = TextOverflow.Ellipsis)
}

/** Large serif page title with optional eyebrow and trailing actions. */
@Composable
fun ScreenHeader(
    title: String,
    eyebrow: String? = null,
    modifier: Modifier = Modifier,
    trailing: @Composable RowScope.() -> Unit = {}
) {
    Row(
        modifier = modifier.fillMaxWidth().padding(start = Space.gutter, end = Space.gutter - Space.xs, top = Space.xl, bottom = Space.md),
        verticalAlignment = Alignment.Bottom
    ) {
        Column(Modifier.weight(1f), verticalArrangement = Arrangement.spacedBy(Space.xs)) {
            if (eyebrow != null) Eyebrow(eyebrow, color = Folio.Leaf)
            Text(title, style = MaterialTheme.typography.headlineMedium, color = Folio.Ink, maxLines = 1, overflow = TextOverflow.Ellipsis)
        }
        Row(horizontalArrangement = Arrangement.spacedBy(Space.xs), verticalAlignment = Alignment.CenterVertically, content = trailing)
    }
}

/** Section divider: eyebrow label, hairline, optional text action on the right. */
@Composable
fun SectionLabel(
    text: String,
    modifier: Modifier = Modifier,
    actionLabel: String? = null,
    onAction: (() -> Unit)? = null
) {
    Column(modifier.fillMaxWidth().padding(top = Space.lg, bottom = Space.sm)) {
        Row(verticalAlignment = Alignment.CenterVertically) {
            Eyebrow(text, Modifier.weight(1f), color = Folio.InkSoft)
            if (actionLabel != null && onAction != null) GhostLink(actionLabel, onAction)
        }
        HorizontalDivider(Modifier.padding(top = Space.sm), thickness = 1.dp, color = Folio.Rule)
    }
}
