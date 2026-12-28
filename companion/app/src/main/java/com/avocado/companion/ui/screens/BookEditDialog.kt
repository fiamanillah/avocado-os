package com.avocado.companion.ui.screens

import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Modifier
import androidx.compose.ui.text.input.KeyboardType
import com.avocado.companion.data.local.BookEntity
import com.avocado.companion.ui.components.CategoryPicker
import com.avocado.companion.ui.components.FolioDialog
import com.avocado.companion.ui.components.FolioTextField
import com.avocado.companion.ui.components.Space

@Composable
internal fun EditBookMetadataDialog(
    book: BookEntity,
    availableCategories: List<String>,
    onCreateCategory: (String) -> Unit,
    onSave: (
        title: String,
        author: String,
        category: String,
        series: String,
        seriesIndex: Float,
        publisher: String,
        publishYear: String,
        isbn: String,
        language: String,
        pageCount: Int,
        genresCsv: String,
        description: String
    ) -> Unit,
    onDismiss: () -> Unit
) {
    var title by remember { mutableStateOf(book.title) }
    var author by remember { mutableStateOf(book.author) }
    var category by remember { mutableStateOf(book.category.ifBlank { "Uncategorized" }) }
    var series by remember { mutableStateOf(book.series) }
    var seriesIdx by remember { mutableStateOf(if (book.seriesIndex > 0f) book.seriesIndex.toString() else "") }
    var publisher by remember { mutableStateOf(book.publisher) }
    var publishYear by remember { mutableStateOf(book.publishYear) }
    var isbn by remember { mutableStateOf(book.isbn) }
    var language by remember { mutableStateOf(book.language) }
    var pageCount by remember { mutableStateOf(if (book.pageCount > 0) book.pageCount.toString() else "") }
    var genres by remember { mutableStateOf(book.genresCsv) }
    var description by remember { mutableStateOf(book.description) }

    FolioDialog(
        title = "Edit Book Details",
        eyebrow = "Metadata & Sync",
        onDismiss = onDismiss,
        confirmLabel = "Save",
        onConfirm = {
            onSave(
                title.trim(),
                author.trim(),
                category.trim().ifBlank { "Uncategorized" },
                series.trim(),
                seriesIdx.toFloatOrNull() ?: 0f,
                publisher.trim(),
                publishYear.trim(),
                isbn.trim(),
                language.trim(),
                pageCount.toIntOrNull() ?: 0,
                genres.trim(),
                description.trim()
            )
        }
    ) {
        FolioTextField(title, { title = it }, label = "Title")
        FolioTextField(author, { author = it }, label = "Author")
        CategoryPicker(
            selected = category,
            options = availableCategories,
            onSelect = { category = it },
            onCreate = onCreateCategory
        )
        Row(Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.spacedBy(Space.sm)) {
            FolioTextField(series, { series = it }, label = "Series", modifier = Modifier.weight(2f))
            FolioTextField(
                seriesIdx,
                { seriesIdx = it },
                label = "Book #",
                keyboardType = KeyboardType.Decimal,
                modifier = Modifier.weight(1f)
            )
        }
        Row(Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.spacedBy(Space.sm)) {
            FolioTextField(
                pageCount,
                { pageCount = it },
                label = "Pages",
                keyboardType = KeyboardType.Number,
                modifier = Modifier.weight(1f)
            )
            FolioTextField(
                publishYear,
                { publishYear = it },
                label = "Year",
                keyboardType = KeyboardType.Number,
                modifier = Modifier.weight(1f)
            )
            FolioTextField(language, { language = it }, label = "Lang", modifier = Modifier.weight(1f))
        }
        FolioTextField(publisher, { publisher = it }, label = "Publisher")
        FolioTextField(isbn, { isbn = it }, label = "ISBN")
        FolioTextField(genres, { genres = it }, label = "Genres (comma-separated)")
        FolioTextField(
            description,
            { description = it },
            label = "Description",
            singleLine = false,
            minLines = 3
        )
    }
}
