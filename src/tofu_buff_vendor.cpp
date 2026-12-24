/*
 * wow-tofuworld-buff-vendor (deployed as mod-tofu-buff-vendor)
 *
 * The level-19 bracket's three vendors and its guide, one script (ScriptName npc_tofu_buff_vendor): Perrin Gravecamp <Twink Buffs> 900044, Victor Flagg <Twink Consumables> 900091, Pyria Dawnduel <Twink Enhancements> 900092, and Gorrin Holdfast <Twink Services> 900101, who sells no items.
 * The conf keys TofuBuffVendor.Slot1 to TofuBuffVendor.Slot28 each hold one vendor list, "Shelf|Menu label|tokens". The shelf picks the NPC that sells it: Buffs (Perrin), Consumables (Victor), or Enhancements (Pyria).
 * A vendor's greeting shows its lists in slot number order; clicking one opens it in that NPC's own vendor window. Gorrin's greeting shows "Evaluate my path in the 19 bracket." (TofuPathAdvisor of mod-racial-trait-swap, left out when that module is not built), "What's the 19 twink bracket?", "What's the best hunter pet here?", and "Can you rework the suffix on my gear?" (TofuBuffVendor.Reroll.Enable; tofu_buff_vendor_reroll.cpp).
 * Every page's npc_text is sent to the client (SMSG_NPC_TEXT_UPDATE) right before its menu, which overwrites the client's cached copy, so a text edit shows without anyone deleting Cache.
 * A token is "item", "item:price", or "item:price:rank". The price is a score in points of the item's effect (Chris, 2026-12-21): "g<points>" sells for gold, "h<points>" for honor; "0" or none keeps the item_template BuyPrice in gold; plain digits N sell for exactly N honor.
 * Gold: points x TofuBuffVendor.GoldPerPoint (x TofuBuffVendor.EnchantMultiplier when the item's use spell enchants an item permanently), at least 5g, whole gold below 20g and multiples of 5g from 20g; written into the item's in-memory ItemTemplate::BuyPrice (ObjectMgr::GetItemTemplateStoreFast), which the vendor list, the purchase, and the item query all read, so the database BuyPrice of these items is never used.
 * Honor: the gold amount before rounding x TofuBuffVendor.HonorPerGold, sold through the stock honor-only ItemExtendedCost whose amount is nearest by ratio (ItemExtendedCost.dbc; no new client data). Plain-digit honor must match an entry exactly.
 * rank R (1 to 14) hides the item, and refuses its purchase, unless the player knows vanilla PvP rank title R (CharTitles R for the Alliance, R + 14 for the Horde) or any higher rank title of either faction, since earned rank titles are kept. A list with nothing unlocked is not in the menu.
 * The core has no hook that hides single items of an in-memory list per player, so a list with locked items is sent by SendUnlockedItems, which follows WorldSession::SendListInventory (read at core 020e207) and keeps the real slot numbers, so buying works as usual. A list with nothing locked goes through the core.
 * A vendor's greeting depends on the player's highest rank title: none, rank 1, or higher (VENDORS). "{rank}" in a greeting becomes that title.
 * The lists exist only in memory: the module adds them to the core's vendor cache with ObjectMgr::AddVendorItem(..., persist = false) under list keys 900045 (Slot1) to 900064 (Slot20) and 900093 (Slot21) to 900100 (Slot28), so nothing is written to npc_vendor. Buying works because the core remembers which list the session opened (WorldSession::SetCurrentVendor in SendListInventory, read by Player::BuyItemFromVendorSlot); the rank gate runs in the PlayerScript hook OnPlayerBeforeBuyItemFromVendor, which cancels a refused purchase by setting the item to 0.
 * Threads: the conf is parsed in OnAfterConfigLoad (startup and .reload config), but the vendor cache is only changed in OnUpdate, which the world thread runs after every map thread has finished (World::Update), so no gossip handler reads the cache while it changes. Item templates and DBC stores are also loaded by then, which the startup config load is not.
 * .reload npc_vendor clears the whole vendor cache (ObjectMgr::LoadVendors); OnUpdate notices the missing lists within a second and builds them again.
 * A GM with .gm on (Player::IsGameMaster) sees and buys everything.
 * TofuBuffVendor.RankText1 to RankText14 hold what each vanilla rank unlocks; with the (item, rank) pairs they are exposed to other modules through TofuBuffVendorRanks.h (the Forever Journal's PvP tab).
 * Faction 35 gives no reputation discount.
 */

#include "Chat.h"
#include "Config.h"
#include "DBCStores.h"
#include "Creature.h"
#include "CreatureScript.h"
#include "GossipDef.h"
#include "Log.h"
#include "ObjectMgr.h"
#include "Player.h"
#include "ScriptMgr.h"
#include "ScriptedGossip.h"
#include "SpellInfo.h"
#include "SpellMgr.h"
#include "TofuBuffVendorRanks.h"
#include "tofu_buff_vendor_reroll.h"
#include "WorldPacket.h"
#include "PlayerScript.h"
#include "WorldScript.h"
#include "WorldSession.h"

// The path advisor of mod-racial-trait-swap (built into the same worldserver). Without it the vendors offer no evaluation.
#if __has_include("TofuPathAdvisor.h")
#include "TofuPathAdvisor.h"
#define TOFU_VENDOR_HAS_ADVISOR 1
#endif

#include <algorithm>
#include <cmath>
#include <iterator>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <sstream>
#include <string>
#include <vector>

