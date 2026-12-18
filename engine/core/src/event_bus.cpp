#include "nexus/core/event_bus.hpp"
#include "nexus/core/logger.hpp"

#include <algorithm>

namespace nexus::core {

void EventBus::registerEvent(const std::string& eventName, bool allowRemoteTrigger) {
    remoteAllowList_[eventName] = allowRemoteTrigger;
}

bool EventBus::isRemoteAllowed(const std::string& eventName) const {
    const auto it = remoteAllowList_.find(eventName);
    return (it != remoteAllowList_.end()) && it->second;
}

EventBus::HandlerId EventBus::subscribe(
    const std::string& eventName,
    Callback callback,
    std::string ownerTag) {
    if (remoteAllowList_.find(eventName) == remoteAllowList_.end()) {
        remoteAllowList_[eventName] = false;
    }
    const HandlerId id = nextId_++;
    subscribers_[eventName].push_back(Subscription{id, std::move(ownerTag), std::move(callback)});
    return id;
}

void EventBus::unsubscribe(HandlerId id) {
    for (auto& [eventName, subs] : subscribers_) {
        subs.erase(
            std::remove_if(subs.begin(), subs.end(), [id](const Subscription& s) { return s.id == id; }),
            subs.end());
    }
}

std::size_t EventBus::unsubscribeOwner(const std::string& ownerTag) {
    std::size_t removed = 0;
    for (auto& [eventName, subs] : subscribers_) {
        const auto oldSize = subs.size();
        subs.erase(
            std::remove_if(subs.begin(), subs.end(), [&](const Subscription& s) {
                return s.ownerTag == ownerTag;
            }),
            subs.end());
        removed += (oldSize - subs.size());
    }
    return removed;
}

bool EventBus::emit(EventPayload& event) {
    if (event.fromRemote && !isRemoteAllowed(event.name)) {
        Logger::security("EventBus", "Blocked unauthorized remote event trigger: " + event.name);
        return false;
    }

    const auto it = subscribers_.find(event.name);
    if (it == subscribers_.end()) {
        return !event.cancelled;
    }

    // Copy list so handlers can safely subscribe/unsubscribe during emission
    const auto subsCopy = it->second;
    for (const auto& sub : subsCopy) {
        if (sub.callback) {
            sub.callback(event);
        }
    }
    return !event.cancelled;
}

void EventBus::clear() {
    remoteAllowList_.clear();
    subscribers_.clear();
    nextId_ = 1;
}

} // namespace nexus::core
