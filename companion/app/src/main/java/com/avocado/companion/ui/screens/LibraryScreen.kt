package com.avocado.companion.ui.screens

import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.result.contract.ActivityResultContracts
import androidx.compose.foundation.BorderStroke
import androidx.compose.foundation.ExperimentalFoundationApi
import androidx.compose.foundation.background
import androidx.compose.foundation.clickable
import androidx.compose.foundation.combinedClickable
import androidx.compose.foundation.layout.*
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.LazyRow
import androidx.compose.foundation.lazy.grid.GridCells
import androidx.compose.foundation.lazy.grid.GridItemSpan
import androidx.compose.foundation.lazy.grid.LazyVerticalGrid
import androidx.compose.foundation.lazy.grid.items
import androidx.compose.foundation.lazy.grid.rememberLazyGridState
import androidx.compose.foundation.lazy.items
import androidx.compose.foundation.lazy.rememberLazyListState
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.automirrored.outlined.DriveFileMove
import androidx.compose.material.icons.automirrored.outlined.Label
import androidx.compose.material.icons.automirrored.outlined.MenuBook
import androidx.compose.material.icons.automirrored.outlined.PlaylistAddCheck
import androidx.compose.material.icons.automirrored.outlined.Sort
import androidx.compose.material.icons.automirrored.outlined.ViewList
import androidx.compose.material.icons.outlined.*
import androidx.compose.material3.*
import androidx.compose.runtime.*
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.graphics.Brush
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.layout.ContentScale
import androidx.compose.ui.text.font.FontFamily
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import coil.compose.AsyncImage
import com.avocado.companion.data.local.BookEntity
import com.avocado.companion.data.local.CategoryEntity
import com.avocado.companion.data.sync.DeviceStatus
import com.avocado.companion.ui.BookSort
import com.avocado.companion.ui.MainViewModel
import com.avocado.companion.ui.theme.*
import kotlinx.coroutines.flow.distinctUntilChanged
import java.io.File

