package com.avocado.companion.ui.components

import androidx.compose.foundation.BorderStroke
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.ColumnScope
import androidx.compose.foundation.layout.PaddingValues
import androidx.compose.foundation.layout.padding
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Surface
import androidx.compose.runtime.Composable
import androidx.compose.ui.Modifier
import androidx.compose.ui.unit.dp
import com.avocado.companion.ui.theme.Folio

enum class CardTone { Raised, Sunken, Ink, Accent }

/**
 * The single card primitive. Flat (no elevation), 1dp hairline, 14dp radius.
 * [CardTone.Ink] is the dark "hero" surface — use at most once per screen.
 */
@Composable
fun FolioCard(
    modifier: Modifier = Modifier,
    tone: CardTone = CardTone.Raised,
    onClick: (() -> Unit)? = null,
    contentPadding: PaddingValues = PaddingValues(Space.lg),
    spacing: androidx.compose.ui.unit.Dp = Space.md,
    content: @Composable ColumnScope.() -> Unit
) {
    val (bg, border) = when (tone) {
        CardTone.Raised -> Folio.PaperRaised to BorderStroke(1.dp, Folio.Rule)
        CardTone.Sunken -> Folio.PaperSunken to null
        CardTone.Ink -> Folio.Ink to null
        CardTone.Accent -> Folio.LeafWash to BorderStroke(1.dp, Folio.Leaf.copy(alpha = 0.25f))
    }
    val fg = if (tone == CardTone.Ink) Folio.OnInk else Folio.Ink
    val body: @Composable () -> Unit = {
        Column(Modifier.padding(contentPadding), verticalArrangement = Arrangement.spacedBy(spacing), content = content)
    }
    if (onClick != null) {
        Surface(onClick = onClick, modifier = modifier, shape = MaterialTheme.shapes.medium, color = bg, contentColor = fg, border = border, content = body)
    } else {
        Surface(modifier = modifier, shape = MaterialTheme.shapes.medium, color = bg, contentColor = fg, border = border, content = body)
    }
}
