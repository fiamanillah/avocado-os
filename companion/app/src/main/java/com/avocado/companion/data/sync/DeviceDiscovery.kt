package com.avocado.companion.data.sync

import android.content.Context
import android.hardware.usb.UsbConstants
import android.hardware.usb.UsbManager
import android.net.ConnectivityManager
import android.net.Network
import android.net.NetworkCapabilities
import android.net.Uri
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.async
import kotlinx.coroutines.awaitAll
import kotlinx.coroutines.coroutineScope
import kotlinx.coroutines.withContext
import okhttp3.OkHttpClient
import okhttp3.Request
import java.net.Inet4Address
import java.net.NetworkInterface
import java.util.concurrent.TimeUnit
import javax.net.SocketFactory

data class UsbHardwareProbe(
    val detected: Boolean = false,
    val label: String = "",
    val hasMountedTree: Boolean = false
)

data class AutoDetectResult(
    val wifiUrl: String? = null,
    val usbReady: Boolean = false,
    val usbStatus: DeviceStatus? = null,
    val usbHardware: UsbHardwareProbe = UsbHardwareProbe(),
    val statusNote: String = ""
)

object DeviceDiscovery {

    private const val ESPRESSIF_VID = 0x303A

    fun findWifiNetwork(context: Context): Network? {
        val cm = context.getSystemService(Context.CONNECTIVITY_SERVICE) as? ConnectivityManager ?: return null
        @Suppress("DEPRECATION")
        for (net in cm.allNetworks) {
            val caps = cm.getNetworkCapabilities(net) ?: continue
            if (caps.hasTransport(NetworkCapabilities.TRANSPORT_WIFI)) {
                return net
            }
        }
        return null
    }

    fun wifiSocketFactory(context: Context): SocketFactory? = findWifiNetwork(context)?.socketFactory

    private val baseClient: OkHttpClient by lazy {
        OkHttpClient.Builder()
            .connectTimeout(4, TimeUnit.SECONDS)
            .readTimeout(20, TimeUnit.SECONDS)
            .writeTimeout(60, TimeUnit.SECONDS)
            .addInterceptor { chain ->
                val req = chain.request()
                val u = req.url
                if (!u.isHttps && !PosCodec.isLocalOrLanHost(u.toString())) {
                    throw java.io.IOException("Blocked insecure HTTP request to public host: ${u.host}")
                }
                chain.proceed(req)
            }
            .build()
    }

    fun sharedInternetClient(): OkHttpClient = baseClient

    fun buildWifiClient(context: Context, readSec: Long = 20, writeSec: Long = 60): OkHttpClient {
        val dispatcher = okhttp3.Dispatcher().apply {
            maxRequests = 4
            maxRequestsPerHost = 2
        }
        val b = baseClient.newBuilder()
            .connectionPool(okhttp3.ConnectionPool(4, 30, TimeUnit.SECONDS))
            .dispatcher(dispatcher)
            .connectTimeout(4, TimeUnit.SECONDS)
            .readTimeout(readSec, TimeUnit.SECONDS)
            .writeTimeout(writeSec, TimeUnit.SECONDS)
        findWifiNetwork(context)?.socketFactory?.let { b.socketFactory(it) }
        return b.build()
    }

    fun probeUsbHardware(context: Context, savedTreeUri: Uri?): UsbHardwareProbe {
        val usbMgr = context.getSystemService(Context.USB_SERVICE) as? UsbManager
        val devices = usbMgr?.deviceList?.values.orEmpty()
        val match = devices.firstOrNull { dev ->
            if (dev.vendorId == ESPRESSIF_VID) return@firstOrNull true
            (0 until dev.interfaceCount).any { idx ->
                dev.getInterface(idx).interfaceClass == UsbConstants.USB_CLASS_MASS_STORAGE
            }
        }
        val treeOk = savedTreeUri != null && runCatching {
            androidx.documentfile.provider.DocumentFile.fromTreeUri(context, savedTreeUri)?.exists() == true
        }.getOrDefault(false)

        return if (match != null) {
            val name = match.productName?.takeIf { it.isNotBlank() } ?: "Metalio E-Ink 4 Plus USB"
            UsbHardwareProbe(detected = true, label = name, hasMountedTree = treeOk)
        } else {
            UsbHardwareProbe(detected = false, label = if (treeOk) "Saved USB Drive" else "", hasMountedTree = treeOk)
        }
    }

