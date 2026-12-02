
#ifndef MOD_POCKET_BG_POCKETPARTYFILTER_H
#define MOD_POCKET_BG_POCKETPARTYFILTER_H

#include "Common.h"

class PlayerbotAI;

namespace PocketBg
{
    void InstallPartyFilter(PlayerbotAI* botAI);

    // True when PocketBg.IgnoreOtherPartyMembers is switched on.
    bool IgnoresOtherPartyMembers();
}

#endif
