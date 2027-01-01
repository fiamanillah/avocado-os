package com.avocado.companion.data.sync

import android.content.Context
import android.net.Uri
import android.provider.DocumentsContract
import androidx.documentfile.provider.DocumentFile

internal data class SafChild(
    val name: String,
    val uri: Uri,
    val isDir: Boolean,
    val size: Long,
    val lastModified: Long,
    val doc: DocumentFile? = null
)

/**
 * Shared single-query Android SAF directory listing avoiding per-file ContentResolver IPC storms.
 */
internal object SafFastHelper {

    fun listChildrenFast(context: Context, treeUri: Uri?, dir: DocumentFile): List<SafChild> {
        if (treeUri != null) {
            val queried = runCatching {
                val dirId = DocumentsContract.getDocumentId(dir.uri)
                val childrenUri = DocumentsContract.buildChildDocumentsUriUsingTree(treeUri, dirId)
                val proj = arrayOf(
                    DocumentsContract.Document.COLUMN_DOCUMENT_ID,
                    DocumentsContract.Document.COLUMN_DISPLAY_NAME,
                    DocumentsContract.Document.COLUMN_MIME_TYPE,
                    DocumentsContract.Document.COLUMN_SIZE,
                    DocumentsContract.Document.COLUMN_LAST_MODIFIED
                )
                val out = mutableListOf<SafChild>()
                context.contentResolver.query(childrenUri, proj, null, null, null)?.use { c ->
                    val iId = c.getColumnIndex(DocumentsContract.Document.COLUMN_DOCUMENT_ID)
                    val iName = c.getColumnIndex(DocumentsContract.Document.COLUMN_DISPLAY_NAME)
                    val iMime = c.getColumnIndex(DocumentsContract.Document.COLUMN_MIME_TYPE)
                    val iSize = c.getColumnIndex(DocumentsContract.Document.COLUMN_SIZE)
                    val iMod = c.getColumnIndex(DocumentsContract.Document.COLUMN_LAST_MODIFIED)
                    while (c.moveToNext()) {
                        val cid = if (iId >= 0) c.getString(iId) else continue
                        val nm = (if (iName >= 0) c.getString(iName) else null)?.takeIf { it.isNotBlank() } ?: continue
                        val mime = if (iMime >= 0) c.getString(iMime) else ""
                        val sz = if (iSize >= 0 && !c.isNull(iSize)) c.getLong(iSize) else 0L
                        val mod = if (iMod >= 0 && !c.isNull(iMod)) c.getLong(iMod) else 0L
                        val childUri = DocumentsContract.buildDocumentUriUsingTree(treeUri, cid)
                        out += SafChild(
                            name = nm,
                            uri = childUri,
                            isDir = mime == DocumentsContract.Document.MIME_TYPE_DIR,
                            size = sz,
                            lastModified = mod
                        )
                    }
                }
                out
            }.getOrNull()
            if (queried != null) return queried
        }
        return dir.listFiles().mapNotNull { c ->
            val nm = c.name ?: return@mapNotNull null
            SafChild(
                name = nm,
                uri = c.uri,
                isDir = c.isDirectory,
                size = c.length(),
                lastModified = c.lastModified(),
                doc = c
            )
        }
    }
}
