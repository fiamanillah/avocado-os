package com.avocado.companion.data.local

import android.content.Context
import androidx.room.Dao
import androidx.room.Database
import androidx.room.Insert
import androidx.room.OnConflictStrategy
import androidx.room.Query
import androidx.room.Room
import androidx.room.RoomDatabase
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

    @Query("UPDATE books SET progressPct = 0, readingSeconds = 0, finished = 0, bookmarkCount = 0, highlightCount = 0, syncedToServer = 0 WHERE relPath = :relPath")
    suspend fun clearSyncState(relPath: String)

    @Query("DELETE FROM books WHERE relPath = :relPath")
    suspend fun deleteByRelPath(relPath: String)

    @Query("DELETE FROM books WHERE onDevice = 1 AND relPath NOT IN (:keepPaths)")
    suspend fun deleteMissingDeviceBooks(keepPaths: List<String>)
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

    @Insert(onConflict = OnConflictStrategy.REPLACE)
    suspend fun insertAll(items: List<ClippingEntity>)
}

@Dao
interface DailyStatDao {
    @Query("SELECT * FROM daily_stats ORDER BY dateKey ASC")
    fun observeAll(): Flow<List<DailyStatEntity>>

    @Query("SELECT * FROM daily_stats ORDER BY dateKey ASC")
    suspend fun getAll(): List<DailyStatEntity>

    @Insert(onConflict = OnConflictStrategy.REPLACE)
    suspend fun upsertAll(items: List<DailyStatEntity>)
}

@Database(
    entities = [BookEntity::class, CategoryEntity::class, ClippingEntity::class, DailyStatEntity::class],
    version = 1,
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

        fun get(context: Context): AppDatabase =
            INSTANCE ?: synchronized(this) {
                INSTANCE ?: Room.databaseBuilder(
                    context.applicationContext,
                    AppDatabase::class.java,
                    "avocado_companion.db"
                ).fallbackToDestructiveMigration().build().also { INSTANCE = it }
            }
    }
}
