-- core_roleplay/client.lua

nexus.onEvent("onClientPlayerGreet", function(sourceId, targetId, detail)
    nexus.log("Interaction sociale vers citoyen #" .. tostring(targetId))
    return true
end)
