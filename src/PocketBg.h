
#ifndef MOD_POCKET_BG_H
#define MOD_POCKET_BG_H

#include "Common.h"

class Player;

namespace PocketBg
{
    void Update(Player* bot);

    bool DispelRestrictionActive(Player* bot);

    // True when this bot should currently treat other group members as though
    // they were not grouped with it. Consulted at cast time by the party filter.
    bool PartyFilterActive(Player* bot);

    // The single gate every cast-time and movement hook asks: module on, this
    // bot armed, and actually inside a battleground.
    bool PocketRulesApply(Player* bot);

    // Is this bot's pocket mode switched on (persisted flag, no BG check)?
    bool IsArmedForDiag(uint32 guidLow);

    // Character GUID low of the player who armed this bot, or 0 if unknown.
    uint32 OwnerForDiag(uint32 botGuidLow);

    // Is `target` a DIFFERENT bot that also has pocket mode on? Used to let two
    // pocket bots heal and cure each other.
    bool IsOtherPocketBot(Player* self, Player* target);

    // Switches the module's own "pocket" strategy on or off in both engines,
    // and releases any movement generator it installed. Idempotent.
    void SyncPocketStrategy(Player* bot, bool wanted);

    // Cancels a MoveFollow this module installed. Safe to call for any player.
    void ReleasePocketFollow(Player* bot);
}

#endif
