package com.avocado.companion.ui.screens.reader

import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.items
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.outlined.Search
import androidx.compose.material3.ExperimentalMaterial3Api
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.ModalBottomSheet
import androidx.compose.material3.Surface
import androidx.compose.material3.Text
import androidx.compose.material3.rememberModalBottomSheetState
import androidx.compose.runtime.Composable
import androidx.compose.runtime.DisposableEffect
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberCoroutineScope
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.text.SpanStyle
import androidx.compose.ui.text.buildAnnotatedString
import androidx.compose.ui.text.font.FontFamily
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import com.avocado.companion.engine.BookSearchHit
import com.avocado.companion.engine.EpubReaderEngine
import com.avocado.companion.engine.ParsedBook
import com.avocado.companion.ui.components.Eyebrow
import com.avocado.companion.ui.components.FolioButton
import com.avocado.companion.ui.components.SearchField
import com.avocado.companion.ui.components.Space
import com.avocado.companion.ui.theme.Folio
import kotlinx.coroutines.Job
import kotlinx.coroutines.launch

/**
 * Google Play Books-style In-Book Search bottom sheet with highlighted match snippets.
 */
@OptIn(ExperimentalMaterial3Api::class)
@Composable
internal fun ReaderSearchSheet(
    pb: ParsedBook,
    initialQuery: String = "",
    onJumpHit: (BookSearchHit) -> Unit,
    onDismiss: () -> Unit
) {
    val sheetState = rememberModalBottomSheetState(skipPartiallyExpanded = true)
    var query by remember { mutableStateOf(initialQuery) }
    var searching by remember { mutableStateOf(false) }
    var hits by remember { mutableStateOf<List<BookSearchHit>>(emptyList()) }
    var searchedOnce by remember { mutableStateOf(false) }
    var searchJob by remember { mutableStateOf<Job?>(null) }
    val scope = rememberCoroutineScope()

    fun runSearch() {
        val q = query.trim()
        if (q.length < 2) return
        searchJob?.cancel()
        searching = true
        searchJob = scope.launch {
            runCatching {
                hits = EpubReaderEngine.searchBook(pb, q)
                searchedOnce = true
            }
            searching = false
        }
    }

    LaunchedEffect(initialQuery) {
        if (initialQuery.trim().length >= 2) {
            runSearch()
        }
    }

    DisposableEffect(Unit) {
        onDispose { searchJob?.cancel() }
    }

    ModalBottomSheet(
        onDismissRequest = onDismiss,
        sheetState = sheetState,
        containerColor = Folio.Paper,
        scrimColor = Color.Black.copy(alpha = 0.25f)
    ) {
        Column(
            modifier = Modifier
                .fillMaxWidth()
                .padding(horizontal = Space.gutter, vertical = Space.xs),
            verticalArrangement = Arrangement.spacedBy(Space.sm)
        ) {
            Row(Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.SpaceBetween, verticalAlignment = Alignment.CenterVertically) {
                Column(Modifier.weight(1f)) {
                    Text("Search in Book", style = MaterialTheme.typography.titleMedium, color = Folio.Ink)
                    Eyebrow(pb.title, color = Folio.InkSoft)
                }
                if (searchedOnce && !searching) {
                    Eyebrow("${hits.size} matches", color = Folio.Leaf)
                }
            }

            Row(Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.spacedBy(Space.sm), verticalAlignment = Alignment.CenterVertically) {
                SearchField(
                    value = query,
                    onValueChange = { query = it },
                    placeholder = "Enter word or phrase…",
                    modifier = Modifier.weight(1f)
                )
                FolioButton(
                    text = if (searching) "…" else "Find",
                    icon = Icons.Outlined.Search,
                    loading = searching,
                    compact = true,
                    enabled = query.trim().length >= 2,
                    onClick = ::runSearch
                )
            }

            if (searchedOnce && hits.isEmpty() && !searching) {
                Text(
                    "No matches found for \"$query\".",
                    style = MaterialTheme.typography.bodySmall,
                    color = Folio.InkFaint,
                    modifier = Modifier.padding(vertical = Space.md)
                )
            } else if (hits.isNotEmpty()) {
                LazyColumn(
                    modifier = Modifier.fillMaxWidth().heightIn(max = 380.dp),
                    verticalArrangement = Arrangement.spacedBy(Space.xs)
                ) {
                    items(hits) { hit ->
                        val annotatedSnippet = remember(hit) {
                            buildAnnotatedString {
                                append(hit.snippet)
                                if (hit.matchStart >= 0 && hit.matchLength > 0 &&
                                    hit.matchStart + hit.matchLength <= hit.snippet.length
                                ) {
                                    addStyle(
                                        SpanStyle(
                                            fontWeight = FontWeight.Bold,
                                            background = HighlightInk.AMBER.tint.copy(alpha = 0.28f),
                                            color = Folio.Ink
                                        ),
                                        hit.matchStart,
                                        hit.matchStart + hit.matchLength
                                    )
                                }
                            }
                        }
                        Surface(
                            onClick = { onJumpHit(hit); onDismiss() },
                            shape = RoundedCornerShape(10.dp),
                            color = Folio.PaperSunken
                        ) {
                            Column(
                                Modifier.fillMaxWidth().padding(horizontal = 12.dp, vertical = 9.dp),
                                verticalArrangement = Arrangement.spacedBy(3.dp)
                            ) {
                                Eyebrow("${hit.chapterTitle} · PARA ${hit.paraIdx + 1}", color = Folio.Leaf)
                                Text(
                                    text = annotatedSnippet,
                                    style = MaterialTheme.typography.bodySmall.copy(fontFamily = FontFamily.Serif),
                                    color = Folio.Ink,
                                    maxLines = 3,
                                    overflow = TextOverflow.Ellipsis
                                )
                            }
                        }
                    }
                }
            }
            Spacer(Modifier.height(Space.sm))
        }
    }
}