    /**
     * Auto-discovers Metalio E-Ink 4 Plus on:
     * 1) Saved URL & SoftAP Hotspot (192.168.4.1:8080) via Wi-Fi-bound SocketFactory
     * 2) Active Wi-Fi gateway / DHCP subnet (Same-Wi-Fi Drop)
     * 3) Phone's Mobile Hotspot tethered subnet (ap/swlan/wlan1) when Reader connects to phone's hotspot
     * 4) Persisted USB OTG SD drive
     */
    suspend fun autoDetect(
        context: Context,
        savedWifiUrl: String,
        savedTreeUri: Uri?
    ): AutoDetectResult = withContext(Dispatchers.IO) {
        val usbHw = probeUsbHardware(context, savedTreeUri)
        val wifiFactory = findWifiNetwork(context)?.socketFactory
        val probeClient = baseClient.newBuilder()
            .connectTimeout(320, TimeUnit.MILLISECONDS)
            .readTimeout(650, TimeUnit.MILLISECONDS)
            .apply { wifiFactory?.let { socketFactory(it) } }
            .build()

        // Priority 1: Fast parallel direct probe (Hotspot AP + saved URL + Wi-Fi gateways + saved USB OTG)
        val fastCandidates = linkedSetOf<String>()
        val savedBase = parseWifiUrlAndToken(savedWifiUrl).first
        if (savedBase.isNotBlank()) fastCandidates += savedBase
        fastCandidates += "http://192.168.4.1:8080"
        collectGatewayCandidates(context).forEach { fastCandidates += "http://$it:8080" }

        val (directHit, usbProbeStatus) = coroutineScope {
            val wifiHitsDeferred = fastCandidates.map { cand ->
                async(Dispatchers.IO) { if (isAvocadoReachable(probeClient, cand)) cand else null }
            }
            val usbDeferred = async(Dispatchers.IO) {
                if (savedTreeUri != null) UsbOtgDeviceTransport(context) { savedTreeUri }.ping() else null
            }
            wifiHitsDeferred.awaitAll().firstOrNull { it != null } to usbDeferred.await()
        }
        if (directHit != null) {
            return@withContext AutoDetectResult(
                wifiUrl = directHit,
                usbHardware = usbHw,
                statusNote = "Detected Metalio via Wi-Fi at $directHit"
            )
        }

        if (usbProbeStatus != null) {
            return@withContext AutoDetectResult(
                usbReady = true,
                usbStatus = usbProbeStatus,
                usbHardware = usbHw.copy(detected = true, hasMountedTree = true),
                statusNote = "Detected Metalio USB OTG Drive"
            )
        }

        // Priority 2: Bounded Wi-Fi/hotspot /24 subnet scan (skip non-Wi-Fi/VPN interfaces)
        val lanClient = baseClient.newBuilder()
            .connectTimeout(220, TimeUnit.MILLISECONDS)
            .readTimeout(450, TimeUnit.MILLISECONDS)
            .build()
        val wifiScanClient = if (wifiFactory != null) lanClient.newBuilder()
            .socketFactory(wifiFactory)
            .build() else lanClient
        val subnets = collectCandidateSubnets(context).filter { it.third }
        for ((ifaceIp, prefix, _) in subnets) {
            val hosts = (1..254)
                .map { "$prefix.$it" }
                .filter { it != ifaceIp }
            val found = scanSubnetForAvocado(wifiScanClient, hosts)
            if (found != null) {
                return@withContext AutoDetectResult(
                    wifiUrl = found,
                    usbHardware = usbHw,
                    statusNote = "Auto-discovered Metalio at $found"
                )
            }
        }

        val note = when {
            usbHw.detected && !usbHw.hasMountedTree -> "USB hardware detected (${usbHw.label}) — tap Select USB SD Root to mount"
            findWifiNetwork(context) != null -> "Wi-Fi active, no Avocado server found on port 8080. Open Transfer on Metalio."
            else -> "Open File Transfer (Hotspot or Same-Wi-Fi) on Metalio or connect USB Drive."
        }
        AutoDetectResult(wifiUrl = null, usbReady = false, usbHardware = usbHw, statusNote = note)
    }

