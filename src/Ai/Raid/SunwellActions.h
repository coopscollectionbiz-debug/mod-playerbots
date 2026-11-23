/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

// Sunwell Plateau Eredar Twins: Grand Warlock Alythess's fire (WHE 11-22). Even with +140 fire resistance the raid died
// to it (Conflagration 27, Burn 14 of 49 deaths in one wipe, tp-20261122-074621-2):
//  - Conflagration (45342): an 8 yd fire area with a 1 s damage tick on a random target, so bots stacked together all
//    burn. Ranged and healers near Alythess keep more than 8 yd from every other group member.
//  - Blaze (45235/45236): leaves a fire patch (gameobject 187366, 5 yd) under the tank, which is Burn (46394).
//    Anybody within 6 yd of a patch steps 8 yd out of it.

#ifndef PLAYERBOTS_SUNWELLACTIONS_H
#define PLAYERBOTS_SUNWELLACTIONS_H

#include <cmath>
#include <list>

#include "Action.h"
#include "Creature.h"
#include "GameObject.h"
#include "Group.h"
#include "MovementActions.h"
#include "NamedObjectContext.h"
#include "Player.h"
#include "PlayerbotAI.h"
#include "Random.h"
#include "SpellAuras.h"
#include "Trigger.h"

namespace SunwellEredar
{
    constexpr uint32 MAP = 580;
    constexpr uint32 NPC_ALYTHESS = 25166;
    constexpr uint32 GO_BLAZE = 187366;
    constexpr float BLAZE_AVOID = 6.0f;
    constexpr float BLAZE_STEP = 8.0f;
    constexpr float SPREAD = 8.5f;
    constexpr float SPREAD_STEP = 4.0f;
    // Spreading from every neighbour kept 25 bots moving and the fight ran into the 6-minute enrage (wipes at 5% and 3%
    // after 406/465 s, tp-20261122-100907-1). Move only out of a real clump.
    constexpr uint32 SPREAD_MIN_NEIGHBOURS = 3;

    inline Creature* FightingAlythess(Player* bot)
    {
        if (!bot || !bot->IsAlive() || bot->GetMapId() != MAP || !bot->IsInCombat())
            return nullptr;
        Creature* a = bot->FindNearestCreature(NPC_ALYTHESS, 100.0f, true);
        return a && a->IsInCombat() ? a : nullptr;
    }

    constexpr uint32 NPC_SACROLASH = 25165;
    constexpr float LEASH_SAFE = 35.0f;

    // Either twin dragged 50 yd from home casts Fireblast on the whole raid (CheckInRoom): an avoidance step that ended
    // far out walked a tank and her twin past it (tr-20261122-095342-2, Fireblast x14). Keep every step within 35 yd
    // of both twins' homes.
    inline bool InsideLeash(Player* bot, float x, float y)
    {
        for (uint32 entry : {NPC_ALYTHESS, NPC_SACROLASH})
            if (Creature* twin = bot->FindNearestCreature(entry, 150.0f, true))
                if (twin->GetHomePosition().GetExactDist2d(x, y) > LEASH_SAFE)
                    return false;
        return true;
    }

    inline bool InBlaze(WorldObject* from, float x, float y, float radius)
    {
        std::list<GameObject*> fires;
        from->GetGameObjectListWithEntryInGrid(fires, GO_BLAZE, 40.0f);
        for (GameObject* go : fires)
            if (go && go->isSpawned() && go->GetDistance2d(x, y) < radius)
                return true;
        return false;
    }

    inline GameObject* NearestBlaze(Player* bot)
    {
        std::list<GameObject*> fires;
        bot->GetGameObjectListWithEntryInGrid(fires, GO_BLAZE, BLAZE_AVOID);
        GameObject* best = nullptr;
        for (GameObject* go : fires)
            if (go && go->isSpawned() && (!best || bot->GetDistance2d(go) < bot->GetDistance2d(best)))
                best = go;
        return best;
    }

