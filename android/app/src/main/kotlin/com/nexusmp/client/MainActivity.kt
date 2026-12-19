package com.nexusmp.client

import android.os.Build
import android.os.Bundle
import android.view.Display
import androidx.activity.ComponentActivity
import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.compose.setContent
import androidx.activity.result.contract.ActivityResultContracts
import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.*
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.Button
import androidx.compose.material3.ButtonDefaults
import androidx.compose.material3.LinearProgressIndicator
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedTextField
import androidx.compose.material3.Text
import androidx.compose.runtime.*
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.Brush
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import androidx.core.view.WindowCompat
import androidx.core.view.WindowInsetsCompat
import androidx.core.view.WindowInsetsControllerCompat
import com.nexusmp.client.bridge.MtaNativeBridge
import com.nexusmp.client.bridge.NexusNativeBridge
import com.nexusmp.client.data.DataTransferProgress
import com.nexusmp.client.data.GtaDataManager
import com.nexusmp.client.ui.*
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.Job
import kotlinx.coroutines.delay
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext
import org.json.JSONObject
import java.io.File

/**
 * Client Android MTA:SA (Reconstruction sur la véritable base upstream/mtasa-blue — GPLv3).
 *
 * - Zéro ville cubique / zéro rendu 3D fictif (nexus_gles_renderer & Game3DSurface supprimés).
 * - Charge libmta_android_core.so (véritables modules upstream/mtasa-blue : Shared/sdk,
 *   Shared/XML, vendor/lua 5.1, CZoneNames, OpenNetBitStream/CNet et contrat CGame).
 * - Conserve les prototypes UI mobiles découplés (joystick, roue radiale, HUD, profils
 *   multi-serveurs, téléphone, inventaire, chat) prêts à être branchés sur Client/mods/deathmatch.
 */
class MainActivity : ComponentActivity() {

    private lateinit var sandboxDataDir: File
    private lateinit var userGtaDataDir: File

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)

        WindowCompat.setDecorFitsSystemWindows(window, false)
        WindowInsetsControllerCompat(window, window.decorView).apply {
            hide(WindowInsetsCompat.Type.systemBars())
            systemBarsBehavior = WindowInsetsControllerCompat.BEHAVIOR_SHOW_TRANSIENT_BARS_BY_SWIPE
        }
        configurePreferredHighRefreshRate()

        sandboxDataDir = AssetExtractor.ensureExtracted(this)
        userGtaDataDir = File(getExternalFilesDir(null) ?: filesDir, "gtasa_user_data")

        val resourcesPath = File(sandboxDataDir, "resources").absolutePath
        NexusNativeBridge.nativeInit(resourcesPath)

        val mtaDiagnosticsJson = runCatching {
            MtaNativeBridge.nativeGetMtaPortDiagnosticsJson(userGtaDataDir.absolutePath)
        }.getOrElse { err ->
            "{\"error\":\"${err.message?.replace("\"", "'") ?: "JNI error"}\"}"
        }

        val autoOpen3d = intent?.getBooleanExtra("auto_open_3d", false) ?: false
        val autoSkin = intent?.getStringExtra("auto_skin") ?: "fam1"
        val autoWalk = intent?.getFloatExtra("auto_walk", 0f) ?: 0f
        val autoLandmarkIdx = intent?.getIntExtra("auto_landmark", -1) ?: -1

        setContent {
            MaterialTheme(colorScheme = androidx.compose.material3.darkColorScheme()) {
                MtaAndroidPortRoot(
                    sandboxDataDir = sandboxDataDir,
                    userGtaDataDir = userGtaDataDir,
                    initialMtaDiagJson = mtaDiagnosticsJson,
                    autoOpen3d = autoOpen3d,
                    autoSkin = autoSkin,
                    autoWalk = autoWalk,
                    autoLandmarkIdx = autoLandmarkIdx
                )
            }
        }
    }

    override fun onResume() {
        super.onResume()
        configurePreferredHighRefreshRate()
    }

    /**
     * Sélectionne le mode d'affichage haute fréquence natif (ex: 90 Hz / 120 Hz sur Redmi)
     * correspondant à la résolution physique courante, sans forcer de mode non supporté.
     */
    private fun configurePreferredHighRefreshRate() {
        runCatching {
            val activeDisplay: Display = if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.R) {
                display ?: return
            } else {
                @Suppress("DEPRECATION")
                windowManager.defaultDisplay ?: return
            }
            val currentMode = activeDisplay.mode ?: return
            val bestMode = activeDisplay.supportedModes
                .filter {
                    it.physicalWidth == currentMode.physicalWidth &&
                        it.physicalHeight == currentMode.physicalHeight &&
                        it.refreshRate <= 120.5f
                }
                .maxByOrNull { it.refreshRate }
                ?: return

            val lp = window.attributes
            if (lp.preferredDisplayModeId != bestMode.modeId || lp.preferredRefreshRate != bestMode.refreshRate) {
                lp.preferredDisplayModeId = bestMode.modeId
                lp.preferredRefreshRate = bestMode.refreshRate
                window.attributes = lp
            }
        }
    }

    override fun onDestroy() {
        MtaNativeBridge.nativeRwUnmount()
        MtaNativeBridge.nativeMtaDisconnect()
        NexusNativeBridge.nativeDisconnect()
        super.onDestroy()
    }
}

