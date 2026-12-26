// FenOsa · 2026-12-26 · GPL-3.0
package io.github.fenixosa67.feno

import android.annotation.SuppressLint
import android.content.res.ColorStateList
import android.view.Gravity
import android.view.View
import android.widget.LinearLayout
import android.widget.SeekBar

/** The settings of the engine, the same as in the desktop version: see src/ui/fenosa/SettingsPerformance.cpp. */
@SuppressLint("ViewConstructor")
class PerformanceSheet(main: MainActivity) : Sheet(main, "Производительность") {
    private val now = Store.performance
    private val usual = Performance()

    private val amount = kit.text("", 15, kit.colors.accentText, bold = true)
    private val memory = SeekBar(activity).apply {
        contentDescription = "Лимит памяти ядра"
        max = 1024 / STEP - 1
        progressTintList = ColorStateList.valueOf(kit.colors.accent)
        progressBackgroundTintList = ColorStateList.valueOf(kit.colors.strokeStrong)
        thumbTintList = ColorStateList.valueOf(kit.colors.accent)
        setPadding(kit.dp(10), kit.dp(8), kit.dp(10), kit.dp(8))
        setOnSeekBarChangeListener(object : SeekBar.OnSeekBarChangeListener {
            override fun onProgressChanged(bar: SeekBar, progress: Int, byUser: Boolean) = showAmount()
            override fun onStartTrackingTouch(bar: SeekBar) {}
            override fun onStopTrackingTouch(bar: SeekBar) {}
        })
    }
    private val free = Toggle(kit, now.isMemoryFree) { follow() }
    private val idle = Stepper("Таймаут простоя", (30..3600 step 30).toList(), now.idle) { "$it с" }
    private val tcp = Stepper("TCP соединений", LIMITS, now.tcp, ::connections)
    private val udp = Stepper("UDP соединений", LIMITS, now.udp, ::connections)
    private val sniffs = Toggle(kit, now.sniffs) {}
    private val mtu = Stepper("MTU туннеля", listOf(1280, 1380, 1420, usual.mtu), now.mtu) { if (it == usual.mtu) "Авто" else "$it" }

    init {
        say("Обычно менять это не нужно: настройки помогают на слабом телефоне и в капризной сети.")
        group(
            "Память",
            line(
                "Лимит памяти ядра", amount,
                "Мягкий лимит: ближе к нему Feno чаще освобождает память. По умолчанию 512 МБ. Если телефон закрывает Feno из-за нехватки памяти, попробуйте 128.", memory,
            ),
            line("Режим «Без лимита»", free, "Feno берёт столько памяти, сколько нужно. Если на телефоне её мало, Android может из-за этого закрыть Feno."),
        )
        group(
            "Соединения",
            line("Таймаут простоя", idle, "Через сколько закрывать соединение, по которому ничего не идёт. Из-за короткого времени могут опаздывать уведомления."),
            line("TCP соединений", tcp, "Сколько держать сразу. Сверх лимита закрываются те, что дольше всех молчат."),
            line("UDP соединений", udp, "То же для звонков, игр и QUIC."),
        )
        group(
            "Сеть",
            line("Анализ трафика", sniffs, "Sniffing: ядро узнаёт сайт и протокол по началу соединения. Без него списки сайтов и правила провайдера могут не сработать."),
            line("MTU туннеля", mtu, "Меняйте только при подвисаниях: 1420, затем 1380, затем 1280."),
        )
        finish(
            kit.row(
                kit.button("По умолчанию") { show(usual) }.at(0, WRAP, 1f, end = 5),
                kit.button("Сохранить", main = true) { save() }.at(0, WRAP, 1f, start = 5),
            ).at(top = 10),
        )
        memory.progress = now.memory / STEP - 1
        follow()
    }

    private fun connections(limit: Int) = if (limit == 0) "Без лимита" else "$limit"

    private fun showAmount() {
        amount.text = "${(memory.progress + 1) * STEP} МБ"
    }

