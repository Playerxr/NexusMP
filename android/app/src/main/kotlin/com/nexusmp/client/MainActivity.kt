package com.nexusmp.client

import android.os.Bundle
import androidx.activity.ComponentActivity
import androidx.activity.compose.setContent
import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.clickable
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
import androidx.core.view.WindowCompat
import androidx.core.view.WindowInsetsCompat
import androidx.core.view.WindowInsetsControllerCompat
import com.nexusmp.client.bridge.NexusNativeBridge
import com.nexusmp.client.ui.*
import kotlinx.coroutines.delay
import org.json.JSONObject
import java.io.File

/**
 * NEXUS-MTA Android Client Host Activity:
 *  - Bottom layer: 60 FPS Hardware OpenGL ES 3.2 3D World Renderer (`Game3DSurface`)
 *  - Top layer: Profile-driven Dynamic HUD, MTA Chatbox (/cmd), Multi-Touch Joystick & Camera,
 *    Contextual 3D Interaction Button, Touch Radial Wheel, Inventory, RP Phone & Server Hub.
 */
class MainActivity : ComponentActivity() {

    private lateinit var sandboxDataDir: File

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)

        // Fullscreen landscape immersive mode (Android 15 edge-to-edge compliant)
        WindowCompat.setDecorFitsSystemWindows(window, false)
        WindowInsetsControllerCompat(window, window.decorView).apply {
            hide(WindowInsetsCompat.Type.systemBars())
            systemBarsBehavior = WindowInsetsControllerCompat.BEHAVIOR_SHOW_TRANSIENT_BARS_BY_SWIPE
        }

        sandboxDataDir = AssetExtractor.ensureExtracted(this)
        val resourcesPath = File(sandboxDataDir, "resources").absolutePath
        NexusNativeBridge.nativeInit(resourcesPath)

        setContent {
            MaterialTheme {
                NexusMtaGameRoot(sandboxDataDir = sandboxDataDir)
            }
        }
    }

    override fun onDestroy() {
        NexusNativeBridge.nativeDisconnect()
        super.onDestroy()
    }
}

