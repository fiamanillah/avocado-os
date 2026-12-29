package com.avocado.companion.ui.screens.reader

import android.content.Context
import android.os.Bundle
import android.speech.tts.TextToSpeech
import android.speech.tts.UtteranceProgressListener
import androidx.compose.runtime.Composable
import androidx.compose.runtime.DisposableEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableFloatStateOf
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.platform.LocalContext
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.launch
import java.util.Locale

internal class ReaderTtsController(
    context: Context,
    private val scope: CoroutineScope,
    private val onRequestBlocks: suspend (Int) -> List<String>,
    private val onParagraphSpoken: (chapterIdx: Int, paraIdx: Int) -> Unit,
    private val onError: (String) -> Unit
) {
    var isActive by mutableStateOf(false)
        private set
    var isSpeaking by mutableStateOf(false)
        private set
    var speed by mutableFloatStateOf(1.0f)
        private set
    var speakingChapterIdx by mutableIntStateOf(0)
        private set
    var speakingParaIdx by mutableIntStateOf(0)
        private set

    private var ready = false
    private var currentParas: List<String> = emptyList()
    private var pendingStart: Pair<Int, Int>? = null
    private var tts: TextToSpeech? = null
    private var utterSeq = 0

    init {
        val appCtx = context.applicationContext
        tts = TextToSpeech(appCtx) { status ->
            if (status == TextToSpeech.SUCCESS) {
                val res = tts?.setLanguage(Locale.getDefault())
                ready = res != TextToSpeech.LANG_MISSING_DATA && res != TextToSpeech.LANG_NOT_SUPPORTED
                if (!ready) tts?.setLanguage(Locale.US)
                ready = true
                tts?.setSpeechRate(speed)
                pendingStart?.let { (ch, p) ->
                    pendingStart = null
                    scope.launch(Dispatchers.Main) { startAt(ch, p) }
                }
            } else {
                ready = false
            }
        }.apply {
            setOnUtteranceProgressListener(object : UtteranceProgressListener() {
                override fun onStart(utteranceId: String?) {}
                override fun onDone(utteranceId: String?) {
                    val seq = utteranceId?.substringAfter("av_tts_")?.toIntOrNull() ?: return
                    scope.launch(Dispatchers.Main) {
                        if (isSpeaking && seq == utterSeq) {
                            advanceNext()
                        }
                    }
                }
                @Deprecated("Deprecated in Java")
                override fun onError(utteranceId: String?) {
                    handleSpeechError()
                }
            })
        }
    }

    private fun handleSpeechError() {
        scope.launch(Dispatchers.Main) { isSpeaking = false }
    }

    fun startAt(chapterIdx: Int, paraIdx: Int) {
        if (!ready) {
            isActive = true
            pendingStart = chapterIdx to paraIdx
            return
        }
        isActive = true
        isSpeaking = true
        scope.launch(Dispatchers.Main) {
            val loaded = onRequestBlocks(chapterIdx)
            if (loaded.isEmpty()) {
                onError("No readable text in this chapter for Read Aloud")
                stop()
                return@launch
            }
            currentParas = loaded
            speakingChapterIdx = chapterIdx
            speakingParaIdx = paraIdx.coerceIn(0, loaded.lastIndex)
            speakCurrent()
        }
    }

    fun togglePlayPause() {
        if (!isActive) return
        if (isSpeaking) {
            isSpeaking = false
            utterSeq++
            runCatching { tts?.stop() }
        } else {
            isSpeaking = true
            speakCurrent()
        }
    }

    fun cycleSpeed() {
        speed = when {
            speed < 0.95f -> 1.0f
            speed < 1.2f -> 1.25f
            speed < 1.45f -> 1.5f
            speed < 1.7f -> 1.75f
            else -> 0.85f
        }
        runCatching { tts?.setSpeechRate(speed) }
        if (isSpeaking) speakCurrent()
    }

    fun skipPrev() {
        if (!isActive) return
        val prev = (speakingParaIdx - 1).coerceAtLeast(0)
        speakingParaIdx = prev
        if (isSpeaking) speakCurrent() else onParagraphSpoken(speakingChapterIdx, prev)
    }

    fun skipNext() {
        if (!isActive) return
        if (isSpeaking) {
            advanceNext()
        } else {
            val next = (speakingParaIdx + 1).coerceAtMost((currentParas.size - 1).coerceAtLeast(0))
            speakingParaIdx = next
            onParagraphSpoken(speakingChapterIdx, next)
        }
    }

    fun stop() {
        utterSeq++
        pendingStart = null
        isSpeaking = false
        isActive = false
        runCatching { tts?.stop() }
    }

    fun shutdown() {
        stop()
        runCatching { tts?.shutdown() }
        tts = null
    }

    private fun advanceNext() {
        var nextIdx = speakingParaIdx + 1
        while (nextIdx < currentParas.size && currentParas[nextIdx].isBlank()) {
            nextIdx++
        }
        if (nextIdx < currentParas.size) {
            speakingParaIdx = nextIdx
            speakCurrent()
        } else {
            scope.launch(Dispatchers.Main) {
                val nextCh = speakingChapterIdx + 1
                val nextParas = onRequestBlocks(nextCh)
                if (nextParas.isEmpty()) {
                    stop()
                } else {
                    currentParas = nextParas
                    speakingChapterIdx = nextCh
                    speakingParaIdx = 0
                    speakCurrent()
                }
            }
        }
    }

    private fun speakCurrent() {
        val text = currentParas.getOrNull(speakingParaIdx)?.trim().orEmpty()
        if (text.isBlank()) {
            advanceNext()
            return
        }
        onParagraphSpoken(speakingChapterIdx, speakingParaIdx)
        val id = "av_tts_${++utterSeq}"
        runCatching {
            tts?.setSpeechRate(speed)
            tts?.speak(text, TextToSpeech.QUEUE_FLUSH, Bundle(), id)
        }
    }
}

@Composable
internal fun rememberReaderTtsController(
    scope: CoroutineScope,
    onRequestBlocks: suspend (Int) -> List<String>,
    onParagraphSpoken: (chapterIdx: Int, paraIdx: Int) -> Unit,
    onError: (String) -> Unit
): ReaderTtsController {
    val context = LocalContext.current
    val ctrl = remember(context) {
        ReaderTtsController(context, scope, onRequestBlocks, onParagraphSpoken, onError)
    }
    DisposableEffect(ctrl) {
        onDispose { ctrl.shutdown() }
    }
    return ctrl
}