@OptIn(ExperimentalFoundationApi::class)
@Composable
fun LibraryScreen(
    vm: MainViewModel,
    books: List<BookEntity>,
    categories: List<CategoryEntity>,
    status: DeviceStatus,
    lastSyncTs: Long = 0L,
    metadataProgress: Pair<Int, Int>? = null,
    hasMoreDeviceBooks: Boolean = false,
    isLoadingMoreBooks: Boolean = false,
    onOpenBook: (BookEntity) -> Unit,
    onOpenDeviceTab: () -> Unit = {}
) {
    var selectedCategory by remember { mutableStateOf("All") }
    var search by remember { mutableStateOf("") }
    var sort by remember { mutableStateOf(BookSort.RECENT) }
    var gridView by remember { mutableStateOf(true) }
    var visibleLimit by remember { mutableIntStateOf(18) }

    // Accessible Categories Manager & Book-Membership Checklist
    var showCategoriesHub by remember { mutableStateOf(false) }
    var manageBooksForCategory by remember { mutableStateOf<String?>(null) }
    var showQuickAddCategory by remember { mutableStateOf(false) }
    var smartDeleteCategory by remember { mutableStateOf<String?>(null) }

    // Quick Send Book Dialog
    var showImportDialog by remember { mutableStateOf(false) }
    var importCategory by remember { mutableStateOf("Uncategorized") }
    var optimizeOnImport by remember { mutableStateOf(true) }

    // Single-book quick assign + Multi-select batch organize
    var quickAssignBook by remember { mutableStateOf<BookEntity?>(null) }
    var organizeMode by remember { mutableStateOf(false) }
    var selectedPaths by remember { mutableStateOf<Set<String>>(emptySet()) }
    var showBatchAssignDialog by remember { mutableStateOf(false) }

    val epubPicker = rememberLauncherForActivityResult(ActivityResultContracts.OpenDocument()) { uri ->
        if (uri != null) {
            vm.sendBookWithOptimization(
                uri = uri,
                category = importCategory,
                optimizeEpub = optimizeOnImport,
                stripFonts = false,
                grayscale = true
            )
        }
    }

    val userCategoryNames = remember(books, categories) {
        val fromBooks = books.map { it.category.ifBlank { "Uncategorized" } }
        val fromStore = categories.map { it.name }
        (listOf("Uncategorized") + fromStore + fromBooks).distinct().sorted()
    }

    val categoryCounts = remember(books) {
        books.groupingBy { it.category.ifBlank { "Uncategorized" } }.eachCount()
    }

    val chipList = remember(userCategoryNames) {
        listOf("All", "Reading") + userCategoryNames
    }

    val cachedCoversCount = remember(books) {
        books.count { it.localCoverPath.isNotBlank() && File(it.localCoverPath).exists() }
    }

    val filtered = remember(books, selectedCategory, search, sort) {
        books.filter { b ->
            val catMatch = when (selectedCategory) {
                "All" -> true
                "Reading" -> !b.finished && b.progressPct > 0
                else -> b.category.equals(selectedCategory, ignoreCase = true)
            }
            val q = search.trim()
            val searchMatch = q.isEmpty() ||
                b.title.contains(q, true) ||
                b.author.contains(q, true) ||
                b.category.contains(q, true) ||
                b.series.contains(q, true) ||
                b.genresCsv.contains(q, true) ||
                b.isbn.contains(q, true)
            catMatch && searchMatch
        }.let { list ->
            when (sort) {
                BookSort.RECENT -> list.sortedByDescending { it.updatedTs }
                BookSort.TITLE -> list.sortedBy { it.title.lowercase() }
                BookSort.PROGRESS -> list.sortedByDescending { it.progressPct }
                BookSort.AUTHOR -> list.sortedBy { it.author.lowercase() }
            }
        }
    }

    LaunchedEffect(selectedCategory, search, sort) { visibleLimit = 18 }

    val pagedBooks = remember(filtered, visibleLimit) { filtered.take(visibleLimit) }
    val hasMoreLocal = visibleLimit < filtered.size
    val gridState = rememberLazyGridState()
    val listState = rememberLazyListState()

    LaunchedEffect(gridState, hasMoreLocal, hasMoreDeviceBooks, isLoadingMoreBooks) {
        snapshotFlow {
            val info = gridState.layoutInfo
            val lastVisible = info.visibleItemsInfo.lastOrNull()?.index ?: 0
            lastVisible to info.totalItemsCount
        }.distinctUntilChanged().collect { (lastVisible, total) ->
            if (total > 0 && lastVisible >= total - 4) {
                if (hasMoreLocal) visibleLimit += 18
                else if (hasMoreDeviceBooks && !isLoadingMoreBooks) vm.loadMoreBooksFromDevice()
            }
        }
    }

    LaunchedEffect(listState, hasMoreLocal, hasMoreDeviceBooks, isLoadingMoreBooks) {
        snapshotFlow {
            val info = listState.layoutInfo
            val lastVisible = info.visibleItemsInfo.lastOrNull()?.index ?: 0
            lastVisible to info.totalItemsCount
        }.distinctUntilChanged().collect { (lastVisible, total) ->
            if (total > 0 && lastVisible >= total - 4) {
                if (hasMoreLocal) visibleLimit += 18
                else if (hasMoreDeviceBooks && !isLoadingMoreBooks) vm.loadMoreBooksFromDevice()
            }
        }
    }

    // --- Dialogs ---
    if (showCategoriesHub) {
        CategoriesManagerDialog(
            categories = userCategoryNames,
            categoryCounts = categoryCounts,
            onCreate = { vm.createCategory(it) },
            onRename = { old, new ->
                vm.renameCategory(old, new)
                if (selectedCategory.equals(old, true)) selectedCategory = new
            },
            onManageBooks = { cat ->
                showCategoriesHub = false
                manageBooksForCategory = cat
            },
            onRequestDelete = { cat ->
                showCategoriesHub = false
                smartDeleteCategory = cat
            },
            onSyncToReader = { vm.syncCategoriesNow() },
            onDismiss = { showCategoriesHub = false }
        )
    }

    val editingCatBooks = manageBooksForCategory
    if (editingCatBooks != null) {
        CategoryBooksChecklistDialog(
            categoryName = editingCatBooks,
            allBooks = books,
            onSaveMembers = { members ->
                vm.setCategoryBooks(editingCatBooks, members)
                manageBooksForCategory = null
            },
            onDismiss = { manageBooksForCategory = null }
        )
    }

    if (showQuickAddCategory) {
        var newName by remember { mutableStateOf("") }
        AlertDialog(
            onDismissRequest = { showQuickAddCategory = false },
            icon = { Icon(Icons.Outlined.CreateNewFolder, contentDescription = null, tint = AvocadoSage) },
            title = { Text("New Category") },
            text = {
                OutlinedTextField(
                    value = newName,
                    onValueChange = { newName = it },
                    label = { Text("Category or Series Name") },
                    placeholder = { Text("e.g. Dune, Sci-Fi, Philosophy") },
                    singleLine = true,
                    modifier = Modifier.fillMaxWidth()
                )
            },
            confirmButton = {
                Button(
                    onClick = {
                        val c = newName.trim()
                        if (c.isNotBlank()) {
                            vm.createCategory(c)
                            selectedCategory = c
                            showQuickAddCategory = false
                        }
                    },
                    enabled = newName.isNotBlank(),
                    colors = ButtonDefaults.buttonColors(containerColor = InkBlack)
                ) { Text("Create") }
            },
            dismissButton = { TextButton(onClick = { showQuickAddCategory = false }) { Text("Cancel") } }
        )
    }

    val delCat = smartDeleteCategory
    if (delCat != null) {
        val countInCat = books.count { it.category.equals(delCat, ignoreCase = true) }
        SmartDeleteCategoryDialog(
            categoryName = delCat,
            bookCountInCategory = countInCat,
            otherCategories = userCategoryNames,
            onConfirmDelete = { dest, clearSync ->
                vm.deleteCategoryWithAction(delCat, dest, clearSync)
                if (selectedCategory.equals(delCat, true)) selectedCategory = "All"
                smartDeleteCategory = null
            },
            onDismiss = { smartDeleteCategory = null }
        )
    }

    val assignTarget = quickAssignBook
    if (assignTarget != null) {
        QuickAssignCategoryDialog(
            title = "Category · ${assignTarget.title}",
            initialCategory = assignTarget.category.ifBlank { "Uncategorized" },
            availableCategories = userCategoryNames,
            onCreateCategory = { vm.createCategory(it) },
            onConfirm = { newCat ->
                vm.assignCategory(assignTarget.relPath, newCat, assignTarget.series, assignTarget.seriesIndex)
                quickAssignBook = null
            },
            onDismiss = { quickAssignBook = null }
        )
    }

    if (showBatchAssignDialog) {
        QuickAssignCategoryDialog(
            title = "Assign ${selectedPaths.size} Selected Books",
            initialCategory = "Uncategorized",
            availableCategories = userCategoryNames,
            onCreateCategory = { vm.createCategory(it) },
            onConfirm = { newCat ->
                vm.batchAssignCategory(selectedPaths.toList(), newCat)
                selectedPaths = emptySet()
                organizeMode = false
                showBatchAssignDialog = false
            },
            onDismiss = { showBatchAssignDialog = false }
        )
    }

    if (showImportDialog) {
        AlertDialog(
            onDismissRequest = { showImportDialog = false },
            icon = { Icon(Icons.Outlined.UploadFile, contentDescription = null, tint = AvocadoSage) },
            title = { Text("Send Book to E-Reader") },
            text = {
                Column(verticalArrangement = Arrangement.spacedBy(12.dp)) {
                    CategoryDropdownSelector(
                        selectedCategory = importCategory,
                        availableCategories = userCategoryNames,
                        onSelectCategory = { importCategory = it },
                        onCreateCategory = { vm.createCategory(it) },
                        label = "Destination Category"
                    )
                    Surface(shape = RoundedCornerShape(10.dp), color = SurfaceWarm) {
                        Row(
                            verticalAlignment = Alignment.CenterVertically,
                            modifier = Modifier.fillMaxWidth().padding(horizontal = 10.dp, vertical = 6.dp)
                        ) {
                            Checkbox(checked = optimizeOnImport, onCheckedChange = { optimizeOnImport = it })
                            Column {
                                Text("Optimize EPUB for E-Ink", style = MaterialTheme.typography.labelMedium)
                                Text("Grayscale & downscale embedded covers/images", style = MaterialTheme.typography.labelSmall, color = MutedGray)
                            }
                        }
                    }
                }
            },
            confirmButton = {
                Button(
                    onClick = {
                        showImportDialog = false
                        epubPicker.launch(arrayOf("application/epub+zip", "text/plain", "application/octet-stream"))
                    },
                    colors = ButtonDefaults.buttonColors(containerColor = InkBlack)
                ) { Text("Choose Book") }
            },
            dismissButton = { TextButton(onClick = { showImportDialog = false }) { Text("Cancel") } }
        )
    }

    // --- Main Library UI ---
    Box(modifier = Modifier.fillMaxSize()) {
        Column(modifier = Modifier.fillMaxSize().padding(horizontal = 14.dp, vertical = 8.dp)) {
            // Avocado Brand Shelf Header
            Surface(shape = RoundedCornerShape(18.dp), modifier = Modifier.fillMaxWidth()) {
                Box(
                    modifier = Modifier
                        .background(Brush.horizontalGradient(listOf(ObsidianHud, AvocadoRindDark)))
                        .padding(horizontal = 14.dp, vertical = 12.dp)
                ) {
                    Column(verticalArrangement = Arrangement.spacedBy(10.dp)) {
                        Row(
                            modifier = Modifier.fillMaxWidth(),
                            verticalAlignment = Alignment.CenterVertically,
                            horizontalArrangement = Arrangement.SpaceBetween
                        ) {
                            Row(
                                verticalAlignment = Alignment.CenterVertically,
                                horizontalArrangement = Arrangement.spacedBy(10.dp),
                                modifier = Modifier.weight(1f)
                            ) {
                                AvocadoLogoBadge(sizeDp = 38)
                                Column {
                                    Text(
                                        "Avocado Library",
                                        style = MaterialTheme.typography.titleMedium.copy(fontFamily = FontFamily.Serif),
                                        color = Color.White
                                    )
                                    val cacheText = if (status.connected) {
                                        "${books.size} books · $cachedCoversCount covers cached"
                                    } else if (lastSyncTs > 0L) {
                                        "Offline cache · ${books.size} books · $cachedCoversCount covers"
                                    } else {
                                        "${books.size} local books"
                                    }
                                    Text(
                                        cacheText,
                                        style = MonoMetricStyle,
                                        color = CyberGlow,
                                        maxLines = 1,
                                        overflow = TextOverflow.Ellipsis
                                    )
                                }
                            }
                            Surface(
                                onClick = onOpenDeviceTab,
                                shape = RoundedCornerShape(999.dp),
                                color = if (status.connected) CyberGlow.copy(alpha = 0.2f) else Color.White.copy(alpha = 0.1f),
                                border = BorderStroke(
                                    1.dp,
                                    if (status.connected) CyberGlow else Color.White.copy(alpha = 0.24f)
                                )
                            ) {
                                Row(
                                    modifier = Modifier.padding(horizontal = 9.dp, vertical = 5.dp),
                                    verticalAlignment = Alignment.CenterVertically,
                                    horizontalArrangement = Arrangement.spacedBy(5.dp)
                                ) {
                                    Box(
                                        modifier = Modifier
                                            .size(7.dp)
                                            .clip(CircleShape)
                                            .background(if (status.connected) CyberGlow else Color(0xFFD97706))
                                    )
                                    Text(
                                        if (status.connected) "LIVE" else "CACHED",
                                        style = MonoMetricStyle.copy(fontSize = 10.sp),
                                        color = Color.White
                                    )
                                }
                            }
                        }

                        // Compact Action Strip
                        Row(
                            modifier = Modifier.fillMaxWidth(),
                            horizontalArrangement = Arrangement.spacedBy(8.dp)
                        ) {
                            HeaderPillButton(
                                icon = Icons.Outlined.Category,
                                label = "Categories (${userCategoryNames.size})",
                                highlight = true,
                                modifier = Modifier.weight(1.25f),
                                onClick = { showCategoriesHub = true }
                            )
                            HeaderPillButton(
                                icon = Icons.Outlined.AutoAwesome,
                                label = if (metadataProgress != null) "${metadataProgress.first}/${metadataProgress.second}" else "Sync Meta",
                                highlight = false,
                                modifier = Modifier.weight(1f),
                                onClick = { vm.fetchAllBooksMetadata(onlyMissing = false) }
                            )
                            HeaderPillButton(
                                icon = if (organizeMode) Icons.Outlined.Close else Icons.Outlined.Checklist,
                                label = if (organizeMode) "Done" else "Select",
                                highlight = organizeMode,
                                modifier = Modifier.weight(0.85f),
                                onClick = {
                                    organizeMode = !organizeMode
                                    selectedPaths = emptySet()
                                }
                            )
                            Surface(
                                onClick = { showImportDialog = true },
                                shape = RoundedCornerShape(10.dp),
                                color = CyberGlow
                            ) {
                                Icon(
                                    Icons.Outlined.Add,
                                    contentDescription = "Send Book",
                                    tint = InkBlack,
                                    modifier = Modifier.padding(horizontal = 10.dp, vertical = 7.dp).size(18.dp)
                                )
                            }
                        }
                    }
                }
            }

            Spacer(Modifier.height(10.dp))

            // Compact Search + Sort + View Toggle
            Row(
                modifier = Modifier.fillMaxWidth(),
                verticalAlignment = Alignment.CenterVertically,
                horizontalArrangement = Arrangement.spacedBy(6.dp)
            ) {
                CompactSearchBar(
                    value = search,
                    onValueChange = { search = it },
                    placeholder = "Search title, author, ISBN, category...",
                    modifier = Modifier.weight(1f)
                )
                var sortExpanded by remember { mutableStateOf(false) }
                Box {
                    Surface(
                        onClick = { sortExpanded = true },
                        shape = RoundedCornerShape(11.dp),
                        color = CardWhite,
                        border = BorderStroke(1.dp, BorderGray),
                        modifier = Modifier.height(42.dp)
                    ) {
                        Box(modifier = Modifier.padding(horizontal = 10.dp), contentAlignment = Alignment.Center) {
                            Icon(Icons.AutoMirrored.Outlined.Sort, contentDescription = "Sort", tint = InkBlack, modifier = Modifier.size(18.dp))
                        }
                    }
                    DropdownMenu(expanded = sortExpanded, onDismissRequest = { sortExpanded = false }) {
                        BookSort.entries.forEach { s ->
                            DropdownMenuItem(
                                text = {
                                    Text(
                                        when (s) {
                                            BookSort.RECENT -> "Recently Read"
                                            BookSort.TITLE -> "Title A–Z"
                                            BookSort.PROGRESS -> "Progress %"
                                            BookSort.AUTHOR -> "Author A–Z"
                                        }
                                    )
                                },
                                onClick = { sort = s; sortExpanded = false }
                            )
                        }
                    }
                }
                Surface(
                    onClick = { gridView = !gridView },
                    shape = RoundedCornerShape(11.dp),
                    color = CardWhite,
                    border = BorderStroke(1.dp, BorderGray),
                    modifier = Modifier.height(42.dp)
                ) {
                    Box(modifier = Modifier.padding(horizontal = 10.dp), contentAlignment = Alignment.Center) {
                        Icon(
                            if (gridView) Icons.AutoMirrored.Outlined.ViewList else Icons.Outlined.GridView,
                            contentDescription = "Toggle View",
                            tint = InkBlack,
                            modifier = Modifier.size(18.dp)
                        )
                    }
                }
            }

            Spacer(Modifier.height(8.dp))

            // Accessible Category Strip with live counts, inline "+ New" chip, and manage shortcut
            LazyRow(
                horizontalArrangement = Arrangement.spacedBy(6.dp),
                verticalAlignment = Alignment.CenterVertically,
                modifier = Modifier.fillMaxWidth()
            ) {
                items(chipList, key = { it }) { cat ->
                    val selected = selectedCategory.equals(cat, ignoreCase = true)
                    val isCustomCat = cat != "All" && cat != "Reading" && cat != "Uncategorized"
                    val cnt = when (cat) {
                        "All" -> books.size
                        "Reading" -> books.count { !it.finished && it.progressPct > 0 }
                        else -> categoryCounts[cat] ?: 0
                    }
                    Surface(
                        shape = RoundedCornerShape(10.dp),
                        color = if (selected) ObsidianHud else CardWhite,
                        border = BorderStroke(1.dp, if (selected) AvocadoSage else BorderGray),
                        modifier = Modifier.combinedClickable(
                            onClick = { selectedCategory = cat },
                            onLongClick = { if (isCustomCat) smartDeleteCategory = cat }
                        )
                    ) {
                        Row(
                            modifier = Modifier.padding(horizontal = 10.dp, vertical = 6.dp),
                            verticalAlignment = Alignment.CenterVertically,
                            horizontalArrangement = Arrangement.spacedBy(5.dp)
                        ) {
                            Text(
                                cat,
                                style = MaterialTheme.typography.labelMedium,
                                color = if (selected) Color.White else InkBlack
                            )
                            Text(
                                "$cnt",
                                style = MonoMetricStyle.copy(fontSize = 10.sp),
                                color = if (selected) CyberGlow else MutedGray
                            )
                            if (selected && cat != "All" && cat != "Reading") {
                                Icon(
                                    Icons.Outlined.Edit,
                                    contentDescription = "Manage Books in $cat",
                                    tint = CyberGlow,
                                    modifier = Modifier
                                        .size(14.dp)
                                        .clickable { manageBooksForCategory = cat }
                                )
                            }
                        }
                    }
                }
                item(key = "__add_cat__") {
                    Surface(
                        onClick = { showQuickAddCategory = true },
                        shape = RoundedCornerShape(10.dp),
                        color = AvocadoSoft,
                        border = BorderStroke(1.dp, AvocadoSage.copy(alpha = 0.45f))
                    ) {
                        Row(
                            modifier = Modifier.padding(horizontal = 10.dp, vertical = 6.dp),
                            verticalAlignment = Alignment.CenterVertically,
                            horizontalArrangement = Arrangement.spacedBy(3.dp)
                        ) {
                            Icon(Icons.Outlined.Add, contentDescription = "New Category", tint = InkBlack, modifier = Modifier.size(14.dp))
                            Text("New", style = MaterialTheme.typography.labelMedium, color = InkBlack)
                        }
                    }
                }
            }

            // Contextual strip when filtering a specific category: fast access to Manage Books / Rename / Delete
            if (selectedCategory != "All" && selectedCategory != "Reading") {
                Spacer(Modifier.height(6.dp))
                Surface(
                    shape = RoundedCornerShape(10.dp),
                    color = AvocadoSoft.copy(alpha = 0.7f),
                    border = BorderStroke(1.dp, BorderGray),
                    modifier = Modifier.fillMaxWidth()
                ) {
                    Row(
                        modifier = Modifier.padding(horizontal = 10.dp, vertical = 5.dp),
                        verticalAlignment = Alignment.CenterVertically,
                        horizontalArrangement = Arrangement.SpaceBetween
                    ) {
                        Text(
                            "Category: $selectedCategory (${filtered.size})",
                            style = MaterialTheme.typography.labelMedium,
                            color = InkBlack,
                            maxLines = 1,
                            overflow = TextOverflow.Ellipsis,
                            modifier = Modifier.weight(1f)
                        )
                        Row(horizontalArrangement = Arrangement.spacedBy(4.dp)) {
                            TextButton(
                                onClick = { manageBooksForCategory = selectedCategory },
                                contentPadding = PaddingValues(horizontal = 8.dp, vertical = 0.dp),
                                modifier = Modifier.height(28.dp)
                            ) {
                                Icon(Icons.AutoMirrored.Outlined.PlaylistAddCheck, contentDescription = null, modifier = Modifier.size(15.dp))
                                Spacer(Modifier.width(4.dp))
                                Text("Books", style = MaterialTheme.typography.labelSmall)
                            }
                            if (!selectedCategory.equals("Uncategorized", true)) {
                                TextButton(
                                    onClick = { smartDeleteCategory = selectedCategory },
                                    contentPadding = PaddingValues(horizontal = 8.dp, vertical = 0.dp),
                                    modifier = Modifier.height(28.dp)
                                ) {
                                    Icon(Icons.Outlined.DeleteOutline, contentDescription = null, tint = MaterialTheme.colorScheme.error, modifier = Modifier.size(15.dp))
                                    Spacer(Modifier.width(3.dp))
                                    Text("Remove", style = MaterialTheme.typography.labelSmall, color = MaterialTheme.colorScheme.error)
                                }
                            }
                        }
                    }
                }
            }

            Spacer(Modifier.height(8.dp))

            if (filtered.isEmpty()) {
                Box(modifier = Modifier.fillMaxSize(), contentAlignment = Alignment.Center) {
                    Surface(
                        shape = RoundedCornerShape(18.dp),
                        color = CardWhite,
                        border = BorderStroke(1.dp, BorderGray),
                        modifier = Modifier.padding(16.dp)
                    ) {
                        Column(
                            horizontalAlignment = Alignment.CenterHorizontally,
                            verticalArrangement = Arrangement.spacedBy(8.dp),
                            modifier = Modifier.padding(24.dp)
                        ) {
                            AvocadoLogoBadge(sizeDp = 52)
                            Text("No books in this view", style = MaterialTheme.typography.titleMedium)
                            Text(
                                if (books.isEmpty()) "Sync once with your Metalio E-Ink 4 Plus to cache your entire library, covers, metadata & stats for instant offline browsing."
                                else "Try another category or assign books into '$selectedCategory'.",
                                style = MaterialTheme.typography.bodySmall,
                                color = MutedGray
                            )
                            Row(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                                if (selectedCategory != "All" && selectedCategory != "Reading") {
                                    OutlinedButton(onClick = { manageBooksForCategory = selectedCategory }) {
                                        Text("Add Books Here")
                                    }
                                }
                                Button(
                                    onClick = onOpenDeviceTab,
                                    colors = ButtonDefaults.buttonColors(containerColor = InkBlack)
                                ) {
                                    Text("Open Device Hub")
                                }
                            }
                        }
                    }
                }
            } else if (gridView) {
                LazyVerticalGrid(
                    state = gridState,
                    columns = GridCells.Adaptive(minSize = 112.dp),
                    verticalArrangement = Arrangement.spacedBy(10.dp),
                    horizontalArrangement = Arrangement.spacedBy(10.dp),
                    contentPadding = PaddingValues(bottom = if (organizeMode) 82.dp else 18.dp),
                    modifier = Modifier.fillMaxSize()
                ) {
                    items(pagedBooks, key = { it.relPath }) { book ->
                        val isSelected = book.relPath in selectedPaths
                        BookCoverCard(
                            book = book,
                            coverModel = vm.coverUrlForBook(book),
                            organizeMode = organizeMode,
                            selected = isSelected,
                            onClick = {
                                if (organizeMode) {
                                    selectedPaths = if (isSelected) selectedPaths - book.relPath else selectedPaths + book.relPath
                                } else onOpenBook(book)
                            },
                            onLongClick = { quickAssignBook = book },
                            onQuickCategorize = { quickAssignBook = book }
                        )
                    }
                    if (hasMoreLocal || hasMoreDeviceBooks || isLoadingMoreBooks) {
                        item(span = { GridItemSpan(maxLineSpan) }) {
                            PaginationFooter(
                                shown = pagedBooks.size,
                                totalLocal = filtered.size,
                                hasMoreDevice = hasMoreDeviceBooks,
                                loading = isLoadingMoreBooks,
                                onLoadMore = {
                                    if (hasMoreLocal) visibleLimit += 18 else vm.loadMoreBooksFromDevice()
                                }
                            )
                        }
                    }
                }
            } else {
                LazyColumn(
                    state = listState,
                    verticalArrangement = Arrangement.spacedBy(8.dp),
                    contentPadding = PaddingValues(bottom = if (organizeMode) 82.dp else 18.dp),
                    modifier = Modifier.fillMaxSize()
                ) {
                    items(pagedBooks, key = { it.relPath }) { book ->
                        val isSelected = book.relPath in selectedPaths
                        BookListRow(
                            book = book,
                            coverModel = vm.coverUrlForBook(book),
                            organizeMode = organizeMode,
                            selected = isSelected,
                            onClick = {
                                if (organizeMode) {
                                    selectedPaths = if (isSelected) selectedPaths - book.relPath else selectedPaths + book.relPath
                                } else onOpenBook(book)
                            },
                            onQuickCategorize = { quickAssignBook = book }
                        )
                    }
                    if (hasMoreLocal || hasMoreDeviceBooks || isLoadingMoreBooks) {
                        item {
                            PaginationFooter(
                                shown = pagedBooks.size,
                                totalLocal = filtered.size,
                                hasMoreDevice = hasMoreDeviceBooks,
                                loading = isLoadingMoreBooks,
                                onLoadMore = {
                                    if (hasMoreLocal) visibleLimit += 18 else vm.loadMoreBooksFromDevice()
                                }
                            )
                        }
                    }
                }
            }
        }

        // Batch Organize Bottom Action Bar
        if (organizeMode) {
            Surface(
                modifier = Modifier
                    .align(Alignment.BottomCenter)
                    .fillMaxWidth()
                    .padding(horizontal = 14.dp, vertical = 10.dp),
                shape = RoundedCornerShape(16.dp),
                color = ObsidianHud,
                border = BorderStroke(1.dp, CyberGlow.copy(alpha = 0.55f)),
                shadowElevation = 6.dp
            ) {
                Row(
                    modifier = Modifier.fillMaxWidth().padding(horizontal = 14.dp, vertical = 10.dp),
                    verticalAlignment = Alignment.CenterVertically,
                    horizontalArrangement = Arrangement.SpaceBetween
                ) {
                    Column {
                        Text("${selectedPaths.size} selected", style = MaterialTheme.typography.titleSmall, color = Color.White)
                        Text("Tap books to batch assign category", style = MaterialTheme.typography.labelSmall, color = CyberGlow)
                    }
                    Row(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                        TextButton(onClick = {
                            selectedPaths = if (selectedPaths.size == pagedBooks.size) emptySet() else pagedBooks.map { it.relPath }.toSet()
                        }) {
                            Text(if (selectedPaths.size == pagedBooks.size) "None" else "All", color = CyberGlow)
                        }
                        Button(
                            onClick = { showBatchAssignDialog = true },
                            enabled = selectedPaths.isNotEmpty(),
                            colors = ButtonDefaults.buttonColors(containerColor = CyberGlow, contentColor = InkBlack),
                            shape = RoundedCornerShape(10.dp)
                        ) {
                            Icon(Icons.AutoMirrored.Outlined.DriveFileMove, contentDescription = null, modifier = Modifier.size(16.dp))
                            Spacer(Modifier.width(5.dp))
                            Text("Assign")
                        }
                    }
                }
            }
        }
    }
}

