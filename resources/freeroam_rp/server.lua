-- resources/freeroam_rp/server.lua
-- Script Lua 5.4 utilisant l'API style MTA-Blue (addEvent, addEventHandler, addCommandHandler,
-- createVehicle, createMarker, setElementData, getElementData, outputChatBox, triggerClientEvent)

addEvent("onClientRequestSpawnVeh", true)

local gSpawnMarker = nil

local function onGamemodeStart()
    -- Marqueur 3D lumineux sur l'avenue principale (comme createMarker dans MTA)
    gSpawnMarker = createMarker(0.0, 12.0, 0.0, "cylinder", 1.8, 0, 229, 255)
    setElementData(gSpawnMarker, "label", "Point de Rassemblement Central")
    outputDebugString("Gamemode freeroam_rp démarré via meta.xml (Marker #" .. tostring(gSpawnMarker) .. ")")
end

addEventHandler("onResourceStart", root, function(_src, _dst, _detail)
    onGamemodeStart()
end)

addEventHandler("onPlayerJoin", root, function(playerId, _dst, playerName)
    outputChatBox("[NEXUS-MTA] Bienvenue " .. tostring(playerName) .. " ! Tapez /help ou approchez d'un véhicule.", playerId, 0, 229, 255)
    outputChatBox("[ASTUCE] Utilisez le joystick gauche, la caméra à droite et la roue radiale tactile.", playerId, 255, 196, 0)
end)

-- Commande MTA : /help
addCommandHandler("help", function(playerId, _cmd, _args)
    outputChatBox("=== Commandes MTA-Android ===", playerId, 0, 229, 255)
    outputChatBox("/veh [gt|police] - Faire apparaître un véhicule devant vous", playerId, 240, 244, 248)
    outputChatBox("/tp [x] [y] - Téléportation rapide sur la carte 3D", playerId, 240, 244, 248)
    outputChatBox("/money - Voir votre solde bancaire RP", playerId, 240, 244, 248)
    outputChatBox("/pos - Afficher vos coordonnées actuelles (x, y, z)", playerId, 240, 244, 248)
end)

-- Commande MTA : /veh [police|gt]
local function spawnPlayerVehicle(playerId, kind)
    local x, y, z = getElementPosition(playerId)
    if not x then return end
    local tag = (kind == "police") and "police_cruiser" or "sports_gt"
    local label = (kind == "police") and "Interceptor Patrouille" or "Cheetah Turbo GT"
    local veh = createVehicle(tag, x + 2.8, y + 2.2, z, label)
    setElementOwner(veh, playerId)
    setElementData(veh, "locked", "false")
    setElementData(veh, "engine", "off")
    outputChatBox("[GARAGE] Véhicule '" .. label .. "' (#" .. tostring(veh) .. ") livré à côté de vous !", playerId, 0, 230, 118)
end

addCommandHandler("veh", function(playerId, _cmd, arg)
    spawnPlayerVehicle(playerId, arg or "gt")
end)

addEventHandler("onClientRequestSpawnVeh", root, function(playerId, _dst, arg)
    spawnPlayerVehicle(playerId, arg or "gt")
end)

-- Commande MTA : /money
addCommandHandler("money", function(playerId, _cmd, _arg)
    local cash = getElementData(playerId, "cash") or "0"
    outputChatBox("[BANQUE] Votre solde actuel : $" .. tostring(cash), playerId, 0, 230, 118)
end)

-- Commande MTA : /pos
addCommandHandler("pos", function(playerId, _cmd, _arg)
    local x, y, z = getElementPosition(playerId)
    if x then
        outputChatBox(string.format("[GPS] Position : X=%.1f  Y=%.1f  Z=%.1f", x, y, z), playerId, 255, 196, 0)
    end
end)

-- Commande MTA : /tp x y
addCommandHandler("tp", function(playerId, _cmd, arg)
    if not arg or arg == "" then
        outputChatBox("Usage : /tp <x> <y> (ex: /tp 0 12)", playerId, 255, 196, 0)
        return
    end
    local sx, sy = string.match(arg, "^%s*([%-%.%d]+)%s+([%-%.%d]+)")
    local nx, ny = tonumber(sx), tonumber(sy)
    if not nx or not ny then
        outputChatBox("Coordonnées invalides. Exemple : /tp 0 12", playerId, 255, 59, 92)
        return
    end
    nx = math.max(-60, math.min(60, nx))
    ny = math.max(-60, math.min(60, ny))
    setElementPosition(playerId, nx, ny, 0.0)
    outputChatBox(string.format("[TP] Téléporté vers (%.1f, %.1f)", nx, ny), playerId, 0, 229, 255)
end)
