package com.avocado.companion.ui.screens.reader

import android.content.Intent
import androidx.compose.foundation.Image
import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.clickable
import androidx.compose.foundation.gestures.detectTapGestures
import androidx.compose.foundation.gestures.rememberTransformableState
import androidx.compose.foundation.gestures.transformable
import androidx.compose.foundation.horizontalScroll
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.navigationBarsPadding
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.statusBarsPadding
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.text.selection.SelectionContainer
import androidx.compose.foundation.verticalScroll
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.automirrored.outlined.MenuBook
import androidx.compose.material.icons.automirrored.outlined.VolumeUp
import androidx.compose.material.icons.outlined.Check
import androidx.compose.material.icons.outlined.Close
import androidx.compose.material.icons.outlined.ContentCopy
import androidx.compose.material.icons.outlined.Search
import androidx.compose.material.icons.outlined.Share
import androidx.compose.material3.CircularProgressIndicator
import androidx.compose.material3.ExperimentalMaterial3Api
import androidx.compose.material3.Icon
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.ModalBottomSheet
import androidx.compose.material3.Surface
import androidx.compose.material3.Text
import androidx.compose.material3.rememberModalBottomSheetState
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableFloatStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.produceState
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberCoroutineScope
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.ImageBitmap
import androidx.compose.ui.graphics.asImageBitmap
import androidx.compose.ui.graphics.graphicsLayer
import androidx.compose.ui.graphics.vector.ImageVector
import androidx.compose.ui.input.pointer.pointerInput
import androidx.compose.ui.layout.ContentScale
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.text.font.FontFamily
import androidx.compose.ui.text.font.FontStyle
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.style.TextAlign
import androidx.compose.ui.unit.dp
import com.avocado.companion.data.local.ClippingEntity
import com.avocado.companion.engine.EpubReaderEngine
import com.avocado.companion.engine.ResolvedBookLink
import com.avocado.companion.ui.components.ButtonStyle
import com.avocado.companion.ui.components.Eyebrow
import com.avocado.companion.ui.components.FolioButton
import com.avocado.companion.ui.components.FolioTextField
import com.avocado.companion.ui.components.IconAction
import com.avocado.companion.ui.components.Space
import com.avocado.companion.ui.theme.Folio
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext
import okhttp3.OkHttpClient
import okhttp3.Request
import org.json.JSONArray
import java.io.File
import java.util.concurrent.TimeUnit

private val dictHttp: OkHttpClient by lazy {
    OkHttpClient.Builder()
        .connectTimeout(6, TimeUnit.SECONDS)
        .readTimeout(6, TimeUnit.SECONDS)
        .build()
}

private data class DictionaryEntry(
    val word: String,
    val phonetic: String,
    val partOfSpeech: String,
    val definition: String
)

private suspend fun fetchWordDefinition(rawWord: String): Result<DictionaryEntry> = withContext(Dispatchers.IO) {
    runCatching {
        val clean = rawWord.trim().lowercase().replace(Regex("[^a-zA-Z'-]"), "")
        if (clean.length < 2) error("Pick a word to define")
        val req = Request.Builder()
            .url("https://api.dictionaryapi.dev/api/v2/entries/en/$clean")
            .build()
        dictHttp.newCall(req).execute().use { resp ->
            if (!resp.isSuccessful) error("No definition found for \"$clean\"")
            val body = resp.body?.string().orEmpty()
            val arr = JSONArray(body)
            val first = arr.getJSONObject(0)
            val phonetic = first.optString("phonetic", "")
            val meanings = first.optJSONArray("meanings") ?: error("No definition available")
            val m0 = meanings.getJSONObject(0)
            val pos = m0.optString("partOfSpeech", "")
            val defs = m0.optJSONArray("definitions")
            val def = defs?.optJSONObject(0)?.optString("definition").orEmpty().ifBlank { "No definition text." }
            DictionaryEntry(first.optString("word", clean), phonetic, pos, def)
        }
    }
}

/**
 * Play Books-style Passage Action sheet: multi-color highlight inks, inline note editing,
 * quick dictionary lookup, Read Aloud from here, in-book search, copy, and share.
 */