@Composable
private fun HeaderPillButton(
    icon: androidx.compose.ui.graphics.vector.ImageVector,
    label: String,
    highlight: Boolean,
    modifier: Modifier = Modifier,
    onClick: () -> Unit
) {
    Surface(
        onClick = onClick,
        shape = RoundedCornerShape(10.dp),
        color = if (highlight) CyberGlow.copy(alpha = 0.2f) else Color.White.copy(alpha = 0.1f),
        border = BorderStroke(1.dp, if (highlight) CyberGlow else Color.White.copy(alpha = 0.16f)),
        modifier = modifier
    ) {
        Row(
            modifier = Modifier.padding(horizontal = 8.dp, vertical = 7.dp),
            verticalAlignment = Alignment.CenterVertically,
            horizontalArrangement = Arrangement.Center
        ) {
            Icon(icon, contentDescription = null, tint = if (highlight) CyberGlow else Color.White, modifier = Modifier.size(15.dp))
            Spacer(Modifier.width(4.dp))
            Text(
                label,
                style = MaterialTheme.typography.labelSmall.copy(fontWeight = FontWeight.SemiBold),
                color = Color.White,
                maxLines = 1,
                overflow = TextOverflow.Ellipsis
            )
        }
    }
}

@Composable
private fun PaginationFooter(
    shown: Int,
    totalLocal: Int,
    hasMoreDevice: Boolean,
    loading: Boolean,
    onLoadMore: () -> Unit
) {
    Surface(
        shape = RoundedCornerShape(12.dp),
        color = CardWhite,
        border = BorderStroke(1.dp, BorderGray),
        modifier = Modifier.fillMaxWidth().padding(vertical = 4.dp)
    ) {
        Row(
            modifier = Modifier.fillMaxWidth().padding(horizontal = 12.dp, vertical = 8.dp),
            verticalAlignment = Alignment.CenterVertically,
            horizontalArrangement = Arrangement.SpaceBetween
        ) {
            Text("Showing $shown of $totalLocal cached", style = MonoMetricStyle, color = MutedGray)
            if (loading) {
                CircularProgressIndicator(modifier = Modifier.size(18.dp), strokeWidth = 2.dp, color = AvocadoSage)
            } else {
                TextButton(onClick = onLoadMore) {
                    Text(if (hasMoreDevice && shown >= totalLocal) "Load More from Reader" else "Show More", color = AvocadoSage)
                }
            }
        }
    }
}

