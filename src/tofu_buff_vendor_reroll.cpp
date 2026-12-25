/*
 * wow-tofuworld-buff-vendor: Gorrin Holdfast <Twink Services> rerolls the random suffix of an item for gold (Chris, 2026-12-23).
 *
 * Any character of any level, any weapon or armor in the bags (not equipped) that has a random suffix ("of the Monkey") and a vendor sell price.
 * Price: sell price x (TofuBuffVendor.Reroll.PriceMultiplier + TofuBuffVendor.Reroll.PriceStep x rerolls the character has done today, on any item): x300, x350, x400, and so on.
 * The counts are cleared when the core resets the daily quests (World::ResetDailyQuests, 6:00 server time; it has no script hook, so CheckDailyReset watches World::GetNextDailyQuestsResetTime). Suffix and binding stay.
 * The roll uses the item's stock chances (item_enchantment_template, read as GetItemEnchantMod reads it), leaving out the roll the item has now, so a reroll always changes it.
 * The first reroll makes the item soulbound. Enchants and gems are kept: a random suffix lives in ITEM_FIELD_RANDOM_PROPERTIES_ID and enchantment slots 7 to 11 (Item::SetItemRandomProperties), all public update fields, so the client gets the change at once.
 * Only items in the bags: an equipped item's suffix stats are applied to the player, and changing them there would leave the old stats behind.
 * The count per character is in acore_characters.tofu_character_reroll and in memory, written in the same transaction as the item and the gold.
 * Threads: gossip runs on map threads, so the counts are behind a mutex. The pools are written once at startup and only read after that.
 *
 * Gossip encoding: action = the item's GUID counter; sender = REROLL_FLAG | operation (3 bits) | page (5 bits) | conf generation (22 bits).
 */

#include "tofu_buff_vendor_reroll.h"
#include "TofuBuffVendorRanks.h"

#include "Bag.h"
#include "Chat.h"
#include "Creature.h"
#include "DBCStores.h"
#include "DatabaseEnv.h"
#include "GameTime.h"
#include "GossipDef.h"
#include "Item.h"
#include "Log.h"
#include "ObjectMgr.h"
#include "Player.h"
#include "Random.h"
#include "ScriptedGossip.h"
#include "SharedDefines.h"
#include "World.h"
#include "WorldSession.h"

#include <algorithm>
#include <cstdio>
#include <mutex>
#include <unordered_map>
#include <vector>

namespace TofuBuffVendor::Reroll
{
    constexpr uint32 TEXT_ITEMS = 900242;              // npc_text: the item list; {body} = a note
    constexpr uint32 TEXT_ITEM = 900243;               // npc_text: one item; {body} = its suffix and price
    constexpr uint32 TEXT_ODDS = 900244;               // npc_text: what it can become; {body} = one page of rolls
    constexpr char const* BODY = "{body}";

    constexpr uint32 REROLL_FLAG = 0x40000000;
    constexpr uint32 GENERATION_MASK = 0x003FFFFF;
    constexpr uint32 MAX_PAGE = 31;
    constexpr uint32 ITEMS_PER_PAGE = 20;              // the client and GossipMenu hold at most 32 options
    constexpr uint32 ROLLS_PER_PAGE = 12;

    enum Operation : uint32
    {
        OP_LIST = 0,                                   // page of the item list
        OP_ITEM = 1,                                   // one item's page
        OP_ROLL = 2,                                   // reroll it
        OP_ODDS = 3,                                   // page of what it can become
    };

    // One possible roll: the ItemRandomProperties or ItemRandomSuffix ID and its stock chance in percent.
    struct Roll
    {
        uint32 id = 0;
        float chance = 0.0f;
    };

    std::unordered_map<uint32, std::vector<Roll>> sPools;   // item_enchantment_template entry -> rolls
    std::mutex sCountLock;
    std::unordered_map<uint32, uint32> sCounts;             // character GUID counter -> rerolls since the last daily reset
    Seconds sNextReset = 0s;                                // World::GetNextDailyQuestsResetTime as last seen; world thread only

