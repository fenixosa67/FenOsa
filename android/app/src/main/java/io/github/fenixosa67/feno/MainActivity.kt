// FenOsa · 2026-12-24 · GPL-3.0
package io.github.fenixosa67.feno

import android.Manifest
import android.app.Activity
import android.content.ClipData
import android.content.ClipboardManager
import android.content.Context
import android.content.Intent
import android.content.pm.PackageManager
import android.content.res.Configuration
import android.net.Uri
import android.net.VpnService
import android.os.Build
import android.os.Bundle
import android.view.Gravity
import android.view.View
import android.widget.FrameLayout
import android.widget.ImageView
import android.widget.LinearLayout
import android.widget.TextView
import android.widget.Toast

/** One of the four pages. */
abstract class Page(val activity: MainActivity) {
    val kit = Kit(activity)
    abstract val view: View

    /** Something that the page shows has changed. */
    abstract fun refresh()
    open fun appear() {}
    open fun disappear() {}
}

class MainActivity : Activity() {
    private lateinit var kit: Kit
    private lateinit var stage: FrameLayout
    private lateinit var tabs: LinearLayout
    private val pages = arrayOfNulls<Page>(4)
    private var place = 0
    private var isVisible = false
    private val refresh: () -> Unit = { if (isVisible) pages[place]?.refresh() }
    private var opened: ((Uri) -> Unit)? = null

    override fun onCreate(state: Bundle?) {
        super.onCreate(state)
        place = state?.getInt("place") ?: 0
        build()
        Link.news.listen(refresh)
        Refresh.news.listen(refresh)
        Measure.news.listen(refresh)
        if (state == null) {
            take(intent)
            begin()
        }
    }

    /** What the user wants to happen when Feno opens. */
    private fun begin() {
        for (item in Store.subscriptions.filter(Refresh::isDue)) Refresh.load(item)
        if (Store.onOpen && Link.isOff && Store.selectedServer() != null) connect()
    }

    override fun onNewIntent(intent: Intent) {
        super.onNewIntent(intent)
        take(intent)
    }

    /** A link that another app has handed over. */
    private fun take(intent: Intent) {
        val text = when (intent.action) {
            Intent.ACTION_VIEW -> intent.dataString
            Intent.ACTION_SEND -> intent.getStringExtra(Intent.EXTRA_TEXT)
            else -> null
        } ?: return
        AddSheet(this, text.trim(), isForeign = true).show()
    }

    override fun onSaveInstanceState(state: Bundle) {
        super.onSaveInstanceState(state)
        state.putInt("place", place)
    }

    override fun onStart() {
        super.onStart()
        isVisible = true
        pages[place]?.appear()
        refresh()
        Updates.entered(this)
    }

    override fun onStop() {
        isVisible = false
        pages[place]?.disappear()
        Updates.left(this)
        super.onStop()
    }

    override fun onDestroy() {
        Link.news.forget(refresh)
        Refresh.news.forget(refresh)
        Measure.news.forget(refresh)
        Updates.closed(this)
        super.onDestroy()
    }

    override fun onConfigurationChanged(next: Configuration) {
        super.onConfigurationChanged(next)
        pages[place]?.disappear()
        build()
        if (isVisible) pages[place]?.appear()
    }

    // ---- pages

    private val names = listOf(Glyph.Plug to "Подключение", Glyph.Shield to "Через VPN", Glyph.Globe to "Без VPN", Glyph.Sliders to "Настройки")

    private fun build() {
        kit = Kit(this)
        pages.fill(null)
        stage = FrameLayout(this)
        tabs = kit.row().apply {
            setBackgroundColor(kit.colors.side)
            setPadding(kit.dp(4), kit.dp(5), kit.dp(4), kit.dp(5))
        }
        // On a small screen the longest name does not fit, so all of them are smaller there.
        val widest = names.maxOf { (_, name) -> kit.text(name, 12).paint.measureText(name) }
        val size = 12 * minOf(1f, (kit.dp(resources.configuration.smallestScreenWidthDp - 8) / names.size - kit.dp(2)) / widest)
        names.forEachIndexed { index, (_, name) ->
            val tab = kit.column(ImageView(this), kit.text(name, size, lines = 1).apply { gravity = Gravity.CENTER }).apply {
                setPadding(0, kit.dp(6), 0, kit.dp(5))
                background = kit.pressable(kit.colors.side, 12)
                contentDescription = name
                isFocusable = true
                setOnClickListener { open(index) }
            }
            tabs.addView(tab, LinearLayout.LayoutParams(0, WRAP, 1f))
        }
        val root = kit.column()
        root.setBackgroundColor(kit.colors.side)
        val back = FrameLayout(this).apply { setBackgroundColor(kit.colors.window) }
        // On a tablet the page does not stretch over the whole width.
        val room = resources.configuration.screenWidthDp
        back.addView(stage, FrameLayout.LayoutParams(if (room > 720) kit.dp(720) else MATCH, MATCH, Gravity.CENTER_HORIZONTAL))
        root.addView(back, LinearLayout.LayoutParams(MATCH, 0, 1f))
        root.addView(kit.divider(0))
        root.addView(tabs, LinearLayout.LayoutParams(MATCH, WRAP))
        root.stayInside()
        // Behind the bar on top is the colour of the page.
        if (Build.VERSION.SDK_INT >= 35) root.background = TwoColors(kit.colors.window, kit.colors.side)
        setContentView(root)
        window.dress(kit.colors, kit.colors.window, kit.colors.side)
        open(place)
    }

