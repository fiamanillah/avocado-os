package com.avocado.companion.ui.screens

import androidx.activity.compose.BackHandler
import androidx.compose.foundation.background
import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.PaddingValues
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.WindowInsets
import androidx.compose.foundation.layout.asPaddingValues
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.navigationBars
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.items
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.automirrored.outlined.ArrowBack
import androidx.compose.material.icons.automirrored.outlined.MenuBook
import androidx.compose.material.icons.outlined.AutoAwesome
import androidx.compose.material.icons.outlined.DeleteOutline
import androidx.compose.material.icons.outlined.Edit
import androidx.compose.material.icons.outlined.Sync
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.text.font.FontFamily
import androidx.compose.ui.text.font.FontStyle
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import com.avocado.companion.data.local.BookEntity
import com.avocado.companion.data.local.CategoryEntity
import com.avocado.companion.data.local.ClippingEntity
import com.avocado.companion.ui.MainViewModel
import com.avocado.companion.ui.components.BookCover
import com.avocado.companion.ui.components.ButtonStyle
import com.avocado.companion.ui.components.CardTone
import com.avocado.companion.ui.components.CategoryPicker
import com.avocado.companion.ui.components.Eyebrow
import com.avocado.companion.ui.components.FolioButton
import com.avocado.companion.ui.components.FolioCard
import com.avocado.companion.ui.components.FolioDialog
import com.avocado.companion.ui.components.IconAction
import com.avocado.companion.ui.components.MetaItem
import com.avocado.companion.ui.components.ProgressLine
import com.avocado.companion.ui.components.SectionLabel
import com.avocado.companion.ui.components.Space
import com.avocado.companion.ui.components.StatTile
import com.avocado.companion.ui.components.Tag
import com.avocado.companion.ui.theme.Folio

