#include "nexus/config/server_profile.hpp"

#include <cctype>
#include <fstream>
#include <functional>
#include <sstream>
#include <unordered_set>

namespace nexus::config {

namespace {

HudWidgetConfig parseWidget(const JsonValue& obj, bool defaultEnabled, const std::string& defaultAnchor) {
    if (!obj.isObject()) {
        return HudWidgetConfig{defaultEnabled, defaultAnchor};
    }
    HudWidgetConfig w{};
    w.enabled = obj.get("enabled").asBool(defaultEnabled);
    w.anchor = obj.get("anchor").asStringOr(defaultAnchor);
    return w;
}

} // namespace

core::Result<ServerProfile> ServerProfile::fromFile(const std::string& filePath) {
    std::ifstream ifs(filePath, std::ios::binary);
    if (!ifs) {
        return core::Result<ServerProfile>::failure("Cannot open profile file: " + filePath);
    }
    std::ostringstream oss;
    oss << ifs.rdbuf();
    return fromJsonString(oss.str());
}

core::Result<ServerProfile> ServerProfile::fromJsonString(const std::string& jsonText) {
    auto parsed = JsonValue::parse(jsonText);
    if (!parsed.ok) {
        return core::Result<ServerProfile>::failure("Profile JSON parse error: " + parsed.error);
    }
    const JsonValue& root = parsed.value;
    if (!root.isObject()) {
        return core::Result<ServerProfile>::failure("Profile root must be a JSON object");
    }

    ServerProfile p{};
    p.rawJson = jsonText;
    p.schemaVersion = root.get("schema_version").asStringOr("");
    p.profileVersion = root.get("profile_version").asStringOr("1.0.0");

    const JsonValue& idObj = root.get("identity");
    p.identity.serverId = idObj.get("server_id").asStringOr("");
    p.identity.name = idObj.get("name").asStringOr("");
    p.identity.tagline = idObj.get("tagline").asStringOr("");
    p.identity.logoAsset = idObj.get("logo_asset").asStringOr("");
    p.identity.locale = idObj.get("locale").asStringOr("fr-FR");

    const JsonValue& th = root.get("theme");
    if (th.isObject()) {
        p.theme.primaryColor = th.get("primary_color").asStringOr(p.theme.primaryColor);
        p.theme.secondaryColor = th.get("secondary_color").asStringOr(p.theme.secondaryColor);
        p.theme.accentColor = th.get("accent_color").asStringOr(p.theme.accentColor);
        p.theme.surfaceColor = th.get("surface_color").asStringOr(p.theme.surfaceColor);
        p.theme.textColor = th.get("text_color").asStringOr(p.theme.textColor);
        p.theme.dangerColor = th.get("danger_color").asStringOr(p.theme.dangerColor);
        p.theme.successColor = th.get("success_color").asStringOr(p.theme.successColor);
        p.theme.headingFont = th.get("heading_font").asStringOr(p.theme.headingFont);
        p.theme.bodyFont = th.get("body_font").asStringOr(p.theme.bodyFont);
        p.theme.uiScale = th.get("ui_scale").asFloat(p.theme.uiScale);
        p.theme.cornerRadiusDp = th.get("corner_radius_dp").asFloat(p.theme.cornerRadiusDp);
    }

    const JsonValue& hudObj = root.get("hud");
    if (hudObj.isObject()) {
        p.hud.minimap = parseWidget(hudObj.get("minimap"), true, "top_left");
        p.hud.statusBars = parseWidget(hudObj.get("status_bars"), true, "top_left");
        p.hud.economy = parseWidget(hudObj.get("economy"), true, "top_right");
        p.hud.voiceIndicator = parseWidget(hudObj.get("voice_indicator"), true, "bottom_right");
        p.hud.speedometer = parseWidget(hudObj.get("speedometer"), true, "bottom_center");
        p.hud.contextualPrompt = parseWidget(hudObj.get("contextual_prompt"), true, "bottom_right");
    }

    const JsonValue& feat = root.get("features");
    if (feat.isObject()) {
        p.features.inventory = feat.get("inventory").asBool(true);
        p.features.phone = feat.get("phone").asBool(true);
        p.features.jobsMenu = feat.get("jobs_menu").asBool(true);
        p.features.vehiclesMenu = feat.get("vehicles_menu").asBool(true);
        p.features.animationsMenu = feat.get("animations_menu").asBool(true);
        p.features.radialMenu = feat.get("radial_menu").asBool(true);
        p.features.contextualInteractions = feat.get("contextual_interactions").asBool(true);
        p.features.playerTrading = feat.get("player_trading").asBool(true);
        p.features.notifications = feat.get("notifications").asBool(true);
    }

    const JsonValue& gp = root.get("gameplay");
    if (gp.isObject()) {
        p.gameplay.maxWalkSpeedMps = gp.get("max_walk_speed_mps").asFloat(p.gameplay.maxWalkSpeedMps);
        p.gameplay.maxSprintSpeedMps = gp.get("max_sprint_speed_mps").asFloat(p.gameplay.maxSprintSpeedMps);
        p.gameplay.interactionRadiusMeters = gp.get("interaction_radius_m").asFloat(p.gameplay.interactionRadiusMeters);
        p.gameplay.friendlyFire = gp.get("friendly_fire").asBool(false);
        p.gameplay.startingCash = gp.get("starting_cash").asInt(1500);
    }

    p.defaultRole = root.get("default_role").asStringOr("civilian");

    for (const auto& rVal : root.get("roles").asArray()) {
        core::RoleDefinition role{};
        role.name = rVal.get("name").asString();
        for (const auto& inh : rVal.get("inherits").asArray()) {
            role.inherits.push_back(inh.asString());
        }
        for (const auto& al : rVal.get("allow").asArray()) {
            role.allowPermissions.push_back(al.asString());
        }
        for (const auto& dn : rVal.get("deny").asArray()) {
            role.denyPermissions.push_back(dn.asString());
        }
        p.roles.push_back(std::move(role));
    }

    for (const auto& aVal : root.get("actions").asArray()) {
        core::ActionBinding b{};
        b.actionId = aVal.get("id").asString();
        b.label = aVal.get("label").asString();
        b.icon = aVal.get("icon").asStringOr("ic_default");
        b.category = aVal.get("category").asStringOr("general");
        const std::string targetStr = aVal.get("target_type").asStringOr("unknown");
        b.targetType = core::entityTypeFromString(targetStr);
        b.requiredTargetTag = aVal.get("target_tag").asStringOr("");
        b.clientEvent = aVal.get("client_event").asString();
        b.requiredPermission = aVal.get("permission").asStringOr("");
        b.serverFunction = aVal.get("server_function").asString();
        b.visualFeedback = aVal.get("visual_feedback").asStringOr("feedback_default");
        b.requiresOwnership = aVal.get("requires_ownership").asBool(false);
        b.overridePermission = aVal.get("override_permission").asStringOr("");
        b.maxDistanceMeters = aVal.get("max_distance_m").asFloat(3.5f);

        for (const auto& [sk, sv] : aVal.get("required_states").asObject()) {
            b.requiredTargetStates[sk] = sv.asString();
        }
        for (const auto& [fk, fv] : aVal.get("forbidden_states").asObject()) {
            b.forbiddenTargetStates[fk] = fv.asString();
        }
        p.actions.push_back(std::move(b));
    }

    for (const auto& mVal : root.get("radial_menus").asArray()) {
        RadialMenuDefinition menu{};
        menu.menuId = mVal.get("id").asString();
        menu.title = mVal.get("title").asString();
        menu.centerNormalizedX = mVal.get("center_x").asFloat(0.78f);
        menu.centerNormalizedY = mVal.get("center_y").asFloat(0.65f);
        menu.deadzoneRatio = mVal.get("deadzone_ratio").asFloat(0.22f);
        menu.ringColor = mVal.get("ring_color").asStringOr(p.theme.primaryColor);

        for (const auto& sVal : mVal.get("slices").asArray()) {
            RadialSliceDefinition slice{};
            slice.id = sVal.get("id").asString();
            slice.label = sVal.get("label").asString();
            slice.icon = sVal.get("icon").asStringOr("ic_circle");
            slice.actionId = sVal.get("action_id").asStringOr("");
            slice.submenuId = sVal.get("submenu_id").asStringOr("");
            slice.accentColor = sVal.get("accent_color").asStringOr("");
            menu.slices.push_back(std::move(slice));
        }
        p.radialMenus.push_back(std::move(menu));
    }

    for (const auto& [cmd, actVal] : root.get("commands").asObject()) {
        p.commandAliases[cmd] = actVal.asString();
    }

    for (const auto& resVal : root.get("allowed_resources").asArray()) {
        AllowedResource ar{};
        ar.name = resVal.get("name").asString();
        ar.version = resVal.get("version").asStringOr("1.0.0");
        ar.sha256 = resVal.get("sha256").asStringOr("");
        ar.required = resVal.get("required").asBool(true);
        p.allowedResources.push_back(std::move(ar));
    }

    const auto status = ProfileValidator::validate(p, false);
    if (!status.ok) {
        return core::Result<ServerProfile>::failure(status.error);
    }
    return core::Result<ServerProfile>::success(std::move(p));
}

void ServerProfile::applyToCore(
    core::PermissionEngine& permissions,
    core::ContextualInteractionEngine& interactions) const {
    permissions.clear();
    for (const auto& r : roles) {
        permissions.defineRole(r);
    }

    interactions.clear();
    interactions.setGlobalRadius(gameplay.interactionRadiusMeters);
    for (const auto& act : actions) {
        interactions.registerAction(act);
    }
}

bool ProfileValidator::isValidSemVer(const std::string& ver) {
    int dots = 0;
    int digitsInPart = 0;
    for (char c : ver) {
        if (std::isdigit(static_cast<unsigned char>(c))) {
            ++digitsInPart;
        } else if (c == '.') {
            if (digitsInPart == 0) return false;
            ++dots;
            digitsInPart = 0;
        } else {
            return false;
        }
    }
    return dots == 2 && digitsInPart > 0;
}

bool ProfileValidator::isSafeIdentifier(const std::string& id) {
    if (id.empty() || id.size() > 64) return false;
    if (id.find("..") != std::string::npos) return false;
    for (char c : id) {
        const bool ok = std::isalnum(static_cast<unsigned char>(c)) || c == '_' || c == '-' || c == '.';
        if (!ok) return false;
    }
    return true;
}

bool ProfileValidator::isValidHexColor(const std::string& hex) {
    if (hex.empty() || hex[0] != '#') return false;
    if (hex.size() != 7 && hex.size() != 9) return false;
    for (std::size_t i = 1; i < hex.size(); ++i) {
        if (!std::isxdigit(static_cast<unsigned char>(hex[i]))) return false;
    }
    return true;
}

core::Status ProfileValidator::validate(const ServerProfile& profile, bool requireResourceHashes) {
    if (!isValidSemVer(profile.schemaVersion)) {
        return core::Status::failure("Invalid schema_version SemVer: " + profile.schemaVersion);
    }
    if (profile.schemaVersion.rfind("1.", 0) != 0) {
        return core::Status::failure("Unsupported major schema_version: " + profile.schemaVersion);
    }
    if (!isValidSemVer(profile.profileVersion)) {
        return core::Status::failure("Invalid profile_version SemVer: " + profile.profileVersion);
    }
    if (!isSafeIdentifier(profile.identity.serverId)) {
        return core::Status::failure("Unsafe or empty identity.server_id");
    }
    if (profile.identity.name.empty()) {
        return core::Status::failure("Server identity.name cannot be empty");
    }

    // Theme validation
    const std::vector<std::string> colors = {
        profile.theme.primaryColor,
        profile.theme.secondaryColor,
        profile.theme.accentColor,
        profile.theme.surfaceColor,
        profile.theme.textColor,
        profile.theme.dangerColor,
        profile.theme.successColor
    };
    for (const auto& c : colors) {
        if (!isValidHexColor(c)) {
            return core::Status::failure("Invalid theme hex color: " + c);
        }
    }
    if (profile.theme.uiScale < 0.5f || profile.theme.uiScale > 2.5f) {
        return core::Status::failure("theme.ui_scale out of bounds [0.5 .. 2.5]");
    }

    // Gameplay bounds validation
    if (profile.gameplay.maxWalkSpeedMps <= 0.1f || profile.gameplay.maxWalkSpeedMps > 15.0f) {
        return core::Status::failure("gameplay.max_walk_speed_mps out of bounds");
    }
    if (profile.gameplay.maxSprintSpeedMps < profile.gameplay.maxWalkSpeedMps ||
        profile.gameplay.maxSprintSpeedMps > 25.0f) {
        return core::Status::failure("gameplay.max_sprint_speed_mps out of bounds");
    }
    if (profile.gameplay.interactionRadiusMeters <= 0.5f ||
        profile.gameplay.interactionRadiusMeters > 25.0f) {
        return core::Status::failure("gameplay.interaction_radius_m out of bounds [0.5 .. 25.0]");
    }

    // Roles validation
    std::unordered_set<std::string> roleNames;
    for (const auto& r : profile.roles) {
        if (!isSafeIdentifier(r.name)) {
            return core::Status::failure("Invalid role identifier: " + r.name);
        }
        roleNames.insert(r.name);
    }
    if (!profile.roles.empty() && roleNames.find(profile.defaultRole) == roleNames.end()) {
        return core::Status::failure("default_role '" + profile.defaultRole + "' is not defined in roles");
    }
    for (const auto& r : profile.roles) {
        for (const auto& parent : r.inherits) {
            if (roleNames.find(parent) == roleNames.end()) {
                return core::Status::failure("Role '" + r.name + "' inherits unknown role '" + parent + "'");
            }
        }
    }

    // Actions validation
    std::unordered_set<std::string> actionIds;
    for (const auto& act : profile.actions) {
        if (!isSafeIdentifier(act.actionId)) {
            return core::Status::failure("Invalid action id: " + act.actionId);
        }
        if (act.label.empty()) {
            return core::Status::failure("Action '" + act.actionId + "' missing label");
        }
        if (act.maxDistanceMeters <= 0.0f || act.maxDistanceMeters > 25.0f) {
            return core::Status::failure("Action '" + act.actionId + "' max_distance_m out of bounds");
        }
        actionIds.insert(act.actionId);
    }

    // Radial Menus validation (including submenu reference & cycle detection!)
    std::unordered_map<std::string, const RadialMenuDefinition*> menuMap;
    for (const auto& m : profile.radialMenus) {
        if (!isSafeIdentifier(m.menuId)) {
            return core::Status::failure("Invalid radial menu id: " + m.menuId);
        }
        if (m.slices.empty() || m.slices.size() > 12) {
            return core::Status::failure("Radial menu '" + m.menuId + "' must have between 1 and 12 slices");
        }
        if (m.deadzoneRatio < 0.05f || m.deadzoneRatio > 0.65f) {
            return core::Status::failure("Radial menu '" + m.menuId + "' deadzone_ratio out of bounds");
        }
        menuMap[m.menuId] = &m;
    }

    for (const auto& m : profile.radialMenus) {
        for (const auto& s : m.slices) {
            const bool hasAction = !s.actionId.empty();
            const bool hasSubmenu = !s.submenuId.empty();
            if (hasAction == hasSubmenu) {
                return core::Status::failure(
                    "Radial slice '" + s.id + "' in menu '" + m.menuId +
                    "' must specify exactly one of action_id or submenu_id");
            }
            if (hasAction && actionIds.find(s.actionId) == actionIds.end()) {
                return core::Status::failure(
                    "Radial slice '" + s.id + "' references unknown action_id '" + s.actionId + "'");
            }
            if (hasSubmenu && menuMap.find(s.submenuId) == menuMap.end()) {
                return core::Status::failure(
                    "Radial slice '" + s.id + "' references unknown submenu_id '" + s.submenuId + "'");
            }
        }
    }

    // Cycle check across radial submenus using 3-color DFS (0=unvisited, 1=visiting, 2=done)
    std::unordered_map<std::string, int> visitState;
    std::function<bool(const std::string&)> hasCycle = [&](const std::string& menuId) -> bool {
        visitState[menuId] = 1;
        const auto* menu = menuMap[menuId];
        for (const auto& s : menu->slices) {
            if (s.submenuId.empty()) continue;
            const int st = visitState[s.submenuId];
            if (st == 1) return true;
            if (st == 0 && hasCycle(s.submenuId)) return true;
        }
        visitState[menuId] = 2;
        return false;
    };
    for (const auto& m : profile.radialMenus) {
        if (visitState[m.menuId] == 0 && hasCycle(m.menuId)) {
            return core::Status::failure("Cyclic submenu hierarchy detected starting at radial menu '" + m.menuId + "'");
        }
    }

    // Allowed resources validation
    for (const auto& ar : profile.allowedResources) {
        if (!isSafeIdentifier(ar.name)) {
            return core::Status::failure("Unsafe resource name in allowed_resources: " + ar.name);
        }
        if (requireResourceHashes || !ar.sha256.empty()) {
            if (ar.sha256.size() != 64) {
                return core::Status::failure("Resource '" + ar.name + "' invalid SHA-256 hex digest length");
            }
            for (char c : ar.sha256) {
                if (!std::isxdigit(static_cast<unsigned char>(c))) {
                    return core::Status::failure("Resource '" + ar.name + "' non-hex character in SHA-256");
                }
            }
        }
    }

    return core::Status::success();
}

} // namespace nexus::config
