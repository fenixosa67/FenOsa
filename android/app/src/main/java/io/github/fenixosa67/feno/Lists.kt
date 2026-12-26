// FenOsa · 2026-12-24 · GPL-3.0
package io.github.fenixosa67.feno

import android.annotation.SuppressLint
import android.content.pm.ApplicationInfo
import android.content.pm.PackageManager
import android.graphics.Color
import android.graphics.drawable.Drawable
import android.text.Editable
import android.text.TextWatcher
import android.util.LruCache
import android.view.Gravity
import android.view.View
import android.view.ViewGroup
import android.widget.BaseAdapter
import android.widget.ImageView
import android.widget.LinearLayout
import android.widget.ListView
import android.widget.TextView
import io.github.fenixosa67.feno.core.mobile.Mobile
import org.json.JSONObject

/** The apps of the phone: their names and pictures. */
object Apps {
    class One(val id: String, val label: String, val isSystem: Boolean)

    private val pictures = LruCache<String, Drawable>(200)
    private val labels = HashMap<String, String?>()

    /** All apps that can use the internet, without Feno. Slow: not for the main thread. */
    fun all(): List<One> {
        val manager = Core.app.packageManager
        val windows = manager.queryIntentActivities(android.content.Intent(android.content.Intent.ACTION_MAIN).addCategory(android.content.Intent.CATEGORY_LAUNCHER), 0)
            .map { it.activityInfo.packageName }.toSet()
        @Suppress("DEPRECATION")
        return manager.getInstalledPackages(PackageManager.GET_PERMISSIONS)
            .filter { it.packageName != BuildConfig.APPLICATION_ID && it.requestedPermissions?.contains(android.Manifest.permission.INTERNET) == true }
            .mapNotNull { item ->
                val about = item.applicationInfo ?: return@mapNotNull null
                One(item.packageName, about.loadLabel(manager).toString(), about.flags and ApplicationInfo.FLAG_SYSTEM != 0 && item.packageName !in windows)
            }
            .sortedBy { it.label.lowercase() }
    }

    /** The name of an app, or nothing when it is not on the phone. */
    fun label(id: String): String? = labels.getOrPut(id) {
        runCatching { Core.app.packageManager.let { it.getApplicationInfo(id, 0).loadLabel(it).toString() } }.getOrNull()
    }

    fun forget() = labels.clear()

    /** Puts the picture of the app into the view, a moment later if it has to be loaded. */
    fun picture(id: String, view: ImageView, otherwise: Drawable) {
        view.tag = id
        pictures[id]?.let { return view.setImageDrawable(it) }
        view.setImageDrawable(otherwise)
        Core.background({ Core.app.packageManager.getApplicationIcon(id) }) { result ->
            val picture = result.getOrNull() ?: return@background
            pictures.put(id, picture)
            if (view.tag == id) view.setImageDrawable(picture)
        }
    }
}

/** The name of an app that a list or the journal shows. */
fun appName(id: String) = Apps.label(id) ?: id

fun siteName(value: String) = value.substringAfter(':')
fun siteKind(value: String) = when (value.substringBefore(':')) {
    "domain" -> "Только этот адрес"
    "domain_suffix" -> "Вместе с поддоменами"
    else -> if ('/' in value) "Подсеть" else "Адрес"
}

/** «Через VPN» and «Без VPN»: the apps and sites that the user has put there. */
@SuppressLint("ViewConstructor")
class ListsPage(activity: MainActivity, private val isDirect: Boolean) : Page(activity) {
    private val c = kit.colors
    private val lists = if (isDirect) Store.direct else Store.proxy
    private val others = if (isDirect) Store.proxy else Store.direct
    private var isSites = false
    private val kind = Segments(kit, listOf(Glyph.Apps to "Приложения", Glyph.Globe to "Сайты"), 0) { showKind(it == 1) }
    private val scope = Segments(kit, listOf(null to "Все", null to "Выбранные"), 0) { setScope(it == 1) }
    private val hint = kit.text("", 14, c.muted)
    private val rules = kit.button("Правила провайдера", glyph = Glyph.Shield) { ProviderSheet(activity).show() }
    private val add = kit.button("", main = true, glyph = Glyph.Plus) { if (isSites) addSites() else addApps() }
    private val count = kit.text("", 14, c.muted)
    private val disableAll = kit.button("Выключить все") {
        val enable = entries.none { it.on }
        entries.forEach { it.on = enable }
        changed()
    }
    private val deleteAll = kit.iconButton(Glyph.Trash, "Удалить все", c.bad) {
        val target = entries
        val title = if (isSites) "Удалить все сайты?" else "Удалить все приложения?"
        Sheet.ask(activity, title, "Будут удалены все записи этой вкладки.", "Удалить") {
            target.clear()
            changed()
        }
    }
    private val empty = kit.column()
    private val adapter = Entries()
    private val entries get() = if (isSites) lists.sites else lists.apps

