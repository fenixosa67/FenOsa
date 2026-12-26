// FenOsa · 2026-12-24 · GPL-3.0
package io.github.fenixosa67.feno

import android.content.Context
import android.util.AtomicFile
import org.json.JSONArray
import org.json.JSONObject
import java.io.File
import java.util.concurrent.Executors

/** One line of the list of servers. What is in [json] is for the engine alone. */
class Server(val json: JSONObject) {
    val fullName: String = json.optString("name")
    val type: String = json.optString("type")
    private val place = "$type|${json.optString("address")}|${json.optInt("port")}"

    /** The same server after an update of the subscription has the same key. */
    var key = "$place|$fullName"
    val flag: String by lazy { Flags.of(fullName) }
    val name: String = Flags.without(fullName).ifEmpty { json.optString("address").ifEmpty { type } }
    val tags: List<Tag> by lazy { Tag.of(json) }

    fun isAt(other: Server) = place == other.place
    fun isAt(key: String) = key.startsWith("$place|")
}

class Subscription(val id: Int) {
    var name = ""
    var isNamed = false // by the user; otherwise the provider may change it
    var url = "" // empty: servers that were added by hand
    var hwid = true
    var auto = true
    var up = 0L
    var down = 0L
    var total = 0L
    var expires = 0L // seconds
    var interval = 0 // hours, as the provider wants it
    var site = ""
    var support = ""
    var announce = ""
    var updated = 0L // milliseconds
    var readBy = "" // the version of Feno that has read it; a newer one can understand more of the same answer
    var routing: JSONObject? = null
    var servers: List<Server> = emptyList()
    val favourites = LinkedHashSet<String>()
    var isFolded = false // its servers are hidden on the screen

    fun server(key: String?) = servers.firstOrNull { it.key == key }
}

/** An app or a site on a list. One that is switched off keeps its place. */
class Entry(val value: String, var on: Boolean)

class Lists {
    val apps = ArrayList<Entry>()
    val sites = ArrayList<Entry>()
}

class Speed(val down: Double, val up: Double)

/** The page «Производительность». The usual values change nothing in how the engine works by itself. */
class Performance(
    val memory: Int = 512, // MiB, a soft limit
    val isMemoryFree: Boolean = false,
    val idle: Int = 300, // seconds
    val tcp: Int = 0, // connections at once; 0: no limit
    val udp: Int = 0,
    val sniffs: Boolean = true,
    val mtu: Int = 1500,
) {
    fun json(): JSONObject = JSONObject().put("memory", memory).put("memoryFree", isMemoryFree).put("idle", idle).put("tcp", tcp).put("udp", udp)
        .put("sniffs", sniffs).put("mtu", mtu)

    /** As the engine wants it, see core/mobile/config.go. */
    fun addTo(request: JSONObject) {
        request.put("memory", if (isMemoryFree) 0 else memory).put("idle", idle).put("tcp", tcp).put("udp", udp).put("noSniff", !sniffs).put("mtu", mtu)
    }

    companion object {
        /** A copy from a file can hold anything. */
        fun of(saved: JSONObject?): Performance {
            val usual = Performance()
            if (saved == null) return usual
            return Performance(
                saved.optInt("memory", usual.memory).coerceIn(64, 1024), saved.optBoolean("memoryFree"), saved.optInt("idle", usual.idle).coerceIn(30, 3600),
                saved.optInt("tcp").coerceIn(0, 4096), saved.optInt("udp").coerceIn(0, 4096), saved.optBoolean("sniffs", true),
                saved.optInt("mtu", usual.mtu).coerceIn(1280, usual.mtu),
            )
        }
    }
}

/** Everything that Feno remembers. Only the main thread touches it. */
object Store {
    private lateinit var folder: File
    private val writer = Executors.newSingleThreadExecutor()

    val subscriptions = ArrayList<Subscription>()
    var current = 0 // the subscription that is shown
    var selected: String? = null // the key of the server, and where it is from
    var selectedFrom = 0
    val ms = HashMap<String, Int>() // 0: no answer
    val speeds = HashMap<String, Speed>()

    val direct = Lists() // «Без VPN»
    val proxy = Lists() // «Через VPN»
    var onlySelected: Boolean? = true // Existing profiles without a saved mode still inherit provider policy in fill().

    var theme = "system"
    var sort = "none"
    var blockAds = false
    var ipv6 = false
    var lan = true
    var dns = ""
    var performance = Performance()
    var onBoot = false
    var onOpen = false
    var autoUpdate = true
    var wanted = false // the user has connected and not disconnected
    var wantedBoot = 0L // when the phone had started, as of that moment
    var checkedUpdates = 0L
    var laterUpdates = 0L // when the user has put off the new version

    fun load(context: Context) {
        folder = context.filesDir
        val state = read("state.json") ?: return
        runCatching { fill(state) }
        for (item in subscriptions) {
            val saved = read("servers-${item.id}.json") ?: continue
            runCatching { item.servers = serversIn(saved.getJSONArray("servers")) }
        }
    }

