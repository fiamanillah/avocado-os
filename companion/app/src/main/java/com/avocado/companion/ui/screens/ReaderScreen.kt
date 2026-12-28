package com.avocado.companion.ui.screens

import androidx.activity.compose.BackHandler
import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.combinedClickable
import androidx.compose.foundation.ExperimentalFoundationApi
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.PaddingValues
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.items
import androidx.compose.foundation.lazy.itemsIndexed
import androidx.compose.foundation.lazy.rememberLazyListState
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.automirrored.outlined.ArrowBack
import androidx.compose.material.icons.automirrored.outlined.List
import androidx.compose.material.icons.automirrored.outlined.NavigateBefore
import androidx.compose.material.icons.automirrored.outlined.NavigateNext
import androidx.compose.material.icons.outlined.Sync
import androidx.compose.material.icons.outlined.TextFields
import androidx.compose.material3.CircularProgressIndicator
import androidx.compose.material3.HorizontalDivider
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Slider
import androidx.compose.material3.SliderDefaults
import androidx.compose.material3.Surface
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.DisposableEffect
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableFloatStateOf
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.runtime.snapshotFlow
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.platform.LocalClipboardManager
import androidx.compose.ui.text.AnnotatedString
import androidx.compose.ui.text.font.FontFamily
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.style.TextAlign
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import com.avocado.companion.data.local.BookEntity
import com.avocado.companion.data.local.ClippingEntity
import com.avocado.companion.engine.EpubReaderEngine
import com.avocado.companion.engine.ParsedBook
import com.avocado.companion.ui.MainViewModel
import com.avocado.companion.ui.components.ButtonStyle
import com.avocado.companion.ui.components.Eyebrow
import com.avocado.companion.ui.components.FolioButton
import com.avocado.companion.ui.components.FolioDialog
import com.avocado.companion.ui.components.FolioTextField
import com.avocado.companion.ui.components.IconAction
import com.avocado.companion.ui.components.ProgressLine
import com.avocado.companion.ui.components.Space
import com.avocado.companion.ui.components.Tag
import com.avocado.companion.ui.components.ToggleRow
import com.avocado.companion.ui.theme.Folio
import kotlinx.coroutines.flow.distinctUntilChanged

private enum class ReaderTheme(val label: String, val bg: Color, val fg: Color, val muted: Color, val bar: Color) {
    PAPER("Paper", Color(0xFFF6F4EE), Color(0xFF171A17), Color(0xFF6B6F68), Color(0xFFEDEAE0)),
    SEPIA("Sepia", Color(0xFFF2E8D5), Color(0xFF2B2116), Color(0xFF7B6B58), Color(0xFFE7DAC2)),
    NIGHT("Night", Color(0xFF141714), Color(0xFFE5EAE4), Color(0xFF939B93), Color(0xFF1D221E))
}

