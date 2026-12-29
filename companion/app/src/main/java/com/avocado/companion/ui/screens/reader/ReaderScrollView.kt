package com.avocado.companion.ui.screens.reader

import androidx.compose.foundation.ExperimentalFoundationApi
import androidx.compose.foundation.Image
import androidx.compose.foundation.background
import androidx.compose.foundation.combinedClickable
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.ExperimentalLayoutApi
import androidx.compose.foundation.layout.IntrinsicSize
import androidx.compose.foundation.layout.PaddingValues
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.WindowInsets
import androidx.compose.foundation.layout.WindowInsetsSides
import androidx.compose.foundation.layout.asPaddingValues
import androidx.compose.foundation.layout.fillMaxHeight
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.only
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.safeDrawing
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.layout.widthIn
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.LazyListState
import androidx.compose.foundation.lazy.itemsIndexed
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material3.HorizontalDivider
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.produceState
import androidx.compose.runtime.remember
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.ImageBitmap
import androidx.compose.ui.graphics.asImageBitmap
import androidx.compose.ui.layout.ContentScale
import androidx.compose.ui.text.TextStyle
import androidx.compose.ui.text.font.FontFamily
import androidx.compose.ui.text.font.FontStyle
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.style.TextAlign
import androidx.compose.ui.unit.Dp
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import com.avocado.companion.data.local.ClippingEntity
import com.avocado.companion.data.local.ReaderPrefs
import com.avocado.companion.engine.BlockKind
import com.avocado.companion.engine.EpubReaderEngine
import com.avocado.companion.engine.ParsedBook
import com.avocado.companion.engine.ReaderBlock
import com.avocado.companion.ui.components.ButtonStyle
import com.avocado.companion.ui.components.FolioButton
import com.avocado.companion.ui.components.Space
import com.avocado.companion.ui.theme.Folio

