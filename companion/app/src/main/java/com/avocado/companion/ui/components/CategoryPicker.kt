package com.avocado.companion.ui.components

import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.padding
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.outlined.Add
import androidx.compose.material.icons.outlined.KeyboardArrowDown
import androidx.compose.material3.Checkbox
import androidx.compose.material3.CheckboxDefaults
import androidx.compose.material3.DropdownMenu
import androidx.compose.material3.DropdownMenuItem
import androidx.compose.material3.HorizontalDivider
import androidx.compose.material3.Icon
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Surface
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.dp
import com.avocado.companion.ui.theme.Folio

/** Dropdown picker styled like [FolioTextField]; optional "create new" entry. */
@Composable
fun CategoryPicker(
    selected: String,
    options: List<String>,
    onSelect: (String) -> Unit,
    modifier: Modifier = Modifier,
    label: String = "Category",
    onCreate: ((String) -> Unit)? = null
) {
    var expanded by remember { mutableStateOf(false) }
    var creating by remember { mutableStateOf(false) }
    var newName by remember { mutableStateOf("") }
    val all = remember(options, selected) {
        (listOf("Uncategorized") + options + listOfNotNull(selected.takeIf { it.isNotBlank() }))
            .map { it.trim() }.filter { it.isNotEmpty() }.distinct()
            .sortedWith(compareBy<String> { it != "Uncategorized" }.thenBy { it.lowercase() })
    }
    Column(modifier.fillMaxWidth(), verticalArrangement = Arrangement.spacedBy(6.dp)) {
        Eyebrow(label, color = Folio.InkSoft)
        Box {
            Surface(onClick = { expanded = true }, shape = MaterialTheme.shapes.small, color = Folio.PaperSunken, modifier = Modifier.fillMaxWidth()) {
                Row(Modifier.heightIn(min = 48.dp).padding(horizontal = 14.dp), verticalAlignment = Alignment.CenterVertically) {
                    Text(selected.ifBlank { "Uncategorized" }, style = MaterialTheme.typography.bodyLarge, color = Folio.Ink, modifier = Modifier.weight(1f))
                    Icon(Icons.Outlined.KeyboardArrowDown, "Choose", tint = Folio.InkSoft)
                }
            }
            DropdownMenu(expanded = expanded, onDismissRequest = { expanded = false }, containerColor = Folio.PaperRaised) {
                all.forEach { c ->
                    val sel = c.equals(selected, true)
                    DropdownMenuItem(
                        text = { Text(c, fontWeight = if (sel) FontWeight.Bold else FontWeight.Normal, color = if (sel) Folio.Leaf else Folio.Ink) },
                        onClick = { onSelect(c); expanded = false }
                    )
                }
                if (onCreate != null) {
                    HorizontalDivider(color = Folio.Rule)
                    DropdownMenuItem(
                        leadingIcon = { Icon(Icons.Outlined.Add, null, tint = Folio.Leaf) },
                        text = { Text("New category…", color = Folio.Leaf, fontWeight = FontWeight.SemiBold) },
                        onClick = { expanded = false; creating = true }
                    )
                }
            }
        }
    }
    if (creating && onCreate != null) {
        FolioDialog(
            title = "New category",
            onDismiss = { creating = false; newName = "" },
            confirmLabel = "Create",
            confirmEnabled = newName.isNotBlank(),
            onConfirm = {
                val clean = newName.trim()
                if (clean.isNotEmpty()) { onCreate(clean); onSelect(clean) }
                newName = ""; creating = false
            }
        ) {
            FolioTextField(newName, { newName = it }, label = "Name", placeholder = "e.g. History, Dune")
        }
    }
}

/** Delete-category dialog: reassign books and optionally reset their sync state. */
@Composable
fun SmartDeleteCategoryDialog(
    categoryName: String,
    bookCountInCategory: Int,
    otherCategories: List<String>,
    onConfirmDelete: (moveToCategory: String, clearSyncToo: Boolean) -> Unit,
    onDismiss: () -> Unit
) {
    val targets = remember(otherCategories) { otherCategories.filterNot { it.equals(categoryName, true) } }
    var moveTarget by remember(targets) { mutableStateOf(targets.firstOrNull() ?: "Uncategorized") }
    var clearSync by remember { mutableStateOf(false) }
    FolioDialog(
        title = "Delete “$categoryName”?",
        eyebrow = "Category",
        danger = true,
        onDismiss = onDismiss,
        confirmLabel = "Delete",
        onConfirm = { onConfirmDelete(moveTarget, clearSync) }
    ) {
        if (bookCountInCategory > 0) {
            Text("$bookCountInCategory book${if (bookCountInCategory == 1) "" else "s"} will move to another category.", style = MaterialTheme.typography.bodyMedium, color = Folio.InkSoft)
            CategoryPicker(moveTarget, targets, { moveTarget = it }, label = "Move books to")
            Row(verticalAlignment = Alignment.CenterVertically) {
                Checkbox(clearSync, { clearSync = it }, colors = CheckboxDefaults.colors(checkedColor = Folio.Ink, checkmarkColor = Folio.Lime))
                Text("Also reset their reading progress & sync records", style = MaterialTheme.typography.bodySmall, color = Folio.InkSoft)
            }
        } else {
            Text("No books use this category. It will be removed.", style = MaterialTheme.typography.bodyMedium, color = Folio.InkSoft)
        }
    }
}
