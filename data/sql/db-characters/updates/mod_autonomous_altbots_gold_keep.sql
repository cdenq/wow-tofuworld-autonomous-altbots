-- mod-autonomous-altbots (Tofu fork): the gold each multibox bot keeps at the guild bank (Multibox.GuildBankGold).
-- Schema: acore_characters. Applied by the worldserver updater (state MODULE) at the next start; no reload command.
-- Re-runnable: CREATE TABLE IF NOT EXISTS only, so it never touches existing rows.
-- Check: SELECT COUNT(*) FROM information_schema.TABLES WHERE TABLE_SCHEMA = DATABASE() AND TABLE_NAME = 'tofu_autoalt_gold_keep'; -- expect 1

CREATE TABLE IF NOT EXISTS `tofu_autoalt_gold_keep` (
    `guid` INT UNSIGNED NOT NULL COMMENT 'characters.guid',
    `enabled` TINYINT UNSIGNED NOT NULL DEFAULT 0 COMMENT '1 = adjust gold at the guild bank, 0 = leave it alone',
    `keep_copper` INT UNSIGNED NOT NULL DEFAULT 0 COMMENT 'gold kept on the character, in copper',
    PRIMARY KEY (`guid`)
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COMMENT='mod-autonomous-altbots: gold kept by each multibox bot at the guild bank (.autoalt goldkeep, TofuSetup Jamba sync)';
