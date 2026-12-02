
// <array> must come before GridTerrainData.h, which uses std::array in member
// declarations without including it.
#include <array>
#include <cmath>

#include "PocketMount.h"
#include "PocketBg.h"

#include "Common.h"
#include "Config.h"
#include "Optional.h"
#include "GridTerrainData.h"
#include "MotionMaster.h"
#include "Player.h"
#include "PlayerbotAI.h"
#include "Playerbots.h"

namespace
{
    float InRangeDistance()
    {
        return sConfigMgr->GetOption<float>("PocketBg.FollowMaxDistance", 30.0f);
    }

    constexpr float kUnderworldSlack = 3.0f;

    constexpr float kUnrecoverableDepth = 40.0f;
}

namespace PocketBg
{
    void UpdateMountState(PlayerbotAI* botAI, Player* bot, Player* master)
    {
        if (!botAI || !bot || !master || !bot->IsInWorld())
            return;

        if (!sConfigMgr->GetOption<bool>("PocketBg.DismountToHeal", true))
            return;

        if (!bot->IsMounted())
            return;

        if (bot->IsNonMeleeSpellCast(false))
            return;

        if (bot->GetExactDist(master) > InRangeDistance())
            return;

        if (!master->IsInCombat())
            return;

        if (master->IsMounted())
            return;

        bot->Dismount();
    }

    bool RecoverFromUnderworld(PlayerbotAI* botAI, Player* bot)
    {
        if (!botAI || !bot || !bot->IsInWorld() || bot->isDead())
            return false;

        float const startX = bot->GetPositionX();
        float const startY = bot->GetPositionY();
        float const startZ = bot->GetPositionZ();

        float groundZ = startZ;
        bot->UpdateAllowedPositionZ(startX, startY, groundZ);

        if (!std::isfinite(groundZ) || groundZ <= INVALID_HEIGHT + 1.0f)
            return false;           // no usable ground here; leave it alone

        if (startZ >= groundZ - kUnderworldSlack)
            return false;

        float const depth = groundZ - startZ;

        if (depth >= kUnrecoverableDepth)
        {
            bot->NearTeleportTo(startX, startY, groundZ, bot->GetOrientation(), false);
            return true;
        }

        bot->GetMotionMaster()->MovePoint(0, startX, startY, groundZ,
                                          FORCED_MOVEMENT_NONE, 0.0f, bot->GetOrientation(),
                                          /*generatePath*/ false, /*forceDestination*/ true);
        return true;
    }
}