    uint32 Sender(Operation op, uint32 page, uint32 generation)
    {
        return REROLL_FLAG | (uint32(op) << 27) | (std::min(page, MAX_PAGE) << 22) | (generation & GENERATION_MASK);
    }

    bool IsSender(uint32 sender)
    {
        return (sender & 0xC0000000) == REROLL_FLAG;
    }

    bool IsCurrent(uint32 sender, uint32 generation)
    {
        return (sender & GENERATION_MASK) == (generation & GENERATION_MASK);
    }

    void LoadCounts()
    {
        CharacterDatabase.DirectExecute("DELETE r FROM `tofu_character_reroll` r LEFT JOIN `characters` c ON c.`guid` = r.`guid` WHERE c.`guid` IS NULL");

        std::lock_guard<std::mutex> guard(sCountLock);
        sCounts.clear();
        if (QueryResult result = CharacterDatabase.Query("SELECT `guid`, `rerolls` FROM `tofu_character_reroll`"))
        {
            do
            {
                Field* fields = result->Fetch();
                sCounts[fields[0].Get<uint32>()] = fields[1].Get<uint32>();
            } while (result->NextRow());
        }
        LOG_INFO("module", "mod-tofu-buff-vendor: loaded the reroll counts of {} character(s).", uint32(sCounts.size()));
    }

    void LoadPools()
    {
        sPools.clear();
        std::unordered_map<uint32, float> sums;

        // The same query and filter as LoadRandomEnchantmentsTable. GetItemEnchantMod walks the rows in this order against a roll of 0 to 100, so what lies past 100 is never rolled.
        if (QueryResult result = WorldDatabase.Query("SELECT entry, ench, chance FROM item_enchantment_template"))
        {
            do
            {
                Field* fields = result->Fetch();
                uint32 entry = fields[0].Get<uint32>();
                float chance = fields[2].Get<float>();
                if (chance <= 0.000001f || chance > 100.0f)
                    continue;

                float& sum = sums[entry];
                float left = std::min(chance, 100.0f - sum);
                sum += chance;
                if (left > 0.0f)
                    sPools[entry].push_back({ fields[1].Get<uint32>(), left });
            } while (result->NextRow());
        }
        LOG_INFO("module", "mod-tofu-buff-vendor: loaded {} random suffix pool(s) for the reroll.", uint32(sPools.size()));
    }

    void WatchDailyReset()
    {
        sNextReset = sWorld->GetNextDailyQuestsResetTime();
    }

    void CheckDailyReset()
    {
        Seconds next = sWorld->GetNextDailyQuestsResetTime();
        if (next == sNextReset)
            return;
        sNextReset = next;

        std::size_t cleared;
        {
            std::lock_guard<std::mutex> guard(sCountLock);
            cleared = sCounts.size();
            sCounts.clear();
        }
        CharacterDatabase.Execute("DELETE FROM `tofu_character_reroll`");
        LOG_INFO("module", "mod-tofu-buff-vendor: daily reset, cleared the reroll counts of {} character(s).", uint32(cleared));
    }

    void Forget(CharacterDatabaseTransaction trans, uint32 guid)
    {
        {
            std::lock_guard<std::mutex> guard(sCountLock);
            sCounts.erase(guid);
        }
        trans->Append("DELETE FROM `tofu_character_reroll` WHERE `guid` = {}", guid);
    }

    uint32 CountOf(Player const* player)
    {
        std::lock_guard<std::mutex> guard(sCountLock);
        auto it = sCounts.find(player->GetGUID().GetCounter());
        return it == sCounts.end() ? 0 : it->second;
    }

    // The signed random property ID a roll gives this item: positive for RandomProperty items, negative for RandomSuffix items, as Item::GenerateItemRandomPropertyId.
    int32 SignedId(ItemTemplate const* proto, uint32 id)
    {
        return proto->RandomProperty > 0 ? int32(id) : -int32(id);
    }

    bool Exists(int32 id)
    {
        return id > 0 ? sItemRandomPropertiesStore.LookupEntry(id) != nullptr : sItemRandomSuffixStore.LookupEntry(-id) != nullptr;
    }