    private fun read(name: String): JSONObject? =
        runCatching { JSONObject(String(AtomicFile(File(folder, name)).readFully())) }.getOrNull()

    private fun write(name: String, text: String) = writer.execute {
        val file = AtomicFile(File(folder, name))
        val stream = runCatching { file.startWrite() }.getOrNull() ?: return@execute
        try {
            stream.write(text.toByteArray())
            file.finishWrite(stream)
        } catch (_: Exception) {
            file.failWrite(stream)
        }
    }

    fun serversIn(list: JSONArray): List<Server> {
        val seen = HashMap<String, Int>()
        return (0 until list.length()).map { Server(list.getJSONObject(it)) }.onEach {
            val count = (seen[it.key] ?: 0) + 1
            seen[it.key] = count
            if (count > 1) it.key += "#$count"
        }
    }

    private fun fill(state: JSONObject) {
        subscriptions.clear()
        for (item in state.objects("subscriptions")) {
            subscriptions += Subscription(item.getInt("id")).apply {
                name = item.optString("name")
                isNamed = item.optBoolean("named")
                url = item.optString("url")
                hwid = item.optBoolean("hwid", true)
                auto = item.optBoolean("auto", true)
                up = item.optLong("up")
                down = item.optLong("down")
                total = item.optLong("total")
                expires = item.optLong("expires")
                interval = item.optInt("interval")
                site = item.optString("site")
                support = item.optString("support")
                announce = item.optString("announce")
                updated = item.optLong("updated")
                readBy = item.optString("readBy")
                routing = item.optJSONObject("routing")
                favourites += item.strings("favourites")
                isFolded = item.optBoolean("folded")
            }
        }
        current = state.optInt("current")
        selected = state.optString("selected").ifEmpty { null }
        selectedFrom = state.optInt("selectedFrom")
        ms.clear()
        state.optJSONObject("ms")?.let { all -> all.keys().forEach { ms[it] = all.getInt(it) } }
        speeds.clear()
        state.optJSONObject("speeds")?.let { all -> all.keys().forEach { speeds[it] = Speed(all.getJSONArray(it).getDouble(0), all.getJSONArray(it).getDouble(1)) } }
        for ((name, lists) in listOf("direct" to direct, "proxy" to proxy)) {
            val saved = state.optJSONObject(name)
            for ((kind, list) in listOf("apps" to lists.apps, "sites" to lists.sites)) {
                list.clear()
                saved?.objects(kind)?.forEach { list += Entry(it.getString("value"), it.optBoolean("on", true)) }
            }
        }
        onlySelected = if (state.has("onlySelected")) state.getBoolean("onlySelected") else null
        theme = state.optString("theme", "system")
        sort = state.optString("sort", "none")
        blockAds = state.optBoolean("blockAds")
        ipv6 = state.optBoolean("ipv6")
        lan = state.optBoolean("lan", true)
        dns = state.optString("dns")
        performance = Performance.of(state.optJSONObject("performance"))
        onBoot = state.optBoolean("onBoot")
        onOpen = state.optBoolean("onOpen")
        autoUpdate = state.optBoolean("autoUpdate", true)
        wanted = state.optBoolean("wanted")
        wantedBoot = state.optLong("wantedBoot")
        checkedUpdates = state.optLong("checkedUpdates")
        laterUpdates = state.optLong("laterUpdates")
    }

    private fun state() = JSONObject().apply {
        put("subscriptions", JSONArray(subscriptions.map {
            JSONObject().put("id", it.id).put("name", it.name).put("named", it.isNamed).put("url", it.url).put("hwid", it.hwid).put("auto", it.auto)
                .put("up", it.up).put("down", it.down).put("total", it.total).put("expires", it.expires).put("interval", it.interval)
                .put("site", it.site).put("support", it.support).put("announce", it.announce).put("updated", it.updated).put("readBy", it.readBy)
                .put("routing", it.routing).put("favourites", JSONArray(it.favourites)).put("folded", it.isFolded)
        }))
        put("current", current).put("selected", selected.orEmpty()).put("selectedFrom", selectedFrom)
        put("ms", JSONObject(ms as Map<*, *>))
        put("speeds", JSONObject().also { all -> speeds.forEach { (key, speed) -> all.put(key, JSONArray(listOf(speed.down, speed.up))) } })
        for ((name, lists) in listOf("direct" to direct, "proxy" to proxy)) put(name, JSONObject().put("apps", saved(lists.apps)).put("sites", saved(lists.sites)))
        onlySelected?.let { put("onlySelected", it) }
        put("theme", theme).put("sort", sort).put("blockAds", blockAds).put("ipv6", ipv6).put("lan", lan).put("dns", dns)
        put("performance", performance.json())
        put("onBoot", onBoot).put("onOpen", onOpen).put("autoUpdate", autoUpdate).put("wanted", wanted).put("wantedBoot", wantedBoot)
        put("checkedUpdates", checkedUpdates).put("laterUpdates", laterUpdates)
    }

