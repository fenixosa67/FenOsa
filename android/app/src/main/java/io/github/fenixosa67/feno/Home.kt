// FenOsa · 2026-12-24 · GPL-3.0
package io.github.fenixosa67.feno

import android.annotation.SuppressLint
import android.graphics.Bitmap
import android.graphics.Canvas
import android.graphics.Color
import android.graphics.Matrix
import android.graphics.Paint
import android.graphics.RadialGradient
import android.graphics.RectF
import android.graphics.Shader
import android.os.SystemClock
import android.text.TextUtils
import android.view.Gravity
import android.view.View
import android.view.ViewGroup
import android.widget.BaseAdapter
import android.widget.ImageView
import android.widget.LinearLayout
import android.widget.ListView
import android.widget.TextView
import org.json.JSONObject
import java.text.DateFormat
import java.util.Date
import java.util.Locale

val russian: Locale = Locale.forLanguageTag("ru")

fun sized(bytes: Long): String {
    var value = bytes.toDouble()
    var unit = 0
    while (value >= 1000 && unit < 4) {
        value /= 1024
        unit++
    }
    val shown = if (unit == 0 || value >= 100) "%.0f" else "%.1f"
    return String.format(russian, shown, value) + listOf(" Б", " КБ", " МБ", " ГБ", " ТБ")[unit]
}

/** «Подключение»: the subscription, the connection and the servers. */
@SuppressLint("SetTextI18n", "ViewConstructor")
class HomePage(activity: MainActivity) : Page(activity) {
    private val c = kit.colors
    private val title = kit.text("", 18, bold = true, lines = 1)
    private val usage = kit.text("", 13, c.muted, lines = 2)
    private val note = kit.text("", 13, c.muted, lines = 3)
    private val state = kit.text("", 13, bold = true, lines = 2)
    private val flag = ImageView(activity)
    private val name = kit.text("", 21, bold = true, lines = 2)
    private val serverLine = kit.row(flag.at(kit.dp(30), kit.dp(21), end = 8), name.at(WRAP, WRAP))
    private val about = kit.text("", 14, c.muted)
    private val incoming = kit.text("", 15, c.accentText, bold = true, lines = 1).apply { gravity = Gravity.CENTER }
    private val outgoing = kit.text("", 15, bold = true, lines = 1).apply { gravity = Gravity.CENTER }
    private val trafficLine = object : View(activity) {
        private val history = FloatArray(40)
        private val path = android.graphics.Path()
        private val ink = Paint(Paint.ANTI_ALIAS_FLAG).apply {
            style = Paint.Style.STROKE
            strokeWidth = kit.dp(1.5f).toFloat()
            color = c.good
        }

        fun sample(rate: Long) {
            history.copyInto(history, 0, 1)
            history[history.lastIndex] = rate.toFloat()
            invalidate()
        }

        fun reset() = history.fill(0f)

        override fun onDraw(canvas: Canvas) {
            val scale = (height - 2 * ink.strokeWidth) / (history.maxOrNull() ?: 0f).coerceAtLeast(1f)
            path.rewind()
            for (i in history.indices) {
                val y = height - ink.strokeWidth - history[i] * scale
                if (i == 0) path.moveTo(0f, y) else path.lineTo(width * i.toFloat() / history.lastIndex, y)
            }
            canvas.drawPath(path, ink)
        }
    }
    private val trafficRow = kit.row(incoming.at(0, WRAP, 1f), trafficLine.at(kit.dp(64), kit.dp(24)), outgoing.at(0, WRAP, 1f)).apply { visibility = View.GONE }
    private val power = PowerButton(kit)
    private val fastest = kit.button("Самый быстрый", glyph = Glyph.Bolt) { connectFastest() }
    private val serverDivider = View(activity).apply { setBackgroundColor(c.stroke) }
    private val progress = kit.text("", 13, c.muted, lines = 1).apply { gravity = Gravity.CENTER }
    private val sample = kit.text("", 16, c.accentText, bold = true).apply { gravity = Gravity.CENTER }
    private val reload = kit.iconButton(Glyph.Refresh, "Обновить подписку", framed = true) { update() }
    private val pulse = kit.iconButton(Glyph.Signal, "Проверить задержку", framed = true) { measure(Measure.Kind.Latency) }
    private val gauge = kit.iconButton(Glyph.Gauge, "Проверить скорость", framed = true) { measure(Measure.Kind.Speed) }
    private val tools = kit.row()
    private val empty = kit.column()
    private val adapter = Servers()
    private val list = ListView(activity)
    private var shown: List<Server> = emptyList()
    private var lastUp = 0L
    private var lastDown = 0L
    private var lastTime = 0L

