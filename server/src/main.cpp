#include "nexus/core/logger.hpp"
#include "nexus/server/dedicated_server.hpp"

#include <chrono>
#include <cstdlib>
#include <string>
#include <thread>

int main(int argc, char** argv) {
    std::string profilePath = "profiles/vice_miami_rp.json";
    std::string resourcesDir = "resources";
    std::uint16_t port = 7788;
    int maxTicks = 0; // 0 = run indefinitely; >0 = run bounded ticks (useful for CI/smoke scripts)

    for (int i = 1; i < argc; ++i) {
        const std::string arg = argv[i];
        if (arg == "--profile" && i + 1 < argc) {
            profilePath = argv[++i];
        } else if (arg == "--resources" && i + 1 < argc) {
            resourcesDir = argv[++i];
        } else if (arg == "--port" && i + 1 < argc) {
            port = static_cast<std::uint16_t>(std::atoi(argv[++i]));
        } else if (arg == "--ticks" && i + 1 < argc) {
            maxTicks = std::atoi(argv[++i]);
        }
    }

    nexus::server::DedicatedServer server;
    const auto status = server.boot(profilePath, resourcesDir, port);
    if (!status.ok) {
        nexus::core::Logger::error("Main", status.error);
        return 1;
    }

    // Seed initial interactive world entities (vehicles, buildings)
    const auto cruiser = server.spawnWorldEntity(
        nexus::core::EntityType::Vehicle, "police_cruiser", "Interceptor V8", {2.0f, 1.5f, 0.0f});
    server.world().setState(cruiser, "locked", "true");
    server.world().setState(cruiser, "door_open", "false");
    server.world().setState(cruiser, "engine", "off");

    const auto shop = server.spawnWorldEntity(
        nexus::core::EntityType::Building, "shop_247", "Supérette Ocean Drive", {-1.5f, 2.0f, 0.0f});
    server.world().setState(shop, "open", "true");

    nexus::core::Logger::info("Main", "Authoritative tick loop active (30 Hz)...");
    int tickCount = 0;
    while (maxTicks <= 0 || tickCount < maxTicks) {
        server.tick();
        std::this_thread::sleep_for(std::chrono::milliseconds(33));
        ++tickCount;
    }

    server.shutdown();
    return 0;
}
