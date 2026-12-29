package com.avocado.companion.ui.screens.reader

import androidx.compose.foundation.Image
import androidx.compose.foundation.background
import androidx.compose.foundation.clickable
import androidx.compose.foundation.gestures.detectTapGestures
import androidx.compose.foundation.interaction.MutableInteractionSource
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.BoxWithConstraints
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.ExperimentalLayoutApi
import androidx.compose.foundation.layout.IntrinsicSize
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.WindowInsets
import androidx.compose.foundation.layout.WindowInsetsSides
import androidx.compose.foundation.layout.asPaddingValues
import androidx.compose.foundation.layout.fillMaxHeight
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.only
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.safeDrawing
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.layout.widthIn
import androidx.compose.foundation.pager.HorizontalPager
import androidx.compose.foundation.pager.rememberPagerState
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material3.HorizontalDivider
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableFloatStateOf
import androidx.compose.runtime.mutableIntStateOf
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
import androidx.compose.ui.input.pointer.pointerInput
import androidx.compose.ui.layout.ContentScale
import androidx.compose.ui.layout.boundsInRoot
import androidx.compose.ui.layout.onGloballyPositioned
import androidx.compose.ui.layout.positionInRoot
import androidx.compose.ui.platform.LocalDensity
import androidx.compose.ui.text.AnnotatedString
import androidx.compose.ui.text.TextMeasurer
import androidx.compose.ui.text.TextStyle
import androidx.compose.ui.text.font.FontFamily
import androidx.compose.ui.text.font.FontStyle
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.rememberTextMeasurer
import androidx.compose.ui.text.style.TextAlign
import androidx.compose.ui.unit.Constraints
import androidx.compose.ui.unit.Dp
import androidx.compose.ui.unit.LayoutDirection
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import com.avocado.companion.data.local.ClippingEntity
import com.avocado.companion.data.local.ReaderPrefs
import com.avocado.companion.engine.BlockKind
import com.avocado.companion.engine.EpubReaderEngine
import com.avocado.companion.engine.InlineLink
import com.avocado.companion.engine.InlineSpan
import com.avocado.companion.engine.ParsedBook
import com.avocado.companion.engine.ReaderBlock
import com.avocado.companion.ui.theme.Folio
import kotlinx.coroutines.flow.distinctUntilChanged
import kotlinx.coroutines.launch
import kotlin.math.roundToInt

internal data class PageSegment(
    val paraIdx: Int,
    val text: String,
    val sliceOffsetInBlock: Int = 0,
    val kind: BlockKind = BlockKind.BODY,
    val isContinuation: Boolean = false,
    val applyIndent: Boolean = false,
    val imagePath: String = "",
    val imageRatio: Float = 0f,
    val imageHeightDp: Int = 0,
    val spans: List<InlineSpan> = emptyList(),
    val links: List<InlineLink> = emptyList()
)

internal data class MeasuredPage(
    val chapterIdx: Int,
    val chapterTitle: String,
    val chapterTotalChars: Int,
    val pageInChapter: Int,
    val totalPagesInChapter: Int,
    val firstParaIdx: Int,
    val charStartOffset: Int,
    val charEndOffset: Int,
    val segments: List<PageSegment>
) {
    val chapterFrac: Float
        get() = when {
            totalPagesInChapter <= 1 -> if (pageInChapter == 0) 0f else 1f
            pageInChapter == 0 -> 0f
            pageInChapter >= totalPagesInChapter - 1 -> 1f
            else -> (charStartOffset.toFloat() / chapterTotalChars.coerceAtLeast(1).toFloat()).coerceIn(0f, 1f)
        }
}