    // Centre of the group members closer than SPREAD, or false if nobody is.
    inline bool CrowdCentre(Player* bot, float& cx, float& cy)
    {
        Group* group = bot->GetGroup();
        if (!group)
            return false;
        float sx = 0.0f, sy = 0.0f;
        uint32 n = 0;
        for (GroupReference* ref = group->GetFirstMember(); ref; ref = ref->next())
        {
            Player* m = ref->GetSource();
            if (!m || m == bot || !m->IsAlive() || m->GetMapId() != bot->GetMapId() || bot->GetDistance2d(m) >= SPREAD)
                continue;
            sx += m->GetPositionX();
            sy += m->GetPositionY();
            ++n;
        }
        if (n < SPREAD_MIN_NEIGHBOURS)
            return false;
        cx = sx / n;
        cy = sy / n;
        return true;
    }

    inline bool Spreads(PlayerbotAI* botAI, Player* bot)
    {
        return !botAI->IsTank(bot) && (botAI->IsRanged(bot) || botAI->IsHeal(bot));
    }
}

class EredarBlazeTrigger : public Trigger
{
public:
    EredarBlazeTrigger(PlayerbotAI* botAI) : Trigger(botAI, "eredar blaze") {}
    bool IsActive() override { return SunwellEredar::FightingAlythess(bot) && SunwellEredar::NearestBlaze(bot); }
};

class EredarConflagrationSpreadTrigger : public Trigger
{
public:
    EredarConflagrationSpreadTrigger(PlayerbotAI* botAI) : Trigger(botAI, "eredar conflagration spread") {}
    bool IsActive() override
    {
        float cx, cy;
        return SunwellEredar::FightingAlythess(bot) && SunwellEredar::Spreads(botAI, bot) &&
               SunwellEredar::CrowdCentre(bot, cx, cy);
    }
};

class EredarMoveOutOfBlazeAction : public MovementAction
{
public:
    EredarMoveOutOfBlazeAction(PlayerbotAI* botAI) : MovementAction(botAI, "eredar move out of blaze") {}
    bool Execute(Event /*event*/) override
    {
        GameObject* fire = SunwellEredar::NearestBlaze(bot);
        if (!fire)
            return false;
        float const base = std::atan2(bot->GetPositionY() - fire->GetPositionY(), bot->GetPositionX() - fire->GetPositionX());
        // Straight away from the patch first, then fan out so the step does not land in the next patch.
        for (float const turn : {0.0f, 0.6f, -0.6f, 1.2f, -1.2f, 1.8f, -1.8f})
        {
            float const x = bot->GetPositionX() + std::cos(base + turn) * SunwellEredar::BLAZE_STEP;
            float const y = bot->GetPositionY() + std::sin(base + turn) * SunwellEredar::BLAZE_STEP;
            if (SunwellEredar::InBlaze(bot, x, y, SunwellEredar::BLAZE_AVOID) || !SunwellEredar::InsideLeash(bot, x, y))
                continue;
            return MoveTo(bot->GetMapId(), x, y, bot->GetPositionZ(), false, false, false, false,
                          MovementPriority::MOVEMENT_COMBAT);
        }
        return false;
    }
};

class EredarConflagrationSpreadAction : public MovementAction
{
public:
    EredarConflagrationSpreadAction(PlayerbotAI* botAI) : MovementAction(botAI, "eredar conflagration spread") {}
    bool Execute(Event /*event*/) override
    {
        Creature* alythess = SunwellEredar::FightingAlythess(bot);
        float cx, cy;
        if (!alythess || !SunwellEredar::CrowdCentre(bot, cx, cy))
            return false;
        float base = std::atan2(bot->GetPositionY() - cy, bot->GetPositionX() - cx);
        if (bot->GetDistance2d(cx, cy) < 0.5f)
            base = frand(0.0f, 2.0f * float(M_PI));
        for (float const turn : {0.0f, 0.7f, -0.7f, 1.4f, -1.4f})
        {
            float const x = bot->GetPositionX() + std::cos(base + turn) * SunwellEredar::SPREAD_STEP;
            float const y = bot->GetPositionY() + std::sin(base + turn) * SunwellEredar::SPREAD_STEP;
            // Stay in casting range of Alythess and out of the fire patches.
            if (alythess->GetDistance2d(x, y) > 32.0f || SunwellEredar::InBlaze(bot, x, y, SunwellEredar::BLAZE_AVOID) ||
                !SunwellEredar::InsideLeash(bot, x, y))
                continue;
            return MoveTo(bot->GetMapId(), x, y, bot->GetPositionZ(), false, false, false, false,
                          MovementPriority::MOVEMENT_COMBAT);
        }
        return false;
    }
};