private enum class AppScreenMode {
    DIAGNOSTICS,
    RENDERWARE_WORLD,
    UI_PROTOTYPES
}

@Composable
fun MtaAndroidPortRoot(
    sandboxDataDir: File,
    userGtaDataDir: File,
    initialMtaDiagJson: String,
    autoOpen3d: Boolean = false,
    autoSkin: String = "fam1",
    autoWalk: Float = 0f,
    autoLandmarkIdx: Int = -1
) {
    var screenMode by remember { mutableStateOf(AppScreenMode.DIAGNOSTICS) }
    var mtaDiagJson by remember { mutableStateOf(initialMtaDiagJson) }

    LaunchedEffect(autoOpen3d) {
        if (autoOpen3d) {
            val mounted = withContext(Dispatchers.IO) {
                MtaNativeBridge.nativeRwMountUserData(userGtaDataDir.absolutePath)
            }
            if (mounted) {
                screenMode = AppScreenMode.RENDERWARE_WORLD
            }
        }
    }

    when (screenMode) {
        AppScreenMode.DIAGNOSTICS -> {
            MtaPortDiagnosticScreen(
                diagJson = mtaDiagJson,
                userGtaDataDir = userGtaDataDir,
                onRefresh = {
                    mtaDiagJson = runCatching {
                        MtaNativeBridge.nativeGetMtaPortDiagnosticsJson(userGtaDataDir.absolutePath)
                    }.getOrElse { "{\"error\":\"${it.message}\"}" }
                },
                onOpenRenderWareWorld = { screenMode = AppScreenMode.RENDERWARE_WORLD },
                onOpenUiPrototypes = { screenMode = AppScreenMode.UI_PROTOTYPES }
            )
        }
        AppScreenMode.RENDERWARE_WORLD -> {
            RenderWareWorldScreen(
                dataRootPath = userGtaDataDir.absolutePath,
                initialSkin = autoSkin,
                initialAutoWalk = autoWalk,
                initialLandmarkIdx = autoLandmarkIdx,
                onBack = { screenMode = AppScreenMode.DIAGNOSTICS }
            )
        }
        AppScreenMode.UI_PROTOTYPES -> {
            DecoupledUiPrototypeShell(
                sandboxDataDir = sandboxDataDir,
                onBackToDiagnostics = {
                    NexusNativeBridge.nativeDisconnect()
                    screenMode = AppScreenMode.DIAGNOSTICS
                }
            )
        }
    }
}

