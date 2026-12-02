
#ifndef MOD_POCKET_BG_POCKETDISPEL_H
#define MOD_POCKET_BG_POCKETDISPEL_H

#include "Common.h"

class Player;
class PlayerbotAI;

namespace PocketBg
{
    void InstallDispelGuard(PlayerbotAI* botAI);

    // True when PocketBg.RestrictDispelsToMaster is switched on.
    bool DispelsRestricted();
}

#endif
