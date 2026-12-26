// FenOsa · 2026-12-24 · GPL-3.0
package io.github.fenixosa67.feno

import android.app.job.JobInfo
import android.app.job.JobParameters
import android.app.job.JobScheduler
import android.app.job.JobService
import android.content.ComponentName
import android.content.Context
import io.github.fenixosa67.feno.core.mobile.Mobile
import io.github.fenixosa67.feno.core.mobile.ServerTest
import io.github.fenixosa67.feno.core.mobile.TestListener
import org.json.JSONArray
import org.json.JSONObject

/** Loads subscriptions. */
object Refresh {
    val news = News()
    private val busy = HashSet<Int>()

    fun isBusy(item: Subscription) = item.id in busy

    /** [done] hears what is wrong, or nothing. */
    fun load(item: Subscription, done: (String?) -> Unit = {}) {
        if (item.url.isEmpty() || !busy.add(item.id)) return done(null)
        news.tell()
        val address = item.url
        val headers = Core.headers(item.hwid && address.startsWith("https://", true))
        Core.background({ JSONObject(Core.engine.fetchSubscription(address, headers, Core.mozilla)) }) { result ->
            busy -= item.id
            val answer = result.getOrNull()
            val problem = answer?.optString("error") ?: "Не удалось загрузить подписку. Проверьте сеть и ссылку."
            if (answer != null && item in Store.subscriptions) {
                if (problem.isEmpty()) take(item, answer)
            }
            news.tell()
            done(problem.ifEmpty { null })
        }
    }

    private fun take(item: Subscription, answer: JSONObject) {
        val title = answer.optString("title")
        if (!item.isNamed && title.isNotEmpty()) item.name = title
        item.up = answer.optLong("up")
        item.down = answer.optLong("down")
        item.total = answer.optLong("total")
        item.expires = answer.optLong("expires")
        item.interval = answer.optInt("interval")
        item.site = answer.optString("site")
        item.support = answer.optString("support")
        item.announce = answer.optString("announce")
        item.updated = System.currentTimeMillis()
        item.readBy = BuildConfig.VERSION_NAME
        val rules = answer.optJSONObject("routing")
        val isChanged = rules?.toString() != item.routing?.toString()
        item.routing = rules
        Store.replaceServers(item, Store.serversIn(answer.optJSONArray("servers") ?: JSONArray()))
        // The connection takes over new rules of the provider as it does the lists of the user.
        if (isChanged && Link.from == item.id) Tunnel.apply()
    }

    fun isDue(item: Subscription) = item.url.isNotEmpty() && item.auto && Store.autoUpdate &&
        (item.readBy != BuildConfig.VERSION_NAME || System.currentTimeMillis() - item.updated > (if (item.interval in 1..720) item.interval else 12) * 3600_000L)

    /** Adds what the user has pasted: an address of a subscription, or servers. [done] hears the subscription or the problem. */
    fun add(text: String, name: String, hwid: Boolean, done: (Subscription?, String?) -> Unit) {
        val address = subscriptionIn(text)
        if (address == null) {
            Core.background({ JSONObject(Mobile.readDocument(text.toByteArray())) }) { result ->
                val answer = result.getOrNull()
                val servers = Store.serversIn(answer?.optJSONArray("servers") ?: JSONArray())
                if (servers.isEmpty()) {
                    val problem = answer?.optString("problem").orEmpty()
                    return@background done(null, if (problem.isEmpty()) "Это не похоже на ссылку подписки или ключ сервера. Скопируйте её целиком." else "Не получилось прочитать: $problem")
                }
                val item = Store.byHand()
                val all = item.servers + servers.filter { new -> item.servers.none { it.key == new.key } }
                if (all.size == item.servers.size) return@background done(item, "Эти серверы уже есть в списке.")
                Store.replaceServers(item, all)
                Store.current = item.id
                Store.save()
                done(item, null)
            }
            return
        }
        val known = Store.subscriptions.firstOrNull { it.url == address }
        val item = known ?: Store.newSubscription().apply {
            url = address
            this.hwid = hwid
            this.name = name.ifEmpty { hostOf(address) }
            isNamed = name.isNotEmpty()
        }
        load(item) { problem ->
            // A subscription that has never worked is not worth keeping.
            if (problem != null && known == null) Store.remove(item) else {
                Store.current = item.id
                Store.save()
            }
            RefreshJob.plan(Core.app)
            done(if (problem == null) item else null, problem)
        }
    }

    private fun hostOf(address: String) = address.substringAfter("://").substringBefore('/').substringBefore(':')

