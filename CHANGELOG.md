# Changelog

All notable changes to this project are documented here. The format follows Keep a Changelog and the project uses
Semantic Versioning.

## [1.0.1-tofu.50] - 2026-12-24 (Tofu Worldview fork, branch tofu)

### Added

- `Multibox.GuildBankQuestStarters` (default 0): the guild bank deposit also takes unbound quest items that start a quest, such as Sealed Vial of Poison, finished Darkmoon decks, and Battered Hilt, unless a quest the bot holds uses the item.

## [1.0.1-tofu.49] - 2026-12-24 (Tofu Worldview fork, branch tofu)

### Changed

- A challenge counts while its mod-challenge-modes setting is on, at any level, so an alt that keeps its challenges past level 80 keeps its Hardcore safety, Self Crafted behavior, and challenge parties.

### Removed

- `Challenge.DisableLevel`.

## [1.0.1-tofu.48] - 2026-12-24 (Tofu Worldview fork, branch tofu)

### Changed

- An assassin teleports to the flight master nearest its victim that its own faction can use, instead of a graveyard, and rides from there. It starts from a flight master again when the victim is on another map or more than 3,000 yards away, or when it gets stuck.
- A map ganker hunts only in the zone it is in, claims its victim (one map ganker per victim), rides to it, and never teleports.
- A random ganker keeps its victim while that one is on a flight, in a city, dead, or not flagged. The hunt ends when the ganker has had enough of it, when its hunting time is over, or when nobody is left to hunt.

### Removed

- `Gank.MapHuntRange`.

## [1.0.1-tofu.47] - 2026-12-24 (Tofu Worldview fork, branch tofu)

### Added

- `.autoalt bot` (GM): role, temperament, and mode of the targeted random bot.
- `Gank.Assassin.TargetAltbots` and `Gank.Assassin.TargetRandomBots`: whether assassins hunt bots.

### Changed

- With the fork's `Playerbots.TofuModes.Enable = 1`, random gankers hunt only in their Hunting mode, and map gankers travel to a victim on their own map.
- With the fork's `Playerbots.TofuTemperament.Enable = 1`, a random ganker's disposition decides whom it attacks, and it keeps the stock pvp strategy on a hunt.

### Fixed

- An assassin claims its victim before it travels, so several no longer come for the same one, and it looks for that victim within `Gank.MapHuntRange`. It skips a victim whose nearest graveyard is farther away than that.

## [1.0.1-tofu.46] - 2026-12-23 (Tofu Worldview fork, branch tofu)

### Added

- The multibox vendor step, guild bank deposit, class trainer step, and gear on receipt (quest rewards included) skip a bot whose player turned that automatic behavior off for it (`TofuAutonomousAlt::IsAutoBehaviorOn`, set by mod-tofubots-adjustments).
- A repair and restock service for one bot at a vendor (`TofuAutonomousAlt::SetRestockService`), with the rules of the multibox vendor step.

## [1.0.1-tofu.45] - 2026-12-23 (Tofu Worldview fork, branch tofu)

### Changed

- The multibox guild bank deposit takes every unbound food, drink, elixir, flask, scroll, and other consumable. Bots keep `Multibox.ConsumableKeep` of each healing potion, mana potion (classes with mana), and bandage they can use.
- The multibox vendor sale no longer sells unbound consumables; they wait for the guild bank. Bound ones beyond `Multibox.ConsumableKeep` per item are still sold.

## [1.0.1-tofu.44] - 2026-12-22 (Tofu Worldview fork, branch tofu)

### Changed

- With the fork's fixed random-bot population on (`Playerbots.TofuPopulation.Enable = 1`), the ganker recruitment does not run: playerbots decides which bots are gankers and assassins and moves them into the two guilds. The module still creates a missing ganker guild. `Gank.RandomBotPct` and `Gank.AssassinPct` are then unused.

## [1.0.1-tofu.43] - 2026-12-22 (Tofu Worldview fork, branch tofu)

### Fixed

- An alt that takes an escort or another group event quest a few seconds after the main (the multibox accept fallback) no longer runs the quest giver's accept script, which could start the event over. It gets the quest as a share would give it.

## [1.0.1-tofu.42] - 2026-12-21 (Tofu Worldview fork, branch tofu)

### Changed

- A multibox turn-in also takes a copy on the alt's quest shelf (mod-tofu-quest-shelf keeps a shelved quest's status and clears only its log slot), and the items cleared after a turn-in stay when a shelved quest uses them.

## [1.0.1-tofu.41] - 2026-12-21 (Tofu Worldview fork, branch tofu)

### Changed

- Multibox training is for class trainers only: when the main opens a profession trainer, his bots learn nothing and ask for no gold, Self Crafted ones included. Professions and riding are trained on command (mod-tofubots-adjustments `train <profession>` and `train riding`).
- A Self Crafted alt that logs in grouped with its player does not learn professions on its own; the playerbots fork applies the same rule at level-up and while it crafts, and keeps his bots from training or listing prices when he only talks to a trainer.

## [1.0.1-tofu.40] - 2026-12-21 (Tofu Worldview fork, branch tofu)