namespace TofuBuffVendor
{
    constexpr uint32 MAX_SLOTS = 28;
    // The vendor list keys are two registered blocks, because 900065 to 900092 belong to other NPCs.
    constexpr uint32 FIRST_BLOCK_SLOTS = 20;           // Slot1 to Slot20
    constexpr uint32 LIST_KEY_FIRST = 900045;          // Slot1 (900045 to 900064)
    constexpr uint32 LIST_KEY_SECOND = 900093;         // Slot21 (900093 to 900100)
    constexpr uint32 MAX_ITEMS_PER_SLOT = 150;         // MAX_VENDOR_ITEMS in Creature.h: the client's SMSG_LIST_INVENTORY limit
    constexpr uint32 CHECK_INTERVAL_MS = 1000;
    constexpr char const* KEY_PREFIX = "TofuBuffVendor.Slot";
    constexpr uint32 MAX_RANK = 14;                    // vanilla PvP ranks: CharTitles 1 to 14 (Alliance), 15 to 28 (Horde)
    constexpr uint32 ACTION_BACK = 0;                  // gossip action: back to the greeting; slot actions are the slot numbers 1 to 28
    constexpr uint32 ACTION_EVALUATE = 1000;           // gossip action: the level 19 path evaluation
    constexpr uint32 ACTION_BRACKET = 1001;            // gossip action: what the 19 twink bracket is, and how to pause experience
    constexpr uint32 ACTION_PETS = 1002;               // gossip action: the list of hunter pets
    constexpr uint32 ACTION_REROLL = 1003;             // gossip action: the items whose suffix can be rerolled
    constexpr uint32 ACTION_PET_FIRST = 1100;          // gossip action: page of PET_PAGES[action - ACTION_PET_FIRST]
    constexpr uint8 BRACKET_MAX_LEVEL = 19;
    constexpr uint32 TEXT_BEYOND_BRACKET = 900096;     // npc_text of mod-racial-trait-swap: above level 19, talk to Swirl

    // The vendor list key of a slot (1 to MAX_SLOTS).
    constexpr uint32 ListKey(uint32 slot)
    {
        return slot <= FIRST_BLOCK_SLOTS ? LIST_KEY_FIRST + slot - 1 : LIST_KEY_SECOND + slot - FIRST_BLOCK_SLOTS - 1;
    }

    // Whether a vendor list key belongs to one of the slots.
    constexpr bool IsListKey(uint32 key)
    {
        return (key >= ListKey(1) && key <= ListKey(FIRST_BLOCK_SLOTS)) || (key >= ListKey(FIRST_BLOCK_SLOTS + 1) && key <= ListKey(MAX_SLOTS));
    }

    static_assert(ListKey(20) == 900064 && ListKey(21) == 900093 && ListKey(28) == 900100, "slot list keys must match registry/ids.tsv");
    static_assert(!IsListKey(900065) && !IsListKey(900092) && !IsListKey(900101), "slot list keys must not reach other NPCs");

    // One NPC: the conf shelf it sells ("" for none) and its pages (npc_text rows from the module SQL; 0 for a page it does not offer).
    struct Vendor
    {
        uint32 entry;
        char const* shelf;
        uint32 greetingText;
        uint32 unrankedText;                           // greeting without any rank title (0: greetingText)
        uint32 firstRankText;                          // greeting at rank 1 (0: greetingText)
        uint32 evaluationText;
        uint32 bracketText;
        uint32 petsText;
        bool reroll;                                   // offers the suffix reroll (when its conf switch is on)
    };

    constexpr Vendor VENDORS[] =
    {
        { 900044, "Buffs", 900067, 900226, 900227, 0, 0, 0, false }, // Perrin Gravecamp
        { 900091, "Consumables", 900207, 900228, 900229, 0, 0, 0, false }, // Victor Flagg
        { 900092, "Enhancements", 900210, 900230, 900231, 0, 0, 0, false }, // Pyria Dawnduel
        { 900101, "", 900213, 0, 0, 900214, 900215, 900216, true }, // Gorrin Holdfast <Twink Services>: no shelf, the evaluation, the bracket page, the hunter pets, and the suffix reroll
    };

    // One hunter pet family: its option in the pet list and its page (npc_text from the module SQL).
    struct PetPage
    {
        char const* label;
        uint32 text;
    };

    // In menu order.
    constexpr PetPage PET_PAGES[] =
    {
        { "Spider", 900217 },
        { "Wolf", 900218 },
        { "Bat", 900219 },
        { "Ravager", 900220 },
        { "Serpent", 900221 },
        { "Carrion bird", 900222 },
        { "Bird of prey", 900223 },
        { "Cat", 900224 },
        { "Hyena", 900225 },
    };

    Vendor const* FindVendor(uint32 entry)
    {
        for (Vendor const& vendor : VENDORS)
            if (vendor.entry == entry)
                return &vendor;
        return nullptr;
    }

    bool IsShelf(std::string const& name)
    {
        return !name.empty() && std::any_of(std::begin(VENDORS), std::end(VENDORS), [&name](Vendor const& vendor) { return name == vendor.shelf; });
    }

    // One conf token: an item and its price and rank gate.
    struct RawItem
    {
        uint32 item = 0;
        char currency = 's';                           // 's': database BuyPrice, 'g': gold from points, 'h': honor from points, 'x': exactly honor
        float points = 0.0f;                           // 'g' and 'h'
        uint32 honor = 0;                              // 'x'
        uint32 rank = 0;                               // 0: no rank gate
    };

    // The price conf keys.
    struct Rates
    {
        float goldPerPoint = 5.0f;
        float honorPerGold = 10.0f;
        float enchantMultiplier = 3.0f;
        Reroll::Settings reroll;
    };

