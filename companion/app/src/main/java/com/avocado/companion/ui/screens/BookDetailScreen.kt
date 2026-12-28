package com.avocado.companion.ui.screens

import android.content.ClipData
import android.content.ClipboardManager
import android.content.Context
import androidx.compose.foundation.BorderStroke
import androidx.compose.foundation.background
import androidx.compose.foundation.layout.*
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.LazyRow
import androidx.compose.foundation.lazy.items
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.automirrored.outlined.ArrowBack
import androidx.compose.material.icons.automirrored.outlined.MenuBook
import androidx.compose.material.icons.outlined.*
import androidx.compose.material3.*
import androidx.compose.runtime.*
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.graphics.Brush
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.layout.ContentScale
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.text.font.FontFamily
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import coil.compose.AsyncImage
import com.avocado.companion.data.local.BookEntity
import com.avocado.companion.data.local.CategoryEntity
import com.avocado.companion.data.local.ClippingEntity
import com.avocado.companion.ui.MainViewModel
import com.avocado.companion.ui.theme.*
import java.io.File

@OptIn(ExperimentalMaterial3Api::class)
@Composable
fun BookDetailScreen(
    vm: MainViewModel,
    book: BookEntity,
    categories: List<CategoryEntity>,
    allBooks: List<BookEntity>,
    allClippings: List<ClippingEntity>,
    onBack: () -> Unit
) {
    val ctx = LocalContext.current
    var categoryInput by remember(book.relPath, book.category) { mutableStateOf(book.category.ifBlank { "Uncategorized" }) }
    var seriesInput by remember(book.relPath, book.series) { mutableStateOf(book.series) }
    var seriesIdxInput by remember(book.relPath, book.seriesIndex) { mutableStateOf(if (book.seriesIndex > 0f) book.seriesIndex.toString() else "") }
    var showEditForm by remember { mutableStateOf(false) }
    var showDeleteSyncConfirm by remember { mutableStateOf(false) }

    val availableCategories = remember(categories, allBooks, book) {
        (listOf("Uncategorized", book.category) + categories.map { it.name } + allBooks.map { it.category })
            .filter { it.isNotBlank() }
            .distinct()
            .sorted()
    }

    val bookClippings = remember(allClippings, book) {
        allClippings.filter {
            it.bookRelPath == book.relPath || it.bookTitle.equals(book.title, ignoreCase = true)
        }
    }

    val hasLocalCover = book.localCoverPath.isNotBlank() && File(book.localCoverPath).exists()
    val formatExt = book.fileName.substringAfterLast('.', "EPUB").uppercase()

    // Full Edit Book Metadata Dialog (saves locally + pushes to E-Reader book_meta.tsv)
    if (showEditForm) {
        EditBookMetadataDialog(
            book = book,
            availableCategories = availableCategories,
            onCreateCategory = { vm.createCategory(it) },
            onSave = { title, author, cat, series, sIdx, publisher, year, isbn, lang, pages, genres, desc ->
                vm.saveBookMetadata(
                    relPath = book.relPath,
                    title = title,
                    author = author,
                    category = cat,
                    series = series,
                    seriesIndex = sIdx,
                    publisher = publisher,
                    publishYear = year,
                    isbn = isbn,
                    language = lang,
                    pageCount = pages,
                    genresCsv = genres,
                    description = desc
                )
                showEditForm = false
            },
            onDismiss = { showEditForm = false }
        )
    }

    if (showDeleteSyncConfirm) {
        AlertDialog(
            onDismissRequest = { showDeleteSyncConfirm = false },
            icon = { Icon(Icons.Outlined.SyncDisabled, contentDescription = null, tint = MaterialTheme.colorScheme.error) },
            title = { Text("Delete Book Sync Record?") },
            text = {
                Text("Resets reading progress, bookmarks, and clippings sync records for \"${book.title}\" on the e-reader, KoSync server, and local app cache. The book file remains intact.")
            },
            confirmButton = {
                Button(
                    onClick = { showDeleteSyncConfirm = false; vm.deleteBookSync(book) },
                    colors = ButtonDefaults.buttonColors(containerColor = MaterialTheme.colorScheme.error)
                ) { Text("Delete Sync") }
            },
            dismissButton = { TextButton(onClick = { showDeleteSyncConfirm = false }) { Text("Cancel") } }
        )
    }

    Scaffold(
        containerColor = PaperBg,
        topBar = {
            TopAppBar(
                colors = TopAppBarDefaults.topAppBarColors(containerColor = ObsidianHud, titleContentColor = Color.White),
                navigationIcon = {
                    IconButton(onClick = onBack) {
                        Icon(Icons.AutoMirrored.Outlined.ArrowBack, contentDescription = "Back", tint = Color.White)
                    }
                },
                title = {
                    Column {
                        Text(book.title, maxLines = 1, overflow = TextOverflow.Ellipsis, style = MaterialTheme.typography.titleMedium)
                        Text(book.author, maxLines = 1, overflow = TextOverflow.Ellipsis, style = MaterialTheme.typography.labelSmall, color = CyberGlow)
                    }
                },
                actions = {
                    IconButton(onClick = { showEditForm = true }) {
                        Icon(Icons.Outlined.Edit, contentDescription = "Edit Metadata", tint = CyberGlow)
                    }
                    IconButton(onClick = { vm.enrichMetadata(book.relPath, preferReaderRefresh = true) }) {
                        Icon(Icons.Outlined.AutoAwesome, contentDescription = "Sync Reader Metadata", tint = Color.White)
                    }
                }
            )
        }
    ) { pad ->
        LazyColumn(
            modifier = Modifier.fillMaxSize().padding(pad),
            contentPadding = PaddingValues(14.dp),
            verticalArrangement = Arrangement.spacedBy(12.dp)
        ) {
            // 1. Editorial Book & E-Reader Hero Card
            item {
                Surface(shape = RoundedCornerShape(20.dp), modifier = Modifier.fillMaxWidth()) {
                    Box(
                        modifier = Modifier
                            .background(Brush.linearGradient(listOf(ObsidianHud, AvocadoRindDark)))
                            .padding(16.dp)
                    ) {
                        Column(verticalArrangement = Arrangement.spacedBy(14.dp)) {
                            Row(
                                horizontalArrangement = Arrangement.spacedBy(14.dp),
                                verticalAlignment = Alignment.Top
                            ) {
                                // Book Cover with Spine Accent
                                Box(
                                    modifier = Modifier
                                        .width(106.dp)
                                        .aspectRatio(2f / 3f)
                                        .clip(RoundedCornerShape(10.dp))
                                        .background(Color.White.copy(alpha = 0.08f)),
                                    contentAlignment = Alignment.Center
                                ) {
                                    val cover = vm.coverUrlForBook(book)
                                    if (cover != null) {
                                        AsyncImage(
                                            model = cover,
                                            contentDescription = book.title,
                                            contentScale = ContentScale.Crop,
                                            modifier = Modifier.fillMaxSize()
                                        )
                                    } else {
                                        Icon(
                                            Icons.AutoMirrored.Outlined.MenuBook,
                                            contentDescription = null,
                                            tint = CyberGlow,
                                            modifier = Modifier.size(34.dp)
                                        )
                                    }
                                    // Subtle book spine edge highlight
                                    Box(
                                        modifier = Modifier
                                            .align(Alignment.CenterStart)
                                            .fillMaxHeight()
                                            .width(4.dp)
                                            .background(Color.Black.copy(alpha = 0.28f))
                                    )
                                }

                                Column(modifier = Modifier.weight(1f), verticalArrangement = Arrangement.spacedBy(6.dp)) {
                                    Row(horizontalArrangement = Arrangement.spacedBy(6.dp)) {
                                        Surface(
                                            shape = RoundedCornerShape(6.dp),
                                            color = CyberGlow.copy(alpha = 0.2f),
                                            border = BorderStroke(1.dp, CyberGlow.copy(alpha = 0.5f))
                                        ) {
                                            Text(
                                                book.category.ifBlank { "Uncategorized" },
                                                style = MonoMetricStyle.copy(fontSize = 10.sp),
                                                color = CyberGlow,
                                                modifier = Modifier.padding(horizontal = 7.dp, vertical = 2.dp)
                                            )
                                        }
                                        Surface(
                                            shape = RoundedCornerShape(6.dp),
                                            color = Color.White.copy(alpha = 0.12f)
                                        ) {
                                            Text(
                                                formatExt,
                                                style = MonoMetricStyle.copy(fontSize = 10.sp),
                                                color = Color.White,
                                                modifier = Modifier.padding(horizontal = 6.dp, vertical = 2.dp)
                                            )
                                        }
                                    }

                                    Text(
                                        book.title,
                                        style = MaterialTheme.typography.titleLarge.copy(fontFamily = FontFamily.Serif),
                                        color = Color.White,
                                        maxLines = 3,
                                        overflow = TextOverflow.Ellipsis
                                    )
                                    Text(
                                        book.author,
                                        style = MaterialTheme.typography.bodyMedium,
                                        color = Color.White.copy(alpha = 0.85f)
                                    )

                                    if (book.series.isNotBlank()) {
                                        val idxTxt = if (book.seriesIndex > 0f) " · #${book.seriesIndex.toString().removeSuffix(".0")}" else ""
                                        Text(
                                            "${book.series}$idxTxt",
                                            style = MaterialTheme.typography.labelMedium,
                                            color = CyberGlow
                                        )
                                    }

                                    Spacer(Modifier.height(2.dp))
                                    LinearProgressIndicator(
                                        progress = { (book.progressPct / 100f).coerceIn(0f, 1f) },
                                        modifier = Modifier.fillMaxWidth().height(6.dp).clip(RoundedCornerShape(4.dp)),
                                        color = CyberGlow,
                                        trackColor = Color.White.copy(alpha = 0.18f)
                                    )
                                    Row(
                                        modifier = Modifier.fillMaxWidth(),
                                        horizontalArrangement = Arrangement.SpaceBetween
                                    ) {
                                        Text(
                                            if (book.finished) "FINISHED · 100%" else "${book.progressPct}% READ",
                                            style = MonoMetricStyle,
                                            color = CyberGlow
                                        )
                                        Text(
                                            formatDuration(book.readingSeconds),
                                            style = MonoMetricStyle,
                                            color = Color.White.copy(alpha = 0.8f)
                                        )
                                    }
                                }
                            }

                            // E-Reader & Cache Telemetry Strip
                            Row(
                                modifier = Modifier.fillMaxWidth(),
                                horizontalArrangement = Arrangement.spacedBy(8.dp)
                            ) {
                                HeroStatChip(
                                    label = "PAGES",
                                    value = if (book.pageCount > 0) "${book.pageCount}" else "—",
                                    modifier = Modifier.weight(1f)
                                )
                                HeroStatChip(
                                    label = "CLIPS",
                                    value = "${bookClippings.size}",
                                    modifier = Modifier.weight(1f)
                                )
                                HeroStatChip(
                                    label = "COVER",
                                    value = if (hasLocalCover) "CACHED" else if (book.coverUrl.isNotBlank()) "WEB" else "NONE",
                                    modifier = Modifier.weight(1f)
                                )
                                HeroStatChip(
                                    label = "KOSYNC",
                                    value = if (book.syncedToServer) "SYNCED" else "LOCAL",
                                    modifier = Modifier.weight(1f)
                                )
                            }

                            // Primary Action Row
                            Row(
                                modifier = Modifier.fillMaxWidth(),
                                horizontalArrangement = Arrangement.spacedBy(8.dp)
                            ) {
                                Button(
                                    onClick = { vm.enrichMetadata(book.relPath, preferReaderRefresh = true) },
                                    colors = ButtonDefaults.buttonColors(containerColor = CyberGlow, contentColor = InkBlack),
                                    shape = RoundedCornerShape(10.dp),
                                    modifier = Modifier.weight(1.25f)
                                ) {
                                    Icon(Icons.Outlined.AutoAwesome, contentDescription = null, modifier = Modifier.size(16.dp))
                                    Spacer(Modifier.width(5.dp))
                                    Text("Sync Reader Meta", maxLines = 1)
                                }
                                OutlinedButton(
                                    onClick = { showEditForm = true },
                                    border = BorderStroke(1.dp, CyberGlow.copy(alpha = 0.6f)),
                                    shape = RoundedCornerShape(10.dp),
                                    modifier = Modifier.weight(1f)
                                ) {
                                    Icon(Icons.Outlined.Edit, contentDescription = null, tint = Color.White, modifier = Modifier.size(16.dp))
                                    Spacer(Modifier.width(5.dp))
                                    Text("Edit Form", color = Color.White, maxLines = 1)
                                }
                            }
                        }
                    }
                }
            }

            // 2. Book Form (Structured Metadata Sheet)
            item {
                Surface(
                    shape = RoundedCornerShape(16.dp),
                    color = CardWhite,
                    border = BorderStroke(1.dp, BorderGray),
                    modifier = Modifier.fillMaxWidth()
                ) {
                    Column(
                        modifier = Modifier.padding(14.dp),
                        verticalArrangement = Arrangement.spacedBy(10.dp)
                    ) {
                        Row(
                            modifier = Modifier.fillMaxWidth(),
                            horizontalArrangement = Arrangement.SpaceBetween,
                            verticalAlignment = Alignment.CenterVertically
                        ) {
                            Column {
                                Text("Book Form & Bibliographic Details", style = MaterialTheme.typography.titleMedium)
                                Text(
                                    "Reader metadata preferred · Online fills missing fields & syncs back",
                                    style = MaterialTheme.typography.labelSmall,
                                    color = MutedGray
                                )
                            }
                            TextButton(onClick = { showEditForm = true }) {
                                Text("Edit", color = AvocadoSage)
                            }
                        }

                        Row(modifier = Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                            MetaCell("Writer / Author", book.author.ifBlank { "—" }, Modifier.weight(1f))
                            MetaCell("Total Pages", if (book.pageCount > 0) "${book.pageCount} pages" else "—", Modifier.weight(1f))
                        }
                        Row(modifier = Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                            MetaCell("ISBN Code", book.isbn.ifBlank { "—" }, Modifier.weight(1f), mono = true)
                            MetaCell("Publisher", book.publisher.ifBlank { "—" }, Modifier.weight(1f))
                        }
                        Row(modifier = Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                            MetaCell("Published Year", book.publishYear.ifBlank { "—" }, Modifier.weight(1f))
                            MetaCell("Language", book.language.ifBlank { "—" }.uppercase(), Modifier.weight(1f))
                        }
                        Row(modifier = Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                            val seriesVal = if (book.series.isNotBlank()) {
                                book.series + if (book.seriesIndex > 0f) " #${book.seriesIndex.toString().removeSuffix(".0")}" else ""
                            } else "Standalone"
                            MetaCell("Series", seriesVal, Modifier.weight(1f))
                            MetaCell("File Size", formatBytes(book.sizeBytes) + " · $formatExt", Modifier.weight(1f), mono = true)
                        }

                        if (book.genresCsv.isNotBlank()) {
                            LazyRow(horizontalArrangement = Arrangement.spacedBy(6.dp)) {
                                items(book.genresCsv.split(',').map { it.trim() }.filter { it.isNotBlank() }) { g ->
                                    Surface(shape = RoundedCornerShape(8.dp), color = AvocadoSoft) {
                                        Text(
                                            g,
                                            style = MaterialTheme.typography.labelSmall,
                                            color = InkBlack,
                                            modifier = Modifier.padding(horizontal = 9.dp, vertical = 4.dp)
                                        )
                                    }
                                }
                            }
                        }

                        if (book.description.isNotBlank()) {
                            HorizontalDivider(color = BorderGray)
                            Text("Synopsis", style = MaterialTheme.typography.labelLarge, color = AvocadoSage)
                            Text(book.description, style = MaterialTheme.typography.bodyMedium, color = InkBlack)
                        }
                    }
                }
            }

            // 3. Category & Series Assignment Card
            item {
                Surface(
                    shape = RoundedCornerShape(16.dp),
                    color = CardWhite,
                    border = BorderStroke(1.dp, BorderGray),
                    modifier = Modifier.fillMaxWidth()
                ) {
                    Column(modifier = Modifier.padding(14.dp), verticalArrangement = Arrangement.spacedBy(10.dp)) {
                        Text("Category & Shelf Organization", style = MaterialTheme.typography.titleMedium)
                        CategoryDropdownSelector(
                            selectedCategory = categoryInput,
                            availableCategories = availableCategories,
                            onSelectCategory = { categoryInput = it },
                            onCreateCategory = { vm.createCategory(it) },
                            label = "Reader Library Category"
                        )
                        Row(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                            OutlinedTextField(
                                value = seriesInput,
                                onValueChange = { seriesInput = it },
                                label = { Text("Series Name") },
                                singleLine = true,
                                modifier = Modifier.weight(1.5f)
                            )
                            OutlinedTextField(
                                value = seriesIdxInput,
                                onValueChange = { seriesIdxInput = it },
                                label = { Text("#") },
                                singleLine = true,
                                modifier = Modifier.weight(0.6f)
                            )
                        }
                        Button(
                            onClick = {
                                vm.assignCategory(
                                    relPath = book.relPath,
                                    category = categoryInput,
                                    series = seriesInput,
                                    seriesIndex = seriesIdxInput.toFloatOrNull() ?: 0f
                                )
                            },
                            colors = ButtonDefaults.buttonColors(containerColor = InkBlack),
                            shape = RoundedCornerShape(11.dp),
                            modifier = Modifier.fillMaxWidth()
                        ) {
                            Icon(Icons.Outlined.CheckCircle, contentDescription = null, modifier = Modifier.size(17.dp))
                            Spacer(Modifier.width(6.dp))
                            Text("Save Category & Sync to E-Reader")
                        }
                    }
                }
            }

            // 4. E-Reader Form & Cross-Sync Management
            item {
                Surface(
                    shape = RoundedCornerShape(16.dp),
                    color = CardWhite,
                    border = BorderStroke(1.dp, BorderGray),
                    modifier = Modifier.fillMaxWidth()
                ) {
                    Column(modifier = Modifier.padding(14.dp), verticalArrangement = Arrangement.spacedBy(10.dp)) {
                        Text("E-Reader Storage & Cross-Sync", style = MaterialTheme.typography.titleMedium)
                        Surface(shape = RoundedCornerShape(10.dp), color = SurfaceWarm, modifier = Modifier.fillMaxWidth()) {
                            Column(modifier = Modifier.padding(10.dp), verticalArrangement = Arrangement.spacedBy(4.dp)) {
                                Text("SD Path: /books/${book.relPath}", style = MonoMetricStyle, color = InkBlack)
                                Text(
                                    "Offline Cache: ${if (hasLocalCover) "Cover cached" else "No cover cached"} · ${if (book.metadataFetchedAt > 0L) "Metadata cached" else "Pending fetch"}",
                                    style = MaterialTheme.typography.labelSmall,
                                    color = AvocadoSage
                                )
                                Text(
                                    "Bookmarks: ${book.bookmarkCount} · Highlights: ${book.highlightCount} · ${if (book.syncedToServer) "Synced with KoSync server" else "Not yet pushed to KoSync"}",
                                    style = MaterialTheme.typography.labelSmall,
                                    color = MutedGray
                                )
                            }
                        }
                        Row(horizontalArrangement = Arrangement.spacedBy(8.dp), modifier = Modifier.fillMaxWidth()) {
                            Button(
                                onClick = { vm.crossSyncAll() },
                                colors = ButtonDefaults.buttonColors(containerColor = AvocadoSage),
                                shape = RoundedCornerShape(10.dp),
                                modifier = Modifier.weight(1f)
                            ) {
                                Icon(Icons.Outlined.Sync, contentDescription = null, modifier = Modifier.size(16.dp))
                                Spacer(Modifier.width(5.dp))
                                Text("Cross-Sync Now")
                            }
                            OutlinedButton(
                                onClick = { showDeleteSyncConfirm = true },
                                border = BorderStroke(1.dp, MaterialTheme.colorScheme.error.copy(alpha = 0.6f)),
                                shape = RoundedCornerShape(10.dp),
                                modifier = Modifier.weight(1f)
                            ) {
                                Icon(Icons.Outlined.DeleteSweep, contentDescription = null, tint = MaterialTheme.colorScheme.error, modifier = Modifier.size(16.dp))
                                Spacer(Modifier.width(5.dp))
                                Text("Reset Sync", color = MaterialTheme.colorScheme.error)
                            }
                        }
                    }
                }
            }

            // 5. Book Clippings
            item {
                Text("Clippings (${bookClippings.size})", style = MaterialTheme.typography.titleMedium)
            }

            if (bookClippings.isEmpty()) {
                item {
                    Surface(
                        shape = RoundedCornerShape(14.dp),
                        color = SurfaceWarm,
                        border = BorderStroke(1.dp, BorderGray),
                        modifier = Modifier.fillMaxWidth()
                    ) {
                        Text(
                            "No clippings yet for this book. Select text on your Metalio E-Ink 4 Plus and tap Clip, then sync.",
                            style = MaterialTheme.typography.bodySmall,
                            color = MutedGray,
                            modifier = Modifier.padding(14.dp)
                        )
                    }
                }
            } else {
                items(bookClippings, key = { it.id }) { clip ->
                    Surface(
                        shape = RoundedCornerShape(14.dp),
                        color = CardWhite,
                        border = BorderStroke(1.dp, BorderGray),
                        modifier = Modifier.fillMaxWidth()
                    ) {
                        Column(modifier = Modifier.padding(12.dp), verticalArrangement = Arrangement.spacedBy(6.dp)) {
                            Row(
                                modifier = Modifier.fillMaxWidth(),
                                horizontalArrangement = Arrangement.SpaceBetween,
                                verticalAlignment = Alignment.CenterVertically
                            ) {
                                Surface(shape = RoundedCornerShape(6.dp), color = AvocadoSoft) {
                                    Text(
                                        "Ch ${clip.chapterIdx + 1} · p.${clip.pageIdx + 1}",
                                        style = MonoMetricStyle,
                                        color = InkBlack,
                                        modifier = Modifier.padding(horizontal = 7.dp, vertical = 2.dp)
                                    )
                                }
                                Row {
                                    IconButton(
                                        onClick = {
                                            val cm = ctx.getSystemService(Context.CLIPBOARD_SERVICE) as ClipboardManager
                                            cm.setPrimaryClip(ClipData.newPlainText("Clipping", clip.text))
                                        },
                                        modifier = Modifier.size(30.dp)
                                    ) {
                                        Icon(Icons.Outlined.ContentCopy, contentDescription = "Copy", modifier = Modifier.size(16.dp))
                                    }
                                    IconButton(onClick = { vm.deleteClipping(clip) }, modifier = Modifier.size(30.dp)) {
                                        Icon(Icons.Outlined.DeleteOutline, contentDescription = "Delete", tint = MaterialTheme.colorScheme.error, modifier = Modifier.size(16.dp))
                                    }
                                }
                            }
                            Text(
                                "“${clip.text}”",
                                style = MaterialTheme.typography.bodyMedium.copy(fontFamily = FontFamily.Serif),
                                color = InkBlack
                            )
                            if (clip.note.isNotBlank()) {
                                Surface(shape = RoundedCornerShape(8.dp), color = OchreSoft) {
                                    Text(
                                        "Note: ${clip.note}",
                                        style = MaterialTheme.typography.bodySmall,
                                        color = OchreAccent,
                                        modifier = Modifier.padding(horizontal = 8.dp, vertical = 4.dp)
                                    )
                                }
                            }
                        }
                    }
                }
            }
        }
    }
}