    fun open(index: Int) {
        if (index != place && isVisible) pages[place]?.disappear()
        place = index
        val page = pages[index] ?: when (index) {
            0 -> HomePage(this)
            1 -> ListsPage(this, isDirect = false)
            2 -> ListsPage(this, isDirect = true)
            else -> SettingsPage(this)
        }.also { pages[index] = it }
        stage.removeAllViews()
        stage.addView(page.view, FrameLayout.LayoutParams(MATCH, MATCH))
        for (i in names.indices) {
            val tab = tabs.getChildAt(i) as LinearLayout
            val color = if (i == index) kit.colors.accentText else kit.colors.muted
            tab.isSelected = i == index
            (tab.getChildAt(0) as ImageView).setImageDrawable(kit.icon(names[i].first, color, 24))
            (tab.getChildAt(1) as TextView).setTextColor(color)
        }
        page.refresh()
        if (isVisible) page.appear()
    }

    @Deprecated("Deprecated in Java")
    override fun onBackPressed() {
        @Suppress("DEPRECATION")
        if (place != 0) open(0) else super.onBackPressed()
    }

    fun say(text: String) = Toast.makeText(this, text, Toast.LENGTH_LONG).show()

    // ---- connecting

    /** Connects to the chosen server; Android asks for the permission the first time. */
    fun connect() {
        if (Store.selectedServer() == null) {
            val from = Store.shown() ?: return AddSheet(this).show()
            val best = from.servers.filter { (Store.ms[it.key] ?: 0) > 0 }.minByOrNull { Store.ms[it.key]!! } ?: from.servers.firstOrNull()
                ?: return say("Нет доступных серверов. Обновите подписку.")
            Store.select(from, best)
        }
        val question = try {
            VpnService.prepare(this)
        } catch (_: Exception) {
            return Link.set(Phase.Failed, "На этом телефоне VPN недоступен.")
        }
        if (question == null) return start()
        @Suppress("DEPRECATION")
        runCatching { startActivityForResult(question, ASK_VPN) }.onFailure { Link.set(Phase.Failed, "На этом телефоне VPN недоступен.") }
    }

    private fun start() {
        if (!Tunnel.start(this)) return Link.set(Phase.Failed, "Android не дал запустить VPN. Попробуйте ещё раз.")
        // Without this permission everything works, only the line in the notifications is missing.
        if (Build.VERSION.SDK_INT >= 33 && checkSelfPermission(Manifest.permission.POST_NOTIFICATIONS) != PackageManager.PERMISSION_GRANTED) {
            requestPermissions(arrayOf(Manifest.permission.POST_NOTIFICATIONS), ASK_NOTES)
        }
    }

    // ---- files

    fun openFile(done: (Uri) -> Unit) = ask(Intent(Intent.ACTION_OPEN_DOCUMENT).addCategory(Intent.CATEGORY_OPENABLE).setType("*/*"), done)

    fun newFile(name: String, done: (Uri) -> Unit) =
        ask(Intent(Intent.ACTION_CREATE_DOCUMENT).addCategory(Intent.CATEGORY_OPENABLE).setType("application/json").putExtra(Intent.EXTRA_TITLE, name), done)

    private fun ask(intent: Intent, done: (Uri) -> Unit) {
        opened = done
        @Suppress("DEPRECATION")
        runCatching { startActivityForResult(intent, ASK_FILE) }.onFailure { say("На телефоне нет приложения для работы с файлами.") }
    }

    @Deprecated("Deprecated in Java")
    override fun onActivityResult(request: Int, result: Int, data: Intent?) {
        when (request) {
            ASK_VPN -> if (result == RESULT_OK) start() else Link.set(Phase.Failed, "Без разрешения на VPN подключиться нельзя.")
            ASK_FILE -> if (result == RESULT_OK) data?.data?.let { opened?.invoke(it) }
        }
    }

    fun copy(text: String) {
        (getSystemService(Context.CLIPBOARD_SERVICE) as ClipboardManager).setPrimaryClip(ClipData.newPlainText("Feno", text))
        say("Скопировано.")
    }

    fun clipboard(): String {
        val board = getSystemService(Context.CLIPBOARD_SERVICE) as ClipboardManager
        return runCatching { board.primaryClip?.getItemAt(0)?.coerceToText(this)?.toString()?.trim() }.getOrNull().orEmpty()
    }

    fun browse(address: String) = runCatching { startActivity(Intent(Intent.ACTION_VIEW, Uri.parse(address))) }.onFailure { say("Не нашлось браузера.") }.let {}

    /** The theme has changed: everything is drawn anew. */
    fun rebuild() {
        pages[place]?.disappear()
        build()
        pages[place]?.appear()
    }

    private companion object {
        const val ASK_VPN = 1
        const val ASK_FILE = 2
        const val ASK_NOTES = 3
    }
}

/** The upper half in one colour, the lower in another: behind the bars of the system. */
private class TwoColors(private val top: Int, private val bottom: Int) : android.graphics.drawable.Drawable() {
    private val paint = android.graphics.Paint()

    override fun draw(canvas: android.graphics.Canvas) {
        val middle = bounds.exactCenterY()
        paint.color = top
        canvas.drawRect(0f, 0f, bounds.right.toFloat(), middle, paint)
        paint.color = bottom
        canvas.drawRect(0f, middle, bounds.right.toFloat(), bounds.bottom.toFloat(), paint)
    }

    override fun setAlpha(alpha: Int) {}
    override fun setColorFilter(filter: android.graphics.ColorFilter?) {}

    @Deprecated("Deprecated in Java")
    override fun getOpacity() = android.graphics.PixelFormat.OPAQUE
}
