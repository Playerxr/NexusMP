#pragma once

#include "nexus/config/server_profile.hpp"
#include "nexus/core/types.hpp"

#include <deque>
#include <string>
#include <vector>

namespace nexus::ui {

struct NotificationToast {
    std::string title{};
    std::string message{};
    std::string feedbackStyle{}; // e.g. "success", "danger", "neon_pulse"
};

struct InventorySlot {
    std::string itemId{};
    std::string displayName{};
    int quantity{0};
    float unitWeightKg{0.1f};
};

struct PhoneAppDescriptor {
    std::string appId{};
    std::string title{};
    std::string icon{};
    bool enabled{true};
};

/**
 * Resolution-independent UI State Model configured dynamically by ServerProfile.
 * Consumed by Android Kotlin/Compose HUD & Native GL/Vulkan UI overlays via JNI snapshots.
 */
class UiStateController {
public:
    void applyServerProfile(const config::ServerProfile& profile) {
        serverName_ = profile.identity.name;
        theme_ = profile.theme;
        hud_ = profile.hud;
        features_ = profile.features;

        phoneApps_.clear();
        if (features_.phone) {
            phoneApps_.push_back({"contacts", "Contacts & Appels", "ic_phone", true});
            phoneApps_.push_back({"messages", "Messages RP", "ic_chat", true});
            phoneApps_.push_back({"bank", "Banque Mobile", "ic_bank", hud_.economy.enabled});
            phoneApps_.push_back({"gps", "Navigation GPS", "ic_map", hud_.minimap.enabled});
            if (features_.jobsMenu) {
                phoneApps_.push_back({"jobs", "Centre des Métiers", "ic_briefcase", true});
            }
            if (features_.vehiclesMenu) {
                phoneApps_.push_back({"garage", "Mes Véhicules", "ic_car", true});
            }
        }
    }

    void pushNotification(std::string title, std::string message, std::string style = "info") {
        if (!features_.notifications) return;
        if (notifications_.size() >= 16) {
            notifications_.pop_front();
        }
        notifications_.push_back(NotificationToast{std::move(title), std::move(message), std::move(style)});
    }

    const std::string& serverName() const noexcept { return serverName_; }
    const config::ThemeConfig& theme() const noexcept { return theme_; }
    const config::HudConfig& hud() const noexcept { return hud_; }
    const config::FeatureFlags& features() const noexcept { return features_; }
    const std::vector<PhoneAppDescriptor>& phoneApps() const noexcept { return phoneApps_; }
    const std::deque<NotificationToast>& notifications() const noexcept { return notifications_; }

private:
    std::string serverName_{"Disconnected"};
    config::ThemeConfig theme_{};
    config::HudConfig hud_{};
    config::FeatureFlags features_{};
    std::vector<PhoneAppDescriptor> phoneApps_{};
    std::deque<NotificationToast> notifications_{};
};

} // namespace nexus::ui
