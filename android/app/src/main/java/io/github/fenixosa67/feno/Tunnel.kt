// FenOsa · 2026-12-24 · GPL-3.0
package io.github.fenixosa67.feno

import android.annotation.SuppressLint
import android.app.Notification
import android.app.NotificationChannel
import android.app.NotificationManager
import android.app.PendingIntent
import android.app.Service
import android.content.Context
import android.content.Intent
import android.content.pm.PackageManager
import android.content.pm.ServiceInfo
import android.graphics.drawable.Icon
import android.net.Network
import android.net.VpnService
import android.os.Build
import android.os.IBinder
import android.os.ParcelFileDescriptor
import android.os.SystemClock
import org.json.JSONObject
import java.util.concurrent.Executors
import kotlin.math.abs

enum class Phase { Off, Starting, Checking, On, Silent, Stopping, Failed }

/** The connection as the screens see it. Only the main thread touches it. */
object Link {
    val news = News()
    var phase = Phase.Off
        private set
    var problem = ""
        private set
    var server: Server? = null
        private set
    var from = 0
    var ms = 0
    var since = 0L

    val isUp get() = phase == Phase.On || phase == Phase.Silent || phase == Phase.Checking
    val isBusy get() = phase == Phase.Starting || phase == Phase.Stopping
    val isOff get() = phase == Phase.Off || phase == Phase.Failed

    fun set(phase: Phase, problem: String = "", server: Server? = this.server) {
        this.phase = phase
        this.problem = problem
        this.server = if (phase == Phase.Off) null else server
        news.tell()
        if (Build.VERSION.SDK_INT >= 24) Tile.refresh() // before Android 7 the class cannot even be loaded
    }
}

/**
 * Brings the tunnel back when Android has ended the process. Android should start [Tunnel] again itself, but it is bound to that service,
 * notices first that the tunnel is gone, and then forgets the service. This one it does start again, and with it the process: see [App].
 */
class Keeper : Service() {
    override fun onBind(intent: Intent?): IBinder? = null
    override fun onStartCommand(intent: Intent?, flags: Int, startId: Int) = START_STICKY
}

/** The service that keeps the tunnel. The engine works in it, on a thread of its own. */
@SuppressLint("VpnServicePolicy")
class Tunnel : VpnService() {
    private var round = 0 // of the start under way; an older one has nothing more to say
    private var spare: ParcelFileDescriptor? = null

    override fun onCreate() {
        super.onCreate()
        running = this
    }

    override fun onStartCommand(intent: Intent?, flags: Int, startId: Int): Int {
        show()
        when (intent?.action) {
            STOP -> disconnect()
            APPLY -> if (Link.isOff) finish() else connect()
            else -> connect() // from the app, from the system ("always-on VPN"), or after the system has ended the process
        }
        return START_STICKY
    }

    // ---- start and stop

    private fun connect() {
        val from = Store.subscription(Store.selectedFrom)
        val server = Store.selectedServer()
        if (from == null || server == null) return fail("Сначала выберите сервер в списке.")
        if (runCatching { prepare(this) }.getOrNull() != null) return fail("Откройте Feno и разрешите подключение VPN.")
        Store.wanted = true
        Store.wantedBoot = boot()
        Store.save()
        runCatching { startService(Intent(this, Keeper::class.java)) }
        val request = Store.request(from, server)
        val mine = ++round
        val again = Link.isUp && Link.server?.key == server.key
        if (!again) {
            Link.since = 0
            Link.ms = 0
        }
        Link.from = from.id
        Link.set(Phase.Starting, server = server)
        show()
        work.execute {
            if (mine != round) return@execute
            val error = runCatching { Core.engine.start(request) }.exceptionOrNull()
            Core.main.post {
                if (mine != round) return@post
                if (error != null) return@post fail(readable(error))
                if (Link.since == 0L) Link.since = SystemClock.elapsedRealtime()
                Link.set(Phase.Checking)
                show()
                check(mine, 0)
            }
        }
    }