@OptIn(ExperimentalFoundationApi::class)
@Composable
private fun BookCoverCard(
    book: BookEntity,
    coverModel: Any?,
    organizeMode: Boolean,
    selected: Boolean,
    onClick: () -> Unit,
    onLongClick: () -> Unit,
    onQuickCategorize: () -> Unit
) {
    val isLocallyCached = book.localCoverPath.isNotBlank() && File(book.localCoverPath).exists()
    Surface(
        modifier = Modifier
            .fillMaxWidth()
            .combinedClickable(onClick = onClick, onLongClick = onLongClick),
        shape = RoundedCornerShape(13.dp),
        color = CardWhite,
        border = BorderStroke(if (selected) 2.dp else 1.dp, if (selected) AvocadoSage else BorderGray),
        shadowElevation = 1.dp
    ) {
        Column {
            Box(
                modifier = Modifier
                    .fillMaxWidth()
                    .aspectRatio(2f / 3f)
                    .background(Brush.verticalGradient(listOf(ObsidianHud, AvocadoRindDark))),
                contentAlignment = Alignment.Center
            ) {
                if (coverModel != null) {
                    AsyncImage(
                        model = coverModel,
                        contentDescription = book.title,
                        contentScale = ContentScale.Crop,
                        modifier = Modifier.fillMaxSize()
                    )
                } else {
                    Column(
                        horizontalAlignment = Alignment.CenterHorizontally,
                        modifier = Modifier.padding(10.dp)
                    ) {
                        Icon(
                            Icons.AutoMirrored.Outlined.MenuBook,
                            contentDescription = null,
                            tint = CyberGlow.copy(alpha = 0.8f),
                            modifier = Modifier.size(30.dp)
                        )
                        Spacer(Modifier.height(6.dp))
                        Text(
                            book.title,
                            style = MaterialTheme.typography.labelSmall.copy(fontFamily = FontFamily.Serif),
                            color = Color.White,
                            maxLines = 3,
                            overflow = TextOverflow.Ellipsis
                        )
                    }
                }

                // Subtle bottom gradient for readable overlay chips
                Box(
                    modifier = Modifier
                        .align(Alignment.BottomCenter)
                        .fillMaxWidth()
                        .height(32.dp)
                        .background(Brush.verticalGradient(listOf(Color.Transparent, ObsidianHud.copy(alpha = 0.82f))))
                )

                if (organizeMode) {
                    Surface(
                        modifier = Modifier.align(Alignment.TopStart).padding(6.dp),
                        shape = CircleShape,
                        color = if (selected) AvocadoSage else ObsidianHud.copy(alpha = 0.72f),
                        border = BorderStroke(1.dp, CyberGlow)
                    ) {
                        Icon(
                            if (selected) Icons.Outlined.Check else Icons.Outlined.RadioButtonUnchecked,
                            contentDescription = null,
                            tint = Color.White,
                            modifier = Modifier.padding(4.dp).size(13.dp)
                        )
                    }
                } else {
                    Surface(
                        modifier = Modifier
                            .align(Alignment.TopStart)
                            .padding(6.dp)
                            .clickable(onClick = onQuickCategorize),
                        shape = RoundedCornerShape(6.dp),
                        color = ObsidianHud.copy(alpha = 0.78f)
                    ) {
                        Icon(
                            Icons.AutoMirrored.Outlined.Label,
                            contentDescription = "Assign Category",
                            tint = CyberGlow,
                            modifier = Modifier.padding(4.dp).size(13.dp)
                        )
                    }
                }

                if (book.progressPct > 0 || book.finished) {
                    Surface(
                        modifier = Modifier.align(Alignment.TopEnd).padding(6.dp),
                        shape = RoundedCornerShape(6.dp),
                        color = if (book.finished) AvocadoSage else ObsidianHud.copy(alpha = 0.84f)
                    ) {
                        Text(
                            if (book.finished) "DONE" else "${book.progressPct}%",
                            style = MonoMetricStyle.copy(fontSize = 10.sp),
                            color = if (book.finished) Color.White else CyberGlow,
                            modifier = Modifier.padding(horizontal = 5.dp, vertical = 2.dp)
                        )
                    }
                }

                // Bottom category + offline indicator pill
                Row(
                    modifier = Modifier
                        .align(Alignment.BottomStart)
                        .fillMaxWidth()
                        .padding(horizontal = 6.dp, vertical = 4.dp),
                    verticalAlignment = Alignment.CenterVertically,
                    horizontalArrangement = Arrangement.SpaceBetween
                ) {
                    Text(
                        book.category.ifBlank { "Uncategorized" },
                        style = MaterialTheme.typography.labelSmall.copy(fontSize = 9.5.sp, fontWeight = FontWeight.SemiBold),
                        color = Color.White,
                        maxLines = 1,
                        overflow = TextOverflow.Ellipsis,
                        modifier = Modifier.weight(1f)
                    )
                    if (isLocallyCached) {
                        Icon(
                            Icons.Outlined.OfflinePin,
                            contentDescription = "Cached Offline",
                            tint = CyberGlow,
                            modifier = Modifier.size(12.dp)
                        )
                    }
                }

                if (book.progressPct > 0) {
                    LinearProgressIndicator(
                        progress = { (book.progressPct / 100f).coerceIn(0f, 1f) },
                        modifier = Modifier.align(Alignment.BottomCenter).fillMaxWidth().height(3.dp),
                        color = CyberGlow,
                        trackColor = Color.Black.copy(alpha = 0.3f)
                    )
                }
            }

            Column(
                modifier = Modifier.padding(horizontal = 8.dp, vertical = 7.dp),
                verticalArrangement = Arrangement.spacedBy(2.dp)
            ) {
                Text(
                    book.title,
                    style = MaterialTheme.typography.labelMedium.copy(fontWeight = FontWeight.Bold),
                    maxLines = 2,
                    overflow = TextOverflow.Ellipsis,
                    color = InkBlack
                )
                Text(
                    book.author,
                    style = MaterialTheme.typography.labelSmall,
                    color = MutedGray,
                    maxLines = 1,
                    overflow = TextOverflow.Ellipsis
                )
                val metaLine = buildList {
                    if (book.pageCount > 0) add("${book.pageCount}p")
                    if (book.publishYear.isNotBlank()) add(book.publishYear)
                    if (book.highlightCount > 0) add("${book.highlightCount} clips")
                }.joinToString(" · ")
                if (metaLine.isNotBlank()) {
                    Text(metaLine, style = MonoMetricStyle.copy(fontSize = 9.5.sp), color = AvocadoSage, maxLines = 1)
                }
            }
        }
    }
}

