/*
 * wow-tofuworld-buff-vendor (deployed as mod-tofu-buff-vendor)
 *
 * Buffian <Twink Consumables>, creature entry 900044, ScriptName npc_tofu_buff_vendor.
 * The conf keys TofuBuffVendor.Slot1 to TofuBuffVendor.Slot20 each hold "Menu label|item item item ...". Every slot that has at least one valid item becomes one gossip option, in slot number order; clicking it opens that slot's item list in Buffian's own vendor window.
 * The lists exist only in memory: the module adds them to the core's vendor cache with ObjectMgr::AddVendorItem(..., persist = false) under list keys 900045 (Slot1) to 900064 (Slot20), so nothing is written to npc_vendor. Buying works because the core remembers which list the session opened (WorldSession::SetCurrentVendor in SendListInventory, read by Player::BuyItemFromVendorSlot).
 * Threads: the conf is parsed in OnAfterConfigLoad (startup and .reload config), but the vendor cache is only changed in OnUpdate, which the world thread runs after every map thread has finished (World::Update), so no gossip handler reads the cache while it changes. Item templates are also loaded by then, which the startup config load is not.
 * .reload npc_vendor clears the whole vendor cache (ObjectMgr::LoadVendors); OnUpdate notices the missing lists within a second and builds them again.
 * Prices are the stock item_template BuyPrice (npc_vendor has no price column); faction 35 gives no reputation discount.
 */

#include "Chat.h"
#include "Config.h"
#include "Creature.h"
#include "CreatureScript.h"
#include "GossipDef.h"
#include "Log.h"
#include "ObjectMgr.h"
#include "Player.h"
#include "ScriptMgr.h"
#include "ScriptedGossip.h"
#include "WorldScript.h"
#include "WorldSession.h"

#include <algorithm>
#include <memory>
#include <mutex>
#include <set>
#include <sstream>
#include <string>
#include <vector>

namespace TofuBuffVendor
{
    constexpr uint32 MAX_SLOTS = 20;
    constexpr uint32 LIST_KEY_FIRST = 900045;          // Slot1; SlotN uses LIST_KEY_FIRST + N - 1 (registered 900045 to 900064)
    constexpr uint32 GREETING_TEXT_ID = 900067;        // npc_text row from the module SQL
    constexpr uint32 MAX_ITEMS_PER_SLOT = 150;         // MAX_VENDOR_ITEMS in Creature.h: the client's SMSG_LIST_INVENTORY limit
    constexpr uint32 CHECK_INTERVAL_MS = 1000;
    constexpr char const* KEY_PREFIX = "TofuBuffVendor.Slot";

    // One slot as written in the conf, before item validation.
    struct RawSlot
    {
        uint32 number = 0;                             // 1 to 20
        std::string label;
        std::vector<uint32> items;
    };

    // One slot as shown in the menu, after validation.
    struct Slot
    {
        uint32 number = 0;
        uint32 listKey = 0;
        std::string label;
        uint32 itemCount = 0;
    };

    struct State
    {
        uint32 generation = 0;
        bool enable = false;
        std::vector<Slot> slots;                       // only slots with at least one valid item
    };

    std::mutex sLock;
    std::shared_ptr<State const> sLive;                // read by the gossip handlers (map threads)
    bool sPendingEnable = false;                       // written by OnAfterConfigLoad, read by OnUpdate
    std::vector<RawSlot> sPending;
    bool sDirty = false;
    std::vector<RawSlot> sApplied;                     // the raw slots of the last apply, kept for rebuilding after .reload npc_vendor
    uint32 sGeneration = 0;
    uint32 sTimer = 0;

    std::shared_ptr<State const> GetLive()
    {
        std::lock_guard<std::mutex> guard(sLock);
        return sLive;
    }

    std::string Trim(std::string const& s)
    {
        std::size_t first = s.find_first_not_of(" \t");
        if (first == std::string::npos)
            return "";
        std::size_t last = s.find_last_not_of(" \t");
        return s.substr(first, last - first + 1);
    }

