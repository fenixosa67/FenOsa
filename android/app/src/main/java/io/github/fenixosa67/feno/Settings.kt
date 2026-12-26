// FenOsa · 2026-12-24 · GPL-3.0
package io.github.fenixosa67.feno

import android.annotation.SuppressLint
import android.content.Intent
import android.graphics.Color
import android.os.Build
import android.provider.Settings
import android.view.Gravity
import android.view.View
import android.view.ViewGroup
import android.widget.BaseAdapter
import android.widget.ImageView
import android.widget.LinearLayout
import android.widget.ListView
import android.widget.ScrollView
import org.json.JSONArray
import org.json.JSONObject
import java.text.SimpleDateFormat
import java.util.Date
import java.util.Locale

@SuppressLint("ViewConstructor")
class SettingsPage(activity: MainActivity) : Page(activity) {
    private val body = kit.column()
    override val view: View = ScrollView(activity).apply { addView(body) }

    init {
        body.setPadding(kit.dp(16), kit.dp(14), kit.dp(16), kit.dp(20))
        body.addView(kit.text("Настройки", 24, bold = true).at(start = 4))

        section(
            "Соединение",
            kit.setting(Glyph.Lock, "Блокировать интернет без VPN", "Если связь с сервером оборвётся, ничего не уйдёт в обход. Включается в настройках Android.") { blockWithoutVpn() },
            toggle(Glyph.Block, "Блокировать рекламу и трекеры", "Отсекает запросы к известным рекламным сетям и службам отслеживания.", Store.blockAds) { Store.blockAds = it },
            toggle(Glyph.Lan, "Домашняя сеть напрямую", "Принтер, телевизор и роутер остаются доступны, пока VPN включён.", Store.lan) { Store.lan = it },
            toggle(Glyph.Globe, "IPv6 через Feno", "Для сетей с адресами IPv6. Сервер должен поддерживать этот протокол.", Store.ipv6) { Store.ipv6 = it },
            kit.setting(Glyph.Drop, "Сервер DNS", "Узнаёт адреса сайтов через VPN. Менять нужно, только если провайдер так сказал.") { chooseDns() },
            kit.setting(Glyph.Gauge, "Производительность", "Память, простой, число соединений, анализ трафика и MTU.") { PerformanceSheet(activity).show() },
        )
        section(
            "Запуск",
            toggle(Glyph.Power, "Подключаться при включении телефона", "Feno сама подключится к выбранному серверу.", Store.onBoot, false) { Store.onBoot = it },
            toggle(Glyph.Refresh, "Подключаться при открытии", "При запуске Feno подключится к выбранному серверу.", Store.onOpen, false) { Store.onOpen = it },
            toggle(Glyph.Clock, "Обновлять подписки", "Так часто, как просит провайдер, а если он не сказал, каждые 12 часов.", Store.autoUpdate, false) {
                Store.autoUpdate = it
                RefreshJob.plan(activity)
            },
            kit.setting(Glyph.Bolt, "Работа в фоне", "Если телефон сам отключает VPN, разрешите Feno работать без ограничений.") { background() },
        )
        val themes = listOf("system", "light", "dark")
        val theme = Segments(kit, listOf(Glyph.Device to "Как в системе", null to "Светлая", null to "Тёмная"), themes.indexOf(Store.theme)) { index ->
            Store.theme = themes[index]
            Store.save()
            activity.rebuild()
        }
        section(
            "Интерфейс",
            toggle(Glyph.Bolt, "Плавные анимации", "Отключите, чтобы снизить нагрузку на телефон.", Store.animations, false) {
                Store.animations = it
            },
            theme.apply { background = null },
        )
        section(
            "Данные и помощь",
            kit.setting(Glyph.Pulse, "Куда идёт трафик", "Какие приложения и сайты сейчас идут через VPN, а какие напрямую.") { JournalSheet(activity).show() },
            kit.setting(Glyph.Folder, "Резервная копия", "Подписки, списки и настройки в одном файле.") { backup() },
            kit.setting(Glyph.Info, "Журнал", "Что записал движок, если что-то не подключается.") { log() },
            kit.setting(Glyph.ArrowDown, "Проверить обновления", "Установлена версия ${BuildConfig.VERSION_NAME}. Feno и сама ищет новую: при каждом входе и раз в 6 часов.") { Updates.look(asked = true) },
        )
        body.addView(
            kit.text("Feno ${BuildConfig.VERSION_NAME} — свободная программа под лицензией GPL-3.0.\nИсходный код и авторы: github.com/${Updates.PLACE}", 13, kit.colors.faint).apply {
                gravity = Gravity.CENTER
                setPadding(0, kit.dp(8), 0, kit.dp(8))
                setOnClickListener { activity.browse("https://github.com/${Updates.PLACE}") }
            }.at(top = 16),
        )
    }

