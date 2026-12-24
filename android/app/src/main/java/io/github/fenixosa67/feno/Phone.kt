// FenOsa · 2026-12-24 · GPL-3.0
package io.github.fenixosa67.feno

import android.annotation.SuppressLint
import android.content.Context
import android.net.ConnectivityManager
import android.net.Network
import android.net.NetworkCapabilities
import android.net.NetworkRequest
import android.os.Build
import android.os.Handler
import android.os.HandlerThread
import io.github.fenixosa67.feno.core.mobile.Platform
import org.json.JSONArray
import org.json.JSONObject
import java.io.File
import java.net.Inet4Address
import java.net.InetAddress
import java.net.InetSocketAddress
import java.net.NetworkInterface

/** What the engine asks of Android, see Platform in core/mobile/platform.go. Calls come on threads of the engine. */
@SuppressLint("StaticFieldLeak")
object Phone : Platform {
    private lateinit var context: Context
    private lateinit var networks: ConnectivityManager
    private var watch: Watch? = null

    fun open(app: App) {
        context = app
        networks = app.getSystemService(Context.CONNECTIVITY_SERVICE) as ConnectivityManager
    }

    override fun openTun(options: String): Int {
        val tunnel = Tunnel.running ?: throw Exception("служба VPN не запущена")
        return tunnel.open(JSONObject(options))
    }

    override fun protect(file: Int): Boolean = Tunnel.running?.protect(file) ?: true

    // ---- which app

    override fun ownerOf(protocol: Int, source: String, sourcePort: Int, destination: String, destinationPort: Int): Int = try {
        val from = InetSocketAddress(InetAddress.getByName(source), sourcePort)
        if (Build.VERSION.SDK_INT >= 29) {
            networks.getConnectionOwnerUid(protocol, from, InetSocketAddress(InetAddress.getByName(destination), destinationPort))
        } else {
            ownerInTables(protocol == 6, from)
        }
    } catch (_: Exception) {
        -1
    }

    /** Before Android 10 the tables of the kernel tell. A connection of IPv4 can be in the table of IPv6. */
    private fun ownerInTables(isTcp: Boolean, from: InetSocketAddress): Int {
        val name = if (isTcp) "tcp" else "udp"
        val port = "%04X".format(from.port)
        val address = from.address.address
        // Each four bytes are one number of the processor, so they are written backwards.
        fun written(bytes: ByteArray) = bytes.toList().chunked(4).joinToString("") { part -> part.reversed().joinToString("") { "%02X".format(it) } }
        val v4 = if (address.size == 4) written(address) else null
        val v6 = if (address.size == 4) written(ByteArray(10) + byteArrayOf(-1, -1) + address) else written(address)
        var fallback = -1
        for ((table, wanted) in listOf(name to v4, "${name}6" to v6)) {
            if (wanted == null) continue
            val lines = runCatching { File("/proc/net/$table").readLines() }.getOrNull() ?: continue
            for (line in lines.drop(1)) {
                val fields = line.trim().split(Regex("\\s+"))
                if (fields.size < 8) continue
                val (host, itsPort) = fields[1].split(':')
                if (itsPort != port) continue
                val owner = fields[7].toIntOrNull() ?: continue
                if (host == wanted) return owner
                if (host.all { it == '0' }) fallback = owner // bound to any address
            }
        }
        return fallback
    }

    override fun packagesOf(owner: Int): String = context.packageManager.getPackagesForUid(owner)?.joinToString(",").orEmpty()

    // ---- networks

    override fun interfaces(): String {
        val known = networks.allNetworks.mapNotNull { network ->
            val link = networks.getLinkProperties(network) ?: return@mapNotNull null
            val abilities = networks.getNetworkCapabilities(network) ?: return@mapNotNull null
            link.interfaceName?.let { Triple(it, link, abilities) }
        }
        // Before Android 7 the whole list fails when one of them disappears meanwhile, as the old tunnel does during a change of the server.
        val all = runCatching { NetworkInterface.getNetworkInterfaces()?.toList() }.getOrNull()
            ?: known.mapNotNull { runCatching { NetworkInterface.getByName(it.first) }.getOrNull() }
        val result = JSONArray()
        for (item in all) runCatching {
            val about = known.firstOrNull { it.first == item.name }
            var flags = 0
            if (item.isUp) flags = flags or 0x1 or 0x40
            if (item.isLoopback) flags = flags or 0x8
            if (item.isPointToPoint) flags = flags or 0x10
            if (item.supportsMulticast()) flags = flags or 0x1000
            if (!item.isLoopback && !item.isPointToPoint) flags = flags or 0x2
            val abilities = about?.third
            result.put(
                JSONObject().put("index", item.index).put("name", item.name).put("mtu", item.mtu).put("flags", flags)
                    .put("addresses", JSONArray(item.interfaceAddresses.map { "${it.address.hostAddress.orEmpty().substringBefore('%')}/${it.networkPrefixLength}" }))
                    .put("kind", when {
                        abilities == null -> "other"
                        abilities.hasTransport(NetworkCapabilities.TRANSPORT_WIFI) -> "wifi"
                        abilities.hasTransport(NetworkCapabilities.TRANSPORT_CELLULAR) -> "cellular"
                        abilities.hasTransport(NetworkCapabilities.TRANSPORT_ETHERNET) -> "ethernet"
                        else -> "other"
                    })
                    .put("dns", JSONArray(about?.second?.dnsServers.orEmpty().map { it.hostAddress.orEmpty().substringBefore('%') }))
                    .put("metered", abilities != null && !abilities.hasCapability(NetworkCapabilities.NET_CAPABILITY_NOT_METERED)),
            )
        }
        return result.toString()
    }