@OptIn(ExperimentalFoundationApi::class, ExperimentalLayoutApi::class)
@Composable
internal fun ReaderScrollView(
    pb: ParsedBook,
    chapterIdx: Int,
    chapterTitle: String,
    blocks: List<ReaderBlock>,
    rp: ReaderPrefs,
    theme: ReaderTheme,
    horizPadDp: Dp,
    listState: LazyListState,
    clippings: List<ClippingEntity>,
    highlightInks: Map<String, String>,
    speakingParaIdx: Int?,
    onToggleChrome: () -> Unit,
    onLongPressParagraph: (chapterIdx: Int, paraIdx: Int, paraText: String) -> Unit,
    onTapImage: (imagePath: String, altText: String) -> Unit,
    onTapLink: (href: String) -> Unit,
    onJumpChapter: (Int) -> Unit
) {
    val fontFamily = remember(rp.fontId, rp.useSerif) {
        ReaderFontChoice.fromId(rp.fontId, rp.useSerif).family
    }
    val textAlign = if (rp.justified) TextAlign.Justify else TextAlign.Start
    val safeHoriz = WindowInsets.safeDrawing.only(WindowInsetsSides.Horizontal).asPaddingValues()

    Box(
        modifier = Modifier
            .fillMaxSize()
            .background(theme.bg)
            .padding(safeHoriz),
        contentAlignment = Alignment.TopCenter
    ) {
        LazyColumn(
            state = listState,
            modifier = Modifier.widthIn(max = 620.dp).fillMaxSize(),
            contentPadding = PaddingValues(horizontal = horizPadDp, vertical = 14.dp),
            verticalArrangement = Arrangement.spacedBy(10.dp)
        ) {
            item {
                Column(verticalArrangement = Arrangement.spacedBy(4.dp)) {
                    Text(
                        text = chapterTitle.ifBlank { "Chapter ${chapterIdx + 1}" },
                        style = MaterialTheme.typography.headlineSmall.copy(fontFamily = fontFamily, fontWeight = FontWeight.SemiBold),
                        color = theme.fg
                    )
                    HorizontalDivider(color = theme.muted.copy(alpha = 0.22f))
                }
            }
            itemsIndexed(blocks) { pIdx, blk ->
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
                                onClick = {
                                    if (blk.imagePath.isNotBlank()) onTapImage(blk.imagePath, blk.text)
                                    else onToggleChrome()
                                },
                                onLongClick = { onToggleChrome() }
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
                    val hlInk = remember(clippings, highlightInks, chapterIdx, para) {
                        resolveHighlightInkForPassage(chapterIdx, para, clippings, highlightInks)
                    }
                    val isSpoken = (speakingParaIdx == pIdx)
                    val styledText = remember(blk, rp.fontSizeSp, theme, hlInk) {
                        buildStyledSegmentText(
                            rawText = para,
                            kind = blk.kind,
                            isContinuation = false,
                            applyIndent = false,
                            spans = blk.spans,
                            links = blk.links,
                            sliceOffsetInBlock = 0,
                            baseFontSizeSp = rp.fontSizeSp,
                            theme = theme,
                            highlightInk = hlInk,
                            onLinkTap = onTapLink
                        )
                    }
                    val rowBg = when {
                        isSpoken -> Folio.Leaf.copy(alpha = if (theme.isDark) 0.24f else 0.14f)
                        else -> Color.Transparent
                    }
                    val modifier = Modifier
                        .fillMaxWidth()
                        .clip(RoundedCornerShape(8.dp))
                        .background(rowBg)
                        .combinedClickable(
                            onClick = onToggleChrome,
                            onLongClick = { onLongPressParagraph(chapterIdx, pIdx, para) }
                        )
                        .padding(horizontal = if (isSpoken) 8.dp else 0.dp, vertical = if (isSpoken) 4.dp else 0.dp)

                    when (blk.kind) {
                        BlockKind.SCENE_BREAK -> Text(
                            text = styledText,
                            style = TextStyle(
                                fontSize = rp.fontSizeSp.sp,
                                fontFamily = fontFamily,
                                textAlign = TextAlign.Center,
                                letterSpacing = 4.sp
                            ),
                            color = theme.muted,
                            modifier = modifier
                        )
                        BlockKind.CODE_BLOCK -> Box(
                            modifier = modifier
                                .background(theme.muted.copy(alpha = 0.10f), RoundedCornerShape(8.dp))
                                .padding(10.dp)
                        ) {
                            Text(
                                text = styledText,
                                style = TextStyle(
                                    fontSize = (rp.fontSizeSp * 0.88f).sp,
                                    lineHeight = (rp.fontSizeSp * rp.lineHeightMult * 0.90f).sp,
                                    fontFamily = FontFamily.Monospace
                                ),
                                color = theme.fg
                            )
                        }
                        BlockKind.HEADING -> Text(
                            text = styledText,
                            style = TextStyle(
                                fontSize = (rp.fontSizeSp * 1.15f).sp,
                                lineHeight = (rp.fontSizeSp * rp.lineHeightMult * 1.12f).sp,
                                fontFamily = fontFamily,
                                fontWeight = FontWeight.SemiBold,
                                textAlign = TextAlign.Start
                            ),
                            color = theme.fg,
                            modifier = modifier
                        )
                        BlockKind.QUOTE -> Row(
                            modifier = modifier.height(IntrinsicSize.Min).padding(start = 6.dp),
                            horizontalArrangement = Arrangement.spacedBy(10.dp)
                        ) {
                            Box(Modifier.width(2.5.dp).fillMaxHeight().background(theme.muted.copy(alpha = 0.45f)))
                            Text(
                                text = styledText,
                                style = TextStyle(
                                    fontSize = (rp.fontSizeSp * 0.94f).sp,
                                    lineHeight = (rp.fontSizeSp * rp.lineHeightMult).sp,
                                    fontFamily = fontFamily,
                                    fontStyle = FontStyle.Italic,
                                    textAlign = TextAlign.Start
                                ),
                                color = theme.fg.copy(alpha = 0.92f),
                                modifier = Modifier.weight(1f)
                            )
                        }
                        else -> Text(
                            text = styledText,
                            style = TextStyle(
                                fontSize = rp.fontSizeSp.sp,
                                lineHeight = (rp.fontSizeSp * rp.lineHeightMult).sp,
                                fontFamily = fontFamily,
                                textAlign = textAlign
                            ),
                            color = theme.fg,
                            modifier = modifier
                        )
                    }
                }
            }
            item {
                Spacer(Modifier.height(Space.md))
                Row(Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.SpaceBetween) {
                    if (chapterIdx > 0) {
                        FolioButton(
                            text = "Previous Chapter",
                            style = ButtonStyle.Secondary,
                            compact = true,
                            onClick = { onJumpChapter(chapterIdx - 1) }
                        )
                    } else Spacer(Modifier.width(1.dp))
                    if (chapterIdx < pb.chapters.lastIndex) {
                        FolioButton(
                            text = "Next Chapter",
                            style = ButtonStyle.Primary,
                            compact = true,
                            onClick = { onJumpChapter(chapterIdx + 1) }
                        )
                    }
                }
                Spacer(Modifier.height(Space.xl))
            }
        }
    }
}