    override val view: View = kit.column()

    init {
        val card = kit.card()
        card.addView(if (isDirect) kit.text("Исключения", 16, bold = true) else hint.at(top = 0))
        if (isDirect) card.addView(hint.at(top = 9))
        card.addView(rules.at(top = 11))
        val header = kit.column(
            kind.at(top = 10), scope.at(top = 8).apply { if (isDirect) visibility = View.GONE },
            card.at(top = 8), add.at(top = 10),
            kit.row(kit.text("Список", 18, bold = true), count.at(0, WRAP, 1f, start = 8), disableAll.at(WRAP, WRAP, start = 4), deleteAll).at(top = 18, start = 4, bottom = 6), empty,
        )
        header.setPadding(kit.dp(16), 0, kit.dp(16), 0)
        val list = ListView(activity).apply {
            addHeaderView(header, null, false)
            divider = null
            selector = android.graphics.drawable.ColorDrawable(Color.TRANSPARENT)
            clipToPadding = false
            setPadding(0, 0, 0, kit.dp(12))
            adapter = this@ListsPage.adapter
            itemsCanFocus = true
        }
        (view as LinearLayout).apply {
            addView(list, LinearLayout.LayoutParams(MATCH, 0, 1f))
        }
    }

    override fun appear() {
        Apps.forget()
        refresh()
    }

    override fun refresh() {
        val from = Store.shown()
        val isOnly = Store.isOnlySelected()
        scope.chosen = if (Store.onlySelected) 1 else 0
        val hasRules = ProviderSheet.rulesOf(from).isNotEmpty()
        rules.visibility = if (hasRules) View.VISIBLE else View.GONE
        var words = when {
            isDirect -> "Эти приложения и сайты всегда подключаются напрямую, даже если они есть в списке «Через VPN» или в правилах провайдера."
            isOnly -> "Только выбранные приложения и сайты идут через VPN. Остальные подключаются напрямую."
            Store.onlySelected -> "Пока ничего не выбрано, VPN работает для всех. Включите приложение или сайт, чтобы ограничить VPN списком."
            else -> "Весь трафик идёт через VPN, кроме исключений из раздела «Без VPN»."
        }
        if (hasRules) words += when {
            isDirect || !isOnly -> " Также действуют правила провайдера."
            isSites -> " Сайты из этого списка важнее правил провайдера, для остальных действуют его правила."
            else -> " Внутри этих приложений действуют и правила провайдера: например, сайты, которые он пускает напрямую."
        }
        hint.text = words
        add.text = if (isSites) "Добавить сайты" else "Выбрать приложения"
        val on = entries.count { it.on }
        disableAll.visibility = if (entries.isEmpty()) View.GONE else View.VISIBLE
        deleteAll.visibility = disableAll.visibility
        disableAll.text = if (on > 0) "Выключить все" else "Включить все"
        count.text = if (entries.isEmpty()) "" else "включено $on из ${entries.size}"
        empty.removeAllViews()
        if (entries.isEmpty()) {
            empty.addView(kit.text(if (isSites) "Сайтов пока нет" else "Приложений пока нет", 16, bold = true).apply { gravity = Gravity.CENTER }.at(top = 18))
            val what = if (isDirect) "Добавьте исключение, чтобы подключаться без VPN." else "Добавьте сюда приложения или сайты для подключения через VPN."
            empty.addView(kit.text(what, 14, c.muted).apply { gravity = Gravity.CENTER }.at(top = 4))
        }
        adapter.notifyDataSetChanged()
    }

