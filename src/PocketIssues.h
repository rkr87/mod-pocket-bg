
#ifndef MOD_POCKET_BG_POCKETISSUES_H
#define MOD_POCKET_BG_POCKETISSUES_H

#include "Common.h"

class Player;
class PlayerbotAI;

namespace PocketBg
{
    enum class Issue : uint8
    {
        None = 0,
        CannotReach,   // wants to close but is held in place
        CannotCast,    // held such that nothing can be cast
    };

    void ReportIssues(PlayerbotAI* botAI, Player* bot, Player* master);

    // Forget a bot's last reported issue (logout, or pocket mode switched off).
    void ForgetIssues(Player* bot);
}

#endif