    override val view: View = kit.column()

    init {
        val root = view as LinearLayout
        val names = kit.column(kit.row(title.at(WRAP, WRAP, 1f), kit.image(Glyph.Down, c.muted, 20).at(WRAP, WRAP, start = 2)).at(WRAP, WRAP), usage)
        val logo = ImageView(activity).apply {
            setImageResource(R.drawable.ic_feno)
            setColorFilter(c.accentText)
        }
        val head = kit.row(logo.at(kit.dp(36), kit.dp(36)), names.at(0, WRAP, 1f, start = 12)).apply {
            background = kit.pressable(Color.TRANSPARENT, 14)
            contentDescription = "Список подписок"
            isFocusable = true
            setPadding(kit.dp(6), kit.dp(6), kit.dp(6), kit.dp(6))
            setOnClickListener { chooseSubscription() }
        }
        root.addView(
            kit.row(
                head.at(0, WRAP, 1f),
                kit.iconButton(Glyph.Dots, "Действия с подпиской") { subscriptionMenu() },
            ).at(top = 6, start = 10, end = 16),
        )
        state.compoundDrawablePadding = kit.dp(6)
        name.gravity = Gravity.CENTER
        about.gravity = Gravity.CENTER
        val halo = object : android.widget.FrameLayout(activity) {
            private val contour = android.graphics.Path()
            private val ink = Paint(Paint.ANTI_ALIAS_FLAG).apply {
                style = Paint.Style.STROKE
                strokeWidth = resources.displayMetrics.density * 0.75f
            }
            init {
                setWillNotDraw(false)
                addView(power, android.widget.FrameLayout.LayoutParams(kit.dp(156), kit.dp(156), Gravity.CENTER))
            }
            override fun onSizeChanged(w: Int, h: Int, oldw: Int, oldh: Int) {
                super.onSizeChanged(w, h, oldw, oldh)
                contour.rewind()
                if (w == 0 || h == 0) return
                // Fade the contours into the surface before they reach any edge.
                val tint = withAlpha(c.accentText, if (c.dark) .24f else .18f)
                ink.shader = RadialGradient(
                    w / 2f, h / 2f, w / 2f,
                    intArrayOf(tint, tint, withAlpha(tint, 0f)),
                    floatArrayOf(0f, .54f, 1f), Shader.TileMode.CLAMP,
                ).apply {
                    setLocalMatrix(Matrix().apply { setScale(1f, h.toFloat() / w, w / 2f, h / 2f) })
                }
                for (i in -15..15) {
                    val y = h * (.5f + i / 24f)
                    val swell = h * .12f * kotlin.math.sin(i * .21 + .6).toFloat()
                    val drift = h * .09f * kotlin.math.cos(i * .26).toFloat()
                    contour.moveTo(0f, y + drift)
                    contour.cubicTo(w * .22f, y - swell, w * .26f, y + swell, w * .5f, y)
                    contour.cubicTo(w * .74f, y - swell, w * .78f, y + drift, w.toFloat(), y - drift)
                }
            }
            override fun onDraw(canvas: Canvas) {
                canvas.drawPath(contour, ink)
            }
        }
        val card = kit.column(
            state.at(WRAP, WRAP, top = 4),
            serverLine.at(WRAP, WRAP, top = 6),
            about.at(WRAP, WRAP, top = 2),
            halo.at(height = kit.dp(188)),
            trafficRow.at(bottom = 6),
            fastest.at(WRAP, WRAP, top = 4),
        ).apply { gravity = Gravity.CENTER_HORIZONTAL }
        val sort = kit.iconButton(Glyph.Sort, "Сортировка серверов", framed = true) { chooseSort() }
        for ((place, button) in listOf(reload, pulse, gauge, sort).withIndex()) tools.addView(button.at(0, kit.dp(44), 1f, start = if (place == 0) 0 else 6))
        val header = kit.column(
            note.at(top = 2, start = 4, end = 4, bottom = 4), card.at(top = 6), tools.at(top = 16),
            progress.at(top = 6), sample.at(top = 2), serverDivider.at(height = kit.dp(1), top = 12, bottom = 4), empty,
        )
        header.setPadding(kit.dp(16), 0, kit.dp(16), 0)
        list.apply {
            addHeaderView(header, null, false)
            divider = null
            selector = android.graphics.drawable.ColorDrawable(Color.TRANSPARENT)
            isVerticalScrollBarEnabled = true
            clipToPadding = false
            setPadding(0, 0, 0, kit.dp(12))
            adapter = this@HomePage.adapter
            itemsCanFocus = true
        }
        root.addView(list, LinearLayout.LayoutParams(MATCH, 0, 1f))
        power.setOnClickListener { press() }
    }

