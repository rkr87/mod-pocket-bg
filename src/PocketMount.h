
#ifndef MOD_POCKET_BG_POCKETMOUNT_H
#define MOD_POCKET_BG_POCKETMOUNT_H

class Player;
class PlayerbotAI;

namespace PocketBg
{
    void UpdateMountState(PlayerbotAI* botAI, Player* bot, Player* master);

    bool RecoverFromUnderworld(PlayerbotAI* botAI, Player* bot);
}

#endif
