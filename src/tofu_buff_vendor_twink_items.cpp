/*
 * wow-tofuworld-buff-vendor (deployed as mod-tofu-buff-vendor): the level-19 limit, PvP rule, and Cinder Elemental level for the items the twink vendors sell.
 *
 * The items themselves (item_template, item_dbc, spell_dbc copies) are built by the internal repo's tools/buffian-items/generate.py (sql/db_world/tofu_2026_12_20_04_buffian_items.sql); the full item table is in the project doc claude/modules/mod-tofu-buff-vendor.md.
 * ScriptName item_tofu_twink_consumable: usable anywhere at level 19 or below.
 * ScriptName item_tofu_twink_pvp_consumable: level 19 or below, and only against other players (Chris, 2026-12-17):
 *   - in a battleground or arena: any target;
 *   - in a duel (countdown or in progress): a targeted item only on the opponent or a unit the opponent owns or controls; an untargeted item freely;
 *   - elsewhere: a targeted item only on another player (or a unit a player owns or controls) the user may attack; an untargeted item only with the PvP or free-for-all PvP flag on.
 *   An item is targeted when its use spell needs an explicit unit target (SpellInfo::NeedsExplicitUnitTarget).
 * Playerbots are Player objects, so they count as players.
 * Refused uses keep the item and its cooldown unused. The core calls ItemScript::OnUse from WorldSession::HandleUseItemOpcode after its own checks; returning true stops CastItemUseSpell, so the script sends an inventory error to clear the item's grey "in use" state in the client.
 * Spell script spell_tofu_cinder_elemental_level_20 (on the Tofu copy of Summon Cinder Elemental that Smuggled Cinder Bracers cast): Spell::SummonGuardian gives the Cinder Elemental 17003 the caster's level, and its weapon damage stays at its level-60 template value; after the cast, the script sets every Cinder Elemental the caster controls to level 20 with level-20 stats and weapon damage, as Creature::SelectLevel would (Chris, 2026-12-20).
 */

#include "Chat.h"
#include "Item.h"
#include "ItemScript.h"
#include "Player.h"
#include "ScriptMgr.h"
#include "Spell.h"
#include "SpellInfo.h"
#include "SpellMgr.h"
#include "SpellScript.h"
#include "SpellScriptLoader.h"
#include "TemporarySummon.h"
#include "ObjectMgr.h"
#include "Creature.h"
#include "WorldSession.h"

namespace TofuBuffVendorTwinkItems
{
    // The core defines a MAX_LEVEL macro, so that name cannot be used here.
    constexpr uint8 TWINK_ITEM_MAX_LEVEL = 19;

    constexpr uint8 CINDER_ELEMENTAL_LEVEL = 20;
    constexpr uint32 NPC_CINDER_ELEMENTAL = 17003;

    // Whether the item's use spell needs a unit target picked by the player.
    bool IsTargetedItem(Item* item)
    {
        for (_Spell const& spell : item->GetTemplate()->Spells)
            if (spell.SpellId && spell.SpellTrigger == ITEM_SPELLTRIGGER_ON_USE)
                if (SpellInfo const* info = sSpellMgr->GetSpellInfo(spell.SpellId))
                    return info->NeedsExplicitUnitTarget();
        return false;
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

        bool targeted = IsTargetedItem(item);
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

class spell_tofu_cinder_elemental_level_20 : public SpellScript
{
    PrepareSpellScript(spell_tofu_cinder_elemental_level_20);

    void HandleAfterCast()
    {
        using namespace TofuBuffVendorTwinkItems;

        Unit* caster = GetCaster();
        if (!caster)
            return;

        std::vector<Guardian*> elementals;
        for (Unit* unit : caster->m_Controlled)
            if (unit && unit->GetEntry() == NPC_CINDER_ELEMENTAL && unit->IsGuardian() && unit->GetLevel() != CINDER_ELEMENTAL_LEVEL)
                elementals.push_back(static_cast<Guardian*>(unit));

        for (Guardian* guardian : elementals)
        {
            if (!guardian->InitStatsForLevel(CINDER_ELEMENTAL_LEVEL))
                continue;

            CreatureTemplate const* info = guardian->GetCreatureTemplate();
            if (CreatureBaseStats const* stats = sObjectMgr->GetCreatureBaseStats(CINDER_ELEMENTAL_LEVEL, info->unit_class))
            {
                float minDamage = stats->GenerateBaseDamage(info);
                float maxDamage = minDamage * 1.5f;
                for (WeaponAttackType type : { BASE_ATTACK, OFF_ATTACK, RANGED_ATTACK })
                {
                    guardian->SetBaseWeaponDamage(type, MINDAMAGE, minDamage);
                    guardian->SetBaseWeaponDamage(type, MAXDAMAGE, maxDamage);
                }
                guardian->SetStatFlatModifier(UNIT_MOD_ATTACK_POWER, BASE_VALUE, stats->AttackPower);
                guardian->SetStatFlatModifier(UNIT_MOD_ATTACK_POWER_RANGED, BASE_VALUE, stats->RangedAttackPower);
            }

            guardian->UpdateAllStats();
            guardian->SetFullHealth();
        }
    }

    void Register() override
    {
        AfterCast += SpellCastFn(spell_tofu_cinder_elemental_level_20::HandleAfterCast);
    }
};

void AddSC_tofu_buff_vendor_twink_items()
{
    new item_tofu_twink_consumable();
    new item_tofu_twink_pvp_consumable();
    RegisterSpellScript(spell_tofu_cinder_elemental_level_20);
}
