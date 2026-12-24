/*
 * wow-tofuworld-buff-vendor: what tofu_buff_vendor.cpp (menus, conf) and tofu_buff_vendor_reroll.cpp (Gorrin Holdfast's suffix reroll) share.
 */

#ifndef TOFU_BUFF_VENDOR_REROLL_H
#define TOFU_BUFF_VENDOR_REROLL_H

#include "DatabaseEnvFwd.h"
#include "Define.h"
#include <string>

class Creature;
class Player;

namespace TofuBuffVendor
{
    // Sends one npc_text row to the client, with token replaced by value (tofu_buff_vendor.cpp).
    void PushText(Player* player, uint32 textId, std::string const& value = "", char const* token = "{rank}");

    namespace Reroll
    {
        // The conf keys TofuBuffVendor.Reroll.*. Price = the item's vendor sell price x (multiplier + step x rerolls the character has done, on any item, since the last daily quest reset).
        struct Settings
        {
            bool enable = false;
            uint32 multiplier = 300;
            uint32 step = 50;
        };

        // Loads the rerolls each character has done today.
        void LoadCounts();

        // A character was deleted: its row goes in the core's delete transaction, because character GUIDs are reused.
        void Forget(CharacterDatabaseTransaction trans, uint32 guid);

        // Loads the stock roll chances (item_enchantment_template).
        void LoadPools();

        // Remembers the next daily quest reset. Called at startup, before the first world update, so a reset that was due while the server was down is seen too.
        void WatchDailyReset();

        // World thread: clears every count once the core has reset the daily quests, so prices start again at the first step.
        void CheckDailyReset();

        // Whether a gossip sender belongs to the reroll pages, and the conf generation it carries.
        bool IsSender(uint32 sender);
        bool IsCurrent(uint32 sender, uint32 generation);

        // The list of the player's items that can be rerolled.
        void ShowItems(Player* player, Creature* creature, uint32 generation, Settings const& settings, uint32 page = 0);

        // A click on one of the reroll pages.
        void HandleSelect(Player* player, Creature* creature, uint32 generation, Settings const& settings, uint32 sender, uint32 action);
    }
}

#endif
