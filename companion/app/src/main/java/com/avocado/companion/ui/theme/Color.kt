package com.avocado.companion.ui.theme

import androidx.compose.ui.graphics.Color

/**
 * "Folio" palette — an e-ink editorial look: warm paper, true ink, one living accent.
 * Every screen uses ONLY these tokens so the app reads as one printed object.
 */
object Folio {
    val Paper = Color(0xFFF3EFE6)       // app background (warm newsprint)
    val PaperRaised = Color(0xFFFBF9F4) // cards
    val PaperSunken = Color(0xFFE9E4D8) // wells, inputs, tracks
    val Rule = Color(0xFFD9D2C2)        // 1dp hairlines
    val Ink = Color(0xFF15150F)         // primary text + ink surfaces
    val InkSoft = Color(0xFF4A483F)     // secondary text
    val InkFaint = Color(0xFF8D887A)    // tertiary text / placeholders
    val Leaf = Color(0xFF3F6A1E)        // accent (avocado)
    val Lime = Color(0xFFB9E05A)        // accent on ink surfaces
    val LeafWash = Color(0xFFE4EDCF)    // accent tint background
    val Clay = Color(0xFFB0492A)        // destructive / warnings
    val ClayWash = Color(0xFFF5E1D7)
    val OnInk = Color(0xFFF3EFE6)       // text on ink surfaces
    val OnInkFaint = Color(0xFF9C998C)
}
