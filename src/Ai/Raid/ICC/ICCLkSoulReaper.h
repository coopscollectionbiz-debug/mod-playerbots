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
#include <list>
#include <cmath>
#include "MovementActions.h"
#include "Group.h"
#include "ICCShared.h"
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

// Defile (phases 2-3): upstream's escape lives in the "adds" action, whose trigger is off for anyone carrying Necrotic
// Plague (and a few other states), so those bots stood in it while it grew; at ilvl 264 Defile was 9 of 10 deaths in one
// wipe (tr-20261124-062811-5). Every bot within a Defile's current radius + 3 yd steps out to radius + 6, staying
// within 38 yd of the platform centre (the edge collapses after the first transition). Remorseless Winter keeps its
// own evacuation in the Winter action.
namespace IccLkDefile
{
    constexpr float CENTER_X = 503.0f, CENTER_Y = -2124.0f, SAFE_FROM_CENTER = 38.0f;

    inline float Radius(Unit const* defile, Difficulty diff)
    {
        for (uint32 const auraId : DEFILE_AURAS)
            if (Aura const* grow = defile->GetAura(auraId))
                return 6.0f + grow->GetStackAmount() *
                                  ((diff == RAID_DIFFICULTY_10MAN_HEROIC || diff == RAID_DIFFICULTY_10MAN_NORMAL) ? 1.4f : 0.95f);
        return 6.0f;
    }

    inline Creature* Threat(Player* bot, float margin)
    {
        std::list<Creature*> defiles;
        bot->GetCreatureListWithEntryInGrid(defiles, DEFILE_NPC_ID, 60.0f);
        Difficulty const diff = bot->GetRaidDifficulty();
        Creature* worst = nullptr;
        float worstGap = 0.0f;
        for (Creature* d : defiles)
        {
            if (!d || !d->IsAlive())
                continue;
            float const gap = Radius(d, diff) + margin - bot->GetExactDist2d(d);
            if (gap > worstGap)
            {
                worst = d;
                worstGap = gap;
            }
        }
        return worst;
    }
}

class IccLichKingDefileEscapeTrigger : public Trigger
{
public:
    IccLichKingDefileEscapeTrigger(PlayerbotAI* botAI) : Trigger(botAI, "icc lich king defile escape") {}
    bool IsActive() override
    {
        Creature* lk = IccLkSoulReaper::LichKing(bot);
        return lk && bot->IsAlive() && !IccBossHasRemorselessWinter(lk) && IccLkDefile::Threat(bot, 3.0f);
    }
};

class IccLichKingDefileEscapeAction : public MovementAction
{
public:
    IccLichKingDefileEscapeAction(PlayerbotAI* botAI) : MovementAction(botAI, "icc lich king defile escape") {}
    bool Execute(Event /*event*/) override
    {
        Creature* defile = IccLkDefile::Threat(bot, 3.0f);
        if (!defile)
            return false;
        float const want = IccLkDefile::Radius(defile, bot->GetRaidDifficulty()) + 6.0f;
        float const base = std::atan2(bot->GetPositionY() - defile->GetPositionY(), bot->GetPositionX() - defile->GetPositionX());
        for (float const turn : {0.0f, 0.6f, -0.6f, 1.2f, -1.2f, 1.8f, -1.8f, 2.4f, -2.4f, 3.14f})
        {
            float const x = defile->GetPositionX() + std::cos(base + turn) * want;
            float const y = defile->GetPositionY() + std::sin(base + turn) * want;
            if (std::hypot(x - IccLkDefile::CENTER_X, y - IccLkDefile::CENTER_Y) > IccLkDefile::SAFE_FROM_CENTER)
                continue;
            return MoveTo(bot->GetMapId(), x, y, bot->GetPositionZ(), false, false, false, false,
                          MovementPriority::MOVEMENT_FORCED);
        }
        return false;
    }
};

#endif
