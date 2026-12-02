
#include "PocketAi.h"
#include "PocketBg.h"

#include "AiObjectContext.h"
#include "Config.h"
#include "GridTerrainData.h"
#include "Group.h"
#include "MotionMaster.h"
#include "MovementActions.h"
#include "MovementGenerator.h"
#include "NamedObjectContext.h"
#include "Player.h"
#include "PlayerbotAI.h"
#include "Playerbots.h"
#include "Strategy.h"
#include "TargetedMovementGenerator.h"
#include "Trigger.h"
#include "Value.h"

#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wnon-template-friend"
#endif

#include "DKAiObjectContext.h"
#include "DruidAiObjectContext.h"
#include "HunterAiObjectContext.h"
#include "MageAiObjectContext.h"
#include "PaladinAiObjectContext.h"
#include "PriestAiObjectContext.h"
#include "RogueAiObjectContext.h"
#include "ShamanAiObjectContext.h"
#include "WarlockAiObjectContext.h"
#include "WarriorAiObjectContext.h"

namespace
{
    template <typename Tag, typename Tag::type Ptr>
    struct Robber
    {
        friend typename Tag::type get(Tag) { return Ptr; }
    };

#define POCKET_ACCESS(CLS)                                                  \
    struct CLS##StrategyTag                                                 \
    {                                                                       \
        typedef SharedNamedObjectContextList<Strategy>* type;                \
        friend type get(CLS##StrategyTag);                                   \
    };                                                                      \
    struct CLS##ActionTag                                                   \
    {                                                                       \
        typedef SharedNamedObjectContextList<Action>* type;                  \
        friend type get(CLS##ActionTag);                                     \
    };                                                                      \
    struct CLS##TriggerTag                                                  \
    {                                                                       \
        typedef SharedNamedObjectContextList<Trigger>* type;                 \
        friend type get(CLS##TriggerTag);                                    \
    };                                                                      \
    template struct Robber<CLS##StrategyTag, &CLS::sharedStrategyContexts>;  \
    template struct Robber<CLS##ActionTag, &CLS::sharedActionContexts>;       \
    template struct Robber<CLS##TriggerTag, &CLS::sharedTriggerContexts>;

    POCKET_ACCESS(DKAiObjectContext)
    POCKET_ACCESS(DruidAiObjectContext)
    POCKET_ACCESS(HunterAiObjectContext)
    POCKET_ACCESS(MageAiObjectContext)
    POCKET_ACCESS(PaladinAiObjectContext)
    POCKET_ACCESS(PriestAiObjectContext)
    POCKET_ACCESS(RogueAiObjectContext)
    POCKET_ACCESS(ShamanAiObjectContext)
    POCKET_ACCESS(WarlockAiObjectContext)
    POCKET_ACCESS(WarriorAiObjectContext)

#undef POCKET_ACCESS

    constexpr float kPocketFollowRelevance = ACTION_PASSTHROUGH;

    float CfgMaxDistance()
    {
        return sConfigMgr->GetOption<float>("PocketBg.FollowMaxDistance", 30.0f);
    }

    float CfgMinDistance()
    {
        return sConfigMgr->GetOption<float>("PocketBg.FollowMinDistance", 8.0f);
    }

    constexpr float kHysteresis = 4.0f;

    constexpr float kMinStepOut = 4.0f;   // closer than this and the core's own
                                          // "too close, back away" fights ours

    bool SafeGroundZ(WorldObject* ref, float x, float y, float& z)
    {
        float clamped = z;
        ref->UpdateAllowedPositionZ(x, y, clamped);

        if (!std::isfinite(clamped) || clamped <= INVALID_HEIGHT + 1.0f)
            return false;

        z = clamped;
        return true;
    }

    void CancelStaleMove(Player* bot)
    {
        if (!bot || !bot->isMoving())
            return;

        MotionMaster* mm = bot->GetMotionMaster();
        if (!mm)
            return;

        if (mm->GetCurrentMovementGeneratorType() == POINT_MOTION_TYPE)
            mm->Clear(false);
    }

    bool NearDestination(Player* bot, float x, float y, float z)
    {
        return bot->GetExactDist(x, y, z) <= 1.0f;
    }