    private fun follow() {
        showAmount()
        memory.isEnabled = !free.isChecked
        for (view in listOf(memory, amount)) view.alpha = if (free.isChecked) 0.45f else 1f
    }

    private fun show(values: Performance) {
        memory.progress = values.memory / STEP - 1
        free.show(values.isMemoryFree)
        follow()
        idle.show(values.idle)
        tcp.show(values.tcp)
        udp.show(values.udp)
        sniffs.show(values.sniffs)
        mtu.show(values.mtu)
    }

    private fun save() {
        dismiss()
        val wanted = Performance((memory.progress + 1) * STEP, free.isChecked, idle.value, tcp.value, udp.value, sniffs.isChecked, mtu.value)
        if (wanted.json().toString() == now.json().toString()) return
        Store.performance = wanted
        Store.save()
        Tunnel.apply()
    }

    private fun group(title: String, vararg lines: View) {
        content.addView(kit.text(title, 15, bold = true).at(top = 10, start = 4, bottom = 6))
        val card = kit.column().apply { background = kit.shape(kit.colors.raised, 14, kit.colors.stroke) }
        lines.forEachIndexed { index, line ->
            if (index > 0) card.addView(kit.divider(14))
            card.addView(line, LinearLayout.LayoutParams(MATCH, WRAP))
        }
        content.addView(card.at(bottom = 4))
    }

    /** The name with its control, and below them what it is for: beside a control there is no room for that on a phone. */
    private fun line(title: String, control: View, about: String, wide: View? = null): View {
        if (control is Toggle) control.contentDescription = title
        val head = kit.row(kit.text(title, 15, bold = true).at(0, WRAP, 1f, end = 10), control).apply { minimumHeight = kit.dp(40) }
        return kit.column(head).apply {
            with(kit) { pad(14, 8) }
            wide?.let { addView(it, LinearLayout.LayoutParams(MATCH, WRAP)) }
            addView(kit.text(about, 13, kit.colors.muted))
            if (control is Toggle) setOnClickListener { control.toggle() }
        }
    }

    /** «−  300 с  +» through a list of values. One from a copy that is not on the list takes its place there. */
    private inner class Stepper(name: String, values: List<Int>, current: Int, private val words: (Int) -> String) : LinearLayout(activity) {
        private val values = (values + current).distinct().sorted()
        private var place = 0
        private val amount = kit.text("", 14, bold = true, lines = 1).apply {
            gravity = Gravity.CENTER
            minWidth = kit.dp(84)
        }
        private val less = step("−", "$name: меньше", -1)
        private val more = step("+", "$name: больше", 1)
        val value get() = values[place]

        init {
            gravity = Gravity.CENTER_VERTICAL
            addView(less)
            addView(amount)
            addView(more)
            show(current)
        }

        fun show(value: Int) = go(values.indexOf(value).coerceAtLeast(0))

        private fun go(to: Int) {
            place = to.coerceIn(values.indices)
            amount.text = words(value)
            for ((button, isOn) in listOf(less to (place > 0), more to (place < values.size - 1))) {
                button.isEnabled = isOn
                button.alpha = if (isOn) 1f else 0.4f
            }
        }

        private fun step(sign: String, about: String, by: Int) = kit.text(sign, 20, bold = true).apply {
            gravity = Gravity.CENTER
            contentDescription = about
            background = kit.pressable(kit.colors.surface, 11, kit.colors.strokeStrong)
            isFocusable = true
            layoutParams = LayoutParams(kit.dp(40), kit.dp(40))
            setOnClickListener { go(place + by) }
            // Held down, it goes on by itself.
            setOnLongClickListener { button ->
                val again = object : Runnable {
                    override fun run() {
                        if (!button.isPressed || !button.isEnabled) return
                        go(place + by)
                        button.postDelayed(this, 60)
                    }
                }
                again.run()
                true
            }
        }
    }

    private companion object {
        const val STEP = 64 // MiB
        val LIMITS = (0..4096 step 64).toList()
    }
}
