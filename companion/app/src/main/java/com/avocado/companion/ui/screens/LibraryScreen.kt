package com.avocado.companion.ui.screens

import android.net.Uri
import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.result.contract.ActivityResultContracts
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.PaddingValues
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.grid.GridCells
import androidx.compose.foundation.lazy.grid.GridItemSpan
import androidx.compose.foundation.lazy.grid.LazyVerticalGrid
import androidx.compose.foundation.lazy.grid.items
import androidx.compose.foundation.lazy.items
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.automirrored.outlined.DriveFileMove
import androidx.compose.material.icons.automirrored.outlined.LibraryBooks
import androidx.compose.material.icons.outlined.Close
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.collectAsState
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import com.avocado.companion.data.local.BookEntity
import com.avocado.companion.data.local.CategoryEntity
import com.avocado.companion.data.sync.DeviceStatus
import com.avocado.companion.ui.MainViewModel
import com.avocado.companion.ui.components.ButtonStyle
import com.avocado.companion.ui.components.CardTone
import com.avocado.companion.ui.components.CategoryPicker
import com.avocado.companion.ui.components.EmptyState
import com.avocado.companion.ui.components.Eyebrow
import com.avocado.companion.ui.components.FolioButton
import com.avocado.companion.ui.components.FolioCard
import com.avocado.companion.ui.components.FolioDialog
import com.avocado.companion.ui.components.IconAction
import com.avocado.companion.ui.components.SmartDeleteCategoryDialog
import com.avocado.companion.ui.components.Space
import com.avocado.companion.ui.components.ToggleRow
import com.avocado.companion.ui.screens.library.BookGridItem
import com.avocado.companion.ui.screens.library.BookListItem
import com.avocado.companion.ui.screens.library.LibrarySort
import com.avocado.companion.ui.screens.library.LibraryTopBar
import com.avocado.companion.ui.screens.library.PaginationFooter
import com.avocado.companion.ui.theme.Folio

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

    val localFolderLabel by vm.localFolderLabel.collectAsState()

    val bookPicker = rememberLauncherForActivityResult(ActivityResultContracts.OpenDocument()) { uri ->
        if (uri != null) {
            optCategory = if (selectedCategory in listOf("All", "Reading")) "Uncategorized" else selectedCategory
            pendingBookUri = uri
        }
    }
    val localFolderPicker = rememberLauncherForActivityResult(ActivityResultContracts.OpenDocumentTree()) { uri ->
        if (uri != null) vm.setLocalLibraryFolder(uri)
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
    val pendingUploads = books.count { it.pendingUploadToDevice || it.pendingProgressSync }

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

    editingCatBooks?.let { catBooksTarget ->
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

    deleteCatTarget?.let { delCat ->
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

    quickAssignBook?.let { assignTarget ->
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

    pendingBookUri?.let { pUri ->
        FolioDialog(
            title = if (status.connected) "Add & Sync Book" else "Import Book Offline",
            eyebrow = if (status.connected) "Optimize & Upload" else "Queued for Reader Sync",
            onDismiss = { pendingBookUri = null },
            confirmLabel = if (status.connected) "Send & Save" else "Import Offline",
            onConfirm = {
                pendingBookUri = null
                vm.sendBookWithOptimization(pUri, optCategory, optOptimize, optStripFonts, optGrayscale)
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
        LibraryTopBar(
            booksCount = books.size,
            lastSyncTs = lastSyncTs,
            status = status,
            search = search,
            onSearchChange = { search = it },
            searchExpanded = searchExpanded,
            onToggleSearch = {
                if (searchExpanded) {
                    search = ""
                    searchExpanded = false
                } else {
                    searchExpanded = true
                }
            },
            sort = sort,
            onSelectSort = { sort = it },
            selectedCategory = selectedCategory,
            categories = chipList,
            categoryCounts = categoryCounts,
            onSelectCategory = { selectedCategory = it },
            gridView = gridView,
            onToggleGridView = { gridView = !gridView },
            pendingUploads = pendingUploads,
            metadataProgress = metadataProgress,
            localFolderLabel = localFolderLabel,
            onOpenDeviceTab = onOpenDeviceTab,
            onCrossSync = { vm.crossSyncAll() },
            onOpenCategoriesManager = { showCategoriesDialog = true },
            onEnrichAll = { vm.fetchAllBooksMetadata(onlyMissing = false) },
            onPickLocalFolder = { localFolderPicker.launch(null) },
            onScanLocalFolder = { vm.scanLocalLibraryFolder(syncIfConnected = true) },
            onPickBookToAdd = { bookPicker.launch(arrayOf("application/epub+zip", "text/plain", "*/*")) }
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
                            icon = Icons.AutoMirrored.Outlined.DriveFileMove,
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
                        "Connect your Metalio E-Ink 4 Plus over Wi-Fi or USB OTG to sync your library, or pick your phone library folder."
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
