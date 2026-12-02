
#include "PocketBg.h"

#include "AiObjectContext.h"
#include "Battleground.h"
#include "CharacterCache.h"
#include "Chat.h"
#include "Config.h"
#include "PocketDispel.h"
#include "PocketPartyFilter.h"
#include "PocketAi.h"
#include "PocketDiag.h"
#include "PocketIssues.h"
#include "PocketMount.h"
#include "PocketDebuffs.h"
#include "DatabaseEnv.h"
#include "Group.h"
#include "Log.h"
#include "ObjectAccessor.h"
#include "Player.h"
#include "PlayerbotAI.h"
#include "Playerbots.h"
#include "ScriptMgr.h"
#include "Timer.h"

#include <list>
#include <mutex>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

using namespace Acore::ChatCommands;

namespace
{
    constexpr char const* kBattlegroundStrategies[] = {
        "Battleground", "warsong", "alterac", "arathi", "eye", "isle", "arena"
    };
    constexpr size_t kBattlegroundCount =
        sizeof(kBattlegroundStrategies) / sizeof(kBattlegroundStrategies[0]);

    char const* const kFocusValue = "focus heal targets";
    char const* const kFocusStrategy = "focus heal targets";

    struct Applied
    {
        bool setFocusStrategy = false;                          // we switched "focus heal targets" on
        bool setFocusList = false;                              // we overwrote its target list
        std::list<ObjectGuid> priorFocus;                       // ...this was the list before us
        std::vector<std::pair<std::string, BotState>> removed;  // strategies we took out
        std::vector<std::pair<std::string, BotState>> forcedOff; // extra ones we cleared
    };

    struct StrategyRef { char const* name; BotState state; };

    constexpr StrategyRef kPocketMustNotHave[] = {
        { "passive",         BOT_STATE_NON_COMBAT },
        { "passive",         BOT_STATE_COMBAT     },
        { "grind",           BOT_STATE_NON_COMBAT },
        { "move from group", BOT_STATE_NON_COMBAT },
        { "move from group", BOT_STATE_COMBAT     },
        { "stay",            BOT_STATE_NON_COMBAT },
        { "stay",            BOT_STATE_COMBAT     },
        { "guard",           BOT_STATE_NON_COMBAT },
        { "guard",           BOT_STATE_COMBAT     },
    };
    constexpr size_t kPocketMustNotHaveCount =
        sizeof(kPocketMustNotHave) / sizeof(kPocketMustNotHave[0]);

    std::mutex g_lock;
    std::unordered_set<uint32> g_armed;                 // bot GUID low -> pocket mode on
    std::unordered_map<uint32, uint32> g_owner;         // bot GUID low -> owner GUID low
    std::unordered_map<uint32, Applied> g_applied;      // bot GUID low -> what we changed
    std::unordered_map<uint32, uint32> g_lastCheckMs;   // bot GUID low -> last repair tick
    std::unordered_map<uint32, uint32> g_lastWarnMs;    // bot GUID low -> last subgroup warning
    std::mutex g_tickLock;                              // guards g_lastCheckMs / g_lastWarnMs

    bool CfgEnabled() { return sConfigMgr->GetOption<bool>("PocketBg.Enable", true); }

    uint32 CfgWarnIntervalMs()
    {
        uint32 const ms = sConfigMgr->GetOption<uint32>("PocketBg.SubgroupWarnIntervalMs", 30000);
        return ms < 5000 ? 5000 : ms;   // never spam faster than every 5s
    }

    uint32 CfgIntervalMs()
    {
        uint32 const ms = sConfigMgr->GetOption<uint32>("PocketBg.CheckIntervalMs", 1000);
        return ms < 250 ? 250 : ms;
    }

    // ---- telling the player things ----------------------------------------

    void NotifyPlayer(Player* player, std::string const& text)
    {
        if (!player || !player->GetSession())
            return;

        ChatHandler(player->GetSession()).PSendSysMessage(text);
    }

