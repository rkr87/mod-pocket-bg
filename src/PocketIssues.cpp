
#include "PocketIssues.h"
#include "PocketBg.h"

#include "Config.h"
#include "Player.h"
#include "PlayerbotAI.h"
#include "Playerbots.h"

#include <mutex>
#include <string>
#include <unordered_map>

namespace
{
    std::mutex g_lock;

    std::unordered_map<uint32, PocketBg::Issue> g_last;

    std::unordered_map<uint32, uint32> g_lastWhisper;

    bool ConfigEnabled()
    {
        return sConfigMgr->GetOption<bool>("PocketBg.ReportIssues", true);
    }

    uint32 MinIntervalMs()
    {
        return sConfigMgr->GetOption<uint32>("PocketBg.ReportIssuesMinIntervalMs", 6000);
    }

    float OutOfRangeAt()
    {
        return sConfigMgr->GetOption<float>("PocketBg.FollowMaxDistance", 30.0f) + 5.0f;
    }

    char const* Text(PocketBg::Issue issue)
    {
        switch (issue)
        {
            case PocketBg::Issue::CannotReach:
                return "I can't get into range of you.";
            case PocketBg::Issue::CannotCast:
                return "I'm unable to cast - maybe CC.";
            default:
                return "";
        }
    }
}

namespace PocketBg
{
    void ReportIssues(PlayerbotAI* botAI, Player* bot, Player* master)
    {
        if (!botAI || !bot || !master)
            return;

        if (!ConfigEnabled() || !PocketRulesApply(bot))
            return;

        uint32 const low = bot->GetGUID().GetCounter();

        Issue issue = Issue::None;

        bool const silenced = bot->HasFlag(UNIT_FIELD_FLAGS, UNIT_FLAG_SILENCED);

        bool const immobile = !botAI->CanMove();

        bool const rootedOnly = bot->IsRooted();   // root blocks movement, not casting

        if (silenced || (immobile && !rootedOnly && !bot->IsNonMeleeSpellCast(false)))
            issue = Issue::CannotCast;
        else if (immobile && bot->GetExactDist(master) > OutOfRangeAt())
            issue = Issue::CannotReach;

        Issue previous = Issue::None;
        bool changed = false;

        {
            std::lock_guard<std::mutex> lk(g_lock);

            auto it = g_last.find(low);
            if (it == g_last.end())
            {
                g_last[low] = issue;
                changed = (issue != Issue::None);
            }
            else
            {
                previous = it->second;
                if (previous != issue)
                {
                    it->second = issue;
                    changed = true;
                }
            }

            if (!changed)
                return;

            uint32 const now = getMSTime();
            auto wt = g_lastWhisper.find(low);
            if (wt != g_lastWhisper.end() && now - wt->second < MinIntervalMs())
                return;

            g_lastWhisper[low] = now;
        }

        if (issue != Issue::None)
        {
            botAI->TellMasterNoFacing(std::string("Pocket: ") + Text(issue), PLAYERBOT_SECURITY_ALLOW_ALL);
            return;
        }

        if (previous != Issue::None)
        {
            char const* text = (previous == Issue::CannotCast) ? "I can cast again."
                                                               : "I can get to you again.";
            botAI->TellMasterNoFacing(std::string("Pocket: ") + text, PLAYERBOT_SECURITY_ALLOW_ALL);
        }
    }

    void ForgetIssues(Player* bot)
    {
        if (!bot)
            return;

        uint32 const low = bot->GetGUID().GetCounter();

        std::lock_guard<std::mutex> lk(g_lock);
        g_last.erase(low);
        g_lastWhisper.erase(low);
    }
}
