-- resources/freeroam_rp/client.lua
-- Hooks clients MTA-Blue exécutés dans la sandbox Lua 5.4 Android

addEventHandler("onClientVehicleDrive", root, function(_src, vehId, _detail)
    outputDebugString("Client entré au volant du véhicule #" .. tostring(vehId))
end)
