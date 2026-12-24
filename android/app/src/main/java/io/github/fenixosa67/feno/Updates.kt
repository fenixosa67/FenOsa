// FenOsa · 2026-12-24 · GPL-3.0
package io.github.fenixosa67.feno

import android.annotation.SuppressLint
import android.app.Notification
import android.app.NotificationChannel
import android.app.NotificationManager
import android.app.PendingIntent
import android.content.BroadcastReceiver
import android.content.Context
import android.content.Intent
import android.content.pm.PackageInstaller
import android.os.Build
import android.widget.TextView
import io.github.fenixosa67.feno.core.mobile.ProgressListener
import org.json.JSONObject
import java.io.File

/**
 * Offers a new version from GitHub: when the user opens Feno, and every six hours while it stays open. With the VPN on and Feno out of sight
 * a notification does it. Android itself asks before it installs, and takes only a package with the same key; the data stay.
 */
@SuppressLint("StaticFieldLeak") // the screen is forgotten as soon as it is out of sight
object Updates {
    const val PLACE = "fenixosa67/FenOsa"
    private const val PAUSE = 6 * 3600_000L // between two looks, and after "Позже"
    private const val NOTE = 2
    private var isBusy = false
    private var isAsked = false // the user waits for the answer
    private var screen: MainActivity? = null // the one in sight
    private var offered: Pair<Sheet, Found>? = null // on the screen now
    private var waiting: Found? = null // found, but nobody was there to see it
    private var failed = 0L

    private class Found(val version: String, val address: String, val sha: String)

    /** The package for the processor of this phone; the one with all processors is much larger. */
    private fun fileName(): String {
        val kinds = listOf("arm64-v8a", "armeabi-v7a", "x86_64", "x86")
        val mine = Build.SUPPORTED_ABIS.firstOrNull { it in kinds }
        return if (mine == null) "Feno-android.apk" else "Feno-android-$mine.apk"
    }

    private fun isNewer(version: String): Boolean {
        fun parts(text: String): List<Int>? = text.split('.').map(String::toIntOrNull).takeIf { null !in it }?.filterNotNull()
        val theirs = parts(version) ?: return false
        val mine = parts(BuildConfig.VERSION_NAME) ?: return false
        for (i in 0 until maxOf(theirs.size, mine.size)) {
            val difference = theirs.getOrElse(i) { 0 } - mine.getOrElse(i) { 0 }
            if (difference != 0) return difference > 0
        }
        return false
    }

    private fun find(): Found? {
        val release = JSONObject(Core.engine.get(BuildConfig.RELEASES, Core.mozilla))
        val version = release.getString("tag_name").removePrefix("v")
        if (!isNewer(version)) return null
        val files = release.objects("assets").associate { it.getString("name") to it.getString("browser_download_url") }
        val name = listOf(fileName(), "Feno-android.apk").firstOrNull { it in files } ?: return null // a release for computers only
        val sums = Core.engine.get(files.getValue("SHA256SUMS"), Core.mozilla)
        val sha = sums.lines().map { it.trim().split(Regex("\\s+\\*?")) }.firstOrNull { it.size == 2 && it[1] == name }?.get(0) ?: return null
        return Found(version, files.getValue(name), sha)
    }

    private fun since(moment: Long): Long {
        val passed = System.currentTimeMillis() - moment
        return if (passed < 0) Long.MAX_VALUE else passed // the clock has been set back
    }

    /** The user has opened Feno or come back to it. Those who go in and out do not ask GitHub each time. */
    fun entered(main: MainActivity) {
        screen = main
        notes.cancel(NOTE)
        val found = waiting
        if (found != null) offer(main, found) else if (since(Store.checkedUpdates) > 5 * 60_000L) look(asked = false)
        watch()
    }

    fun left(main: MainActivity) {
        if (screen === main) screen = null
    }

    /** The screen is gone for good, for instance to come back with other colours. */
    fun closed(main: MainActivity) {
        val (sheet, found) = offered?.takeIf { it.first.activity === main } ?: return
        offered = null
        waiting = found
        sheet.setOnDismissListener(null)
        runCatching { sheet.dismiss() }
    }

    /** Looks at the clock while Feno is in sight or the VPN is on. */
    fun watch() {
        failed = 0L
        Core.main.removeCallbacks(tick)
        Core.main.postDelayed(tick, 60_000L)
    }

    private val tick = object : Runnable {
        override fun run() {
            if (screen == null && !Link.isUp) return
            if (since(Store.checkedUpdates) >= PAUSE && since(failed) >= 15 * 60_000L) look(asked = false)
            Core.main.postDelayed(this, 60_000L)
        }
    }

    /** Without being [asked] it does not speak of problems, and leaves the user alone for a while after "Позже". */
    fun look(asked: Boolean) {
        if (offered != null || !asked && since(Store.laterUpdates) < PAUSE) return
        if (asked) {
            isAsked = true
            screen?.say("Проверяем…")
        }
        if (isBusy) return
        isBusy = true
        Core.background(::find) { result ->
            isBusy = false
            val isAnswer = isAsked
            isAsked = false
            val main = screen
            if (result.isFailure) {
                failed = System.currentTimeMillis()
                if (isAnswer) main?.say("Не удалось проверить обновления. Проверьте интернет.")
                return@background
            }
            Store.checkedUpdates = System.currentTimeMillis()
            Store.save()
            val found = result.getOrNull()
            waiting = found
            when {
                found == null -> if (isAnswer) main?.say("У вас последняя версия.")
                main != null -> offer(main, found)
                Link.isUp -> note("Доступна Feno ${found.version}", "Нажмите, чтобы обновить. Подписки и настройки сохранятся.")
            }
        }
    }

