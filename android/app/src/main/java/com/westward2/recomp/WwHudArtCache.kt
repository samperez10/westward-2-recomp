package com.westward2.recomp

import android.content.Context
import android.graphics.Bitmap
import android.graphics.BitmapFactory
import android.graphics.BitmapShader
import android.graphics.Canvas
import android.graphics.Color
import android.graphics.ColorMatrixColorFilter
import android.graphics.Matrix
import android.graphics.Paint
import android.graphics.Path
import android.graphics.Rect
import android.graphics.RectF
import android.graphics.Shader
import android.graphics.Typeface
import android.graphics.drawable.Drawable

/**
 * Loads and caches Westward II's authentic hand-painted wooden & riveted HUD textures
 * extracted from assets.ww2 into assets/ww2/ui_skin/ at APK packaging time, with warm
 * procedural wood fallbacks so Android overlays always match the in-game HUD art.
 */
internal object WwHudArtCache {

    @Volatile
    private var initialized = false

    var btnIdle: Bitmap? = null
        private set
    var btnDown: Bitmap? = null
        private set
    var btnFocus: Bitmap? = null
        private set
    var woodPanel: Bitmap? = null
        private set

    val serifBold: Typeface = Typeface.create(Typeface.SERIF, Typeface.BOLD)

    private val bmpPaint = Paint(Paint.ANTI_ALIAS_FLAG or Paint.FILTER_BITMAP_FLAG)
    private val crimsonPaint = Paint(Paint.ANTI_ALIAS_FLAG or Paint.FILTER_BITMAP_FLAG).apply {
        // Warm frontier crimson wood tint for CANCEL action while keeping authentic wood grain
        colorFilter = ColorMatrixColorFilter(
            floatArrayOf(
                1.05f, 0f,    0f,    0f,  18f,
                0f,    0.34f, 0f,    0f, -12f,
                0f,    0f,    0.28f, 0f, -14f,
                0f,    0f,    0f,    1f,   0f
            )
        )
    }
    private val shadowPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
        color = Color.parseColor("#88090401")
        style = Paint.Style.FILL
    }
    private val fallbackIdlePaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
        color = Color.parseColor("#FF8C5324")
        style = Paint.Style.FILL
    }
    private val fallbackDownPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
        color = Color.parseColor("#FFB85D16")
        style = Paint.Style.FILL
    }
    private val fallbackFocusPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
        color = Color.parseColor("#FFE8B95B")
        style = Paint.Style.FILL
    }
    private val fallbackCrimsonPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
        color = Color.parseColor("#FF8B251B")
        style = Paint.Style.FILL
    }
    private val darkOutlinePaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
        color = Color.parseColor("#FF2A1407")
        style = Paint.Style.STROKE
    }
    private val brassRimPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
        color = Color.parseColor("#FFE4B864")
        style = Paint.Style.STROKE
    }
    private val activeRimPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
        color = Color.parseColor("#FFFFF0AE")
        style = Paint.Style.STROKE
    }
    private val rivetDarkPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
        color = Color.parseColor("#FF23150B")
        style = Paint.Style.FILL
    }
    private val rivetMetalPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
        color = Color.parseColor("#FF8A7A68")
        style = Paint.Style.FILL
    }
    private val rivetSpecPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
        color = Color.parseColor("#FFE8DEC8")
        style = Paint.Style.FILL
    }

    private val srcRect = Rect()
    private val tmpShadow = RectF()
    private val tmpClipPath = Path()

    enum class PlaqueStyle { IDLE, PRESSED, FOCUS, CRIMSON }

    fun init(context: Context) {
        if (initialized) return
        synchronized(this) {
            if (initialized) return
            val am = context.assets
            btnIdle = decodeAsset(am, "ww2/ui_skin/buildingbutton.png")
            btnDown = decodeAsset(am, "ww2/ui_skin/buildingbtndown.png")
            btnFocus = decodeAsset(am, "ww2/ui_skin/buildbtnfocus.png")
            woodPanel = decodeAsset(am, "ww2/ui_skin/buildpanel.jpg")
            initialized = true
        }
    }

    private fun decodeAsset(am: android.content.res.AssetManager, path: String): Bitmap? {
        return try {
            am.open(path).use { stream ->
                BitmapFactory.decodeStream(stream)
            }
        } catch (_: Exception) {
            null
        }
    }

    fun makeWoodShader(scale: Float = 1f): BitmapShader? {
        val bmp = woodPanel ?: return null
        return BitmapShader(bmp, Shader.TileMode.MIRROR, Shader.TileMode.MIRROR).apply {
            if (scale != 1f) {
                val m = Matrix()
                m.setScale(scale, scale)
                setLocalMatrix(m)
            }
        }
    }

    /**
     * Draw an authentic Westward II chamfered wooden HUD plaque using the real
     * buildingbutton / buildingbtndown / buildbtnfocus art with soft drop shadow.
     */
    fun drawWoodenPlaque(
        canvas: Canvas,
        dst: RectF,
        style: PlaqueStyle,
        density: Float,
        highlightedRim: Boolean = false
    ) {
        val r = (7f * density).coerceAtMost(dst.width() * 0.22f)
        tmpShadow.set(dst.left + 1f * density, dst.top + 2.5f * density, dst.right + 1f * density, dst.bottom + 2.5f * density)
        canvas.drawRoundRect(tmpShadow, r, r, shadowPaint)

        val bmp = when (style) {
            PlaqueStyle.IDLE -> btnIdle
            PlaqueStyle.PRESSED -> btnDown ?: btnIdle
            PlaqueStyle.FOCUS -> btnFocus ?: btnIdle
            PlaqueStyle.CRIMSON -> btnDown ?: btnIdle
        }

        if (bmp != null) {
            srcRect.set(0, 0, bmp.width, bmp.height)
            val paint = if (style == PlaqueStyle.CRIMSON) crimsonPaint else bmpPaint
            canvas.save()
            tmpClipPath.reset()
            tmpClipPath.addRoundRect(dst, r, r, Path.Direction.CW)
            canvas.clipPath(tmpClipPath)
            canvas.drawBitmap(bmp, srcRect, dst, paint)
            canvas.restore()
        } else {
            val fill = when (style) {
                PlaqueStyle.IDLE -> fallbackIdlePaint
                PlaqueStyle.PRESSED -> fallbackDownPaint
                PlaqueStyle.FOCUS -> fallbackFocusPaint
                PlaqueStyle.CRIMSON -> fallbackCrimsonPaint
            }
            canvas.drawRoundRect(dst, r, r, fill)
        }

        // Crisp dark carved frame + warm gold highlight rim when armed/active
        darkOutlinePaint.strokeWidth = 1.6f * density
        canvas.drawRoundRect(dst, r, r, darkOutlinePaint)
        if (highlightedRim || style == PlaqueStyle.FOCUS) {
            activeRimPaint.strokeWidth = 1.8f * density
            tmpShadow.set(
                dst.left + 1.5f * density,
                dst.top + 1.5f * density,
                dst.right - 1.5f * density,
                dst.bottom - 1.5f * density
            )
            canvas.drawRoundRect(tmpShadow, (r - 1.5f * density).coerceAtLeast(2f), (r - 1.5f * density).coerceAtLeast(2f), activeRimPaint)
        }
    }

    /** Draw a hammered iron nail rivet matching Westward II's Minimap & Portrait wooden frames. */
    fun drawIronRivet(canvas: Canvas, cx: Float, cy: Float, radius: Float) {
        canvas.drawCircle(cx, cy + radius * 0.22f, radius * 1.15f, rivetDarkPaint)
        canvas.drawCircle(cx, cy, radius, rivetMetalPaint)
        canvas.drawCircle(cx - radius * 0.28f, cy - radius * 0.28f, radius * 0.36f, rivetSpecPaint)
    }

    /**
     * Drawable backed by Westward II's weathered wood-plank texture (`buildpanel.jpg`)
     * with dark walnut trim, inner brass bevel, and 4 hammered iron corner rivets.
     */
    class WoodPanelDrawable(
        private val density: Float,
        private val cornerRadiusDp: Float = 12f,
        private val topCornersOnly: Boolean = false,
        private val leftCornersOnly: Boolean = false,
        private val showRivets: Boolean = true,
        private val darkenAlpha: Int = 78
    ) : Drawable() {

        private val rect = RectF()
        private val innerRect = RectF()
        private val path = Path()
        private val woodPaint = Paint(Paint.ANTI_ALIAS_FLAG)
        private val tintPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
            color = Color.argb(darkenAlpha, 24, 11, 4)
            style = Paint.Style.FILL
        }
        private val borderPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
            color = Color.parseColor("#FF2A1407")
            style = Paint.Style.STROKE
            strokeWidth = 2.2f * density
        }
        private val innerRimPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
            color = Color.parseColor("#CCA8763C")
            style = Paint.Style.STROKE
            strokeWidth = 1.2f * density
        }

        init {
            val shader = makeWoodShader(0.55f * density.coerceAtLeast(1f))
            if (shader != null) {
                woodPaint.shader = shader
            } else {
                woodPaint.color = Color.parseColor("#FF4A2B14")
            }
        }

        override fun draw(canvas: Canvas) {
            val b = bounds
            if (b.width() <= 2 || b.height() <= 2) return
            val inset = 1.2f * density
            rect.set(b.left + inset, b.top + inset, b.right - inset, b.bottom - inset)
            val r = cornerRadiusDp * density
            val radii = when {
                topCornersOnly -> floatArrayOf(r, r, r, r, 0f, 0f, 0f, 0f)
                leftCornersOnly -> floatArrayOf(r, r, 0f, 0f, 0f, 0f, r, r)
                else -> floatArrayOf(r, r, r, r, r, r, r, r)
            }
            path.reset()
            path.addRoundRect(rect, radii, Path.Direction.CW)
            canvas.drawPath(path, woodPaint)
            canvas.drawPath(path, tintPaint)

            innerRect.set(
                rect.left + 2.2f * density,
                rect.top + 2.2f * density,
                rect.right - 2.2f * density,
                rect.bottom - 2.2f * density
            )
            path.reset()
            val ir = (r - 2f * density).coerceAtLeast(2f)
            val iradii = when {
                topCornersOnly -> floatArrayOf(ir, ir, ir, ir, 0f, 0f, 0f, 0f)
                leftCornersOnly -> floatArrayOf(ir, ir, 0f, 0f, 0f, 0f, ir, ir)
                else -> floatArrayOf(ir, ir, ir, ir, ir, ir, ir, ir)
            }
            path.addRoundRect(innerRect, iradii, Path.Direction.CW)
            canvas.drawPath(path, innerRimPaint)

            path.reset()
            path.addRoundRect(rect, radii, Path.Direction.CW)
            canvas.drawPath(path, borderPaint)

            if (showRivets && rect.width() > 34f * density && rect.height() > 34f * density) {
                val m = 8.5f * density
                val rr = 2.4f * density
                drawIronRivet(canvas, rect.left + m, rect.top + m, rr)
                drawIronRivet(canvas, rect.right - m, rect.top + m, rr)
                if (!topCornersOnly) {
                    drawIronRivet(canvas, rect.left + m, rect.bottom - m, rr)
                    drawIronRivet(canvas, rect.right - m, rect.bottom - m, rr)
                }
            }
        }

        override fun setAlpha(alpha: Int) {
            woodPaint.alpha = alpha
            invalidateSelf()
        }

        override fun setColorFilter(colorFilter: android.graphics.ColorFilter?) {
            woodPaint.colorFilter = colorFilter
            invalidateSelf()
        }

        @Deprecated("Deprecated in Java")
        override fun getOpacity(): Int = android.graphics.PixelFormat.TRANSLUCENT
    }

    /**
     * Drawable for Quick Menu / Floating IME wooden plaque buttons that switches between
     * Westward II's real `buildingbutton.png`, `buildingbtndown.png`, and `buildbtnfocus.png`.
     */
    class WoodenButtonDrawable(
        private val density: Float,
        private val baseStyle: PlaqueStyle = PlaqueStyle.IDLE
    ) : Drawable() {

        private val rect = RectF()
        private var isPressedState = false

        override fun isStateful(): Boolean = true

        override fun onStateChange(state: IntArray): Boolean {
            val nowPressed = state.contains(android.R.attr.state_pressed)
            if (nowPressed != isPressedState) {
                isPressedState = nowPressed
                invalidateSelf()
                return true
            }
            return false
        }

        override fun draw(canvas: Canvas) {
            val b = bounds
            if (b.width() <= 4 || b.height() <= 4) return
            rect.set(
                b.left + 1f * density,
                b.top + 1f * density,
                b.right - 1f * density,
                b.bottom - 2.5f * density
            )
            val style = if (isPressedState && baseStyle == PlaqueStyle.IDLE) PlaqueStyle.PRESSED else baseStyle
            drawWoodenPlaque(canvas, rect, style, density, highlightedRim = baseStyle == PlaqueStyle.FOCUS)
        }

        override fun setAlpha(alpha: Int) { invalidateSelf() }
        override fun setColorFilter(colorFilter: android.graphics.ColorFilter?) { invalidateSelf() }

        @Deprecated("Deprecated in Java")
        override fun getOpacity(): Int = android.graphics.PixelFormat.TRANSLUCENT
    }
}