@Composable
private fun MtaPortDiagnosticScreen(
    diagJson: String,
    userGtaDataDir: File,
    onRefresh: () -> Unit,
    onOpenRenderWareWorld: () -> Unit,
    onOpenUiPrototypes: () -> Unit
) {
    val context = LocalContext.current
    val scope = rememberCoroutineScope()
    val userGtaDataPath = userGtaDataDir.absolutePath

    var archiveUrl by remember { mutableStateOf("") }
    var transferProgress by remember { mutableStateOf(DataTransferProgress()) }
    var activeTransferJob by remember { mutableStateOf<Job?>(null) }
    var rwMountStatus by remember { mutableStateOf("") }
    val localZipDetected = remember(diagJson, transferProgress.phase) {
        GtaDataManager.findLocalBundledZip(userGtaDataDir)
    }

    val zipPickerLauncher = rememberLauncherForActivityResult(
        contract = ActivityResultContracts.OpenDocument()
    ) { uri ->
        if (uri != null && !transferProgress.isRunning) {
            activeTransferJob = scope.launch {
                val res = GtaDataManager.importAndExtractUri(context, uri, userGtaDataDir) { prog ->
                    transferProgress = prog
                }
                if (res.isSuccess) {
                    onRefresh()
                }
            }
        }
    }
    val obj = remember(diagJson) { runCatching { JSONObject(diagJson) }.getOrNull() }
    val mtaVer = obj?.optString("mta_version", "inconnu") ?: "erreur"
    val arch = obj?.optString("target_arch", "inconnu") ?: "inconnu"
    val bsVer = obj?.optInt("bitstream_version", 0) ?: 0
    val xmlOk = obj?.optBoolean("xml_engine_ok", false) ?: false
    val luaOk = obj?.optBoolean("lua51_vm_ok", false) ?: false
    val zonesOk = obj?.optBoolean("zone_names_ok", false) ?: false
    val sampleZone = obj?.optString("sample_zone", "-") ?: "-"
    val sampleCity = obj?.optString("sample_city", "-") ?: "-"
    val syncOk = obj?.optBoolean("sync_structures_ok", false) ?: false
    val cgameBound = obj?.optBoolean("cgame_interface_bound", false) ?: false
    val rwReady = obj?.optBoolean("renderware_backend_implemented", false) ?: false
    val subImpl = obj?.optInt("cgame_subsystems_implemented", 0) ?: 0
    val subTotal = obj?.optInt("cgame_subsystems_total", 44) ?: 44
    val userData = obj?.optJSONObject("user_game_data")
    val userDataReady = userData?.optBoolean("ready", false) ?: false

    // Session protocole réseau MTA:SA réel (PACKET_ID_PLAYER_JOIN -> SERVER_JOINEDGAME)
    var mtaHost by remember { mutableStateOf("127.0.0.1") }
    var mtaPortStr by remember { mutableStateOf("22003") }
    var mtaNick by remember { mutableStateOf("AndroidPlayer") }
    var mtaCmd by remember { mutableStateOf("pingmta") }
    var sessionJson by remember { mutableStateOf("{\"status\":\"DISCONNECTED\"}") }

    LaunchedEffect(Unit) {
        while (true) {
            runCatching {
                MtaNativeBridge.nativeMtaPulse()
                sessionJson = MtaNativeBridge.nativeMtaGetSessionSnapshotJson()
            }
            delay(50L)
        }
    }

    val sess = remember(sessionJson) { runCatching { JSONObject(sessionJson) }.getOrNull() }
    val sessStatus = sess?.optString("status", "DISCONNECTED") ?: "DISCONNECTED"
    val sessServerName = sess?.optString("server_name", "") ?: ""
    val sessLocalId = sess?.optLong("local_player_id", -1L) ?: -1L
    val sessRootId = sess?.optLong("root_element_id", -1L) ?: -1L
    val sessPktsRx = sess?.optLong("packets_received", 0L) ?: 0L
    val sessReason = sess?.optString("disconnect_reason", "") ?: ""
    val sessResources = remember(sessionJson) {
        buildList {
            val arr = sess?.optJSONArray("resources")
            if (arr != null) {
                for (i in 0 until arr.length()) add(arr.getJSONObject(i).optString("name"))
            }
        }
    }
    val sessChat = remember(sessionJson) {
        buildList {
            val arr = sess?.optJSONArray("chat")
            if (arr != null) {
                for (i in 0 until arr.length()) add(arr.getJSONObject(i).optString("text"))
            }
        }
    }

    Box(
        modifier = Modifier
            .fillMaxSize()
            .background(
                Brush.verticalGradient(
                    listOf(Color(0xFF0A0F1C), Color(0xFF111827), Color(0xFF090D16))
                )
            )
            .safeDrawingPadding()
            .padding(16.dp)
    ) {
        Column(
            modifier = Modifier
                .fillMaxSize()
                .verticalScroll(rememberScrollState()),
            verticalArrangement = Arrangement.spacedBy(10.dp)
        ) {
            Text(
                text = "PORTAGE ANDROID MTA:SA — BASE RÉELLE upstream/mtasa-blue (GPLv3)",
                color = Color(0xFF38BDF8),
                fontSize = 15.sp,
                fontWeight = FontWeight.ExtraBold
            )
            Text(
                text = "Build natif de diagnostic : aucun moteur cubique fictif. " +
                    "Exécution directe de libmta_android_core.so ($mtaVer • $arch • BitStream v$bsVer).",
                color = Color(0xFFCBD5E1),
                fontSize = 12.sp
            )

            Row(
                modifier = Modifier.fillMaxWidth(),
                horizontalArrangement = Arrangement.spacedBy(10.dp)
            ) {
                DiagnosticCard(
                    title = "Modules réels upstream/mtasa-blue",
                    modifier = Modifier.weight(1f),
                    lines = listOf(
                        "${statusMark(xmlOk)} Shared/XML + TinyXML-2 (CXML)",
                        "${statusMark(luaOk)} vendor/lua 5.1.5 (VM Lua MTA)",
                        "${statusMark(zonesOk)} CZoneNames R-Tree ($sampleZone, $sampleCity)",
                        "${statusMark(syncOk)} SyncStructures.h + OpenNetBitStream",
                        "${statusMark(cgameBound)} Contrat Client/sdk/game/CGame.h compilé ARM64"
                    )
                )
                DiagnosticCard(
                    title = "État du backend 3D & Données locales",
                    modifier = Modifier.weight(1f),
                    lines = listOf(
                        "${statusMark(rwReady)} Backend RenderWare CGame ($subImpl/$subTotal sous-systèmes)",
                        "${statusMark(userDataReady)} Données GTA:SA fournies par l'utilisateur",
                        "Dossier externe attendu (non embarqué) :",
                        userGtaDataPath,
                        "Zéro ressource propriétaire Rockstar/Mobile SA dans l'APK."
                    )
                )
            }

            Row(horizontalArrangement = Arrangement.spacedBy(10.dp)) {
                Button(
                    onClick = onRefresh,
                    shape = RoundedCornerShape(10.dp),
                    colors = ButtonDefaults.buttonColors(containerColor = Color(0xFF0EA5E9))
                ) {
                    Text("Relancer le diagnostic natif MTA", color = Color.Black, fontWeight = FontWeight.Bold, fontSize = 12.sp)
                }
                Button(
                    onClick = onOpenUiPrototypes,
                    shape = RoundedCornerShape(10.dp),
                    colors = ButtonDefaults.buttonColors(containerColor = Color(0xFF334155))
                ) {
                    Text("Tester les prototypes UI mobiles (découplés)", color = Color.White, fontWeight = FontWeight.Bold, fontSize = 12.sp)
                }
            }

            // Carte données locales GTA:SA (extraction ZIP, téléchargement auto configurable, lancement RenderWare 3D)
            Column(
                modifier = Modifier
                    .fillMaxWidth()
                    .background(Color(0xCC111827), RoundedCornerShape(12.dp))
                    .border(
                        1.dp,
                        if (userDataReady) Color(0xFF22C55E) else Color(0xFFF59E0B),
                        RoundedCornerShape(12.dp)
                    )
                    .padding(12.dp),
                verticalArrangement = Arrangement.spacedBy(8.dp)
            ) {
                Text(
                    text = "Moteur RenderWare 3D OpenGL ES 3.0 & Extraction / Téléchargement Auto des données utilisateur",
                    color = if (userDataReady) Color(0xFF4ADE80) else Color(0xFFFBBF24),
                    fontSize = 12.sp,
                    fontWeight = FontWeight.ExtraBold
                )
                Row(
                    modifier = Modifier.fillMaxWidth(),
                    horizontalArrangement = Arrangement.spacedBy(8.dp),
                    verticalAlignment = Alignment.CenterVertically
                ) {
                    Button(
                        enabled = !transferProgress.isRunning,
                        onClick = { zipPickerLauncher.launch(arrayOf("application/zip", "application/octet-stream", "*/*")) },
                        shape = RoundedCornerShape(10.dp),
                        colors = ButtonDefaults.buttonColors(containerColor = Color(0xFF6366F1))
                    ) {
                        Text("Importer & extraire files.zip", color = Color.White, fontWeight = FontWeight.Bold, fontSize = 11.sp)
                    }
                    if (localZipDetected != null) {
                        Button(
                            enabled = !transferProgress.isRunning,
                            onClick = {
                                activeTransferJob = scope.launch {
                                    val res = GtaDataManager.extractLocalZipFile(localZipDetected, userGtaDataDir) { prog ->
                                        transferProgress = prog
                                    }
                                    if (res.isSuccess) onRefresh()
                                }
                            },
                            shape = RoundedCornerShape(10.dp),
                            colors = ButtonDefaults.buttonColors(containerColor = Color(0xFF14B8A6))
                        ) {
                            Text("Extraire ${localZipDetected.name} détecté", color = Color.Black, fontWeight = FontWeight.Bold, fontSize = 11.sp)
                        }
                    }
                    Button(
                        enabled = userDataReady && !transferProgress.isRunning,
                        onClick = {
                            scope.launch {
                                rwMountStatus = "Montage des archives IMG/IDE/IPL/TexDB..."
                                val mounted = withContext(Dispatchers.IO) {
                                    MtaNativeBridge.nativeRwMountUserData(userGtaDataDir.absolutePath)
                                }
                                if (mounted) {
                                    rwMountStatus = ""
                                    onOpenRenderWareWorld()
                                } else {
                                    rwMountStatus = "Échec montage RenderWare : vérifiez data/gta.dat et texdb/gta3.img."
                                }
                            }
                        },
                        shape = RoundedCornerShape(10.dp),
                        colors = ButtonDefaults.buttonColors(
                            containerColor = if (userDataReady) Color(0xFF22C55E) else Color(0xFF475569)
                        )
                    ) {
                        Text("Ouvrir le monde 3D RenderWare", color = Color.Black, fontWeight = FontWeight.Bold, fontSize = 11.sp)
                    }
                }

                // Téléchargement auto + extraction depuis une URL utilisateur / serveur LAN
                Row(
                    modifier = Modifier.fillMaxWidth(),
                    horizontalArrangement = Arrangement.spacedBy(8.dp),
                    verticalAlignment = Alignment.CenterVertically
                ) {
                    OutlinedTextField(
                        value = archiveUrl,
                        onValueChange = { archiveUrl = it },
                        label = { Text("URL archive .zip (ex: http://IP_PC:8080/files.zip ou serveur)", fontSize = 10.sp) },
                        singleLine = true,
                        modifier = Modifier.weight(1f)
                    )
                    if (!transferProgress.isRunning) {
                        Button(
                            enabled = archiveUrl.isNotBlank(),
                            onClick = {
                                activeTransferJob = scope.launch {
                                    val res = GtaDataManager.downloadAndExtractArchive(archiveUrl, userGtaDataDir) { prog ->
                                        transferProgress = prog
                                    }
                                    if (res.isSuccess) {
                                        onRefresh()
                                    }
                                }
                            },
                            shape = RoundedCornerShape(10.dp),
                            colors = ButtonDefaults.buttonColors(containerColor = Color(0xFF0EA5E9))
                        ) {
                            Text("Télécharger & Extraire", color = Color.Black, fontWeight = FontWeight.Bold, fontSize = 11.sp)
                        }
                    } else {
                        Button(
                            onClick = {
                                activeTransferJob?.cancel()
                                activeTransferJob = null
                                transferProgress = DataTransferProgress(
                                    phase = "ANNULE",
                                    message = "Opération annulée par l'utilisateur."
                                )
                            },
                            shape = RoundedCornerShape(10.dp),
                            colors = ButtonDefaults.buttonColors(containerColor = Color(0xFFEF4444))
                        ) {
                            Text("Annuler", color = Color.White, fontWeight = FontWeight.Bold, fontSize = 11.sp)
                        }
                    }
                }

                if (transferProgress.isRunning) {
                    if (transferProgress.progressFraction >= 0f) {
                        LinearProgressIndicator(
                            progress = { transferProgress.progressFraction },
                            modifier = Modifier.fillMaxWidth()
                        )
                    } else {
                        LinearProgressIndicator(modifier = Modifier.fillMaxWidth())
                    }
                }
                if (transferProgress.message.isNotBlank()) {
                    Text(
                        text = "[${transferProgress.phase}] ${transferProgress.message}",
                        color = if (transferProgress.isError) Color(0xFFFCA5A5) else Color(0xFF93C5FD),
                        fontSize = 11.sp
                    )
                }
                if (rwMountStatus.isNotBlank()) {
                    Text(text = rwMountStatus, color = Color(0xFFFDE047), fontSize = 11.sp)
                }
            }

            // Carte de connexion réelle au protocole MTA:SA (mta-server64 + net.so open-source)
            Column(
                modifier = Modifier
                    .fillMaxWidth()
                    .background(Color(0xCC111827), RoundedCornerShape(12.dp))
                    .border(1.dp, Color(0xFF0EA5E9), RoundedCornerShape(12.dp))
                    .padding(12.dp),
                verticalArrangement = Arrangement.spacedBy(8.dp)
            ) {
                Text(
                    text = "Client Protocole Réel MTA:SA (mta-server64 + net.so) — État : $sessStatus",
                    color = if (sessStatus == "JOINED") Color(0xFF4ADE80) else Color(0xFF38BDF8),
                    fontSize = 12.sp,
                    fontWeight = FontWeight.ExtraBold
                )
                Row(
                    modifier = Modifier.fillMaxWidth(),
                    horizontalArrangement = Arrangement.spacedBy(8.dp),
                    verticalAlignment = Alignment.CenterVertically
                ) {
                    OutlinedTextField(
                        value = mtaHost,
                        onValueChange = { mtaHost = it },
                        label = { Text("Hôte IP", fontSize = 10.sp) },
                        singleLine = true,
                        modifier = Modifier.weight(1.2f)
                    )
                    OutlinedTextField(
                        value = mtaPortStr,
                        onValueChange = { mtaPortStr = it },
                        label = { Text("Port", fontSize = 10.sp) },
                        singleLine = true,
                        modifier = Modifier.weight(0.7f)
                    )
                    OutlinedTextField(
                        value = mtaNick,
                        onValueChange = { mtaNick = it },
                        label = { Text("Pseudo", fontSize = 10.sp) },
                        singleLine = true,
                        modifier = Modifier.weight(1f)
                    )
                    if (sessStatus == "DISCONNECTED") {
                        Button(
                            onClick = {
                                val p = mtaPortStr.toIntOrNull() ?: 22003
                                MtaNativeBridge.nativeMtaConnect(mtaHost.trim(), p, mtaNick.trim(), "")
                            },
                            shape = RoundedCornerShape(10.dp),
                            colors = ButtonDefaults.buttonColors(containerColor = Color(0xFF22C55E))
                        ) {
                            Text("Connecter", color = Color.Black, fontWeight = FontWeight.Bold, fontSize = 11.sp)
                        }
                    } else {
                        Button(
                            onClick = { MtaNativeBridge.nativeMtaDisconnect() },
                            shape = RoundedCornerShape(10.dp),
                            colors = ButtonDefaults.buttonColors(containerColor = Color(0xFFEF4444))
                        ) {
                            Text("Déconnecter", color = Color.White, fontWeight = FontWeight.Bold, fontSize = 11.sp)
                        }
                    }
                }
                Text(
                    text = "Serveur: '${sessServerName.ifEmpty { "-" }}' • LocalID=${if (sessLocalId < 0L || sessLocalId == 4294967295L) "-" else sessLocalId.toString()} • RootID=${if (sessRootId < 0L || sessRootId == 4294967295L) "-" else sessRootId.toString()} • Paquets RX=$sessPktsRx • Ressources: ${if (sessResources.isEmpty()) "-" else sessResources.joinToString()}",
                    color = Color(0xFFCBD5E1),
                    fontSize = 11.sp
                )
                if (sessReason.isNotBlank()) {
                    Text(text = sessReason, color = Color(0xFFFCA5A5), fontSize = 11.sp)
                }
                if (sessStatus == "JOINED") {
                    Row(
                        modifier = Modifier.fillMaxWidth(),
                        horizontalArrangement = Arrangement.spacedBy(8.dp),
                        verticalAlignment = Alignment.CenterVertically
                    ) {
                        OutlinedTextField(
                            value = mtaCmd,
                            onValueChange = { mtaCmd = it },
                            label = { Text("Commande MTA (PACKET_ID_COMMAND)", fontSize = 10.sp) },
                            singleLine = true,
                            modifier = Modifier.weight(1f)
                        )
                        Button(
                            onClick = {
                                if (mtaCmd.isNotBlank()) {
                                    MtaNativeBridge.nativeMtaSendCommand(mtaCmd)
                                }
                            },
                            shape = RoundedCornerShape(10.dp),
                            colors = ButtonDefaults.buttonColors(containerColor = Color(0xFF0EA5E9))
                        ) {
                            Text("Envoyer", color = Color.Black, fontWeight = FontWeight.Bold, fontSize = 11.sp)
                        }
                    }
                }
                if (sessChat.isNotEmpty()) {
                    Column(verticalArrangement = Arrangement.spacedBy(2.dp)) {
                        sessChat.takeLast(4).forEach { msg ->
                            Text(text = msg, color = Color(0xFFE2E8F0), fontSize = 11.sp)
                        }
                    }
                }
            }
        }
    }
}