    // ---- the state

    override fun refresh() {
        val item = Store.shown()
        title.text = item?.name ?: "Feno"
        usage.text = item?.let(::usageOf) ?: "Подписок пока нет"
        note.text = item?.announce.orEmpty()
        note.visibility = if (note.text.isEmpty()) View.GONE else View.VISIBLE
        refreshState()
        refreshServers(item)
        syncClock()
    }

    private fun usageOf(item: Subscription): String {
        if (item.url.isEmpty()) return "Добавлены вручную"
        if (Refresh.isBusy(item)) return "Обновляем подписку…"
        val parts = ArrayList<String>()
        if (item.total > 0) parts += "${sized(item.up + item.down)} из ${sized(item.total)}" else if (item.up + item.down > 0) parts += sized(item.up + item.down)
        if (item.expires > 0) {
            val end = Date(item.expires * 1000)
            parts += if (end.before(Date())) "срок истёк" else "до " + DateFormat.getDateInstance(DateFormat.LONG, russian).format(end).removeSuffix(" г.")
        }
        if (parts.isEmpty()) return item.url.substringAfter("://").substringBefore('/')
        return parts.joinToString("  ·  ")
    }

    private fun refreshState() {
        val server = (if (Link.isOff) null else Link.server) ?: Store.selectedServer()
        val busy = Measure.kind
        val (glyph, color, words) = when (Link.phase) {
            Phase.Off -> Triple(Glyph.Power, c.muted, "Отключено")
            Phase.Starting -> Triple(Glyph.Clock, c.accentText, "Подключаемся…")
            Phase.Checking -> Triple(Glyph.Clock, c.accentText, "Проверяем ответ…")
            Phase.On -> Triple(Glyph.Check, c.linked, if (Store.isOnlySelected()) "Подключено · только выбранные" else "Подключено")
            Phase.Silent -> Triple(Glyph.Warning, c.fair, "Сервер не отвечает")
            Phase.Stopping -> Triple(Glyph.Clock, c.muted, "Отключаемся…")
            Phase.Failed -> Triple(Glyph.Warning, c.bad, "Ошибка подключения")
        }
        state.text = words
        state.setTextColor(color)
        state.setCompoundDrawablesWithIntrinsicBounds(kit.icon(glyph, color, 16), null, null, null)
        name.text = server?.name.orEmpty()
        serverLine.visibility = if (name.text.isEmpty()) View.GONE else View.VISIBLE
        val picture = server?.let { Flags.picture(it.flag, kit.dp(34), kit.dp(24)) }
        flag.setImageBitmap(picture)
        flag.visibility = if (picture == null) View.GONE else View.VISIBLE
        tick()
        fastest.text = if (busy == Measure.Kind.Latency) "Проверяем: ${Measure.done} из ${Measure.all}" else "Самый быстрый"
        fastest.isEnabled = busy == null && Store.shown()?.servers?.isNotEmpty() == true
        fastest.alpha = if (fastest.isEnabled) 1f else 0.6f
        power.show()
    }

    /** What changes every second. */
    private fun tick() {
        about.text = when (Link.phase) {
            Phase.On -> "${Link.ms} мс  ·  ${time()}"
            Phase.Checking -> "Соединение запущено, ждём ответа через сервер…"
            Phase.Silent -> "Соединение запущено, но ответа через него нет. Попробуйте другой сервер."
            Phase.Failed -> Link.problem
            Phase.Off -> Store.selectedServer()?.let { server -> Store.ms[server.key]?.takeIf { it > 0 }?.let { "$it мс" } }.orEmpty()
            else -> ""
        }
        about.visibility = if (about.text.isEmpty()) View.GONE else View.VISIBLE
        if (!Link.isUp) {
            trafficRow.visibility = View.GONE
            trafficLine.reset()
        }
    }

