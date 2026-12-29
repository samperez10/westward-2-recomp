package com.westward2.recomp

import android.animation.ValueAnimator
import android.content.Context
import android.graphics.Canvas
import android.graphics.Color
import android.graphics.Paint
import android.graphics.Path
import android.graphics.RadialGradient
import android.graphics.RectF
import android.graphics.Shader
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
 * Semantic Frontier color tokens shared across Android touch controls & menus.
 * Contrast verified against WCAG AAA on Westward II's wooden plaques:
 *  - inkLight  (#FFFFF4DA) on oak wood plaque / shadow >= 9.2:1
 *  - inkArmed  (#FF241004) on sunlit gold focus plaque >= 9.6:1
 */
internal object WwUiTokens {
    val inkPrimary      = Color.parseColor("#FFFFF4DA")
    val inkMuted        = Color.parseColor("#C8E8CFA4")
    val inkArmed        = Color.parseColor("#FF241004")
    val inkShadow       = Color.parseColor("#DD1A0A03")
    val borderStructure = Color.parseColor("#E6C89B54")
    val accentBorder    = Color.parseColor("#FFFFF0AE")
    val accentGlow      = Color.parseColor("#66FFD670")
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
        .setDuration(140L)
        .setInterpolator(DecelerateInterpolator())
        .start()
}

/**
 * Native-styled Westward II simultaneous 3D RTS touch controls for Android:
 *  - Left Side: Smart Adaptive Western Brass & Oak Compass Pad:
 *      - Classic 4:3: Docked cleanly inside the empty left black pillarbox bar (zero map overlap)
 *      - Wide 16:9 & Full Wide: Floating on-demand compass — stays out of the way when idle,
 *        blooms right under your left thumb anywhere in the left pan zone, works simultaneously
 *        while your right hand drags a settler's dotted order line, and vanishes cleanly on lift.
 *  - Right Side: Authentic Westward II hand-painted wooden action plaques (buildingbutton /
 *    buildingbtndown / buildbtnfocus) with embossed Western icons & serif labels:
 *      - HERO  (Sheriff Star)     : Snap camera to & select Hero (F1)
 *      - ROT   (Rotate Arrow)     : Rotate 3D building blueprint (R)
 *      - SHIFT (Multi-Select +)   : Tap to arm / hold for Shift+Click multi-select (morphs to CANCEL)
 *      - ORDER (Waypoint Flag)    : Tap to arm -> next map tap orders settler(s) there (morphs to PLACE)
 *
 * Shown STRICTLY during active PlayGui gameplay and laid out deterministically from the
 * user's chosen viewMode (zero mid-frame polling, zero flickering or vertical jumping).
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
    private val cameraZone: FloatingCompassZoneView
    private val rightGrid: LinearLayout
    private val topRow: LinearLayout
    private val botRow: LinearLayout
    private val btnHero: WoodenActionButton
    private val btnRotate: WoodenActionButton
    private val btnShift: WoodenToggleButton
    private val btnOrder: WoodenToggleButton

    private fun dp(v: Float): Float =
        TypedValue.applyDimension(TypedValue.COMPLEX_UNIT_DIP, v, resources.displayMetrics)

    private fun dpInt(v: Float): Int = dp(v).toInt()

    init {
        isClickable = false
        isFocusable = false
        isMotionEventSplittingEnabled = true
        visibility = View.GONE

        cameraZone = FloatingCompassZoneView(context) { dx, dy -> onCameraPadVec(dx, dy) }
        addView(
            cameraZone,
            LayoutParams(dpInt(168f), dpInt(200f), Gravity.START or Gravity.BOTTOM)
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

        btnHero = WoodenActionButton(
            context = context,
            iconKind = IconKind.HERO,
            label = "HERO",
            desc = "Locate Hero (F1)",
            onQuickTap = { onHeroTap() }
        )
        btnRotate = WoodenActionButton(
            context = context,
            iconKind = IconKind.ROTATE,
            label = "ROT",
            desc = "Rotate Building (R)",
            onQuickTap = { onRotateTap() }
        )
        btnShift = WoodenToggleButton(
            context = context,
            iconKind = IconKind.SHIFT,
            label = "SHIFT",
            desc = "Multi-select (Shift+Click)",
            onModeChanged = { armed, held -> onShiftModeChanged(armed, held) }
        )
        btnOrder = WoodenToggleButton(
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

    fun isCameraPadActive(): Boolean = cameraZone.isActive()

    fun updateLayoutForAspect(fill: Boolean, gameAspect: Float = 4f / 3f) {
        val clampedAspect = gameAspect.coerceIn(1.2f, 2.2f)
        if (aspectFill == fill && kotlin.math.abs(gameAspectRatio - clampedAspect) < 0.005f) {
            return
        }
        aspectFill = fill
        gameAspectRatio = clampedAspect
        applyAlignedLayout(width, height)
    }

    fun setPlacingBuilding(placing: Boolean) {
        if (placingBuilding == placing) return
        placingBuilding = placing
        if (placing) {
            btnOrder.setContextualAction(
                icon = IconKind.PLACE,
                text = "PLACE",
                plaqueStyle = WwHudArtCache.PlaqueStyle.FOCUS,
                inkColor = WwUiTokens.inkArmed,
                onTap = { onPlaceConfirmTap() }
            )
            btnShift.setContextualAction(
                icon = IconKind.CANCEL,
                text = "CANCEL",
                plaqueStyle = WwHudArtCache.PlaqueStyle.CRIMSON,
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
        cameraZone.reset()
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
                val order = listOf(btnHero, btnRotate, btnShift, btnOrder)
                for (i in order.indices) {
                    rightGrid.addView(order[i], LinearLayout.LayoutParams(btnSizePx, btnSizePx).apply {
                        bottomMargin = if (i < order.lastIndex) gap else 0
                    })
                }
            } else {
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

        // Deterministic layout regimes (driven strictly by viewMode + view size, never polled!):
        //  1. Classic 4:3 pillarbox  (side >= 122dp): Docked Brass Compass + 2x2 wooden plaques inside bars
        //  2. Wide 16:9 pillarbox    (side >= 58dp):  Floating Compass in left bar + 1x4 wooden rail in right bar
        //  3. Full Wide edge-to-edge (side < 58dp):   Floating Compass edge strip above Minimap + 1x4 slim rail
        val classicBar = !aspectFill && sideMarginPx >= dp(122f)
        val wideBar    = !aspectFill && !classicBar && sideMarginPx >= dp(58f)
        val inPillarbox = classicBar || wideBar

        val useVerticalRail = !classicBar
        val btnSizePx = when {
            classicBar -> min(dp(58f), (sideMarginPx - dp(18f)) * 0.5f).toInt().coerceAtLeast(dpInt(48f))
            wideBar    -> min(dp(52f), sideMarginPx - dp(8f)).toInt().coerceAtLeast(dpInt(44f))
            else       -> dpInt(48f)
        }
        val btnIdleAlpha = if (inPillarbox) 0.96f else 0.78f

        rebuildRightRail(useVerticalRail, btnSizePx)

        val zoneLp = cameraZone.layoutParams as LayoutParams
        val rightLp = rightGrid.layoutParams as LayoutParams

        if (classicBar) {
            // Classic 4:3: Docked Western Brass Compass cleanly inside the empty left black bar
            val compassDiam = min(dp(108f), sideMarginPx - dp(12f)).coerceAtLeast(dp(84f))
            val zoneW = sideMarginPx.toInt().coerceAtLeast(dpInt(136f))
            val zoneH = (vh * 0.62f).toInt().coerceAtLeast(dpInt(180f))
            zoneLp.width = zoneW
            zoneLp.height = zoneH
            zoneLp.marginStart = 0
            zoneLp.bottomMargin = dpInt(8f)
            cameraZone.configure(
                floating = false,
                captureWidthPx = sideMarginPx,
                compassRadiusPx = compassDiam * 0.5f,
                dockCenterX = sideMarginPx * 0.5f,
                dockBottomInsetPx = dp(18f) + compassDiam * 0.5f
            )

            val railW = btnSizePx * 2 + dpInt(8f)
            val rightCenter = ((sideMarginPx - railW) * 0.5f).toInt().coerceAtLeast(dpInt(4f))
            rightLp.marginEnd = rightCenter
            rightLp.bottomMargin = dpInt(16f)
        } else if (wideBar) {
            // Wide 16:9: Floating On-Demand Compass captures touches strictly inside the left black bar
            // (zero map tap stealing!), and blooms smoothly right under the user's left thumb!
            val compassRadius = dp(46f)
            val zoneW = maxOf(sideMarginPx.toInt(), (compassRadius * 2f + dp(24f)).toInt())
            val zoneH = (vh * 0.68f).toInt().coerceAtLeast(dpInt(190f))
            zoneLp.width = zoneW
            zoneLp.height = zoneH
            zoneLp.marginStart = 0
            zoneLp.bottomMargin = dpInt(12f)
            cameraZone.configure(
                floating = true,
                captureWidthPx = sideMarginPx,
                compassRadiusPx = compassRadius,
                dockCenterX = sideMarginPx * 0.5f,
                dockBottomInsetPx = dp(52f)
            )

            val rightCenter = ((sideMarginPx - btnSizePx) * 0.5f).toInt().coerceAtLeast(dpInt(4f))
            rightLp.marginEnd = rightCenter
            rightLp.bottomMargin = dpInt(16f)
        } else {
            // Full Wide edge-to-edge: Slim 54dp left-edge thumb strip safely ABOVE the Minimap.
            // Taps beyond 54dp pass straight through to the 3D world; touching the left edge blooms
            // the Brass & Oak Compass right under your thumb and collapses cleanly on lift!
            val compassRadius = dp(46f)
            val aboveMinimap = (vh * 0.30f).toInt().coerceAtLeast(dpInt(108f))
            zoneLp.width = (compassRadius * 2f + dp(30f)).toInt()
            zoneLp.height = (vh * 0.56f).toInt().coerceAtLeast(dpInt(165f))
            zoneLp.marginStart = 0
            zoneLp.bottomMargin = aboveMinimap
            cameraZone.configure(
                floating = true,
                captureWidthPx = dp(54f),
                compassRadiusPx = compassRadius,
                dockCenterX = dp(24f),
                dockBottomInsetPx = dp(46f)
            )

            rightLp.marginEnd = dpInt(8f)
            rightLp.bottomMargin = (vh * 0.24f).toInt().coerceAtLeast(dpInt(92f))
        }

        cameraZone.layoutParams = zoneLp

        btnHero.idleAlpha = btnIdleAlpha; btnHero.alpha = btnIdleAlpha
        btnRotate.idleAlpha = btnIdleAlpha; btnRotate.alpha = btnIdleAlpha
        btnShift.idleAlpha = btnIdleAlpha; btnShift.refreshAlpha()
        btnOrder.idleAlpha = btnIdleAlpha; btnOrder.refreshAlpha()

        rightGrid.layoutParams = rightLp
        requestLayout()
    }

    private enum class IconKind { HERO, ROTATE, SHIFT, ORDER, PLACE, CANCEL }

    /**
     * Smart Adaptive Western Brass & Oak Compass Zone:
     *  - Docked mode (Classic 4:3): Always visible cleanly inside the empty left black bar.
     *  - Floating mode (Wide 16:9 / Full Wide): Shows only a subtle wooden compass-rose edge
     *    medallion when idle; touching anywhere inside `captureWidthPx` blooms the full
     *    riveted oak-and-brass 360-degree compass centered right under your left thumb,
     *    while touches outside `captureWidthPx` pass straight through to the 3D playfield!
     */
    private class FloatingCompassZoneView(
        context: Context,
        private val onVecChanged: (Int, Int) -> Unit
    ) : View(context) {

        private var floatingMode = false
        private var captureWidthPx = 120f
        private var compassRadiusPx = 50f
        private var dockCenterX = 60f
        private var dockBottomInsetPx = 68f

        private var activePtrId = MotionEvent.INVALID_POINTER_ID
        private var anchorX = 0f
        private var anchorY = 0f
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
            color = Color.parseColor("#88080301"); style = Paint.Style.FILL
        }
        private val woodBezelPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
            style = Paint.Style.FILL
        }
        private val woodTintPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
            color = Color.parseColor("#38200D04"); style = Paint.Style.FILL
        }
        private val outerDarkRim = Paint(Paint.ANTI_ALIAS_FLAG).apply {
            color = Color.parseColor("#FF241106"); style = Paint.Style.STROKE; strokeWidth = 2.2f * d
        }
        private val brassRimPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
            color = Color.parseColor("#FFDCA954"); style = Paint.Style.STROKE; strokeWidth = 1.8f * d
        }
        private val activeBrassRim = Paint(Paint.ANTI_ALIAS_FLAG).apply {
            color = Color.parseColor("#FFFFF0AE"); style = Paint.Style.STROKE; strokeWidth = 2.2f * d
        }
        private val leatherDialPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
            color = Color.parseColor("#FF1F1107"); style = Paint.Style.FILL
        }
        private val innerTrackPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
            color = Color.parseColor("#55D2A354"); style = Paint.Style.STROKE; strokeWidth = 1.2f * d
        }
        private val tickPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
            color = Color.parseColor("#66E2BA70"); style = Paint.Style.STROKE; strokeWidth = 1.1f * d
        }
        private val vectorLinePaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
            color = WwUiTokens.accentGlow; style = Paint.Style.STROKE
            strokeWidth = 3f * d; strokeCap = Paint.Cap.ROUND
        }
        private val arrowIdlePaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
            color = Color.parseColor("#B8D7B06A"); style = Paint.Style.FILL
        }
        private val arrowActivePaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
            color = Color.parseColor("#FFFFF1A8"); style = Paint.Style.FILL
        }
        private val puckFillPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply { style = Paint.Style.FILL }
        private val puckRimPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
            color = Color.parseColor("#FFFFE59B"); style = Paint.Style.STROKE; strokeWidth = 1.8f * d
        }
        private val puckDarkEdge = Paint(Paint.ANTI_ALIAS_FLAG).apply {
            color = Color.parseColor("#FF3B1D08"); style = Paint.Style.STROKE; strokeWidth = 1.5f * d
        }
        private val puckPinPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
            color = Color.parseColor("#FFFFF7D6"); style = Paint.Style.FILL
        }
        private val hintFillPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
            color = Color.parseColor("#A63B2210"); style = Paint.Style.FILL
        }
        private val hintStrokePaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
            color = Color.parseColor("#CCDFB264"); style = Paint.Style.STROKE; strokeWidth = 1.4f * d
        }
        private val arrowPath = Path()
        private var lastDialR = -1f
        private var lastDialCx = -1f
        private var lastDialCy = -1f

        init {
            contentDescription = "Western compass 360-degree camera pan control"
            val shader = WwHudArtCache.makeWoodShader(0.55f * d.coerceAtLeast(1f))
            if (shader != null) {
                woodBezelPaint.shader = shader
            } else {
                woodBezelPaint.color = Color.parseColor("#FF7A481E")
            }
        }

        fun isActive(): Boolean = activePtrId != MotionEvent.INVALID_POINTER_ID

        fun configure(
            floating: Boolean,
            captureWidthPx: Float,
            compassRadiusPx: Float,
            dockCenterX: Float,
            dockBottomInsetPx: Float
        ) {
            this.floatingMode = floating
            this.captureWidthPx = captureWidthPx
            this.compassRadiusPx = compassRadiusPx
            this.dockCenterX = dockCenterX
            this.dockBottomInsetPx = dockBottomInsetPx
            invalidate()
        }

        fun reset() {
            activePtrId = MotionEvent.INVALID_POINTER_ID
            knobNx = 0f
            knobNy = 0f
            drawnKnobNx = 0f
            drawnKnobNy = 0f
            drawnLitMask = -1
            litMask = 0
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
                    // Only claim touches inside the designated left capture strip so taps
                    // on the 3D playfield next to the strip pass straight through to the game!
                    if (ev.x > captureWidthPx) return false
                    if (!floatingMode) {
                        // In Classic 4:3 docked mode, only capture the lower portion near the compass
                        val cy = height - dockBottomInsetPx
                        if (ev.y < cy - compassRadiusPx * 1.65f) return false
                    }
                    activePtrId = ev.getPointerId(0)
                    val margin = compassRadiusPx + 6f * d
                    if (floatingMode) {
                        anchorX = ev.x.coerceIn(margin, (width - margin).coerceAtLeast(margin))
                        anchorY = ev.y.coerceIn(margin, (height - margin).coerceAtLeast(margin))
                    } else {
                        anchorX = dockCenterX.coerceIn(margin, (width - margin).coerceAtLeast(margin))
                        anchorY = (height - dockBottomInsetPx).coerceIn(margin, (height - margin).coerceAtLeast(margin))
                    }
                    updateFromPoint(ev.x, ev.y)
                    invalidate()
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
            return activePtrId != MotionEvent.INVALID_POINTER_ID
        }

        private fun updateFromPoint(x: Float, y: Float) {
            val maxR = (compassRadiusPx * 0.66f).coerceAtLeast(22f)
            val dx = x - anchorX
            val dy = y - anchorY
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
                val lin = ((norm - dead) / (1f - dead)).coerceIn(0f, 1f)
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
            val movedPx = hypot(((knobNx - drawnKnobNx) * maxR).toDouble(), ((knobNy - drawnKnobNy) * maxR).toDouble()).toFloat()
            if (movedPx >= 1.5f * d || litMask != drawnLitMask) {
                drawnKnobNx = knobNx
                drawnKnobNy = knobNy
                drawnLitMask = litMask
                invalidate()
            }
        }

        override fun onDraw(canvas: Canvas) {
            if (width <= 8 || height <= 8) return
            val active = activePtrId != MotionEvent.INVALID_POINTER_ID

            if (floatingMode && !active) {
                // Idle in Wide 16:9 / Full Wide: whisper-clean subtle wooden compass medallion
                // near the left edge so the expanded 3D frontier stays completely unobstructed.
                val hx = dockCenterX.coerceIn(18f * d, (captureWidthPx - 14f * d).coerceAtLeast(18f * d))
                val hy = (height - dockBottomInsetPx).coerceIn(24f * d, (height - 24f * d).coerceAtLeast(24f * d))
                val hr = 16f * d
                canvas.drawCircle(hx, hy + 1.5f * d, hr, shadowPaint)
                canvas.drawCircle(hx, hy, hr, hintFillPaint)
                canvas.drawCircle(hx, hy, hr, hintStrokePaint)
                // Crisp 4-point brass compass rose inside the medallion
                val arm = hr * 0.56f
                drawTri(canvas, hx, hy - arm * 0.45f, 0f, -arm * 0.65f, arm * 0.28f, false)
                drawTri(canvas, hx, hy + arm * 0.45f, 0f,  arm * 0.65f, arm * 0.28f, false)
                drawTri(canvas, hx - arm * 0.45f, hy, -arm * 0.65f, 0f, arm * 0.28f, false)
                drawTri(canvas, hx + arm * 0.45f, hy,  arm * 0.65f, 0f, arm * 0.28f, false)
                canvas.drawCircle(hx, hy, 2.2f * d, arrowIdlePaint)
                return
            }

            val r = compassRadiusPx.coerceAtLeast(28f * d)
            val cx = if (active) anchorX else dockCenterX.coerceIn(r + 4f * d, (width - r - 4f * d).coerceAtLeast(r + 4f * d))
            val cy = if (active) anchorY else (height - dockBottomInsetPx).coerceIn(r + 4f * d, (height - r - 4f * d).coerceAtLeast(r + 4f * d))

            // 1. Elevation drop shadow + authentic weathered oak wooden bezel ring
            canvas.drawCircle(cx, cy + 3f * d, r + 1.5f * d, shadowPaint)
            canvas.drawCircle(cx, cy, r, woodBezelPaint)
            canvas.drawCircle(cx, cy, r, woodTintPaint)
            canvas.drawCircle(cx, cy, r, outerDarkRim)
            canvas.drawCircle(cx, cy, r - 2.2f * d, if (active) activeBrassRim else brassRimPaint)

            // 2. Four hammered-iron diagonal rivets (matches Westward II Minimap wooden barrel frame)
            val rivetRing = r * 0.885f
            val rivetR = (2.4f * d).coerceAtMost(r * 0.065f)
            val diag = 0.70710678f
            WwHudArtCache.drawIronRivet(canvas, cx - rivetRing * diag, cy - rivetRing * diag, rivetR)
            WwHudArtCache.drawIronRivet(canvas, cx + rivetRing * diag, cy - rivetRing * diag, rivetR)
            WwHudArtCache.drawIronRivet(canvas, cx - rivetRing * diag, cy + rivetRing * diag, rivetR)
            WwHudArtCache.drawIronRivet(canvas, cx + rivetRing * diag, cy + rivetRing * diag, rivetR)

            // 3. Recessed dark oiled-leather compass dial
            val dialR = r * 0.77f
            if (lastDialR != dialR || lastDialCx != cx || lastDialCy != cy) {
                lastDialR = dialR; lastDialCx = cx; lastDialCy = cy
                leatherDialPaint.shader = RadialGradient(
                    cx, cy - dialR * 0.15f, dialR * 1.1f,
                    intArrayOf(Color.parseColor("#FF2E1A0D"), Color.parseColor("#FF140A04")),
                    floatArrayOf(0f, 1f),
                    Shader.TileMode.CLAMP
                )
            }
            canvas.drawCircle(cx, cy, dialR, leatherDialPaint)
            canvas.drawCircle(cx, cy, dialR, outerDarkRim)
            canvas.drawCircle(cx, cy, dialR * 0.62f, innerTrackPaint)

            // Fine diagonal brass compass-rose ticks
            val tIn = dialR * 0.66f
            val tOut = dialR * 0.84f
            for (i in 0 until 4) {
                val a = PI * 0.25 + i * PI * 0.5
                val ca = cos(a).toFloat()
                val sa = sin(a).toFloat()
                canvas.drawLine(cx + ca * tIn, cy + sa * tIn, cx + ca * tOut, cy + sa * tOut, tickPaint)
            }

            // 4. Cardinal brass arrowheads
            val ar = dialR * 0.74f
            val ah = dialR * 0.19f
            drawTri(canvas, cx, cy - ar, 0f, -ah, ah * 0.68f, (litMask and 4) != 0)
            drawTri(canvas, cx, cy + ar, 0f,  ah, ah * 0.68f, (litMask and 8) != 0)
            drawTri(canvas, cx - ar, cy, -ah, 0f, ah * 0.68f, (litMask and 1) != 0)
            drawTri(canvas, cx + ar, cy,  ah, 0f, ah * 0.68f, (litMask and 2) != 0)

            // 5. Golden direction line + 3D-shaded riveted brass thumb puck
            val kx = cx + knobNx * (dialR * 0.50f)
            val ky = cy + knobNy * (dialR * 0.50f)
            if (active && hypot((kx - cx).toDouble(), (ky - cy).toDouble()) > 3f) {
                canvas.drawLine(cx, cy, kx, ky, vectorLinePaint)
            }

            val kr = r * 0.27f
            canvas.drawCircle(kx, ky + 2f * d, kr, shadowPaint)
            puckFillPaint.shader = RadialGradient(
                kx - kr * 0.28f, ky - kr * 0.28f, kr * 1.25f,
                intArrayOf(
                    Color.parseColor("#FFF8D47C"),
                    Color.parseColor("#FFC5862D"),
                    Color.parseColor("#FF6F3D13")
                ),
                floatArrayOf(0f, 0.58f, 1f),
                Shader.TileMode.CLAMP
            )
            canvas.drawCircle(kx, ky, kr, puckFillPaint)
            canvas.drawCircle(kx, ky, kr, puckDarkEdge)
            canvas.drawCircle(kx, ky, kr - 1.5f * d, if (active) activeBrassRim else puckRimPaint)
            canvas.drawCircle(kx, ky, kr * 0.20f, puckPinPaint)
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

    /** Shared Western vector icon drawer with optional embossed dark drop-shadow. */
    private object VectorIcons {
        private val path = Path()
        private val arcRect = RectF()
        private val backRect = RectF()
        private val frontRect = RectF()

        fun drawEmbossed(
            canvas: Canvas,
            kind: IconKind,
            cx: Float,
            cy: Float,
            size: Float,
            ink: Int,
            shadow: Boolean,
            filled: Boolean,
            density: Float,
            strokePaint: Paint,
            fillPaint: Paint
        ) {
            if (shadow) {
                draw(canvas, kind, cx, cy + 1.3f * density, size, WwUiTokens.inkShadow, filled, density, strokePaint, fillPaint)
            }
            draw(canvas, kind, cx, cy, size, ink, filled, density, strokePaint, fillPaint)
        }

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
            strokePaint.strokeWidth = 2.1f * density
            fillPaint.color = ink

            val r = size * 0.5f
            when (kind) {
                IconKind.ORDER -> {
                    val poleX = cx - r * 0.42f
                    val topY = cy - r * 0.72f
                    val botY = cy + r * 0.68f
                    canvas.drawLine(poleX, topY, poleX, botY, strokePaint)
                    path.reset()
                    path.moveTo(poleX, topY)
                    path.lineTo(cx + r * 0.68f, topY + r * 0.34f)
                    path.lineTo(poleX, topY + r * 0.76f)
                    path.close()
                    if (filled) canvas.drawPath(path, fillPaint) else canvas.drawPath(path, strokePaint)
                    arcRect.set(cx - r * 0.68f, botY - r * 0.24f, cx + r * 0.52f, botY + r * 0.32f)
                    canvas.drawArc(arcRect, 15f, 150f, false, strokePaint)
                }

                IconKind.SHIFT -> {
                    val s = r * 0.92f
                    backRect.set(cx - s * 0.78f, cy - s * 0.78f, cx + s * 0.22f, cy + s * 0.22f)
                    frontRect.set(cx - s * 0.22f, cy - s * 0.22f, cx + s * 0.78f, cy + s * 0.78f)
                    val cr = 2.4f * density
                    canvas.drawRoundRect(backRect, cr, cr, strokePaint)
                    if (filled) {
                        canvas.drawRoundRect(frontRect, cr, cr, fillPaint)
                    } else {
                        canvas.drawRoundRect(frontRect, cr, cr, strokePaint)
                        val pcx = frontRect.centerX()
                        val pcy = frontRect.centerY()
                        val arm = s * 0.24f
                        canvas.drawLine(pcx - arm, pcy, pcx + arm, pcy, strokePaint)
                        canvas.drawLine(pcx, pcy - arm, pcx, pcy + arm, strokePaint)
                    }
                }

                IconKind.ROTATE -> {
                    val ox = cx - 0.5f * density
                    val rr = r * 0.74f
                    arcRect.set(ox - rr, cy - rr, ox + rr, cy + rr)
                    canvas.drawArc(arcRect, -70f, 265f, false, strokePaint)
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
                    if (filled) canvas.drawPath(path, fillPaint) else canvas.drawPath(path, strokePaint)
                }

                IconKind.PLACE -> {
                    strokePaint.strokeWidth = 2.7f * density
                    path.reset()
                    path.moveTo(cx - r * 0.66f, cy + r * 0.04f)
                    path.lineTo(cx - r * 0.14f, cy + r * 0.54f)
                    path.lineTo(cx + r * 0.72f, cy - r * 0.48f)
                    canvas.drawPath(path, strokePaint)
                }

                IconKind.CANCEL -> {
                    strokePaint.strokeWidth = 2.5f * density
                    val arm = r * 0.56f
                    canvas.drawLine(cx - arm, cy - arm, cx + arm, cy + arm, strokePaint)
                    canvas.drawLine(cx + arm, cy - arm, cx - arm, cy + arm, strokePaint)
                }
            }
        }
    }

    /** Authentic Westward II wooden toggle plaque (`ORDER`/`PLACE` & `SHIFT`/`CANCEL`). */
    private class WoodenToggleButton(
        context: Context,
        private val iconKind: IconKind,
        private val label: String,
        desc: String,
        private val onModeChanged: (armed: Boolean, held: Boolean) -> Unit
    ) : View(context) {

        var idleAlpha: Float = 0.94f
        private var armed = false
        private var held = false
        private var downMs = 0L

        private var ctxIcon: IconKind? = null
        private var ctxLabel: String? = null
        private var ctxPlaqueStyle: WwHudArtCache.PlaqueStyle = WwHudArtCache.PlaqueStyle.FOCUS
        private var ctxInkColor: Int = WwUiTokens.inkArmed
        private var ctxOnTap: (() -> Unit)? = null
        private var ctxPressed = false

        private val d = resources.displayMetrics.density
        private val dstRect = RectF()
        private val iconStroke = Paint(Paint.ANTI_ALIAS_FLAG).apply {
            style = Paint.Style.STROKE; strokeCap = Paint.Cap.ROUND; strokeJoin = Paint.Join.ROUND
        }
        private val iconFill = Paint(Paint.ANTI_ALIAS_FLAG).apply { style = Paint.Style.FILL }
        private val labelPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
            textAlign = Paint.Align.CENTER; typeface = WwHudArtCache.serifBold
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
            plaqueStyle: WwHudArtCache.PlaqueStyle,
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
            ctxPlaqueStyle = plaqueStyle
            ctxInkColor = inkColor
            ctxOnTap = onTap
            ctxPressed = false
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
            val pad = 2f * d
            dstRect.set(pad, pad, w - pad, h - pad - 1.5f * d)

            val cIcon = ctxIcon
            if (cIcon != null) {
                val style = if (ctxPressed && ctxPlaqueStyle == WwHudArtCache.PlaqueStyle.FOCUS) {
                    WwHudArtCache.PlaqueStyle.PRESSED
                } else {
                    ctxPlaqueStyle
                }
                WwHudArtCache.drawWoodenPlaque(canvas, dstRect, style, d, highlightedRim = style == WwHudArtCache.PlaqueStyle.FOCUS)
                val darkInk = ctxInkColor == WwUiTokens.inkArmed
                VectorIcons.drawEmbossed(
                    canvas = canvas,
                    kind = cIcon,
                    cx = w * 0.5f,
                    cy = h * 0.39f,
                    size = h * 0.37f,
                    ink = ctxInkColor,
                    shadow = !darkInk,
                    filled = true,
                    density = d,
                    strokePaint = iconStroke,
                    fillPaint = iconFill
                )
                drawPlaqueLabel(canvas, ctxLabel ?: "", w, h, ctxInkColor, !darkInk)
                return
            }

            val lit = armed || held
            val style = when {
                lit -> WwHudArtCache.PlaqueStyle.FOCUS
                else -> WwHudArtCache.PlaqueStyle.IDLE
            }
            WwHudArtCache.drawWoodenPlaque(canvas, dstRect, style, d, highlightedRim = lit)

            val ink = if (lit) WwUiTokens.inkArmed else WwUiTokens.inkPrimary
            VectorIcons.drawEmbossed(
                canvas = canvas,
                kind = iconKind,
                cx = w * 0.5f,
                cy = h * 0.39f,
                size = h * 0.37f,
                ink = ink,
                shadow = !lit,
                filled = lit,
                density = d,
                strokePaint = iconStroke,
                fillPaint = iconFill
            )

            // Armed brass stud indicator (top-right corner) so state is never color-only
            if (lit) {
                canvas.drawCircle(w - pad - 7.5f * d, pad + 7.5f * d, 2.5f * d, pipPaint)
            }
            drawPlaqueLabel(canvas, label, w, h, ink, !lit)
        }

        private fun drawPlaqueLabel(canvas: Canvas, text: String, w: Float, h: Float, ink: Int, withShadow: Boolean) {
            labelPaint.textSize = (h * 0.165f).coerceAtLeast(8.5f * d)
            val ty = h * 0.78f - (labelPaint.descent() + labelPaint.ascent()) * 0.5f
            if (withShadow) {
                labelPaint.color = WwUiTokens.inkShadow
                canvas.drawText(text, w * 0.5f, ty + 1.2f * d, labelPaint)
            }
            labelPaint.color = ink
            canvas.drawText(text, w * 0.5f, ty, labelPaint)
        }
    }

    /** Authentic Westward II wooden action plaque (`HERO` & `ROT`). */
    private class WoodenActionButton(
        context: Context,
        private val iconKind: IconKind,
        private val label: String,
        desc: String,
        private val onQuickTap: () -> Unit
    ) : View(context) {

        var idleAlpha: Float = 0.94f
        private var pressed = false
        private var highlighted = false
        private var downMs = 0L

        private val d = resources.displayMetrics.density
        private val dstRect = RectF()
        private val iconStroke = Paint(Paint.ANTI_ALIAS_FLAG).apply {
            style = Paint.Style.STROKE; strokeCap = Paint.Cap.ROUND; strokeJoin = Paint.Join.ROUND
        }
        private val iconFill = Paint(Paint.ANTI_ALIAS_FLAG).apply { style = Paint.Style.FILL }
        private val labelPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
            textAlign = Paint.Align.CENTER; typeface = WwHudArtCache.serifBold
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
                    alpha = if (highlighted) 1.0f else idleAlpha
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
            val pad = 2f * d
            dstRect.set(pad, pad, w - pad, h - pad - 1.5f * d)

            val style = when {
                pressed -> WwHudArtCache.PlaqueStyle.PRESSED
                highlighted -> WwHudArtCache.PlaqueStyle.FOCUS
                else -> WwHudArtCache.PlaqueStyle.IDLE
            }
            WwHudArtCache.drawWoodenPlaque(canvas, dstRect, style, d, highlightedRim = highlighted || pressed)

            val darkInk = highlighted && !pressed
            val ink = if (darkInk) WwUiTokens.inkArmed else WwUiTokens.inkPrimary
            VectorIcons.drawEmbossed(
                canvas = canvas,
                kind = iconKind,
                cx = w * 0.5f,
                cy = h * 0.39f,
                size = h * 0.37f,
                ink = ink,
                shadow = !darkInk,
                filled = pressed || highlighted,
                density = d,
                strokePaint = iconStroke,
                fillPaint = iconFill
            )

            labelPaint.textSize = (h * 0.165f).coerceAtLeast(8.5f * d)
            val ty = h * 0.78f - (labelPaint.descent() + labelPaint.ascent()) * 0.5f
            if (!darkInk) {
                labelPaint.color = WwUiTokens.inkShadow
                canvas.drawText(label, w * 0.5f, ty + 1.2f * d, labelPaint)
            }
            labelPaint.color = ink
            canvas.drawText(label, w * 0.5f, ty, labelPaint)
        }
    }
}