    // Per-bot "have I said this recently" gate.
    bool WarnDue(uint32 low, uint32 intervalMs)
    {
        uint32 const now = getMSTime();

        std::lock_guard<std::mutex> lk(g_tickLock);
        auto it = g_lastWarnMs.find(low);
        if (it != g_lastWarnMs.end() && (now - it->second) < intervalMs)
            return false;
        g_lastWarnMs[low] = now;
        return true;
    }

    // ---- can focus heal actually find you? --------------------------------

    bool CanFocusOn(Player* bot, Player* master, std::string& why)
    {
        Group* group = bot->GetGroup();

        if (!master)
        {
            why = "you are not their master";
            return false;
        }


        if (!group)
        {
            why = "the bot is not in a group";
            return false;
        }

        if (master->GetGroup() != group)
        {
            why = "you are not in the bot's group";
            return false;
        }

        if (!group->isRaidGroup())
            return true;   // a party has one subgroup, so this is fine

        // GetMemberGroup() returns MAX_RAID_SUBGROUPS + 1 for a non-member, so
        // check membership rather than trusting the number.
        ObjectGuid const botGuid = bot->GetGUID();
        ObjectGuid const masterGuid = master->GetGUID();
        if (!group->IsMember(botGuid) || !group->IsMember(masterGuid))
        {
            why = "the bot or you are not registered in the raid";
            return false;
        }

        uint8 const botSub = group->GetMemberGroup(botGuid);
        uint8 const yourSub = group->GetMemberGroup(masterGuid);
        if (botSub == yourSub)
            return true;

        why = "the bot is in subgroup " + std::to_string(uint32(botSub) + 1) +
              " and you are in subgroup " + std::to_string(uint32(yourSub) + 1);
        return false;
    }

    Value<std::list<ObjectGuid>>* FocusList(PlayerbotAI* botAI)
    {
        return botAI->GetAiObjectContext()->GetValue<std::list<ObjectGuid>>(kFocusValue);
    }

    // ---- persistence ------------------------------------------------------

    // Async Execute() would race the CREATE below, so this one blocks.
    bool g_dbReady = false;

    // Does mod_pocket_bg have owner_guid?
    //
    // This must NOT be a `SELECT owner_guid FROM mod_pocket_bg`. The database
    // layer treats ER_BAD_FIELD_ERROR and ER_NO_SUCH_TABLE as fatal and calls
    // ABORT() on them, so probing that way aborts the server on any table
    // created before the column existed. INFORMATION_SCHEMA lookups and
    // `SHOW COLUMNS` never raise either errno, so they are safe to ask.
    bool HasOwnerColumn()
    {
        return CharacterDatabase.Query(
            "SELECT COLUMN_NAME FROM INFORMATION_SCHEMA.COLUMNS "
            "WHERE TABLE_SCHEMA = DATABASE() "
            "AND TABLE_NAME = 'mod_pocket_bg' "
            "AND COLUMN_NAME = 'owner_guid'") != nullptr;
    }

    void EnsureTable()
    {
        if (g_dbReady)
            return;

        CharacterDatabase.DirectExecute(
            "CREATE TABLE IF NOT EXISTS `mod_pocket_bg` ("
            "`bot_guid` INT UNSIGNED NOT NULL PRIMARY KEY,"
            "`owner_guid` INT UNSIGNED NULL DEFAULT NULL,"
            "`armed_at` TIMESTAMP NOT NULL DEFAULT CURRENT_TIMESTAMP"
            ") ENGINE=InnoDB DEFAULT CHARSET=utf8mb4");

        if (!HasOwnerColumn())
        {
            CharacterDatabase.DirectExecute(
                "ALTER TABLE `mod_pocket_bg` "
                "ADD COLUMN `owner_guid` INT UNSIGNED NULL DEFAULT NULL");
        }

        g_dbReady = true;
    }

