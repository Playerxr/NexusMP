package com.nexusmp.client

import android.os.Bundle
import androidx.activity.ComponentActivity
import androidx.activity.compose.setContent
import androidx.compose.foundation.background
import androidx.compose.foundation.layout.*
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material3.Button
import androidx.compose.material3.ButtonDefaults
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Text
import androidx.compose.runtime.*
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import com.nexusmp.client.bridge.NexusNativeBridge
import com.nexusmp.client.ui.RadialMenuOverlay
import com.nexusmp.client.ui.RadialSliceUiModel
import com.nexusmp.client.ui.parseHexColor
import kotlinx.coroutines.delay
import org.json.JSONObject

/**
 * Android Client Host Activity layering the Profile-Driven HUD, Contextual Prompt,
 * and Radial Menu Touch Engine above the Native 3D Vulkan / OpenGL ES 3.2 Viewport.
 */
class MainActivity : ComponentActivity() {

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        val sandboxResourcesDir = "${filesDir.absolutePath}/resources"
        NexusNativeBridge.nativeInit(sandboxResourcesDir)

        setContent {
            MaterialTheme {
                NexusGameScreen()
            }
        }
    }

    override fun onDestroy() {
        NexusNativeBridge.nativeDisconnect()
        super.onDestroy()
    }
}

@Composable
fun NexusGameScreen() {
    var snapshotJson by remember { mutableStateOf("{\"connected\":false}") }

    // 60 Hz synchronization loop with C++20 Core Engine
    LaunchedEffect(Unit) {
        while (true) {
            NexusNativeBridge.nativeTick(1f / 60f, 0f, 0f, 0f)
            snapshotJson = NexusNativeBridge.nativeGetUiSnapshotJson()
            delay(16L)
        }
    }

    val root = remember(snapshotJson) { JSONObject(snapshotJson) }
    val connected = root.optBoolean("connected", false)
    val serverName = root.optString("server_name", "NEXUS-MP Hub")
    val themeObj = root.optJSONObject("theme")
    val primaryHex = themeObj?.optString("primary", "#00E5FF") ?: "#00E5FF"
    val surfaceHex = themeObj?.optString("surface", "#101524CC") ?: "#101524CC"
    val cornerDp = (themeObj?.optDouble("corner_radius_dp", 14.0) ?: 14.0).dp

    val hudObj = root.optJSONObject("hud")
    val showMinimap = hudObj?.optBoolean("minimap", true) ?: true
    val showEconomy = hudObj?.optBoolean("economy", true) ?: true

    val contextTarget = root.optJSONObject("context_target")
    val radialObj = root.optJSONObject("radial")
    val radialOpen = radialObj?.optBoolean("open", false) ?: false

    Box(
        modifier = Modifier
            .fillMaxSize()
            .background(Color(0xFF0A0E17))
            .padding(16.dp)
    ) {
        // Top-Left Dynamic HUD (Minimap & Status Bars controlled by ServerProfile)
        Column(modifier = Modifier.align(Alignment.TopStart)) {
            Text(
                text = serverName,
                color = parseHexColor(primaryHex),
                fontSize = 18.sp,
                fontWeight = FontWeight.ExtraBold
            )
            if (connected && showMinimap) {
                Box(
                    modifier = Modifier
                        .padding(top = 8.dp)
                        .size(width = 140.dp, height = 96.dp)
                        .background(parseHexColor(surfaceHex), RoundedCornerShape(cornerDp))
                        .padding(8.dp)
                ) {
                    Text("Radar GPS 3D", color = Color.White, fontSize = 11.sp)
                }
            }
        }

        // Top-Right Server Switcher / Economy Widget
        Row(
            modifier = Modifier.align(Alignment.TopEnd),
            horizontalArrangement = Arrangement.spacedBy(8.dp)
        ) {
            if (connected && showEconomy) {
                Box(
                    modifier = Modifier
                        .background(parseHexColor(surfaceHex), RoundedCornerShape(cornerDp))
                        .padding(horizontal = 12.dp, vertical = 8.dp)
                ) {
                    Text("$ 2,500", color = Color(0xFF00E676), fontWeight = FontWeight.Bold)
                }
            }
            Button(
                onClick = {
                    if (!connected) {
                        NexusNativeBridge.nativeConnect("10.0.2.2", 7788, "AndroidPlayer", "civilian")
                    } else {
                        NexusNativeBridge.nativeDisconnect()
                    }
                },
                colors = ButtonDefaults.buttonColors(containerColor = parseHexColor(primaryHex))
            ) {
                Text(if (connected) "Quitter Serveur" else "Connexion Serveur", color = Color.Black)
            }
        }

        // Bottom-Right Ergonomic Contextual Interaction Button (Zero text command needed!)
        if (connected && !radialOpen) {
            val label = contextTarget?.optString("primary_action_label") ?: "Menu Radial"
            val targetName = contextTarget?.optString("target_name")
            Button(
                onClick = { NexusNativeBridge.nativeOpenContextualRadial() },
                shape = RoundedCornerShape(cornerDp),
                colors = ButtonDefaults.buttonColors(containerColor = parseHexColor(primaryHex)),
                modifier = Modifier
                    .align(Alignment.BottomEnd)
                    .padding(bottom = 24.dp, end = 16.dp)
            ) {
                Text(
                    text = if (targetName != null) "$targetName • $label" else label,
                    color = Color.Black,
                    fontWeight = FontWeight.Bold
                )
            }
        }

        // Active Multi-Level Radial Wheel Overlay
        if (connected && radialOpen && radialObj != null) {
            val slicesJson = radialObj.optJSONArray("slices")
            val slices = buildList {
                if (slicesJson != null) {
                    for (i in 0 until slicesJson.length()) {
                        val s = slicesJson.getJSONObject(i)
                        add(
                            RadialSliceUiModel(
                                id = s.optString("id"),
                                label = s.optString("label"),
                                accentHex = s.optString("accent_color", primaryHex),
                                enabled = s.optBoolean("enabled", true),
                                isSubmenu = s.optBoolean("is_submenu", false),
                                startDeg = s.optDouble("start_deg", 0.0).toFloat(),
                                endDeg = s.optDouble("end_deg", 90.0).toFloat()
                            )
                        )
                    }
                }
            }

            Box(
                modifier = Modifier
                    .align(Alignment.BottomEnd)
                    .padding(end = 24.dp, bottom = 24.dp)
            ) {
                RadialMenuOverlay(
                    title = radialObj.optString("title", "Actions"),
                    slices = slices,
                    highlightedIndex = radialObj.optInt("highlighted_index", -1),
                    deadzoneRatio = radialObj.optDouble("deadzone_ratio", 0.22).toFloat(),
                    surfaceHex = surfaceHex,
                    primaryHex = primaryHex,
                    onTouchVectorChanged = { dx, dy ->
                        NexusNativeBridge.nativeUpdateRadialTouch(dx, dy)
                    },
                    onTouchReleased = {
                        NexusNativeBridge.nativeCommitRadialTouch()
                    }
                )
            }
        }
    }
}
