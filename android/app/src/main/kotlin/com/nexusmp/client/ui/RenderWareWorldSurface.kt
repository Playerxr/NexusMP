package com.nexusmp.client.ui

import android.opengl.GLSurfaceView
import androidx.compose.foundation.background
import androidx.compose.foundation.gestures.detectDragGestures
import androidx.compose.foundation.layout.*
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material3.Button
import androidx.compose.material3.ButtonDefaults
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

private data class SanAndreasLandmark(
    val label: String,
    val x: Float,
    val y: Float,
    val z: Float,
    val yaw: Float
)

private val kSanAndreasLandmarks = listOf(
    SanAndreasLandmark("Grove St", 2495.0f, -1686.0f, 17.5f, 180.0f),
    SanAndreasLandmark("Downtown LS", 1481.0f, -1740.0f, 22.0f, 90.0f),
    SanAndreasLandmark("Santa Maria", 385.0f, -2028.0f, 14.0f, 180.0f),
    SanAndreasLandmark("San Fierro", -1982.0f, 138.0f, 34.0f, 0.0f),
    SanAndreasLandmark("Las Venturas", 2036.0f, 1343.0f, 18.0f, 90.0f)
)

/**
 * Vue OpenGL ES 3.0 plein écran pour le moteur RenderWare open-source (IMG/IDE/IPL/DFF/TexDB).
 * Rend uniquement les véritables fichiers San Andreas fournis/extraits par l'utilisateur.
 * Zéro cube provisoire / zéro asset propriétaire embarqué.
 */
@Composable
fun RenderWareWorldScreen(
    dataRootPath: String,
    onBack: () -> Unit
) {
    var statsJson by remember { mutableStateOf("{}") }
    var verticalDir by remember { mutableFloatStateOf(0f) }
    var joyX by remember { mutableFloatStateOf(0f) }
    var joyY by remember { mutableFloatStateOf(0f) }

    LaunchedEffect(joyX, joyY, verticalDir) {
        MtaNativeBridge.nativeRwSetMoveInput(joyX, joyY, verticalDir)
    }

    LaunchedEffect(Unit) {
        while (true) {
            runCatching {
                statsJson = MtaNativeBridge.nativeRwGetStatsJson()
            }
            delay(200L)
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
    val gpuMeshes = rend?.optInt("gpu_meshes", 0) ?: 0
    val gpuTex = rend?.optInt("gpu_textures", 0) ?: 0
    val camX = rend?.optDouble("cam_x", 2495.0) ?: 2495.0
    val camY = rend?.optDouble("cam_y", -1686.0) ?: -1686.0
    val camZ = rend?.optDouble("cam_z", 17.5) ?: 17.5
    val totalInst = streamer?.optInt("map_instances", 0) ?: 0
    val totalTexDb = streamer?.optInt("texdb_textures", 0) ?: 0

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

        // Zone tactile caméra (moitié droite de l'écran)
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

        // Bandeau HUD supérieur : vraie zone CZoneNames + télémétrie GPU RenderWare
        Row(
            modifier = Modifier
                .fillMaxWidth()
                .align(Alignment.TopCenter)
                .safeDrawingPadding()
                .padding(horizontal = 12.dp, vertical = 8.dp),
            horizontalArrangement = Arrangement.SpaceBetween,
            verticalAlignment = Alignment.CenterVertically
        ) {
            Column(
                modifier = Modifier
                    .background(Color(0xB8090D16), RoundedCornerShape(10.dp))
                    .padding(horizontal = 12.dp, vertical = 6.dp)
            ) {
                Text(
                    text = "$zoneName • $cityName (CZoneNames MTA)",
                    color = Color(0xFF38BDF8),
                    fontSize = 13.sp,
                    fontWeight = FontWeight.ExtraBold
                )
                Text(
                    text = "Pos (${camX.toInt()}, ${camY.toInt()}, ${camZ.toInt()}) • Obj $visible/$totalInst • $tris tris ($draws draws) • GPU $gpuMeshes DFF / $gpuTex/$totalTexDb Tex",
                    color = Color(0xFFE2E8F0),
                    fontSize = 10.sp
                )
            }

            Button(
                onClick = onBack,
                shape = RoundedCornerShape(10.dp),
                colors = ButtonDefaults.buttonColors(containerColor = Color(0xCCDC2626))
            ) {
                Text("Retour", color = Color.White, fontWeight = FontWeight.Bold, fontSize = 12.sp)
            }
        }

        // Barre de téléportation rapide San Andreas
        Row(
            modifier = Modifier
                .align(Alignment.TopEnd)
                .safeDrawingPadding()
                .padding(top = 56.dp, end = 12.dp),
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

        // Boutons d'altitude caméra (bas droite)
        Column(
            modifier = Modifier
                .align(Alignment.BottomEnd)
                .safeDrawingPadding()
                .padding(18.dp),
            verticalArrangement = Arrangement.spacedBy(8.dp),
            horizontalAlignment = Alignment.End
        ) {
            Text(
                text = "Glisser à droite : caméra • Racine : ${dataRootPath.takeLast(28)}",
                color = Color(0xFFCBD5E1),
                fontSize = 10.sp,
                modifier = Modifier
                    .background(Color(0x99090D16), RoundedCornerShape(6.dp))
                    .padding(horizontal = 8.dp, vertical = 4.dp)
            )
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
}
