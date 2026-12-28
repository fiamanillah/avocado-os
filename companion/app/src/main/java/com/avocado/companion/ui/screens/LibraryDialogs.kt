package com.avocado.companion.ui.screens

import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.padding
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.outlined.Add
import androidx.compose.material.icons.outlined.Checklist
import androidx.compose.material.icons.outlined.DeleteOutline
import androidx.compose.material.icons.outlined.Edit
import androidx.compose.material.icons.outlined.Sync
import androidx.compose.material3.Checkbox
import androidx.compose.material3.CheckboxDefaults
import androidx.compose.material3.HorizontalDivider
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import com.avocado.companion.data.local.BookEntity
import com.avocado.companion.ui.components.ButtonStyle
import com.avocado.companion.ui.components.CardTone
import com.avocado.companion.ui.components.CategoryPicker
import com.avocado.companion.ui.components.Eyebrow
import com.avocado.companion.ui.components.FolioButton
import com.avocado.companion.ui.components.FolioCard
import com.avocado.companion.ui.components.FolioDialog
import com.avocado.companion.ui.components.FolioTextField
import com.avocado.companion.ui.components.IconAction
import com.avocado.companion.ui.components.SearchField
import com.avocado.companion.ui.components.Space
import com.avocado.companion.ui.theme.Folio

@Composable
internal fun CategoriesManagerDialog(
    categories: List<String>,
    categoryCounts: Map<String, Int>,
    onCreate: (String) -> Unit,
    onRename: (String, String) -> Unit,
    onEditBooks: (String) -> Unit,
    onRequestDelete: (String) -> Unit,
    onSyncToReader: () -> Unit,
    onDismiss: () -> Unit
) {
    var newName by remember { mutableStateOf("") }
    var renamingTarget by remember { mutableStateOf<String?>(null) }
    var renameText by remember { mutableStateOf("") }

    FolioDialog(
        title = "Categories",
        eyebrow = "Collections & Sync",
        onDismiss = onDismiss,
        dismissLabel = "Done"
    ) {
        Row(
            Modifier.fillMaxWidth(),
            horizontalArrangement = Arrangement.spacedBy(Space.sm),
            verticalAlignment = Alignment.Bottom
        ) {
            FolioTextField(
                value = newName,
                onValueChange = { newName = it },
                label = "New Category",
                placeholder = "e.g. Philosophy",
                modifier = Modifier.weight(1f)
            )
            FolioButton(
                text = "Add",
                icon = Icons.Outlined.Add,
                compact = true,
                enabled = newName.isNotBlank(),
                onClick = {
                    val clean = newName.trim()
                    if (clean.isNotEmpty()) {
                        onCreate(clean)
                        newName = ""
                    }
                }
            )
        }

        FolioButton(
            text = "Push Categories to E-Reader",
            icon = Icons.Outlined.Sync,
            style = ButtonStyle.Secondary,
            onClick = onSyncToReader,
            modifier = Modifier.fillMaxWidth(),
            compact = true
        )

        HorizontalDivider(color = Folio.Rule)

        val editable = categories.filterNot { it.equals("Uncategorized", true) }
        if (editable.isEmpty()) {
            Text(
                "No custom categories yet. Create one above.",
                style = MaterialTheme.typography.bodySmall,
                color = Folio.InkFaint
            )
        } else {
            editable.forEach { cat ->
                val count = categoryCounts[cat] ?: 0
                FolioCard(tone = CardTone.Sunken, modifier = Modifier.fillMaxWidth()) {
                    Row(
                        Modifier.fillMaxWidth(),
                        horizontalArrangement = Arrangement.SpaceBetween,
                        verticalAlignment = Alignment.CenterVertically
                    ) {
                        Column(Modifier.weight(1f)) {
                            Text(
                                cat,
                                style = MaterialTheme.typography.titleSmall,
                                color = Folio.Ink,
                                maxLines = 1,
                                overflow = TextOverflow.Ellipsis
                            )
                            Eyebrow("$count book${if (count == 1) "" else "s"}", color = Folio.Leaf)
                        }
                        Row(horizontalArrangement = Arrangement.spacedBy(Space.xs)) {
                            IconAction(Icons.Outlined.Checklist, "Assign books", { onEditBooks(cat) })
                            IconAction(
                                Icons.Outlined.Edit,
                                "Rename",
                                {
                                    renamingTarget = cat
                                    renameText = cat
                                }
                            )
                            IconAction(
                                Icons.Outlined.DeleteOutline,
                                "Delete",
                                tint = Folio.Clay,
                                onClick = { onRequestDelete(cat) }
                            )
                        }
                    }
                }
            }
        }
    }

    val rTarget = renamingTarget
    if (rTarget != null) {
        FolioDialog(
            title = "Rename Category",
            eyebrow = rTarget,
            onDismiss = { renamingTarget = null },
            confirmLabel = "Rename",
            confirmEnabled = renameText.isNotBlank(),
            onConfirm = {
                val clean = renameText.trim()
                if (clean.isNotEmpty() && clean != rTarget) onRename(rTarget, clean)
                renamingTarget = null
            }
        ) {
            FolioTextField(renameText, { renameText = it }, label = "New name")
        }
    }
}

