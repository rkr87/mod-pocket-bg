
#ifndef MOD_POCKET_BG_POCKETDIAG_H
#define MOD_POCKET_BG_POCKETDIAG_H

#include "Common.h"

class ChatHandler;
class Player;

namespace PocketBg
{
    void DumpDiagnostics(ChatHandler* handler, Player* bot);
}

#endif
