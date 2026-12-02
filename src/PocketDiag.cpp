
#include "PocketDiag.h"
#include "PocketAi.h"
#include "PocketBg.h"

#include "CharacterCache.h"
#include "Chat.h"
#include "Config.h"
#include "GridTerrainData.h"
#include "MotionMaster.h"
#include "MovementGenerator.h"
#include "Player.h"
#include "PlayerbotAI.h"
#include "Playerbots.h"
#include "TargetedMovementGenerator.h"

namespace
{
    char const* YesNo(bool value) { return value ? "yes" : "NO"; }

    char const* StateName(BotState state)
    {
        switch (state)
        {
            case BOT_STATE_COMBAT:     return "combat";
            case BOT_STATE_NON_COMBAT: return "non-combat";
            case BOT_STATE_DEAD:       return "dead";
            case BOT_STATE_REACTION:   return "reaction";
            default:                   return "?";
        }
    }

    void ReportMovement(PlayerbotAI* botAI, Player* bot, std::string& out)
    {
        MotionMaster* mm = bot->GetMotionMaster();
        if (!mm)
        {
            out += "  motionmaster: MISSING\n";
            return;
        }

        MovementGeneratorType const type = mm->GetCurrentMovementGeneratorType();

        char const* typeName = "other";
        switch (type)
        {
            case IDLE_MOTION_TYPE:    typeName = "idle";    break;
            case FOLLOW_MOTION_TYPE:  typeName = "FOLLOW";  break;
            case CHASE_MOTION_TYPE:   typeName = "CHASE";   break;
            case POINT_MOTION_TYPE:   typeName = "point";   break;
            case HOME_MOTION_TYPE:    typeName = "home";    break;
            case CONFUSED_MOTION_TYPE:typeName = "confused";break;
            case EFFECT_MOTION_TYPE:  typeName = "effect";  break;
            case FLIGHT_MOTION_TYPE:  typeName = "flight";  break;
            case NULL_MOTION_TYPE:    typeName = "NULL";    break;
            default:                                        break;
        }

        out += "  current generator: " + std::string(typeName);

        MovementGenerator* gen = mm->top();
        if (gen)
        {
            if (FollowMovementGenerator<Player> const* followGen =
                    dynamic_cast<FollowMovementGenerator<Player> const*>(gen))
            {
                Unit* followed = followGen->GetTarget();
                out += std::string(" -> following ") +
                       (followed ? followed->GetName() : "nobody");
            }
            else if (ChaseMovementGenerator<Player> const* chaseGen =
                         dynamic_cast<ChaseMovementGenerator<Player> const*>(gen))
            {
                Unit* chased = chaseGen->GetTarget();
                out += std::string(" -> chasing ") +
                       (chased ? chased->GetName() : "nobody");
            }
        }
        else
        {
            out += " (top() is null)";
        }

        out += "\n";

        MovementGeneratorType const controlled = mm->GetMotionSlotType(MOTION_SLOT_CONTROLLED);
        out += "  controlled slot: " + std::string(controlled == NULL_MOTION_TYPE ? "empty" : "OCCUPIED") +
               "\n";
    }
}