@Composable
internal fun CategoryBooksChecklistDialog(
    categoryName: String,
    allBooks: List<BookEntity>,
    onSave: (Set<String>) -> Unit,
    onDismiss: () -> Unit
) {
    var search by remember { mutableStateOf("") }
    var selected by remember(categoryName, allBooks) {
        mutableStateOf(allBooks.filter { it.category.equals(categoryName, true) }.map { it.relPath }.toSet())
    }
    val filtered = remember(allBooks, search) {
        allBooks.filter {
            search.isBlank() || it.title.contains(search, true) || it.author.contains(search, true)
        }
    }

    FolioDialog(
        title = "Books in “$categoryName”",
        eyebrow = "${selected.size} Selected",
        onDismiss = onDismiss,
        confirmLabel = "Save",
        onConfirm = { onSave(selected) }
    ) {
        SearchField(search, { search = it }, placeholder = "Filter books…")
        filtered.take(60).forEach { b ->
            val checked = selected.contains(b.relPath)
            Row(
                modifier = Modifier.fillMaxWidth().padding(vertical = 2.dp),
                verticalAlignment = Alignment.CenterVertically
            ) {
                Checkbox(
                    checked = checked,
                    onCheckedChange = { isChecked ->
                        selected = if (isChecked) selected + b.relPath else selected - b.relPath
                    },
                    colors = CheckboxDefaults.colors(checkedColor = Folio.Ink, checkmarkColor = Folio.Lime)
                )
                Column(Modifier.weight(1f)) {
                    Text(
                        b.title,
                        style = MaterialTheme.typography.titleSmall,
                        color = Folio.Ink,
                        maxLines = 1,
                        overflow = TextOverflow.Ellipsis
                    )
                    Text(
                        "${b.author.ifBlank { "Unknown" }} · ${b.category.ifBlank { "Uncategorized" }}",
                        style = MaterialTheme.typography.bodySmall,
                        color = Folio.InkFaint,
                        maxLines = 1,
                        overflow = TextOverflow.Ellipsis
                    )
                }
            }
        }
    }
}

@Composable
internal fun QuickAssignCategoryDialog(
    title: String,
    initialCategory: String,
    availableCategories: List<String>,
    onCreateCategory: (String) -> Unit,
    onAssign: (String) -> Unit,
    onDismiss: () -> Unit
) {
    var chosen by remember { mutableStateOf(initialCategory.ifBlank { "Uncategorized" }) }
    FolioDialog(
        title = title,
        eyebrow = "Assign Category",
        onDismiss = onDismiss,
        confirmLabel = "Apply",
        onConfirm = { onAssign(chosen) }
    ) {
        CategoryPicker(
            selected = chosen,
            options = availableCategories,
            onSelect = { chosen = it },
            onCreate = onCreateCategory
        )
    }
}