    // What the item can become: its stock rolls without the one it has now. Chances keep their stock weights.
    std::vector<Roll> RollsFor(Item const* item)
    {
        std::vector<Roll> rolls;
        ItemTemplate const* proto = item->GetTemplate();
        int32 entry = proto->RandomProperty > 0 ? proto->RandomProperty : int32(proto->RandomSuffix);
        if (entry <= 0)
            return rolls;

        auto it = sPools.find(uint32(entry));
        if (it == sPools.end())
            return rolls;

        for (Roll const& roll : it->second)
        {
            int32 id = SignedId(proto, roll.id);
            if (id != item->GetItemRandomPropertyId() && Exists(id))
                rolls.push_back(roll);
        }
        return rolls;
    }

    bool CanReroll(Item const* item)
    {
        if (!item || !item->GetItemRandomPropertyId() || item->IsInTrade() || item->IsWrapped())
            return false;
        if (!Player::IsInventoryPos(item->GetPos()) || item->IsEquipped())
            return false;
        ItemTemplate const* proto = item->GetTemplate();
        return proto && proto->SellPrice && (proto->Class == ITEM_CLASS_WEAPON || proto->Class == ITEM_CLASS_ARMOR) && !RollsFor(item).empty();
    }

    // Every item in the backpack and the equipped bags that can be rerolled, in bag order.
    std::vector<Item*> ItemsOf(Player* player)
    {
        std::vector<Item*> items;
        for (uint8 slot = INVENTORY_SLOT_ITEM_START; slot < INVENTORY_SLOT_ITEM_END; ++slot)
            if (Item* item = player->GetItemByPos(INVENTORY_SLOT_BAG_0, slot))
                if (CanReroll(item))
                    items.push_back(item);

        for (uint8 slot = INVENTORY_SLOT_BAG_START; slot < INVENTORY_SLOT_BAG_END; ++slot)
            if (Bag* bag = player->GetBagByPos(slot))
                for (uint32 i = 0; i < bag->GetBagSize(); ++i)
                    if (Item* item = bag->GetItemByPos(uint8(i)))
                        if (CanReroll(item))
                            items.push_back(item);
        return items;
    }

    // "5h 12m" until the daily quests, and with them the prices, reset.
    std::string TimeToReset()
    {
        int64 left = (sWorld->GetNextDailyQuestsResetTime() - GameTime::GetGameTime()).count();
        int64 minutes = std::max<int64>(1, (left + 59) / 60);
        return (minutes >= 60 ? std::to_string(minutes / 60) + "h " : "") + std::to_string(minutes % 60) + "m";
    }

    // In copper, or 0 when it is more than a character can carry.
    uint32 PriceAt(Item const* item, Settings const& settings, uint32 count)
    {
        uint64 factor = uint64(settings.multiplier) + uint64(settings.step) * count;
        uint64 price = uint64(item->GetTemplate()->SellPrice) * factor;
        return price <= uint64(MAX_MONEY_AMOUNT) ? uint32(price) : 0;
    }

    uint32 PriceOf(Player const* player, Item const* item, Settings const& settings)
    {
        return PriceAt(item, settings, CountOf(player));
    }

    std::string Money(uint32 copper)
    {
        std::string text;
        if (uint32 gold = copper / GOLD)
            text += std::to_string(gold) + "g";
        if (uint32 silver = (copper % GOLD) / SILVER)
            text += (text.empty() ? "" : " ") + std::to_string(silver) + "s";
        if (uint32 rest = copper % SILVER)
            text += (text.empty() ? "" : " ") + std::to_string(rest) + "c";
        return text;
    }

    template <class Names>
    std::string Localized(Names const& names, LocaleConstant locale)
    {
        char const* name = names[locale];
        if (!name || !*name)
            name = names[LOCALE_enUS];
        return name ? name : "";
    }

    // "of the Monkey"
    std::string SuffixName(int32 id, LocaleConstant locale)
    {
        if (id > 0)
        {
            if (ItemRandomPropertiesEntry const* entry = sItemRandomPropertiesStore.LookupEntry(id))
                return Localized(entry->Name, locale);
        }
        else if (ItemRandomSuffixEntry const* entry = sItemRandomSuffixStore.LookupEntry(-id))
            return Localized(entry->Name, locale);
        return "";
    }

