package com.nexusmp.client.ui

import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.*
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.*
import androidx.compose.runtime.*
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp

data class ChatLineUi(val text: String, val color: Color)
data class InventoryItemUi(val id: String, val name: String, val qty: Int, val kg: Double)
data class EntitySummaryUi(val id: Long, val name: String, val type: String, val locked: Boolean)

/**
 * Multi-Server Launcher / Hub overlay (inspired by MTA Server Browser & Mobile SA Hub)
 * floating cleanly above the live rotating 3D city viewport.
 */
@Composable
fun ServerHubOverlay(
    onLaunchLocalProfile: (profileFileName: String, playerName: String, role: String) -> Unit,
    onConnectRemote: (host: String, port: Int, playerName: String, role: String) -> Unit,
    statusMessage: String
) {
    var playerName by remember { mutableStateOf("PlayerXR") }
    var selectedRole by remember { mutableStateOf("police") }
    var remoteHost by remember { mutableStateOf("192.168.1.10") }
    var remotePort by remember { mutableStateOf("7788") }
    var tabIndex by remember { mutableIntStateOf(0) }

    Box(
        modifier = Modifier
            .fillMaxSize()
            .background(Color(0x99060911))
            .safeDrawingPadding()
            .padding(16.dp),
        contentAlignment = Alignment.Center
    ) {
        Column(
            modifier = Modifier
                .widthIn(max = 640.dp)
                .fillMaxWidth()
                .background(Color(0xE80D1322), RoundedCornerShape(18.dp))
                .border(1.5.dp, Color(0x8800E5FF), RoundedCornerShape(18.dp))
                .padding(18.dp)
                .verticalScroll(rememberScrollState()),
            verticalArrangement = Arrangement.spacedBy(12.dp)
        ) {
            Row(
                modifier = Modifier.fillMaxWidth(),
                horizontalArrangement = Arrangement.SpaceBetween,
                verticalAlignment = Alignment.CenterVertically
            ) {
                Column {
                    Text(
                        text = "NEXUS-MTA ANDROID",
                        color = Color(0xFF00E5FF),
                        fontSize = 22.sp,
                        fontWeight = FontWeight.ExtraBold
                    )
                    Text(
                        text = "Moteur 3D OpenGL ES 3.2 • Lua 5.4 • meta.xml / acl.xml",
                        color = Color(0xFFB6C2D9),
                        fontSize = 11.sp
                    )
                }
                Row(horizontalArrangement = Arrangement.spacedBy(6.dp)) {
                    listOf("Serveurs", "IP Directe").forEachIndexed { idx, label ->
                        val active = tabIndex == idx
                        Box(
                            modifier = Modifier
                                .background(
                                    if (active) Color(0xFF00E5FF) else Color(0xFF1A2236),
                                    RoundedCornerShape(10.dp)
                                )
                                .clickable { tabIndex = idx }
                                .padding(horizontal = 12.dp, vertical = 6.dp)
                        ) {
                            Text(
                                text = label,
                                color = if (active) Color.Black else Color.White,
                                fontSize = 12.sp,
                                fontWeight = FontWeight.Bold
                            )
                        }
                    }
                }
            }

            // Player nickname & ACL role selector
            Row(
                modifier = Modifier.fillMaxWidth(),
                horizontalArrangement = Arrangement.spacedBy(10.dp),
                verticalAlignment = Alignment.CenterVertically
            ) {
                OutlinedTextField(
                    value = playerName,
                    onValueChange = { playerName = it.take(24) },
                    label = { Text("Pseudo", fontSize = 11.sp) },
                    singleLine = true,
                    modifier = Modifier.weight(1f),
                    colors = OutlinedTextFieldDefaults.colors(
                        focusedTextColor = Color.White,
                        unfocusedTextColor = Color.White,
                        focusedBorderColor = Color(0xFF00E5FF),
                        unfocusedBorderColor = Color(0xFF334155)
                    )
                )
                Column(verticalArrangement = Arrangement.spacedBy(4.dp)) {
                    Text("Groupe ACL", color = Color(0xFF94A3B8), fontSize = 10.sp)
                    Row(horizontalArrangement = Arrangement.spacedBy(6.dp)) {
                        listOf("civilian" to "Citoyen", "police" to "Police", "admin" to "Admin").forEach { (id, lbl) ->
                            val selected = selectedRole == id
                            Box(
                                modifier = Modifier
                                    .background(
                                        if (selected) Color(0xFFFF2A85) else Color(0xFF1B2438),
                                        RoundedCornerShape(8.dp)
                                    )
                                    .clickable { selectedRole = id }
                                    .padding(horizontal = 10.dp, vertical = 7.dp)
                            ) {
                                Text(lbl, color = Color.White, fontSize = 11.sp, fontWeight = FontWeight.Bold)
                            }
                        }
                    }
                }
            }

            if (tabIndex == 0) {
                // Server Card 1: Vice Miami MTA-RP
                ServerCard(
                    name = "Vice Miami MTA-RP (Serveur Local Embarqué)",
                    subtitle = "Néon Cyan/Rose • Minimap 2D • Économie • Commandes /veh /tp • Lua 5.4",
                    accent = Color(0xFF00E5FF),
                    badge = "LOCAL 0ms",
                    onPlay = {
                        onLaunchLocalProfile("vice_miami_rp.json", playerName.ifBlank { "PlayerXR" }, selectedRole)
                    }
                )
                // Server Card 2: Metro State Hardcore RP
                ServerCard(
                    name = "Metro State Hardcore RP (Serveur Local Embarqué)",
                    subtitle = "Ambre Tactique • Sans Minimap • Rayon 3m strict • Profil dynamique",
                    accent = Color(0xFFF59E0B),
                    badge = "HARDCORE",
                    onPlay = {
                        val roleForMetro = if (selectedRole == "police") "marshal" else if (selectedRole == "civilian") "resident" else selectedRole
                        onLaunchLocalProfile("metro_state_tactical.json", playerName.ifBlank { "PlayerXR" }, roleForMetro)
                    }
                )
            } else {
                Row(
                    modifier = Modifier.fillMaxWidth(),
                    horizontalArrangement = Arrangement.spacedBy(10.dp),
                    verticalAlignment = Alignment.CenterVertically
                ) {
                    OutlinedTextField(
                        value = remoteHost,
                        onValueChange = { remoteHost = it.trim() },
                        label = { Text("IP Serveur Linux / LAN") },
                        singleLine = true,
                        modifier = Modifier.weight(2f),
                        colors = OutlinedTextFieldDefaults.colors(
                            focusedTextColor = Color.White,
                            unfocusedTextColor = Color.White,
                            focusedBorderColor = Color(0xFF00E5FF),
                            unfocusedBorderColor = Color(0xFF334155)
                        )
                    )
                    OutlinedTextField(
                        value = remotePort,
                        onValueChange = { remotePort = it.filter { ch -> ch.isDigit() }.take(5) },
                        label = { Text("Port UDP") },
                        singleLine = true,
                        modifier = Modifier.weight(1f),
                        colors = OutlinedTextFieldDefaults.colors(
                            focusedTextColor = Color.White,
                            unfocusedTextColor = Color.White,
                            focusedBorderColor = Color(0xFF00E5FF),
                            unfocusedBorderColor = Color(0xFF334155)
                        )
                    )
                }
                Button(
                    onClick = {
                        onConnectRemote(
                            remoteHost,
                            remotePort.toIntOrNull() ?: 7788,
                            playerName.ifBlank { "PlayerXR" },
                            selectedRole
                        )
                    },
                    colors = ButtonDefaults.buttonColors(containerColor = Color(0xFF00E5FF)),
                    modifier = Modifier.fillMaxWidth()
                ) {
                    Text("REJOINDRE LE SERVEUR DISTANT", color = Color.Black, fontWeight = FontWeight.ExtraBold)
                }
            }

            if (statusMessage.isNotBlank()) {
                Text(text = statusMessage, color = Color(0xFFFFC400), fontSize = 12.sp)
            }
        }
    }
}

