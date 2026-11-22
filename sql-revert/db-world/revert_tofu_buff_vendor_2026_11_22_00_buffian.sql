-- Revert of tofu_buff_vendor_2026_11_22_00_buffian.sql (wow-tofuworld-buff-vendor). Run by hand in HeidiSQL against acore_world only after the module is removed from the build, or the updater re-applies the forward file at the next start.
-- Removes creature_template 900044, creature_template_model 900044, and npc_text 900067. Delete Buffian's spawns first with .npc delete on each one.
-- Check: SELECT COUNT(*) FROM acore_world.creature_template WHERE entry = 900044; -- expected 0

DELETE FROM `creature_template` WHERE `entry` = 900044;
DELETE FROM `creature_template_model` WHERE `CreatureID` = 900044;
DELETE FROM `npc_text` WHERE `ID` = 900067;