    /** Asks a small site through the server: a tunnel alone does not mean that the server works. */
    private fun check(mine: Int, attempt: Int): Unit = Core.background({ Core.engine.ping(Core.TEST_ADDRESS, 6000) }) { result ->
        if (mine != round || !Link.isUp) return@background
        val ms = result.getOrDefault(0)
        if (ms > 0) {
            Link.ms = ms
            // Keep the connection probe separate from the measurements used for sorting.
            Link.set(Phase.On)
            show()
            Updates.watch()
            return@background
        }
        if (attempt == 1) {
            Link.set(Phase.Silent)
            show()
        }
        if (attempt < 30) Core.main.postDelayed({ if (mine == round && Link.isUp) check(mine, attempt + 1) }, if (attempt < 2) 500L else 10_000L)
    }

    private fun readable(error: Throwable): String {
        val text = error.message.orEmpty()
        val ours = text.indexOfFirst { it in 'А'..'я' } // what the app has said comes back behind the words of the engine
        return when {
            ours > 0 && ": " in text.take(ours) -> text.substring(ours)
            "permission" in text -> "Android не дал открыть VPN. Возможно, включён другой VPN как «Постоянная VPN»."
            text.isEmpty() -> "Не удалось запустить соединение."
            else -> text.replaceFirstChar { it.uppercase() }
        }
    }

    private fun fail(problem: String) {
        round++
        work.execute { closeAll() }
        Link.set(Phase.Failed, problem)
        finish()
    }

    private fun disconnect() {
        round++
        Store.wanted = false
        Store.save()
        if (Link.phase != Phase.Off) Link.set(Phase.Stopping)
        val mine = round
        Core.io.execute { Core.engine.cancel() }
        work.execute {
            closeAll()
            Core.main.post {
                if (mine != round) return@post
                Link.set(Phase.Off)
                finish()
            }
        }
    }

    private fun closeAll() {
        runCatching { Core.engine.stop() }
        runCatching { spare?.close() }
        spare = null
    }

    @Suppress("DEPRECATION")
    private fun finish() {
        stopService(Intent(this, Keeper::class.java))
        if (Build.VERSION.SDK_INT >= 24) stopForeground(STOP_FOREGROUND_REMOVE) else stopForeground(true)
        stopSelf()
    }

    /** The user has switched to another VPN, or taken the permission away. */
    override fun onRevoke() {
        Core.main.post { disconnect() }
    }

    override fun onDestroy() {
        if (running === this) running = null
        round++
        val wasUp = Link.isUp || Link.phase == Phase.Starting
        work.execute { closeAll() }
        if (wasUp) Link.set(Phase.Off)
        super.onDestroy()
    }

    // ---- for the engine

    /** Opens the tunnel the way that the engine wants it and gives its file away. */
    fun open(options: JSONObject): Int {
        val builder = Builder().setSession("Feno").setMtu(options.getInt("mtu")).setConfigureIntent(window(this))
        for (address in options.strings("addresses")) builder.addAddress(address.substringBefore('/'), address.substringAfter('/').toInt())
        for (route in options.strings("routes")) builder.addRoute(route.substringBefore('/'), route.substringAfter('/').toInt())
        for (server in options.strings("dns")) builder.addDnsServer(server)
        // An app that is no longer on the phone cannot be named here.
        val included = options.strings("include")
        val found = included.count { runCatching { builder.addAllowedApplication(it) }.isSuccess }
        if (included.isNotEmpty() && found == 0) throw Exception("Приложений из списка «Через VPN» нет на этом телефоне.")
        for (app in options.strings("exclude")) try {
            builder.addDisallowedApplication(app)
        } catch (_: PackageManager.NameNotFoundException) {
        }
        if (Build.VERSION.SDK_INT >= 29) builder.setMetered(false)
        // With the permission there it is a mistake of old phones: after a new installation Android 5 still thinks of the app that is gone.
        val tunnel = builder.establish() ?: throw Exception(
            if (runCatching { prepare(this) }.getOrNull() == null) "Android не дал открыть VPN. Перезагрузите телефон и попробуйте снова."
            else "Откройте Feno и разрешите подключение VPN.",
        )
        // While the engine starts anew with other lists, this copy keeps the old tunnel: nothing leaves past it in between.
        val old = spare
        spare = runCatching { tunnel.dup() }.getOrNull()
        runCatching { old?.close() }
        return tunnel.detachFd()
    }

    /** Lets Android count the traffic for the right network. */
    fun uses(network: Network?) {
        if (Build.VERSION.SDK_INT >= 22) runCatching { setUnderlyingNetworks(network?.let { arrayOf(it) }) }
    }

    // ---- notification

