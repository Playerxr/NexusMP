#pragma once

#include "nexus/config/json.hpp"
#include "nexus/core/interaction_engine.hpp"
#include "nexus/core/permissions.hpp"
#include "nexus/core/types.hpp"

#include <string>
#include <unordered_map>
#include <vector>

namespace nexus::config {

struct ServerIdentity {
    std::string serverId{};
    std::string name{};
    std::string tagline{};
    std::string logoAsset{};
    std::string locale{"fr-FR"};
};

struct ThemeConfig {
    std::string primaryColor{"#00E5FF"};
    std::string secondaryColor{"#FF2A85"};
    std::string accentColor{"#FFC400"};
    std::string surfaceColor{"#121622CC"};
    std::string textColor{"#F5F7FA"};
    std::string dangerColor{"#FF3B30"};
    std::string successColor{"#34C759"};
    std::string headingFont{"Orbitron-Bold"};
    std::string bodyFont{"Inter-Medium"};
    float uiScale{1.0f};
    float cornerRadiusDp{14.0f};
};

struct HudWidgetConfig {
    bool enabled{true};
    std::string anchor{"top_right"}; // top_left, top_right, bottom_left, bottom_right, top_center, bottom_center
};

struct HudConfig {
    HudWidgetConfig minimap{true, "top_left"};
    HudWidgetConfig statusBars{true, "top_left"};
    HudWidgetConfig economy{true, "top_right"};
    HudWidgetConfig voiceIndicator{true, "bottom_right"};
    HudWidgetConfig speedometer{true, "bottom_center"};
    HudWidgetConfig contextualPrompt{true, "bottom_right"};
};

struct FeatureFlags {
    bool inventory{true};
    bool phone{true};
    bool jobsMenu{true};
    bool vehiclesMenu{true};
    bool animationsMenu{true};
    bool radialMenu{true};
    bool contextualInteractions{true};
    bool playerTrading{true};
    bool notifications{true};
};

struct GameplayParams {
    float maxWalkSpeedMps{2.2f};
    float maxSprintSpeedMps{6.5f};
    float interactionRadiusMeters{5.0f};
    bool friendlyFire{false};
    int startingCash{1500};
};

struct RadialSliceDefinition {
    std::string id{};
    std::string label{};
    std::string icon{};
    std::string actionId{};     // leaf action -> maps to ActionBinding
    std::string submenuId{};    // non-empty -> opens child radial menu instead of firing leaf action
    std::string accentColor{};  // optional per-slice color override
};

struct RadialMenuDefinition {
    std::string menuId{};
    std::string title{};
    float centerNormalizedX{0.78f}; // ergonomic right-thumb arc default
    float centerNormalizedY{0.65f};
    float deadzoneRatio{0.22f};     // center cancel zone [0.05 .. 0.60]
    std::string ringColor{};
    std::vector<RadialSliceDefinition> slices{};
};

struct AllowedResource {
    std::string name{};
    std::string version{"1.0.0"};
    std::string sha256{}; // optional in dev if allowUnsignedDev=true, enforced in strict mode
    bool required{true};
};

struct ServerProfile {
    std::string schemaVersion{"1.0.0"};
    std::string profileVersion{"1.0.0"};
    ServerIdentity identity{};
    ThemeConfig theme{};
    HudConfig hud{};
    FeatureFlags features{};
    GameplayParams gameplay{};
    std::string defaultRole{"civilian"};
    std::vector<core::RoleDefinition> roles{};
    std::vector<core::ActionBinding> actions{};
    std::vector<RadialMenuDefinition> radialMenus{};
    std::unordered_map<std::string, std::string> commandAliases{}; // optional legacy command -> actionId bridge
    std::vector<AllowedResource> allowedResources{};
    std::string rawJson{};

    static core::Result<ServerProfile> fromJsonString(const std::string& jsonText);
    static core::Result<ServerProfile> fromFile(const std::string& filePath);

    void applyToCore(
        core::PermissionEngine& permissions,
        core::ContextualInteractionEngine& interactions) const;
};

class ProfileValidator {
public:
    static core::Status validate(const ServerProfile& profile, bool requireResourceHashes = false);

private:
    static bool isValidSemVer(const std::string& ver);
    static bool isSafeIdentifier(const std::string& id);
    static bool isValidHexColor(const std::string& hex);
};

} // namespace nexus::config
