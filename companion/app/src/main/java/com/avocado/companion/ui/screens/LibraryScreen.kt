package com.avocado.companion.ui.screens

import android.net.Uri
import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.result.contract.ActivityResultContracts
import androidx.compose.foundation.ExperimentalFoundationApi
import androidx.compose.foundation.border
import androidx.compose.foundation.combinedClickable
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.PaddingValues
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.grid.GridCells
import androidx.compose.foundation.lazy.grid.GridItemSpan
import androidx.compose.foundation.lazy.grid.LazyVerticalGrid
import androidx.compose.foundation.lazy.grid.items
import androidx.compose.foundation.lazy.items
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.automirrored.outlined.LibraryBooks
import androidx.compose.material.icons.automirrored.outlined.MenuBook
import androidx.compose.material.icons.automirrored.outlined.Sort
import androidx.compose.material.icons.automirrored.outlined.ViewList
import androidx.compose.material.icons.outlined.Add
import androidx.compose.material.icons.outlined.AutoAwesome
import androidx.compose.material.icons.outlined.CheckCircle
import androidx.compose.material.icons.outlined.Close
import androidx.compose.material.icons.outlined.CreateNewFolder
import androidx.compose.material.icons.outlined.DriveFileMove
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
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import com.avocado.companion.data.local.BookEntity
import com.avocado.companion.data.local.CategoryEntity
import com.avocado.companion.data.sync.DeviceStatus
import com.avocado.companion.ui.MainViewModel
import com.avocado.companion.ui.components.BookCover
import com.avocado.companion.ui.components.ButtonStyle
import com.avocado.companion.ui.components.CardTone
import com.avocado.companion.ui.components.CategoryPicker
import com.avocado.companion.ui.components.ChipRow
import com.avocado.companion.ui.components.EmptyState
import com.avocado.companion.ui.components.Eyebrow
import com.avocado.companion.ui.components.FolioButton
import com.avocado.companion.ui.components.FolioCard
import com.avocado.companion.ui.components.FolioDialog
import com.avocado.companion.ui.components.IconAction
import com.avocado.companion.ui.components.ProgressLine
import com.avocado.companion.ui.components.SearchField
import com.avocado.companion.ui.components.SmartDeleteCategoryDialog
import com.avocado.companion.ui.components.Space
import com.avocado.companion.ui.components.StatusPill
import com.avocado.companion.ui.components.Tag
import com.avocado.companion.ui.components.ToggleRow
import com.avocado.companion.ui.theme.Folio

private enum class LibrarySort(val label: String) {
    RECENT("Recent"),
    TITLE("Title"),
    PROGRESS("Progress"),
    AUTHOR("Author")
}