    private fun offer(main: MainActivity, found: Found) {
        if (offered != null || main.isFinishing) return
        waiting = null
        val sheet = Sheet(main, "Доступна Feno ${found.version}")
        offered = sheet to found
        sheet.say("Загрузить обновление с GitHub? Подписки и настройки сохранятся, соединение на время прервётся.")
        sheet.answers("Обновить", "Позже") {
            sheet.dismiss()
            load(main, found)
        }
        sheet.setOnDismissListener {
            offered = null
            later(System.currentTimeMillis())
        }
        sheet.show()
    }

    private fun later(moment: Long) {
        Store.laterUpdates = moment
        Store.save()
    }

    private val notes get() = Core.app.getSystemService(Context.NOTIFICATION_SERVICE) as NotificationManager

    private fun note(title: String, text: String) {
        val builder = if (Build.VERSION.SDK_INT >= 26) {
            notes.createNotificationChannel(NotificationChannel("updates", "Обновления", NotificationManager.IMPORTANCE_DEFAULT))
            Notification.Builder(Core.app, "updates")
        } else {
            @Suppress("DEPRECATION") Notification.Builder(Core.app)
        }
        builder.setSmallIcon(R.drawable.ic_feno).setColor(0xff5146df.toInt()).setContentTitle(title).setContentText(text)
            .setStyle(Notification.BigTextStyle().bigText(text)).setContentIntent(Tunnel.window(Core.app)).setAutoCancel(true)
        runCatching { notes.notify(NOTE, builder.build()) }
    }

    /** Android closes an app to update it, and does not open it again. */
    fun installed() = note("Feno обновлена до ${BuildConfig.VERSION_NAME}", "Подписки и настройки на месте. Нажмите, чтобы открыть.")

    private fun load(main: MainActivity, found: Found) {
        var isStopped = false
        val sheet = Sheet(main, "Загрузка Feno ${found.version}…")
        val status: TextView = sheet.say("0 МБ")
        sheet.finish(Kit(main).button("Отмена") { sheet.dismiss() }.at(top = 10))
        sheet.setOnDismissListener { isStopped = true }
        sheet.show()
        val file = File(main.cacheDir, "update.apk")
        var told = 0L
        val listener = ProgressListener { done, all ->
            val now = System.currentTimeMillis()
            if (now - told > 200) {
                told = now
                Core.main.post { status.text = String.format(russian, "%.0f из %.0f МБ", done / 1e6, all / 1e6) }
            }
            !isStopped
        }
        Core.background({
            Core.engine.download(found.address, file.path, found.sha, Core.mozilla, listener)
            install(main, file)
        }) { result ->
            val wasStopped = isStopped
            runCatching { sheet.dismiss() } // its screen may be gone
            if (result.isFailure && !wasStopped) {
                later(0L) // the user wanted it, so offer it again
                if (!main.isFinishing) Sheet.tell(main, "Не удалось обновить Feno", "Проверьте интернет и свободное место. Текущая версия сохранена.")
            }
        }
    }

    private fun install(context: Context, file: File) {
        val installer = context.packageManager.packageInstaller
        val settings = PackageInstaller.SessionParams(PackageInstaller.SessionParams.MODE_FULL_INSTALL).apply { setAppPackageName(context.packageName) }
        val id = installer.createSession(settings)
        installer.openSession(id).use { session ->
            session.openWrite("feno", 0, file.length()).use { out ->
                file.inputStream().use { it.copyTo(out) }
                session.fsync(out)
            }
            val answer = Intent(context, InstallResult::class.java)
            val flags = PendingIntent.FLAG_UPDATE_CURRENT or if (Build.VERSION.SDK_INT >= 31) PendingIntent.FLAG_MUTABLE else 0
            session.commit(PendingIntent.getBroadcast(context, id, answer, flags).intentSender)
        }
        file.delete()
    }
}

/** Android answers here: first that it wants to ask the user, then how it went. */
class InstallResult : BroadcastReceiver() {
    override fun onReceive(context: Context, intent: Intent) {
        when (intent.getIntExtra(PackageInstaller.EXTRA_STATUS, PackageInstaller.STATUS_FAILURE)) {
            PackageInstaller.STATUS_PENDING_USER_ACTION -> {
                @Suppress("DEPRECATION")
                val question = intent.getParcelableExtra<Intent>(Intent.EXTRA_INTENT) ?: return
                runCatching { context.startActivity(question.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK)) }
            }
            PackageInstaller.STATUS_SUCCESS, PackageInstaller.STATUS_FAILURE_ABORTED -> {}
            else -> android.widget.Toast.makeText(context, "Android не установил обновление. Скачайте новую версию с GitHub вручную.", android.widget.Toast.LENGTH_LONG).show()
        }
    }
}
