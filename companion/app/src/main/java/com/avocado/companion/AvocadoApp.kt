package com.avocado.companion

import android.app.Application
import coil.ImageLoader
import coil.ImageLoaderFactory
import coil.disk.DiskCache
import coil.memory.MemoryCache
import com.avocado.companion.data.local.AppDatabase
import com.avocado.companion.data.sync.BookSyncRepository
import com.avocado.companion.data.sync.DeviceDiscovery
import okhttp3.Call
import okhttp3.Dispatcher
import okhttp3.OkHttpClient
import okhttp3.Request
import java.util.concurrent.TimeUnit

class AvocadoApp : Application(), ImageLoaderFactory {
    val db by lazy { AppDatabase.get(this) }
    val repo by lazy { BookSyncRepository(db, coverCacheDir = filesDir.resolve("book_covers")) }

    override fun newImageLoader(): ImageLoader {
        val internetClient = OkHttpClient.Builder()
            .dispatcher(Dispatcher().apply { maxRequests = 8; maxRequestsPerHost = 4 })
            .connectTimeout(6, TimeUnit.SECONDS)
            .readTimeout(15, TimeUnit.SECONDS)
            .build()
        val deviceClient by lazy { DeviceDiscovery.buildWifiClient(this, readSec = 20) }

        val smartFactory = Call.Factory { req: Request ->
            val host = req.url.host
            val isPrivate = host.startsWith("192.168.") || host.startsWith("10.") || host.startsWith("172.")
            val client = if (isPrivate) deviceClient else internetClient
            client.newCall(req)
        }
        return ImageLoader.Builder(this)
            .callFactory(smartFactory)
            .memoryCache {
                MemoryCache.Builder(this).maxSizePercent(0.20).build()
            }
            .diskCache {
                DiskCache.Builder()
                    .directory(cacheDir.resolve("coil_covers_cache"))
                    .maxSizeBytes(96L * 1024L * 1024L)
                    .build()
            }
            .crossfade(true)
            .build()
    }
}