    private fun time(): String {
        val seconds = (SystemClock.elapsedRealtime() - Link.since) / 1000
        return "%d:%02d:%02d".format(seconds / 3600, seconds / 60 % 60, seconds % 60)
    }

    private var visible = false
    private var ticking = false
    private var readingTraffic = false
    private val clock = object : Runnable {
        override fun run() {
            if (!ticking) return
            if (Link.phase == Phase.On) tick()
            if (Measure.kind == Measure.Kind.Speed) showSample()
            if (Link.isUp && !readingTraffic) {
                readingTraffic = true
                val since = Link.since
                Core.background({ JSONObject(Core.engine.traffic()) }) { result ->
                    readingTraffic = false
                    if (!visible || !Link.isUp || Link.since != since) return@background
                    val traffic = result.getOrNull() ?: return@background
                    val up = traffic.optLong("up")
                    val down = traffic.optLong("down")
                    val now = SystemClock.elapsedRealtime()
                    if (lastTime > 0 && up >= lastUp && down >= lastDown && now > lastTime) {
                        incoming.text = "↓ ${sized((down - lastDown) * 1000 / (now - lastTime))}/с"
                        outgoing.text = "↑ ${sized((up - lastUp) * 1000 / (now - lastTime))}/с"
                        trafficLine.sample(((down - lastDown) + (up - lastUp)) * 1000 / (now - lastTime))
                        trafficRow.visibility = View.VISIBLE
                    }
                    lastUp = up
                    lastDown = down
                    lastTime = now
                }
            }
            Core.main.postDelayed(this, 1000)
        }
    }

    private fun syncClock() {
        if (!visible || !Link.isUp) lastTime = 0
        val needed = visible && (Link.isUp || Measure.kind == Measure.Kind.Speed)
        if (needed == ticking) return
        ticking = needed
        if (needed) Core.main.post(clock) else Core.main.removeCallbacks(clock)
    }

    override fun appear() {
        visible = true
        syncClock()
    }

    override fun disappear() {
        visible = false
        syncClock()
    }

    // ---- actions

    private fun press() {
        if (Link.isOff) activity.connect() else Tunnel.stop(activity)
    }

    private fun connectFastest() {
        val item = Store.shown() ?: return
        Measure.run(Measure.Kind.Latency, item.servers) {
            val best = item.servers.filter { (Store.ms[it.key] ?: 0) > 0 }.minByOrNull { Store.ms[it.key]!! }
                ?: return@run activity.say("Ни один сервер не ответил. Проверьте интернет.")
            if (Link.isUp && Link.server?.key == best.key) return@run
            Store.select(item, best)
            activity.connect()
        }
    }

    private fun update() {
        val item = Store.shown() ?: return AddSheet(activity).show()
        if (item.url.isEmpty()) return activity.say("Эти серверы добавлены вручную, обновлять нечего.")
        Refresh.load(item) { problem -> activity.say(problem ?: "Готово, серверов: ${item.servers.size}") }
    }

    private fun measure(kind: Measure.Kind) {
        if (Measure.kind != null) return Measure.cancel()
        val servers = Store.shown()?.servers.orEmpty()
        if (kind == Measure.Kind.Latency || servers.size <= 3) return Measure.run(kind, servers)
        val chosen = Store.selectedServer()
        Sheet(activity, "Проверить скорость").apply {
            say("Каждый сервер проверяется около 15 секунд и расходует трафик, на быстром соединении возможен расход в несколько сотен мегабайт.")
            if (chosen != null) choice(Glyph.Check, "Только выбранный", chosen.name) { Measure.run(kind, listOf(chosen)) }
            choice(Glyph.Gauge, "Все серверы в списке", counted(servers.size, "сервер", "сервера", "серверов")) { Measure.run(kind, servers) }
            show()
        }
    }