    bool FindStandoffWithLos(Player* bot, Player* master, float dist, float standoff,
                             bool haveLosNow, float& outX, float& outY, float& outZ)
    {
        static float const kFan[] = { 0.0f, 0.6f, -0.6f, 1.2f, -1.2f, 1.8f, -1.8f, 2.4f, -2.4f, 3.14159f };

        float const baseAngle = std::atan2(bot->GetPositionY() - master->GetPositionY(),
                                           bot->GetPositionX() - master->GetPositionX());

        bool const needsDistance = dist > CfgMaxDistance();

        if (haveLosNow && needsDistance)
        {
            float x, y, z;
            if (!master->GetClosePoint(x, y, z, bot->GetCombatReach(), standoff, baseAngle))
                return false;
            if (!SafeGroundZ(master, x, y, z))
                return false;

            outX = x; outY = y; outZ = z;
            return true;
        }

        // Otherwise try ring points until one is grounded and visible.
        for (float delta : kFan)
        {
            float x, y, z;
            if (!master->GetClosePoint(x, y, z, bot->GetCombatReach(), standoff, baseAngle + delta))
                continue;

            if (!SafeGroundZ(master, x, y, z))
                continue;

            if (!master->IsWithinLOS(x, y, z))
                continue;

            outX = x; outY = y; outZ = z;
            return true;
        }

        return false;
    }

    class PocketFollowMasterAction : public MovementAction
    {
    public:
        PocketFollowMasterAction(PlayerbotAI* botAI)
            : MovementAction(botAI, "pocket follow master")
        {
        }

        bool Execute(Event /*event*/) override
        {
            Player* bot = botAI->GetBot();
            Player* master = botAI->GetMaster();

            if (!bot || !master || !bot->IsInWorld() || !master->IsInWorld())
                return false;

            if (bot->GetMapId() != master->GetMapId())
                return false;

            if (bot->IsNonMeleeSpellCast(false))
                return false;

            if (!botAI->CanMove())
                return false;

            float const dist = bot->GetExactDist(master);

            bool const los = bot->IsWithinLOSInMap(master);

            float const stepOutAt = std::max(CfgMinDistance() - kHysteresis, kMinStepOut);

            bool const inBandNow =
                dist <= CfgMaxDistance() && dist >= stepOutAt && los;

            if (inBandNow)
            {
                CancelStaleMove(bot);
                return false;
            }

            if (dist < stepOutAt && dist > 0.1f)
            {
                float const angle = std::atan2(bot->GetPositionY() - master->GetPositionY(),
                                               bot->GetPositionX() - master->GetPositionX());

                float tx = master->GetPositionX() + std::cos(angle) * (CfgMinDistance() + kHysteresis);
                float ty = master->GetPositionY() + std::sin(angle) * (CfgMinDistance() + kHysteresis);
                float tz = master->GetPositionZ();

                if (!SafeGroundZ(master, tx, ty, tz))
                    return false;

                if (bot->isMoving() && NearDestination(bot, tx, ty, tz))
                    return false;

                return MoveTo(master->GetMapId(), tx, ty, tz,
                              false, false, false, false,
                              MovementPriority::MOVEMENT_COMBAT);
            }

            float const healRange = std::max(botAI->GetRange("heal"), 5.0f);
            float const standoff = std::min(std::max(healRange * 0.6f, kMinStepOut), CfgMaxDistance() - 2.0f);

            float tx = 0.0f, ty = 0.0f, tz = 0.0f;
            bool const placed = FindStandoffWithLos(bot, master, dist, standoff, los, tx, ty, tz);

            if (!placed)
            {
                CancelStaleMove(bot);
                return false;
            }

            if (bot->isMoving() && NearDestination(bot, tx, ty, tz))
                return false;

            return MoveTo(master->GetMapId(), tx, ty, tz,
                          false, false, false, false,
                          MovementPriority::MOVEMENT_COMBAT);
        }

        bool isUseful() override { return PocketBg::PocketRulesApply(botAI->GetBot()); }
    };

    class PocketFollowTrigger : public Trigger
    {
    public:
        explicit PocketFollowTrigger(PlayerbotAI* botAI) : Trigger(botAI) {}