@OptIn(ExperimentalFoundationApi::class)
@Composable
fun LibraryScreen(
    vm: MainViewModel,
    books: List<BookEntity>,
    categories: List<CategoryEntity>,
    status: DeviceStatus,
    lastSyncTs: Long,
    metadataProgress: Pair<Int, Int>?,
    hasMoreDeviceBooks: Boolean,
    isLoadingMoreBooks: Boolean,
    onOpenBook: (BookEntity) -> Unit,
    onReadBook: (BookEntity) -> Unit,
    onOpenDeviceTab: () -> Unit
) {
    var search by remember { mutableStateOf("") }
    var searchExpanded by remember { mutableStateOf(false) }
    var selectedCategory by remember { mutableStateOf("All") }
    var gridView by remember { mutableStateOf(true) }
    var sort by remember { mutableStateOf(LibrarySort.RECENT) }
    var showSortMenu by remember { mutableStateOf(false) }
    var showActionsMenu by remember { mutableStateOf(false) }

    var showCategoriesDialog by remember { mutableStateOf(false) }
    var deleteCatTarget by remember { mutableStateOf<String?>(null) }
    var editingCatBooks by remember { mutableStateOf<String?>(null) }
    var quickAssignBook by remember { mutableStateOf<BookEntity?>(null) }
    var selectedPaths by remember { mutableStateOf<Set<String>>(emptySet()) }
    var showBatchAssignDialog by remember { mutableStateOf(false) }
    var visibleLimit by remember { mutableIntStateOf(18) }

    var pendingBookUri by remember { mutableStateOf<Uri?>(null) }
    var optOptimize by remember { mutableStateOf(true) }
    var optStripFonts by remember { mutableStateOf(false) }
    var optGrayscale by remember { mutableStateOf(true) }
    var optCategory by remember { mutableStateOf("Uncategorized") }

    val bookPicker = rememberLauncherForActivityResult(ActivityResultContracts.OpenDocument()) { uri ->
        if (uri != null) {
            optCategory = if (selectedCategory in listOf("All", "Reading")) "Uncategorized" else selectedCategory
            pendingBookUri = uri
        }
    }

    val userCategoryNames = remember(categories, books) {
        val fromStore = categories.map { it.name.trim() }.filter { it.isNotEmpty() }
        val fromBooks = books.map { it.category.trim() }.filter { it.isNotEmpty() }
        (listOf("Uncategorized") + fromStore + fromBooks).distinct().sorted()
    }

    val categoryCounts = remember(books) {
        val map = mutableMapOf<String, Int>()
        map["All"] = books.size
        map["Reading"] = books.count { !it.finished && it.progressPct > 0 }
        books.groupingBy { it.category.ifBlank { "Uncategorized" } }.eachCount().forEach { (k, v) -> map[k] = v }
        map
    }

    val chipList = remember(userCategoryNames) { listOf("All", "Reading") + userCategoryNames }

    val filtered = remember(books, selectedCategory, search, sort) {
        books.filter { b ->
            val catMatch = when (selectedCategory) {
                "All" -> true
                "Reading" -> !b.finished && b.progressPct > 0
                else -> b.category.equals(selectedCategory, ignoreCase = true)
            }
            val qMatch = search.isBlank() ||
                b.title.contains(search, true) ||
                b.author.contains(search, true) ||
                b.series.contains(search, true) ||
                b.category.contains(search, true)
            catMatch && qMatch
        }.let { list ->
            when (sort) {
                LibrarySort.RECENT -> list.sortedWith(compareByDescending<BookEntity> { it.updatedTs }.thenBy { it.title.lowercase() })
                LibrarySort.TITLE -> list.sortedBy { it.title.lowercase() }
                LibrarySort.PROGRESS -> list.sortedByDescending { it.progressPct }
                LibrarySort.AUTHOR -> list.sortedWith(compareBy<BookEntity> { it.author.lowercase() }.thenBy { it.title.lowercase() })
            }
        }
    }

    LaunchedEffect(search, selectedCategory) { visibleLimit = 18 }

    val displayed = remember(filtered, visibleLimit) { filtered.take(visibleLimit) }
    val hasMoreLocal = filtered.size > displayed.size
    val canLoadMore = hasMoreLocal || (hasMoreDeviceBooks && search.isBlank() && selectedCategory == "All")

    if (showCategoriesDialog) {
        CategoriesManagerDialog(
            categories = userCategoryNames,
            categoryCounts = categoryCounts,
            onCreate = { vm.createCategory(it) },
            onRename = { old, new ->
                vm.renameCategory(old, new)
                if (selectedCategory.equals(old, true)) selectedCategory = new
            },
            onEditBooks = { cat -> editingCatBooks = cat },
            onRequestDelete = { cat -> deleteCatTarget = cat },
            onSyncToReader = { vm.syncCategoriesNow() },
            onDismiss = { showCategoriesDialog = false }
        )
    }

    val catBooksTarget = editingCatBooks
    if (catBooksTarget != null) {
        CategoryBooksChecklistDialog(
            categoryName = catBooksTarget,
            allBooks = books,
            onSave = { members ->
                vm.setCategoryBooks(catBooksTarget, members)
                editingCatBooks = null
            },
            onDismiss = { editingCatBooks = null }
        )
    }

    val delCat = deleteCatTarget
    if (delCat != null) {
        SmartDeleteCategoryDialog(
            categoryName = delCat,
            bookCountInCategory = categoryCounts[delCat] ?: 0,
            otherCategories = userCategoryNames,
            onConfirmDelete = { dest, clearSync ->
                vm.deleteCategoryWithAction(delCat, dest, clearSync)
                if (selectedCategory.equals(delCat, true)) selectedCategory = "All"
                deleteCatTarget = null
            },
            onDismiss = { deleteCatTarget = null }
        )
    }

    val assignTarget = quickAssignBook
    if (assignTarget != null) {
        QuickAssignCategoryDialog(
            title = assignTarget.title,
            initialCategory = assignTarget.category,
            availableCategories = userCategoryNames,
            onCreateCategory = { vm.createCategory(it) },
            onAssign = { newCat ->
                vm.assignCategory(assignTarget.relPath, newCat, assignTarget.series, assignTarget.seriesIndex)
                quickAssignBook = null
            },
            onDismiss = { quickAssignBook = null }
        )
    }

    if (showBatchAssignDialog) {
        QuickAssignCategoryDialog(
            title = "Move ${selectedPaths.size} Selected Books",
            initialCategory = "Uncategorized",
            availableCategories = userCategoryNames,
            onCreateCategory = { vm.createCategory(it) },
            onAssign = { newCat ->
                vm.batchAssignCategory(selectedPaths.toList(), newCat)
                selectedPaths = emptySet()
                showBatchAssignDialog = false
            },
            onDismiss = { showBatchAssignDialog = false }
        )
    }

    val pUri = pendingBookUri
    if (pUri != null) {
        FolioDialog(
            title = if (status.connected) "Add & Sync Book" else "Import Book Offline",
            eyebrow = if (status.connected) "Optimize & Upload" else "Queued for Reader Sync",
            onDismiss = { pendingBookUri = null },
            confirmLabel = if (status.connected) "Send & Save" else "Import Offline",
            onConfirm = {
                pendingBookUri = null
                vm.sendBookWithOptimization(
                    uri = pUri,
                    category = optCategory,
                    optimizeEpub = optOptimize,
                    stripFonts = optStripFonts,
                    grayscale = optGrayscale
                )
            }
        ) {
            CategoryPicker(
                selected = optCategory,
                options = userCategoryNames,
                onSelect = { optCategory = it },
                onCreate = { vm.createCategory(it) }
            )
            ToggleRow(
                title = "Optimize EPUB for E-Ink",
                subtitle = "Resize images & strip bloated embedded fonts",
                checked = optOptimize,
                onCheckedChange = { optOptimize = it }
            )
            if (optOptimize) {
                ToggleRow(
                    title = "Convert covers & images to grayscale",
                    checked = optGrayscale,
                    onCheckedChange = { optGrayscale = it }
                )
                ToggleRow(
                    title = "Strip embedded fonts",
                    subtitle = "Use e-reader system fonts instead",
                    checked = optStripFonts,
                    onCheckedChange = { optStripFonts = it }
                )
            }
        }
    }

    Column(modifier = Modifier.fillMaxSize()) {
        // Redesigned streamlined Folio Library top bar
        Row(
            modifier = Modifier
                .fillMaxWidth()
                .padding(start = Space.gutter, end = Space.gutter - Space.xs, top = Space.md, bottom = Space.xs),
            verticalAlignment = Alignment.CenterVertically,
            horizontalArrangement = Arrangement.spacedBy(Space.sm)
        ) {
            Column(Modifier.weight(1f), verticalArrangement = Arrangement.spacedBy(2.dp)) {
                Text(
                    text = "Library",
                    style = MaterialTheme.typography.headlineMedium,
                    color = Folio.Ink,
                    maxLines = 1,
                    overflow = TextOverflow.Ellipsis
                )
                Row(
                    horizontalArrangement = Arrangement.spacedBy(Space.sm),
                    verticalAlignment = Alignment.CenterVertically
                ) {
                    Eyebrow(
                        text = if (lastSyncTs > 0) "${books.size} Volumes" else "${books.size} Local",
                        color = Folio.Leaf
                    )
                    StatusPill(
                        connected = status.connected,
                        label = if (status.connected) "Live" else "Offline",
                        onClick = onOpenDeviceTab
                    )
                }
            }
            Row(horizontalArrangement = Arrangement.spacedBy(2.dp), verticalAlignment = Alignment.CenterVertically) {
                IconAction(
                    icon = if (searchExpanded) Icons.Outlined.Close else Icons.Outlined.Search,
                    contentDescription = "Search library",
                    onClick = {
                        if (searchExpanded) {
                            search = ""
                            searchExpanded = false
                        } else {
                            searchExpanded = true
                        }
                    }
                )
                Box {
                    IconAction(
                        icon = Icons.Outlined.MoreVert,
                        contentDescription = "Library actions",
                        onClick = { showActionsMenu = true }
                    )
                    DropdownMenu(expanded = showActionsMenu, onDismissRequest = { showActionsMenu = false }, containerColor = Folio.PaperRaised) {
                        DropdownMenuItem(
                            text = { Text("Cross-Sync Reader") },
                            leadingIcon = { Icon(Icons.Outlined.Sync, null, Modifier.size(18.dp)) },
                            onClick = { showActionsMenu = false; vm.crossSyncAll() }
                        )
                        DropdownMenuItem(
                            text = { Text("Manage Categories") },
                            leadingIcon = { Icon(Icons.Outlined.CreateNewFolder, null, Modifier.size(18.dp)) },
                            onClick = { showActionsMenu = false; showCategoriesDialog = true }
                        )
                        DropdownMenuItem(
                            text = { Text("Enrich All Metadata") },
                            leadingIcon = { Icon(Icons.Outlined.AutoAwesome, null, Modifier.size(18.dp)) },
                            onClick = { showActionsMenu = false; vm.fetchAllBooksMetadata(onlyMissing = false) }
                        )
                        DropdownMenuItem(
                            text = { Text(if (gridView) "Switch to List View" else "Switch to Grid View") },
                            leadingIcon = {
                                Icon(if (gridView) Icons.AutoMirrored.Outlined.ViewList else Icons.Outlined.GridView, null, Modifier.size(18.dp))
                            },
                            onClick = { showActionsMenu = false; gridView = !gridView }
                        )
                    }
                }
                IconAction(
                    icon = Icons.Outlined.Add,
                    contentDescription = "Add or send book",
                    filled = true,
                    onClick = { bookPicker.launch(arrayOf("application/epub+zip", "text/plain", "*/*")) }
                )
            }
        }

        if (searchExpanded || search.isNotBlank()) {
            SearchField(
                value = search,
                onValueChange = { search = it },
                placeholder = "Search title, author, series…",
                modifier = Modifier.padding(horizontal = Space.gutter, vertical = Space.xs)
            )
        }

        Row(
            modifier = Modifier
                .fillMaxWidth()
                .padding(horizontal = Space.gutter, vertical = Space.xs),
            horizontalArrangement = Arrangement.SpaceBetween,
            verticalAlignment = Alignment.CenterVertically
        ) {
            Row(horizontalArrangement = Arrangement.spacedBy(Space.xs), verticalAlignment = Alignment.CenterVertically) {
                Box {
                    Surface(
                        onClick = { showSortMenu = true },
                        shape = RoundedCornerShape(50),
                        color = Folio.PaperSunken
                    ) {
                        Row(
                            Modifier.padding(horizontal = 12.dp, vertical = 6.dp),
                            horizontalArrangement = Arrangement.spacedBy(6.dp),
                            verticalAlignment = Alignment.CenterVertically
                        ) {
                            Icon(Icons.AutoMirrored.Outlined.Sort, null, Modifier.size(15.dp), tint = Folio.InkSoft)
                            Text(sort.label, style = MaterialTheme.typography.labelMedium, color = Folio.Ink)
                        }
                    }
                    DropdownMenu(expanded = showSortMenu, onDismissRequest = { showSortMenu = false }, containerColor = Folio.PaperRaised) {
                        LibrarySort.entries.forEach { s ->
                            DropdownMenuItem(
                                text = {
                                    Text(
                                        s.label,
                                        fontWeight = if (s == sort) FontWeight.Bold else FontWeight.Normal,
                                        color = if (s == sort) Folio.Leaf else Folio.Ink
                                    )
                                },
                                onClick = { sort = s; showSortMenu = false }
                            )
                        }
                    }
                }
                if (metadataProgress != null) {
                    Tag("${metadataProgress.first}/${metadataProgress.second} enriched", color = Folio.Leaf, bg = Folio.LeafWash)
                }
                val pendingUploads = books.count { it.pendingUploadToDevice || it.pendingProgressSync }
                if (pendingUploads > 0) {
                    Tag("$pendingUploads queued", color = Folio.Clay, bg = Folio.ClayWash)
                }
            }
            Row(horizontalArrangement = Arrangement.spacedBy(2.dp), verticalAlignment = Alignment.CenterVertically) {
                IconAction(
                    icon = if (gridView) Icons.AutoMirrored.Outlined.ViewList else Icons.Outlined.GridView,
                    contentDescription = if (gridView) "List view" else "Grid view",
                    onClick = { gridView = !gridView }
                )
                IconAction(
                    icon = Icons.Outlined.Sync,
                    contentDescription = "Cross-sync library",
                    onClick = { vm.crossSyncAll() }
                )
            }
        }

        ChipRow(
            items = chipList,
            selected = selectedCategory,
            counts = categoryCounts,
            onSelect = { selectedCategory = it },
            modifier = Modifier.padding(top = Space.xs)
        )

        if (selectedPaths.isNotEmpty()) {
            FolioCard(
                tone = CardTone.Ink,
                modifier = Modifier.fillMaxWidth().padding(horizontal = Space.gutter, vertical = Space.sm),
                contentPadding = PaddingValues(horizontal = Space.lg, vertical = Space.sm)
            ) {
                Row(
                    Modifier.fillMaxWidth(),
                    horizontalArrangement = Arrangement.SpaceBetween,
                    verticalAlignment = Alignment.CenterVertically
                ) {
                    Eyebrow("${selectedPaths.size} Selected", color = Folio.Lime)
                    Row(horizontalArrangement = Arrangement.spacedBy(Space.sm), verticalAlignment = Alignment.CenterVertically) {
                        FolioButton(
                            text = "Move",
                            icon = Icons.Outlined.DriveFileMove,
                            style = ButtonStyle.Accent,
                            compact = true,
                            onClick = { showBatchAssignDialog = true }
                        )
                        IconAction(
                            icon = Icons.Outlined.Close,
                            contentDescription = "Clear selection",
                            onClick = { selectedPaths = emptySet() }
                        )
                    }
                }
            }
        }

        if (displayed.isEmpty()) {
            Box(Modifier.fillMaxSize(), contentAlignment = Alignment.Center) {
                EmptyState(
                    icon = Icons.AutoMirrored.Outlined.LibraryBooks,
                    title = if (books.isEmpty()) "Your shelf is empty" else "No matching books",
                    body = if (books.isEmpty()) {
                        "Connect your Metalio E-Ink 4 Plus over Wi-Fi or USB OTG to sync your library, or upload a book directly."
                    } else {
                        "Try clearing your search or choosing All."
                    },
                    actionLabel = if (books.isEmpty()) "Connect Device" else null,
                    onAction = if (books.isEmpty()) onOpenDeviceTab else null
                )
            }
        } else if (gridView) {
            LazyVerticalGrid(
                columns = GridCells.Fixed(3),
                modifier = Modifier.fillMaxSize(),
                contentPadding = PaddingValues(start = Space.gutter, end = Space.gutter, top = Space.md, bottom = Space.navClearance),
                horizontalArrangement = Arrangement.spacedBy(Space.md),
                verticalArrangement = Arrangement.spacedBy(Space.lg)
            ) {
                items(displayed, key = { it.relPath }) { book ->
                    val isSelected = selectedPaths.contains(book.relPath)
                    BookGridItem(
                        book = book,
                        coverModel = vm.coverUrlForBook(book),
                        selected = isSelected,
                        onClick = {
                            if (selectedPaths.isNotEmpty()) {
                                selectedPaths = if (isSelected) selectedPaths - book.relPath else selectedPaths + book.relPath
                            } else {
                                onOpenBook(book)
                            }
                        },
                        onLongClick = {
                            selectedPaths = if (isSelected) selectedPaths - book.relPath else selectedPaths + book.relPath
                        }
                    )
                }
                if (canLoadMore) {
                    item(span = { GridItemSpan(3) }) {
                        PaginationFooter(
                            shown = displayed.size,
                            totalKnown = filtered.size,
                            isLoading = isLoadingMoreBooks,
                            onLoadMore = {
                                if (hasMoreLocal) visibleLimit += 18 else vm.loadMoreBooksFromDevice()
                            }
                        )
                    }
                }
            }
        } else {
            LazyColumn(
                modifier = Modifier.fillMaxSize(),
                contentPadding = PaddingValues(start = Space.gutter, end = Space.gutter, top = Space.md, bottom = Space.navClearance),
                verticalArrangement = Arrangement.spacedBy(Space.sm)
            ) {
                items(displayed, key = { it.relPath }) { book ->
                    val isSelected = selectedPaths.contains(book.relPath)
                    BookListItem(
                        book = book,
                        coverModel = vm.coverUrlForBook(book),
                        selected = isSelected,
                        onClick = {
                            if (selectedPaths.isNotEmpty()) {
                                selectedPaths = if (isSelected) selectedPaths - book.relPath else selectedPaths + book.relPath
                            } else {
                                onOpenBook(book)
                            }
                        },
                        onLongClick = {
                            selectedPaths = if (isSelected) selectedPaths - book.relPath else selectedPaths + book.relPath
                        },
                        onRead = { onReadBook(book) },
                        onQuickCategory = { quickAssignBook = book }
                    )
                }
                if (canLoadMore) {
                    item {
                        PaginationFooter(
                            shown = displayed.size,
                            totalKnown = filtered.size,
                            isLoading = isLoadingMoreBooks,
                            onLoadMore = {
                                if (hasMoreLocal) visibleLimit += 18 else vm.loadMoreBooksFromDevice()
                            }
                        )
                    }
                }
            }
        }
    }
}

