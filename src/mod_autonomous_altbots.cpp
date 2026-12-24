/*
 * Copyright (C) 2026 mod-autonomous-altbots contributors
 *
 * This program is free software: you can redistribute it and/or modify it under the terms of the GNU General Public
 * License as published by the Free Software Foundation, either version 2 of the License, or any later version.
 *
 * Tofu Worldview fork (branch `tofu`). Differences from upstream 1.0.1:
 * - Needs the Tofu fork of mod-playerbots (TofuAutonomousAlt.h) instead of the two upstream integration patches;
 *   the core is not patched.
 * - Autonomous alts are online only while at least one real player is in the world.
 * - Players manage characters on their own account; GMs and the console manage any character.
 * - While grouped with a real player, the alt is left alone so it follows that player; it resumes on its own after.
 * - Level-up behaviour (paid class spells, talents, zone teleport) and ammo restocking live in mod-playerbots.
 * - Challenge modes (read from the character's mod-challenge-modes settings): Quest Only alts do not use the grind
 *   strategy; Hardcore alts cannot be turned on (unless AllowHardcore), and a Hardcore alt that dies, or a character
 *   flagged dead, is turned off and logged out for good.
 * - Hardcore survival (with AllowHardcore = 1): the alt is flagged Hardcore for mod-playerbots, gets the
 *   "tofu hardcore" strategy (eat back to the rest threshold, flee below the flee threshold), drops the "pvp" strategy,
 *   and in mod-playerbots picks no new fight below the rest threshold, no target more than MaxLevelsAbove above it,
 *   no level-up teleport, and no outdoor PvP. This holds while it is grouped with a real player too.
 * - Parties (Party.Enable = 1): fixed sets of up to 5 enrolled alts (tables tofu_autoalt_party and
 *   tofu_autoalt_party_member). The online members that are not with a real player are grouped under the
 *   lowest-level member, who plays as a solo alt does; the others follow it, take it as master, and walk with it to
 *   quest givers (mod-playerbots "tofu party"). Group quests and elites go by the members present. A real player who
 *   may control a member can invite it out of the party group; it rejoins when it is free. `.autoalt party join`
 *   puts a real player at the head of the whole party.
 * - Dungeons (Dungeon.Enable = 1, needs Party.Enable): a party queues through the Dungeon Finder for the lowest dungeon
 *   it has not cleared (table tofu_autoalt_party_dungeon), with one tank and one healer assigned. A free party smaller
 *   than five is filled by mod-dungeon-clear (Tofu fork, DungeonQueueFill.TofuParties); a challenge party goes only as
 *   a full five of its own members. mod-dungeon-clear runs the clear and reports the end; the party is teleported
 *   out, regroups, and goes back to questing. Members decline outside invites while queued or inside.
 * - Self Crafted (index SelfCraftedIndex below DisableLevel): the alt learns its class's professions
 *   (SelfCrafted.Professions.<Class>), crafts toward the best upgrade it can make, and steers toward the materials
 *   (mod-playerbots "tofu self crafted"). Gear it cannot wear is disenchanted or sold.
 * - Restock trips (Hub.Enable = 1): when bags fill up, gear wears out, ammo runs low, a tool is missing, a forge or
 *   anvil craft is ready, or a profession rank is waiting, a solo alt or a whole party teleports to the guild hub,
 *   each member does its own errands there (mod-playerbots "tofu hub"), and they teleport back together.
 * - Leaving the hub (Hub.Escape.Enable = 1): an alt that logs in at the guild hub, or stands idle there for IdleSeconds
 *   (its homebind may be the hub), teleports to its saved return point (table tofu_autoalt_return_point, written when
 *   a hub trip or a dungeon queue starts), else to an NPC of a quest in its log, else (not Hardcore) to a zone for its
 *   level. Party followers come along with their leader.
 * - Action bars (KeepActionBars = 1): a character played as a bot gets back, at the next real login, the bars a real
 *   player left on it (every spec), each spell at its current rank (table tofu_autoalt_action_snapshot).
 */

#include "AccountMgr.h"
#include "EquipAction.h"
#include "TofuBotItems.h"
#include "Timer.h"
#include "GameGraveyard.h"
#include "GameObject.h"
#include "GameObjectAI.h"
#include "GuildMgr.h"
#include "Guild.h"
#include "QuestDef.h"
#include "Creature.h"
#include "Trainer.h"
#include "StatsWeightCalculator.h"
#include "SpellMgr.h"
#include "SpellInfo.h"
#include "ItemUsageValue.h"
#include "ChatHelper.h"
#include "Bag.h"
#include "CharacterCache.h"
#include "Chat.h"
#include "CommandScript.h"
#include "Config.h"
#include "DatabaseEnv.h"
#include "Group.h"
#include "GroupMgr.h"
#include "GroupReference.h"
#include "LFGMgr.h"
#include "MapMgr.h"
#include "Log.h"
#include "ObjectAccessor.h"
#include "Tokenize.h"
#include "Battleground.h"
#include "BattlegroundAV.h"
#include "Player.h"
#include "PlayerSettings.h"
#include "PlayerbotAI.h"
#include "PlayerbotAIConfig.h"
#include "Playerbots.h"
#include "Random.h"
#include "RandomPlayerbotMgr.h"
#include "ScriptMgr.h"
#include "TofuAutonomousAlt.h"
#include "TofuModes.h"
#include "TofuPopulation.h"
#include "TofuQuestReward.h"
#include "TofuQuestVersions.h"
#include "TofuTemperament.h"
#include "TravelMgr.h"
#include "World.h"
#include "WorldSession.h"
#include "WorldSessionMgr.h"
#include "DBCStores.h"
#include "ObjectMgr.h"
#include "TofuBotReport.h"

#include <algorithm>
#include <cstring>
#include <random>
#include <shared_mutex>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <limits>
#include <map>
#include <tuple>
#include <mutex>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

using namespace Acore::ChatCommands;

namespace
{
constexpr char SETTING_SOURCE[] = "mod_autonomous_altbots";
constexpr char MODULE_VERSION[] = "1.0.1-tofu.48";
constexpr uint32 SETTING_ENABLED = 0;
constexpr uint32 SETTING_ROLE = 1;  // 0 normal, 1 gank
constexpr uint32 ROLE_GANK = 1;
constexpr uint32 STOP_WATCH_DURATION_MS = 30000;

struct AutonomousAltConfig
{
    bool enabled = true;
    uint32 startupDelayMs = 30000;
    uint32 checkIntervalMs = 10000;
    uint32 noPlayerLogoutDelayMs = 60000;
    bool quest = true;
    bool grind = true;
    bool newRpg = true;
    bool verboseLogging = false;
    bool keepActionBars = false;  // action bars of a character are restored when a real player takes it back

    // Challenge modes: indexes in the character's player settings under challengeSource (mod-challenge-modes), -1 = off.
    std::string challengeSource = "mod-challenge-modes";
    int32 hardcoreIndex = 0;
    int32 hardcoreDeadIndex = 8;
    int32 questOnlyIndex = 6;
    uint32 challengeDisableLevel = 80;  // challenges end at this level (ChallengeModes DisableLevel)
    bool allowHardcore = false;
    std::vector<int32> restrictingIndexes = { 0, 2, 3, 6, 9 };  // hard modes for the challenge grouping rule

    // Parties.
    bool partyEnable = false;
    bool inviteAnyPlayer = false;  // Invite.AnyPlayer: any real player may invite an alt, not only one who may control it
    float partyRegroupDistance = 300.0f;

    // Self Crafted.
    bool selfCraftedEnable = true;
    int32 selfCraftedIndex = 2;
    std::unordered_map<uint8, std::vector<uint32>> selfCraftedProfessions;  // class -> skill ids, in order

    // Dungeons.
    bool dungeonEnable = false;
    uint32 dungeonMinLevel = 15;
    bool dungeonRepeatPerLevel = true;
    uint32 dungeonRetryCooldownMs = 60 * MINUTE * IN_MILLISECONDS;
    uint32 dungeonClearedCooldownMs = 2 * MINUTE * IN_MILLISECONDS;
    uint32 dungeonQueueTimeoutMs = 10 * MINUTE * IN_MILLISECONDS;
    uint32 dungeonRunTimeoutMs = 90 * MINUTE * IN_MILLISECONDS;

    // Restock trips to the guild hub.
    bool hubEnable = false;
    uint32 hubMaxMs = 5 * MINUTE * IN_MILLISECONDS;
    uint32 hubMinIntervalMs = 20 * MINUTE * IN_MILLISECONDS;
    uint32 hubLevelInterval = 0;  // a trip every this many levels, then on to a new zone (0 = off)

    // Leaving the guild hub: an alt there with nothing to do teleports back to its quests.
    bool hubEscapeEnable = false;
    uint32 hubEscapeIdleMs = 60 * IN_MILLISECONDS;
    bool hubEscapeQuestTarget = true;

    // Hearthstone: an alt binds at the nearest friendly inn of the zone it levels in, never at the hub.
    bool hearthEnable = false;
    float hearthRebindDistance = 1000.0f;
    float hearthMaxInnDistance = 1500.0f;

    // Multibox: a real player's own altbots in his group copy his quests, training, and vendor visits.
    bool multiboxEnable = false;
    bool multiboxQuests = true;
    bool multiboxAcceptFallback = false;  // alts still without a quest he accepted get it after AcceptFallbackSeconds
    uint32 multiboxAcceptFallbackMs = 3000;
    bool multiboxCounterparts = false;  // a bot that cannot take his quest for class or race uses its own listed copy
    std::vector<std::vector<uint32>> multiboxQuestVersions;  // Multibox.QuestVersions: the class and faction copies
    bool multiboxTraining = true;
    bool multiboxVendor = true;
    uint32 multiboxAmmoTarget = 1000;
    uint32 multiboxReagentTarget = 20;
    bool multiboxGuildBank = true;
    std::vector<uint8> multiboxGuildBankTabs = { 0, 1 };  // guild bank tabs (0 = first) tried in this order
    uint32 multiboxConsumableKeep = 20;                   // healing and mana potions and bandages kept per item; 0 = no limit
    bool multiboxGear = false;  // equip upgrades from loot, rolls, and every quest reward at once; never unbound BoE
    bool multiboxGuildBankGold = false;  // at the guild bank, deposit or withdraw gold to each bot's keep amount
    bool multiboxTakeLead = false;  // the first player back online, and the first to bring altbots, get the group lead

