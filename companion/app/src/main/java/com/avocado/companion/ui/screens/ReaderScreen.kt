package com.avocado.companion.ui.screens

import android.app.Activity
import android.view.KeyEvent
import androidx.activity.compose.BackHandler
import androidx.compose.animation.AnimatedVisibility
import androidx.compose.animation.fadeIn
import androidx.compose.animation.fadeOut
import androidx.compose.animation.slideInVertically
import androidx.compose.animation.slideOutVertically
import androidx.compose.foundation.BorderStroke
import androidx.compose.foundation.background
import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.WindowInsets
import androidx.compose.foundation.layout.asPaddingValues
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.navigationBarsPadding
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.safeDrawing
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.lazy.rememberLazyListState
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.automirrored.outlined.Undo
import androidx.compose.material.icons.outlined.Close
import androidx.compose.material3.CircularProgressIndicator
import androidx.compose.material3.Icon
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Surface
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.DisposableEffect
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.collectAsState
import androidx.compose.runtime.derivedStateOf
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableFloatStateOf
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.mutableLongStateOf
import androidx.compose.runtime.mutableStateMapOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberCoroutineScope
import androidx.compose.runtime.rememberUpdatedState
import androidx.compose.runtime.setValue
import androidx.compose.runtime.snapshotFlow
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.platform.LocalClipboardManager
import androidx.compose.ui.platform.LocalView
import androidx.compose.ui.text.AnnotatedString
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.style.TextAlign
import androidx.compose.ui.unit.dp
import androidx.core.view.WindowCompat
import com.avocado.companion.MainActivity
import com.avocado.companion.data.local.BookEntity
import com.avocado.companion.data.local.ClippingEntity
import com.avocado.companion.data.local.ReaderBookmark
import com.avocado.companion.engine.EpubReaderEngine
import com.avocado.companion.engine.ParsedBook
import com.avocado.companion.engine.ReaderBlock
import com.avocado.companion.engine.ResolvedBookLink
import com.avocado.companion.ui.MainViewModel
import com.avocado.companion.ui.components.ButtonStyle
import com.avocado.companion.ui.components.FolioButton
import com.avocado.companion.ui.components.Space
import com.avocado.companion.ui.screens.reader.HighlightInk
import com.avocado.companion.ui.screens.reader.PlayBooksHorizontalPager
import com.avocado.companion.ui.screens.reader.ReaderAppearanceSheet
import com.avocado.companion.ui.screens.reader.ReaderFootnoteSheet
import com.avocado.companion.ui.screens.reader.ReaderImageViewerOverlay
import com.avocado.companion.ui.screens.reader.ReaderNavigationSheet
import com.avocado.companion.ui.screens.reader.ReaderOverlayChrome
import com.avocado.companion.ui.screens.reader.ReaderPassageSheet
import com.avocado.companion.ui.screens.reader.ReaderRunningHeader
import com.avocado.companion.ui.screens.reader.ReaderScrollView
import com.avocado.companion.ui.screens.reader.ReaderSearchSheet
import com.avocado.companion.ui.screens.reader.ReaderStationaryFooter
import com.avocado.companion.ui.screens.reader.ReaderTheme
import com.avocado.companion.ui.screens.reader.rememberReaderTtsController
import com.avocado.companion.ui.theme.Folio
import kotlinx.coroutines.flow.distinctUntilChanged
import kotlinx.coroutines.flow.drop
import kotlinx.coroutines.launch
import kotlin.math.abs
import kotlin.math.roundToInt