@OptIn(ExperimentalFoundationApi::class)
@Composable
private fun BookGridItem(
    book: BookEntity,
    coverModel: Any?,
    selected: Boolean,
    onClick: () -> Unit,
    onLongClick: () -> Unit
) {
    Column(
        modifier = Modifier
            .fillMaxWidth()
            .then(
                if (selected) Modifier.border(2.dp, Folio.Leaf, RoundedCornerShape(10.dp)).padding(4.dp)
                else Modifier
            )
            .combinedClickable(onClick = onClick, onLongClick = onLongClick),
        verticalArrangement = Arrangement.spacedBy(6.dp)
    ) {
        Box {
            BookCover(
                model = coverModel,
                title = book.title,
                author = book.author,
                progress = if (book.progressPct > 0) book.progressPct / 100f else null,
                modifier = Modifier.fillMaxWidth()
            )
            if (selected) {
                Icon(
                    Icons.Outlined.CheckCircle,
                    contentDescription = "Selected",
                    tint = Folio.Lime,
                    modifier = Modifier.align(Alignment.TopEnd).padding(6.dp).size(20.dp)
                )
            }
        }
        Text(
            text = book.title,
            style = MaterialTheme.typography.titleSmall,
            color = Folio.Ink,
            maxLines = 2,
            overflow = TextOverflow.Ellipsis
        )
        Text(
            text = book.author.ifBlank { "Unknown" },
            style = MaterialTheme.typography.bodySmall,
            color = Folio.InkFaint,
            maxLines = 1,
            overflow = TextOverflow.Ellipsis
        )
    }
}

