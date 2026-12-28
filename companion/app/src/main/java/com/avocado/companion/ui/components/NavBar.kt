package com.avocado.companion.ui.components

import androidx.compose.animation.AnimatedVisibility
import androidx.compose.animation.animateColorAsState
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.navigationBarsPadding
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material3.Icon
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Surface
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.vector.ImageVector
import androidx.compose.ui.unit.dp
import com.avocado.companion.ui.theme.Folio

data class NavTab(val label: String, val icon: ImageVector)

/**
 * Floating ink capsule navigation — the app's signature element.
 * Selected tab expands into a lime pill showing its label; others are icon-only.
 */
@Composable
fun FolioNavBar(tabs: List<NavTab>, selected: Int, onSelect: (Int) -> Unit, modifier: Modifier = Modifier) {
    Surface(
        modifier = modifier.navigationBarsPadding().padding(horizontal = Space.gutter, vertical = Space.md).fillMaxWidth().height(64.dp),
        shape = RoundedCornerShape(50),
        color = Folio.Ink,
        shadowElevation = 12.dp
    ) {
        Row(Modifier.padding(8.dp), horizontalArrangement = Arrangement.SpaceBetween, verticalAlignment = Alignment.CenterVertically) {
            tabs.forEachIndexed { i, tab ->
                val sel = i == selected
                val bg by animateColorAsState(if (sel) Folio.Lime else Color.Transparent, label = "navBg")
                Surface(
                    onClick = { onSelect(i) },
                    shape = RoundedCornerShape(50),
                    color = bg,
                    contentColor = if (sel) Folio.Ink else Folio.OnInkFaint,
                    modifier = Modifier.height(48.dp).then(if (sel) Modifier.weight(1.6f) else Modifier.weight(1f))
                ) {
                    Row(horizontalArrangement = Arrangement.Center, verticalAlignment = Alignment.CenterVertically) {
                        Icon(tab.icon, tab.label, Modifier.size(22.dp))
                        AnimatedVisibility(sel) {
                            Text(tab.label, style = MaterialTheme.typography.labelLarge, modifier = Modifier.padding(start = 8.dp), maxLines = 1)
                        }
                    }
                }
            }
        }
    }
}