// Sunwell Brutallus (24882): Stomp (45185) cuts his target's armor and Meteor Slash (45150) stacks fire damage taken on
// everyone in front; one tank holding him through it died (Brutallus melee 16-18 per wipe, 11-22). Tank swap: a tank
// without Stomp taunts him whenever his target is another tank carrying Stomp.
namespace SunwellBrutallus
{
    constexpr uint32 kBrutallus = 24882;
    constexpr uint32 SPELL_STOMP = 45185;
    constexpr uint32 SPELL_METEOR_SLASH = 45150;

    inline uint32 SlashStacks(Unit* u)
    {
        Aura* a = u ? u->GetAura(SPELL_METEOR_SLASH) : nullptr;
        return a ? a->GetStackAmount() : 0;
    }

    inline Creature* Boss(Player* bot)
    {
        Creature* b = bot->FindNearestCreature(kBrutallus, 60.0f, true);
        return b && b->IsInCombat() ? b : nullptr;
    }
}

class BrutallusTankSwapTrigger : public Trigger
{
public:
    BrutallusTankSwapTrigger(PlayerbotAI* botAI) : Trigger(botAI, "brutallus tank swap") {}
    bool IsActive() override
    {
        // Swap on Stomp, or when the tank carries 3+ Meteor Slash stacks (tanks died at x5, tp-20261123-090250-2) and
        // this tank has at most 1 (stacks last 64 s, so three rotating tanks shed them).
        if (!botAI->IsTank(bot) || bot->HasAura(SunwellBrutallus::SPELL_STOMP) || SunwellBrutallus::SlashStacks(bot) > 1)
            return false;
        Creature* boss = SunwellBrutallus::Boss(bot);
        if (!boss)
            return false;
        Unit* victim = boss->GetVictim();
        return victim && victim != bot && victim->IsPlayer() && botAI->IsTank(victim->ToPlayer()) &&
               (victim->HasAura(SunwellBrutallus::SPELL_STOMP) || SunwellBrutallus::SlashStacks(victim) >= 3);
    }
};

class BrutallusTauntAction : public Action
{
public:
    BrutallusTauntAction(PlayerbotAI* botAI) : Action(botAI, "brutallus taunt") {}
    bool Execute(Event /*event*/) override
    {
        Creature* boss = SunwellBrutallus::Boss(bot);
        if (!boss)
            return false;
        for (char const* spell : { "taunt", "growl", "hand of reckoning", "dark command" })
            if (botAI->CanCastSpell(spell, boss) && botAI->CastSpell(spell, boss))
                return true;
        return false;
    }
};

// Brutallus Burn (46394, 60 s): its periodic trigger 45151 burns everyone within 2 yd of the carrier, and the stacked
// raid passed it on until the run ended (11-23: "no lethal hit" 12-18 deaths per Brutallus run, the dot ticks). A
// non-tank carrying Burn with anybody within 3.5 yd steps 6 yd away from them, staying in reach of the boss.
namespace SunwellBrutallus
{
    constexpr uint32 SPELL_BURN_DAMAGE = 46394;
    constexpr float BURN_CLEAR = 3.5f;
    constexpr float BURN_STEP = 6.0f;

    inline bool NeighbourCentre(Player* bot, float radius, float& cx, float& cy)
    {
        Group* group = bot->GetGroup();
        if (!group)
            return false;
        float sx = 0.0f, sy = 0.0f;
        uint32 n = 0;
        for (GroupReference* ref = group->GetFirstMember(); ref; ref = ref->next())
        {
            Player* m = ref->GetSource();
            if (!m || m == bot || !m->IsAlive() || m->GetMapId() != bot->GetMapId() || bot->GetDistance2d(m) >= radius)
                continue;
            sx += m->GetPositionX();
            sy += m->GetPositionY();
            ++n;
        }
        if (!n)
            return false;
        cx = sx / n;
        cy = sy / n;
        return true;
    }
}