    // "+4 Agility, +4 Stamina". A suffix enchantment's text has "$i" where the client puts the amount: AllocationPct x suffix factor / 10000, as Player::ApplyEnchantment.
    std::string SuffixStats(int32 id, uint32 suffixFactor, LocaleConstant locale)
    {
        std::string text;
        auto add = [&text, locale](uint32 enchant, uint32 amount)
        {
            SpellItemEnchantmentEntry const* entry = enchant ? sSpellItemEnchantmentStore.LookupEntry(enchant) : nullptr;
            if (!entry)
                return;
            std::string line = Localized(entry->description, locale);
            std::string value = std::to_string(amount);
            for (std::size_t pos = line.find("$i"); pos != std::string::npos; pos = line.find("$i", pos + value.size()))
                line.replace(pos, 2, value);
            if (!line.empty())
                text += (text.empty() ? "" : ", ") + line;
        };

        if (id > 0)
        {
            if (ItemRandomPropertiesEntry const* entry = sItemRandomPropertiesStore.LookupEntry(id))
                for (uint32 enchant : entry->Enchantment)
                    add(enchant, 0);
        }
        else if (ItemRandomSuffixEntry const* entry = sItemRandomSuffixStore.LookupEntry(-id))
            for (std::size_t i = 0; i < entry->Enchantment.size(); ++i)
                add(entry->Enchantment[i], uint32(uint64(entry->AllocationPct[i]) * suffixFactor / 10000));
        return text;
    }

    std::string FullName(Item const* item, LocaleConstant locale)
    {
        std::string name = item->GetTemplate()->Name1;
        std::string suffix = SuffixName(item->GetItemRandomPropertyId(), locale);
        return suffix.empty() ? name : name + " " + suffix;
    }

    // A clickable link that shows the item with its suffix and enchant.
    std::string Link(Item const* item, Player* player, LocaleConstant locale)
    {
        ItemTemplate const* proto = item->GetTemplate();
        char color[9];
        std::snprintf(color, sizeof(color), "%08x", ItemQualityColors[proto->Quality < MAX_ITEM_QUALITY ? proto->Quality : uint32(ITEM_QUALITY_NORMAL)]);
        return std::string("|c") + color + "|Hitem:" + std::to_string(proto->ItemId) + ":" + std::to_string(item->GetEnchantmentId(PERM_ENCHANTMENT_SLOT)) + ":0:0:0:0:" + std::to_string(item->GetItemRandomPropertyId()) + ":" + std::to_string(item->GetItemSuffixFactor()) + ":" + std::to_string(uint32(player->GetLevel())) + "|h[" + FullName(item, locale) + "]|h|r";
    }

    std::string Percent(float value)
    {
        char text[16];
        std::snprintf(text, sizeof(text), value < 0.1f ? "%.2f%%" : "%.1f%%", value);
        return text;
    }

    void ShowItems(Player* player, Creature* creature, uint32 generation, Settings const& /*settings*/, uint32 page)
    {
        LocaleConstant locale = player->GetSession()->GetSessionDbcLocale();
        std::vector<Item*> items = ItemsOf(player);
        uint32 pages = std::max<uint32>(1, (uint32(items.size()) + ITEMS_PER_PAGE - 1) / ITEMS_PER_PAGE);
        page = std::min(page, pages - 1);

        ClearGossipMenuFor(player);
        for (std::size_t i = page * ITEMS_PER_PAGE; i < items.size() && i < (page + 1) * ITEMS_PER_PAGE; ++i)
            AddGossipItemFor(player, GOSSIP_ICON_CHAT, FullName(items[i], locale), Sender(OP_ITEM, 0, generation), items[i]->GetGUID().GetCounter());
        if (page + 1 < pages)
            AddGossipItemFor(player, GOSSIP_ICON_CHAT, "More items", Sender(OP_LIST, page + 1, generation), 0);
        if (page)
            AddGossipItemFor(player, GOSSIP_ICON_CHAT, "Previous items", Sender(OP_LIST, page - 1, generation), 0);
        AddGossipItemFor(player, GOSSIP_ICON_CHAT, "Back", generation, 0);   // the greeting (tofu_buff_vendor.cpp, ACTION_BACK)

        PushText(player, TEXT_ITEMS, items.empty() ? "I see nothing in your bags I can work on. Bring me a weapon or a piece of armor with a name like \"of the Monkey\", and take it off first if you are wearing it." : "Pick a piece, and I will tell you the price. If you are wearing the one you want changed, take it off first.", BODY);
        SendGossipMenuFor(player, TEXT_ITEMS, creature->GetGUID());
    }

