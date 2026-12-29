package com.westward2.recomp

import android.animation.ValueAnimator
import android.content.Context
import android.graphics.Color
import android.graphics.Typeface
import android.graphics.drawable.GradientDrawable
import android.os.Handler
import android.os.Looper
import android.util.TypedValue
import android.view.Gravity
import android.view.MotionEvent
import android.view.View
import android.view.animation.DecelerateInterpolator
import android.widget.FrameLayout
import android.widget.LinearLayout
import android.widget.TextView

/**
 * Minimal, unobtrusive right-edge Quick Menu for Westward II on Android.
 * Matches Westward II's frontier-wood & parchment HUD aesthetic with concentric radii,
 * tactile 0.96 press feedback, and reduced-motion-safe 150ms drawer transitions:
 *   1. View: Wide 16:9 / Full Wide / Classic 4:3 (in-game Hor+ widescreen, menus always 4:3)
 *   2. Touch Pad: ON / OFF
 *   3. Cam Speed: Slow / Normal / Fast
 *   4. Audio: ON / MUTED
 *   5. FPS Counter: OFF / ON
 *   6. Controls & Help
 *   7. Menu / Back (ESC)
 *   8. Exit Game
 */
class WwQuickMenuOverlay(
    context: Context,
    initialViewMode: Int = 0,      // 0 = Classic 4:3 (default), 1 = Wide 16:9 (1366), 2 = Full Wide (device)
    initialPerfMode: Boolean = false, // false = Native 100%, true = Perf 75% GPU render scale
    initialTouchPad: Boolean = true,
    initialCamSpeedLevel: Int = 1, // 0 = Slow (28), 1 = Normal (45), 2 = Fast (70)
    initialMuted: Boolean = false,
    initialShowFps: Boolean = false,
    private val onCycleViewMode: (Int) -> Unit,
    private val onTogglePerfMode: (Boolean) -> Unit,
    private val onToggleTouchPad: (Boolean) -> Unit,
    private val onCycleCamSpeed: (Int) -> Unit,
    private val onToggleMute: (Boolean) -> Unit,
    private val onToggleFps: (Boolean) -> Unit,
    private val onOpenHelp: () -> Unit,
    private val onSendEscape: () -> Unit,
    private val onRequestExit: () -> Unit
) : FrameLayout(context) {

    private var viewMode = initialViewMode.coerceIn(0, 2)
    private var perfMode = initialPerfMode
    private var touchPadEnabled = initialTouchPad
    private var camSpeedLevel = initialCamSpeedLevel.coerceIn(0, 2)
    private var muted = initialMuted
    private var showFps = initialShowFps
    private var expanded = false

    private val handler = Handler(Looper.getMainLooper())
    private lateinit var tabView: TextView
    private lateinit var drawerView: LinearLayout
    private lateinit var btnViewMode: TextView
    private lateinit var btnPerfMode: TextView
    private lateinit var btnTouchPad: TextView
    private lateinit var btnCamSpeed: TextView
    private lateinit var btnMute: TextView
    private lateinit var btnFps: TextView

    private val fadeTabRunnable = Runnable {
        if (!expanded) tabView.animate().alpha(0.32f).setDuration(350).start()
    }

    private fun dp(v: Int): Int =
        TypedValue.applyDimension(TypedValue.COMPLEX_UNIT_DIP, v.toFloat(), resources.displayMetrics).toInt()

    private fun viewModeLabel(): String = when (viewMode) {
        1 -> "View: Wide 16:9"
        2 -> "View: Full Wide"
        else -> "View: Classic 4:3"
    }

    private fun camSpeedLabel(): String = when (camSpeedLevel) {
        0 -> "Cam Speed: Slow"
        2 -> "Cam Speed: Fast"
        else -> "Cam Speed: Normal"
    }

    init {
        isClickable = false
        isFocusable = false

        tabView = TextView(context).apply {
            text = "‹"
            contentDescription = "Open Quick Menu"
            setTextColor(WwUiTokens.inkPrimary)
            setTextSize(TypedValue.COMPLEX_UNIT_SP, 20f)
            typeface = Typeface.DEFAULT_BOLD
            gravity = Gravity.CENTER
            background = GradientDrawable().apply {
                setColor(WwUiTokens.surfaceElevated)
                setStroke(dp(1), WwUiTokens.borderStructure)
                cornerRadii = floatArrayOf(
                    dp(12).toFloat(), dp(12).toFloat(), 0f, 0f,
                    0f, 0f, dp(12).toFloat(), dp(12).toFloat()
                )
            }
            setOnClickListener { toggleDrawer() }
        }
        val tabLp = LayoutParams(dp(28), dp(56)).apply {
            gravity = Gravity.END or Gravity.TOP
            topMargin = dp(10)
        }
        addView(tabView, tabLp)

        // Concentric radii: outer 18dp = inner button 8dp + 10dp padding
        drawerView = LinearLayout(context).apply {
            orientation = LinearLayout.VERTICAL
            visibility = View.GONE
            setPadding(dp(10), dp(10), dp(10), dp(10))
            background = GradientDrawable().apply {
                setColor(Color.parseColor("#F22B180B"))
                setStroke(dp(2), WwUiTokens.borderStructure)
                cornerRadius = dp(18).toFloat()
            }
            elevation = dp(8).toFloat()
            setOnTouchListener { _, _ -> true }
        }

        val header = TextView(context).apply {
            text = "WESTWARD II"
            setTextColor(WwUiTokens.borderStructure)
            setTextSize(TypedValue.COMPLEX_UNIT_SP, 11.5f)
            typeface = Typeface.DEFAULT_BOLD
            letterSpacing = 0.14f
            gravity = Gravity.CENTER
            setPadding(0, dp(2), 0, dp(8))
        }
        drawerView.addView(header)

        btnViewMode = makeItem(viewModeLabel()) {
            viewMode = (viewMode + 1) % 3
            btnViewMode.text = viewModeLabel()
            onCycleViewMode(viewMode)
        }
        btnPerfMode = makeItem(if (perfMode) "Perf Mode: ON (75%)" else "Perf Mode: OFF") {
            perfMode = !perfMode
            btnPerfMode.text = if (perfMode) "Perf Mode: ON (75%)" else "Perf Mode: OFF"
            onTogglePerfMode(perfMode)
        }
        btnTouchPad = makeItem(if (touchPadEnabled) "Touch Pad: ON" else "Touch Pad: OFF") {
            touchPadEnabled = !touchPadEnabled
            btnTouchPad.text = if (touchPadEnabled) "Touch Pad: ON" else "Touch Pad: OFF"
            onToggleTouchPad(touchPadEnabled)
        }
        btnCamSpeed = makeItem(camSpeedLabel()) {
            camSpeedLevel = (camSpeedLevel + 1) % 3
            btnCamSpeed.text = camSpeedLabel()
            onCycleCamSpeed(camSpeedLevel)
        }
        btnMute = makeItem(if (muted) "Audio: MUTED" else "Audio: ON") {
            muted = !muted
            btnMute.text = if (muted) "Audio: MUTED" else "Audio: ON"
            onToggleMute(muted)
        }
        btnFps = makeItem(if (showFps) "FPS Counter: ON" else "FPS Counter: OFF") {
            showFps = !showFps
            btnFps.text = if (showFps) "FPS Counter: ON" else "FPS Counter: OFF"
            onToggleFps(showFps)
        }
        val btnHelp = makeItem("Controls & Help") {
            closeDrawer()
            onOpenHelp()
        }
        val btnEsc = makeItem("Menu / Back (ESC)") {
            closeDrawer()
            onSendEscape()
        }
        val btnExit = makeItem("Exit Game", WwUiTokens.destructiveBg) {
            closeDrawer()
            onRequestExit()
        }

        drawerView.addView(btnViewMode)
        drawerView.addView(btnPerfMode)
        drawerView.addView(btnTouchPad)
        drawerView.addView(btnCamSpeed)
        drawerView.addView(btnMute)
        drawerView.addView(btnFps)
        drawerView.addView(btnHelp)
        drawerView.addView(btnEsc)
        drawerView.addView(btnExit)

        val drawerLp = LayoutParams(dp(208), LayoutParams.WRAP_CONTENT).apply {
            gravity = Gravity.END or Gravity.TOP
            topMargin = dp(10)
            marginEnd = dp(34)
        }
        addView(drawerView, drawerLp)

        scheduleFade()
    }

    private fun makeItem(
        label: String,
        bgColor: Int = Color.parseColor("#CC5A371C"),
        onClick: () -> Unit
    ): TextView {
        return TextView(context).apply {
            text = label
            setTextColor(WwUiTokens.inkPrimary)
            setTextSize(TypedValue.COMPLEX_UNIT_SP, 12.5f)
            typeface = Typeface.DEFAULT_BOLD
            gravity = Gravity.CENTER
            setPadding(dp(10), dp(7), dp(10), dp(7))
            background = GradientDrawable().apply {
                setColor(bgColor)
                setStroke(dp(1), Color.parseColor("#99D9AF6B"))
                cornerRadius = dp(8).toFloat()
            }
            layoutParams = LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT,
                LinearLayout.LayoutParams.WRAP_CONTENT
            ).apply {
                bottomMargin = dp(5)
            }
            setOnTouchListener { v, ev ->
                when (ev.actionMasked) {
                    MotionEvent.ACTION_DOWN -> v.animatePressScale(true)
                    MotionEvent.ACTION_UP, MotionEvent.ACTION_CANCEL -> v.animatePressScale(false)
                }
                false
            }
            setOnClickListener { onClick() }
        }
    }

    fun isExpanded(): Boolean = expanded

    fun closeDrawer() {
        if (!expanded) return
        expanded = false
        tabView.text = "‹"
        if (!ValueAnimator.areAnimatorsEnabled()) {
            drawerView.visibility = View.GONE
            scheduleFade()
            return
        }
        drawerView.animate().cancel()
        drawerView.animate()
            .alpha(0f)
            .translationX(dp(12).toFloat())
            .setDuration(150L)
            .setInterpolator(DecelerateInterpolator())
            .withEndAction {
                drawerView.visibility = View.GONE
                drawerView.translationX = 0f
                drawerView.alpha = 1f
            }
            .start()
        scheduleFade()
    }

    private fun toggleDrawer() {
        handler.removeCallbacks(fadeTabRunnable)
        expanded = !expanded
        tabView.alpha = 1.0f
        if (expanded) {
            tabView.text = "›"
            drawerView.animate().cancel()
            drawerView.visibility = View.VISIBLE
            if (ValueAnimator.areAnimatorsEnabled()) {
                drawerView.alpha = 0f
                drawerView.translationX = dp(12).toFloat()
                drawerView.animate()
                    .alpha(1f)
                    .translationX(0f)
                    .setDuration(180L)
                    .setInterpolator(DecelerateInterpolator())
                    .start()
            } else {
                drawerView.alpha = 1f
                drawerView.translationX = 0f
            }
        } else {
            expanded = true
            closeDrawer()
        }
    }

    private fun scheduleFade() {
        handler.removeCallbacks(fadeTabRunnable)
        handler.postDelayed(fadeTabRunnable, 3000)
    }

    override fun onTouchEvent(event: MotionEvent): Boolean {
        if (expanded && event.actionMasked == MotionEvent.ACTION_DOWN) {
            closeDrawer()
            return true
        }
        return false
    }
}