    // Gankers: random bots in the two ganker guilds, and autonomous alts with the gank role, hunt PvP-flagged enemy
    // players (the rule is in the playerbots fork).
    bool gankEnable = false;
    uint32 gankZoneMs = 15 * MINUTE * IN_MILLISECONDS;  // a hunt moves to a new ground after this long
    uint32 gankIdleMs = 3 * MINUTE * IN_MILLISECONDS;   // or after this long with no victim in range (alts)
    uint32 gankMaxDeaths = 3;                           // or after this many deaths
    uint32 gankScanMs = 60 * IN_MILLISECONDS;           // with no victim anywhere: quest, and look again after this
    uint32 gankRandomBotPct = 25;  // share of the random-bot count kept as gankers (0: no random-bot gankers)
    uint32 gankAssassinPct = 25;  // share of those gankers that are assassins
    std::string gankMapGuild = "Clanker Gankers";  // guild of the random-bot map gankers
    std::string gankAssassinGuild = "The Dark Brotherhood";  // guild of the random-bot assassins
};

// Party activity, kept in memory (world thread).
enum class PartyPhase : uint8
{
    Open,     // open-world questing (ProcessParties manages the group)
    Queued,   // in the Dungeon Finder
    Dungeon,  // inside; mod-dungeon-clear runs the clear
    Leaving,  // teleported out; the group is split back up next check
    Hub       // restock trip at the guild hub
};

struct ReturnPoint
{
    uint32 mapId = 0;
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;
    float o = 0.0f;
    bool set = false;
};

struct PartyRun
{
    PartyPhase phase = PartyPhase::Open;
    uint32 since = 0;
    ObjectGuid leader;
    ObjectGuid groupGuid;
    uint32 dungeonId = 0;
    bool hardcore = false;
    bool cleared = false;
    uint32 memberCount = 0;
    uint32 nextDungeonAt = 0;    // getMSTime() before which no new queue (0 = now)
    uint8 lastRepeatLevel = 0;   // lowest member level of the last repeat run
    uint32 lastHubAt = 0;
    uint8 hubLevel = 0;          // lowest member level at the last hub trip (0 = not seen yet)
    bool moveOn = false;         // this trip is a level trip: the party goes on to a new zone after it
    ReturnPoint back;
    std::string status = "questing";
};

struct SoloHub
{
    bool active = false;
    uint32 since = 0;
    uint32 lastHubAt = 0;
    uint8 hubLevel = 0;   // level at the last hub trip (0 = not seen yet)
    bool moveOn = false;  // this trip is a level trip: the alt goes on to a new zone after it
    ReturnPoint back;
};

constexpr uint32 PARTY_MAX_MEMBERS = 5;
constexpr size_t PARTY_NAME_MAX_LENGTH = 32;

struct Party
{
    uint32 id = 0;
    std::string name;
    uint32 ownerAccount = 0;
    std::vector<ObjectGuid::LowType> members;
    std::unordered_set<uint32> clearedDungeons;  // LFG dungeon ids (tofu_autoalt_party_dungeon)
};

AutonomousAltConfig g_Config;
std::unordered_set<ObjectGuid::LowType> g_DesiredBots;
std::unordered_map<ObjectGuid::LowType, uint32> g_StopWatchElapsed;
std::unordered_set<ObjectGuid::LowType> g_CaughtUpThisLogin;  // got the login-time spell catch-up
uint32 g_StartupElapsed = 0;
uint32 g_CheckElapsed = 0;
uint32 g_NoPlayerElapsed = 0;
bool g_StartupComplete = false;

// Parties, loaded at startup and changed only by commands and character deletion (world thread).
std::map<uint32, Party> g_Parties;
std::unordered_map<ObjectGuid::LowType, uint32> g_PartyOfMember;
// This check's roles: member -> its party leader (the leader maps to itself). Rebuilt every check.
std::unordered_map<ObjectGuid::LowType, ObjectGuid::LowType> g_PartyRole;

// Dungeon runs and hub trips (world thread).
std::unordered_map<uint32, PartyRun> g_PartyRuns;
std::unordered_map<ObjectGuid::LowType, SoloHub> g_SoloHub;
std::unordered_set<ObjectGuid::LowType> g_PartyBusy;  // members of a party that is not Open this check

// Leaving the guild hub (world thread). Return points mirror tofu_autoalt_return_point, so a trip cut short by a
// logout or a restart still knows where the alt was questing.
std::unordered_map<ObjectGuid::LowType, ReturnPoint> g_ReturnPoints;
std::unordered_map<ObjectGuid::LowType, uint32> g_HubIdleSince; // first check it was seen idle at the hub
std::unordered_set<ObjectGuid::LowType> g_RescueCheckedThisLogin; // had its first stranded check since login
std::unordered_set<ObjectGuid::LowType> g_HubStayLogged; // "stays at the hub" logged this login
std::unordered_map<ObjectGuid::LowType, uint32> g_HearthCheckedAt; // last hearthstone check, getMSTime

// Hardcore alts that died since the last update (filled from map threads, handled on the world thread).
std::mutex g_PendingDeathsMutex;
std::unordered_set<ObjectGuid::LowType> g_PendingHardcoreDeaths;

// Gankers (world thread): characters with the gank role (character_settings index 1), and each one's current hunt.
struct GankHunt
{
    bool hunting = false;
    uint32 since = 0;          // getMSTime() the hunt began
    uint32 lastVictimAt = 0;   // last check with a victim in range
    uint32 deaths = 0;
    uint32 kills = 0;
    bool waiting = false;      // no victim anywhere at the last search: quest until gankScanMs has passed
    uint32 waitSince = 0;
    uint32 mapId = 0;
    std::string ground;        // zone name, for status and the log
    std::unordered_set<ObjectGuid::LowType> unreachable;  // victims a map ganker could not ride to
};

std::unordered_set<ObjectGuid::LowType> g_Gankers;
std::unordered_map<ObjectGuid::LowType, GankHunt> g_GankHunts;

// Random-bot gankers (world thread): the two guilds by ID (0 until found or created) and the recruitment, once per
// start.
uint32 g_MapGankerGuildId = 0;
uint32 g_AssassinGuildId = 0;
bool g_GankRecruitDone = false;
uint32 g_GankRecruitWaitMs = 0;

// Ganker deaths and kills (filled from map threads, counted on the world thread).
std::mutex g_GankEventMutex;
std::unordered_map<ObjectGuid::LowType, uint32> g_PendingGankDeaths;
std::unordered_map<ObjectGuid::LowType, uint32> g_PendingGankKills;

bool PlayerSettingsEnabled()
{
    return sWorld->getBoolConfig(CONFIG_PLAYER_SETTINGS_ENABLED);
}

// The class and faction copies of one quest, one set per comma-separated group (Multibox.QuestVersions): Once More Unto
// The Breach, Hero (Argent Vanguard), and the Argent Tournament champion dailies Among the Champions, Threat From Above,
// Taking Battle To The Enemy, and Battle Before The Citadel (Alliance and Horde, each for death knights and the rest).
constexpr char const* DEFAULT_QUEST_VERSIONS = "13104 13105, 13790 13793 13811 13814, 13682 13788 13809 13812, "
                                               "13789 13791 13810 13813, 13861 13862 13863 13864";

void LoadConfig()
{
    g_Config.enabled = sConfigMgr->GetOption<bool>("AutonomousAltBots.Enable", true);
    g_Config.startupDelayMs =
        sConfigMgr->GetOption<uint32>("AutonomousAltBots.StartupDelaySeconds", 30) * IN_MILLISECONDS;
    g_Config.checkIntervalMs = std::max<uint32>(
        IN_MILLISECONDS,
        sConfigMgr->GetOption<uint32>("AutonomousAltBots.CheckIntervalSeconds", 10) * IN_MILLISECONDS);
    g_Config.noPlayerLogoutDelayMs =
        sConfigMgr->GetOption<uint32>("AutonomousAltBots.NoPlayerLogoutDelaySeconds", 60) * IN_MILLISECONDS;
    g_Config.quest = sConfigMgr->GetOption<bool>("AutonomousAltBots.Strategy.Quest", true);
    g_Config.grind = sConfigMgr->GetOption<bool>("AutonomousAltBots.Strategy.Grind", true);
    g_Config.newRpg = sConfigMgr->GetOption<bool>("AutonomousAltBots.Strategy.NewRpg", true);
    g_Config.verboseLogging = sConfigMgr->GetOption<bool>("AutonomousAltBots.VerboseLogging", false);
    g_Config.keepActionBars = sConfigMgr->GetOption<bool>("AutonomousAltBots.KeepActionBars", false);

    g_Config.challengeSource =
        sConfigMgr->GetOption<std::string>("AutonomousAltBots.Challenge.SettingSource", "mod-challenge-modes");
    g_Config.hardcoreIndex = sConfigMgr->GetOption<int32>("AutonomousAltBots.Challenge.HardcoreIndex", 0);
    g_Config.hardcoreDeadIndex = sConfigMgr->GetOption<int32>("AutonomousAltBots.Challenge.HardcoreDeadIndex", 8);
    g_Config.questOnlyIndex = sConfigMgr->GetOption<int32>("AutonomousAltBots.Challenge.QuestOnlyIndex", 6);
    g_Config.challengeDisableLevel = sConfigMgr->GetOption<uint32>("AutonomousAltBots.Challenge.DisableLevel", 80);
    g_Config.allowHardcore = sConfigMgr->GetOption<bool>("AutonomousAltBots.Challenge.AllowHardcore", false);
    g_Config.restrictingIndexes.clear();
    std::string const restricting =
        sConfigMgr->GetOption<std::string>("AutonomousAltBots.Challenge.RestrictingIndexes", "0,2,3,6,9");
    for (std::string_view token : Acore::Tokenize(restricting, ',', false))
        if (Optional<int32> index = Acore::StringTo<int32>(token))
            g_Config.restrictingIndexes.push_back(*index);

    g_Config.partyEnable = sConfigMgr->GetOption<bool>("AutonomousAltBots.Party.Enable", false);
    g_Config.inviteAnyPlayer = sConfigMgr->GetOption<bool>("AutonomousAltBots.Invite.AnyPlayer", false);
    g_Config.partyRegroupDistance = sConfigMgr->GetOption<float>("AutonomousAltBots.Party.RegroupDistance", 300.0f);

    g_Config.selfCraftedEnable = sConfigMgr->GetOption<bool>("AutonomousAltBots.SelfCrafted.Enable", true);
    g_Config.selfCraftedIndex = sConfigMgr->GetOption<int32>("AutonomousAltBots.Challenge.SelfCraftedIndex", 2);
    g_Config.selfCraftedProfessions.clear();
    static std::vector<std::pair<char const*, uint32>> const professionNames = {
        {"alchemy", SKILL_ALCHEMY}, {"blacksmithing", SKILL_BLACKSMITHING}, {"enchanting", SKILL_ENCHANTING},
        {"engineering", SKILL_ENGINEERING}, {"herbalism", SKILL_HERBALISM}, {"inscription", SKILL_INSCRIPTION},
        {"jewelcrafting", SKILL_JEWELCRAFTING}, {"leatherworking", SKILL_LEATHERWORKING}, {"mining", SKILL_MINING},
        {"skinning", SKILL_SKINNING}, {"tailoring", SKILL_TAILORING}};
    static std::vector<std::tuple<uint8, char const*, char const*>> const classDefaults = {
        {CLASS_DEATH_KNIGHT, "DeathKnight", "Mining,Blacksmithing,Jewelcrafting,Engineering"},
        {CLASS_DRUID, "Druid", "Skinning,Leatherworking,Mining,Blacksmithing"},
        {CLASS_HUNTER, "Hunter", "Skinning,Leatherworking,Mining,Engineering"},
        {CLASS_MAGE, "Mage", "Tailoring,Enchanting,Mining,Jewelcrafting"},
        {CLASS_PALADIN, "Paladin", "Mining,Blacksmithing,Jewelcrafting,Engineering"},
        {CLASS_PRIEST, "Priest", "Tailoring,Enchanting,Mining,Jewelcrafting"},
        {CLASS_ROGUE, "Rogue", "Skinning,Leatherworking,Mining,Blacksmithing"},
        {CLASS_SHAMAN, "Shaman", "Skinning,Leatherworking,Mining,Blacksmithing"},
        {CLASS_WARLOCK, "Warlock", "Tailoring,Enchanting,Mining,Jewelcrafting"},
        {CLASS_WARRIOR, "Warrior", "Mining,Blacksmithing,Jewelcrafting,Engineering"}};
    for (auto const& [classId, className, defaultList] : classDefaults)
    {
        std::string const list = sConfigMgr->GetOption<std::string>(
            std::string("AutonomousAltBots.SelfCrafted.Professions.") + className, defaultList);
        std::vector<uint32> skills;
        for (std::string_view token : Acore::Tokenize(list, ',', false))
        {
            std::string name(token);
            name.erase(std::remove_if(name.begin(), name.end(), [](unsigned char c) { return std::isspace(c); }),
                       name.end());
            std::transform(name.begin(), name.end(), name.begin(), [](unsigned char c) { return std::tolower(c); });
            for (auto const& [professionName, skill] : professionNames)
                if (name == professionName)
                    skills.push_back(skill);
        }
        g_Config.selfCraftedProfessions[classId] = skills;
    }

    g_Config.dungeonEnable = sConfigMgr->GetOption<bool>("AutonomousAltBots.Dungeon.Enable", false);
    g_Config.dungeonMinLevel = sConfigMgr->GetOption<uint32>("AutonomousAltBots.Dungeon.MinLevel", 15);
    g_Config.dungeonRepeatPerLevel = sConfigMgr->GetOption<bool>("AutonomousAltBots.Dungeon.RepeatPerLevel", true);
    g_Config.dungeonRetryCooldownMs =
        sConfigMgr->GetOption<uint32>("AutonomousAltBots.Dungeon.RetryCooldownMinutes", 60) * MINUTE * IN_MILLISECONDS;
    g_Config.dungeonQueueTimeoutMs =
        sConfigMgr->GetOption<uint32>("AutonomousAltBots.Dungeon.QueueTimeoutMinutes", 10) * MINUTE * IN_MILLISECONDS;
    g_Config.dungeonRunTimeoutMs =
        sConfigMgr->GetOption<uint32>("AutonomousAltBots.Dungeon.RunTimeoutMinutes", 90) * MINUTE * IN_MILLISECONDS;

    g_Config.hubEnable = sConfigMgr->GetOption<bool>("AutonomousAltBots.Hub.Enable", false);
    g_Config.hubMaxMs = sConfigMgr->GetOption<uint32>("AutonomousAltBots.Hub.MaxMinutes", 5) * MINUTE * IN_MILLISECONDS;
    g_Config.hubMinIntervalMs =
        sConfigMgr->GetOption<uint32>("AutonomousAltBots.Hub.MinIntervalMinutes", 20) * MINUTE * IN_MILLISECONDS;
    g_Config.hubLevelInterval = sConfigMgr->GetOption<uint32>("AutonomousAltBots.Hub.LevelInterval", 0);
    g_Config.hubEscapeEnable = sConfigMgr->GetOption<bool>("AutonomousAltBots.Hub.Escape.Enable", false);
    g_Config.hubEscapeIdleMs =
        sConfigMgr->GetOption<uint32>("AutonomousAltBots.Hub.Escape.IdleSeconds", 60) * IN_MILLISECONDS;
    g_Config.hubEscapeQuestTarget = sConfigMgr->GetOption<bool>("AutonomousAltBots.Hub.Escape.QuestTarget", true);
    g_Config.hearthEnable = sConfigMgr->GetOption<bool>("AutonomousAltBots.Hearth.Enable", false);
    g_Config.hearthRebindDistance = sConfigMgr->GetOption<float>("AutonomousAltBots.Hearth.RebindDistance", 1000.0f);
    g_Config.hearthMaxInnDistance = sConfigMgr->GetOption<float>("AutonomousAltBots.Hearth.MaxInnDistance", 1500.0f);

    g_Config.multiboxEnable = sConfigMgr->GetOption<bool>("AutonomousAltBots.Multibox.Enable", false);
    g_Config.multiboxQuests = sConfigMgr->GetOption<bool>("AutonomousAltBots.Multibox.Quests", true);
    g_Config.multiboxAcceptFallback = sConfigMgr->GetOption<bool>("AutonomousAltBots.Multibox.AcceptFallback", false);
    g_Config.multiboxAcceptFallbackMs =
        std::clamp<uint32>(sConfigMgr->GetOption<uint32>("AutonomousAltBots.Multibox.AcceptFallbackSeconds", 3), 1, 60) *
        IN_MILLISECONDS;
    g_Config.multiboxCounterparts = sConfigMgr->GetOption<bool>("AutonomousAltBots.Multibox.Counterparts", false);
    g_Config.multiboxQuestVersions.clear();
    std::string const versionList = sConfigMgr->GetOption<std::string>("AutonomousAltBots.Multibox.QuestVersions",
                                                                        DEFAULT_QUEST_VERSIONS);
    for (std::string_view group : Acore::Tokenize(versionList, ',', false))
    {
        std::vector<uint32> set;
        for (std::string_view token : Acore::Tokenize(group, ' ', false))
            if (Optional<uint32> questId = Acore::StringTo<uint32>(token); questId && *questId)
                set.push_back(*questId);
        if (set.size() >= 2)
            g_Config.multiboxQuestVersions.push_back(std::move(set));
    }
    g_Config.multiboxTraining = sConfigMgr->GetOption<bool>("AutonomousAltBots.Multibox.Training", true);
    g_Config.multiboxVendor = sConfigMgr->GetOption<bool>("AutonomousAltBots.Multibox.Vendor", true);
    g_Config.multiboxAmmoTarget = sConfigMgr->GetOption<uint32>("AutonomousAltBots.Multibox.AmmoTarget", 1000);
    g_Config.multiboxReagentTarget = sConfigMgr->GetOption<uint32>("AutonomousAltBots.Multibox.ReagentTarget", 20);
    g_Config.multiboxGuildBank = sConfigMgr->GetOption<bool>("AutonomousAltBots.Multibox.GuildBank", true);
    g_Config.multiboxConsumableKeep = sConfigMgr->GetOption<uint32>("AutonomousAltBots.Multibox.ConsumableKeep", 20);
    g_Config.multiboxGear = sConfigMgr->GetOption<bool>("AutonomousAltBots.Multibox.Gear", false);
    g_Config.multiboxGuildBankGold = sConfigMgr->GetOption<bool>("AutonomousAltBots.Multibox.GuildBankGold", false);
    g_Config.multiboxTakeLead = sConfigMgr->GetOption<bool>("AutonomousAltBots.Multibox.TakeLead", false);
    g_Config.multiboxGuildBankTabs.clear();
    std::string const bankTabs = sConfigMgr->GetOption<std::string>("AutonomousAltBots.Multibox.GuildBankTabs", "1,2");
    for (std::string_view token : Acore::Tokenize(bankTabs, ',', false))
        if (Optional<uint32> tab = Acore::StringTo<uint32>(token); tab && *tab >= 1 && *tab <= GUILD_BANK_MAX_TABS)
            g_Config.multiboxGuildBankTabs.push_back(static_cast<uint8>(*tab - 1));

    TofuAutonomousAlt::HubSettings hub;
    hub.enable = g_Config.hubEnable;
    hub.mapId = sConfigMgr->GetOption<uint32>("AutonomousAltBots.Hub.Map", 1);
    hub.x = sConfigMgr->GetOption<float>("AutonomousAltBots.Hub.X", 16228.407f);
    hub.y = sConfigMgr->GetOption<float>("AutonomousAltBots.Hub.Y", 16306.691f);
    hub.z = sConfigMgr->GetOption<float>("AutonomousAltBots.Hub.Z", 29.263594f);
    hub.o = sConfigMgr->GetOption<float>("AutonomousAltBots.Hub.O", 6.263572f);
    hub.radius = sConfigMgr->GetOption<float>("AutonomousAltBots.Hub.Radius", 120.0f);
    hub.sellRepairEntry = sConfigMgr->GetOption<uint32>("AutonomousAltBots.Hub.SellRepairEntry", 900003);
    hub.ammoVendorEntry = sConfigMgr->GetOption<uint32>("AutonomousAltBots.Hub.AmmoVendorEntry", 0);
    hub.errandStuckMs = sConfigMgr->GetOption<uint32>("AutonomousAltBots.Hub.ErrandStuckSeconds", 20) * IN_MILLISECONDS;
    hub.reagentMin = sConfigMgr->GetOption<uint32>("AutonomousAltBots.Hub.ReagentMin", 0);
    TofuAutonomousAlt::SetHubSettings(hub);

    TofuAutonomousAlt::Settings settings;
    settings.teleportForLevel = sConfigMgr->GetOption<bool>("AutonomousAltBots.LevelUp.TeleportForLevel", true);
    settings.learnTrainerSpells = sConfigMgr->GetOption<bool>("AutonomousAltBots.LevelUp.LearnTrainerSpells", true);
    settings.autoTalents = sConfigMgr->GetOption<bool>("AutonomousAltBots.LevelUp.AutoTalents", true);
    settings.restock = sConfigMgr->GetOption<bool>("AutonomousAltBots.Restock.Enable", true);
    settings.ammoThreshold = sConfigMgr->GetOption<uint32>("AutonomousAltBots.Restock.AmmoThreshold", 200);
    settings.vendorSearchDistance =
        sConfigMgr->GetOption<float>("AutonomousAltBots.Restock.VendorSearchDistance", 3000.0f);
    settings.hardcoreRestHealthPct = sConfigMgr->GetOption<float>("AutonomousAltBots.Hardcore.RestHealthPct", 80.0f);
    settings.hardcoreFleeHealthPct = sConfigMgr->GetOption<float>("AutonomousAltBots.Hardcore.FleeHealthPct", 30.0f);
    settings.hardcoreMaxLevelsAbove = sConfigMgr->GetOption<uint32>("AutonomousAltBots.Hardcore.MaxLevelsAbove", 2);
    settings.partyEliteMinMembers = sConfigMgr->GetOption<uint32>("AutonomousAltBots.Party.EliteMinMembers", 3);
    settings.partyPresentRange = sConfigMgr->GetOption<float>("AutonomousAltBots.Party.PresentRange", 100.0f);
    settings.restockBagPct = sConfigMgr->GetOption<float>("AutonomousAltBots.Hub.BagPct", 50.0f);
    settings.restockDurabilityPct = sConfigMgr->GetOption<float>("AutonomousAltBots.Hub.DurabilityPct", 25.0f);
    settings.multiboxEnable = sConfigMgr->GetOption<bool>("AutonomousAltBots.Multibox.Enable", false);
    settings.multiboxTraining = sConfigMgr->GetOption<bool>("AutonomousAltBots.Multibox.Training", true);
    settings.multiboxQuests = g_Config.multiboxQuests;
    settings.multiboxAcceptFallbackMs = g_Config.multiboxAcceptFallback ? g_Config.multiboxAcceptFallbackMs : 0;
    settings.whisperEnable = sConfigMgr->GetOption<bool>("AutonomousAltBots.Whisper.Enable", false);
    settings.whisperMessage = sConfigMgr->GetOption<std::string>("AutonomousAltBots.Whisper.Message",
                                                                 "I am an autonomous bot. I am not being piloted by any humans.");
    settings.whisperCooldownMs =
        sConfigMgr->GetOption<uint32>("AutonomousAltBots.Whisper.CooldownSeconds", 10) * IN_MILLISECONDS;
    settings.inviteAnyPlayer = g_Config.inviteAnyPlayer;
    TofuAutonomousAlt::SetSettings(settings);

    g_Config.gankEnable = sConfigMgr->GetOption<bool>("AutonomousAltBots.Gank.Enable", false);
    g_Config.gankZoneMs =
        sConfigMgr->GetOption<uint32>("AutonomousAltBots.Gank.ZoneMinutes", 15) * MINUTE * IN_MILLISECONDS;
    g_Config.gankIdleMs =
        sConfigMgr->GetOption<uint32>("AutonomousAltBots.Gank.IdleMinutes", 3) * MINUTE * IN_MILLISECONDS;
    g_Config.gankMaxDeaths = sConfigMgr->GetOption<uint32>("AutonomousAltBots.Gank.MaxDeaths", 3);
    g_Config.gankScanMs = std::max<uint32>(
        IN_MILLISECONDS, sConfigMgr->GetOption<uint32>("AutonomousAltBots.Gank.ScanSeconds", 60) * IN_MILLISECONDS);

    TofuAutonomousAlt::GankSettings gank;
    gank.enable = g_Config.gankEnable;
    gank.maxLevelsBelow = sConfigMgr->GetOption<uint32>("AutonomousAltBots.Gank.MaxLevelsBelow", 15);
    gank.hardcoreMaxLevelsAbove = sConfigMgr->GetOption<uint32>("AutonomousAltBots.Gank.Hardcore.MaxLevelsAbove", 3);
    gank.hardcoreMaxLevelsBelow = sConfigMgr->GetOption<uint32>("AutonomousAltBots.Gank.Hardcore.MaxLevelsBelow", 2);
    gank.victimCooldownMs =
        sConfigMgr->GetOption<uint32>("AutonomousAltBots.Gank.VictimCooldownMinutes", 10) * MINUTE * IN_MILLISECONDS;
    gank.huntRange = sConfigMgr->GetOption<float>("AutonomousAltBots.Gank.HuntRange", 300.0f);
    gank.fleeHealthPct = sConfigMgr->GetOption<float>("AutonomousAltBots.Gank.FleeHealthPct", 30.0f);
    g_Config.gankRandomBotPct =
        std::min<uint32>(100, sConfigMgr->GetOption<uint32>("AutonomousAltBots.Gank.RandomBotPct", 25));
    g_Config.gankAssassinPct =
        std::min<uint32>(100, sConfigMgr->GetOption<uint32>("AutonomousAltBots.Gank.AssassinPct", 25));
    g_Config.gankMapGuild =
        sConfigMgr->GetOption<std::string>("AutonomousAltBots.Gank.MapGankerGuild", "Clanker Gankers");
    g_Config.gankAssassinGuild =
        sConfigMgr->GetOption<std::string>("AutonomousAltBots.Gank.AssassinGuild", "The Dark Brotherhood");
    gank.assassinHardcoreWindow =
        sConfigMgr->GetOption<uint32>("AutonomousAltBots.Gank.Assassin.Hardcore.LevelWindow", 1);
    gank.assassinTargetAltbots =
        sConfigMgr->GetOption<bool>("AutonomousAltBots.Gank.Assassin.TargetAltbots", true);
    gank.assassinTargetRandomBots =
        sConfigMgr->GetOption<bool>("AutonomousAltBots.Gank.Assassin.TargetRandomBots", true);
    gank.assassinMaxPerVictim =
        std::max<uint32>(1, sConfigMgr->GetOption<uint32>("AutonomousAltBots.Gank.Assassin.MaxPerVictim", 1));
    // The guild IDs are found by name once the guilds are loaded (FindGankGuilds); a reload keeps the ones found.
    gank.mapGankerGuildId = g_MapGankerGuildId;
    gank.assassinGuildId = g_AssassinGuildId;
    TofuAutonomousAlt::SetGankSettings(gank);

    // Items no bot ever sells, destroys, or deposits (default: the Pocket Portal).
    std::vector<uint32> keptItems;
    std::string const keepList = sConfigMgr->GetOption<std::string>("AutonomousAltBots.KeepItems", "900000");
    for (std::string_view token : Acore::Tokenize(keepList, ',', false))
        if (Optional<uint32> itemId = Acore::StringTo<uint32>(token); itemId && *itemId)
            keptItems.push_back(*itemId);
    TofuAutonomousAlt::SetKeptItems(keptItems);
}

void LoadDesiredBots()
{
    g_DesiredBots.clear();
    std::unordered_set<ObjectGuid::LowType> const previousGankers = g_Gankers;
    g_Gankers.clear();

    if (!PlayerSettingsEnabled())
    {
        LOG_ERROR(
            "module",
            "mod-autonomous-altbots: EnablePlayerSettings must be set to 1 in worldserver.conf; no alts will be loaded");
        TofuAutonomousAlt::ReplaceAll({});
        return;
    }

    // A plain query (the upstream version added a prepared statement to the core for this).
    if (QueryResult result =
            CharacterDatabase.Query("SELECT guid, data FROM character_settings WHERE source = '{}'", SETTING_SOURCE))
    {
        do
        {
            Field* fields = result->Fetch();
            ObjectGuid::LowType guid = fields[0].Get<ObjectGuid::LowType>();
            PlayerSettingVector settings = PlayerSettingsStore::ParseSettingsData(fields[1].Get<std::string>());
            if (settings.size() > SETTING_ENABLED && settings[SETTING_ENABLED].IsEnabled())
                g_DesiredBots.insert(guid);
            if (settings.size() > SETTING_ROLE && settings[SETTING_ROLE].value == ROLE_GANK)
                g_Gankers.insert(guid);
        } while (result->NextRow());
    }

    TofuAutonomousAlt::ReplaceAll(std::vector<ObjectGuid::LowType>(g_DesiredBots.begin(), g_DesiredBots.end()));
    for (ObjectGuid::LowType guid : previousGankers)
        if (!g_Gankers.contains(guid))
        {
            TofuAutonomousAlt::SetGanker(guid, false);
            g_GankHunts.erase(guid);
        }
    for (ObjectGuid::LowType guid : g_Gankers)
        TofuAutonomousAlt::SetGanker(guid, true);
    LOG_INFO("module", "mod-autonomous-altbots: loaded {} persistent character selection(s), {} ganker(s)",
             g_DesiredBots.size(), g_Gankers.size());
}

// Parties: memory mirrors the two tables; the playerbots registry gets membership and roster sizes.
void PushPartiesToRegistry()
{
    TofuAutonomousAlt::ClearParties();
    for (auto const& [id, party] : g_Parties)
    {
        TofuAutonomousAlt::SetPartyRosterSize(id, static_cast<uint32>(party.members.size()));
        for (ObjectGuid::LowType guid : party.members)
            TofuAutonomousAlt::SetPartyMember(guid, id);
    }
}

void LoadParties()
{
    g_Parties.clear();
    g_PartyOfMember.clear();

    if (QueryResult result = CharacterDatabase.Query("SELECT id, name, owner_account FROM tofu_autoalt_party"))
    {
        do
        {
            Field* fields = result->Fetch();
            Party party;
            party.id = fields[0].Get<uint32>();
            party.name = fields[1].Get<std::string>();
            party.ownerAccount = fields[2].Get<uint32>();
            g_Parties[party.id] = party;
        } while (result->NextRow());
    }

    if (QueryResult result =
            CharacterDatabase.Query("SELECT guid, party_id FROM tofu_autoalt_party_member ORDER BY party_id, guid"))
    {
        do
        {
            Field* fields = result->Fetch();
            ObjectGuid::LowType const guid = fields[0].Get<ObjectGuid::LowType>();
            uint32 const partyId = fields[1].Get<uint32>();
            auto itr = g_Parties.find(partyId);
            if (itr == g_Parties.end() || itr->second.members.size() >= PARTY_MAX_MEMBERS)
                continue;
            itr->second.members.push_back(guid);
            g_PartyOfMember[guid] = partyId;
        } while (result->NextRow());
    }

    if (QueryResult result = CharacterDatabase.Query("SELECT party_id, dungeon_id FROM tofu_autoalt_party_dungeon"))
    {
        do
        {
            Field* fields = result->Fetch();
            auto itr = g_Parties.find(fields[0].Get<uint32>());
            if (itr != g_Parties.end())
                itr->second.clearedDungeons.insert(fields[1].Get<uint32>());
        } while (result->NextRow());
    }

    PushPartiesToRegistry();
    LOG_INFO("module", "mod-autonomous-altbots: loaded {} part(ies) with {} member(s)", g_Parties.size(),
             g_PartyOfMember.size());
}

Party* FindPartyByName(std::string_view name)
{
    for (auto& [id, party] : g_Parties)
        if (StringEqualI(party.name, name))
            return &party;
    return nullptr;
}

Party* FindPartyOf(ObjectGuid::LowType guid)
{
    auto itr = g_PartyOfMember.find(guid);
    if (itr == g_PartyOfMember.end())
        return nullptr;
    auto party = g_Parties.find(itr->second);
    return party != g_Parties.end() ? &party->second : nullptr;
}

void RemovePartyMember(ObjectGuid::LowType guid)
{
    if (Party* party = FindPartyOf(guid))
        std::erase(party->members, guid);
    g_PartyOfMember.erase(guid);
    PushPartiesToRegistry();
}

Player* FindConnectedCharacter(ObjectGuid guid)
{
    return ObjectAccessor::FindConnectedPlayer(guid);
}

// A bot session of the character. A selfbot (a game client with a PlayerbotAI, `.playerbots bot self`) is the player.
bool IsPlayerbot(Player* player)
{
    return player && GET_PLAYERBOT_AI(player) != nullptr && !IsSelfBot(player);
}

// Action bars (KeepActionBars). A bot has no game client, so when it learns a new rank the core's "superseded spell"
// packet goes nowhere and its saved buttons keep the old rank, which a returning player's client no longer knows and
// shows as empty; bots also change the shaman totem bar. So the bars are saved (every spec, from character_action)
// when a non-random character logs in as a bot and no saved copy exists yet, and put back when a real player logs in
// on it, each spell moved to the rank the character now has. The saved copy is deleted at that player's next save.
std::mutex g_RestoredBarsMutex;
std::unordered_set<ObjectGuid::LowType> g_RestoredBars;  // restored this session; the copy goes at the next save

bool IsKnownInSpec(Player* player, uint32 spellId, uint8 spec, bool activeOnly)
{
    PlayerSpellMap const& spells = player->GetSpellMap();
    auto itr = spells.find(spellId);
    if (itr == spells.end() || !itr->second || itr->second->State == PLAYERSPELL_REMOVED)
        return false;

    if (activeOnly && !itr->second->Active)
        return false;

    return itr->second->IsInSpec(spec);
}

// The button's action for this spec now: a spell becomes the character's current rank of it; 0 drops the button
// (a spell the character no longer knows in that spec, which the core would drop at the next load anyway).
uint32 MapActionToCurrentRank(Player* player, uint32 action, uint8 type, uint8 spec)
{
    if (type != ACTION_BUTTON_SPELL)
        return action;

    SpellInfo const* spellInfo = sSpellMgr->GetSpellInfo(action);
    if (!spellInfo)
        return 0;

    if (IsKnownInSpec(player, action, spec, true))
        return action;

    if (spellInfo->IsRanked() && !spellInfo->IsStackableWithRanks())
        for (uint32 rank = sSpellMgr->GetLastSpellInChain(action); rank; rank = sSpellMgr->GetPrevSpellInChain(rank))
            if (IsKnownInSpec(player, rank, spec, true))
                return rank;

    return IsKnownInSpec(player, action, spec, false) ? action : 0;
}

// World thread, at a bot's login. Only the first bot login after a real player played the character saves the bars.
void SaveActionBarsForBot(Player* bot)
{
    if (!g_Config.keepActionBars || !bot || !bot->GetSession())
        return;

    ObjectGuid::LowType const lowGuid = bot->GetGUID().GetCounter();
    if (sPlayerbotAIConfig.IsInRandomAccountList(bot->GetSession()->GetAccountId()) ||
        sRandomPlayerbotMgr.IsAddclassBot(lowGuid))
        return;

    {
        std::lock_guard lock(g_RestoredBarsMutex);
        g_RestoredBars.erase(lowGuid);
    }

    CharacterDatabase.Execute(
        "INSERT IGNORE INTO tofu_autoalt_action_snapshot (guid, spec, button, action, type) "
        "SELECT guid, spec, button, action, type FROM character_action WHERE guid = {} "
        "AND NOT EXISTS (SELECT 1 FROM tofu_autoalt_action_snapshot s WHERE s.guid = {})",
        lowGuid, lowGuid);
}

// World thread, at a real player's login (after the core sent the stored buttons; they are sent again if changed).
void RestoreActionBarsForPlayer(Player* player)
{
    if (!player)
        return;

    ObjectGuid::LowType const lowGuid = player->GetGUID().GetCounter();

    // Off: a copy left from when it was on is stale (bot logins never refresh one), so it goes now.
    if (!g_Config.keepActionBars)
    {
        CharacterDatabase.Execute("DELETE FROM tofu_autoalt_action_snapshot WHERE guid = {}", lowGuid);
        return;
    }

    QueryResult result = CharacterDatabase.Query(
        "SELECT spec, button, action, type FROM tofu_autoalt_action_snapshot WHERE guid = {}", lowGuid);
    if (!result)
        return;

    // spec -> button -> (action, type)
    std::map<uint8, std::map<uint8, std::pair<uint32, uint8>>> saved;
    do
    {
        Field* fields = result->Fetch();
        uint8 const spec = fields[0].Get<uint8>();
        uint8 const button = fields[1].Get<uint8>();
        if (spec < MAX_TALENT_SPECS && button < MAX_ACTION_BUTTONS)
            saved[spec][button] = { fields[2].Get<uint32>(), fields[3].Get<uint8>() };
    } while (result->NextRow());

    // Active spec: the buttons in memory, saved by the core at the next save.
    uint8 const activeSpec = player->GetActiveSpec();
    std::map<uint8, std::pair<uint32, uint8>> const& wanted = saved[activeSpec];
    uint32 changed = 0;
    for (uint8 button = 0; button < MAX_ACTION_BUTTONS; ++button)
    {
        ActionButton const* current = player->GetActionButton(button);
        uint32 action = 0;
        uint8 type = 0;
        auto itr = wanted.find(button);
        if (itr != wanted.end())
        {
            type = itr->second.second;
            action = MapActionToCurrentRank(player, itr->second.first, type, activeSpec);
        }

        if (action)
        {
            if (current && current->GetAction() == action && uint8(current->GetType()) == type)
                continue;

            if (player->addActionButton(button, action, type))
            {
                ++changed;
                continue;
            }
        }

        if (current)
        {
            player->removeActionButton(button);
            ++changed;
        }
    }

    // Other spec: its rows in the database, which the core loads at the next spec switch.
    CharacterDatabaseTransaction trans = CharacterDatabase.BeginTransaction();
    for (uint8 spec = 0; spec < player->GetSpecsCount() && spec < MAX_TALENT_SPECS; ++spec)
    {
        if (spec == activeSpec)
            continue;

        trans->Append("DELETE FROM character_action WHERE guid = {} AND spec = {}", lowGuid, spec);
        for (auto const& [button, entry] : saved[spec])
            if (uint32 action = MapActionToCurrentRank(player, entry.first, entry.second, spec))
                trans->Append("INSERT INTO character_action (guid, spec, button, action, type) VALUES ({}, {}, {}, {}, {})",
                              lowGuid, spec, button, action, entry.second);
    }
    CharacterDatabase.CommitTransaction(trans);

    if (changed)
        player->SendActionButtons(1);

    {
        std::lock_guard lock(g_RestoredBarsMutex);
        g_RestoredBars.insert(lowGuid);
    }

    LOG_INFO("module", "mod-autonomous-altbots: restored the action bars of {} ({} buttons changed in the active spec)",
             player->GetName(), changed);
}

// Any thread (saves run on map threads too). The bars are now saved by the core, so the copy is no longer needed.
void DropActionBarCopyAfterSave(Player* player)
{
    if (!player || !player->GetSession() || player->GetSession()->IsHeadless())
        return;

    ObjectGuid::LowType const lowGuid = player->GetGUID().GetCounter();
    {
        std::lock_guard lock(g_RestoredBarsMutex);
        if (!g_RestoredBars.erase(lowGuid))
            return;
    }

    CharacterDatabase.Execute("DELETE FROM tofu_autoalt_action_snapshot WHERE guid = {}", lowGuid);
}

// A real player is a game client with a character in the world (bot sessions never count; neither does a client
// sitting at character select).
bool AnyRealPlayerInWorld()
{
    for (auto const& [accountId, session] : sWorldSessionMgr->GetAllSessions())
    {
        if (!session || session->IsHeadless())
            continue;

        Player* player = session->GetPlayer();
        if (player && player->IsInWorld() && IsRealPlayer(player))
            return true;
    }

    return false;
}

// True when the bot shares a group with a real player who is online.
bool GroupedWithRealPlayer(Player* bot)
{
    Group* group = bot->GetGroup();
    if (!group)
        return false;

    for (GroupReference* ref = group->GetFirstMember(); ref; ref = ref->next())
    {
        Player* member = ref->GetSource();
        if (member && member != bot && IsRealPlayer(member))
            return true;
    }

    return false;
}

// True when every member slot of the group (online or not) belongs to this party.
bool GroupHoldsOnlyParty(Group* group, uint32 partyId)
{
    for (Group::MemberSlot const& slot : group->GetMemberSlots())
    {
        auto itr = g_PartyOfMember.find(slot.guid.GetCounter());
        if (!slot.guid.IsPlayer() || itr == g_PartyOfMember.end() || itr->second != partyId)
            return false;
    }
    return true;
}

// Groups each party's eligible online members under its lowest-level member and records the roles for this check.
// Eligible: enrolled, online as a bot, not with a real player, no pending invite, not on a hub trip. Fewer than 2
// eligible: no party group this check (a lone member plays solo).
void ProcessParties(bool active)
{
    g_PartyRole.clear();
    if (!g_Config.partyEnable || !active)
        return;

    for (auto const& [partyId, party] : g_Parties)
    {
        // A party in the Dungeon Finder, a dungeon, or at the hub keeps the group it has.
        auto const run = g_PartyRuns.find(partyId);
        if (run != g_PartyRuns.end() && run->second.phase != PartyPhase::Open)
            continue;

        std::vector<Player*> eligible;
        for (ObjectGuid::LowType lowGuid : party.members)
        {
            if (!g_DesiredBots.contains(lowGuid))
                continue;

            Player* member = FindConnectedCharacter(ObjectGuid::Create<HighGuid::Player>(lowGuid));
            if (!member || !member->IsInWorld() || !IsPlayerbot(member) || member->IsBeingTeleported())
                continue;

            if (member->GetGroupInvite() || GroupedWithRealPlayer(member))
                continue;

            // On a solo hub trip: not grouped or made leader until it is back.
            if (TofuAutonomousAlt::IsHubVisitActive(lowGuid))
                continue;

            eligible.push_back(member);
        }

        // A party group that `.autoalt party join` made a raid (all five playing) is disbanded once no real player is
        // in it, so the party regroups below as a normal party (the core cannot turn a raid back into a party).
        for (Player* member : eligible)
        {
            Group* raid = member->GetGroup();
            if (raid && raid->isRaidGroup() && GroupHoldsOnlyParty(raid, partyId))
                raid->Disband();
        }

        if (eligible.size() < 2)
            continue;

        Player* leader = *std::min_element(eligible.begin(), eligible.end(),
                                           [](Player* a, Player* b)
                                           {
                                               if (a->GetLevel() != b->GetLevel())
                                                   return a->GetLevel() < b->GetLevel();
                                               return a->GetGUID().GetCounter() < b->GetGUID().GetCounter();
                                           });

        // The party group: the leader's group if it holds only this party, else another member's such group, else
        // a new one.
        Group* group = leader->GetGroup();
        if (group && !GroupHoldsOnlyParty(group, partyId))
        {
            leader->RemoveFromGroup();
            group = nullptr;
        }

        if (!group)
        {
            for (Player* member : eligible)
            {
                Group* other = member->GetGroup();
                if (member != leader && other && !other->IsFull() && GroupHoldsOnlyParty(other, partyId))
                {
                    if (other->AddMember(leader))
                        group = other;
                    break;
                }
            }
        }

        if (!group)
        {
            group = new Group();
            if (!group->Create(leader))
            {
                delete group;
                continue;
            }
            sGroupMgr->AddGroup(group);
        }

        if (group->GetLeaderGUID() != leader->GetGUID())
            group->ChangeLeader(leader->GetGUID());

        for (Player* member : eligible)
        {
            if (member == leader || member->GetGroup() == group)
                continue;

            if (member->GetGroup())
                member->RemoveFromGroup();

            if (group->IsFull() || !group->AddMember(member))
                continue;
        }

        for (Player* member : eligible)
            if (member->GetGroup() == group)
                g_PartyRole[member->GetGUID().GetCounter()] = leader->GetGUID().GetCounter();
    }
}

// Moves a follower to its leader when it is on another map or farther than the regroup distance (open world only).
void RegroupFollower(Player* bot, Player* leader)
{
    if (!leader || !leader->IsInWorld() || leader->IsBeingTeleported() || leader->IsInFlight())
        return;

    if (!bot->IsAlive() || bot->IsInCombat() || bot->IsBeingTeleported() || bot->IsInFlight())
        return;

    Map* map = leader->GetMap();
    if (!map || map->Instanceable())
        return;

    if (bot->GetMapId() == leader->GetMapId() && bot->IsWithinDistInMap(leader, g_Config.partyRegroupDistance))
        return;

    bot->TeleportTo(leader->GetMapId(), leader->GetPositionX(), leader->GetPositionY(), leader->GetPositionZ(),
                    leader->GetOrientation());
}

void LogoutAutonomousBot(ObjectGuid guid)
{
    if (sRandomPlayerbotMgr.GetPlayerBot(guid))
        sRandomPlayerbotMgr.LogoutPlayerBot(guid);
}

// Challenge state of a character, from its mod-challenge-modes player settings. A challenge counts only below the
// level where mod-challenge-modes turns it off; the dead flag counts at any level.
struct ChallengeState
{
    bool hardcore = false;
    bool hardcoreDead = false;
    bool questOnly = false;
    bool restricting = false;  // any hard mode of the challenge grouping rule (Progression does not count)
    bool selfCrafted = false;
};

ChallengeState MakeChallengeState(PlayerSettingVector const& settings, uint8 level)
{
    auto isOn = [&settings](int32 index)
    { return index >= 0 && static_cast<size_t>(index) < settings.size() && settings[index].value != 0; };

    ChallengeState state;
    bool const active = level < g_Config.challengeDisableLevel;
    state.hardcore = active && isOn(g_Config.hardcoreIndex);
    state.hardcoreDead = isOn(g_Config.hardcoreDeadIndex);
    state.questOnly = active && isOn(g_Config.questOnlyIndex);
    state.selfCrafted = active && isOn(g_Config.selfCraftedIndex);
    for (int32 index : g_Config.restrictingIndexes)
        state.restricting = state.restricting || (active && isOn(index));
    return state;
}

ChallengeState GetChallengeState(Player* player)
{
    if (!player || g_Config.challengeSource.empty())
        return {};

    int32 highest = std::max(
        {g_Config.hardcoreIndex, g_Config.hardcoreDeadIndex, g_Config.questOnlyIndex, g_Config.selfCraftedIndex});
    for (int32 index : g_Config.restrictingIndexes)
        highest = std::max(highest, index);
    PlayerSettingVector settings;
    for (int32 index = 0; index <= highest; ++index)
        settings.push_back(player->GetPlayerSetting(g_Config.challengeSource, index));

    return MakeChallengeState(settings, player->GetLevel());
}

// For a character that is not online: its saved settings row.
ChallengeState GetOfflineChallengeState(ObjectGuid guid)
{
    if (g_Config.challengeSource.empty())
        return {};

    PlayerSettingVector settings;
    if (QueryResult result = CharacterDatabase.Query("SELECT data FROM character_settings WHERE guid = {} AND source = '{}'",
                                                     guid.GetCounter(), g_Config.challengeSource))
        settings = PlayerSettingsStore::ParseSettingsData(result->Fetch()[0].Get<std::string>());

    return MakeChallengeState(settings, sCharacterCache->GetCharacterLevelByGuid(guid));
}

// Why this character may not play on its own, or nullptr when it may.
char const* ChallengeBlockReason(ChallengeState const& state)
{
    if (state.hardcoreDead)
        return "has died on the Hardcore challenge";
    if (state.hardcore && !g_Config.allowHardcore)
        return "is on the Hardcore challenge";
    return nullptr;
}

// Hardcore survival, applied whether or not a real player leads the alt: the playerbots-side flag (rest gate, level
// cap, no teleport, no outdoor PvP) and the "tofu hardcore" strategy in both engines; no "pvp" (attacking enemy
// players). When Hardcore ends (level 80), the strategy is removed again; "pvp" comes back with the next strategy reset.
void ApplyHardcoreSurvival(Player* bot, PlayerbotAI* botAI, bool hardcore)
{
    TofuAutonomousAlt::SetHardcore(bot->GetGUID().GetCounter(), hardcore);

    for (BotState state : { BOT_STATE_COMBAT, BOT_STATE_NON_COMBAT })
    {
        bool const has = botAI->HasStrategy("tofu hardcore", state);
        if (hardcore && !has)
            botAI->ChangeStrategy("+tofu hardcore", state);
        else if (!hardcore && has)
            botAI->ChangeStrategy("-tofu hardcore", state);
    }

    if (hardcore && botAI->HasStrategy("pvp", BOT_STATE_NON_COMBAT))
        botAI->ChangeStrategy("-pvp", BOT_STATE_NON_COMBAT);
}

// Self Crafted: the profession list goes to mod-playerbots and the "tofu self crafted" strategy crafts toward the
// alt's goal. Applied while a real player leads it too.
void ApplySelfCrafted(Player* bot, PlayerbotAI* botAI, bool selfCrafted)
{
    selfCrafted = selfCrafted && g_Config.selfCraftedEnable;
    ObjectGuid::LowType const guid = bot->GetGUID().GetCounter();

    if (selfCrafted)
    {
        auto const itr = g_Config.selfCraftedProfessions.find(bot->getClass());
        std::vector<uint32> skills = itr != g_Config.selfCraftedProfessions.end() ? itr->second : std::vector<uint32>();
        if (skills.empty())
            skills.push_back(SKILL_MINING);  // an empty list would read as "off"
        bool const first = !TofuAutonomousAlt::IsSelfCrafted(bot);
        TofuAutonomousAlt::SetSelfCrafted(guid, skills);
        // Not while grouped with its player: he trains his bots' professions by command.
        if (first && !TofuAutonomousAlt::IsMultiboxAlt(bot))
            TofuAutonomousAlt::LearnProfessions(bot);
    }
    else
        TofuAutonomousAlt::SetSelfCrafted(guid, {});

    bool const has = botAI->HasStrategy("tofu self crafted", BOT_STATE_NON_COMBAT);
    if (selfCrafted && !has)
        botAI->ChangeStrategy("+tofu self crafted", BOT_STATE_NON_COMBAT);
    else if (!selfCrafted && has)
        botAI->ChangeStrategy("-tofu self crafted", BOT_STATE_NON_COMBAT);
}

// At the hub: no master, no questing, grinding, wandering, or following; only the "tofu hub" errands.
void ApplyHubStrategies(PlayerbotAI* botAI)
{
    if (botAI->GetMaster())
        botAI->SetMaster(nullptr);

    for (char const* strategy : { "quest", "grind", "new rpg", "follow", "tofu party", "stay" })
        if (botAI->HasStrategy(strategy, BOT_STATE_NON_COMBAT))
            botAI->ChangeStrategy(std::string("-") + strategy, BOT_STATE_NON_COMBAT);

    if (!botAI->HasStrategy("tofu hub", BOT_STATE_NON_COMBAT))
        botAI->ChangeStrategy("+tofu hub", BOT_STATE_NON_COMBAT);

    botAI->AllowActivity(ALL_ACTIVITY, true);
}

// In the Dungeon Finder or a dungeon: mod-dungeon-clear leads; no plan of its own and no master.
void ApplyDungeonStrategies(PlayerbotAI* botAI, bool inside)
{
    if (inside && botAI->GetMaster())
        botAI->SetMaster(nullptr);

    for (char const* strategy : { "grind", "new rpg", "tofu party", "stay", "tofu hub" })
        if (botAI->HasStrategy(strategy, BOT_STATE_NON_COMBAT))
            botAI->ChangeStrategy(std::string("-") + strategy, BOT_STATE_NON_COMBAT);

    if (inside)
        for (char const* strategy : { "quest", "follow" })
            if (botAI->HasStrategy(strategy, BOT_STATE_NON_COMBAT))
                botAI->ChangeStrategy(std::string("-") + strategy, BOT_STATE_NON_COMBAT);

    botAI->AllowActivity(ALL_ACTIVITY, true);
}

// A party follower: the party leader is its master; it follows, fights with the party, accepts and turns in quests
// at the givers the leader visits ("tofu party"), and runs no quest, grind, or new rpg plan of its own.
void ApplyFollowerStrategies(Player* bot, PlayerbotAI* botAI, ObjectGuid::LowType leaderGuid)
{
    Player* leader = FindConnectedCharacter(ObjectGuid::Create<HighGuid::Player>(leaderGuid));
    if (leader && botAI->GetMaster() != leader)
        botAI->SetMaster(leader);

    if (g_Config.quest && !botAI->HasStrategy("quest", BOT_STATE_NON_COMBAT))
        botAI->ChangeStrategy("+quest", BOT_STATE_NON_COMBAT);

    for (char const* strategy : { "grind", "new rpg", "stay" })
        if (botAI->HasStrategy(strategy, BOT_STATE_NON_COMBAT))
            botAI->ChangeStrategy(std::string("-") + strategy, BOT_STATE_NON_COMBAT);

    for (char const* strategy : { "follow", "tofu party" })
        if (!botAI->HasStrategy(strategy, BOT_STATE_NON_COMBAT))
            botAI->ChangeStrategy(std::string("+") + strategy, BOT_STATE_NON_COMBAT);

    botAI->AllowActivity(ALL_ACTIVITY, true);
    RegroupFollower(bot, leader);

    if (g_CaughtUpThisLogin.insert(bot->GetGUID().GetCounter()).second &&
        TofuAutonomousAlt::GetSettings().learnTrainerSpells)
        TofuAutonomousAlt::LearnClassTrainerSpells(bot);
}

// A ganker on a hunt: no questing, grinding, wandering, following, or stock "pvp" (it attacks only the victims the
// gank rule allows); "tofu gank" hunts out of combat and flees in combat.
// `keepPvp`: a random bot with a temperament keeps the stock pvp strategy, so it also answers other attackers; whom it
// starts a fight with is up to its disposition either way.
void ApplyHuntStrategies(PlayerbotAI* botAI, bool keepPvp = false)
{
    for (char const* strategy : { "quest", "grind", "new rpg", "pvp", "follow", "stay", "tofu party" })
        if (!(keepPvp && !std::strcmp(strategy, "pvp")) && botAI->HasStrategy(strategy, BOT_STATE_NON_COMBAT))
            botAI->ChangeStrategy(std::string("-") + strategy, BOT_STATE_NON_COMBAT);

    for (BotState state : { BOT_STATE_COMBAT, BOT_STATE_NON_COMBAT })
        if (!botAI->HasStrategy("tofu gank", state))
            botAI->ChangeStrategy("+tofu gank", state);

    botAI->AllowActivity(ALL_ACTIVITY, true);
}

void RemoveGankStrategy(PlayerbotAI* botAI)
{
    for (BotState state : { BOT_STATE_COMBAT, BOT_STATE_NON_COMBAT })
        if (botAI->HasStrategy("tofu gank", state))
            botAI->ChangeStrategy("-tofu gank", state);
}

bool IsGankerRole(ObjectGuid::LowType guid)
{
    return g_Config.gankEnable && g_Gankers.contains(guid);
}

void ApplyAutonomousStrategies(Player* bot, ChallengeState const& challenge)
{
    PlayerbotAI* botAI = GET_PLAYERBOT_AI(bot);
    if (!botAI)
        return;

    ApplyHardcoreSurvival(bot, botAI, challenge.hardcore);
    ApplySelfCrafted(bot, botAI, challenge.selfCrafted);
    bool const questOnly = challenge.questOnly;

    ObjectGuid::LowType const self = bot->GetGUID().GetCounter();

    // Grouped with a real player: that player is in charge (follow, commands, trade). Hands off.
    if (GroupedWithRealPlayer(bot))
    {
        RemoveGankStrategy(botAI);
        return;
    }

    auto const hunt = g_GankHunts.find(self);
    if (IsGankerRole(self) && hunt != g_GankHunts.end() && hunt->second.hunting)
    {
        if (bot->GetGroup())
            bot->RemoveFromGroup();
        if (botAI->GetMaster())
            botAI->SetMaster(nullptr);
        ApplyHuntStrategies(botAI);
        return;
    }

    RemoveGankStrategy(botAI);

    if (TofuAutonomousAlt::IsHubVisitActive(self))
    {
        ApplyHubStrategies(botAI);
        return;
    }

    if (botAI->HasStrategy("tofu hub", BOT_STATE_NON_COMBAT))
        botAI->ChangeStrategy("-tofu hub", BOT_STATE_NON_COMBAT);

    if (g_PartyBusy.contains(self))
    {
        ApplyDungeonStrategies(botAI, bot->GetMap() && bot->GetMap()->IsDungeon());
        return;
    }

    auto const role = g_PartyRole.find(self);
    bool const inParty = role != g_PartyRole.end();

    if (inParty && role->second != self)
    {
        ApplyFollowerStrategies(bot, botAI, role->second);
        return;
    }

    // Solo: left over in a group with no real player online (for example, the leader logged out): leave it. A party
    // leader keeps its group.
    if (!inParty && bot->GetGroup())
        bot->RemoveFromGroup();

    if (botAI->GetMaster())
        botAI->SetMaster(nullptr);

    if (botAI->HasStrategy("tofu party", BOT_STATE_NON_COMBAT))
        botAI->ChangeStrategy("-tofu party", BOT_STATE_NON_COMBAT);

    if (g_Config.quest && !botAI->HasStrategy("quest", BOT_STATE_NON_COMBAT))
        botAI->ChangeStrategy("+quest", BOT_STATE_NON_COMBAT);

    // Quest Only earns no kill XP, so a Quest Only alt spends its time on quests instead of grinding.
    bool const grind = g_Config.grind && !questOnly;
    if (grind && !botAI->HasStrategy("grind", BOT_STATE_NON_COMBAT))
        botAI->ChangeStrategy("+grind", BOT_STATE_NON_COMBAT);
    else if (!grind && botAI->HasStrategy("grind", BOT_STATE_NON_COMBAT))
        botAI->ChangeStrategy("-grind", BOT_STATE_NON_COMBAT);

    if (g_Config.newRpg && !botAI->HasStrategy("new rpg", BOT_STATE_NON_COMBAT))
        botAI->ChangeStrategy("+new rpg", BOT_STATE_NON_COMBAT);

    if (botAI->HasStrategy("follow", BOT_STATE_NON_COMBAT))
        botAI->ChangeStrategy("-follow", BOT_STATE_NON_COMBAT);

    if (botAI->HasStrategy("stay", BOT_STATE_NON_COMBAT))
        botAI->ChangeStrategy("-stay", BOT_STATE_NON_COMBAT);

    // A ganker between hunts quests like any alt, but never attacks players through the stock rule.
    if (IsGankerRole(self) && botAI->HasStrategy("pvp", BOT_STATE_NON_COMBAT))
        botAI->ChangeStrategy("-pvp", BOT_STATE_NON_COMBAT);

    botAI->AllowActivity(ALL_ACTIVITY, true);

    // Once per login: learn any class spells it can already afford (level-ups handle the rest).
    if (g_CaughtUpThisLogin.insert(bot->GetGUID().GetCounter()).second &&
        TofuAutonomousAlt::GetSettings().learnTrainerSpells)
        TofuAutonomousAlt::LearnClassTrainerSpells(bot);
}

void SetDesired(ObjectGuid guid, bool enabled)
{
    PlayerSettingsStore::UpdateSetting(guid.GetCounter(), SETTING_SOURCE, SETTING_ENABLED, enabled ? 1 : 0);

    if (Player* player = FindConnectedCharacter(guid))
        player->UpdatePlayerSetting(SETTING_SOURCE, SETTING_ENABLED, enabled ? 1 : 0);

    TofuAutonomousAlt::SetEnabled(guid.GetCounter(), enabled);

    if (enabled)
    {
        g_DesiredBots.insert(guid.GetCounter());
        g_StopWatchElapsed.erase(guid.GetCounter());
    }
    else
    {
        g_DesiredBots.erase(guid.GetCounter());
        g_CaughtUpThisLogin.erase(guid.GetCounter());
        g_StopWatchElapsed[guid.GetCounter()] = 0;
        LogoutAutonomousBot(guid);
    }
}

// `.autoalt reload`: characters no longer enrolled are logged out and cleared as `.autoalt stop` does; the playerbots
// registry clears every Hardcore flag on reload, so the ones still enrolled and playing get theirs back at once.
void ReloadDesiredBots()
{
    std::unordered_set<ObjectGuid::LowType> const previous = g_DesiredBots;
    LoadDesiredBots();

    for (ObjectGuid::LowType lowGuid : previous)
    {
        if (g_DesiredBots.contains(lowGuid))
            continue;

        g_CaughtUpThisLogin.erase(lowGuid);
        g_StopWatchElapsed[lowGuid] = 0;
        LogoutAutonomousBot(ObjectGuid::Create<HighGuid::Player>(lowGuid));
        TofuAutonomousAlt::ClearBotState(lowGuid);
    }

    for (ObjectGuid::LowType lowGuid : g_DesiredBots)
    {
        Player* connected = FindConnectedCharacter(ObjectGuid::Create<HighGuid::Player>(lowGuid));
        if (!connected || !IsPlayerbot(connected))
            continue;
        if (PlayerbotAI* botAI = GET_PLAYERBOT_AI(connected))
            ApplyHardcoreSurvival(connected, botAI, GetChallengeState(connected).hardcore);
    }
}

// Turns a character off for good because of its challenge state (Hardcore, or died on Hardcore).
void TurnOffForChallenge(ObjectGuid guid, char const* reason)
{
    std::string name;
    sCharacterCache->GetCharacterNameByGuid(guid, name);
    LOG_INFO("module", "mod-autonomous-altbots: {} {}; turned off and logged out", name, reason);
    SetDesired(guid, false);
}

bool IsConsoleOrGM(ChatHandler* handler)
{
    WorldSession* session = handler->GetSession();
    return !session || session->GetSecurity() >= SEC_GAMEMASTER;
}

bool ResolveCharacter(ChatHandler* handler, std::string name, ObjectGuid& guid)
{
    if (!normalizePlayerName(name))
    {
        handler->PSendSysMessage("Invalid character name '{}'.", name);
        return false;
    }

    guid = sCharacterCache->GetCharacterGuidByName(name);
    if (!guid)
    {
        handler->PSendSysMessage("Character '{}' was not found.", name);
        return false;
    }

    // Players may only manage characters on their own account.
    if (!IsConsoleOrGM(handler) &&
        sCharacterCache->GetCharacterAccountIdByGuid(guid) != handler->GetSession()->GetAccountId())
    {
        handler->PSendSysMessage("{} is not on your account.", name);
        return false;
    }

    return true;
}

void SendStatus(ChatHandler* handler, ObjectGuid guid)
{
    std::string name;
    sCharacterCache->GetCharacterNameByGuid(guid, name);
    bool desired = g_DesiredBots.contains(guid.GetCounter());
    Player* connected = FindConnectedCharacter(guid);
    char const* state = !connected ? "offline" : (IsPlayerbot(connected) ? "online as bot" : "online as player");

    handler->PSendSysMessage(
        "Autonomous alt {}: {}, {}, level {}.",
        name,
        desired ? "on" : "off",
        state,
        connected ? connected->GetLevel() : sCharacterCache->GetCharacterLevelByGuid(guid));

    if (g_Gankers.contains(guid.GetCounter()))
    {
        auto const hunt = g_GankHunts.find(guid.GetCounter());
        if (!g_Config.gankEnable)
            handler->SendSysMessage("  Role: ganker (gankers are off: AutonomousAltBots.Gank.Enable = 0).");
        else if (hunt != g_GankHunts.end() && hunt->second.hunting)
            handler->PSendSysMessage("  Role: ganker, hunting in {} for {} min ({} kill(s), {} death(s)).",
                                     hunt->second.ground, getMSTimeDiff(hunt->second.since, getMSTime()) / MINUTE /
                                     IN_MILLISECONDS, hunt->second.kills, hunt->second.deaths);
        else
            handler->SendSysMessage("  Role: ganker, questing until it finds targets.");
    }

    if (connected && IsPlayerbot(connected))
    {
        if (TofuAutonomousAlt::IsHubVisitActive(guid.GetCounter()))
            handler->SendSysMessage("  Restocking at the guild hub.");
        std::string const crafted = TofuAutonomousAlt::DescribeSelfCrafted(connected);
        if (!crafted.empty())
            handler->PSendSysMessage("  {}", crafted);
    }
}


// ---- Dungeon runs and hub trips ----

bool ReadyToTravel(Player* bot)
{
    return bot && bot->IsInWorld() && bot->IsAlive() && !bot->IsInCombat() && !bot->IsInFlight() &&
           !bot->IsBeingTeleported() && bot->GetMap() && !bot->GetMap()->Instanceable();
}

ReturnPoint PointOf(Player* bot)
{
    ReturnPoint point;
    point.mapId = bot->GetMapId();
    point.x = bot->GetPositionX();
    point.y = bot->GetPositionY();
    point.z = bot->GetPositionZ();
    point.o = bot->GetOrientation();
    point.set = true;
    return point;
}

void TeleportHome(Player* bot)
{
    bot->TeleportTo(bot->m_homebindMapId, bot->m_homebindX, bot->m_homebindY, bot->m_homebindZ, bot->GetOrientation());
}

// Returns whether the teleport to the return point started (false: no point, or it failed, and the alt goes home).
bool TeleportBack(Player* bot, ReturnPoint const& back)
{
    if (back.set && bot->TeleportTo(back.mapId, back.x, back.y, back.z, back.o))
        return true;
    TeleportHome(bot);
    return false;
}

void StartHubVisit(Player* bot)
{
    TofuAutonomousAlt::HubSettings const hub = TofuAutonomousAlt::GetHubSettings();
    TofuAutonomousAlt::SetHubVisit(bot->GetGUID().GetCounter(), true);
    if (PlayerbotAI* botAI = GET_PLAYERBOT_AI(bot))
        ApplyHubStrategies(botAI);
    bot->TeleportTo(hub.mapId, hub.x, hub.y, hub.z, hub.o);
}

void ClearReturnPoint(ObjectGuid::LowType guid);

// Ends the hub visit state (errands, the tofu hub strategy) without moving the alt.
void FinishHubVisit(Player* bot)
{
    TofuAutonomousAlt::SetHubVisit(bot->GetGUID().GetCounter(), false);
    if (PlayerbotAI* botAI = GET_PLAYERBOT_AI(bot))
        if (botAI->HasStrategy("tofu hub", BOT_STATE_NON_COMBAT))
            botAI->ChangeStrategy("-tofu hub", BOT_STATE_NON_COMBAT);
}

// Back to where it left for the hub. The return point is dropped only once that teleport is under way, so a failed
// teleport keeps it for the next hub escape or rescue.
void EndHubVisit(Player* bot, ReturnPoint const& back)
{
    FinishHubVisit(bot);
    if (TeleportBack(bot, back))
        ClearReturnPoint(bot->GetGUID().GetCounter());
}

// After a level trip: on to a zone for its level, away from the zone it left for the hub (TofuTeleportForLevel). When
// no teleport starts (no destination for its level), it goes back to its return point instead. Returns whether it
// moved on.
bool EndHubVisitMoveOn(Player* bot, ReturnPoint const& back)
{
    FinishHubVisit(bot);
    uint32 const avoidZone =
        back.set ? sMapMgr->GetZoneId(PHASEMASK_NORMAL, back.mapId, back.x, back.y, back.z) : bot->GetZoneId();
    sRandomPlayerbotMgr.TofuTeleportForLevel(bot, avoidZone);
    if (bot->IsBeingTeleported())
    {
        ClearReturnPoint(bot->GetGUID().GetCounter());
        LOG_INFO("module", "mod-autonomous-altbots: {} left the hub for a new zone (level trip)", bot->GetName());
        return true;
    }

    if (TeleportBack(bot, back))
        ClearReturnPoint(bot->GetGUID().GetCounter());
    return false;
}

// A level trip is due once hubLevelInterval levels have been gained since the last hub trip. The first sighting (and a
// level below the recorded one) only records the level.
bool LevelTripDue(uint8& hubLevel, uint8 level)
{
    if (!g_Config.hubLevelInterval)
        return false;
    if (!hubLevel || level < hubLevel)
    {
        hubLevel = level;
        return false;
    }
    return level >= hubLevel + g_Config.hubLevelInterval;
}

// Whether a trip to the hub is due: a level trip (any time), or something to fix and not too soon after the last one.
bool HubTripDue(uint32 needs, uint32 lastHubAt, uint32 now, bool levelTrip)
{
    if (!g_Config.hubEnable)
        return false;
    if (levelTrip)
        return true;
    if (!needs)
        return false;

    // Low ammo goes sooner (GetRestockNeeds reports it only when the hub sells ammo).
    if (needs & TofuAutonomousAlt::RESTOCK_AMMO)
        return !lastHubAt || getMSTimeDiff(lastHubAt, now) >= g_Config.hubMinIntervalMs / 4;

    return !lastHubAt || getMSTimeDiff(lastHubAt, now) >= g_Config.hubMinIntervalMs;
}

bool InHubArea(Player* bot)
{
    TofuAutonomousAlt::HubSettings const hub = TofuAutonomousAlt::GetHubSettings();
    return bot->GetMapId() == hub.mapId && bot->GetExactDist(hub.x, hub.y, hub.z) <= hub.radius;
}

bool PointInHubArea(uint32 mapId, float x, float y, float z)
{
    TofuAutonomousAlt::HubSettings const hub = TofuAutonomousAlt::GetHubSettings();
    if (mapId != hub.mapId)
        return false;
    float const dx = x - hub.x;
    float const dy = y - hub.y;
    float const dz = z - hub.z;
    return dx * dx + dy * dy + dz * dz <= hub.radius * hub.radius;
}

bool IsOpenWorldMap(uint32 mapId)
{
    MapEntry const* entry = sMapStore.LookupEntry(mapId);
    return entry && !entry->Instanceable();
}

// ---- Leaving the guild hub ----

void SaveReturnPoint(ObjectGuid::LowType guid, ReturnPoint const& point)
{
    if (!point.set || !IsOpenWorldMap(point.mapId) || PointInHubArea(point.mapId, point.x, point.y, point.z))
        return;

    g_ReturnPoints[guid] = point;
    CharacterDatabase.Execute(
        "REPLACE INTO tofu_autoalt_return_point (guid, map, x, y, z, o) VALUES ({}, {}, {}, {}, {}, {})", guid,
        point.mapId, point.x, point.y, point.z, point.o);
}

void ClearReturnPoint(ObjectGuid::LowType guid)
{
    if (g_ReturnPoints.erase(guid))
        CharacterDatabase.Execute("DELETE FROM tofu_autoalt_return_point WHERE guid = {}", guid);
}

void LoadReturnPoints()
{
    g_ReturnPoints.clear();
    if (QueryResult result = CharacterDatabase.Query("SELECT guid, map, x, y, z, o FROM tofu_autoalt_return_point"))
    {
        do
        {
            Field* fields = result->Fetch();
            ReturnPoint point;
            point.mapId = fields[1].Get<uint16>();
            point.x = fields[2].Get<float>();
            point.y = fields[3].Get<float>();
            point.z = fields[4].Get<float>();
            point.o = fields[5].Get<float>();
            point.set = true;
            g_ReturnPoints[fields[0].Get<ObjectGuid::LowType>()] = point;
        } while (result->NextRow());
    }
    LOG_INFO("module", "mod-autonomous-altbots: loaded {} saved return point(s)", g_ReturnPoints.size());
}

// Quest NPCs: for each quest, the creatures that start and end it, and for each of those creatures one open-world
// spawn in the normal phase outside the hub. Built once (the first time it is needed after startup).
struct SpawnPoint
{
    uint32 mapId = 0;
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;
    float o = 0.0f;
};

std::unordered_map<uint32, std::vector<uint32>> g_QuestEnders; // quest id -> creature entries
std::unordered_map<uint32, std::vector<uint32>> g_QuestStarters; // quest id -> creature entries
std::unordered_map<uint32, SpawnPoint> g_QuestNpcSpawn; // creature entry -> a spawn
bool g_QuestIndexBuilt = false;

void BuildQuestNpcIndex()
{
    if (g_QuestIndexBuilt)
        return;
    g_QuestIndexBuilt = true;

    std::unordered_set<uint32> wanted;
    for (auto const& [entry, questId] : *sObjectMgr->GetCreatureQuestInvolvedRelationMap())
    {
        g_QuestEnders[questId].push_back(entry);
        wanted.insert(entry);
    }
    for (auto const& [entry, questId] : *sObjectMgr->GetCreatureQuestRelationMap())
    {
        g_QuestStarters[questId].push_back(entry);
        wanted.insert(entry);
    }

    for (auto const& [spawnId, data] : sObjectMgr->GetAllCreatureData())
    {
        if (!wanted.contains(data.id) || g_QuestNpcSpawn.contains(data.id))
            continue;
        if (!(data.phaseMask & PHASEMASK_NORMAL) || !IsOpenWorldMap(data.mapid))
            continue;
        if (PointInHubArea(data.mapid, data.posX, data.posY, data.posZ))
            continue;

        g_QuestNpcSpawn[data.id] = { data.mapid, data.posX, data.posY, data.posZ, data.orientation };
    }

    LOG_INFO("module", "mod-autonomous-altbots: quest NPC index: {} quest(s) with an ender, {} NPC spawn(s)",
             g_QuestEnders.size(), g_QuestNpcSpawn.size());
}

// The quest NPC to go to: a quest in the log that is complete (its ender) before one that is not (its ender, else its
// starter), nearest the alt's level first. Hostile NPCs and quests too far above a Hardcore alt are skipped.
bool ChooseQuestTarget(Player* bot, bool hardcore, SpawnPoint& target, Quest const*& chosen)
{
    BuildQuestNpcIndex();

    FactionTemplateEntry const* botFaction = bot->GetFactionTemplateEntry();
    int32 const botLevel = static_cast<int32>(bot->GetLevel());
    int32 const maxAbove = static_cast<int32>(TofuAutonomousAlt::GetSettings().hardcoreMaxLevelsAbove);
    int32 bestScore = std::numeric_limits<int32>::max();
    chosen = nullptr;

    for (uint16 slot = 0; slot < MAX_QUEST_LOG_SIZE; ++slot)
    {
        uint32 const questId = bot->GetQuestSlotQuestId(slot);
        Quest const* quest = questId ? sObjectMgr->GetQuestTemplate(questId) : nullptr;
        if (!quest)
            continue;

        QuestStatus const status = bot->GetQuestStatus(questId);
        if (status != QUEST_STATUS_COMPLETE && status != QUEST_STATUS_INCOMPLETE)
            continue;

        int32 const level = quest->GetQuestLevel() > 0 ? quest->GetQuestLevel() : botLevel;
        if (hardcore && level > botLevel + maxAbove)
            continue;

        std::vector<uint32> npcs;
        if (auto const itr = g_QuestEnders.find(questId); itr != g_QuestEnders.end())
            npcs = itr->second;
        if (status == QUEST_STATUS_INCOMPLETE)
            if (auto const itr = g_QuestStarters.find(questId); itr != g_QuestStarters.end())
                npcs.insert(npcs.end(), itr->second.begin(), itr->second.end());

        int32 const score = (status == QUEST_STATUS_COMPLETE ? 0 : 1000) + std::abs(level - botLevel);
        if (score >= bestScore)
            continue;

        for (uint32 entry : npcs)
        {
            auto const spawn = g_QuestNpcSpawn.find(entry);
            if (spawn == g_QuestNpcSpawn.end())
                continue;

            CreatureTemplate const* creature = sObjectMgr->GetCreatureTemplate(entry);
            if (!creature)
                continue;

            FactionTemplateEntry const* faction = sFactionTemplateStore.LookupEntry(creature->faction);
            if (faction && botFaction && faction->IsHostileTo(*botFaction))
                continue;

            target = spawn->second;
            chosen = quest;
            bestScore = score;
            break;
        }
    }

    return chosen != nullptr;
}

// Teleports an alt out of the hub: to its saved return point, else to an NPC of a quest in its log, else (not Hardcore)
// to a zone for its level. Returns whether it left.
bool LeaveHub(Player* bot, char const* why)
{
    ObjectGuid::LowType const guid = bot->GetGUID().GetCounter();
    bool const hardcore = GetChallengeState(bot).hardcore;

    if (auto const itr = g_ReturnPoints.find(guid); itr != g_ReturnPoints.end())
    {
        // The point is dropped only once the teleport is under way, or when it is not in the open world.
        ReturnPoint const back = itr->second;
        if (!IsOpenWorldMap(back.mapId))
            ClearReturnPoint(guid);
        else if (bot->TeleportTo(back.mapId, back.x, back.y, back.z, back.o))
        {
            ClearReturnPoint(guid);
            LOG_INFO("module", "mod-autonomous-altbots: {} {}; left the hub (return point)", bot->GetName(), why);
            return true;
        }
    }

    SpawnPoint target;
    Quest const* quest = nullptr;
    if (g_Config.hubEscapeQuestTarget && ChooseQuestTarget(bot, hardcore, target, quest) &&
        bot->TeleportTo(target.mapId, target.x, target.y, target.z, target.o))
    {
        LOG_INFO("module", "mod-autonomous-altbots: {} {}; left the hub (quest {} \"{}\")", bot->GetName(), why,
                 quest->GetQuestId(), quest->GetTitle());
        return true;
    }

    if (!hardcore)
    {
        // TofuTeleportForLevel does nothing when it finds no destination for the level: count only a teleport that
        // started.
        sRandomPlayerbotMgr.TofuTeleportForLevel(bot);
        if (bot->IsBeingTeleported())
        {
            LOG_INFO("module", "mod-autonomous-altbots: {} {}; left the hub (level zone)", bot->GetName(), why);
            return true;
        }
    }

    // Last resort: its hearthstone, when it is bound outside the hub (with Hearth.Enable, an inn of its leveling zone).
    if (IsOpenWorldMap(bot->m_homebindMapId) &&
        !PointInHubArea(bot->m_homebindMapId, bot->m_homebindX, bot->m_homebindY, bot->m_homebindZ) &&
        bot->TeleportTo(bot->m_homebindMapId, bot->m_homebindX, bot->m_homebindY, bot->m_homebindZ,
                        bot->GetOrientation()))
    {
        LOG_INFO("module", "mod-autonomous-altbots: {} {}; left the hub (hearthstone)", bot->GetName(), why);
        return true;
    }

    if (g_HubStayLogged.insert(guid).second)
        LOG_INFO("module",
                 "mod-autonomous-altbots: {} {}; stays at the hub for now (no return point, no quest NPC, no "
                 "level-zone destination, and its hearthstone is in the hub); tries again after Hub.Escape.IdleSeconds",
                 bot->GetName(), why);
    return false;
}

// ---- Hearthstone in the leveling zone ----

// Innkeeper spawns in the open world, normal phase, outside the hub, by map. Built once at startup (Hearth.Enable).
struct InnSpawn
{
    uint32 entry = 0;
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;
    float o = 0.0f;
};

std::unordered_map<uint32, std::vector<InnSpawn>> g_InnSpawns; // map id -> innkeepers
bool g_InnIndexBuilt = false;

void BuildInnIndex()
{
    if (g_InnIndexBuilt)
        return;
    g_InnIndexBuilt = true;

    std::size_t count = 0;
    for (auto const& [spawnId, data] : sObjectMgr->GetAllCreatureData())
    {
        CreatureTemplate const* creature = sObjectMgr->GetCreatureTemplate(data.id);
        if (!creature)
            continue;
        uint32 const npcflag = data.npcflag ? data.npcflag : creature->npcflag;
        if (!(npcflag & UNIT_NPC_FLAG_INNKEEPER))
            continue;
        if (!(data.phaseMask & PHASEMASK_NORMAL) || !IsOpenWorldMap(data.mapid))
            continue;
        if (PointInHubArea(data.mapid, data.posX, data.posY, data.posZ))
            continue;

        g_InnSpawns[data.mapid].push_back({ data.id, data.posX, data.posY, data.posZ, data.orientation });
        ++count;
    }

    LOG_INFO("module", "mod-autonomous-altbots: hearthstone index: {} innkeeper spawn(s) on {} map(s)", count,
             g_InnSpawns.size());
}

// Every 2 minutes at most: an alt out questing whose hearthstone is on another map, farther than RebindDistance, or in
// the hub binds at the nearest friendly innkeeper within MaxInnDistance on its map (no walk; SetHomebind writes
// character_homebind). Not on a hub trip, in a party's dungeon phase, at the hub, or with a real player.
void UpdateHearth(Player* bot)
{
    if (!g_Config.hearthEnable)
        return;

    ObjectGuid::LowType const guid = bot->GetGUID().GetCounter();
    uint32 const now = getMSTime();
    if (auto const itr = g_HearthCheckedAt.find(guid);
        itr != g_HearthCheckedAt.end() && getMSTimeDiff(itr->second, now) < 2 * MINUTE * IN_MILLISECONDS)
        return;

    if (!ReadyToTravel(bot) || InHubArea(bot) || GroupedWithRealPlayer(bot) ||
        TofuAutonomousAlt::IsHubVisitActive(guid) || g_PartyBusy.contains(guid))
        return;

    g_HearthCheckedAt[guid] = now;

    bool const homeInHub = PointInHubArea(bot->m_homebindMapId, bot->m_homebindX, bot->m_homebindY, bot->m_homebindZ);
    if (!homeInHub && bot->m_homebindMapId == bot->GetMapId() &&
        bot->GetExactDist(bot->m_homebindX, bot->m_homebindY, bot->m_homebindZ) <= g_Config.hearthRebindDistance)
        return;

    BuildInnIndex();
    auto const inns = g_InnSpawns.find(bot->GetMapId());
    if (inns == g_InnSpawns.end())
        return;

    FactionTemplateEntry const* botFaction = bot->GetFactionTemplateEntry();
    InnSpawn const* best = nullptr;
    float bestDist = g_Config.hearthMaxInnDistance;
    for (InnSpawn const& inn : inns->second)
    {
        float const dist = bot->GetExactDist(inn.x, inn.y, inn.z);
        if (dist > bestDist)
            continue;

        CreatureTemplate const* creature = sObjectMgr->GetCreatureTemplate(inn.entry);
        if (!creature)
            continue;
        FactionTemplateEntry const* faction = sFactionTemplateStore.LookupEntry(creature->faction);
        if (faction && botFaction && (faction->IsHostileTo(*botFaction) || botFaction->IsHostileTo(*faction)))
            continue;

        best = &inn;
        bestDist = dist;
    }
    if (!best)
        return;

    WorldLocation const bind(bot->GetMapId(), best->x, best->y, best->z, best->o);
    bot->SetHomebind(bind, sMapMgr->GetAreaId(PHASEMASK_NORMAL, bind));

    CreatureTemplate const* creature = sObjectMgr->GetCreatureTemplate(best->entry);
    AreaTableEntry const* zone = sAreaTableStore.LookupEntry(sMapMgr->GetZoneId(PHASEMASK_NORMAL, bind));
    LOG_INFO("module", "mod-autonomous-altbots: {} bound its hearthstone at {} ({})", bot->GetName(),
             creature ? creature->Name : std::to_string(best->entry), zone ? zone->area_name[0] : "unknown zone");
}

// Online members of a party that play as bots and are not with a real player.
std::vector<Player*> OnlinePartyBots(Party const& party)
{
    std::vector<Player*> members;
    for (ObjectGuid::LowType lowGuid : party.members)
    {
        if (!g_DesiredBots.contains(lowGuid))
            continue;
        Player* member = FindConnectedCharacter(ObjectGuid::Create<HighGuid::Player>(lowGuid));
        if (member && member->IsInWorld() && IsPlayerbot(member) && !GroupedWithRealPlayer(member))
            members.push_back(member);
    }
    return members;
}

void ClearRunFlags(std::vector<ObjectGuid::LowType> const& members, ObjectGuid leader)
{
    for (ObjectGuid::LowType guid : members)
    {
        TofuAutonomousAlt::SetDungeonBusy(guid, false);
        TofuAutonomousAlt::SetLfgRoles(guid, 0);
    }
    if (!leader.IsEmpty())
        TofuAutonomousAlt::CancelDungeonClear(leader);
}

// LFG dungeons (normal, not seasonal) that no member is locked out of.
std::vector<lfg::LFGDungeonData const*> CandidateDungeons(std::vector<Player*> const& members, Group* group)
{
    std::vector<lfg::LFGDungeonData const*> candidates;
    for (Player* member : members)
        sLFGMgr->InitializeLockedDungeons(member, group);

    for (uint32 i = 0; i < sLFGDungeonStore.GetNumRows(); ++i)
    {
        LFGDungeonEntry const* entry = sLFGDungeonStore.LookupEntry(i);
        if (!entry)
            continue;

        lfg::LFGDungeonData const* data = sLFGMgr->GetLFGDungeon(entry->ID);
        if (!data || data->type != lfg::LFG_TYPE_DUNGEON || data->difficulty != DUNGEON_DIFFICULTY_NORMAL ||
            data->seasonal)
            continue;

        bool locked = false;
        for (Player* member : members)
            if (sLFGMgr->GetLockedDungeons(member->GetGUID()).contains(data->Entry()))
                locked = true;

        if (!locked)
            candidates.push_back(data);
    }
    return candidates;
}

// Tries to put the grouped party in the Dungeon Finder. Returns true when it is queued.
bool TryQueueDungeon(Party& party, PartyRun& run, Player* leader, std::vector<Player*> const& grouped, uint32 now)
{
    if (!g_Config.dungeonEnable || grouped.size() < 2)
        return false;

    if (run.nextDungeonAt && static_cast<int32>(run.nextDungeonAt - now) > 0)
        return false;

    Group* group = leader->GetGroup();
    if (!group || group->GetLeaderGUID() != leader->GetGUID())
        return false;

    bool restricted = false;
    bool hardcore = false;
    uint8 lowest = 255;
    for (Player* member : grouped)
    {
        if (!ReadyToTravel(member))
            return false;
        ChallengeState const state = GetChallengeState(member);
        restricted = restricted || state.restricting;
        hardcore = hardcore || state.hardcore;
        lowest = std::min<uint8>(lowest, member->GetLevel());
    }

    if (lowest < g_Config.dungeonMinLevel)
    {
        run.status = "questing (dungeons from level " + std::to_string(g_Config.dungeonMinLevel) + ")";
        return false;
    }

    if (restricted && (grouped.size() < PARTY_MAX_MEMBERS || party.members.size() < PARTY_MAX_MEMBERS))
    {
        run.status = "questing (a challenge party goes to dungeons only as a full five)";
        return false;
    }

    // One tank and one healer; everyone else (a second tank or healer too) queues as damage.
    std::vector<std::pair<Player*, uint8>> roles;
    bool tank = false;
    bool healer = false;
    for (Player* member : grouped)
    {
        uint8 role = lfg::PLAYER_ROLE_DAMAGE;
        if (!tank && PlayerbotAI::IsTank(member))
        {
            role = lfg::PLAYER_ROLE_TANK;
            tank = true;
        }
        else if (!healer && PlayerbotAI::IsHeal(member))
        {
            role = lfg::PLAYER_ROLE_HEALER;
            healer = true;
        }
        roles.emplace_back(member, role);
    }

    if (grouped.size() >= PARTY_MAX_MEMBERS && (!tank || !healer))
    {
        run.status = "questing (a full party needs a tank and a healer for the Dungeon Finder)";
        return false;
    }

    std::vector<lfg::LFGDungeonData const*> candidates = CandidateDungeons(grouped, group);
    if (candidates.empty())
    {
        run.status = "questing (no dungeon open to every member)";
        return false;
    }

    lfg::LFGDungeonData const* chosen = nullptr;
    for (lfg::LFGDungeonData const* data : candidates)
        if (!party.clearedDungeons.contains(data->id) && (!chosen || data->minlevel < chosen->minlevel))
            chosen = data;

    if (!chosen)
    {
        if (!g_Config.dungeonRepeatPerLevel || lowest <= run.lastRepeatLevel)
        {
            run.status = "questing (every dungeon in range cleared; repeats at the next level)";
            return false;
        }
        chosen = candidates[urand(0, candidates.size() - 1)];
        run.lastRepeatLevel = lowest;
    }

    uint8 leaderRoles = lfg::PLAYER_ROLE_DAMAGE;
    std::vector<ObjectGuid::LowType> guids;
    for (auto const& [member, role] : roles)
    {
        ObjectGuid::LowType const guid = member->GetGUID().GetCounter();
        guids.push_back(guid);
        TofuAutonomousAlt::SetDungeonBusy(guid, true);
        TofuAutonomousAlt::SetLfgRoles(guid, role);
        if (member == leader)
            leaderRoles = role;
    }
    leaderRoles |= lfg::PLAYER_ROLE_LEADER;

    TofuAutonomousAlt::RequestDungeonClear(leader->GetGUID(), hardcore);

    lfg::LfgDungeonSet dungeons;
    dungeons.insert(chosen->id);
    sLFGMgr->JoinLfg(leader, leaderRoles, dungeons, "");

    if (sLFGMgr->GetState(group->GetGUID()) == lfg::LFG_STATE_NONE &&
        sLFGMgr->GetState(leader->GetGUID()) == lfg::LFG_STATE_NONE)
    {
        ClearRunFlags(guids, leader->GetGUID());
        run.nextDungeonAt = now + 10 * MINUTE * IN_MILLISECONDS;
        run.status = "questing (the Dungeon Finder refused " + chosen->name + ")";
        return false;
    }

    run.phase = PartyPhase::Queued;
    run.since = now;
    run.leader = leader->GetGUID();
    run.groupGuid = group->GetGUID();
    run.dungeonId = chosen->id;
    run.hardcore = hardcore;
    run.cleared = false;
    run.memberCount = static_cast<uint32>(grouped.size());
    run.status = "queued for " + chosen->name;
    LOG_INFO("module", "mod-autonomous-altbots: party {} queued for {} ({} member(s), {} filled)", party.name,
             chosen->name, grouped.size(), grouped.size() < PARTY_MAX_MEMBERS ? "rest" : "none");
    return true;
}

void EndDungeonRun(Party& party, PartyRun& run, bool cleared, char const* why, uint32 now)
{
    run.cleared = cleared;
    for (Player* member : OnlinePartyBots(party))
    {
        if (!member->GetMap() || !member->GetMap()->IsDungeon())
            continue;

        if (member->isDead() && !GetChallengeState(member).hardcore)
        {
            member->ResurrectPlayer(0.5f);
            member->SpawnCorpseBones();
        }
        sLFGMgr->TeleportPlayer(member, true);
    }

    if (cleared)
    {
        party.clearedDungeons.insert(run.dungeonId);
        CharacterDatabase.Execute("REPLACE INTO tofu_autoalt_party_dungeon (party_id, dungeon_id) VALUES ({}, {})",
                                  party.id, run.dungeonId);
    }

    LOG_INFO("module", "mod-autonomous-altbots: party {} dungeon run ended: {}", party.name, why);
    run.phase = PartyPhase::Leaving;
    run.since = now;
    run.status = std::string("leaving the dungeon (") + why + ")";
}

void FinishLeaving(Party& party, PartyRun& run, uint32 now)
{
    for (Player* member : OnlinePartyBots(party))
    {
        if (member->GetGroup())
            member->RemoveFromGroup();  // the fill bots are released when the leader leaves; the party regroups

        // Back at the dungeon entrance: the saved point is no longer needed. At the hub (homebind): it takes them back.
        if (!InHubArea(member) && !(member->GetMap() && member->GetMap()->IsDungeon()))
            ClearReturnPoint(member->GetGUID().GetCounter());
    }

    ClearRunFlags(party.members, run.leader);
    run.nextDungeonAt = now + (run.cleared ? g_Config.dungeonClearedCooldownMs : g_Config.dungeonRetryCooldownMs);
    run.phase = PartyPhase::Open;
    run.since = now;
    run.status = "questing";
}

void ProcessPartyRuns(bool active)
{
    g_PartyBusy.clear();
    uint32 const now = getMSTime();

    for (auto& [partyId, party] : g_Parties)
    {
        PartyRun& run = g_PartyRuns[partyId];
        std::vector<Player*> const online = OnlinePartyBots(party);

        switch (run.phase)
        {
            case PartyPhase::Open:
            {
                if (!active || !g_Config.partyEnable)
                    break;

                // The members grouped under one leader this check (ProcessParties).
                Player* leader = nullptr;
                std::vector<Player*> grouped;
                for (Player* member : online)
                {
                    auto const role = g_PartyRole.find(member->GetGUID().GetCounter());
                    if (role == g_PartyRole.end())
                        continue;
                    grouped.push_back(member);
                    if (role->second == member->GetGUID().GetCounter())
                        leader = member;
                }

                if (!leader || grouped.size() < 2)
                {
                    run.status = online.empty() ? "offline" : "questing";
                    break;
                }

                // Restock first: a trip to the hub for the whole party.
                uint32 needs = 0;
                bool ready = true;
                for (Player* member : grouped)
                {
                    needs |= TofuAutonomousAlt::GetRestockNeeds(member);
                    ready = ready && ReadyToTravel(member);
                }

                // The leader is the lowest-level member, so the party's level trips follow its level.
                uint8 const partyLevel = leader->GetLevel();
                bool const levelTrip = LevelTripDue(run.hubLevel, partyLevel);
                if (ready && HubTripDue(needs, run.lastHubAt, now, levelTrip))
                {
                    run.back = PointOf(leader);
                    run.moveOn = levelTrip;
                    run.hubLevel = partyLevel;
                    run.phase = PartyPhase::Hub;
                    run.since = now;
                    run.memberCount = static_cast<uint32>(grouped.size());
                    run.status = "restocking at the guild hub";
                    for (Player* member : grouped)
                    {
                        SaveReturnPoint(member->GetGUID().GetCounter(), run.back);
                        StartHubVisit(member);
                    }
                    break;
                }

                if (TryQueueDungeon(party, run, leader, grouped, now))
                {
                    // Where to go back to if the run ends at the homebind (the hub) or a logout cuts it short.
                    ReturnPoint const back = PointOf(leader);
                    for (Player* member : grouped)
                        SaveReturnPoint(member->GetGUID().GetCounter(), back);
                }
                else if (run.status.rfind("questing", 0) != 0)
                    run.status = "questing";
                break;
            }
            case PartyPhase::Queued:
            {
                Player* leader = FindConnectedCharacter(run.leader);
                Group* group = leader ? leader->GetGroup() : nullptr;
                if (!leader || !group)
                {
                    // The core's LFG scripts take the group out of the queue on the leader's logout or removal; this
                    // covers any path they miss.
                    if (!run.groupGuid.IsEmpty() && sLFGMgr->GetState(run.groupGuid) != lfg::LFG_STATE_NONE)
                        sLFGMgr->LeaveLfg(run.groupGuid);
                    ClearRunFlags(party.members, run.leader);
                    for (ObjectGuid::LowType member : party.members)
                        ClearReturnPoint(member);
                    run.phase = PartyPhase::Open;
                    run.nextDungeonAt = now + 10 * MINUTE * IN_MILLISECONDS;
                    run.status = "questing (the queue ended: the leader left)";
                    break;
                }

                if (leader->GetMap() && leader->GetMap()->IsDungeon())
                {
                    run.phase = PartyPhase::Dungeon;
                    run.since = now;
                    run.groupGuid = group->GetGUID();
                    run.memberCount = static_cast<uint32>(online.size());
                    lfg::LFGDungeonData const* data = sLFGMgr->GetLFGDungeon(run.dungeonId);
                    run.status = std::string("clearing ") + (data ? data->name : "a dungeon");
                    break;
                }

                bool const inQueue = sLFGMgr->GetState(group->GetGUID()) != lfg::LFG_STATE_NONE ||
                                     sLFGMgr->GetState(leader->GetGUID()) != lfg::LFG_STATE_NONE;
                bool const timedOut = getMSTimeDiff(run.since, now) > g_Config.dungeonQueueTimeoutMs;
                if ((!inQueue && getMSTimeDiff(run.since, now) > 15 * IN_MILLISECONDS) || timedOut)
                {
                    if (inQueue)
                    {
                        sLFGMgr->LeaveLfg(group->GetGUID());
                        sLFGMgr->LeaveAllLfgQueues(leader->GetGUID(), true, group->GetGUID());
                    }
                    ClearRunFlags(party.members, run.leader);
                    for (ObjectGuid::LowType member : party.members)
                        ClearReturnPoint(member);
                    run.phase = PartyPhase::Open;
                    run.nextDungeonAt = now + 10 * MINUTE * IN_MILLISECONDS;
                    run.status = timedOut ? "questing (the queue timed out)" : "questing (the queue ended)";
                }
                break;
            }
            case PartyPhase::Dungeon:
            {
                Player* leader = FindConnectedCharacter(run.leader);
                bool cleared = false;
                if (TofuAutonomousAlt::ConsumeDungeonClearResult(run.groupGuid.GetCounter(), cleared))
                    EndDungeonRun(party, run, cleared, cleared ? "all bosses cleared" : "the clear stopped", now);
                else if (!leader || !leader->GetMap() || !leader->GetMap()->IsDungeon())
                    EndDungeonRun(party, run, false, "the leader left the dungeon", now);
                else if (run.hardcore && online.size() < run.memberCount)
                    EndDungeonRun(party, run, false, "a Hardcore member died", now);
                else if (getMSTimeDiff(run.since, now) > g_Config.dungeonRunTimeoutMs)
                    EndDungeonRun(party, run, false, "the run timed out", now);
                break;
            }
            case PartyPhase::Leaving:
            {
                uint32 const elapsed = getMSTimeDiff(run.since, now);
                bool anyInside = false;
                for (Player* member : online)
                {
                    if (!member->GetMap() || !member->GetMap()->IsDungeon() || member->IsBeingTeleported())
                        continue;
                    anyInside = true;
                    if (elapsed > 20 * IN_MILLISECONDS)
                        TeleportHome(member);
                    else if (elapsed > 10 * IN_MILLISECONDS)
                        member->TeleportToEntryPoint();
                }

                if (!anyInside || elapsed > 40 * IN_MILLISECONDS)
                    FinishLeaving(party, run, now);
                break;
            }
            case PartyPhase::Hub:
            {
                bool allDone = true;
                for (Player* member : online)
                    if (TofuAutonomousAlt::IsHubVisitActive(member->GetGUID().GetCounter()) &&
                        !TofuAutonomousAlt::IsHubVisitDone(member->GetGUID().GetCounter()))
                        allDone = false;

                if (allDone || getMSTimeDiff(run.since, now) > g_Config.hubMaxMs || !active)
                {
                    // After a level trip the leader goes on to a new zone and the followers stay until the next check's
                    // regroup teleport brings them to it; a Hardcore party (or one with no leader at the hub) goes
                    // back.
                    Player* moveOnLeader = nullptr;
                    if (run.moveOn && active)
                        for (Player* member : online)
                        {
                            ObjectGuid::LowType const guid = member->GetGUID().GetCounter();
                            auto const role = g_PartyRole.find(guid);
                            if (role != g_PartyRole.end() && role->second == guid &&
                                TofuAutonomousAlt::IsHubVisitActive(guid) && !GetChallengeState(member).hardcore)
                                moveOnLeader = member;
                        }

                    if (moveOnLeader)
                    {
                        bool const movedOn = EndHubVisitMoveOn(moveOnLeader, run.back);
                        for (Player* member : online)
                        {
                            if (member == moveOnLeader ||
                                !TofuAutonomousAlt::IsHubVisitActive(member->GetGUID().GetCounter()))
                                continue;
                            if (movedOn)
                            {
                                FinishHubVisit(member);
                                ClearReturnPoint(member->GetGUID().GetCounter());
                            }
                            else
                                EndHubVisit(member, run.back);
                        }
                    }
                    else
                        for (Player* member : online)
                            if (TofuAutonomousAlt::IsHubVisitActive(member->GetGUID().GetCounter()))
                                EndHubVisit(member, run.back);
                    run.moveOn = false;
                    run.phase = PartyPhase::Open;
                    run.since = now;
                    run.lastHubAt = now;
                    run.status = "questing";
                }
                break;
            }
        }

        if (run.phase == PartyPhase::Queued || run.phase == PartyPhase::Dungeon || run.phase == PartyPhase::Leaving)
            for (ObjectGuid::LowType guid : party.members)
                g_PartyBusy.insert(guid);
    }
}

// Alts that play alone this check (not grouped as a party, not busy with one): their own hub trips.
void ProcessSoloHubs(bool active)
{
    uint32 const now = getMSTime();
    for (ObjectGuid::LowType lowGuid : g_DesiredBots)
    {
        SoloHub& hub = g_SoloHub[lowGuid];
        Player* bot = FindConnectedCharacter(ObjectGuid::Create<HighGuid::Player>(lowGuid));
        if (!bot || !bot->IsInWorld() || !IsPlayerbot(bot))
        {
            if (hub.active)
                TofuAutonomousAlt::SetHubVisit(lowGuid, false);
            hub.active = false;
            continue;
        }

        if (hub.active)
        {
            if (TofuAutonomousAlt::IsHubVisitDone(lowGuid) || getMSTimeDiff(hub.since, now) > g_Config.hubMaxMs ||
                !active || GroupedWithRealPlayer(bot))
            {
                // A level trip goes on to a new zone (never for Hardcore alts, which go back to where they were).
                if (hub.moveOn && active && !GroupedWithRealPlayer(bot) && !GetChallengeState(bot).hardcore)
                    EndHubVisitMoveOn(bot, hub.back);
                else
                    EndHubVisit(bot, hub.back);
                hub.active = false;
                hub.moveOn = false;
                hub.lastHubAt = now;
            }
            continue;
        }

        if (!active || g_PartyRole.contains(lowGuid) || g_PartyBusy.contains(lowGuid) || GroupedWithRealPlayer(bot) ||
            TofuAutonomousAlt::IsHubVisitActive(lowGuid))
            continue;

        uint8 const level = bot->GetLevel();
        bool const levelTrip = LevelTripDue(hub.hubLevel, level);
        if (!ReadyToTravel(bot) || !HubTripDue(TofuAutonomousAlt::GetRestockNeeds(bot), hub.lastHubAt, now, levelTrip))
            continue;

        hub.moveOn = levelTrip;
        hub.hubLevel = level;
        hub.back = PointOf(bot);
        SaveReturnPoint(lowGuid, hub.back);
        hub.active = true;
        hub.since = now;
        StartHubVisit(bot);
    }
}

// An alt that logged in at the hub or inside a dungeon with nothing to do there (a trip or run cut short by a logout),
// or that has stood idle at the hub (its homebind may be the hub), goes back to its quests (Hub.Escape.Enable) or,
// with that off, home.
// ---- Gankers ----

std::string ZoneName(uint32 zoneId)
{
    AreaTableEntry const* area = sAreaTableStore.LookupEntry(zoneId);
    if (!area)
        return "zone " + std::to_string(zoneId);
    char const* name = area->area_name[sWorld->GetDefaultDbcLocale()];
    return name && *name ? name : "zone " + std::to_string(zoneId);
}

char const* TierName(TofuAutonomousAlt::GankTier tier)
{
    switch (tier)
    {
        case TofuAutonomousAlt::GankTier::MAP:
            return "map ganker";
        case TofuAutonomousAlt::GankTier::ASSASSIN:
            return "assassin";
        default:
            return "ganker";
    }
}

// A random bot back from a hunt gets its random-bot strategies again (quest, grind, new rpg, pvp, and the rest).
void RestoreRandomBotStrategies(Player* bot)
{
    if (!bot || !sRandomPlayerbotMgr.IsRandomBot(bot))
        return;

    if (PlayerbotAI* botAI = GET_PLAYERBOT_AI(bot))
        botAI->ResetStrategies();
}

void EndHunt(Player* bot, GankHunt& hunt, char const* why)
{
    if (hunt.hunting && bot)
    {
        LOG_INFO("module", "mod-autonomous-altbots: {} {} left {} ({} kill(s), {} death(s)): {}",
                 TierName(TofuAutonomousAlt::GetGankTier(bot)), bot->GetName(), hunt.ground, hunt.kills, hunt.deaths,
                 why);
        RestoreRandomBotStrategies(bot);
    }

    ObjectGuid::LowType const guid = bot ? bot->GetGUID().GetCounter() : 0;
    hunt = GankHunt();
    if (guid)
        TofuAutonomousAlt::SetHunting(guid, false);
}

// Picks a hunting ground: the open-world map with the most victims this ganker may attack, and the graveyard
// (friendly or neutral to the ganker) nearest one of them there, real players before bots. False when no victim
// exists anywhere.
bool StartHunt(Player* bot, GankHunt& hunt, std::vector<Player*> const& world, uint32 now)
{
    std::unordered_map<uint32, uint32> perMap;
    for (Player* candidate : world)
        if (TofuAutonomousAlt::IsGankVictim(bot, candidate, false) &&
            !TofuAutonomousAlt::IsGankTargetTaken(bot, candidate))
            ++perMap[candidate->GetMapId()];

    if (perMap.empty())
        return false;

    uint32 mapId = 0;
    uint32 most = 0;
    for (auto const& [id, count] : perMap)
        if (count > most)
        {
            mapId = id;
            most = count;
        }

    Player* target = nullptr;
    for (Player* candidate : world)
    {
        if (candidate->GetMapId() != mapId || !TofuAutonomousAlt::IsGankVictim(bot, candidate, false) ||
            TofuAutonomousAlt::IsGankTargetTaken(bot, candidate))
            continue;
        bool const client = IsRealPlayer(candidate) || IsSelfBot(candidate);
        if (!target || (client && !(IsRealPlayer(target) || IsSelfBot(target))))
            target = candidate;
    }

    if (!target)
        return false;

    float const huntRange = TofuAutonomousAlt::GetGankSettings().huntRange;
    bool const alreadyThere = bot->GetMapId() == mapId && bot->IsWithinDist(target, huntRange);
    if (!alreadyThere)
    {
        GraveyardStruct const* grave = sGraveyard->GetClosestGraveyard(
            mapId, target->GetPositionX(), target->GetPositionY(), target->GetPositionZ(), bot->GetTeamId(),
            target->GetAreaId(), target->GetZoneId(), bot->getClass() == CLASS_DEATH_KNIGHT);
        if (!grave || grave->Map != mapId)
            return false;

        if (!bot->TeleportTo(grave->Map, grave->x, grave->y, grave->z, bot->GetOrientation()))
            return false;
    }

    hunt = GankHunt();
    hunt.hunting = true;
    hunt.since = now;
    hunt.lastVictimAt = now;
    hunt.mapId = mapId;
    hunt.ground = ZoneName(target->GetZoneId());
    TofuAutonomousAlt::SetHunting(bot->GetGUID().GetCounter(), true);
    LOG_INFO("module", "mod-autonomous-altbots: {} {} hunts in {} ({} target(s) on that map)",
             TierName(TofuAutonomousAlt::GetGankTier(bot)), bot->GetName(), hunt.ground, most);
    return true;
}

// Farther than this from its victim, an assassin does not ride but starts from a flight master again; a victim with no
// flight master this close is not hunted.
constexpr float ASSASSIN_MAX_RIDE = 3000.0f;

// Brings an assassin to the flight master nearest the victim that its own faction can use, unless `onlyIfCloser` and it
// is as close already. False when there is none within ASSASSIN_MAX_RIDE of the victim or the teleport fails.
bool TravelToVictim(Player* bot, Player* victim, bool onlyIfCloser)
{
    WorldPosition const position(victim);
    float const own = bot->GetMapId() == victim->GetMapId() ? bot->GetExactDist2d(victim) : std::numeric_limits<float>::max();
    TravelMgr::FlightMasterInfo const* master = sTravelMgr.GetNearestRideableFlightMaster(bot->GetTeamId(), position);
    float const fromMaster = master ? position.GetExactDist2d(master->pos) : std::numeric_limits<float>::max();

    if (onlyIfCloser && own <= std::min(fromMaster, ASSASSIN_MAX_RIDE))
        return true;
    if (fromMaster > ASSASSIN_MAX_RIDE)
        return false;

    return bot->TeleportTo(master->pos);
}

// Claims a random victim for a random ganker: in the zone it is in for a map ganker, which rides there; anywhere in the
// open world for an assassin (players first), which travels to a flight master first. False when there is none.
bool ClaimRandomVictim(Player* bot, GankHunt& hunt, std::vector<Player*> const& world, bool assassin)
{
    std::vector<Player*> victims;
    for (Player* candidate : world)
        if ((assassin || TofuAutonomousAlt::IsInGankZone(bot, candidate)) &&
            !hunt.unreachable.contains(candidate->GetGUID().GetCounter()) &&
            TofuAutonomousAlt::IsGankVictim(bot, candidate, false) &&
            !TofuAutonomousAlt::IsGankTargetTaken(bot, candidate))
            victims.push_back(candidate);

    std::shuffle(victims.begin(), victims.end(), RandomEngine::Instance());
    if (assassin)
        std::stable_partition(victims.begin(), victims.end(),
                              [](Player* victim) { return IsRealPlayer(victim) || IsSelfBot(victim); });

    for (Player* victim : victims)
    {
        if (!TofuAutonomousAlt::ClaimGankTarget(bot, victim))
            continue;

        if (assassin && !TravelToVictim(bot, victim, true))
        {
            TofuAutonomousAlt::ReleaseGankTarget(bot->GetGUID().GetCounter());
            continue;
        }

        hunt.mapId = victim->GetMapId();
        hunt.ground = ZoneName(victim->GetZoneId());
        LOG_INFO("module", "mod-autonomous-altbots: {} {} hunts {} in {} ({} possible target(s))",
                 TierName(TofuAutonomousAlt::GetGankTier(bot)), bot->GetName(), victim->GetName(), hunt.ground,
                 victims.size());
        return true;
    }
    return false;
}

bool StartRandomHunt(Player* bot, GankHunt& hunt, std::vector<Player*> const& world, uint32 now, bool assassin)
{
    hunt = GankHunt();
    if (!ClaimRandomVictim(bot, hunt, world, assassin))
        return false;

    ObjectGuid::LowType const guid = bot->GetGUID().GetCounter();
    hunt.hunting = true;
    hunt.since = now;
    TofuAutonomousAlt::SetHunting(guid, true);
    TofuModes::OnHuntStarted(guid);
    return true;
}

// One check of a random ganker's hunt. It keeps its victim, also while that one cannot be attacked (on a flight, in a
// city, dead, not flagged), and looks for another only when the victim is gone for good: logged out, no longer prey, or
// for a map ganker out of the zone or out of reach. Returns why the hunt is over, or nullptr.
char const* UpdateRandomHunt(Player* bot, GankHunt& hunt, std::vector<Player*> const& world, bool assassin)
{
    ObjectGuid::LowType const guid = bot->GetGUID().GetCounter();
    TofuAutonomousAlt::GankClaim const claim = TofuAutonomousAlt::GetGankClaim(guid);
    if (claim.victim && TofuTemperament::HasHadEnough(bot, claim.victim))
        return "had enough of its target";

    if (!assassin && bot->GetMapId() != hunt.mapId && !bot->IsBeingTeleported())
        return "left the map";

    Player* victim = claim.victim ? FindConnectedCharacter(claim.victim) : nullptr;
    bool keep = victim && TofuAutonomousAlt::IsGankPrey(bot, victim);
    if (keep && !assassin)
    {
        if (victim->IsInWorld() && victim->GetZoneId() != claim.zoneId)
            keep = false;
        else if (claim.stuck)
        {
            hunt.unreachable.insert(victim->GetGUID().GetCounter());
            keep = false;
        }
    }

    if (keep)
    {
        if (assassin && ReadyToTravel(bot) && TofuAutonomousAlt::CanReachGankVictim(victim))
        {
            bool const tooFar = bot->GetMapId() != victim->GetMapId() || bot->GetExactDist2d(victim) > ASSASSIN_MAX_RIDE;
            if ((tooFar || claim.stuck) && TravelToVictim(bot, victim, false))
            {
                TofuAutonomousAlt::SetGankRideStuck(guid, false);
                hunt.mapId = victim->GetMapId();
                hunt.ground = ZoneName(victim->GetZoneId());
                LOG_INFO("module", "mod-autonomous-altbots: assassin {} travels to {} in {} again", bot->GetName(),
                         victim->GetName(), hunt.ground);
            }
        }
        return nullptr;
    }

    TofuAutonomousAlt::ReleaseGankTarget(guid);
    if (!ReadyToTravel(bot))
        return nullptr;  // the next check looks for another victim

    return ClaimRandomVictim(bot, hunt, world, assassin) ? nullptr : "no targets left";
}

// The two ganker guilds by name; pushed to the playerbots fork (the guild IDs are the random-bot roster there).
void FindGankGuilds()
{
    Guild const* mapGuild = g_Config.gankMapGuild.empty() ? nullptr : sGuildMgr->GetGuildByName(g_Config.gankMapGuild);
    Guild const* assassinGuild =
        g_Config.gankAssassinGuild.empty() ? nullptr : sGuildMgr->GetGuildByName(g_Config.gankAssassinGuild);
    g_MapGankerGuildId = mapGuild ? mapGuild->GetId() : 0;
    g_AssassinGuildId = assassinGuild ? assassinGuild->GetId() : 0;

    TofuAutonomousAlt::GankSettings gank = TofuAutonomousAlt::GetGankSettings();
    gank.mapGankerGuildId = g_MapGankerGuildId;
    gank.assassinGuildId = g_AssassinGuildId;
    TofuAutonomousAlt::SetGankSettings(gank);
}

// A random-bot character for the recruitment.
struct GankCandidate
{
    ObjectGuid::LowType guid = 0;
    TeamId team = TEAM_NEUTRAL;
    uint8 cls = 0;
    uint8 level = 0;
    uint32 totalTime = 0;
    uint32 guildId = 0;
};

bool LeadsGuild(ObjectGuid::LowType guid, uint32 guildId)
{
    Guild const* guild = guildId ? sGuildMgr->GetGuildById(guildId) : nullptr;
    return guild && guild->GetLeaderGUID().GetCounter() == guid;
}

// Takes the character out of its guild (never a guild it leads) and puts it in `guild` at the lowest rank.
bool MoveToGuild(GankCandidate& candidate, Guild* guild)
{
    if (!guild)
        return false;

    if (candidate.guildId == guild->GetId())
        return true;

    if (candidate.guildId)
    {
        Guild* old = sGuildMgr->GetGuildById(candidate.guildId);
        if (old)
        {
            if (old->GetLeaderGUID().GetCounter() == candidate.guid)
                return false;
            old->DeleteMember(ObjectGuid::Create<HighGuid::Player>(candidate.guid));
        }
    }

    if (!guild->AddMember(ObjectGuid::Create<HighGuid::Player>(candidate.guid)))
        return false;

    candidate.guildId = guild->GetId();
    return true;
}

// Creates a ganker guild with an online random bot of the set as its leader (Guild::Create needs a session). The
// leader leaves its old guild first, so a bot that leads a guild is never picked.
Guild* CreateGankGuild(std::string const& name, std::vector<GankCandidate>& online)
{
    for (GankCandidate& candidate : online)
    {
        if (candidate.guildId && (LeadsGuild(candidate.guid, candidate.guildId) ||
                                  TofuAutonomousAlt::IsGankGuild(candidate.guildId)))
            continue;

        Player* leader = ObjectAccessor::FindConnectedPlayer(ObjectGuid::Create<HighGuid::Player>(candidate.guid));
        if (!leader || !leader->IsInWorld() || leader->GetGroup())
            continue;

        if (Guild* old = candidate.guildId ? sGuildMgr->GetGuildById(candidate.guildId) : nullptr)
            old->DeleteMember(leader->GetGUID());

        Guild* guild = new Guild;
        if (!guild->Create(leader, name))
        {
            delete guild;
            LOG_ERROR("module", "mod-autonomous-altbots: could not create the guild {} with leader {}", name,
                      leader->GetName());
            return nullptr;
        }

        sGuildMgr->AddGuild(guild);
        candidate.guildId = guild->GetId();
        LOG_INFO("module", "mod-autonomous-altbots: created the guild {} (ID {}) led by {}", name, guild->GetId(),
                 leader->GetName());
        return guild;
    }

    LOG_ERROR("module",
              "mod-autonomous-altbots: no online random bot can lead the new guild {}; trying at the next start", name);
    return nullptr;
}

// Creates the guild with an online bot of the role as leader; false while none is online.
bool CreatePopulationGankGuild(std::string const& name, TofuPopulation::Role role)
{
    std::vector<GankCandidate> online;
    for (uint32 guid : sRandomPlayerbotMgr.TofuBotSet())
    {
        if (!TofuPopulation::HasRole(guid, role))
            continue;

        if (Player* bot = ObjectAccessor::FindPlayer(ObjectGuid::Create<HighGuid::Player>(guid)))
        {
            GankCandidate candidate;
            candidate.guid = guid;
            candidate.guildId = bot->GetGuildId();
            online.push_back(candidate);
        }
    }
    return !online.empty() && CreateGankGuild(name, online);
}

// The fixed random-bot population (playerbots, TofuPopulation) has its own ganker rosters and moves their members into
// the guilds; the module only creates a missing guild. True once both exist.
bool EnsurePopulationGankGuilds()
{
    FindGankGuilds();
    bool done = true;
    if (!g_MapGankerGuildId && !g_Config.gankMapGuild.empty())
        done &= CreatePopulationGankGuild(g_Config.gankMapGuild, TofuPopulation::Role::GANKER);
    if (!g_AssassinGuildId && !g_Config.gankAssassinGuild.empty())
        done &= CreatePopulationGankGuild(g_Config.gankAssassinGuild, TofuPopulation::Role::ASSASSIN);
    FindGankGuilds();
    return done;
}

// Once per start, after the random-bot set is loaded: keeps RandomBotPct of the random-bot count (per faction, by the
// playerbots faction ratio) in the two ganker guilds, AssassinPct of them assassins. New gankers are taken from
// random-bot characters that were never played (level 1, no played time) first, swapped into the logged-in set for
// ordinary bots of the same faction, then from ordinary bots of the set. Gankers outside the set are swapped in too.
// Characters are never deleted; a bot swapped out is only logged out.
void RecruitGankers()
{
    g_GankRecruitDone = true;
    FindGankGuilds();

    uint32 const botCount = sRandomPlayerbotMgr.GetMaxAllowedBotCount();
    if (!botCount || !g_Config.gankRandomBotPct)
    {
        LOG_INFO("module", "mod-autonomous-altbots: ganker recruitment skipped: {}",
                 !botCount ? "the random-bot count reads 0" : "Gank.RandomBotPct is 0");
        return;
    }

    std::vector<GankCandidate> all;
    if (QueryResult result = CharacterDatabase.Query(
            "SELECT c.guid, c.account, c.race, c.class, c.level, c.totaltime, IFNULL(gm.guildid, 0) FROM characters c "
            "LEFT JOIN guild_member gm ON gm.guid = c.guid"))
    {
        do
        {
            Field* fields = result->Fetch();
            uint32 const account = fields[1].Get<uint32>();
            if (!sPlayerbotAIConfig.IsInRandomAccountList(account) || sRandomPlayerbotMgr.IsAddClassAccount(account))
                continue;

            GankCandidate candidate;
            candidate.guid = fields[0].Get<ObjectGuid::LowType>();
            candidate.team = Player::TeamIdForRace(fields[2].Get<uint8>());
            candidate.cls = fields[3].Get<uint8>();
            candidate.level = fields[4].Get<uint8>();
            candidate.totalTime = fields[5].Get<uint32>();
            candidate.guildId = fields[6].Get<uint32>();
            if (sPlayerbotAIConfig.DisableDeathKnightLogin && candidate.cls == CLASS_DEATH_KNIGHT)
                continue;
            all.push_back(candidate);
        } while (result->NextRow());
    }

    std::mt19937 rng(std::random_device{}());
    std::shuffle(all.begin(), all.end(), rng);

    uint32 const ratioTotal =
        std::max<uint32>(1, sPlayerbotAIConfig.RandomBotAllianceRatio + sPlayerbotAIConfig.RandomBotHordeRatio);
    uint32 const total = botCount * g_Config.gankRandomBotPct / 100;
    uint32 const allianceTotal = total * sPlayerbotAIConfig.RandomBotAllianceRatio / ratioTotal;

    // Online ordinary bots of the set, for a guild leader.
    std::vector<GankCandidate> online;
    for (GankCandidate const& candidate : all)
        if (sRandomPlayerbotMgr.TofuInBotSet(candidate.guid) &&
            ObjectAccessor::FindConnectedPlayer(ObjectGuid::Create<HighGuid::Player>(candidate.guid)))
            online.push_back(candidate);

    Guild* mapGuild = g_MapGankerGuildId ? sGuildMgr->GetGuildById(g_MapGankerGuildId) : nullptr;
    Guild* assassinGuild = g_AssassinGuildId ? sGuildMgr->GetGuildById(g_AssassinGuildId) : nullptr;
    if (!mapGuild && !g_Config.gankMapGuild.empty())
        mapGuild = CreateGankGuild(g_Config.gankMapGuild, online);
    if (!assassinGuild && !g_Config.gankAssassinGuild.empty())
        assassinGuild = CreateGankGuild(g_Config.gankAssassinGuild, online);
    FindGankGuilds();

    // The leaders' new guilds, so the candidate list below sees them.
    for (GankCandidate& candidate : all)
        for (GankCandidate const& leader : online)
            if (leader.guid == candidate.guid)
                candidate.guildId = leader.guildId;

    uint32 recruited = 0;
    uint32 swappedIn = 0;
    uint32 swappedOut = 0;

    for (TeamId team : {TEAM_ALLIANCE, TEAM_HORDE})
    {
        uint32 const teamTotal = team == TEAM_ALLIANCE ? allianceTotal : total - allianceTotal;
        uint32 const assassinTarget = assassinGuild ? (teamTotal * g_Config.gankAssassinPct + 50) / 100 : 0;
        uint32 const mapTarget = mapGuild ? teamTotal - std::min(teamTotal, assassinTarget) : 0;

        uint32 assassins = 0;
        uint32 mapGankers = 0;
        std::vector<GankCandidate*> members;  // gankers of this faction
        std::vector<GankCandidate*> neverPlayed;
        std::vector<GankCandidate*> ordinary;  // in the set, in no ganker guild
        for (GankCandidate& candidate : all)
        {
            if (candidate.team != team)
                continue;

            if (candidate.guildId && candidate.guildId == g_AssassinGuildId)
            {
                ++assassins;
                members.push_back(&candidate);
            }
            else if (candidate.guildId && candidate.guildId == g_MapGankerGuildId)
            {
                ++mapGankers;
                members.push_back(&candidate);
            }
            else if (sRandomPlayerbotMgr.TofuInBotSet(candidate.guid))
                ordinary.push_back(&candidate);
            else if (candidate.level <= 1 && !candidate.totalTime && !candidate.guildId)
                neverPlayed.push_back(&candidate);
        }

        // An ordinary bot of the set that may be logged out: offline, or online and not grouped or in a battleground.
        auto takeEvictee = [&]() -> GankCandidate*
        {
            while (!ordinary.empty())
            {
                GankCandidate* candidate = ordinary.back();
                ordinary.pop_back();
                Player* player =
                    ObjectAccessor::FindConnectedPlayer(ObjectGuid::Create<HighGuid::Player>(candidate->guid));
                if (player && (player->GetGroup() || player->InBattleground() || player->InBattlegroundQueue()))
                    continue;
                if (candidate->guildId && LeadsGuild(candidate->guid, candidate->guildId))
                    continue;
                return candidate;
            }
            return nullptr;
        };

        auto swapIn = [&](GankCandidate* candidate) -> bool
        {
            GankCandidate* evictee = takeEvictee();
            if (!evictee)
                return false;

            sRandomPlayerbotMgr.TofuRemoveFromBotSet(evictee->guid);
            sRandomPlayerbotMgr.TofuAddToBotSet(candidate->guid);
            ++swappedOut;
            ++swappedIn;
            return true;
        };

        // Gankers outside the set log in in place of ordinary bots.
        for (GankCandidate* member : members)
            if (!sRandomPlayerbotMgr.TofuInBotSet(member->guid))
                swapIn(member);

        auto recruit = [&](Guild* guild) -> bool
        {
            while (!neverPlayed.empty())
            {
                GankCandidate* candidate = neverPlayed.back();
                neverPlayed.pop_back();
                if (!MoveToGuild(*candidate, guild))
                    continue;
                if (!swapIn(candidate))
                {
                    // No ordinary bot left to log out: the character stays a ganker and logs in when there is room.
                    LOG_INFO("module", "mod-autonomous-altbots: ganker GUID {} waits outside the bot set",
                             candidate->guid);
                }
                ++recruited;
                return true;
            }

            while (!ordinary.empty())
            {
                GankCandidate* candidate = ordinary.back();
                ordinary.pop_back();
                Player* player =
                    ObjectAccessor::FindConnectedPlayer(ObjectGuid::Create<HighGuid::Player>(candidate->guid));
                if (player && (player->GetGroup() || player->InBattleground() || player->InBattlegroundQueue()))
                    continue;
                if (!MoveToGuild(*candidate, guild))
                    continue;
                ++recruited;
                return true;
            }

            return false;
        };

        while (assassins < assassinTarget && recruit(assassinGuild))
            ++assassins;
        while (mapGankers < mapTarget && recruit(mapGuild))
            ++mapGankers;

        LOG_INFO("module",
                 "mod-autonomous-altbots: {} gankers: {} map ganker(s) in {} (target {}), {} assassin(s) in {} "
                 "(target {})",
                 team == TEAM_ALLIANCE ? "Alliance" : "Horde", mapGankers, g_Config.gankMapGuild, mapTarget, assassins,
                 g_Config.gankAssassinGuild, assassinTarget);
    }

    LOG_INFO("module", "mod-autonomous-altbots: ganker recruitment: {} new ganker(s), {} swapped into the bot set, {} "
             "ordinary bot(s) logged out", recruited, swappedIn, swappedOut);
}

// Waits for the random-bot set to fill (or 5 minutes), then recruits once.
void ProcessGankRecruitment(uint32 diff)
{
    bool const population = TofuPopulation::Enabled();
    if (g_GankRecruitDone || !g_Config.gankEnable || (!population && !g_Config.gankRandomBotPct))
        return;

    static uint32 sinceCheck = 0;
    g_GankRecruitWaitMs += diff;
    sinceCheck += diff;
    if (sinceCheck < 10 * IN_MILLISECONDS)
        return;
    sinceCheck = 0;

    if (population)
    {
        g_GankRecruitDone = EnsurePopulationGankGuilds();
        if (g_GankRecruitDone)
            LOG_INFO("module", "mod-autonomous-altbots: no ganker recruitment: the fixed random-bot population sets "
                     "the ganker guild members");
        return;
    }

    std::size_t const setSize = sRandomPlayerbotMgr.TofuBotSet().size();
    uint32 const botCount = sRandomPlayerbotMgr.GetMaxAllowedBotCount();
    bool const timedOut = g_GankRecruitWaitMs >= 5 * MINUTE * IN_MILLISECONDS;
    if ((!setSize || setSize < botCount) && !timedOut)
        return;

    // Once a minute while it keeps waiting past 5 minutes with no bot set (playerbots off, or no real player yet).
    if (!setSize)
    {
        static uint32 lastNote = 0;
        if (!lastNote || g_GankRecruitWaitMs - lastNote >= MINUTE * IN_MILLISECONDS)
        {
            lastNote = g_GankRecruitWaitMs;
            LOG_INFO("module", "mod-autonomous-altbots: ganker recruitment waits: the random-bot set is empty");
        }
        return;
    }

    LOG_INFO("module", "mod-autonomous-altbots: ganker recruitment starts ({} random bot(s) in the set, count {})",
             setSize, botCount);
    RecruitGankers();
}

// While a random ganker hunts: hunt strategies, and its randomize and teleport for level wait.
void ApplyRandomHunt(Player* bot)
{
    PlayerbotAI* botAI = GET_PLAYERBOT_AI(bot);
    if (!botAI)
        return;

    ApplyHuntStrategies(botAI, TofuTemperament::Applies(bot));
    sRandomPlayerbotMgr.TofuPostponeRandomizeAndTeleport(
        bot->GetGUID().GetCounter(), (g_Config.checkIntervalMs * 3) / IN_MILLISECONDS + 60);
}

// Every check, before the strategies are applied: the Hardcore list for the victim rule, then each ganker's hunt.
void ProcessGankers(bool active)
{
    uint32 const now = getMSTime();

    std::unordered_map<ObjectGuid::LowType, uint32> deaths;
    std::unordered_map<ObjectGuid::LowType, uint32> kills;
    {
        std::lock_guard lock(g_GankEventMutex);
        deaths.swap(g_PendingGankDeaths);
        kills.swap(g_PendingGankKills);
    }

    bool const randomGankers = g_MapGankerGuildId || g_AssassinGuildId;
    if (!active || !g_Config.gankEnable || (g_Gankers.empty() && !randomGankers))
    {
        for (auto& [guid, hunt] : g_GankHunts)
            if (hunt.hunting)
            {
                TofuAutonomousAlt::SetHunting(guid, false);
                RestoreRandomBotStrategies(FindConnectedCharacter(ObjectGuid::Create<HighGuid::Player>(guid)));
            }
        g_GankHunts.clear();
        TofuAutonomousAlt::ReplaceHardcorePlayers({});
        return;
    }

    // Random and addclass bots never take a challenge, so they are skipped (reading their settings would also give
    // each of them a mod-challenge-modes row at its next save).
    // Every character in the world, bots included: playerbots never registers its bot sessions with the session
    // manager, so the session list holds only game clients (tofu.36; before, no random ganker was ever seen and no bot
    // was ever a victim). The player registry is read under its lock, as the core's /who list does; the pointers are
    // used on the world thread, where players are added and removed.
    std::vector<Player*> world;
    {
        std::shared_lock lock(*HashMapHolder<Player>::GetLock());
        for (auto const& [guid, player] : ObjectAccessor::GetPlayers())
            if (player && player->IsInWorld())
                world.push_back(player);
    }

    std::vector<ObjectGuid::LowType> hardcore;
    std::vector<Player*> randomGankerBots;
    for (Player* player : world)
    {
        if (sRandomPlayerbotMgr.IsRandomBot(player))
        {
            uint32 const guildId = player->GetGuildId();
            if (guildId && (guildId == g_MapGankerGuildId || guildId == g_AssassinGuildId))
                randomGankerBots.push_back(player);
            continue;
        }
        if (sRandomPlayerbotMgr.IsAddclassBot(player))
            continue;
        if (GetChallengeState(player).hardcore)
            hardcore.push_back(player->GetGUID().GetCounter());
    }
    TofuAutonomousAlt::ReplaceHardcorePlayers(hardcore);

    // Hunts of random gankers that logged out or left their guild end.
    std::unordered_set<ObjectGuid::LowType> randomGankerGuids;
    for (Player* bot : randomGankerBots)
        randomGankerGuids.insert(bot->GetGUID().GetCounter());
    for (auto itr = g_GankHunts.begin(); itr != g_GankHunts.end();)
    {
        if (g_Gankers.contains(itr->first) || randomGankerGuids.contains(itr->first))
        {
            ++itr;
            continue;
        }

        Player* gone = FindConnectedCharacter(ObjectGuid::Create<HighGuid::Player>(itr->first));
        if (itr->second.hunting)
            EndHunt(gone, itr->second, "left the ganker guild");
        TofuAutonomousAlt::SetHunting(itr->first, false);
        itr = g_GankHunts.erase(itr);
    }

    for (Player* bot : randomGankerBots)
    {
        ObjectGuid::LowType const guid = bot->GetGUID().GetCounter();
        TofuAutonomousAlt::GankTier const tier = TofuAutonomousAlt::GetGankTier(bot);
        GankHunt& hunt = g_GankHunts[guid];
        if (auto itr = deaths.find(guid); itr != deaths.end() && hunt.hunting)
            hunt.deaths += itr->second;
        if (auto itr = kills.find(guid); itr != kills.end() && hunt.hunting)
            hunt.kills += itr->second;

        // With modes on, playerbots says when a random ganker hunts; the hunt's end ends its Hunting mode.
        bool const modes = TofuModes::Enabled();
        if (modes && !TofuModes::MayHunt(guid))
        {
            if (hunt.hunting)
                EndHunt(bot, hunt, "its hunting time is over");
            hunt.waiting = false;
            continue;
        }

        // Grouped (with a real player, a Dungeon Finder group, or a battleground) the bot plays as playerbots says.
        if (tier == TofuAutonomousAlt::GankTier::NONE || bot->GetGroup() || bot->InBattleground() ||
            bot->InBattlegroundQueue())
        {
            if (hunt.hunting)
                EndHunt(bot, hunt, "busy");
            TofuModes::OnHuntEnded(guid);
            continue;
        }

        bool const assassin = tier == TofuAutonomousAlt::GankTier::ASSASSIN;
        if (hunt.hunting)
        {
            char const* over = nullptr;
            if (!TofuAutonomousAlt::IsHunting(bot))
                over = "gave up after a death";
            else if (!TofuTemperament::Applies(bot) && hunt.deaths >= g_Config.gankMaxDeaths)
                over = "died too often";
            else if (!modes && getMSTimeDiff(hunt.since, now) >= g_Config.gankZoneMs)
                over = "time to move on";
            else
                over = UpdateRandomHunt(bot, hunt, world, assassin);

            if (!over)
            {
                ApplyRandomHunt(bot);
                continue;
            }
            EndHunt(bot, hunt, over);

            if (modes)
                TofuModes::OnHuntEnded(guid);
            else
            {
                hunt.waiting = true;
                hunt.waitSince = now;
            }
            continue;
        }

        if (hunt.waiting && getMSTimeDiff(hunt.waitSince, now) < g_Config.gankScanMs)
            continue;

        if (!ReadyToTravel(bot))
            continue;

        if (StartRandomHunt(bot, hunt, world, now, assassin))
            ApplyRandomHunt(bot);
        else if (modes)
            TofuModes::OnHuntEnded(guid);
        else
        {
            hunt.waiting = true;
            hunt.waitSince = now;
        }
    }

    for (ObjectGuid::LowType guid : g_Gankers)
    {
        Player* bot = FindConnectedCharacter(ObjectGuid::Create<HighGuid::Player>(guid));
        if (!bot || !IsPlayerbot(bot) || !g_DesiredBots.contains(guid))
        {
            g_GankHunts.erase(guid);
            TofuAutonomousAlt::SetHunting(guid, false);
            continue;
        }

        GankHunt& hunt = g_GankHunts[guid];
        if (auto itr = deaths.find(guid); itr != deaths.end() && hunt.hunting)
            hunt.deaths += itr->second;
        if (auto itr = kills.find(guid); itr != kills.end() && hunt.hunting)
            hunt.kills += itr->second;

        if (GroupedWithRealPlayer(bot) || TofuAutonomousAlt::IsHubVisitActive(guid) || FindPartyOf(guid) ||
            GetChallengeState(bot).hardcore)
        {
            if (hunt.hunting)
                EndHunt(bot, hunt, "busy");
            continue;
        }

        if (hunt.hunting)
        {
            for (Player* candidate : world)
                if (TofuAutonomousAlt::IsGankVictim(bot, candidate, true))
                {
                    hunt.lastVictimAt = now;
                    break;
                }

            if (bot->GetMapId() != hunt.mapId && !bot->IsBeingTeleported())
                EndHunt(bot, hunt, "left the map");
            else if (hunt.deaths >= g_Config.gankMaxDeaths)
                EndHunt(bot, hunt, "died too often");
            else if (getMSTimeDiff(hunt.since, now) >= g_Config.gankZoneMs)
                EndHunt(bot, hunt, "time to move on");
            else if (getMSTimeDiff(hunt.lastVictimAt, now) >= g_Config.gankIdleMs)
                EndHunt(bot, hunt, "no targets left");
            else
                continue;
        }

        if (hunt.waiting && getMSTimeDiff(hunt.waitSince, now) < g_Config.gankScanMs)
            continue;

        if (!ReadyToTravel(bot))
            continue;

        if (!StartHunt(bot, hunt, world, now))
        {
            hunt.waiting = true;
            hunt.waitSince = now;
        }
    }
}

void RescueStranded(Player* bot)
{
    ObjectGuid::LowType const guid = bot->GetGUID().GetCounter();
    bool const firstCheck = g_RescueCheckedThisLogin.insert(guid).second;
    bool const hubKnown = g_Config.hubEnable || g_Config.hubEscapeEnable;
    bool const inDungeon = bot->GetMap() && bot->GetMap()->IsDungeon();

    if (!hubKnown || !InHubArea(bot))
        g_HubIdleSince.erase(guid);

    if (!ReadyToTravel(bot) && !(inDungeon && bot->IsAlive()))
        return;
    if (bot->IsBeingTeleported() || bot->IsInCombat() || GroupedWithRealPlayer(bot))
        return;
    if (TofuAutonomousAlt::IsHubVisitActive(guid) || g_PartyBusy.contains(guid))
        return;

    if (inDungeon)
    {
        auto const itr = g_ReturnPoints.find(guid);
        if (g_Config.hubEscapeEnable && itr != g_ReturnPoints.end())
        {
            ReturnPoint const back = itr->second;
            if (bot->TeleportTo(back.mapId, back.x, back.y, back.z, back.o))
            {
                ClearReturnPoint(guid);  // only once the teleport is under way
                LOG_INFO("module", "mod-autonomous-altbots: {} was left in a dungeon; went to its return point",
                         bot->GetName());
                return;
            }
        }
        TeleportHome(bot);
        return;
    }

    if (!hubKnown || !InHubArea(bot))
        return;

    if (!g_Config.hubEscapeEnable)
    {
        // A homebind inside the hub area would send it back here every check: it stays.
        if (g_Config.hubEnable &&
            !PointInHubArea(bot->m_homebindMapId, bot->m_homebindX, bot->m_homebindY, bot->m_homebindZ))
            TeleportHome(bot);
        return;
    }

    // A party follower is brought along by its leader (RegroupFollower).
    auto const role = g_PartyRole.find(guid);
    if (role != g_PartyRole.end() && role->second != guid)
        return;

    uint32 const now = getMSTime();
    auto const [idle, fresh] = g_HubIdleSince.try_emplace(guid, now);
    if (!firstCheck && (fresh || getMSTimeDiff(idle->second, now) < g_Config.hubEscapeIdleMs))
        return;

    idle->second = now;  // a failed attempt is retried after another IdleSeconds
    LeaveHub(bot, firstCheck ? "logged in at the hub" : "was idle at the hub");
}


// ---- Multibox: a real player's own altbots in his group ----
//
// Quests he is rewarded for are force-completed and rewarded for each of them (no looting or travel; prerequisites and
// level are not checked, race, class, exclusive groups, and repeat timers are); quests he accepts or abandons are
// accepted or abandoned too; opening a trainer teaches them their class spells or the ranks of that profession (only
// professions they already have); opening a vendor makes them sell junk and gear they will not use, repair, and
// restock ammo and class reagents. They never buy gear. The hooks fire on map threads, so they queue events that the
// world thread applies.

enum class MultiboxEventType : uint8
{
    QuestAccepted,
    QuestRewarded,
    QuestAbandoned,
    TrainerOpened,
    VendorOpened,
    GuildBankOpened,
    ItemReceived
};

struct MultiboxEvent
{
    MultiboxEventType type;
    ObjectGuid main;
    uint32 id = 0;      // quest id
    ObjectGuid npc{};   // trainer, vendor, or guild bank object; quests: the giver he accepted from or turned in to
    ObjectGuid alt{};   // ItemReceived: the alt that received the item
    ObjectGuid item{};  // ItemReceived: the item
};

std::mutex g_MultiboxMutex;
std::vector<MultiboxEvent> g_MultiboxEvents;
std::unordered_map<ObjectGuid, uint32> g_MultiboxBankTimes;  // world thread only

void QueueMultibox(MultiboxEvent const& event)
{
    std::lock_guard lock(g_MultiboxMutex);
    g_MultiboxEvents.push_back(event);
}

// Quest givers: the creature or object (or, for accepts, the item) a real player last accepted a quest from or turned
// it in to, read from his CMSG_QUESTGIVER_ACCEPT_QUEST and CMSG_QUESTGIVER_CHOOSE_REWARD just before the core handles
// them, and taken by the accept and complete hooks that the handler then fires. Any thread, so locked.
enum class GiverKind : uint8
{
    Accept,
    Reward
};

std::mutex g_GiverMutex;
std::map<std::tuple<ObjectGuid, uint32, GiverKind>, ObjectGuid> g_QuestGivers;

void NoteQuestGiver(ObjectGuid player, uint32 questId, GiverKind kind, ObjectGuid giver)
{
    std::lock_guard lock(g_GiverMutex);
    if (g_QuestGivers.size() > 512)
        g_QuestGivers.clear();  // handler refusals leave entries behind; a stale giver only costs one bot its scripts
    g_QuestGivers[{ player, questId, kind }] = giver;
}

ObjectGuid TakeQuestGiver(ObjectGuid player, uint32 questId, GiverKind kind)
{
    std::lock_guard lock(g_GiverMutex);
    auto it = g_QuestGivers.find({ player, questId, kind });
    if (it == g_QuestGivers.end())
        return ObjectGuid::Empty;
    ObjectGuid const giver = it->second;
    g_QuestGivers.erase(it);
    return giver;
}

// Accept fallback: accepts waiting for Multibox.AcceptFallbackSeconds, so shares (Jamba) reach the alts first. World
// thread only.
struct PendingAccept
{
    ObjectGuid main;
    uint32 questId = 0;
    ObjectGuid giver;
    uint32 startMs = 0;
};

std::vector<PendingAccept> g_PendingAccepts;

// Gold keep amounts (table tofu_autoalt_gold_keep, set with .autoalt goldkeep; TofuSetup sends each character's Jamba
// "Adjust Toon Money While Visiting The Guild Bank" setting). Commands may run on map threads, the guild bank step on
// the world thread, so the cache is locked.
struct GoldKeep
{
    bool enabled = false;
    uint32 copper = 0;
};

std::mutex g_GoldKeepMutex;
std::unordered_map<ObjectGuid::LowType, GoldKeep> g_GoldKeeps;

// Items the guild bank deposit never takes (and the vendor visit never sells), built once at startup and read-only after:
// profession tools a spell names directly (SpellInfo::Totem, for example Jeweler's Kit 20815 and Simple Grinder 20824,
// which have no TotemCategory), and Trade Goods that some vendor sells for gold with unlimited stock (parchment, vials,
// thread, flux, dyes).
std::unordered_set<uint32> g_SpellToolItems;
std::unordered_set<uint32> g_VendorTradeGoods;

void BuildDepositExclusions()
{
    g_SpellToolItems.clear();
    g_VendorTradeGoods.clear();

    for (uint32 spellId = 0; spellId < sSpellMgr->GetSpellInfoStoreSize(); ++spellId)
        if (SpellInfo const* spellInfo = sSpellMgr->GetSpellInfo(spellId))
            for (uint32 tool : spellInfo->Totem)
                if (tool)
                    g_SpellToolItems.insert(tool);

    for (auto const& [entry, creatureTemplate] : *sObjectMgr->GetCreatureTemplates())
    {
        if (!(creatureTemplate.npcflag & UNIT_NPC_FLAG_VENDOR))
            continue;
        VendorItemData const* items = sObjectMgr->GetNpcVendorItemList(entry);
        if (!items)
            continue;
        for (VendorItem const* vendorItem : items->m_items)
        {
            if (!vendorItem || vendorItem->maxcount != 0 || vendorItem->ExtendedCost != 0)
                continue;
            ItemTemplate const* proto = sObjectMgr->GetItemTemplate(vendorItem->item);
            if (proto && proto->Class == ITEM_CLASS_TRADE_GOODS)
                g_VendorTradeGoods.insert(vendorItem->item);
        }
    }

    LOG_INFO("module", "mod-autonomous-altbots: guild bank keeps {} spell tool item(s) and {} vendor trade good(s)",
             g_SpellToolItems.size(), g_VendorTradeGoods.size());
}

// A profession tool: a totem category (Mining Pick, Blacksmith Hammer, inking sets), a fishing pole, or an item a spell
// requires by ID.
bool IsProfessionTool(ItemTemplate const* proto)
{
    return proto->TotemCategory ||
           (proto->Class == ITEM_CLASS_WEAPON && proto->SubClass == ITEM_SUBCLASS_WEAPON_FISHING_POLE) ||
           g_SpellToolItems.contains(proto->ItemId);
}

void LoadGoldKeeps()
{
    std::lock_guard lock(g_GoldKeepMutex);
    g_GoldKeeps.clear();
    if (QueryResult result = CharacterDatabase.Query("SELECT guid, enabled, keep_copper FROM tofu_autoalt_gold_keep"))
    {
        do
        {
            Field* fields = result->Fetch();
            GoldKeep keep;
            keep.enabled = fields[1].Get<uint8>() != 0;
            keep.copper = fields[2].Get<uint32>();
            g_GoldKeeps[fields[0].Get<ObjectGuid::LowType>()] = keep;
        } while (result->NextRow());
    }
    LOG_INFO("module", "mod-autonomous-altbots: loaded {} gold keep setting(s)", g_GoldKeeps.size());
}

// Returns true when the stored setting changed (the database is written only then).
bool SetGoldKeep(ObjectGuid::LowType guid, GoldKeep const& keep)
{
    std::lock_guard lock(g_GoldKeepMutex);
    auto it = g_GoldKeeps.find(guid);
    if (it != g_GoldKeeps.end() && it->second.enabled == keep.enabled && it->second.copper == keep.copper)
        return false;
    g_GoldKeeps[guid] = keep;
    CharacterDatabase.Execute("REPLACE INTO tofu_autoalt_gold_keep (guid, enabled, keep_copper) VALUES ({}, {}, {})",
                              guid, keep.enabled ? 1 : 0, keep.copper);
    return true;
}

Optional<uint32> GoldKeepFor(ObjectGuid::LowType guid)
{
    std::lock_guard lock(g_GoldKeepMutex);
    auto it = g_GoldKeeps.find(guid);
    if (it == g_GoldKeeps.end() || !it->second.enabled)
        return {};
    return it->second.copper;
}

std::string FormatGold(uint32 copper)
{
    uint32 const gold = copper / GOLD;
    uint32 const silver = (copper % GOLD) / SILVER;
    uint32 const rest = copper % SILVER;
    std::string text = std::to_string(gold) + "g";
    if (silver || rest)
        text += " " + std::to_string(silver) + "s";
    if (rest)
        text += " " + std::to_string(rest) + "c";
    return text;
}

bool IsMultiboxMain(Player* player)
{
    return g_Config.multiboxEnable && player && player->GetGroup() && IsRealPlayer(player) &&
           !TofuAutonomousAlt::IsActive(player);
}

// The main's grouped altbots: every playerbot in his party or raid whose master he is, on any account (his own, or a
// character added with .playerbots bot add from another account), that IsMultiboxAlt accepts (not a random bot). The
// set lives in the playerbots fork so the quest tally of mod-tofubots-adjustments counts exactly these bots.
std::vector<Player*> MultiboxAltsOf(Player* main)
{
    return TofuAutonomousAlt::MultiboxAltsOf(main);
}

ItemUsage UsageFor(Player* alt, uint32 itemId)
{
    PlayerbotAI* altAI = GET_PLAYERBOT_AI(alt);
    if (!altAI)
        return ITEM_USAGE_NONE;
    return altAI->GetAiObjectContext()->GetValue<ItemUsage>("item usage", std::to_string(itemId))->Get();
}

// How much a reward item would raise this alt's stat score (playerbots' weights for its class, spec, and role) over
// what it wears in that slot, by stats alone: any armor type it can wear counts (a caster druid weighs cloth with
// intellect against leather with stamina), unlike playerbots' own gear check, which keeps each class to one armor type.
// 0 when it cannot wear the item (level, proficiency, class, challenge-mode gear rules) or it is no improvement.
float RewardUpgradeGain(Player* alt, PlayerbotAI* altAI, StatsWeightCalculator& calculator, ItemTemplate const* proto,
                        int32 randomPropertyId = 0)
{
    if (proto->Class != ITEM_CLASS_ARMOR && proto->Class != ITEM_CLASS_WEAPON)
        return 0.0f;
    if (proto->InventoryType == INVTYPE_BODY || proto->InventoryType == INVTYPE_TABARD)
        return 0.0f;
    if (alt->CanUseItem(proto) != EQUIP_ERR_OK)
        return 0.0f;

    Item* test = Item::CreateItem(proto->ItemId, 1, alt);
    if (!test)
        return 0.0f;
    uint16 dest = 0;
    bool const wearable = altAI->CanEquipItem(NULL_SLOT, dest, test, true, true) == EQUIP_ERR_OK;
    test->RemoveFromUpdateQueueOf(alt);
    delete test;
    if (!wearable)
        return 0.0f;

    uint8 const slot = altAI->FindEquipSlot(proto, NULL_SLOT, true);
    if (slot == NULL_SLOT)
        return 0.0f;

    // Rings, trinkets, and one-handers for a dual wielder replace the weaker of their two slots.
    std::vector<uint8> slots = { slot };
    if (slot == EQUIPMENT_SLOT_FINGER1 || slot == EQUIPMENT_SLOT_FINGER2)
        slots = { EQUIPMENT_SLOT_FINGER1, EQUIPMENT_SLOT_FINGER2 };
    else if (slot == EQUIPMENT_SLOT_TRINKET1 || slot == EQUIPMENT_SLOT_TRINKET2)
        slots = { EQUIPMENT_SLOT_TRINKET1, EQUIPMENT_SLOT_TRINKET2 };
    else if (slot == EQUIPMENT_SLOT_MAINHAND && alt->CanDualWield() && proto->InventoryType != INVTYPE_2HWEAPON &&
             proto->InventoryType != INVTYPE_WEAPONMAINHAND)
        slots = { EQUIPMENT_SLOT_MAINHAND, EQUIPMENT_SLOT_OFFHAND };

    float worn = -1.0f;
    for (uint8 s : slots)
    {
        Item* current = alt->GetItemByPos(INVENTORY_SLOT_BAG_0, s);
        float const score = current ? calculator.CalculateItem(current->GetEntry(), current->GetItemRandomPropertyId())
                                    : 0.0f;
        if (worn < 0.0f || score < worn)
            worn = score;
    }

    float const gain = calculator.CalculateItem(proto->ItemId, randomPropertyId) - std::max(worn, 0.0f);
    return gain > 0.0f ? gain : 0.0f;
}

// Multibox.Gear: gear an alt may put on is soulbound (worn before, bind on pickup, quest and dungeon gear, account-bound)
// or has no binding at all (most white and gray gear). Bind on equip and bind on use items that are not yet bound are
// never worn: they stay in the bags for the guild bank. A bind on pickup item is bound only once stored, so the test
// items the gear checks create from a template are judged by the template's binding.
bool IsWearableBinding(Item const* item)
{
    if (item->IsSoulBound() || item->IsBoundAccountWide())
        return true;
    switch (item->GetTemplate()->Bonding)
    {
        case NO_BIND:
        case BIND_WHEN_PICKED_UP:
        case BIND_QUEST_ITEM:
        case BIND_QUEST_ITEM1:
            return true;
        default:
            return false;
    }
}

// Multibox.Gear: an item that reached an alt's bags (loot, a roll it won, any quest reward) is worn at once when it
// raises the alt's stat score, by the same test as turn-in rewards (any armor type it can wear, no 10% margin).
void MultiboxItemReceived(Player* main, ObjectGuid altGuid, ObjectGuid itemGuid)
{
    Player* alt = ObjectAccessor::FindPlayer(altGuid);
    if (!alt)
        return;
    std::vector<Player*> const alts = MultiboxAltsOf(main);
    if (std::find(alts.begin(), alts.end(), alt) == alts.end())
        return;

    // Gone (sold, destroyed) or already worn (a turn-in, or playerbots' own gear check, equipped it first).
    Item* item = alt->GetItemByGuid(itemGuid);
    if (!item || item->IsEquipped())
        return;
    ItemTemplate const* proto = item->GetTemplate();
    if (!proto || proto->InventoryType == INVTYPE_NON_EQUIP || !IsWearableBinding(item))
        return;

    PlayerbotAI* altAI = GET_PLAYERBOT_AI(alt);
    if (!altAI || !TofuAutonomousAlt::IsAutoBehaviorOn(alt, TofuAutonomousAlt::AutoBehavior::Equip))
        return;
    StatsWeightCalculator calculator(alt);
    if (RewardUpgradeGain(alt, altAI, calculator, proto, item->GetItemRandomPropertyId()) <= 0.0f)
        return;

    EquipAction(altAI).EquipItems({ proto->ItemId });
    if (g_Config.verboseLogging)
        LOG_INFO("module", "mod-autonomous-altbots: multibox {} equipped {} ({}) on receipt", alt->GetName(),
                 proto->ItemId, proto->Name1);
}

bool HasRoomFor(Player* alt, uint32 itemId, uint32 count)
{
    if (!itemId || !count)
        return true;
    ItemPosCountVec dest;
    return alt->CanStoreNewItem(NULL_BAG, NULL_SLOT, dest, itemId, count) == EQUIP_ERR_OK;
}

// Every item in the backpack and the equipped bags (not equipped gear, not the bags themselves).
std::vector<Item*> BagItems(Player* alt)
{
    std::vector<Item*> items;
    for (uint8 slot = INVENTORY_SLOT_ITEM_START; slot < INVENTORY_SLOT_ITEM_END; ++slot)
        if (Item* item = alt->GetItemByPos(INVENTORY_SLOT_BAG_0, slot))
            items.push_back(item);
    for (uint8 bag = INVENTORY_SLOT_BAG_START; bag < INVENTORY_SLOT_BAG_END; ++bag)
        if (Bag* pBag = alt->GetBagByPos(bag))
            for (uint32 slot = 0; slot < pBag->GetBagSize(); ++slot)
                if (Item* item = pBag->GetItemByPos(slot))
                    items.push_back(item);
    return items;
}

// Reagents used by the class spells the alt knows, at the highest rank it knows of each (old ranks of Rebirth or Gift of the Wild stay active in the spell map, so their reagents would count too).
std::unordered_set<uint32> ClassReagents(Player* alt)
{
    std::unordered_set<uint32> reagents;
    ChrClassesEntry const* classEntry = sChrClassesStore.LookupEntry(alt->getClass());
    if (!classEntry)
        return reagents;

    for (auto const& [spellId, playerSpell] : alt->GetSpellMap())
    {
        if (!playerSpell || playerSpell->State == PLAYERSPELL_REMOVED || !playerSpell->Active)
            continue;
        SpellInfo const* info = sSpellMgr->GetSpellInfo(spellId);
        if (!info || info->SpellFamilyName != classEntry->spellfamily || TofuAutonomousAlt::IsSupersededRank(alt, info))
            continue;
        for (int32 reagent : info->Reagent)
            if (reagent > 0)
                reagents.insert(static_cast<uint32>(reagent));
    }
    return reagents;
}

// A consumable the alt can use (potions, food, drink, elixirs, flasks, scrolls, bandages). Conjured items are left alone: they cannot be sold or banked.
bool IsUsableConsumable(Player* alt, Item* item)
{
    ItemTemplate const* proto = item->GetTemplate();
    return proto->Class == ITEM_CLASS_CONSUMABLE && !item->IsConjuredConsumable() &&
           alt->CanUseItem(proto) == EQUIP_ERR_OK;
}

// A usable consumable the bots drink or apply by themselves, of which the guild bank deposit leaves ConsumableKeep per item: healing potions, mana potions (only for a class with mana), and bandages. Everything else (food, drink, elixirs, flasks, scrolls) is deposited.
bool IsKeptConsumable(Player* alt, Item* item)
{
    ItemTemplate const* proto = item->GetTemplate();
    if (!IsUsableConsumable(alt, item) || proto->SubClass == ITEM_SUBCLASS_FLASK)
        return false;
    std::string const type = ItemUsageValue::GetConsumableType(proto, alt->GetMaxPower(POWER_MANA) > 0);
    return type == "healing potion" || type == "mana potion" || type == "bandage";
}

// How many of each bound usable consumable the alt holds beyond ConsumableKeep, for the vendor sale. Unbound ones are never sold: the guild bank takes them.
std::unordered_map<uint32, uint32> ConsumableExcess(Player* alt)
{
    std::unordered_map<uint32, uint32> excess;
    if (!g_Config.multiboxConsumableKeep)
        return excess;

    std::unordered_map<uint32, uint32> held;
    for (Item* item : BagItems(alt))
        if ((item->IsSoulBound() || item->IsBoundAccountWide()) && IsUsableConsumable(alt, item) &&
            !TofuAutonomousAlt::IsKeptItem(item->GetEntry()))
            held[item->GetEntry()] += item->GetCount();
    for (auto const& [itemId, count] : held)
        if (count > g_Config.multiboxConsumableKeep)
            excess[itemId] = count - g_Config.multiboxConsumableKeep;
    return excess;
}

// The quest giver an alt deals with: the creature or object the main used, when it is on the alt's map and still
// offers or takes that quest; else none.
Object* AltQuestGiver(Player* alt, ObjectGuid giverGuid, uint32 questId, bool forReward)
{
    if (!giverGuid || !(giverGuid.IsAnyTypeCreature() || giverGuid.IsGameObject()))
        return nullptr;
    Object* giver = ObjectAccessor::GetObjectByTypeMask(*alt, giverGuid, TYPEMASK_UNIT | TYPEMASK_GAMEOBJECT);
    if (!giver)
        return nullptr;
    return (forReward ? giver->hasInvolvedQuest(questId) : giver->hasQuest(questId)) ? giver : nullptr;
}

// The reward spell the core casts from the giver creature: with no giver on the alt's map (the alt stands in as the
// giver) RewardQuest casts nothing, so the alt casts it on itself, as the core does for spells a giver never casts.
void CastRewardSpellWithoutGiver(Player* alt, Quest const* quest)
{
    int32 const spellId = quest->GetRewSpellCast() > 0 ? quest->GetRewSpellCast() : quest->GetRewSpell();
    if (spellId <= 0)
        return;
    SpellInfo const* spellInfo = sSpellMgr->GetSpellInfo(spellId);
    if (!spellInfo || spellInfo->HasEffect(SPELL_EFFECT_LEARN_SPELL) || spellInfo->HasEffect(SPELL_EFFECT_CREATE_ITEM) ||
        spellInfo->IsSelfCast())
        return;  // RewardQuest already cast these on the alt
    alt->CastSpell(alt, spellId, true);
}

// Why an alt may not be rewarded for a repeatable quest now (the core's SatisfyQuestDay, Week, Month, and Seasonal,
// and an already rewarded quest), as a line for the master; empty when none applies.
std::string RepeatBlocker(Player* alt, Quest const* quest)
{
    std::string const questName = ChatHelper::FormatQuest(quest);
    if (!alt->SatisfyQuestDay(quest, false))
    {
        if (alt->IsDailyQuestDone(quest->GetQuestId()))
            return "I already turned in " + questName + " today.";
        return "I reached the daily quest limit, so I could not complete " + questName + ".";
    }
    if (!alt->SatisfyQuestWeek(quest, false))
        return "I already turned in " + questName + " this week.";
    if (!alt->SatisfyQuestMonth(quest, false))
        return "I already turned in " + questName + " this month.";
    if (!alt->SatisfyQuestSeasonal(quest, false))
        return "I already turned in " + questName + " this season.";
    if (alt->GetQuestRewardStatus(quest->GetQuestId()))
        return "I already turned in " + questName + ".";
    return {};
}

// The items a quest asks to bring (RequiredItemId) that the alt lacks are created in its bags, so the core's
// CanRewardQuest finds them and RewardQuest takes them, as when the main's credit counts for the alt. Returns the line
// for the master when it has no room for one; empty when every item is there.
std::string GiveRequiredQuestItems(Player* alt, Quest const* quest)
{
    for (uint8 i = 0; i < QUEST_ITEM_OBJECTIVES_COUNT; ++i)
    {
        uint32 const itemId = quest->RequiredItemId[i];
        uint32 const needed = quest->RequiredItemCount[i];
        if (!itemId || !needed)
            continue;
        uint32 const held = alt->GetItemCount(itemId, false);
        if (held >= needed)
            continue;

        ItemTemplate const* proto = sObjectMgr->GetItemTemplate(itemId);
        if (!proto)
            continue;
        std::string const itemName = ChatHelper::FormatItem(proto);
        ItemPosCountVec dest;
        if (alt->CanStoreNewItem(NULL_BAG, NULL_SLOT, dest, itemId, needed - held) != EQUIP_ERR_OK ||
            !alt->StoreNewItem(dest, itemId, true))
            return "My bags have no room for " + itemName + ", which " + ChatHelper::FormatQuest(quest) +
                   " needs, so I could not complete it.";

        LOG_INFO("playerbots", "mod-autonomous-altbots: multibox {} was given {} ({}) x{} for quest {} (held {})",
                 alt->GetName(), itemId, proto->Name1, needed - held, quest->GetQuestId(), held);
    }
    return {};
}

// The alt holds the quest: in its log, or on its quest shelf (mod-tofu-quest-shelf: status kept, no log slot).
bool HoldsQuest(Player* alt, uint32 questId)
{
    QuestStatus const status = alt->GetQuestStatus(questId);
    return status == QUEST_STATUS_INCOMPLETE || status == QUEST_STATUS_COMPLETE || status == QUEST_STATUS_FAILED;
}

// True when another quest the alt holds (not excludeQuestId) gives, asks for, or drops the item.
bool OtherQuestUsesItem(Player* alt, uint32 itemId, uint32 excludeQuestId)
{
    for (auto const& [questId, data] : alt->getQuestStatusMap())
    {
        if (questId == excludeQuestId || !HoldsQuest(alt, questId))
            continue;
        Quest const* other = sObjectMgr->GetQuestTemplate(questId);
        if (!other)
            continue;
        if (other->GetSrcItemId() == itemId)
            return true;
        for (uint8 i = 0; i < QUEST_ITEM_OBJECTIVES_COUNT; ++i)
            if (other->RequiredItemId[i] == itemId)
                return true;
        for (uint8 i = 0; i < QUEST_SOURCE_ITEM_IDS_COUNT; ++i)
            if (other->ItemDrop[i] == itemId)
                return true;
    }
    return false;
}

// After an alt's multibox turn-in, the items its quest left behind go, as they went for the main by using them: the
// player uses the item the quest gives at accept (the Empty Picnic Basket of Mustard Dogs!) to make what he turns in,
// while the alt is given the finished item, so its own copy would stay in its bags for good. RewardQuest itself takes
// the items the quest asks to bring (the alt's own first, the count the quest asks for, so a surplus stays) and its
// drop counts; this takes the rest. Quest items (Quest class or quest-bound) the quest gives, drops, or starts from go
// entirely; any other item the quest gave at accept goes by the count it gave. Nothing another quest in its log uses is
// touched, nor the item that starts a repeatable quest.
void ClearLeftoverQuestItems(Player* alt, Quest const* quest)
{
    uint32 const questId = quest->GetQuestId();
    auto const isQuestItem = [](ItemTemplate const* proto)
    { return proto->Class == ITEM_CLASS_QUEST || proto->Bonding == BIND_QUEST_ITEM; };
    auto const clear = [&](uint32 itemId, uint32 nonQuestCount)
    {
        ItemTemplate const* proto = sObjectMgr->GetItemTemplate(itemId);
        if (!proto || OtherQuestUsesItem(alt, itemId, questId))
            return;
        uint32 const held = alt->GetItemCount(itemId, false);
        uint32 const count = std::min(held, isQuestItem(proto) ? held : nonQuestCount);
        if (!count)
            return;
        alt->DestroyItemCount(itemId, count, true);
        LOG_INFO("playerbots", "mod-autonomous-altbots: multibox {} cleared {} ({}) x{} left over from quest {}",
                 alt->GetName(), itemId, proto->Name1, count, questId);
    };

    if (uint32 const srcItem = quest->GetSrcItemId())
        clear(srcItem, std::max<uint32>(quest->GetSrcItemCount(), 1));
    for (uint8 i = 0; i < QUEST_SOURCE_ITEM_IDS_COUNT; ++i)
        if (quest->ItemDrop[i])
            clear(quest->ItemDrop[i], 0);  // non-quest drop items: RewardQuest already took its count

    if (quest->IsRepeatable())
        return;
    static std::unordered_multimap<uint32, uint32> starters;  // quest id -> items that start it; world thread only
    static bool built = false;
    if (!built)
    {
        for (auto const& [itemId, proto] : *sObjectMgr->GetItemTemplateStore())
            if (proto.StartQuest)
                starters.emplace(proto.StartQuest, itemId);
        built = true;
    }
    auto const [first, last] = starters.equal_range(questId);
    for (auto it = first; it != last; ++it)
        clear(it->second, 0);
}

// Why CanRewardQuest refused the alt, checked in the core's order, as a line for the master.
std::string TurnInBlocker(Player* alt, Quest const* quest, uint32 choice)
{
    std::string const questName = ChatHelper::FormatQuest(quest);
    if (std::string const repeat = RepeatBlocker(alt, quest); !repeat.empty())
        return repeat;
    if (alt->GetQuestStatus(quest->GetQuestId()) != QUEST_STATUS_COMPLETE && !quest->IsAutoComplete())
        return "My quest log does not show " + questName + " as complete, so I could not turn it in.";
    for (uint8 i = 0; i < QUEST_ITEM_OBJECTIVES_COUNT; ++i)
    {
        uint32 const itemId = quest->RequiredItemId[i];
        if (itemId && quest->RequiredItemCount[i] && alt->GetItemCount(itemId, false) < quest->RequiredItemCount[i])
            if (ItemTemplate const* proto = sObjectMgr->GetItemTemplate(itemId))
                return "I do not have " + ChatHelper::FormatItem(proto) + " for " + questName + ".";
    }
    if (quest->GetRewOrReqMoney() < 0 && !alt->HasEnoughMoney(-quest->GetRewOrReqMoney()))
        return "I need " + ChatHelper::formatMoney(-quest->GetRewOrReqMoney()) + " to complete " + questName + ".";
    bool room = quest->GetRewChoiceItemsCount() == 0 ||
                HasRoomFor(alt, quest->RewardChoiceItemId[choice], quest->RewardChoiceItemCount[choice]);
    for (uint32 i = 0; i < QUEST_REWARDS_COUNT; ++i)
        room = room && HasRoomFor(alt, quest->RewardItemId[i], quest->RewardItemIdCount[i]);
    if (!room)
        return "My bags are full, so I could not complete " + questName + ".";
    return "I cannot complete " + questName + " yet.";
}

// Report standard (playerbots fork TofuBotReport.h): the alt's result for the main's turn-in summary (mod-tofubots-adjustments' quest tally), keyed by the main's quest. The alt still tells its line; while the tally's round is open the channel writes it to Server.log instead of chat.
void ReportTurnIn(Player* main, Player* alt, Quest const* quest, Quest const* mainQuest, std::string const& result,
                  std::string const& detail = "")
{
    if (!main)
        return;
    TofuBotReport::Add(main->GetGUID(), TofuBotReport::QuestKey((mainQuest ? mainQuest : quest)->GetQuestId()),
                       alt->GetName(), result, detail);
}

// RepeatBlocker as a short result for the report.
std::string RepeatResult(Player* alt, Quest const* quest)
{
    if (!alt->SatisfyQuestDay(quest, false))
        return alt->IsDailyQuestDone(quest->GetQuestId()) ? "Already turned in today" : "Daily quest limit reached";
    if (!alt->SatisfyQuestWeek(quest, false))
        return "Already turned in this week";
    if (!alt->SatisfyQuestMonth(quest, false))
        return "Already turned in this month";
    if (!alt->SatisfyQuestSeasonal(quest, false))
        return "Already turned in this season";
    return "Already turned in";
}

// One alt's multibox turn-in of a quest in its log, rewarded as WorldSession::HandleQuestgiverChooseRewardOpcode would
// reward it at the giver (no walk, no range check): the same RewardQuest (XP, gold, reputation, items, spells, titles,
// mail, achievement and statistic criteria), the Alterac Valley hook, and the giver's quest reward scripts. Its reward
// choice is TofuQuestReward's, as for every bot turn-in. With no giver the alt stands in for it and casts the reward
// spell on itself. mainQuest is set when the quest is the alt's own class or faction copy of the main's quest.
void RewardAltQuest(Player* main, Player* alt, Quest const* quest, Object* giver, Quest const* mainQuest)
{
    uint32 const questId = quest->GetQuestId();
    PlayerbotAI* altAI = GET_PLAYERBOT_AI(alt);
    if (!altAI)
        return;
    std::string const questName = ChatHelper::FormatQuest(quest);

    if (quest->GetRewOrReqMoney() < 0 && !alt->HasEnoughMoney(-quest->GetRewOrReqMoney()))
    {
        ReportTurnIn(main, alt, quest, mainQuest, "Not enough gold", ChatHelper::formatMoney(-quest->GetRewOrReqMoney()));
        altAI->TellMaster("I need " + ChatHelper::formatMoney(-quest->GetRewOrReqMoney()) + " to complete " +
                          questName + ".");
        return;
    }

    bool upgrade = false;
    uint32 const choice = TofuQuestReward::Pick(alt, altAI, quest, upgrade);
    bool room = quest->GetRewChoiceItemsCount() == 0 ||
                HasRoomFor(alt, quest->RewardChoiceItemId[choice], quest->RewardChoiceItemCount[choice]);
    for (uint32 i = 0; i < QUEST_REWARDS_COUNT; ++i)
        room = room && HasRoomFor(alt, quest->RewardItemId[i], quest->RewardItemIdCount[i]);
    if (!room)
    {
        ReportTurnIn(main, alt, quest, mainQuest, "Bags full");
        altAI->TellMaster("My bags are full, so I could not complete " + questName + ".");
        return;
    }

    // A daily done today (or the daily limit), a weekly done this week, and the like: say so before giving anything.
    if (std::string const repeat = RepeatBlocker(alt, quest); !repeat.empty())
    {
        ReportTurnIn(main, alt, quest, mainQuest, RepeatResult(alt, quest));
        altAI->TellMaster(repeat);
        return;
    }

    // His kill, item, and exploration credit counts for the alt (it may never have been near): the quest is marked
    // complete, and the items it asks to bring are given, so RewardQuest takes them as at a normal turn-in.
    if (std::string const blocker = GiveRequiredQuestItems(alt, quest); !blocker.empty())
    {
        ReportTurnIn(main, alt, quest, mainQuest, "No bag room for the quest items");
        altAI->TellMaster(blocker);
        return;
    }
    QuestStatus const status = alt->GetQuestStatus(questId);
    if (status == QUEST_STATUS_INCOMPLETE || status == QUEST_STATUS_FAILED)
        alt->CompleteQuest(questId);

    if (!alt->CanRewardQuest(quest, choice, false))
    {
        ReportTurnIn(main, alt, quest, mainQuest, "Could not turn it in");
        altAI->TellMaster(TurnInBlocker(alt, quest, choice));
        return;
    }

    alt->RewardQuest(quest, choice, giver ? giver : alt, false);
    ClearLeftoverQuestItems(alt, quest);
    if (!giver)
        CastRewardSpellWithoutGiver(alt, quest);

    if (Battleground* bg = alt->GetBattleground())
        if (bg->GetBgTypeID(true) == BATTLEGROUND_AV)
            bg->ToBattlegroundAV()->HandleQuestComplete(questId, alt);

    if (giver)
    {
        if (Creature* creature = giver->ToCreature())
        {
            if (!sScriptMgr->OnQuestReward(alt, creature, quest, choice))
                creature->AI()->sQuestReward(alt, quest, choice);
        }
        else if (GameObject* object = giver->ToGameObject())
        {
            if (!sScriptMgr->OnQuestReward(alt, object, quest, choice))
                object->AI()->QuestReward(alt, quest, choice);
        }
    }

    auto isWorn = [&](uint32 itemId)
    {
        for (uint8 slot = EQUIPMENT_SLOT_START; slot < EQUIPMENT_SLOT_END; ++slot)
        {
            Item* worn = alt->GetItemByPos(INVENTORY_SLOT_BAG_0, slot);
            if (worn && worn->GetEntry() == itemId)
                return true;
        }
        return false;
    };

    // The chosen item goes on when TofuQuestReward found it an upgrade; fixed reward items when they raise its
    // stats (the gear-on-receipt test).
    uint32 const chosenItem = quest->GetRewChoiceItemsCount() ? quest->RewardChoiceItemId[choice] : 0;
    ItemTemplate const* chosenProto = chosenItem ? sObjectMgr->GetItemTemplate(chosenItem) : nullptr;
    if (upgrade)
        TofuQuestReward::EquipPicked(altAI, quest, choice);
    bool const chosenWorn = upgrade && chosenProto && isWorn(chosenItem);

    std::string message = "Turned in " + questName;
    std::vector<std::string> equipped;  // for the report's "Equipped upgrades" line
    if (chosenProto)
        message += ", took " + ChatHelper::FormatItem(chosenProto) + (chosenWorn ? " and equipped it" : "");
    if (chosenWorn)
        equipped.push_back(ChatHelper::FormatItem(chosenProto));
    StatsWeightCalculator calculator(alt);
    bool const autoEquip = TofuAutonomousAlt::IsAutoBehaviorOn(alt, TofuAutonomousAlt::AutoBehavior::Equip);
    for (uint32 i = 0; autoEquip && i < QUEST_REWARDS_COUNT; ++i)
    {
        ItemTemplate const* fixed =
            quest->RewardItemId[i] ? sObjectMgr->GetItemTemplate(quest->RewardItemId[i]) : nullptr;
        // A fixed reward that is no upgrade is skipped (before tofu.40 this returned, which dropped the rest of the
        // turn-in report and any later fixed reward's upgrade check).
        if (!fixed || RewardUpgradeGain(alt, altAI, calculator, fixed) <= 0.0f)
            continue;
        EquipAction(altAI).EquipItems({ fixed->ItemId });
        if (isWorn(fixed->ItemId))
        {
            message += ", equipped " + ChatHelper::FormatItem(fixed);
            equipped.push_back(ChatHelper::FormatItem(fixed));
        }
    }
    if (main && !equipped.empty())
    {
        std::string items;
        for (std::string const& item : equipped)
            items += (items.empty() ? "" : ", ") + item;
        TofuBotReport::AddNote(main->GetGUID(), TofuBotReport::QuestKey((mainQuest ? mainQuest : quest)->GetQuestId()),
                               "Equipped upgrades", alt->GetName(), items);
    }
    if (mainQuest)
    {
        std::string const giverName = TofuQuestVersions::GiverName(giver);
        message += " (my " + TofuQuestVersions::Label(mainQuest, quest) + " of your " +
                   ChatHelper::FormatQuest(mainQuest) + (giverName.empty() ? "" : ", at " + giverName) + ")";
    }
    altAI->TellMaster(message + ".");

    if (mainQuest)
        LOG_INFO("module", "mod-autonomous-altbots: multibox {} completed quest {} as the {} of {}'s quest {} (giver {})",
                 alt->GetName(), questId, TofuQuestVersions::Label(mainQuest, quest), main->GetName(),
                 mainQuest->GetQuestId(), giver ? TofuQuestVersions::GiverName(giver) : "none on its map");
    else if (g_Config.verboseLogging)
        LOG_INFO("module", "mod-autonomous-altbots: multibox {} completed quest {} with {} (giver {})", alt->GetName(),
                 questId, main->GetName(), giver ? giver->GetGUID().ToString() : "none on its map");
}

// Multibox turn-in: when the main is rewarded, each alt with the quest in its log is completed and rewarded
// (RewardAltQuest) at his giver when that is on its map. With Multibox.Counterparts, an alt that cannot have his quest
// for class or race and holds its own listed copy (TofuQuestVersions) turns that in instead, at the copy's own quest
// giver as if it stood next to it: his giver when it also takes the copy, else that copy's giver anywhere on its map.
void MultiboxRewardQuest(Player* main, Quest const* quest, ObjectGuid giverGuid)
{
    uint32 const questId = quest->GetQuestId();
    for (Player* alt : MultiboxAltsOf(main))
    {
        // Only a quest the alt holds, in its log or on its quest shelf (accepted normally, so prerequisites and level were met).
        if (HoldsQuest(alt, questId))
        {
            RewardAltQuest(main, alt, quest, AltQuestGiver(alt, giverGuid, questId, true), nullptr);
            continue;
        }
        if (!g_Config.multiboxCounterparts)
            continue;
        Quest const* mine = TofuQuestVersions::Held(alt, quest);
        if (!mine)
            continue;
        Object* giver = AltQuestGiver(alt, giverGuid, mine->GetQuestId(), true);
        if (!giver)
            giver = TofuQuestVersions::FindGiver(alt, mine, true);
        RewardAltQuest(main, alt, mine, giver, quest);
    }
}

// A quest an item starts and that needs that item to be turned in comes with the item (as the playerbots fork's share
// accept gives it). The main's own item is never touched.
void GiveQuestStarterItem(Player* alt, Quest const* quest)
{
    static std::unordered_map<uint32, uint32> starters;  // quest id -> item; world thread only
    static bool built = false;
    if (!built)
    {
        for (auto const& [itemId, proto] : *sObjectMgr->GetItemTemplateStore())
            if (proto.StartQuest)
                starters.emplace(proto.StartQuest, itemId);
        built = true;
    }

    auto it = starters.find(quest->GetQuestId());
    if (it == starters.end() || alt->HasItemCount(it->second, 1, true))
        return;
    for (uint32 i = 0; i < QUEST_ITEM_OBJECTIVES_COUNT; ++i)
        if (quest->RequiredItemId[i] == it->second)
        {
            TofuAutonomousAlt::StoreStacked(alt, it->second, std::max<uint32>(quest->RequiredItemCount[i], 1));
            return;
        }
}

// One alt's multibox accept, as WorldSession::HandleQuestgiverAcceptQuestOpcode would accept it at the giver (no walk, no
// range check): AddQuestAndCheckCompletion with that giver, so the giver's accept scripts run, then the starter item and
// the quest's source spell. With no giver the quest is added as a share would add it, and so is a group event
// (QUEST_FLAGS_PARTY_ACCEPT: escorts and the like), because the main's accept already started it and the giver's script
// would start it over. mainQuest is set when the quest is the alt's own class or faction copy of the main's quest.
void AcceptAltQuest(Player* main, Player* alt, Quest const* quest, Object* giver, Quest const* mainQuest)
{
    uint32 const questId = quest->GetQuestId();
    // An alt that holds its own item that starts the quest accepts it from that item, as the main did from his: the
    // item's accept script runs and the core destroys the item unless the quest needs it to be turned in.
    uint32 ownStarterId = 0;
    if (Item* ownStarter = TofuAutonomousAlt::FindQuestStarterItem(alt, questId))
    {
        giver = ownStarter;
        ownStarterId = ownStarter->GetEntry();
    }
    uint32 const starterHeld = ownStarterId ? alt->GetItemCount(ownStarterId, false) : 0;
    // As the core's own group accept (WorldSession::HandleQuestConfirmAccept) does it: no giver, so no second start.
    bool const alreadyStarted = !ownStarterId && quest->HasFlag(QUEST_FLAGS_PARTY_ACCEPT);
    alt->AddQuestAndCheckCompletion(quest, alreadyStarted ? nullptr : giver);
    if (alt->GetQuestStatus(questId) == QUEST_STATUS_NONE)
        return;
    if (ownStarterId)
        LOG_INFO("playerbots",
                 "mod-autonomous-altbots: multibox {} accepted quest {} from its own starter item {} ({})",
                 alt->GetName(), questId, ownStarterId,
                 alt->GetItemCount(ownStarterId, false) < starterHeld ? "used up" : "kept, the quest needs it");
    GiveQuestStarterItem(alt, quest);
    if (quest->GetSrcSpell() > 0)
        alt->CastSpell(alt, quest->GetSrcSpell(), true);

    if (PlayerbotAI* altAI = GET_PLAYERBOT_AI(alt))
    {
        if (mainQuest)
        {
            std::string const giverName = TofuQuestVersions::GiverName(giver);
            altAI->TellMaster("Accepted " + ChatHelper::FormatQuest(quest) + " (the " +
                              TofuQuestVersions::Label(mainQuest, quest) + " of your " +
                              ChatHelper::FormatQuest(mainQuest) + (giverName.empty() ? "" : ", from " + giverName) +
                              ").");
        }
        else
            altAI->TellMaster("Accepted " + ChatHelper::FormatQuest(quest) + " (synced with you).");
    }
    if (mainQuest)
        LOG_INFO("module", "mod-autonomous-altbots: multibox {} accepted quest {} as the {} of {}'s quest {} (giver {})",
                 alt->GetName(), questId, TofuQuestVersions::Label(mainQuest, quest), main->GetName(),
                 mainQuest->GetQuestId(), giver ? TofuQuestVersions::GiverName(giver) : "none on its map");
    else if (g_Config.verboseLogging)
        LOG_INFO("module", "mod-autonomous-altbots: multibox {} accepted quest {} with {} (giver {})", alt->GetName(),
                 questId, main->GetName(), giver ? giver->GetGUID().ToString() : "none on its map");
}

// Multibox accept fallback: AcceptFallbackSeconds after the main accepted, each alt still without the quest (no share
// reached it) accepts it (AcceptAltQuest) at his giver when that is on its map. With Multibox.Counterparts, an alt that
// cannot take his quest for class or race takes its own listed copy (TofuQuestVersions) instead, from the copy's own
// quest giver as if it stood next to it. Bots that cannot take it stay silent (the quest tally names them and says why).
void MultiboxAcceptQuest(Player* main, Quest const* quest, ObjectGuid giverGuid)
{
    uint32 const questId = quest->GetQuestId();
    if (main->GetQuestStatus(questId) == QUEST_STATUS_NONE)
        return;  // he abandoned it in the meantime

    for (Player* alt : MultiboxAltsOf(main))
    {
        if (alt->GetQuestStatus(questId) != QUEST_STATUS_NONE || quest->IsAutoComplete())
            continue;
        if (alt->CanTakeQuest(quest, false) && alt->CanAddQuest(quest, false))
        {
            AcceptAltQuest(main, alt, quest, AltQuestGiver(alt, giverGuid, questId, false), nullptr);
            continue;
        }
        if (!g_Config.multiboxCounterparts)
            continue;
        Quest const* mine = TofuQuestVersions::ForTake(alt, quest);
        if (!mine || mine->IsAutoComplete())
            continue;
        Object* giver = AltQuestGiver(alt, giverGuid, mine->GetQuestId(), false);
        if (!giver)
            giver = TofuQuestVersions::FindGiver(alt, mine, false);
        AcceptAltQuest(main, alt, mine, giver, quest);
    }
}

void ProcessPendingAccepts()
{
    if (g_PendingAccepts.empty())
        return;
    uint32 const now = getMSTime();
    std::vector<PendingAccept> due;
    std::erase_if(g_PendingAccepts, [&](PendingAccept const& pending)
    {
        if (getMSTimeDiff(pending.startMs, now) < g_Config.multiboxAcceptFallbackMs)
            return false;
        due.push_back(pending);
        return true;
    });
    for (PendingAccept const& pending : due)
    {
        Player* main = ObjectAccessor::FindPlayer(pending.main);
        Quest const* quest = sObjectMgr->GetQuestTemplate(pending.questId);
        if (quest && IsMultiboxMain(main) && main->IsInWorld())
            MultiboxAcceptQuest(main, quest, pending.giver);
    }
}

// Abandons a quest in the alt's log as WorldSession::HandleQuestLogRemoveQuest does for its slot (AbandonQuest leaves
// the slot set). False when it is not in the log or its source item cannot be taken.
bool AbandonAltQuest(Player* alt, uint32 questId)
{
    uint16 const slot = alt->FindQuestSlot(questId);
    if (slot >= MAX_QUEST_LOG_SIZE)
        return false;

    if (!alt->TakeQuestSourceItem(questId, false))
        return false;

    if (Quest const* quest = sObjectMgr->GetQuestTemplate(questId))
    {
        if (quest->HasSpecialFlag(QUEST_SPECIAL_FLAGS_TIMED))
            alt->RemoveTimedQuest(questId);

        if (quest->HasFlag(QUEST_FLAGS_FLAGS_PVP))
        {
            alt->pvpInfo.IsHostile = alt->pvpInfo.IsInHostileArea || alt->HasPvPForcingQuest();
            alt->UpdatePvPState();
        }
    }

    alt->AbandonQuest(questId);
    alt->RemoveActiveQuest(questId);
    alt->RemoveTimedAchievement(ACHIEVEMENT_TIMED_TYPE_QUEST, questId);
    alt->SetQuestSlot(slot, 0);
    alt->UpdateAchievementCriteria(ACHIEVEMENT_CRITERIA_TYPE_QUEST_ABANDONED, 1);
    return true;
}

// Multibox abandon: alts with the quest abandon it; with Multibox.Counterparts an alt holding its own listed copy of it
// (TofuQuestVersions) abandons that copy.
void MultiboxAbandonQuest(Player* main, uint32 questId)
{
    Quest const* quest = sObjectMgr->GetQuestTemplate(questId);
    for (Player* alt : MultiboxAltsOf(main))
    {
        if (alt->FindQuestSlot(questId) < MAX_QUEST_LOG_SIZE)
        {
            AbandonAltQuest(alt, questId);
            continue;
        }
        if (!g_Config.multiboxCounterparts || !quest)
            continue;
        Quest const* mine = TofuQuestVersions::Held(alt, quest);
        if (mine && AbandonAltQuest(alt, mine->GetQuestId()))
            LOG_INFO("module", "mod-autonomous-altbots: multibox {} abandoned quest {} as the {} of {}'s quest {}",
                     alt->GetName(), mine->GetQuestId(), TofuQuestVersions::Label(quest, mine), main->GetName(),
                     questId);
    }
}

void MultiboxTrainer(Player* main, Creature* npc)
{
    // Class trainers only: professions and riding are trained on command (mod-tofubots-adjustments "train ...").
    Trainer::Trainer const* trainer = sObjectMgr->GetTrainer(npc->GetEntry());
    if (!trainer || trainer->GetTrainerType() != Trainer::Type::Class)
        return;

    for (Player* alt : MultiboxAltsOf(main))
    {
        if (!TofuAutonomousAlt::IsAutoBehaviorOn(alt, TofuAutonomousAlt::AutoBehavior::Spells))
            continue;
        uint32 shortfall = 0;
        TofuAutonomousAlt::LearnClassTrainerSpells(alt, &shortfall);
        if (shortfall)
            TofuBotReport::Say(alt, "Need more gold to train spells", ChatHelper::formatMoney(shortfall));
    }
}

// Buys `units` purchases of a vendor item without walking there (the alt pays the list price).
// Each restock line also goes to Playerbots.log; a stop for full bags is told to the master per item.
uint32 MultiboxBuy(Player* alt, VendorItem const* vendorItem, ItemTemplate const* proto, uint32 units,
                   TofuAutonomousAlt::RestockResult& result)
{
    uint32 bought = 0;
    bool bagsFull = false;
    bool poor = false;
    uint32 const perBuy = std::max<uint32>(proto->BuyCount, 1);
    for (uint32 i = 0; i < units; ++i)
    {
        if (proto->BuyPrice && !alt->HasEnoughMoney(proto->BuyPrice))
        {
            result.shortOfGold = true;
            poor = true;
            break;
        }
        // Fills existing stacks in any bag (quiver and ammo pouch included) first, as a vendor purchase does.
        if (!TofuAutonomousAlt::StoreStacked(alt, vendorItem->item, perBuy))
        {
            bagsFull = true;
            break;
        }
        alt->ModifyMoney(-static_cast<int32>(proto->BuyPrice));
        result.restockCost += proto->BuyPrice;
        ++bought;
    }
    if (bought)
        result.bought.push_back(proto->ItemId);

    uint32 const wanted = units * perBuy;
    if (bought)
        LOG_INFO("playerbots", "mod-autonomous-altbots: multibox {} restocked {} ({}) x{} of {} wanted for {} copper",
                 alt->GetName(), proto->ItemId, proto->Name1, bought * perBuy, wanted, bought * proto->BuyPrice);
    if (bagsFull)
    {
        TofuBotReport::Say(alt, "Bags full, could not restock", ChatHelper::FormatItem(proto));
        LOG_INFO("playerbots",
                 "mod-autonomous-altbots: multibox {} has no bag room to restock {} ({}): bought {} of {}",
                 alt->GetName(), proto->ItemId, proto->Name1, bought * perBuy, wanted);
    }
    if (poor)
        LOG_INFO("playerbots",
                 "mod-autonomous-altbots: multibox {} ran out of gold restocking {} ({}): bought {} of {}",
                 alt->GetName(), proto->ItemId, proto->Name1, bought * perBuy, wanted);
    return bought;
}

// The multibox sale for one bot: grays, and weapons and armor that are soulbound or white quality and that it cannot
// use or that are no upgrade over what it wears, then bound usable consumables beyond ConsumableKeep of each. `sold` counts
// the items and `money` the copper (both added to).
void SellJunkFor(Player* alt, uint32& sold, uint32& money)
{
    // Sell grays, and weapons and armor that are soulbound or white quality and that it cannot use or that are no
    // upgrade over what it wears. Unbound green-or-better gear is kept for the guild bank.
    std::vector<Item*> toSell;
    for (Item* item : BagItems(alt))
    {
        ItemTemplate const* proto = item->GetTemplate();
        // Kept items and profession tools (IsProfessionTool) are never sold.
        if (TofuAutonomousAlt::IsKeptItem(proto->ItemId))
            continue;
        // Items another module holds for the bot (the weapons a fishing bot put away for its pole) are never sold.
        if (TofuAutonomousAlt::IsHeldItem(alt, item))
            continue;
        // What the player marked for sale in the inventory window goes, whatever the rules below say.
        if (proto->SellPrice && TofuBotItems::IsMarkedToSell(alt, item))
        {
            toSell.push_back(item);
            continue;
        }
        if (IsProfessionTool(proto))
            continue;
        if (!proto->SellPrice || proto->Class == ITEM_CLASS_QUEST)
            continue;
        if (proto->Quality == ITEM_QUALITY_POOR)
        {
            toSell.push_back(item);
            continue;
        }
        bool const gear = (proto->Class == ITEM_CLASS_WEAPON || proto->Class == ITEM_CLASS_ARMOR) &&
                          proto->InventoryType != INVTYPE_BODY && proto->InventoryType != INVTYPE_TABARD;
        if (!gear || (!item->IsSoulBound() && proto->Quality != ITEM_QUALITY_NORMAL))
            continue;
        ItemUsage const usage = UsageFor(alt, proto->ItemId);
        if (alt->CanUseItem(proto) != EQUIP_ERR_OK || (usage != ITEM_USAGE_EQUIP && usage != ITEM_USAGE_REPLACE))
            toSell.push_back(item);
    }

    for (Item* item : toSell)
    {
        uint32 const price = item->GetTemplate()->SellPrice * item->GetCount();
        sold += item->GetCount();
        money += price;
        alt->ModifyMoney(static_cast<int32>(price));
        alt->DestroyItem(item->GetBagSlot(), item->GetSlot(), true);
    }

    // Sell bound usable consumables beyond ConsumableKeep of each (unbound ones wait for the guild bank).
    for (auto const& [itemId, extra] : ConsumableExcess(alt))
    {
        ItemTemplate const* proto = sObjectMgr->GetItemTemplate(itemId);
        if (!proto || !proto->SellPrice)
            continue;
        alt->DestroyItemCount(itemId, extra, true);
        alt->ModifyMoney(static_cast<int32>(proto->SellPrice * extra));
        sold += extra;
        money += proto->SellPrice * extra;
    }
}

// Repairs everything the bot wears and carries, for its own gold.
void RepairFor(Player* alt, TofuAutonomousAlt::RestockResult& result)
{
    uint32 const before = alt->GetMoney();
    alt->DurabilityRepairAll(true, 1.0f, false);
    result.repairCost = before - std::min(before, alt->GetMoney());
    for (uint8 slot = EQUIPMENT_SLOT_START; slot < EQUIPMENT_SLOT_END; ++slot)
    {
        Item* item = alt->GetItemByPos(INVENTORY_SLOT_BAG_0, slot);
        if (item && item->GetUInt32Value(ITEM_FIELD_DURABILITY) < item->GetUInt32Value(ITEM_FIELD_MAXDURABILITY))
            result.stillBroken = true;
    }
}

uint32 ReagentTargetFor(ItemTemplate const* proto)
{
    return std::min<uint32>(g_Config.multiboxReagentTarget, proto->GetMaxStackSize());
}

struct RestockWant
{
    VendorItem const* vendorItem = nullptr;
    ItemTemplate const* proto = nullptr;
    uint32 units = 0;  // purchases, each of proto->BuyCount items
    bool ammo = false;
};

// What the bot would buy from this vendor list: the reagents its class spells use, and the best usable ammo for its
// ranged weapon, each up to its target.
std::vector<RestockWant> RestockWants(Player* alt, VendorItemData const* items)
{
    std::vector<RestockWant> wants;
    if (!items)
        return wants;
    uint32 const ammoSubClass = TofuAutonomousAlt::AmmoSubClassFor(alt);
    std::unordered_set<uint32> const reagents = ClassReagents(alt);

    RestockWant ammo;
    ammo.ammo = true;
    auto add = [&](RestockWant want, uint32 target)
    {
        uint32 const have = alt->GetItemCount(want.proto->ItemId, false);
        if (have >= target)
            return;
        uint32 const perBuy = std::max<uint32>(want.proto->BuyCount, 1);
        want.units = (target - have + perBuy - 1) / perBuy;
        wants.push_back(want);
    };
    for (VendorItem const* vendorItem : items->m_items)
    {
        if (!vendorItem || vendorItem->ExtendedCost || vendorItem->maxcount)
            continue;
        ItemTemplate const* proto = sObjectMgr->GetItemTemplate(vendorItem->item);
        if (!proto || alt->CanUseItem(proto) != EQUIP_ERR_OK)
            continue;

        bool const betterAmmo = !ammo.proto || proto->ItemLevel > ammo.proto->ItemLevel;
        if (ammoSubClass && proto->Class == ITEM_CLASS_PROJECTILE && proto->SubClass == ammoSubClass &&
            proto->RequiredLevel <= alt->GetLevel() && betterAmmo)
        {
            ammo.vendorItem = vendorItem;
            ammo.proto = proto;
        }
        if (reagents.contains(proto->ItemId))
            add({vendorItem, proto}, ReagentTargetFor(proto));
    }
    if (ammo.proto)
        add(ammo, g_Config.multiboxAmmoTarget);
    return wants;
}

void RestockFor(Player* alt, VendorItemData const* items, TofuAutonomousAlt::RestockResult& result)
{
    for (RestockWant const& want : RestockWants(alt, items))
        if (MultiboxBuy(alt, want.vendorItem, want.proto, want.units, result) && want.ammo)
            alt->SetAmmo(want.proto->ItemId);
}

// The ammo it carries for its ranged weapon, of any kind it can use.
uint32 AmmoCount(Player* alt, uint32 ammoSubClass)
{
    uint32 count = 0;
    for (Item* item : BagItems(alt))
    {
        ItemTemplate const* proto = item->GetTemplate();
        if (proto->Class == ITEM_CLASS_PROJECTILE && proto->SubClass == ammoSubClass &&
            alt->CanUseItem(proto) == EQUIP_ERR_OK)
            count += item->GetCount();
    }
    return count;
}

// TofuAutonomousAlt::NeedsRestock. A bot with enough ammo of any kind is not sent out for more of a better one.
bool NeedsRestockFrom(Player* alt, VendorItemData const* items)
{
    uint32 const ammoSubClass = TofuAutonomousAlt::AmmoSubClassFor(alt);
    bool const shortOfAmmo = ammoSubClass && AmmoCount(alt, ammoSubClass) < g_Config.multiboxAmmoTarget;
    if (items)
    {
        for (RestockWant const& want : RestockWants(alt, items))
            if (!want.ammo || shortOfAmmo)
                return true;
        return false;
    }
    if (shortOfAmmo)
        return true;
    for (uint32 reagent : ClassReagents(alt))
        // A reagent without a price is not sold (Soul Shards).
        if (ItemTemplate const* proto = sObjectMgr->GetItemTemplate(reagent);
            proto && proto->BuyPrice > 0 && alt->CanUseItem(proto) == EQUIP_ERR_OK &&
            alt->GetItemCount(reagent, false) < ReagentTargetFor(proto))
            return true;
    return false;
}

void MultiboxVendor(Player* main, Creature* npc)
{
    uint32 const currentList = main->GetSession()->GetCurrentVendor();
    VendorItemData const* items =
        currentList ? sObjectMgr->GetNpcVendorItemList(currentList) : npc->GetVendorItems();

    for (Player* alt : MultiboxAltsOf(main))
    {
        if (!TofuAutonomousAlt::IsAutoBehaviorOn(alt, TofuAutonomousAlt::AutoBehavior::Vendor))
            continue;
        PlayerbotAI* altAI = GET_PLAYERBOT_AI(alt);
        uint32 sold = 0;
        uint32 money = 0;
        SellJunkFor(alt, sold, money);

        TofuAutonomousAlt::RestockResult result;
        RepairFor(alt, result);
        if (result.stillBroken)
            altAI->TellMaster("I do not have enough gold to repair all my gear.");
        RestockFor(alt, items, result);
        if (result.shortOfGold)
            altAI->TellMaster("I do not have enough gold to restock.");
    }
}

// Moves the alt's gold to its keep amount, as Jamba-Trade does for a client at the guild bank: everything above the
// amount is deposited; below it, the difference is withdrawn (capped by the bank's balance; the core refuses more than
// the rank's daily gold limit). Characters with no setting, or a setting that is off, are left alone.
void MultiboxGuildBankGold(Guild* guild, Player* alt)
{
    Optional<uint32> const keep = GoldKeepFor(alt->GetGUID().GetCounter());
    WorldSession* session = alt->GetSession();
    if (!keep || !session)
        return;

    uint32 const money = alt->GetMoney();
    if (money > *keep)
    {
        uint32 const amount = money - *keep;
        uint64 const before = guild->GetTotalBankMoney();
        guild->HandleMemberDepositMoney(session, amount);
        if (guild->GetTotalBankMoney() == before)
        {
            TofuBotReport::Say(alt, "Could not deposit gold, the guild bank is at its gold limit", FormatGold(amount));
            return;
        }
        LOG_INFO("module", "mod-autonomous-altbots: multibox {} deposited {} in the guild bank (keeps {})",
                 alt->GetName(), FormatGold(amount), FormatGold(*keep));
    }
    else if (money < *keep)
    {
        uint32 const need = *keep - money;
        uint32 const amount = static_cast<uint32>(std::min<uint64>(need, guild->GetTotalBankMoney()));
        if (!amount || !guild->HandleMemberWithdrawMoney(session, amount))
        {
            TofuBotReport::Say(alt, "Could not withdraw gold (the guild bank has none, or the rank's daily limit is too low)",
                               FormatGold(need));
            return;
        }
        LOG_INFO("module", "mod-autonomous-altbots: multibox {} withdrew {} from the guild bank (keeps {})",
                 alt->GetName(), FormatGold(amount), FormatGold(*keep));
        if (amount < need)
            TofuBotReport::Say(alt, "Guild bank short of gold", FormatGold(amount) + " of " + FormatGold(need));
    }
}

// Deposits one bot's unbound items of white quality or better into the configured guild bank tabs of `guild`, keeping
// ammo, class reagents, profession tools, quest items, temporary items, some potions and bandages, and gear it would
// equip; then, with Multibox.GuildBankGold, moves its gold to its keep amount. `deposited` and `failed` count items.
// World thread.
void GuildBankDepositFor(Guild* guild, Player* alt, uint32& deposited, uint32& failed)
{
    std::unordered_set<uint32> const reagents = ClassReagents(alt);
    std::unordered_map<uint32, uint32> keepLeft;  // per kept consumable: how many more stay in its bags
    std::vector<std::pair<ObjectGuid, uint32>> toDeposit;  // item, amount to split off (0 = the whole stack)
    for (Item* item : BagItems(alt))
    {
        ItemTemplate const* proto = item->GetTemplate();
        if (TofuAutonomousAlt::IsKeptItem(proto->ItemId))
            continue;
        // Items another module holds for the bot (the weapons a fishing bot put away for its pole) are never deposited.
        if (TofuAutonomousAlt::IsHeldItem(alt, item))
            continue;
        // Marked for sale by the player: it waits in the bags for a vendor.
        if (TofuBotItems::IsMarkedToSell(alt, item))
            continue;

        // Healing and mana potions and bandages: keep ConsumableKeep of each, deposit the rest. Other consumables take the general rule below.
        if (IsKeptConsumable(alt, item) && !item->IsSoulBound() && !item->IsBoundAccountWide())
        {
            if (!g_Config.multiboxConsumableKeep)
                continue;
            auto [it, fresh] = keepLeft.try_emplace(proto->ItemId, g_Config.multiboxConsumableKeep);
            uint32 const stays = std::min(it->second, item->GetCount());
            it->second -= stays;
            uint32 const extra = item->GetCount() - stays;
            if (extra)
                toDeposit.emplace_back(item->GetGUID(), extra == item->GetCount() ? 0 : extra);
            continue;
        }

        if (proto->Quality < ITEM_QUALITY_NORMAL || item->IsSoulBound() || item->IsBoundAccountWide() ||
            proto->Class == ITEM_CLASS_QUEST || proto->Class == ITEM_CLASS_PROJECTILE || proto->Duration ||
            IsProfessionTool(proto) || g_VendorTradeGoods.contains(proto->ItemId) ||
            item->IsConjuredConsumable() || item->IsRefundable() || reagents.contains(proto->ItemId))
            continue;
        ItemUsage const usage = UsageFor(alt, proto->ItemId);
        if (usage == ITEM_USAGE_EQUIP || usage == ITEM_USAGE_REPLACE)
            continue;
        toDeposit.emplace_back(item->GetGUID(), 0);
    }

    for (auto const& [itemGuid, split] : toDeposit)
    {
        bool stored = false;
        for (uint8 tab : g_Config.multiboxGuildBankTabs)
        {
            Item* item = alt->GetItemByGuid(itemGuid);
            if (!item)
            {
                stored = true;
                break;
            }
            uint32 const before = item->GetCount();
            guild->SwapItemsWithInventory(alt, false, tab, NULL_SLOT, item->GetBagSlot(), item->GetSlot(), split);
            Item* after = alt->GetItemByGuid(itemGuid);
            if (!after || (split && after->GetCount() < before))
            {
                stored = true;
                break;
            }
        }
        if (stored)
            ++deposited;
        else
            ++failed;
    }

    if (failed)
        TofuBotReport::Say(alt, "Could not deposit items (tabs full, or the rank cannot deposit)",
                           std::to_string(failed) + " items");

    if (g_Config.verboseLogging)
        LOG_INFO("module", "mod-autonomous-altbots: multibox {} deposited {} of {} items in the guild bank",
                 alt->GetName(), deposited, toDeposit.size());

    if (g_Config.multiboxGuildBankGold)
        MultiboxGuildBankGold(guild, alt);
}

// Deposits for each of the main's alts in his guild (GuildBankDepositFor).
void MultiboxGuildBank(Player* main)
{
    Guild* guild = main->GetGuildId() ? sGuildMgr->GetGuildById(main->GetGuildId()) : nullptr;
    if (!guild || g_Config.multiboxGuildBankTabs.empty())
        return;

    for (Player* alt : MultiboxAltsOf(main))
    {
        if (!TofuAutonomousAlt::IsAutoBehaviorOn(alt, TofuAutonomousAlt::AutoBehavior::GuildBank))
            continue;
        PlayerbotAI* altAI = GET_PLAYERBOT_AI(alt);
        if (alt->GetGuildId() != main->GetGuildId())
        {
            altAI->TellMaster("I am not in your guild, so I cannot use the guild bank.");
            continue;
        }
        uint32 deposited = 0;
        uint32 failed = 0;
        GuildBankDepositFor(guild, alt, deposited, failed);
    }
}

// Bot services for other modules (TofuAutonomousAlt::SetBotServices): the multibox sale and deposit for one bot at an
// object it can interact with.
void RegisterBotServices()
{
    TofuAutonomousAlt::SetBotServices(
        [](Player* bot, Creature* vendor, uint32& sold, uint32& money) -> bool
        {
            if (!bot->GetNPCIfCanInteractWith(vendor->GetGUID(), UNIT_NPC_FLAG_VENDOR))
                return false;
            SellJunkFor(bot, sold, money);
            return true;
        },
        [](Player* bot, WorldObject* bank, uint32& deposited, uint32& failed) -> bool
        {
            PlayerbotAI* botAI = GET_PLAYERBOT_AI(bot);
            if (!botAI || !bot->GetGameObjectIfCanInteractWith(bank->GetGUID(), GAMEOBJECT_TYPE_GUILD_BANK))
                return false;
            Guild* guild = bot->GetGuildId() ? sGuildMgr->GetGuildById(bot->GetGuildId()) : nullptr;
            if (!guild)
            {
                botAI->TellMaster("I am not in a guild, so I cannot use the guild bank.");
                return false;
            }
            if (g_Config.multiboxGuildBankTabs.empty())
                return false;
            GuildBankDepositFor(guild, bot, deposited, failed);
            return true;
        });
    TofuAutonomousAlt::SetRestockService(
        [](Player* bot, Creature* vendor, TofuAutonomousAlt::RestockResult& result) -> bool
        {
            bool const sells = bot->GetNPCIfCanInteractWith(vendor->GetGUID(), UNIT_NPC_FLAG_VENDOR);
            bool const repairs = bot->GetNPCIfCanInteractWith(vendor->GetGUID(), UNIT_NPC_FLAG_REPAIR);
            if (repairs)
                RepairFor(bot, result);
            if (sells)
                RestockFor(bot, vendor->GetVendorItems(), result);
            return sells || repairs;
        },
        NeedsRestockFrom);
}

// Group lead (Multibox.TakeLead). The player who logs in while no other member's game client is online leads the group; the first player whose altbots come online in it, or join it, leads it too, once. After that lead only moves by hand, until the group empties or disbands, or the player who brought the bots logs out while still leading.
// Bots count as offline here: a session without a game client is headless.
constexpr uint32 LEAD_BOT_WAIT_MS = 30 * IN_MILLISECONDS;  // a bot gets this long to have a master and share his group

struct PendingLeadBot
{
    ObjectGuid bot;
    uint32 queuedAt = 0;
};

std::mutex g_LeadMutex;  // the group hooks can run on map threads
std::vector<PendingLeadBot> g_PendingLeadBots;
std::unordered_map<ObjectGuid, ObjectGuid> g_BotBringers;  // group -> the player who first brought altbots into it

bool TakeLeadEnabled()
{
    return g_Config.multiboxEnable && g_Config.multiboxTakeLead;
}

bool HasGameClient(Player* player)
{
    return player && player->GetSession() && !player->GetSession()->IsHeadless();
}

bool IsLeadGroup(Group* group)
{
    return group && !group->isBGGroup() && !group->isBFGroup() && !group->isLFGGroup();
}

void QueueLeadBot(ObjectGuid bot)
{
    std::lock_guard lock(g_LeadMutex);
    g_PendingLeadBots.push_back({ bot, getMSTime() });
}

void ForgetBotBringer(ObjectGuid group)
{
    std::lock_guard lock(g_LeadMutex);
    g_BotBringers.erase(group);
}

void GiveLead(Group* group, Player* player, char const* why)
{
    if (group->IsLeader(player->GetGUID()))
        return;

    std::string const oldLeader = group->GetLeaderName();
    group->ChangeLeader(player->GetGUID());
    group->SendUpdate();
    LOG_INFO("module", "mod-autonomous-altbots: {} leads the group now, was {} ({})", player->GetName(), oldLeader, why);
}

// World thread, at a game client's login.
void LeadEmptyGroup(Player* player)
{
    Group* group = player->GetGroup();
    if (!TakeLeadEnabled() || !IsLeadGroup(group))
        return;

    for (Group::MemberSlot const& slot : group->GetMemberSlots())
        if (slot.guid != player->GetGUID() && HasGameClient(ObjectAccessor::FindConnectedPlayer(slot.guid)))
            return;

    ForgetBotBringer(group->GetGUID());
    GiveLead(group, player, "first player online");
}

// Whether the group's one lead for bringing altbots is still to be had; if so, it is this player's now.
bool ClaimBotBringer(Group* group, Player* player)
{
    std::lock_guard lock(g_LeadMutex);
    ObjectGuid& bringer = g_BotBringers[group->GetGUID()];
    if (bringer && (!group->IsLeader(bringer) || HasGameClient(ObjectAccessor::FindConnectedPlayer(bringer))))
        return false;

    bringer = player->GetGUID();
    return true;
}

// World thread. A bot gets its master, and often its group, a few updates after its login.
void ProcessLeadBots()
{
    std::vector<PendingLeadBot> pending;
    {
        std::lock_guard lock(g_LeadMutex);
        pending.swap(g_PendingLeadBots);
    }
    if (!TakeLeadEnabled())
        return;

    std::vector<PendingLeadBot> waiting;
    for (PendingLeadBot const& entry : pending)
    {
        Player* bot = ObjectAccessor::FindPlayer(entry.bot);
        if (bot && sRandomPlayerbotMgr.IsRandomBot(bot))
            continue;

        if (!TofuAutonomousAlt::IsAltWithRealPlayer(bot))
        {
            if (getMSTimeDiff(entry.queuedAt, getMSTime()) < LEAD_BOT_WAIT_MS)
                waiting.push_back(entry);
            continue;
        }

        Player* master = GET_PLAYERBOT_AI(bot)->GetMaster();
        Group* group = bot->GetGroup();
        if (IsLeadGroup(group) && ClaimBotBringer(group, master))
            GiveLead(group, master, "first to bring altbots");
    }

    std::lock_guard lock(g_LeadMutex);
    g_PendingLeadBots.insert(g_PendingLeadBots.begin(), waiting.begin(), waiting.end());
}

void ProcessMultibox()
{
    ProcessLeadBots();

    std::vector<MultiboxEvent> events;
    {
        std::lock_guard lock(g_MultiboxMutex);
        events.swap(g_MultiboxEvents);
    }
    ProcessPendingAccepts();

    for (MultiboxEvent const& event : events)
    {
        Player* main = ObjectAccessor::FindPlayer(event.main);
        if (!IsMultiboxMain(main) || !main->IsInWorld())
            continue;

        switch (event.type)
        {
            case MultiboxEventType::QuestAccepted:
                g_PendingAccepts.push_back({ event.main, event.id, event.npc, getMSTime() });
                break;
            case MultiboxEventType::QuestRewarded:
                if (Quest const* quest = sObjectMgr->GetQuestTemplate(event.id))
                    MultiboxRewardQuest(main, quest, event.npc);
                break;
            case MultiboxEventType::QuestAbandoned:
                MultiboxAbandonQuest(main, event.id);
                break;
            case MultiboxEventType::TrainerOpened:
                if (Creature* npc = ObjectAccessor::GetCreature(*main, event.npc))
                    MultiboxTrainer(main, npc);
                break;
            case MultiboxEventType::VendorOpened:
                if (Creature* npc = ObjectAccessor::GetCreature(*main, event.npc))
                    MultiboxVendor(main, npc);
                break;
            case MultiboxEventType::ItemReceived:
                MultiboxItemReceived(main, event.alt, event.item);
                break;
            case MultiboxEventType::GuildBankOpened:
            {
                // Once per opening: the client sends the activation again only when the window is reopened.
                uint32& last = g_MultiboxBankTimes[event.main];
                if (last && getMSTimeDiff(last, getMSTime()) < 10 * IN_MILLISECONDS)
                    break;
                if (main->GetGameObjectIfCanInteractWith(event.npc, GAMEOBJECT_TYPE_GUILD_BANK))
                {
                    last = getMSTime();
                    MultiboxGuildBank(main);
                }
                break;
            }
        }
    }
}

// Sends the whole tab for a CMSG_GUILD_BANK_QUERY_TAB (bank guid, tab, full update) that does not ask for it. Returns false when the core should handle the packet itself.
// The client asks for a tab's full contents only until its first update for that tab, and an update of one slot counts; the core answers a request without full update with no items at all. So an item moved in a tab not viewed yet left the tab's other items invisible until a /reload.
// Runs on the world thread right before the core handler (PROCESS_THREADUNSAFE), with that handler's checks; SendBankTabData checks the tab and the view right.
bool AnswerGuildBankTab(WorldSession* session, WorldPacket const& packet)
{
    constexpr std::size_t TAB_POS = sizeof(uint64);
    constexpr std::size_t FULL_UPDATE_POS = TAB_POS + sizeof(uint8);
    if (packet.size() < FULL_UPDATE_POS + sizeof(uint8) || packet.read<uint8>(FULL_UPDATE_POS))
        return false;

    Player* player = session ? session->GetPlayer() : nullptr;
    if (!player || !player->GetGameObjectIfCanInteractWith(ObjectGuid(packet.read<uint64>(0)), GAMEOBJECT_TYPE_GUILD_BANK))
        return false;

    Guild* guild = player->GetGuild();
    if (!guild)
        return false;

    guild->SendBankTabData(session, packet.read<uint8>(TAB_POS), true);
    return true;
}

class AutonomousAltBotsServerScript : public ServerScript
{
public:
    AutonomousAltBotsServerScript()
        : ServerScript("AutonomousAltBotsServerScript", { SERVERHOOK_CAN_PACKET_SEND, SERVERHOOK_CAN_PACKET_RECEIVE })
    {
    }