### Changed

- Bot reports follow the report standard of the playerbots fork (`src/Bot/TofuBotReport.h`): a multibox turn-in leaves its result for the main's turn-in summary (mod-tofubots-adjustments' quest tally) through `TofuBotReport::Add`: `Not enough gold` (amount), `Bags full`, `Already turned in today` (this week, month, season, or for good), `Daily quest limit reached`, `No bag room for the quest items`, or `Could not turn it in`; equipped rewards go to its `Equipped upgrades` line (`TofuBotReport::AddNote`). The alt's own line is still told and, while the tally's round is open, written to Server.log instead of chat.
- Errand lines with a varying part go through `TofuBotReport::Say`, so several alts with the same result share one line: `Need more gold to train spells` or `professions` (amount), `Bags full, could not restock` (item), the guild bank gold and item lines (amounts).

### Fixed

- A multibox turn-in whose fixed reward item was no upgrade stopped at it: the rest of the turn-in (its line, the upgrade check of any later fixed reward, and the quest versions log line) was skipped. It now skips only that item.

## [1.0.1-tofu.39] - 2026-12-21 (Tofu Worldview fork, branch tofu)

### Changed

- Multibox restock says "My bags are full, so I could not restock <item>." when an item stops for lack of bag room (before, it stopped silently), and writes Playerbots.log lines (category `playerbots`) for every restock purchase, a stop for full bags, and a stop for gold.
- The quest item lines of tofu.35 always go to Playerbots.log (category `playerbots`, before `module` with VerboseLogging only): items given for a turn-in (with what the bot already held), leftovers cleared after a turn-in, and an accept from the bot's own starter item (used up or kept).

## [1.0.1-tofu.38] - 2026-12-21 (Tofu Worldview fork, branch tofu)

### Added

- Group lead (`AutonomousAltBots.Multibox.TakeLead`, off by default, needs `Multibox.Enable`): the player who logs in while no other member of his party or raid plays on a game client gets lead, and the first player to bring altbots into a group gets lead once, also from another player. After that lead moves only by hand. Battleground, Wintergrasp, and Dungeon Finder groups are left alone. The playerbots fork's `ResetAiAction` change of the same day keeps a leader change from resetting the bots' strategies.

## [1.0.1-tofu.37] - 2026-12-21 (Tofu Worldview fork, branch tofu)

### Fixed

- Guild bank items no longer stay invisible until a `/reload`: every tab request (`CMSG_GUILD_BANK_QUERY_TAB`) that does not ask for the full contents is now answered with the whole tab, for every player and whatever the multibox settings. The 3.3.5a client asks for a tab's full contents only until its first update for that tab, and a one-slot update counts (an alt's deposit as the bank opens, a guild member moving an item), after which the core answered with no items at all. The bank range check stays as in the core handler, and the core still checks the tab and the view right.

## [1.0.1-tofu.36] - 2026-12-20 (Tofu Worldview fork, branch tofu)

### Fixed

- Gankers never saw bots: `ProcessGankers` built its list of characters in the world from `sWorldSessionMgr->GetAllSessions()`, which holds only game clients (playerbots never registers its bot sessions there). No random-bot map ganker or assassin was ever found, so none ever hunted, and no bot was ever a victim for any ganker (alts included). The list now comes from `ObjectAccessor::GetPlayers()` under `HashMapHolder<Player>::GetLock()`, as the core's /who list reads it. `AnyRealPlayerInWorld` still reads the session list.
- Ganker recruitment no longer stops without a log line: `ganker recruitment starts (<n> random bot(s) in the set, count <c>)`, `ganker recruitment skipped: the random-bot count reads 0|Gank.RandomBotPct is 0`, and, once a minute after 5 minutes with no random-bot set, `ganker recruitment waits: the random-bot set is empty`.

## [1.0.1-tofu.35] - 2026-12-20 (Tofu Worldview fork, branch tofu)

### Fixed

- Multibox turn-ins clear the items the quest left behind (needs nothing new from the fork): the item the quest gave at accept (the Empty Picnic Basket of Mustard Dogs!, which the main uses up and the alt never does), quest items the quest drops, and the items that start a non-repeatable quest. Quest items (Quest class or quest-bound) go entirely; any other item the quest gave at accept goes by the count it gave. Items another quest in the alt's log uses are kept. The items a quest asks to bring are still taken by the core's own turn-in, the alt's own first and only the count asked for, so a surplus stays in its bags.
- Multibox accepts take a quest from the alt's own starter item when it holds one (needs playerbots fork `TofuAutonomousAlt::FindQuestStarterItem`), so the core destroys that item as it did the main's, unless the quest needs it to be turned in.
- Multibox restock (reagents and ammo) and the starter item given with an item-started quest fill existing stacks in any bag first, quivers and ammo pouches included (needs playerbots fork `TofuAutonomousAlt::StoreStacked`). Before, `StoreNewItemInBestSlots` put every purchase in the backpack only, as new stacks, and bought nothing once the backpack was full.

## [1.0.1-tofu.34] - 2026-12-18 (Tofu Worldview fork, branch tofu)