    private fun chooseSort() = Sheet(activity, "Сортировка серверов").apply {
        for ((key, glyph, label) in listOf(
            Triple("none", Glyph.Sort, "Как у провайдера"), Triple("ms", Glyph.Signal, "Сначала быстрый ответ"),
            Triple("speed", Glyph.Gauge, "Сначала высокая скорость"), Triple("name", Glyph.Edit, "По названию"),
        )) choice(glyph, label, isChosen = Store.sort == key) {
            Store.sort = key
            Store.save()
            refresh()
        }
        say("Избранные всегда вверху списка.").at(top = 10)
        show()
    }

    private fun chooseSubscription() {
        if (Store.subscriptions.isEmpty()) return AddSheet(activity).show()
        Sheet(activity, "Подписки").apply {
            for (item in Store.subscriptions) choice(
                if (item.url.isEmpty()) Glyph.Device else Glyph.Link, item.name,
                "${counted(item.servers.size, "сервер", "сервера", "серверов")}  ·  ${usageOf(item)}", isChosen = item === Store.shown(),
            ) {
                Store.current = item.id
                Store.save()
                refresh()
            }
            choice(Glyph.Plus, "Добавить подписку") { AddSheet(this@HomePage.activity).show() }
            show()
        }
    }

    private fun subscriptionMenu() {
        val item = Store.shown() ?: return AddSheet(activity).show()
        Sheet(activity, item.name).apply {
            if (item.url.isNotEmpty()) choice(Glyph.Refresh, "Обновить") { update() }
            choice(Glyph.Edit, "Переименовать") { rename(item) }
            if (item.url.isNotEmpty()) {
                choice(Glyph.Clock, if (item.auto) "Не обновлять автоматически" else "Обновлять автоматически") {
                    item.auto = !item.auto
                    Store.save()
                    RefreshJob.plan(this@HomePage.activity)
                }
                choice(
                    Glyph.Device, if (item.hwid) "Не передавать ID устройства" else "Передавать ID устройства",
                    "Код этого телефона. Некоторые провайдеры выдают серверы только с ним.",
                ) {
                    item.hwid = !item.hwid
                    Store.save()
                }
                choice(Glyph.Link, "Скопировать ссылку", "Не показывайте её никому: по ней работает ваша подписка.") {
                    this@HomePage.activity.copy(item.url)
                }
            }
            if (item.site.isNotEmpty()) choice(Glyph.Globe, "Сайт провайдера") { this@HomePage.activity.browse(item.site) }
            if (item.support.isNotEmpty()) choice(Glyph.Info, "Поддержка провайдера") { this@HomePage.activity.browse(item.support) }
            choice(Glyph.Trash, "Удалить подписку…", color = c.bad) {
                Sheet.ask(this@HomePage.activity, "Удалить «${item.name}»?", "Её серверы исчезнут из списка. Чтобы вернуть их, понадобится ссылка.", "Удалить") {
                    if (Link.from == item.id) Tunnel.stop(this@HomePage.activity)
                    Store.remove(item)
                    refresh()
                }
            }
            show()
        }
    }

    private fun rename(item: Subscription) = Sheet(activity, "Название подписки").apply {
        val field = kit.input("Название")
        field.setText(item.name)
        content.addView(field)
        answers("Сохранить") {
            item.isNamed = field.text.isNotBlank()
            if (item.isNamed) item.name = field.text.toString().trim()
            Store.save()
            dismiss()
            refresh()
        }
        show()
        field.showKeyboard()
    }

    // ---- servers

    private fun rate(value: Double): String = when {
        value <= 0 -> "—"
        value < 0.1 -> "<0,1"
        else -> String.format(russian, if (value >= 10) "%.0f" else "%.1f", value)
    }

    private fun rates(speed: Speed) = "↓ ${rate(speed.down)}     ↑ ${rate(speed.up)}  Мбит/с"

    private fun showSample() {
        val current = Measure.currentSpeedServer
        progress.visibility = if (current == null) View.GONE else View.VISIBLE
        sample.visibility = progress.visibility
        if (current == null) return
        progress.text = "Замер ${Measure.done + 1} из ${Measure.all} · ${current.name}"
        sample.text = Measure.speedSample()?.let(::rates) ?: "Подготовка…"
    }

