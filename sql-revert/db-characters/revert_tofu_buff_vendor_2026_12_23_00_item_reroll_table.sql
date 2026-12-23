-- Revert of tofu_buff_vendor_2026_12_23_00_item_reroll_table.sql (wow-tofuworld-buff-vendor). Run by hand in HeidiSQL against acore_characters only after the module is removed from the build.
-- Loses: the reroll count of every item, so prices start again at the first step. Rerolled items keep their suffix and stay soulbound.
-- Check: SELECT COUNT(*) FROM information_schema.tables WHERE table_schema = 'acore_characters' AND table_name = 'tofu_item_reroll'; -- expected 0

DROP TABLE IF EXISTS `tofu_item_reroll`;
