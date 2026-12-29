package com.westward2.recomp

import android.animation.ValueAnimator
import android.content.Context
import android.graphics.Color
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
 * Streamlined, authentic Westward II wood-plank Quick Menu (7 Android-port-only controls):
 *   1. View: Classic 4:3 / Wide 16:9 / Full Wide (in-game Hor+ widescreen, menus stay 4:3)
 *   2. Perf Mode: OFF / ON (75% GPU render scale for older devices)
 *   3. Touch Pad: ON / OFF
 *   4. 2-Finger: Pan Map / 3D Orbit (default: Pan Map)
 *   5. Cam Speed: Slow / Normal / Fast
 *   6. FPS Counter: OFF / ON
 *   7. Controls & Help
 */
class WwQuickMenuOverlay(
    context: Context,
    initialViewMode: Int = 0,
    initialPerfMode: Boolean = false,
    initialTouchPad: Boolean = true,
    initialTwoFingerOrbit: Boolean = false,
    initialCamSpeedLevel: Int = 1,
    initialShowFps: Boolean = false,
    private val onCycleViewMode: (Int) -> Unit,
    private val onTogglePerfMode: (Boolean) -> Unit,
    private val onToggleTouchPad: (Boolean) -> Unit,
    private val onToggleTwoFingerOrbit: (Boolean) -> Unit,
    private val onCycleCamSpeed: (Int) -> Unit,
    private val onToggleFps: (Boolean) -> Unit,
    private val onOpenHelp: () -> Unit
) : FrameLayout(context) {

    private var viewMode = initialViewMode.coerceIn(0, 2)
    private var perfMode = initialPerfMode
    private var touchPadEnabled = initialTouchPad
    private var twoFingerOrbit = initialTwoFingerOrbit
    private var camSpeedLevel = initialCamSpeedLevel.coerceIn(0, 2)
    private var showFps = initialShowFps
    private var expanded = false

    private val handler = Handler(Looper.getMainLooper())
    private val density = resources.displayMetrics.density
    private lateinit var tabView: TextView
    private lateinit var drawerView: LinearLayout
    private lateinit var btnViewMode: TextView
    private lateinit var btnPerfMode: TextView
    private lateinit var btnTouchPad: TextView
    private lateinit var btnTwoFinger: TextView
    private lateinit var btnCamSpeed: TextView
    private lateinit var btnFps: TextView

    private val fadeTabRunnable = Runnable {
        if (!expanded) tabView.animate().alpha(0.38f).setDuration(350).start()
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

    private fun twoFingerLabel(): String =
        if (twoFingerOrbit) "2-Finger: 3D Orbit" else "2-Finger: Pan Map"

    init {
        isClickable = false
        isFocusable = false

        tabView = TextView(context).apply {
            text = "‹"
            contentDescription = "Open Quick Menu"
            setTextColor(Color.parseColor("#FFFFF3D4"))
            setTextSize(TypedValue.COMPLEX_UNIT_SP, 20f)
            typeface = WwHudArtCache.serifBold
            setShadowLayer(2f * density, 0f, 1.2f * density, Color.parseColor("#DD140802"))
            gravity = Gravity.CENTER
            background = WwHudArtCache.WoodPanelDrawable(
                density = density,
                cornerRadiusDp = 10f,
                leftCornersOnly = true,
                showRivets = false,
                darkenAlpha = 48
            )
            setOnClickListener { toggleDrawer() }
        }
        val tabLp = LayoutParams(dp(30), dp(54)).apply {
            gravity = Gravity.END or Gravity.TOP
            topMargin = dp(10)
        }
        addView(tabView, tabLp)

        drawerView = LinearLayout(context).apply {
            orientation = LinearLayout.VERTICAL
            visibility = View.GONE
            setPadding(dp(12), dp(10), dp(12), dp(10))
            background = WwHudArtCache.WoodPanelDrawable(
                density = density,
                cornerRadiusDp = 12f,
                showRivets = true,
                darkenAlpha = 88
            )
            elevation = dp(10).toFloat()
            setOnTouchListener { _, _ -> true }
        }

        val header = TextView(context).apply {
            text = "WESTWARD II"
            setTextColor(Color.parseColor("#FFF4D58D"))
            setTextSize(TypedValue.COMPLEX_UNIT_SP, 12f)
            typeface = WwHudArtCache.serifBold
            letterSpacing = 0.14f
            setShadowLayer(2f * density, 0f, 1.2f * density, Color.parseColor("#EE140802"))
            gravity = Gravity.CENTER
            setPadding(0, dp(2), 0, dp(7))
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
        btnTwoFinger = makeItem(twoFingerLabel()) {
            twoFingerOrbit = !twoFingerOrbit
            btnTwoFinger.text = twoFingerLabel()
            onToggleTwoFingerOrbit(twoFingerOrbit)
        }
        btnCamSpeed = makeItem(camSpeedLabel()) {
            camSpeedLevel = (camSpeedLevel + 1) % 3
            btnCamSpeed.text = camSpeedLabel()
            onCycleCamSpeed(camSpeedLevel)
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

        drawerView.addView(btnViewMode)
        drawerView.addView(btnPerfMode)
        drawerView.addView(btnTouchPad)
        drawerView.addView(btnTwoFinger)
        drawerView.addView(btnCamSpeed)
        drawerView.addView(btnFps)
        drawerView.addView(btnHelp)

        val drawerLp = LayoutParams(dp(212), LayoutParams.WRAP_CONTENT).apply {
            gravity = Gravity.END or Gravity.TOP
            topMargin = dp(10)
            marginEnd = dp(36)
        }
        addView(drawerView, drawerLp)

        scheduleFade()
    }

    private fun makeItem(label: String, onClick: () -> Unit): TextView {
        return TextView(context).apply {
            text = label
            setTextColor(Color.parseColor("#FFFFF3D4"))
            setTextSize(TypedValue.COMPLEX_UNIT_SP, 12.5f)
            typeface = WwHudArtCache.serifBold
            setShadowLayer(1.8f * density, 0f, 1.2f * density, Color.parseColor("#EE1A0B03"))
            gravity = Gravity.CENTER
            setPadding(dp(10), dp(7), dp(10), dp(8))
            background = WwHudArtCache.WoodenButtonDrawable(density, WwHudArtCache.PlaqueStyle.IDLE)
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
            .setDuration(140L)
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
        tabView.animate().cancel()
        tabView.alpha = 0.96f
        if (expanded) {
            closeDrawer()
        } else {
            expanded = true
            tabView.text = "›"
            drawerView.visibility = View.VISIBLE
            if (ValueAnimator.areAnimatorsEnabled()) {
                drawerView.alpha = 0f
                drawerView.translationX = dp(12).toFloat()
                drawerView.animate().cancel()
                drawerView.animate()
                    .alpha(1f)
                    .translationX(0f)
                    .setDuration(160L)
                    .setInterpolator(DecelerateInterpolator())
                    .start()
            } else {
                drawerView.alpha = 1f
                drawerView.translationX = 0f
            }
        }
    }

    private fun scheduleFade() {
        handler.removeCallbacks(fadeTabRunnable)
        handler.postDelayed(fadeTabRunnable, 3500L)
    }

    override fun onDetachedFromWindow() {
        handler.removeCallbacks(fadeTabRunnable)
        super.onDetachedFromWindow()
    }
}