    // Answers a guild bank tab request in full (AnswerGuildBankTab). Otherwise only notes, from any thread, the quest giver a real player used and that he opened the guild bank (CMSG_GUILD_BANKER_ACTIVATE: bank guid, full update).
    bool CanPacketReceive(WorldSession* session, WorldPacket const& packet) override
    {
        // For every player, whatever the multibox settings. False: the core handler must not answer it again.
        if (packet.GetOpcode() == CMSG_GUILD_BANK_QUERY_TAB)
            return !AnswerGuildBankTab(session, packet);

        // The giver of a quest he accepts or turns in (guid, quest id, ...), for the multibox quest steps.
        uint16 const opcode = packet.GetOpcode();
        if ((opcode == CMSG_QUESTGIVER_ACCEPT_QUEST || opcode == CMSG_QUESTGIVER_CHOOSE_REWARD) &&
            g_Config.multiboxEnable && g_Config.multiboxQuests && packet.size() >= sizeof(uint64) + sizeof(uint32))
        {
            Player* player = session ? session->GetPlayer() : nullptr;
            if (IsMultiboxMain(player))
                NoteQuestGiver(player->GetGUID(), packet.read<uint32>(sizeof(uint64)),
                               opcode == CMSG_QUESTGIVER_ACCEPT_QUEST ? GiverKind::Accept : GiverKind::Reward,
                               ObjectGuid(packet.read<uint64>(0)));
            return true;
        }

        if (packet.GetOpcode() != CMSG_GUILD_BANKER_ACTIVATE || !g_Config.multiboxEnable ||
            !g_Config.multiboxGuildBank || packet.size() < sizeof(uint64))
            return true;

        Player* player = session ? session->GetPlayer() : nullptr;
        if (!IsMultiboxMain(player) || !player->GetGuildId())
            return true;

        MultiboxEvent event;
        event.type = MultiboxEventType::GuildBankOpened;
        event.main = player->GetGUID();
        event.npc = ObjectGuid(packet.read<uint64>(0));
        QueueMultibox(event);
        return true;
    }

