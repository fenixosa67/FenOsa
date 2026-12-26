// FenOsa · 2026-12-24 · GPL-3.0
package io.github.fenixosa67.feno

import android.content.Context
import android.content.res.Configuration
import android.graphics.Canvas
import android.graphics.Color
import android.graphics.ColorFilter
import android.graphics.Paint
import android.graphics.Path
import android.graphics.PixelFormat
import android.graphics.RectF
import android.graphics.drawable.Drawable
import kotlin.math.PI
import kotlin.math.abs
import kotlin.math.atan2
import kotlin.math.hypot
import kotlin.math.sqrt

/** The colours of the desktop version, see src/ui/fenosa/Style.cpp. */
class Palette(
    val dark: Boolean, window: String, side: String, surface: String, raised: String, hover: String, stroke: String, strokeStrong: String,
    text: String, muted: String, faint: String, accent: String, accentText: String, onAccent: String, accentSoft: String,
    good: String, fair: String, slow: String, bad: String, heart: String, linked: String,
) {
    val window = Color.parseColor(window)
    val side = Color.parseColor(side)
    val surface = Color.parseColor(surface)
    val raised = Color.parseColor(raised)
    val hover = Color.parseColor(hover)
    val stroke = Color.parseColor(stroke)
    val strokeStrong = Color.parseColor(strokeStrong)
    val text = Color.parseColor(text)
    val muted = Color.parseColor(muted)
    val faint = Color.parseColor(faint)
    val accent = Color.parseColor(accent)
    val accentText = Color.parseColor(accentText)
    val onAccent = Color.parseColor(onAccent)
    val accentSoft = Color.parseColor(accentSoft)
    val good = Color.parseColor(good)
    val fair = Color.parseColor(fair)
    val slow = Color.parseColor(slow)
    val bad = Color.parseColor(bad)
    val heart = Color.parseColor(heart)
    val linked = Color.parseColor(linked) // «Подключено», beside the green button

    companion object {
        private val night = Palette(
            true, "#101320", "#0e1120", "#191d2d", "#23293e", "#2e354e", "#2b3249", "#424e6b", "#f3f5ff", "#afbad1", "#919fbc",
            "#aca6ff", "#c5bfff", "#17153a", "#302d58", "#81ceff", "#f4c56d", "#ffaa78", "#ff929d", "#ff91b5", "#62d99c",
        )
        private val day = Palette(
            false, "#f5f7fd", "#eff2fc", "#ffffff", "#f0f3fb", "#e6eafa", "#dee4f2", "#bac5dd", "#182039", "#52607b", "#66728c",
            "#5146df", "#4539c9", "#ffffff", "#e5e6ff", "#2062af", "#905d09", "#b14a13", "#c12f49", "#c53567", "#14794a",
        )

        fun of(context: Context): Palette = when (Store.theme) {
            "dark" -> night
            "light" -> day
            else -> {
                val mode = context.applicationContext.resources.configuration.uiMode and Configuration.UI_MODE_NIGHT_MASK
                if (mode == Configuration.UI_MODE_NIGHT_YES) night else day
            }
        }
    }
}

fun withAlpha(color: Int, share: Float): Int = Color.argb((255 * share).toInt(), Color.red(color), Color.green(color), Color.blue(color))

