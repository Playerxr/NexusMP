-- core_vehicles/server.lua
-- Exécuté dans la VM Lua 5.4 sandboxée côté Serveur Autoritaire

function inspectVehicle(actorId, vehicleId)
    local locked = nexus.getState(vehicleId, "locked") or "false"
    local engine = nexus.getState(vehicleId, "engine") or "off"
    local msg = string.format("Véhicule #%d [Serrure=%s, Moteur=%s]", vehicleId, locked, engine)
    return true, msg, "neon_cyan_scan"
end

function toggleLock(actorId, vehicleId)
    local owner = nexus.getOwner(vehicleId)
    local hasMaster = nexus.hasPermission(actorId, "police.master_key")
    if owner ~= actorId and not hasMaster then
        return false, "Vous ne possédez pas les clés de ce véhicule", "feedback_denied_shake"
    end

    local current = nexus.getState(vehicleId, "locked")
    local nextState = (current == "true") and "false" or "true"
    nexus.setState(vehicleId, "locked", nextState)

    if nextState == "true" then
        nexus.setState(vehicleId, "door_open", "false")
        nexus.emitEvent("onVehicleLockChanged", actorId, vehicleId, "locked")
        return true, "Véhicule verrouillé", "headlight_double_blink_lock"
    else
        nexus.emitEvent("onVehicleLockChanged", actorId, vehicleId, "unlocked")
        return true, "Véhicule déverrouillé", "headlight_single_blink_unlock"
    end
end

function toggleDoor(actorId, vehicleId)
    if nexus.getState(vehicleId, "locked") == "true" then
        return false, "Véhicule verrouillé", "feedback_denied_shake"
    end
    local open = nexus.getState(vehicleId, "door_open")
    local nextDoor = (open == "true") and "false" or "true"
    nexus.setState(vehicleId, "door_open", nextDoor)
    return true, (nextDoor == "true") and "Portière ouverte" or "Portière fermée", "door_latch_haptic"
end

function enterPassenger(actorId, vehicleId)
    if nexus.getState(vehicleId, "locked") == "true" then
        return false, "Impossible d'entrer : véhicule verrouillé", "feedback_denied_shake"
    end
    nexus.setState(actorId, "in_vehicle", tostring(vehicleId))
    nexus.setState(actorId, "seat", "passenger")
    return true, "Installé comme passager", "camera_transition_interior"
end

function driveVehicle(actorId, vehicleId)
    if nexus.getState(vehicleId, "locked") == "true" then
        return false, "Impossible de conduire : véhicule verrouillé", "feedback_denied_shake"
    end
    local currentDriver = nexus.getState(vehicleId, "driver_id")
    if currentDriver ~= nil and currentDriver ~= "" and currentDriver ~= "0" and currentDriver ~= tostring(actorId) then
        return false, "Le siège conducteur est déjà occupé", "feedback_denied_shake"
    end
    nexus.setState(vehicleId, "driver_id", tostring(actorId))
    nexus.setState(vehicleId, "engine", "on")
    nexus.setState(actorId, "in_vehicle", tostring(vehicleId))
    nexus.setState(actorId, "seat", "driver")
    nexus.emitEvent("onVehicleEngineStarted", actorId, vehicleId, "driver_entered")
    return true, "Moteur démarré — bonne route", "engine_ignition_rumble"
end