    // One slot as written in the conf, before item validation.
    struct RawSlot
    {
        uint32 number = 0;                             // 1 to 20
        std::string shelf;                             // one of VENDORS
        std::string label;
        std::vector<RawItem> items;
    };

    // One slot as shown in the menu, after validation.
    struct Slot
    {
        uint32 number = 0;
        uint32 listKey = 0;
        std::string shelf;
        std::string label;
        uint32 itemCount = 0;
        uint32 lowestRank = 0;                         // the rank that unlocks the list's first items (0: no rank needed)
        uint32 highestRank = 0;                        // the rank that unlocks all of them
    };

    struct State
    {
        uint32 generation = 0;
        bool enable = false;
        std::vector<Slot> slots;                       // only slots with at least one valid item
        std::map<std::pair<uint32, uint32>, uint32> ranks;   // (list key, item) -> rank needed (0: no gate)
        Reroll::Settings reroll;
        std::vector<std::string> rankText;             // index 1 to 14: TofuBuffVendor.RankText<N>
    };

    std::mutex sLock;
    std::shared_ptr<State const> sLive;                // read by the gossip handlers (map threads)
    bool sPendingEnable = false;                       // written by OnAfterConfigLoad, read by OnUpdate
    std::vector<RawSlot> sPending;
    std::vector<std::string> sPendingRankText;
    std::vector<std::string> sAppliedRankText;
    Rates sPendingRates;
    Rates sAppliedRates;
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

    bool AllDigits(std::string const& t)
    {
        return !t.empty() && t.size() <= 9 && std::all_of(t.begin(), t.end(), [](char c) { return c >= '0' && c <= '9'; });
    }

    // "g4", "h25.6": a letter, then a positive decimal number.
    bool ParsePoints(std::string const& t, float& out)
    {
        if (t.size() < 2 || t.size() > 10)
            return false;
        bool dot = false;
        for (std::size_t i = 1; i < t.size(); ++i)
        {
            if (t[i] == '.' && !dot)
                dot = true;
            else if (t[i] < '0' || t[i] > '9')
                return false;
        }
        out = std::stof(t.substr(1));
        return out > 0.0f;
    }

    // "item", "item:price", or "item:price:rank"; price "0", "g<points>", "h<points>", or exact honor digits.
    bool ParseToken(uint32 number, std::string const& token, RawItem& out)
    {
        std::vector<std::string> parts;
        std::size_t start = 0;
        while (true)
        {
            std::size_t colon = token.find(':', start);
            parts.push_back(token.substr(start, colon == std::string::npos ? std::string::npos : colon - start));
            if (colon == std::string::npos)
                break;
            start = colon + 1;
        }

        bool ok = parts.size() <= 3 && AllDigits(parts[0]) && (parts.size() < 3 || AllDigits(parts[2]));
        if (ok && parts.size() > 1)
        {
            std::string const& price = parts[1];
            if (AllDigits(price))
            {
                out.honor = uint32(std::stoul(price));
                out.currency = out.honor ? 'x' : 's';
            }
            else if ((price[0] == 'g' || price[0] == 'h') && ParsePoints(price, out.points))
                out.currency = price[0];
            else
                ok = false;
        }

        if (!ok)
        {
            LOG_ERROR("module", "mod-tofu-buff-vendor: {}{}: '{}' is not item, item:price, or item:price:rank (price 0, g<points>, h<points>, or exact honor); skipped.", KEY_PREFIX, number, token);
            return false;
        }

        out.item = uint32(std::stoul(parts[0]));
        out.rank = parts.size() > 2 ? uint32(std::stoul(parts[2])) : 0;

        if (out.rank > MAX_RANK)
        {
            LOG_ERROR("module", "mod-tofu-buff-vendor: {}{}: '{}' asks for rank {}; ranks go from 1 to {}. Skipped.", KEY_PREFIX, number, token, out.rank, MAX_RANK);
            return false;
        }

        return true;
    }

    // "Buffs|Scrolls|1477:0:3 900108:200:9". Spaces and commas both separate tokens.
    RawSlot ParseSlot(uint32 number, std::string const& value)
    {
        RawSlot slot;
        slot.number = number;

        std::size_t bar = value.rfind('|');
        if (bar == std::string::npos)
        {
            if (!Trim(value).empty())
                LOG_ERROR("module", "mod-tofu-buff-vendor: {}{} is not Shelf|Menu label|items; the slot is ignored.", KEY_PREFIX, number);
            return slot;
        }

        std::string head = value.substr(0, bar);
        std::size_t first = head.find('|');
        if (first == std::string::npos)
            slot.label = Trim(head);
        else
        {
            slot.shelf = Trim(head.substr(0, first));
            slot.label = Trim(head.substr(first + 1));
        }

        std::string list = value.substr(bar + 1);
        std::replace(list.begin(), list.end(), ',', ' ');

        std::istringstream in(list);
        std::string token;
        while (in >> token)
        {
            RawItem item;
            if (ParseToken(number, token, item))
                slot.items.push_back(item);
        }

        if (slot.label.empty() && !slot.items.empty())
        {
            LOG_ERROR("module", "mod-tofu-buff-vendor: {}{} has items but no menu label; the slot is ignored.", KEY_PREFIX, number);
            slot.items.clear();
        }

        if (!slot.items.empty() && !IsShelf(slot.shelf))
        {
            LOG_ERROR("module", "mod-tofu-buff-vendor: {}{}: shelf '{}' is not Buffs, Consumables, or Enhancements; the slot is ignored.", KEY_PREFIX, number, slot.shelf);
            slot.items.clear();
        }

        return slot;
    }

