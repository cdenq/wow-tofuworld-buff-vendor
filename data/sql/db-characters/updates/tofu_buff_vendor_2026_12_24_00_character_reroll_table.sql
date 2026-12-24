-- wow-tofuworld-buff-vendor: how many item suffixes each character rerolled at Gorrin Holdfast since the last daily quest reset. Hand-written (not generated).
-- Changes: creates acore_characters.tofu_character_reroll if missing, and drops tofu_item_reroll, this module's own table that counted rerolls by item. The module empties the new table at the daily quest reset and deletes a character's row with the character. No stock tables change.
-- Schema: acore_characters. Applied by the worldserver updater as a module file (state MODULE). Re-runnable: CREATE TABLE IF NOT EXISTS and DROP TABLE IF EXISTS, no data.
-- Needs: a worldserver restart (the module loads the table at startup).
-- Check: SELECT table_name FROM information_schema.tables WHERE table_schema = 'acore_characters' AND table_name IN ('tofu_character_reroll', 'tofu_item_reroll'); -- expected tofu_character_reroll only
-- Revert: sql-revert/db-characters/revert_tofu_buff_vendor_2026_12_24_00_character_reroll_table.sql (run by hand, after removing the module; items keep their suffix and binding)

CREATE TABLE IF NOT EXISTS `tofu_character_reroll` (
  `guid` INT UNSIGNED NOT NULL COMMENT 'characters.guid',
  `rerolls` INT UNSIGNED NOT NULL DEFAULT 0 COMMENT 'rerolls today; the next price is sell price x (multiplier + step x rerolls)',
  PRIMARY KEY (`guid`)
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COMMENT='mod-tofu-buff-vendor suffix rerolls per character since the daily quest reset';

DROP TABLE IF EXISTS `tofu_item_reroll`;
