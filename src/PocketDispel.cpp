
#include "PocketDispel.h"
#include "PocketBg.h"

#include "Action.h"
#include "Config.h"
#include "Engine.h"
#include "GenericSpellActions.h"
#include "Player.h"
#include "PlayerbotAI.h"
#include "Playerbots.h"

#include <unordered_set>

namespace
{
    std::unordered_set<void const*> g_guarded;

    class DispelGuardListener : public ActionExecutionListener
    {
    public:
        explicit DispelGuardListener(Player* bot) : m_bot(bot) {}

        bool Before(Action* action, Event /*event*/) override
        {
            if (!action)
                return true;

            if (!dynamic_cast<CurePartyMemberAction*>(action))
                return true;

            if (!m_bot || !PocketBg::DispelRestrictionActive(m_bot))
                return true;

            Unit* target = action->GetTarget();
            if (!target)
                return true;    // nothing resolved; leave it to the action

            if (target == m_bot)
                return true;    // curing itself is fine

            // GET_PLAYERBOT_AI is a macro over sPlayerbotsMgr, not a Player
            // member function - Player has no GetPlayerbotAI().
            PlayerbotAI* botAI = GET_PLAYERBOT_AI(m_bot);
            Player* master = botAI ? botAI->GetMaster() : nullptr;
            if (master && target == master)
                return true;    // curing you is the entire point

            if (Player* other = target->ToPlayer())
                if (PocketBg::IsOtherPocketBot(m_bot, other))
                    return true;

            return false;       // someone else - do not cast
        }

        bool AllowExecution(Action* /*action*/, Event /*event*/) override { return true; }
        void After(Action* /*action*/, bool /*executed*/, Event /*event*/) override {}
        bool OverrideResult(Action* /*action*/, bool executed, Event /*event*/) override { return executed; }

    private:
        Player* m_bot;
    };
}

namespace PocketBg
{
    bool DispelsRestricted()
    {
        return sConfigMgr->GetOption<bool>("PocketBg.RestrictDispelsToMaster", true);
    }

    void InstallDispelGuard(PlayerbotAI* botAI)
    {
        if (!botAI || !DispelsRestricted())
            return;

        Player* bot = botAI->GetBot();
        if (!bot || !bot->IsInWorld())
            return;

        Engine* engine = botAI->GetCurrentEngine();
        if (!engine)
            return;

        if (!g_guarded.insert(engine).second)
            return;             // already guarded

        // The Engine owns and deletes this in ~ActionExecutionListeners.
        // Never free it ourselves and never keep a pointer to it.
        engine->AddActionExecutionListener(new DispelGuardListener(bot));
    }
}
