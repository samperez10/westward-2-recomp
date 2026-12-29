package com.westward2.recomp

import android.animation.ValueAnimator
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
import android.view.animation.DecelerateInterpolator
import android.widget.FrameLayout
import android.widget.LinearLayout
import kotlin.math.PI
import kotlin.math.atan2
import kotlin.math.cos
import kotlin.math.hypot
import kotlin.math.min
import kotlin.math.roundToInt
import kotlin.math.sin

/**
 * Semantic Frontier color tokens shared across Android touch controls & Quick Menu.
 * Contrast verified:
 *  - inkPrimary (#FFF7E9CE) on surfaceElevated (#E63D2412) >= 10.6:1 (AAA)
 *  - inkArmed   (#FF1E1006) on accentFill      (#FFE6AF4B) >=  8.9:1 (AAA)
 *  - inkPrimary (#FFF7E9CE) on destructiveBg   (#FF7A241A) >=  7.1:1 (AAA)
 */
internal object WwUiTokens {
    val surfaceBase     = Color.parseColor("#D826150A")
    val surfaceElevated = Color.parseColor("#E63D2412")
    val surfacePressed  = Color.parseColor("#F25C3618")
    val borderStructure = Color.parseColor("#E6C89B54")
    val borderBevel     = Color.parseColor("#38FFF2D6")
    val shadowSoft      = Color.parseColor("#66090402")

    val accentFill      = Color.parseColor("#F5E6AF4B")
    val accentBorder    = Color.parseColor("#FFFFE9A6")
    val accentGlow      = Color.parseColor("#55FFD670")

    val inkPrimary      = Color.parseColor("#FFF7E9CE")
    val inkMuted        = Color.parseColor("#B8F7E9CE")
    val inkArmed        = Color.parseColor("#FF1E1006")
    val destructiveBg   = Color.parseColor("#FF7A241A")

    val puckFill        = Color.parseColor("#F06A4020")
    val puckRim         = Color.parseColor("#FFF2CA7E")
}

internal fun View.animatePressScale(pressed: Boolean) {
    val target = if (pressed) 0.96f else 1.0f
    if (!ValueAnimator.areAnimatorsEnabled()) {
        scaleX = target
        scaleY = target
        return
    }
    animate().cancel()
    animate()
        .scaleX(target)
        .scaleY(target)
        .setDuration(150L)
        .setInterpolator(DecelerateInterpolator())
        .start()
}

/**
 * Western-styled simultaneous 3D RTS touch controls for Westward II on Android:
 *  - Bottom-Left: 360-degree analog Compass Camera Pad with quadratic curve,
 *    +18dp invisible hit-slop padding, and zero interference with simultaneous
 *    right-hand settler dotted-line drags / lasso selection.
 *  - Bottom-Right: 2x2 Frontier wooden plaques with bespoke vector icons:
 *      - HERO  (Sheriff Star)     : Snap camera to & select Hero (F1)
 *      - ROT   (Rotate Arrow)     : Rotate 3D building blueprint (R)
 *      - SHIFT (Multi-Select +)   : Tap to arm / hold for Shift+Click multi-select
 *      - ORDER (Waypoint Flag)    : Tap to arm -> next map tap orders settler(s) there
 *                                   via Right-Click (csCmdOnRightClick), or hold for rapid orders
 *
 * Shown STRICTLY during active PlayGui gameplay (never on intro splash, loading screens,
 * 3D Main Menu, Sandbox map picker, modal dialogs, or pause menu).
 */
