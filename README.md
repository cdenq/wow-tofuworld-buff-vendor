# wow-tofuworld-buff-vendor

Tofu Worldview module, deployed as `mod-tofu-buff-vendor` (loader `Addmod_tofu_buff_vendorScripts`). Built for the mod-playerbots fork of AzerothCore (branch Playerbot); it has no mod-playerbots dependency.

Buffian <Twink Consumables> (creature 900044, model of Slahtz) is a config-driven multivendor. Each conf slot becomes one gossip option, and each option opens its own item list in Buffian's vendor window. Slots are meant to follow buff groups that cannot stack, so a player buys one item per slot.

## How it works

- `TofuBuffVendor.Slot1` to `TofuBuffVendor.Slot20` in `tofu_buff_vendor.conf` each hold `Menu label|item IDs`. A slot with no valid items is hidden. Edit the conf and run `.reload config`; the lists change within a second, with no rebuild, restart, or Cache deletion.
- The lists live only in the core's in-memory vendor cache (`ObjectMgr::AddVendorItem` with `persist = false`) under list keys 900045 (Slot1) to 900064 (Slot20). Nothing is written to `npc_vendor`. Purchases work through the session's current vendor list (`WorldSession::SendListInventory(guid, vendorEntry)` and `Player::BuyItemFromVendorSlot`).
- The cache is changed only on the world thread (`WorldScript::OnUpdate`), after map threads finish. `.reload npc_vendor` clears the cache; the module rebuilds its lists within a second.
- Prices are the stock `item_template.BuyPrice`. At most 150 items per slot (client limit). Unknown item IDs are logged and skipped.
- Smuggled quest consumables: items 900108 to 900120 are copies of 13 stock quest-reward consumables named "Smuggled <stock name>" (Goldenmist Special Brew, the three Bloodmyst Crystals, Stormstout, Slumber Sand, Bag of Marbles, Really Sticky Glue, Flash Bundle, Faintly Glowing Skull, Severed Voodoo Claw, Restoring Balm, Explosive Rocket), sold in the dist's Slot4 "Quest Buff Items" and Slot5 "Quest Utility Items". Buff items 900108 to 900112 (`item_tofu_twink_consumable`) are usable anywhere at level 19 or below. Utility items 900113 to 900120 (`item_tofu_twink_pvp_consumable`) also work only against other players: anything in a battleground or arena; in a duel, targeted items only on the opponent; elsewhere, targeted items only on an enemy player and untargeted ones only with the PvP flag on. Playerbots count as players. The stock items are not changed. Their client Item.dbc rows ship in the Tofu client patch (wow-tofuworld-internal `tofu_2026_12_17_00_buffian_pvp_client_items`).

## Files

- `src/tofu_buff_vendor.cpp`, `src/tofu_buff_vendor_twink_items.cpp`, `src/tofu_buff_vendor_loader.cpp`
- `conf/tofu_buff_vendor.conf.dist`
- `data/sql/db-world/updates/tofu_buff_vendor_2026_11_22_00_buffian.sql`: creature_template and creature_template_model 900044, npc_text 900067 (greeting). Re-runnable. No spawn: place with `.npc add 900044`.
- `sql-revert/db-world/revert_tofu_buff_vendor_2026_11_22_00_buffian.sql`: hand revert, run only after removing the module.
- `data/sql/db-world/updates/tofu_buff_vendor_2026_12_17_00_pvp_consumables.sql`: item_template 900108 to 900120 (Smuggled copies; the file name is from when they were all PvP-only). Re-runnable. Hand revert `sql-revert/db-world/revert_tofu_buff_vendor_2026_12_17_00_pvp_consumables.sql`.

IDs are registered in `registry/ids.tsv` of wow-tofuworld-internal: creature 900044, list keys 900045 to 900064 (no table rows; never use them for `npc_vendor`), npc_text 900067, items 900108 to 900120.

## Install

1. Clone into `C:\azerothcore\modules\mod-tofu-buff-vendor` (on Tofu, via the `WoW Projects\modules` deploy set), re-run CMake, and build RelWithDebInfo.
2. Copy `tofu_buff_vendor.conf.dist` to `configs\modules\tofu_buff_vendor.conf` and set `TofuBuffVendor.Enable = 1`.
3. Start the worldserver (the updater applies the module SQL), then `.npc add 900044`.

Startup log line with the dist slots: `mod-tofu-buff-vendor: enabled (3 slot(s), 19 item(s)).`