    private fun showKind(sites: Boolean) {
        isSites = sites
        kind.chosen = if (sites) 1 else 0
        refresh()
    }

    private fun changed() {
        Store.save()
        Tunnel.apply()
        refresh()
    }

    private fun setScope(only: Boolean) {
        Store.onlySelected = only
        changed()
    }

    private fun addEntries(target: MutableList<Entry>, values: Collection<String>) {
        val existing = target.mapTo(HashSet()) { it.value }
        if (!target.addAll(values.filter { existing.add(it) }.map { Entry(it, true) })) return
        changed()
    }

    private fun addApps() = AppPicker(activity, if (isDirect) "Что пускать без VPN?" else "Что пускать через VPN?", lists.apps.associate { it.value to it.on }) { chosen ->
        addEntries(lists.apps, chosen)
    }.show()

    private fun addSites() = Sheet(activity, "Добавить сайты").apply {
        val field = kit.input("example.com\nМожно вставить сразу много, по одному на строку. Подойдут ссылки и IP-адреса.", "Адреса сайтов, по одному на строку", 4)
        val exact = Toggle(kit, false) {}
        exact.contentDescription = "Без поддоменов"
        val problem = kit.text("", 14, c.bad)
        problem.visibility = View.GONE
        content.addView(field)
        val words = kit.column(kit.text("Без поддоменов", 15), kit.text("Только сам адрес: example.com без mail.example.com", 13, c.muted))
        content.addView(kit.row(words.at(0, WRAP, 1f, end = 12), exact).at(top = 12))
        finish(problem.at(top = 10))
        answers("Добавить") {
            val lines = field.text.toString().split('\n', ',', ' ').map { it.trim() }.filter { it.isNotEmpty() }
            val found = ArrayList<String>()
            for (line in lines) {
                val site = runCatching { Mobile.readSite(line, exact.isChecked) }.getOrNull()
                if (site == null) {
                    problem.text = "«$line» не похоже на адрес сайта. Подойдёт example.com, ссылка или IP-адрес."
                    problem.visibility = View.VISIBLE
                    return@answers
                }
                found += site
            }
            if (found.isEmpty()) {
                problem.text = "Сначала впишите, что добавить."
                problem.visibility = View.VISIBLE
                return@answers
            }
            dismiss()
            addEntries(lists.sites, found)
        }
        show()
        field.showKeyboard()
    }

    private inner class Entries : BaseAdapter() {
        override fun getCount() = entries.size
        override fun getItem(place: Int) = entries[place]
        override fun getItemId(place: Int) = place.toLong()
        override fun getView(place: Int, old: View?, parent: ViewGroup): View = (old as? Row ?: Row()).also { it.show(entries[place]) }
    }

    private inner class Row : LinearLayout(activity) {
        private val picture = ImageView(activity)
        private val label = kit.text("", 15, bold = true, lines = 1)
        private val detail = kit.text("", 13, c.muted, lines = 2)
        private var entry: Entry? = null
        private val toggle = Toggle(kit, false) { on ->
            entry?.on = on
            changed()
        }

        init {
            gravity = Gravity.CENTER_VERTICAL
            minimumHeight = kit.dp(60)
            setPadding(kit.dp(20), kit.dp(4), kit.dp(10), kit.dp(4))
            addView(picture, LayoutParams(kit.dp(36), kit.dp(36)))
            addView(kit.column(label, detail), LayoutParams(0, WRAP, 1f).apply { setMargins(kit.dp(12), 0, kit.dp(10), 0) })
            addView(toggle)
            addView(kit.iconButton(Glyph.Trash, "Убрать из списка", c.faint) { remove() })
        }

        fun show(entry: Entry) {
            this.entry = entry
            val value = entry.value
            val isTwice = entry.on && (if (isSites) others.sites else others.apps).any { it.value == value && it.on }
            if (isSites) {
                picture.tag = null
                picture.setImageDrawable(kit.icon(Glyph.Globe, c.accentText))
                label.text = siteName(value)
                detail.text = siteKind(value)
            } else {
                val name = Apps.label(value)
                Apps.picture(value, picture, kit.icon(Glyph.Apps, c.faint, 24))
                label.text = name ?: value
                detail.text = if (name == null) "Нет на этом телефоне" else value
            }
            detail.setTextColor(if (isTwice) c.fair else c.muted)
            if (isTwice) detail.text = if (isDirect) "Есть и в «Через VPN», но действует «Без VPN»" else "Идёт без VPN: есть и в списке «Без VPN»"
            toggle.contentDescription = label.text
            toggle.show(entry.on)
            alpha = if (entry.on) 1f else 0.65f
        }

        private fun remove() {
            entries.remove(entry ?: return)
            changed()
        }
    }
}