private fun statusMark(ok: Boolean): String = if (ok) "[OK]" else "[EN ATTENTE]"

@Composable
private fun DiagnosticCard(
    title: String,
    lines: List<String>,
    modifier: Modifier = Modifier
) {
    Column(
        modifier = modifier
            .background(Color(0xCC111827), RoundedCornerShape(12.dp))
            .border(1.dp, Color(0xFF334155), RoundedCornerShape(12.dp))
            .padding(12.dp),
        verticalArrangement = Arrangement.spacedBy(4.dp)
    ) {
        Text(text = title, color = Color(0xFFF8FAFC), fontSize = 12.sp, fontWeight = FontWeight.Bold)
        lines.forEach { line ->
            val color = when {
                line.startsWith("[OK]") -> Color(0xFF4ADE80)
                line.startsWith("[EN ATTENTE]") -> Color(0xFFFBBF24)
                else -> Color(0xFF94A3B8)
            }
            Text(text = line, color = color, fontSize = 11.sp, lineHeight = 14.sp)
        }
    }
}

@Composable
private fun DecoupledUiPrototypeShell(
    sandboxDataDir: File,
    onBackToDiagnostics: () -> Unit
) {
    var snapshotJson by remember { mutableStateOf("{\"connected\":false}") }
    var hubStatus by remember { mutableStateOf("") }

    var joyX by remember { mutableFloatStateOf(0f) }
    var joyY by remember { mutableFloatStateOf(0f) }
    var camYaw by remember { mutableFloatStateOf(0f) }
    var camPitch by remember { mutableFloatStateOf(0.34f) }
    var isSprinting by remember { mutableStateOf(false) }

    var showChatDialog by remember { mutableStateOf(false) }
    var showPhoneDialog by remember { mutableStateOf(false) }
    var showInventoryDialog by remember { mutableStateOf(false) }

    LaunchedEffect(Unit) {
        while (true) {
            NexusNativeBridge.nativeTick(1f / 60f, joyX, joyY, camYaw, camPitch, isSprinting)
            snapshotJson = NexusNativeBridge.nativeGetUiSnapshotJson()
            delay(16L)
        }
    }

    val root = remember(snapshotJson) { JSONObject(snapshotJson) }
    val connected = root.optBoolean("connected", false)
    val serverName = root.optString("server_name", "Prototypes UI Multi-Serveurs")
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
                            color = Color(o.optInt("r", 240), o.optInt("g", 244), o.optInt("b", 248))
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

    // Fond neutre de banc d'essai (aucune ville cubique 3D fictive)
    Box(
        modifier = Modifier
            .fillMaxSize()
            .background(Color(0xFF0B1120))
    ) {
        if (!connected) {
            Column(
                modifier = Modifier
                    .fillMaxSize()
                    .safeDrawingPadding()
                    .padding(10.dp),
                verticalArrangement = Arrangement.spacedBy(8.dp)
            ) {
                Row(
                    modifier = Modifier.fillMaxWidth(),
                    horizontalArrangement = Arrangement.SpaceBetween,
                    verticalAlignment = Alignment.CenterVertically
                ) {
                    Text(
                        text = "BANC D'ESSAI PROTOTYPES UI DÉCOUPLÉS (sans moteur 3D cubique)",
                        color = Color(0xFFFBBF24),
                        fontSize = 11.sp,
                        fontWeight = FontWeight.Bold
                    )
                    HudChip("Retour Diagnostic MTA", Color(0xFF38BDF8), onBackToDiagnostics)
                }
                ServerHubOverlay(
                    statusMessage = hubStatus,
                    onLaunchLocalProfile = { profileFile, nick, roleToken ->
                        val profPath = File(sandboxDataDir, "profiles/$profileFile").absolutePath
                        val resDir = File(sandboxDataDir, "resources").absolutePath
                        val ok = NexusNativeBridge.nativeStartLocalServerAndConnect(profPath, resDir, nick, roleToken)
                        hubStatus = if (ok) "" else "Échec du démarrage du profil UI ($profileFile)"
                    },
                    onConnectRemote = { host, port, nick, roleToken ->
                        val ok = NexusNativeBridge.nativeConnect(host, port, nick, roleToken)
                        hubStatus = if (ok) "Connexion UDP envoyée vers $host:$port..." else "Impossible d'ouvrir la socket UDP"
                    }
                )
            }
        } else {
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

            // Bandeau central honnête indiquant l'absence de rendu 3D tant que RenderWare n'est pas relié
            Column(
                modifier = Modifier.align(Alignment.Center),
                horizontalAlignment = Alignment.CenterHorizontally
            ) {
                Text(
                    text = "PROTOTYPE UI MOBILE (HORS MOTEUR 3D)",
                    color = Color(0xFF64748B),
                    fontSize = 13.sp,
                    fontWeight = FontWeight.Bold
                )
                Text(
                    text = "En attente du backend RenderWare CGame • Position (${playerX.toInt()}, ${playerY.toInt()})",
                    color = Color(0xFF475569),
                    fontSize = 11.sp
                )
            }

            Box(
                modifier = Modifier
                    .fillMaxSize()
                    .safeDrawingPadding()
                    .padding(12.dp)
            ) {
                Column(
                    modifier = Modifier.align(Alignment.TopStart),
                    verticalArrangement = Arrangement.spacedBy(6.dp)
                ) {
                    Row(horizontalArrangement = Arrangement.spacedBy(8.dp), verticalAlignment = Alignment.Top) {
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
                        if (featPhone) HudChip("Tel", primaryColor) { showPhoneDialog = true }
                        if (featInventory) HudChip("Sac", secondaryColor) { showInventoryDialog = true }
                        HudChip("Diagnostic MTA", Color(0xFF38BDF8), onBackToDiagnostics)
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

                Box(modifier = Modifier.align(Alignment.BottomStart).padding(start = 6.dp, bottom = 6.dp)) {
                    VirtualJoystick(
                        accentColor = primaryColor,
                        onVectorChanged = { x, y ->
                            joyX = x
                            joyY = y
                        }
                    )
                }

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
