package com.avocado.companion.data.local

import android.content.Context
import androidx.room.Dao
import androidx.room.Database
import androidx.room.Insert
import androidx.room.OnConflictStrategy
import androidx.room.Query
import androidx.room.Room
import androidx.room.RoomDatabase
import androidx.room.migration.Migration
import androidx.sqlite.db.SupportSQLiteDatabase
import kotlinx.coroutines.flow.Flow

@Dao
interface BookDao {
    @Query("SELECT * FROM books ORDER BY updatedTs DESC, title ASC")
    fun observeAll(): Flow<List<BookEntity>>

    @Query("SELECT * FROM books ORDER BY updatedTs DESC, title ASC")
    suspend fun getAll(): List<BookEntity>

    @Query("SELECT * FROM books WHERE relPath = :relPath LIMIT 1")
    suspend fun getByRelPath(relPath: String): BookEntity?

    @Insert(onConflict = OnConflictStrategy.REPLACE)
    suspend fun upsertAll(books: List<BookEntity>)

    @Insert(onConflict = OnConflictStrategy.REPLACE)
    suspend fun upsert(book: BookEntity)

    @Query("UPDATE books SET category = :category, series = :series, seriesIndex = :seriesIndex WHERE relPath = :relPath")
    suspend fun updateCategory(relPath: String, category: String, series: String, seriesIndex: Float)

    @Query("UPDATE books SET category = :category WHERE relPath IN (:relPaths)")
    suspend fun updateCategoryBatch(relPaths: List<String>, category: String)

    @Query("UPDATE books SET progressPct = 0, chapterIdx = 0, pageIdx = 0, readingSeconds = 0, finished = 0, updatedTs = 0, bookmarkCount = 0, highlightCount = 0, syncedToServer = 0, pendingProgressSync = 0 WHERE relPath = :relPath")
    suspend fun clearSyncState(relPath: String)

    @Query("UPDATE books SET localCoverPath = :coverPath WHERE relPath = :relPath")
    suspend fun updateLocalCoverPath(relPath: String, coverPath: String)

    @androidx.room.Transaction
    suspend fun updateLocalCoverPathsBatch(pairs: List<Pair<String, String>>) {
        for ((rel, path) in pairs) {
            updateLocalCoverPath(rel, path)
        }
    }

    @Query("DELETE FROM books WHERE relPath = :relPath")
    suspend fun deleteByRelPath(relPath: String)

    @Query("DELETE FROM books WHERE relPath IN (:relPaths)")
    suspend fun deleteByRelPaths(relPaths: List<String>)

    @Query("DELETE FROM books WHERE onDevice = 1 AND relPath NOT IN (:keepPaths)")
    suspend fun deleteMissingDeviceBooks(keepPaths: List<String>)

    @Query("DELETE FROM books WHERE onDevice = 1")
    suspend fun deleteAllDeviceBooks()

    @Query("UPDATE books SET highlightCount = MAX(0, highlightCount + :delta) WHERE relPath = :relPath")
    suspend fun adjustHighlightCount(relPath: String, delta: Int)

    @Query("SELECT * FROM books WHERE pendingUploadToDevice = 1")
    suspend fun getPendingUploads(): List<BookEntity>

    @Query("SELECT * FROM books WHERE pendingProgressSync = 1")
    suspend fun getPendingProgress(): List<BookEntity>

    @Query("UPDATE books SET localFilePath = :localPath WHERE relPath = :relPath")
    suspend fun updateLocalFilePath(relPath: String, localPath: String)

    @Query("UPDATE books SET progressPct = :pct, chapterIdx = :ch, pageIdx = :pg, readingSeconds = :rsec, finished = :fin, updatedTs = :ts, pendingProgressSync = :pending WHERE relPath = :relPath")
    suspend fun updateProgress(relPath: String, pct: Int, ch: Int, pg: Int, rsec: Long, fin: Boolean, ts: Long, pending: Boolean)
}

@Dao
interface CategoryDao {
    @Query("SELECT * FROM categories ORDER BY sortOrder ASC, name ASC")
    fun observeAll(): Flow<List<CategoryEntity>>

    @Query("SELECT * FROM categories ORDER BY sortOrder ASC, name ASC")
    suspend fun getAll(): List<CategoryEntity>

    @Insert(onConflict = OnConflictStrategy.REPLACE)
    suspend fun upsert(cat: CategoryEntity)

    @Insert(onConflict = OnConflictStrategy.REPLACE)
    suspend fun upsertAll(cats: List<CategoryEntity>)

    @Query("DELETE FROM categories WHERE name = :name")
    suspend fun delete(name: String)

    @Query("DELETE FROM categories WHERE name NOT IN (:activeNames) AND name != 'Uncategorized'")
    suspend fun deleteOrphaned(activeNames: List<String>)
}

@Dao
interface ClippingDao {
    @Query("SELECT * FROM clippings ORDER BY updatedTs DESC, id DESC")
    fun observeAll(): Flow<List<ClippingEntity>>