@OptIn(ExperimentalFoundationApi::class)
@Composable
fun ReaderScreen(
    vm: MainViewModel,
    book: BookEntity,
    bookClippings: List<ClippingEntity>,
    isConnected: Boolean,
    onBack: () -> Unit
) {
    val clipboard = LocalClipboardManager.current

    var parsedBook by remember(book.relPath) { mutableStateOf<ParsedBook?>(null) }
    var loadError by remember(book.relPath) { mutableStateOf<String?>(null) }
    var chapterIdx by remember(book.relPath) { mutableIntStateOf(book.chapterIdx) }
    var initialScrollPara by remember(book.relPath) { mutableIntStateOf(book.pageIdx) }

    var theme by remember { mutableStateOf(ReaderTheme.PAPER) }
    var fontSizeSp by remember { mutableFloatStateOf(18f) }
    var lineHeightMult by remember { mutableFloatStateOf(1.55f) }
    var useSerif by remember { mutableStateOf(true) }
    var showToc by remember { mutableStateOf(false) }
    var showTypo by remember { mutableStateOf(false) }
    var highlightTarget by remember { mutableStateOf<Pair<Int, String>?>(null) }
    var highlightNote by remember { mutableStateOf("") }

    val sessionStartMs = remember(book.relPath) { System.currentTimeMillis() }

    fun persistProgress(curCh: Int, curPara: Int, pushLive: Boolean) {
        val pb = parsedBook ?: return
        val pct = EpubReaderEngine.computeProgressPct(pb.chapters, curCh, curPara)
        val elapsedSec = ((System.currentTimeMillis() - sessionStartMs) / 1000L).coerceAtLeast(0L)
        vm.updateReaderProgress(
            relPath = book.relPath,
            pct = pct,
            chapterIdx = curCh,
            pageIdx = curPara,
            addSeconds = elapsedSec,
            pushToDevice = pushLive
        )
    }

    val listState = rememberLazyListState()

    BackHandler {
        persistProgress(chapterIdx, listState.firstVisibleItemIndex, pushLive = isConnected)
        onBack()
    }

    LaunchedEffect(book.relPath, book.localFilePath) {
        loadError = null
        val cached = vm.ensureBookCachedLocally(book)
        if (cached == null || !cached.exists()) {
            loadError = if (isConnected) {
                "Could not download book from your e-reader."
            } else {
                "Connect to your e-reader once to cache this book for offline reading."
            }
            return@LaunchedEffect
        }
        runCatching {
            EpubReaderEngine.loadBook(cached, book.title, book.author)
        }.onSuccess { pb ->
            parsedBook = pb
            val (initCh, initPara) = if (book.chapterIdx > 0 || book.pageIdx > 0) {
                book.chapterIdx.coerceIn(0, pb.chapters.lastIndex) to book.pageIdx.coerceAtLeast(0)
            } else if (book.progressPct > 0) {
                EpubReaderEngine.mapProgressPctToChapterPara(pb.chapters, book.progressPct)
            } else 0 to 0
            chapterIdx = initCh
            initialScrollPara = initPara
        }.onFailure {
            loadError = it.message ?: "Failed to parse book"
        }
    }

    LaunchedEffect(parsedBook, chapterIdx) {
        val pb = parsedBook ?: return@LaunchedEffect
        val cur = pb.chapters.getOrNull(chapterIdx) ?: return@LaunchedEffect
        val target = initialScrollPara.coerceIn(0, (cur.paragraphs.size - 1).coerceAtLeast(0))
        listState.scrollToItem(target)
        initialScrollPara = 0
    }

    LaunchedEffect(parsedBook, chapterIdx) {
        val pb = parsedBook ?: return@LaunchedEffect
        snapshotFlow { listState.firstVisibleItemIndex }
            .distinctUntilChanged()
            .collect { firstPara ->
                persistProgress(chapterIdx, firstPara, pushLive = false)
            }
    }

    DisposableEffect(book.relPath) {
        onDispose {
            if (parsedBook != null) {
                persistProgress(chapterIdx, listState.firstVisibleItemIndex, pushLive = isConnected)
            }
        }
    }

    val pb = parsedBook
    val currentChapter = pb?.chapters?.getOrNull(chapterIdx)
    val livePct = if (pb != null) {
        EpubReaderEngine.computeProgressPct(pb.chapters, chapterIdx, listState.firstVisibleItemIndex)
    } else book.progressPct

    if (showToc && pb != null) {
        FolioDialog(
            title = "Contents",
            eyebrow = "${pb.chapters.size} Chapters",
            onDismiss = { showToc = false },
            confirmLabel = "Close",
            onConfirm = { showToc = false }
        ) {
            LazyColumn(modifier = Modifier.heightIn(max = 360.dp), verticalArrangement = Arrangement.spacedBy(Space.xs)) {
                items(pb.chapters, key = { it.index }) { ch ->
                    val active = ch.index == chapterIdx
                    Surface(
                        onClick = {
                            chapterIdx = ch.index
                            initialScrollPara = 0
                            showToc = false
                            persistProgress(ch.index, 0, pushLive = isConnected)
                        },
                        shape = RoundedCornerShape(10.dp),
                        color = if (active) Folio.LeafWash else Color.Transparent
                    ) {
                        Row(
                            Modifier.fillMaxWidth().padding(horizontal = 12.dp, vertical = 10.dp),
                            horizontalArrangement = Arrangement.SpaceBetween,
                            verticalAlignment = Alignment.CenterVertically
                        ) {
                            Text(
                                text = ch.title,
                                style = MaterialTheme.typography.bodyMedium,
                                fontWeight = if (active) FontWeight.SemiBold else FontWeight.Normal,
                                color = if (active) Folio.Leaf else Folio.Ink,
                                maxLines = 1,
                                overflow = TextOverflow.Ellipsis,
                                modifier = Modifier.weight(1f)
                            )
                            Eyebrow("CH ${ch.index + 1}", color = if (active) Folio.Leaf else Folio.InkFaint)
                        }
                    }
                }
            }
        }
    }

    if (showTypo) {
        FolioDialog(
            title = "Reading Style",
            eyebrow = "Typography & Theme",
            onDismiss = { showTypo = false },
            confirmLabel = "Done",
            onConfirm = { showTypo = false }
        ) {
            Row(Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.spacedBy(Space.sm)) {
                ReaderTheme.entries.forEach { t ->
                    val active = t == theme
                    Surface(
                        onClick = { theme = t },
                        shape = RoundedCornerShape(10.dp),
                        color = t.bg,
                        modifier = Modifier
                            .weight(1f)
                            .border(if (active) 2.dp else 1.dp, if (active) Folio.Leaf else Folio.Rule, RoundedCornerShape(10.dp))
                    ) {
                        Text(
                            t.label,
                            color = t.fg,
                            style = MaterialTheme.typography.labelLarge,
                            textAlign = TextAlign.Center,
                            modifier = Modifier.padding(vertical = 10.dp)
                        )
                    }
                }
            }
            Column {
                Eyebrow("Font Size · ${fontSizeSp.toInt()} pt", color = Folio.InkSoft)
                Slider(
                    value = fontSizeSp,
                    onValueChange = { fontSizeSp = it },
                    valueRange = 14f..26f,
                    colors = SliderDefaults.colors(thumbColor = Folio.Leaf, activeTrackColor = Folio.Leaf)
                )
            }
            Column {
                Eyebrow("Line Spacing · ${String.format("%.2f", lineHeightMult)}x", color = Folio.InkSoft)
                Slider(
                    value = lineHeightMult,
                    onValueChange = { lineHeightMult = it },
                    valueRange = 1.25f..1.90f,
                    colors = SliderDefaults.colors(thumbColor = Folio.Leaf, activeTrackColor = Folio.Leaf)
                )
            }
            ToggleRow(
                title = "Editorial Serif Font",
                subtitle = "Uses serif typeface for long-form reading",
                checked = useSerif,
                onCheckedChange = { useSerif = it }
            )
        }
    }

    val hlTarget = highlightTarget
    if (hlTarget != null) {
        val (paraIdx, paraText) = hlTarget
        FolioDialog(
            title = "Highlight & Note",
            eyebrow = "Chapter ${chapterIdx + 1}",
            onDismiss = { highlightTarget = null; highlightNote = "" },
            confirmLabel = "Save Highlight",
            onConfirm = {
                vm.addReaderHighlight(
                    book = book,
                    chapterIdx = chapterIdx,
                    pageIdx = paraIdx,
                    text = paraText.take(360),
                    note = highlightNote.trim()
                )
                highlightTarget = null
                highlightNote = ""
            }
        ) {
            Surface(shape = RoundedCornerShape(10.dp), color = Folio.PaperSunken) {
                Text(
                    "“${paraText.take(220)}${if (paraText.length > 220) "…" else ""}”",
                    style = MaterialTheme.typography.bodySmall.copy(fontFamily = FontFamily.Serif),
                    color = Folio.Ink,
                    modifier = Modifier.padding(Space.md)
                )
            }
            FolioTextField(
                value = highlightNote,
                onValueChange = { highlightNote = it },
                label = "Note (optional)"
            )
            FolioButton(
                text = "Copy Text",
                style = ButtonStyle.Secondary,
                compact = true,
                onClick = {
                    clipboard.setText(AnnotatedString(paraText))
                    highlightTarget = null
                    highlightNote = ""
                },
                modifier = Modifier.fillMaxWidth()
            )
        }
    }

    Column(modifier = Modifier.fillMaxSize().background(theme.bg)) {
        // Top reader chrome
        Row(
            modifier = Modifier
                .fillMaxWidth()
                .background(theme.bar)
                .padding(horizontal = Space.md, vertical = Space.sm),
            verticalAlignment = Alignment.CenterVertically,
            horizontalArrangement = Arrangement.spacedBy(Space.xs)
        ) {
            IconAction(Icons.AutoMirrored.Outlined.ArrowBack, "Back", tint = theme.fg, onClick = {
                persistProgress(chapterIdx, listState.firstVisibleItemIndex, pushLive = isConnected)
                onBack()
            })
            Column(Modifier.weight(1f)) {
                Text(
                    text = currentChapter?.title ?: book.title,
                    style = MaterialTheme.typography.titleSmall,
                    color = theme.fg,
                    maxLines = 1,
                    overflow = TextOverflow.Ellipsis
                )
                Text(
                    text = "${book.title} · $livePct%",
                    style = MaterialTheme.typography.labelSmall,
                    color = theme.muted,
                    maxLines = 1,
                    overflow = TextOverflow.Ellipsis
                )
            }
            IconAction(Icons.AutoMirrored.Outlined.List, "Contents", onClick = { showToc = true }, tint = theme.fg)
            IconAction(Icons.Outlined.TextFields, "Typography", onClick = { showTypo = true }, tint = theme.fg)
            IconAction(Icons.Outlined.Sync, "Sync progress to reader", onClick = {
                persistProgress(chapterIdx, listState.firstVisibleItemIndex, pushLive = true)
            }, tint = if (isConnected) Folio.Leaf else theme.muted)
        }
        ProgressLine(progress = (livePct / 100f).coerceIn(0f, 1f))

        Box(modifier = Modifier.weight(1f).fillMaxWidth()) {
            when {
                loadError != null -> {
                    Column(
                        Modifier.fillMaxSize().padding(Space.xl),
                        verticalArrangement = Arrangement.Center,
                        horizontalAlignment = Alignment.CenterHorizontally
                    ) {
                        Text(loadError!!, style = MaterialTheme.typography.bodyMedium, color = theme.fg, textAlign = TextAlign.Center)
                        Spacer(Modifier.height(Space.md))
                        FolioButton(text = "Back", style = ButtonStyle.Secondary, onClick = onBack)
                    }
                }
                pb == null || currentChapter == null -> {
                    Box(Modifier.fillMaxSize(), contentAlignment = Alignment.Center) {
                        CircularProgressIndicator(color = Folio.Leaf)
                    }
                }
                else -> {
                    val chapterHlTexts = remember(bookClippings, chapterIdx) {
                        bookClippings.filter { it.chapterIdx == chapterIdx }.map { it.text.trim() }.toSet()
                    }
                    LazyColumn(
                        state = listState,
                        modifier = Modifier.fillMaxSize(),
                        contentPadding = PaddingValues(horizontal = 22.dp, vertical = 20.dp),
                        verticalArrangement = Arrangement.spacedBy(14.dp)
                    ) {
                        item {
                            Text(
                                text = currentChapter.title,
                                style = MaterialTheme.typography.headlineSmall.copy(
                                    fontFamily = if (useSerif) FontFamily.Serif else FontFamily.SansSerif,
                                    fontWeight = FontWeight.SemiBold
                                ),
                                color = theme.fg,
                                modifier = Modifier.padding(bottom = Space.xs)
                            )
                            HorizontalDivider(color = theme.muted.copy(alpha = 0.2f))
                        }
                        itemsIndexed(currentChapter.paragraphs) { pIdx, para ->
                            val isHighlighted = chapterHlTexts.any { h -> h.isNotBlank() && (para.contains(h) || h.contains(para.take(40))) }
                            Row(
                                modifier = Modifier
                                    .fillMaxWidth()
                                    .clip(RoundedCornerShape(8.dp))
                                    .background(if (isHighlighted) Folio.Leaf.copy(alpha = 0.14f) else Color.Transparent)
                                    .combinedClickable(
                                        onClick = {},
                                        onLongClick = { highlightTarget = pIdx to para }
                                    )
                                    .padding(horizontal = if (isHighlighted) 8.dp else 0.dp, vertical = if (isHighlighted) 6.dp else 0.dp)
                            ) {
                                Text(
                                    text = para,
                                    fontSize = fontSizeSp.sp,
                                    lineHeight = (fontSizeSp * lineHeightMult).sp,
                                    fontFamily = if (useSerif) FontFamily.Serif else FontFamily.SansSerif,
                                    color = theme.fg
                                )
                            }
                        }
                        item {
                            Spacer(Modifier.height(Space.lg))
                            Row(Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.SpaceBetween) {
                                if (chapterIdx > 0) {
                                    FolioButton(
                                        text = "Previous Chapter",
                                        style = ButtonStyle.Secondary,
                                        compact = true,
                                        onClick = {
                                            chapterIdx -= 1
                                            initialScrollPara = 0
                                            persistProgress(chapterIdx, 0, pushLive = isConnected)
                                        }
                                    )
                                } else Spacer(Modifier.width(1.dp))
                                if (chapterIdx < pb.chapters.lastIndex) {
                                    FolioButton(
                                        text = "Next Chapter",
                                        style = ButtonStyle.Primary,
                                        compact = true,
                                        onClick = {
                                            chapterIdx += 1
                                            initialScrollPara = 0
                                            persistProgress(chapterIdx, 0, pushLive = isConnected)
                                        }
                                    )
                                }
                            }
                            Spacer(Modifier.height(Space.xl))
                        }
                    }
                }
            }
        }

        // Bottom reader footer
        if (pb != null) {
            Row(
                modifier = Modifier
                    .fillMaxWidth()
                    .background(theme.bar)
                    .padding(horizontal = Space.md, vertical = 6.dp),
                horizontalArrangement = Arrangement.SpaceBetween,
                verticalAlignment = Alignment.CenterVertically
            ) {
                IconAction(Icons.AutoMirrored.Outlined.NavigateBefore, "Previous chapter", onClick = {
                    if (chapterIdx > 0) {
                        chapterIdx -= 1
                        initialScrollPara = 0
                        persistProgress(chapterIdx, 0, pushLive = isConnected)
                    }
                }, tint = theme.fg)
                Text(
                    text = "Ch ${chapterIdx + 1}/${pb.chapters.size} · Long-press paragraph to highlight",
                    style = MaterialTheme.typography.labelSmall,
                    color = theme.muted,
                    maxLines = 1,
                    overflow = TextOverflow.Ellipsis
                )
                IconAction(Icons.AutoMirrored.Outlined.NavigateNext, "Next chapter", onClick = {
                    if (chapterIdx < pb.chapters.lastIndex) {
                        chapterIdx += 1
                        initialScrollPara = 0
                        persistProgress(chapterIdx, 0, pushLive = isConnected)
                    }
                }, tint = theme.fg)
            }
        }
    }
}
