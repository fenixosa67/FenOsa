// FenOsa · 2026-12-24 · GPL-3.0
package io.github.fenixosa67.feno

import android.animation.ValueAnimator
import android.annotation.SuppressLint
import android.app.Activity
import android.app.Dialog
import android.content.Context
import android.content.res.ColorStateList
import android.graphics.Canvas
import android.graphics.Color
import android.graphics.LinearGradient
import android.graphics.Paint
import android.graphics.RectF
import android.graphics.Shader
import android.graphics.Typeface
import android.graphics.drawable.Drawable
import android.graphics.drawable.GradientDrawable
import android.graphics.drawable.RippleDrawable
import android.os.Build
import android.text.InputType
import android.text.TextUtils
import android.util.TypedValue
import android.view.Gravity
import android.view.View
import android.view.ViewGroup
import android.view.Window
import android.view.WindowInsets
import android.view.WindowManager
import android.view.accessibility.AccessibilityNodeInfo
import android.view.inputmethod.InputMethodManager
import android.widget.Button
import android.widget.CompoundButton
import android.widget.EditText
import android.widget.FrameLayout
import android.widget.ImageView
import android.widget.LinearLayout
import android.widget.ScrollView
import android.widget.TextView

const val MATCH = ViewGroup.LayoutParams.MATCH_PARENT
const val WRAP = ViewGroup.LayoutParams.WRAP_CONTENT

val medium: Typeface = Typeface.create("sans-serif-medium", Typeface.NORMAL)

private fun motionAllowed() = Store.animations && (Build.VERSION.SDK_INT < 26 || ValueAnimator.areAnimatorsEnabled())

/** Builds the views of one screen in the colours of its theme. */
class Kit(val context: Context) {
    val colors = Palette.of(context)
    private val density = context.resources.displayMetrics.density

    fun dp(value: Number) = (value.toFloat() * density + 0.5f).toInt()

    fun icon(glyph: Glyph, color: Int = colors.muted, size: Int = 22) = GlyphDrawable(glyph, dp(size), color)

    fun shape(fill: Int, radius: Number = 16, stroke: Int? = null) = GradientDrawable().apply {
        setColor(fill)
        cornerRadius = dp(radius).toFloat()
        stroke?.let { setStroke(dp(1), it) }
    }

    /** The background of what can be pressed. */
    fun pressable(fill: Int, radius: Number = 12, stroke: Int? = null): Drawable =
        RippleDrawable(ColorStateList.valueOf(withAlpha(colors.accent, 0.18f)), shape(fill, radius, stroke), shape(Color.WHITE, radius))

    fun text(value: CharSequence, size: Number = 15, color: Int = colors.text, bold: Boolean = false, lines: Int = 0) = TextView(context).apply {
        text = value
        setTextSize(TypedValue.COMPLEX_UNIT_SP, size.toFloat())
        setTextColor(color)
        if (bold) typeface = medium
        if (lines > 0) {
            maxLines = lines
            ellipsize = TextUtils.TruncateAt.END
        }
    }

    fun column(vararg views: View) = LinearLayout(context).apply {
        orientation = LinearLayout.VERTICAL
        for (view in views) addView(view)
    }

    fun row(vararg views: View) = LinearLayout(context).apply {
        gravity = Gravity.CENTER_VERTICAL
        for (view in views) addView(view)
    }

    fun card(vararg views: View) = column(*views).apply {
        background = shape(colors.surface, 16, colors.stroke)
        pad(16, 14)
    }

    fun View.pad(horizontal: Number, vertical: Number) = setPadding(dp(horizontal), dp(vertical), dp(horizontal), dp(vertical))