    private fun saved(list: List<Entry>) = JSONArray(list.map { JSONObject().put("value", it.value).put("on", it.on) })

    fun save() = write("state.json", state().toString())

    fun saveServers(item: Subscription) =
        write("servers-${item.id}.json", JSONObject().put("servers", JSONArray(item.servers.map { it.json })).toString())

    // ---- subscriptions

    fun subscription(id: Int = current) = subscriptions.firstOrNull { it.id == id }

    /** The subscription on the screen: the chosen one, or the first. */
    fun shown() = subscription() ?: subscriptions.firstOrNull()

    fun selectedServer() = subscription(selectedFrom)?.server(selected)

    fun newSubscription() = Subscription((subscriptions.maxOfOrNull { it.id } ?: 0) + 1).also { subscriptions += it }

    /** The place of servers that came as links, not by a subscription. */
    fun byHand() = subscriptions.firstOrNull { it.url.isEmpty() } ?: newSubscription().apply {
        name = "Мои серверы"
        isNamed = true
    }

    fun select(from: Subscription, server: Server) {
        selected = server.key
        selectedFrom = from.id
        save()
    }

    fun remove(item: Subscription) {
        subscriptions -= item
        if (selectedFrom == item.id) selected = null
        if (current == item.id) current = subscriptions.firstOrNull()?.id ?: 0
        val file = File(folder, "servers-${item.id}.json")
        writer.execute { file.delete() }
        save()
    }

    /** New servers of the subscription. What the user has chosen moves to the server at the same address, or of the same name. */
    fun replaceServers(item: Subscription, servers: List<Server>) {
        val old = item.servers
        fun next(key: String): String? {
            if (servers.any { it.key == key }) return key
            val before = old.firstOrNull { it.key == key } ?: return null
            return (servers.filter { it.isAt(before) }.singleOrNull() ?: servers.filter { it.name == before.name }.singleOrNull())?.key
        }
        val favourites = item.favourites.mapNotNull(::next)
        if (selectedFrom == item.id) selected = selected?.let { next(it) }
        for (server in old) if (servers.none { it.key == server.key }) {
            val measured = ms.remove(server.key)
            val speed = speeds.remove(server.key)
            next(server.key)?.let { key ->
                measured?.let { ms.putIfMissing(key, it) }
                speed?.let { speeds.putIfMissing(key, it) }
            }
        }
        item.favourites.clear()
        item.favourites += favourites
        item.servers = servers
        saveServers(item)
        save()
    }

    // ---- what goes where

    /** Whether only what is chosen goes through the VPN. */
    fun isOnlySelected(from: Subscription? = shown()) = onlySelected ?: (from?.routing?.optBoolean("onlySelected") == true)

    /** All that the engine has to know to connect. */
    fun request(from: Subscription, server: Server): String = JSONObject().apply {
        put("server", server.json)
        put("onlySelected", isOnlySelected(from))
        put("direct", working(direct))
        put("proxy", working(proxy))
        put("routing", from.routing)
        put("ownPackage", BuildConfig.APPLICATION_ID)
        put("blockAds", blockAds).put("ipv6", ipv6).put("lan", lan).put("dns", dns)
        put("mozilla", Core.mozilla)
        performance.addTo(this)
    }.toString()

    private fun working(lists: Lists) = JSONObject()
        .put("apps", JSONArray(lists.apps.filter { it.on }.map { it.value }))
        .put("sites", JSONArray(lists.sites.filter { it.on }.map { it.value }))

    // ---- backup

    fun backup(): String = state().apply {
        put("feno", 1)
        put("servers", JSONObject().also { all -> subscriptions.forEach { item -> all.put("${item.id}", JSONArray(item.servers.map { it.json })) } })
    }.toString()

    /** Throws when the text is not a copy; then nothing has changed. */
    fun restore(text: String) {
        val copy = JSONObject(text)
        require(copy.optInt("feno") == 1)
        val servers = copy.getJSONObject("servers")
        val before = state()
        try {
            fill(copy)
            for (item in subscriptions) item.servers = serversIn(servers.optJSONArray("${item.id}") ?: JSONArray())
        } catch (error: Exception) {
            fill(before)
            for (item in subscriptions) read("servers-${item.id}.json")?.let { item.servers = serversIn(it.getJSONArray("servers")) }
            throw error
        }
        wanted = false
        subscriptions.forEach(::saveServers)
        save()
    }
}

fun <K, V> HashMap<K, V>.putIfMissing(key: K, value: V) {
    if (!containsKey(key)) put(key, value)
}

fun JSONObject.objects(name: String): List<JSONObject> = optJSONArray(name)?.objects() ?: emptyList()
fun JSONArray.objects(): List<JSONObject> = (0 until length()).mapNotNull { optJSONObject(it) }
fun JSONObject.strings(name: String): List<String> = optJSONArray(name)?.let { list -> (0 until list.length()).map { list.getString(it) } } ?: emptyList()