    // Any thread: only notes that a real player's trainer or vendor window opened.
    bool CanPacketSend(WorldSession* session, WorldPacket const& packet) override
    {
        uint16 const opcode = packet.GetOpcode();
        if (opcode != SMSG_TRAINER_LIST && opcode != SMSG_LIST_INVENTORY)
            return true;

        if (!g_Config.multiboxEnable || packet.size() < sizeof(uint64))
            return true;

        Player* player = session ? session->GetPlayer() : nullptr;
        if (!IsMultiboxMain(player))
            return true;

        bool const trainer = opcode == SMSG_TRAINER_LIST;
        if ((trainer && !g_Config.multiboxTraining) || (!trainer && !g_Config.multiboxVendor))
            return true;

        MultiboxEvent event;
        event.type = trainer ? MultiboxEventType::TrainerOpened : MultiboxEventType::VendorOpened;
        event.main = player->GetGUID();
        event.npc = ObjectGuid(packet.read<uint64>(0));
        QueueMultibox(event);
        return true;
    }
};

// Pushes the quest version sets to the playerbots fork (TofuQuestVersions), read by multibox and by
// mod-tofubots-adjustments' qnpc, qsync, and quest tally. Needs the quest templates, so it runs at startup and on a
// config reload, not at the first config load. With Multibox.Counterparts off no set is pushed.
void ApplyQuestVersions()
{
    TofuQuestVersions::SetSets(g_Config.multiboxCounterparts ? g_Config.multiboxQuestVersions
                                                             : std::vector<std::vector<uint32>>{});
    LOG_INFO("module", "mod-autonomous-altbots: quest versions {} ({} set(s) of class and faction copies)",
             g_Config.multiboxCounterparts ? "enabled" : "disabled", TofuQuestVersions::SetCount());
}

class AutonomousAltBotsWorldScript : public WorldScript
{
public:
    AutonomousAltBotsWorldScript()
        : WorldScript(
              "AutonomousAltBotsWorldScript",
              { WORLDHOOK_ON_AFTER_CONFIG_LOAD, WORLDHOOK_ON_STARTUP, WORLDHOOK_ON_UPDATE })
    {
    }