### Fixed

- The multibox sale and guild bank deposit skip items another module holds for the bot (needs playerbots fork `TofuAutonomousAlt::IsHeldItem`): a fishing bot of mod-tofubots-adjustments no longer sells the weapons it put away for its fishing pole, on its own bags-full trip or when the player opens a vendor or guild bank.

## [1.0.1-tofu.33] - 2026-12-17 (Tofu Worldview fork, branch tofu)

### Added

- Random-bot gankers (needs playerbots fork `GankTier`, `IsGankGuild`, `ClaimGankTarget`, and the `RandomPlayerbotMgr` Tofu bot-set calls): with `Gank.Enable = 1`, once per start (after the random-bot set has loaded, or 5 minutes) the module keeps `Gank.RandomBotPct` (25) percent of the random-bot count, split by the playerbots faction ratio, in two cross-faction guilds, `Gank.AssassinPct` (25) percent of them assassins. A missing guild is created with an online ordinary random bot as leader. New gankers come first from random-bot characters never played (level 1, no played time), each swapped into the logged-in set for an ordinary bot of its faction (logged out, never deleted), then from ordinary bots of the set (out of their old guild, never one they lead). Members outside the set are swapped in too. Log lines `mod-autonomous-altbots: <faction> gankers: ...` and `ganker recruitment: ...`.
- Map gankers (`Gank.MapGankerGuild`, default "Clanker Gankers") play as random bots and hunt when a victim is within `Gank.MapHuntRange` (1000) yards on their map, with no travel; the hunt ends after `Gank.IdleMinutes` with no victim or `Gank.MaxDeaths`. Assassins (`Gank.AssassinGuild`, default "The Dark Brotherhood") hunt as alt gankers do (teleport to the graveyard nearest a victim on the map with the most, real players first, `Gank.ZoneMinutes`), skip victims `Gank.Assassin.MaxPerVictim` (1) other assassins already have, and attack a Hardcore character only within `Gank.Assassin.Hardcore.LevelWindow` (1) levels. While hunting, a random ganker's randomize and teleport for level wait, and it gets the hunt strategies; after the hunt it gets its random-bot strategies back (`ResetStrategies`). Hunts end when the bot is grouped, in a battleground or its queue, or leaves the guild.
- `.autoalt gankers` (GM, console): both guilds with their members by faction, online, and hunting.

### Changed

- A hunting random ganker's death counts for its hunt (`OnPlayerJustDied` no longer stops at characters that are not autonomous alts). Hunt log lines name the tier: `map ganker`, `assassin`, or `ganker` (alts).

## [1.0.1-tofu.32] - 2026-12-17 (Tofu Worldview fork, branch tofu)

### Added

- Quest versions for multibox (`Multibox.Counterparts`, off by default; `Multibox.QuestVersions`, needs playerbots fork `TofuQuestVersions`): some quests exist as class or faction copies (Once More Unto The Breach, Hero for death knights and the rest; the Argent Tournament champion dailies for Alliance and Horde, each for death knights and the rest). A multibox bot that cannot take the main's copy for its class or race now gets its own copy of the same set when he accepts (accept fallback), turns that copy in when he is rewarded, and abandons it when he abandons his, from any distance, as if that copy's own quest giver stood next to it: his giver when it also offers or takes the copy, else the copy's giver anywhere on the bot's map (its scripts run), else none (the bot casts the reward spell itself). The bot says which copy it took ("Accepted <quest> (the death knight version of your <quest>, from <giver>).", "Turned in <quest>, took ... (my death knight version of your <quest>, at <giver>)."), and Server.log gets one line per accept, turn-in, and abandon of a copy. The sets are pushed to the playerbots fork at startup and on `.reload config` (`ApplyQuestVersions`, log `mod-autonomous-altbots: quest versions enabled (<n> set(s) of class and faction copies)`), where mod-tofubots-adjustments' qnpc, qsync, and quest tally read them too.

### Changed

- The per-bot turn-in, accept, and abandon steps are functions of their own (`RewardAltQuest`, `AcceptAltQuest`, `AbandonAltQuest`); what a bot does with the main's own copy is unchanged.

## [1.0.1-tofu.31] - 2026-12-17 (Tofu Worldview fork, branch tofu)

### Added

- Bot services for other modules (needs playerbots fork `TofuAutonomousAlt::SetBotServices`): at startup the module registers its multibox sale (`SellJunkFor`: grays, soulbound or white gear the bot cannot use or would not wear, usable consumables above `Multibox.ConsumableKeep`) and its guild bank deposit (`GuildBankDepositFor`: the multibox keep rules and `Multibox.GuildBankTabs`, then the gold step with `Multibox.GuildBankGold`) for one bot at a vendor or guild bank it can interact with. mod-tofubots-adjustments' fishing uses them after a bot stops fishing. The bot deposits into its own guild's bank ("I am not in a guild, so I cannot use the guild bank." without one).

### Changed

- `MultiboxVendor` and `MultiboxGuildBank` call the same per-bot steps; what a bot sells, keeps, and deposits when the main opens a vendor or guild bank is unchanged.