namespace PocketBg
{
    void DumpDiagnostics(ChatHandler* handler, Player* bot)
    {
        if (!handler || !bot)
            return;

        std::string out;
        out += "--- pocket diagnostics: " + bot->GetName() + " ---\n";

        out += std::string("  contexts registered: ") + YesNo(ContextsRegistered()) + "\n";

        PlayerbotAI* botAI = GET_PLAYERBOT_AI(bot);
        if (!botAI)
        {
            out += "  NOT A BOT (no PlayerbotAI)\n";
            handler->SendSysMessage(out.c_str());
            return;
        }

        out += std::string("  armed in DB:         ") + YesNo(IsArmedForDiag(bot->GetGUID().GetCounter())) + "\n";

        uint32 const ownerLow = OwnerForDiag(bot->GetGUID().GetCounter());
        if (ownerLow)
        {
            std::string ownerName;
            if (!sCharacterCache->GetCharacterNameByGuid(
                    ObjectGuid::Create<HighGuid::Player>(ownerLow), ownerName))
                ownerName = "#" + std::to_string(ownerLow);
            out += "  armed by:            " + ownerName + "\n";
        }
        out += std::string("  pocket rules apply:  ") + YesNo(PocketRulesApply(bot)) + "\n";
        out += std::string("  in battleground:     ") + YesNo(bot->InBattleground() && bot->GetBattleground()) + "\n";
        out += std::string("  bot InCombat():      ") + YesNo(bot->IsInCombat()) + "\n";

        BotState const states[] = { BOT_STATE_COMBAT, BOT_STATE_NON_COMBAT };
        for (BotState state : states)
        {
            bool const hasStrategy = botAI->HasStrategy("pocket", state);

            AiObjectContext* ctx = botAI->GetAiObjectContext();
            bool hasAction = false;
            bool hasTrigger = false;
            if (ctx)
            {
                hasAction = ctx->GetAction("pocket follow master") != nullptr;
                hasTrigger = ctx->GetTrigger("pocket follow master") != nullptr;
            }

            bool supported = false;
            if (ctx)
                supported = ctx->GetSupportedStrategies().count("pocket") != 0;

            out += std::string("  [") + StateName(state) + "] supported=" + YesNo(supported) +
                   "  strategy=" + YesNo(hasStrategy) + "  action=" + YesNo(hasAction) +
                   "  trigger=" + YesNo(hasTrigger) + "\n";
        }

        if (Engine* engine = botAI->GetCurrentEngine())
            out += std::string("  current engine:      ") + StateName(botAI->GetState()) + "\n";

        Player* master = botAI->GetMaster();
        if (!master)
        {
            out += "  master: NONE\n";
        }
        else
        {
            out += "  master: " + master->GetName() + "\n";
            out += std::string("  same map:            ") +
                   YesNo(master->GetMapId() == bot->GetMapId()) + "\n";
            out += std::string("  same BG instance:    ") +
                   YesNo(bot->GetBattlegroundId() != 0 &&
                         bot->GetBattlegroundId() == master->GetBattlegroundId()) + "\n";
            float const dist = bot->GetExactDist(master);
            out += "  distance to master:  " + std::to_string(static_cast<int>(dist)) + "\n";
            out += "  band:                " + std::to_string(static_cast<int>(sConfigMgr->GetOption<float>("PocketBg.FollowMinDistance", 8.0f))) +
                   " .. " + std::to_string(static_cast<int>(sConfigMgr->GetOption<float>("PocketBg.FollowMaxDistance", 30.0f))) +
                   "  => " + (dist > sConfigMgr->GetOption<float>("PocketBg.FollowMaxDistance", 30.0f)
                                 ? "CLOSING IN"
                                 : (dist < sConfigMgr->GetOption<float>("PocketBg.FollowMinDistance", 8.0f)
                                        ? "STEPPING OUT"
                                        : "in band, not moving")) + "\n";
            out += std::string("  casting:             ") + YesNo(bot->IsNonMeleeSpellCast(false)) + "\n";
            out += std::string("  line of sight:       ") +
                   (bot->IsWithinLOSInMap(master) ? "yes" : "NO  <-- will reposition for LOS") + "\n";
            out += std::string("  heal range:          ") +
                   std::to_string(static_cast<int>(botAI->GetRange("heal"))) + " yd\n";
            out += std::string("  mounted:             ") +
                   (bot->IsMounted() ? "yes" : "no") + "\n";

            float groundZ = bot->GetPositionZ();
            bot->UpdateAllowedPositionZ(bot->GetPositionX(), bot->GetPositionY(), groundZ);
            out += std::string("  under the ground:    ") +
                   ((bot->GetPositionZ() < groundZ - 3.0f)
                        ? "YES by " + std::to_string(static_cast<int>(groundZ - bot->GetPositionZ())) + " yd"
                        : "no") + "\n";

            std::list<ObjectGuid> focus;
            if (Value<std::list<ObjectGuid>>* fv =
                    botAI->GetAiObjectContext()->GetValue<std::list<ObjectGuid>>("focus heal targets"))
                focus = fv->Get();
            out += "  focus targets:       " + std::to_string(focus.size()) + "\n";

            out += std::string("  stock follow:        ") +
                   (botAI->HasStrategy("follow", BOT_STATE_NON_COMBAT) ? "ON  <-- BAD, two controllers"
                                                                    : "off (band is the only controller)") + "\n";
            out += std::string("  z below world:       ") +
                   (bot->GetPositionZ() <= INVALID_HEIGHT + 1.0f ? "YES <-- fell through the map"
                                                                 : "no") + "\n";
        }

        out += std::string("  CanMove():           ") + YesNo(botAI->CanMove()) + "\n";
        out += std::string("  rooted/frozen:       ") +
               YesNo(bot->IsRooted() || bot->isFrozen()) + "\n";

        ReportMovement(botAI, bot, out);

        handler->SendSysMessage(out.c_str());
    }
}
