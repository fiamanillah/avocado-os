package com.avocado.companion.data.sync

import kotlinx.serialization.json.Json
import kotlinx.serialization.json.floatOrNull
import kotlinx.serialization.json.jsonObject
import kotlinx.serialization.json.jsonPrimitive
import kotlinx.serialization.json.longOrNull
import okhttp3.MediaType.Companion.toMediaType
import okhttp3.OkHttpClient
import okhttp3.Request
import okhttp3.RequestBody.Companion.toRequestBody
import java.io.File
import java.util.concurrent.TimeUnit

data class KoSyncConfig(
    val enabled: Boolean = false,
    val serverUrl: String = "https://sync.koreader.rocks",
    val user: String = "",
    val pass: String = "",
    val matchByFilename: Boolean = false
) {
    val isReady: Boolean
        get() = serverUrl.isNotBlank() && user.isNotBlank() && pass.isNotBlank()
}

/**
 * HTTP client for KOReader Sync (KoSync) servers.
 */
class KoSyncClient(
    private val koHttp: OkHttpClient = DeviceDiscovery.sharedInternetClient()
) {
    private val json = Json { ignoreUnknownKeys = true }

    fun normalizeServerUrl(raw: String): String {
        return PosCodec.requireHttpsUnlessLan(raw)
    }

    fun verify(serverUrl: String, user: String, pass: String): Pair<Boolean, String> {
        val base = normalizeServerUrl(serverUrl)
        if (base.isBlank() || user.isBlank() || pass.isBlank()) {
            return false to "Enter Server URL, username & password"
        }
        return runCatching {
            val req = Request.Builder()
                .url("$base/users/auth")
                .header("Accept", "application/vnd.koreader.v1+json")
                .header("x-auth-user", user.trim())
                .header("x-auth-key", TsvSyncCodec.md5Hex(pass))
                .get()
                .build()
            koHttp.newCall(req).execute().use { resp ->
                when {
                    resp.isSuccessful -> true to "Authorized on $base"
                    resp.code == 401 || resp.code == 403 -> false to "Invalid username or password (HTTP ${resp.code})"
                    else -> false to "Server returned HTTP ${resp.code}"
                }
            }
        }.getOrElse { false to (it.message ?: "Connection failed") }
    }

    fun register(serverUrl: String, user: String, pass: String): Pair<Boolean, String> {
        val base = normalizeServerUrl(serverUrl)
        if (base.isBlank() || user.isBlank() || pass.isBlank()) {
            return false to "Enter Server URL, username & password"
        }
        return runCatching {
            val payload = org.json.JSONObject()
                .put("username", user.trim())
                .put("password", TsvSyncCodec.md5Hex(pass))
                .toString()
            val req = Request.Builder()
                .url("$base/users/create")
                .header("Accept", "application/vnd.koreader.v1+json")
                .post(payload.toRequestBody("application/json".toMediaType()))
                .build()
            koHttp.newCall(req).execute().use { resp ->
                if (resp.isSuccessful) true to "Account registered & ready on $base"
                else false to "Register failed (HTTP ${resp.code})"
            }
        }.getOrElse { false to (it.message ?: "Register request failed") }
    }

    fun pullProgress(
        baseUrl: String,
        user: String,
        authKey: String,
        docHash: String
    ): Pair<Float, Long>? = runCatching {
        val req = Request.Builder()
            .url("$baseUrl/syncs/progress/$docHash")
            .header("Accept", "application/vnd.koreader.v1+json")
            .header("x-auth-user", user)
            .header("x-auth-key", authKey)
            .get()
            .build()
        koHttp.newCall(req).execute().use { resp ->
            if (!resp.isSuccessful) return@use null
            val body = resp.body?.string().orEmpty()
            val obj = json.parseToJsonElement(body).jsonObject
            val pct = obj["percentage"]?.jsonPrimitive?.floatOrNull ?: return@use null
            val ts = obj["timestamp"]?.jsonPrimitive?.longOrNull ?: 0L
            pct to ts
        }
    }.getOrNull()

    fun pushProgress(
        baseUrl: String,
        user: String,
        authKey: String,
        docHash: String,
        pct: Int,
        deviceId: String = "android-companion"
    ): Boolean = runCatching {
        val clamped = pct.coerceIn(0, 100)
        val frac = (clamped / 100.0)
        val cleanDevId = deviceId.trim().ifBlank { "android-companion" }
        val body = org.json.JSONObject()
            .put("document", docHash)
            .put("progress", "$clamped%")
            .put("percentage", frac)
            .put("device", "avocado-companion")
            .put("device_id", cleanDevId)
            .toString()
        val req = Request.Builder()
            .url("$baseUrl/syncs/progress")
            .header("Accept", "application/vnd.koreader.v1+json")
            .header("x-auth-user", user)
            .header("x-auth-key", authKey)
            .put(body.toRequestBody("application/json".toMediaType()))
            .build()
        koHttp.newCall(req).execute().use { it.isSuccessful }
    }.getOrDefault(false)

    fun downloadBytes(url: String): ByteArray? = runCatching {
        koHttp.newCall(Request.Builder().url(url).build()).execute().use { r ->
            if (r.isSuccessful) r.body?.bytes()?.takeIf { it.size > 64 } else null
        }
    }.getOrNull()

    suspend fun resolveHash(
        relPath: String,
        fileName: String,
        localFilePath: String,
        matchByFilename: Boolean,
        transport: DeviceTransport?,
        cachedKoHashes: MutableMap<String, String>,
        onSaveHash: (String, String) -> Unit
    ): String {
        if (matchByFilename) return TsvSyncCodec.md5Hex(fileName)
        cachedKoHashes[relPath]?.takeIf { it.isNotBlank() }?.let { return it }
        val localFile = localFilePath.takeIf { it.isNotBlank() }?.let { File(it) }?.takeIf { it.exists() }
        if (localFile != null) {
            val localMd5 = TsvSyncCodec.koreaderPartialMd5(localFile)
            if (localMd5.isNotBlank()) {
                cachedKoHashes[relPath] = localMd5
                onSaveHash(relPath, localMd5)
                return localMd5
            }
        }
        val remoteHashes = transport?.fetchBookKoSyncHashes(relPath)
        val partial = remoteHashes?.first.orEmpty()
        if (partial.isNotBlank()) {
            cachedKoHashes[relPath] = partial
            onSaveHash(relPath, partial)
            return partial
        }
        return TsvSyncCodec.md5Hex(fileName)
    }
}
