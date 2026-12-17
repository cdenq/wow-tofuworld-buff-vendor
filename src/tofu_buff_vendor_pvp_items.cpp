/*
 * wow-tofuworld-buff-vendor (deployed as mod-tofu-buff-vendor): Buffian's PvP-only quest consumables.
 *
 * Items 900108 to 900120 (module SQL tofu_buff_vendor_2026_12_17_00_pvp_consumables) are copies of stock quest-reward consumables and carry ScriptName item_tofu_pvp_consumable. The stock items are not touched.
 * Use is refused, with the item kept and its cooldown unused, when the user is above level 19, or is not in a battleground or arena, not in a duel (countdown or in progress), and not flagged for PvP or free-for-all PvP. Otherwise the stock on-use spell is cast as usual (same effect, charges, and cooldown).
 * The core calls ItemScript::OnUse from WorldSession::HandleUseItemOpcode after its own checks; returning true stops CastItemUseSpell, so the script sends an inventory error to clear the item's grey "in use" state in the client.
 */

#include "Chat.h"
#include "Item.h"
#include "ItemScript.h"
#include "Player.h"
#include "ScriptMgr.h"
#include "WorldSession.h"

namespace TofuBuffVendorPvpItems
{
    constexpr uint8 PVP_ITEM_MAX_LEVEL = 19;

    bool InPvp(Player* player)
    {
        if (player->InBattleground() || player->InArena())
            return true;

        if (player->duel && (player->duel->State == DUEL_STATE_COUNTDOWN || player->duel->State == DUEL_STATE_IN_PROGRESS))
            return true;

        return player->IsPvP() || player->IsFFAPvP();
    }

    bool Refuse(Player* player, Item* item, char const* text)
    {
        player->SendEquipError(EQUIP_ERR_CANT_DO_RIGHT_NOW, item, nullptr);
        ChatHandler(player->GetSession()).SendSysMessage(text);
        return true;
    }
}

class item_tofu_pvp_consumable : public ItemScript
{
public:
    item_tofu_pvp_consumable() : ItemScript("item_tofu_pvp_consumable") { }

    bool OnUse(Player* player, Item* item, SpellCastTargets const& /*targets*/) override
    {
        using namespace TofuBuffVendorPvpItems;

        if (player->GetLevel() > PVP_ITEM_MAX_LEVEL)
            return Refuse(player, item, "This can only be used at level 19 or below.");

        if (!InPvp(player))
            return Refuse(player, item, "This can only be used in a battleground, an arena, a duel, or while flagged for PvP.");

        return false;
    }
};

void AddSC_tofu_buff_vendor_pvp_items()
{
    new item_tofu_pvp_consumable();
}