    override fun refresh() {}

    private fun section(title: String, vararg lines: View) {
        body.addView(kit.text(title, 15, bold = true).at(top = 18, start = 4, bottom = 7))
        val card = kit.column().apply { background = kit.shape(kit.colors.surface, 16, kit.colors.stroke) }
        lines.forEachIndexed { index, line ->
            if (index > 0) card.addView(kit.divider())
            card.addView(line, LinearLayout.LayoutParams(MATCH, WRAP))
        }
        body.addView(card)
    }

    private fun toggle(glyph: Glyph, title: String, about: String, on: Boolean, isForTunnel: Boolean = true, keep: (Boolean) -> Unit) =
        kit.setting(glyph, title, about, Toggle(kit, on) {
            keep(it)
            Store.save()
            if (isForTunnel) Tunnel.apply()
        })

    private fun blockWithoutVpn() = Sheet(activity, "Блокировать интернет без VPN").apply {
        say("Откройте настройки VPN, нажмите на шестерёнку возле Feno и включите «Постоянная VPN» и «Блокировать соединения без VPN».")
        say("Android тогда закроет интернет и приложениям из списка «Без VPN»: такое у него правило. Если они вам нужны, включите только «Постоянная VPN».", kit.colors.fair)
        answers("Открыть настройки") {
            dismiss()
            open(Intent(if (Build.VERSION.SDK_INT >= 24) Settings.ACTION_VPN_SETTINGS else "android.net.vpn.SETTINGS"))
        }
        show()
    }

    private fun open(intent: Intent) {
        runCatching { activity.startActivity(intent) }.onFailure {
            runCatching { activity.startActivity(Intent(Settings.ACTION_SETTINGS)) }.onFailure { activity.say("Не удалось открыть настройки Android.") }
        }
    }

    private fun background() = open(
        if (Build.VERSION.SDK_INT >= 23) Intent(Settings.ACTION_IGNORE_BATTERY_OPTIMIZATION_SETTINGS)
        else Intent(Settings.ACTION_APPLICATION_DETAILS_SETTINGS, android.net.Uri.fromParts("package", activity.packageName, null)),
    )

    private fun chooseDns() = Sheet(activity, "Сервер DNS").apply {
        val field = kit.input("https://8.8.8.8/dns-query", "Адрес DNS")
        field.setText(Store.dns)
        val problem = kit.text("", 14, kit.colors.bad)
        problem.visibility = View.GONE
        for ((name, address) in listOf("Google" to "", "Cloudflare" to "https://1.1.1.1/dns-query", "Quad9" to "https://9.9.9.9/dns-query")) {
            choice(null, name, address.ifEmpty { "По умолчанию" }, isChosen = Store.dns == address) { keepDns(address) }
        }
        content.addView(kit.text("Или впишите свой:", 14, kit.colors.muted).at(top = 10, bottom = 6))
        content.addView(field)
        finish(problem.at(top = 8))
        answers("Сохранить") {
            val address = field.text.toString().trim()
            val isGood = address.isEmpty() || Regex("((udp|tcp|tls|https|h3|quic)://)?[^\\s/]+(/\\S*)?").matches(address)
            if (!isGood) {
                problem.text = "Адрес записан с ошибкой. Подойдёт 1.1.1.1 или https://1.1.1.1/dns-query."
                problem.visibility = View.VISIBLE
                return@answers
            }
            dismiss()
            keepDns(address)
        }
        show()
    }

    private fun keepDns(address: String) {
        Store.dns = address
        Store.save()
        Tunnel.apply()
    }

    private fun backup() = Sheet(activity, "Резервная копия").apply {
        val main = this@SettingsPage.activity
        say("Копия пригодится при переезде на другой телефон. В ней лежат ключи серверов, поэтому никому её не отправляйте.")
        choice(Glyph.ArrowDown, "Сохранить копию…") {
            main.newFile("Feno ${SimpleDateFormat("yyyy-MM-dd", Locale.ROOT).format(Date())}.json") { place ->
                val copy = Store.backup()
                Core.background({ main.contentResolver.openOutputStream(place)!!.use { it.write(copy.toByteArray()) } }) { result ->
                    main.say(if (result.isSuccess) "Копия сохранена." else "Не удалось сохранить копию.")
                }
            }
        }
        choice(Glyph.ArrowUp, "Восстановить из файла…") {
            main.openFile { place ->
                Core.background({ main.contentResolver.openInputStream(place)!!.use { String(it.readBytes()) } }) { result ->
                    val copy = result.getOrNull() ?: return@background main.say("Не удалось прочитать файл.")
                    ask(main, "Восстановить из копии?", "Подписки, списки и настройки из файла заменят те, что есть сейчас. VPN отключится.", "Восстановить") {
                        Tunnel.stop(main)
                        val done = runCatching { Store.restore(copy) }.isSuccess
                        main.say(if (done) "Готово." else "Это не копия Feno.")
                        RefreshJob.plan(main)
                        main.rebuild()
                    }
                }
            }
        }
        show()
    }

