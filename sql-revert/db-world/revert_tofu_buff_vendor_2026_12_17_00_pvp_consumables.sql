-- Revert of tofu_buff_vendor_2026_12_17_00_pvp_consumables.sql (wow-tofuworld-buff-vendor). Run by hand in HeidiSQL against acore_world only after the module is removed from the build, or the updater re-applies the forward file at the next start.
-- Removes item_template 900108 to 900120 (Buffian's level-19 copies, first sold as PvP-only). Stock items are not touched. Players holding a copy lose it at their next login (the core deletes items with no template). The item_dbc rows are wow-tofuworld-internal's (tofu_2026_12_17_00_buffian_pvp_client_items).
-- Check: SELECT COUNT(*) FROM acore_world.item_template WHERE entry BETWEEN 900108 AND 900120; -- expected 0

DELETE FROM `item_template` WHERE `entry` BETWEEN 900108 AND 900120;
