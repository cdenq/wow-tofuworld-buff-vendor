/*
 * wow-tofuworld-buff-vendor (deployed as mod-tofu-buff-vendor): Buffian's Smuggled quest consumables.
 *
 * Items 900108 to 900120 (module SQL tofu_buff_vendor_2026_12_17_00_pvp_consumables; the file keeps its first name) are copies of stock quest-reward consumables, named "Smuggled <stock name>". The stock items are not touched.
 * Buff items 900108 to 900112 carry ScriptName item_tofu_twink_consumable: usable anywhere at level 19 or below.
 * Utility items 900113 to 900120 carry ScriptName item_tofu_twink_pvp_consumable: level 19 or below, and only against other players (Chris, 2026-12-17):
 *   - in a battleground or arena: any target;
 *   - in a duel (countdown or in progress): a targeted item only on the opponent or a unit the opponent owns or controls; an untargeted item (Flash Bundle, Restoring Balm, Explosive Rocket) freely;
 *   - elsewhere: a targeted item only on another player (or a unit a player owns or controls) the user may attack; an untargeted item only with the PvP or free-for-all PvP flag on.
 * Playerbots are Player objects, so they count as players.
 * Refused uses keep the item and its cooldown unused. The core calls ItemScript::OnUse from WorldSession::HandleUseItemOpcode after its own checks; returning true stops CastItemUseSpell, so the script sends an inventory error to clear the item's grey "in use" state in the client.
 */

#include "Chat.h"
#include "Item.h"
#include "ItemScript.h"
#include "Player.h"
#include "ScriptMgr.h"
#include "Spell.h"
#include "WorldSession.h"

namespace TofuBuffVendorTwinkItems
{
    // The core defines a MAX_LEVEL macro, so that name cannot be used here.
    constexpr uint8 TWINK_ITEM_MAX_LEVEL = 19;

    // Utility items whose spell takes a unit target; the others (Flash Bundle 900116, Restoring Balm 900119, Explosive Rocket 900120) do not.
    bool IsTargetedItem(uint32 entry)
    {
        switch (entry)
        {
            case 900113: // Smuggled Slumber Sand
            case 900114: // Smuggled Bag of Marbles
            case 900115: // Smuggled Really Sticky Glue
            case 900117: // Smuggled Faintly Glowing Skull
            case 900118: // Smuggled Severed Voodoo Claw
                return true;
            default:
                return false;
        }
    }

    bool Refuse(Player* player, Item* item, char const* text)
    {
        player->SendEquipError(EQUIP_ERR_CANT_DO_RIGHT_NOW, item, nullptr);
        ChatHandler(player->GetSession()).SendSysMessage(text);
        return true;
    }

    bool TooHigh(Player* player, Item* item)
    {
        if (player->GetLevel() <= TWINK_ITEM_MAX_LEVEL)
            return false;

        return Refuse(player, item, "This can only be used at level 19 or below.");
    }
}

class item_tofu_twink_consumable : public ItemScript
{
public:
    item_tofu_twink_consumable() : ItemScript("item_tofu_twink_consumable") { }

    bool OnUse(Player* player, Item* item, SpellCastTargets const& /*targets*/) override
    {
        return TofuBuffVendorTwinkItems::TooHigh(player, item);
    }
};

class item_tofu_twink_pvp_consumable : public ItemScript
{
public:
    item_tofu_twink_pvp_consumable() : ItemScript("item_tofu_twink_pvp_consumable") { }

    bool OnUse(Player* player, Item* item, SpellCastTargets const& targets) override
    {
        using namespace TofuBuffVendorTwinkItems;

        if (TooHigh(player, item))
            return true;

        if (player->InBattleground() || player->InArena())
            return false;

        bool targeted = IsTargetedItem(item->GetEntry());
        Unit* target = targets.GetUnitTarget();
        Player* targetPlayer = target ? target->GetCharmerOrOwnerPlayerOrPlayerItself() : nullptr;

        if (player->duel && (player->duel->State == DUEL_STATE_COUNTDOWN || player->duel->State == DUEL_STATE_IN_PROGRESS))
        {
            if (!targeted || (targetPlayer && targetPlayer == player->duel->Opponent))
                return false;

            return Refuse(player, item, "In a duel, this can only be used on your opponent.");
        }

        if (targeted)
        {
            if (targetPlayer && targetPlayer != player && player->IsValidAttackTarget(target))
                return false;

            return Refuse(player, item, "Outside battlegrounds, arenas, and duels, this can only be used on an enemy player.");
        }

        if (player->IsPvP() || player->IsFFAPvP())
            return false;

        return Refuse(player, item, "Outside battlegrounds, arenas, and duels, this needs your PvP flag on.");
    }
};

void AddSC_tofu_buff_vendor_twink_items()
{
    new item_tofu_twink_consumable();
    new item_tofu_twink_pvp_consumable();
}