    fun button(label: String, main: Boolean = false, glyph: Glyph? = null, action: () -> Unit): Button = CentredButton(context).apply {
        text = label
        isAllCaps = false
        typeface = medium
        stateListAnimator = null
        minHeight = 0
        minimumHeight = dp(46)
        minWidth = 0
        minimumWidth = 0
        setTextSize(TypedValue.COMPLEX_UNIT_SP, 15f)
        val color = if (main) colors.onAccent else colors.text
        setTextColor(color)
        background = if (main) pressable(colors.accent) else pressable(colors.raised, 12, colors.stroke)
        pad(16, 10)
        if (glyph != null) {
            setCompoundDrawablesWithIntrinsicBounds(icon(glyph, if (main) color else colors.accentText, 20), null, null, null)
            compoundDrawablePadding = dp(8)
            gravity = Gravity.CENTER_VERTICAL or Gravity.START
        }
        setOnClickListener { action() }
    }

    /** A button that is an icon. [about] is for those who do not see it. */
    fun iconButton(glyph: Glyph, about: String, color: Int = colors.muted, framed: Boolean = false, action: (View) -> Unit) = ImageView(context).apply {
        setImageDrawable(icon(glyph, color))
        scaleType = ImageView.ScaleType.CENTER
        contentDescription = about
        background = if (framed) pressable(colors.surface, 12, colors.stroke) else pressable(Color.TRANSPARENT, 12)
        isFocusable = true
        layoutParams = LinearLayout.LayoutParams(dp(44), dp(44))
        setOnClickListener(action)
    }

    fun image(glyph: Glyph, color: Int = colors.muted, size: Int = 22) = ImageView(context).apply { setImageDrawable(icon(glyph, color, size)) }

    /** An icon on a coloured tile, as in the settings. */
    fun tile(glyph: Glyph) = image(glyph, colors.accentText, 20).apply {
        scaleType = ImageView.ScaleType.CENTER
        background = shape(colors.accentSoft, 11)
        layoutParams = LinearLayout.LayoutParams(dp(38), dp(38))
    }

    fun input(hint: String, about: String = hint, lines: Int = 1) = EditText(context).apply {
        this.hint = hint
        contentDescription = about
        setHintTextColor(colors.faint)
        setTextColor(colors.text)
        setTextSize(TypedValue.COMPLEX_UNIT_SP, 15f)
        background = shape(colors.raised, 12, colors.strokeStrong)
        pad(14, 11)
        minimumHeight = dp(46)
        gravity = if (lines > 1) Gravity.TOP else Gravity.CENTER_VERTICAL
        inputType = InputType.TYPE_CLASS_TEXT or InputType.TYPE_TEXT_FLAG_NO_SUGGESTIONS or (if (lines > 1) InputType.TYPE_TEXT_FLAG_MULTI_LINE else InputType.TYPE_TEXT_VARIATION_URI)
        if (lines > 1) {
            minLines = lines
            maxLines = lines + 3
        } else {
            setSingleLine()
        }
        if (Build.VERSION.SDK_INT >= 26) importantForAutofill = View.IMPORTANT_FOR_AUTOFILL_NO
    }

    /** A line of the settings: icon, title, what it does, and something at the end. */
    fun setting(glyph: Glyph, title: String, about: String, end: View? = null, action: (() -> Unit)? = null) = row().apply {
        pad(14, 11)
        addView(tile(glyph))
        val words = column(text(title, 15, bold = true), text(about, 13, colors.muted).apply { setPadding(0, dp(1), 0, 0) })
        addView(words, LinearLayout.LayoutParams(0, WRAP, 1f).apply { setMargins(dp(12), 0, dp(10), 0) })
        addView(end ?: image(Glyph.Next, colors.faint, 20))
        background = pressable(Color.TRANSPARENT, 16)
        if (end is Toggle) {
            end.contentDescription = title
            setOnClickListener { end.toggle() }
        } else if (action != null) {
            setOnClickListener { action() }
        }
    }

    fun divider(inset: Int = 64) = View(context).apply {
        setBackgroundColor(colors.stroke)
        layoutParams = LinearLayout.LayoutParams(MATCH, maxOf(1, dp(1) / 2)).apply { marginStart = dp(inset) }
    }
}