/** Chooses among the apps of the phone. */
@SuppressLint("ViewConstructor")
class AppPicker(main: MainActivity, title: String, private val already: Map<String, Boolean>, private val done: (Set<String>) -> Unit) : Sheet(main, title) {
    private val search = kit.input("Найти приложение")
    private val list = ListView(main)
    private val status = kit.text("Ищем приложения…", 14, kit.colors.muted)
    private val system = Toggle(kit, false) { refresh() }
    private val chosen = LinkedHashSet<String>()
    private val yes = kit.button("Добавить", main = true) {
        dismiss()
        done(chosen)
    }
    private var all: List<Apps.One> = emptyList()
    private var shown: List<Apps.One> = emptyList()
    private val adapter = object : BaseAdapter() {
        override fun getCount() = shown.size
        override fun getItem(place: Int) = shown[place]
        override fun getItemId(place: Int) = place.toLong()
        override fun getView(place: Int, old: View?, parent: ViewGroup): View = (old as? Row ?: Row()).also { it.show(shown[place]) }
    }

    init {
        content.addView(search)
        content.addView(kit.row(status.at(0, WRAP, 1f), kit.text("Системные", 14, kit.colors.muted).at(WRAP, WRAP, end = 8), system).at(top = 10, bottom = 4))
        system.contentDescription = "Показывать системные"
        list.apply {
            divider = null
            selector = android.graphics.drawable.ColorDrawable(Color.TRANSPARENT)
            adapter = this@AppPicker.adapter
        }
        fill(list, 0.5f)
        finish(kit.row(kit.button("Отмена") { dismiss() }.at(0, WRAP, 1f, end = 5), yes.at(0, WRAP, 1f, start = 5)).at(top = 10))
        search.addTextChangedListener(object : TextWatcher {
            override fun afterTextChanged(text: Editable) = refresh()
            override fun beforeTextChanged(text: CharSequence, a: Int, b: Int, c: Int) {}
            override fun onTextChanged(text: CharSequence, a: Int, b: Int, c: Int) {}
        })
        refresh()
        Core.background({ Apps.all() }) { result ->
            all = result.getOrDefault(emptyList())
            refresh()
        }
    }

    private fun refresh() {
        val wanted = search.text.toString().trim().lowercase()
        shown = all.filter { app ->
            (wanted.isEmpty() || wanted in app.label.lowercase() || wanted in app.id) &&
                (system.isChecked || !app.isSystem || app.id in chosen || app.id in already || wanted.length > 2)
        }
        status.text = if (all.isEmpty()) "Ищем приложения…" else "Найдено: ${shown.size}"
        yes.text = if (chosen.isEmpty()) "Добавить" else "Добавить: ${chosen.size}"
        yes.isEnabled = chosen.isNotEmpty()
        yes.alpha = if (chosen.isEmpty()) 0.5f else 1f
        adapter.notifyDataSetChanged()
    }