@Composable
private fun BookListRow(
    book: BookEntity,
    coverModel: Any?,
    organizeMode: Boolean,
    selected: Boolean,
    onClick: () -> Unit,
    onQuickCategorize: () -> Unit
) {
    val isLocallyCached = book.localCoverPath.isNotBlank() && File(book.localCoverPath).exists()
    Surface(
        modifier = Modifier.fillMaxWidth().clickable(onClick = onClick),
        shape = RoundedCornerShape(13.dp),
        color = if (selected) AvocadoSoft else CardWhite,
        border = BorderStroke(if (selected) 1.5.dp else 1.dp, if (selected) AvocadoSage else BorderGray)
    ) {
        Row(
            modifier = Modifier.padding(10.dp),
            verticalAlignment = Alignment.CenterVertically,
            horizontalArrangement = Arrangement.spacedBy(12.dp)
        ) {
            if (organizeMode) {
                Checkbox(checked = selected, onCheckedChange = { onClick() })
            }
            Box(
                modifier = Modifier
                    .width(50.dp)
                    .aspectRatio(2f / 3f)
                    .clip(RoundedCornerShape(8.dp))
                    .background(ObsidianHud),
                contentAlignment = Alignment.Center
            ) {
                if (coverModel != null) {
                    AsyncImage(model = coverModel, contentDescription = null, contentScale = ContentScale.Crop, modifier = Modifier.fillMaxSize())
                } else {
                    Icon(Icons.AutoMirrored.Outlined.MenuBook, contentDescription = null, tint = CyberGlow, modifier = Modifier.size(20.dp))
                }
            }
            Column(modifier = Modifier.weight(1f), verticalArrangement = Arrangement.spacedBy(3.dp)) {
                Text(book.title, style = MaterialTheme.typography.titleSmall, maxLines = 1, overflow = TextOverflow.Ellipsis)
                Text(book.author, style = MaterialTheme.typography.bodySmall, color = MutedGray, maxLines = 1, overflow = TextOverflow.Ellipsis)
                Row(
                    horizontalArrangement = Arrangement.spacedBy(6.dp),
                    verticalAlignment = Alignment.CenterVertically
                ) {
                    Surface(shape = RoundedCornerShape(6.dp), color = AvocadoSoft) {
                        Text(
                            book.category.ifBlank { "Uncategorized" },
                            style = MaterialTheme.typography.labelSmall,
                            color = InkBlack,
                            modifier = Modifier.padding(horizontal = 7.dp, vertical = 2.dp)
                        )
                    }
                    Text(
                        "${book.progressPct}% · ${if (book.pageCount > 0) "${book.pageCount}p" else "${book.readingSeconds / 60}m"}",
                        style = MonoMetricStyle,
                        color = AvocadoSage
                    )
                    if (isLocallyCached) {
                        Icon(Icons.Outlined.OfflinePin, contentDescription = "Cached", tint = AvocadoSage, modifier = Modifier.size(13.dp))
                    }
                }
            }
            IconButton(onClick = onQuickCategorize, modifier = Modifier.size(34.dp)) {
                Icon(Icons.AutoMirrored.Outlined.Label, contentDescription = "Assign Category", tint = AvocadoSage, modifier = Modifier.size(18.dp))
            }
        }
    }
}