    // Every stock ItemExtendedCost entry that costs honor points and nothing else: honor amount -> lowest entry ID. World thread only.
    std::map<uint32, uint32> const& HonorCosts()
    {
        static std::map<uint32, uint32> costs;
        if (!costs.empty())
            return costs;

        for (uint32 i = 0; i < sItemExtendedCostStore.GetNumRows(); ++i)
        {
            ItemExtendedCostEntry const* cost = sItemExtendedCostStore.LookupEntry(i);
            if (!cost || !cost->reqhonorpoints || cost->reqarenapoints || cost->reqarenaslot || cost->reqpersonalarenarating)
                continue;

            bool items = false;
            for (uint32 k = 0; k < MAX_ITEM_EXTENDED_COST_REQUIREMENTS; ++k)
                if (cost->reqitem[k] || cost->reqitemcount[k])
                    items = true;

            if (!items)
                costs.emplace(cost->reqhonorpoints, cost->ID);   // the store is read in ID order, so the first entry of an amount is kept
        }

        return costs;
    }

    // The honor-only entry that costs exactly this many honor points, or 0.
    uint32 FindHonorCost(uint32 honor)
    {
        auto it = HonorCosts().find(honor);
        return it == HonorCosts().end() ? 0 : it->second;
    }

    // The honor-only entry whose amount is nearest to honor by ratio (the higher one on a tie), and its amount.
    std::pair<uint32, uint32> NearestHonorCost(float honor)
    {
        std::pair<uint32, uint32> best{ 0, 0 };
        float bestRatio = 0.0f;
        for (auto const& [amount, id] : HonorCosts())
        {
            float a = float(amount);
            float ratio = a > honor ? a / honor : honor / a;
            if (!best.first || ratio <= bestRatio)
            {
                best = { id, amount };
                bestRatio = ratio;
            }
        }
        return best;
    }

    // Gold from points, in copper: at least 5g, whole gold below 20g, multiples of 5g from 20g.
    uint32 RoundGold(float gold)
    {
        float g = std::max(gold, 5.0f);
        uint32 whole = g < 20.0f ? uint32(std::lround(g)) : uint32(5 * std::lround(g / 5.0f));
        return whole * 10000;
    }

    // Whether the item's use spell enchants an item permanently (an enchant scroll, kit, chain, spike, or scope).
    bool IsPermanentEnchant(ItemTemplate const* proto)
    {
        for (_Spell const& spell : proto->Spells)
            if (spell.SpellId && spell.SpellTrigger == ITEM_SPELLTRIGGER_ON_USE)
                if (SpellInfo const* info = sSpellMgr->GetSpellInfo(spell.SpellId))
                    if (info->HasEffect(SPELL_EFFECT_ENCHANT_ITEM))
                        return true;
        return false;
    }

    // A positive conf number, or its default with a log line.
    float ReadRate(char const* key, float def)
    {
        float v = sConfigMgr->GetOption<float>(key, def, false);
        if (v > 0.0f)
            return v;
        LOG_ERROR("module", "mod-tofu-buff-vendor: {} must be above 0; using {}.", key, def);
        return def;
    }

