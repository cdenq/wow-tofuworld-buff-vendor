-- Revert of tofu_buff_vendor_2026_11_22_00_buffian.sql (wow-tofuworld-buff-vendor). Run by hand in HeidiSQL against acore_world only after the module is removed from the build, or the updater re-applies the forward file at the next start.
-- Removes Perrin Gravecamp 900044, Victor Flagg 900091, Pyria Dawnduel 900092, and Gorrin Holdfast 900101 (creature_template, creature_template_model, creature_equip_template) and npc_text 900067 and 900205 to 900231 and 900242 to 900244. Delete their spawns first with .npc delete on each one.
-- Check: SELECT COUNT(*) FROM acore_world.creature_template WHERE entry IN (900044, 900091, 900092, 900101); -- expected 0

DELETE FROM `creature_template` WHERE `entry` IN (900044, 900091, 900092, 900101);
DELETE FROM `creature_template_model` WHERE `CreatureID` IN (900044, 900091, 900092, 900101);
DELETE FROM `creature_equip_template` WHERE `CreatureID` = 900091;
DELETE FROM `npc_text` WHERE `ID` IN (900067, 900205, 900206, 900207, 900208, 900209, 900210, 900211, 900212, 900213, 900214, 900215, 900216, 900217, 900218, 900219, 900220, 900221, 900222, 900223, 900224, 900225, 900226, 900227, 900228, 900229, 900230, 900231, 900242, 900243, 900244);