@Composable
private fun CategoriesManagerDialog(
    categories: List<String>,
    categoryCounts: Map<String, Int>,
    onCreate: (String) -> Unit,
    onRename: (String, String) -> Unit,
    onManageBooks: (String) -> Unit,
    onRequestDelete: (String) -> Unit,
    onSyncToReader: () -> Unit,
    onDismiss: () -> Unit
) {
    var newCat by remember { mutableStateOf("") }
    var renameTarget by remember { mutableStateOf<String?>(null) }
    var renameInput by remember { mutableStateOf("") }

    AlertDialog(
        onDismissRequest = onDismiss,
        icon = { Icon(Icons.Outlined.Category, contentDescription = null, tint = AvocadoSage) },
        title = { Text("Manage Categories") },
        text = {
            Column(verticalArrangement = Arrangement.spacedBy(10.dp), modifier = Modifier.fillMaxWidth()) {
                Row(horizontalArrangement = Arrangement.spacedBy(8.dp), verticalAlignment = Alignment.CenterVertically) {
                    OutlinedTextField(
                        value = newCat,
                        onValueChange = { newCat = it },
                        placeholder = { Text("New category or series...") },
                        singleLine = true,
                        modifier = Modifier.weight(1f)
                    )
                    Button(
                        onClick = {
                            if (newCat.isNotBlank()) {
                                onCreate(newCat.trim())
                                newCat = ""
                            }
                        },
                        enabled = newCat.isNotBlank(),
                        colors = ButtonDefaults.buttonColors(containerColor = InkBlack)
                    ) { Text("Add") }
                }

                if (renameTarget != null) {
                    Surface(shape = RoundedCornerShape(10.dp), color = AvocadoSoft) {
                        Row(
                            modifier = Modifier.fillMaxWidth().padding(8.dp),
                            horizontalArrangement = Arrangement.spacedBy(6.dp),
                            verticalAlignment = Alignment.CenterVertically
                        ) {
                            OutlinedTextField(
                                value = renameInput,
                                onValueChange = { renameInput = it },
                                label = { Text("Rename '${renameTarget}'") },
                                singleLine = true,
                                modifier = Modifier.weight(1f)
                            )
                            TextButton(onClick = {
                                val tgt = renameTarget!!
                                if (renameInput.isNotBlank()) onRename(tgt, renameInput.trim())
                                renameTarget = null
                            }) { Text("Save") }
                        }
                    }
                }

                HorizontalDivider(color = BorderGray)
                Text(
                    "Tap Books to add/remove books in any category. Changes sync to your e-reader.",
                    style = MaterialTheme.typography.labelSmall,
                    color = MutedGray
                )

                LazyColumn(
                    modifier = Modifier.heightIn(max = 280.dp),
                    verticalArrangement = Arrangement.spacedBy(6.dp)
                ) {
                    items(categories, key = { it }) { cat ->
                        val cnt = categoryCounts[cat] ?: 0
                        val protected = cat.equals("Uncategorized", ignoreCase = true)
                        Surface(
                            shape = RoundedCornerShape(11.dp),
                            color = SurfaceWarm,
                            border = BorderStroke(1.dp, BorderGray)
                        ) {
                            Row(
                                modifier = Modifier.fillMaxWidth().padding(horizontal = 10.dp, vertical = 7.dp),
                                verticalAlignment = Alignment.CenterVertically,
                                horizontalArrangement = Arrangement.SpaceBetween
                            ) {
                                Column(modifier = Modifier.weight(1f)) {
                                    Text(cat, style = MaterialTheme.typography.labelLarge, color = InkBlack, maxLines = 1, overflow = TextOverflow.Ellipsis)
                                    Text("$cnt book${if (cnt == 1) "" else "s"}", style = MonoMetricStyle, color = AvocadoSage)
                                }
                                Row(verticalAlignment = Alignment.CenterVertically) {
                                    FilledTonalButton(
                                        onClick = { onManageBooks(cat) },
                                        contentPadding = PaddingValues(horizontal = 8.dp, vertical = 0.dp),
                                        modifier = Modifier.height(30.dp),
                                        colors = ButtonDefaults.filledTonalButtonColors(containerColor = AvocadoSoft, contentColor = InkBlack)
                                    ) {
                                        Icon(Icons.AutoMirrored.Outlined.PlaylistAddCheck, contentDescription = null, modifier = Modifier.size(14.dp))
                                        Spacer(Modifier.width(3.dp))
                                        Text("Books", style = MaterialTheme.typography.labelSmall)
                                    }
                                    if (!protected) {
                                        IconButton(
                                            onClick = { renameTarget = cat; renameInput = cat },
                                            modifier = Modifier.size(32.dp)
                                        ) {
                                            Icon(Icons.Outlined.Edit, contentDescription = "Rename", tint = InkBlack, modifier = Modifier.size(16.dp))
                                        }
                                        IconButton(
                                            onClick = { onRequestDelete(cat) },
                                            modifier = Modifier.size(32.dp)
                                        ) {
                                            Icon(Icons.Outlined.DeleteOutline, contentDescription = "Delete", tint = MaterialTheme.colorScheme.error, modifier = Modifier.size(16.dp))
                                        }
                                    }
                                }
                            }
                        }
                    }
                }
            }
        },
        confirmButton = {
            Button(
                onClick = { onSyncToReader(); onDismiss() },
                colors = ButtonDefaults.buttonColors(containerColor = InkBlack)
            ) { Text("Sync & Close") }
        },
        dismissButton = { TextButton(onClick = onDismiss) { Text("Done") } }
    )
}