/** The icons of the desktop version: 24 × 24, lines with round ends, some with filled parts. */
enum class Glyph(line: String?, fill: String? = null) {
    Power("M12 3.5V11.5 M7.2 6.6A7.6 7.6 0 1 0 16.8 6.6"),
    Plug("M9 3.5V8 M15 3.5V8 M6.5 8H17.5V11.5A5.5 5.5 0 0 1 6.5 11.5Z M12 17V20.5"),
    Apps(
        "M4.5 6.5A2 2 0 0 1 6.5 4.5H8.5A2 2 0 0 1 10.5 6.5V8.5A2 2 0 0 1 8.5 10.5H6.5A2 2 0 0 1 4.5 8.5Z " +
            "M13.5 6.5A2 2 0 0 1 15.5 4.5H17.5A2 2 0 0 1 19.5 6.5V8.5A2 2 0 0 1 17.5 10.5H15.5A2 2 0 0 1 13.5 8.5Z " +
            "M4.5 15.5A2 2 0 0 1 6.5 13.5H8.5A2 2 0 0 1 10.5 15.5V17.5A2 2 0 0 1 8.5 19.5H6.5A2 2 0 0 1 4.5 17.5Z " +
            "M16.5 13.5V19.5 M13.5 16.5H19.5",
    ),
    Globe(
        "M20 12A8 8 0 1 1 4 12A8 8 0 1 1 20 12Z M4.4 9.5H19.6 M4.4 14.5H19.6 " +
            "M12 4C9.6 6.2 8.6 9 8.6 12S9.6 17.8 12 20 M12 4C14.4 6.2 15.4 9 15.4 12S14.4 17.8 12 20",
    ),
    Shield("M12 3.5L18.8 6V11.4C18.8 15.6 16 18.8 12 20.5C8 18.8 5.2 15.6 5.2 11.4V6Z M9 11.9L11.2 14L15.2 9.9"),
    Sliders(
        "M4 7H13 M17.5 7H20 M4 17H6.5 M11 17H20 M17.4 7A2.2 2.2 0 1 1 13 7A2.2 2.2 0 1 1 17.4 7Z " +
            "M11 17A2.2 2.2 0 1 1 6.6 17A2.2 2.2 0 1 1 11 17Z",
    ),
    Refresh("M19.4 10.2A7.6 7.6 0 0 0 5.6 8 M5.2 4.4V8.3H9.1 M4.6 13.8A7.6 7.6 0 0 0 18.4 16 M18.8 19.6V15.7H14.9"),
    Pulse("M3.5 12.5H7.2L9.8 5.5L14 18.5L16.6 12.5H20.5"),
    Signal(
        null,
        "M3.4 16A1.4 1.4 0 0 1 6.2 16V18.2A1.4 1.4 0 0 1 3.4 18.2Z M8.2 12.6A1.4 1.4 0 0 1 11 12.6V18.2A1.4 1.4 0 0 1 8.2 18.2Z " +
            "M13 9.2A1.4 1.4 0 0 1 15.8 9.2V18.2A1.4 1.4 0 0 1 13 18.2Z M17.8 5.8A1.4 1.4 0 0 1 20.6 5.8V18.2A1.4 1.4 0 0 1 17.8 18.2Z",
    ),
    Gauge("M5.6 18.2A8.5 8.5 0 1 1 18.4 18.2 M12 13.4L15.8 8.6 M13.4 13.6A1.4 1.4 0 1 1 10.6 13.6A1.4 1.4 0 1 1 13.4 13.6Z"),
    Plus("M12 5V19 M5 12H19"),
    Heart("M12 19.6C7 16 4 13 4 9.4A4.2 4.2 0 0 1 12 7.6A4.2 4.2 0 0 1 20 9.4C20 13 17 16 12 19.6Z"),
    HeartFull(
        "M12 19.6C7 16 4 13 4 9.4A4.2 4.2 0 0 1 12 7.6A4.2 4.2 0 0 1 20 9.4C20 13 17 16 12 19.6Z",
        "M12 19.6C7 16 4 13 4 9.4A4.2 4.2 0 0 1 12 7.6A4.2 4.2 0 0 1 20 9.4C20 13 17 16 12 19.6Z",
    ),
    Search("M16.6 10.8A5.8 5.8 0 1 1 5 10.8A5.8 5.8 0 1 1 16.6 10.8Z M15.2 15.2L19.5 19.5"),
    Close("M6.5 6.5L17.5 17.5 M17.5 6.5L6.5 17.5"),
    Down("M7 10L12 15L17 10"),
    Next("M10 7L15 12L10 17"),
    Back("M11 6L5 12L11 18 M5 12H19"),
    Check("M5 12.6L10 17.4L19 7.4"),
    Moon("M19.6 14.2A8 8 0 1 1 9.8 4.4A6.4 6.4 0 0 0 19.6 14.2Z"),
    ArrowDown("M12 5V18.5 M6.5 13L12 18.5L17.5 13"),
    ArrowUp("M12 19V5.5 M6.5 11L12 5.5L17.5 11"),
    Lock("M6 12.5A2 2 0 0 1 8 10.5H16A2 2 0 0 1 18 12.5V17.5A2 2 0 0 1 16 19.5H8A2 2 0 0 1 6 17.5Z M8.6 10.5V8A3.4 3.4 0 0 1 15.4 8V10.5"),
    Trash("M5 7H19 M9.5 7V4.8H14.5V7 M7 7L7.8 18A1.6 1.6 0 0 0 9.4 19.5H14.6A1.6 1.6 0 0 0 16.2 18L17 7 M10.4 10.6V15.8 M13.6 10.6V15.8"),
    Clock("M20 12A8 8 0 1 1 4 12A8 8 0 1 1 20 12Z M12 7.5V12.2L15.2 14"),
    Lan("M9.5 4.5H14.5V9H9.5Z M4 15H9V19.5H4Z M15 15H20V19.5H15Z M12 9V12 M6.5 15V12H17.5V15"),
    Block("M20 12A8 8 0 1 1 4 12A8 8 0 1 1 20 12Z M6.4 6.4L17.6 17.6"),
    Bolt("M13 3.5L6 13.2H11.4L10.6 20.5L18 10.6H12.4Z"),
    Sort("M7.5 5V18.5 M4.5 15.5L7.5 18.5L10.5 15.5 M13.5 7H20 M13.5 12H18 M13.5 17H16"),
    Dots(
        null,
        "M7.4 12A1.5 1.5 0 1 1 4.4 12A1.5 1.5 0 1 1 7.4 12Z M13.5 12A1.5 1.5 0 1 1 10.5 12A1.5 1.5 0 1 1 13.5 12Z " +
            "M19.6 12A1.5 1.5 0 1 1 16.6 12A1.5 1.5 0 1 1 19.6 12Z",
    ),
    Folder("M4 7.5A2 2 0 0 1 6 5.5H9.5L11.5 8H18A2 2 0 0 1 20 10V16.5A2 2 0 0 1 18 18.5H6A2 2 0 0 1 4 16.5Z"),
    Link(
        "M10.2 13.8A3.6 3.6 0 0 0 15.3 13.8L18.4 10.7A3.6 3.6 0 0 0 13.3 5.6L12 6.9 " +
            "M13.8 10.2A3.6 3.6 0 0 0 8.7 10.2L5.6 13.3A3.6 3.6 0 0 0 10.7 18.4L12 17.1",
    ),
    Warning("M12 4.6L20.4 19H3.6Z M12 10V14", "M13 16.4A1 1 0 1 1 11 16.4A1 1 0 1 1 13 16.4Z"),
    Info("M20 12A8 8 0 1 1 4 12A8 8 0 1 1 20 12Z M12 11.2V16", "M13.1 8.3A1.1 1.1 0 1 1 10.9 8.3A1.1 1.1 0 1 1 13.1 8.3Z"),
    Edit("M5 19L5.8 15.4L15.6 5.6A1.9 1.9 0 0 1 18.4 8.4L8.6 18.2Z M13.8 7.4L16.6 10.2"),
    Device("M6 6.5A1.5 1.5 0 0 1 7.5 5H16.5A1.5 1.5 0 0 1 18 6.5V14.5H6Z M3.5 17.5H20.5"),
    Drop("M12 4C15.4 8 17.4 10.9 17.4 13.9A5.4 5.4 0 0 1 6.6 13.9C6.6 10.9 8.6 8 12 4Z");

