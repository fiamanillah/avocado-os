package com.avocado.companion.data.sync

import java.security.MessageDigest

/**
 * Shared `.pos` and firmware hashing helpers so USB OTG and Wi-Fi sync paths
 * use the exact same key/highlight encoding as C++ `BookProgressStore`.
 */
object PosCodec {

    fun isLocalOrLanHost(url: String): Boolean {
        val low = url.trim().lowercase()
        if (!low.startsWith("http://")) return false
        val uri = runCatching { java.net.URI(low) }.getOrNull() ?: return false
        if (!uri.rawUserInfo.isNullOrEmpty()) return false
        val host = uri.host?.trim('[', ']') ?: return false
        if (host.isEmpty()) return false
        return host == "localhost" ||
            host == "127.0.0.1" ||
            host == "::1" ||
            host.startsWith("192.168.") ||
            host.startsWith("10.") ||
            host.endsWith(".local") ||
            Regex("""^172\.(1[6-9]|2[0-9]|3[01])\.""").containsMatchIn(host)
    }

    fun normalizeMediaRelKey(fullPath: String): String {
        val p = fullPath.replace('\\', '/')
        val rootMarkers = listOf("/metalio/e-ink/books/", "/books/", "/audiobooks/", "/music/")
        for (m in rootMarkers) {
            val idx = p.indexOf(m)
            if (idx >= 0) {
                val rel = p.substring(idx + m.length).trim('/')
                if (rel.isNotEmpty()) return rel
            }
        }
        val sdIdx = p.lastIndexOf("/sdcard/")
        if (sdIdx >= 0) {
            val rel = p.substring(sdIdx + 8).trim('/')
            if (rel.isNotEmpty()) return rel
        }
        return p.substringAfterLast('/')
    }

    fun requireHttpsUnlessLan(rawUrl: String): String {
        val trimmed = rawUrl.trim().trimEnd('/')
        if (trimmed.isEmpty()) return ""
        return when {
            trimmed.startsWith("https://", ignoreCase = true) -> trimmed
            trimmed.startsWith("http://", ignoreCase = true) -> {
                if (isLocalOrLanHost(trimmed)) trimmed else "https://${trimmed.substring(7)}"
            }
            else -> if (isLocalOrLanHost("http://$trimmed")) "http://$trimmed" else "https://$trimmed"
        }
    }

    fun sha256Hex(bytes: ByteArray): String {
        val md = MessageDigest.getInstance("SHA-256")
        return md.digest(bytes).joinToString("") { "%02x".format(it) }
    }

    fun parsePosFile(text: String): ParsedPosRecord {
        var path = ""
        var title = ""
        var chapter = 0
        var page = 0
        var pct = 0
        var fin = false
        var secs = 0L
        var ts = 0L
        var bmk = 0
        val hls = mutableListOf<ParsedHighlight>()
        for (raw in text.lineSequence()) {
            val line = raw.trimEnd('\r')
            val eq = line.indexOf('=')
            if (eq <= 0) continue
            val k = line.substring(0, eq)
            val v = line.substring(eq + 1)
            when (k) {
                "path" -> path = v
                "title" -> title = v
                "chapter" -> chapter = (v.toIntOrNull() ?: 0).coerceAtLeast(0)
                "page" -> page = (v.toIntOrNull() ?: 0).coerceAtLeast(0)
                "progress" -> pct = (v.toIntOrNull() ?: 0).coerceIn(0, 100)
                "finished" -> fin = (v.toIntOrNull() ?: 0) != 0
                "seconds" -> secs = (v.toLongOrNull() ?: 0L).coerceAtLeast(0L)
                "updated_ts" -> ts = v.toLongOrNull() ?: 0L
                "bookmark" -> bmk++
                "highlight_c" -> {
                    val parts = v.split('|', limit = 7)
                    if (parts.size == 7) {
                        hls += ParsedHighlight(
                            chapterIdx = parts[0].toIntOrNull() ?: 0,
                            pageIdx = parts[1].toIntOrNull() ?: 0,
                            createdTs = parts[5].toLongOrNull() ?: 0L,
                            text = parts[6]
                        )
                    }
                }
                "highlight_w" -> {
                    val parts = v.split('|', limit = 6)
                    if (parts.size == 6) {
                        hls += ParsedHighlight(
                            chapterIdx = parts[0].toIntOrNull() ?: 0,
                            pageIdx = parts[1].toIntOrNull() ?: 0,
                            text = parts[5]
                        )
                    }
                }
                "highlight" -> {
                    val parts = v.split('|', limit = 4)
                    if (parts.size == 4) {
                        hls += ParsedHighlight(
                            chapterIdx = parts[0].toIntOrNull() ?: 0,
                            pageIdx = parts[1].toIntOrNull() ?: 0,
                            text = parts[3]
                        )
                    }
                }
                "highlight_note" -> {
                    val parts = v.split('|', limit = 2)
                    val hi = parts.getOrNull(0)?.toIntOrNull()
                    if (hi != null && hi in hls.indices && parts.size == 2) {
                        hls[hi] = hls[hi].copy(note = parts[1])
                    }
                }
            }
        }
        return ParsedPosRecord(path, title, chapter, page, pct, fin || pct >= 100, secs, ts, bmk, hls)
    }

