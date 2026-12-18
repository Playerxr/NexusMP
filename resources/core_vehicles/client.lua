-- core_vehicles/client.lua
-- Hooks visuels exécutés côté Client dans la sandbox Lua 5.4

nexus.onEvent("onClientVehicleToggleLock", function(sourceId, targetId, detail)
    nexus.log("Feedback client serrure véhicule #" .. tostring(targetId))
    return true
end)
