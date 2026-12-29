package com.avocado.companion.data.remote

import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.withContext
import kotlinx.serialization.json.Json
import kotlinx.serialization.json.JsonObject
import kotlinx.serialization.json.contentOrNull
import kotlinx.serialization.json.intOrNull
import kotlinx.serialization.json.jsonArray
import kotlinx.serialization.json.jsonObject
import kotlinx.serialization.json.jsonPrimitive
import okhttp3.OkHttpClient
import okhttp3.Request
import java.net.URLEncoder
import java.util.concurrent.TimeUnit

data class PublicBookMetadata(
    val title: String = "",
    val author: String = "",
    val description: String = "",
    val genresCsv: String = "",
    val isbn: String = "",
    val publisher: String = "",
    val publishYear: String = "",
    val pageCount: Int = 0,
    val language: String = "",
    val coverUrl: String = ""
)

class MetadataClient(
    private val http: OkHttpClient = OkHttpClient.Builder()
        .connectTimeout(8, TimeUnit.SECONDS)
        .readTimeout(12, TimeUnit.SECONDS)
        .build()
) {
    private val json = Json { ignoreUnknownKeys = true }

    /**
     * Fetches and merges public metadata across Open Library and Google Books so writer, pages,
     * ISBN, publisher, year, language, genres, synopsis, and cover are populated as completely as possible.
     */
    suspend fun fetchMetadata(title: String, author: String): PublicBookMetadata? =
        withContext(Dispatchers.IO) {
            val ol = runCatching { fetchFromOpenLibrary(title, author) }.getOrNull()
            val needsMore = ol == null ||
                ol.description.isBlank() ||
                ol.isbn.isBlank() ||
                ol.pageCount <= 0 ||
                ol.publisher.isBlank() ||
                ol.coverUrl.isBlank() ||
                ol.author.isBlank() ||
                ol.author == "Unknown Author"
            val gb = if (needsMore) runCatching { fetchFromGoogleBooks(title, author) }.getOrNull() else null

            if (ol == null && gb == null) return@withContext null
            mergeMetadata(title, author, ol, gb)
        }

    private fun mergeMetadata(
        origTitle: String,
        origAuthor: String,
        primary: PublicBookMetadata?,
        secondary: PublicBookMetadata?
    ): PublicBookMetadata {
        fun pick(a: String?, b: String?): String = a?.takeIf { it.isNotBlank() } ?: b.orEmpty()
        val pAuth = primary?.author?.takeIf { it.isNotBlank() && it != "Unknown Author" }
        val sAuth = secondary?.author?.takeIf { it.isNotBlank() && it != "Unknown Author" }
        return PublicBookMetadata(
            title = pick(primary?.title, secondary?.title).ifBlank { origTitle },
            author = pAuth ?: sAuth ?: origAuthor,
            description = pick(primary?.description, secondary?.description),
            genresCsv = pick(primary?.genresCsv, secondary?.genresCsv),
            isbn = pick(primary?.isbn, secondary?.isbn),
            publisher = pick(primary?.publisher, secondary?.publisher),
            publishYear = pick(primary?.publishYear, secondary?.publishYear),
            pageCount = primary?.pageCount?.takeIf { it > 0 } ?: (secondary?.pageCount ?: 0),
            language = pick(primary?.language, secondary?.language),
            coverUrl = pick(primary?.coverUrl, secondary?.coverUrl)
        )
    }

    private fun fetchFromOpenLibrary(title: String, author: String): PublicBookMetadata? {
        val cleanTitle = URLEncoder.encode(title.trim(), "UTF-8")
        val cleanAuthor = if (author.isNotBlank() && author != "Unknown Author") {
            "&author=" + URLEncoder.encode(author.trim(), "UTF-8")
        } else ""
        val url = "https://openlibrary.org/search.json?title=$cleanTitle$cleanAuthor&limit=1"
        val body = getString(url) ?: return null
        val root = runCatching { json.parseToJsonElement(body).jsonObject }.getOrNull() ?: return null
        val docs = root["docs"]?.jsonArray ?: return null
        val doc = docs.firstOrNull()?.jsonObject ?: return null

        val olTitle = doc["title"]?.jsonPrimitive?.contentOrNull.orEmpty()
        val olAuthor = doc["author_name"]?.jsonArray?.firstOrNull()?.jsonPrimitive?.contentOrNull.orEmpty()
        val year = doc["first_publish_year"]?.jsonPrimitive?.intOrNull?.toString().orEmpty()
        val pages = doc["number_of_pages_median"]?.jsonPrimitive?.intOrNull ?: 0
        val isbn = doc["isbn"]?.jsonArray
            ?.mapNotNull { it.jsonPrimitive.contentOrNull }
            ?.firstOrNull { it.length == 13 }
            ?: doc["isbn"]?.jsonArray?.firstOrNull()?.jsonPrimitive?.contentOrNull.orEmpty()
        val pub = doc["publisher"]?.jsonArray?.firstOrNull()?.jsonPrimitive?.contentOrNull.orEmpty()
        val lang = doc["language"]?.jsonArray?.firstOrNull()?.jsonPrimitive?.contentOrNull.orEmpty()
        val subjects = doc["subject"]?.jsonArray
            ?.mapNotNull { it.jsonPrimitive.contentOrNull }
            ?.filter { it.length in 3..32 }
            ?.distinct()
            ?.take(5)
            ?.joinToString(", ")
            .orEmpty()
        val coverId = doc["cover_i"]?.jsonPrimitive?.intOrNull
        val coverUrl = coverId?.let { "https://covers.openlibrary.org/b/id/$it-L.jpg" }.orEmpty()

        var desc = ""
        val workKey = doc["key"]?.jsonPrimitive?.contentOrNull
        if (!workKey.isNullOrBlank()) {
            val wBody = getString("https://openlibrary.org$workKey.json")
            if (wBody != null) {
                val wObj = runCatching { json.parseToJsonElement(wBody).jsonObject }.getOrNull()
                desc = extractDescription(wObj)
            }
        }

        if (olTitle.isBlank() && desc.isBlank() && subjects.isBlank() && isbn.isBlank()) return null
        return PublicBookMetadata(
            title = olTitle.ifBlank { title },
            author = olAuthor.ifBlank { author },
            description = desc,
            genresCsv = subjects,
            isbn = isbn,
            publisher = pub,
            publishYear = year,
            pageCount = pages,
            language = lang,
            coverUrl = coverUrl
        )
    }

    private fun fetchFromGoogleBooks(title: String, author: String): PublicBookMetadata? {
        val q = buildString {
            append("intitle:").append(title.trim())
            if (author.isNotBlank() && author != "Unknown Author") {
                append("+inauthor:").append(author.trim())
            }
        }
        val url = "https://www.googleapis.com/books/v1/volumes?q=${URLEncoder.encode(q, "UTF-8")}&maxResults=1"
        val body = getString(url) ?: return null
        val root = runCatching { json.parseToJsonElement(body).jsonObject }.getOrNull() ?: return null
        val vol = root["items"]?.jsonArray?.firstOrNull()?.jsonObject?.get("volumeInfo")?.jsonObject ?: return null

        val gTitle = vol["title"]?.jsonPrimitive?.contentOrNull.orEmpty()
        val gAuthor = vol["authors"]?.jsonArray?.mapNotNull { it.jsonPrimitive.contentOrNull }?.joinToString(", ").orEmpty()
        val desc = vol["description"]?.jsonPrimitive?.contentOrNull.orEmpty()
        val cats = vol["categories"]?.jsonArray?.mapNotNull { it.jsonPrimitive.contentOrNull }?.joinToString(", ").orEmpty()
        val pub = vol["publisher"]?.jsonPrimitive?.contentOrNull.orEmpty()
        val year = vol["publishedDate"]?.jsonPrimitive?.contentOrNull?.take(4).orEmpty()
        val pages = vol["pageCount"]?.jsonPrimitive?.intOrNull ?: 0
        val lang = vol["language"]?.jsonPrimitive?.contentOrNull.orEmpty()
        val ids = vol["industryIdentifiers"]?.jsonArray.orEmpty().mapNotNull { it.jsonObject }
        val isbn = ids.firstOrNull { it["type"]?.jsonPrimitive?.contentOrNull == "ISBN_13" }
            ?.get("identifier")?.jsonPrimitive?.contentOrNull
            ?: ids.firstOrNull()?.get("identifier")?.jsonPrimitive?.contentOrNull.orEmpty()
        val img = vol["imageLinks"]?.jsonObject?.get("thumbnail")?.jsonPrimitive?.contentOrNull
            ?.replace("http://", "https://").orEmpty()

        return PublicBookMetadata(
            title = gTitle.ifBlank { title },
            author = gAuthor.ifBlank { author },
            description = desc,
            genresCsv = cats,
            isbn = isbn,
            publisher = pub,
            publishYear = year,
            pageCount = pages,
            language = lang,
            coverUrl = img
        )
    }

    private fun extractDescription(obj: JsonObject?): String {
        val el = obj?.get("description") ?: return ""
        return runCatching {
            if (el is JsonObject) el["value"]?.jsonPrimitive?.contentOrNull.orEmpty()
            else el.jsonPrimitive.contentOrNull.orEmpty()
        }.getOrDefault("")
    }

    private fun getString(url: String): String? = runCatching {
        val safeUrl = com.avocado.companion.data.sync.PosCodec.requireHttpsUnlessLan(url)
        val req = Request.Builder()
            .url(safeUrl)
            .header("User-Agent", "AvocadoCompanion/1.0")
            .build()
        http.newCall(req).execute().use { resp ->
            if (!resp.isSuccessful) null else resp.body?.string()
        }
    }.getOrNull()
}