@Composable
private fun ServerCard(
    name: String,
    subtitle: String,
    accent: Color,
    badge: String,
    onPlay: () -> Unit
) {
    Row(
        modifier = Modifier
            .fillMaxWidth()
            .background(Color(0xFF151D30), RoundedCornerShape(12.dp))
            .border(1.dp, accent.copy(alpha = 0.55f), RoundedCornerShape(12.dp))
            .padding(12.dp),
        horizontalArrangement = Arrangement.SpaceBetween,
        verticalAlignment = Alignment.CenterVertically
    ) {
        Column(modifier = Modifier.weight(1f).padding(end = 10.dp)) {
            Row(verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                Text(name, color = Color.White, fontWeight = FontWeight.Bold, fontSize = 14.sp)
                Text(
                    badge,
                    color = Color.Black,
                    fontSize = 9.sp,
                    fontWeight = FontWeight.ExtraBold,
                    modifier = Modifier
                        .background(accent, RoundedCornerShape(5.dp))
                        .padding(horizontal = 6.dp, vertical = 2.dp)
                )
            }
            Text(subtitle, color = Color(0xFFA6B4CC), fontSize = 11.sp)
        }
        Button(
            onClick = onPlay,
            colors = ButtonDefaults.buttonColors(containerColor = accent),
            shape = RoundedCornerShape(10.dp)
        ) {
            Text("JOUER", color = Color.Black, fontWeight = FontWeight.ExtraBold)
        }
    }
}

