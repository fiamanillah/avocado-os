package com.avocado.companion.ui.theme

import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Shapes
import androidx.compose.material3.lightColorScheme
import androidx.compose.runtime.Composable
import androidx.compose.ui.unit.dp

private val FolioColors = lightColorScheme(
    primary = Folio.Ink,
    onPrimary = Folio.OnInk,
    primaryContainer = Folio.LeafWash,
    onPrimaryContainer = Folio.Ink,
    secondary = Folio.Leaf,
    onSecondary = Folio.OnInk,
    secondaryContainer = Folio.LeafWash,
    onSecondaryContainer = Folio.Ink,
    tertiary = Folio.Clay,
    background = Folio.Paper,
    onBackground = Folio.Ink,
    surface = Folio.PaperRaised,
    onSurface = Folio.Ink,
    surfaceVariant = Folio.PaperSunken,
    onSurfaceVariant = Folio.InkSoft,
    surfaceContainer = Folio.PaperRaised,
    surfaceContainerHigh = Folio.PaperRaised,
    surfaceContainerHighest = Folio.PaperSunken,
    surfaceContainerLow = Folio.Paper,
    outline = Folio.Rule,
    outlineVariant = Folio.Rule,
    error = Folio.Clay,
    onError = Folio.OnInk,
    errorContainer = Folio.ClayWash
)

private val FolioShapes = Shapes(
    extraSmall = RoundedCornerShape(6.dp),
    small = RoundedCornerShape(10.dp),
    medium = RoundedCornerShape(14.dp),
    large = RoundedCornerShape(20.dp),
    extraLarge = RoundedCornerShape(28.dp)
)

@Composable
fun AvocadoTheme(content: @Composable () -> Unit) {
    MaterialTheme(colorScheme = FolioColors, typography = FolioTypography, shapes = FolioShapes, content = content)
}
