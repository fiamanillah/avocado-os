package com.avocado.companion.data.local

import androidx.room.Entity
import androidx.room.Index
import androidx.room.PrimaryKey

@Entity(
    tableName = "books",
    indices = [
        Index(value = ["pendingProgressSync"]),
        Index(value = ["pendingUploadToDevice"])
    ]
)
data class BookEntity(
    @PrimaryKey val relPath: String,
    val fileName: String,
    val title: String,
    val author: String,
    val category: String = "Uncategorized",
    val series: String = "",
    val seriesIndex: Float = 0f,
    val genresCsv: String = "",
    val language: String = "",
    val progressPct: Int = 0,
    val readingSeconds: Long = 0L,
    val finished: Boolean = false,
    val updatedTs: Long = 0L,
    val bookmarkCount: Int = 0,
    val highlightCount: Int = 0,
    val sizeBytes: Long = 0L,
    val bookHash: String = "",
    val onDevice: Boolean = true,
    val localCoverPath: String = "",
    val description: String = "",
    val isbn: String = "",
    val publisher: String = "",
    val publishYear: String = "",
    val pageCount: Int = 0,
    val coverUrl: String = "",
    val metadataFetchedAt: Long = 0L,
    val syncedToServer: Boolean = false,
    val chapterIdx: Int = 0,
    val pageIdx: Int = 0,
    val localFilePath: String = "",
    val pendingProgressSync: Boolean = false,
    val pendingUploadToDevice: Boolean = false
)

@Entity(tableName = "categories")
data class CategoryEntity(
    @PrimaryKey val name: String,
    val sortOrder: Int = 0,
    val isSeries: Boolean = false
)

@Entity(
    tableName = "clippings",
    indices = [
        Index(value = ["bookRelPath"]),
        Index(value = ["pendingSync"])
    ]
)
data class ClippingEntity(
    @PrimaryKey(autoGenerate = true) val id: Long = 0,
    val bookRelPath: String,
    val bookTitle: String,
    val chapterIdx: Int,
    val pageIdx: Int,
    val highlightIdx: Int,
    val text: String,
    val note: String = "",
    val createdTs: Long = 0L,
    val updatedTs: Long = 0L,
    val source: String = "device", // "device" | "kobo_koreader" | "local"
    val pendingSync: Boolean = false
)

@Entity(tableName = "daily_stats")
data class DailyStatEntity(
    @PrimaryKey val dateKey: String, // YYYY-MM-DD
    val minutes: Int = 0,
    val pages: Int = 0,
    val booksFinished: Int = 0
)