@OptIn(ExperimentalMaterial3Api::class)
@Composable
internal fun ReaderPassageSheet(
    bookTitle: String,
    chapterIdx: Int,
    paraIdx: Int,
    paraText: String,
    existingClip: ClippingEntity?,
    initialInk: HighlightInk,
    onSaveHighlight: (note: String, ink: HighlightInk) -> Unit,
    onDeleteHighlight: (ClippingEntity) -> Unit,
    onReadFromHere: () -> Unit,
    onSearchPhrase: (String) -> Unit,
    onCopyText: (String) -> Unit,
    onDismiss: () -> Unit
) {
    val sheetState = rememberModalBottomSheetState(skipPartiallyExpanded = true)
    val context = LocalContext.current
    val scope = rememberCoroutineScope()

    var note by remember(paraText, existingClip) { mutableStateOf(existingClip?.note.orEmpty()) }
    var selectedInk by remember(paraText, initialInk) { mutableStateOf(initialInk) }
    var showDefinePicker by remember { mutableStateOf(false) }
    var defining by remember { mutableStateOf(false) }
    var dictResult by remember { mutableStateOf<DictionaryEntry?>(null) }
    var dictError by remember { mutableStateOf<String?>(null) }

    val candidateWords = remember(paraText) {
        paraText
            .split(Regex("""\s+"""))
            .map { it.trim { c -> !c.isLetter() } }
            .filter { it.length >= 3 }
            .distinctBy { it.lowercase() }
            .take(18)
    }

    fun lookupWord(word: String) {
        defining = true
        dictError = null
        scope.launch {
            fetchWordDefinition(word)
                .onSuccess { dictResult = it }
                .onFailure { dictError = it.message ?: "Dictionary lookup unavailable offline" }
            defining = false
        }
    }

    ModalBottomSheet(
        onDismissRequest = onDismiss,
        sheetState = sheetState,
        containerColor = Folio.Paper,
        scrimColor = Color.Black.copy(alpha = 0.25f)
    ) {
        Column(
            modifier = Modifier
                .fillMaxWidth()
                .verticalScroll(rememberScrollState())
                .padding(horizontal = Space.gutter, vertical = Space.xs),
            verticalArrangement = Arrangement.spacedBy(Space.sm)
        ) {
            Row(Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.SpaceBetween, verticalAlignment = Alignment.CenterVertically) {
                Column(Modifier.weight(1f)) {
                    Text(if (existingClip != null) "Highlighted Passage" else "Passage Actions", style = MaterialTheme.typography.titleMedium, color = Folio.Ink)
                    Eyebrow("Chapter ${chapterIdx + 1} · Paragraph ${paraIdx + 1}", color = Folio.InkSoft)
                }
                Row(horizontalArrangement = Arrangement.spacedBy(8.dp), verticalAlignment = Alignment.CenterVertically) {
                    HighlightInk.entries.forEach { ink ->
                        val active = ink == selectedInk
                        Box(
                            modifier = Modifier
                                .size(28.dp)
                                .clip(CircleShape)
                                .background(ink.tint)
                                .border(if (active) 2.dp else 0.dp, Folio.Ink, CircleShape)
                                .clickable {
                                    selectedInk = ink
                                    if (existingClip != null) onSaveHighlight(note.trim(), ink)
                                },
                            contentAlignment = Alignment.Center
                        ) {
                            if (active) Icon(Icons.Outlined.Check, null, tint = Color.White, modifier = Modifier.size(15.dp))
                        }
                    }
                }
            }

            Surface(
                shape = RoundedCornerShape(10.dp),
                color = selectedInk.tint.copy(alpha = 0.14f)
            ) {
                SelectionContainer {
                    Text(
                        "“${paraText.take(280)}${if (paraText.length > 280) "…" else ""}”",
                        style = MaterialTheme.typography.bodySmall.copy(fontFamily = FontFamily.Serif),
                        color = Folio.Ink,
                        modifier = Modifier.padding(Space.md)
                    )
                }
            }

            // Quick Play Books action pills
            Row(
                modifier = Modifier.fillMaxWidth().horizontalScroll(rememberScrollState()),
                horizontalArrangement = Arrangement.spacedBy(Space.xs)
            ) {
                PassageActionPill(Icons.AutoMirrored.Outlined.MenuBook, "Define") {
                    showDefinePicker = !showDefinePicker
                    if (showDefinePicker && dictResult == null && candidateWords.isNotEmpty()) {
                        lookupWord(candidateWords.first())
                    }
                }
                PassageActionPill(Icons.AutoMirrored.Outlined.VolumeUp, "Read Aloud") {
                    onReadFromHere()
                    onDismiss()
                }
                PassageActionPill(Icons.Outlined.Search, "Search") {
                    val phrase = candidateWords.take(2).joinToString(" ").ifBlank { paraText.take(24) }
                    onDismiss()
                    onSearchPhrase(phrase)
                }
                PassageActionPill(Icons.Outlined.ContentCopy, "Copy") {
                    onCopyText(paraText)
                    onDismiss()
                }
                PassageActionPill(Icons.Outlined.Share, "Share") {
                    val shareIntent = Intent(Intent.ACTION_SEND).apply {
                        type = "text/plain"
                        putExtra(Intent.EXTRA_TEXT, "“${paraText.take(360)}”\n— $bookTitle")
                    }
                    context.startActivity(Intent.createChooser(shareIntent, "Share passage"))
                }
            }

            if (showDefinePicker) {
                Surface(shape = RoundedCornerShape(12.dp), color = Folio.PaperSunken) {
                    Column(Modifier.fillMaxWidth().padding(Space.md), verticalArrangement = Arrangement.spacedBy(Space.xs)) {
                        Eyebrow("Tap a word to define", color = Folio.InkSoft)
                        Row(
                            modifier = Modifier.fillMaxWidth().horizontalScroll(rememberScrollState()),
                            horizontalArrangement = Arrangement.spacedBy(6.dp)
                        ) {
                            candidateWords.forEach { w ->
                                val isSel = dictResult?.word.equals(w, ignoreCase = true)
                                Surface(
                                    onClick = { lookupWord(w) },
                                    shape = RoundedCornerShape(999.dp),
                                    color = if (isSel) Folio.LeafWash else Folio.Paper
                                ) {
                                    Text(
                                        w,
                                        style = MaterialTheme.typography.labelSmall,
                                        color = if (isSel) Folio.Leaf else Folio.Ink,
                                        modifier = Modifier.padding(horizontal = 10.dp, vertical = 5.dp)
                                    )
                                }
                            }
                        }
                        when {
                            defining -> Row(verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                                CircularProgressIndicator(modifier = Modifier.size(16.dp), strokeWidth = 2.dp, color = Folio.Leaf)
                                Text("Looking up definition…", style = MaterialTheme.typography.bodySmall, color = Folio.InkSoft)
                            }
                            dictError != null -> Text(dictError!!, style = MaterialTheme.typography.bodySmall, color = Folio.Clay)
                            dictResult != null -> {
                                val d = dictResult!!
                                Column(verticalArrangement = Arrangement.spacedBy(2.dp)) {
                                    Row(horizontalArrangement = Arrangement.spacedBy(6.dp), verticalAlignment = Alignment.CenterVertically) {
                                        Text(d.word, style = MaterialTheme.typography.titleSmall, fontWeight = FontWeight.SemiBold, color = Folio.Ink)
                                        if (d.phonetic.isNotBlank()) Text(d.phonetic, style = MaterialTheme.typography.labelSmall, color = Folio.InkSoft)
                                        if (d.partOfSpeech.isNotBlank()) Text(d.partOfSpeech, style = MaterialTheme.typography.labelSmall, fontStyle = FontStyle.Italic, color = Folio.Leaf)
                                    }
                                    Text(d.definition, style = MaterialTheme.typography.bodySmall, color = Folio.Ink)
                                }
                            }
                        }
                    }
                }
            }

            FolioTextField(
                value = note,
                onValueChange = { note = it },
                label = "Note (optional)"
            )

            Row(Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.spacedBy(Space.sm)) {
                if (existingClip != null) {
                    FolioButton(
                        text = "Remove",
                        style = ButtonStyle.Danger,
                        compact = true,
                        onClick = { onDeleteHighlight(existingClip); onDismiss() },
                        modifier = Modifier.weight(1f)
                    )
                }
                FolioButton(
                    text = if (existingClip != null) "Update Highlight" else "Save Highlight",
                    style = ButtonStyle.Primary,
                    compact = true,
                    onClick = { onSaveHighlight(note.trim(), selectedInk); onDismiss() },
                    modifier = Modifier.weight(1f)
                )
            }
            Spacer(Modifier.height(Space.sm))
        }
    }
}