    val line: Path? by lazy { line?.let { PathReader(it).read() } }
    val fill: Path? by lazy { fill?.let { PathReader(it).read() } }
}

/** Reads the subset that the artwork above uses: M L H V C S A Z, all absolute, arcs of circles only. */
private class PathReader(private val text: String) {
    private var at = 0

    private fun skip() {
        while (at < text.length && (text[at] == ' ' || text[at] == ',')) at++
    }

    private fun isNumber(): Boolean {
        skip()
        return at < text.length && (text[at].isDigit() || text[at] == '-' || text[at] == '.')
    }

    private fun next(): Float {
        skip()
        val from = at
        if (text[at] == '-') at++
        while (at < text.length && (text[at].isDigit() || text[at] == '.')) at++
        return text.substring(from, at).toFloat()
    }

    fun read(): Path {
        val path = Path()
        var x = 0f
        var y = 0f
        var startX = 0f
        var startY = 0f
        var bendX = 0f
        var bendY = 0f
        while (true) {
            skip()
            if (at >= text.length) return path
            val command = text[at++]
            if (command == 'Z') {
                path.close()
                x = startX
                y = startY
                continue
            }
            do {
                when (command) {
                    'M' -> {
                        x = next(); y = next()
                        startX = x; startY = y
                        path.moveTo(x, y)
                    }
                    'L' -> { x = next(); y = next(); path.lineTo(x, y) }
                    'H' -> { x = next(); path.lineTo(x, y) }
                    'V' -> { y = next(); path.lineTo(x, y) }
                    'C', 'S' -> {
                        val firstX = if (command == 'C') next() else 2 * x - bendX
                        val firstY = if (command == 'C') next() else 2 * y - bendY
                        bendX = next(); bendY = next()
                        x = next(); y = next()
                        path.cubicTo(firstX, firstY, bendX, bendY, x, y)
                    }
                    'A' -> {
                        val radius = next()
                        next(); next() // the other radius is the same, and a circle has no rotation
                        val large = next() != 0f
                        val sweep = next() != 0f
                        val toX = next()
                        val toY = next()
                        arc(path, x, y, toX, toY, radius, large, sweep)
                        x = toX; y = toY
                    }
                    else -> error("unknown command $command")
                }
            } while (isNumber())
        }
    }

