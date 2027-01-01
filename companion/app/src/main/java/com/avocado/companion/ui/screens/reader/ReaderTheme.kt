package com.avocado.companion.ui.screens.reader

import androidx.compose.foundation.background
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.IntrinsicSize
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxHeight
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.text.AnnotatedString
import androidx.compose.ui.text.LinkAnnotation
import androidx.compose.ui.text.SpanStyle
import androidx.compose.ui.text.TextLinkStyles
import androidx.compose.ui.text.TextStyle
import androidx.compose.ui.text.buildAnnotatedString
import androidx.compose.ui.text.font.FontFamily
import androidx.compose.ui.text.font.FontStyle
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.style.BaselineShift
import androidx.compose.ui.text.style.TextAlign
import androidx.compose.ui.text.style.TextDecoration
import androidx.compose.ui.unit.TextUnit
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import com.avocado.companion.data.local.ClippingEntity
import com.avocado.companion.engine.BlockKind
import com.avocado.companion.engine.InlineLink
import com.avocado.companion.engine.InlineSpan
import com.avocado.companion.engine.SpanKind

enum class ReaderTheme(
    val label: String,
    val bg: Color,
    val fg: Color,
    val muted: Color,
    val bar: Color,
    val isDark: Boolean = false
) {
    PAPER("Paper", Color(0xFFF6F4EE), Color(0xFF171A17), Color(0xFF6B6F68), Color(0xFFEDEAE0), false),
    SEPIA("Sepia", Color(0xFFF2E8D5), Color(0xFF2B2116), Color(0xFF7B6B58), Color(0xFFE7DAC2), false),
    EINK("Ink", Color(0xFFFFFFFF), Color(0xFF0A0A0A), Color(0xFF555555), Color(0xFFF0F0F0), false),
    NIGHT("Night", Color(0xFF121413), Color(0xFFE5EAE4), Color(0xFF939B93), Color(0xFF1C201D), true);

    companion object {
        fun fromId(id: String): ReaderTheme = entries.firstOrNull { it.name == id } ?: PAPER
    }
}

enum class ReaderFontChoice(val label: String, val family: FontFamily) {
    SERIF("Serif", FontFamily.Serif),
    SANS("Sans", FontFamily.SansSerif),
    MONO("Mono", FontFamily.Monospace);

    companion object {
        fun fromId(id: String, legacySerif: Boolean = true): ReaderFontChoice =
            entries.firstOrNull { it.name == id } ?: if (legacySerif) SERIF else SANS
    }
}

enum class HighlightInk(val label: String, val tint: Color) {
    LEAF("Sage", Color(0xFF4A7C59)),
    AMBER("Amber", Color(0xFFD49B35)),
    ROSE("Rose", Color(0xFFB85D5D)),
    SKY("Sky", Color(0xFF4E7B9C));

    companion object {
        fun fromId(id: String?): HighlightInk = entries.firstOrNull { it.name == id } ?: LEAF
    }
}

internal fun resolveHighlightInkForPassage(
    chapterIdx: Int,
    text: String,
    clippings: List<ClippingEntity>,
    inkMap: Map<String, String>
): HighlightInk? {
    val clean = text.trim()
    if (clean.isEmpty()) return null
    val hit = clippings.firstOrNull { c ->
        c.chapterIdx == chapterIdx && (clean.contains(c.text.trim()) ||
            (clean.length >= 24 && c.text.trim().length >= 24 && c.text.trim().contains(clean.take(40))))
    } ?: return null
    val inkId = inkMap[hit.text.trim().take(48)]
    return HighlightInk.fromId(inkId)
}

/**
 * Shared styled AnnotatedString builder for both Paged and Continuous Scroll views so inline
 * bold/italic/code/superscripts, clickable EPUB links/footnotes, and list/indent prefixes stay
 * 100% consistent with [TextMeasurer] offsets.
 */
