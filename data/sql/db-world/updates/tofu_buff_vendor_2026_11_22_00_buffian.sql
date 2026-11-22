-- wow-tofuworld-buff-vendor: Buffian <Twink Consumables>
-- Changes: creature_template 900044, creature_template_model 900044 (display 29795, the model of Slahtz <Experience Eliminator> 35364, who is not changed), npc_text 900067 (greeting). No stock rows change. No spawn: place with .npc add 900044.
-- The vendor lists are not in this file: the module builds them in memory from tofu_buff_vendor.conf under list keys 900045 to 900064, so no npc_vendor rows exist for them.
-- Schema: acore_world. Applied by the worldserver's updater as a module file (state MODULE). Re-runnable: DELETE, then INSERT with fixed values, on this module's IDs only.
-- Needs: a worldserver restart. New entry; after any later change to name, subname, or greeting, players relaunch through the Tofu launcher (clears Cache).
-- npcflag 129 = gossip 1 + vendor 128 (SendListInventory and the buy and sell handlers check the vendor flag). gossip_menu_id 0: the script builds the menu. faction 35: friendly to everyone.
-- Check: SELECT entry, name, subname, npcflag, faction, gossip_menu_id, ScriptName FROM acore_world.creature_template WHERE entry = 900044; -- expected 900044, Buffian, Twink Consumables, 129, 35, 0, npc_tofu_buff_vendor
--        SELECT CreatureID, Idx, CreatureDisplayID FROM acore_world.creature_template_model WHERE CreatureID = 900044; -- expected 900044, 0, 29795
--        SELECT ID FROM acore_world.npc_text WHERE ID = 900067; -- expected 1 row
-- Revert: sql-revert/db-world/revert_tofu_buff_vendor_2026_11_22_00_buffian.sql (run by hand, after removing the module)

DELETE FROM `creature_template` WHERE `entry` = 900044;
INSERT INTO `creature_template` (`entry`, `difficulty_entry_1`, `difficulty_entry_2`, `difficulty_entry_3`, `KillCredit1`, `KillCredit2`, `name`, `subname`, `IconName`, `gossip_menu_id`, `minlevel`, `maxlevel`, `exp`, `faction`, `npcflag`, `speed_walk`, `speed_run`, `speed_swim`, `speed_flight`, `detection_range`, `rank`, `dmgschool`, `DamageModifier`, `BaseAttackTime`, `RangeAttackTime`, `BaseVariance`, `RangeVariance`, `unit_class`, `unit_flags`, `unit_flags2`, `dynamicflags`, `family`, `type`, `type_flags`, `lootid`, `pickpocketloot`, `skinloot`, `PetSpellDataId`, `VehicleId`, `mingold`, `maxgold`, `AIName`, `MovementType`, `HoverHeight`, `HealthModifier`, `ManaModifier`, `ArmorModifier`, `ExperienceModifier`, `RacialLeader`, `movementId`, `RegenHealth`, `CreatureImmunitiesId`, `flags_extra`, `ScriptName`, `VerifiedBuild`) VALUES
(900044, 0, 0, 0, 0, 0, 'Buffian', 'Twink Consumables', '', 0, 80, 80, 0, 35, 129, 1, 1.14286, 1, 1, 20, 0, 0, 1, 2000, 2000, 1, 1, 1, 256, 2048, 0, 0, 7, 0, 0, 0, 0, 0, 0, 0, 0, '', 0, 1, 1, 1, 1, 1, 0, 0, 1, 0, 0, 'npc_tofu_buff_vendor', 0);

DELETE FROM `creature_template_model` WHERE `CreatureID` = 900044;
INSERT INTO `creature_template_model` (`CreatureID`, `Idx`, `CreatureDisplayID`, `DisplayScale`, `Probability`, `VerifiedBuild`) VALUES
(900044, 0, 29795, 1, 1, 0);

DELETE FROM `npc_text` WHERE `ID` = 900067;
INSERT INTO `npc_text` (`ID`, `text0_0`, `text0_1`, `BroadcastTextID0`, `lang0`, `Probability0`, `VerifiedBuild`) VALUES
(900067, 'Psst, $n. Stopped leveling on purpose? Smart. In the nineteen bracket, a scroll and a full belly are the difference between a win and a corpse run.$B$BOne scroll at a time, one meal at a time, so choose well. Every Tofu Worldview twink shops here.', 'Psst, $n. Stopped leveling on purpose? Smart. In the nineteen bracket, a scroll and a full belly are the difference between a win and a corpse run.$B$BOne scroll at a time, one meal at a time, so choose well. Every Tofu Worldview twink shops here.', 0, 0, 1, 0);
