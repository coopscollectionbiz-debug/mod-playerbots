/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

// Assembly of Iron: Steelbreaker's Fusion Punch is ~20k Nature + 15k/s Nature DoT on the tank. Warcraft Wiki (Assembly
// of Iron, Strategy): the DoT is a magic debuff, dispel it (Cleanse, Dispel Magic, Devour Magic). The 11-27 sets lost
// the tanks to Fusion Punch + melee (0/3, wipes in 121-524 s). Healers that can magic-dispel take it off at once.

#ifndef PLAYERBOTS_ULDIRONCOUNCIL_H
#define PLAYERBOTS_ULDIRONCOUNCIL_H

#include <cstring>

#include "Group.h"
#include "Log.h"
#include "Player.h"
#include "PlayerbotAI.h"
#include "Trigger.h"
#include "Action.h"
#include "AttackAction.h"

namespace UldIron
{
    inline bool HasFusionPunch(Unit* u)
    {
        for (auto const& [id, app] : u->GetAppliedAuras())
            if (std::strcmp(app->GetBase()->GetSpellInfo()->SpellName[0], "Fusion Punch") == 0)
                return true;
        return false;
    }

    inline Player* Punched(Player* bot)
    {
        if (Group* g = bot->GetGroup())
            for (GroupReference* ref = g->GetFirstMember(); ref; ref = ref->next())
                if (Player* m = ref->GetSource())
                    if (m->IsAlive() && m->GetMapId() == bot->GetMapId() && bot->GetExactDist(m) < 40.0f && HasFusionPunch(m))
                        return m;
        return nullptr;
    }

    constexpr char const* DISPELS[] = { "cleanse", "dispel magic" };
}

class IronFusionPunchDispelTrigger : public Trigger
{
public:
    IronFusionPunchDispelTrigger(PlayerbotAI* botAI) : Trigger(botAI, "iron fusion punch dispel") {}
    bool IsActive() override
    {
        if (bot->GetMapId() != 603 || !botAI->IsHeal(bot))
            return false;
        Player* p = UldIron::Punched(bot);
        if (!p)
            return false;
        for (char const* s : UldIron::DISPELS)
            if (botAI->CanCastSpell(s, p))
                return true;
        return false;
    }
};

class IronFusionPunchDispelAction : public Action
{
public:
    IronFusionPunchDispelAction(PlayerbotAI* botAI) : Action(botAI, "iron fusion punch dispel") {}
    bool Execute(Event /*event*/) override
    {
        Player* p = UldIron::Punched(bot);
        if (!p)
            return false;
        for (char const* s : UldIron::DISPELS)
            if (botAI->CanCastSpell(s, p) && botAI->CastSpell(s, p))
            {
                LOG_INFO("playerbots", "[Uld Iron fusion punch] {} {} on {} ({}% hp)", bot->GetName(), s, p->GetName(),
                         uint32(p->GetHealthPct()));
                return true;
            }
        return false;
    }
};

// Tank layout (Warcraft Wiki, Strategy: Steelbreaker and Molgeim in the front corners, Brundir at the back - one tank
// each). With 2 tanks one boss was always loose; with 3 the third tank still never picked one up (tp-20261201-040916-2:
// Molgeim / Brundir melee 6-9 of 11-12 deaths). With 3+ tanks: main tank Steelbreaker, the next tank Molgeim, the next
// Brundir; each taunts its boss back when it is on someone else. (11-27: an assignment with only 2 tanks was worse.)
namespace UldIron
{
    constexpr uint32 STEELBREAKER = 32867, MOLGEIM = 32927, BRUNDIR = 32857;

    inline uint32 AssignedBoss(Player* bot)
    {
        Group* g = bot->GetGroup();
        if (!g || !PlayerbotAI::IsTank(bot))
            return 0;
        if (PlayerbotAI::IsMainTank(bot))
            return STEELBREAKER;
        uint32 idx = 0, tanks = 0;
        int mine = -1;
        for (GroupReference* ref = g->GetFirstMember(); ref; ref = ref->next())
            if (Player* m = ref->GetSource())
                if (PlayerbotAI::IsTank(m))
                {
                    ++tanks;
                    if (PlayerbotAI::IsMainTank(m))
                        continue;
                    if (m == bot)
                        mine = int(idx);
                    ++idx;
                }
        if (tanks < 3 || mine < 0)
            return 0;
        return mine == 0 ? MOLGEIM : (mine == 1 ? BRUNDIR : 0);
    }

    constexpr char const* TAUNTS[] = { "growl", "taunt", "dark command", "hand of reckoning", "righteous defense" };
}

class IronTankAssignTrigger : public Trigger
{
public:
    IronTankAssignTrigger(PlayerbotAI* botAI) : Trigger(botAI, "iron tank assign") {}
    bool IsActive() override
    {
        if (bot->GetMapId() != 603)
            return false;
        uint32 const e = UldIron::AssignedBoss(bot);
        if (!e)
            return false;
        Creature* b = bot->FindNearestCreature(e, 80.0f, true);
        if (!b || !b->IsInCombat())
            return false;
        Unit* cur = botAI->GetUnit(bot->GetTarget());
        return cur != b || (b->GetVictim() && b->GetVictim() != bot);
    }
};

class IronTankAssignAction : public AttackAction
{
public:
    IronTankAssignAction(PlayerbotAI* botAI) : AttackAction(botAI, "iron tank assign") {}
    bool Execute(Event /*event*/) override
    {
        uint32 const e = UldIron::AssignedBoss(bot);
        Creature* b = e ? bot->FindNearestCreature(e, 80.0f, true) : nullptr;
        if (!b)
            return false;
        if (b->GetVictim() && b->GetVictim() != bot)
            for (char const* t : UldIron::TAUNTS)
                if (botAI->CanCastSpell(t, b) && botAI->CastSpell(t, b))
                {
                    LOG_INFO("playerbots", "[Uld Iron tanks] {} taunts {} off {} ({})", bot->GetName(), b->GetName(),
                             b->GetVictim()->GetName(), t);
                    return true;
                }
        Unit* cur = botAI->GetUnit(bot->GetTarget());
        return cur != b && Attack(b);
    }
};

#endif
