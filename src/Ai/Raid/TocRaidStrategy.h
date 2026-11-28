/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

// Trial of the Crusader (649), header-only. There was no playerbots ToC strategy; the raid became runnable with DC
// 03811a5 (Barrett-started stages). First run, tr-20261128-005529-1: Gormok wipe at 49% / 148 s, Fire Bomb 8 of 11
// deaths. Snobold Vassals throw Fire Bombs that leave a patch (NPC 34854, 60 s) hitting 4.4k within 5 yd (66320).

#ifndef PLAYERBOTS_TOCRAIDSTRATEGY_H
#define PLAYERBOTS_TOCRAIDSTRATEGY_H

#include <cmath>
#include <list>

#include "Creature.h"
#include "LastMovementValue.h"
#include "MovementActions.h"
#include "NamedObjectContext.h"
#include "Player.h"
#include "PlayerbotAI.h"
#include "Strategy.h"
#include "Trigger.h"

namespace TocRaid
{
    // Ground hazards and their clearance. Second run set (tp-20261128-010049-1, Beasts killed 2/3, Jaraxxus 1/3):
    // Slime Pool (35176, Jormungar, grows over 30 s) 4-7 deaths, Legion Flame (34784, Jaraxxus trail) 9 in one wipe.
    struct Hazard { uint32 entry; float clear; };
    constexpr Hazard HAZARDS[] = { { 34854, 6.5f } /*Fire Bomb*/, { 35176, 9.0f } /*Slime Pool*/,
                                   { 34784, 4.5f } /*Legion Flame*/ };

    inline void Nearby(Player* bot, std::list<std::pair<Creature*, float>>& out)
    {
        for (Hazard const& h : HAZARDS)
        {
            std::list<Creature*> l;
            bot->GetCreatureListWithEntryInGrid(l, h.entry, 30.0f);
            for (Creature* c : l)
                if (c->IsAlive())
                    out.emplace_back(c, h.clear);
        }
    }
}

class TocFireBombTrigger : public Trigger
{
public:
    TocFireBombTrigger(PlayerbotAI* botAI) : Trigger(botAI, "toc fire bomb") {}
    bool IsActive() override
    {
        std::list<std::pair<Creature*, float>> hz;
        TocRaid::Nearby(bot, hz);
        for (auto const& [c, clear] : hz)
            if (bot->GetExactDist2d(c) < clear)
                return true;
        return false;
    }
};

class TocFireBombAction : public MovementAction
{
public:
    TocFireBombAction(PlayerbotAI* botAI) : MovementAction(botAI, "toc fire bomb") {}
    bool Execute(Event /*event*/) override
    {
        std::list<std::pair<Creature*, float>> hz;
        TocRaid::Nearby(bot, hz);
        if (hz.empty())
            return false;
        if (!bot->isMoving())
            context->GetValue<LastMovement&>("last movement")->Get().lastdelayTime = 0;
        for (float r = 4.0f; r <= 16.0f; r += 3.0f)
            for (int i = 0; i < 16; ++i)
            {
                float const a = float(i) * float(M_PI) / 8.0f;
                float const x = bot->GetPositionX() + r * std::cos(a), y = bot->GetPositionY() + r * std::sin(a);
                bool clear = true;
                for (auto const& [c, need] : hz)
                    if (c->GetExactDist2d(x, y) < need + 1.0f)
                    {
                        clear = false;
                        break;
                    }
                if (clear && bot->IsWithinLOS(x, y, bot->GetPositionZ() + 1.0f) &&
                    MoveTo(bot->GetMapId(), x, y, bot->GetPositionZ(), false, false, false, false,
                           MovementPriority::MOVEMENT_FORCED))
                    return true;
            }
        return false;
    }
};

class RaidTocStrategy : public Strategy
{
public:
    RaidTocStrategy(PlayerbotAI* ai) : Strategy(ai) {}
    std::string const getName() override { return "totc"; }
    void InitTriggers(std::vector<TriggerNode*>& triggers) override
    {
        triggers.push_back(new TriggerNode("toc fire bomb", { NextAction("toc fire bomb", ACTION_EMERGENCY + 2) }));
    }
};

class RaidTocTriggerContext : public NamedObjectContext<Trigger>
{
public:
    RaidTocTriggerContext() { creators["toc fire bomb"] = &RaidTocTriggerContext::fire_bomb; }

private:
    static Trigger* fire_bomb(PlayerbotAI* ai) { return new TocFireBombTrigger(ai); }
};

class RaidTocActionContext : public NamedObjectContext<Action>
{
public:
    RaidTocActionContext() { creators["toc fire bomb"] = &RaidTocActionContext::fire_bomb; }

private:
    static Action* fire_bomb(PlayerbotAI* ai) { return new TocFireBombAction(ai); }
};

#endif
