package com.avocado.companion.ui.screens.reader

import androidx.compose.foundation.background
import androidx.compose.foundation.gestures.detectTapGestures
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.BoxWithConstraints
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.WindowInsets
import androidx.compose.foundation.layout.asPaddingValues
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.navigationBars
import androidx.compose.foundation.layout.navigationBarsPadding
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.statusBars
import androidx.compose.foundation.layout.statusBarsPadding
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
import androidx.compose.runtime.mutableStateMapOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberCoroutineScope
import androidx.compose.runtime.rememberUpdatedState
import androidx.compose.runtime.setValue
import androidx.compose.runtime.snapshotFlow
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.input.pointer.pointerInput
import androidx.compose.ui.layout.boundsInRoot
import androidx.compose.ui.layout.onGloballyPositioned
import androidx.compose.ui.layout.positionInRoot
import androidx.compose.ui.platform.LocalDensity
import androidx.compose.ui.text.AnnotatedString
import androidx.compose.ui.text.TextMeasurer
import androidx.compose.ui.text.TextStyle
import androidx.compose.ui.text.font.FontFamily
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.rememberTextMeasurer
import androidx.compose.ui.text.style.TextAlign
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.Constraints
import androidx.compose.ui.unit.Dp
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import com.avocado.companion.data.local.ClippingEntity
import com.avocado.companion.data.local.ReaderPrefs
import com.avocado.companion.engine.EpubReaderEngine
import com.avocado.companion.engine.ParsedBook
import com.avocado.companion.ui.components.ProgressLine
import com.avocado.companion.ui.theme.Folio
import kotlinx.coroutines.flow.distinctUntilChanged
import kotlinx.coroutines.launch
import kotlin.math.roundToInt

internal data class PageSegment(
    val paraIdx: Int,
    val text: String
)

internal data class MeasuredPage(
    val chapterIdx: Int,
    val chapterTitle: String,
    val chapterTotalChars: Int,
    val pageInChapter: Int,
    val totalPagesInChapter: Int,
    val firstParaIdx: Int,
    val charEndOffset: Int,
    val segments: List<PageSegment>
) {
    val chapterFrac: Float
        get() = when {
            totalPagesInChapter <= 1 -> 1f
            pageInChapter == 0 && charEndOffset <= 0 -> 0f
            else -> (charEndOffset.toFloat() / chapterTotalChars.coerceAtLeast(1).toFloat()).coerceIn(0f, 1f)
        }
}

/**
 * Splits a chapter into exact screen-fitting pages using [TextMeasurer] so paged mode
 * never clips lines or falls back to vertical scrolling.
 */