class BrutallusBurnTrigger : public Trigger
{
public:
    BrutallusBurnTrigger(PlayerbotAI* botAI) : Trigger(botAI, "brutallus burn") {}
    bool IsActive() override
    {
        float cx, cy;
        return !botAI->IsTank(bot) && bot->HasAura(SunwellBrutallus::SPELL_BURN_DAMAGE) && SunwellBrutallus::Boss(bot) &&
               SunwellBrutallus::NeighbourCentre(bot, SunwellBrutallus::BURN_CLEAR, cx, cy);
    }
};

class BrutallusBurnSpreadAction : public MovementAction
{
public:
    BrutallusBurnSpreadAction(PlayerbotAI* botAI) : MovementAction(botAI, "brutallus burn spread") {}
    bool Execute(Event /*event*/) override
    {
        Creature* boss = SunwellBrutallus::Boss(bot);
        float cx, cy;
        if (!boss || !SunwellBrutallus::NeighbourCentre(bot, SunwellBrutallus::BURN_CLEAR, cx, cy))
            return false;
        float base = std::atan2(bot->GetPositionY() - cy, bot->GetPositionX() - cx);
        if (bot->GetDistance2d(cx, cy) < 0.5f)
            base = frand(0.0f, 2.0f * float(M_PI));
        for (float const turn : {0.0f, 0.8f, -0.8f, 1.6f, -1.6f, 2.4f, -2.4f})
        {
            float const x = bot->GetPositionX() + std::cos(base + turn) * SunwellBrutallus::BURN_STEP;
            float const y = bot->GetPositionY() + std::sin(base + turn) * SunwellBrutallus::BURN_STEP;
            if (boss->GetDistance2d(x, y) > 30.0f || !bot->IsWithinLOS(x, y, bot->GetPositionZ()))
                continue;
            return MoveTo(bot->GetMapId(), x, y, bot->GetPositionZ(), false, false, false, false,
                          MovementPriority::MOVEMENT_COMBAT);
        }
        return false;
    }
};

class RaidSunwellTriggerContext : public NamedObjectContext<Trigger>
{
public:
    RaidSunwellTriggerContext()
    {
        creators["eredar blaze"] = &RaidSunwellTriggerContext::blaze;
        creators["eredar conflagration spread"] = &RaidSunwellTriggerContext::spread;
        creators["brutallus tank swap"] = &RaidSunwellTriggerContext::brutallus_swap;
        creators["brutallus burn"] = &RaidSunwellTriggerContext::brutallus_burn;
    }

private:
    static Trigger* blaze(PlayerbotAI* ai) { return new EredarBlazeTrigger(ai); }
    static Trigger* spread(PlayerbotAI* ai) { return new EredarConflagrationSpreadTrigger(ai); }
    static Trigger* brutallus_swap(PlayerbotAI* ai) { return new BrutallusTankSwapTrigger(ai); }
    static Trigger* brutallus_burn(PlayerbotAI* ai) { return new BrutallusBurnTrigger(ai); }
};

class RaidSunwellActionContext : public NamedObjectContext<Action>
{
public:
    RaidSunwellActionContext()
    {
        creators["eredar move out of blaze"] = &RaidSunwellActionContext::blaze;
        creators["eredar conflagration spread"] = &RaidSunwellActionContext::spread;
        creators["brutallus taunt"] = &RaidSunwellActionContext::brutallus_taunt;
        creators["brutallus burn spread"] = &RaidSunwellActionContext::brutallus_burn;
    }

private:
    static Action* blaze(PlayerbotAI* ai) { return new EredarMoveOutOfBlazeAction(ai); }
    static Action* spread(PlayerbotAI* ai) { return new EredarConflagrationSpreadAction(ai); }
    static Action* brutallus_taunt(PlayerbotAI* ai) { return new BrutallusTauntAction(ai); }
    static Action* brutallus_burn(PlayerbotAI* ai) { return new BrutallusBurnSpreadAction(ai); }
};

#endif