    void LoadArmed()
    {
        EnsureTable();

        // Rows from before ownership was recorded have no owner and cannot be
        // attributed to anyone. Drop them so every armed bot has a real owner;
        // the affected bots need .pocket on again. Idempotent - once upgraded
        // there are none left.
        if (QueryResult stale = CharacterDatabase.Query(
                "SELECT COUNT(*) FROM mod_pocket_bg WHERE owner_guid IS NULL"))
        {
            uint32 const orphaned = (*stale)[0].Get<uint32>();
            if (orphaned)
            {
                CharacterDatabase.DirectExecute(
                    "DELETE FROM mod_pocket_bg WHERE owner_guid IS NULL");
                LOG_INFO("module", "mod-pocket-bg: cleared {} bot(s) armed before ownership "
                                   "was tracked. Re-run .pocket on for them.", orphaned);
            }
        }

        std::unordered_set<uint32> bots;
        std::unordered_map<uint32, uint32> owners;

        if (QueryResult res = CharacterDatabase.Query(
                "SELECT bot_guid, owner_guid FROM mod_pocket_bg"))
        {
            do
            {
                Field* f = res->Fetch();
                uint32 const bot = f[0].Get<uint32>();
                bots.insert(bot);

                if (!f[1].IsNull())
                    owners[bot] = f[1].Get<uint32>();
            }
            while (res->NextRow());
        }

        std::lock_guard<std::mutex> lk(g_lock);
        g_armed.swap(bots);
        g_owner.swap(owners);
    }

    bool IsArmed(uint32 low)
    {
        std::lock_guard<std::mutex> lk(g_lock);
        return g_armed.count(low) != 0;
    }

    // Who armed this bot. 0 when unknown (a row written by an older version).
    uint32 OwnerOf(uint32 low)
    {
        std::lock_guard<std::mutex> lk(g_lock);
        auto it = g_owner.find(low);
        return it == g_owner.end() ? 0 : it->second;
    }

    void AddOtherPocketBots(Player* bot, Player* master, std::list<ObjectGuid>& out)
    {
        Group* group = master ? master->GetGroup() : nullptr;
        if (!group)
            return;

        for (GroupReference* ref = group->GetFirstMember(); ref; ref = ref->next())
        {
            Player* member = ref->GetSource();
            if (!member || member == bot || !member->IsInWorld() || member->isDead())
                continue;

            if (!GET_PLAYERBOT_AI(member))
                continue;

            if (!IsArmed(member->GetGUID().GetCounter()))
                continue;

            out.push_back(member->GetGUID());
        }
    }

    void SetArmed(uint32 low, uint32 ownerLow, bool on)
    {
        {
            std::lock_guard<std::mutex> lk(g_lock);
            if (on)
            {
                g_armed.insert(low);
                if (ownerLow)
                    g_owner[low] = ownerLow;
                else
                    g_owner.erase(low);
            }
            else
            {
                g_armed.erase(low);
                g_owner.erase(low);
            }
        }

        EnsureTable();

        std::string sql;
        if (on)
        {
            std::string const ownerVal = ownerLow ? std::to_string(ownerLow) : "NULL";
            sql = "INSERT INTO mod_pocket_bg (bot_guid, owner_guid) VALUES (" +
                  std::to_string(low) + ", " + ownerVal + ") "
                  "ON DUPLICATE KEY UPDATE owner_guid = VALUES(owner_guid)";
        }
        else
        {
            sql = "DELETE FROM mod_pocket_bg WHERE bot_guid = " + std::to_string(low);
        }

        CharacterDatabase.DirectExecute(sql);
    }

    size_t ArmedCount()
    {
        std::lock_guard<std::mutex> lk(g_lock);
        return g_armed.size();
    }

    std::vector<uint32> ArmedList()
    {
        std::lock_guard<std::mutex> lk(g_lock);
        return std::vector<uint32>(g_armed.begin(), g_armed.end());
    }

    void NoteOnce(std::vector<std::pair<std::string, BotState>>& list,
                  std::string const& name, BotState state)
    {
        for (auto const& entry : list)
            if (entry.first == name && entry.second == state)
                return;
        list.emplace_back(name, state);
    }