    private fun refreshServers(item: Subscription?) {
        val all = item?.servers.orEmpty()
        val sorted = when (Store.sort) {
            "ms" -> all.sortedBy { server -> Store.ms[server.key]?.takeIf { it > 0 } ?: Int.MAX_VALUE }
            "speed" -> all.sortedByDescending { Store.speeds[it.key]?.down ?: 0.0 }
            "name" -> all.sortedBy { it.name.lowercase() }
            else -> all
        }
        shown = sorted.sortedByDescending { item != null && it.key in item.favourites }
        tools.visibility = if (item == null) View.GONE else View.VISIBLE
        serverDivider.visibility = tools.visibility
        showSample()
        val isLoading = item != null && Refresh.isBusy(item)
        reload.alpha = if (isLoading) 0.4f else 1f
        pulse.setImageDrawable(kit.icon(if (Measure.kind == Measure.Kind.Latency) Glyph.Close else Glyph.Signal))
        pulse.contentDescription = if (Measure.kind == Measure.Kind.Latency) "Остановить проверку" else "Проверить задержку"
        gauge.setImageDrawable(kit.icon(if (Measure.kind == Measure.Kind.Speed) Glyph.Close else Glyph.Gauge))
        gauge.contentDescription = if (Measure.kind == Measure.Kind.Speed) "Остановить проверку" else "Проверить скорость"
        empty.removeAllViews()
        if (shown.isEmpty()) when {
            isLoading -> say("Загружаем серверы…", "")
            item == null -> {
                say("Добавьте подписку", "Скопируйте ссылку у провайдера и вставьте её сюда.")
                empty.addView(kit.button("Вставить ссылку", main = true, glyph = Glyph.Link) { AddSheet(activity, activity.clipboard()).show() }.at(top = 14))
            }
            else -> say("Список пуст", "Обновите подписку или добавьте другую.")
        }
        adapter.notifyDataSetChanged()
    }

    private fun say(title: String, words: String) {
        empty.addView(kit.text(title, 17, bold = true).apply { gravity = Gravity.CENTER }.at(top = 26))
        if (words.isNotEmpty()) empty.addView(kit.text(words, 14, c.muted).apply { gravity = Gravity.CENTER }.at(top = 6))
    }

    private fun pick(server: Server) {
        val item = Store.shown() ?: return
        Store.select(item, server)
        if (!Link.isOff && Link.server?.key != server.key) activity.connect() else refresh()
    }

    private fun like(server: Server) {
        val item = Store.shown() ?: return
        if (!item.favourites.remove(server.key)) item.favourites += server.key
        Store.save()
        refresh()
    }

    private fun serverMenu(server: Server) {
        val item = Store.shown() ?: return
        Sheet(activity, server.name).apply {
            choice(Glyph.Power, "Подключиться") {
                Store.select(item, server)
                this@HomePage.activity.connect()
            }
            val isLiked = server.key in item.favourites
            choice(if (isLiked) Glyph.HeartFull else Glyph.Heart, if (isLiked) "Убрать из избранного" else "В избранное") { like(server) }
            choice(Glyph.Signal, "Проверить задержку") { Measure.run(Measure.Kind.Latency, listOf(server)) }
            choice(Glyph.Gauge, "Проверить скорость") { Measure.run(Measure.Kind.Speed, listOf(server)) }
            if (item.url.isEmpty()) choice(Glyph.Trash, "Удалить сервер", color = c.bad) {
                Store.replaceServers(item, item.servers - server)
                if (item.servers.isEmpty()) Store.remove(item)
                refresh()
            }
            show()
        }
    }

    private inner class Servers : BaseAdapter() {
        override fun getCount() = shown.size
        override fun getItem(place: Int) = shown[place]
        override fun getItemId(place: Int) = place.toLong()

        override fun getView(place: Int, old: View?, parent: ViewGroup): View {
            val row = old as? ServerRow ?: ServerRow()
            row.show(shown[place])
            return row
        }
    }