    private inner class Row : LinearLayout(activity) {
        private val picture = ImageView(activity)
        private val label = kit.text("", 15, bold = true, lines = 1)
        private val detail = kit.text("", 12.5f, kit.colors.muted, lines = 1)
        private val mark = ImageView(activity).apply { scaleType = ImageView.ScaleType.CENTER }

        init {
            gravity = Gravity.CENTER_VERTICAL
            minimumHeight = kit.dp(56)
            setPadding(kit.dp(6), kit.dp(4), kit.dp(8), kit.dp(4))
            isFocusable = true
            background = kit.pressable(Color.TRANSPARENT, 12)
            addView(picture, LayoutParams(kit.dp(36), kit.dp(36)))
            addView(kit.column(label, detail), LayoutParams(0, WRAP, 1f).apply { setMargins(kit.dp(12), 0, kit.dp(10), 0) })
            addView(mark, LayoutParams(kit.dp(24), kit.dp(24)))
        }

        fun show(app: Apps.One) {
            Apps.picture(app.id, picture, kit.icon(Glyph.Apps, kit.colors.faint, 24))
            label.text = app.label
            val saved = already[app.id]
            val status = when (saved) {
                true -> "Уже добавлено"
                false -> "В списке · выключено"
                null -> null
            }
            detail.text = if (status == null) app.id else "$status · ${app.id}"
            val isChosen = saved != null || app.id in chosen
            mark.background = if (isChosen) kit.shape(kit.colors.accent, 7) else kit.shape(Color.TRANSPARENT, 7, kit.colors.strokeStrong)
            mark.setImageDrawable(if (isChosen) kit.icon(Glyph.Check, kit.colors.onAccent, 18) else null)
            isSelected = isChosen
            contentDescription = app.label + when {
                status != null -> ", $status"
                isChosen -> ", выбрано"
                else -> ""
            }
            isEnabled = saved == null
            if (saved != null) {
                setOnClickListener(null)
                isClickable = false
                return
            }
            setOnClickListener {
                if (!chosen.remove(app.id)) chosen += app.id
                refresh()
            }
        }
    }
}

/** What the provider wants to go which way. */
@SuppressLint("ViewConstructor")
class ProviderSheet(main: MainActivity) : Sheet(main, "Правила провайдера") {
    init {
        val from = Store.shown()
        say("Действуют вместе с вашими списками. Важнее всего «Без VPN», потом ваши сайты из «Через VPN», потом эти правила. Проверяются сверху вниз.")
        val lines = ArrayList<Pair<String, String>>()
        for (rule in rulesOf(from)) {
            val way = when (rule.optString("to")) {
                "direct" -> "Напрямую"
                "proxy" -> "Через VPN"
                else -> "Блокировка"
            }
            for ((name, about) in listOf(
                "suffix" to "вместе с поддоменами", "domain" to "только этот адрес", "keyword" to "если есть в адресе", "regex" to "шаблон",
                "ip" to "адреса", "sets" to "готовый список сайтов или адресов",
            )) for (value in rule.strings(name)) lines += value to "$way · $about"
            if (rule.optBoolean("private")) lines += "Домашняя сеть" to way
        }
        val list = ListView(main).apply {
            divider = null
            selector = android.graphics.drawable.ColorDrawable(Color.TRANSPARENT)
            adapter = object : BaseAdapter() {
                override fun getCount() = lines.size
                override fun getItem(place: Int) = lines[place]
                override fun getItemId(place: Int) = place.toLong()
                override fun getView(place: Int, old: View?, parent: ViewGroup): View {
                    val row = old as? LinearLayout ?: kit.column(kit.text("", 15, bold = true, lines = 1), kit.text("", 13, kit.colors.muted)).apply { setPadding(kit.dp(4), kit.dp(7), kit.dp(4), kit.dp(7)) }
                    (row.getChildAt(0) as TextView).text = lines[place].first
                    (row.getChildAt(1) as TextView).text = lines[place].second
                    return row
                }
            }
        }
        fill(list, 0.5f)
        finish(kit.button("Закрыть") { dismiss() }.at(top = 10))
    }

    companion object {
        /** Those of the chosen server come first, as in the engine. */
        fun rulesOf(from: Subscription?): List<JSONObject> {
            if (from == null) return emptyList()
            val server = Store.selectedServer()?.takeIf { Store.selectedFrom == from.id } ?: from.servers.firstOrNull()
            return server?.json?.objects("rules").orEmpty() + from.routing?.objects("rules").orEmpty()
        }
    }
}