@Composable
private fun CategoryBooksChecklistDialog(
    categoryName: String,
    allBooks: List<BookEntity>,
    onSaveMembers: (Set<String>) -> Unit,
    onDismiss: () -> Unit
) {
    var query by remember { mutableStateOf("") }
    var checkedPaths by remember(categoryName, allBooks) {
        mutableStateOf(
            allBooks.filter { it.category.equals(categoryName, ignoreCase = true) }.map { it.relPath }.toSet()
        )
    }
    val visibleBooks = remember(allBooks, query) {
        val q = query.trim()
        allBooks.filter { q.isEmpty() || it.title.contains(q, true) || it.author.contains(q, true) }
            .sortedWith(compareByDescending<BookEntity> { it.relPath in checkedPaths }.thenBy { it.title.lowercase() })
    }

    AlertDialog(
        onDismissRequest = onDismiss,
        icon = { Icon(Icons.AutoMirrored.Outlined.PlaylistAddCheck, contentDescription = null, tint = AvocadoSage) },
        title = { Text("Books in '$categoryName'") },
        text = {
            Column(verticalArrangement = Arrangement.spacedBy(8.dp), modifier = Modifier.fillMaxWidth()) {
                CompactSearchBar(
                    value = query,
                    onValueChange = { query = it },
                    placeholder = "Filter books..."
                )
                Text(
                    "${checkedPaths.size} book${if (checkedPaths.size == 1) "" else "s"} selected · Unchecked members move to Uncategorized",
                    style = MaterialTheme.typography.labelSmall,
                    color = MutedGray
                )
                LazyColumn(
                    modifier = Modifier.heightIn(max = 300.dp),
                    verticalArrangement = Arrangement.spacedBy(4.dp)
                ) {
                    items(visibleBooks, key = { it.relPath }) { b ->
                        val checked = b.relPath in checkedPaths
                        Surface(
                            onClick = {
                                checkedPaths = if (checked) checkedPaths - b.relPath else checkedPaths + b.relPath
                            },
                            shape = RoundedCornerShape(10.dp),
                            color = if (checked) AvocadoSoft else SurfaceWarm
                        ) {
                            Row(
                                modifier = Modifier.fillMaxWidth().padding(horizontal = 8.dp, vertical = 6.dp),
                                verticalAlignment = Alignment.CenterVertically,
                                horizontalArrangement = Arrangement.spacedBy(8.dp)
                            ) {
                                Checkbox(
                                    checked = checked,
                                    onCheckedChange = { on ->
                                        checkedPaths = if (on) checkedPaths + b.relPath else checkedPaths - b.relPath
                                    }
                                )
                                Column(modifier = Modifier.weight(1f)) {
                                    Text(b.title, style = MaterialTheme.typography.labelMedium, maxLines = 1, overflow = TextOverflow.Ellipsis)
                                    Text("${b.author} · ${b.category}", style = MaterialTheme.typography.labelSmall, color = MutedGray, maxLines = 1)
                                }
                            }
                        }
                    }
                }
            }
        },
        confirmButton = {
            Button(
                onClick = { onSaveMembers(checkedPaths) },
                colors = ButtonDefaults.buttonColors(containerColor = InkBlack)
            ) { Text("Save & Sync") }
        },
        dismissButton = { TextButton(onClick = onDismiss) { Text("Cancel") } }
    )
}

@Composable
private fun QuickAssignCategoryDialog(
    title: String,
    initialCategory: String,
    availableCategories: List<String>,
    onCreateCategory: (String) -> Unit,
    onConfirm: (String) -> Unit,
    onDismiss: () -> Unit
) {
    var chosen by remember(initialCategory) { mutableStateOf(initialCategory) }
    AlertDialog(
        onDismissRequest = onDismiss,
        icon = { Icon(Icons.AutoMirrored.Outlined.Label, contentDescription = null, tint = AvocadoSage) },
        title = { Text(title, maxLines = 2, overflow = TextOverflow.Ellipsis) },
        text = {
            CategoryDropdownSelector(
                selectedCategory = chosen,
                availableCategories = availableCategories,
                onSelectCategory = { chosen = it },
                onCreateCategory = { onCreateCategory(it) },
                label = "Select Category"
            )
        },
        confirmButton = {
            Button(
                onClick = { onConfirm(chosen) },
                colors = ButtonDefaults.buttonColors(containerColor = InkBlack)
            ) { Text("Save & Sync") }
        },
        dismissButton = { TextButton(onClick = onDismiss) { Text("Cancel") } }
    )
}
