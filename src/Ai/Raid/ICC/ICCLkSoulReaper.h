/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

// ICC Lich King phase 2+: Soul Reaper marks the current tank and hits it for heavy shadow damage 5 s later; the
// other tank must taunt. The upstream strategy has no swap: every ilvl 245-264 run (11-23) survived phase 1 and the
// first transition, then the main tank died 10-70 s into phase 2 and the Lich King's melee took the raid within
// 30 s (melee 6-10 per run). A tank without Soul Reaper taunts him whenever his target is a tank carrying it.

#ifndef PLAYERBOTS_ICCLKSOULREAPER_H
#define PLAYERBOTS_ICCLKSOULREAPER_H

#include "Action.h"
#include "ICCTriggers.h"
#include "Playerbots.h"
#include "Trigger.h"

namespace IccLkSoulReaper
{
    inline Creature* LichKing(Player* bot)
    {
        Creature* lk = bot->FindNearestCreature(NPC_THE_LICH_KING, 100.0f, true);
        return lk && lk->IsInCombat() ? lk : nullptr;
    }
}

class IccLichKingSoulReaperTrigger : public Trigger
{
public:
    IccLichKingSoulReaperTrigger(PlayerbotAI* botAI) : Trigger(botAI, "icc lich king soul reaper") {}
    bool IsActive() override
    {
        if (!botAI->IsTank(bot) || botAI->HasAura("Soul Reaper", bot))
            return false;
        Creature* lk = IccLkSoulReaper::LichKing(bot);
        if (!lk)
            return false;
        Unit* victim = lk->GetVictim();
        return victim && victim != bot && victim->IsPlayer() && botAI->IsTank(victim->ToPlayer()) &&
               botAI->HasAura("Soul Reaper", victim);
    }
};

class IccLichKingSoulReaperTauntAction : public Action
{
public:
    IccLichKingSoulReaperTauntAction(PlayerbotAI* botAI) : Action(botAI, "icc lich king soul reaper taunt") {}
    bool Execute(Event /*event*/) override
    {
        Creature* lk = IccLkSoulReaper::LichKing(bot);
        if (!lk)
            return false;
        for (char const* spell : { "taunt", "growl", "hand of reckoning", "dark command" })
            if (botAI->CanCastSpell(spell, lk) && botAI->CastSpell(spell, lk))
                return true;
        return false;
    }
};

#endif