    private fun arc(path: Path, x: Float, y: Float, toX: Float, toY: Float, wanted: Float, large: Boolean, sweep: Boolean) {
        val half = hypot(toX - x, toY - y) / 2
        if (half == 0f) return
        val radius = maxOf(wanted, half)
        val rise = sqrt(maxOf(0f, radius * radius - half * half)) * if (large == sweep) -1 else 1
        val centreX = (x + toX) / 2 - rise * (toY - y) / (2 * half)
        val centreY = (y + toY) / 2 + rise * (toX - x) / (2 * half)
        fun angle(px: Float, py: Float) = (atan2((py - centreY).toDouble(), (px - centreX).toDouble()) * 180 / PI).toFloat()
        val from = angle(x, y)
        var turn = angle(toX, toY) - from
        if (sweep && turn <= 0) turn += 360
        if (!sweep && turn >= 0) turn -= 360
        if (abs(turn) >= 360) turn = if (sweep) 359.9f else -359.9f
        path.arcTo(RectF(centreX - radius, centreY - radius, centreX + radius, centreY + radius), from, turn)
    }
}

/** An icon as a drawable of the given size in pixels. */
class GlyphDrawable(private val glyph: Glyph, private val size: Int, color: Int, private val stroke: Float = 1.8f) : Drawable() {
    private val paint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
        this.color = color
        strokeCap = Paint.Cap.ROUND
        strokeJoin = Paint.Join.ROUND
        strokeWidth = stroke
    }

    override fun draw(canvas: Canvas) {
        canvas.save()
        canvas.translate(bounds.exactCenterX() - size / 2f, bounds.exactCenterY() - size / 2f)
        canvas.scale(size / 24f, size / 24f)
        glyph.fill?.let {
            paint.style = Paint.Style.FILL
            canvas.drawPath(it, paint)
        }
        glyph.line?.let {
            paint.style = Paint.Style.STROKE
            canvas.drawPath(it, paint)
        }
        canvas.restore()
    }

    override fun getIntrinsicWidth() = size
    override fun getIntrinsicHeight() = size
    override fun setAlpha(alpha: Int) {
        paint.alpha = alpha
        invalidateSelf()
    }

    override fun setColorFilter(filter: ColorFilter?) {
        paint.colorFilter = filter
        invalidateSelf()
    }

    @Deprecated("Deprecated in Java")
    override fun getOpacity() = PixelFormat.TRANSLUCENT
}