/** Android puts the icon at the edge of a wide button. Here it stands beside the words, and both are in the middle. */
@SuppressLint("AppCompatCustomView")
private class CentredButton(context: Context) : Button(context) {
    override fun onDraw(canvas: Canvas) {
        val icon = compoundDrawables[0]
        val shift = if (icon == null) 0f else (width - paddingLeft - paddingRight - icon.intrinsicWidth - compoundDrawablePadding - (layout?.getLineWidth(0) ?: 0f)) / 2
        canvas.save()
        canvas.translate(maxOf(0f, shift), 0f)
        super.onDraw(canvas)
        canvas.restore()
    }
}

fun View.at(width: Int = MATCH, height: Int = WRAP, weight: Float = 0f, top: Int = 0, start: Int = 0, end: Int = 0, bottom: Int = 0): View {
    val density = context.resources.displayMetrics.density
    layoutParams = LinearLayout.LayoutParams(width, height, weight).apply {
        setMargins((start * density).toInt(), (top * density).toInt(), (end * density).toInt(), (bottom * density).toInt())
    }
    return this
}

fun View.showKeyboard() {
    requestFocus()
    postDelayed({ (context.getSystemService(Context.INPUT_METHOD_SERVICE) as InputMethodManager).showSoftInput(this, 0) }, 150)
}

fun View.hideKeyboard() {
    (context.getSystemService(Context.INPUT_METHOD_SERVICE) as InputMethodManager).hideSoftInputFromWindow(windowToken, 0)
}

/** Keeps the content away from the bars of the system, the keyboard and the cut-out. */
@Suppress("DEPRECATION")
fun View.stayInside(top: Boolean = true) = setOnApplyWindowInsetsListener { view, insets ->
    if (Build.VERSION.SDK_INT >= 30) {
        val room = insets.getInsets(WindowInsets.Type.systemBars() or WindowInsets.Type.ime() or WindowInsets.Type.displayCutout())
        view.setPadding(room.left, if (top) room.top else 0, room.right, room.bottom)
    } else {
        view.setPadding(insets.systemWindowInsetLeft, if (top) insets.systemWindowInsetTop else 0, insets.systemWindowInsetRight, insets.systemWindowInsetBottom)
    }
    insets
}

/** The bars of the system in the colours of the theme. */
@Suppress("DEPRECATION")
fun Window.dress(colors: Palette, top: Int, bottom: Int) {
    if (Build.VERSION.SDK_INT < 35) {
        statusBarColor = if (Build.VERSION.SDK_INT >= 23 || colors.dark) top else Color.parseColor("#3b3796")
        navigationBarColor = if (Build.VERSION.SDK_INT >= 26 || colors.dark) bottom else Color.BLACK
    }
    if (Build.VERSION.SDK_INT >= 30) {
        val light = android.view.WindowInsetsController.APPEARANCE_LIGHT_STATUS_BARS or android.view.WindowInsetsController.APPEARANCE_LIGHT_NAVIGATION_BARS
        insetsController?.setSystemBarsAppearance(if (colors.dark) 0 else light, light)
    } else if (!colors.dark) {
        var flags = 0
        if (Build.VERSION.SDK_INT >= 23) flags = flags or View.SYSTEM_UI_FLAG_LIGHT_STATUS_BAR
        if (Build.VERSION.SDK_INT >= 26) flags = flags or View.SYSTEM_UI_FLAG_LIGHT_NAVIGATION_BAR
        decorView.systemUiVisibility = flags
    }
}

/** The switch of the desktop version. */
@SuppressLint("ViewConstructor", "AppCompatCustomView")
class Toggle(private val kit: Kit, on: Boolean, private val changed: (Boolean) -> Unit) : CompoundButton(kit.context) {
    private val paint = Paint(Paint.ANTI_ALIAS_FLAG)
    private var place = if (on) 1f else 0f
    private var motion: ValueAnimator? = null
    private var isQuiet = true

    init {
        background = null
        buttonDrawable = null
        isChecked = on
        isQuiet = false
        layoutParams = LinearLayout.LayoutParams(kit.dp(46), kit.dp(28))
    }