    void ShowItem(Player* player, Creature* creature, uint32 generation, Settings const& settings, Item const* item)
    {
        LocaleConstant locale = player->GetSession()->GetSessionDbcLocale();
        uint32 guid = item->GetGUID().GetCounter();
        uint32 price = PriceOf(player, item, settings);
        uint32 count = CountOf(player);

        std::string stats = SuffixStats(item->GetItemRandomPropertyId(), item->GetItemSuffixFactor(), locale);
        std::string body = FullName(item, locale) + "$B" + (stats.empty() ? "" : stats + "$B") + "$BYour rerolls today: " + std::to_string(count) + "$BPrice now: " + (price ? Money(price) : "more gold than anyone can carry");
        if (count && settings.step)
            if (uint32 first = PriceAt(item, settings, 0))
                body += "$BBack to " + Money(first) + " in " + TimeToReset() + ".";
        if (!item->IsSoulBound())
            body += "$B$BThe first reroll makes it soulbound.";

        ClearGossipMenuFor(player);
        if (price)
        {
            std::string label = "Reroll it for " + Money(price) + ".";
            if (item->IsSoulBound())
                AddGossipItemFor(player, GOSSIP_ICON_MONEY_BAG, label, Sender(OP_ROLL, 0, generation), guid);
            else
                AddGossipItemFor(player, GOSSIP_ICON_MONEY_BAG, label, Sender(OP_ROLL, 0, generation), guid, "This makes the item soulbound. Reroll its suffix?", price, false);
        }
        AddGossipItemFor(player, GOSSIP_ICON_CHAT, "What could it become?", Sender(OP_ODDS, 0, generation), guid);
        AddGossipItemFor(player, GOSSIP_ICON_CHAT, "Back to my items", Sender(OP_LIST, 0, generation), 0);

        PushText(player, TEXT_ITEM, body, BODY);
        SendGossipMenuFor(player, TEXT_ITEM, creature->GetGUID());
    }

    void ShowOdds(Player* player, Creature* creature, uint32 generation, Item const* item, uint32 page)
    {
        LocaleConstant locale = player->GetSession()->GetSessionDbcLocale();
        uint32 guid = item->GetGUID().GetCounter();
        std::vector<Roll> rolls = RollsFor(item);
        std::stable_sort(rolls.begin(), rolls.end(), [](Roll const& a, Roll const& b) { return a.chance > b.chance; });
        float total = 0.0f;
        for (Roll const& roll : rolls)
            total += roll.chance;

        uint32 pages = std::max<uint32>(1, (uint32(rolls.size()) + ROLLS_PER_PAGE - 1) / ROLLS_PER_PAGE);
        page = std::min(page, pages - 1);

        std::string body = std::string(item->GetTemplate()->Name1) + ", page " + std::to_string(page + 1) + " of " + std::to_string(pages) + "$B";
        for (std::size_t i = page * ROLLS_PER_PAGE; i < rolls.size() && i < (page + 1) * ROLLS_PER_PAGE; ++i)
        {
            int32 id = SignedId(item->GetTemplate(), rolls[i].id);
            std::string stats = SuffixStats(id, item->GetItemSuffixFactor(), locale);
            body += "$B" + Percent(100.0f * rolls[i].chance / total) + " " + SuffixName(id, locale) + (stats.empty() ? "" : ": " + stats);
        }

        ClearGossipMenuFor(player);
        if (page + 1 < pages)
            AddGossipItemFor(player, GOSSIP_ICON_CHAT, "Less likely ones", Sender(OP_ODDS, page + 1, generation), guid);
        if (page)
            AddGossipItemFor(player, GOSSIP_ICON_CHAT, "Likelier ones", Sender(OP_ODDS, page - 1, generation), guid);
        AddGossipItemFor(player, GOSSIP_ICON_CHAT, "Back", Sender(OP_ITEM, 0, generation), guid);

        PushText(player, TEXT_ODDS, body, BODY);
        SendGossipMenuFor(player, TEXT_ODDS, creature->GetGUID());
    }

