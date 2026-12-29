package com.avocado.companion.ui.screens.reader

import androidx.compose.ui.graphics.Color
import androidx.compose.ui.text.AnnotatedString
import androidx.compose.ui.text.LinkAnnotation
import androidx.compose.ui.text.SpanStyle
import androidx.compose.ui.text.TextLinkStyles
import androidx.compose.ui.text.buildAnnotatedString
import androidx.compose.ui.text.font.FontFamily
import androidx.compose.ui.text.font.FontStyle
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.style.BaselineShift
import androidx.compose.ui.text.style.TextDecoration
import androidx.compose.ui.unit.TextUnit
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