    // "Label|1477 2289, 2290" -> label and item IDs. Spaces and commas both separate IDs.
    RawSlot ParseSlot(uint32 number, std::string const& value)
    {
        RawSlot slot;
        slot.number = number;

        std::size_t bar = value.find('|');
        if (bar == std::string::npos)
        {
            if (!Trim(value).empty())
                LOG_ERROR("module", "mod-tofu-buff-vendor: {}{} has no '|' between the menu label and the items; the slot is ignored.", KEY_PREFIX, number);
            return slot;
        }

        slot.label = Trim(value.substr(0, bar));
        std::string list = value.substr(bar + 1);
        std::replace(list.begin(), list.end(), ',', ' ');

        std::istringstream in(list);
        std::string token;
        while (in >> token)
        {
            bool digits = !token.empty() && std::all_of(token.begin(), token.end(), [](char c) { return c >= '0' && c <= '9'; });
            if (!digits || token.size() > 9)
            {
                LOG_ERROR("module", "mod-tofu-buff-vendor: {}{}: '{}' is not an item ID; skipped.", KEY_PREFIX, number, token);
                continue;
            }
            slot.items.push_back(uint32(std::stoul(token)));
        }

        if (slot.label.empty() && !slot.items.empty())
        {
            LOG_ERROR("module", "mod-tofu-buff-vendor: {}{} has items but no menu label; the slot is ignored.", KEY_PREFIX, number);
            slot.items.clear();
        }

        return slot;
    }

    void ReadConf()
    {
        std::vector<RawSlot> slots;
        for (uint32 n = 1; n <= MAX_SLOTS; ++n)
        {
            std::string value = sConfigMgr->GetOption<std::string>(KEY_PREFIX + std::to_string(n), "", false);
            RawSlot slot = ParseSlot(n, value);
            if (!slot.items.empty())
                slots.push_back(std::move(slot));
        }

        bool enable = sConfigMgr->GetOption<bool>("TofuBuffVendor.Enable", false);

        std::lock_guard<std::mutex> guard(sLock);
        sPendingEnable = enable;
        sPending = std::move(slots);
        sDirty = true;
    }

    // Removes every item the cache holds under one list key. The keys are registered to this module, so nothing else should be there.
    void ClearListKey(uint32 key)
    {
        VendorItemData const* list = sObjectMgr->GetNpcVendorItemList(key);
        if (!list)
            return;

        std::vector<uint32> ids;
        for (uint32 i = 0; i < list->GetItemCount(); ++i)
            if (VendorItem const* item = list->GetItem(i))
                ids.push_back(item->item);

        for (uint32 id : ids)
            sObjectMgr->RemoveVendorItem(key, id, false);
    }

    // World thread only (OnUpdate).
    void Apply(bool enable, std::vector<RawSlot> const& raw, bool rebuild)
    {
        for (uint32 n = 1; n <= MAX_SLOTS; ++n)
            ClearListKey(LIST_KEY_FIRST + n - 1);

        auto state = std::make_shared<State>();
        state->enable = enable;
        uint32 total = 0;

        for (RawSlot const& rs : raw)
        {
            uint32 key = LIST_KEY_FIRST + rs.number - 1;
            std::set<uint32> seen;
            uint32 count = 0;

            for (uint32 id : rs.items)
            {
                if (!sObjectMgr->GetItemTemplate(id))
                {
                    if (!rebuild)
                        LOG_ERROR("module", "mod-tofu-buff-vendor: {}{} ({}): item {} does not exist; skipped.", KEY_PREFIX, rs.number, rs.label, id);
                    continue;
                }

                if (!seen.insert(id).second)
                    continue;

                if (count >= MAX_ITEMS_PER_SLOT)
                {
                    if (!rebuild)
                        LOG_ERROR("module", "mod-tofu-buff-vendor: {}{} ({}) has more than {} items; the rest are skipped.", KEY_PREFIX, rs.number, rs.label, MAX_ITEMS_PER_SLOT);
                    break;
                }

                sObjectMgr->AddVendorItem(key, id, 0, 0, 0, false);
                ++count;
            }

            if (count)
            {
                Slot slot;
                slot.number = rs.number;
                slot.listKey = key;
                slot.label = rs.label;
                slot.itemCount = count;
                state->slots.push_back(slot);
                total += count;
            }
        }

        std::lock_guard<std::mutex> guard(sLock);
        state->generation = ++sGeneration;
        sLive = state;
        sApplied = raw;

        if (rebuild)
            LOG_INFO("module", "mod-tofu-buff-vendor: vendor lists rebuilt after an npc_vendor reload ({} slot(s), {} item(s)).", uint32(state->slots.size()), total);
        else
            LOG_INFO("module", "mod-tofu-buff-vendor: {} ({} slot(s), {} item(s)).", enable ? "enabled" : "disabled", uint32(state->slots.size()), total);
    }

