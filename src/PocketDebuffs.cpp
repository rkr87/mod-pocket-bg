
#include "PocketDebuffs.h"
#include "PocketBg.h"

#include "Config.h"
#include "Player.h"
#include "PlayerbotAI.h"
#include "Playerbots.h"
#include "SpellInfo.h"

#include <cstring>
#include <mutex>
#include <vector>

namespace
{
    char const* const kNeverCleanse[] = {
        "unstable affliction",
        "vampiric touch",
    };

    char const* const kPreferFreedom[] = {
        "hamstring",
        "crippling poison",
        "frost nova",
        "chilled",              // frostbolt / cone of cold snare
        "frost trap aura",      // frost trap's movement component
        "wing clip",
        "earthbind",            // shaman earthbind totem
        "curse of exhaustion",
        "slow",                 // generic slow debuff name
        "cone of cold",
        "ice shackles",         // DK chains of ice root component
    };

    std::once_flag g_installed;

    void AppendUnique(std::vector<std::string>& to, char const* name)
    {
        for (std::string const& have : to)
            if (strcasecmp(have.c_str(), name) == 0)
                return;

        to.emplace_back(name);
    }

    bool IsPreferFreedomName(std::string const& name)
    {
        for (char const* n : kPreferFreedom)
            if (strcasecmp(name.c_str(), n) == 0)
                return true;

        return false;
    }

    bool HasPreferFreedomAura(Player* unit)
    {
        if (!unit)
            return false;

        Unit::VisibleAuraMap const* auras = unit->GetVisibleAuras();
        if (!auras)
            return false;

        for (Unit::VisibleAuraMap::const_iterator it = auras->begin(); it != auras->end(); ++it)
        {
            if (!it->second)
                continue;

            Aura* aura = it->second->GetBase();
            if (!aura || aura->IsPassive() || aura->IsRemoved())
                continue;

            SpellInfo const* info = aura->GetSpellInfo();
            if (!info || !info->SpellName[0])
                continue;

            if (IsPreferFreedomName(std::string(info->SpellName[0])))
                return true;
        }

        return false;
    }
}

namespace PocketBg
{
    void InstallDebuffLists()
    {
        std::call_once(g_installed, []()
        {
            for (char const* name : kNeverCleanse)
                AppendUnique(PlayerbotAI::dispel_whitelist, name);
        });
    }

    bool ShouldHoldCleanseForFreedom(PlayerbotAI* botAI, Player* bot, Player* master)
    {
        if (!botAI || !bot || !master)
            return false;

        if (!sConfigMgr->GetOption<bool>("PocketBg.HandOfFreedomOverSlow", true))
            return false;

        if (!HasPreferFreedomAura(master))
            return false;

        if (!botAI->CanCastSpell("hand of freedom", master))
            return false;

        return true;
    }
}