    void ForgetApplied(uint32 low)
    {
        std::lock_guard<std::mutex> lk(g_lock);
        g_applied.erase(low);
    }

    // ---- what we do inside a BG -------------------------------------------

    void Apply(Player* bot, PlayerbotAI* botAI, Player* master)
    {
        uint32 const low = bot->GetGUID().GetCounter();

        Applied a;
        bool fresh = false;
        {
            std::lock_guard<std::mutex> lk(g_lock);
            auto it = g_applied.find(low);
            if (it != g_applied.end())
                a = it->second;
            else
                fresh = true;
        }

        bool changed = false;
        std::vector<std::string> turnedOff;

        for (size_t i = 0; i < kPocketMustNotHaveCount; ++i)
        {
            std::string const name = kPocketMustNotHave[i].name;
            BotState const state = kPocketMustNotHave[i].state;

            if (!botAI->HasStrategy(name, state))
                continue;

            botAI->ChangeStrategy(std::string("-") + name, state);
            NoteOnce(a.forcedOff, name, state);
            turnedOff.emplace_back(name + (state == BOT_STATE_COMBAT ? " [combat]" : " [out of combat]"));
            changed = true;
        }

        for (BotState state : { BOT_STATE_NON_COMBAT, BOT_STATE_COMBAT })
        {
            if (!botAI->HasStrategy("follow", state))
                continue;

            botAI->ChangeStrategy("-follow", state);
            NoteOnce(a.removed, "follow", state);
            turnedOff.emplace_back(std::string("follow") +
                                   (state == BOT_STATE_COMBAT ? " [combat]" : " [out of combat]"));
            changed = true;
        }

        for (size_t i = 0; i < kBattlegroundCount; ++i)
        {
            BotState const states[] = { BOT_STATE_NON_COMBAT, BOT_STATE_COMBAT };
            for (BotState state : states)
            {
                if (!botAI->HasStrategy(kBattlegroundStrategies[i], state))
                    continue;

                botAI->ChangeStrategy(std::string("-") + kBattlegroundStrategies[i], state);
                NoteOnce(a.removed, kBattlegroundStrategies[i], state);
                turnedOff.emplace_back(std::string(kBattlegroundStrategies[i]) +
                                       (state == BOT_STATE_COMBAT ? " [combat]" : " [out of combat]"));
                changed = true;
            }
        }

        std::string why;
        bool const canFocus = CanFocusOn(bot, master, why);

        if (canFocus)
        {
            std::list<ObjectGuid> want = { master->GetGUID(), bot->GetGUID() };
            AddOtherPocketBots(bot, master, want);   // the two pocket bots heal each other
            if (Value<std::list<ObjectGuid>>* focus = FocusList(botAI))
            {
                if (focus->Get() != want)
                {
                    if (!a.setFocusList)
                    {
                        a.priorFocus = focus->Get();
                        a.setFocusList = true;
                    }
                    focus->Set(want);   // list first ...
                    changed = true;
                }
            }

            if (!botAI->HasStrategy(kFocusStrategy, BOT_STATE_COMBAT))
            {
                if (fresh)
                    a.setFocusStrategy = true;
                botAI->ChangeStrategy(std::string("+") + kFocusStrategy, BOT_STATE_COMBAT);  // ... then strategy
                changed = true;
            }
        }
        else
        {
            if (botAI->HasStrategy(kFocusStrategy, BOT_STATE_COMBAT))
            {
                botAI->ChangeStrategy(std::string("-") + kFocusStrategy, BOT_STATE_COMBAT);
                changed = true;
            }

            if (WarnDue(low, CfgWarnIntervalMs()))
            {
                NotifyPlayer(master,
                    "Pocket mode: " + bot->GetName() + " cannot heal you - " + why +
                    ". A focus heal target has to be in the same subgroup, so the bot is "
                    "healing normally instead. Move it into your subgroup to fix it, or "
                    "run .pocket off " + bot->GetName() + ".");
            }
        }

        {
            bool const snapshotGrew =
                a.setFocusList || a.setFocusStrategy || !a.removed.empty() || !a.forcedOff.empty();

            std::lock_guard<std::mutex> lk(g_lock);
            if (fresh || snapshotGrew)
                g_applied[low] = a;
        }

        if (fresh && changed)
        {
            std::list<ObjectGuid> others;
            AddOtherPocketBots(bot, master, others);

            std::string text = "Pocket mode: following you, healing you and itself";
            if (others.size() == 1)
                text += ", and the other pocket bot";
            else if (others.size() > 1)
                text += ", and the other " + std::to_string(others.size()) + " pocket bots";
            text += ".";
            if (!turnedOff.empty())
            {
                text += " Objectives off (";
                for (size_t i = 0; i < turnedOff.size(); ++i)
                {
                    if (i)
                        text += ", ";
                    text += turnedOff[i];
                }
                text += ").";
            }
            botAI->TellMasterNoFacing(text);
        }
    }

