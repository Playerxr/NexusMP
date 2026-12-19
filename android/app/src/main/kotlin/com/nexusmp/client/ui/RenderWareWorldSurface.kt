package com.nexusmp.client.ui

import android.opengl.GLSurfaceView
import androidx.compose.foundation.background
import androidx.compose.foundation.gestures.detectDragGestures
import androidx.compose.foundation.layout.*
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material3.Button
import androidx.compose.material3.ButtonDefaults
import androidx.compose.material3.OutlinedTextField
import androidx.compose.material3.OutlinedTextFieldDefaults
import androidx.compose.material3.Text
import androidx.compose.runtime.*
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.input.pointer.pointerInput
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import androidx.compose.ui.viewinterop.AndroidView
import com.nexusmp.client.bridge.MtaNativeBridge
import kotlinx.coroutines.delay
import org.json.JSONObject
import javax.microedition.khronos.egl.EGLConfig
import javax.microedition.khronos.opengles.GL10
import kotlin.math.sqrt

private data class SanAndreasLandmark(
    val label: String,
    val x: Float,
    val y: Float,
    val z: Float,
    val yaw: Float
)

private data class SyncedEntityUi(
    val id: Long,
    val type: String,
    val model: Int,
    val name: String,
    val x: Double,
    val y: Double,
    val z: Double,
    val distanceMeters: Double
)

private val kSanAndreasLandmarks = listOf(
    SanAndreasLandmark("Grove St", 2489.0f, -1668.0f, 13.8f, 180.0f),
    SanAndreasLandmark("Downtown LS", 1481.0f, -1735.0f, 15.5f, 90.0f),
    SanAndreasLandmark("Santa Maria", 385.0f, -2028.0f, 9.5f, 180.0f),
    SanAndreasLandmark("San Fierro", -1982.0f, 138.0f, 29.0f, 0.0f),
    SanAndreasLandmark("Las Venturas", 2036.0f, 1343.0f, 12.5f, 90.0f)
)

private val kPlayableSkins = listOf(
    "fam1" to "Grove 1",
    "sweet" to "Sweet",
    "ryder" to "Ryder",
    "smoke" to "Smoke",
    "lapd1" to "LSPD",
    "male01" to "Citoyen"
)

private fun buildRadialSlicesForTarget(target: SyncedEntityUi?): Pair<String, List<RadialSliceUiModel>> {
    val items: List<Triple<String, String, String>> = when (target?.type) {
        "vehicle" -> listOf(
            Triple("veh_lock", "Verrouiller", "#F59E0B"),
            Triple("veh_engine", "Moteur", "#10B981"),
            Triple("veh_lights", "Phares", "#38BDF8"),
            Triple("veh_trunk", "Coffre", "#A855F7"),
            Triple("veh_inspect", "Inspecter", "#EC4899")
        )
        "player", "ped" -> listOf(
            Triple("player_greet", "Saluer", "#38BDF8"),
            Triple("player_trade", "Échanger", "#10B981"),
            Triple("player_id", "Identité", "#F59E0B"),
            Triple("player_heal", "Soigner", "#EF4444")
        )
        else -> listOf(
            Triple("cmd:checkpos", "Position", "#38BDF8"),
            Triple("cmd:pingmta", "Ping MTA", "#10B981"),
            Triple("player_wave", "Saluer", "#A855F7"),
            Triple("player_inventory", "Inventaire", "#F59E0B")
        )
    }

    val title = when (target?.type) {
        "vehicle" -> "Véhicule #${target.id}"
        "player" -> target.name.ifBlank { "Joueur #${target.id}" }
        "ped" -> "PNJ #${target.id}"
        else -> "Actions MTA"
    }

    val step = 360f / items.size.toFloat()
    val slices = items.mapIndexed { idx, (id, label, accent) ->
        RadialSliceUiModel(
            id = id,
            label = label,
            accentHex = accent,
            enabled = true,
            isSubmenu = false,
            startDeg = idx * step,
            endDeg = (idx + 1) * step
        )
    }
    return title to slices
}

