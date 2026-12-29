#include "stats/StatsTracker.h"
#include "core/Encoding.h"
#include "i18n/I18n.h"

#include <nlohmann/json.hpp>

#include <windows.h>

#include <algorithm>
#include <array>
#include <cctype>
#include <cstdio>
#include <fstream>
#include <random>
#include <unordered_map>

namespace mcl::stats {

namespace fs = std::filesystem;
using json = nlohmann::json;

namespace {

fs::path StatsFilePath(const fs::path& instanceDir) {
    return instanceDir / "instance_stats.json";
}

uint64_t SumJsonObjectValues(const json& obj) {
    if (!obj.is_object()) return 0;
    uint64_t sum = 0;
    for (auto it = obj.begin(); it != obj.end(); ++it) {
        if (it.value().is_number_unsigned()) sum += it.value().get<uint64_t>();
        else if (it.value().is_number_integer() && it.value().get<int64_t>() > 0)
            sum += static_cast<uint64_t>(it.value().get<int64_t>());
    }
    return sum;
}

uint64_t ReadCustomStat(const json& customObj, const char* key) {
    if (!customObj.is_object() || !customObj.contains(key)) return 0;
    const auto& v = customObj[key];
    if (v.is_number_unsigned()) return v.get<uint64_t>();
    if (v.is_number_integer() && v.get<int64_t>() > 0) return static_cast<uint64_t>(v.get<int64_t>());
    return 0;
}

std::string FormatKm(uint64_t distanceCm) {
    const double km = static_cast<double>(distanceCm) / 100000.0;
    std::array<char, 32> buf{};
    if (km < 0.1 && distanceCm > 0) {
        std::snprintf(buf.data(), buf.size(), i18n::IsEn() ? "%.0f m" : "%.0f м", static_cast<double>(distanceCm) / 100.0);
        return std::string(buf.data());
    }
    std::snprintf(buf.data(), buf.size(), i18n::IsEn() ? "%.1f km" : "%.1f км", km);
    return std::string(buf.data());
}

std::string FormatHearts(double hearts) {
    std::array<char, 32> buf{};
    std::snprintf(buf.data(), buf.size(), "%.1f", hearts);
    return std::string(buf.data());
}

std::string FormatInt(uint64_t value) {
    std::string s = std::to_string(value);
    std::string out;
    out.reserve(s.size() + s.size() / 3);
    const size_t n = s.size();
    for (size_t i = 0; i < n; ++i) {
        if (i > 0 && (n - i) % 3 == 0) out.push_back(' ');
        out.push_back(s[i]);
    }
    return out;
}

bool HasNewerCrashReport(const fs::path& instanceDir, fs::file_time_type launchTime) {
    const fs::path crashDir = instanceDir / "crash-reports";
    std::error_code ec;
    if (!fs::is_directory(crashDir, ec)) return false;
    for (const auto& entry : fs::directory_iterator(crashDir, ec)) {
        if (!entry.is_regular_file(ec)) continue;
        const auto mtime = entry.last_write_time(ec);
        if (!ec && mtime > launchTime) return true;
    }
    return false;
}

void AccumulateMap(const json& obj, std::unordered_map<std::string, uint64_t>& target) {
    if (!obj.is_object()) return;
    for (auto it = obj.begin(); it != obj.end(); ++it) {
        if (it.value().is_number_unsigned()) target[it.key()] += it.value().get<uint64_t>();
        else if (it.value().is_number_integer() && it.value().get<int64_t>() > 0)
            target[it.key()] += static_cast<uint64_t>(it.value().get<int64_t>());
    }
}

std::pair<std::string, uint64_t> FindMaxEntry(const std::unordered_map<std::string, uint64_t>& map) {
    std::string bestKey;
    uint64_t bestVal = 0;
    for (const auto& [k, v] : map) {
        if (v > bestVal) {
            bestVal = v;
            bestKey = k;
        }
    }
    return {bestKey.empty() ? "" : PrettifyMinecraftId(bestKey), bestVal};
}

} // namespace

std::string PrettifyMinecraftId(const std::string& rawId) {
    static const std::unordered_map<std::string, std::string> kKnownRu = {
        {"crafting_table", "верстак"}, {"furnace", "печь"},
        {"blast_furnace", "плавильная печь"}, {"smoker", "коптильня"},
        {"chest", "сундук"}, {"ender_chest", "эндер-сундук"},
        {"barrel", "бочка"}, {"anvil", "наковальня"},
        {"enchanting_table", "стол зачарований"}, {"brewing_stand", "зельеварка"},
        {"wooden_pickaxe", "деревянная кирка"}, {"stone_pickaxe", "каменная кирка"},
        {"iron_pickaxe", "железная кирка"}, {"diamond_pickaxe", "алмазная кирка"},
        {"netherite_pickaxe", "незеритовая кирка"}, {"iron_sword", "железный меч"},
        {"diamond_sword", "алмазный меч"}, {"netherite_sword", "незеритовый меч"},
        {"iron_axe", "железный топор"}, {"diamond_axe", "алмазный топор"},
        {"netherite_axe", "незеритовый топор"}, {"iron_shovel", "железная лопата"},
        {"diamond_shovel", "алмазная лопата"}, {"water_bucket", "ведро воды"},
        {"shield", "щит"}, {"bow", "лук"}, {"crossbow", "арбалет"},
        {"elytra", "элитры"}, {"firework_rocket", "фейерверк"},
        {"torch", "факел"}, {"bread", "хлеб"}, {"cooked_beef", "стейк"},
        {"cooked_porkchop", "жареная свинина"}, {"golden_apple", "золотое яблоко"},
        {"stone", "камень"}, {"deepslate", "глубинный сланец"},
        {"netherrack", "незерак"}, {"cobblestone", "булыжник"},
        {"dirt", "земля"}, {"sand", "песок"}, {"gravel", "гравий"},
        {"oak_log", "дубовое бревно"}, {"spruce_log", "еловое бревно"},
        {"oak_planks", "дубовые доски"}, {"iron_ore", "железная руда"},
        {"deepslate_iron_ore", "глубинная железная руда"}, {"diamond_ore", "алмазная руда"},
        {"deepslate_diamond_ore", "глубинная алмазная руда"}, {"coal_ore", "угольная руда"},
        {"iron_ingot", "железный слиток"}, {"gold_ingot", "золотой слиток"},
        {"diamond", "алмаз"}, {"stick", "палка"}, {"glass", "стекло"},
        {"zombie", "зомби"}, {"skeleton", "скелет"}, {"creeper", "крипер"},
        {"spider", "паук"}, {"cave_spider", "пещерный паук"},
        {"enderman", "эндермен"}, {"blaze", "ифрит"}, {"drowned", "утопленник"},
        {"witch", "ведьма"}, {"pillager", "разбойник"}, {"vindicator", "поборник"},
        {"zombified_piglin", "зомби-пиглин"}, {"piglin", "пиглин"},
        {"ghast", "гаст"}, {"wither_skeleton", "визер-скелет"},
        {"slime", "слизень"}, {"warden", "варден"}
    };

    std::string id = rawId;
    if (const auto colon = id.find(':'); colon != std::string::npos) {
        id = id.substr(colon + 1);
    }
    if (!i18n::IsEn()) {
        if (auto it = kKnownRu.find(id); it != kKnownRu.end()) return it->second;
    }
    std::replace(id.begin(), id.end(), '_', ' ');
    if (!id.empty() && id[0] >= 'a' && id[0] <= 'z') {
        id[0] = static_cast<char>(id[0] - 'a' + 'A');
    }
    return id;
}

InstanceStats LoadInstanceStats(const fs::path& instanceDir) {
    InstanceStats stats;
    std::ifstream file(StatsFilePath(instanceDir));
    if (!file.is_open()) return stats;
    try {
        json j;
        file >> j;
        stats.totalPlaytimeSeconds = j.value("total_playtime_seconds", uint64_t{0});
        stats.stableLaunches = j.value("stable_launches", uint32_t{0});
        stats.crashCount = j.value("crash_count", uint32_t{0});
        stats.lastCrashTime = j.value("last_crash_time", "");
        stats.lastPlayedTime = j.value("last_played_time", "");
        if (j.contains("recent_sessions") && j["recent_sessions"].is_array()) {
            for (const auto& item : j["recent_sessions"]) {
                if (!item.is_object()) continue;
                stats.recentSessions.push_back(SessionRecord{
                    item.value("timestamp", ""),
                    item.value("duration_seconds", uint64_t{0}),
                    item.value("crashed", false)
                });
            }
        }
    } catch (...) {
    }
    return stats;
}

bool SaveInstanceStats(const fs::path& instanceDir, const InstanceStats& stats) {
    try {
        std::error_code ec;
        fs::create_directories(instanceDir, ec);
        json sessionsArr = json::array();
        for (const auto& r : stats.recentSessions) {
            sessionsArr.push_back(json{
                {"timestamp", r.timestamp},
                {"duration_seconds", r.durationSeconds},
                {"crashed", r.crashed}
            });
        }
        json j{
            {"total_playtime_seconds", stats.totalPlaytimeSeconds},
            {"stable_launches", stats.stableLaunches},
            {"crash_count", stats.crashCount},
            {"last_crash_time", stats.lastCrashTime},
            {"last_played_time", stats.lastPlayedTime},
            {"recent_sessions", std::move(sessionsArr)}
        };
        const fs::path path = StatsFilePath(instanceDir);
        fs::path tmp = path;
        tmp += L".tmp";
        {
            std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
            if (!out.is_open()) return false;
            const std::string dumped = j.dump(2) + "\n";
            out.write(dumped.data(), static_cast<std::streamsize>(dumped.size()));
            if (!out) return false;
        }
        return MoveFileExW(tmp.c_str(), path.c_str(),
                           MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) != 0;
    } catch (...) {
        return false;
    }
}

bool RecordSessionResult(const fs::path& instanceDir,
                         uint64_t durationSeconds,
                         uint32_t exitCode,
                         fs::file_time_type launchTime) {
    InstanceStats stats = LoadInstanceStats(instanceDir);
    stats.totalPlaytimeSeconds += durationSeconds;
    const std::string nowStr = core::FormatTimestampNow();
    stats.lastPlayedTime = nowStr;

    const bool crashed = (exitCode != 0) || HasNewerCrashReport(instanceDir, launchTime);
    if (crashed) {
        stats.crashCount += 1;
        stats.lastCrashTime = nowStr;
    } else {
        stats.stableLaunches += 1;
    }

    stats.recentSessions.push_back(SessionRecord{nowStr, durationSeconds, crashed});
    if (stats.recentSessions.size() > 14) {
        stats.recentSessions.erase(stats.recentSessions.begin(), stats.recentSessions.end() - 14);
    }

    SaveInstanceStats(instanceDir, stats);
    return crashed;
}

std::optional<fs::path> FindLatestCrashReport(const fs::path& instanceDir) {
    const fs::path crashDir = instanceDir / "crash-reports";
    std::error_code ec;
    if (!fs::is_directory(crashDir, ec)) return std::nullopt;
    bool found = false;
    fs::path latestPath;
    fs::file_time_type latestTime{};
    for (const auto& entry : fs::directory_iterator(crashDir, ec)) {
        if (!entry.is_regular_file(ec)) continue;
        const auto mtime = entry.last_write_time(ec);
        if (!ec && (!found || mtime > latestTime)) {
            found = true;
            latestTime = mtime;
            latestPath = entry.path();
        }
    }
    return found ? std::optional<fs::path>(latestPath) : std::nullopt;
}

std::optional<fs::path> FindLatestLog(const fs::path& instanceDir) {
    const fs::path logPath = instanceDir / "logs" / "latest.log";
    std::error_code ec;
    if (fs::is_regular_file(logPath, ec)) return logPath;
    return std::nullopt;
}

WorldTelemetry ParseLatestWorldTelemetry(const fs::path& instanceDir, std::stop_token st) {
    WorldTelemetry tel;
    const fs::path savesDir = instanceDir / "saves";
    std::error_code ec;
    if (!fs::is_directory(savesDir, ec)) return tel;

    fs::path latestWorld;
    fs::file_time_type latestTime{};
    bool foundWorld = false;
    for (const auto& entry : fs::directory_iterator(savesDir, ec)) {
        if (st.stop_requested()) return tel;
        if (!entry.is_directory(ec)) continue;
        const fs::path levelDat = entry.path() / "level.dat";
        const auto mtime = fs::is_regular_file(levelDat, ec)
            ? fs::last_write_time(levelDat, ec)
            : entry.last_write_time(ec);
        if (!ec && (!foundWorld || mtime > latestTime)) {
            foundWorld = true;
            latestTime = mtime;
            latestWorld = entry.path();
        }
    }

    if (!foundWorld) return tel;
    tel.hasWorld = true;
    tel.worldName = core::PathToUtf8(latestWorld.filename());

    const fs::path statsDir = latestWorld / "stats";
    if (!fs::is_directory(statsDir, ec)) return tel;

    std::unordered_map<std::string, uint64_t> usedCounts, minedCounts, killedCounts, craftedCounts, brokenCounts;

    for (const auto& entry : fs::directory_iterator(statsDir, ec)) {
        if (st.stop_requested()) return tel;
        if (!entry.is_regular_file(ec)) continue;
        if (core::ToLowerAscii(core::PathToUtf8(entry.path().extension())) != ".json") continue;
        std::ifstream f(entry.path());
        if (!f.is_open()) continue;
        json j;
        try { f >> j; } catch (...) { continue; }
        if (!j.contains("stats") || !j["stats"].is_object()) continue;
        const auto& s = j["stats"];
        tel.hasStats = true;

        if (s.contains("minecraft:custom") && s["minecraft:custom"].is_object()) {
            const auto& c = s["minecraft:custom"];
            tel.worldPlayTimeSeconds += ReadCustomStat(c, "minecraft:play_time") / 20;
            tel.chestsOpened += ReadCustomStat(c, "minecraft:open_chest") +
                                ReadCustomStat(c, "minecraft:open_barrel") +
                                ReadCustomStat(c, "minecraft:open_enderchest") +
                                ReadCustomStat(c, "minecraft:open_shulker_box");

            tel.distanceWalkCm += ReadCustomStat(c, "minecraft:walk_one_cm") +
                                  ReadCustomStat(c, "minecraft:sprint_one_cm") +
                                  ReadCustomStat(c, "minecraft:crouch_one_cm");
            tel.distanceFlyCm += ReadCustomStat(c, "minecraft:aviate_one_cm") +
                                 ReadCustomStat(c, "minecraft:fly_one_cm");
            tel.distanceWaterCm += ReadCustomStat(c, "minecraft:swim_one_cm") +
                                   ReadCustomStat(c, "minecraft:boat_one_cm");
            tel.distanceClimbCm += ReadCustomStat(c, "minecraft:climb_one_cm");
            tel.distanceHorseCm += ReadCustomStat(c, "minecraft:horse_one_cm");
            tel.distanceMinecartCm += ReadCustomStat(c, "minecraft:minecart_one_cm");
            tel.distanceFallCm += ReadCustomStat(c, "minecraft:fall_one_cm");

            tel.deaths += ReadCustomStat(c, "minecraft:deaths");
            tel.timeSinceDeathSeconds = std::max(tel.timeSinceDeathSeconds, ReadCustomStat(c, "minecraft:time_since_death") / 20);
            tel.timeSinceRestSeconds = std::max(tel.timeSinceRestSeconds, ReadCustomStat(c, "minecraft:time_since_rest") / 20);
            tel.sneakTimeSeconds += ReadCustomStat(c, "minecraft:sneak_time") / 20;
            tel.jumps += ReadCustomStat(c, "minecraft:jump");
            tel.mobKills += ReadCustomStat(c, "minecraft:mob_kills");
            tel.damageDealtHearts += static_cast<double>(ReadCustomStat(c, "minecraft:damage_dealt")) / 20.0;
            tel.damageTakenHearts += static_cast<double>(ReadCustomStat(c, "minecraft:damage_taken")) / 20.0;
            tel.damageBlockedHearts += static_cast<double>(ReadCustomStat(c, "minecraft:damage_blocked_by_shield")) / 20.0;
            tel.tradedWithVillager += ReadCustomStat(c, "minecraft:traded_with_villager");
            tel.animalsBred += ReadCustomStat(c, "minecraft:animals_bred");
            tel.fishCaught += ReadCustomStat(c, "minecraft:fish_caught");
            tel.sleepInBed += ReadCustomStat(c, "minecraft:sleep_in_bed");
            tel.enchantItem += ReadCustomStat(c, "minecraft:enchant_item");
            tel.interactCraftingTable += ReadCustomStat(c, "minecraft:interact_with_crafting_table");
            tel.interactFurnace += ReadCustomStat(c, "minecraft:interact_with_furnace") +
                                   ReadCustomStat(c, "minecraft:interact_with_blast_furnace") +
                                   ReadCustomStat(c, "minecraft:interact_with_smoker");
            tel.interactAnvil += ReadCustomStat(c, "minecraft:interact_with_anvil");
            tel.raidWin += ReadCustomStat(c, "minecraft:raid_win");
            tel.bellRing += ReadCustomStat(c, "minecraft:bell_ring");
            tel.targetHit += ReadCustomStat(c, "minecraft:target_hit");
            tel.leaveGameCount += ReadCustomStat(c, "minecraft:leave_game");
        }

        if (s.contains("minecraft:mined")) {
            tel.blocksMined += SumJsonObjectValues(s["minecraft:mined"]);
            AccumulateMap(s["minecraft:mined"], minedCounts);
        }
        if (s.contains("minecraft:used")) AccumulateMap(s["minecraft:used"], usedCounts);
        if (s.contains("minecraft:killed")) AccumulateMap(s["minecraft:killed"], killedCounts);
        if (s.contains("minecraft:crafted")) {
            tel.itemsCrafted += SumJsonObjectValues(s["minecraft:crafted"]);
            AccumulateMap(s["minecraft:crafted"], craftedCounts);
        }
        if (s.contains("minecraft:picked_up")) tel.itemsPickedUp += SumJsonObjectValues(s["minecraft:picked_up"]);
        if (s.contains("minecraft:dropped")) tel.itemsDropped += SumJsonObjectValues(s["minecraft:dropped"]);
        if (s.contains("minecraft:broken")) {
            tel.itemsBroken += SumJsonObjectValues(s["minecraft:broken"]);
            AccumulateMap(s["minecraft:broken"], brokenCounts);
        }
    }

    tel.uniqueBlocksMined = minedCounts.size();
    tel.uniqueMobsKilled = killedCounts.size();
    std::tie(tel.topInteractionName, tel.topInteractionCount) = FindMaxEntry(usedCounts);
    std::tie(tel.topMinedBlock, tel.topMinedCount) = FindMaxEntry(minedCounts);
    std::tie(tel.topKilledMob, tel.topKilledCount) = FindMaxEntry(killedCounts);
    std::tie(tel.topCraftedItem, tel.topCraftedCount) = FindMaxEntry(craftedCounts);
    std::tie(tel.mostBrokenTool, tel.mostBrokenCount) = FindMaxEntry(brokenCounts);
    return tel;
}

std::vector<FunFact> GenerateFunFacts(const InstanceStats& stats,
                                      const WorldTelemetry& tel,
                                      size_t modCount,
                                      uint64_t diskSizeBytes,
                                      bool shuffle) {
    std::vector<FunFact> facts;

    const bool en = i18n::IsEn();
    auto dur = [](uint64_t s) { return i18n::FormatDurationLocalized(s); };
    auto fmtKm = [en](uint64_t distanceCm) {
        const double km = static_cast<double>(distanceCm) / 100000.0;
        std::array<char, 32> buf{};
        if (km < 0.1 && distanceCm > 0) {
            std::snprintf(buf.data(), buf.size(), en ? "%.0f m" : "%.0f м", static_cast<double>(distanceCm) / 100.0);
        } else {
            std::snprintf(buf.data(), buf.size(), en ? "%.1f km" : "%.1f км", km);
        }
        return std::string(buf.data());
    };

    if (stats.totalPlaytimeSeconds > 0) {
        facts.push_back({dur(stats.totalPlaytimeSeconds),
                         en ? "Total time you have spent in this modpack."
                            : "Столько времени вы уже провели в этой сборке."});
    } else {
        facts.push_back({en ? "Ready for first launch" : "Время первого запуска",
                         en ? "This pack hasn't been launched yet — great time to start."
                            : "Эта сборка ещё не запускалась — самое время начать новое приключение."});
    }

    if (modCount > 0) {
        facts.push_back({std::to_string(modCount) + (en ? " mods" : " модов"),
                         en ? "Total mods packed inside this instance."
                            : "Столько модификаций собрано внутри этого инстанса."});
    }
    if (diskSizeBytes > 0) {
        facts.push_back({core::FormatBytes(diskSizeBytes),
                         en ? "Total size of this instance folder on disk."
                            : "Весь объём папки сборки на вашем диске."});
    }
    if (stats.TotalLaunches() > 0) {
        std::array<char, 32> pctBuf{};
        std::snprintf(pctBuf.data(), pctBuf.size(), en ? "%.0f%% stability" : "%.0f%% стабильности", stats.StabilityPercent());
        facts.push_back({std::string(pctBuf.data()),
                         en ? (std::to_string(stats.stableLaunches) + " clean exits out of " +
                               std::to_string(stats.TotalLaunches()) + " launches.")
                            : (std::to_string(stats.stableLaunches) + " успешных запусков из " +
                               std::to_string(stats.TotalLaunches()) + " без вылетов.")});
    }
    if (!stats.recentSessions.empty()) {
        uint64_t sum = 0, best = 0;
        for (const auto& s : stats.recentSessions) {
            sum += s.durationSeconds;
            best = std::max(best, s.durationSeconds);
        }
        facts.push_back({(en ? "Best: " : "Рекорд: ") + dur(best),
                         en ? ("Longest session in this pack (average: " + dur(sum / stats.recentSessions.size()) + ").")
                            : ("Самая долгая сессия в сборке (в среднем — " + dur(sum / stats.recentSessions.size()) + ").")});
    }

    if (!tel.hasStats) {
        facts.push_back({en ? "Worlds await" : "Мир ждёт историй",
                         en ? "Join any world to unlock dozens of live gameplay facts."
                            : "Зайдите в любой мир, чтобы здесь появились десятки живых фактов о вашей игре."});
    } else {
        const std::string wName = en ? ("\"" + tel.worldName + "\"") : ("«" + tel.worldName + "»");

        if (tel.worldPlayTimeSeconds > 0)
            facts.push_back({dur(tel.worldPlayTimeSeconds) + (en ? " in " : " в ") + wName,
                             en ? "Active time spent inside your latest world."
                                : "Чистое время, проведённое внутри последнего активного мира."});
        if (tel.chestsOpened > 0)
            facts.push_back({FormatInt(tel.chestsOpened) + (en ? " containers opened" : " открытых хранилищ"),
                             en ? "Times you checked chests, barrels, and shulkers for loot."
                                : "Столько раз вы заглянули в сундуки, бочки и шалкеры в поисках лута."});
        if (tel.blocksMined > 0)
            facts.push_back({FormatInt(tel.blocksMined) + (en ? " blocks mined" : " добытых блоков"),
                             en ? (tel.topMinedBlock.empty()
                                     ? "Serious mining energy!"
                                     : ("Most mined: " + tel.topMinedBlock + " (" + FormatInt(tel.topMinedCount) + ")."))
                                : (tel.topMinedBlock.empty()
                                     ? "Настоящий труд шахтёра!"
                                     : ("Чаще всего под кирку попадался " + tel.topMinedBlock + " (" + FormatInt(tel.topMinedCount) + " шт.)."))});
        if (tel.uniqueBlocksMined >= 5)
            facts.push_back({std::to_string(tel.uniqueBlocksMined) + (en ? " block types" : " видов блоков"),
                             en ? ("Unique resources mined in " + wName + ".")
                                : ("Разнообразие ресурсов, которые вы уже добыли в " + wName + ".")});
        if (tel.distanceWalkCm > 0)
            facts.push_back({fmtKm(tel.distanceWalkCm) + (en ? " on foot" : " пешком"),
                             en ? "Walked, sprinted, and crouched across the world."
                                : "Пройдено шагом, бегом и на приседе по просторам мира."});
        if (tel.distanceFlyCm > 0)
            facts.push_back({fmtKm(tel.distanceFlyCm) + (en ? " flown" : " в полёте"),
                             en ? "Distance covered in the air and with elytra."
                                : "Преодолено по воздуху и на элитрах над биомами."});
        if (tel.distanceWaterCm > 0)
            facts.push_back({fmtKm(tel.distanceWaterCm) + (en ? " by water" : " по воде"),
                             en ? "Swum and boated across oceans and rivers."
                                : "Дистанция, пройденная вплавь и на лодке."});
        if (tel.distanceClimbCm > 1000)
            facts.push_back({fmtKm(tel.distanceClimbCm) + (en ? " climbed" : " вверх по лестницам"),
                             en ? "Stacked straight up, that's a whole mountain."
                                : "Если вытянуть это в высоту — получится целая гора."});
        if (tel.distanceHorseCm > 1000)
            facts.push_back({fmtKm(tel.distanceHorseCm) + (en ? " on horseback" : " верхом"),
                             en ? "Total distance galloped on mounts."
                                : "Столько пути пройдено галопом на скакунах."});
        if (tel.distanceMinecartCm > 1000)
            facts.push_back({fmtKm(tel.distanceMinecartCm) + (en ? " by minecart" : " на вагонетке"),
                             en ? "Trips along your surface and underground rails."
                                : "Путешествия по вашим подземным и наземным рельсам."});
        if (tel.distanceFallCm > 5000)
            facts.push_back({fmtKm(tel.distanceFallCm) + (en ? " free fall" : " свободного падения"),
                             en ? ("Combined drop distance in " + wName + ".")
                                : ("Суммарная высота всех падений в " + wName + ".")});
        if (tel.jumps > 0)
            facts.push_back({FormatInt(tel.jumps) + (en ? " jumps" : " прыжков"),
                             en ? "Times your character left the ground."
                                : "Столько раз ваш персонаж оторвался от земли за всё время."});
        if (tel.sneakTimeSeconds > 60)
            facts.push_back({dur(tel.sneakTimeSeconds) + (en ? " sneaking" : " на шифте"),
                             en ? "Time spent carefully bridging or hiding."
                                : "Столько времени вы осторожно крались, строя мосты или прячась."});
        if (tel.deaths > 0)
            facts.push_back({FormatInt(tel.deaths) + (en ? " deaths" : " смертей"),
                             en ? (tel.timeSinceDeathSeconds > 60
                                     ? ("Current streak without dying: " + dur(tel.timeSinceDeathSeconds) + ".")
                                     : "Every death teaches caution for the next run.")
                                : (tel.timeSinceDeathSeconds > 60
                                     ? ("Сейчас вы держитесь уже " + dur(tel.timeSinceDeathSeconds) + " подряд.")
                                     : "Каждая смерть делает следующую попытку осторожнее.")});
        else if (tel.timeSinceDeathSeconds > 60)
            facts.push_back({en ? "Zero deaths" : "Без единой смерти",
                             en ? (dur(tel.timeSinceDeathSeconds) + " of flawless survival!")
                                : ("Уже " + dur(tel.timeSinceDeathSeconds) + " безупречного выживания!")});
        if (tel.timeSinceRestSeconds > 1800)
            facts.push_back({(en ? "Awake for: " : "Бессонница: ") + dur(tel.timeSinceRestSeconds),
                             en ? "Since your last sleep — phantoms are circling."
                                : "Столько времени прошло с последнего отдыха в кровати — фантомы уже рядом."});
        if (tel.mobKills > 0)
            facts.push_back({FormatInt(tel.mobKills) + (en ? " mobs defeated" : " побеждённых мобов"),
                             en ? (tel.topKilledMob.empty()
                                     ? "Keeping the world clean from threats."
                                     : ("Most frequent foe: " + tel.topKilledMob + " (" + FormatInt(tel.topKilledCount) + ")."))
                                : (tel.topKilledMob.empty()
                                     ? "Вы уверенно очищаете мир от угроз."
                                     : ("Самый частый соперник — " + tel.topKilledMob + " (" + FormatInt(tel.topKilledCount) + ")."))});
        if (tel.uniqueMobsKilled >= 3)
            facts.push_back({std::to_string(tel.uniqueMobsKilled) + (en ? " mob species" : " видов врагов"),
                             en ? "Different creatures faced in combat."
                                : "Столько разных существ успело попасться вам в бою."});
        if (tel.damageDealtHearts >= 1.0)
            facts.push_back({FormatHearts(tel.damageDealtHearts) + (en ? " hearts dealt" : " сердец урона"),
                             en ? ("Damage dealt to foes (taken: " + FormatHearts(tel.damageTakenHearts) + ").")
                                : ("Столько урона вы нанесли врагам (получили — " + FormatHearts(tel.damageTakenHearts) + ").")});
        if (tel.damageBlockedHearts >= 1.0)
            facts.push_back({FormatHearts(tel.damageBlockedHearts) + (en ? " hearts blocked" : " сердец в щит"),
                             en ? "Hits parried with your shield just in time."
                                : "Ударов, которые вы вовремя отразили щитом."});
        if (tel.itemsCrafted > 0)
            facts.push_back({FormatInt(tel.itemsCrafted) + (en ? " items crafted" : " скрафчено предметов"),
                             en ? (tel.topCraftedItem.empty()
                                     ? "Busy times at the crafting table."
                                     : ("Most crafted: " + tel.topCraftedItem + " (" + FormatInt(tel.topCraftedCount) + ")."))
                                : (tel.topCraftedItem.empty()
                                     ? "Работа на верстаке кипит!"
                                     : ("Чаще всего вы делали: " + tel.topCraftedItem + " (" + FormatInt(tel.topCraftedCount) + ")."))});
        if (!tel.topInteractionName.empty() && tel.topInteractionCount > 0)
            facts.push_back({(en ? "Favorite: " : "Фаворит: ") + tel.topInteractionName,
                             en ? ("Most used item — " + FormatInt(tel.topInteractionCount) + " times.")
                                : ("Самый частый предмет в руке — " + FormatInt(tel.topInteractionCount) + " использований.")});
        if (tel.itemsPickedUp > 0)
            facts.push_back({FormatInt(tel.itemsPickedUp) + (en ? " items picked up" : " подобрано вещей"),
                             en ? "Total loot flowing through your inventory."
                                : "Суммарный поток лута, прошедшего через ваш инвентарь."});
        if (tel.itemsDropped > 0)
            facts.push_back({FormatInt(tel.itemsDropped) + (en ? " items dropped" : " выброшено предметов"),
                             en ? "Probably lots of cobblestone and seeds in there."
                                : "Наверняка среди них были десятки стаков булыжника и семян."});
        if (tel.itemsBroken > 0)
            facts.push_back({FormatInt(tel.itemsBroken) + (en ? " tools broken" : " сломанных инструментов"),
                             en ? (tel.mostBrokenTool.empty()
                                     ? "Gear pushed to its limits."
                                     : ("Most broken: " + tel.mostBrokenTool + " (" + FormatInt(tel.mostBrokenCount) + "x)."))
                                : (tel.mostBrokenTool.empty()
                                     ? "Снаряжение честно отработало свой ресурс."
                                     : ("Чаще всего не выдерживал " + tel.mostBrokenTool + " (" + FormatInt(tel.mostBrokenCount) + " раз)."))});
        if (tel.enchantItem > 0)
            facts.push_back({FormatInt(tel.enchantItem) + (en ? " enchantments" : " зачарований"),
                             en ? "Items infused at the enchanting table."
                                : "Столько предметов получили магию на столе зачарований."});
        if (tel.interactCraftingTable > 0 || tel.interactFurnace > 0 || tel.interactAnvil > 0)
            facts.push_back({en ? "Workshop active" : "Мастерская в деле",
                             en ? ("Table: " + FormatInt(tel.interactCraftingTable) +
                                   "  •  Furnaces: " + FormatInt(tel.interactFurnace) +
                                   "  •  Anvil: " + FormatInt(tel.interactAnvil))
                                : ("Верстак: " + FormatInt(tel.interactCraftingTable) +
                                   "  •  Печи: " + FormatInt(tel.interactFurnace) +
                                   "  •  Наковальня: " + FormatInt(tel.interactAnvil))});
        if (tel.tradedWithVillager > 0)
            facts.push_back({FormatInt(tel.tradedWithVillager) + (en ? " villager trades" : " сделок с жителями"),
                             en ? "Emeralds definitely aren't gathering dust."
                                : "Изумруды явно не залеживаются в вашем сундуке."});
        if (tel.sleepInBed > 0)
            facts.push_back({FormatInt(tel.sleepInBed) + (en ? " nights slept" : " ночей в кровати"),
                             en ? "Phantoms and creepers left disappointed."
                                : "Фантомы и криперы не раз оставались ни с чем."});
        if (tel.animalsBred > 0)
            facts.push_back({FormatInt(tel.animalsBred) + (en ? " animals bred" : " новых животных"),
                             en ? "Times you expanded your farm or pets."
                                : "Столько раз вы разводили питомцев и ферму."});
        if (tel.fishCaught > 0)
            facts.push_back({FormatInt(tel.fishCaught) + (en ? " catches" : " пойманных трофеев"),
                             en ? ("Fishing trips in " + wName + ".")
                                : ("Улов с удочкой на берегу в мире " + wName + ".")});
        if (tel.raidWin > 0)
            facts.push_back({FormatInt(tel.raidWin) + (en ? " raids won" : " побед над рейдами"),
                             en ? "Villages safely under your watch."
                                : "Деревни под вашей надёжной защитой."});
        if (tel.bellRing > 0)
            facts.push_back({FormatInt(tel.bellRing) + (en ? " bell rings" : " ударов в колокол"),
                             en ? "Alarm (or just village mischief)."
                                : "Тревога (или просто веселье) в деревне!"});
        if (tel.targetHit > 0)
            facts.push_back({FormatInt(tel.targetHit) + (en ? " target hits" : " попаданий в мишень"),
                             en ? "Bow aim tested in practice."
                                : "Меткость лучника проверена практикой."});
        if (tel.leaveGameCount > 0)
            facts.push_back({FormatInt(tel.leaveGameCount) + (en ? " world exits" : " выходов из мира"),
                             en ? ("And just as many returns to " + wName + ".")
                                : ("И столько же раз вы возвращались в " + wName + ".")});
    }

    if (shuffle && facts.size() > 1) {
        std::random_device rd;
        std::mt19937 rng(rd());
        std::shuffle(facts.begin(), facts.end(), rng);
    }
    return facts;
}

} // namespace mcl::stats