    // A whole conf number from min up, or its default with a log line.
    uint32 ReadWhole(char const* key, uint32 def, int32 min)
    {
        int32 v = sConfigMgr->GetOption<int32>(key, int32(def), false);
        if (v >= min)
            return uint32(v);
        LOG_ERROR("module", "mod-tofu-buff-vendor: {} must be at least {}; using {}.", key, min, def);
        return def;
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

        std::vector<std::string> rankText(MAX_RANK + 1);
        for (uint32 r = 1; r <= MAX_RANK; ++r)
            rankText[r] = Trim(sConfigMgr->GetOption<std::string>("TofuBuffVendor.RankText" + std::to_string(r), "", false));

        Rates rates;
        rates.goldPerPoint = ReadRate("TofuBuffVendor.GoldPerPoint", 5.0f);
        rates.honorPerGold = ReadRate("TofuBuffVendor.HonorPerGold", 10.0f);
        rates.enchantMultiplier = ReadRate("TofuBuffVendor.EnchantMultiplier", 3.0f);
        rates.reroll.enable = sConfigMgr->GetOption<bool>("TofuBuffVendor.Reroll.Enable", false, false);
        rates.reroll.multiplier = ReadWhole("TofuBuffVendor.Reroll.PriceMultiplier", 300, 1);
        rates.reroll.step = ReadWhole("TofuBuffVendor.Reroll.PriceStep", 50, 0);

        std::lock_guard<std::mutex> guard(sLock);
        sPendingEnable = enable;
        sPending = std::move(slots);
        sPendingRankText = std::move(rankText);
        sPendingRates = rates;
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
    void Apply(bool enable, std::vector<RawSlot> const& raw, std::vector<std::string> const& rankText, Rates const& rates, bool rebuild)
    {
        for (uint32 n = 1; n <= MAX_SLOTS; ++n)
            ClearListKey(ListKey(n));

        auto state = std::make_shared<State>();
        state->enable = enable;
        state->rankText = rankText;
        state->reroll = rates.reroll;
        uint32 total = 0;
        std::map<uint32, uint32> goldSet;              // item -> copper set in this apply
        std::vector<ItemTemplate*> const& templates = *sObjectMgr->GetItemTemplateStoreFast();

        for (RawSlot const& rs : raw)
        {
            uint32 key = ListKey(rs.number);
            std::set<uint32> seen;
            uint32 count = 0;
            uint32 lowestRank = MAX_RANK;
            uint32 highestRank = 0;

            for (RawItem const& ri : rs.items)
            {
                uint32 id = ri.item;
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

                ItemTemplate const* proto = sObjectMgr->GetItemTemplate(id);
                float mult = (ri.currency == 'g' || ri.currency == 'h') && IsPermanentEnchant(proto) ? rates.enchantMultiplier : 1.0f;
                float gold = ri.points * rates.goldPerPoint * mult;

                uint32 extendedCost = 0;
                if (ri.currency == 's' && !proto->BuyPrice)
                {
                    if (!rebuild)
                        LOG_ERROR("module", "mod-tofu-buff-vendor: {}{} ({}): item {} has no price (database BuyPrice 0 and no g or h token); skipped.", KEY_PREFIX, rs.number, rs.label, id);
                    continue;
                }
                else if (ri.currency == 'x')
                {
                    extendedCost = FindHonorCost(ri.honor);
                    if (!extendedCost)
                    {
                        if (!rebuild)
                            LOG_ERROR("module", "mod-tofu-buff-vendor: {}{} ({}): item {}: no honor-only ItemExtendedCost costs exactly {} honor; skipped.", KEY_PREFIX, rs.number, rs.label, id, ri.honor);
                        continue;
                    }
                }
                else if (ri.currency == 'h')
                {
                    extendedCost = NearestHonorCost(gold * rates.honorPerGold).first;
                    if (!extendedCost)
                        continue;   // no honor-only entry at all: cannot happen with stock DBC data
                }
                else if (ri.currency == 'g')
                {
                    uint32 copper = RoundGold(gold);
                    auto [it, added] = goldSet.emplace(id, copper);
                    if (!added && it->second != copper)
                    {
                        if (!rebuild)
                            LOG_ERROR("module", "mod-tofu-buff-vendor: {}{} ({}): item {} has another gold price in an earlier slot; the earlier one is kept.", KEY_PREFIX, rs.number, rs.label, id);
                    }
                    else if (copper < proto->SellPrice)
                    {
                        if (!rebuild)
                            LOG_ERROR("module", "mod-tofu-buff-vendor: {}{} ({}): item {} would cost {} copper, less than its sell price {}; skipped.", KEY_PREFIX, rs.number, rs.label, id, copper, proto->SellPrice);
                        goldSet.erase(it);
                        continue;
                    }
                    else if (id < templates.size() && templates[id])
                        templates[id]->BuyPrice = copper;
                }

                sObjectMgr->AddVendorItem(key, id, 0, 0, extendedCost, false);
                state->ranks[{ key, id }] = ri.rank;
                lowestRank = std::min(lowestRank, ri.rank);
                highestRank = std::max(highestRank, ri.rank);
                ++count;
            }

            if (count)
            {
                Slot slot;
                slot.number = rs.number;
                slot.listKey = key;
                slot.shelf = rs.shelf;
                slot.label = rs.label;
                slot.itemCount = count;
                slot.lowestRank = lowestRank;
                slot.highestRank = highestRank;
                state->slots.push_back(slot);
                total += count;
            }
        }

        std::lock_guard<std::mutex> guard(sLock);
        state->generation = ++sGeneration;
        sLive = state;
        sApplied = raw;
        sAppliedRankText = rankText;
        sAppliedRates = rates;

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

        Reroll::CheckDailyReset();

        bool dirty;
        bool enable = false;
        std::vector<RawSlot> raw;
        std::vector<std::string> rankText;
        Rates rates;
        std::shared_ptr<State const> live;
        {
            std::lock_guard<std::mutex> guard(sLock);
            dirty = sDirty;
            if (dirty)
            {
                enable = sPendingEnable;
                raw = sPending;
                rankText = sPendingRankText;
                rates = sPendingRates;
                sDirty = false;
            }
            else
            {
                live = sLive;
                if (live)
                {
                    enable = live->enable;
                    raw = sApplied;
                    rankText = sAppliedRankText;
                    rates = sAppliedRates;
                }
            }
        }

        if (dirty)
        {
            Apply(enable, raw, rankText, rates, false);
            return;
        }

        if (!live)
            return;

        for (Slot const& slot : live->slots)
        {
            if (!sObjectMgr->GetNpcVendorItemList(slot.listKey))
            {
                Apply(enable, raw, rankText, rates, true);
                return;
            }
        }
    }

    // The highest vanilla PvP rank title the player knows, of either faction (0: none).
    uint32 HeldRank(Player* player)
    {
        for (uint32 rank = MAX_RANK; rank; --rank)
            for (uint32 id : { rank, rank + MAX_RANK })
                if (CharTitlesEntry const* title = sCharTitlesStore.LookupEntry(id))
                    if (player->HasTitle(title))
                        return rank;
        return 0;
    }

    // The rank the vendors treat the player as: the highest title, or everything for a GM with .gm on (Chris, 2026-12-21).
    uint32 UnlockedRank(Player* player)
    {
        return player->IsGameMaster() ? MAX_RANK : HeldRank(player);
    }

    // The rank's title for the player's team and gender, without the character name.
    std::string RankTitleName(Player* player, uint32 rank)
    {
        uint32 id = player->GetTeamId() == TEAM_HORDE ? rank + MAX_RANK : rank;
        CharTitlesEntry const* title = sCharTitlesStore.LookupEntry(id);
        if (!title)
            return "Rank " + std::to_string(rank);
        LocaleConstant locale = player->GetSession()->GetSessionDbcLocale();
        char const* name = player->getGender() == GENDER_FEMALE ? title->nameFemale[locale] : title->nameMale[locale];
        if (!name || !*name)
            name = title->nameMale[LOCALE_enUS];
        std::string text(name ? name : "");
        // CharTitles names hold a "%s" for the character name ("Private %s").
        std::size_t pos = text.find("%s");
        if (pos != std::string::npos)
            text.erase(pos, 2);
        return Trim(text);
    }

    // Sends one npc_text row to the client, as WorldSession::HandleNpcTextQueryOpcode does for a row with no BroadcastText or locale rows (these have neither), so the client's cached copy is replaced. token becomes value.
    void PushText(Player* player, uint32 textId, std::string const& value, char const* token)
    {
        GossipText const* gossip = sObjectMgr->GetGossipText(textId);
        if (!gossip)
            return;

        auto fill = [&value, token](std::string text)
        {
            for (std::size_t pos = text.find(token); pos != std::string::npos; pos = text.find(token, pos + value.size()))
                text.replace(pos, std::char_traits<char>::length(token), value);
            return text;
        };

        WorldPacket data(SMSG_NPC_TEXT_UPDATE, 100 + gossip->Options[0].Text_0.size() * 2);
        data << textId;
        for (uint8 i = 0; i < MAX_GOSSIP_TEXT_OPTIONS; ++i)
        {
            GossipTextOption const& option = gossip->Options[i];
            data << option.Probability;
            data << fill(option.Text_0.empty() ? option.Text_1 : option.Text_0);
            data << fill(option.Text_1.empty() ? option.Text_0 : option.Text_1);
            data << option.Language;
            for (uint8 j = 0; j < MAX_GOSSIP_TEXT_EMOTES; ++j)
            {
                data << option.Emotes[j]._Delay;
                data << option.Emotes[j]._Emote;
            }
        }
        player->GetSession()->SendPacket(&data);
    }

    // The vendor's greeting for the player's highest rank title. A GM with .gm on gets the usual one.
    uint32 GreetingFor(Player* player, Vendor const& vendor)
    {
        uint32 rank = UnlockedRank(player);
        uint32 text = rank == 0 ? vendor.unrankedText : rank == 1 ? vendor.firstRankText : 0;
        return text && sObjectMgr->GetGossipText(text) ? text : vendor.greetingText;
    }

    // The greeting: the NPC's lists the player has unlocked in slot number order, then the evaluation, the bracket page, the hunter pets, and the suffix reroll when the NPC offers them.
    void SendMainMenu(Player* player, Creature* creature, State const& state, Vendor const& vendor)
    {
        ClearGossipMenuFor(player);

        uint32 rank = UnlockedRank(player);
        std::vector<Slot const*> unlocked;
        for (Slot const& slot : state.slots)
            if (slot.shelf == vendor.shelf && slot.lowestRank <= rank)
                unlocked.push_back(&slot);

        // The client clicks a menu's only option by itself unless it has the chat icon (GossipFrame.lua), which would skip the greeting.
        GossipOptionIcon icon = unlocked.size() == 1 ? GOSSIP_ICON_CHAT : GOSSIP_ICON_VENDOR;
        for (Slot const* slot : unlocked)
            AddGossipItemFor(player, icon, slot->label, state.generation, slot->number);
#ifdef TOFU_VENDOR_HAS_ADVISOR
        if (vendor.evaluationText)
            AddGossipItemFor(player, GOSSIP_ICON_CHAT, "Evaluate my path in the 19 bracket.", state.generation, ACTION_EVALUATE);
#endif
        if (vendor.bracketText)
            AddGossipItemFor(player, GOSSIP_ICON_CHAT, "What's the 19 twink bracket?", state.generation, ACTION_BRACKET);
        if (vendor.petsText)
            AddGossipItemFor(player, GOSSIP_ICON_CHAT, "What's the best hunter pet here?", state.generation, ACTION_PETS);
        if (vendor.reroll && state.reroll.enable)
            AddGossipItemFor(player, GOSSIP_ICON_MONEY_BAG, "Can you rework the suffix on my gear?", state.generation, ACTION_REROLL);

        uint32 greeting = GreetingFor(player, vendor);
        PushText(player, greeting, RankTitleName(player, std::max<uint32>(rank, 1)));
        SendGossipMenuFor(player, greeting, creature->GetGUID());
    }

    // A page of text with only Back, which leads to backAction (the greeting unless given).
    void SendTextPage(Player* player, Creature* creature, State const& state, uint32 text, uint32 backAction = ACTION_BACK)
    {
        ClearGossipMenuFor(player);
        AddGossipItemFor(player, GOSSIP_ICON_CHAT, "Back", state.generation, backAction);
        PushText(player, text);
        SendGossipMenuFor(player, text, creature->GetGUID());
    }

    // The hunter pets: one option per PET_PAGES entry, then Back to the greeting.
    void SendPetMenu(Player* player, Creature* creature, State const& state, uint32 text)
    {
        ClearGossipMenuFor(player);
        uint32 action = ACTION_PET_FIRST;
        for (PetPage const& page : PET_PAGES)
            AddGossipItemFor(player, GOSSIP_ICON_CHAT, page.label, state.generation, action++);
        AddGossipItemFor(player, GOSSIP_ICON_CHAT, "Back", state.generation, ACTION_BACK);
        PushText(player, text);
        SendGossipMenuFor(player, text, creature->GetGUID());
    }

#ifdef TOFU_VENDOR_HAS_ADVISOR
    // The advisor's pages in this NPC's words. Its Back option comes back as (GOSSIP_SENDER_MAIN, ACTION_BACK). Fields are set by name, so the others stay 0 (no retraining here).
    TofuPathAdvisor::Voice VoiceOf(Vendor const& vendor)
    {
        TofuPathAdvisor::Voice voice{};
        voice.evaluationText = vendor.evaluationText;
        voice.backAction = ACTION_BACK;
        return voice;
    }
#endif

    // Opens a list with only the items the player's rank unlocks: WorldSession::SendListInventory for these lists (no stock limits, conditions, or faction discount), leaving out the locked items. The slot numbers stay those of the full list, which Player::BuyItemFromVendorSlot checks.
    void SendUnlockedItems(Player* player, Creature* creature, State const& state, Slot const& slot, uint32 rank)
    {
        WorldSession* session = player->GetSession();
        uint32 key = slot.listKey;
        sScriptMgr->OnPlayerSendListInventory(player, creature->GetGUID(), key);

        Creature* vendor = player->GetNPCIfCanInteractWith(creature->GetGUID(), UNIT_NPC_FLAG_VENDOR);
        VendorItemData const* list = sObjectMgr->GetNpcVendorItemList(slot.listKey);
        if (!vendor || !list)
        {
            player->SendSellError(SELL_ERR_CANT_FIND_VENDOR, nullptr, ObjectGuid::Empty, 0);
            return;
        }

        if (player->HasUnitState(UNIT_STATE_DIED))
            player->RemoveAurasByType(SPELL_AURA_FEIGN_DEATH);

        vendor->PauseMovementForInteraction();
        session->SetCurrentVendor(slot.listKey);

        WorldPacket data(SMSG_LIST_INVENTORY, 8 + 1 + list->GetItemCount() * 8 * 4);
        data << vendor->GetGUID();
        std::size_t countPos = data.wpos();
        uint8 count = 0;
        data << count;

        for (uint32 i = 0; i < list->GetItemCount(); ++i)
        {
            VendorItem const* item = list->GetItem(i);
            ItemTemplate const* proto = item ? sObjectMgr->GetItemTemplate(item->item) : nullptr;
            if (!proto)
                continue;

            auto it = state.ranks.find({ slot.listKey, item->item });
            if (it != state.ranks.end() && it->second > rank)
                continue;

            // As the core: another class's Bind on Pickup items are not listed.
            if (!(proto->AllowableClass & player->getClassMask()) && proto->Bonding == BIND_WHEN_PICKED_UP && !player->IsGameMaster())
                continue;

            // As the core: nor are the other faction's.
            if (!player->IsGameMaster() && proto->HasFlag2(player->GetTeamId() == TEAM_ALLIANCE ? ITEM_FLAG2_FACTION_HORDE : ITEM_FLAG2_FACTION_ALLIANCE))
                continue;

            data << uint32(i + 1);                     // the client counts slots from 1
            data << uint32(item->item);
            data << uint32(proto->DisplayInfoID);
            data << int32(-1);                         // unlimited stock
            data << uint32(item->IsGoldRequired(proto) ? proto->BuyPrice : 0);
            data << uint32(proto->MaxDurability);
            data << uint32(proto->BuyCount);
            data << uint32(item->ExtendedCost);
            ++count;
        }

        if (count)
            data.put<uint8>(countPos, count);
        else
            data << uint8(0);                          // "Vendor has no inventory"
        session->SendPacket(&data);
    }

    // Called from the PlayerScript hook; item = 0 cancels the purchase.
    void CheckPurchase(Player* player, ObjectGuid vendorGuid, uint32& item)
    {
        uint32 key = player->GetSession()->GetCurrentVendor();
        if (!IsListKey(key))
            return;

        auto state = GetLive();
        if (!state)
            return;

        auto it = state->ranks.find({ key, item });
        if (it == state->ranks.end() || it->second <= UnlockedRank(player))
            return;

        Creature* vendor = player->GetMap()->GetCreature(vendorGuid);
        player->SendBuyError(BUY_ERR_RANK_REQUIRE, vendor, item, 0);
        ChatHandler(player->GetSession()).PSendSysMessage("{} sells this only to holders of the {} (rank {}) title or a higher rank.", vendor ? vendor->GetName() : "This vendor", RankTitleName(player, it->second), it->second);
        item = 0;
    }
}

std::string TofuBuffVendor::RankUnlockText(uint8 rank)
{
    auto state = GetLive();
    if (!state || !state->enable || rank < 1 || rank > MAX_RANK || state->rankText.size() <= rank)
        return "";
    return state->rankText[rank];
}

std::vector<std::pair<uint32, uint8>> TofuBuffVendor::ItemRanks()
{
    std::vector<std::pair<uint32, uint8>> out;
    auto state = GetLive();
    if (!state || !state->enable)
        return out;

    std::map<uint32, uint32> lowest;
    for (auto const& [key, rank] : state->ranks)
    {
        auto it = lowest.find(key.second);
        if (it == lowest.end() || rank < it->second)
            lowest[key.second] = rank;
    }

    for (auto const& [item, rank] : lowest)
        out.emplace_back(item, uint8(rank));
    return out;
}

class npc_tofu_buff_vendor : public CreatureScript
{
public:
    npc_tofu_buff_vendor() : CreatureScript("npc_tofu_buff_vendor") { }