    private fun show() {
        val manager = getSystemService(NOTIFICATION_SERVICE) as NotificationManager
        val builder = if (Build.VERSION.SDK_INT >= 26) {
            manager.createNotificationChannel(NotificationChannel(CHANNEL, "Подключение", NotificationManager.IMPORTANCE_LOW).apply { setShowBadge(false) })
            Notification.Builder(this, CHANNEL)
        } else {
            @Suppress("DEPRECATION") Notification.Builder(this).setPriority(Notification.PRIORITY_LOW)
        }
        val text = when (Link.phase) {
            Phase.Starting, Phase.Off -> "Подключаемся…"
            Phase.Checking -> "Проверяем ответ…"
            Phase.On -> if (Store.isOnlySelected()) "Подключено · только выбранные" else "Подключено"
            Phase.Silent -> "Сервер не отвечает"
            Phase.Stopping -> "Отключаемся…"
            Phase.Failed -> Link.problem
        }
        val stop = PendingIntent.getService(this, 1, Intent(this, Tunnel::class.java).setAction(STOP), PendingIntent.FLAG_UPDATE_CURRENT or IMMUTABLE)
        builder.setSmallIcon(R.drawable.ic_feno).setContentTitle(Link.server?.name ?: "Feno").setContentText(text).setContentIntent(window(this))
            .setOngoing(true).setShowWhen(false).setColor(0xff5146df.toInt()).setVisibility(Notification.VISIBILITY_PUBLIC)
            .setCategory(Notification.CATEGORY_SERVICE)
        val action = if (Build.VERSION.SDK_INT >= 23) {
            Notification.Action.Builder(Icon.createWithResource(this, R.drawable.ic_feno), "Отключить", stop)
        } else {
            @Suppress("DEPRECATION") Notification.Action.Builder(R.drawable.ic_feno, "Отключить", stop)
        }
        builder.addAction(action.build())
        if (Build.VERSION.SDK_INT >= 31) builder.setForegroundServiceBehavior(Notification.FOREGROUND_SERVICE_IMMEDIATE)
        if (Build.VERSION.SDK_INT >= 34) startForeground(1, builder.build(), ServiceInfo.FOREGROUND_SERVICE_TYPE_SPECIAL_USE) else startForeground(1, builder.build())
    }

    companion object {
        private const val STOP = "io.github.fenixosa67.feno.STOP"
        private const val APPLY = "io.github.fenixosa67.feno.APPLY"
        private const val CHANNEL = "connection"

        /** One thread for every service that Android makes: a start waits until the stop before it is done. */
        private val work = Executors.newSingleThreadExecutor()
        private val IMMUTABLE = if (Build.VERSION.SDK_INT >= 23) PendingIntent.FLAG_IMMUTABLE else 0

        @Volatile
        var running: Tunnel? = null
            private set

        fun window(context: Context): PendingIntent = PendingIntent.getActivity(
            context, 0, Intent(context, MainActivity::class.java).addFlags(Intent.FLAG_ACTIVITY_NEW_TASK), PendingIntent.FLAG_UPDATE_CURRENT or IMMUTABLE,
        )

        private fun send(context: Context, action: String?): Boolean = runCatching {
            val intent = Intent(context, Tunnel::class.java).setAction(action)
            if (Build.VERSION.SDK_INT >= 26) context.startForegroundService(intent) else context.startService(intent)
        }.isSuccess

        /** The permission of VPN has to be there already: only a screen can ask for it. */
        fun start(context: Context) = send(context, null)

        private fun boot() = System.currentTimeMillis() - SystemClock.elapsedRealtime()

        /**
         * Goes on after Android has ended the process: see [Keeper]. After a restart of the phone the setting decides, not this.
         */
        fun revive(context: Context) {
            if (!Store.wanted || running != null || Link.phase != Phase.Off || abs(boot() - Store.wantedBoot) > 60_000) return
            if (Store.selectedServer() != null && runCatching { prepare(context) }.getOrDefault(Intent()) == null) start(context)
        }

        fun stop(context: Context) {
            if (running != null) send(context, STOP)
        }

        private val later = Runnable { if (running != null && (Link.isUp || Link.phase == Phase.Starting)) send(Core.app, APPLY) }

        /** Lists or settings have changed: a connection takes them over at once. Several changes in a row count as one. */
        fun apply() {
            Core.main.removeCallbacks(later)
            Core.main.postDelayed(later, 700)
        }
    }
}