    private inner class ServerRow : LinearLayout(activity) {
        private val picture = ImageView(activity)
        private val label = kit.text("", 15, bold = true, lines = 1)
        private val tags = kit.text("", 12f, c.muted, bold = true, lines = 1)
        private val detail = kit.text("", 12.5f, c.muted, lines = 1)
        private val result = kit.text("", 14, c.accentText, bold = true).apply { gravity = Gravity.END }
        private val summary = kit.row(detail.at(0, WRAP, 1f), result.at(WRAP, WRAP))
        private val answer = kit.text("", 14, bold = true, lines = 1)
        private val bars = Bars()
        private val heart = kit.iconButton(Glyph.Heart, "В избранное") {}
        private val body = kit.row()

        init {
            setPadding(kit.dp(12), kit.dp(2), kit.dp(12), kit.dp(2))
            body.setPadding(kit.dp(10), kit.dp(7), 0, kit.dp(7))
            body.minimumHeight = kit.dp(56)
            body.isFocusable = true
            body.addView(picture, LayoutParams(kit.dp(32), kit.dp(23)))
            body.addView(kit.column(label, tags), LayoutParams(0, WRAP, 1f).apply { setMargins(kit.dp(12), 0, kit.dp(8), 0) })
            body.addView(answer)
            body.addView(bars, LayoutParams(kit.dp(20), kit.dp(16)).apply { marginStart = kit.dp(6) })
            body.addView(heart)
            orientation = VERTICAL
            addView(body, LayoutParams(MATCH, WRAP))
            addView(summary.at(start = 16, end = 16, bottom = 8))
            summary.setOnClickListener { body.performClick() }
            summary.setOnLongClickListener { body.performLongClick() }
        }

        fun show(server: Server) {
            val isSelected = Store.selected == server.key && Store.selectedFrom == Store.shown()?.id
            val isLinked = !Link.isOff && Link.server?.key == server.key
            val flag: Bitmap? = Flags.picture(server.flag, kit.dp(32), kit.dp(23))
            if (flag != null) picture.setImageBitmap(flag) else picture.setImageDrawable(kit.icon(Glyph.Globe, c.faint, 20))
            label.text = server.name
            label.ellipsize = TextUtils.TruncateAt.MIDDLE
            tags.text = Tag.line(server.tags, c)
            tags.visibility = if (server.tags.isEmpty()) View.GONE else View.VISIBLE
            val speed = Store.speeds[server.key]
            val status = when {
                isLinked && Link.phase == Phase.On -> "Подключён"
                isLinked && Link.phase == Phase.Silent -> "Нет ответа"
                isLinked && Link.isBusy -> "Подключаемся…"
                isLinked -> "Проверяем ответ…"
                isSelected -> "Выбран"
                else -> ""
            }
            detail.text = status
            result.text = when {
                Measure.currentSpeedServer?.key == server.key -> "Идёт замер…"
                speed == null -> ""
                speed.down <= 0 && speed.up <= 0 -> "Не удалось измерить скорость"
                else -> rates(speed)
            }
            result.visibility = if (result.text.isEmpty()) View.GONE else View.VISIBLE
            summary.visibility = if (status.isEmpty() && result.text.isEmpty()) View.GONE else View.VISIBLE
            detail.setTextColor(if (status.isEmpty()) c.muted else if (isLinked && Link.phase == Phase.Silent) c.fair else c.accentText)
            val ms = Store.ms[server.key] ?: Link.ms.takeIf { isLinked && it > 0 }
            val isWaiting = Measure.kind == Measure.Kind.Latency && Measure.isWaiting(server)
            answer.text = when {
                isWaiting -> "…"
                ms == null -> ""
                ms > 0 -> "$ms мс"
                else -> "нет ответа"
            }
            answer.setTextColor(if (isWaiting || ms == null) c.faint else if (ms == 0) c.bad else inkOf(ms))
            answer.textSize = if (ms == 0 && !isWaiting) 12.5f else 14f
            bars.visibility = if (!isWaiting && ms != null && ms > 0) View.VISIBLE else View.GONE
            bars.ms = ms ?: 0
            val isLiked = Store.shown()?.favourites?.contains(server.key) == true
            heart.setImageDrawable(kit.icon(if (isLiked) Glyph.HeartFull else Glyph.Heart, if (isLiked) c.heart else c.faint))
            heart.contentDescription = if (isLiked) "Убрать из избранного" else "В избранное"
            heart.setOnClickListener { like(server) }
            background = if (isSelected || isLinked) kit.shape(c.accentSoft, 14) else null
            body.background = kit.pressable(Color.TRANSPARENT, 14)
            body.contentDescription = listOf(server.name, status, answer.text).filter { it.isNotEmpty() }.joinToString(", ")
            body.setOnClickListener { pick(server) }
            body.setOnLongClickListener { serverMenu(server); true }
        }
    }