    bool OnGossipHello(Player* player, Creature* creature) override
    {
        auto state = TofuBuffVendor::GetLive();
        TofuBuffVendor::Vendor const* vendor = TofuBuffVendor::FindVendor(creature->GetEntry());
        if (!state || !state->enable || !vendor)
            return false;   // core default gossip

        player->TalkedToCreature(creature->GetEntry(), creature->GetGUID());
        TofuBuffVendor::SendMainMenu(player, creature, *state, *vendor);
        return true;
    }

    bool OnGossipSelect(Player* player, Creature* creature, uint32 sender, uint32 action) override
    {
        using namespace TofuBuffVendor;

        auto state = GetLive();
        Vendor const* vendor = FindVendor(creature->GetEntry());
        if (!state || !state->enable || !vendor)
        {
            CloseGossipMenuFor(player);
            return true;
        }

#ifdef TOFU_VENDOR_HAS_ADVISOR
        if (sender == TofuPathAdvisor::GOSSIP_SENDER_ADVISOR)
            return TofuPathAdvisor::HandleSelect(player, creature, action, VoiceOf(*vendor));
#endif

        if (Reroll::IsSender(sender))
        {
            if (vendor->reroll && state->reroll.enable && Reroll::IsCurrent(sender, state->generation))
                Reroll::HandleSelect(player, creature, state->generation, state->reroll, sender, action);
            else
                SendMainMenu(player, creature, *state, *vendor);
            return true;
        }

        // A menu opened before a .reload config carries the old generation; show the current menu instead.
        if (sender != state->generation || action == ACTION_BACK)
        {
            SendMainMenu(player, creature, *state, *vendor);
            return true;
        }

        if (action == ACTION_BRACKET && vendor->bracketText)
        {
            SendTextPage(player, creature, *state, vendor->bracketText);
            return true;
        }

        if (action == ACTION_PETS && vendor->petsText)
        {
            SendPetMenu(player, creature, *state, vendor->petsText);
            return true;
        }

        if (action == ACTION_REROLL && vendor->reroll && state->reroll.enable)
        {
            Reroll::ShowItems(player, creature, state->generation, state->reroll);
            return true;
        }

        if (vendor->petsText && action >= ACTION_PET_FIRST && action < ACTION_PET_FIRST + std::size(PET_PAGES))
        {
            SendTextPage(player, creature, *state, PET_PAGES[action - ACTION_PET_FIRST].text, ACTION_PETS);
            return true;
        }

#ifdef TOFU_VENDOR_HAS_ADVISOR
        if (action == ACTION_EVALUATE && vendor->evaluationText)
        {
            if (player->GetLevel() > BRACKET_MAX_LEVEL)
                SendTextPage(player, creature, *state, TEXT_BEYOND_BRACKET);
            else
            {
                PushText(player, vendor->evaluationText);
                TofuPathAdvisor::ShowEvaluation(player, creature, TofuPathAdvisor::DOMAIN_PVP_19, VoiceOf(*vendor));
            }
            return true;
        }
#endif

        CloseGossipMenuFor(player);

        uint32 rank = UnlockedRank(player);
        for (Slot const& slot : state->slots)
        {
            if (slot.number != action || slot.shelf != vendor->shelf || slot.lowestRank > rank)
                continue;

            if (!sObjectMgr->GetNpcVendorItemList(slot.listKey))
            {
                ChatHandler(player->GetSession()).PSendSysMessage("{} is restocking. Try again in a moment.", creature->GetName());
                return true;
            }

            if (rank >= slot.highestRank)
                player->GetSession()->SendListInventory(creature->GetGUID(), slot.listKey);
            else
                SendUnlockedItems(player, creature, *state, slot, rank);
            return true;
        }

        return true;
    }
};

class TofuBuffVendor_World : public WorldScript
{
public:
    TofuBuffVendor_World() : WorldScript("TofuBuffVendor_World", { WORLDHOOK_ON_AFTER_CONFIG_LOAD, WORLDHOOK_ON_LOAD_CUSTOM_DATABASE_TABLE, WORLDHOOK_ON_STARTUP, WORLDHOOK_ON_UPDATE }) { }

