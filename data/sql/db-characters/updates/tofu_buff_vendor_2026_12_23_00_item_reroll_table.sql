-- wow-tofuworld-buff-vendor: how often each item's random suffix was rerolled at Gorrin Holdfast since the last daily quest reset. Hand-written (not generated).
-- Changes: creates acore_characters.tofu_item_reroll if missing. One row per rerolled item; the module empties the table at the daily quest reset and drops the rows of deleted items at startup. No stock tables change.
-- Schema: acore_characters. Applied by the worldserver updater as a module file (state MODULE). Re-runnable: CREATE TABLE IF NOT EXISTS, no data.
-- Needs: a worldserver restart (the module loads the table at startup).
-- Check: SELECT COUNT(*) FROM information_schema.columns WHERE table_schema = 'acore_characters' AND table_name = 'tofu_item_reroll'; -- expected 2
-- Revert: sql-revert/db-characters/revert_tofu_buff_vendor_2026_12_23_00_item_reroll_table.sql (run by hand, after removing the module; items keep their suffix and binding)

CREATE TABLE IF NOT EXISTS `tofu_item_reroll` (
  `item_guid` INT UNSIGNED NOT NULL COMMENT 'item_instance.guid',
  `rerolls` INT UNSIGNED NOT NULL DEFAULT 0 COMMENT 'rerolls done; the next price is sell price x (multiplier + step x rerolls)',
  PRIMARY KEY (`item_guid`)
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COMMENT='mod-tofu-buff-vendor suffix rerolls per item';