    private fun log() = Sheet(activity, "Журнал").apply {
        val main = this@SettingsPage.activity
        say("В журнале могут быть адреса сайтов и серверов: проверьте его, прежде чем кому-то отправлять.")
        val words = kit.text("", 12, kit.colors.muted).apply {
            setTextIsSelectable(true)
            typeface = android.graphics.Typeface.MONOSPACE
        }
        Core.background({ Core.engine.log() }) { result -> words.text = result.getOrNull().orEmpty().ifEmpty { "Пока ничего не записано." } }
        content.addView(words)
        finish(
            kit.row(
                kit.button("Закрыть") { dismiss() }.at(0, WRAP, 1f, end = 5),
                kit.button("Копировать", main = true) { main.copy(words.text.toString()) }.at(0, WRAP, 1f, start = 5),
            ).at(top = 12),
        )
        show()
    }

    private fun ask(main: MainActivity, title: String, text: String, yes: String, action: () -> Unit) = Sheet.ask(main, title, text, yes, action = action).let {}
}

/** Who goes where and which way, as the engine sees it now. */
@SuppressLint("ViewConstructor")
class JournalSheet(main: MainActivity) : Sheet(main, "Куда идёт трафик") {
    private var lines: List<JSONObject> = emptyList()
    private val status = say("Пока соединений нет. Откройте любое приложение, и оно появится здесь.")
    private val adapter = object : BaseAdapter() {
        override fun getCount() = lines.size
        override fun getItem(place: Int) = lines[place]
        override fun getItemId(place: Int) = place.toLong()
        override fun getView(place: Int, old: View?, parent: ViewGroup): View = (old as? Row ?: Row()).also { it.show(lines[place]) }
    }
    private val clock = object : Runnable {
        override fun run() {
            Core.background({ JSONArray(Core.engine.connections()).objects() }) { result ->
                lines = result.getOrDefault(emptyList())
                status.text = when {
                    !Link.isUp -> "VPN выключен: всё идёт напрямую, мимо Feno."
                    lines.isEmpty() -> "Пока соединений нет. Откройте любое приложение, и оно появится здесь."
                    else -> "Приложений из «Без VPN» здесь нет: их трафик вообще не заходит в Feno."
                }
                adapter.notifyDataSetChanged()
            }
            Core.main.postDelayed(this, 1500)
        }
    }

    init {
        fill(ListView(main).apply {
            divider = null
            selector = android.graphics.drawable.ColorDrawable(Color.TRANSPARENT)
            adapter = this@JournalSheet.adapter
        }, 0.58f)
        finish(kit.button("Закрыть") { dismiss() }.at(top = 10))
        setOnDismissListener { Core.main.removeCallbacks(clock) }
    }

    override fun show() {
        super.show()
        clock.run()
    }

    private inner class Row : LinearLayout(activity) {
        private val picture = ImageView(activity)
        private val site = kit.text("", 14, bold = true, lines = 1)
        private val app = kit.text("", 12.5f, kit.colors.muted, lines = 1)
        private val way = kit.text("", 13, bold = true, lines = 1)

        init {
            gravity = Gravity.CENTER_VERTICAL
            minimumHeight = kit.dp(50)
            addView(picture, LayoutParams(kit.dp(30), kit.dp(30)))
            addView(kit.column(site, app), LayoutParams(0, WRAP, 1f).apply { setMargins(kit.dp(12), 0, kit.dp(10), 0) })
            addView(way)
        }

        fun show(line: JSONObject) {
            val id = line.optString("app")
            Apps.picture(id, picture, kit.icon(Glyph.Apps, kit.colors.faint, 22))
            site.text = line.optString("where")
            app.text = listOf(if (id.isEmpty()) "Система" else appName(id), sized(line.optLong("up") + line.optLong("down"))).joinToString("  ·  ")
            val isVpn = line.optBoolean("vpn")
            way.text = if (isVpn) "через VPN" else "напрямую"
            way.setTextColor(if (isVpn) kit.colors.accentText else kit.colors.good)
        }
    }
}