@Composable
fun BookDetailScreen(
    vm: MainViewModel,
    book: BookEntity,
    categories: List<CategoryEntity>,
    allBooks: List<BookEntity>,
    allClippings: List<ClippingEntity>,
    isConnected: Boolean,
    onRead: () -> Unit,
    onOpenClip: (ClippingEntity) -> Unit = {},
    onBack: () -> Unit
) {
    BackHandler(onBack = onBack)

    LaunchedEffect(book.relPath, isConnected) {
        if (isConnected && book.localCoverPath.isBlank()) {
            vm.ensureBookCoverIfMissing(book)
        }
    }

    var showEditDialog by remember { mutableStateOf(false) }
    var showDeleteSyncConfirm by remember { mutableStateOf(false) }

    val availableCategories = remember(categories, allBooks, book) {
        val fromStore = categories.map { it.name.trim() }.filter { it.isNotEmpty() }
        val fromBooks = allBooks.map { it.category.trim() }.filter { it.isNotEmpty() }
        (listOf("Uncategorized") + fromStore + fromBooks + listOf(book.category)).distinct().sorted()
    }

    val bookClippings = remember(allClippings, book) {
        allClippings.filter {
            it.bookRelPath == book.relPath ||
                (it.bookRelPath.isBlank() && book.title.isNotBlank() && it.bookTitle.equals(book.title, ignoreCase = true))
        }
    }

    if (showEditDialog) {
        EditBookMetadataDialog(
            book = book,
            availableCategories = availableCategories,
            onCreateCategory = { vm.createCategory(it) },
            onSave = { t, a, c, s, si, pub, yr, isbn, lang, pgs, g, d ->
                vm.saveBookMetadata(
                    relPath = book.relPath,
                    title = t,
                    author = a,
                    category = c,
                    series = s,
                    seriesIndex = si,
                    publisher = pub,
                    publishYear = yr,
                    isbn = isbn,
                    language = lang,
                    pageCount = pgs,
                    genresCsv = g,
                    description = d
                )
                showEditDialog = false
            },
            onDismiss = { showEditDialog = false }
        )
    }

    if (showDeleteSyncConfirm) {
        FolioDialog(
            title = "Reset reading sync?",
            eyebrow = "Danger Zone",
            danger = true,
            onDismiss = { showDeleteSyncConfirm = false },
            confirmLabel = "Reset Sync",
            onConfirm = {
                showDeleteSyncConfirm = false
                vm.deleteBookSync(book)
            }
        ) {
            Text(
                "Removes reading progress, bookmarks, and .pos/.sdr sync state for “${book.title}” on the e-reader and KoSync. The book file itself is kept.",
                style = MaterialTheme.typography.bodyMedium,
                color = Folio.InkSoft
            )
        }
    }

    Column(modifier = Modifier.fillMaxSize().background(Folio.Paper)) {
        // Top navigation bar
        Row(
            modifier = Modifier
                .fillMaxWidth()
                .padding(horizontal = Space.gutter, vertical = Space.md),
            horizontalArrangement = Arrangement.SpaceBetween,
            verticalAlignment = Alignment.CenterVertically
        ) {
            IconAction(Icons.AutoMirrored.Outlined.ArrowBack, "Back", onBack)
            Eyebrow(book.fileName.substringAfterLast('.', "BOOK"), color = Folio.Leaf)
            Row(horizontalArrangement = Arrangement.spacedBy(Space.xs)) {
                IconAction(
                    Icons.Outlined.AutoAwesome,
                    "Enrich metadata",
                    { vm.enrichMetadata(book.relPath, preferReaderRefresh = true) }
                )
                IconAction(Icons.Outlined.Edit, "Edit metadata", { showEditDialog = true })
            }
        }

        val navBottom = WindowInsets.navigationBars.asPaddingValues().calculateBottomPadding()
        LazyColumn(
            modifier = Modifier.fillMaxSize(),
            contentPadding = PaddingValues(
                start = Space.gutter,
                end = Space.gutter,
                top = Space.xs,
                bottom = Space.xxl + navBottom
            ),
            verticalArrangement = Arrangement.spacedBy(Space.md)
        ) {
            // Hero cover + title + progress
            item {
                FolioCard(tone = CardTone.Ink, modifier = Modifier.fillMaxWidth()) {
                    Row(
                        modifier = Modifier.fillMaxWidth(),
                        horizontalArrangement = Arrangement.spacedBy(Space.lg),
                        verticalAlignment = Alignment.Top
                    ) {
                        BookCover(
                            model = vm.coverUrlForBook(book),
                            title = book.title,
                            author = book.author,
                            progress = if (book.progressPct > 0) book.progressPct / 100f else null,
                            modifier = Modifier.width(108.dp)
                        )
                        Column(
                            modifier = Modifier.weight(1f),
                            verticalArrangement = Arrangement.spacedBy(Space.sm)
                        ) {
                            Row(horizontalArrangement = Arrangement.spacedBy(Space.xs)) {
                                Tag(
                                    text = when {
                                        book.finished || book.progressPct >= 100 -> "Finished"
                                        book.progressPct > 0 -> "Reading"
                                        else -> "Unread"
                                    },
                                    color = Folio.Ink,
                                    bg = Folio.Lime
                                )
                                if (book.syncedToServer) {
                                    Tag("KoSync", color = Folio.OnInk, bg = Folio.OnInk.copy(alpha = 0.16f))
                                }
                            }
                            Text(
                                text = book.title,
                                style = MaterialTheme.typography.headlineSmall,
                                color = Folio.OnInk,
                                maxLines = 3,
                                overflow = TextOverflow.Ellipsis
                            )
                            Text(
                                text = book.author.ifBlank { "Unknown Author" },
                                style = MaterialTheme.typography.bodyMedium,
                                color = Folio.OnInkFaint,
                                maxLines = 2,
                                overflow = TextOverflow.Ellipsis
                            )
                        }
                    }

                    ProgressLine(
                        progress = (book.progressPct / 100f).coerceIn(0f, 1f),
                        onInk = true
                    )

                    Row(Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.spacedBy(Space.md)) {
                        StatTile("Progress", "${book.progressPct}%", modifier = Modifier.weight(1f), onInk = true)
                        StatTile("Time", formatDuration(book.readingSeconds), modifier = Modifier.weight(1f), onInk = true)
                        StatTile("Notes", "${book.highlightCount}", modifier = Modifier.weight(1f), onInk = true)
                    }
                }
            }

            // Primary Read CTA + Category picker & action buttons
            item {
                val hasLocal = book.localFilePath.isNotBlank() && java.io.File(book.localFilePath).exists()
                val readLabel = when {
                    hasLocal && book.progressPct > 0 -> "Continue Reading (${book.progressPct}%)"
                    hasLocal -> "Read Offline in App"
                    isConnected -> "Download & Read in App"
                    else -> "Read in App (Cache via Sync)"
                }
                FolioCard(modifier = Modifier.fillMaxWidth()) {
                    FolioButton(
                        text = readLabel,
                        icon = Icons.AutoMirrored.Outlined.MenuBook,
                        style = ButtonStyle.Primary,
                        onClick = onRead,
                        modifier = Modifier.fillMaxWidth()
                    )
                    Row(horizontalArrangement = Arrangement.spacedBy(Space.xs)) {
                        if (hasLocal) Tag("Cached Offline", color = Folio.Leaf, bg = Folio.LeafWash)
                        if (book.pendingUploadToDevice) Tag("Queued for Reader", color = Folio.Clay, bg = Folio.ClayWash)
                        if (book.pendingProgressSync) Tag("Progress Pending Sync", color = Folio.Leaf, bg = Folio.LeafWash)
                    }
                    CategoryPicker(
                        selected = book.category.ifBlank { "Uncategorized" },
                        options = availableCategories,
                        label = "Collection / Category",
                        onSelect = { cat ->
                            vm.assignCategory(book.relPath, cat, book.series, book.seriesIndex)
                        },
                        onCreate = { vm.createCategory(it) }
                    )
                    Row(Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.spacedBy(Space.sm)) {
                        FolioButton(
                            text = "Enrich",
                            icon = Icons.Outlined.AutoAwesome,
                            style = ButtonStyle.Secondary,
                            onClick = { vm.enrichMetadata(book.relPath, preferReaderRefresh = true) },
                            modifier = Modifier.weight(1f),
                            compact = true
                        )
                        FolioButton(
                            text = "Edit",
                            icon = Icons.Outlined.Edit,
                            style = ButtonStyle.Secondary,
                            onClick = { showEditDialog = true },
                            modifier = Modifier.weight(1f),
                            compact = true
                        )
                        FolioButton(
                            text = "Reset Sync",
                            icon = Icons.Outlined.DeleteOutline,
                            style = ButtonStyle.Danger,
                            onClick = { showDeleteSyncConfirm = true },
                            modifier = Modifier.weight(1f),
                            compact = true
                        )
                    }
                }
            }

            // Metadata details grid
            item {
                SectionLabel("Edition Details")
                FolioCard(modifier = Modifier.fillMaxWidth()) {
                    Row(Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.spacedBy(Space.md)) {
                        MetaItem("Pages", if (book.pageCount > 0) "${book.pageCount}" else "—", Modifier.weight(1f))
                        MetaItem("Year", book.publishYear, Modifier.weight(1f))
                        MetaItem("Language", book.language.uppercase(), Modifier.weight(1f))
                    }
                    Row(Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.spacedBy(Space.md)) {
                        MetaItem("Publisher", book.publisher, Modifier.weight(1f))
                        MetaItem("ISBN", book.isbn, Modifier.weight(1f))
                    }
                    Row(Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.spacedBy(Space.md)) {
                        val seriesText = if (book.series.isNotBlank()) {
                            if (book.seriesIndex > 0f) "${book.series} #${book.seriesIndex}" else book.series
                        } else "—"
                        MetaItem("Series", seriesText, Modifier.weight(1f))
                        MetaItem("File Size", formatBytes(book.sizeBytes), Modifier.weight(1f))
                    }
                    if (book.genresCsv.isNotBlank()) {
                        MetaItem("Genres", book.genresCsv)
                    }
                    MetaItem("Device Path", book.relPath)
                }
            }

            if (book.description.isNotBlank()) {
                item {
                    SectionLabel("Synopsis")
                    FolioCard(modifier = Modifier.fillMaxWidth()) {
                        Text(
                            text = book.description,
                            style = MaterialTheme.typography.bodyMedium,
                            color = Folio.InkSoft
                        )
                    }
                }
            }

            // Book highlights
            item {
                SectionLabel(
                    text = "Highlights (${bookClippings.size})",
                    actionLabel = "Sync",
                    onAction = { vm.crossSyncAll() }
                )
            }

            if (bookClippings.isEmpty()) {
                item {
                    FolioCard(tone = CardTone.Sunken, modifier = Modifier.fillMaxWidth()) {
                        Row(
                            Modifier.fillMaxWidth(),
                            horizontalArrangement = Arrangement.SpaceBetween,
                            verticalAlignment = Alignment.CenterVertically
                        ) {
                            Text(
                                "No highlights synced for this book yet.",
                                style = MaterialTheme.typography.bodySmall,
                                color = Folio.InkFaint
                            )
                            IconAction(Icons.Outlined.Sync, "Sync", { vm.crossSyncAll() })
                        }
                    }
                }
            } else {
                items(bookClippings, key = { it.id }) { clip ->
                    FolioCard(
                        modifier = Modifier
                            .fillMaxWidth()
                            .clip(MaterialTheme.shapes.large)
                            .clickable { onOpenClip(clip) }
                    ) {
                        Row(Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.spacedBy(Space.md)) {
                            Box(
                                modifier = Modifier
                                    .width(3.dp)
                                    .heightIn(min = 24.dp)
                                    .clip(RoundedCornerShape(2.dp))
                                    .background(Folio.Leaf)
                            )
                            Text(
                                text = "“${clip.text}”",
                                style = MaterialTheme.typography.bodyMedium.copy(fontFamily = FontFamily.Serif),
                                color = Folio.Ink,
                                modifier = Modifier.weight(1f)
                            )
                        }
                        if (clip.note.isNotBlank()) {
                            Text(
                                text = clip.note,
                                style = MaterialTheme.typography.bodySmall,
                                fontStyle = FontStyle.Italic,
                                color = Folio.InkSoft
                            )
                        }
                        Row(
                            Modifier.fillMaxWidth(),
                            horizontalArrangement = Arrangement.SpaceBetween,
                            verticalAlignment = Alignment.CenterVertically
                        ) {
                            Eyebrow("CH ${clip.chapterIdx + 1} · P.${clip.pageIdx + 1} · TAP TO OPEN", color = Folio.Leaf)
                            IconAction(
                                Icons.Outlined.DeleteOutline,
                                "Delete highlight",
                                tint = Folio.Clay,
                                onClick = { vm.deleteClipping(clip) }
                            )
                        }
                    }
                }
            }
        }
    }
}

private fun formatDuration(sec: Long): String = when {
    sec <= 0L -> "0m"
    sec < 3600L -> "${(sec / 60L).coerceAtLeast(1)}m"
    else -> "${sec / 3600L}h ${(sec % 3600L) / 60L}m"
}

private fun formatBytes(bytes: Long): String = when {
    bytes <= 0L -> "—"
    bytes < 1024L -> "${bytes}B"
    bytes < 1024L * 1024L -> "${bytes / 1024L} KB"
    else -> String.format("%.1f MB", bytes / (1024.0 * 1024.0))
}