@Composable
fun NexusMtaGameRoot(sandboxDataDir: File) {
    var snapshotJson by remember { mutableStateOf("{\"connected\":false}") }
    var hubStatus by remember { mutableStateOf("") }

    // Real-time touch input states fed into the 60 Hz C++ simulation tick
    var joyX by remember { mutableFloatStateOf(0f) }
    var joyY by remember { mutableFloatStateOf(0f) }
    var camYaw by remember { mutableFloatStateOf(0f) }
    var camPitch by remember { mutableFloatStateOf(0.34f) }
    var isSprinting by remember { mutableStateOf(false) }

    // Modal UI panels
    var showChatDialog by remember { mutableStateOf(false) }
    var showPhoneDialog by remember { mutableStateOf(false) }
    var showInventoryDialog by remember { mutableStateOf(false) }

    // 60 Hz native engine & network tick loop
    LaunchedEffect(Unit) {
        while (true) {
            NexusNativeBridge.nativeTick(1f / 60f, joyX, joyY, camYaw, camPitch, isSprinting)
            snapshotJson = NexusNativeBridge.nativeGetUiSnapshotJson()
            delay(16L)
        }
    }

    val root = remember(snapshotJson) { JSONObject(snapshotJson) }
    val connected = root.optBoolean("connected", false)
    val serverName = root.optString("server_name", "NEXUS-MTA Hub")
    val role = root.optString("assigned_role", "civilian")
    val cash = root.optString("cash", "0")
    val driving = root.optBoolean("driving", false)
    val drivingVehName = root.optString("driving_vehicle_name", "")
    val speedKmh = root.optDouble("speed_kmh", 0.0).toInt()
    val playerX = root.optDouble("player_x", 0.0).toFloat()
    val playerY = root.optDouble("player_y", 0.0).toFloat()

    val themeObj = root.optJSONObject("theme")
    val primaryHex = themeObj?.optString("primary", "#00E5FF") ?: "#00E5FF"
    val secondaryHex = themeObj?.optString("secondary", "#FF2A85") ?: "#FF2A85"
    val surfaceHex = themeObj?.optString("surface", "#101524CC") ?: "#101524CC"
    val primaryColor = parseHexColor(primaryHex, Color(0xFF00E5FF))
    val secondaryColor = parseHexColor(secondaryHex, Color(0xFFFF2A85))
    val surfaceColor = parseHexColor(surfaceHex, Color(0xCC101524))
    val cornerDp = (themeObj?.optDouble("corner_radius_dp", 14.0) ?: 14.0).dp

    val hudObj = root.optJSONObject("hud")
    val showMinimap = hudObj?.optBoolean("minimap", true) ?: true
    val showEconomy = hudObj?.optBoolean("economy", true) ?: true
    val showSpeedo = hudObj?.optBoolean("speedometer", true) ?: true

    val featObj = root.optJSONObject("features")
    val featInventory = featObj?.optBoolean("inventory", true) ?: true
    val featPhone = featObj?.optBoolean("phone", true) ?: true

    val contextTarget = root.optJSONObject("context_target")
    val radialObj = root.optJSONObject("radial")
    val radialOpen = radialObj?.optBoolean("open", false) ?: false

    val chatLines = remember(snapshotJson) {
        buildList {
            val arr = root.optJSONArray("chat")
            if (arr != null) {
                for (i in 0 until arr.length()) {
                    val o = arr.getJSONObject(i)
                    add(
                        ChatLineUi(
                            text = o.optString("text"),
                            color = Color(
                                red = o.optInt("r", 240),
                                green = o.optInt("g", 244),
                                blue = o.optInt("b", 248)
                            )
                        )
                    )
                }
            }
        }
    }

    val blips = remember(snapshotJson) {
        buildList {
            val arr = root.optJSONArray("entities")
            if (arr != null) {
                for (i in 0 until arr.length()) {
                    val o = arr.getJSONObject(i)
                    add(
                        RadarBlip(
                            type = o.optString("type"),
                            x = o.optDouble("x", 0.0).toFloat(),
                            y = o.optDouble("y", 0.0).toFloat()
                        )
                    )
                }
            }
        }
    }

    val entitySummaries = remember(snapshotJson) {
        buildList {
            val arr = root.optJSONArray("entities")
            if (arr != null) {
                for (i in 0 until arr.length()) {
                    val o = arr.getJSONObject(i)
                    add(
                        EntitySummaryUi(
                            id = o.optLong("id", 0L),
                            name = o.optString("name", "Entity"),
                            type = o.optString("type", "unknown"),
                            locked = o.optBoolean("locked", false)
                        )
                    )
                }
            }
        }
    }

    val inventoryItems = remember(snapshotJson) {
        buildList {
            val arr = root.optJSONArray("inventory")
            if (arr != null) {
                for (i in 0 until arr.length()) {
                    val o = arr.getJSONObject(i)
                    add(
                        InventoryItemUi(
                            id = o.optString("id"),
                            name = o.optString("name"),
                            qty = o.optInt("qty", 1),
                            kg = o.optDouble("kg", 0.1)
                        )
                    )
                }
            }
        }
    }

    val latestNotification = remember(snapshotJson) {
        val arr = root.optJSONArray("notifications")
        if (arr != null && arr.length() > 0) {
            val last = arr.getJSONObject(arr.length() - 1)
            "${last.optString("title")} : ${last.optString("message")}"
        } else ""
    }

    Box(modifier = Modifier.fillMaxSize()) {
        // LAYER 0: Live 60 FPS Hardware-Accelerated OpenGL ES 3.2 3D City World
        Game3DSurface(modifier = Modifier.fillMaxSize())

        if (!connected) {
            // LAYER 1 (Disconnected): Multi-Server Hub Launcher over live rotating 3D city
            ServerHubOverlay(
                statusMessage = hubStatus,
                onLaunchLocalProfile = { profileFile, nick, roleToken ->
                    val profPath = File(sandboxDataDir, "profiles/$profileFile").absolutePath
                    val resDir = File(sandboxDataDir, "resources").absolutePath
                    val ok = NexusNativeBridge.nativeStartLocalServerAndConnect(profPath, resDir, nick, roleToken)
                    hubStatus = if (ok) "" else "Échec du démarrage du serveur local ($profileFile)"
                },
                onConnectRemote = { host, port, nick, roleToken ->
                    val ok = NexusNativeBridge.nativeConnect(host, port, nick, roleToken)
                    hubStatus = if (ok) "Connexion UDP envoyée vers $host:$port..." else "Impossible d'ouvrir la socket UDP"
                }
            )
        } else {
            // LAYER 1 (Connected): Right-half invisible touch surface for smooth 3D orbital camera drag
            if (!radialOpen && !showChatDialog && !showPhoneDialog && !showInventoryDialog) {
                CameraDragSurface(
                    modifier = Modifier
                        .align(Alignment.CenterEnd)
                        .fillMaxWidth(0.60f)
                        .fillMaxHeight()
                ) { dx, dy ->
                    camYaw += dx * 0.0055f
                    camPitch = (camPitch + dy * 0.0040f).coerceIn(0.14f, 1.05f)
                }
            }

            // LAYER 2: Profile-Driven Dynamic HUD & Controls
            Box(
                modifier = Modifier
                    .fillMaxSize()
                    .safeDrawingPadding()
                    .padding(12.dp)
            ) {
                // TOP-LEFT: Dynamic Radar Minimap + MTA In-Game Chatbox
                Column(
                    modifier = Modifier.align(Alignment.TopStart),
                    verticalArrangement = Arrangement.spacedBy(6.dp)
                ) {
                    Row(
                        horizontalArrangement = Arrangement.spacedBy(8.dp),
                        verticalAlignment = Alignment.Top
                    ) {
                        if (showMinimap) {
                            MiniRadar2D(
                                playerX = playerX,
                                playerY = playerY,
                                cameraYawRad = camYaw,
                                blips = blips,
                                primaryColor = primaryColor,
                                secondaryColor = secondaryColor,
                                surfaceColor = surfaceColor,
                                modifier = Modifier
                                    .size(width = 112.dp, height = 84.dp)
                                    .border(1.5.dp, primaryColor.copy(alpha = 0.7f), RoundedCornerShape(cornerDp))
                            )
                        }
                        // MTA Colored Chatbox (outputChatBox Lua + player chat)
                        Column(
                            modifier = Modifier
                                .widthIn(max = 310.dp)
                                .background(Color(0x78090D18), RoundedCornerShape(10.dp))
                                .padding(horizontal = 8.dp, vertical = 6.dp),
                            verticalArrangement = Arrangement.spacedBy(2.dp)
                        ) {
                            Text(
                                text = "$serverName • ${role.uppercase()}",
                                color = primaryColor,
                                fontSize = 11.sp,
                                fontWeight = FontWeight.ExtraBold
                            )
                            chatLines.takeLast(4).forEach { line ->
                                Text(text = line.text, color = line.color, fontSize = 10.sp, lineHeight = 12.sp)
                            }
                        }
                    }
                }

                // TOP-RIGHT: Economy, Action Chips (Chat /cmd, Phone, Inventory, Hub)
                Column(
                    modifier = Modifier.align(Alignment.TopEnd),
                    horizontalAlignment = Alignment.End,
                    verticalArrangement = Arrangement.spacedBy(6.dp)
                ) {
                    Row(horizontalArrangement = Arrangement.spacedBy(6.dp), verticalAlignment = Alignment.CenterVertically) {
                        if (showEconomy) {
                            Box(
                                modifier = Modifier
                                    .background(surfaceColor, RoundedCornerShape(cornerDp))
                                    .border(1.dp, Color(0xFF00E676), RoundedCornerShape(cornerDp))
                                    .padding(horizontal = 10.dp, vertical = 6.dp)
                            ) {
                                Text("$ $cash", color = Color(0xFF00E676), fontSize = 12.sp, fontWeight = FontWeight.ExtraBold)
                            }
                        }
                        HudChip("T Chat", primaryColor) { showChatDialog = true }
                        if (featPhone) HudChip("📱 Tel", primaryColor) { showPhoneDialog = true }
                        if (featInventory) HudChip("🎒 Sac", secondaryColor) { showInventoryDialog = true }
                        HudChip("Serveurs", Color(0xFFFF3B5C)) {
                            joyX = 0f; joyY = 0f
                            NexusNativeBridge.nativeDisconnect()
                        }
                    }

                    if (latestNotification.isNotBlank()) {
                        Text(
                            text = latestNotification,
                            color = Color.White,
                            fontSize = 11.sp,
                            modifier = Modifier
                                .background(surfaceColor, RoundedCornerShape(8.dp))
                                .border(1.dp, primaryColor.copy(alpha = 0.55f), RoundedCornerShape(8.dp))
                                .padding(horizontal = 10.dp, vertical = 4.dp)
                        )
                    }
                }

                // BOTTOM-LEFT: Analog Virtual Joystick (Walk / Steer + Accelerate)
                Box(modifier = Modifier.align(Alignment.BottomStart).padding(start = 6.dp, bottom = 6.dp)) {
                    VirtualJoystick(
                        accentColor = primaryColor,
                        onVectorChanged = { x, y ->
                            joyX = x
                            joyY = y
                        }
                    )
                }

                // BOTTOM-CENTER: Speedometer when driving a 3D vehicle
                if (driving && showSpeedo) {
                    Column(
                        modifier = Modifier
                            .align(Alignment.BottomCenter)
                            .background(surfaceColor, RoundedCornerShape(cornerDp))
                            .border(1.5.dp, primaryColor, RoundedCornerShape(cornerDp))
                            .padding(horizontal = 16.dp, vertical = 6.dp),
                        horizontalAlignment = Alignment.CenterHorizontally
                    ) {
                        Text(drivingVehName, color = primaryColor, fontSize = 10.sp, fontWeight = FontWeight.Bold)
                        Text("$speedKmh km/h", color = Color.White, fontSize = 18.sp, fontWeight = FontWeight.ExtraBold)
                    }
                }

                // BOTTOM-RIGHT: Sprint / Exit Vehicle / Contextual Interaction / Radial Menu Trigger
                if (!radialOpen) {
                    Column(
                        modifier = Modifier.align(Alignment.BottomEnd).padding(end = 6.dp, bottom = 6.dp),
                        horizontalAlignment = Alignment.End,
                        verticalArrangement = Arrangement.spacedBy(8.dp)
                    ) {
                        Row(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                            if (driving) {
                                Button(
                                    onClick = { NexusNativeBridge.nativeExitVehicle() },
                                    shape = RoundedCornerShape(cornerDp),
                                    colors = ButtonDefaults.buttonColors(containerColor = Color(0xFFFF3B5C))
                                ) {
                                    Text("SORTIR", color = Color.White, fontWeight = FontWeight.ExtraBold, fontSize = 12.sp)
                                }
                            } else {
                                Button(
                                    onClick = { isSprinting = !isSprinting },
                                    shape = RoundedCornerShape(cornerDp),
                                    colors = ButtonDefaults.buttonColors(
                                        containerColor = if (isSprinting) secondaryColor else surfaceColor
                                    )
                                ) {
                                    Text(
                                        if (isSprinting) "COURSE ON" else "MARCHE",
                                        color = Color.White,
                                        fontWeight = FontWeight.Bold,
                                        fontSize = 11.sp
                                    )
                                }
                            }
                            Button(
                                onClick = { NexusNativeBridge.nativeOpenContextualRadial() },
                                shape = RoundedCornerShape(cornerDp),
                                colors = ButtonDefaults.buttonColors(containerColor = secondaryColor)
                            ) {
                                Text("ROUE RADIALE", color = Color.White, fontWeight = FontWeight.ExtraBold, fontSize = 12.sp)
                            }
                        }

                        if (!driving && contextTarget != null) {
                            val targetName = contextTarget.optString("target_name", "")
                            val primaryActionLabel = contextTarget.optString("primary_action_label", "Interagir")
                            val actionCount = contextTarget.optInt("action_count", 1)
                            Button(
                                onClick = {
                                    if (actionCount > 1) {
                                        NexusNativeBridge.nativeOpenContextualRadial()
                                    } else {
                                        NexusNativeBridge.nativeTriggerPrimaryAction()
                                    }
                                },
                                shape = RoundedCornerShape(cornerDp),
                                colors = ButtonDefaults.buttonColors(containerColor = primaryColor)
                            ) {
                                Text(
                                    text = "$targetName • $primaryActionLabel ($actionCount)",
                                    color = Color.Black,
                                    fontWeight = FontWeight.ExtraBold,
                                    fontSize = 12.sp
                                )
                            }
                        }
                    }
                }

                // RADIAL MENU OVERLAY
                if (radialOpen && radialObj != null) {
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

                    Column(
                        modifier = Modifier.align(Alignment.BottomEnd).padding(end = 18.dp, bottom = 14.dp),
                        horizontalAlignment = Alignment.CenterHorizontally,
                        verticalArrangement = Arrangement.spacedBy(6.dp)
                    ) {
                        RadialMenuOverlay(
                            title = radialObj.optString("title", "Actions"),
                            slices = slices,
                            highlightedIndex = radialObj.optInt("highlighted_index", -1),
                            deadzoneRatio = radialObj.optDouble("deadzone_ratio", 0.22).toFloat(),
                            surfaceHex = surfaceHex,
                            primaryHex = primaryHex,
                            diameter = 250.dp,
                            onTouchVectorChanged = { dx, dy -> NexusNativeBridge.nativeUpdateRadialTouch(dx, dy) },
                            onTouchReleased = { NexusNativeBridge.nativeCommitRadialTouch() }
                        )
                        Text(
                            text = "Fermer",
                            color = Color.White,
                            fontSize = 11.sp,
                            modifier = Modifier
                                .background(Color(0xAA000000), RoundedCornerShape(8.dp))
                                .clickable { NexusNativeBridge.nativeCloseRadial() }
                                .padding(horizontal = 12.dp, vertical = 4.dp)
                        )
                    }
                }
            }

            // LAYER 3: Interactive RP Modals (Chat /cmd, Phone, Inventory)
            if (showChatDialog) {
                MtaChatDialog(
                    primaryColor = primaryColor,
                    onSend = { text -> NexusNativeBridge.nativeSendChatOrCommand(text) },
                    onDismiss = { showChatDialog = false }
                )
            }
            if (showPhoneDialog) {
                RpPhoneDialog(
                    serverName = serverName,
                    role = role,
                    cash = cash,
                    entities = entitySummaries,
                    primaryColor = primaryColor,
                    secondaryColor = secondaryColor,
                    onSpawnVehicle = { kind ->
                        NexusNativeBridge.nativeTriggerServerEvent("onClientRequestSpawnVeh", kind)
                    },
                    onRunCommand = { cmd -> NexusNativeBridge.nativeSendChatOrCommand(cmd) },
                    onClose = { showPhoneDialog = false }
                )
            }
            if (showInventoryDialog) {
                InventoryDialog(
                    items = inventoryItems,
                    primaryColor = primaryColor,
                    onClose = { showInventoryDialog = false }
                )
            }
        }
    }
}

@Composable
private fun HudChip(label: String, borderColor: Color, onClick: () -> Unit) {
    Box(
        modifier = Modifier
            .background(Color(0xCC111827), RoundedCornerShape(10.dp))
            .border(1.dp, borderColor.copy(alpha = 0.75f), RoundedCornerShape(10.dp))
            .clickable { onClick() }
            .padding(horizontal = 10.dp, vertical = 6.dp)
    ) {
        Text(text = label, color = Color.White, fontSize = 11.sp, fontWeight = FontWeight.Bold)
    }
}
