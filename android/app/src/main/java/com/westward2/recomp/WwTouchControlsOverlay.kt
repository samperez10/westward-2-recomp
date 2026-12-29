package com.westward2.recomp

import android.content.Context
import android.graphics.Canvas
import android.graphics.Color
import android.graphics.Paint
import android.graphics.Path
import android.graphics.RectF
import android.util.TypedValue
import android.view.Gravity
import android.view.MotionEvent
import android.view.View
import android.widget.FrameLayout
import android.widget.LinearLayout
import kotlin.math.atan2
import kotlin.math.cos
import kotlin.math.hypot
import kotlin.math.min
import kotlin.math.roundToInt
import kotlin.math.sin

/**
 * Western-styled simultaneous 3D RTS touch controls for Westward II on Android:
 *  - Bottom-Left: 360-degree analog Compass Camera Pad driving Torque's MoveManager
 *    ($mvForwardAction / $mvBackwardAction / $mvLeftAction / $mvRightAction) directly
 *    with zero cursor interference, simultaneous with right-hand taps/lasso.
 *  - Bottom-Right: Compact wooden-plaque action buttons matching Westward II's controls:
 *      - HERO : Quick tap snaps to / cycles Hero (F1)
 *      - ROT  : Quick tap rotates 3D building during placement (R)
 *      - SHIFT: Tap to arm one-shot Shift-Click (multi-select/queue) or hold for rapid Shift-Clicks
 *      - R-CLK: Quick tap sends Right-Click (cancel/order); hold + tap/drag sends Right-Mouse
 *
 * Shown STRICTLY during active PlayGui gameplay (never on Sandlot splash, loading screens,
 * 3D Main Menu, Sandbox map picker, modal dialogs, or pause menu).
 */