    void Update(uint32 diff)
    {
        sTimer += diff;
        if (sTimer < CHECK_INTERVAL_MS)
            return;
        sTimer = 0;

        bool dirty;
        bool enable = false;
        std::vector<RawSlot> raw;
        std::shared_ptr<State const> live;
        {
            std::lock_guard<std::mutex> guard(sLock);
            dirty = sDirty;
            if (dirty)
            {
                enable = sPendingEnable;
                raw = sPending;
                sDirty = false;
            }
            else
            {
                live = sLive;
                if (live)
                {
                    enable = live->enable;
                    raw = sApplied;
                }
            }
        }

        if (dirty)
        {
            Apply(enable, raw, false);
            return;
        }

        if (!live)
            return;

        for (Slot const& slot : live->slots)
        {
            if (!sObjectMgr->GetNpcVendorItemList(slot.listKey))
            {
                Apply(enable, raw, true);
                return;
            }
        }
    }

    void SendMainMenu(Player* player, Creature* creature, State const& state)
    {
        ClearGossipMenuFor(player);
        for (Slot const& slot : state.slots)
            AddGossipItemFor(player, GOSSIP_ICON_VENDOR, slot.label, state.generation, slot.number);
        SendGossipMenuFor(player, GREETING_TEXT_ID, creature->GetGUID());
    }
}

class npc_tofu_buff_vendor : public CreatureScript
{
public:
    npc_tofu_buff_vendor() : CreatureScript("npc_tofu_buff_vendor") { }

    bool OnGossipHello(Player* player, Creature* creature) override
    {
        auto state = TofuBuffVendor::GetLive();
        if (!state || !state->enable)
            return false;   // core default gossip

        player->TalkedToCreature(creature->GetEntry(), creature->GetGUID());
        TofuBuffVendor::SendMainMenu(player, creature, *state);
        return true;
    }

    bool OnGossipSelect(Player* player, Creature* creature, uint32 sender, uint32 action) override
    {
        using namespace TofuBuffVendor;

        auto state = GetLive();
        if (!state || !state->enable)
        {
            CloseGossipMenuFor(player);
            return true;
        }

        // A menu opened before a .reload config carries the old generation; show the current menu instead.
        if (sender != state->generation)
        {
            SendMainMenu(player, creature, *state);
            return true;
        }

        CloseGossipMenuFor(player);

        for (Slot const& slot : state->slots)
        {
            if (slot.number != action)
                continue;

            if (!sObjectMgr->GetNpcVendorItemList(slot.listKey))
            {
                ChatHandler(player->GetSession()).SendSysMessage("Buffian is restocking. Try again in a moment.");
                return true;
            }

            player->GetSession()->SendListInventory(creature->GetGUID(), slot.listKey);
            return true;
        }

        return true;
    }
};

class TofuBuffVendor_World : public WorldScript
{
public:
    TofuBuffVendor_World() : WorldScript("TofuBuffVendor_World", { WORLDHOOK_ON_AFTER_CONFIG_LOAD, WORLDHOOK_ON_UPDATE }) { }

    void OnAfterConfigLoad(bool /*reload*/) override
    {
        TofuBuffVendor::ReadConf();
    }

    void OnUpdate(uint32 diff) override
    {
        TofuBuffVendor::Update(diff);
    }
};

void AddSC_tofu_buff_vendor()
{
    new TofuBuffVendor_World();
    new npc_tofu_buff_vendor();
}