@Composable
private fun HeroStatChip(label: String, value: String, modifier: Modifier = Modifier) {
    Surface(
        modifier = modifier,
        shape = RoundedCornerShape(10.dp),
        color = Color.White.copy(alpha = 0.09f),
        border = BorderStroke(1.dp, Color.White.copy(alpha = 0.14f))
    ) {
        Column(
            modifier = Modifier.padding(horizontal = 6.dp, vertical = 6.dp),
            horizontalAlignment = Alignment.CenterHorizontally
        ) {
            Text(label, style = MonoMetricStyle.copy(fontSize = 9.sp), color = Color.White.copy(alpha = 0.65f))
            Text(value, style = MonoMetricStyle.copy(fontSize = 11.5.sp), color = CyberGlow, maxLines = 1)
        }
    }
}

@Composable
private fun MetaCell(label: String, value: String, modifier: Modifier = Modifier, mono: Boolean = false) {
    Surface(
        modifier = modifier,
        shape = RoundedCornerShape(10.dp),
        color = SurfaceWarm,
        border = BorderStroke(1.dp, BorderGray.copy(alpha = 0.7f))
    ) {
        Column(modifier = Modifier.padding(horizontal = 10.dp, vertical = 8.dp), verticalArrangement = Arrangement.spacedBy(2.dp)) {
            Text(label, style = MaterialTheme.typography.labelSmall, color = MutedGray)
            Text(
                value,
                style = if (mono) MonoMetricStyle.copy(fontSize = 12.sp) else MaterialTheme.typography.labelLarge,
                color = InkBlack,
                maxLines = 2,
                overflow = TextOverflow.Ellipsis
            )
        }
    }
}