internal fun measureChapterPages(
    chapterIdx: Int,
    chapterTitle: String,
    blocks: List<ReaderBlock>,
    textMeasurer: TextMeasurer,
    bodyStyle: TextStyle,
    chapterHeadingStyle: TextStyle,
    theme: ReaderTheme,
    innerWidthPx: Int,
    innerHeightPx: Int,
    paraGapPx: Int,
    headingExtraPx: Int,
    quoteInsetPx: Int,
    densityScale: Float = 2.75f
): List<MeasuredPage> {
    val widthPx = innerWidthPx.coerceAtLeast(120)
    val heightPx = innerHeightPx.coerceAtLeast(160)
    val totalChars = blocks.sumOf {
        if (it.kind == BlockKind.IMAGE) 180 else it.text.trim().length
    }.coerceAtLeast(1)

    if (blocks.isEmpty()) {
        return listOf(MeasuredPage(chapterIdx, chapterTitle, 1, 0, 1, 0, 0, 0, emptyList()))
    }

    val titleResult = textMeasurer.measure(
        AnnotatedString(chapterTitle.ifBlank { "Chapter ${chapterIdx + 1}" }),
        chapterHeadingStyle,
        constraints = Constraints(maxWidth = widthPx)
    )
    val firstPageHeaderHeight = (titleResult.size.height + headingExtraPx).coerceAtMost(heightPx / 2)

    val subHeadingStyle = bodyStyle.copy(
        fontSize = (bodyStyle.fontSize.value * 1.15f).sp,
        lineHeight = (bodyStyle.lineHeight.value * 1.12f).sp,
        fontWeight = FontWeight.SemiBold,
        textAlign = TextAlign.Start
    )
    val quoteStyle = bodyStyle.copy(
        fontStyle = FontStyle.Italic,
        fontSize = (bodyStyle.fontSize.value * 0.94f).sp,
        textAlign = TextAlign.Start
    )
    val codeStyle = bodyStyle.copy(
        fontFamily = FontFamily.Monospace,
        fontSize = (bodyStyle.fontSize.value * 0.88f).sp,
        lineHeight = (bodyStyle.lineHeight.value * 0.90f).sp,
        textAlign = TextAlign.Start
    )
    val breakStyle = bodyStyle.copy(textAlign = TextAlign.Center)

    val rawPages = mutableListOf<Triple<List<PageSegment>, Int, Int>>()
    var curSegs = mutableListOf<PageSegment>()
    var usedHeight = firstPageHeaderHeight
    var pageStartChar = 0
    var accChars = 0

    fun flushPage(endCharOffset: Int) {
        if (curSegs.isEmpty() && rawPages.isNotEmpty()) return
        rawPages += Triple(curSegs.toList(), pageStartChar, endCharOffset)
        curSegs = mutableListOf()
        usedHeight = 0
        pageStartChar = endCharOffset
    }

    val breakExtraPx = (paraGapPx * 0.7f).roundToInt()
    val imgMaxH = (heightPx * 0.68f).roundToInt().coerceAtLeast(120)
    var prevKind: BlockKind? = null

    for ((pIdx, blk) in blocks.withIndex()) {
        val kind = blk.kind
        if (kind == BlockKind.IMAGE && blk.imagePath.isNotBlank()) {
            prevKind = kind
            val ratio = blk.imageRatio.takeIf { it > 0.1f } ?: 1.33f
            val targetPx = (widthPx / ratio).roundToInt().coerceIn(96, imgMaxH)
            val gap = if (curSegs.isEmpty()) 0 else paraGapPx + breakExtraPx
            if (usedHeight + gap + targetPx > heightPx && (curSegs.isNotEmpty() || (rawPages.isEmpty() && usedHeight > 0))) {
                flushPage(accChars)
            }
            val actualGap = if (curSegs.isEmpty()) 0 else paraGapPx + breakExtraPx
            val imgDp = (targetPx / densityScale.coerceAtLeast(1f)).roundToInt().coerceAtLeast(48)
            curSegs += PageSegment(
                paraIdx = pIdx,
                text = blk.text,
                kind = BlockKind.IMAGE,
                imagePath = blk.imagePath,
                imageRatio = ratio,
                imageHeightDp = imgDp
            )
            usedHeight += actualGap + targetPx
            accChars += 180
            continue
        }

        val text = blk.text.trim()
        if (text.isEmpty()) continue
        val indentAllowed = (kind == BlockKind.BODY && prevKind == BlockKind.BODY && text.length >= 40)
        prevKind = kind

        val segStyle = when (kind) {
            BlockKind.HEADING -> subHeadingStyle
            BlockKind.QUOTE -> quoteStyle
            BlockKind.CODE_BLOCK -> codeStyle
            BlockKind.SCENE_BREAK -> breakStyle
            else -> bodyStyle
        }
        val maxW = when (kind) {
            BlockKind.QUOTE, BlockKind.CODE_BLOCK -> (widthPx - quoteInsetPx).coerceAtLeast(100)
            else -> widthPx
        }
        val c = Constraints(maxWidth = maxW)

        var startChar = 0
        while (startChar < text.length) {
            val isCont = startChar > 0
            val remaining = text.length - startChar
            val chunkLimit = if (remaining > 2600) {
                val cut = text.lastIndexOf(' ', startChar + 2600)
                if (cut > startChar + 200) cut - startChar else 2600
            } else remaining
            val rawRem = text.substring(startChar, startChar + chunkLimit)
            val displayAnnotated = buildStyledSegmentText(
                rawText = rawRem,
                kind = kind,
                isContinuation = isCont,
                applyIndent = indentAllowed,
                spans = blk.spans,
                links = blk.links,
                sliceOffsetInBlock = startChar,
                baseFontSizeSp = bodyStyle.fontSize.value,
                theme = theme,
                highlightInk = null,
                onLinkTap = null
            )
            val gap = when {
                curSegs.isEmpty() -> 0
                kind == BlockKind.SCENE_BREAK || kind == BlockKind.HEADING || kind == BlockKind.QUOTE || kind == BlockKind.CODE_BLOCK -> paraGapPx + breakExtraPx
                else -> paraGapPx
            }
            val avail = heightPx - usedHeight - gap
            val sceneExtraH = if (kind == BlockKind.SCENE_BREAK || kind == BlockKind.CODE_BLOCK) breakExtraPx else 0

            val layout = textMeasurer.measure(displayAnnotated, segStyle, constraints = c)
            if (layout.size.height + sceneExtraH <= avail && startChar + chunkLimit >= text.length) {
                curSegs += PageSegment(
                    paraIdx = pIdx,
                    text = rawRem,
                    sliceOffsetInBlock = startChar,
                    kind = kind,
                    isContinuation = isCont,
                    applyIndent = indentAllowed,
                    spans = blk.spans,
                    links = blk.links
                )
                usedHeight += gap + layout.size.height + sceneExtraH
                accChars += rawRem.length
                startChar = text.length
            } else {
                var fitLine = -1
                for (ln in 0 until layout.lineCount) {
                    if (layout.getLineBottom(ln) + sceneExtraH <= avail.toFloat()) {
                        fitLine = ln
                    } else {
                        break
                    }
                }
                if (fitLine < 0) {
                    if (curSegs.isNotEmpty() || (rawPages.isEmpty() && usedHeight > 0)) {
                        flushPage(accChars)
                        continue
                    }
                    fitLine = 0
                }
                val prefixAdded = displayAnnotated.length - rawRem.length
                val endOffsetInDisplay = layout.getLineEnd(fitLine, visibleEnd = true).coerceAtLeast(prefixAdded + 1)
                val endOffset = (endOffsetInDisplay - prefixAdded).coerceIn(1, rawRem.length)
                val slice = rawRem.substring(0, endOffset).trimEnd()
                if (slice.isNotEmpty()) {
                    curSegs += PageSegment(
                        paraIdx = pIdx,
                        text = slice,
                        sliceOffsetInBlock = startChar,
                        kind = kind,
                        isContinuation = isCont,
                        applyIndent = indentAllowed,
                        spans = blk.spans,
                        links = blk.links
                    )
                    accChars += endOffset
                }
                startChar += endOffset
                while (startChar < text.length && text[startChar].isWhitespace()) {
                    startChar++
                    accChars++
                }
                flushPage(accChars)
            }
        }
    }
    if (curSegs.isNotEmpty() || rawPages.isEmpty()) {
        rawPages += Triple(curSegs.toList(), pageStartChar, totalChars)
    }

    val totalPages = rawPages.size.coerceAtLeast(1)
    return rawPages.mapIndexed { idx, (segs, startOff, endOff) ->
        MeasuredPage(
            chapterIdx = chapterIdx,
            chapterTitle = chapterTitle,
            chapterTotalChars = totalChars,
            pageInChapter = idx,
            totalPagesInChapter = totalPages,
            firstParaIdx = segs.firstOrNull()?.paraIdx ?: 0,
            charStartOffset = startOff,
            charEndOffset = endOff,
            segments = segs
        )
    }
}

