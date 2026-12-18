#pragma once

#include "nexus/core/types.hpp"

#include <cstdint>
#include <functional>
#include <string>
#include <unordered_map>
#include <vector>

namespace nexus::core {

struct EventPayload {
    std::string name{};
    EntityId sourceEntity{kInvalidEntityId};
    EntityId targetEntity{kInvalidEntityId};
    bool fromRemote{false};
    bool cancelled{false};
    std::unordered_map<std::string, std::string> args{};

    std::string getArg(const std::string& key, const std::string& fallback = "") const {
        const auto it = args.find(key);
        return (it != args.end()) ? it->second : fallback;
    }
};

/**
 * Decoupled Event Bus supporting local C++ handlers, Lua resource listeners (tagged by ownerTag
 * so stopping a resource cleanly unregisters all its listeners!), cancellation, and remote policy guards.
 */
class EventBus {
public:
    using HandlerId = std::uint64_t;
    using Callback = std::function<void(EventPayload&)>;

    void registerEvent(const std::string& eventName, bool allowRemoteTrigger);
    bool isRemoteAllowed(const std::string& eventName) const;

    HandlerId subscribe(
        const std::string& eventName,
        Callback callback,
        std::string ownerTag = "core");

    void unsubscribe(HandlerId id);
    std::size_t unsubscribeOwner(const std::string& ownerTag);

    /**
     * Emits an event. Returns false if rejected by remote security guard or cancelled by a handler.
     */
    bool emit(EventPayload& event);

    void clear();

private:
    struct Subscription {
        HandlerId id{0};
        std::string ownerTag{};
        Callback callback{};
    };

    HandlerId nextId_{1};
    std::unordered_map<std::string, bool> remoteAllowList_{};
    std::unordered_map<std::string, std::vector<Subscription>> subscribers_{};
};

} // namespace nexus::core