@Composable
fun ReaderScreen(
    vm: MainViewModel,
    book: BookEntity,
    bookClippings: List<ClippingEntity>,
    isConnected: Boolean,
    initialClipPeek: ClippingEntity? = null,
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

    // Keep system bars invariant so showing/hiding overlay chrome causes zero text reflow.
    DisposableEffect(theme) {
        val window = (view.context as? Activity)?.window
        val ctrl = window?.let { WindowCompat.getInsetsController(it, view) }
        if (ctrl != null) {
            val lightIcons = !theme.isDark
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
    var searchPrefill by remember { mutableStateOf("") }
    var highlightTarget by remember { mutableStateOf<Triple<Int, Int, String>?>(null) }
    var zoomImage by remember { mutableStateOf<Pair<String, String>?>(null) }
    var footnoteLink by remember { mutableStateOf<ResolvedBookLink?>(null) }

    var bookmarks by remember(book.relPath) { mutableStateOf(vm.getBookBookmarks(book.relPath)) }
    var highlightInks by remember(book.relPath) { mutableStateOf(vm.getHighlightInks(book.relPath)) }

    var livePara by remember(book.relPath) { mutableIntStateOf(0) }
    var livePageInChapter by remember(book.relPath) { mutableIntStateOf(0) }
    var liveTotalPages by remember(book.relPath) { mutableIntStateOf(1) }
    var liveChapterFrac by remember(book.relPath) { mutableFloatStateOf(0f) }
    var lastFlushedMs by remember(book.relPath) { mutableLongStateOf(System.currentTimeMillis()) }
    var lastDbPersistMs by remember(book.relPath) { mutableLongStateOf(0L) }
    var exitedOnBack by remember(book.relPath) { mutableStateOf(false) }
    var clippingPeekActive by remember(book.relPath, initialClipPeek?.id) { mutableStateOf(initialClipPeek != null) }
    var resumeAnchor by remember(book.relPath) { mutableStateOf<Triple<Int, Int, Float?>?>(null) }
    val latestConnected by rememberUpdatedState(isConnected)
    val latestBook by rememberUpdatedState(parsedBook)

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
        if (clippingPeekActive && !pushLive) return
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
        pushLive: Boolean = false,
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

    val tts = rememberReaderTtsController(
        scope = scope,
        onRequestBlocks = { ch ->
            val pbNow = latestBook ?: return@rememberReaderTtsController emptyList()
            val blocks = chapterBlocksMap[ch]
                ?: EpubReaderEngine.loadChapterBlocks(pbNow, ch).also { chapterBlocksMap[ch] = it }
            blocks.map { if (it.kind.name == "IMAGE") "" else it.text }
        },
        onParagraphSpoken = { ch, pIdx ->
            if (ch != chapterIdx || abs(pIdx - livePara) > 1) {
                jumpToPosition(ch, pIdx, recordUndo = false, pushLive = false)
            }
        },
        onError = {}
    )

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
            zoomImage != null -> zoomImage = null
            footnoteLink != null -> footnoteLink = null
            showAppearance -> showAppearance = false
            showMarks -> showMarks = false
            showSearch -> showSearch = false
            highlightTarget != null -> highlightTarget = null
            chromeVisible -> chromeVisible = false
            else -> {
                exitedOnBack = true
                tts.stop()
                persistProgressFrac(chapterIdx, livePara, liveChapterFrac, pushLive = false, forceDb = true)
                onBack()
            }
        }
    }

    // Initial book load + restore saved primary e-reader position (or open at initialClipPeek)
    LaunchedEffect(book.relPath, book.localFilePath, initialClipPeek?.id) {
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
            val anchor = when {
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
            resumeAnchor = anchor
            val clip = initialClipPeek
            if (clip != null) {
                val clipCh = clip.chapterIdx.coerceIn(0, pb.chapters.lastIndex)
                val clipBlocks = EpubReaderEngine.loadChapterBlocks(pb, clipCh)
                val matchedPara = EpubReaderEngine.findParagraphMatchingClip(
                    paragraphs = clipBlocks.map { it.text },
                    clipText = clip.text,
                    fallbackIdx = clip.pageIdx
                )
                chapterBlocksMap[clipCh] = clipBlocks
                pendingTargetPara = matchedPara
                pendingTargetFrac = null
                chapterIdx = clipCh
                clippingPeekActive = true
            } else {
                val (initCh, initPara, initFrac) = anchor
                chapterBlocksMap[initCh] = EpubReaderEngine.loadChapterBlocks(pb, initCh)
                pendingTargetPara = if (initFrac == null) initPara else null
                pendingTargetFrac = initFrac
                chapterIdx = initCh
                clippingPeekActive = false
            }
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
                ?: pendingTargetPara
                ?: livePara
            val safeP = targetP.coerceIn(0, (blocks.size - 1).coerceAtLeast(0))
            pendingTargetPara = null
            pendingTargetFrac = null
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
                persistProgressFrac(chapterIdx, livePara, liveChapterFrac, pushLive = false, forceDb = true)
            }
        }
    }

    val pb = parsedBook
    val currentChapter = pb?.chapters?.getOrNull(chapterIdx)
    val currentBlocks = chapterBlocksMap[chapterIdx]
    val livePct = if (pb != null) {
        EpubReaderEngine.computeProgressPctFromFrac(pb.chapters, chapterIdx, liveChapterFrac)
    } else book.progressPct
    val (chMinLeft, bookMinLeft) = remember(pb, chapterIdx, liveChapterFrac) {
        if (pb != null) EpubReaderEngine.estimateMinutesLeft(pb.chapters, chapterIdx, liveChapterFrac) else 1 to 1
    }

    val isBookmarkedHere = remember(bookmarks, chapterIdx, livePara) {
        bookmarks.any { it.chapterIdx == chapterIdx && abs(it.paraIdx - livePara) <= 1 }
    }

    val horizPadDp = when (rp.marginMode) {
        0 -> 14.dp
        2 -> 32.dp
        else -> 22.dp
    }

    fun toggleBookmarkAtCurrentSpot() {
        val next = if (isBookmarkedHere) {
            bookmarks.filterNot { it.chapterIdx == chapterIdx && abs(it.paraIdx - livePara) <= 1 }
        } else {
            val preview = currentBlocks?.getOrNull(livePara)?.text?.take(64).orEmpty()
            bookmarks + ReaderBookmark(chapterIdx, livePara, preview, System.currentTimeMillis() / 1000L)
        }
        bookmarks = next
        vm.saveBookBookmarks(book.relPath, next)
    }

    fun handleLinkTap(rawHref: String) {
        val bookObj = pb ?: return
        scope.launch {
            val resolved = EpubReaderEngine.resolveBookLink(bookObj, chapterIdx, rawHref)
            if (resolved != null) {
                footnoteLink = resolved
            }
        }
    }

    if (showMarks && pb != null) {
        ReaderNavigationSheet(
            pb = pb,
            currentChapterIdx = chapterIdx,
            currentPct = livePct,
            bookmarks = bookmarks,
            clippings = bookClippings,
            highlightInks = highlightInks,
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
                    if (!clippingPeekActive) {
                        resumeAnchor = Triple(chapterIdx, livePara, liveChapterFrac)
                    }
                    clippingPeekActive = true
                    jumpToPosition(clip.chapterIdx, matchedPara, pushLive = false)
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
        ReaderSearchSheet(
            pb = pb,
            initialQuery = searchPrefill,
            onJumpHit = { hit -> jumpToPosition(hit.chapterIdx, hit.paraIdx) },
            onDismiss = {
                showSearch = false
                searchPrefill = ""
            }
        )
    }

    val hlTarget = highlightTarget
    if (hlTarget != null) {
        val (hlCh, paraIdx, paraText) = hlTarget
        val existingClip = bookClippings.firstOrNull { c ->
            c.chapterIdx == hlCh && (paraText.contains(c.text.trim()) || c.text.trim().contains(paraText.take(40)))
        }
        val curInk = HighlightInk.fromId(
            existingClip?.let { highlightInks[it.text.trim().take(48)] }
        )
        ReaderPassageSheet(
            bookTitle = pb?.title ?: book.title,
            chapterIdx = hlCh,
            paraIdx = paraIdx,
            paraText = paraText,
            existingClip = existingClip,
            initialInk = curInk,
            onSaveHighlight = { note, ink ->
                val clipKeyText = existingClip?.text ?: paraText.take(360)
                vm.setHighlightInk(book.relPath, clipKeyText, ink.name)
                highlightInks = vm.getHighlightInks(book.relPath)
                if (existingClip != null) {
                    vm.updateReaderHighlightNote(existingClip, note)
                } else {
                    vm.addReaderHighlight(
                        book = book,
                        chapterIdx = hlCh,
                        pageIdx = paraIdx,
                        text = clipKeyText,
                        note = note
                    )
                }
            },
            onDeleteHighlight = { clip -> vm.deleteClipping(clip) },
            onReadFromHere = { tts.startAt(hlCh, paraIdx) },
            onSearchPhrase = { phrase ->
                searchPrefill = phrase
                showSearch = true
            },
            onCopyText = { txt -> clipboard.setText(AnnotatedString(txt)) },
            onDismiss = { highlightTarget = null }
        )
    }

    val activeNote = footnoteLink
    if (activeNote != null) {
        ReaderFootnoteSheet(
            link = activeNote,
            onJumpTarget = {
                jumpToPosition(activeNote.targetChapterIdx, activeNote.targetParaIdx)
            },
            onDismiss = { footnoteLink = null }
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
            else -> {
                Column(modifier = Modifier.fillMaxSize()) {
                    // Stationary header anchored OUTSIDE horizontal pager & vertical scroll view
                    ReaderRunningHeader(
                        theme = theme,
                        bookTitle = pb.title.ifBlank { book.title },
                        chapterTitle = currentChapter.title,
                        showRunningHeader = rp.showRunningHeader,
                        isBookmarked = isBookmarkedHere,
                        horizPadDp = horizPadDp,
                        onToggleBookmark = ::toggleBookmarkAtCurrentSpot,
                        onToggleChrome = { chromeVisible = !chromeVisible }
                    )

                    Box(modifier = Modifier.weight(1f).fillMaxWidth()) {
                        val speakingTarget = if (tts.isActive) tts.speakingChapterIdx to tts.speakingParaIdx else null
                        if (rp.pagedMode) {
                            PlayBooksHorizontalPager(
                                pb = pb,
                                chapterIdx = chapterIdx,
                                chapterBlocksMap = chapterBlocksMap,
                                rp = rp,
                                theme = theme,
                                horizPadDp = horizPadDp,
                                chapterClippings = bookClippings,
                                highlightInks = highlightInks,
                                speakingTarget = speakingTarget,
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
                                        persistProgressFrac(newCh, approxP, pgFrac, pushLive = false)
                                    }
                                },
                                onToggleChrome = { chromeVisible = !chromeVisible },
                                onLongPressParagraph = { ch, pIdx, pTxt -> highlightTarget = Triple(ch, pIdx, pTxt) },
                                onTapImage = { path, alt -> zoomImage = path to alt },
                                onTapLink = ::handleLinkTap
                            )
                        } else {
                            ReaderScrollView(
                                pb = pb,
                                chapterIdx = chapterIdx,
                                chapterTitle = currentChapter.title,
                                blocks = currentBlocks,
                                rp = rp,
                                theme = theme,
                                horizPadDp = horizPadDp,
                                listState = listState,
                                clippings = bookClippings,
                                highlightInks = highlightInks,
                                speakingParaIdx = if (tts.isActive && tts.speakingChapterIdx == chapterIdx) tts.speakingParaIdx else null,
                                onToggleChrome = { chromeVisible = !chromeVisible },
                                onLongPressParagraph = { ch, pIdx, pTxt -> highlightTarget = Triple(ch, pIdx, pTxt) },
                                onTapImage = { path, alt -> zoomImage = path to alt },
                                onTapLink = ::handleLinkTap,
                                onJumpChapter = { targetCh -> jumpToPosition(targetCh, 0, targetFrac = 0f) }
                            )
                        }
                    }

                    // Stationary footer anchored OUTSIDE horizontal pager & vertical scroll view
                    ReaderStationaryFooter(
                        theme = theme,
                        chapterTitle = currentChapter.title,
                        chapterIdx = chapterIdx,
                        chaptersCount = pb.chapters.size,
                        pageInChapter = livePageInChapter,
                        totalPagesInChapter = liveTotalPages,
                        livePct = livePct,
                        chMinutesLeft = chMinLeft,
                        bookMinutesLeft = bookMinLeft,
                        pagedMode = rp.pagedMode,
                        showTimeLeft = rp.showTimeLeft,
                        horizPadDp = horizPadDp,
                        onToggleChrome = { chromeVisible = !chromeVisible }
                    )
                }
            }
        }

        if (pb != null) {
            AnimatedVisibility(
                visible = clippingPeekActive && !chromeVisible,
                enter = fadeIn() + slideInVertically { it / 2 },
                exit = fadeOut() + slideOutVertically { it / 2 },
                modifier = Modifier
                    .align(Alignment.BottomCenter)
                    .navigationBarsPadding()
                    .padding(bottom = 36.dp)
            ) {
                Surface(
                    shape = RoundedCornerShape(999.dp),
                    color = Folio.PaperRaised,
                    border = BorderStroke(1.dp, Folio.Rule),
                    shadowElevation = 4.dp
                ) {
                    Row(
                        modifier = Modifier.padding(start = 14.dp, end = 6.dp, top = 6.dp, bottom = 6.dp),
                        verticalAlignment = Alignment.CenterVertically,
                        horizontalArrangement = Arrangement.spacedBy(8.dp)
                    ) {
                        Row(
                            modifier = Modifier.clickable {
                                val anchor = resumeAnchor
                                clippingPeekActive = false
                                if (anchor != null) {
                                    jumpToPosition(anchor.first, anchor.second, targetFrac = anchor.third, pushLive = false, recordUndo = false)
                                }
                            },
                            verticalAlignment = Alignment.CenterVertically,
                            horizontalArrangement = Arrangement.spacedBy(6.dp)
                        ) {
                            Icon(Icons.AutoMirrored.Outlined.Undo, null, tint = Folio.Leaf, modifier = Modifier.size(16.dp))
                            Text(
                                text = "Resume · ${book.progressPct}%",
                                style = MaterialTheme.typography.labelMedium,
                                fontWeight = FontWeight.SemiBold,
                                color = Folio.Ink
                            )
                        }
                        Icon(
                            imageVector = Icons.Outlined.Close,
                            contentDescription = "Stay here",
                            tint = Folio.InkFaint,
                            modifier = Modifier
                                .size(18.dp)
                                .clickable { clippingPeekActive = false }
                        )
                    }
                }
            }

            ReaderOverlayChrome(
                visible = chromeVisible,
                theme = theme,
                chapters = pb.chapters,
                chapterTitle = currentChapter?.title.orEmpty(),
                bookTitle = pb.title.ifBlank { book.title },
                chapterIdx = chapterIdx,
                pageInChapter = livePageInChapter,
                totalPagesInChapter = liveTotalPages,
                livePct = livePct,
                isBookmarkedHere = isBookmarkedHere,
                isConnected = isConnected,
                canUndoJump = undoSpot != null,
                ttsActive = tts.isActive,
                ttsSpeaking = tts.isSpeaking,
                ttsSpeed = tts.speed,
                onBack = {
                    exitedOnBack = true
                    tts.stop()
                    persistProgressFrac(chapterIdx, livePara, liveChapterFrac, pushLive = false, forceDb = true)
                    onBack()
                },
                onToggleBookmark = ::toggleBookmarkAtCurrentSpot,
                onOpenSearch = {
                    searchPrefill = ""
                    showSearch = true
                },
                onOpenMarks = { showMarks = true },
                onOpenAppearance = { showAppearance = true },
                onToggleReadAloud = {
                    if (tts.isActive) tts.stop() else tts.startAt(chapterIdx, livePara)
                },
                onTtsPlayPause = { tts.togglePlayPause() },
                onTtsPrev = { tts.skipPrev() },
                onTtsNext = { tts.skipNext() },
                onTtsCycleSpeed = { tts.cycleSpeed() },
                onTtsStop = { tts.stop() },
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
                },
                onPushSpotToReader = {
                    clippingPeekActive = false
                    resumeAnchor = null
                    persistProgressFrac(chapterIdx, livePara, liveChapterFrac, pushLive = true, forceDb = true)
                }
            )
        }

        val activeZoom = zoomImage
        if (activeZoom != null && pb != null) {
            ReaderImageViewerOverlay(
                sourceFile = pb.sourceFile,
                imagePath = activeZoom.first,
                altText = activeZoom.second,
                onDismiss = { zoomImage = null }
            )
        }

        // Play Books Night Light warm amber screen overlay (non-blocking)
        if (rp.warmTint > 0.01f) {
            Box(
                modifier = Modifier
                    .fillMaxSize()
                    .background(Color(0xFFFF8F00).copy(alpha = (rp.warmTint * 0.42f).coerceIn(0f, 0.25f)))
            )
        }
    }
}
