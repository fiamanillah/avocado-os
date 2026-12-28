package com.avocado.companion.ui.screens.library

import androidx.compose.foundation.ExperimentalFoundationApi
import androidx.compose.foundation.border
import androidx.compose.foundation.combinedClickable
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.automirrored.outlined.DriveFileMove
import androidx.compose.material.icons.automirrored.outlined.MenuBook
import androidx.compose.material.icons.outlined.CheckCircle
import androidx.compose.material3.Icon
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import com.avocado.companion.data.local.BookEntity
import com.avocado.companion.ui.components.BookCover
import com.avocado.companion.ui.components.ButtonStyle
import com.avocado.companion.ui.components.CardTone
import com.avocado.companion.ui.components.Eyebrow
import com.avocado.companion.ui.components.FolioButton
import com.avocado.companion.ui.components.FolioCard
import com.avocado.companion.ui.components.IconAction
import com.avocado.companion.ui.components.ProgressLine
import com.avocado.companion.ui.components.Space
import com.avocado.companion.ui.theme.Folio

@OptIn(ExperimentalFoundationApi::class)
@Composable
internal fun BookGridItem(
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
internal fun BookListItem(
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
            IconAction(Icons.AutoMirrored.Outlined.DriveFileMove, "Assign category", onClick = onQuickCategory)
        }
    }
}

@Composable
internal fun PaginationFooter(shown: Int, totalKnown: Int, isLoading: Boolean, onLoadMore: () -> Unit) {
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