    void Undo(Player* bot, bool announce = true)
    {
        uint32 const low = bot->GetGUID().GetCounter();

        Applied a;
        {
            std::lock_guard<std::mutex> lk(g_lock);
            auto it = g_applied.find(low);
            if (it == g_applied.end())
                return;                 // we never touched this bot: hands off
            a = it->second;
            g_applied.erase(it);
        }

        PlayerbotAI* botAI = GET_PLAYERBOT_AI(bot);
        if (!botAI)
            return;

        if (a.setFocusStrategy && botAI->HasStrategy(kFocusStrategy, BOT_STATE_COMBAT))
            botAI->ChangeStrategy(std::string("-") + kFocusStrategy, BOT_STATE_COMBAT);

        if (a.setFocusList)
            if (Value<std::list<ObjectGuid>>* focus = FocusList(botAI))
                focus->Set(a.priorFocus);

        bool const inBg = bot->InBattleground() && bot->GetBattleground();
        if (inBg)
        {
            for (auto const& entry : a.removed)
                if (!botAI->HasStrategy(entry.first, entry.second))
                    botAI->ChangeStrategy("+" + entry.first, entry.second);

            bool const keepFollowing = botAI->HasStrategy("follow", BOT_STATE_NON_COMBAT);
            for (auto const& entry : a.forcedOff)
            {
                if (entry.first == "stay" || entry.first == "guard")
                {
                    if (keepFollowing)
                        continue;
                }
                if (!botAI->HasStrategy(entry.first, entry.second))
                    botAI->ChangeStrategy("+" + entry.first, entry.second);
            }
        }

        if (announce)
            botAI->TellMasterNoFacing(std::string("Pocket mode: normal behaviour restored (") +
                                      (IsArmed(low) ? "still on, waiting for a battleground" : "turned off") +
                                      ").");
    }

    void CleanEmptyFocus(PlayerbotAI* botAI)
    {
        if (!botAI->HasStrategy(kFocusStrategy, BOT_STATE_COMBAT))
            return;

        Value<std::list<ObjectGuid>>* focus = FocusList(botAI);
        if (!focus || !focus->Get().empty())
            return;

        botAI->ChangeStrategy(std::string("-") + kFocusStrategy, BOT_STATE_COMBAT);
        botAI->TellMasterNoFacing(
            "Pocket mode: 'focus heal targets' was on with an empty list - a bot in that state "
            "heals nobody - so I turned it off.");
    }
}

