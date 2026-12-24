// FenOsa · 2026-12-24 · GPL-3.0
package io.github.fenixosa67.feno

import android.content.Context
import android.graphics.Bitmap
import android.graphics.BitmapShader
import android.graphics.Canvas
import android.graphics.Color
import android.graphics.Paint
import android.graphics.Rect
import android.graphics.RectF
import android.graphics.Shader
import android.graphics.Typeface
import android.util.LruCache
import java.util.Locale

/** Finds the country of a server by its name, as src/ui/fenosa/Flags.cpp does. */
object Flags {
    private val names = HashMap<String, String>()
    private val codes = HashSet<String>()
    private var maxWords = 1
    private var font: Typeface? = null
    private val pictures = LruCache<String, Bitmap>(128)

    fun load(context: Context) {
        context.assets.open("places.tsv").bufferedReader().forEachLine { line ->
            val fields = line.trim().split('\t')
            if (fields.size >= 2) {
                codes += fields[0]
                for (field in fields.drop(1)) {
                    val parts = words(field)
                    maxWords = maxOf(maxWords, parts.size)
                    names[parts.joinToString(" ")] = fields[0]
                }
            }
        }
        font = runCatching { Typeface.createFromAsset(context.assets, "NotoColorEmoji.ttf") }.getOrNull()
    }

    private val separators = Regex("[^\\p{L}]+")
    private val emoji = Regex("[\uD83C\uDDE6-\uD83C\uDDFF]{2}") // whole letters: Android does not find the half of one
    private val tags = Regex("(?<![\\p{L}\\p{N}])([a-zA-Z]{2})(?!\\p{L})")

    private fun words(text: String) = text.lowercase(Locale.ROOT).replace('ё', 'е').split(separators).filter { it.isNotEmpty() }

    /** The two letters of the country, or nothing. */
    fun of(name: String): String {
        emoji.find(name)?.let { found -> return "${'A' + (found.value[1].code - 0xDDE6)}${'A' + (found.value[3].code - 0xDDE6)}" }
        val tokens = words(name)
        for (i in tokens.indices) {
            var best: String? = null
            for (j in i until minOf(tokens.size, i + maxWords)) best = names[tokens.subList(i, j + 1).joinToString(" ")] ?: best
            if (best != null) return best
        }
        // Short words of ordinary text ("in", "no", "to") are not countries; small letters count only in tags like [de] or nl-2.
        for (match in tags.findAll(name)) {
            val code = match.groupValues[1]
            val start = match.range.first
            val end = match.range.last + 1
            val isTag = start > 0 && name[start - 1] == '[' ||
                start == 0 && (end == name.length || name[end].isDigit() || name[end] == '-' || name[end] == '_')
            if (code != code.uppercase(Locale.ROOT) && !isTag) continue
            val upper = code.uppercase(Locale.ROOT)
            if (upper == "UK") return "GB"
            if (upper in codes) return upper
        }
        return ""
    }

    /** The name without the flag in front of it: the flag is drawn on its own. */
    fun without(name: String) = name.replace(emoji, "").trim().trim('|', '-', '·', ' ').trim()

    /** A flag with round corners. */
    fun picture(code: String, width: Int, height: Int): Bitmap? {
        val face = font ?: return null
        if (code.length != 2) return null
        val key = "$code:$width"
        pictures[key]?.let { return it }
        val text = code.map { "\uD83C" + ('\uDDE6' + (it - 'A')) }.joinToString("")
        val paint = Paint(Paint.ANTI_ALIAS_FLAG or Paint.FILTER_BITMAP_FLAG).apply {
            typeface = face
            textSize = 100f
        }
        val sheet = Bitmap.createBitmap(200, 160, Bitmap.Config.ARGB_8888)
        Canvas(sheet).drawText(text, 20f, 120f, paint)
        // The font leaves room around the flag; keep what was drawn.
        val pixels = IntArray(200 * 160)
        sheet.getPixels(pixels, 0, 200, 0, 0, 200, 160)
        val ink = Rect(200, 160, -1, -1)
        for (y in 0 until 160) for (x in 0 until 200) if (Color.alpha(pixels[y * 200 + x]) >= 128) {
            ink.left = minOf(ink.left, x)
            ink.right = maxOf(ink.right, x)
            ink.top = minOf(ink.top, y)
            ink.bottom = maxOf(ink.bottom, y)
        }
        if (ink.right - ink.left < 20 || ink.bottom - ink.top < 20) return null
        val flat = Bitmap.createScaledBitmap(
            Bitmap.createBitmap(sheet, ink.left + 1, ink.top + 1, ink.width() - 1, ink.height() - 1), width, height, true,
        )
        val result = Bitmap.createBitmap(width, height, Bitmap.Config.ARGB_8888)
        val brush = Paint(Paint.ANTI_ALIAS_FLAG).apply { shader = BitmapShader(flat, Shader.TileMode.CLAMP, Shader.TileMode.CLAMP) }
        Canvas(result).drawRoundRect(RectF(0f, 0f, width.toFloat(), height.toFloat()), height * 0.22f, height * 0.22f, brush)
        pictures.put(key, result)
        return result
    }
}