        bool IsActive() override
        {
            Player* bot = botAI->GetBot();
            if (!PocketBg::PocketRulesApply(bot))
                return false;

            Player* master = botAI->GetMaster();
            if (!master || !master->IsInWorld())
                return false;

            if (bot->GetBattlegroundId() == 0 ||
                bot->GetBattlegroundId() != master->GetBattlegroundId())
                return false;

            float const dist = bot->GetExactDist(master);

            if (dist > CfgMaxDistance() ||
                dist < std::max(CfgMinDistance() - kHysteresis, kMinStepOut))
                return true;

            return !bot->IsWithinLOSInMap(master);
        }
    };

    class PocketStrategy : public Strategy
    {
    public:
        explicit PocketStrategy(PlayerbotAI* botAI) : Strategy(botAI) {}

        std::string const getName() override { return "pocket"; }
        uint32 GetType() const override { return STRATEGY_TYPE_NONCOMBAT; }

        void InitTriggers(std::vector<TriggerNode*>& triggers) override
        {
            triggers.push_back(new TriggerNode(
                "pocket follow master",
                { NextAction("pocket follow master", kPocketFollowRelevance) }));
        }
    };

    class PocketStrategyContext : public NamedObjectContext<Strategy>
    {
    public:
        PocketStrategyContext() : NamedObjectContext<Strategy>(false, true)
        {
            creators["pocket"] = [](PlayerbotAI* botAI) -> Strategy* { return new PocketStrategy(botAI); };
        }
    };

    class PocketActionContext : public NamedObjectContext<Action>
    {
    public:
        PocketActionContext() : NamedObjectContext<Action>(false, true)
        {
            creators["pocket follow master"] = [](PlayerbotAI* botAI) -> Action*
            { return new PocketFollowMasterAction(botAI); };
        }
    };

    class PocketTriggerContext : public NamedObjectContext<Trigger>
    {
    public:
        PocketTriggerContext() : NamedObjectContext<Trigger>(false, true)
        {
            creators["pocket follow master"] = [](PlayerbotAI* botAI) -> Trigger*
            { return new PocketFollowTrigger(botAI); };
        }
    };

    template <typename StrategyTag, typename ActionTag, typename TriggerTag>
    void AddForClass()
    {
        if (SharedNamedObjectContextList<Strategy>* strategies = get(StrategyTag{}))
            strategies->Add(new PocketStrategyContext());

        if (SharedNamedObjectContextList<Action>* actions = get(ActionTag{}))
            actions->Add(new PocketActionContext());

        if (SharedNamedObjectContextList<Trigger>* triggers = get(TriggerTag{}))
            triggers->Add(new PocketTriggerContext());
    }

    bool g_classDone[10] = { false, false, false, false, false, false, false, false, false, false };
    bool g_anyDone = false;

    bool ClassHasPocket(SharedNamedObjectContextList<Strategy>* strategies)
    {
        return strategies && strategies->creators.count("pocket") != 0;
    }

    bool ClassHasPocketTrigger(SharedNamedObjectContextList<Trigger>* triggers)
    {
        return triggers && triggers->creators.count("pocket follow master") != 0;
    }

    uint32& g_anyDoneCount()
    {
        static uint32 count = 0;
        return count;
    }
}

#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC diagnostic pop
#endif

namespace PocketBg
{
    bool ContextsRegistered() { return g_anyDone; }

