package com.avocado.companion.ui.components

import androidx.compose.foundation.background
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.aspectRatio
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.layout.ContentScale
import androidx.compose.ui.text.TextStyle
import androidx.compose.ui.text.font.FontFamily
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import coil.compose.SubcomposeAsyncImage
import com.avocado.companion.ui.theme.Folio
import kotlin.math.absoluteValue

private val CoverTones = listOf(
    Color(0xFF2F3A2A) to Color(0xFFB9E05A),
    Color(0xFF3B2E25) to Color(0xFFE8C9A0),
    Color(0xFF26313A) to Color(0xFFA9C8E0),
    Color(0xFF3A2A33) to Color(0xFFE6B3C8),
    Color(0xFF2E2E2A) to Color(0xFFF3EFE6)
)

/**
 * Book cover at 2:3. Loads [model] (File/URL) via Coil; falls back to a typographic
 * "printed" cover so missing art still looks intentional.
 */
@Composable
fun BookCover(model: Any?, title: String, modifier: Modifier = Modifier, author: String = "", progress: Float? = null) {
    val (bg, fg) = CoverTones[title.hashCode().absoluteValue % CoverTones.size]
    Box(modifier.aspectRatio(2f / 3f).clip(RoundedCornerShape(8.dp)).background(bg)) {
        val fallback: @Composable () -> Unit = {
            Box(Modifier.fillMaxSize().padding(10.dp)) {
                Box(Modifier.fillMaxWidth().height(2.dp).background(fg.copy(alpha = 0.6f)))
                Text(
                    title, color = fg, maxLines = 4, overflow = TextOverflow.Ellipsis,
                    style = TextStyle(fontFamily = FontFamily.Serif, fontWeight = FontWeight.Bold, fontSize = 14.sp, lineHeight = 17.sp),
                    modifier = Modifier.padding(top = 10.dp)
                )
                if (author.isNotBlank()) {
                    Text(author.uppercase(), color = fg.copy(alpha = 0.7f), maxLines = 1, overflow = TextOverflow.Ellipsis,
                        style = TextStyle(fontFamily = FontFamily.Monospace, fontSize = 8.sp, letterSpacing = 1.sp),
                        modifier = Modifier.align(Alignment.BottomStart))
                }
            }
        }
        if (model == null) fallback() else SubcomposeAsyncImage(
            model = model, contentDescription = title, contentScale = ContentScale.Crop, modifier = Modifier.fillMaxSize(),
            loading = { fallback() }, error = { fallback() }
        )
        if (progress != null && progress > 0f) {
            Box(Modifier.align(Alignment.BottomStart).fillMaxWidth().height(3.dp).background(Color.Black.copy(alpha = 0.35f))) {
                Box(Modifier.fillMaxWidth(progress.coerceIn(0f, 1f)).height(3.dp).background(Folio.Lime))
            }
        }
    }
}
