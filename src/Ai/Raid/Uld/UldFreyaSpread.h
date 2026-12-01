/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

// Freya Detonating Lasher wave (10 per wave, untankable, each Flame Lash switches to a random enemy). Warcraft Wiki
// (Freya tactics): spread out, and do not AoE them all at one spot. Normal-mode baseline tr-20261201-021228-1: the
// whole raid stood 1-9 yd from Freya; the bear tank took 16 lasher swings + 7 Flame Lashes in 6 s, Lasher melee 10 of
// 12 deaths. While 3+ lashers are up, every non-tank holds its own slot on an 18 yd ring round Freya (~12 yd apart,
// every slot within 40 yd of every other for healers). Tanks keep Freya.

#ifndef PLAYERBOTS_ULDFREYASPREAD_H
#define PLAYERBOTS_ULDFREYASPREAD_H

#include <cmath>
#include <list>

#include "Creature.h"
#include "Group.h"
#include "LastMovementValue.h"
#include "Log.h"
#include "MovementActions.h"
#include "Player.h"
#include "PlayerbotAI.h"
#include "Trigger.h"

namespace UldFreyaSpread
{
    constexpr uint32 FREYA = 32906, LASHER = 32918;

    inline Creature* Freya(Player* bot)
    {
        Creature* f = bot->FindNearestCreature(FREYA, 80.0f, true);
        return f && f->IsInCombat() ? f : nullptr;
    }

    inline uint32 Lashers(Player* bot)
    {
        std::list<Creature*> l;
        bot->GetCreatureListWithEntryInGrid(l, LASHER, 70.0f);
        uint32 n = 0;
        for (Creature* c : l)
            if (c->IsAlive())
                ++n;
        return n;
    }

    inline bool Slot(Player* bot, Creature* freya, float& x, float& y)
    {
        Group* g = bot->GetGroup();
        if (!g)
            return false;
        uint32 idx = 0, n = 0;
        for (GroupReference* ref = g->GetFirstMember(); ref; ref = ref->next())
            if (Player* m = ref->GetSource())
                if (!PlayerbotAI::IsTank(m))
                {
                    if (m == bot)
                        idx = n;
                    ++n;
                }
        if (!n)
            return false;
        float const a = 2.0f * float(M_PI) * float(idx) / float(n);
        x = freya->GetPositionX() + 18.0f * std::cos(a);
        y = freya->GetPositionY() + 18.0f * std::sin(a);
        return true;
    }
}

class FreyaLasherSpreadTrigger : public Trigger
{
public:
    FreyaLasherSpreadTrigger(PlayerbotAI* botAI) : Trigger(botAI, "freya lasher spread") {}
    bool IsActive() override
    {
        if (bot->GetMapId() != 603 || PlayerbotAI::IsTank(bot))
            return false;
        Creature* f = UldFreyaSpread::Freya(bot);
        if (!f || UldFreyaSpread::Lashers(bot) < 3)
            return false;
        float x, y;
        return UldFreyaSpread::Slot(bot, f, x, y) && bot->GetExactDist2d(x, y) > 3.0f;
    }
};

class FreyaLasherSpreadAction : public MovementAction
{
public:
    FreyaLasherSpreadAction(PlayerbotAI* botAI) : MovementAction(botAI, "freya lasher spread") {}
    bool Execute(Event /*event*/) override
    {
        Creature* f = UldFreyaSpread::Freya(bot);
        float x, y;
        if (!f || !UldFreyaSpread::Slot(bot, f, x, y))
            return false;
        if (!bot->isMoving())
            context->GetValue<LastMovement&>("last movement")->Get().lastdelayTime = 0;
        static uint32 lastLog = 0;
        if (getMSTimeDiff(lastLog, getMSTime()) > 4000)
        {
            lastLog = getMSTime();
            LOG_INFO("playerbots", "[Uld Freya spread] {} to ring slot {:.1f}yd away ({} lashers)", bot->GetName(),
                     bot->GetExactDist2d(x, y), UldFreyaSpread::Lashers(bot));
        }
        return MoveTo(bot->GetMapId(), x, y, f->GetPositionZ(), false, false, false, false, MovementPriority::MOVEMENT_COMBAT);
    }
};

#endif