/**
 * MTA-Blue Style Chat & Slash-Command Input Overlay (/veh, /tp, /help, /money, /pos)
 */
@Composable
fun MtaChatDialog(
    primaryColor: Color,
    onSend: (String) -> Unit,
    onDismiss: () -> Unit
) {
    var input by remember { mutableStateOf("") }
    Box(
        modifier = Modifier
            .fillMaxSize()
            .background(Color(0x77000000))
            .clickable { onDismiss() },
        contentAlignment = Alignment.Center
    ) {
        Column(
            modifier = Modifier
                .widthIn(max = 520.dp)
                .fillMaxWidth(0.90f)
                .background(Color(0xF0101625), RoundedCornerShape(14.dp))
                .border(1.dp, primaryColor, RoundedCornerShape(14.dp))
                .clickable(enabled = false) {}
                .padding(14.dp),
            verticalArrangement = Arrangement.spacedBy(10.dp)
        ) {
            Text("CHAT & COMMANDES LUA (MTA)", color = primaryColor, fontWeight = FontWeight.ExtraBold, fontSize = 13.sp)
            Row(horizontalArrangement = Arrangement.spacedBy(6.dp)) {
                listOf("/help", "/veh gt", "/veh police", "/money", "/tp 0 12").forEach { quickCmd ->
                    Box(
                        modifier = Modifier
                            .background(Color(0xFF1D2840), RoundedCornerShape(8.dp))
                            .clickable {
                                onSend(quickCmd)
                                onDismiss()
                            }
                            .padding(horizontal = 8.dp, vertical = 5.dp)
                    ) {
                        Text(quickCmd, color = Color.White, fontSize = 11.sp, fontWeight = FontWeight.Bold)
                    }
                }
            }
            Row(horizontalArrangement = Arrangement.spacedBy(8.dp), verticalAlignment = Alignment.CenterVertically) {
                OutlinedTextField(
                    value = input,
                    onValueChange = { input = it },
                    placeholder = { Text("Message RP ou /commande...", fontSize = 12.sp) },
                    singleLine = true,
                    modifier = Modifier.weight(1f),
                    colors = OutlinedTextFieldDefaults.colors(
                        focusedTextColor = Color.White,
                        unfocusedTextColor = Color.White,
                        focusedBorderColor = primaryColor
                    )
                )
                Button(
                    onClick = {
                        if (input.isNotBlank()) onSend(input.trim())
                        onDismiss()
                    },
                    colors = ButtonDefaults.buttonColors(containerColor = primaryColor)
                ) {
                    Text("ENVOYER", color = Color.Black, fontWeight = FontWeight.Bold)
                }
            }
        }
    }
}

/**
 * In-Game RP Smartphone Modal (Bank balance, Quick Garage via triggerServerEvent, Entities & Commands)
 */