    void OnAfterConfigLoad(bool reload) override
    {
        LoadConfig();
        if (reload)
        {
            ApplyQuestVersions();
            FindGankGuilds();
        }
        LOG_INFO(
            "module",
            "mod-autonomous-altbots v{}: {} (startup delay={}s, check interval={}s, logout {}s after the last player)",
            MODULE_VERSION,
            g_Config.enabled ? "enabled" : "disabled",
            g_Config.startupDelayMs / IN_MILLISECONDS,
            g_Config.checkIntervalMs / IN_MILLISECONDS,
            g_Config.noPlayerLogoutDelayMs / IN_MILLISECONDS);
    }

    void OnStartup() override
    {
        FindGankGuilds();
        LoadDesiredBots();
        LoadParties();
        LoadReturnPoints();
        LoadGoldKeeps();
        RegisterBotServices();
        BuildDepositExclusions();
        ApplyQuestVersions();
        if (g_Config.hubEscapeEnable && g_Config.hubEscapeQuestTarget)
            BuildQuestNpcIndex();
        if (g_Config.hearthEnable)
            BuildInnIndex();
        g_StartupElapsed = 0;
        g_CheckElapsed = 0;
        g_NoPlayerElapsed = 0;
        g_StartupComplete = g_Config.startupDelayMs == 0;
    }