## [1.0.1-tofu.30] - 2026-12-16 (Tofu Worldview fork, branch tofu)

### Fixed

- Multibox turn-ins of quests that ask to bring items (Shredder Parts for Making Repairs, an item held for The Edge of Winter): the turn-in marked the quest complete but the core's `CanRewardQuest` also needs the required items in the bags, so every bot that had not looted them said "I cannot complete <quest> yet." and kept the quest. A bot short of a required item now gets the missing count just before its turn-in (`GiveRequiredQuestItems`), and `RewardQuest` takes it as usual; with no bag room for it the bot says so and keeps the quest.

### Changed

- A bot that cannot turn in a quest the main turned in names the reason (`RepeatBlocker`, `TurnInBlocker`): already turned in today, this week, this month, this season, or for good; the daily quest limit; a quest log that does not show it complete; a missing item; gold; full bags. The quest stays in its log in every case. The repeat checks run before any item is given.

## [1.0.1-tofu.29] - 2026-12-16 (Tofu Worldview fork, branch tofu)

### Added

- Multibox accept fallback (`Multibox.AcceptFallback`, off by default; `Multibox.AcceptFallbackSeconds`, 3): after the main accepts a quest, every multibox bot that still lacks it (no share reached it) and can take it gets it, through `AddQuestAndCheckCompletion` with his quest giver when that is on its map (the giver's accept scripts run), then the quest's source spell and, for an item-started quest that needs its item, the starter item. Moved here from mod-tofubots-adjustments' `QuestTally.MirrorAccept`.

### Changed

- Multibox turn-ins reward each bot as `HandleQuestgiverChooseRewardOpcode` would at the main's quest giver (read from his `CMSG_QUESTGIVER_CHOOSE_REWARD`): `RewardQuest` with that giver when it is on the bot's map, the Alterac Valley hook, and the giver's quest reward scripts; `CanRewardQuest` is checked first.
- The reward choice is the playerbots fork's `TofuQuestReward::Pick` (spec-weighted, two-handers against main hand plus off-hand), the same as every other bot turn-in; `PickQuestReward` is gone.
- `MultiboxAltsOf` is the playerbots fork's `TofuAutonomousAlt::MultiboxAltsOf`, which the quest tally also counts.
- With `Multibox.Quests` on, the playerbots fork's stock quest actions ignore the main's quest-giver packets for these bots, so the multibox turn-in and accept fallback are their only automatic quest paths (shares and whisper commands still work).

### Fixed

- Bots turned in a quest as soon as the main opened the quest giver (stock `talk to quest giver` with `Playerbots.SyncQuestWithPlayer`, at any distance), before his own reward, so the quest tally counted them as not having had the quest.
- A quest reward spell the giver casts (`RewardSpellCast`, `RewardSpell`) was never cast on multibox bots, because the bot stood in as the giver; the giver now casts it when it is on the bot's map, else the bot casts it on itself.

## [1.0.1-tofu.28] - 2026-12-16 (Tofu Worldview fork, branch tofu)

### Added

- Hearthstone in the leveling zone (`Hearth.*`, off by default): an alt out questing whose hearthstone is on another map, farther than `RebindDistance` (1000 yards), or in the hub area binds at the nearest friendly innkeeper within `MaxInnDistance` (1500 yards) on its map, checked at most every 2 minutes (innkeeper index built at startup, log `hearthstone index: <n> innkeeper spawn(s) on <m> map(s)`; each bind logs `<name> bound its hearthstone at <inn> (<zone>)`).

### Fixed

- Alts stuck at the guild hub: the hub escape counts a level-zone teleport only when one started (before, it logged "left the hub (level zone)" and stayed when no destination was found), and falls back to the hearthstone when that is bound outside the hub; when nothing works it logs `stays at the hub for now (...)` once and tries again after `Hub.Escape.IdleSeconds`.
- A hub trip cut short by a logout no longer carries over into the next login (`g_SoloHub` is cleared with the rest of an alt's per-login state).

## [1.0.1-tofu.27] - 2026-12-16 (Tofu Worldview fork, branch tofu)

### Fixed

- Class reagents count only for the highest rank of a spell the alt knows (playerbots fork `TofuAutonomousAlt::IsSupersededRank`). Spells that stack with their ranks, such as Rebirth and Gift of the Wild, keep every old rank active, so a druid bought, kept, and went to the hub for the reagents of every rank (Wild Berries, Maple Seed, and so on); a level 80 druid now needs only Wild Spineleaf and Starleaf Seed. This covers vendor buying and the hub reagent need (playerbots fork) and `ClassReagents` here (the multibox vendor top-up and the guild bank keep list). Old-rank reagents already in the bags are sold at the next vendor visit or deposited at the guild bank.

## [1.0.1-tofu.26] - 2026-12-15 (Tofu Worldview fork, branch tofu)

### Added

- Whisper reply (`Whisper.Enable`, `Whisper.Message`, `Whisper.CooldownSeconds`; off by default): an alt playing on its own (no real player as its master) answers a whisper from a real player who may not control it with the message, at most once per cooldown per sender, and the whisper never reaches its command handler (playerbots fork `TofuAutonomousAlt::HandleStrangerWhisper`). People who may control it, and the player it follows, still command it by whisper.
- Invites from anyone (`Invite.AnyPlayer`, off by default): any real player, of either faction, may invite an alt (playerbots fork `TofuAutonomousAlt::CanInvite`); it joins as that player's altbot (he becomes its master) and plays on its own again once it leaves his group. A party member invited this way leaves its party group as for a controlling player.

## [1.0.1-tofu.25] - 2026-12-15 (Tofu Worldview fork, branch tofu)

### Added

- Level trips to the guild hub (`Hub.LevelInterval`, 0 = off): a solo alt, or a party by its lowest member, goes to the hub every `LevelInterval` levels gained since its last hub trip of any kind, without waiting for `Hub.MinIntervalMinutes`. After a level trip it teleports on to a zone for its level (`TofuTeleportForLevel`, preferring a zone other than the one it left), and party followers are brought to the leader by the regroup teleport; Hardcore alts and parties go back to where they were. Other trips (bags, durability, ammo, reagents, tools, stations, profession ranks) still go back to the return point. Log `<name> left the hub for a new zone (level trip)`. With `LevelUp.LearnTrainerSpells = 0` and `LevelUp.TeleportForLevel = 0`, class spells are paid for at the hub class trainer and zones change only through the hub.
- Reagent trips (`Hub.ReagentMin`, 0 = off): a class-spell reagent sold by the hub vendor (`Hub.SellRepairEntry`'s own list) below this count calls for a trip; the vendor errand buys it.

### Changed

- With `Hub.Enable = 1` and `Hub.AmmoVendorEntry` set, hunters no longer walk to a world ammo vendor (`Restock.*`); low ammo calls for a hub trip instead.
- A hub visit that ends drops the alt's return point only once the teleport back is under way (as `LeaveHub` does since tofu.20), so a failed teleport keeps it.
- Quest spells are learned at level-up also with `LevelUp.LearnTrainerSpells = 0` (playerbots fork).

## [1.0.1-tofu.24] - 2026-12-15 (Tofu Worldview fork, branch tofu)

### Added

- Gankers (`Gank.*`, off by default): `.autoalt role <character> <normal|gank>` (stored in `character_settings` index 1; same rights as `.autoalt start`; refused for Hardcore characters and party members, and `party add` refuses gankers). With `Gank.Enable = 1` a ganker picks the open-world map with the most players it may attack, teleports to the friendly or neutral graveyard nearest one of them, and hunts with the playerbots strategy `tofu gank` (no quest, grind, new rpg, or stock `pvp`). Victims: an enemy, PvP-flagged, 0 to `MaxLevelsBelow` levels below; a Hardcore victim only on a game client, with the ganker from `Hardcore.MaxLevelsBelow` below to `Hardcore.MaxLevelsAbove` above it; never in capitals, sanctuaries, battlegrounds, arenas, or prohibited zones; `VictimCooldownMinutes` after any ganker killed it (`OnPlayerPVPKill`). A hunt moves on after `ZoneMinutes`, `IdleMinutes` with no victim in range, or `MaxDeaths`; with no victim anywhere the ganker quests (without stock `pvp`) and looks again after `ScanSeconds`. `.autoalt status` shows the role and hunt. Startup line now also counts gankers; logs `ganker <name> hunts in <zone> (<n> target(s) on that map)` and `ganker <name> left <zone> (<k> kill(s), <d> death(s)): <why>`.

## [1.0.1-tofu.23] - 2026-12-07 (Tofu Worldview fork, branch tofu)

### Changed

- The multibox guild bank deposit keeps profession tools a spell requires by item (`SpellInfo::Totem`, such as Jeweler's Kit 20815 and Simple Grinder 20824, which have no TotemCategory), fishing poles, and Trade Goods (class 7) that some vendor sells for gold with unlimited stock (parchment, vials, thread, flux, dyes). Both sets are built at startup (log `guild bank keeps <n> spell tool item(s) and <m> vendor trade good(s)`). The vendor visit uses the same tool test (`IsProfessionTool`).

## [1.0.1-tofu.22] - 2026-12-07 (Tofu Worldview fork, branch tofu)

### Changed

- Multibox quest turn-ins, quest abandons, trainer visits, vendor visits, and `Multibox.Gear` equipping on receipt now take every playerbot in the main's party or raid whose master he is, on any account, as the guild bank has since tofu.21. Before, only bots on the main's own account did, so bots added with `.playerbots bot add` from other accounts kept quests he abandoned and were skipped at turn-ins, trainers, vendors, and on receipt of an upgrade. `MultiboxAltsOf` no longer has an own-account mode.

## [1.0.1-tofu.21] - 2026-12-07 (Tofu Worldview fork, branch tofu)

### Changed

- Multibox guild bank (items and `Multibox.GuildBankGold`): every playerbot in the main's group whose master he is now deposits, on any account. Before, only bots on the main's own account did, so bots added with `.playerbots bot add` from other accounts were skipped for items and gold alike. Quest turn-ins, training, vendor visits, and gear still take only the main's own account's bots.

## [1.0.1-tofu.20] - 2026-12-06 (Tofu Worldview fork, branch tofu)

### Fixed

- A selfbot (a game client with `.playerbots bot self`) on an enrolled character is treated as the player, not as an autonomous alt: it is no longer configured, logged out by the logout loop, or turned off on a Hardcore death, and `.autoalt start` refuses it as logged in.
- Leaving the hub and rescuing an alt stranded in a dungeon keep the saved return point until the teleport to it is under way; a failed teleport no longer loses it. A return point outside the open world is still dropped.
- A queued party whose leader is gone leaves the Dungeon Finder queue (defensive; the core's LFG scripts normally do this on the leader's logout or removal).

## [1.0.1-tofu.19] - 2026-12-05 (Tofu Worldview fork, branch tofu)

### Added

- `AutonomousAltBots.Multibox.GuildBankGold` (dist 0): when the main opens the guild bank, after its item deposit each multibox alt with a gold keep amount deposits the gold above it, or withdraws the difference when below it (capped by the bank's balance; the core refuses more than the rank's daily gold limit), as Jamba-Trade's "Adjust Toon Money While Visiting The Guild Bank" does for a game client. Through `Guild::HandleMemberDepositMoney` and `HandleMemberWithdrawMoney` on the alt's session, so the guild bank log and the open window update. Bots whisper when the bank is full, empty, or the rank limit is too low.
- `.autoalt goldkeep <character> <gold|off>` (SEC_PLAYER, own account; GMs and console any): stores the amount in table `tofu_autoalt_gold_keep` (module SQL `mod_autonomous_altbots_gold_keep.sql`), cleaned with the character. The Tofu Worldview TofuSetup addon sends each character's Jamba setting with it at every login.

### Fixed

- `MODULE_VERSION` in the startup log line matches `VERSION` again (it still said tofu.17 in tofu.18).

## [1.0.1-tofu.18] - 2026-12-05 (Tofu Worldview fork, branch tofu)

### Added

- `AutonomousAltBots.Multibox.Gear` (dist 0): a multibox alt wears an item the moment it reaches its bags (loot, a roll it won, any quest reward, including quests it turns in itself) when the item raises its stat score, by the same test as the main's turn-ins (any armor type it can wear, no `EquipUpgradeThreshold` margin). Hooks `OnPlayerLootItem`, `OnPlayerGroupRollRewardItem`, and `OnPlayerQuestRewardItem` queue the item by GUID for the world thread.
- With `Multibox.Gear = 1` a multibox alt never wears bind on equip or bind on use gear that is not yet bound (`OnPlayerCanEquipItem`), which also covers playerbots' own gear check and the turn-in reward pick; soulbound gear and gear with no binding is worn.

## [1.0.1-tofu.17] - 2026-12-04 (Tofu Worldview fork, branch tofu)

### Changed

- `.autoalt party join` with all five members playing converts the party group to a raid group so the player fits (it refused before). Once no real player is left in it, the raid is disbanded and the party regroups as a normal party at the next check.
- Multibox acts only on the main's own account's altbots (it acted on any multibox altbot he led).
- `.autoalt stop <name>` refuses a character that is not on, so it cannot log out random bots or other bots.

### Fixed

- Multibox abandon clears the bots' quest-log slot (and their timed-quest and PvP-quest state), as a client abandon does; before, the quest stayed in the log as a ghost entry.
- Multibox vendor never sells kept items (`KeepItems`) or profession tools (totem-category items and fishing poles).
- Deleting a character also removes it from the enrolled set, the stop watch, the solo hub state, and the playerbots registry (a reused GUID started out enrolled).
- `.autoalt reload` logs out and clears characters no longer selected, and gives the ones still playing their Hardcore flag back at once (the reload cleared it until the next check).
- An alt does not log in as a bot while a game client of its account is loading a character.
- With `KeepActionBars = 0`, a real-client login deletes that character's saved action-bar copy, so turning the option on again later never restores weeks-old bars.
- An alt on a solo hub trip is not grouped or made party leader mid-trip.
- With `Hub.Enable = 1` and `Hub.Escape.Enable = 0`, an alt whose homebind is in the hub area stays there instead of being teleported home every check.

## [1.0.1-tofu.16] - 2026-11-28 (Tofu Worldview fork, branch tofu)

### Added

- `AutonomousAltBots.Hub.Escape.Enable` (default 0), `.IdleSeconds` (60), `.QuestTarget` (1): an alt that logs in at the guild hub, or stands idle there for IdleSeconds, teleports back to its quests: the point it left for its last hub trip or dungeon queue (table `tofu_autoalt_return_point`, module SQL `mod_autonomous_altbots_return_points.sql`, kept across logouts and restarts), else the spawn of a quest NPC from its log (a completed quest's ender first, then the quest nearest its level; hostile NPCs skipped), else a zone for its level (`TofuTeleportForLevel`; never for Hardcore alts, which also skip quests above `Hardcore.MaxLevelsAbove`). Party followers come with their leader; alts grouped with a real player are left alone. Log line `mod-autonomous-altbots: <name> <logged in at|was idle at> the hub; left the hub (<return point|quest <id> "<title>"|level zone>)`.

### Fixed

- An alt whose homebind is the guild hub no longer stays there after a hub trip or dungeon run is cut short by a logout or restart (it was sent "home" to the hub again), when `Hub.Escape.Enable = 1`.

## [1.0.1-tofu.15] - 2026-11-28 (Tofu Worldview fork, branch tofu)

### Added

- `AutonomousAltBots.KeepActionBars` (default 0): a character played as a bot (any non-random altbot) gets back the action bars a real player left on it, for every spec, with each spell at its current rank. Saved from `character_action` at the first bot login after a real player played it (table `tofu_autoalt_action_snapshot`, module SQL `mod_autonomous_altbots_action_snapshot.sql`), restored at the next real login, and deleted at that player's next save. Fixes spells a bot ranked up showing as empty buttons, and bots changing the shaman totem bar.

## [1.0.1-tofu.14] - 2026-11-26 (Tofu Worldview fork, branch tofu)

### Added

- `AutonomousAltBots.KeepItems` (default `"900000"`, the Pocket Portal): bots never sell, destroy, or deposit these items (playerbots fork `TofuAutonomousAlt::SetKeptItems`; their item usage is KEEP). Fixes autonomous alts destroying the Pocket Portal when their bags fill up.

## [1.0.1-tofu.13] - 2026-11-24 (Tofu Worldview fork, branch tofu)

### Added

- Multibox `AutonomousAltBots.Multibox.ConsumableKeep` (default 20): bots keep at most that many of each usable consumable; the excess is sold at a vendor the main opens (when it has a sell price) or deposited at the guild bank.

## [1.0.1-tofu.12] - 2026-11-23 (Tofu Worldview fork, branch tofu)

### Fixed

- Multibox turn-in: fixed reward items (quests with no choice) that raise the bot's stats are equipped at once too, and named in the whisper; before, only the chosen item was equipped and fixed items waited for playerbots' own gear check.

## [1.0.1-tofu.11] - 2026-11-23 (Tofu Worldview fork, branch tofu)

### Changed

- Multibox reward choice: by stats alone, as the biggest gain in stat score over what is worn in that slot (the weaker ring or trinket slot), for any armor type the bot can wear, so a caster druid takes cloth with intellect over leather with stamina. Challenge-mode gear rules still apply. Else the choice that sells for most.

## [1.0.1-tofu.10] - 2026-11-23 (Tofu Worldview fork, branch tofu)

### Changed

- Multibox vendor: bots also sell white-quality weapons and armor (bound or not) that they cannot use or that are no upgrade.

## [1.0.1-tofu.9] - 2026-11-23 (Tofu Worldview fork, branch tofu)

### Changed

- Multibox guild bank: bots keep consumables they can use (potions, healthstones, food, drink, elixirs, flasks, scrolls).

## [1.0.1-tofu.8] - 2026-11-23 (Tofu Worldview fork, branch tofu)

### Changed

- Multibox quests: accepts are no longer copied (bots get quests by sharing, which the playerbots fork now accepts). Turn-ins whisper the quest and the reward taken, and an upgrade is equipped at once.

## [1.0.1-tofu.7] - 2026-11-23 (Tofu Worldview fork, branch tofu)

### Changed

- Multibox quests: bots copy an accepted quest only when they could take it from the quest giver (level, prerequisites, and the other normal rules), and are completed and rewarded only for quests in their own log.
- Multibox vendor: bots sell grays and soulbound weapons and armor they cannot use or that are no upgrade; unbound items are no longer sold.

### Added

- Multibox guild bank (`AutonomousAltBots.Multibox.GuildBank`, `.GuildBankTabs`, default tabs 1 and 2): when the main opens the guild bank, his altbots in his guild deposit every unbound item of white quality or better, keeping ammo, class reagents, profession tools, quest items, temporary items, and gear they would equip. No gold.

## [1.0.1-tofu.6] - 2026-11-23 (Tofu Worldview fork, branch tofu)

### Added

- Multibox (`AutonomousAltBots.Multibox.*`, off by default): a real player's own altbots in his group copy him. When he is rewarded for a quest, each of them is completed and rewarded for it at once (any objective type; prerequisites and level skipped; race, class, exclusive group, and repeat timers kept), taking the biggest upgrade among the reward choices, else the one that sells for most. Quests he accepts or abandons are accepted or abandoned too. They train class spells at level-up and at class trainers he opens, and profession ranks only for professions they already have; at vendors he opens they sell junk and unused gear, repair, and buy ammo and class reagents, never gear. They whisper him when short of gold, bag space, or quest log room. Needs playerbots fork `TofuAutonomousAlt::IsMultiboxAlt`.

## [1.0.1-tofu.5] - 2026-11-22 (Tofu Worldview fork, branch tofu)

### Added

- Dungeons for parties (`AutonomousAltBots.Dungeon.*`): Dungeon Finder queue for the lowest uncleared dungeon (table `tofu_autoalt_party_dungeon`), one tank and one healer assigned, fill for free parties smaller than five and full-five-only for challenge parties (mod-dungeon-clear Tofu fork), the clear run by mod-dungeon-clear, teleport out and regroup at the end, a retry cooldown after a failed run, one repeat run per level once everything in range is cleared, and outside invites declined while queued or inside.
- Self Crafted (`AutonomousAltBots.SelfCrafted.*`, `Challenge.SelfCraftedIndex`): class profession lists learned and paid for, craft goals (best craftable upgrade, else a skill-up), material steering, disenchanting and selling of gear the alt cannot wear; `.autoalt status` shows professions and the goal.
- Restock trips to the guild hub (`AutonomousAltBots.Hub.*`) for solo alts and whole parties: sell, repair, ammo, class and profession training, tools, reagents, recipes, and forge and anvil crafts, then back to where they were.

## [1.0.1-tofu.4] - 2026-11-22 (Tofu Worldview fork, branch tofu)

### Added

- Parties (`AutonomousAltBots.Party.*`, `.autoalt party create|add|remove|disband|list|join`): fixed sets of up to 5 enrolled alts that group while playing, led by the lowest-level member. Followers follow and regroup by teleport, turn in and accept quests at the leader's NPCs, and quests are filtered by the members present (playerbots fork). A real player who may control a member can invite it out of the party or lead the whole party. Parties respect the challenge grouping rule (`Challenge.RestrictingIndexes`). New tables `tofu_autoalt_party` and `tofu_autoalt_party_member` in acore_characters, created by the module SQL; a deleted character leaves its party.

## [1.0.1-tofu.3] - 2026-11-22 (Tofu Worldview fork, branch tofu)

### Added

- Hardcore survival for Hardcore alts that may play (`Challenge.AllowHardcore = 1`): flagged for the Tofu playerbots fork (no new fight below `Hardcore.RestHealthPct`, targets at most `Hardcore.MaxLevelsAbove` above, no level-up teleport, no outdoor PvP), the `tofu hardcore` strategy in both engines (eat back to the rest threshold, flee below `Hardcore.FleeHealthPct`), and no `pvp` strategy. Applies while grouped with a real player too.

## [1.0.1-tofu.2] - 2026-11-22 (Tofu Worldview fork, branch tofu)

### Changed

- Challenge modes (read from the character's mod-challenge-modes settings, `AutonomousAltBots.Challenge.*`): a Quest Only alt drops the grind strategy; a Hardcore character cannot be turned on unless `Challenge.AllowHardcore = 1`, and an enrolled character that is on Hardcore is turned off.
- Fixed: a Hardcore alt that died was logged back in every check, then killed and kicked by mod-challenge-modes. Now it is turned off and logged out as soon as it dies, and a character flagged dead is never logged in.

## [1.0.1-tofu.1] - 2026-11-19 (Tofu Worldview fork, branch tofu)

### Changed

- Replaced both integration patches with the Tofu fork of mod-playerbots (`TofuAutonomousAlt.h`); the core is no longer patched. Built against mod-playerbots ecc4a53 and the Playerbot core fork at 32fd347.
- Autonomous alts log in only while at least one real player is in the world and log out `NoPlayerLogoutDelaySeconds` after the last one leaves, whatever `Playerbots.DisabledWithoutRealPlayer` is set to.
- Commands are player level: players manage characters on their own account; GMs and the console manage any character. `.autoalt reload` stays GM only.
- While grouped with a real player who may control it, the alt follows that player and takes commands; it resumes on its own when the player leaves or logs out. `AutonomousAltBots.Independent` is removed.
- Level-up behaviour (paid class-trainer spells, automatic talents, teleport to a zone for the new level) and hunter ammo restocking are provided by the playerbots fork and configured here (`LevelUp.*`, `Restock.*`).
- Fixed: upstream 1.0.1 does not compile against mod-playerbots ecc4a53 (`PlayerbotAI::IsRealPlayer()` no longer exists).
- Removed the patch installers and the upstream CI workflow, which builds against upstream mod-playerbots.

## [Unreleased]

### Changed

- Made `.autoalt` the primary command namespace while retaining `.autonomousalt` as a backward-compatible alias.

## [1.0.1] - 2026-08-03

### Fixed

- Corrected the clean-build workflow's AzerothCore `APPS_BUILD` value from `worldserver` to `world-only`.
- Updated the official checkout and compiler-cache actions to their current Node.js 24 releases.

## [1.0.0] - 2026-08-03

### Added

- Persistent per-character autonomous-alt selection.
- Masterless login and automatic relogin after worldserver restarts.
- GM/console start, stop, enable, disable, status, list, and reload commands.
- Quest, grind, New RPG, and independent-mode strategy management.
- Full off-screen activity override for selected alts.
- Protection from random-bot guild assignment and fixed-level XP flags.
- In-flight login cancellation guard.
- Versioned AzerothCore and mod-playerbots integration patches.
- Cross-platform patch installers and GitHub Actions compile workflow.