class WwTouchControlsOverlay(
    context: Context,
    private val onCameraPadVec: (Int, Int) -> Unit,
    private val onShiftModeChanged: (armed: Boolean, held: Boolean) -> Unit,
    private val onRightClickTap: () -> Unit,
    private val onRightClickHoldChanged: (Boolean) -> Unit,
    private val onRotateTap: () -> Unit,
    private val onHeroTap: () -> Unit
) : FrameLayout(context) {

    private var aspectFill = false
    private val cameraPad: CompassPadView
    private val rightGrid: LinearLayout
    private val btnHero: WesternActionButton
    private val btnRotate: WesternActionButton
    private val btnShift: ToggleActionButton
    private val btnRightClick: WesternActionButton

    private fun dp(v: Float): Float =
        TypedValue.applyDimension(TypedValue.COMPLEX_UNIT_DIP, v, resources.displayMetrics)

    private fun dpInt(v: Float): Int = dp(v).toInt()

    init {
        isClickable = false
        isFocusable = false
        isMotionEventSplittingEnabled = true
        visibility = View.GONE

        cameraPad = CompassPadView(context) { dx, dy -> onCameraPadVec(dx, dy) }
        addView(cameraPad, LayoutParams(dpInt(104f), dpInt(104f), Gravity.START or Gravity.BOTTOM))

        rightGrid = LinearLayout(context).apply {
            orientation = LinearLayout.VERTICAL
            gravity = Gravity.CENTER_HORIZONTAL
            isMotionEventSplittingEnabled = true
        }

        val topRow = LinearLayout(context).apply {
            orientation = LinearLayout.HORIZONTAL
            gravity = Gravity.CENTER
            isMotionEventSplittingEnabled = true
        }
        val botRow = LinearLayout(context).apply {
            orientation = LinearLayout.HORIZONTAL
            gravity = Gravity.CENTER
            isMotionEventSplittingEnabled = true
        }

        btnHero = WesternActionButton(
            context = context,
            label = "HERO",
            onHoldChanged = { },
            onQuickTap = { onHeroTap() }
        )
        btnRotate = WesternActionButton(
            context = context,
            label = "ROT",
            onHoldChanged = { },
            onQuickTap = { onRotateTap() }
        )
        btnShift = ToggleActionButton(
            context = context,
            label = "SHIFT",
            onModeChanged = { armed, held -> onShiftModeChanged(armed, held) }
        )
        btnRightClick = WesternActionButton(
            context = context,
            label = "R-CLK",
            onHoldChanged = { held -> onRightClickHoldChanged(held) },
            onQuickTap = { onRightClickTap() }
        )

        val btnSz = dpInt(52f)
        val gap = dpInt(8f)
        topRow.addView(btnHero, LinearLayout.LayoutParams(btnSz, btnSz).apply { marginEnd = gap })
        topRow.addView(btnRotate, LinearLayout.LayoutParams(btnSz, btnSz))
        botRow.addView(btnShift, LinearLayout.LayoutParams(btnSz, btnSz).apply { marginEnd = gap })
        botRow.addView(btnRightClick, LinearLayout.LayoutParams(btnSz, btnSz))

        rightGrid.addView(topRow, LinearLayout.LayoutParams(
            LinearLayout.LayoutParams.WRAP_CONTENT,
            LinearLayout.LayoutParams.WRAP_CONTENT
        ).apply { bottomMargin = gap })
        rightGrid.addView(botRow)

        addView(
            rightGrid,
            LayoutParams(LayoutParams.WRAP_CONTENT, LayoutParams.WRAP_CONTENT, Gravity.END or Gravity.BOTTOM)
        )
    }

    fun updateLayoutForAspect(fill: Boolean) {
        aspectFill = fill
        applyAlignedLayout(width, height)
    }

    fun disarmShiftIfOneShot() {
        btnShift.disarmIfOneShot()
    }

    fun resetAll() {
        cameraPad.reset()
        btnHero.reset()
        btnRotate.reset()
        btnShift.reset()
        btnRightClick.reset()
    }

    override fun onSizeChanged(w: Int, h: Int, oldw: Int, oldh: Int) {
        super.onSizeChanged(w, h, oldw, oldh)
        applyAlignedLayout(w, h)
    }

    private fun applyAlignedLayout(vw: Int, vh: Int) {
        if (vw <= 0 || vh <= 0) return

        val gameW = min(vw.toFloat(), vh * (4f / 3f))
        val sideMarginPx = if (aspectFill) 0f else (vw - gameW) * 0.5f
        val inPillarbox = !aspectFill && sideMarginPx >= dp(104f)

        val padSizePx = if (inPillarbox) {
            min(dp(112f), sideMarginPx - dp(12f)).toInt().coerceAtLeast(dpInt(84f))
        } else {
            dpInt(92f)
        }
        val btnSizePx = if (inPillarbox) {
            min(dp(54f), (sideMarginPx - dp(18f)) * 0.5f).toInt().coerceAtLeast(dpInt(44f))
        } else {
            dpInt(48f)
        }
        val idleAlpha = if (inPillarbox) 0.90f else 0.70f

        val padLp = cameraPad.layoutParams as LayoutParams
        padLp.width = padSizePx
        padLp.height = padSizePx
        val rightLp = rightGrid.layoutParams as LayoutParams

        if (inPillarbox) {
            val leftCenter = ((sideMarginPx - padSizePx) * 0.5f).toInt().coerceAtLeast(dpInt(8f))
            val gridW = btnSizePx * 2 + dpInt(8f)
            val rightCenter = ((sideMarginPx - gridW) * 0.5f).toInt().coerceAtLeast(dpInt(6f))
            val hudBaseMargin = dpInt(20f)
            padLp.marginStart = leftCenter
            padLp.bottomMargin = hudBaseMargin
            rightLp.marginEnd = rightCenter
            rightLp.bottomMargin = hudBaseMargin
        } else {
            // Sit cleanly above Westward II's bottom wooden HUD bar
            val aboveHudMargin = (vh * 0.28f).toInt().coerceAtLeast(dpInt(104f))
            padLp.marginStart = dpInt(14f)
            padLp.bottomMargin = aboveHudMargin
            rightLp.marginEnd = dpInt(14f)
            rightLp.bottomMargin = aboveHudMargin
        }

        cameraPad.layoutParams = padLp
        cameraPad.idleAlpha = idleAlpha
        cameraPad.alpha = idleAlpha

        val btns = listOf(btnHero, btnRotate, btnShift, btnRightClick)
        for (b in btns) {
            (b.layoutParams as LinearLayout.LayoutParams).apply {
                width = btnSizePx
                height = btnSizePx
            }
        }
        btnHero.idleAlpha = idleAlpha; btnHero.alpha = idleAlpha
        btnRotate.idleAlpha = idleAlpha; btnRotate.alpha = idleAlpha
        btnRightClick.idleAlpha = idleAlpha; btnRightClick.alpha = idleAlpha
        btnShift.idleAlpha = idleAlpha; btnShift.refreshAlpha()

        rightGrid.layoutParams = rightLp
        requestLayout()
    }

    private class CompassPadView(
        context: Context,
        private val onVecChanged: (Int, Int) -> Unit
    ) : View(context) {

        var idleAlpha: Float = 0.85f
        private var activePtrId = MotionEvent.INVALID_POINTER_ID
        private var knobNx = 0f
        private var knobNy = 0f
        private var lastDx = 0
        private var lastDy = 0
        private var litMask = 0

        private val bgPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
            color = Color.parseColor("#CC2F1B0D")
            style = Paint.Style.FILL
        }
        private val innerRingPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
            color = Color.parseColor("#55C89B54")
            style = Paint.Style.STROKE
            strokeWidth = 2f
        }
        private val borderPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
            color = Color.parseColor("#E6C89B54")
            style = Paint.Style.STROKE
            strokeWidth = 4f
        }
        private val arrowPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
            color = Color.parseColor("#B8F7E9CE")
            style = Paint.Style.FILL
        }
        private val arrowActivePaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
            color = Color.parseColor("#FFFFD670")
            style = Paint.Style.FILL
        }
        private val knobFillPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
            color = Color.parseColor("#EE6E4322")
            style = Paint.Style.FILL
        }
        private val knobRimPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
            color = Color.parseColor("#FFF0C97A")
            style = Paint.Style.STROKE
            strokeWidth = 3.5f
        }
        private val arrowPath = Path()

        fun reset() {
            activePtrId = MotionEvent.INVALID_POINTER_ID
            knobNx = 0f
            knobNy = 0f
            litMask = 0
            alpha = idleAlpha
            if (lastDx != 0 || lastDy != 0) {
                lastDx = 0
                lastDy = 0
                onVecChanged(0, 0)
            }
            invalidate()
        }

        override fun onTouchEvent(ev: MotionEvent): Boolean {
            when (ev.actionMasked) {
                MotionEvent.ACTION_DOWN -> {
                    activePtrId = ev.getPointerId(0)
                    alpha = 1.0f
                    updateFromPoint(ev.x, ev.y)
                    return true
                }
                MotionEvent.ACTION_MOVE -> {
                    val idx = ev.findPointerIndex(activePtrId)
                    if (idx >= 0) updateFromPoint(ev.getX(idx), ev.getY(idx))
                    return true
                }
                MotionEvent.ACTION_UP, MotionEvent.ACTION_CANCEL -> {
                    reset()
                    return true
                }
                MotionEvent.ACTION_POINTER_UP -> {
                    val idx = ev.actionIndex
                    if (ev.getPointerId(idx) == activePtrId) reset()
                    return true
                }
            }
            return true
        }

        private fun updateFromPoint(x: Float, y: Float) {
            val cx = width * 0.5f
            val cy = height * 0.5f
            val maxR = min(cx, cy) * 0.62f
            if (maxR <= 1f) return
            val dx = x - cx
            val dy = y - cy
            val dist = hypot(dx.toDouble(), dy.toDouble()).toFloat()
            val clamped = min(dist, maxR)
            val ang = atan2(dy.toDouble(), dx.toDouble())
            knobNx = if (dist > 0.5f) ((cos(ang) * clamped) / maxR).toFloat() else 0f
            knobNy = if (dist > 0.5f) ((sin(ang) * clamped) / maxR).toFloat() else 0f

            val dead = 0.16f
            val norm = (clamped / maxR).coerceIn(0f, 1f)
            var outDx = 0
            var outDy = 0
            var mask = 0
            if (norm > dead) {
                val mag = ((norm - dead) / (1f - dead)).coerceIn(0f, 1f)
                outDx = (cos(ang) * mag * 1000.0).roundToInt().coerceIn(-1000, 1000)
                outDy = (sin(ang) * mag * 1000.0).roundToInt().coerceIn(-1000, 1000)
                val deg = Math.toDegrees(ang)
                if (deg > -157.5 && deg < -22.5) mask = mask or 4
                if (deg > 22.5 && deg < 157.5)   mask = mask or 8
                if (deg > -67.5 && deg < 67.5)   mask = mask or 2
                if (deg > 112.5 || deg < -112.5) mask = mask or 1
            }
            litMask = mask
            if (outDx != lastDx || outDy != lastDy) {
                lastDx = outDx
                lastDy = outDy
                onVecChanged(outDx, outDy)
            }
            invalidate()
        }

        override fun onDraw(canvas: Canvas) {
            val cx = width * 0.5f
            val cy = height * 0.5f
            val r = min(cx, cy) - 4f
            if (r <= 4f) return

            canvas.drawCircle(cx, cy, r, bgPaint)
            canvas.drawCircle(cx, cy, r * 0.62f, innerRingPaint)
            canvas.drawCircle(cx, cy, r, borderPaint)

            val ar = r * 0.78f
            val ah = r * 0.15f
            drawTri(canvas, cx, cy - ar, 0f, -ah, ah * 0.75f, (litMask and 4) != 0)
            drawTri(canvas, cx, cy + ar, 0f,  ah, ah * 0.75f, (litMask and 8) != 0)
            drawTri(canvas, cx - ar, cy, -ah, 0f, ah * 0.75f, (litMask and 1) != 0)
            drawTri(canvas, cx + ar, cy,  ah, 0f, ah * 0.75f, (litMask and 2) != 0)

            val kx = cx + knobNx * (r * 0.42f)
            val ky = cy + knobNy * (r * 0.42f)
            val kr = r * 0.28f
            canvas.drawCircle(kx, ky, kr, knobFillPaint)
            canvas.drawCircle(kx, ky, kr, knobRimPaint)
        }

        private fun drawTri(canvas: Canvas, px: Float, py: Float, vx: Float, vy: Float, halfW: Float, active: Boolean) {
            arrowPath.reset()
            arrowPath.moveTo(px + vx, py + vy)
            arrowPath.lineTo(px - vy * 0.5f - vx * 0.35f + (if (vy != 0f) -halfW else 0f),
                             py + vx * 0.5f - vy * 0.35f + (if (vx != 0f) -halfW else 0f))
            arrowPath.lineTo(px + vy * 0.5f - vx * 0.35f + (if (vy != 0f) halfW else 0f),
                             py - vx * 0.5f - vy * 0.35f + (if (vx != 0f) halfW else 0f))
            arrowPath.close()
            canvas.drawPath(arrowPath, if (active) arrowActivePaint else arrowPaint)
        }
    }

    private class ToggleActionButton(
        context: Context,
        private val label: String,
        private val onModeChanged: (armed: Boolean, held: Boolean) -> Unit
    ) : View(context) {

        var idleAlpha: Float = 0.85f
        private var armed = false
        private var held = false
        private var downMs = 0L

        private val rect = RectF()
        private val fillIdle = Paint(Paint.ANTI_ALIAS_FLAG).apply { color = Color.parseColor("#CC3B2311") }
        private val fillArmed = Paint(Paint.ANTI_ALIAS_FLAG).apply { color = Color.parseColor("#EE9B6821") }
        private val borderIdle = Paint(Paint.ANTI_ALIAS_FLAG).apply {
            color = Color.parseColor("#E6C89B54"); style = Paint.Style.STROKE; strokeWidth = 3f
        }
        private val borderArmed = Paint(Paint.ANTI_ALIAS_FLAG).apply {
            color = Color.parseColor("#FFFFE082"); style = Paint.Style.STROKE; strokeWidth = 4f
        }
        private val textPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
            color = Color.parseColor("#FFF7E9CE")
            textAlign = Paint.Align.CENTER
            isFakeBoldText = true
        }

        fun refreshAlpha() {
            alpha = if (armed || held) 1.0f else idleAlpha
        }

        fun disarmIfOneShot() {
            if (armed && !held) {
                armed = false
                onModeChanged(false, false)
                refreshAlpha()
                invalidate()
            }
        }

        fun reset() {
            armed = false
            held = false
            onModeChanged(false, false)
            refreshAlpha()
            invalidate()
        }

        override fun onTouchEvent(ev: MotionEvent): Boolean {
            when (ev.actionMasked) {
                MotionEvent.ACTION_DOWN -> {
                    downMs = ev.eventTime
                    held = true
                    onModeChanged(armed, true)
                    refreshAlpha()
                    invalidate()
                    return true
                }
                MotionEvent.ACTION_UP -> {
                    val dt = ev.eventTime - downMs
                    held = false
                    if (dt < 260L) {
                        armed = !armed
                    }
                    onModeChanged(armed, false)
                    refreshAlpha()
                    invalidate()
                    return true
                }
                MotionEvent.ACTION_CANCEL -> {
                    held = false
                    onModeChanged(armed, false)
                    refreshAlpha()
                    invalidate()
                    return true
                }
            }
            return true
        }

        override fun onDraw(canvas: Canvas) {
            val w = width.toFloat()
            val h = height.toFloat()
            if (w <= 4f || h <= 4f) return
            rect.set(3f, 3f, w - 3f, h - 3f)
            val lit = armed || held
            canvas.drawRoundRect(rect, 14f, 14f, if (lit) fillArmed else fillIdle)
            canvas.drawRoundRect(rect, 14f, 14f, if (lit) borderArmed else borderIdle)
            textPaint.textSize = h * 0.24f
            val ty = h * 0.5f - (textPaint.descent() + textPaint.ascent()) * 0.5f
            canvas.drawText(label, w * 0.5f, ty, textPaint)
        }
    }

    private class WesternActionButton(
        context: Context,
        private val label: String,
        private val onHoldChanged: (Boolean) -> Unit,
        private val onQuickTap: () -> Unit
    ) : View(context) {

        var idleAlpha: Float = 0.85f
        private var pressed = false
        private var downMs = 0L

        private val rect = RectF()
        private val fillIdle = Paint(Paint.ANTI_ALIAS_FLAG).apply { color = Color.parseColor("#CC3B2311") }
        private val fillPressed = Paint(Paint.ANTI_ALIAS_FLAG).apply { color = Color.parseColor("#EE7D4F24") }
        private val borderPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
            color = Color.parseColor("#E6C89B54"); style = Paint.Style.STROKE; strokeWidth = 3f
        }
        private val textPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
            color = Color.parseColor("#FFF7E9CE")
            textAlign = Paint.Align.CENTER
            isFakeBoldText = true
        }

        fun reset() {
            if (pressed) {
                pressed = false
                onHoldChanged(false)
            }
            alpha = idleAlpha
            invalidate()
        }

        override fun onTouchEvent(ev: MotionEvent): Boolean {
            when (ev.actionMasked) {
                MotionEvent.ACTION_DOWN -> {
                    pressed = true
                    downMs = ev.eventTime
                    alpha = 1.0f
                    onHoldChanged(true)
                    invalidate()
                    return true
                }
                MotionEvent.ACTION_UP -> {
                    val dt = ev.eventTime - downMs
                    pressed = false
                    alpha = idleAlpha
                    onHoldChanged(false)
                    if (dt < 260L) onQuickTap()
                    invalidate()
                    return true
                }
                MotionEvent.ACTION_CANCEL -> {
                    reset()
                    return true
                }
            }
            return true
        }

        override fun onDraw(canvas: Canvas) {
            val w = width.toFloat()
            val h = height.toFloat()
            if (w <= 4f || h <= 4f) return
            rect.set(3f, 3f, w - 3f, h - 3f)
            canvas.drawRoundRect(rect, 14f, 14f, if (pressed) fillPressed else fillIdle)
            canvas.drawRoundRect(rect, 14f, 14f, borderPaint)
            textPaint.textSize = h * 0.24f
            val ty = h * 0.5f - (textPaint.descent() + textPaint.ascent()) * 0.5f
            canvas.drawText(label, w * 0.5f, ty, textPaint)
        }
    }
}
