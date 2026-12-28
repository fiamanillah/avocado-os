package com.avocado.companion.ui.screens.library

import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.automirrored.outlined.Sort
import androidx.compose.material.icons.automirrored.outlined.ViewList
import androidx.compose.material.icons.outlined.Add
import androidx.compose.material.icons.outlined.AutoAwesome
import androidx.compose.material.icons.outlined.Close
import androidx.compose.material.icons.outlined.CreateNewFolder
import androidx.compose.material.icons.outlined.Folder
import androidx.compose.material.icons.outlined.FolderOpen
import androidx.compose.material.icons.outlined.GridView
import androidx.compose.material.icons.outlined.MoreVert
import androidx.compose.material.icons.outlined.Search
import androidx.compose.material.icons.outlined.Sync
import androidx.compose.material3.DropdownMenu
import androidx.compose.material3.DropdownMenuItem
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
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import com.avocado.companion.data.sync.DeviceStatus
import com.avocado.companion.ui.components.Eyebrow
import com.avocado.companion.ui.components.IconAction
import com.avocado.companion.ui.components.SearchField
import com.avocado.companion.ui.components.Space
import com.avocado.companion.ui.components.StatusPill
import com.avocado.companion.ui.components.Tag
import com.avocado.companion.ui.theme.Folio

internal enum class LibrarySort(val label: String) {
    RECENT("Recent"),
    TITLE("Title"),
    PROGRESS("Progress"),
    AUTHOR("Author")
}

/**
 * Compact 2-line Library header:
 *  Line 1: Title + volume count + status pill on left, Search / Overflow / Add on right
 *  Line 2: Sort & Category dropdown pills on left, Grid/List + Cross-Sync on right
 */