    @Query("SELECT * FROM clippings WHERE bookRelPath = :relPath OR bookTitle = :bookTitle ORDER BY chapterIdx ASC, pageIdx ASC")
    fun observeForBook(relPath: String, bookTitle: String): Flow<List<ClippingEntity>>

    @Query("DELETE FROM clippings")
    suspend fun deleteAll()

    @Query("DELETE FROM clippings WHERE bookRelPath = :relPath")
    suspend fun deleteForBook(relPath: String)

    @Query("DELETE FROM clippings WHERE bookRelPath IN (:relPaths)")
    suspend fun deleteForBooks(relPaths: List<String>)

    @Query("DELETE FROM clippings WHERE id = :id")
    suspend fun deleteById(id: Long)

    @Query("DELETE FROM clippings WHERE bookRelPath = :relPath AND chapterIdx = :chapterIdx AND (text = :text OR (:prefix != '' AND text LIKE :prefix || '%' ESCAPE '\\'))")
    suspend fun deleteMatching(relPath: String, chapterIdx: Int, text: String, prefix: String)

    @Insert(onConflict = OnConflictStrategy.REPLACE)
    suspend fun insertAll(items: List<ClippingEntity>)

    @Query("SELECT * FROM clippings WHERE pendingSync = 1")
    suspend fun getPendingSync(): List<ClippingEntity>

    @Query("UPDATE clippings SET pendingSync = 0 WHERE id IN (:ids)")
    suspend fun markSynced(ids: List<Long>)

    @Query("DELETE FROM clippings WHERE pendingSync = 0")
    suspend fun deleteAllSynced()

    @Query("UPDATE clippings SET bookRelPath = :newRelPath WHERE bookRelPath = :oldRelPath")
    suspend fun rekeyBook(oldRelPath: String, newRelPath: String)
}

@Dao
interface DailyStatDao {
    @Query("SELECT * FROM daily_stats ORDER BY dateKey ASC")
    fun observeAll(): Flow<List<DailyStatEntity>>

    @Query("SELECT * FROM daily_stats ORDER BY dateKey ASC")
    suspend fun getAll(): List<DailyStatEntity>

    @Insert(onConflict = OnConflictStrategy.REPLACE)
    suspend fun upsertAll(items: List<DailyStatEntity>)

    @Query("DELETE FROM daily_stats")
    suspend fun deleteAll()

    @androidx.room.Transaction
    suspend fun replaceAll(items: List<DailyStatEntity>) {
        deleteAll()
        if (items.isNotEmpty()) upsertAll(items)
    }
}

@Database(
    entities = [BookEntity::class, CategoryEntity::class, ClippingEntity::class, DailyStatEntity::class],
    version = 3,
    exportSchema = false
)
abstract class AppDatabase : RoomDatabase() {
    abstract fun bookDao(): BookDao
    abstract fun categoryDao(): CategoryDao
    abstract fun clippingDao(): ClippingDao
    abstract fun dailyStatDao(): DailyStatDao

    companion object {
        @Volatile
        private var INSTANCE: AppDatabase? = null

        private val MIGRATION_1_2 = object : Migration(1, 2) {
            override fun migrate(db: SupportSQLiteDatabase) {
                db.execSQL("ALTER TABLE books ADD COLUMN chapterIdx INTEGER NOT NULL DEFAULT 0")
                db.execSQL("ALTER TABLE books ADD COLUMN pageIdx INTEGER NOT NULL DEFAULT 0")
                db.execSQL("ALTER TABLE books ADD COLUMN localFilePath TEXT NOT NULL DEFAULT ''")
                db.execSQL("ALTER TABLE books ADD COLUMN pendingProgressSync INTEGER NOT NULL DEFAULT 0")
                db.execSQL("ALTER TABLE books ADD COLUMN pendingUploadToDevice INTEGER NOT NULL DEFAULT 0")
                db.execSQL("ALTER TABLE clippings ADD COLUMN pendingSync INTEGER NOT NULL DEFAULT 0")
            }
        }

        private val MIGRATION_2_3 = object : Migration(2, 3) {
            override fun migrate(db: SupportSQLiteDatabase) {
                db.execSQL("CREATE INDEX IF NOT EXISTS index_books_pendingProgressSync ON books(pendingProgressSync)")
                db.execSQL("CREATE INDEX IF NOT EXISTS index_books_pendingUploadToDevice ON books(pendingUploadToDevice)")
                db.execSQL("CREATE INDEX IF NOT EXISTS index_clippings_bookRelPath ON clippings(bookRelPath)")
                db.execSQL("CREATE INDEX IF NOT EXISTS index_clippings_pendingSync ON clippings(pendingSync)")
            }
        }

        fun get(context: Context): AppDatabase =
            INSTANCE ?: synchronized(this) {
                INSTANCE ?: Room.databaseBuilder(
                    context.applicationContext,
                    AppDatabase::class.java,
                    "avocado_companion.db"
                ).addMigrations(MIGRATION_1_2, MIGRATION_2_3)
                    .fallbackToDestructiveMigration()
                    .build().also { INSTANCE = it }
            }
    }
}