    private fun inkOf(ms: Int) = if (ms < 150) c.good else if (ms < 350) c.fair else c.slow

    /** Four bars for a glance. */
    private inner class Bars : View(activity) {
        private val paint = Paint(Paint.ANTI_ALIAS_FLAG)
        var ms = 0
            set(value) {
                field = value
                invalidate()
            }

        override fun onDraw(canvas: Canvas) {
            val lit = if (ms < 80) 4 else if (ms < 150) 3 else if (ms < 350) 2 else 1
            val step = width / 4f
            for (i in 0 until 4) {
                paint.color = if (i < lit) inkOf(ms) else c.strokeStrong
                val size = height * (0.34f + 0.22f * i)
                canvas.drawRoundRect(RectF(i * step, height - size, i * step + step * 0.62f, height.toFloat()), step * 0.3f, step * 0.3f, paint)
            }
        }
    }
}

/** Adds a subscription or servers. What comes from another app is shown before anything is done with it. */
@SuppressLint("SetTextI18n")
class AddSheet(private val main: MainActivity, text: String = "", isForeign: Boolean = false) : Sheet(main, "Новая подписка") {
    private val field = kit.input("Ссылка или ключ от провайдера", lines = 2)
    private val name = kit.input("Название (необязательно)")
    private val problem = kit.text("", 14, kit.colors.bad)
    private val device = Toggle(kit, true) {}
    private val yes = kit.button("Добавить", main = true) { add() }

    init {
        if (isForeign) say("Эту ссылку передало другое приложение или сайт. Добавляйте, только если доверяете провайдеру.")
        field.setText(text.take(200_000))
        content.addView(field)
        content.addView(
            kit.row(
                kit.button("Вставить", glyph = Glyph.Link) { paste() }.at(0, WRAP, 1f, end = 5),
                kit.button("Из файла", glyph = Glyph.Folder) { fromFile() }.at(0, WRAP, 1f, start = 5),
            ).at(top = 10),
        )
        content.addView(name.at(top = 10))
        val words = kit.column(kit.text("Передавать ID устройства", 15), kit.text("Некоторые провайдеры выдают серверы только с ним. Провайдер получит код, модель и версию Android.", 13, kit.colors.muted))
        device.contentDescription = "Передавать ID устройства"
        content.addView(kit.row(words.at(0, WRAP, 1f, end = 12), device).at(top = 14))
        finish(problem.at(top = 10))
        problem.visibility = View.GONE
        finish(kit.row(kit.button("Отмена") { dismiss() }.at(0, WRAP, 1f, end = 5), yes.at(0, WRAP, 1f, start = 5)).at(top = 14))
    }

    private fun paste() {
        val text = main.clipboard()
        if (text.isEmpty()) return wrong("В буфере обмена пусто. Сначала скопируйте ссылку у провайдера.")
        field.setText(text.take(200_000))
        problem.visibility = View.GONE
    }

    private fun fromFile() = main.openFile { place ->
        Core.background({ main.contentResolver.openInputStream(place)!!.use { stream -> String(stream.readBytes().also { require(it.size < 4_000_000) }) } }) { result ->
            result.onSuccess { field.setText(it) }.onFailure { wrong("Не удалось прочитать файл.") }
        }
    }

    private fun wrong(text: String) {
        problem.text = text
        problem.visibility = View.VISIBLE
        yes.isEnabled = true
        yes.text = "Добавить"
    }

    private fun add() {
        val text = field.text.toString().trim()
        if (text.isEmpty()) return wrong("Вставьте ссылку, которую дал провайдер.")
        field.hideKeyboard()
        yes.isEnabled = false
        yes.text = "Загружаем…"
        problem.visibility = View.GONE
        Refresh.add(text, name.text.toString().trim(), device.isChecked) { item, trouble ->
            if (trouble != null) return@add wrong(trouble)
            dismiss()
            main.open(0)
            main.say("Готово, серверов: ${item?.servers?.size ?: 0}")
            if (Store.selectedServer() == null) item?.servers?.let { Measure.run(Measure.Kind.Latency, it) }
        }
    }
}
