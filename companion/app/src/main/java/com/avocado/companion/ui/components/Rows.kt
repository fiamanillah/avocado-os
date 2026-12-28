package com.avocado.companion.ui.components

import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.automirrored.outlined.KeyboardArrowRight
import androidx.compose.material3.Icon
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Surface
import androidx.compose.material3.Switch
import androidx.compose.material3.SwitchDefaults
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.vector.ImageVector
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import com.avocado.companion.ui.theme.Folio

/** Leading glyph in a soft square, used by list rows. */
@Composable
fun RowGlyph(icon: ImageVector, tint: Color = Folio.Ink, bg: Color = Folio.PaperSunken) {
    Surface(shape = RoundedCornerShape(10.dp), color = bg, modifier = Modifier.size(36.dp)) {
        Icon(icon, null, Modifier.padding(8.dp), tint = tint)
    }
}

/** Generic settings/list row: glyph · title/subtitle · trailing. 56dp min height. */
@Composable
fun ListRow(
    title: String,
    modifier: Modifier = Modifier,
    subtitle: String? = null,
    icon: ImageVector? = null,
    onClick: (() -> Unit)? = null,
    titleColor: Color = Folio.Ink,
    trailing: @Composable (() -> Unit)? = null
) {
    val content: @Composable () -> Unit = {
        Row(
            Modifier.fillMaxWidth().heightIn(min = 56.dp).padding(vertical = Space.sm),
            verticalAlignment = Alignment.CenterVertically,
            horizontalArrangement = Arrangement.spacedBy(Space.md)
        ) {
            if (icon != null) RowGlyph(icon, tint = titleColor)
            Column(Modifier.weight(1f), verticalArrangement = Arrangement.spacedBy(2.dp)) {
                Text(title, style = MaterialTheme.typography.titleSmall, color = titleColor, maxLines = 1, overflow = TextOverflow.Ellipsis)
                if (!subtitle.isNullOrBlank()) {
                    Text(subtitle, style = MaterialTheme.typography.bodySmall, color = Folio.InkFaint, maxLines = 2, overflow = TextOverflow.Ellipsis)
                }
            }
            when {
                trailing != null -> trailing()
                onClick != null -> Icon(Icons.AutoMirrored.Outlined.KeyboardArrowRight, null, tint = Folio.InkFaint)
            }
        }
    }
    if (onClick != null) {
        Surface(onClick = onClick, modifier = modifier, color = Color.Transparent, shape = MaterialTheme.shapes.small, content = content)
    } else {
        Surface(modifier = modifier, color = Color.Transparent, content = content)
    }
}

/** Row with a Folio-styled switch. Entire row is the touch target. */
@Composable
fun ToggleRow(
    title: String,
    checked: Boolean,
    onCheckedChange: (Boolean) -> Unit,
    modifier: Modifier = Modifier,
    subtitle: String? = null,
    icon: ImageVector? = null,
    enabled: Boolean = true
) {
    ListRow(
        title = title,
        subtitle = subtitle,
        icon = icon,
        modifier = modifier,
        onClick = if (enabled) ({ onCheckedChange(!checked) }) else null,
        trailing = {
            Switch(
                checked = checked,
                onCheckedChange = onCheckedChange,
                enabled = enabled,
                colors = SwitchDefaults.colors(
                    checkedThumbColor = Folio.Lime,
                    checkedTrackColor = Folio.Ink,
                    checkedBorderColor = Folio.Ink,
                    uncheckedThumbColor = Folio.PaperRaised,
                    uncheckedTrackColor = Folio.PaperSunken,
                    uncheckedBorderColor = Folio.Rule
                )
            )
        }
    )
}

/** Key/value pair stacked (eyebrow over value). For metadata grids. */
@Composable
fun MetaItem(label: String, value: String, modifier: Modifier = Modifier) {
    Column(modifier, verticalArrangement = Arrangement.spacedBy(3.dp)) {
        Eyebrow(label)
        Text(value.ifBlank { "—" }, style = MaterialTheme.typography.bodyMedium, color = Folio.Ink, maxLines = 2, overflow = TextOverflow.Ellipsis)
    }
}