namespace PocketBg
{
    void Update(Player* bot)
    {
        if (!CfgEnabled() || !bot || !bot->IsInWorld())
            return;

        PlayerbotAI* botAI = GET_PLAYERBOT_AI(bot);
        if (!botAI)
            return;

        uint32 const low = bot->GetGUID().GetCounter();

        if (!IsArmed(low))
        {
            SyncPocketStrategy(bot, false);   // also releases our MoveFollow
            ForgetIssues(bot);
            Undo(bot);          // restore anything a previous "on" left behind
            return;
        }

        if (!bot->InBattleground() || !bot->GetBattleground())
        {
            SyncPocketStrategy(bot, false);
            Undo(bot);              // announces only if we had changed something
            CleanEmptyFocus(botAI);
            return;
        }

        Player* master = botAI->GetMaster();
        if (!master || !master->IsInWorld() || master->GetBattlegroundId() != bot->GetBattlegroundId())
        {
            SyncPocketStrategy(bot, false);
            Undo(bot, false);
            return;
        }

        {
            std::string why;
            if (!CanFocusOn(bot, master, why) && WarnDue(low, CfgWarnIntervalMs()))
                NotifyPlayer(master,
                    "Pocket mode: " + bot->GetName() + " cannot heal you - " + why +
                    ". A focus heal target has to be in the same subgroup, so the bot is "
                    "healing normally instead. Move it into your subgroup to fix it, or "
                    "run .pocket off " + bot->GetName() + ".");
        }

        RegisterPocketContexts();

        RecoverFromUnderworld(botAI, bot);
        UpdateMountState(botAI, bot, master);

        ReportIssues(botAI, bot, master);

        InstallDispelGuard(botAI);
        InstallPartyFilter(botAI);

        SyncPocketStrategy(bot, true);

        Apply(bot, botAI, master);
    }

    bool PocketRulesApply(Player* bot)
    {
        if (!bot || !CfgEnabled())
            return false;

        if (!IsArmed(bot->GetGUID().GetCounter()))
            return false;

        return bot->InBattleground() && bot->GetBattleground() != nullptr;
    }

    bool IsOtherPocketBot(Player* self, Player* target)
    {
        if (!self || !target || self == target)
            return false;

        if (!GET_PLAYERBOT_AI(target))
            return false;                       // not a bot

        return IsArmed(target->GetGUID().GetCounter());
    }

    bool IsArmedForDiag(uint32 guidLow)
    {
        return IsArmed(guidLow);
    }

    uint32 OwnerForDiag(uint32 botGuidLow)
    {
        return OwnerOf(botGuidLow);
    }

    // Is this bot in `player`'s pocket? Either they own it, or it is armed and in
    // their group.
    bool OwnedBy(Player* player, Player* bot)
    {
        if (!player || !bot)
            return false;

        if (!IsArmed(bot->GetGUID().GetCounter()))
            return false;

        return OwnerOf(bot->GetGUID().GetCounter()) == player->GetGUID().GetCounter();
    }

    bool GuidOwnedBy(Player* player, ObjectGuid botGuid)
    {
        if (!player || botGuid.IsEmpty())
            return false;

        uint32 const low = botGuid.GetCounter();
        if (!IsArmed(low))
            return false;

        return OwnerOf(low) == player->GetGUID().GetCounter();
    }

    bool DispelRestrictionActive(Player* bot)
    {
        return PocketRulesApply(bot) && DispelsRestricted();
    }

    bool PartyFilterActive(Player* bot)
    {
        return PocketRulesApply(bot) && IgnoresOtherPartyMembers();
    }
}

// ---------------------------------------------------------------------------
class PocketBgPlayerScript : public PlayerScript
{
public:
    PocketBgPlayerScript()
        : PlayerScript("PocketBgPlayerScript", {
              PLAYERHOOK_ON_LOGIN,
              PLAYERHOOK_ON_UPDATE,
              PLAYERHOOK_ON_LOGOUT,
          })
    {
    }

    void OnPlayerLogin(Player* player) override
    {
        if (!player || !GET_PLAYERBOT_AI(player))
            return;

        ForgetApplied(player->GetGUID().GetCounter());

        PocketBg::RegisterPocketContexts();

        CleanEmptyFocus(GET_PLAYERBOT_AI(player));
        PocketBg::Update(player);
    }

