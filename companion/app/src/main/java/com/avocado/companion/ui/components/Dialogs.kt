package com.avocado.companion.ui.components

import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.ColumnScope
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Surface
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.unit.dp
import androidx.compose.ui.window.Dialog
import androidx.compose.ui.window.DialogProperties
import com.avocado.companion.ui.theme.Folio

/**
 * The one dialog shell. Serif title, scrollable body, right-aligned actions
 * (secondary left of primary). Pass [danger] to color the confirm button clay.
 */
@Composable
fun FolioDialog(
    title: String,
    onDismiss: () -> Unit,
    confirmLabel: String? = null,
    onConfirm: (() -> Unit)? = null,
    dismissLabel: String = "Cancel",
    danger: Boolean = false,
    confirmEnabled: Boolean = true,
    eyebrow: String? = null,
    content: @Composable ColumnScope.() -> Unit
) {
    Dialog(onDismissRequest = onDismiss, properties = DialogProperties(usePlatformDefaultWidth = false)) {
        Surface(
            modifier = Modifier.fillMaxWidth().padding(horizontal = Space.xl).heightIn(max = 640.dp),
            shape = MaterialTheme.shapes.large,
            color = Folio.PaperRaised
        ) {
            Column(Modifier.padding(Space.xl), verticalArrangement = Arrangement.spacedBy(Space.lg)) {
                Column(verticalArrangement = Arrangement.spacedBy(Space.xs)) {
                    if (eyebrow != null) Eyebrow(eyebrow, color = if (danger) Folio.Clay else Folio.Leaf)
                    Text(title, style = MaterialTheme.typography.headlineSmall, color = Folio.Ink)
                }
                Column(
                    Modifier.weight(1f, fill = false).verticalScroll(rememberScrollState()),
                    verticalArrangement = Arrangement.spacedBy(Space.md),
                    content = content
                )
                Row(Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.spacedBy(Space.sm, Alignment.End)) {
                    FolioButton(dismissLabel, onDismiss, style = ButtonStyle.Ghost, compact = true)
                    if (confirmLabel != null && onConfirm != null) {
                        FolioButton(confirmLabel, onConfirm, style = if (danger) ButtonStyle.Danger else ButtonStyle.Primary, enabled = confirmEnabled, compact = true)
                    }
                }
            }
        }
    }
}