    /** The address of the subscription in a text, also inside a link of our own: fenosa://addsub/…. */
    fun subscriptionIn(text: String): String? {
        var link = text.trim()
        if ('\n' in link) return null
        if (link.startsWith("fenosa://addsub/", true)) {
            link = link.substring("fenosa://addsub/".length)
            if (!link.startsWith("http", true)) link = runCatching {
                String(android.util.Base64.decode(link.substringBefore('?').replace('-', '+').replace('_', '/'), android.util.Base64.DEFAULT)).trim()
            }.getOrDefault("")
        }
        val isWeb = link.startsWith("https://", true) || link.startsWith("http://", true)
        return link.takeIf { isWeb && ' ' !in it && it.substringAfter("://").isNotEmpty() }
    }
}

/** Updates the subscriptions in the background, when Android finds it convenient. */
class RefreshJob : JobService() {
    override fun onStartJob(parameters: JobParameters): Boolean {
        val due = Store.subscriptions.filter(Refresh::isDue)
        if (due.isEmpty()) return false
        var left = due.size
        for (item in due) Refresh.load(item) { if (--left == 0) jobFinished(parameters, false) }
        return true
    }

    override fun onStopJob(parameters: JobParameters) = true

    companion object {
        fun plan(context: Context) {
            val scheduler = context.getSystemService(Context.JOB_SCHEDULER_SERVICE) as JobScheduler
            if (!Store.autoUpdate || Store.subscriptions.none { it.url.isNotEmpty() && it.auto }) return scheduler.cancel(1)
            if (scheduler.allPendingJobs.any { it.id == 1 }) return
            runCatching {
                scheduler.schedule(
                    JobInfo.Builder(1, ComponentName(context, RefreshJob::class.java)).setPeriodic(3600_000L)
                        .setRequiredNetworkType(JobInfo.NETWORK_TYPE_ANY).build(),
                )
            }
        }
    }
}

/** Measures servers. One test runs at a time. */
object Measure {
    enum class Kind { Latency, Speed }

    val news = News()
    var kind: Kind? = null
        private set
    var done = 0
        private set
    var all = 0
        private set
    private val waiting = HashSet<String>()
    private var test: ServerTest? = null
    private var batch = emptyList<Server>()
    val currentSpeedServer get() = batch.getOrNull(done)

    fun speedSample(): Speed? {
        if (kind != Kind.Speed) return null
        val data = test?.speedSample()?.takeIf { it.isNotEmpty() } ?: return null
        val values = JSONArray(data)
        return Speed(values.getDouble(0), values.getDouble(1))
    }

    fun isWaiting(server: Server) = server.key in waiting

    fun cancel() {
        test?.cancel()
    }

    /** [finished] is called only when the test came to its end. */
    fun run(what: Kind, servers: List<Server>, finished: () -> Unit = {}) {
        if (kind != null || servers.isEmpty()) return
        val active = what == Kind.Speed && servers.size == 1 && Link.phase == Phase.On && Link.server === servers[0]
        val mine = (if (active) Core.engine.currentSpeedTest() else null) ?: ServerTest()
        test = mine
        batch = if (what == Kind.Speed) servers else emptyList()
        kind = what
        done = 0
        all = servers.size
        waiting += servers.map { it.key }
        news.tell()
        val list = JSONArray(servers.map { it.json }).toString()
        // Many latency results can arrive within a single frame. Store each one immediately,
        // but only sort and redraw the list once per interval.
        var pending = false
        val redraw = Runnable {
            pending = false
            news.tell()
        }
        val listener = object : TestListener {
            override fun measured(index: Int, ms: Int) = note(servers[index]) { Store.ms[it] = ms }
            override fun speed(index: Int, down: Double, up: Double) = note(servers[index]) { Store.speeds[it] = Speed(down, up) }
            private fun note(server: Server, keep: (String) -> Unit) {
                Core.main.post {
                    if (test !== mine) return@post
                    keep(server.key)
                    waiting -= server.key
                    done++
                    if (what == Kind.Speed) news.tell()
                    else if (!pending) {
                        pending = true
                        Core.main.postDelayed(redraw, 100)
                    }
                }
            }
        }
        Core.background({
            if (what == Kind.Latency) mine.latency(Phone, list, Core.TEST_ADDRESS, 5000, Core.mozilla, listener)
            else mine.speed(Phone, list, 5000, Core.mozilla, listener)
        }) { result ->
            Core.main.removeCallbacks(redraw)
            kind = null
            batch = emptyList()
            test = null
            waiting.clear()
            Store.save()
            news.tell()
            if (result.isSuccess) finished()
        }
    }
}
