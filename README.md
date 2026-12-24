# wow-tofuworld-buff-vendor

Tofu Worldview module, deployed as `mod-tofu-buff-vendor` (loader `Addmod_tofu_buff_vendorScripts`). Built for the mod-playerbots fork of AzerothCore (branch Playerbot); it has no mod-playerbots dependency.

Three config-driven multivendors for the level-19 battleground bracket and its guide: Perrin Gravecamp <Twink Buffs> (creature 900044), Victor Flagg <Twink Consumables> (900091), Pyria Dawnduel <Twink Enhancements> (900092, enchant scrolls), and Gorrin Holdfast <Twink Services> (900101, sells no items). Each vendor's greeting shows that NPC's vendor lists (one per family of buffs that cannot stack, or per equipment slot). Gorrin's greeting shows "Evaluate my path in the 19 bracket." (the path advisor of mod-racial-trait-swap, left out when that module is not built), "What's the 19 twink bracket?", "What's the best hunter pet here?" (a list of nine pet families with a page each), and "Can you rework the suffix on my gear?" (the suffix reroll). Prices are gold or honor, and every item can need a vanilla PvP rank title. Every page's text is sent to the client before its menu, so text edits need no Cache clear.

## How it works

- `TofuBuffVendor.Slot1` to `TofuBuffVendor.Slot28` in `tofu_buff_vendor.conf` each hold `Shelf|Menu label|tokens`; the shelf picks the NPC: `Buffs` (Perrin), `Consumables` (Victor), or `Enhancements` (Pyria). A token is `item`, `item:price`, or `item:price:rank`. Price `g<points>` sells for gold: points x `TofuBuffVendor.GoldPerPoint` (x `TofuBuffVendor.EnchantMultiplier` for items that enchant gear permanently), rounded (at least 5g, whole gold below 20g, 5g steps above), set in memory on the item's template. Price `h<points>` sells for honor: that gold before rounding x `TofuBuffVendor.HonorPerGold`, at the nearest stock honor-only `ItemExtendedCost` amount. Price 0 or none keeps the database `BuyPrice`; plain digits are an exact honor amount. Rank R hides the item and refuses its purchase unless the player knows rank title R (CharTitles R Alliance, R + 14 Horde) or a higher one; a list with nothing unlocked is not in the menu. Edit the conf and run `.reload config`; the lists change within a second, with no rebuild, restart, or Cache deletion.
- The lists live only in the core's in-memory vendor cache (`ObjectMgr::AddVendorItem` with `persist = false`) under list keys 900045 (Slot1) to 900064 (Slot20) and 900093 (Slot21) to 900100 (Slot28). Nothing is written to `npc_vendor`. Purchases work through the session's current vendor list (`WorldSession::SendListInventory(guid, vendorEntry)` and `Player::BuyItemFromVendorSlot`); the rank gate is the PlayerScript hook `OnPlayerBeforeBuyItemFromVendor`, which cancels a refused purchase (buy error "rank required" and a chat line naming the title); a GM with `.gm on` sees and buys everything. A list with locked items is sent by the module itself (`SendUnlockedItems`), without them; other lists go through the core.
- Each vendor greets a player without a rank title, one at rank 1, and everyone else with a different text; `{rank}` in a greeting becomes the player's rank title.
- The cache is changed only on the world thread (`WorldScript::OnUpdate`), after map threads finish. `.reload npc_vendor` clears the cache; the module rebuilds its lists within a second.
- Suffix reroll (`TofuBuffVendor.Reroll.Enable`, dist 0): Gorrin rerolls the random suffix of a weapon or armor piece in the player's bags, for characters of any level. Price: vendor sell price x (`Reroll.PriceMultiplier` 300 + `Reroll.PriceStep` 50 x rerolls done on that item since the last daily quest reset). Stock roll chances, never the roll the item has now; the first reroll makes the item soulbound; enchants and gems stay. Counts per item are in `acore_characters.tofu_item_reroll`; the table is emptied when the core resets the daily quests, and rows of deleted items are dropped at startup, because item GUIDs are reused.
- At most 150 items per slot (client limit). Unknown item IDs, bad tokens, and honor amounts with no honor-only ExtendedCost are logged and skipped.
- Item scripts: `item_tofu_twink_consumable` makes an item usable only at level 19 or below. `item_tofu_twink_pvp_consumable` adds: never in a dungeon or raid; targeted items (use spell needs a unit target) only on another player or a unit a player owns; untargeted items anywhere else, no PvP flag needed. Playerbots count as players. Refused uses keep the item and its cooldown.
- `TofuBuffVendor.RankText1` to `RankText14`: what each rank unlocks, for the Forever Journal's rank ladder. `src/TofuBuffVendorRanks.h` exposes them and every gated item's lowest rank (`RankUnlockText(rank)`, `ItemRanks()`) to other modules.
- Spell script `spell_tofu_cinder_elemental_level_20` (on the Tofu copy of Summon Cinder Elemental that Smuggled Cinder Bracers cast): sets the summoned Cinder Elemental 17003 to level 20 with level-20 stats and weapon damage.
- The items and their spell copies are not in this repo: wow-tofuworld-internal `tools/buffian-items/generate.py` builds them into `sql/db_world/tofu_2026_12_20_04_buffian_items.sql` (copies of stock consumables, Smuggled copies of limited items, and Pocket class-buff items), and the client patch carries their Item.dbc and Spell.dbc rows.

## Files

- `src/tofu_buff_vendor.cpp` (conf, menus, vendor lists, rank gate), `src/TofuBuffVendorRanks.h` (rank data for other modules), `src/tofu_buff_vendor_twink_items.cpp` (item scripts, Cinder Elemental script), `src/tofu_buff_vendor_reroll.cpp` and `.h` (suffix reroll), `src/tofu_buff_vendor_loader.cpp`
- `conf/tofu_buff_vendor.conf.dist`: the full layout (22 lists).
- `data/sql/db-world/updates/tofu_buff_vendor_2026_11_22_00_buffian.sql`: the four NPCs and their texts. Re-runnable. No spawns: they are pinned in the internal repo's `tofu_2026_11_23_05_gm_island_spawns`.
- `data/sql/db-characters/updates/tofu_buff_vendor_2026_12_23_00_item_reroll_table.sql`: the reroll count table; its hand revert is in `sql-revert/db-characters`.
- `sql-revert/db-world/revert_tofu_buff_vendor_2026_11_22_00_buffian.sql`: hand revert, run only after removing the module.

IDs are registered in `registry/ids.tsv` of wow-tofuworld-internal: creatures 900044, 900091, 900092, and 900101, npc_text 900067, 900207, 900210, 900213 to 900231, and 900242 to 900244, list keys 900045 to 900064 and 900093 to 900100 (no table rows; never use them for `npc_vendor`). Displays 900000 and 900001 (solid copies of 29795 and 29796) and the items and spells are registered to the internal file.

## Install

1. Clone into `C:\azerothcore\modules\mod-tofu-buff-vendor` (on Tofu, via the `WoW Projects\modules` deploy set), re-run CMake, and build RelWithDebInfo.
2. Copy `tofu_buff_vendor.conf.dist` to `configs\modules\tofu_buff_vendor.conf` and set `TofuBuffVendor.Enable = 1`.
3. Apply the internal repo's item and display SQL and the client patch, start the worldserver (the updater applies the module SQL), then `.npc add` 900044, 900091, and 900092.

Startup log line with the dist slots: `mod-tofu-buff-vendor: enabled (22 slot(s), 155 item(s)).`
