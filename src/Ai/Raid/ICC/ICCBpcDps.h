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
#include "GenericSpellActions.h"
#include "Multiplier.h"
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

// Damage on a prince without Invocation of Blood turns into threat on the attacker (AddThreat(attacker, damage)), so
// any hit on the wrong prince pulled Valanar/Taldaram off the main tank onto DPS (prince melee 5-15 per wipe, 0/3 with the
// DPS switch alone, 11-23). Non-tanks don't cast or swing at a non-empowered prince at all.
class IccBpcNoWrongPrinceMultiplier : public Multiplier
{
public:
    IccBpcNoWrongPrinceMultiplier(PlayerbotAI* botAI) : Multiplier(botAI, "icc bpc no wrong prince") {}
    float GetValue(Action* action) override
    {
        if (botAI->IsTank(bot) || botAI->IsHeal(bot))
            return 1.0f;
        if (dynamic_cast<IccBpcDpsEmpoweredAction*>(action))
            return 1.0f;
        if (!dynamic_cast<CastSpellAction*>(action) && !dynamic_cast<AttackAction*>(action))
            return 1.0f;
        if (dynamic_cast<CastHealingSpellAction*>(action))
            return 1.0f;
        Unit* target = AI_VALUE(Unit*, "current target");
        if (!target)
            return 1.0f;
        uint32 const e = target->GetEntry();
        if (e != NPC_PRINCE_KELESETH && e != NPC_PRINCE_VALANAR && e != NPC_PRINCE_TALDARAM)
            return 1.0f;
        return botAI->HasAura("Invocation of Blood", target) ? 1.0f : 0.0f;
    }
};

#endif