    private suspend fun scanSubnetForAvocado(client: OkHttpClient, hosts: List<String>): String? = coroutineScope {
        for (chunk in hosts.chunked(24)) {
            val hits = chunk.map { ip ->
                async(Dispatchers.IO) {
                    val url = "http://$ip:8080"
                    if (isAvocadoReachable(client, url)) url else null
                }
            }.awaitAll().filterNotNull()
            if (hits.isNotEmpty()) return@coroutineScope hits.first()
        }
        null
    }

    private fun isAvocadoReachable(client: OkHttpClient, baseUrl: String): Boolean = runCatching {
        val req = Request.Builder().url("$baseUrl/api/status").build()
        client.newCall(req).execute().use { resp ->
            val body = resp.body?.string().orEmpty()
            (resp.isSuccessful && body.contains("\"mode\"") && body.contains("\"books\"")) ||
                (resp.code == 401 && body.contains("Pairing token", ignoreCase = true)) ||
                resp.code == 429
        }
    }.getOrDefault(false)

    private fun collectGatewayCandidates(context: Context): List<String> {
        val out = mutableListOf<String>()
        val cm = context.getSystemService(Context.CONNECTIVITY_SERVICE) as? ConnectivityManager ?: return out
        findWifiNetwork(context)?.let { net ->
            cm.getLinkProperties(net)?.routes?.forEach { r ->
                val gw = r.gateway
                if (gw is Inet4Address && !gw.isLoopbackAddress) {
                    gw.hostAddress?.let { out += it }
                }
            }
        }
        return out
    }

    private fun collectCandidateSubnets(context: Context): List<Triple<String, String, Boolean>> {
        val out = linkedMapOf<String, Pair<String, Boolean>>() // prefix -> (ownIp, isWifiIface)
        val cm = context.getSystemService(Context.CONNECTIVITY_SERVICE) as? ConnectivityManager
        findWifiNetwork(context)?.let { net ->
            cm?.getLinkProperties(net)?.linkAddresses?.forEach { la ->
                val addr = la.address
                if (addr is Inet4Address && !addr.isLoopbackAddress) {
                    val ip = addr.hostAddress.orEmpty()
                    val prefix = ip.substringBeforeLast('.', "")
                    if (prefix.count { it == '.' } == 2) out[prefix] = ip to true
                }
            }
        }
        // Also inspect hotspot/tethering interfaces (skip cellular/VPN/virtual subnets)
        runCatching {
            NetworkInterface.getNetworkInterfaces()?.toList()?.forEach { ni ->
                if (!ni.isUp || ni.isLoopback) return@forEach
                val nm = ni.name.lowercase()
                if (nm.startsWith("rmnet") || nm.startsWith("ccmni") || nm.startsWith("dummy") ||
                    nm.startsWith("tun") || nm.startsWith("v4-")) return@forEach
                val looksWifi = nm.startsWith("wlan") || nm.startsWith("ap") || nm.startsWith("swlan")
                ni.inetAddresses.toList().forEach { addr ->
                    if (addr is Inet4Address && !addr.isLoopbackAddress && addr.isSiteLocalAddress) {
                        val ip = addr.hostAddress.orEmpty()
                        val prefix = ip.substringBeforeLast('.', "")
                        if (prefix.count { it == '.' } == 2 && !out.containsKey(prefix)) {
                            out[prefix] = ip to looksWifi
                        }
                    }
                }
            }
        }
        return out.entries.map { Triple(it.value.first, it.key, it.value.second) }
    }
}
