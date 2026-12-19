package com.nexusmp.client.ui

import androidx.compose.foundation.Canvas
import androidx.compose.foundation.gestures.detectDragGestures
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.size
import androidx.compose.runtime.*
import androidx.compose.ui.Modifier
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.drawscope.Stroke
import androidx.compose.ui.input.pointer.pointerInput
import androidx.compose.ui.unit.Dp
import androidx.compose.ui.unit.dp
import kotlin.math.cos
import kotlin.math.hypot
import kotlin.math.sin

data class RadarBlip(
    val type: String,
    val x: Float,
    val y: Float
)

/**
 * Analog floating-thumb Virtual Joystick for smooth 360-degree walking & vehicle steering.
 */
@Composable
fun VirtualJoystick(
    accentColor: Color,
    sizeDp: Dp = 148.dp,
    onVectorChanged: (x: Float, y: Float) -> Unit
) {
    var knobNorm by remember { mutableStateOf(Offset.Zero) }

    Box(
        modifier = Modifier
            .size(sizeDp)
            .pointerInput(Unit) {
                var accum = Offset.Zero
                detectDragGestures(
                    onDragStart = { pos ->
                        val c = Offset(size.width / 2f, size.height / 2f)
                        accum = pos - c
                        val maxR = (size.width.coerceAtMost(size.height) / 2f) * 0.78f
                        val dist = hypot(accum.x, accum.y).coerceAtLeast(1e-4f)
                        val clamped = if (dist > maxR) accum * (maxR / dist) else accum
                        knobNorm = Offset(clamped.x / maxR, clamped.y / maxR)
                        // Screen up (-Y) maps to forward (+Y in engine)
                        onVectorChanged(knobNorm.x, -knobNorm.y)
                    },
                    onDrag = { change, dragAmount ->
                        change.consume()
                        accum += dragAmount
                        val maxR = (size.width.coerceAtMost(size.height) / 2f) * 0.78f
                        val dist = hypot(accum.x, accum.y).coerceAtLeast(1e-4f)
                        val clamped = if (dist > maxR) accum * (maxR / dist) else accum
                        knobNorm = Offset(clamped.x / maxR, clamped.y / maxR)
                        onVectorChanged(knobNorm.x, -knobNorm.y)
                    },
                    onDragEnd = {
                        knobNorm = Offset.Zero
                        onVectorChanged(0f, 0f)
                    },
                    onDragCancel = {
                        knobNorm = Offset.Zero
                        onVectorChanged(0f, 0f)
                    }
                )
            }
    ) {
        Canvas(modifier = Modifier.fillMaxSize()) {
            val outerR = size.minDimension / 2f - 4f
            val maxKnobTravel = outerR * 0.68f
            val knobPos = Offset(
                center.x + knobNorm.x * maxKnobTravel,
                center.y + knobNorm.y * maxKnobTravel
            )

            drawCircle(color = Color(0x550B101C), radius = outerR)
            drawCircle(color = accentColor.copy(alpha = 0.60f), radius = outerR, style = Stroke(width = 3f))
            drawCircle(color = accentColor.copy(alpha = 0.25f), radius = outerR * 0.32f, style = Stroke(width = 2f))
            drawCircle(color = accentColor.copy(alpha = 0.85f), radius = outerR * 0.34f, center = knobPos)
            drawCircle(color = Color.White, radius = outerR * 0.34f, center = knobPos, style = Stroke(width = 2.5f))
        }
    }
}

/**
 * Full-height right-side touch area allowing silky 3rd-person orbital camera control.
 */
@Composable
fun CameraDragSurface(
    modifier: Modifier = Modifier,
    onDeltaDrag: (dx: Float, dy: Float) -> Unit
) {
    Box(
        modifier = modifier.pointerInput(Unit) {
            detectDragGestures { change, dragAmount ->
                change.consume()
                onDeltaDrag(dragAmount.x, dragAmount.y)
            }
        }
    )
}

/**
 * Live 2D MTA-Style Radar Minimap oriented by camera yaw (automatically hidden if ServerProfile disables minimap).
 */
@Composable
fun MiniRadar2D(
    playerX: Float,
    playerY: Float,
    cameraYawRad: Float,
    blips: List<RadarBlip>,
    primaryColor: Color,
    secondaryColor: Color,
    surfaceColor: Color,
    modifier: Modifier = Modifier
) {
    Canvas(modifier = modifier) {
        drawRect(color = surfaceColor)
        val radius = size.minDimension / 2f
        val rangeMeters = 32f
        val cosY = cos(cameraYawRad)
        val sinY = sin(cameraYawRad)

        // Subtle radar grid rings
        drawCircle(color = primaryColor.copy(alpha = 0.20f), radius = radius * 0.45f, style = Stroke(width = 1.5f))
        drawCircle(color = primaryColor.copy(alpha = 0.35f), radius = radius * 0.92f, style = Stroke(width = 2f))

        for (b in blips) {
            val dx = b.x - playerX
            val dy = b.y - playerY
            // Rotate relative to camera heading
            val rx = dx * cosY - dy * sinY
            val ry = dx * sinY + dy * cosY
            val px = (center.x + (rx / rangeMeters) * (size.width * 0.46f)).coerceIn(8f, size.width - 8f)
            val py = (center.y - (ry / rangeMeters) * (size.height * 0.46f)).coerceIn(8f, size.height - 8f)

            val blipColor = when (b.type) {
                "vehicle" -> primaryColor
                "building" -> secondaryColor
                "marker" -> Color(0xFFFFC400)
                "player" -> Color(0xFF00E676)
                else -> Color.LightGray
            }
            val r = if (b.type == "building") 5.5f else 4.2f
            drawCircle(color = blipColor, radius = r, center = Offset(px, py))
        }

        // Player center chevron dot
        drawCircle(color = Color.White, radius = 5.5f, center = center)
        drawLine(
            color = primaryColor,
            start = center,
            end = Offset(center.x, center.y - 12f),
            strokeWidth = 3f
        )
    }
}