    /** The network that the phone uses below the VPN, as far as one can tell without waiting for news. */
    fun network(): Network? {
        watch?.current?.let { return it }
        if (Build.VERSION.SDK_INT >= 23) networks.activeNetwork?.let { if (isUsable(it)) return it }
        return networks.allNetworks.filter(::isUsable).minByOrNull { network ->
            val abilities = networks.getNetworkCapabilities(network)
            when {
                abilities == null -> 9
                abilities.hasTransport(NetworkCapabilities.TRANSPORT_ETHERNET) -> 0
                abilities.hasTransport(NetworkCapabilities.TRANSPORT_WIFI) -> 1
                abilities.hasTransport(NetworkCapabilities.TRANSPORT_CELLULAR) -> 2
                else -> 3
            }
        }
    }

    private fun isUsable(network: Network): Boolean {
        val abilities = networks.getNetworkCapabilities(network) ?: return false
        return abilities.hasCapability(NetworkCapabilities.NET_CAPABILITY_INTERNET) && abilities.hasCapability(NetworkCapabilities.NET_CAPABILITY_NOT_VPN)
    }

    fun indexOf(network: Network?): Int {
        val name = network?.let { networks.getLinkProperties(it)?.interfaceName } ?: return -1
        // Android speaks of a new network a moment before it can be used.
        repeat(10) {
            runCatching { NetworkInterface.getByName(name) }.getOrNull()?.let { return it.index }
            Thread.sleep(50)
        }
        return -1
    }

    @Synchronized
    override fun watchNetwork(on: Boolean) {
        watch?.close()
        watch = null
        if (on) watch = Watch(networks)
    }

    override fun lookup(family: Int, host: String): String {
        val network = network()
        val found = if (network != null) network.getAllByName(host) else InetAddress.getAllByName(host)
        return found.filter { (it is Inet4Address) == (family == 4) }.joinToString(",") { it.hostAddress.orEmpty().substringBefore('%') }
    }

    /** Tells the engine which network the phone uses: at once, and each time that it changes. */
    private class Watch(private val networks: ConnectivityManager) : ConnectivityManager.NetworkCallback() {
        @Volatile
        var current: Network? = null
        private val thread = HandlerThread("network").apply { start() }
        private val handler = Handler(thread.looper)

        init {
            tell(network())
            val request = NetworkRequest.Builder().addCapability(NetworkCapabilities.NET_CAPABILITY_INTERNET)
                .addCapability(NetworkCapabilities.NET_CAPABILITY_NOT_RESTRICTED).build() // and, by default, no VPN
            when {
                Build.VERSION.SDK_INT >= 31 -> networks.registerBestMatchingNetworkCallback(request, this, handler)
                Build.VERSION.SDK_INT >= 28 -> networks.requestNetwork(request, this, handler)
                Build.VERSION.SDK_INT >= 26 -> networks.registerDefaultNetworkCallback(this, handler)
                Build.VERSION.SDK_INT >= 24 -> networks.registerDefaultNetworkCallback(this)
                else -> networks.registerNetworkCallback(request, this)
            }
        }

        private fun tell(network: Network?) {
            current = network
            Core.engine.networkChanged(indexOf(network))
            Tunnel.running?.uses(network)
        }

        /** Before Android 7 the news are about every network, so ask which one is in use. */
        private fun best(network: Network): Network {
            if (Build.VERSION.SDK_INT >= 24) return network
            current = null
            return network() ?: network
        }

        override fun onAvailable(network: Network) = handler.post { tell(best(network)) }.let {}

        override fun onLinkPropertiesChanged(network: Network, link: android.net.LinkProperties) =
            handler.post { if (network == current) tell(network) }.let {}

        override fun onLost(network: Network) = handler.post {
            if (network == current) {
                current = null
                tell(network().takeIf { it != network })
            }
        }.let {}

        fun close() {
            runCatching { networks.unregisterNetworkCallback(this) }
            thread.quitSafely()
        }
    }
}