internal fun measureChapterPages(
    chapterIdx: Int,
    chapterTitle: String,
    paragraphs: List<String>,
    textMeasurer: TextMeasurer,
    bodyStyle: TextStyle,
    headingStyle: TextStyle,
    innerWidthPx: Int,
    innerHeightPx: Int,
    paraGapPx: Int,
    headingExtraPx: Int
): List<MeasuredPage> {
    val widthPx = innerWidthPx.coerceAtLeast(120)
    val heightPx = innerHeightPx.coerceAtLeast(160)
    val totalChars = paragraphs.sumOf { it.trim().length }.coerceAtLeast(1)

    if (paragraphs.isEmpty()) {
        return listOf(MeasuredPage(chapterIdx, chapterTitle, 1, 0, 1, 0, 0, emptyList()))
    }

    val titleResult = textMeasurer.measure(
        AnnotatedString(chapterTitle.ifBlank { "Chapter ${chapterIdx + 1}" }),
        headingStyle,
        constraints = Constraints(maxWidth = widthPx)
    )
    val firstPageHeaderHeight = (titleResult.size.height + headingExtraPx).coerceAtMost(heightPx / 2)

    val rawPages = mutableListOf<Pair<List<PageSegment>, Int>>()
    var curSegs = mutableListOf<PageSegment>()
    var usedHeight = firstPageHeaderHeight
    var accChars = 0

    fun flushPage(endCharOffset: Int) {
        if (curSegs.isEmpty() && rawPages.isNotEmpty()) return
        rawPages += curSegs.toList() to endCharOffset
        curSegs = mutableListOf()
        usedHeight = 0
    }

    val c = Constraints(maxWidth = widthPx)
    for ((pIdx, raw) in paragraphs.withIndex()) {
        val text = raw.trim()
        if (text.isEmpty()) continue
        var startChar = 0
        while (startChar < text.length) {
            val remaining = text.substring(startChar)
            val gap = if (curSegs.isNotEmpty()) paraGapPx else 0
            val avail = heightPx - usedHeight - gap

            val layout = textMeasurer.measure(AnnotatedString(remaining), bodyStyle, constraints = c)
            if (layout.size.height <= avail) {
                curSegs += PageSegment(pIdx, remaining)
                usedHeight += gap + layout.size.height
                accChars += remaining.length
                startChar = text.length
            } else {
                // Find the last line whose bottom fits cleanly inside avail.
                var fitLine = -1
                for (ln in 0 until layout.lineCount) {
                    if (layout.getLineBottom(ln) <= avail.toFloat()) {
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
                    // Guard against an impossibly cramped viewport: take at least line 0.
                    fitLine = 0
                }
                val endOffset = layout.getLineEnd(fitLine, visibleEnd = true).coerceAtLeast(1)
                val slice = remaining.substring(0, endOffset).trimEnd()
                if (slice.isNotEmpty()) {
                    curSegs += PageSegment(pIdx, slice)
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
        rawPages += curSegs.toList() to totalChars
    }

    val totalPages = rawPages.size.coerceAtLeast(1)
    return rawPages.mapIndexed { idx, (segs, endOff) ->
        MeasuredPage(
            chapterIdx = chapterIdx,
            chapterTitle = chapterTitle,
            chapterTotalChars = totalChars,
            pageInChapter = idx,
            totalPagesInChapter = totalPages,
            firstParaIdx = segs.firstOrNull()?.paraIdx ?: 0,
            charEndOffset = endOff,
            segments = segs
        )
    }
}

@Composable
internal fun PlayBooksHorizontalPager(
    pb: ParsedBook,
    chapterIdx: Int,
    chapterParasMap: Map<Int, List<String>>,
    rp: ReaderPrefs,
    theme: ReaderTheme,
    horizPadDp: Dp,
    chapterClippings: List<ClippingEntity>,
    jumpSerial: Int,
    pendingTargetPageInChapter: Int? = null,
    pendingTargetPara: Int?,
    pendingTargetFrac: Float?,
    externalTurnCmd: Pair<Int, Int>,
    onCurrentPageChanged: (MeasuredPage) -> Unit,
    onChapterSwiped: (newChapterIdx: Int, pageInChapter: Int, chapterFrac: Float) -> Unit,
    onToggleChrome: () -> Unit,
    onLongPressParagraph: (chapterIdx: Int, paraIdx: Int, paraText: String) -> Unit
) {
    val textMeasurer = rememberTextMeasurer()
    val density = LocalDensity.current
    val fontFamily = if (rp.useSerif) FontFamily.Serif else FontFamily.SansSerif
    val textAlign = if (rp.justified) TextAlign.Justify else TextAlign.Start

    val bodyStyle = remember(rp.fontSizeSp, rp.lineHeightMult, rp.useSerif, rp.justified) {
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

    val hlNormalized = remember(chapterClippings) {
        chapterClippings.map { it.chapterIdx to it.text.trim() }.filter { it.second.isNotBlank() }
    }

    BoxWithConstraints(modifier = Modifier.fillMaxSize()) {
        val statusTopDp = WindowInsets.statusBars.asPaddingValues().calculateTopPadding()
        val navBottomDp = WindowInsets.navigationBars.asPaddingValues().calculateBottomPadding()
        val topPadDp = 16.dp
        val footerReserveDp = 46.dp
        val innerWidthPx = with(density) { (maxWidth - horizPadDp * 2).toPx().roundToInt() }
        val innerHeightPx = with(density) { (maxHeight - statusTopDp - navBottomDp - topPadDp - footerReserveDp).toPx().roundToInt() }
        val paraGapPx = with(density) { 12.dp.toPx().roundToInt() }
        val headingExtraPx = with(density) { 26.dp.toPx().roundToInt() }
        val scope = rememberCoroutineScope()

        val prevParas = chapterParasMap[chapterIdx - 1]
        val curParas = chapterParasMap[chapterIdx]
        val nextParas = chapterParasMap[chapterIdx + 1]

        val prevPages = remember(chapterIdx, prevParas, innerWidthPx, innerHeightPx, bodyStyle) {
            if (chapterIdx > 0 && prevParas != null) {
                measureChapterPages(
                    chapterIdx = chapterIdx - 1,
                    chapterTitle = pb.chapters.getOrNull(chapterIdx - 1)?.title.orEmpty(),
                    paragraphs = prevParas,
                    textMeasurer = textMeasurer,
                    bodyStyle = bodyStyle,
                    headingStyle = headingStyle,
                    innerWidthPx = innerWidthPx,
                    innerHeightPx = innerHeightPx,
                    paraGapPx = paraGapPx,
                    headingExtraPx = headingExtraPx
                )
            } else emptyList()
        }

        val curPages = remember(chapterIdx, curParas, innerWidthPx, innerHeightPx, bodyStyle) {
            val paras = curParas ?: return@remember emptyList()
            measureChapterPages(
                chapterIdx = chapterIdx,
                chapterTitle = pb.chapters.getOrNull(chapterIdx)?.title.orEmpty(),
                paragraphs = paras,
                textMeasurer = textMeasurer,
                bodyStyle = bodyStyle,
                headingStyle = headingStyle,
                innerWidthPx = innerWidthPx,
                innerHeightPx = innerHeightPx,
                paraGapPx = paraGapPx,
                headingExtraPx = headingExtraPx
            )
        }

        val nextPages = remember(chapterIdx, nextParas, innerWidthPx, innerHeightPx, bodyStyle) {
            if (chapterIdx < pb.chapters.lastIndex && nextParas != null) {
                measureChapterPages(
                    chapterIdx = chapterIdx + 1,
                    chapterTitle = pb.chapters.getOrNull(chapterIdx + 1)?.title.orEmpty(),
                    paragraphs = nextParas,
                    textMeasurer = textMeasurer,
                    bodyStyle = bodyStyle,
                    headingStyle = headingStyle,
                    innerWidthPx = innerWidthPx,
                    innerHeightPx = innerHeightPx,
                    paraGapPx = paraGapPx,
                    headingExtraPx = headingExtraPx
                )
            } else emptyList()
        }

        if (curPages.isEmpty()) return@BoxWithConstraints

        val windowPages = remember(prevPages, curPages, nextPages) {
            prevPages + curPages + nextPages
        }
        val curStartOffset = prevPages.size
        val latestWindow by rememberUpdatedState(windowPages)
        val latestChapterIdx by rememberUpdatedState(chapterIdx)

        val initialLocalPage = remember(chapterIdx, curPages.size, jumpSerial, pendingTargetPageInChapter, pendingTargetPara, pendingTargetFrac) {
            when {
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

        // Snap cleanly to programmatic jumps or chapter-window shifts with no ping-pong loop.
        LaunchedEffect(chapterIdx, jumpSerial, curStartOffset, curPages.size) {
            val targetGlobal = (curStartOffset + initialLocalPage).coerceIn(0, windowPages.lastIndex)
            if (pagerState.currentPage != targetGlobal && !pagerState.isScrollInProgress) {
                pagerState.scrollToPage(targetGlobal)
            }
            windowPages.getOrNull(targetGlobal)?.let { onCurrentPageChanged(it) }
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

        // Report progress changes and transition smoothly when settled in adjacent chapter pages.
        LaunchedEffect(pagerState) {
            snapshotFlow { pagerState.settledPage }
                .distinctUntilChanged()
                .collect { settled ->
                    val pg = latestWindow.getOrNull(settled) ?: return@collect
                    onCurrentPageChanged(pg)
                    if (pg.chapterIdx != latestChapterIdx) {
                        onChapterSwiped(pg.chapterIdx, pg.pageInChapter, pg.chapterFrac)
                    }
                }
        }

        val paraBoundsByPage = remember { mutableStateMapOf<Int, MutableMap<Int, Pair<Float, Float>>>() }
        var pagerRootTop by remember { mutableFloatStateOf(0f) }

        Box(modifier = Modifier.fillMaxSize()) {
            HorizontalPager(
                state = pagerState,
                beyondViewportPageCount = 1,
                modifier = Modifier
                    .fillMaxSize()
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
                                val parasForPg = when {
                                    pg.chapterIdx == latestChapterIdx -> curParas
                                    pg.chapterIdx < latestChapterIdx -> prevParas
                                    else -> nextParas
                                }
                                val fullPara = parasForPg?.getOrNull(hitPara)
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
                    modifier = Modifier
                        .fillMaxSize()
                        .background(theme.bg)
                        .statusBarsPadding()
                        .navigationBarsPadding()
                ) {
                    Column(
                        modifier = Modifier
                            .fillMaxSize()
                            .padding(start = horizPadDp, end = horizPadDp, top = topPadDp, bottom = footerReserveDp),
                        verticalArrangement = Arrangement.spacedBy(12.dp)
                    ) {
                        if (pg.pageInChapter == 0) {
                            Text(
                                text = pg.chapterTitle.ifBlank { "Chapter ${pg.chapterIdx + 1}" },
                                style = headingStyle,
                                color = theme.fg
                            )
                            HorizontalDivider(color = theme.muted.copy(alpha = 0.22f))
                            Spacer(Modifier.height(4.dp))
                        }
                        pg.segments.forEach { seg ->
                            val isHl = hlNormalized.any { (ch, ht) ->
                                ch == pg.chapterIdx && (seg.text.contains(ht) || (seg.text.length >= 24 && ht.length >= 24 && ht.contains(seg.text.take(40))))
                            }
                            Text(
                                text = seg.text,
                                style = bodyStyle,
                                color = theme.fg,
                                modifier = Modifier
                                    .fillMaxWidth()
                                    .onGloballyPositioned { coords ->
                                        val b = coords.boundsInRoot()
                                        segBounds[seg.paraIdx] = b.top to b.bottom
                                    }
                                    .clip(RoundedCornerShape(6.dp))
                                    .background(if (isHl) Folio.Leaf.copy(alpha = 0.16f) else Color.Transparent)
                                    .padding(horizontal = if (isHl) 6.dp else 0.dp, vertical = if (isHl) 2.dp else 0.dp)
                            )
                        }
                    }

                    // Minimal Google Play Books margin footer inside each page
                    val bookPct = remember(pg, pb.chapters) {
                        EpubReaderEngine.computeProgressPctFromFrac(pb.chapters, pg.chapterIdx, pg.chapterFrac)
                    }
                    Column(
                        modifier = Modifier
                            .align(Alignment.BottomCenter)
                            .fillMaxWidth()
                            .padding(horizontal = horizPadDp, vertical = 8.dp)
                    ) {
                        Row(
                            modifier = Modifier.fillMaxWidth(),
                            horizontalArrangement = Arrangement.SpaceBetween,
                            verticalAlignment = Alignment.CenterVertically
                        ) {
                            Text(
                                text = "${pg.chapterTitle} · Pg ${pg.pageInChapter + 1} of ${pg.totalPagesInChapter}",
                                style = MaterialTheme.typography.labelSmall,
                                color = theme.muted,
                                maxLines = 1,
                                overflow = TextOverflow.Ellipsis,
                                modifier = Modifier.weight(1f).padding(end = 12.dp)
                            )
                            Text(
                                text = "$bookPct%",
                                style = MaterialTheme.typography.labelSmall,
                                color = theme.muted
                            )
                        }
                        Spacer(Modifier.height(4.dp))
                        ProgressLine(
                            progress = (bookPct / 100f).coerceIn(0f, 1f),
                            modifier = Modifier.fillMaxWidth()
                        )
                    }
                }
            }
        }
    }
}
