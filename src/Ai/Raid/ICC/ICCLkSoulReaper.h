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
#include "Group.h"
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

// Infest (phase 2): a raid-wide shadow dot that keeps growing until the target is healed above 90% health. The
// upstream strategy has none of it; with the Soul Reaper swap the raid reached phase 2 and Infest became the top
// killer (7 of 8 deaths in tr-20261123-204103-6). Healers put their fast party heals first while anyone carrying
// Infest is below 90%.
class IccLichKingInfestTrigger : public Trigger
{
public:
    IccLichKingInfestTrigger(PlayerbotAI* botAI) : Trigger(botAI, "icc lich king infest") {}
    bool IsActive() override
    {
        if (!botAI->IsHeal(bot) || !IccLkSoulReaper::LichKing(bot))
            return false;
        Group* group = bot->GetGroup();
        if (!group)
            return false;
        for (GroupReference* ref = group->GetFirstMember(); ref; ref = ref->next())
        {
            Player* m = ref->GetSource();
            if (m && m->IsAlive() && m->GetMapId() == bot->GetMapId() && m->GetHealthPct() < 90.0f &&
                botAI->HasAura("Infest", m) && bot->GetDistance(m) < 40.0f)
                return true;
        }
        return false;
    }
};

#endif