@OptIn(ExperimentalFoundationApi::class)
@Composable
private fun BookListItem(
    book: BookEntity,
    coverModel: Any?,
    selected: Boolean,
    onClick: () -> Unit,
    onLongClick: () -> Unit,
    onRead: () -> Unit,
    onQuickCategory: () -> Unit
) {
    FolioCard(
        tone = if (selected) CardTone.Accent else CardTone.Raised,
        modifier = Modifier
            .fillMaxWidth()
            .combinedClickable(onClick = onClick, onLongClick = onLongClick)
    ) {
        Row(
            modifier = Modifier.fillMaxWidth(),
            horizontalArrangement = Arrangement.spacedBy(Space.md),
            verticalAlignment = Alignment.CenterVertically
        ) {
            BookCover(
                model = coverModel,
                title = book.title,
                author = book.author,
                progress = if (book.progressPct > 0) book.progressPct / 100f else null,
                modifier = Modifier.width(52.dp)
            )
            Column(Modifier.weight(1f), verticalArrangement = Arrangement.spacedBy(4.dp)) {
                Text(
                    text = book.title,
                    style = MaterialTheme.typography.titleSmall,
                    color = Folio.Ink,
                    maxLines = 1,
                    overflow = TextOverflow.Ellipsis
                )
                Text(
                    text = "${book.author.ifBlank { "Unknown" }} · ${book.category.ifBlank { "Uncategorized" }}",
                    style = MaterialTheme.typography.bodySmall,
                    color = Folio.InkFaint,
                    maxLines = 1,
                    overflow = TextOverflow.Ellipsis
                )
                Row(
                    Modifier.fillMaxWidth(),
                    horizontalArrangement = Arrangement.spacedBy(Space.sm),
                    verticalAlignment = Alignment.CenterVertically
                ) {
                    ProgressLine(progress = (book.progressPct / 100f).coerceIn(0f, 1f), modifier = Modifier.weight(1f))
                    Eyebrow("${book.progressPct}%", color = Folio.Leaf)
                }
            }
            IconAction(Icons.AutoMirrored.Outlined.MenuBook, "Read book", tint = Folio.Leaf, onClick = onRead)
            IconAction(Icons.Outlined.DriveFileMove, "Assign category", onQuickCategory)
        }
    }
}

@Composable
private fun PaginationFooter(shown: Int, totalKnown: Int, isLoading: Boolean, onLoadMore: () -> Unit) {
    Column(
        modifier = Modifier.fillMaxWidth().padding(vertical = Space.md),
        horizontalAlignment = Alignment.CenterHorizontally,
        verticalArrangement = Arrangement.spacedBy(Space.sm)
    ) {
        Eyebrow("Showing $shown of $totalKnown", color = Folio.InkFaint)
        FolioButton(
            text = if (isLoading) "Loading…" else "Load More",
            style = ButtonStyle.Secondary,
            loading = isLoading,
            compact = true,
            onClick = onLoadMore
        )
    }
}