    /** Changes the switch without telling anybody. */
    fun show(on: Boolean) {
        isQuiet = true
        isChecked = on
        isQuiet = false
    }

    override fun setChecked(checked: Boolean) {
        val before = isChecked
        super.setChecked(checked)
        if (before == checked) return
        motion?.cancel()
        if (!isQuiet) changed(checked)
        if (isAttachedToWindow && isShown && motionAllowed()) {
            motion = ValueAnimator.ofFloat(place, if (checked) 1f else 0f).apply {
                duration = 150
                addUpdateListener { place = it.animatedValue as Float; invalidate() }
                start()
            }
        } else {
            place = if (checked) 1f else 0f
            invalidate()
        }
    }

    override fun onMeasure(width: Int, height: Int) = setMeasuredDimension(kit.dp(46), kit.dp(28))

    override fun onDraw(canvas: Canvas) {
        val c = kit.colors
        val h = height.toFloat()
        fun blend(from: Int, to: Int): Int {
            fun part(shift: Int) = ((from shr shift and 255) + ((to shr shift and 255) - (from shr shift and 255)) * place).toInt() shl shift
            return 0xff000000.toInt() or part(16) or part(8) or part(0)
        }
        paint.color = blend(c.strokeStrong, c.accent)
        paint.alpha = if (isEnabled) 255 else 110
        canvas.drawRoundRect(RectF(0f, 0f, width.toFloat(), h), h / 2, h / 2, paint)
        paint.color = blend(Color.WHITE, c.onAccent)
        val radius = h / 2 - kit.dp(3.5)
        canvas.drawCircle(h / 2 + (width - h) * place, h / 2, radius, paint)
        if (isFocused) {
            paint.style = Paint.Style.STROKE
            paint.strokeWidth = kit.dp(2).toFloat()
            paint.color = c.text
            canvas.drawRoundRect(RectF(1f, 1f, width - 1f, h - 1f), h / 2, h / 2, paint)
            paint.style = Paint.Style.FILL
        }
    }

    override fun getAccessibilityClassName(): CharSequence = "android.widget.Switch"
}

/** Two or three choices side by side. */
@SuppressLint("ViewConstructor")
class Segments(private val kit: Kit, private val labels: List<Pair<Glyph?, String>>, chosen: Int, private val picked: (Int) -> Unit) : LinearLayout(kit.context) {
    var chosen = chosen
        set(value) {
            field = value
            paint()
        }

    init {
        background = kit.shape(kit.colors.raised, 13, kit.colors.stroke)
        val gap = kit.dp(3)
        setPadding(gap, gap, gap, gap)
        labels.forEachIndexed { index, (glyph, label) ->
            val segment = kit.row().apply {
                gravity = Gravity.CENTER
                minimumHeight = kit.dp(38)
                isFocusable = true
                with(kit) { pad(8, 4) }
                // The icon stands beside the word, in the middle of the segment.
                if (glyph != null) addView(ImageView(context), LayoutParams(WRAP, WRAP).apply { marginEnd = kit.dp(6) })
                addView(kit.text(label, 14, bold = true, lines = 1))
                setOnClickListener { if (index != this@Segments.chosen) picked(index) }
            }
            addView(segment, LayoutParams(0, WRAP, 1f))
        }
        paint()
    }

    /** Where the words need the room, on a small phone or with large letters, the icons go. */
    override fun onMeasure(widthMeasureSpec: Int, heightMeasureSpec: Int) {
        val room = (MeasureSpec.getSize(widthMeasureSpec) - paddingLeft - paddingRight) / labels.size - kit.dp(16)
        val fits = labels.withIndex().all { (index, item) ->
            val words = (getChildAt(index) as LinearLayout).let { it.getChildAt(it.childCount - 1) as TextView }
            words.paint.measureText(item.second) + (if (item.first == null) 0 else kit.dp(24)) <= room
        }
        labels.forEachIndexed { index, item ->
            val icon = (getChildAt(index) as LinearLayout).getChildAt(0)
            val wanted = if (fits) View.VISIBLE else View.GONE
            if (item.first != null && icon.visibility != wanted) icon.visibility = wanted
        }
        super.onMeasure(widthMeasureSpec, heightMeasureSpec)
    }