    void OnPlayerLogout(Player* player) override
    {
        if (!player || !GET_PLAYERBOT_AI(player))
            return;

        PocketBg::ReleasePocketFollow(player);
        PocketBg::SyncPocketStrategy(player, false);
        PocketBg::ForgetIssues(player);
    }

    void OnPlayerUpdate(Player* player, uint32 /*p_time*/) override
    {
        if (!player || !GET_PLAYERBOT_AI(player))
            return;

        uint32 const low = player->GetGUID().GetCounter();
        uint32 const now = getMSTime();
        uint32 const interval = CfgIntervalMs();

        {
            std::lock_guard<std::mutex> lk(g_tickLock);
            auto it = g_lastCheckMs.find(low);
            if (it != g_lastCheckMs.end() && (now - it->second) < interval)
                return;
            g_lastCheckMs[low] = now;
        }

        PocketBg::Update(player);
    }
};

// ---------------------------------------------------------------------------
class PocketBgWorldScript : public WorldScript
{
public:
    PocketBgWorldScript() : WorldScript("PocketBgWorldScript", { WORLDHOOK_ON_STARTUP }) { }

    void OnStartup() override
    {
        PocketBg::RegisterPocketContexts();

        PocketBg::InstallDebuffLists();

        LoadArmed();
        LOG_INFO("module", "mod-pocket-bg: loaded, {} bot(s) with pocket mode on.", ArmedCount());
    }
};

// ---------------------------------------------------------------------------
class PocketBgCommandScript : public CommandScript
{
public:
    PocketBgCommandScript() : CommandScript("PocketBgCommandScript") { }

    ChatCommandTable GetCommands() const override
    {
        static ChatCommandTable pocketTable =
        {
            { "on",   HandleOn,   SEC_PLAYER, Console::No },
            { "off",  HandleOff,  SEC_PLAYER, Console::No },
            { "list", HandleList, SEC_PLAYER, Console::No },
            { "debug", HandleDebug, SEC_PLAYER, Console::No },
            { "",     HandleList, SEC_PLAYER, Console::No },
        };
        static ChatCommandTable table = { { "pocket", pocketTable } };
        return table;
    }

private:
    static std::string Trim(char const* args)
    {
        std::string s = args ? args : "";
        while (!s.empty() && (s.front() == ' ' || s.front() == '\t'))
            s.erase(s.begin());
        while (!s.empty() && (s.back() == ' ' || s.back() == '\t'))
            s.pop_back();
        return s;
    }

    static bool HandleDebug(ChatHandler* handler, char const* args)
    {
        Player* caller = handler->GetPlayer();
        if (!caller)
            return false;

        std::string const name = Trim(args);

        if (!name.empty())
        {
            Player* bot = ObjectAccessor::FindPlayerByName(name);
            if (!bot || !GET_PLAYERBOT_AI(bot))
            {
                handler->PSendSysMessage("Pocket mode: no bot called {}.", name);
                return true;
            }

            // Keep the same scope as .pocket: a player may only inspect their own.
            if (!PocketBg::OwnedBy(caller, bot))
            {
                handler->PSendSysMessage("Pocket mode: {} is not one of your pocket bots.", name);
                return true;
            }

            PocketBg::DumpDiagnostics(handler, bot);
            return true;
        }

        Group* group = caller->GetGroup();
        if (!group)
        {
            handler->PSendSysMessage("Pocket mode: you are not in a group. Use .pocket debug <bot>.");
            return true;
        }

        uint32 printed = 0;
        for (GroupReference* ref = group->GetFirstMember(); ref; ref = ref->next())
        {
            Player* member = ref->GetSource();
            if (!member || !PocketBg::OwnedBy(caller, member))
                continue;

            PocketBg::DumpDiagnostics(handler, member);
            ++printed;
        }

        if (!printed)
            handler->PSendSysMessage("Pocket mode: none of your bots are on. Use .pocket on <botName>.");

        return true;
    }