@Composable
private fun PassageActionPill(icon: ImageVector, label: String, onClick: () -> Unit) {
    Surface(onClick = onClick, shape = RoundedCornerShape(999.dp), color = Folio.PaperSunken) {
        Row(
            modifier = Modifier.padding(horizontal = 12.dp, vertical = 7.dp),
            verticalAlignment = Alignment.CenterVertically,
            horizontalArrangement = Arrangement.spacedBy(5.dp)
        ) {
            Icon(icon, null, tint = Folio.Ink, modifier = Modifier.size(15.dp))
            Text(label, style = MaterialTheme.typography.labelSmall, color = Folio.Ink)
        }
    }
}

/**
 * Play Books-style Footnote & Internal Link preview sheet.
 */
@OptIn(ExperimentalMaterial3Api::class)
@Composable
internal fun ReaderFootnoteSheet(
    link: ResolvedBookLink,
    onJumpTarget: () -> Unit,
    onDismiss: () -> Unit
) {
    val sheetState = rememberModalBottomSheetState(skipPartiallyExpanded = true)
    ModalBottomSheet(
        onDismissRequest = onDismiss,
        sheetState = sheetState,
        containerColor = Folio.Paper,
        scrimColor = Color.Black.copy(alpha = 0.22f)
    ) {
        Column(
            modifier = Modifier.fillMaxWidth().padding(horizontal = Space.gutter, vertical = Space.xs),
            verticalArrangement = Arrangement.spacedBy(Space.sm)
        ) {
            Text(link.previewTitle, style = MaterialTheme.typography.titleMedium, color = Folio.Ink)
            Surface(shape = RoundedCornerShape(10.dp), color = Folio.PaperSunken) {
                Text(
                    link.previewText.ifBlank { "Open section ${link.targetChapterTitle}" },
                    style = MaterialTheme.typography.bodyMedium.copy(fontFamily = FontFamily.Serif),
                    color = Folio.Ink,
                    modifier = Modifier.fillMaxWidth().padding(Space.md)
                )
            }
            Row(Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.spacedBy(Space.sm)) {
                FolioButton(text = "Close", style = ButtonStyle.Secondary, compact = true, onClick = onDismiss, modifier = Modifier.weight(1f))
                if (!link.isSameChapter || link.targetParaIdx > 0) {
                    FolioButton(
                        text = "Jump to Section",
                        style = ButtonStyle.Primary,
                        compact = true,
                        onClick = { onJumpTarget(); onDismiss() },
                        modifier = Modifier.weight(1f)
                    )
                }
            }
            Spacer(Modifier.height(Space.sm))
        }
    }
}

