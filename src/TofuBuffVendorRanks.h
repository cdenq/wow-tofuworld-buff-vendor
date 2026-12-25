/*
 * wow-tofuworld-buff-vendor (deployed as mod-tofu-buff-vendor): read-only rank and reroll data for other modules.
 *
 * Asked for by the Forever Journal's PvP tab (rank ladder text and vendor item tooltip lines), which includes this header behind __has_include("TofuBuffVendorRanks.h").
 * Both functions read the vendor state the module last built from its conf (startup and .reload config); they are safe to call from any thread and return empty values before the first build or with TofuBuffVendor.Enable = 0.
 */

#ifndef TOFU_BUFF_VENDOR_RANKS_H
#define TOFU_BUFF_VENDOR_RANKS_H

#include "Define.h"

#include <string>
#include <utility>
#include <vector>

namespace TofuBuffVendor
{
    // The conf's TofuBuffVendor.RankText<rank> (what vanilla rank 1 to 14 unlocks at the three vendors); empty for none or a rank outside 1 to 14.
    std::string RankUnlockText(uint8 rank);

    // Every item the three vendors sell and the lowest rank that buys it (0: no rank needed), sorted by item ID.
    std::vector<std::pair<uint32, uint8>> ItemRanks();

    // How many item suffixes a character has rerolled since the last daily quest reset (Gorrin Holdfast), by its low GUID; 0 for none. Any thread.
    uint32 RerollsToday(uint32 guid);
}

#endif