    private fun paint() = labels.forEachIndexed { index, (glyph, _) ->
        val segment = getChildAt(index) as LinearLayout
        val isChosen = index == chosen
        segment.isSelected = isChosen
        (segment.getChildAt(segment.childCount - 1) as TextView).setTextColor(if (isChosen) kit.colors.text else kit.colors.muted)
        segment.background = if (isChosen) kit.pressable(if (kit.colors.dark) kit.colors.hover else kit.colors.surface, 10) else kit.pressable(Color.TRANSPARENT, 10)
        if (glyph != null) (segment.getChildAt(0) as ImageView).setImageDrawable(kit.icon(glyph, if (isChosen) kit.colors.accentText else kit.colors.muted, 18))
    }

    override fun onInitializeAccessibilityNodeInfo(info: AccessibilityNodeInfo) {
        super.onInitializeAccessibilityNodeInfo(info)
        info.className = "android.widget.RadioGroup"
    }
}

/** The round button that connects: red without a connection, green when the server answers, yellow when it does not. */
@SuppressLint("ViewConstructor")
class PowerButton(private val kit: Kit) : View(kit.context) {
    private val paint = Paint(Paint.ANTI_ALIAS_FLAG)
    private val glyph = GlyphDrawable(Glyph.Power, kit.dp(52), kit.colors.muted, 1.9f)
    private val lit = GlyphDrawable(Glyph.Power, kit.dp(52), kit.colors.text, 1.9f)
    private var look = lookNow()
    private var before = look
    private var share = 1f // how far the new look has taken over
    private val change = ValueAnimator.ofFloat(0f, 1f).apply {
        duration = 350
        addUpdateListener { share = it.animatedValue as Float; invalidate() }
    }
    private var turn = 0f
    private val motion = ValueAnimator.ofFloat(0f, 360f).apply {
        duration = 1100
        repeatCount = ValueAnimator.INFINITE
        interpolator = null
        addUpdateListener { turn = it.animatedValue as Float; invalidate() }
    }

    init {
        isClickable = true
        isFocusable = true
    }

    private enum class Look(val low: String, val high: String) {
        Off("#c4273a", "#ef5a5f"), Busy("", ""), On("#1470fa", "#6bd4ff"), Silent("#a96400", "#e0951a")
    }

    private fun lookNow() = when (Link.phase) {
        Phase.Off, Phase.Failed -> Look.Off
        Phase.Starting, Phase.Checking, Phase.Stopping -> Look.Busy
        Phase.On -> Look.On
        Phase.Silent -> Look.Silent
    }

    fun show() {
        val now = lookNow()
        if (now != look) {
            before = look
            look = now
            change.cancel()
            share = 1f
            if (isAttachedToWindow && isShown && motionAllowed()) change.start()
        }
        contentDescription = when {
            Link.isUp -> "Отключиться"
            Link.isBusy -> "Отменить подключение"
            else -> "Подключиться"
        }
        syncMotion()
        invalidate()
    }

    private fun syncMotion() {
        val visible = isAttachedToWindow && isShown && windowVisibility == VISIBLE && motionAllowed()
        if (visible && look == Look.Busy) {
            if (!motion.isStarted) motion.start()
        } else {
            motion.cancel()
        }
        if (!visible) {
            change.cancel()
            share = 1f
        }
    }

    override fun onWindowVisibilityChanged(visibility: Int) {
        super.onWindowVisibilityChanged(visibility)
        syncMotion()
    }

    override fun onAttachedToWindow() {
        super.onAttachedToWindow()
        show()
    }

    override fun onDetachedFromWindow() {
        motion.cancel()
        change.cancel()
        share = 1f
        super.onDetachedFromWindow()
    }

