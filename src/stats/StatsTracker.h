#pragma once

#include <cstdint>
#include <filesystem>
#include <optional>
#include <stop_token>
#include <string>
#include <vector>

namespace mcl::stats {

struct SessionRecord {
    std::string timestamp;
    uint64_t durationSeconds = 0;
    bool crashed = false;
};

struct InstanceStats {
    uint64_t totalPlaytimeSeconds = 0;
    uint32_t stableLaunches = 0;
    uint32_t crashCount = 0;
    std::string lastCrashTime;
    std::string lastPlayedTime;
    std::vector<SessionRecord> recentSessions;

    uint32_t TotalLaunches() const noexcept { return stableLaunches + crashCount; }
    double StabilityPercent() const noexcept {
        const uint32_t total = TotalLaunches();
        if (total == 0) return 100.0;
        return 100.0 * static_cast<double>(stableLaunches) / static_cast<double>(total);
    }
};

struct WorldTelemetry {
    bool hasWorld = false;
    bool hasStats = false;
    std::string worldName;
    uint64_t worldPlayTimeSeconds = 0;

    uint64_t chestsOpened = 0;
    uint64_t blocksMined = 0;
    size_t uniqueBlocksMined = 0;
    std::string topMinedBlock;
    uint64_t topMinedCount = 0;

    uint64_t distanceWalkCm = 0;
    uint64_t distanceFlyCm = 0;
    uint64_t distanceWaterCm = 0;
    uint64_t distanceClimbCm = 0;
    uint64_t distanceHorseCm = 0;
    uint64_t distanceMinecartCm = 0;
    uint64_t distanceFallCm = 0;

    uint64_t deaths = 0;
    uint64_t timeSinceDeathSeconds = 0;
    uint64_t timeSinceRestSeconds = 0;
    uint64_t sneakTimeSeconds = 0;
    uint64_t jumps = 0;

    uint64_t mobKills = 0;
    size_t uniqueMobsKilled = 0;
    std::string topKilledMob;
    uint64_t topKilledCount = 0;

    double damageDealtHearts = 0.0;
    double damageTakenHearts = 0.0;
    double damageBlockedHearts = 0.0;

    uint64_t itemsCrafted = 0;
    std::string topCraftedItem;
    uint64_t topCraftedCount = 0;

    uint64_t itemsPickedUp = 0;
    uint64_t itemsDropped = 0;
    uint64_t itemsBroken = 0;
    std::string mostBrokenTool;
    uint64_t mostBrokenCount = 0;

    std::string topInteractionName;
    uint64_t topInteractionCount = 0;

    uint64_t tradedWithVillager = 0;
    uint64_t animalsBred = 0;
    uint64_t fishCaught = 0;
    uint64_t sleepInBed = 0;
    uint64_t enchantItem = 0;
    uint64_t interactCraftingTable = 0;
    uint64_t interactFurnace = 0;
    uint64_t interactAnvil = 0;
    uint64_t raidWin = 0;
    uint64_t bellRing = 0;
    uint64_t targetHit = 0;
    uint64_t leaveGameCount = 0;
};

struct FunFact {
    std::string highlight; // Styled headline (e.g., "14.2 км пешком")
    std::string detail;    // Descriptive line
};

InstanceStats LoadInstanceStats(const std::filesystem::path& instanceDir);
bool SaveInstanceStats(const std::filesystem::path& instanceDir, const InstanceStats& stats);

bool RecordSessionResult(const std::filesystem::path& instanceDir,
                         uint64_t durationSeconds,
                         uint32_t exitCode,
                         std::filesystem::file_time_type launchTime);

std::optional<std::filesystem::path> FindLatestCrashReport(const std::filesystem::path& instanceDir);
std::optional<std::filesystem::path> FindLatestLog(const std::filesystem::path& instanceDir);

WorldTelemetry ParseLatestWorldTelemetry(const std::filesystem::path& instanceDir,
                                         std::stop_token st = {});

std::vector<FunFact> GenerateFunFacts(const InstanceStats& stats,
                                      const WorldTelemetry& telemetry,
                                      size_t modCount = 0,
                                      uint64_t diskSizeBytes = 0,
                                      bool shuffle = true);

std::string PrettifyMinecraftId(const std::string& rawId);

} // namespace mcl::stats