    fun removeHighlightFromPos(
        rawPos: String,
        highlightIdx: Int,
        chapterIdx: Int,
        text: String
    ): Pair<Boolean, String> {
        val targetText = text.replace('\r', ' ').replace('\n', ' ').replace('|', ' ').trim()
        val lines = rawPos.lineSequence().filter { it.isNotBlank() }.toList()
        val hlLineIndices = mutableListOf<Int>()
        val hlEntries = mutableListOf<Pair<Int, String>>()
        for ((li, line) in lines.withIndex()) {
            val payload = when {
                line.startsWith("highlight_c=") -> line.removePrefix("highlight_c=").split('|', limit = 7)
                line.startsWith("highlight_w=") -> line.removePrefix("highlight_w=").split('|', limit = 6)
                line.startsWith("highlight=") -> line.removePrefix("highlight=").split('|', limit = 4)
                else -> continue
            }
            hlLineIndices += li
            val ch = payload.firstOrNull()?.toIntOrNull() ?: -1
            val expectedParts = when {
                line.startsWith("highlight_c=") -> 7
                line.startsWith("highlight_w=") -> 6
                else -> 4
            }
            val tail = if (payload.size == expectedParts) payload.last().trim() else line.substringAfterLast('|', "").trim()
            hlEntries += (ch to tail)
        }
        var matchedOrdinal = -1
        if (targetText.isNotEmpty()) {
            for ((ord, entry) in hlEntries.withIndex()) {
                val (ch, tail) = entry
                if (tail == targetText && (chapterIdx < 0 || ch == chapterIdx)) {
                    matchedOrdinal = ord
                    break
                }
            }
            if (matchedOrdinal < 0 && targetText.length >= 48) {
                val pref = targetText.take(48)
                for ((ord, entry) in hlEntries.withIndex()) {
                    val (ch, tail) = entry
                    if ((chapterIdx < 0 || ch == chapterIdx) &&
                        tail.length >= 48 &&
                        (tail.startsWith(pref) || targetText.startsWith(tail.take(48)))) {
                        matchedOrdinal = ord
                        break
                    }
                }
            }
            if (matchedOrdinal < 0) return false to rawPos
        } else if (highlightIdx in hlLineIndices.indices) {
            matchedOrdinal = highlightIdx
        }
        if (matchedOrdinal < 0) return false to rawPos
        val dropLineIdx = hlLineIndices[matchedOrdinal]
        val outLines = ArrayList<String>(lines.size)
        for ((li, line) in lines.withIndex()) {
            if (li == dropLineIdx) continue
            if (line.startsWith("highlight_note=")) {
                val v = line.removePrefix("highlight_note=")
                val ni = v.substringBefore('|').toIntOrNull()
                val noteBody = v.substringAfter('|', "")
                if (ni == matchedOrdinal) continue
                if (ni != null && ni > matchedOrdinal) {
                    outLines += "highlight_note=${ni - 1}|$noteBody"
                    continue
                }
            }
            outLines += line
        }
        return true to (outLines.joinToString("\n") + "\n")
    }
}