    void OnUpdate(uint32 diff) override
    {
        ProcessStopWatch(diff);
        ProcessHardcoreDeaths();
        ProcessMultibox();

        if (!g_Config.enabled || !PlayerSettingsEnabled())
            return;

        if (!g_StartupComplete)
        {
            g_StartupElapsed += diff;
            if (g_StartupElapsed < g_Config.startupDelayMs)
                return;
            g_StartupComplete = true;
        }

        ProcessGankRecruitment(diff);

        g_CheckElapsed += diff;
        if (g_CheckElapsed < g_Config.checkIntervalMs)
            return;
        uint32 const elapsed = g_CheckElapsed;
        g_CheckElapsed = 0;

        bool const playerOnline = AnyRealPlayerInWorld();
        if (playerOnline)
            g_NoPlayerElapsed = 0;
        else
            g_NoPlayerElapsed += elapsed;

        bool const logoutAll = !playerOnline && g_NoPlayerElapsed >= g_Config.noPlayerLogoutDelayMs;

        // Turned off after the loop, because turning off changes g_DesiredBots.
        std::vector<std::pair<ObjectGuid, char const*>> turnOff;

        ProcessParties(playerOnline && !logoutAll);
        ProcessPartyRuns(playerOnline && !logoutAll);
        ProcessSoloHubs(playerOnline && !logoutAll);
        ProcessGankers(playerOnline && !logoutAll);

        for (ObjectGuid::LowType lowGuid : g_DesiredBots)
        {
            ObjectGuid guid = ObjectGuid::Create<HighGuid::Player>(lowGuid);
            Player* connected = FindConnectedCharacter(guid);

            if (!connected)
            {
                g_CaughtUpThisLogin.erase(lowGuid);
                g_RescueCheckedThisLogin.erase(lowGuid);
                g_HubIdleSince.erase(lowGuid);
                g_HubStayLogged.erase(lowGuid);
                g_HearthCheckedAt.erase(lowGuid);
                // A hub trip cut short by a logout is not resumed at the next login: every login starts clean (the
                // return point it saved is kept, so the hub escape can still send it back there).
                g_SoloHub.erase(lowGuid);
                TofuAutonomousAlt::ClearBotState(lowGuid);

                // Never log in while no real player is in the world.
                if (!playerOnline)
                    continue;

                // A Hardcore or dead Hardcore character never logs in as an autonomous alt.
                if (char const* reason = ChallengeBlockReason(GetOfflineChallengeState(guid)))
                {
                    turnOff.emplace_back(guid, reason);
                    continue;
                }

                // Its owner is loading a character from a game client (perhaps this one): wait for the next check.
                if (WorldSession* owner =
                        sWorldSessionMgr->FindSession(sCharacterCache->GetCharacterAccountIdByGuid(guid)))
                    if (!owner->IsHeadless() && owner->PlayerLoading())
                        continue;

                sRandomPlayerbotMgr.AddPlayerBot(guid, 0);
                continue;
            }

            if (!IsPlayerbot(connected))
            {
                if (g_Config.verboseLogging)
                    LOG_DEBUG("module", "mod-autonomous-altbots: {} is played from a game client; skipped",
                              connected->GetName());
                continue;
            }

            if (logoutAll)
            {
                LogoutAutonomousBot(guid);
                continue;
            }

            ChallengeState const state = GetChallengeState(connected);
            if (char const* reason = ChallengeBlockReason(state))
            {
                turnOff.emplace_back(guid, reason);
                continue;
            }

            RescueStranded(connected);
            UpdateHearth(connected);
            ApplyAutonomousStrategies(connected, state);
        }

        for (auto const& [guid, reason] : turnOff)
            TurnOffForChallenge(guid, reason);
    }

private:
    // A Hardcore alt that died is logged out before it can release and be resurrected (which mod-challenge-modes
    // answers with a kill and a kick, and which would repeat at every login).
    void ProcessHardcoreDeaths()
    {
        std::unordered_set<ObjectGuid::LowType> deaths;
        {
            std::lock_guard lock(g_PendingDeathsMutex);
            deaths.swap(g_PendingHardcoreDeaths);
        }

        for (ObjectGuid::LowType lowGuid : deaths)
            if (g_DesiredBots.contains(lowGuid))
                TurnOffForChallenge(ObjectGuid::Create<HighGuid::Player>(lowGuid), "died on the Hardcore challenge");
    }