/**
 * Pure HorizontalPager reading canvas placed BETWEEN [ReaderRunningHeader] and
 * [ReaderStationaryFooter] so header/footer never slide when swiping pages.
 */
@OptIn(ExperimentalLayoutApi::class)
@Composable
internal fun PlayBooksHorizontalPager(
    pb: ParsedBook,
    chapterIdx: Int,
    chapterBlocksMap: Map<Int, List<ReaderBlock>>,
    rp: ReaderPrefs,
    theme: ReaderTheme,
    horizPadDp: Dp,
    chapterClippings: List<ClippingEntity>,
    highlightInks: Map<String, String>,
    speakingTarget: Pair<Int, Int>?,
    jumpSerial: Int,
    pendingTargetPageInChapter: Int? = null,
    pendingTargetPara: Int?,
    pendingTargetFrac: Float?,
    externalTurnCmd: Pair<Int, Int>,
    onCurrentPageChanged: (MeasuredPage) -> Unit,
    onChapterSwiped: (newChapterIdx: Int, pageInChapter: Int, chapterFrac: Float) -> Unit,
    onToggleChrome: () -> Unit,
    onLongPressParagraph: (chapterIdx: Int, paraIdx: Int, paraText: String) -> Unit,
    onTapImage: (imagePath: String, altText: String) -> Unit,
    onTapLink: (href: String) -> Unit
) {
    val textMeasurer = rememberTextMeasurer(cacheSize = 64)
    val density = LocalDensity.current
    val fontFamily = remember(rp.fontId, rp.useSerif) {
        ReaderFontChoice.fromId(rp.fontId, rp.useSerif).family
    }
    val textAlign = if (rp.justified) TextAlign.Justify else TextAlign.Start

    val bodyStyle = remember(rp.fontSizeSp, rp.lineHeightMult, fontFamily, textAlign) {
        TextStyle(
            fontSize = rp.fontSizeSp.sp,
            lineHeight = (rp.fontSizeSp * rp.lineHeightMult).sp,
            fontFamily = fontFamily,
            textAlign = textAlign
        )
    }
    val headingStyle = MaterialTheme.typography.headlineSmall.copy(
        fontFamily = fontFamily,
        fontWeight = FontWeight.SemiBold
    )

    val safeHorizPad = WindowInsets.safeDrawing.only(WindowInsetsSides.Horizontal).asPaddingValues()

    BoxWithConstraints(modifier = Modifier.fillMaxSize().background(theme.bg)) {
        val topPadDp = 8.dp
        val bottomPadDp = 8.dp
        val safeStartDp = safeHorizPad.calculateLeftPadding(LayoutDirection.Ltr)
        val safeEndDp = safeHorizPad.calculateRightPadding(LayoutDirection.Ltr)
        val availW = (maxWidth - safeStartDp - safeEndDp).coerceAtLeast(200.dp)
        val columnMaxW = minOf(availW, 620.dp)
        val innerWidthPx = with(density) { (columnMaxW - horizPadDp * 2).toPx().roundToInt() }
        val innerHeightPx = with(density) { (maxHeight - topPadDp - bottomPadDp).toPx().roundToInt() }
        val paraGapPx = with(density) { 8.dp.toPx().roundToInt() }
        val headingExtraPx = with(density) { 38.dp.toPx().roundToInt() }
        val quoteInsetPx = with(density) { 20.dp.toPx().roundToInt() }
        val scope = rememberCoroutineScope()

        val prevBlocks = chapterBlocksMap[chapterIdx - 1]
        val curBlocks = chapterBlocksMap[chapterIdx]
        val nextBlocks = chapterBlocksMap[chapterIdx + 1]
        val pageCache = remember(pb, innerWidthPx, innerHeightPx, bodyStyle, headingStyle, theme) {
            HashMap<Int, List<MeasuredPage>>()
        }

        fun getOrMeasure(ch: Int, blks: List<ReaderBlock>?): List<MeasuredPage> {
            if (blks == null || ch !in pb.chapters.indices) return emptyList()
            return pageCache.getOrPut(ch) {
                measureChapterPages(
                    chapterIdx = ch,
                    chapterTitle = pb.chapters.getOrNull(ch)?.title.orEmpty(),
                    blocks = blks,
                    textMeasurer = textMeasurer,
                    bodyStyle = bodyStyle,
                    chapterHeadingStyle = headingStyle,
                    theme = theme,
                    innerWidthPx = innerWidthPx,
                    innerHeightPx = innerHeightPx,
                    paraGapPx = paraGapPx,
                    headingExtraPx = headingExtraPx,
                    quoteInsetPx = quoteInsetPx,
                    densityScale = density.density
                )
            }
        }

        val prevPages = remember(chapterIdx, prevBlocks, pageCache) { getOrMeasure(chapterIdx - 1, prevBlocks) }
        val curPages = remember(chapterIdx, curBlocks, pageCache) { getOrMeasure(chapterIdx, curBlocks) }
        val nextPages = remember(chapterIdx, nextBlocks, pageCache) { getOrMeasure(chapterIdx + 1, nextBlocks) }

        if (curPages.isEmpty()) return@BoxWithConstraints

        val windowPages = remember(prevPages, curPages, nextPages) {
            prevPages + curPages + nextPages
        }
        val curStartOffset = prevPages.size
        val latestWindow by rememberUpdatedState(windowPages)
        val latestChapterIdx by rememberUpdatedState(chapterIdx)
        val latestPrevBlocks by rememberUpdatedState(prevBlocks)
        val latestCurBlocks by rememberUpdatedState(curBlocks)
        val latestNextBlocks by rememberUpdatedState(nextBlocks)

        var anchoredPara by remember(pb, chapterIdx, jumpSerial) { mutableIntStateOf(-1) }

        val initialLocalPage = remember(chapterIdx, curPages.size, jumpSerial, pendingTargetPageInChapter, pendingTargetPara, pendingTargetFrac) {
            when {
                anchoredPara >= 0 -> curPages.indexOfLast { it.firstParaIdx <= anchoredPara }.coerceAtLeast(0)
                pendingTargetPageInChapter != null -> pendingTargetPageInChapter
                pendingTargetFrac != null -> ((pendingTargetFrac.coerceIn(0f, 1f)) * (curPages.size - 1)).roundToInt()
                pendingTargetPara != null -> curPages.indexOfLast { it.firstParaIdx <= pendingTargetPara }.coerceAtLeast(0)
                else -> 0
            }.coerceIn(0, (curPages.size - 1).coerceAtLeast(0))
        }

        val pagerState = rememberPagerState(
            initialPage = (curStartOffset + initialLocalPage).coerceIn(0, windowPages.lastIndex),
            pageCount = { windowPages.size }
        )

        var lastHandledJump by remember(pb) { mutableIntStateOf(-1) }
        var lastHandledStartOff by remember(pb) { mutableIntStateOf(curStartOffset) }
        var lastHandledCurCount by remember(pb) { mutableIntStateOf(curPages.size) }

        LaunchedEffect(chapterIdx, jumpSerial, curStartOffset, curPages.size) {
            if (jumpSerial != lastHandledJump) {
                lastHandledJump = jumpSerial
                lastHandledStartOff = curStartOffset
                lastHandledCurCount = curPages.size
                val targetGlobal = (curStartOffset + initialLocalPage).coerceIn(0, windowPages.lastIndex)
                if (pagerState.currentPage != targetGlobal && !pagerState.isScrollInProgress) {
                    pagerState.scrollToPage(targetGlobal)
                }
                windowPages.getOrNull(targetGlobal)?.let { onCurrentPageChanged(it) }
            } else if (curPages.size != lastHandledCurCount) {
                lastHandledCurCount = curPages.size
                lastHandledStartOff = curStartOffset
                val targetGlobal = (curStartOffset + initialLocalPage).coerceIn(0, windowPages.lastIndex)
                if (pagerState.currentPage != targetGlobal && !pagerState.isScrollInProgress) {
                    pagerState.scrollToPage(targetGlobal)
                }
                windowPages.getOrNull(targetGlobal)?.let { onCurrentPageChanged(it) }
            } else if (curStartOffset != lastHandledStartOff) {
                val delta = curStartOffset - lastHandledStartOff
                lastHandledStartOff = curStartOffset
                val shifted = (pagerState.currentPage + delta).coerceIn(0, windowPages.lastIndex)
                if (shifted != pagerState.currentPage && !pagerState.isScrollInProgress) {
                    pagerState.scrollToPage(shifted)
                }
            }
        }

        LaunchedEffect(externalTurnCmd.first, windowPages.size) {
            val delta = externalTurnCmd.second
            if (externalTurnCmd.first > 0 && delta != 0) {
                val target = (pagerState.currentPage + delta).coerceIn(0, windowPages.lastIndex)
                if (target != pagerState.currentPage) {
                    pagerState.animateScrollToPage(target)
                }
            }
        }

        LaunchedEffect(pagerState) {
            snapshotFlow { pagerState.settledPage }
                .distinctUntilChanged()
                .collect { settled ->
                    val pg = latestWindow.getOrNull(settled) ?: return@collect
                    if (pg.chapterIdx == latestChapterIdx) {
                        anchoredPara = pg.firstParaIdx
                    }
                    onCurrentPageChanged(pg)
                    if (pg.chapterIdx != latestChapterIdx) {
                        onChapterSwiped(pg.chapterIdx, pg.pageInChapter, pg.chapterFrac)
                    }
                }
        }

        val paraBoundsByPage = remember(windowPages) { HashMap<Int, MutableMap<Int, Pair<Float, Float>>>() }
        var pagerRootTop by remember { mutableFloatStateOf(0f) }

        HorizontalPager(
            state = pagerState,
            beyondViewportPageCount = 1,
            modifier = Modifier
                .fillMaxSize()
                .padding(safeHorizPad)
                .onGloballyPositioned { pagerRootTop = it.positionInRoot().y }
                .pointerInput(Unit) {
                    detectTapGestures(
                        onLongPress = { offset ->
                            val pg = latestWindow.getOrNull(pagerState.currentPage) ?: return@detectTapGestures
                            val rootY = offset.y + pagerRootTop
                            val bounds = paraBoundsByPage[pagerState.currentPage]
                            val hitPara = bounds?.entries?.firstOrNull { (_, r) -> rootY in r.first..r.second }?.key
                                ?: pg.segments.firstOrNull()?.paraIdx
                                ?: return@detectTapGestures
                            val blksForPg = when {
                                pg.chapterIdx == latestChapterIdx -> latestCurBlocks
                                pg.chapterIdx < latestChapterIdx -> latestPrevBlocks
                                else -> latestNextBlocks
                            }
                            val fullPara = blksForPg?.getOrNull(hitPara)?.text
                                ?.takeIf { it.isNotBlank() }
                                ?: pg.segments.firstOrNull { it.paraIdx == hitPara }?.text
                                ?: return@detectTapGestures
                            onLongPressParagraph(pg.chapterIdx, hitPara, fullPara)
                        },
                        onTap = { offset ->
                            val relX = offset.x / size.width.toFloat().coerceAtLeast(1f)
                            when {
                                relX < 0.28f -> scope.launch {
                                    val prevTarget = pagerState.currentPage - 1
                                    if (prevTarget >= 0) pagerState.animateScrollToPage(prevTarget)
                                }
                                relX > 0.72f -> scope.launch {
                                    val nextTarget = pagerState.currentPage + 1
                                    if (nextTarget < latestWindow.size) pagerState.animateScrollToPage(nextTarget)
                                }
                                else -> onToggleChrome()
                            }
                        }
                    )
                }
        ) { pageIndex ->
            val pg = windowPages[pageIndex]
            val segBounds = paraBoundsByPage.getOrPut(pageIndex) { mutableMapOf() }

            Box(
                modifier = Modifier.fillMaxSize().background(theme.bg),
                contentAlignment = Alignment.TopCenter
            ) {
                Column(
                    modifier = Modifier
                        .widthIn(max = 620.dp)
                        .fillMaxSize()
                        .padding(start = horizPadDp, end = horizPadDp, top = topPadDp, bottom = bottomPadDp),
                    verticalArrangement = Arrangement.spacedBy(8.dp)
                ) {
                    if (pg.pageInChapter == 0) {
                        Text(
                            text = pg.chapterTitle.ifBlank { "Chapter ${pg.chapterIdx + 1}" },
                            style = headingStyle,
                            color = theme.fg
                        )
                        Spacer(Modifier.height(2.dp))
                        HorizontalDivider(color = theme.muted.copy(alpha = 0.20f))
                        Spacer(Modifier.height(6.dp))
                    }
                    pg.segments.forEachIndexed { segIdx, seg ->
                        val topExtra = if (segIdx > 0 && (seg.kind == BlockKind.HEADING || seg.kind == BlockKind.SCENE_BREAK || seg.kind == BlockKind.QUOTE || seg.kind == BlockKind.CODE_BLOCK || seg.kind == BlockKind.IMAGE)) 4.dp else 0.dp
                        if (topExtra > 0.dp) Spacer(Modifier.height(topExtra))

                        if (seg.kind == BlockKind.IMAGE) {
                            val srcFile = pb.sourceFile
                            val imgBmp by produceState<ImageBitmap?>(null, srcFile, seg.imagePath, innerWidthPx) {
                                value = if (srcFile != null && seg.imagePath.isNotBlank()) {
                                    EpubReaderEngine.loadChapterImage(srcFile, seg.imagePath, innerWidthPx)?.asImageBitmap()
                                } else null
                            }
                            val targetH = seg.imageHeightDp.coerceAtLeast(96).dp
                            Box(
                                modifier = Modifier
                                    .fillMaxWidth()
                                    .height(targetH)
                                    .clip(RoundedCornerShape(8.dp))
                                    .background(theme.muted.copy(alpha = 0.08f))
                                    .clickable(
                                        interactionSource = remember { MutableInteractionSource() },
                                        indication = null,
                                        enabled = seg.imagePath.isNotBlank()
                                    ) { onTapImage(seg.imagePath, seg.text) },
                                contentAlignment = Alignment.Center
                            ) {
                                val bmp = imgBmp
                                if (bmp != null) {
                                    Image(
                                        bitmap = bmp,
                                        contentDescription = seg.text.ifBlank { "Illustration" },
                                        contentScale = ContentScale.Fit,
                                        modifier = Modifier.fillMaxSize()
                                    )
                                } else if (seg.text.isNotBlank()) {
                                    Text(
                                        text = seg.text,
                                        style = MaterialTheme.typography.bodySmall,
                                        color = theme.muted,
                                        textAlign = TextAlign.Center,
                                        modifier = Modifier.padding(12.dp)
                                    )
                                }
                            }
                        } else {
                            val hlInk = remember(chapterClippings, highlightInks, pg.chapterIdx, seg.text) {
                                resolveHighlightInkForPassage(pg.chapterIdx, seg.text, chapterClippings, highlightInks)
                            }
                            val isSpoken = speakingTarget?.let { it.first == pg.chapterIdx && it.second == seg.paraIdx } ?: false
                            val styledText = remember(seg, rp.fontSizeSp, theme, hlInk) {
                                buildStyledSegmentText(
                                    rawText = seg.text,
                                    kind = seg.kind,
                                    isContinuation = seg.isContinuation,
                                    applyIndent = seg.applyIndent,
                                    spans = seg.spans,
                                    links = seg.links,
                                    sliceOffsetInBlock = seg.sliceOffsetInBlock,
                                    baseFontSizeSp = rp.fontSizeSp,
                                    theme = theme,
                                    highlightInk = hlInk,
                                    onLinkTap = onTapLink
                                )
                            }

                            val segModifier = Modifier
                                .fillMaxWidth()
                                .onGloballyPositioned { coords ->
                                    val b = coords.boundsInRoot()
                                    segBounds[seg.paraIdx] = b.top to b.bottom
                                }
                                .clip(RoundedCornerShape(6.dp))
                                .background(if (isSpoken) Folio.Leaf.copy(alpha = if (theme.isDark) 0.24f else 0.14f) else Color.Transparent)
                                .padding(horizontal = if (isSpoken) 6.dp else 0.dp, vertical = if (isSpoken) 2.dp else 0.dp)

                            when (seg.kind) {
                                BlockKind.SCENE_BREAK -> Text(
                                    text = styledText,
                                    style = bodyStyle.copy(textAlign = TextAlign.Center, letterSpacing = 4.sp),
                                    color = theme.muted,
                                    modifier = segModifier
                                )
                                BlockKind.CODE_BLOCK -> Box(
                                    modifier = segModifier
                                        .background(theme.muted.copy(alpha = 0.10f), RoundedCornerShape(8.dp))
                                        .padding(10.dp)
                                ) {
                                    Text(
                                        text = styledText,
                                        style = bodyStyle.copy(
                                            fontFamily = FontFamily.Monospace,
                                            fontSize = (rp.fontSizeSp * 0.88f).sp,
                                            lineHeight = (rp.fontSizeSp * rp.lineHeightMult * 0.90f).sp,
                                            textAlign = TextAlign.Start
                                        ),
                                        color = theme.fg
                                    )
                                }
                                BlockKind.HEADING -> Text(
                                    text = styledText,
                                    style = bodyStyle.copy(
                                        fontSize = (rp.fontSizeSp * 1.15f).sp,
                                        lineHeight = (rp.fontSizeSp * rp.lineHeightMult * 1.12f).sp,
                                        fontWeight = FontWeight.SemiBold,
                                        textAlign = TextAlign.Start
                                    ),
                                    color = theme.fg,
                                    modifier = segModifier
                                )
                                BlockKind.QUOTE -> Row(
                                    modifier = segModifier.height(IntrinsicSize.Min).padding(start = 6.dp),
                                    horizontalArrangement = Arrangement.spacedBy(10.dp)
                                ) {
                                    Box(Modifier.width(2.5.dp).fillMaxHeight().background(theme.muted.copy(alpha = 0.45f)))
                                    Text(
                                        text = styledText,
                                        style = bodyStyle.copy(
                                            fontStyle = FontStyle.Italic,
                                            fontSize = (rp.fontSizeSp * 0.94f).sp,
                                            textAlign = TextAlign.Start
                                        ),
                                        color = theme.fg.copy(alpha = 0.92f),
                                        modifier = Modifier.weight(1f)
                                    )
                                }
                                else -> Text(
                                    text = styledText,
                                    style = bodyStyle,
                                    color = theme.fg,
                                    modifier = segModifier
                                )
                            }
                        }
                    }
                }
            }
        }
    }
}
