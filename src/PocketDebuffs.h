
#ifndef MOD_POCKET_BG_POCKETDEBUFFS_H
#define MOD_POCKET_BG_POCKETDEBUFFS_H

#include <string>

class Player;
class PlayerbotAI;

namespace PocketBg
{
    void InstallDebuffLists();

    bool ShouldHoldCleanseForFreedom(PlayerbotAI* botAI, Player* bot, Player* master);
}

#endif