internal fun buildStyledSegmentText(
    rawText: String,
    kind: BlockKind,
    isContinuation: Boolean,
    applyIndent: Boolean,
    spans: List<InlineSpan>,
    links: List<InlineLink>,
    sliceOffsetInBlock: Int,
    baseFontSizeSp: Float,
    theme: ReaderTheme,
    highlightInk: HighlightInk?,
    onLinkTap: ((String) -> Unit)? = null
): AnnotatedString {
    val prefix = when {
        kind == BlockKind.LIST_ITEM && !isContinuation -> "•  "
        kind == BlockKind.BODY && !isContinuation && applyIndent -> "\u2003"
        else -> ""
    }
    val prefixLen = prefix.length
    val sliceLen = rawText.length
    val sliceStart = sliceOffsetInBlock.coerceAtLeast(0)
    val sliceEnd = sliceStart + sliceLen

    return buildAnnotatedString {
        append(prefix)
        append(rawText)

        if (highlightInk != null && sliceLen > 0) {
            addStyle(
                SpanStyle(background = highlightInk.tint.copy(alpha = if (theme.isDark) 0.28f else 0.20f)),
                prefixLen,
                prefixLen + sliceLen
            )
        }

        for (sp in spans) {
            val s = (sp.start - sliceStart).coerceAtLeast(0)
            val e = (sp.end - sliceStart).coerceAtMost(sliceLen)
            if (e <= s) continue
            val style = when (sp.kind) {
                SpanKind.BOLD -> SpanStyle(fontWeight = FontWeight.Bold)
                SpanKind.ITALIC -> SpanStyle(fontStyle = FontStyle.Italic)
                SpanKind.UNDERLINE -> SpanStyle(textDecoration = TextDecoration.Underline)
                SpanKind.STRIKE -> SpanStyle(textDecoration = TextDecoration.LineThrough)
                SpanKind.CODE -> SpanStyle(
                    fontFamily = FontFamily.Monospace,
                    fontSize = (baseFontSizeSp * 0.88f).sp,
                    background = theme.muted.copy(alpha = 0.14f)
                )
                SpanKind.SUPERSCRIPT -> SpanStyle(
                    baselineShift = BaselineShift.Superscript,
                    fontSize = (baseFontSizeSp * 0.72f).sp,
                    fontWeight = FontWeight.Medium,
                    color = HighlightInk.LEAF.tint
                )
            }
            addStyle(style, prefixLen + s, prefixLen + e)
        }

        for (lk in links) {
            val s = (lk.start - sliceStart).coerceAtLeast(0)
            val e = (lk.end - sliceStart).coerceAtMost(sliceLen)
            if (e <= s) continue
            val linkColor = HighlightInk.LEAF.tint
            if (onLinkTap != null) {
                addLink(
                    LinkAnnotation.Clickable(
                        tag = lk.href,
                        styles = TextLinkStyles(
                            style = SpanStyle(
                                color = linkColor,
                                textDecoration = TextDecoration.Underline,
                                fontWeight = FontWeight.Medium
                            )
                        )
                    ) { onLinkTap(lk.href) },
                    prefixLen + s,
                    prefixLen + e
                )
            } else {
                addStyle(
                    SpanStyle(
                        color = linkColor,
                        textDecoration = TextDecoration.Underline,
                        fontWeight = FontWeight.Medium
                    ),
                    prefixLen + s,
                    prefixLen + e
                )
            }
        }
    }
}

internal fun formatTimeRemainingLabel(chMin: Int, bookMin: Int): String {
    fun fmt(m: Int): String = when {
        m <= 0 -> "<1m"
        m < 60 -> "${m}m"
        else -> "${m / 60}h ${m % 60}m"
    }
    return if (chMin == bookMin) "${fmt(bookMin)} left" else "${fmt(chMin)} in ch · ${fmt(bookMin)} left"
}

/**
 * Shared block renderer used identically by both Paged and Scroll reader views so typography,
 * scene breaks, code blocks, headings, and blockquotes stay visually uniform.
 */
@Composable
internal fun ReaderBlockContent(
    kind: BlockKind,
    styledText: AnnotatedString,
    bodyStyle: TextStyle,
    fontSizeSp: Float,
    lineHeightMult: Float,
    theme: ReaderTheme,
    modifier: Modifier = Modifier
) {
    when (kind) {
        BlockKind.SCENE_BREAK -> Text(
            text = styledText,
            style = bodyStyle.copy(textAlign = TextAlign.Center, letterSpacing = 4.sp),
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
                style = bodyStyle.copy(
                    fontFamily = FontFamily.Monospace,
                    fontSize = (fontSizeSp * 0.88f).sp,
                    lineHeight = (fontSizeSp * lineHeightMult * 0.90f).sp,
                    textAlign = TextAlign.Start
                ),
                color = theme.fg
            )
        }
        BlockKind.HEADING -> Text(
            text = styledText,
            style = bodyStyle.copy(
                fontSize = (fontSizeSp * 1.15f).sp,
                lineHeight = (fontSizeSp * lineHeightMult * 1.12f).sp,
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
                style = bodyStyle.copy(
                    fontStyle = FontStyle.Italic,
                    fontSize = (fontSizeSp * 0.94f).sp,
                    lineHeight = (fontSizeSp * lineHeightMult).sp,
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
            modifier = modifier
        )
    }
}