    // Takes the gold and changes the suffix. False when nothing was done.
    bool DoReroll(Player* player, Item* item, Settings const& settings)
    {
        uint32 price = PriceOf(player, item, settings);
        if (!price)
            return false;

        ChatHandler handler(player->GetSession());
        if (!player->HasEnoughMoney(price))
        {
            handler.PSendSysMessage("You need {} to reroll this item.", Money(price));
            return false;
        }

        std::vector<Roll> rolls = RollsFor(item);
        if (rolls.empty())
            return false;

        float total = 0.0f;
        for (Roll const& roll : rolls)
            total += roll.chance;
        float pick = float(rand_chance()) * total / 100.0f;
        uint32 id = rolls.back().id;
        for (Roll const& roll : rolls)
        {
            if (pick < roll.chance)
            {
                id = roll.id;
                break;
            }
            pick -= roll.chance;
        }

        if (!player->ModifyMoney(-int32(price)))
            return false;

        // A looted Bind on Pickup item can still be traded to the group for two hours; a rerolled one cannot.
        item->SetNotRefundable(player);
        player->RemoveTradeableItem(item);
        item->ClearSoulboundTradeable(player);

        item->SetItemRandomProperties(SignedId(item->GetTemplate(), id));
        item->SetBinding(true);
        item->SetState(ITEM_CHANGED, player);

        uint32 guid = player->GetGUID().GetCounter();
        uint32 count;
        {
            std::lock_guard<std::mutex> guard(sCountLock);
            count = ++sCounts[guid];
        }

        CharacterDatabaseTransaction trans = CharacterDatabase.BeginTransaction();
        player->SaveInventoryAndGoldToDB(trans);
        trans->Append("REPLACE INTO `tofu_character_reroll` (`guid`, `rerolls`) VALUES ({}, {})", guid, count);
        CharacterDatabase.CommitTransaction(trans);

        LocaleConstant locale = player->GetSession()->GetSessionDbcLocale();
        std::string stats = SuffixStats(item->GetItemRandomPropertyId(), item->GetItemSuffixFactor(), locale);
        handler.SendSysMessage("Rerolled: " + Link(item, player, locale) + (stats.empty() ? "" : " (" + stats + ")"));
        return true;
    }

    void HandleSelect(Player* player, Creature* creature, uint32 generation, Settings const& settings, uint32 sender, uint32 action)
    {
        Operation op = Operation((sender >> 27) & 7);
        uint32 page = (sender >> 22) & MAX_PAGE;

        // The item is looked up again at every click: it may have been sold, equipped, or put in a trade while the menu was open.
        Item* item = op == OP_LIST ? nullptr : player->GetItemByGuid(ObjectGuid::Create<HighGuid::Item>(action));
        if (!item || !CanReroll(item))
        {
            ShowItems(player, creature, generation, settings, op == OP_LIST ? page : 0);
            return;
        }

        if (op == OP_ODDS)
        {
            ShowOdds(player, creature, generation, item, page);
            return;
        }

        if (op == OP_ROLL)
            DoReroll(player, item, settings);
        ShowItem(player, creature, generation, settings, item);
    }
}

uint32 TofuBuffVendor::RerollsToday(uint32 guid)
{
    std::lock_guard<std::mutex> guard(Reroll::sCountLock);
    auto it = Reroll::sCounts.find(guid);
    return it == Reroll::sCounts.end() ? 0 : it->second;
}
