package com.nexusmp.client.ui

import androidx.compose.foundation.Canvas
import androidx.compose.foundation.gestures.detectDragGestures
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.size
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.geometry.Size
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.drawscope.Stroke
import androidx.compose.ui.input.pointer.pointerInput
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.Dp
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import kotlin.math.atan2
import kotlin.math.cos
import kotlin.math.hypot
import kotlin.math.sin

/**
 * Pure Kotlin radial sector hit-testing helper (0 deg = 12 o'clock, clockwise).
 * Returns -1 when inside the center deadzone or when sliceCount == 0.
 */
fun computeRadialHighlightIndex(
    dxNorm: Float,
    dyNorm: Float,
    deadzoneRatio: Float,
    sliceCount: Int
): Int {
    if (sliceCount <= 0) return -1
    val dist = hypot(dxNorm.toDouble(), dyNorm.toDouble()).toFloat()
    if (dist < deadzoneRatio) return -1
    var deg = Math.toDegrees(atan2(dxNorm.toDouble(), -dyNorm.toDouble())).toFloat()
    if (deg < 0f) deg += 360f
    val sectorSize = 360f / sliceCount.toFloat()
    return ((deg / sectorSize).toInt()).coerceIn(0, sliceCount - 1)
}

data class RadialSliceUiModel(
    val id: String,
    val label: String,
    val accentHex: String,
    val enabled: Boolean,
    val isSubmenu: Boolean,
    val startDeg: Float,
    val endDeg: Float
)

/**
 * Pure Kotlin CSS hex color parser supporting #RRGGBB and #RRGGBBAA (matching ServerProfile schema).
 * Safe to unit test directly on JVM without Android framework mocks.
 */
fun parseHexColor(hex: String, fallback: Color = Color(0xFF00E5FF)): Color {
    val clean = hex.trim()
    if (!clean.startsWith("#")) return fallback
    val digits = clean.substring(1)
    return try {
        when (digits.length) {
            6 -> {
                val rgb = digits.toLong(16)
                Color(
                    red = ((rgb shr 16) and 0xFF).toInt(),
                    green = ((rgb shr 8) and 0xFF).toInt(),
                    blue = (rgb and 0xFF).toInt(),
                    alpha = 0xFF
                )
            }
            8 -> {
                val rgba = digits.toLong(16)
                Color(
                    red = ((rgba shr 24) and 0xFF).toInt(),
                    green = ((rgba shr 16) and 0xFF).toInt(),
                    blue = ((rgba shr 8) and 0xFF).toInt(),
                    alpha = (rgba and 0xFF).toInt()
                )
            }
            else -> fallback
        }
    } catch (_: NumberFormatException) {
        fallback
    }
}

/**
 * Generic Touch-Driven Radial Wheel Overlay rendered in Jetpack Compose,
 * completely parameterized by the C++ RadialMenuEngine and active ServerProfile theme.
 */
@Composable
fun RadialMenuOverlay(
    title: String,
    slices: List<RadialSliceUiModel>,
    highlightedIndex: Int,
    deadzoneRatio: Float,
    surfaceHex: String,
    primaryHex: String,
    diameter: Dp = 280.dp,
    onTouchVectorChanged: (dxNorm: Float, dyNorm: Float) -> Unit,
    onTouchReleased: () -> Unit
) {
    val surfaceColor = parseHexColor(surfaceHex, Color(0xCC101524))
    val primaryColor = parseHexColor(primaryHex, Color(0xFF00E5FF))

    Box(
        contentAlignment = Alignment.Center,
        modifier = Modifier
            .size(diameter)
            .pointerInput(slices) {
                var accumOffset = Offset.Zero
                detectDragGestures(
                    onDragStart = { startPos ->
                        val center = Offset(size.width / 2f, size.height / 2f)
                        accumOffset = startPos - center
                        val radiusPx = (size.width.coerceAtMost(size.height)) / 2f
                        onTouchVectorChanged(accumOffset.x / radiusPx, accumOffset.y / radiusPx)
                    },
                    onDrag = { change, dragAmount ->
                        change.consume()
                        accumOffset += dragAmount
                        val radiusPx = (size.width.coerceAtMost(size.height)) / 2f
                        onTouchVectorChanged(accumOffset.x / radiusPx, accumOffset.y / radiusPx)
                    },
                    onDragEnd = { onTouchReleased() },
                    onDragCancel = { onTouchReleased() }
                )
            }
    ) {
        Canvas(modifier = Modifier.fillMaxSize()) {
            val outerRadius = size.minDimension / 2f
            val innerRadius = outerRadius * deadzoneRatio

            // Draw radial sectors (0 deg in engine = 12 o'clock = -90 deg in Canvas arc space)
            slices.forEachIndexed { index, slice ->
                val sweep = (slice.endDeg - slice.startDeg) - 2f
                val canvasStart = slice.startDeg - 90f + 1f
                val isSelected = (index == highlightedIndex)
                val accent = parseHexColor(slice.accentHex, primaryColor)

                val fillColor = when {
                    !slice.enabled -> Color(0x66222834)
                    isSelected -> accent.copy(alpha = 0.85f)
                    else -> surfaceColor
                }

                drawArc(
                    color = fillColor,
                    startAngle = canvasStart,
                    sweepAngle = sweep,
                    useCenter = true,
                    topLeft = Offset.Zero,
                    size = Size(size.width, size.height)
                )

                drawArc(
                    color = if (isSelected) Color.White else accent.copy(alpha = 0.55f),
                    startAngle = canvasStart,
                    sweepAngle = sweep,
                    useCenter = false,
                    topLeft = Offset.Zero,
                    size = Size(size.width, size.height),
                    style = Stroke(width = if (isSelected) 6f else 2.5f)
                )

                // Submenu outer indicator dot
                if (slice.isSubmenu) {
                    val midRad = Math.toRadians(((slice.startDeg + slice.endDeg) / 2.0) - 90.0)
                    val dotDist = outerRadius * 0.86f
                    val dotPos = Offset(
                        x = center.x + (cos(midRad) * dotDist).toFloat(),
                        y = center.y + (sin(midRad) * dotDist).toFloat()
                    )
                    drawCircle(color = Color.White, radius = 6f, center = dotPos)
                }
            }

            // Center cancel / back deadzone disc
            drawCircle(color = Color(0xEE0B0F19), radius = innerRadius)
            drawCircle(
                color = primaryColor,
                radius = innerRadius,
                style = Stroke(width = 3f)
            )
        }

        val centerLabel = if (highlightedIndex in slices.indices) {
            slices[highlightedIndex].label
        } else {
            title
        }
        Text(
            text = centerLabel,
            color = Color.White,
            fontSize = 13.sp,
            fontWeight = FontWeight.Bold
        )
    }
}