    void OnAfterConfigLoad(bool /*reload*/) override
    {
        TofuBuffVendor::ReadConf();
    }

    void OnLoadCustomDatabaseTable() override
    {
        TofuBuffVendor::Reroll::LoadCounts();
    }

    void OnStartup() override
    {
        TofuBuffVendor::Reroll::LoadPools();
        TofuBuffVendor::Reroll::WatchDailyReset();
    }

    void OnUpdate(uint32 diff) override
    {
        TofuBuffVendor::Update(diff);
    }
};

class TofuBuffVendor_Player : public PlayerScript
{
public:
    TofuBuffVendor_Player() : PlayerScript("TofuBuffVendor_Player", { PLAYERHOOK_ON_BEFORE_BUY_ITEM_FROM_VENDOR, PLAYERHOOK_ON_DELETE_FROM_DB }) { }

    void OnPlayerDeleteFromDB(CharacterDatabaseTransaction trans, uint32 guid) override
    {
        TofuBuffVendor::Reroll::Forget(trans, guid);
    }

    void OnPlayerBeforeBuyItemFromVendor(Player* player, ObjectGuid vendorguid, uint32 /*vendorslot*/, uint32& item, uint8 /*count*/, uint8 /*bag*/, uint8 /*slot*/) override
    {
        TofuBuffVendor::CheckPurchase(player, vendorguid, item);
    }
};

void AddSC_tofu_buff_vendor()
{
    new TofuBuffVendor_World();
    new TofuBuffVendor_Player();
    new npc_tofu_buff_vendor();
}