    void ProcessStopWatch(uint32 diff)
    {
        for (auto itr = g_StopWatchElapsed.begin(); itr != g_StopWatchElapsed.end();)
        {
            ObjectGuid guid = ObjectGuid::Create<HighGuid::Player>(itr->first);
            if (sRandomPlayerbotMgr.GetPlayerBot(guid))
            {
                sRandomPlayerbotMgr.LogoutPlayerBot(guid);
                itr->second = 0;
            }
            else
            {
                itr->second += diff;
            }

            if (itr->second >= STOP_WATCH_DURATION_MS)
                itr = g_StopWatchElapsed.erase(itr);
            else
                ++itr;
        }
    }
};

void QueueReceivedItem(Player* player, Item* item)
{
    if (!g_Config.multiboxGear || !player || !item || !item->GetTemplate() ||
        item->GetTemplate()->InventoryType == INVTYPE_NON_EQUIP || !TofuAutonomousAlt::IsMultiboxAlt(player))
        return;
    PlayerbotAI* botAI = GET_PLAYERBOT_AI(player);
    Player* master = botAI ? botAI->GetMaster() : nullptr;
    if (!master)
        return;
    MultiboxEvent event;
    event.type = MultiboxEventType::ItemReceived;
    event.main = master->GetGUID();
    event.alt = player->GetGUID();
    event.item = item->GetGUID();
    QueueMultibox(event);
}

class AutonomousAltBotsPlayerScript : public PlayerScript
{
public:
    AutonomousAltBotsPlayerScript()
        : PlayerScript("AutonomousAltBotsPlayerScript",
                       { PLAYERHOOK_ON_PLAYER_JUST_DIED, PLAYERHOOK_CAN_GROUP_INVITE, PLAYERHOOK_ON_DELETE_FROM_DB,
                         PLAYERHOOK_ON_PLAYER_COMPLETE_QUEST, PLAYERHOOK_ON_QUEST_ABANDON, PLAYERHOOK_ON_LOGIN,
                         PLAYERHOOK_ON_PLAYER_QUEST_ACCEPT,
                         PLAYERHOOK_ON_SAVE, PLAYERHOOK_ON_LOOT_ITEM, PLAYERHOOK_ON_QUEST_REWARD_ITEM,
                         PLAYERHOOK_ON_GROUP_ROLL_REWARD_ITEM, PLAYERHOOK_CAN_EQUIP_ITEM, PLAYERHOOK_ON_PVP_KILL })
    {
    }

