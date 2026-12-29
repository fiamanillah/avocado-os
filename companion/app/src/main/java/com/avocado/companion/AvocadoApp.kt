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
    val prefs by lazy { com.avocado.companion.data.local.CompanionPrefs(this) }
    val coverCacheDir: java.io.File by lazy { filesDir.resolve("book_covers").apply { mkdirs() } }
    val repo by lazy { BookSyncRepository(db, coverCacheDir = coverCacheDir, prefs = prefs) }

    @Volatile
    var wifiTokenProvider: () -> String = { "" }

    @Volatile
    var wifiHostProvider: () -> String = { "" }

    @Volatile
    private var cachedNetHandle: Long = -1L

    @Volatile
    private var cachedDeviceClient: OkHttpClient? = null

    fun sharedDeviceClient(): OkHttpClient = currentDeviceClient()

    @Synchronized
    fun evictDevicePool() {
        cachedDeviceClient?.connectionPool?.evictAll()
        cachedDeviceClient = null
        cachedNetHandle = -1L
    }

    @Synchronized
    private fun currentDeviceClient(): OkHttpClient {
        val net = DeviceDiscovery.findWifiNetwork(this)
        val handle = net?.networkHandle ?: 0L
        val existing = cachedDeviceClient
        if (existing != null && handle == cachedNetHandle) return existing
        existing?.connectionPool?.evictAll()
        val built = DeviceDiscovery.buildWifiClient(this, readSec = 20).newBuilder()
            .dispatcher(Dispatcher().apply { maxRequests = 4; maxRequestsPerHost = 2 })
            .addInterceptor { chain ->
                val tok = wifiTokenProvider().trim()
                val req = if (tok.isNotBlank() && chain.request().header("X-Avocado-Token") == null) {
                    chain.request().newBuilder().header("X-Avocado-Token", tok).build()
                } else {
                    chain.request()
                }
                chain.proceed(req)
            }
            .build()
        cachedNetHandle = handle
        cachedDeviceClient = built
        return built
    }

    private fun isPrivateDeviceHost(host: String): Boolean {
        val configured = wifiHostProvider().trim()
        if (configured.isNotEmpty() && host.equals(configured, ignoreCase = true)) return true
        if (host.startsWith("192.168.") || host.startsWith("10.")) return true
        if (host.startsWith("172.")) {
            val second = host.removePrefix("172.").substringBefore('.').toIntOrNull()
            return second != null && second in 16..31
        }
        return false
    }

    override fun newImageLoader(): ImageLoader {
        val internetClient = OkHttpClient.Builder()
            .dispatcher(Dispatcher().apply { maxRequests = 8; maxRequestsPerHost = 4 })
            .connectTimeout(6, TimeUnit.SECONDS)
            .readTimeout(15, TimeUnit.SECONDS)
            .build()

        val smartFactory = Call.Factory { req: Request ->
            val client = if (isPrivateDeviceHost(req.url.host)) currentDeviceClient() else internetClient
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