@Composable
private fun EditBookMetadataDialog(
    book: BookEntity,
    availableCategories: List<String>,
    onCreateCategory: (String) -> Unit,
    onSave: (
        title: String, author: String, category: String, series: String, seriesIndex: Float,
        publisher: String, publishYear: String, isbn: String, language: String,
        pageCount: Int, genresCsv: String, description: String
    ) -> Unit,
    onDismiss: () -> Unit
) {
    var title by remember { mutableStateOf(book.title) }
    var author by remember { mutableStateOf(book.author) }
    var category by remember { mutableStateOf(book.category.ifBlank { "Uncategorized" }) }
    var series by remember { mutableStateOf(book.series) }
    var seriesIdx by remember { mutableStateOf(if (book.seriesIndex > 0f) book.seriesIndex.toString() else "") }
    var publisher by remember { mutableStateOf(book.publisher) }
    var year by remember { mutableStateOf(book.publishYear) }
    var isbn by remember { mutableStateOf(book.isbn) }
    var lang by remember { mutableStateOf(book.language) }
    var pages by remember { mutableStateOf(if (book.pageCount > 0) book.pageCount.toString() else "") }
    var genres by remember { mutableStateOf(book.genresCsv) }
    var desc by remember { mutableStateOf(book.description) }

    AlertDialog(
        onDismissRequest = onDismiss,
        icon = { Icon(Icons.Outlined.EditNote, contentDescription = null, tint = AvocadoSage) },
        title = { Text("Edit Book Metadata") },
        text = {
            LazyColumn(
                modifier = Modifier.heightIn(max = 380.dp),
                verticalArrangement = Arrangement.spacedBy(8.dp)
            ) {
                item {
                    OutlinedTextField(value = title, onValueChange = { title = it }, label = { Text("Title") }, singleLine = true, modifier = Modifier.fillMaxWidth())
                }
                item {
                    OutlinedTextField(value = author, onValueChange = { author = it }, label = { Text("Writer / Author") }, singleLine = true, modifier = Modifier.fillMaxWidth())
                }
                item {
                    CategoryDropdownSelector(
                        selectedCategory = category,
                        availableCategories = availableCategories,
                        onSelectCategory = { category = it },
                        onCreateCategory = onCreateCategory,
                        label = "Category"
                    )
                }
                item {
                    Row(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                        OutlinedTextField(value = series, onValueChange = { series = it }, label = { Text("Series") }, singleLine = true, modifier = Modifier.weight(1.4f))
                        OutlinedTextField(value = seriesIdx, onValueChange = { seriesIdx = it }, label = { Text("#") }, singleLine = true, modifier = Modifier.weight(0.6f))
                    }
                }
                item {
                    Row(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                        OutlinedTextField(value = pages, onValueChange = { pages = it.filter(Char::isDigit) }, label = { Text("Pages") }, singleLine = true, modifier = Modifier.weight(1f))
                        OutlinedTextField(value = year, onValueChange = { year = it }, label = { Text("Year") }, singleLine = true, modifier = Modifier.weight(1f))
                    }
                }
                item {
                    Row(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                        OutlinedTextField(value = isbn, onValueChange = { isbn = it }, label = { Text("ISBN") }, singleLine = true, modifier = Modifier.weight(1.4f))
                        OutlinedTextField(value = lang, onValueChange = { lang = it }, label = { Text("Lang") }, singleLine = true, modifier = Modifier.weight(0.6f))
                    }
                }
                item {
                    OutlinedTextField(value = publisher, onValueChange = { publisher = it }, label = { Text("Publisher") }, singleLine = true, modifier = Modifier.fillMaxWidth())
                }
                item {
                    OutlinedTextField(value = genres, onValueChange = { genres = it }, label = { Text("Genres (comma-separated)") }, singleLine = true, modifier = Modifier.fillMaxWidth())
                }
                item {
                    OutlinedTextField(value = desc, onValueChange = { desc = it }, label = { Text("Synopsis / Description") }, minLines = 3, maxLines = 5, modifier = Modifier.fillMaxWidth())
                }
            }
        },
        confirmButton = {
            Button(
                onClick = {
                    onSave(
                        title, author, category, series, seriesIdx.toFloatOrNull() ?: 0f,
                        publisher, year, isbn, lang, pages.toIntOrNull() ?: 0, genres, desc
                    )
                },
                colors = ButtonDefaults.buttonColors(containerColor = InkBlack)
            ) { Text("Save to App & Reader") }
        },
        dismissButton = { TextButton(onClick = onDismiss) { Text("Cancel") } }
    )
}

private fun formatDuration(sec: Long): String {
    val m = sec / 60
    val h = m / 60
    return if (h > 0) "${h}h ${m % 60}m" else "${m}m"
}

private fun formatBytes(bytes: Long): String = when {
    bytes <= 0L -> "—"
    bytes < 1024 * 1024 -> "${bytes / 1024} KB"
    else -> String.format("%.1f MB", bytes / (1024.0 * 1024.0))
}