    // World thread. A bot session has no socket (headless); a game client's session has one.
    void OnPlayerLogin(Player* player) override
    {
        if (!player || !player->GetSession())
            return;

        if (player->GetSession()->IsHeadless())
        {
            SaveActionBarsForBot(player);
            QueueLeadBot(player->GetGUID());
        }
        else
        {
            RestoreActionBarsForPlayer(player);
            LeadEmptyGroup(player);
        }
    }

    void OnPlayerSave(Player* player) override
    {
        DropActionBarCopyAfterSave(player);
    }

    // Map threads: the multibox main's quest changes are queued for the world thread.
    void OnPlayerCompleteQuest(Player* player, Quest const* quest) override
    {
        if (g_Config.multiboxQuests && quest && IsMultiboxMain(player))
            QueueMultibox({ MultiboxEventType::QuestRewarded, player->GetGUID(), quest->GetQuestId(),
                            TakeQuestGiver(player->GetGUID(), quest->GetQuestId(), GiverKind::Reward) });
    }

    // Any accept of his (a giver, an item, a share); also fires for bots, which are not mains.
    void OnPlayerQuestAccept(Player* player, Quest const* quest) override
    {
        if (!g_Config.multiboxQuests || !quest || !IsMultiboxMain(player))
            return;
        ObjectGuid const giver = TakeQuestGiver(player->GetGUID(), quest->GetQuestId(), GiverKind::Accept);
        if (g_Config.multiboxAcceptFallback)
            QueueMultibox({ MultiboxEventType::QuestAccepted, player->GetGUID(), quest->GetQuestId(), giver });
    }

    void OnPlayerQuestAbandon(Player* player, uint32 questId) override
    {
        if (g_Config.multiboxQuests && IsMultiboxMain(player))
            QueueMultibox({ MultiboxEventType::QuestAbandoned, player->GetGUID(), questId, {} });
    }

    // Map threads (the world thread for a multibox turn-in): an item a multibox alt receives is queued, by GUID, for the
    // world thread, which equips it if it is an upgrade (Multibox.Gear).
    void OnPlayerLootItem(Player* player, Item* item, uint32 /*count*/, ObjectGuid /*lootguid*/) override
    {
        QueueReceivedItem(player, item);
    }

    void OnPlayerQuestRewardItem(Player* player, Item* item, uint32 /*count*/) override
    {
        QueueReceivedItem(player, item);
    }

    void OnPlayerGroupRollRewardItem(Player* player, Item* item, uint32 /*count*/, RollVote /*voteType*/,
                                     Roll* /*roll*/) override
    {
        QueueReceivedItem(player, item);
    }

    // Multibox.Gear: a multibox alt never puts on bind on equip or bind on use gear that is not yet bound. This also
    // stops playerbots' own gear check (its item usage test calls this hook through PlayerbotAI::CanEquipItem) and the
    // turn-in reward pick. Gear already worn at login is never touched (not_loading is false then), and what the player
    // equips on the bot by hand (the inventory window) is his choice.
    bool OnPlayerCanEquipItem(Player* player, uint8 /*slot*/, uint16& /*dest*/, Item* pItem, bool /*swap*/,
                              bool not_loading) override
    {
        if (!g_Config.multiboxGear || !not_loading || !pItem || IsWearableBinding(pItem))
            return true;
        return TofuBotItems::IsOrderedEquip(player) || !TofuAutonomousAlt::IsMultiboxAlt(player);
    }

    // World thread (CMSG_GROUP_INVITE is thread-unsafe). The core refuses an invite to anyone already in a group, and a party member is always in its party group, so a real player who may invite the member (who may control it, or any real player with Invite.AnyPlayer) takes it out first.
    bool OnPlayerCanGroupInvite(Player* player, std::string& membername) override
    {
        if (!g_Config.partyEnable || !player || !IsRealPlayer(player))
            return true;

        Player* invitee = ObjectAccessor::FindPlayerByName(membername, false);
        if (!invitee || !IsPlayerbot(invitee) || !g_PartyOfMember.contains(invitee->GetGUID().GetCounter()))
            return true;

        // Queued for or inside a dungeon with its party, or on a hub trip: it stays (the core then declines the invite).
        if (TofuAutonomousAlt::IsDungeonBusy(invitee->GetGUID().GetCounter()) ||
            TofuAutonomousAlt::IsHubVisitActive(invitee->GetGUID().GetCounter()))
            return true;

        Group* group = invitee->GetGroup();
        if (!group || group == player->GetGroup() || GroupedWithRealPlayer(invitee))
            return true;

        if (!TofuAutonomousAlt::CanInvite(invitee, player))
            return true;  // the bot's own invite handling declines

        invitee->RemoveFromGroup();
        return true;
    }

    // Character GUIDs are reused after a delete, so the party row and the saved action bars go with the character.
    void OnPlayerDeleteFromDB(CharacterDatabaseTransaction trans, uint32 guid) override
    {
        trans->Append("DELETE FROM tofu_autoalt_party_member WHERE guid = {}", guid);
        trans->Append("DELETE FROM tofu_autoalt_action_snapshot WHERE guid = {}", guid);
        trans->Append("DELETE FROM tofu_autoalt_return_point WHERE guid = {}", guid);
        trans->Append("DELETE FROM tofu_autoalt_gold_keep WHERE guid = {}", guid);
        g_ReturnPoints.erase(guid);
        {
            std::lock_guard lock(g_GoldKeepMutex);
            g_GoldKeeps.erase(guid);
        }
        RemovePartyMember(guid);
        g_DesiredBots.erase(guid);
        g_StopWatchElapsed.erase(guid);
        g_SoloHub.erase(guid);
        g_Gankers.erase(guid);
        g_GankHunts.erase(guid);
        TofuAutonomousAlt::SetGanker(guid, false);
        TofuAutonomousAlt::SetEnabled(guid, false);
    }

    // Runs on map threads: a ganker's kill starts the victim's cooldown for every ganker and counts for its hunt.
    void OnPlayerPVPKill(Player* killer, Player* killed) override
    {
        if (!killer || !killed || !TofuAutonomousAlt::IsGanker(killer))
            return;

        TofuAutonomousAlt::RecordGankKill(killed->GetGUID().GetCounter());
        std::lock_guard lock(g_GankEventMutex);
        ++g_PendingGankKills[killer->GetGUID().GetCounter()];
    }

    // Runs on map threads: only reads the thread-safe registry and queues the character for the world thread.
    void OnPlayerJustDied(Player* player) override
    {
        if (!player || !IsPlayerbot(player))
            return;

        // A hunting ganker's death counts for its hunt (random-bot gankers included).
        if (TofuAutonomousAlt::IsHunting(player))
        {
            std::lock_guard lock(g_GankEventMutex);
            ++g_PendingGankDeaths[player->GetGUID().GetCounter()];
        }

        if (!TofuAutonomousAlt::IsEnabled(player->GetGUID().GetCounter()))
            return;

        if (!GetChallengeState(player).hardcore)
            return;

        std::lock_guard lock(g_PendingDeathsMutex);
        g_PendingHardcoreDeaths.insert(player->GetGUID().GetCounter());
    }
};

class AutonomousAltBotsGroupScript : public GroupScript
{
public:
    AutonomousAltBotsGroupScript()
        : GroupScript("AutonomousAltBotsGroupScript", { GROUPHOOK_ON_ADD_MEMBER, GROUPHOOK_ON_DISBAND })
    {
    }

    // A bot that was already online (an autonomous alt) and joins a player's group counts as brought by him.
    void OnAddMember(Group* /*group*/, ObjectGuid guid) override
    {
        Player* member = ObjectAccessor::FindConnectedPlayer(guid);
        if (member && !HasGameClient(member))
            QueueLeadBot(guid);
    }

    // Group GUIDs are reused.
    void OnDisband(Group* group) override
    {
        ForgetBotBringer(group->GetGUID());
    }
};

class AutonomousAltBotsCommandScript : public CommandScript
{
public:
    AutonomousAltBotsCommandScript() : CommandScript("AutonomousAltBotsCommandScript") { }

    ChatCommandTable GetCommands() const override
    {
        // Parties: anyone may create one; members are added by whoever may turn the character on; the owner or a GM
        // disbands; the owner, the character's account, or a GM removes a member.
        static ChatCommandTable partyCommandTable =
        {
            { "create", HandlePartyCreate, SEC_PLAYER, Console::Yes },
            { "add", HandlePartyAdd, SEC_PLAYER, Console::Yes },
            { "remove", HandlePartyRemove, SEC_PLAYER, Console::Yes },
            { "disband", HandlePartyDisband, SEC_PLAYER, Console::Yes },
            { "list", HandlePartyList, SEC_PLAYER, Console::Yes },
            { "join", HandlePartyJoin, SEC_PLAYER, Console::No },
        };

        // Player level: ResolveCharacter limits players to their own account. Reload is GM only.
        static ChatCommandTable autonomousAltCommandTable =
        {
            { "start", HandleEnable, SEC_PLAYER, Console::Yes },
            { "stop", HandleDisable, SEC_PLAYER, Console::Yes },
            { "enable", HandleEnable, SEC_PLAYER, Console::Yes },
            { "disable", HandleDisable, SEC_PLAYER, Console::Yes },
            { "status", HandleStatus, SEC_PLAYER, Console::Yes },
            { "list", HandleList, SEC_PLAYER, Console::Yes },
            { "goldkeep", HandleGoldKeep, SEC_PLAYER, Console::Yes },
            { "role", HandleRole, SEC_PLAYER, Console::Yes },
            { "gankers", HandleGankers, SEC_GAMEMASTER, Console::Yes },
            { "bot", HandleBot, SEC_GAMEMASTER, Console::No },
            { "reload", HandleReload, SEC_GAMEMASTER, Console::Yes },
            { "party", partyCommandTable },
        };
        static ChatCommandTable commandTable =
        {
            { "autoalt", autonomousAltCommandTable },
            { "autonomousalt", autonomousAltCommandTable },
        };
        return commandTable;
    }

    static bool HandleEnable(ChatHandler* handler, std::string name)
    {
        if (!PlayerSettingsEnabled())
        {
            handler->SendSysMessage(
                "Autonomous altbots require EnablePlayerSettings = 1 in worldserver.conf, followed by a server restart.");
            return false;
        }

        ObjectGuid guid;
        if (!ResolveCharacter(handler, name, guid))
            return false;

        uint32 accountId = sCharacterCache->GetCharacterAccountIdByGuid(guid);
        if (sPlayerbotAIConfig.IsInRandomAccountList(accountId) || sRandomPlayerbotMgr.IsAddclassBot(guid.GetCounter()))
        {
            handler->PSendSysMessage("{} belongs to a managed random-bot account and cannot be enrolled as an alt.", name);
            return false;
        }

        Player* connected = FindConnectedCharacter(guid);
        if (connected && !IsPlayerbot(connected))
        {
            handler->PSendSysMessage("{} is logged in as a player. Log that character out before turning it on.", name);
            return false;
        }

        ChallengeState const state = connected ? GetChallengeState(connected) : GetOfflineChallengeState(guid);
        if (char const* reason = ChallengeBlockReason(state))
        {
            handler->PSendSysMessage("{} {} and cannot play on its own.", name, reason);
            return false;
        }

        SetDesired(guid, true);
        handler->PSendSysMessage(
            "{} is on. It plays on its own whenever at least one player is in the world, and logs out about a minute "
            "after the last player leaves.",
            name);
        return true;
    }

    static bool HandleDisable(ChatHandler* handler, std::string name)
    {
        ObjectGuid guid;
        if (!ResolveCharacter(handler, name, guid))
            return false;

        // Only an enrolled character: never log out a random bot or anyone else's bot with this.
        if (!g_DesiredBots.contains(guid.GetCounter()))
        {
            handler->PSendSysMessage("{} is not an autonomous alt; nothing to stop.", name);
            return false;
        }

        SetDesired(guid, false);
        handler->PSendSysMessage("{} is off and logs out now if it was playing on its own.", name);
        return true;
    }

    // .autoalt goldkeep <character> <gold|off>: the gold a multibox bot keeps when its owner opens the guild bank
    // (Multibox.GuildBankGold). Any character on the caller's account (GMs and the console: any); TofuSetup sends every
    // character's Jamba setting at login through the addon command channel.
    static bool HandleGoldKeep(ChatHandler* handler, std::string name, std::string value)
    {
        ObjectGuid guid;
        if (!ResolveCharacter(handler, name, guid))
            return false;

        GoldKeep keep;
        std::string lowered = value;
        std::transform(lowered.begin(), lowered.end(), lowered.begin(), [](unsigned char c) { return std::tolower(c); });
        if (lowered != "off")
        {
            char* end = nullptr;
            double const gold = std::strtod(value.c_str(), &end);
            if (value.empty() || !end || *end != '\0' || !std::isfinite(gold) || gold < 0.0 ||
                gold * static_cast<double>(GOLD) > static_cast<double>(MAX_MONEY_AMOUNT))
            {
                handler->PSendSysMessage("'{}' is not an amount of gold. Use a number of gold, or off.", value);
                return false;
            }
            keep.enabled = true;
            keep.copper = static_cast<uint32>(std::llround(gold * static_cast<double>(GOLD)));
        }

        bool const changed = SetGoldKeep(guid.GetCounter(), keep);
        std::string charName;
        sCharacterCache->GetCharacterNameByGuid(guid, charName);
        if (!keep.enabled)
            handler->PSendSysMessage("{}: gold is not adjusted at the guild bank{}.", charName, changed ? "" : " (unchanged)");
        else
            handler->PSendSysMessage("{} keeps {} when you open the guild bank{}.", charName, FormatGold(keep.copper),
                                     changed ? "" : " (unchanged)");
        return true;
    }

    // .autoalt role <character> <normal|gank>: a ganker hunts PvP-flagged enemy players while it plays on its own
    // (Gank.*). Same rights as .autoalt start; never a Hardcore character or a party member.
    static bool HandleRole(ChatHandler* handler, std::string name, std::string role)
    {
        if (!PlayerSettingsEnabled())
        {
            handler->SendSysMessage("Autonomous alt roles require EnablePlayerSettings = 1 in worldserver.conf.");
            return false;
        }

        ObjectGuid guid;
        if (!ResolveCharacter(handler, name, guid))
            return false;

        std::transform(role.begin(), role.end(), role.begin(), [](unsigned char c) { return std::tolower(c); });
        if (role != "normal" && role != "gank")
        {
            handler->PSendSysMessage("'{}' is not a role. Use normal or gank.", role);
            return false;
        }

        ObjectGuid::LowType const lowGuid = guid.GetCounter();
        std::string charName;
        sCharacterCache->GetCharacterNameByGuid(guid, charName);
        Player* connected = FindConnectedCharacter(guid);
        bool const gank = role == "gank";

        if (gank)
        {
            if (!g_DesiredBots.contains(lowGuid))
            {
                handler->PSendSysMessage("{} is not an autonomous alt. Turn it on first with .autoalt start {}.",
                                         charName, charName);
                return false;
            }

            ChallengeState const state = connected ? GetChallengeState(connected) : GetOfflineChallengeState(guid);
            if (state.hardcore)
            {
                handler->PSendSysMessage("{} is on the Hardcore challenge and cannot be a ganker.", charName);
                return false;
            }

            if (Party const* party = FindPartyOf(lowGuid))
            {
                handler->PSendSysMessage("{} is in party {}. Remove it from the party first.", charName, party->name);
                return false;
            }
        }

        PlayerSettingsStore::UpdateSetting(lowGuid, SETTING_SOURCE, SETTING_ROLE, gank ? ROLE_GANK : 0);
        if (connected)
            connected->UpdatePlayerSetting(SETTING_SOURCE, SETTING_ROLE, gank ? ROLE_GANK : 0);

        TofuAutonomousAlt::SetGanker(lowGuid, gank);
        if (gank)
            g_Gankers.insert(lowGuid);
        else
        {
            g_Gankers.erase(lowGuid);
            g_GankHunts.erase(lowGuid);
        }

        if (!gank)
            handler->PSendSysMessage("{} plays normally again.", charName);
        else if (g_Config.gankEnable)
            handler->PSendSysMessage("{} is a ganker. It hunts PvP-flagged enemy players while it plays on its own.",
                                     charName);
        else
            handler->PSendSysMessage(
                "{} is a ganker, but gankers are off (AutonomousAltBots.Gank.Enable = 0); it plays normally until then.",
                charName);
        return true;
    }

    static bool HandleStatus(ChatHandler* handler, std::string name)
    {
        ObjectGuid guid;
        if (!ResolveCharacter(handler, name, guid))
            return false;

        SendStatus(handler, guid);
        return true;
    }

    static bool HandleList(ChatHandler* handler)
    {
        bool const all = IsConsoleOrGM(handler);
        uint32 const accountId = handler->GetSession() ? handler->GetSession()->GetAccountId() : 0;

        std::vector<ObjectGuid> shown;
        for (ObjectGuid::LowType lowGuid : g_DesiredBots)
        {
            ObjectGuid guid = ObjectGuid::Create<HighGuid::Player>(lowGuid);
            if (all || sCharacterCache->GetCharacterAccountIdByGuid(guid) == accountId)
                shown.push_back(guid);
        }

        if (shown.empty())
        {
            handler->SendSysMessage(all ? "No autonomous alts are on." : "None of your characters are on.");
            return true;
        }

        handler->PSendSysMessage("Autonomous alts ({}):", shown.size());
        for (ObjectGuid const& guid : shown)
            SendStatus(handler, guid);
        return true;
    }

    static bool PartiesEnabled(ChatHandler* handler)
    {
        if (g_Config.partyEnable)
            return true;
        handler->SendSysMessage("Autonomous alt parties are off (AutonomousAltBots.Party.Enable = 0).");
        return false;
    }

    static bool ValidPartyName(std::string const& name)
    {
        if (name.empty() || name.size() > PARTY_NAME_MAX_LENGTH)
            return false;
        return std::all_of(name.begin(), name.end(),
                           [](char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '-' || c == '_'; });
    }

    static Party* GetParty(ChatHandler* handler, std::string const& name)
    {
        Party* party = FindPartyByName(name);
        if (!party)
            handler->PSendSysMessage("There is no party named {}.", name);
        return party;
    }

    static bool IsPartyOwner(ChatHandler* handler, Party const& party)
    {
        return IsConsoleOrGM(handler) || handler->GetSession()->GetAccountId() == party.ownerAccount;
    }

    static ChallengeState StateOf(ObjectGuid guid)
    {
        if (Player* connected = FindConnectedCharacter(guid))
            return GetChallengeState(connected);
        return GetOfflineChallengeState(guid);
    }

    // A party in the Dungeon Finder, a dungeon, or at the hub keeps its members until it is back.
    static bool PartyAway(ChatHandler* handler, Party const& party)
    {
        auto const run = g_PartyRuns.find(party.id);
        if (run == g_PartyRuns.end() || run->second.phase == PartyPhase::Open)
            return false;

        handler->PSendSysMessage("Party {} is busy ({}); try again when it is back.", party.name, run->second.status);
        return true;
    }

    static bool HandlePartyCreate(ChatHandler* handler, std::string name)
    {
        if (!PartiesEnabled(handler))
            return false;

        if (!ValidPartyName(name))
        {
            handler->PSendSysMessage("A party name is 1 to {} letters, digits, '-' or '_'.", PARTY_NAME_MAX_LENGTH);
            return false;
        }

        if (FindPartyByName(name))
        {
            handler->PSendSysMessage("A party named {} already exists.", name);
            return false;
        }

        uint32 const id = g_Parties.empty() ? 1 : g_Parties.rbegin()->first + 1;
        uint32 const account = handler->GetSession() ? handler->GetSession()->GetAccountId() : 0;
        Party party;
        party.id = id;
        party.name = name;
        party.ownerAccount = account;
        g_Parties[id] = party;

        CharacterDatabase.Execute("INSERT INTO tofu_autoalt_party (id, name, owner_account) VALUES ({}, '{}', {})", id,
                                  name, account);
        PushPartiesToRegistry();
        handler->PSendSysMessage("Party {} created. Add members with .autoalt party add {} <name>.", name, name);
        return true;
    }

    static bool HandlePartyAdd(ChatHandler* handler, std::string partyName, std::string name)
    {
        if (!PartiesEnabled(handler))
            return false;

        Party* party = GetParty(handler, partyName);
        if (!party)
            return false;

        ObjectGuid guid;
        if (!ResolveCharacter(handler, name, guid))
            return false;

        ObjectGuid::LowType const lowGuid = guid.GetCounter();
        if (!g_DesiredBots.contains(lowGuid))
        {
            handler->PSendSysMessage("{} is not an autonomous alt. Turn it on first with .autoalt start {}.", name,
                                     name);
            return false;
        }

        if (Party const* current = FindPartyOf(lowGuid))
        {
            handler->PSendSysMessage("{} is already in party {}.", name, current->name);
            return false;
        }

        if (g_Gankers.contains(lowGuid))
        {
            handler->PSendSysMessage("{} is a ganker and cannot join a party. Use .autoalt role {} normal first.", name,
                                     name);
            return false;
        }

        if (party->members.size() >= PARTY_MAX_MEMBERS)
        {
            handler->PSendSysMessage("Party {} is full ({} members).", party->name, PARTY_MAX_MEMBERS);
            return false;
        }

        // The challenge grouping rule: all members on a hard mode, or none.
        if (!party->members.empty())
        {
            bool const restricted = StateOf(guid).restricting;
            ObjectGuid const firstMember = ObjectGuid::Create<HighGuid::Player>(party->members.front());
            bool const partyRestricted = StateOf(firstMember).restricting;
            if (restricted != partyRestricted)
            {
                handler->PSendSysMessage(
                    "{} cannot join {}: a party is all challenge characters (any hard mode but Progression) or none.",
                    name, party->name);
                return false;
            }
        }

        party->members.push_back(lowGuid);
        g_PartyOfMember[lowGuid] = party->id;
        CharacterDatabase.Execute("REPLACE INTO tofu_autoalt_party_member (guid, party_id) VALUES ({}, {})", lowGuid,
                                  party->id);
        PushPartiesToRegistry();
        handler->PSendSysMessage("{} joined party {} ({} of {}).", name, party->name, party->members.size(),
                                 PARTY_MAX_MEMBERS);
        return true;
    }

    static bool HandlePartyRemove(ChatHandler* handler, std::string name)
    {
        if (!normalizePlayerName(name))
        {
            handler->PSendSysMessage("Invalid character name '{}'.", name);
            return false;
        }

        ObjectGuid const guid = sCharacterCache->GetCharacterGuidByName(name);
        Party* party = guid ? FindPartyOf(guid.GetCounter()) : nullptr;
        if (!party)
        {
            handler->PSendSysMessage("{} is not in a party.", name);
            return false;
        }

        bool const ownCharacter = handler->GetSession() &&
                                  sCharacterCache->GetCharacterAccountIdByGuid(guid) ==
                                      handler->GetSession()->GetAccountId();
        if (!ownCharacter && !IsPartyOwner(handler, *party))
        {
            handler->PSendSysMessage("Only the party's owner, {}'s account, or a GM can remove it.", name);
            return false;
        }

        if (PartyAway(handler, *party))
            return false;

        std::string const partyName = party->name;
        RemovePartyMember(guid.GetCounter());
        CharacterDatabase.Execute("DELETE FROM tofu_autoalt_party_member WHERE guid = {}", guid.GetCounter());
        handler->PSendSysMessage("{} left party {}.", name, partyName);
        return true;
    }

    static bool HandlePartyDisband(ChatHandler* handler, std::string partyName)
    {
        Party* party = GetParty(handler, partyName);
        if (!party)
            return false;

        if (!IsPartyOwner(handler, *party))
        {
            handler->SendSysMessage("Only the party's owner or a GM can disband it.");
            return false;
        }

        if (PartyAway(handler, *party))
            return false;

        uint32 const id = party->id;
        std::string const name = party->name;
        for (ObjectGuid::LowType guid : party->members)
            g_PartyOfMember.erase(guid);
        g_Parties.erase(id);
        g_PartyRuns.erase(id);

        CharacterDatabase.Execute("DELETE FROM tofu_autoalt_party_member WHERE party_id = {}", id);
        CharacterDatabase.Execute("DELETE FROM tofu_autoalt_party_dungeon WHERE party_id = {}", id);
        CharacterDatabase.Execute("DELETE FROM tofu_autoalt_party WHERE id = {}", id);
        PushPartiesToRegistry();
        handler->PSendSysMessage("Party {} disbanded.", name);
        return true;
    }

    static bool HandlePartyList(ChatHandler* handler, Optional<std::string> partyName)
    {
        if (partyName)
        {
            Party* party = GetParty(handler, *partyName);
            if (!party)
                return false;

            auto const run = g_PartyRuns.find(party->id);
            handler->PSendSysMessage("Party {} ({} of {}): {}; {} dungeon(s) cleared.", party->name,
                                     party->members.size(), PARTY_MAX_MEMBERS,
                                     run != g_PartyRuns.end() ? run->second.status : "questing",
                                     party->clearedDungeons.size());
            for (ObjectGuid::LowType guid : party->members)
                SendStatus(handler, ObjectGuid::Create<HighGuid::Player>(guid));
            return true;
        }

        if (g_Parties.empty())
        {
            handler->SendSysMessage("There are no autonomous alt parties.");
            return true;
        }

        for (auto const& [id, party] : g_Parties)
        {
            std::string names;
            for (ObjectGuid::LowType guid : party.members)
            {
                std::string memberName;
                sCharacterCache->GetCharacterNameByGuid(ObjectGuid::Create<HighGuid::Player>(guid), memberName);
                names += (names.empty() ? "" : ", ") + memberName;
            }
            handler->PSendSysMessage("{}: {}", party.name, names.empty() ? "(no members)" : names);
        }
        return true;
    }

    static bool HandlePartyJoin(ChatHandler* handler, std::string partyName)
    {
        if (!PartiesEnabled(handler))
            return false;

        Player* player = handler->GetSession() ? handler->GetSession()->GetPlayer() : nullptr;
        if (!player)
            return false;

        if (player->GetGroup())
        {
            handler->SendSysMessage("Leave your group first.");
            return false;
        }

        Party* party = GetParty(handler, partyName);
        if (!party)
            return false;

        if (PartyAway(handler, *party))
            return false;

        std::vector<Player*> members;
        for (ObjectGuid::LowType guid : party->members)
        {
            Player* member = FindConnectedCharacter(ObjectGuid::Create<HighGuid::Player>(guid));
            if (member && member->IsInWorld() && IsPlayerbot(member) && !GroupedWithRealPlayer(member))
                members.push_back(member);
        }

        if (members.empty())
        {
            handler->PSendSysMessage("No member of {} is playing right now.", party->name);
            return false;
        }

        for (Player* member : members)
        {
            if (!TofuAutonomousAlt::CanControl(member, player))
            {
                handler->PSendSysMessage("You may not lead {}.", member->GetName());
                return false;
            }
        }

        if (GetChallengeState(player).restricting != GetChallengeState(members.front()).restricting)
        {
            handler->SendSysMessage("Your character and this party are on opposite sides of the challenge rule.");
            return false;
        }

        Group* group = nullptr;
        for (Player* member : members)
            if (member->GetGroup() && GroupHoldsOnlyParty(member->GetGroup(), party->id))
            {
                group = member->GetGroup();
                break;
            }

        if (!group)
        {
            Player* first = members.front();
            if (first->GetGroup())
                first->RemoveFromGroup();
            group = new Group();
            if (!group->Create(first))
            {
                delete group;
                return false;
            }
            sGroupMgr->AddGroup(group);
        }

        for (Player* member : members)
        {
            if (member->GetGroup() == group)
                continue;
            if (member->GetGroup())
                member->RemoveFromGroup();
            if (!group->IsFull())
                group->AddMember(member);
        }

        // Every member plays: the full party becomes a raid group so the player fits (ProcessParties disbands it once
        // no real player is left in it).
        if (group->IsFull() && !group->isRaidGroup())
            group->ConvertToRaid();

        if (group->IsFull() || !group->AddMember(player))
        {
            handler->PSendSysMessage("Party {} has no room for you.", party->name);
            return false;
        }

        group->ChangeLeader(player->GetGUID());
        handler->PSendSysMessage("You lead {} now. Leave the group to let it play on its own again.", party->name);
        return true;
    }

    // .autoalt bot: the role, temperament, and mode of the targeted random bot.
    static bool HandleBot(ChatHandler* handler)
    {
        Player* bot = handler->getSelectedPlayer();
        if (!bot || !sRandomPlayerbotMgr.IsRandomBot(bot))
        {
            handler->SendSysMessage("Target a random bot first.");
            return true;
        }

        using TofuPopulation::Role;
        std::pair<Role, char const*> const roles[] = {{Role::NORMAL, "normal"},         {Role::GANKER, "ganker"},
                                                      {Role::ASSASSIN, "assassin"},     {Role::ROLEPLAYER, "roleplayer"},
                                                      {Role::ELITE, "elite"},           {Role::ADVENTURER, "adventurer"}};
        ObjectGuid::LowType const guid = bot->GetGUID().GetCounter();
        std::string role = "none (no place in the fixed population)";
        for (auto const& [value, name] : roles)
            if (TofuPopulation::HasRole(guid, value))
                role = name;

        std::string const temperament = TofuTemperament::Describe(guid);
        std::string const mode = TofuModes::Describe(guid);
        handler->PSendSysMessage("{} (level {}): role {}.", bot->GetName(), bot->GetLevel(), role);
        handler->PSendSysMessage("  Temperament: {}. PvP {}.", temperament.empty() ? "none" : temperament,
                                 bot->IsPvP() ? "on" : "off");
        handler->PSendSysMessage("  Mode: {}{}.", mode.empty() ? "none" : mode,
                                 TofuAutonomousAlt::IsHunting(bot) ? ", on a hunt" : "");
        return true;
    }

    // .autoalt gankers: the two ganker guilds, their members by faction, and how many are online and hunting.
    static bool HandleGankers(ChatHandler* handler)
    {
        if (!g_Config.gankEnable)
            handler->SendSysMessage("Gankers are off (AutonomousAltBots.Gank.Enable = 0).");

        std::vector<std::pair<std::string, uint32>> const guilds = {
            {g_Config.gankMapGuild, g_MapGankerGuildId}, {g_Config.gankAssassinGuild, g_AssassinGuildId}};
        for (auto const& [name, guildId] : guilds)
        {
            Guild* guild = guildId ? sGuildMgr->GetGuildById(guildId) : nullptr;
            if (!guild)
            {
                handler->PSendSysMessage("{}: no such guild yet (it is created at the next start).", name);
                continue;
            }

            uint32 alliance = 0;
            uint32 horde = 0;
            uint32 online = 0;
            uint32 hunting = 0;
            for (auto const& [lowGuid, member] : guild->GetUnorderedMembers())
            {
                CharacterCacheEntry const* entry = sCharacterCache->GetCharacterCacheByGuid(member.GetGUID());
                if (entry && Player::TeamIdForRace(entry->Race) == TEAM_ALLIANCE)
                    ++alliance;
                else if (entry)
                    ++horde;

                Player* player = ObjectAccessor::FindConnectedPlayer(member.GetGUID());
                if (!player)
                    continue;
                ++online;
                if (TofuAutonomousAlt::IsHunting(player))
                    ++hunting;
            }

            handler->PSendSysMessage("{} (ID {}): {} member(s), {} Alliance and {} Horde; {} online, {} hunting.", name,
                                     guildId, guild->GetMemberCount(), alliance, horde, online, hunting);
        }
        return true;
    }

    static bool HandleReload(ChatHandler* handler)
    {
        ReloadDesiredBots();
        LoadParties();
        handler->PSendSysMessage("Reloaded {} autonomous alt selection(s) and {} part(ies).", g_DesiredBots.size(),
                                 g_Parties.size());
        return true;
    }
};
} // namespace

void Addmod_autonomous_altbotsScripts()
{
    new AutonomousAltBotsWorldScript();
    new AutonomousAltBotsServerScript();
    new AutonomousAltBotsPlayerScript();
    new AutonomousAltBotsGroupScript();
    new AutonomousAltBotsCommandScript();
}