    static bool HandleOn(ChatHandler* handler, char const* args)
    {
        Player* caller = handler->GetPlayer();
        if (!caller)
            return false;

        std::string const name = Trim(args);

        // No argument: every bot in your party.
        if (name.empty())
        {
            uint32 count = 0;
            std::string names;

            if (Group* group = caller->GetGroup())
            {
                for (GroupReference* ref = group->GetFirstMember(); ref; ref = ref->next())
                {
                    Player* member = ref->GetSource();
                    if (!member || member == caller || !GET_PLAYERBOT_AI(member))
                        continue;

                    SetArmed(member->GetGUID().GetCounter(), caller->GetGUID().GetCounter(), true);
                    PocketBg::Update(member);
                    ++count;
                    names += (names.empty() ? "" : ", ") + member->GetName();
                }
            }

            if (!count)
            {
                handler->PSendSysMessage("PocketBg: no bots in your party. Use .pocket on <botName>.");
                return false;
            }

            handler->PSendSysMessage(
                "PocketBg: pocket mode ON for {}. Stays on until .pocket off <botName>.", names);
            return true;
        }

        Player* bot = ObjectAccessor::FindPlayerByName(name);
        if (!bot || !GET_PLAYERBOT_AI(bot))
        {
            handler->PSendSysMessage(
                "PocketBg: '{}' is not an online bot. Summon it first, then .pocket on {}.", name, name);
            return false;
        }

        SetArmed(bot->GetGUID().GetCounter(), caller->GetGUID().GetCounter(), true);
        PocketBg::Update(bot);
        handler->PSendSysMessage(
            "PocketBg: {} is on. In battlegrounds it follows you and only heals or cures you, "
            "itself, and other pocket bots - everyone else in the group is left alone. "
            "Everywhere else it behaves normally. Stays on until .pocket off {}.",
            bot->GetName(), bot->GetName());
        return true;
    }

    static bool HandleOff(ChatHandler* handler, char const* args)
    {
        Player* caller = handler->GetPlayer();
        if (!caller)
            return false;

        std::string const name = Trim(args);
        if (name.empty())
        {
            handler->PSendSysMessage("PocketBg: usage .pocket off <botName>");
            return false;
        }

        // Works whether or not the bot is currently logged in.
        ObjectGuid guid;
        std::string resolved = name;
        if (Player* bot = ObjectAccessor::FindPlayerByName(name))
        {
            guid = bot->GetGUID();
            resolved = bot->GetName();
        }
        else
        {
            guid = sCharacterCache->GetCharacterGuidByName(name);
            if (guid.IsEmpty())
            {
                handler->PSendSysMessage("PocketBg: no character named '{}'.", name);
                return false;
            }
        }

        SetArmed(guid.GetCounter(), 0, false);

        if (Player* online = ObjectAccessor::FindPlayer(guid))
        {
            Undo(online, false);
            if (PlayerbotAI* botAI = GET_PLAYERBOT_AI(online))
                botAI->TellMasterNoFacing("Pocket mode off: back to normal.");
        }

        handler->PSendSysMessage("PocketBg: {} is off.", resolved);
        return true;
    }

    static bool HandleList(ChatHandler* handler, char const* /*args*/)
    {
        Player* caller = handler->GetPlayer();

        uint32 printed = 0;

        for (uint32 low : ArmedList())
        {
            ObjectGuid const guid = ObjectGuid::Create<HighGuid::Player>(low);

            if (!PocketBg::GuidOwnedBy(caller, guid))
                continue;

            std::string name;
            if (!sCharacterCache->GetCharacterNameByGuid(guid, name))
                name = "#" + std::to_string(low);

            handler->PSendSysMessage("PocketBg: {} - ON{}", name,
                                     ObjectAccessor::FindPlayer(guid) ? "" : " (offline)");
            ++printed;
        }

        if (!printed)
            handler->PSendSysMessage("PocketBg: none of your bots are on. Use .pocket on <botName>.");

        return true;
    }
};

void AddPocketBgScripts()
{
    new PocketBgPlayerScript();
    new PocketBgWorldScript();
    new PocketBgCommandScript();
}