@Composable
internal fun LibraryTopBar(
    booksCount: Int,
    lastSyncTs: Long,
    status: DeviceStatus,
    search: String,
    onSearchChange: (String) -> Unit,
    searchExpanded: Boolean,
    onToggleSearch: () -> Unit,
    sort: LibrarySort,
    onSelectSort: (LibrarySort) -> Unit,
    selectedCategory: String,
    categories: List<String>,
    categoryCounts: Map<String, Int>,
    onSelectCategory: (String) -> Unit,
    gridView: Boolean,
    onToggleGridView: () -> Unit,
    pendingUploads: Int,
    metadataProgress: Pair<Int, Int>?,
    localFolderLabel: String,
    onOpenDeviceTab: () -> Unit,
    onCrossSync: () -> Unit,
    onOpenCategoriesManager: () -> Unit,
    onEnrichAll: () -> Unit,
    onPickLocalFolder: () -> Unit,
    onScanLocalFolder: () -> Unit,
    onPickBookToAdd: () -> Unit
) {
    var showSortMenu by remember { mutableStateOf(false) }
    var showCategoryMenu by remember { mutableStateOf(false) }
    var showActionsMenu by remember { mutableStateOf(false) }

    // Line 1: Library + Count + Live pill | Search + Overflow + Add
    Row(
        modifier = Modifier
            .fillMaxWidth()
            .padding(start = Space.gutter, end = Space.gutter - Space.xs, top = Space.sm, bottom = 2.dp),
        verticalAlignment = Alignment.CenterVertically,
        horizontalArrangement = Arrangement.SpaceBetween
    ) {
        Row(
            modifier = Modifier.weight(1f),
            verticalAlignment = Alignment.CenterVertically,
            horizontalArrangement = Arrangement.spacedBy(Space.sm)
        ) {
            Text(
                text = "Library",
                style = MaterialTheme.typography.headlineSmall,
                color = Folio.Ink,
                maxLines = 1,
                overflow = TextOverflow.Ellipsis
            )
            Eyebrow(
                text = if (lastSyncTs > 0) "$booksCount vols" else "$booksCount local",
                color = Folio.Leaf
            )
            StatusPill(
                connected = status.connected,
                label = if (status.connected) "Live" else "Offline",
                onClick = onOpenDeviceTab
            )
        }
        Row(horizontalArrangement = Arrangement.spacedBy(2.dp), verticalAlignment = Alignment.CenterVertically) {
            IconAction(
                icon = if (searchExpanded) Icons.Outlined.Close else Icons.Outlined.Search,
                contentDescription = "Search library",
                onClick = onToggleSearch
            )
            Box {
                IconAction(
                    icon = Icons.Outlined.MoreVert,
                    contentDescription = "Library actions",
                    onClick = { showActionsMenu = true }
                )
                DropdownMenu(
                    expanded = showActionsMenu,
                    onDismissRequest = { showActionsMenu = false },
                    containerColor = Folio.PaperRaised
                ) {
                    DropdownMenuItem(
                        text = { Text("Manage Categories") },
                        leadingIcon = { Icon(Icons.Outlined.CreateNewFolder, null, Modifier.size(18.dp)) },
                        onClick = { showActionsMenu = false; onOpenCategoriesManager() }
                    )
                    DropdownMenuItem(
                        text = { Text("Enrich All Metadata") },
                        leadingIcon = { Icon(Icons.Outlined.AutoAwesome, null, Modifier.size(18.dp)) },
                        onClick = { showActionsMenu = false; onEnrichAll() }
                    )
                    DropdownMenuItem(
                        text = { Text(if (localFolderLabel.isBlank()) "Choose Library Folder" else "Folder ($localFolderLabel)") },
                        leadingIcon = { Icon(Icons.Outlined.FolderOpen, null, Modifier.size(18.dp)) },
                        onClick = { showActionsMenu = false; onPickLocalFolder() }
                    )
                    if (localFolderLabel.isNotBlank()) {
                        DropdownMenuItem(
                            text = { Text("Scan Local Folder") },
                            leadingIcon = { Icon(Icons.Outlined.Folder, null, Modifier.size(18.dp)) },
                            onClick = { showActionsMenu = false; onScanLocalFolder() }
                        )
                    }
                }
            }
            IconAction(
                icon = Icons.Outlined.Add,
                contentDescription = "Add or send book",
                filled = true,
                onClick = onPickBookToAdd
            )
        }
    }

    if (searchExpanded || search.isNotBlank()) {
        SearchField(
            value = search,
            onValueChange = onSearchChange,
            placeholder = "Search title, author, series…",
            modifier = Modifier.padding(horizontal = Space.gutter, vertical = Space.xs)
        )
    }

    // Line 2: Sort + Category dropdown on left | Status tags + View + Sync on right
    Row(
        modifier = Modifier
            .fillMaxWidth()
            .padding(start = Space.gutter, end = Space.gutter - Space.xs, top = 2.dp, bottom = Space.xs),
        horizontalArrangement = Arrangement.SpaceBetween,
        verticalAlignment = Alignment.CenterVertically
    ) {
        Row(
            modifier = Modifier.weight(1f),
            horizontalArrangement = Arrangement.spacedBy(Space.xs),
            verticalAlignment = Alignment.CenterVertically
        ) {
            Box {
                Surface(
                    onClick = { showSortMenu = true },
                    shape = RoundedCornerShape(50),
                    color = Folio.PaperSunken
                ) {
                    Row(
                        Modifier.padding(horizontal = 10.dp, vertical = 6.dp),
                        horizontalArrangement = Arrangement.spacedBy(5.dp),
                        verticalAlignment = Alignment.CenterVertically
                    ) {
                        Icon(Icons.AutoMirrored.Outlined.Sort, null, Modifier.size(14.dp), tint = Folio.InkSoft)
                        Text(sort.label, style = MaterialTheme.typography.labelMedium, color = Folio.Ink, maxLines = 1)
                    }
                }
                DropdownMenu(
                    expanded = showSortMenu,
                    onDismissRequest = { showSortMenu = false },
                    containerColor = Folio.PaperRaised
                ) {
                    LibrarySort.entries.forEach { s ->
                        DropdownMenuItem(
                            text = {
                                Text(
                                    s.label,
                                    fontWeight = if (s == sort) FontWeight.Bold else FontWeight.Normal,
                                    color = if (s == sort) Folio.Leaf else Folio.Ink
                                )
                            },
                            onClick = { onSelectSort(s); showSortMenu = false }
                        )
                    }
                }
            }

            Box {
                Surface(
                    onClick = { showCategoryMenu = true },
                    shape = RoundedCornerShape(50),
                    color = if (selectedCategory == "All") Folio.PaperSunken else Folio.LeafWash
                ) {
                    Row(
                        Modifier.padding(horizontal = 10.dp, vertical = 6.dp),
                        horizontalArrangement = Arrangement.spacedBy(5.dp),
                        verticalAlignment = Alignment.CenterVertically
                    ) {
                        Icon(
                            Icons.Outlined.Folder,
                            null,
                            Modifier.size(14.dp),
                            tint = if (selectedCategory == "All") Folio.InkSoft else Folio.Leaf
                        )
                        Text(
                            text = if (selectedCategory == "All") "Category" else selectedCategory,
                            style = MaterialTheme.typography.labelMedium,
                            color = if (selectedCategory == "All") Folio.Ink else Folio.Leaf,
                            maxLines = 1,
                            overflow = TextOverflow.Ellipsis
                        )
                    }
                }
                DropdownMenu(
                    expanded = showCategoryMenu,
                    onDismissRequest = { showCategoryMenu = false },
                    containerColor = Folio.PaperRaised
                ) {
                    categories.forEach { cat ->
                        val count = categoryCounts[cat] ?: 0
                        val active = cat.equals(selectedCategory, ignoreCase = true)
                        DropdownMenuItem(
                            text = {
                                Row(
                                    Modifier.fillMaxWidth(),
                                    horizontalArrangement = Arrangement.SpaceBetween,
                                    verticalAlignment = Alignment.CenterVertically
                                ) {
                                    Text(
                                        text = cat,
                                        fontWeight = if (active) FontWeight.Bold else FontWeight.Normal,
                                        color = if (active) Folio.Leaf else Folio.Ink
                                    )
                                    Text(
                                        text = "  $count",
                                        style = MaterialTheme.typography.labelSmall,
                                        color = Folio.InkFaint
                                    )
                                }
                            },
                            onClick = { onSelectCategory(cat); showCategoryMenu = false }
                        )
                    }
                }
            }

            if (metadataProgress != null) {
                Tag("${metadataProgress.first}/${metadataProgress.second}", color = Folio.Leaf, bg = Folio.LeafWash)
            } else if (pendingUploads > 0) {
                Tag("$pendingUploads", color = Folio.Clay, bg = Folio.ClayWash)
            }
        }

        Row(horizontalArrangement = Arrangement.spacedBy(2.dp), verticalAlignment = Alignment.CenterVertically) {
            IconAction(
                icon = if (gridView) Icons.AutoMirrored.Outlined.ViewList else Icons.Outlined.GridView,
                contentDescription = if (gridView) "List view" else "Grid view",
                onClick = onToggleGridView
            )
            IconAction(
                icon = Icons.Outlined.Sync,
                contentDescription = "Cross-sync library",
                onClick = onCrossSync
            )
        }
    }
}
