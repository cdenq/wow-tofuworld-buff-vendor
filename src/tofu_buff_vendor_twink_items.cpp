/*
 * wow-tofuworld-buff-vendor (deployed as mod-tofu-buff-vendor): Buffian's level-19 quest consumables.
 *
 * Items 900108 to 900120 (module SQL tofu_buff_vendor_2026_12_17_00_pvp_consumables; the file keeps its first name) are copies of stock quest-reward consumables and carry ScriptName item_tofu_twink_consumable. The stock items are not touched.
 * Use is refused, with the item kept and its cooldown unused, when the user is above level 19. Otherwise the stock on-use spell is cast as usual (same effect, charges, and cooldown), anywhere (Chris, 2026-12-17: the earlier battleground, arena, duel, or PvP flag requirement is gone).
 * The core calls ItemScript::OnUse from WorldSession::HandleUseItemOpcode after its own checks; returning true stops CastItemUseSpell, so the script sends an inventory error to clear the item's grey "in use" state in the client.
 */

#include "Chat.h"
#include "Item.h"
#include "ItemScript.h"
#include "Player.h"
#include "ScriptMgr.h"
#include "WorldSession.h"

namespace TofuBuffVendorTwinkItems
{
    // The core defines a MAX_LEVEL macro, so that name cannot be used here.
    constexpr uint8 TWINK_ITEM_MAX_LEVEL = 19;
}

class item_tofu_twink_consumable : public ItemScript
{
public:
    item_tofu_twink_consumable() : ItemScript("item_tofu_twink_consumable") { }

    bool OnUse(Player* player, Item* item, SpellCastTargets const& /*targets*/) override
    {
        if (player->GetLevel() <= TofuBuffVendorTwinkItems::TWINK_ITEM_MAX_LEVEL)
            return false;

        player->SendEquipError(EQUIP_ERR_CANT_DO_RIGHT_NOW, item, nullptr);
        ChatHandler(player->GetSession()).SendSysMessage("This can only be used at level 19 or below.");
        return true;
    }
};

void AddSC_tofu_buff_vendor_twink_items()
{
    new item_tofu_twink_consumable();
}
