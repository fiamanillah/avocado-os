package com.avocado.companion.ui.screens

import android.app.Activity
import android.view.KeyEvent
import androidx.activity.compose.BackHandler
import androidx.compose.foundation.ExperimentalFoundationApi
import androidx.compose.foundation.Image
import androidx.compose.foundation.background
import androidx.compose.foundation.combinedClickable
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.PaddingValues
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.WindowInsets
import androidx.compose.foundation.layout.asPaddingValues
import androidx.compose.foundation.layout.calculateEndPadding
import androidx.compose.foundation.layout.calculateStartPadding
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.safeDrawing
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.itemsIndexed
import androidx.compose.foundation.lazy.rememberLazyListState
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material3.CircularProgressIndicator
import androidx.compose.material3.HorizontalDivider
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.derivedStateOf
import androidx.compose.runtime.DisposableEffect
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.collectAsState
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableFloatStateOf
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.mutableLongStateOf
import androidx.compose.runtime.mutableStateMapOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.produceState
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberCoroutineScope
import androidx.compose.runtime.rememberUpdatedState
import androidx.compose.runtime.setValue
import androidx.compose.runtime.snapshotFlow
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.ImageBitmap
import androidx.compose.ui.graphics.asImageBitmap
import androidx.compose.ui.layout.ContentScale
import androidx.compose.ui.platform.LocalClipboardManager
import androidx.compose.ui.platform.LocalLayoutDirection
import androidx.compose.ui.platform.LocalView
import androidx.compose.ui.text.AnnotatedString
import androidx.compose.ui.text.font.FontFamily
import androidx.compose.ui.text.font.FontStyle
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.style.TextAlign
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import androidx.core.view.WindowCompat
import com.avocado.companion.MainActivity
import com.avocado.companion.data.local.BookEntity
import com.avocado.companion.data.local.ClippingEntity
import com.avocado.companion.data.local.ReaderBookmark
import com.avocado.companion.engine.BlockKind
import com.avocado.companion.engine.EpubReaderEngine
import com.avocado.companion.engine.ParsedBook
import com.avocado.companion.engine.ReaderBlock
import com.avocado.companion.ui.MainViewModel
import com.avocado.companion.ui.components.ButtonStyle
import com.avocado.companion.ui.components.FolioButton
import com.avocado.companion.ui.components.Space
import com.avocado.companion.ui.screens.reader.PlayBooksHorizontalPager
import com.avocado.companion.ui.screens.reader.ReaderAppearanceSheet
import com.avocado.companion.ui.screens.reader.ReaderHighlightDialog
import com.avocado.companion.ui.screens.reader.ReaderMarksDialog
import com.avocado.companion.ui.screens.reader.ReaderOverlayChrome
import com.avocado.companion.ui.screens.reader.ReaderSearchDialog
import com.avocado.companion.ui.screens.reader.ReaderTheme
import com.avocado.companion.ui.theme.Folio
import kotlinx.coroutines.flow.distinctUntilChanged
import kotlinx.coroutines.flow.drop
import kotlinx.coroutines.launch
import kotlin.math.abs
import kotlin.math.roundToInt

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
    val view = LocalView.current
    val scope = rememberCoroutineScope()
    val rp by vm.readerPrefs.collectAsState()
    val theme = remember(rp.themeId) { ReaderTheme.fromId(rp.themeId) }

    DisposableEffect(rp.keepScreenOn) {
        view.keepScreenOn = rp.keepScreenOn
        onDispose { view.keepScreenOn = false }
    }

    var chromeVisible by remember { mutableStateOf(false) }

    // Keep system bars stable (never toggle OS hide/show on center tap) so ReaderPager height
    // stays 100% invariant and center taps cause zero text reflow or frame stutter.
    DisposableEffect(theme) {
        val window = (view.context as? Activity)?.window
        val ctrl = window?.let { WindowCompat.getInsetsController(it, view) }
        if (ctrl != null) {
            val lightIcons = theme != ReaderTheme.NIGHT
            ctrl.isAppearanceLightStatusBars = lightIcons
            ctrl.isAppearanceLightNavigationBars = lightIcons
        }
        onDispose {
            ctrl?.isAppearanceLightStatusBars = true
            ctrl?.isAppearanceLightNavigationBars = true
        }
    }

    DisposableEffect(rp.brightness) {
        val window = (view.context as? Activity)?.window
        val orig = window?.attributes?.screenBrightness ?: -1f
        if (window != null) {
            val lp = window.attributes
            lp.screenBrightness = if (rp.brightness < 0f) -1f else rp.brightness.coerceIn(0.05f, 1f)
            window.attributes = lp
        }
        onDispose {
            if (window != null) {
                val lp = window.attributes
                lp.screenBrightness = orig
                window.attributes = lp
            }
        }
    }

    var parsedBook by remember(book.relPath) { mutableStateOf<ParsedBook?>(null) }
    val chapterBlocksMap = remember(book.relPath) { mutableStateMapOf<Int, List<ReaderBlock>>() }
    var loadError by remember(book.relPath) { mutableStateOf<String?>(null) }
    var chapterIdx by remember(book.relPath) { mutableIntStateOf(book.chapterIdx.coerceAtLeast(0)) }

    var jumpSerial by remember(book.relPath) { mutableIntStateOf(0) }
    var pendingTargetPageInChapter by remember(book.relPath) { mutableStateOf<Int?>(null) }
    var pendingTargetPara by remember(book.relPath) { mutableStateOf<Int?>(null) }
    var pendingTargetFrac by remember(book.relPath) { mutableStateOf<Float?>(null) }
    var undoSpot by remember(book.relPath) { mutableStateOf<Pair<Int, Int>?>(null) }
    var externalTurnCmd by remember { mutableStateOf(0 to 0) }

    var showMarks by remember { mutableStateOf(false) }
    var showAppearance by remember { mutableStateOf(false) }
    var showSearch by remember { mutableStateOf(false) }
    var highlightTarget by remember { mutableStateOf<Triple<Int, Int, String>?>(null) }
    var bookmarks by remember(book.relPath) { mutableStateOf(vm.getBookBookmarks(book.relPath)) }

    var livePara by remember(book.relPath) { mutableIntStateOf(0) }
    var livePageInChapter by remember(book.relPath) { mutableIntStateOf(0) }
    var liveTotalPages by remember(book.relPath) { mutableIntStateOf(1) }
    var liveChapterFrac by remember(book.relPath) { mutableFloatStateOf(0f) }
    var lastFlushedMs by remember(book.relPath) { mutableLongStateOf(System.currentTimeMillis()) }
    var lastDbPersistMs by remember(book.relPath) { mutableLongStateOf(0L) }
    var exitedOnBack by remember(book.relPath) { mutableStateOf(false) }
    val latestConnected by rememberUpdatedState(isConnected)

    val listState = rememberLazyListState()
    val scrollParaState by remember {
        derivedStateOf { (listState.firstVisibleItemIndex - 1).coerceAtLeast(0) }
    }

    fun currentScrollPara(paraCount: Int): Int =
        scrollParaState.coerceIn(0, (paraCount - 1).coerceAtLeast(0))

    fun persistProgressFrac(curCh: Int, curPara: Int, chFrac: Float, pushLive: Boolean, forceDb: Boolean = pushLive) {
        val pb = parsedBook ?: return
        val clampedFrac = chFrac.coerceIn(0f, 1f)
        livePara = curPara.coerceAtLeast(0)
        liveChapterFrac = clampedFrac
        val nowMs = System.currentTimeMillis()
        if (!forceDb && (nowMs - lastDbPersistMs) < 3500L) return
        lastDbPersistMs = nowMs
        val pct = EpubReaderEngine.computeProgressPctFromFrac(pb.chapters, curCh, clampedFrac)
        val deltaSec = ((nowMs - lastFlushedMs) / 1000L).coerceAtLeast(0L)
        if (deltaSec > 0L) lastFlushedMs += deltaSec * 1000L
        vm.updateReaderProgress(
            relPath = book.relPath,
            pct = pct,
            chapterIdx = curCh,
            pageIdx = livePara,
            addSeconds = deltaSec,
            pushToDevice = pushLive,
            chapterFrac = clampedFrac
        )
    }

    fun jumpToPosition(
        targetCh: Int,
        targetPara: Int = 0,
        targetFrac: Float? = null,
        pushLive: Boolean = isConnected,
        recordUndo: Boolean = true
    ) {
        val pb = parsedBook ?: return
        if (recordUndo) {
            undoSpot = chapterIdx to livePara
        }
        val clampedCh = targetCh.coerceIn(0, pb.chapters.lastIndex)
        pendingTargetPageInChapter = null
        pendingTargetPara = if (targetFrac == null) targetPara.coerceAtLeast(0) else null
        pendingTargetFrac = targetFrac
        jumpSerial++
        chapterIdx = clampedCh
        scope.launch {
            val blocks = chapterBlocksMap[clampedCh]
                ?: EpubReaderEngine.loadChapterBlocks(pb, clampedCh).also { chapterBlocksMap[clampedCh] = it }
            val safeP = if (targetFrac != null) {
                (targetFrac.coerceIn(0f, 1f) * (blocks.size - 1).coerceAtLeast(0)).roundToInt()
            } else {
                targetPara.coerceIn(0, (blocks.size - 1).coerceAtLeast(0))
            }
            val frac = targetFrac ?: if (blocks.size <= 1) 0f else (safeP.toFloat() / (blocks.size - 1).toFloat())
            if (!rp.pagedMode) {
                val item = if (safeP > 0) (safeP + 1).coerceIn(0, blocks.size) else 0
                listState.scrollToItem(item)
            }
            if (pushLive) persistProgressFrac(clampedCh, safeP, frac, pushLive = true)
        }
    }

    // Hardware volume keys turn pages when enabled in Paged mode
    val latestPaged by rememberUpdatedState(rp.pagedMode)
    DisposableEffect(rp.volumeKeysTurn, rp.pagedMode) {
        val act = view.context as? MainActivity
        act?.volumeKeyPageHandler = if (rp.volumeKeysTurn && rp.pagedMode) { keyCode ->
            val delta = when (keyCode) {
                KeyEvent.KEYCODE_VOLUME_DOWN -> 1
                KeyEvent.KEYCODE_VOLUME_UP -> -1
                else -> 0
            }
            if (delta != 0 && latestPaged) {
                externalTurnCmd = (externalTurnCmd.first + 1) to delta
                true
            } else false
        } else null
        onDispose { act?.volumeKeyPageHandler = null }
    }

    BackHandler {
        when {
            showAppearance -> showAppearance = false
            showMarks -> showMarks = false
            showSearch -> showSearch = false
            highlightTarget != null -> highlightTarget = null
            else -> {
                exitedOnBack = true
                persistProgressFrac(chapterIdx, livePara, liveChapterFrac, pushLive = latestConnected, forceDb = true)
                onBack()
            }
        }
    }

    // Initial book load + restore saved position
    LaunchedEffect(book.relPath, book.localFilePath) {
        loadError = null
        val cached = vm.ensureBookCachedLocally(book)
        if (cached == null || !cached.exists()) {
            loadError = if (isConnected) {
                "Could not download book from your e-reader."
            } else {
                "Connect to your e-reader once to sync this book to your folder."
            }
            return@LaunchedEffect
        }
        runCatching {
            val pb = EpubReaderEngine.loadBook(cached, book.title, book.author)
            val savedPara = vm.getSavedReaderParagraphIfCurrent(book)
            val savedFrac = vm.getSavedReaderFracIfCurrent(book)
            val (initCh, initPara, initFrac) = when {
                savedPara != null -> {
                    val ch = book.chapterIdx.coerceIn(0, pb.chapters.lastIndex)
                    Triple(ch, savedPara, savedFrac)
                }
                book.progressPct > 0 -> {
                    val (pctCh, pctFrac) = EpubReaderEngine.mapProgressPctToChapterAndFrac(pb.chapters, book.progressPct)
                    val ch = if (book.chapterIdx in pb.chapters.indices && abs(book.chapterIdx - pctCh) <= 1) book.chapterIdx else pctCh
                    val frac = when {
                        ch == pctCh -> pctFrac
                        ch > pctCh -> 0f
                        else -> 0.9f
                    }
                    Triple(ch, 0, frac)
                }
                else -> Triple(0, 0, 0f)
            }
            chapterBlocksMap[initCh] = EpubReaderEngine.loadChapterBlocks(pb, initCh)
            pendingTargetPara = if (initFrac == null) initPara else null
            pendingTargetFrac = initFrac
            chapterIdx = initCh
            jumpSerial++
            parsedBook = pb
        }.onFailure {
            loadError = it.message ?: "Failed to parse book"
        }
    }

    // Preload current + adjacent chapters so horizontal swiping crosses chapters seamlessly
    LaunchedEffect(parsedBook, chapterIdx, rp.pagedMode) {
        val pb = parsedBook ?: return@LaunchedEffect
        val blocks = chapterBlocksMap[chapterIdx]
            ?: EpubReaderEngine.loadChapterBlocks(pb, chapterIdx).also { chapterBlocksMap[chapterIdx] = it }

        val neighbors = listOfNotNull(
            (chapterIdx - 1).takeIf { it >= 0 },
            (chapterIdx + 1).takeIf { it <= pb.chapters.lastIndex }
        )
        neighbors.forEach { adj ->
            if (!chapterBlocksMap.containsKey(adj)) {
                launch {
                    chapterBlocksMap[adj] = EpubReaderEngine.loadChapterBlocks(pb, adj)
                }
            }
        }
        if (chapterBlocksMap.size > 8) {
            chapterBlocksMap.keys.filter { abs(it - chapterIdx) > 2 }.forEach { chapterBlocksMap.remove(it) }
        }

        if (!rp.pagedMode) {
            val targetP = pendingTargetFrac?.let { (it.coerceIn(0f, 1f) * (blocks.size - 1).coerceAtLeast(0)).roundToInt() }
                ?: (pendingTargetPara ?: 0)
            val safeP = targetP.coerceIn(0, (blocks.size - 1).coerceAtLeast(0))
            listState.scrollToItem(if (safeP > 0) (safeP + 1).coerceIn(0, blocks.size) else 0)
            snapshotFlow { currentScrollPara(blocks.size) }
                .distinctUntilChanged()
                .drop(1)
                .collect { firstP ->
                    val frac = if (blocks.size <= 1) 1f else (firstP.toFloat() / (blocks.size - 1).toFloat()).coerceIn(0f, 1f)
                    persistProgressFrac(chapterIdx, firstP, frac, pushLive = false)
                }
        }
    }

    DisposableEffect(book.relPath) {
        onDispose {
            EpubReaderEngine.clearImageCache()
            if (!exitedOnBack && parsedBook != null) {
                persistProgressFrac(chapterIdx, livePara, liveChapterFrac, pushLive = latestConnected, forceDb = true)
            }
        }
    }

    val pb = parsedBook
    val currentChapter = pb?.chapters?.getOrNull(chapterIdx)
    val currentBlocks = chapterBlocksMap[chapterIdx]
    val livePct = if (pb != null) {
        EpubReaderEngine.computeProgressPctFromFrac(pb.chapters, chapterIdx, liveChapterFrac)
    } else book.progressPct

    val isBookmarkedHere = remember(bookmarks, chapterIdx, livePara) {
        bookmarks.any { it.chapterIdx == chapterIdx && abs(it.paraIdx - livePara) <= 1 }
    }

    val horizPadDp = when (rp.marginMode) {
        0 -> 14.dp
        2 -> 32.dp
        else -> 22.dp
    }

    if (showMarks && pb != null) {
        ReaderMarksDialog(
            pb = pb,
            currentChapterIdx = chapterIdx,
            currentPct = livePct,
            bookmarks = bookmarks,
            clippings = bookClippings,
            onSelectChapter = { ch -> jumpToPosition(ch, 0, targetFrac = 0f) },
            onJumpBookmark = { bm -> jumpToPosition(bm.chapterIdx, bm.paraIdx) },
            onDeleteBookmark = { bm ->
                val next = bookmarks.filterNot { it == bm }
                bookmarks = next
                vm.saveBookBookmarks(book.relPath, next)
            },
            onJumpClipping = { clip ->
                scope.launch {
                    val blocks = chapterBlocksMap[clip.chapterIdx]
                        ?: EpubReaderEngine.loadChapterBlocks(pb, clip.chapterIdx).also { chapterBlocksMap[clip.chapterIdx] = it }
                    val matchedPara = EpubReaderEngine.findParagraphMatchingClip(blocks.map { it.text }, clip.text, clip.pageIdx)
                    jumpToPosition(clip.chapterIdx, matchedPara)
                }
            },
            onDeleteClipping = { clip -> vm.deleteClipping(clip) },
            onJumpPercent = { pct ->
                val (ch, frac) = EpubReaderEngine.mapProgressPctToChapterAndFrac(pb.chapters, pct)
                jumpToPosition(ch, targetFrac = frac)
            },
            onDismiss = { showMarks = false }
        )
    }

    if (showAppearance) {
        ReaderAppearanceSheet(
            prefs = rp,
            onUpdate = { vm.updateReaderPrefs(it) },
            onDismiss = { showAppearance = false }
        )
    }

    if (showSearch && pb != null) {
        ReaderSearchDialog(
            pb = pb,
            onJumpHit = { hit -> jumpToPosition(hit.chapterIdx, hit.paraIdx) },
            onDismiss = { showSearch = false }
        )
    }

    val hlTarget = highlightTarget
    if (hlTarget != null) {
        val (hlCh, paraIdx, paraText) = hlTarget
        val existingClip = bookClippings.firstOrNull { c ->
            c.chapterIdx == hlCh && (paraText.contains(c.text.trim()) || c.text.trim().contains(paraText.take(40)))
        }
        ReaderHighlightDialog(
            chapterIdx = hlCh,
            paraIdx = paraIdx,
            paraText = paraText,
            existingClip = existingClip,
            onSaveHighlight = { note ->
                vm.addReaderHighlight(
                    book = book,
                    chapterIdx = hlCh,
                    pageIdx = paraIdx,
                    text = paraText.take(360),
                    note = note
                )
            },
            onDeleteHighlight = { clip -> vm.deleteClipping(clip) },
            onCopyText = { txt -> clipboard.setText(AnnotatedString(txt)) },
            onDismiss = { highlightTarget = null }
        )
    }

    Box(modifier = Modifier.fillMaxSize().background(theme.bg)) {
        when {
            loadError != null -> {
                val stTop = WindowInsets.safeDrawing.asPaddingValues().calculateTopPadding()
                Column(
                    modifier = Modifier
                        .align(Alignment.Center)
                        .padding(start = Space.xl, end = Space.xl, top = stTop + Space.xl, bottom = Space.xl),
                    horizontalAlignment = Alignment.CenterHorizontally,
                    verticalArrangement = Arrangement.spacedBy(Space.md)
                ) {
                    Text(loadError!!, style = MaterialTheme.typography.bodyMedium, color = theme.fg, textAlign = TextAlign.Center)
                    FolioButton(text = "Go Back", style = ButtonStyle.Secondary, onClick = onBack)
                }
            }
            pb == null || currentBlocks == null || currentChapter == null -> {
                Column(
                    modifier = Modifier.align(Alignment.Center),
                    horizontalAlignment = Alignment.CenterHorizontally,
                    verticalArrangement = Arrangement.spacedBy(Space.sm)
                ) {
                    CircularProgressIndicator(color = Folio.Leaf)
                    Text("Opening book…", style = MaterialTheme.typography.bodySmall, color = theme.muted)
                }
            }
            rp.pagedMode -> {
                PlayBooksHorizontalPager(
                    pb = pb,
                    chapterIdx = chapterIdx,
                    chapterBlocksMap = chapterBlocksMap,
                    rp = rp,
                    theme = theme,
                    horizPadDp = horizPadDp,
                    chapterClippings = bookClippings,
                    jumpSerial = jumpSerial,
                    pendingTargetPageInChapter = pendingTargetPageInChapter,
                    pendingTargetPara = pendingTargetPara,
                    pendingTargetFrac = pendingTargetFrac,
                    externalTurnCmd = externalTurnCmd,
                    onCurrentPageChanged = { pg ->
                        livePageInChapter = pg.pageInChapter
                        liveTotalPages = pg.totalPagesInChapter
                        if (pg.chapterIdx == chapterIdx) {
                            persistProgressFrac(pg.chapterIdx, pg.firstParaIdx, pg.chapterFrac, pushLive = false)
                        }
                    },
                    onChapterSwiped = { newCh, pgInCh, pgFrac ->
                        chapterIdx = newCh
                        pendingTargetPageInChapter = pgInCh
                        pendingTargetPara = null
                        pendingTargetFrac = pgFrac
                        jumpSerial++
                        val blks = chapterBlocksMap[newCh]
                        if (blks != null) {
                            val approxP = (pgFrac * (blks.size - 1).coerceAtLeast(0)).roundToInt()
                            persistProgressFrac(newCh, approxP, pgFrac, pushLive = isConnected)
                        }
                    },
                    onToggleChrome = { chromeVisible = !chromeVisible },
                    onLongPressParagraph = { ch, pIdx, pTxt -> highlightTarget = Triple(ch, pIdx, pTxt) }
                )
            }
            else -> {
                val fontFamily = if (rp.useSerif) FontFamily.Serif else FontFamily.SansSerif
                val textAlign = if (rp.justified) TextAlign.Justify else TextAlign.Start
                val chapterHlTexts = remember(bookClippings, chapterIdx) {
                    bookClippings.filter { it.chapterIdx == chapterIdx }.map { it.text.trim() }.filter { it.isNotBlank() }
                }
                val safePad = WindowInsets.safeDrawing.asPaddingValues()
                val layoutDir = LocalLayoutDirection.current
                LazyColumn(
                    state = listState,
                    modifier = Modifier.fillMaxSize(),
                    contentPadding = PaddingValues(
                        start = horizPadDp + safePad.calculateStartPadding(layoutDir),
                        end = horizPadDp + safePad.calculateEndPadding(layoutDir),
                        top = safePad.calculateTopPadding() + 22.dp,
                        bottom = safePad.calculateBottomPadding() + 22.dp
                    ),
                    verticalArrangement = Arrangement.spacedBy(10.dp)
                ) {
                    item {
                        Text(
                            text = currentChapter.title,
                            style = MaterialTheme.typography.headlineSmall.copy(fontFamily = fontFamily, fontWeight = FontWeight.SemiBold),
                            color = theme.fg,
                            modifier = Modifier.padding(bottom = Space.xs)
                        )
                        HorizontalDivider(color = theme.muted.copy(alpha = 0.2f))
                    }
                    itemsIndexed(currentBlocks) { pIdx, blk ->
                        if (blk.kind == BlockKind.IMAGE) {
                            val srcFile = pb.sourceFile
                            val imgBmp by produceState<ImageBitmap?>(null, srcFile, blk.imagePath) {
                                value = if (srcFile != null && blk.imagePath.isNotBlank()) {
                                    EpubReaderEngine.loadChapterImage(srcFile, blk.imagePath)?.asImageBitmap()
                                } else null
                            }
                            Box(
                                modifier = Modifier
                                    .fillMaxWidth()
                                    .heightIn(min = 120.dp, max = 380.dp)
                                    .clip(RoundedCornerShape(8.dp))
                                    .background(theme.muted.copy(alpha = 0.08f))
                                    .combinedClickable(
                                        onClick = { chromeVisible = !chromeVisible },
                                        onLongClick = {}
                                    ),
                                contentAlignment = Alignment.Center
                            ) {
                                val bmp = imgBmp
                                if (bmp != null) {
                                    Image(
                                        bitmap = bmp,
                                        contentDescription = blk.text.ifBlank { "Illustration" },
                                        contentScale = ContentScale.Fit,
                                        modifier = Modifier.fillMaxWidth().heightIn(max = 380.dp)
                                    )
                                } else if (blk.text.isNotBlank()) {
                                    Text(
                                        text = blk.text,
                                        style = MaterialTheme.typography.bodySmall,
                                        color = theme.muted,
                                        textAlign = TextAlign.Center,
                                        modifier = Modifier.padding(12.dp)
                                    )
                                }
                            }
                        } else {
                            val para = blk.text
                            val isHighlighted = chapterHlTexts.any { h ->
                                para.contains(h) || (para.length >= 24 && h.length >= 24 && h.contains(para.take(40)))
                            }
                            Row(
                                modifier = Modifier
                                    .fillMaxWidth()
                                    .clip(RoundedCornerShape(8.dp))
                                    .background(if (isHighlighted) Folio.Leaf.copy(alpha = 0.14f) else Color.Transparent)
                                    .combinedClickable(
                                        onClick = { chromeVisible = !chromeVisible },
                                        onLongClick = { highlightTarget = Triple(chapterIdx, pIdx, para) }
                                    )
                                    .padding(horizontal = if (isHighlighted) 8.dp else 0.dp, vertical = if (isHighlighted) 6.dp else 0.dp)
                            ) {
                                Text(
                                    text = if (blk.kind == BlockKind.LIST_ITEM) "•  $para" else para,
                                    fontSize = (if (blk.kind == BlockKind.HEADING) rp.fontSizeSp * 1.15f else rp.fontSizeSp).sp,
                                    lineHeight = (rp.fontSizeSp * rp.lineHeightMult).sp,
                                    fontFamily = fontFamily,
                                    fontWeight = if (blk.kind == BlockKind.HEADING) FontWeight.SemiBold else FontWeight.Normal,
                                    fontStyle = if (blk.kind == BlockKind.QUOTE) FontStyle.Italic else FontStyle.Normal,
                                    textAlign = if (blk.kind == BlockKind.SCENE_BREAK) TextAlign.Center else textAlign,
                                    color = if (blk.kind == BlockKind.SCENE_BREAK) theme.muted else theme.fg,
                                    modifier = Modifier.fillMaxWidth()
                                )
                            }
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
                                    onClick = { jumpToPosition(chapterIdx - 1, 0, targetFrac = 0f) }
                                )
                            } else Spacer(Modifier.width(1.dp))
                            if (chapterIdx < pb.chapters.lastIndex) {
                                FolioButton(
                                    text = "Next Chapter",
                                    style = ButtonStyle.Primary,
                                    compact = true,
                                    onClick = { jumpToPosition(chapterIdx + 1, 0, targetFrac = 0f) }
                                )
                            }
                        }
                        Spacer(Modifier.height(Space.xl))
                    }
                }
            }
        }

        if (pb != null) {
            ReaderOverlayChrome(
                visible = chromeVisible,
                theme = theme,
                chapterTitle = currentChapter?.title.orEmpty(),
                bookTitle = book.title,
                chapterIdx = chapterIdx,
                chaptersCount = pb.chapters.size,
                pageInChapter = livePageInChapter,
                totalPagesInChapter = liveTotalPages,
                livePct = livePct,
                isBookmarkedHere = isBookmarkedHere,
                isConnected = isConnected,
                canUndoJump = undoSpot != null,
                onBack = {
                    exitedOnBack = true
                    persistProgressFrac(chapterIdx, livePara, liveChapterFrac, pushLive = latestConnected, forceDb = true)
                    onBack()
                },
                onToggleBookmark = {
                    val next = if (isBookmarkedHere) {
                        bookmarks.filterNot { it.chapterIdx == chapterIdx && abs(it.paraIdx - livePara) <= 1 }
                    } else {
                        val preview = currentBlocks?.getOrNull(livePara)?.text?.take(64).orEmpty()
                        bookmarks + ReaderBookmark(chapterIdx, livePara, preview, System.currentTimeMillis() / 1000L)
                    }
                    bookmarks = next
                    vm.saveBookBookmarks(book.relPath, next)
                },
                onOpenSearch = { showSearch = true },
                onOpenMarks = { showMarks = true },
                onOpenAppearance = { showAppearance = true },
                onSyncNow = {
                    persistProgressFrac(chapterIdx, livePara, liveChapterFrac, pushLive = true)
                },
                onPrevChapter = {
                    if (chapterIdx > 0) jumpToPosition(chapterIdx - 1, 0, targetFrac = 0f)
                },
                onNextChapter = {
                    if (chapterIdx < pb.chapters.lastIndex) jumpToPosition(chapterIdx + 1, 0, targetFrac = 0f)
                },
                onScrubPercent = { pct ->
                    val (ch, frac) = EpubReaderEngine.mapProgressPctToChapterAndFrac(pb.chapters, pct)
                    jumpToPosition(ch, targetFrac = frac)
                },
                onUndoJump = {
                    val spot = undoSpot
                    if (spot != null) {
                        undoSpot = null
                        jumpToPosition(spot.first, spot.second, recordUndo = false)
                    }
                }
            )
        }
    }
}