@Composable
fun RpPhoneDialog(
    serverName: String,
    role: String,
    cash: String,
    entities: List<EntitySummaryUi>,
    primaryColor: Color,
    secondaryColor: Color,
    onSpawnVehicle: (kind: String) -> Unit,
    onRunCommand: (cmd: String) -> Unit,
    onClose: () -> Unit
) {
    Box(
        modifier = Modifier
            .fillMaxSize()
            .background(Color(0x88000000))
            .clickable { onClose() },
        contentAlignment = Alignment.Center
    ) {
        Column(
            modifier = Modifier
                .width(340.dp)
                .background(Color(0xF40C1220), RoundedCornerShape(24.dp))
                .border(2.dp, primaryColor, RoundedCornerShape(24.dp))
                .clickable(enabled = false) {}
                .padding(16.dp),
            verticalArrangement = Arrangement.spacedBy(10.dp)
        ) {
            Row(modifier = Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.SpaceBetween) {
                Text("NEXUS PHONE • $serverName", color = primaryColor, fontSize = 12.sp, fontWeight = FontWeight.ExtraBold)
                Text("✕", color = Color.White, fontWeight = FontWeight.Bold, modifier = Modifier.clickable { onClose() })
            }
            Row(
                modifier = Modifier
                    .fillMaxWidth()
                    .background(Color(0xFF162035), RoundedCornerShape(12.dp))
                    .padding(10.dp),
                horizontalArrangement = Arrangement.SpaceBetween
            ) {
                Column {
                    Text("Compte Banque RP", color = Color(0xFF94A3B8), fontSize = 10.sp)
                    Text("$ $cash", color = Color(0xFF00E676), fontSize = 18.sp, fontWeight = FontWeight.ExtraBold)
                }
                Column(horizontalAlignment = Alignment.End) {
                    Text("Rôle ACL", color = Color(0xFF94A3B8), fontSize = 10.sp)
                    Text(role.uppercase(), color = secondaryColor, fontSize = 13.sp, fontWeight = FontWeight.Bold)
                }
            }
            Text("Garage Rapide (triggerServerEvent Lua)", color = Color.White, fontSize = 12.sp, fontWeight = FontWeight.Bold)
            Row(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                Button(
                    onClick = { onSpawnVehicle("gt"); onClose() },
                    colors = ButtonDefaults.buttonColors(containerColor = primaryColor),
                    modifier = Modifier.weight(1f)
                ) {
                    Text("+ Cheetah GT", color = Color.Black, fontSize = 11.sp, fontWeight = FontWeight.Bold)
                }
                Button(
                    onClick = { onSpawnVehicle("police"); onClose() },
                    colors = ButtonDefaults.buttonColors(containerColor = secondaryColor),
                    modifier = Modifier.weight(1f)
                ) {
                    Text("+ Patrouille", color = Color.White, fontSize = 11.sp, fontWeight = FontWeight.Bold)
                }
            }
            Text("Véhicules & Lieux en jeu (${entities.size})", color = Color(0xFF94A3B8), fontSize = 11.sp)
            Column(
                modifier = Modifier.heightIn(max = 110.dp).verticalScroll(rememberScrollState()),
                verticalArrangement = Arrangement.spacedBy(4.dp)
            ) {
                entities.take(8).forEach { e ->
                    val tag = if (e.type == "vehicle") (if (e.locked) "🔒" else "🔓") else "📍"
                    Text("$tag ${e.name} (${e.type})", color = Color(0xFFE2E8F0), fontSize = 11.sp)
                }
            }
            Button(
                onClick = { onRunCommand("/tp 0 12"); onClose() },
                colors = ButtonDefaults.buttonColors(containerColor = Color(0xFF23304A)),
                modifier = Modifier.fillMaxWidth()
            ) {
                Text("GPS → Téléporter au Marqueur Central", color = Color.White, fontSize = 11.sp)
            }
        }
    }
}

/**
 * Grid Inventory Dialog synced with purchases & player ACL role
 */
@Composable
fun InventoryDialog(
    items: List<InventoryItemUi>,
    primaryColor: Color,
    onClose: () -> Unit
) {
    val totalKg = items.sumOf { it.kg * it.qty }
    Box(
        modifier = Modifier
            .fillMaxSize()
            .background(Color(0x88000000))
            .clickable { onClose() },
        contentAlignment = Alignment.Center
    ) {
        Column(
            modifier = Modifier
                .width(380.dp)
                .background(Color(0xF40E1526), RoundedCornerShape(18.dp))
                .border(1.5.dp, primaryColor, RoundedCornerShape(18.dp))
                .clickable(enabled = false) {}
                .padding(16.dp),
            verticalArrangement = Arrangement.spacedBy(10.dp)
        ) {
            Row(modifier = Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.SpaceBetween) {
                Text("INVENTAIRE RP (%.2f kg)".format(totalKg), color = primaryColor, fontWeight = FontWeight.ExtraBold, fontSize = 14.sp)
                Text("✕", color = Color.White, fontWeight = FontWeight.Bold, modifier = Modifier.clickable { onClose() })
            }
            items.forEach { item ->
                Row(
                    modifier = Modifier
                        .fillMaxWidth()
                        .background(Color(0xFF172136), RoundedCornerShape(10.dp))
                        .padding(horizontal = 12.dp, vertical = 9.dp),
                    horizontalArrangement = Arrangement.SpaceBetween
                ) {
                    Text(item.name, color = Color.White, fontSize = 12.sp, fontWeight = FontWeight.SemiBold)
                    Text("x${item.qty}", color = primaryColor, fontSize = 12.sp, fontWeight = FontWeight.ExtraBold)
                }
            }
        }
    }
}