    override fun drawableStateChanged() {
        super.drawableStateChanged()
        invalidate()
    }

    override fun onDraw(canvas: Canvas) {
        val c = kit.colors
        val middle = width / 2f
        val radius = middle - kit.dp(17)
        paint.style = Paint.Style.FILL
        paint.color = c.surface
        canvas.drawCircle(middle, middle, radius, paint)
        fun ring(state: Look, opacity: Float) {
            val low = if (state == Look.Busy) c.strokeStrong else Color.parseColor(state.low)
            val high = when {
                state == Look.Busy -> c.strokeStrong
                state == Look.On && !c.dark -> Color.rgb(45, 154, 255)
                else -> Color.parseColor(state.high)
            }
            paint.style = Paint.Style.STROKE
            for (spread in 1..5) {
                paint.strokeWidth = kit.dp(5 + spread * 4).toFloat()
                paint.color = withAlpha(high, opacity * 0.045f)
                canvas.drawCircle(middle, middle, radius, paint)
            }
            paint.strokeWidth = kit.dp(5).toFloat()
            paint.shader = LinearGradient(0f, height.toFloat(), width.toFloat(), 0f, low, high, Shader.TileMode.CLAMP)
            paint.alpha = (255 * opacity).toInt()
            canvas.drawCircle(middle, middle, radius, paint)
            paint.shader = null
        }
        if (share < 1) ring(before, 1f - share)
        ring(look, share)
        paint.style = Paint.Style.FILL
        if (isPressed) {
            paint.color = withAlpha(if (c.dark) Color.WHITE else Color.BLACK, 0.12f)
            canvas.drawCircle(middle, middle, radius, paint)
        }
        paint.style = Paint.Style.STROKE
        paint.strokeWidth = kit.dp(if (isFocused) 3 else 1.5f).toFloat()
        if (look == Look.Busy || isFocused) {
            paint.color = if (isFocused) c.text else c.strokeStrong
            canvas.drawCircle(middle, middle, radius, paint)
        }
        if (motion.isStarted) {
            paint.strokeWidth = kit.dp(3).toFloat()
            paint.strokeCap = Paint.Cap.ROUND
            paint.color = c.accent
            canvas.drawArc(RectF(middle - radius, middle - radius, middle + radius, middle + radius), turn, 90f, false, paint)
        }
        val icon = if (look == Look.Busy) glyph else lit
        icon.setBounds(0, 0, width, height)
        icon.draw(canvas)
    }

    override fun getAccessibilityClassName(): CharSequence = "android.widget.Button"
}

/** A panel that comes up from the bottom. When there is little room, above the keyboard for one, its middle scrolls and the buttons at the end stay. */
open class Sheet(val activity: Activity, title: String) : Dialog(activity, R.style.Feno_Sheet) {
    protected val kit = Kit(activity)
    val content = kit.column()
    private val heading = kit.text(title, 19, bold = true)
    private val paint = Paint().apply { color = kit.colors.surface }
    private val panel = kit.column()
    private val scroll = ScrollView(activity)
    private val end = kit.column()

    /** Since Android 15 the bar of the system is transparent: the panel goes on behind it. */
    private val root = object : FrameLayout(activity) {
        override fun dispatchDraw(canvas: Canvas) {
            canvas.drawRect(panel.left.toFloat(), panel.bottom.toFloat(), panel.right.toFloat(), height.toFloat(), paint)
            super.dispatchDraw(canvas)
        }
    }

