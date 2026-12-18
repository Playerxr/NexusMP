-- core_roleplay/server.lua
-- Logique Roleplay autoritaire (interactions sociales, menottage police, bâtiments, achats)

function greetPlayer(actorId, targetPlayerId)
    nexus.setState(actorId, "last_emote", "greet:" .. tostring(targetPlayerId))
    nexus.emitEvent("onPlayerGreeted", actorId, targetPlayerId, "wave")
    return true, "Vous avez salué le citoyen #" .. tostring(targetPlayerId), "emote_wave_neon"
end

function offerTrade(actorId, targetPlayerId)
    if nexus.getState(targetPlayerId, "cuffed") == "true" then
        return false, "Impossible d'échanger avec un joueur menotté", "feedback_denied_shake"
    end
    nexus.setState(targetPlayerId, "pending_trade_from", tostring(actorId))
    return true, "Invitation d'échange envoyée au joueur #" .. tostring(targetPlayerId), "toast_trade_request"
end

function toggleCuff(actorId, targetPlayerId)
    if not nexus.hasPermission(actorId, "police.cuff") then
        return false, "Action réservée aux forces de l'ordre", "feedback_denied_shake"
    end
    local cur = nexus.getState(targetPlayerId, "cuffed")
    local nextVal = (cur == "true") and "false" or "true"
    nexus.setState(targetPlayerId, "cuffed", nextVal)
    return true, (nextVal == "true") and "Individu menotté" or "Menottes retirées", "metallic_cuff_flash"
end

function enterBuilding(actorId, buildingId)
    if nexus.getState(buildingId, "open") ~= "true" then
        return false, "Ce bâtiment est actuellement fermé", "feedback_denied_shake"
    end
    nexus.setState(actorId, "inside_building", tostring(buildingId))
    return true, "Entrée dans le bâtiment #" .. tostring(buildingId), "fade_interior_portal"
end

function buyItem(actorId, buildingId)
    local cashStr = nexus.getState(actorId, "cash") or "0"
    local cash = tonumber(cashStr) or 0
    local price = 25
    if cash < price then
        return false, "Fonds insuffisants", "feedback_denied_shake"
    end
    nexus.setState(actorId, "cash", tostring(cash - price))
    nexus.setState(actorId, "last_purchase", "kit_ravitaillement")
    return true, "Achat effectué (-25$)", "cash_register_chime"
end

function playSelfEmote(actorId, _targetId)
    nexus.setState(actorId, "last_emote", "self_wave")
    return true, "Animation jouée", "anim_play_wave"
end
