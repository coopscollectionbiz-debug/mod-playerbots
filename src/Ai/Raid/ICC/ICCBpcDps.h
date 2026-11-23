/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

// ICC Blood Prince Council: a prince without Invocation of Blood takes no damage (boss_blood_prince_council.cpp
// DamageTaken: damage turns into threat). The tanks mark the empowered prince with a skull, but DPS kept hitting the
// prince they started on, so every wipe ended with the council at "0%" (1 kill in 6, 11-23). DPS switch to whichever
// prince holds Invocation of Blood.

#ifndef PLAYERBOTS_ICCBPCDPS_H
#define PLAYERBOTS_ICCBPCDPS_H

#include "AttackAction.h"
#include "ICCTriggers.h"
#include "Playerbots.h"
#include "Trigger.h"

namespace IccBpcDps
{
    inline Unit* EmpoweredPrince(PlayerbotAI* botAI, Player* bot)
    {
        for (uint32 entry : { uint32(NPC_PRINCE_KELESETH), uint32(NPC_PRINCE_VALANAR), uint32(NPC_PRINCE_TALDARAM) })
            if (Creature* p = bot->FindNearestCreature(entry, 100.0f, true))
                if (p->IsInCombat() && botAI->HasAura("Invocation of Blood", p))
                    return p;
        return nullptr;
    }
}

class IccBpcDpsEmpoweredTrigger : public Trigger
{
public:
    IccBpcDpsEmpoweredTrigger(PlayerbotAI* botAI) : Trigger(botAI, "icc bpc dps empowered") {}
    bool IsActive() override
    {
        if (botAI->IsTank(bot) || botAI->IsHeal(bot))
            return false;
        Unit* prince = IccBpcDps::EmpoweredPrince(botAI, bot);
        return prince && AI_VALUE(Unit*, "current target") != prince;
    }
};

class IccBpcDpsEmpoweredAction : public AttackAction
{
public:
    IccBpcDpsEmpoweredAction(PlayerbotAI* botAI) : AttackAction(botAI, "icc bpc dps empowered") {}
    bool Execute(Event /*event*/) override
    {
        Unit* prince = IccBpcDps::EmpoweredPrince(botAI, bot);
        return prince && Attack(prince);
    }
};

#endif