/**
 * Vue OpenGL ES 3.0 plein écran pour le moteur RenderWare open-source (IMG/IDE/IPL/DFF/TexDB)
 * couplée en temps réel à la session multijoueur MTA:SA (PURESYNC, ENTITY_ADD, CHAT, LUA_EVENT).
 * Zéro cube provisoire / zéro asset propriétaire embarqué.
 */
@Composable
fun RenderWareWorldScreen(
    dataRootPath: String,
    initialSkin: String = "fam1",
    initialAutoWalk: Float = 0f,
    onBack: () -> Unit
) {
    var statsJson by remember { mutableStateOf("{}") }
    var sessionJson by remember { mutableStateOf("{\"status\":\"DISCONNECTED\"}") }
    var verticalDir by remember { mutableFloatStateOf(0f) }
    var joyX by remember { mutableFloatStateOf(0f) }
    var joyY by remember { mutableFloatStateOf(initialAutoWalk) }
    var thirdPersonMode by remember { mutableStateOf(true) }
    var isSprinting by remember { mutableStateOf(false) }
    var skinIndex by remember {
        mutableIntStateOf(kPlayableSkins.indexOfFirst { it.first == initialSkin }.coerceAtLeast(0))
    }

    var showChatInput by remember { mutableStateOf(false) }
    var chatDraft by remember { mutableStateOf("") }
    var showRadialMenu by remember { mutableStateOf(false) }
    var radialTarget by remember { mutableStateOf<SyncedEntityUi?>(null) }
    var radialHighlight by remember { mutableIntStateOf(-1) }
    var actionFeedback by remember { mutableStateOf("") }

    LaunchedEffect(thirdPersonMode) {
        MtaNativeBridge.nativeRwSetControlMode(thirdPersonMode)
    }

    LaunchedEffect(isSprinting) {
        MtaNativeBridge.nativeRwSetSprint(isSprinting)
    }

    LaunchedEffect(skinIndex) {
        MtaNativeBridge.nativeRwSetPlayerSkin(kPlayableSkins[skinIndex].first)
    }

    LaunchedEffect(joyX, joyY, verticalDir) {
        MtaNativeBridge.nativeRwSetMoveInput(joyX, joyY, verticalDir)
    }

    // Boucle de synchro temps réel (20 Hz) : pulse réseau + entités dynamiques GLES3 + PURESYNC TX
    LaunchedEffect(Unit) {
        var tick = 0
        while (true) {
            runCatching {
                sessionJson = MtaNativeBridge.nativeMtaSyncWorldStep()
                if (tick % 4 == 0) {
                    statsJson = MtaNativeBridge.nativeRwGetStatsJson()
                }
            }
            tick++
            delay(50L)
        }
    }

    LaunchedEffect(actionFeedback) {
        if (actionFeedback.isNotEmpty()) {
            delay(2600L)
            actionFeedback = ""
        }
    }

    DisposableEffect(Unit) {
        onDispose {
            MtaNativeBridge.nativeRwSetMoveInput(0f, 0f, 0f)
        }
    }

    val parsed = remember(statsJson) { runCatching { JSONObject(statsJson) }.getOrNull() }
    val zoneName = parsed?.optString("zone_name", "Ganton") ?: "Ganton"
    val cityName = parsed?.optString("city_name", "Los Santos") ?: "Los Santos"
    val rend = parsed?.optJSONObject("renderer")
    val streamer = rend?.optJSONObject("streamer")
    val tris = rend?.optInt("triangles_rendered", 0) ?: 0
    val draws = rend?.optInt("draw_calls", 0) ?: 0
    val visible = rend?.optInt("instances_visible", 0) ?: 0
    val dynRendered = rend?.optInt("dynamic_entities_rendered", 0) ?: 0
    val gpuMeshes = rend?.optInt("gpu_meshes", 0) ?: 0
    val gpuTex = rend?.optInt("gpu_textures", 0) ?: 0
    val camX = rend?.optDouble(if (thirdPersonMode) "player_x" else "cam_x", 2489.0) ?: 2489.0
    val camY = rend?.optDouble(if (thirdPersonMode) "player_y" else "cam_y", -1668.0) ?: -1668.0
    val camZ = rend?.optDouble(if (thirdPersonMode) "player_z" else "cam_z", 12.8) ?: 12.8
    val playerAnim = rend?.optString("player_anim", "idle_stance") ?: "idle_stance"
    val totalInst = streamer?.optInt("map_instances", 0) ?: 0
    val totalTexDb = streamer?.optInt("texdb_textures", 0) ?: 0
    val totalIfp = streamer?.optInt("ifp_animations", 0) ?: 0

    // Session MTA temps réel (entités synchronisées + chat serveur)
    val sessObj = remember(sessionJson) { runCatching { JSONObject(sessionJson) }.getOrNull() }
    val mtaStatus = sessObj?.optString("status", "DISCONNECTED") ?: "DISCONNECTED"
    val mtaJoined = (mtaStatus == "JOINED")
    val mtaServerName = sessObj?.optString("server_name", "") ?: ""
    val pureSyncTx = sessObj?.optLong("puresyncs_sent", 0L) ?: 0L
    val luaEvRx = sessObj?.optLong("lua_events_received", 0L) ?: 0L

    val syncedEntities = remember(sessionJson, camX, camY, camZ) {
        buildList {
            val arr = sessObj?.optJSONArray("entities")
            if (arr != null) {
                for (i in 0 until arr.length()) {
                    val e = arr.optJSONObject(i) ?: continue
                    val ex = e.optDouble("x", 0.0)
                    val ey = e.optDouble("y", 0.0)
                    val ez = e.optDouble("z", 0.0)
                    val dx = ex - camX
                    val dy = ey - camY
                    val dz = ez - camZ
                    add(
                        SyncedEntityUi(
                            id = e.optLong("id", -1L),
                            type = e.optString("type", "unknown"),
                            model = e.optInt("model", 0),
                            name = e.optString("name", ""),
                            x = ex,
                            y = ey,
                            z = ez,
                            distanceMeters = sqrt(dx * dx + dy * dy + dz * dz)
                        )
                    )
                }
            }
        }.sortedBy { it.distanceMeters }
    }

    val vehicleCount = syncedEntities.count { it.type == "vehicle" }
    val remotePlayerCount = syncedEntities.count { it.type == "player" }
    val nearestInteractive = syncedEntities.firstOrNull {
        (it.type == "vehicle" || it.type == "player" || it.type == "ped") && it.distanceMeters <= 18.0
    }

    val recentChat = remember(sessionJson) {
        buildList {
            val arr = sessObj?.optJSONArray("chat")
            if (arr != null) {
                val start = (arr.length() - 5).coerceAtLeast(0)
                for (i in start until arr.length()) {
                    val line = arr.optJSONObject(i)?.optString("text", "").orEmpty()
                    if (line.isNotEmpty()) add(line)
                }
            }
        }
    }

    fun dispatchRadialAction(slice: RadialSliceUiModel, target: SyncedEntityUi?) {
        if (slice.id.startsWith("cmd:")) {
            val cmd = slice.id.removePrefix("cmd:")
            val ok = MtaNativeBridge.nativeMtaSendCommand(cmd)
            actionFeedback = if (ok) "Commande /$cmd envoyée" else "Connectez-vous à un serveur MTA"
        } else {
            val srcId = target?.id ?: -1L
            val arg2 = (target?.model ?: 0).toString()
            val ok = MtaNativeBridge.nativeMtaSendServerEvent(
                "onNexusRadialAction",
                srcId,
                slice.id,
                arg2
            )
            actionFeedback = if (ok) {
                "LUA_EVENT ${slice.label} -> #${if (srcId >= 0) srcId else "local"}"
            } else {
                "Action ${slice.label} (hors-ligne)"
            }
        }
    }

    Box(modifier = Modifier.fillMaxSize()) {
        // Surface matérielle OpenGL ES 3.0 native
        AndroidView(
            modifier = Modifier.fillMaxSize(),
            factory = { ctx ->
                GLSurfaceView(ctx).apply {
                    setEGLContextClientVersion(3)
                    setRenderer(object : GLSurfaceView.Renderer {
                        override fun onSurfaceCreated(gl: GL10?, config: EGLConfig?) {
                            MtaNativeBridge.nativeRwOnSurfaceCreated()
                        }

                        override fun onSurfaceChanged(gl: GL10?, width: Int, height: Int) {
                            MtaNativeBridge.nativeRwOnSurfaceChanged(width, height)
                        }

                        override fun onDrawFrame(gl: GL10?) {
                            MtaNativeBridge.nativeRwOnDrawFrame()
                        }
                    })
                    renderMode = GLSurfaceView.RENDERMODE_CONTINUOUSLY
                }
            },
            onRelease = { view ->
                view.queueEvent {
                    MtaNativeBridge.nativeRwReleaseGl()
                }
            }
        )

        // Zone tactile caméra (moitié droite de l'écran, désactivée pendant la roue radiale)
        if (!showRadialMenu) {
            Box(
                modifier = Modifier
                    .fillMaxHeight()
                    .fillMaxWidth(0.58f)
                    .align(Alignment.CenterEnd)
                    .pointerInput(Unit) {
                        detectDragGestures { change, dragAmount ->
                            change.consume()
                            MtaNativeBridge.nativeRwAddLookDelta(
                                -dragAmount.x * 0.22f,
                                -dragAmount.y * 0.18f
                            )
                        }
                    }
            )
        }

        // Bandeau HUD supérieur : vraie zone CZoneNames + télémétrie GPU RenderWare + état MTA live
        Row(
            modifier = Modifier
                .fillMaxWidth()
                .align(Alignment.TopCenter)
                .safeDrawingPadding()
                .padding(horizontal = 12.dp, vertical = 8.dp),
            horizontalArrangement = Arrangement.SpaceBetween,
            verticalAlignment = Alignment.Top
        ) {
            Column(verticalArrangement = Arrangement.spacedBy(4.dp)) {
                Column(
                    modifier = Modifier
                        .background(Color(0xC8090D16), RoundedCornerShape(10.dp))
                        .padding(horizontal = 12.dp, vertical = 6.dp)
                ) {
                    Text(
                        text = "$zoneName • $cityName" + if (mtaJoined) {
                            "  |  MTA LIVE: ${mtaServerName.ifBlank { "Serveur" }}"
                        } else {
                            "  |  Exploration locale"
                        },
                        color = if (mtaJoined) Color(0xFF4ADE80) else Color(0xFF38BDF8),
                        fontSize = 12.sp,
                        fontWeight = FontWeight.ExtraBold
                    )
                    Text(
                        text = "Pos (${camX.toInt()}, ${camY.toInt()}, ${camZ.toInt()}) • Map $visible/$totalInst • Dyn $dynRendered (Véh $vehicleCount, J $remotePlayerCount) • $tris tris ($draws)",
                        color = Color(0xFFE2E8F0),
                        fontSize = 10.sp
                    )
                    Text(
                        text = "GPU $gpuMeshes DFF / $gpuTex/$totalTexDb Tex • IFP $totalIfp ($playerAnim) • Sync TX $pureSyncTx",
                        color = Color(0xFF94A3B8),
                        fontSize = 9.sp
                    )
                }

                // Flux chat serveur MTA compact (5 dernières lignes)
                if (recentChat.isNotEmpty()) {
                    Column(
                        modifier = Modifier
                            .widthIn(max = 360.dp)
                            .background(Color(0x99090D16), RoundedCornerShape(8.dp))
                            .padding(horizontal = 8.dp, vertical = 5.dp),
                        verticalArrangement = Arrangement.spacedBy(2.dp)
                    ) {
                        recentChat.forEach { msg ->
                            Text(
                                text = msg,
                                color = Color(0xFFF8FAFC),
                                fontSize = 10.sp,
                                maxLines = 1
                            )
                        }
                    }
                }
            }

            Row(horizontalArrangement = Arrangement.spacedBy(6.dp)) {
                Button(
                    onClick = { showChatInput = !showChatInput },
                    shape = RoundedCornerShape(10.dp),
                    contentPadding = PaddingValues(horizontal = 10.dp, vertical = 6.dp),
                    colors = ButtonDefaults.buttonColors(
                        containerColor = if (showChatInput) Color(0xFF0284C7) else Color(0xCC1E293B)
                    )
                ) {
                    Text("Chat", color = Color.White, fontWeight = FontWeight.Bold, fontSize = 11.sp)
                }
                Button(
                    onClick = onBack,
                    shape = RoundedCornerShape(10.dp),
                    contentPadding = PaddingValues(horizontal = 10.dp, vertical = 6.dp),
                    colors = ButtonDefaults.buttonColors(containerColor = Color(0xCCDC2626))
                ) {
                    Text("Retour", color = Color.White, fontWeight = FontWeight.Bold, fontSize = 11.sp)
                }
            }
        }

        // Barre de téléportation rapide San Andreas
        Row(
            modifier = Modifier
                .align(Alignment.TopEnd)
                .safeDrawingPadding()
                .padding(top = 96.dp, end = 12.dp),
            horizontalArrangement = Arrangement.spacedBy(6.dp)
        ) {
            kSanAndreasLandmarks.forEach { lm ->
                Button(
                    onClick = { MtaNativeBridge.nativeRwTeleport(lm.x, lm.y, lm.z, lm.yaw) },
                    contentPadding = PaddingValues(horizontal = 8.dp, vertical = 4.dp),
                    shape = RoundedCornerShape(8.dp),
                    colors = ButtonDefaults.buttonColors(containerColor = Color(0xB81E293B))
                ) {
                    Text(lm.label, color = Color(0xFFF8FAFC), fontSize = 10.sp)
                }
            }
        }

        // Barre de saisie chat / commande MTA (si ouverte)
        if (showChatInput) {
            Row(
                modifier = Modifier
                    .align(Alignment.TopCenter)
                    .safeDrawingPadding()
                    .padding(top = 140.dp, start = 16.dp, end = 16.dp)
                    .background(Color(0xEE0F172A), RoundedCornerShape(12.dp))
                    .padding(8.dp),
                verticalAlignment = Alignment.CenterVertically,
                horizontalArrangement = Arrangement.spacedBy(8.dp)
            ) {
                OutlinedTextField(
                    value = chatDraft,
                    onValueChange = { chatDraft = it },
                    placeholder = { Text("Message ou /commande MTA...", fontSize = 12.sp, color = Color(0xFF94A3B8)) },
                    singleLine = true,
                    modifier = Modifier.width(260.dp),
                    colors = OutlinedTextFieldDefaults.colors(
                        focusedTextColor = Color.White,
                        unfocusedTextColor = Color.White,
                        focusedBorderColor = Color(0xFF38BDF8),
                        unfocusedBorderColor = Color(0xFF334155)
                    )
                )
                Button(
                    onClick = {
                        val trimmed = chatDraft.trim()
                        if (trimmed.isNotEmpty()) {
                            MtaNativeBridge.nativeMtaSendChatMessage(trimmed)
                            chatDraft = ""
                            showChatInput = false
                        }
                    },
                    shape = RoundedCornerShape(10.dp),
                    colors = ButtonDefaults.buttonColors(containerColor = Color(0xFF10B981))
                ) {
                    Text("Envoyer", color = Color.White, fontWeight = FontWeight.Bold, fontSize = 12.sp)
                }
            }
        }

        // Feedback rapide après déclenchement d'un PACKET_ID_LUA_EVENT radial
        if (actionFeedback.isNotEmpty()) {
            Text(
                text = actionFeedback,
                color = Color(0xFF4ADE80),
                fontSize = 12.sp,
                fontWeight = FontWeight.Bold,
                modifier = Modifier
                    .align(Alignment.BottomCenter)
                    .safeDrawingPadding()
                    .padding(bottom = 78.dp)
                    .background(Color(0xDD0B1120), RoundedCornerShape(10.dp))
                    .padding(horizontal = 14.dp, vertical = 6.dp)
            )
        }

        // Bouton d'interaction contextuelle (véhicule/joueur MTA proche ou Actions générales)
        Row(
            modifier = Modifier
                .align(Alignment.BottomCenter)
                .safeDrawingPadding()
                .padding(bottom = 18.dp),
            horizontalArrangement = Arrangement.spacedBy(8.dp)
        ) {
            if (nearestInteractive != null) {
                val distLabel = String.format(java.util.Locale.US, "%.1fm", nearestInteractive.distanceMeters)
                val targetLabel = when (nearestInteractive.type) {
                    "vehicle" -> "Véhicule #${nearestInteractive.id} (M${nearestInteractive.model}) • $distLabel"
                    "player" -> "${nearestInteractive.name.ifBlank { "Joueur #${nearestInteractive.id}" }} • $distLabel"
                    else -> "PNJ #${nearestInteractive.id} • $distLabel"
                }
                Button(
                    onClick = {
                        radialTarget = nearestInteractive
                        radialHighlight = -1
                        showRadialMenu = true
                    },
                    shape = RoundedCornerShape(14.dp),
                    colors = ButtonDefaults.buttonColors(containerColor = Color(0xE6F59E0B))
                ) {
                    Text("Interagir : $targetLabel", color = Color(0xFF090D16), fontWeight = FontWeight.ExtraBold, fontSize = 12.sp)
                }
            } else {
                Button(
                    onClick = {
                        radialTarget = null
                        radialHighlight = -1
                        showRadialMenu = true
                    },
                    shape = RoundedCornerShape(14.dp),
                    colors = ButtonDefaults.buttonColors(containerColor = Color(0xCC0284C7))
                ) {
                    Text("Roue d'actions MTA", color = Color.White, fontWeight = FontWeight.Bold, fontSize = 12.sp)
                }
            }
        }

        // Joystick virtuel de déplacement (bas gauche)
        Box(
            modifier = Modifier
                .align(Alignment.BottomStart)
                .safeDrawingPadding()
                .padding(18.dp)
        ) {
            VirtualJoystick(
                accentColor = Color(0xFF38BDF8),
                onVectorChanged = { dx, dy ->
                    joyX = dx
                    joyY = dy
                }
            )
        }

        // Contrôles personnage 3e personne (Sauter / Sprint / Skin / Mode) ou altitude en Caméra Libre
        Column(
            modifier = Modifier
                .align(Alignment.BottomEnd)
                .safeDrawingPadding()
                .padding(18.dp),
            verticalArrangement = Arrangement.spacedBy(8.dp),
            horizontalAlignment = Alignment.End
        ) {
            Row(horizontalArrangement = Arrangement.spacedBy(6.dp)) {
                Button(
                    onClick = { skinIndex = (skinIndex + 1) % kPlayableSkins.size },
                    contentPadding = PaddingValues(horizontal = 10.dp, vertical = 4.dp),
                    shape = RoundedCornerShape(10.dp),
                    colors = ButtonDefaults.buttonColors(containerColor = Color(0xCC334155))
                ) {
                    Text(
                        text = "Skin : ${kPlayableSkins[skinIndex].second}",
                        color = Color.White,
                        fontSize = 10.sp,
                        fontWeight = FontWeight.Bold
                    )
                }
                Button(
                    onClick = {
                        thirdPersonMode = !thirdPersonMode
                        if (thirdPersonMode) verticalDir = 0f
                    },
                    contentPadding = PaddingValues(horizontal = 10.dp, vertical = 4.dp),
                    shape = RoundedCornerShape(10.dp),
                    colors = ButtonDefaults.buttonColors(
                        containerColor = if (thirdPersonMode) Color(0xCC0284C7) else Color(0xCC64748B)
                    )
                ) {
                    Text(
                        text = if (thirdPersonMode) "Mode : Perso 3P" else "Mode : Cam Libre",
                        color = Color.White,
                        fontSize = 10.sp,
                        fontWeight = FontWeight.Bold
                    )
                }
            }
            if (thirdPersonMode) {
                Row(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                    Button(
                        onClick = { isSprinting = !isSprinting },
                        shape = RoundedCornerShape(12.dp),
                        colors = ButtonDefaults.buttonColors(
                            containerColor = if (isSprinting) Color(0xFFF59E0B) else Color(0xCC1E293B)
                        )
                    ) {
                        Text(
                            text = if (isSprinting) "SPRINT ON" else "COURIR",
                            color = if (isSprinting) Color(0xFF090D16) else Color.White,
                            fontSize = 12.sp,
                            fontWeight = FontWeight.ExtraBold
                        )
                    }
                    Button(
                        onClick = { MtaNativeBridge.nativeRwTriggerJump() },
                        shape = RoundedCornerShape(12.dp),
                        colors = ButtonDefaults.buttonColors(containerColor = Color(0xE610B981))
                    ) {
                        Text("SAUTER", color = Color(0xFF090D16), fontSize = 12.sp, fontWeight = FontWeight.ExtraBold)
                    }
                }
            } else {
                Row(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                    Button(
                        onClick = { verticalDir = if (verticalDir > 0.5f) 0f else 1f },
                        shape = RoundedCornerShape(10.dp),
                        colors = ButtonDefaults.buttonColors(
                            containerColor = if (verticalDir > 0.5f) Color(0xFF0EA5E9) else Color(0xCC1E293B)
                        )
                    ) {
                        Text("Monter +Z", color = Color.White, fontSize = 11.sp, fontWeight = FontWeight.Bold)
                    }
                    Button(
                        onClick = { verticalDir = if (verticalDir < -0.5f) 0f else -1f },
                        shape = RoundedCornerShape(10.dp),
                        colors = ButtonDefaults.buttonColors(
                            containerColor = if (verticalDir < -0.5f) Color(0xFF0EA5E9) else Color(0xCC1E293B)
                        )
                    ) {
                        Text("Descendre -Z", color = Color.White, fontSize = 11.sp, fontWeight = FontWeight.Bold)
                    }
                }
            }
        }

        // Overlay Roue Radiale Contextuelle -> émet de vrais PACKET_ID_LUA_EVENT vers mta-server64
        if (showRadialMenu) {
            val (wheelTitle, wheelSlices) = remember(radialTarget) {
                buildRadialSlicesForTarget(radialTarget)
            }
            Box(
                modifier = Modifier
                    .fillMaxSize()
                    .background(Color(0x8804070F)),
                contentAlignment = Alignment.Center
            ) {
                Column(
                    horizontalAlignment = Alignment.CenterHorizontally,
                    verticalArrangement = Arrangement.spacedBy(12.dp)
                ) {
                    RadialMenuOverlay(
                        title = wheelTitle,
                        slices = wheelSlices,
                        highlightedIndex = radialHighlight,
                        deadzoneRatio = 0.28f,
                        surfaceHex = "#CC101524",
                        primaryHex = "#38BDF8",
                        diameter = 260.dp,
                        onTouchVectorChanged = { dx, dy ->
                            radialHighlight = computeRadialHighlightIndex(
                                dxNorm = dx,
                                dyNorm = dy,
                                deadzoneRatio = 0.28f,
                                sliceCount = wheelSlices.size
                            )
                        },
                        onTouchReleased = {
                            val idx = radialHighlight
                            showRadialMenu = false
                            radialHighlight = -1
                            if (idx in wheelSlices.indices) {
                                dispatchRadialAction(wheelSlices[idx], radialTarget)
                            }
                        }
                    )

                    // Accès direct par tap rapide (pratique sur petit écran) + fermer
                    Row(horizontalArrangement = Arrangement.spacedBy(6.dp)) {
                        wheelSlices.forEach { slice ->
                            Button(
                                onClick = {
                                    showRadialMenu = false
                                    radialHighlight = -1
                                    dispatchRadialAction(slice, radialTarget)
                                },
                                contentPadding = PaddingValues(horizontal = 10.dp, vertical = 4.dp),
                                shape = RoundedCornerShape(8.dp),
                                colors = ButtonDefaults.buttonColors(containerColor = Color(0xDD1E293B))
                            ) {
                                Text(slice.label, color = Color.White, fontSize = 11.sp)
                            }
                        }
                        Button(
                            onClick = {
                                showRadialMenu = false
                                radialHighlight = -1
                            },
                            contentPadding = PaddingValues(horizontal = 10.dp, vertical = 4.dp),
                            shape = RoundedCornerShape(8.dp),
                            colors = ButtonDefaults.buttonColors(containerColor = Color(0xCCDC2626))
                        ) {
                            Text("Fermer", color = Color.White, fontSize = 11.sp)
                        }
                    }
                }
            }
        }
    }
}
