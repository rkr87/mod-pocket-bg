
#include "PocketPartyFilter.h"
#include "PocketBg.h"
#include "PocketDebuffs.h"

#include "Action.h"
#include "Config.h"
#include "Engine.h"
#include "Group.h"
#include "Player.h"
#include "PlayerbotAI.h"
#include "Playerbots.h"
#include "Pet.h"
#include "Unit.h"

#include <unordered_set>

namespace
{
    std::unordered_set<void const*> g_filtered;

    // Resolve the unit to the owning player, if it is a pet/totem/guardian.
    Player* OwningPlayer(Unit* unit)
    {
        if (!unit)
            return nullptr;

        if (unit->IsPlayer())
            return unit->ToPlayer();

        if (Creature* creature = unit->ToCreature())
        {
            if (Unit* owner = creature->GetCharmerOrOwner())
                return owner->IsPlayer() ? owner->ToPlayer() : nullptr;
        }

        return nullptr;
    }

    bool IsIgnoredPartyMember(Player* bot, Unit* target)
    {
        if (!bot || !target)
            return false;

        if (target == bot)
            return false;

        Player* owner = OwningPlayer(target);
        if (!owner)
            return false;   // not a player and not a player's pet: creatures,
                            // flags, etc. are not group members

        if (owner == bot)
            return false;   // the bot's own pet / totem

        if (PocketBg::IsOtherPocketBot(bot, owner))
            return false;

        PlayerbotAI* botAI = GET_PLAYERBOT_AI(bot);
        Player* master = botAI ? botAI->GetMaster() : nullptr;
        if (master && owner == master)
            return false;   // you, and your pets/totems

        Group* group = bot->GetGroup();
        if (!group)
            return false;   // no group to be excluded from

        return group->IsMember(owner->GetGUID());
    }

    class PartyFilterListener : public ActionExecutionListener
    {
    public:
        explicit PartyFilterListener(Player* bot) : m_bot(bot) {}

        bool Before(Action* action, Event /*event*/) override
        {
            if (!action || !m_bot)
                return true;

            if (!PocketBg::PartyFilterActive(m_bot))
                return true;

            Unit* target = action->GetTarget();
            if (!target)
                return true;

            if (IsIgnoredPartyMember(m_bot, target))
                return false;

            if (action->getName() == "cleanse magic on party")
            {
                PlayerbotAI* botAI = GET_PLAYERBOT_AI(m_bot);
                if (botAI && PocketBg::ShouldHoldCleanseForFreedom(botAI, m_bot, target->ToPlayer()))
                    return false;
            }

            return true;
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
    bool IgnoresOtherPartyMembers()
    {
        return sConfigMgr->GetOption<bool>("PocketBg.IgnoreOtherPartyMembers", true);
    }

    void InstallPartyFilter(PlayerbotAI* botAI)
    {
        if (!botAI || !IgnoresOtherPartyMembers())
            return;

        Player* bot = botAI->GetBot();
        if (!bot || !bot->IsInWorld())
            return;

        Engine* engine = botAI->GetCurrentEngine();
        if (!engine)
            return;

        if (!g_filtered.insert(engine).second)
            return;             // already filtered

        // The Engine owns and deletes this in ~ActionExecutionListeners.
        // Never free it ourselves and never keep a pointer to it.
        engine->AddActionExecutionListener(new PartyFilterListener(bot));
    }
}