    init {
        panel.apply {
            background = GradientDrawable().apply {
                setColor(kit.colors.surface)
                val r = kit.dp(22).toFloat()
                cornerRadii = floatArrayOf(r, r, r, r, 0f, 0f, 0f, 0f)
            }
            isClickable = true
            setPadding(kit.dp(18), kit.dp(16), kit.dp(18), kit.dp(16))
            addView(heading)
            // The weight takes room away from it when there is not enough for all, and never gives more than it needs.
            addView(scroll, LinearLayout.LayoutParams(MATCH, WRAP, 1f).apply { topMargin = kit.dp(10) })
            addView(end)
        }
        scroll.addView(content)
        scroll.isVerticalScrollBarEnabled = false
        root.addView(panel, FrameLayout.LayoutParams(minOf(activity.resources.displayMetrics.widthPixels, kit.dp(560)), WRAP, Gravity.BOTTOM or Gravity.CENTER_HORIZONTAL))
        root.setOnClickListener { dismiss() }
        root.stayInside()
        // The panel does not grow over the whole screen: a strip on top stays free to close it.
        root.clipToPadding = true
    }

    /** A long list between the rest and the buttons, which scrolls by itself. */
    fun fill(view: View, share: Float) {
        (scroll.layoutParams as LinearLayout.LayoutParams).weight = 0f
        panel.addView(view, panel.indexOfChild(end), LinearLayout.LayoutParams(MATCH, (activity.resources.displayMetrics.heightPixels * share).toInt(), 1f))
    }

    /** Something at the end that is always in sight. */
    fun finish(view: View) = end.addView(view)

    override fun show() {
        window?.apply {
            requestFeature(Window.FEATURE_NO_TITLE)
            setContentView(root)
            setLayout(MATCH, MATCH)
            @Suppress("DEPRECATION")
            // The keyboard comes when somebody taps a field, not with the window.
            setSoftInputMode(WindowManager.LayoutParams.SOFT_INPUT_ADJUST_RESIZE or WindowManager.LayoutParams.SOFT_INPUT_STATE_HIDDEN)
            dress(kit.colors, Color.TRANSPARENT, kit.colors.surface)
        }
        if (activity.isFinishing) return
        super.show()
        if (!motionAllowed()) return
        content.translationY = kit.dp(24).toFloat()
        content.animate().translationY(0f).setDuration(160).start()
    }

    /** One line of a menu. */
    fun choice(glyph: Glyph?, label: String, about: String = "", color: Int = kit.colors.text, isChosen: Boolean = false, action: () -> Unit) {
        val line = kit.row().apply {
            with(kit) { pad(8, 12) }
            background = kit.pressable(if (isChosen) kit.colors.accentSoft else Color.TRANSPARENT, 12)
            if (glyph != null) addView(kit.image(glyph, if (color == kit.colors.text) kit.colors.accentText else color), LinearLayout.LayoutParams(kit.dp(24), kit.dp(24)))
            val words = kit.column(kit.text(label, 16, color, isChosen, 2))
            if (about.isNotEmpty()) words.addView(kit.text(about, 13, kit.colors.muted))
            addView(words, LinearLayout.LayoutParams(0, WRAP, 1f).apply { marginStart = kit.dp(if (glyph == null) 4 else 12) })
            if (isChosen) addView(kit.image(Glyph.Check, kit.colors.accentText))
            setOnClickListener {
                dismiss()
                action()
            }
        }
        content.addView(line, LinearLayout.LayoutParams(MATCH, WRAP))
    }

    fun say(text: CharSequence, color: Int = kit.colors.muted) = kit.text(text, 15, color).also { content.addView(it.at(bottom = 8)) }

    /** The buttons at the end: what to do, and a way out. */
    fun answers(yes: String, no: String = "Отмена", action: () -> Unit) {
        finish(
            kit.row(
                kit.button(no) { dismiss() }.at(0, WRAP, 1f, end = 5),
                kit.button(yes, main = true, action = action).at(0, WRAP, 1f, start = 5),
            ).at(top = 10),
        )
    }

    companion object {
        fun ask(activity: Activity, title: String, text: String, yes: String, no: String = "Отмена", action: () -> Unit) = Sheet(activity, title).apply {
            say(text)
            answers(yes, no) {
                dismiss()
                action()
            }
            show()
        }

        fun tell(activity: Activity, title: String, text: String) = Sheet(activity, title).apply {
            say(text)
            finish(kit.button("Понятно", main = true) { dismiss() }.at(top = 10))
            show()
        }
    }
}
