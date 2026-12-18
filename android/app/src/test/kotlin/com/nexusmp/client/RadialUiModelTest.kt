package com.nexusmp.client

import androidx.compose.ui.graphics.Color
import com.nexusmp.client.ui.RadialSliceUiModel
import com.nexusmp.client.ui.parseHexColor
import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.junit.Test

class RadialUiModelTest {

    @Test
    fun parseHexColor_supportsRgbAndRgbaTokens() {
        val cyan = parseHexColor("#00E5FF")
        assertEquals(0f, cyan.red, 0.01f)
        assertEquals(0xE5 / 255f, cyan.green, 0.01f)
        assertEquals(1f, cyan.blue, 0.01f)
        assertEquals(1f, cyan.alpha, 0.01f)

        val translucentSurface = parseHexColor("#101524CC")
        assertEquals(0x10 / 255f, translucentSurface.red, 0.01f)
        assertEquals(0x15 / 255f, translucentSurface.green, 0.01f)
        assertEquals(0x24 / 255f, translucentSurface.blue, 0.01f)
        assertEquals(0xCC / 255f, translucentSurface.alpha, 0.01f)
    }

    @Test
    fun parseHexColor_usesFallbackOnMalformedInput() {
        val fallback = Color(0xFFFF2A85)
        assertEquals(fallback, parseHexColor("not-a-color", fallback))
        assertEquals(fallback, parseHexColor("#123", fallback))
    }

    @Test
    fun radialSliceUiModel_preservesSectorBounds() {
        val slice = RadialSliceUiModel(
            id = "v_lock",
            label = "Clés",
            accentHex = "#00E5FF",
            enabled = true,
            isSubmenu = false,
            startDeg = 0f,
            endDeg = 90f
        )
        assertTrue(slice.endDeg > slice.startDeg)
        assertEquals("Clés", slice.label)
    }
}