/**
 * Fullscreen pinch-to-zoom & pan lightbox for EPUB illustrations, maps, and diagrams.
 */
@Composable
internal fun ReaderImageViewerOverlay(
    sourceFile: File?,
    imagePath: String,
    altText: String,
    onDismiss: () -> Unit
) {
    var scale by remember { mutableFloatStateOf(1f) }
    var offset by remember { mutableStateOf(Offset.Zero) }
    val transformState = rememberTransformableState { zoomChange, panChange, _ ->
        val nextScale = (scale * zoomChange).coerceIn(1f, 4.5f)
        scale = nextScale
        offset = if (nextScale <= 1.01f) Offset.Zero else offset + panChange
    }
    val bmp by produceState<ImageBitmap?>(null, sourceFile, imagePath) {
        value = if (sourceFile != null && imagePath.isNotBlank()) {
            EpubReaderEngine.loadChapterImage(sourceFile, imagePath, maxWidthPx = 2048)?.asImageBitmap()
        } else null
    }

    Box(
        modifier = Modifier
            .fillMaxSize()
            .background(Color.Black.copy(alpha = 0.94f))
            .pointerInput(Unit) {
                detectTapGestures(
                    onDoubleTap = {
                        if (scale > 1.2f) { scale = 1f; offset = Offset.Zero } else scale = 2.4f
                    },
                    onTap = { if (scale <= 1.05f) onDismiss() }
                )
            }
    ) {
        val loaded = bmp
        if (loaded != null) {
            Image(
                bitmap = loaded,
                contentDescription = altText.ifBlank { "Illustration zoom" },
                contentScale = ContentScale.Fit,
                modifier = Modifier
                    .fillMaxSize()
                    .transformable(state = transformState)
                    .graphicsLayer(
                        scaleX = scale,
                        scaleY = scale,
                        translationX = offset.x,
                        translationY = offset.y
                    )
                    .padding(Space.md)
            )
        } else {
            CircularProgressIndicator(color = Color.White, modifier = Modifier.align(Alignment.Center))
        }

        Row(
            modifier = Modifier
                .align(Alignment.TopEnd)
                .statusBarsPadding()
                .padding(Space.sm)
        ) {
            IconAction(Icons.Outlined.Close, "Close image", tint = Color.White, onClick = onDismiss)
        }

        if (altText.isNotBlank()) {
            Text(
                text = altText,
                style = MaterialTheme.typography.bodySmall,
                color = Color.White.copy(alpha = 0.85f),
                textAlign = TextAlign.Center,
                modifier = Modifier
                    .align(Alignment.BottomCenter)
                    .navigationBarsPadding()
                    .padding(Space.md)
            )
        }
    }
}