    void RegisterPocketContexts()
    {
        struct Entry
        {
            SharedNamedObjectContextList<Strategy>* strategies;
            SharedNamedObjectContextList<Trigger>* triggers;
            void (*add)();
            bool* done;
        };

        static Entry const entries[] = {
            { get(DKAiObjectContextStrategyTag{}), get(DKAiObjectContextTriggerTag{}),
              &AddForClass<DKAiObjectContextStrategyTag, DKAiObjectContextActionTag, DKAiObjectContextTriggerTag>, &g_classDone[0] },
            { get(DruidAiObjectContextStrategyTag{}), get(DruidAiObjectContextTriggerTag{}),
              &AddForClass<DruidAiObjectContextStrategyTag, DruidAiObjectContextActionTag, DruidAiObjectContextTriggerTag>, &g_classDone[1] },
            { get(HunterAiObjectContextStrategyTag{}), get(HunterAiObjectContextTriggerTag{}),
              &AddForClass<HunterAiObjectContextStrategyTag, HunterAiObjectContextActionTag, HunterAiObjectContextTriggerTag>, &g_classDone[2] },
            { get(MageAiObjectContextStrategyTag{}), get(MageAiObjectContextTriggerTag{}),
              &AddForClass<MageAiObjectContextStrategyTag, MageAiObjectContextActionTag, MageAiObjectContextTriggerTag>, &g_classDone[3] },
            { get(PaladinAiObjectContextStrategyTag{}), get(PaladinAiObjectContextTriggerTag{}),
              &AddForClass<PaladinAiObjectContextStrategyTag, PaladinAiObjectContextActionTag, PaladinAiObjectContextTriggerTag>, &g_classDone[4] },
            { get(PriestAiObjectContextStrategyTag{}), get(PriestAiObjectContextTriggerTag{}),
              &AddForClass<PriestAiObjectContextStrategyTag, PriestAiObjectContextActionTag, PriestAiObjectContextTriggerTag>, &g_classDone[5] },
            { get(RogueAiObjectContextStrategyTag{}), get(RogueAiObjectContextTriggerTag{}),
              &AddForClass<RogueAiObjectContextStrategyTag, RogueAiObjectContextActionTag, RogueAiObjectContextTriggerTag>, &g_classDone[6] },
            { get(ShamanAiObjectContextStrategyTag{}), get(ShamanAiObjectContextTriggerTag{}),
              &AddForClass<ShamanAiObjectContextStrategyTag, ShamanAiObjectContextActionTag, ShamanAiObjectContextTriggerTag>, &g_classDone[7] },
            { get(WarlockAiObjectContextStrategyTag{}), get(WarlockAiObjectContextTriggerTag{}),
              &AddForClass<WarlockAiObjectContextStrategyTag, WarlockAiObjectContextActionTag, WarlockAiObjectContextTriggerTag>, &g_classDone[8] },
            { get(WarriorAiObjectContextStrategyTag{}), get(WarriorAiObjectContextTriggerTag{}),
              &AddForClass<WarriorAiObjectContextStrategyTag, WarriorAiObjectContextActionTag, WarriorAiObjectContextTriggerTag>, &g_classDone[9] },
        };

        uint32 added = 0;
        for (Entry const& entry : entries)
        {
            if (!entry.strategies)
                continue;

            if (ClassHasPocket(entry.strategies) && ClassHasPocketTrigger(entry.triggers))
            {
                *entry.done = true;
                continue;
            }

            *entry.done = false;
            entry.add();
            ++added;

            if (ClassHasPocket(entry.strategies))
            {
                *entry.done = true;
                ++g_anyDoneCount();
            }
        }

        if (added)
            LOG_INFO("module", "mod-pocket-bg: registered pocket strategy for {} class registry(ies).",
                     added);

        g_anyDone = false;
        for (bool done : g_classDone)
            g_anyDone |= done;
    }

    void ReleasePocketFollow(Player* bot)
    {
        if (!bot || !bot->IsInWorld())
            return;

        MotionMaster* mm = bot->GetMotionMaster();
        if (!mm || mm->GetCurrentMovementGeneratorType() != FOLLOW_MOTION_TYPE)
            return;

        PlayerbotAI* botAI = GET_PLAYERBOT_AI(bot);
        Player* master = botAI ? botAI->GetMaster() : nullptr;
        if (!master)
            return;

        MovementGenerator* gen = mm->top();
        if (!gen)
            return;

        FollowMovementGenerator<Player> const* followGen =
            dynamic_cast<FollowMovementGenerator<Player> const*>(gen);
        if (!followGen)
            return;

        Unit* followed = followGen->GetTarget();
        if (!followed || followed->GetGUID() != master->GetGUID())
            return;

        mm->Clear();
    }

    void SyncPocketStrategy(Player* bot, bool wanted)
    {
        PlayerbotAI* botAI = GET_PLAYERBOT_AI(bot);
        if (!botAI || !ContextsRegistered())
            return;

        BotState const states[] = { BOT_STATE_COMBAT, BOT_STATE_NON_COMBAT };

        for (BotState state : states)
        {
            bool const has = botAI->HasStrategy("pocket", state);

            if (wanted && !has)
                botAI->ChangeStrategy("+pocket", state);
            else if (!wanted && has)
            {
                botAI->ChangeStrategy("-pocket", state);
                ReleasePocketFollow(bot);
            }
        }
    }
}