class WwTouchControlsOverlay(
    context: Context,
    private val onCameraPadVec: (Int, Int) -> Unit,
    private val onShiftModeChanged: (armed: Boolean, held: Boolean) -> Unit,
    private val onOrderModeChanged: (armed: Boolean, held: Boolean) -> Unit,
    private val onRotateTap: () -> Unit,
    private val onHeroTap: () -> Unit,
    private val onPlaceConfirmTap: () -> Unit = {},
    private val onPlaceCancelTap: () -> Unit = {}
) : FrameLayout(context) {

    private var aspectFill = false
    private var gameAspectRatio = 4f / 3f
    private var placingBuilding = false
    private var rightRailVertical = false
    private val cameraPad: CompassPadView
    private val rightGrid: LinearLayout
    private val topRow: LinearLayout
    private val botRow: LinearLayout
    private val btnHero: IconActionButton
    private val btnRotate: IconActionButton
    private val btnShift: ToggleIconButton
    private val btnOrder: ToggleIconButton

    private fun dp(v: Float): Float =
        TypedValue.applyDimension(TypedValue.COMPLEX_UNIT_DIP, v, resources.displayMetrics)

    private fun dpInt(v: Float): Int = dp(v).toInt()

    init {
        isClickable = false
        isFocusable = false
        isMotionEventSplittingEnabled = true
        visibility = View.GONE

        // Extra +18dp invisible hit-slop around the visual compass dial so left thumb
        // never misses while tracking a settler's dotted order line with the right hand.
        val padHitSlop = dpInt(18f)
        cameraPad = CompassPadView(context, padHitSlop) { dx, dy -> onCameraPadVec(dx, dy) }
        addView(
            cameraPad,
            LayoutParams(dpInt(104f) + padHitSlop * 2, dpInt(104f) + padHitSlop * 2, Gravity.START or Gravity.BOTTOM)
        )

        rightGrid = LinearLayout(context).apply {
            orientation = LinearLayout.VERTICAL
            gravity = Gravity.CENTER_HORIZONTAL
            isMotionEventSplittingEnabled = true
            clipChildren = false
            clipToPadding = false
        }

        topRow = LinearLayout(context).apply {
            orientation = LinearLayout.HORIZONTAL
            gravity = Gravity.CENTER
            isMotionEventSplittingEnabled = true
            clipChildren = false
            clipToPadding = false
        }
        botRow = LinearLayout(context).apply {
            orientation = LinearLayout.HORIZONTAL
            gravity = Gravity.CENTER
            isMotionEventSplittingEnabled = true
            clipChildren = false
            clipToPadding = false
        }

        btnHero = IconActionButton(
            context = context,
            iconKind = IconKind.HERO,
            label = "HERO",
            desc = "Locate Hero (F1)",
            onQuickTap = { onHeroTap() }
        )
        btnRotate = IconActionButton(
            context = context,
            iconKind = IconKind.ROTATE,
            label = "ROT",
            desc = "Rotate Building (R)",
            onQuickTap = { onRotateTap() }
        )
        btnShift = ToggleIconButton(
            context = context,
            iconKind = IconKind.SHIFT,
            label = "SHIFT",
            desc = "Multi-select (Shift+Click)",
            onModeChanged = { armed, held -> onShiftModeChanged(armed, held) }
        )
        btnOrder = ToggleIconButton(
            context = context,
            iconKind = IconKind.ORDER,
            label = "ORDER",
            desc = "Order selected unit(s) to tapped location (Right-Click)",
            onModeChanged = { armed, held -> onOrderModeChanged(armed, held) }
        )

        val btnSz = dpInt(56f)
        val gap = dpInt(8f)
        topRow.addView(btnHero, LinearLayout.LayoutParams(btnSz, btnSz).apply { marginEnd = gap })
        topRow.addView(btnRotate, LinearLayout.LayoutParams(btnSz, btnSz))
        botRow.addView(btnShift, LinearLayout.LayoutParams(btnSz, btnSz).apply { marginEnd = gap })
        botRow.addView(btnOrder, LinearLayout.LayoutParams(btnSz, btnSz))

        rightGrid.addView(topRow, LinearLayout.LayoutParams(
            LinearLayout.LayoutParams.WRAP_CONTENT,
            LinearLayout.LayoutParams.WRAP_CONTENT
        ).apply { bottomMargin = gap })
        rightGrid.addView(botRow)

        addView(
            rightGrid,
            LayoutParams(LayoutParams.WRAP_CONTENT, LayoutParams.WRAP_CONTENT, Gravity.END or Gravity.BOTTOM)
        )
        clipChildren = false
        clipToPadding = false
    }

    fun updateLayoutForAspect(fill: Boolean, gameAspect: Float = 4f / 3f) {
        aspectFill = fill
        gameAspectRatio = gameAspect.coerceIn(1.2f, 2.2f)
        applyAlignedLayout(width, height)
    }

    fun setPlacingBuilding(placing: Boolean) {
        if (placingBuilding == placing) return
        placingBuilding = placing
        if (placing) {
            btnOrder.setContextualAction(
                icon = IconKind.PLACE,
                text = "PLACE",
                bgColor = WwUiTokens.accentFill,
                borderColor = WwUiTokens.accentBorder,
                inkColor = WwUiTokens.inkArmed,
                onTap = { onPlaceConfirmTap() }
            )
            btnShift.setContextualAction(
                icon = IconKind.CANCEL,
                text = "CANCEL",
                bgColor = WwUiTokens.destructiveBg,
                borderColor = WwUiTokens.borderStructure,
                inkColor = WwUiTokens.inkPrimary,
                onTap = { onPlaceCancelTap() }
            )
            btnRotate.setHighlighted(true)
        } else {
            btnOrder.clearContextualAction()
            btnShift.clearContextualAction()
            btnRotate.setHighlighted(false)
        }
    }

    fun disarmShiftIfOneShot() {
        btnShift.disarmIfOneShot()
    }

    fun disarmOrderIfOneShot() {
        btnOrder.disarmIfOneShot()
    }

    fun resetAll() {
        cameraPad.reset()
        btnHero.reset()
        btnRotate.reset()
        btnShift.reset()
        btnOrder.reset()
    }

    override fun onSizeChanged(w: Int, h: Int, oldw: Int, oldh: Int) {
        super.onSizeChanged(w, h, oldw, oldh)
        applyAlignedLayout(w, h)
    }

    private fun rebuildRightRail(verticalRail: Boolean, btnSizePx: Int) {
        val gap = dpInt(if (verticalRail) 6f else 8f)
        if (verticalRail != rightRailVertical) {
            rightRailVertical = verticalRail
            topRow.removeAllViews()
            botRow.removeAllViews()
            rightGrid.removeAllViews()
            if (verticalRail) {
                // Sleek 1x4 vertical column (fits 100% inside narrow 16:9 side bar with zero map overlap!)
                val order = listOf(btnHero, btnRotate, btnShift, btnOrder)
                for (i in order.indices) {
                    rightGrid.addView(order[i], LinearLayout.LayoutParams(btnSizePx, btnSizePx).apply {
                        bottomMargin = if (i < order.lastIndex) gap else 0
                    })
                }
            } else {
                // Spacious 2x2 Frontier plaque grid for Classic 4:3 side pillarbox
                topRow.addView(btnHero, LinearLayout.LayoutParams(btnSizePx, btnSizePx).apply { marginEnd = gap })
                topRow.addView(btnRotate, LinearLayout.LayoutParams(btnSizePx, btnSizePx))
                botRow.addView(btnShift, LinearLayout.LayoutParams(btnSizePx, btnSizePx).apply { marginEnd = gap })
                botRow.addView(btnOrder, LinearLayout.LayoutParams(btnSizePx, btnSizePx))
                rightGrid.addView(topRow, LinearLayout.LayoutParams(
                    LinearLayout.LayoutParams.WRAP_CONTENT,
                    LinearLayout.LayoutParams.WRAP_CONTENT
                ).apply { bottomMargin = gap })
                rightGrid.addView(botRow)
            }
        } else {
            val btns = listOf(btnHero, btnRotate, btnShift, btnOrder)
            for (i in btns.indices) {
                (btns[i].layoutParams as? LinearLayout.LayoutParams)?.apply {
                    width = btnSizePx
                    height = btnSizePx
                    if (verticalRail) {
                        marginEnd = 0
                        bottomMargin = if (i < btns.lastIndex) gap else 0
                    } else {
                        bottomMargin = 0
                        marginEnd = if (i == 0 || i == 2) gap else 0
                    }
                }
            }
        }
    }

    private fun applyAlignedLayout(vw: Int, vh: Int) {
        if (vw <= 0 || vh <= 0) return

        val gameW = min(vw.toFloat(), vh * gameAspectRatio)
        val sideMarginPx = if (aspectFill) 0f else (vw - gameW) * 0.5f

        // Three clean zero-overlap layout regimes:
        //  1. Spacious 4:3 pillarbox (side >= 130dp): 2x2 grid + full 104dp compass pad inside black bars
        //  2. Wide 16:9 pillarbox   (side >= 64dp):  1x4 vertical rail + fitted compass pad 100% inside bars
        //  3. Full Wide edge-to-edge (side < 64dp):  1x4 slim rail + auto-hide floating left thumbstick
        val spaciousBar = !aspectFill && sideMarginPx >= dp(130f)
        val narrowBar   = !aspectFill && !spaciousBar && sideMarginPx >= dp(64f)
        val inPillarbox = spaciousBar || narrowBar

        val visualPadPx = when {
            spaciousBar -> min(dp(106f), sideMarginPx - dp(12f)).toInt().coerceAtLeast(dpInt(84f))
            narrowBar   -> min(dp(84f), sideMarginPx - dp(8f)).toInt().coerceAtLeast(dpInt(58f))
            else        -> dpInt(92f)
        }
        val hitSlop = cameraPad.hitSlopPx
        val useVerticalRail = !spaciousBar
        val btnSizePx = when {
            spaciousBar -> min(dp(58f), (sideMarginPx - dp(18f)) * 0.5f).toInt().coerceAtLeast(dpInt(48f))
            narrowBar   -> min(dp(52f), sideMarginPx - dp(10f)).toInt().coerceAtLeast(dpInt(44f))
            else        -> dpInt(48f)
        }
        val padIdleAlpha = if (inPillarbox) 0.94f else 0.16f // Auto-hide floating ghost in Full Wide!
        val btnIdleAlpha = if (inPillarbox) 0.94f else 0.62f

        rebuildRightRail(useVerticalRail, btnSizePx)

        val padLp = cameraPad.layoutParams as LayoutParams
        padLp.width = visualPadPx + hitSlop * 2
        padLp.height = visualPadPx + hitSlop * 2
        val rightLp = rightGrid.layoutParams as LayoutParams

        if (inPillarbox) {
            // Centered 100% inside the left & right black pillarbox bars -> ZERO map/minimap overlap!
            val leftCenter = ((sideMarginPx - visualPadPx) * 0.5f).toInt().coerceAtLeast(dpInt(4f))
            val railW = if (useVerticalRail) btnSizePx else (btnSizePx * 2 + dpInt(8f))
            val rightCenter = ((sideMarginPx - railW) * 0.5f).toInt().coerceAtLeast(dpInt(4f))
            val hudBaseMargin = dpInt(20f)
            padLp.marginStart = (leftCenter - hitSlop).coerceAtLeast(0)
            padLp.bottomMargin = (hudBaseMargin - hitSlop).coerceAtLeast(0)
            rightLp.marginEnd = rightCenter
            rightLp.bottomMargin = dpInt(16f)
        } else {
            // Full Wide mode: auto-hide floating left pad sits cleanly above Minimap,
            // slim 1x4 rail hugs the right edge above the bottom-right portrait.
            val aboveHudMargin = (vh * 0.30f).toInt().coerceAtLeast(dpInt(110f))
            padLp.marginStart = (dpInt(12f) - hitSlop).coerceAtLeast(0)
            padLp.bottomMargin = (aboveHudMargin - hitSlop).coerceAtLeast(0)
            rightLp.marginEnd = dpInt(8f)
            rightLp.bottomMargin = (vh * 0.24f).toInt().coerceAtLeast(dpInt(92f))
        }

        cameraPad.layoutParams = padLp
        cameraPad.idleAlpha = padIdleAlpha
        cameraPad.alpha = padIdleAlpha

        btnHero.idleAlpha = btnIdleAlpha; btnHero.alpha = btnIdleAlpha
        btnRotate.idleAlpha = btnIdleAlpha; btnRotate.alpha = btnIdleAlpha
        btnShift.idleAlpha = btnIdleAlpha; btnShift.refreshAlpha()
        btnOrder.idleAlpha = btnIdleAlpha; btnOrder.refreshAlpha()

        rightGrid.layoutParams = rightLp
        requestLayout()
    }

    private enum class IconKind { HERO, ROTATE, SHIFT, ORDER, PLACE, CANCEL }

    /**
     * Frontier-wood & brass 360-degree analog compass camera pad.
     * Uses a quadratic response curve (mag^2) + 0.18 deadzone for silky precision,
     * plus invisible hit-slop padding so multi-touch drags never drop on edge misses.
     */
    private class CompassPadView(
        context: Context,
        val hitSlopPx: Int,
        private val onVecChanged: (Int, Int) -> Unit
    ) : View(context) {

        var idleAlpha: Float = 0.90f
        private var activePtrId = MotionEvent.INVALID_POINTER_ID
        private var knobNx = 0f
        private var knobNy = 0f
        private var drawnKnobNx = 0f
        private var drawnKnobNy = 0f
        private var drawnLitMask = -1
        private var lastDx = 0
        private var lastDy = 0
        private var litMask = 0

        private val d = resources.displayMetrics.density
        private val shadowPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
            color = WwUiTokens.shadowSoft; style = Paint.Style.FILL
        }
        private val bgPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
            color = WwUiTokens.surfaceBase; style = Paint.Style.FILL
        }
        private val innerTrackPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
            color = Color.parseColor("#44C89B54"); style = Paint.Style.STROKE; strokeWidth = 1.5f * d
        }
        private val borderPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
            color = WwUiTokens.borderStructure; style = Paint.Style.STROKE; strokeWidth = 2.2f * d
        }
        private val activeRimPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
            color = WwUiTokens.accentBorder; style = Paint.Style.STROKE; strokeWidth = 2.4f * d
        }
        private val bevelPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
            color = WwUiTokens.borderBevel; style = Paint.Style.STROKE; strokeWidth = 1.2f * d
        }
        private val vectorLinePaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
            color = WwUiTokens.accentGlow; style = Paint.Style.STROKE
            strokeWidth = 3f * d; strokeCap = Paint.Cap.ROUND
        }
        private val arrowIdlePaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
            color = WwUiTokens.inkMuted; style = Paint.Style.FILL
        }
        private val arrowActivePaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
            color = WwUiTokens.accentBorder; style = Paint.Style.FILL
        }
        private val puckFillPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
            color = WwUiTokens.puckFill; style = Paint.Style.FILL
        }
        private val puckRimPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
            color = WwUiTokens.puckRim; style = Paint.Style.STROKE; strokeWidth = 2.2f * d
        }
        private val puckDotPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
            color = WwUiTokens.inkPrimary; style = Paint.Style.FILL
        }
        private val arrowPath = Path()

        init {
            contentDescription = "Analog 360-degree camera pan pad"
        }

        fun reset() {
            activePtrId = MotionEvent.INVALID_POINTER_ID
            knobNx = 0f
            knobNy = 0f
            drawnKnobNx = 0f
            drawnKnobNy = 0f
            drawnLitMask = -1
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
            val visR = (min(cx, cy) - hitSlopPx).coerceAtLeast(24f)
            val maxR = visR * 0.64f
            if (maxR <= 1f) return
            val dx = x - cx
            val dy = y - cy
            val dist = hypot(dx.toDouble(), dy.toDouble()).toFloat()
            val clamped = min(dist, maxR)
            val ang = atan2(dy.toDouble(), dx.toDouble())
            knobNx = if (dist > 0.5f) ((cos(ang) * clamped) / maxR).toFloat() else 0f
            knobNy = if (dist > 0.5f) ((sin(ang) * clamped) / maxR).toFloat() else 0f

            val dead = 0.18f
            val norm = (clamped / maxR).coerceIn(0f, 1f)
            var outDx = 0
            var outDy = 0
            var mask = 0
            if (norm > dead) {
                val lin = ((norm - dead) / (1f - dead)).coerceIn(0f, 1f)
                // Quadratic response curve: ultra-fine precision near center, smooth full speed at rim
                val curved = lin * lin
                outDx = (cos(ang) * curved * 1000.0).roundToInt().coerceIn(-1000, 1000)
                outDy = (sin(ang) * curved * 1000.0).roundToInt().coerceIn(-1000, 1000)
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
            // Throttle UI-thread Canvas redraws (only invalidate when puck moves >= ~1.5dp
            // or cardinal direction changes) so 120Hz touch moves don't contend with GPU render.
            val movedPx = hypot(((knobNx - drawnKnobNx) * maxR).toDouble(), ((knobNy - drawnKnobNy) * maxR).toDouble()).toFloat()
            if (movedPx >= 1.5f * d || litMask != drawnLitMask) {
                drawnKnobNx = knobNx
                drawnKnobNy = knobNy
                drawnLitMask = litMask
                invalidate()
            }
        }

        override fun onDraw(canvas: Canvas) {
            val cx = width * 0.5f
            val cy = height * 0.5f
            val r = (min(cx, cy) - hitSlopPx - 2f * d).coerceAtLeast(16f)
            val active = activePtrId != MotionEvent.INVALID_POINTER_ID

            // Soft elevation shadow & walnut leather dial
            canvas.drawCircle(cx, cy + 2.5f * d, r + 1.5f * d, shadowPaint)
            canvas.drawCircle(cx, cy, r, bgPaint)
            canvas.drawCircle(cx, cy, r * 0.62f, innerTrackPaint)
            canvas.drawCircle(cx, cy, r - 2.2f * d, bevelPaint)
            canvas.drawCircle(cx, cy, r, if (active) activeRimPaint else borderPaint)

            // Cardinal brass chevrons
            val ar = r * 0.77f
            val ah = r * 0.145f
            drawTri(canvas, cx, cy - ar, 0f, -ah, ah * 0.72f, (litMask and 4) != 0)
            drawTri(canvas, cx, cy + ar, 0f,  ah, ah * 0.72f, (litMask and 8) != 0)
            drawTri(canvas, cx - ar, cy, -ah, 0f, ah * 0.72f, (litMask and 1) != 0)
            drawTri(canvas, cx + ar, cy,  ah, 0f, ah * 0.72f, (litMask and 2) != 0)

            val kx = cx + knobNx * (r * 0.42f)
            val ky = cy + knobNy * (r * 0.42f)
            if (active && hypot((kx - cx).toDouble(), (ky - cy).toDouble()) > 3f) {
                canvas.drawLine(cx, cy, kx, ky, vectorLinePaint)
            }

            val kr = r * 0.28f
            canvas.drawCircle(kx, ky + 1.5f * d, kr, shadowPaint)
            canvas.drawCircle(kx, ky, kr, puckFillPaint)
            canvas.drawCircle(kx, ky, kr, if (active) activeRimPaint else puckRimPaint)
            canvas.drawCircle(kx, ky, kr * 0.22f, puckDotPaint)
        }

        private fun drawTri(canvas: Canvas, px: Float, py: Float, vx: Float, vy: Float, halfW: Float, active: Boolean) {
            arrowPath.reset()
            arrowPath.moveTo(px + vx, py + vy)
            arrowPath.lineTo(
                px - vy * 0.5f - vx * 0.35f + (if (vy != 0f) -halfW else 0f),
                py + vx * 0.5f - vy * 0.35f + (if (vx != 0f) -halfW else 0f)
            )
            arrowPath.lineTo(
                px + vy * 0.5f - vx * 0.35f + (if (vy != 0f) halfW else 0f),
                py - vx * 0.5f - vy * 0.35f + (if (vx != 0f) halfW else 0f)
            )
            arrowPath.close()
            canvas.drawPath(arrowPath, if (active) arrowActivePaint else arrowIdlePaint)
        }
    }

    /** Shared vector icon drawer (2.2dp rounded strokes; outline idle -> filled active). */
    private object VectorIcons {
        private val path = Path()
        private val arcRect = RectF()

        fun draw(
            canvas: Canvas,
            kind: IconKind,
            cx: Float,
            cy: Float,
            size: Float,
            ink: Int,
            filled: Boolean,
            density: Float,
            strokePaint: Paint,
            fillPaint: Paint
        ) {
            strokePaint.color = ink
            strokePaint.strokeWidth = 2.0f * density
            fillPaint.color = ink

            val r = size * 0.5f
            when (kind) {
                IconKind.ORDER -> {
                    // Waypoint flag planted on target dot (optically centered)
                    val poleX = cx - r * 0.42f
                    val topY = cy - r * 0.72f
                    val botY = cy + r * 0.68f
                    canvas.drawLine(poleX, topY, poleX, botY, strokePaint)
                    // Pennant flag
                    path.reset()
                    path.moveTo(poleX, topY)
                    path.lineTo(cx + r * 0.68f, topY + r * 0.34f)
                    path.lineTo(poleX, topY + r * 0.76f)
                    path.close()
                    if (filled) {
                        canvas.drawPath(path, fillPaint)
                    } else {
                        canvas.drawPath(path, strokePaint)
                    }
                    // Ground target arc at pole base
                    arcRect.set(cx - r * 0.68f, botY - r * 0.24f, cx + r * 0.52f, botY + r * 0.32f)
                    canvas.drawArc(arcRect, 15f, 150f, false, strokePaint)
                }

                IconKind.SHIFT -> {
                    // Layered multi-select squares + plus mark
                    val s = r * 0.92f
                    val back = RectF(cx - s * 0.78f, cy - s * 0.78f, cx + s * 0.22f, cy + s * 0.22f)
                    val front = RectF(cx - s * 0.22f, cy - s * 0.22f, cx + s * 0.78f, cy + s * 0.78f)
                    val cr = 2.5f * density
                    if (filled) {
                        canvas.drawRoundRect(back, cr, cr, strokePaint)
                        canvas.drawRoundRect(front, cr, cr, fillPaint)
                    } else {
                        canvas.drawRoundRect(back, cr, cr, strokePaint)
                        canvas.drawRoundRect(front, cr, cr, strokePaint)
                    }
                    // Tiny '+' inside front square when idle (or bright dot when filled)
                    val pcx = front.centerX()
                    val pcy = front.centerY()
                    val arm = s * 0.24f
                    if (!filled) {
                        canvas.drawLine(pcx - arm, pcy, pcx + arm, pcy, strokePaint)
                        canvas.drawLine(pcx, pcy - arm, pcx, pcy + arm, strokePaint)
                    }
                }

                IconKind.ROTATE -> {
                    // 265-degree clockwise circular arrow (optically nudged slightly left for arrowhead balance)
                    val ox = cx - 0.5f * density
                    val rr = r * 0.74f
                    arcRect.set(ox - rr, cy - rr, ox + rr, cy + rr)
                    canvas.drawArc(arcRect, -70f, 265f, false, strokePaint)
                    // Arrowhead at -70 deg pointing clockwise
                    val tipAng = Math.toRadians(-62.0)
                    val tipX = ox + (cos(tipAng) * rr).toFloat()
                    val tipY = cy + (sin(tipAng) * rr).toFloat()
                    val head = r * 0.36f
                    path.reset()
                    path.moveTo(tipX + head * 0.25f, tipY + head * 0.15f)
                    path.lineTo(tipX - head * 0.85f, tipY - head * 0.35f)
                    path.lineTo(tipX - head * 0.25f, tipY + head * 0.80f)
                    path.close()
                    canvas.drawPath(path, fillPaint)
                }

                IconKind.HERO -> {
                    // 5-point Western Sheriff Star
                    val outer = r * 0.88f
                    val inner = r * 0.40f
                    path.reset()
                    for (i in 0 until 10) {
                        val a = -PI / 2.0 + i * PI / 5.0
                        val rad = if (i % 2 == 0) outer else inner
                        val px = cx + (cos(a) * rad).toFloat()
                        val py = cy + (sin(a) * rad).toFloat()
                        if (i == 0) path.moveTo(px, py) else path.lineTo(px, py)
                    }
                    path.close()
                    if (filled) {
                        canvas.drawPath(path, fillPaint)
                    } else {
                        canvas.drawPath(path, strokePaint)
                    }
                }

                IconKind.PLACE -> {
                    // Bold checkmark for confirming 3D building placement
                    strokePaint.strokeWidth = 2.6f * density
                    path.reset()
                    path.moveTo(cx - r * 0.66f, cy + r * 0.04f)
                    path.lineTo(cx - r * 0.14f, cy + r * 0.54f)
                    path.lineTo(cx + r * 0.72f, cy - r * 0.48f)
                    canvas.drawPath(path, strokePaint)
                }

                IconKind.CANCEL -> {
                    // Clean X cross for cancelling building placement
                    strokePaint.strokeWidth = 2.4f * density
                    val arm = r * 0.56f
                    canvas.drawLine(cx - arm, cy - arm, cx + arm, cy + arm, strokePaint)
                    canvas.drawLine(cx + arm, cy - arm, cx - arm, cy + arm, strokePaint)
                }
            }
        }
    }

    private class ToggleIconButton(
        context: Context,
        private val iconKind: IconKind,
        private val label: String,
        desc: String,
        private val onModeChanged: (armed: Boolean, held: Boolean) -> Unit
    ) : View(context) {

        var idleAlpha: Float = 0.90f
        private var armed = false
        private var held = false
        private var downMs = 0L

        // Optional contextual one-tap override (used for PLACE / CANCEL during building placement)
        private var ctxIcon: IconKind? = null
        private var ctxLabel: String? = null
        private var ctxBgColor: Int = 0
        private var ctxBorderColor: Int = 0
        private var ctxInkColor: Int = 0
        private var ctxOnTap: (() -> Unit)? = null
        private var ctxPressed = false
        private val ctxFillPaint = Paint(Paint.ANTI_ALIAS_FLAG)
        private val ctxBorderPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
            style = Paint.Style.STROKE; strokeWidth = 2.4f * resources.displayMetrics.density
        }

        private val d = resources.displayMetrics.density
        private val outerRect = RectF()
        private val innerRect = RectF()
        private val shadowRect = RectF()
        private val shadowPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply { color = WwUiTokens.shadowSoft }
        private val fillIdle = Paint(Paint.ANTI_ALIAS_FLAG).apply { color = WwUiTokens.surfaceElevated }
        private val fillArmed = Paint(Paint.ANTI_ALIAS_FLAG).apply { color = WwUiTokens.accentFill }
        private val borderIdle = Paint(Paint.ANTI_ALIAS_FLAG).apply {
            color = WwUiTokens.borderStructure; style = Paint.Style.STROKE; strokeWidth = 2.0f * d
        }
        private val borderArmed = Paint(Paint.ANTI_ALIAS_FLAG).apply {
            color = WwUiTokens.accentBorder; style = Paint.Style.STROKE; strokeWidth = 2.4f * d
        }
        private val bevelPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
            color = WwUiTokens.borderBevel; style = Paint.Style.STROKE; strokeWidth = 1.0f * d
        }
        private val iconStroke = Paint(Paint.ANTI_ALIAS_FLAG).apply {
            style = Paint.Style.STROKE; strokeCap = Paint.Cap.ROUND; strokeJoin = Paint.Join.ROUND
        }
        private val iconFill = Paint(Paint.ANTI_ALIAS_FLAG).apply { style = Paint.Style.FILL }
        private val labelPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
            textAlign = Paint.Align.CENTER; isFakeBoldText = true
        }
        private val pipPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
            color = WwUiTokens.inkArmed; style = Paint.Style.FILL
        }

        init {
            contentDescription = desc
        }

        fun refreshAlpha() {
            alpha = if (ctxIcon != null || armed || held) 1.0f else idleAlpha
        }

        fun setContextualAction(
            icon: IconKind,
            text: String,
            bgColor: Int,
            borderColor: Int,
            inkColor: Int,
            onTap: () -> Unit
        ) {
            if (armed || held) {
                armed = false
                held = false
                onModeChanged(false, false)
            }
            ctxIcon = icon
            ctxLabel = text
            ctxBgColor = bgColor
            ctxBorderColor = borderColor
            ctxInkColor = inkColor
            ctxOnTap = onTap
            ctxPressed = false
            ctxFillPaint.color = bgColor
            ctxBorderPaint.color = borderColor
            contentDescription = text
            refreshAlpha()
            invalidate()
        }

        fun clearContextualAction() {
            ctxIcon = null
            ctxLabel = null
            ctxOnTap = null
            ctxPressed = false
            contentDescription = label
            animatePressScale(false)
            refreshAlpha()
            invalidate()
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
            ctxPressed = false
            animatePressScale(false)
            onModeChanged(false, false)
            refreshAlpha()
            invalidate()
        }

        override fun onTouchEvent(ev: MotionEvent): Boolean {
            if (ctxIcon != null) {
                when (ev.actionMasked) {
                    MotionEvent.ACTION_DOWN -> {
                        downMs = ev.eventTime
                        ctxPressed = true
                        animatePressScale(true)
                        invalidate()
                        return true
                    }
                    MotionEvent.ACTION_UP -> {
                        val dt = ev.eventTime - downMs
                        ctxPressed = false
                        animatePressScale(false)
                        if (dt < 400L) ctxOnTap?.invoke()
                        invalidate()
                        return true
                    }
                    MotionEvent.ACTION_CANCEL -> {
                        ctxPressed = false
                        animatePressScale(false)
                        invalidate()
                        return true
                    }
                }
                return true
            }
            when (ev.actionMasked) {
                MotionEvent.ACTION_DOWN -> {
                    downMs = ev.eventTime
                    held = true
                    animatePressScale(true)
                    onModeChanged(armed, true)
                    refreshAlpha()
                    invalidate()
                    return true
                }
                MotionEvent.ACTION_UP -> {
                    val dt = ev.eventTime - downMs
                    held = false
                    animatePressScale(false)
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
                    animatePressScale(false)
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
            val pad = 2.5f * d
            val outerR = 14f * d
            val inset = 3f * d
            val innerR = (outerR - inset).coerceAtLeast(4f)
            val cIcon = ctxIcon
            if (cIcon != null) {
                shadowRect.set(pad, pad + 2f * d, w - pad, h - pad + 2f * d)
                canvas.drawRoundRect(shadowRect, outerR, outerR, shadowPaint)
                outerRect.set(pad, pad, w - pad, h - pad)
                canvas.drawRoundRect(outerRect, outerR, outerR, ctxFillPaint)
                canvas.drawRoundRect(outerRect, outerR, outerR, ctxBorderPaint)
                VectorIcons.draw(
                    canvas = canvas,
                    kind = cIcon,
                    cx = w * 0.5f,
                    cy = h * 0.39f,
                    size = h * 0.38f,
                    ink = ctxInkColor,
                    filled = true,
                    density = d,
                    strokePaint = iconStroke,
                    fillPaint = iconFill
                )
                labelPaint.color = ctxInkColor
                labelPaint.textSize = (h * 0.165f).coerceAtLeast(8.5f * d)
                val ty = h * 0.79f - (labelPaint.descent() + labelPaint.ascent()) * 0.5f
                canvas.drawText(ctxLabel ?: "", w * 0.5f, ty, labelPaint)
                return
            }
            val lit = armed || held

            shadowRect.set(pad, pad + 2f * d, w - pad, h - pad + 2f * d)
            canvas.drawRoundRect(shadowRect, outerR, outerR, shadowPaint)

            outerRect.set(pad, pad, w - pad, h - pad)
            canvas.drawRoundRect(outerRect, outerR, outerR, if (lit) fillArmed else fillIdle)
            innerRect.set(pad + inset, pad + inset, w - pad - inset, h - pad - inset)
            if (!lit) canvas.drawRoundRect(innerRect, innerR, innerR, bevelPaint)
            canvas.drawRoundRect(outerRect, outerR, outerR, if (lit) borderArmed else borderIdle)

            val ink = if (lit) WwUiTokens.inkArmed else WwUiTokens.inkPrimary
            VectorIcons.draw(
                canvas = canvas,
                kind = iconKind,
                cx = w * 0.5f,
                cy = h * 0.39f,
                size = h * 0.38f,
                ink = ink,
                filled = lit,
                density = d,
                strokePaint = iconStroke,
                fillPaint = iconFill
            )

            // Active armed status pip (top-right corner) so state is never color-only
            if (lit) {
                canvas.drawCircle(w - pad - 7.5f * d, pad + 7.5f * d, 2.5f * d, pipPaint)
            }

            labelPaint.color = ink
            labelPaint.textSize = (h * 0.175f).coerceAtLeast(9f * d)
            val ty = h * 0.79f - (labelPaint.descent() + labelPaint.ascent()) * 0.5f
            canvas.drawText(label, w * 0.5f, ty, labelPaint)
        }
    }

    private class IconActionButton(
        context: Context,
        private val iconKind: IconKind,
        private val label: String,
        desc: String,
        private val onQuickTap: () -> Unit
    ) : View(context) {

        var idleAlpha: Float = 0.90f
        private var pressed = false
        private var highlighted = false
        private var downMs = 0L

        private val d = resources.displayMetrics.density
        private val outerRect = RectF()
        private val innerRect = RectF()
        private val shadowRect = RectF()
        private val shadowPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply { color = WwUiTokens.shadowSoft }
        private val fillIdle = Paint(Paint.ANTI_ALIAS_FLAG).apply { color = WwUiTokens.surfaceElevated }
        private val fillPressed = Paint(Paint.ANTI_ALIAS_FLAG).apply { color = WwUiTokens.surfacePressed }
        private val borderIdle = Paint(Paint.ANTI_ALIAS_FLAG).apply {
            color = WwUiTokens.borderStructure; style = Paint.Style.STROKE; strokeWidth = 2.0f * d
        }
        private val borderPressed = Paint(Paint.ANTI_ALIAS_FLAG).apply {
            color = WwUiTokens.accentBorder; style = Paint.Style.STROKE; strokeWidth = 2.2f * d
        }
        private val bevelPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
            color = WwUiTokens.borderBevel; style = Paint.Style.STROKE; strokeWidth = 1.0f * d
        }
        private val iconStroke = Paint(Paint.ANTI_ALIAS_FLAG).apply {
            style = Paint.Style.STROKE; strokeCap = Paint.Cap.ROUND; strokeJoin = Paint.Join.ROUND
        }
        private val iconFill = Paint(Paint.ANTI_ALIAS_FLAG).apply { style = Paint.Style.FILL }
        private val labelPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
            color = WwUiTokens.inkPrimary; textAlign = Paint.Align.CENTER; isFakeBoldText = true
        }

        init {
            contentDescription = desc
        }

        fun setHighlighted(on: Boolean) {
            if (highlighted == on) return
            highlighted = on
            alpha = if (on || pressed) 1.0f else idleAlpha
            invalidate()
        }

        fun reset() {
            pressed = false
            animatePressScale(false)
            alpha = if (highlighted) 1.0f else idleAlpha
            invalidate()
        }

        override fun onTouchEvent(ev: MotionEvent): Boolean {
            when (ev.actionMasked) {
                MotionEvent.ACTION_DOWN -> {
                    pressed = true
                    downMs = ev.eventTime
                    alpha = 1.0f
                    animatePressScale(true)
                    invalidate()
                    return true
                }
                MotionEvent.ACTION_UP -> {
                    val dt = ev.eventTime - downMs
                    pressed = false
                    alpha = idleAlpha
                    animatePressScale(false)
                    if (dt < 300L) onQuickTap()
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
            val pad = 2.5f * d
            val outerR = 14f * d
            val inset = 3f * d
            val innerR = (outerR - inset).coerceAtLeast(4f)

            shadowRect.set(pad, pad + 2f * d, w - pad, h - pad + 2f * d)
            canvas.drawRoundRect(shadowRect, outerR, outerR, shadowPaint)

            outerRect.set(pad, pad, w - pad, h - pad)
            canvas.drawRoundRect(outerRect, outerR, outerR, if (pressed) fillPressed else fillIdle)
            innerRect.set(pad + inset, pad + inset, w - pad - inset, h - pad - inset)
            canvas.drawRoundRect(innerRect, innerR, innerR, bevelPaint)
            canvas.drawRoundRect(outerRect, outerR, outerR, if (pressed || highlighted) borderPressed else borderIdle)

            val ink = if (pressed || highlighted) WwUiTokens.accentBorder else WwUiTokens.inkPrimary
            VectorIcons.draw(
                canvas = canvas,
                kind = iconKind,
                cx = w * 0.5f,
                cy = h * 0.39f,
                size = h * 0.38f,
                ink = ink,
                filled = pressed,
                density = d,
                strokePaint = iconStroke,
                fillPaint = iconFill
            )

            labelPaint.color = ink
            labelPaint.textSize = (h * 0.175f).coerceAtLeast(9f * d)
            val ty = h * 0.79f - (labelPaint.descent() + labelPaint.ascent()) * 0.5f
            canvas.drawText(label, w * 0.5f, ty, labelPaint)
        }
    }
}
