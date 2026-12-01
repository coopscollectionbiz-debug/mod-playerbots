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
#include <unordered_map>
#include <algorithm>
#include <vector>

#include "Action.h"
#include "AttackAction.h"
#include "Creature.h"
#include "GameObject.h"
#include "Group.h"
#include "Log.h"
#include "LastMovementValue.h"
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

// Brutallus Meteor Slash (45150, every 11 s): 20k fire split among everyone in a 120-degree cone (spell_cone) to 65 yd in
// front, plus a 40 s stacking +75% fire-taken debuff. Nothing placed the raid: ranged and healers drifted into the cone
// and died carrying 4-7 stacks (tp-20261127-200446-2). Rotation: the DPS split into 3 soak groups (by GUID); the active
// group (22 s = 2 slashes each, so a group is out 44 s > the 40 s debuff) stands in an arc in front, everyone else
// (healers, off groups, Burn carriers, anyone at 3+ stacks) keeps out of the front 140 degrees.
namespace SunwellBrutallus
{
    constexpr uint32 SLASH_ROTATION_MS = 22000;
    constexpr uint32 SOAK_GROUPS = 3;

    inline uint32 FightMs(Creature* boss)
    {
        static std::unordered_map<ObjectGuid, uint32> start;
        uint32 const now = getMSTime();
        auto it = start.find(boss->GetGUID());
        if (it == start.end() || getMSTimeDiff(it->second, now) > 15 * MINUTE * IN_MILLISECONDS)
            it = start.insert_or_assign(boss->GetGUID(), now).first;
        return getMSTimeDiff(it->second, now);
    }

    // -1 = keep out of the cone; otherwise the slot index inside the active soak group.
    inline int SoakSlot(PlayerbotAI* botAI, Player* bot, Creature* boss)
    {
        if (botAI->IsHeal(bot) || botAI->IsTank(bot) || bot->HasAura(SPELL_BURN_DAMAGE) || SlashStacks(bot) >= 3)
            return -1;
        Group* group = bot->GetGroup();
        if (!group)
            return -1;
        std::vector<ObjectGuid> dps;
        for (GroupReference* ref = group->GetFirstMember(); ref; ref = ref->next())
            if (Player* m = ref->GetSource())
                if (m->IsAlive() && m->GetMapId() == bot->GetMapId() && !botAI->IsHeal(m) && !botAI->IsTank(m))
                    dps.push_back(m->GetGUID());
        std::sort(dps.begin(), dps.end());
        auto it = std::find(dps.begin(), dps.end(), bot->GetGUID());
        if (it == dps.end())
            return -1;
        uint32 const idx = uint32(std::distance(dps.begin(), it));
        uint32 const active = (FightMs(boss) / SLASH_ROTATION_MS) % SOAK_GROUPS;
        if (idx % SOAK_GROUPS != active)
            return -1;
        return int(idx / SOAK_GROUPS);
    }

    inline bool InFront(Creature* boss, Unit* u, float arc) { return boss->HasInArc(arc, u); }
}

class BrutallusMeteorSlashTrigger : public Trigger
{
public:
    BrutallusMeteorSlashTrigger(PlayerbotAI* botAI) : Trigger(botAI, "brutallus meteor slash") {}
    bool IsActive() override
    {
        Creature* boss = SunwellBrutallus::Boss(bot);
        if (!boss || boss->GetDistance2d(bot) > 65.0f)
            return false;
        // Off tanks wait at his side, out of the cone, so their stacks run out and the stack swap (taunter <= 1 stack)
        // can fire: all three tanks stood in front and died at 10-15 stacks (tp-20261127-202318-1 run 3).
        if (botAI->IsTank(bot))
            return boss->GetVictim() != bot && SunwellBrutallus::InFront(boss, bot, 140.0f * float(M_PI) / 180.0f);
        int const slot = SunwellBrutallus::SoakSlot(botAI, bot, boss);
        if (slot < 0)
            return SunwellBrutallus::InFront(boss, bot, 140.0f * float(M_PI) / 180.0f);
        return !SunwellBrutallus::InFront(boss, bot, 70.0f * float(M_PI) / 180.0f);
    }
};

class BrutallusMeteorSlashPositionAction : public MovementAction
{
public:
    BrutallusMeteorSlashPositionAction(PlayerbotAI* botAI) : MovementAction(botAI, "brutallus meteor slash position") {}
    bool Execute(Event /*event*/) override
    {
        Creature* boss = SunwellBrutallus::Boss(bot);
        if (!boss)
            return false;
        int const slot = SunwellBrutallus::SoakSlot(botAI, bot, boss);
        bool const ranged = botAI->IsRanged(bot);
        float const facing = boss->GetOrientation();
        float angle, radius;
        if (botAI->IsTank(bot))
        {
            if (boss->GetVictim() == bot)
                return false;
            // His side (100 degrees off his facing, alternating by GUID), in melee for the taunt and the stack swap.
            angle = facing + ((bot->GetGUID().GetCounter() & 1) ? 1.75f : -1.75f);
            radius = 4.0f;
        }
        else if (slot >= 0)
        {
            // Arc in front, inside +-30 degrees, 3 yd lateral steps; melee just behind the tank line, ranged further out.
            int const k = slot % 5;
            angle = facing + (float(k) - 2.0f) * 0.25f;
            radius = ranged ? 16.0f : 4.0f;
        }
        else
        {
            // Out of the front 140 degrees: behind him, fanned by GUID so they do not stack (Burn spreads at 2 yd).
            float const fan = float(bot->GetGUID().GetCounter() % 9) - 4.0f;
            angle = facing + float(M_PI) + fan * 0.16f;
            radius = ranged ? (botAI->IsHeal(bot) ? 18.0f : 22.0f) : 4.0f;
        }
        float const x = boss->GetPositionX() + std::cos(angle) * radius;
        float const y = boss->GetPositionY() + std::sin(angle) * radius;
        if (bot->GetExactDist2d(x, y) < 1.0f)
            return false;
        return MoveTo(bot->GetMapId(), x, y, boss->GetPositionZ(), false, false, false, false, MovementPriority::MOVEMENT_COMBAT);
    }
};

// Sunwell Kalecgos (24850) / Sathrovarr (24892): Spectral Blast drops a Spectral Rift (GO 187055, goober -> 44811 ->
// teleport into the spectral realm, aura 46021, 60 s, then Spectral Exhaustion 44867 blocks re-entry 60 s). Only the
// blasted player went in, so Sathrovarr sat at 84-90% for 30+ min (tr-20261122-013150-29). On a Rift, fill the realm
// to 1 tank, 2 healers, 6 DPS (eligible members by GUID; never the main tank); inside, attack Sathrovarr. Outside DPS
// hold Kalecgos below 15% while Sathrovarr is more than 5% above him (banishing Kalecgos first fails the encounter).
namespace SunwellKalecgos
{
    constexpr uint32 kKalecgos = 24850, kSathrovarr = 24892, GO_SPECTRAL_RIFT = 187055;
    constexpr uint32 SPELL_SPECTRAL_REALM = 46021, SPELL_SPECTRAL_EXHAUSTION = 44867;

    inline bool InRealm(Unit* u) { return u->HasAura(SPELL_SPECTRAL_REALM); }

    enum class Role { Tank, Heal, Dps };
    inline Role RoleOf(PlayerbotAI* botAI, Player* p)
    {
        return botAI->IsTank(p) ? Role::Tank : (botAI->IsHeal(p) ? Role::Heal : Role::Dps);
    }

    // Should this bot go through the Rift now?
    inline bool ShouldEnter(PlayerbotAI* botAI, Player* bot)
    {
        if (InRealm(bot) || bot->HasAura(SPELL_SPECTRAL_EXHAUSTION) || botAI->IsMainTank(bot))
            return false;
        Group* group = bot->GetGroup();
        if (!group)
            return false;
        Role const mine = RoleOf(botAI, bot);
        uint32 const slots = mine == Role::Tank ? 1 : (mine == Role::Heal ? 2 : 6);
        uint32 inside = 0;
        std::vector<ObjectGuid> eligible;
        for (GroupReference* ref = group->GetFirstMember(); ref; ref = ref->next())
        {
            Player* m = ref->GetSource();
            if (!m || !m->IsAlive() || m->GetMapId() != bot->GetMapId() || RoleOf(botAI, m) != mine)
                continue;
            if (InRealm(m))
                ++inside;
            else if (!m->HasAura(SPELL_SPECTRAL_EXHAUSTION) && !botAI->IsMainTank(m))
                eligible.push_back(m->GetGUID());
        }
        if (inside >= slots)
            return false;
        std::sort(eligible.begin(), eligible.end());
        auto it = std::find(eligible.begin(), eligible.end(), bot->GetGUID());
        return it != eligible.end() && uint32(std::distance(eligible.begin(), it)) < slots - inside;
    }
}

class KalecgosEnterRealmTrigger : public Trigger
{
public:
    KalecgosEnterRealmTrigger(PlayerbotAI* botAI) : Trigger(botAI, "kalecgos enter realm") {}
    bool IsActive() override
    {
        Creature* kalec = bot->FindNearestCreature(SunwellKalecgos::kKalecgos, 100.0f, true);
        return kalec && kalec->IsInCombat() && bot->FindNearestGameObject(SunwellKalecgos::GO_SPECTRAL_RIFT, 60.0f) &&
               SunwellKalecgos::ShouldEnter(botAI, bot);
    }
};

class KalecgosEnterRealmAction : public MovementAction
{
public:
    KalecgosEnterRealmAction(PlayerbotAI* botAI) : MovementAction(botAI, "kalecgos enter realm") {}
    bool Execute(Event /*event*/) override
    {
        GameObject* rift = bot->FindNearestGameObject(SunwellKalecgos::GO_SPECTRAL_RIFT, 60.0f);
        if (!rift)
            return false;
        if (bot->GetExactDist(rift) > 4.0f)
            return MoveTo(bot->GetMapId(), rift->GetPositionX(), rift->GetPositionY(), rift->GetPositionZ(), false, false,
                          false, false, MovementPriority::MOVEMENT_FORCED);
        bot->StopMoving();
        rift->Use(bot);
        return true;
    }
};

class KalecgosAttackSathrovarrTrigger : public Trigger
{
public:
    KalecgosAttackSathrovarrTrigger(PlayerbotAI* botAI) : Trigger(botAI, "kalecgos attack sathrovarr") {}
    bool IsActive() override
    {
        if (!SunwellKalecgos::InRealm(bot) || botAI->IsHeal(bot))
            return false;
        Creature* sath = bot->FindNearestCreature(SunwellKalecgos::kSathrovarr, 80.0f, true);
        return sath && AI_VALUE(Unit*, "current target") != sath;
    }
};

class KalecgosAttackSathrovarrAction : public AttackAction
{
public:
    KalecgosAttackSathrovarrAction(PlayerbotAI* botAI) : AttackAction(botAI, "kalecgos attack sathrovarr") {}
    bool Execute(Event /*event*/) override
    {
        Creature* sath = bot->FindNearestCreature(SunwellKalecgos::kSathrovarr, 80.0f, true);
        if (!sath)
            return false;
        if (botAI->IsTank(bot) && sath->GetVictim() != bot)
            for (char const* spell : { "taunt", "growl", "hand of reckoning", "dark command" })
                if (botAI->CanCastSpell(spell, sath) && botAI->CastSpell(spell, sath))
                    return true;
        return Attack(sath);
    }
};

class KalecgosHoldDpsTrigger : public Trigger
{
public:
    KalecgosHoldDpsTrigger(PlayerbotAI* botAI) : Trigger(botAI, "kalecgos hold dps") {}
    bool IsActive() override
    {
        if (SunwellKalecgos::InRealm(bot) || botAI->IsTank(bot) || botAI->IsHeal(bot))
            return false;
        Creature* kalec = bot->FindNearestCreature(SunwellKalecgos::kKalecgos, 100.0f, true);
        if (!kalec || !kalec->IsInCombat() || kalec->GetHealthPct() > 15.0f)
            return false;
        Creature* sath = bot->FindNearestCreature(SunwellKalecgos::kSathrovarr, 150.0f, true);
        return sath && sath->GetHealthPct() > kalec->GetHealthPct() + 5.0f;
    }
};

class KalecgosHoldDpsAction : public Action
{
public:
    KalecgosHoldDpsAction(PlayerbotAI* botAI) : Action(botAI, "kalecgos hold dps") {}
    bool Execute(Event /*event*/) override
    {
        if (bot->IsNonMeleeSpellCast(false))
            bot->InterruptNonMeleeSpells(false);
        bot->AttackStop();
        return true;
    }
};

// Sunwell Felmyst (25038) air phase. Demonic Vapor (25265) follows a player and drops Demonic Vapor (Trail) clouds (25267):
// 45402 hits 3 yd around them (2k + dot) and a cloud that hit someone spawns Unyielding Dead 5 s later. Deep Breath: she
// hovers 5 s at a lane end (x ~1494 / 1468 / 1444), then speed-bursts (45495) down it laying Fog of Corruption, a
// mind control. 11-27: the start now works (2/2 engaged and landed), both runs wiped at ~50% in the air phase (Demonic
// Vapor 13-21 deaths, Unyielding Dead, healers killed by charmed players). Keep 5.5 yd from every vapor/trail; on a
// Deep Breath, anyone within 15 yd of her lane x moves sideways to the nearest lane centre 20+ yd away.
namespace SunwellFelmyst
{
    constexpr uint32 kFelmyst = 25038, NPC_VAPOR = 25265, NPC_VAPOR_TRAIL = 25267, SPELL_SPEED_BURST = 45495;
    constexpr float VAPOR_CLEAR = 5.5f;
    constexpr float LANES_X[3] = { 1494.0f, 1468.0f, 1444.0f };

    inline Creature* Boss(Player* bot)
    {
        Creature* f = bot->FindNearestCreature(kFelmyst, 200.0f, true);
        // Also while airborne: in the air phase she can be out of combat (DC state trace "combat false ... flying true"),
        // which switched off the vapor and Deep Breath handling entirely (tr-20261128-114238-3: 0 air traces, 11 vapor
        // deaths). Only once the raid has engaged her (bot in combat or she is above the ground).
        if (!f)
            return nullptr;
        if (f->IsInCombat())
            return f;
        return (f->GetPositionZ() > 30.0f && (bot->IsInCombat() || f->HasUnitMovementFlag(MOVEMENTFLAG_DISABLE_GRAVITY))) ? f : nullptr;
    }

    inline void Hazards(Player* bot, std::list<Creature*>& out)
    {
        bot->GetCreatureListWithEntryInGrid(out, NPC_VAPOR_TRAIL, 25.0f);
        std::list<Creature*> v;
        bot->GetCreatureListWithEntryInGrid(v, NPC_VAPOR, 25.0f);
        out.splice(out.end(), v);
        out.remove_if([](Creature* c) { return !c->IsAlive(); });
    }

    // A standing bot must not stay locked by the last FORCED move's wait heuristic (Deep Breath 181 / vapor 670 moves
    // refused, tp-20261127-214644-1; same lock as the Illidan fire escape).
    inline void ClearStaleMoveWait(Player* bot, AiObjectContext* context)
    {
        if (!bot->isMoving())
            context->GetValue<LastMovement&>("last movement")->Get().lastdelayTime = 0;
    }

    // Lane x of an incoming Deep Breath, or 0.
    inline float BreathLaneX(Creature* f)
    {
        if (!f->HasUnitMovementFlag(MOVEMENTFLAG_DISABLE_GRAVITY))
            return 0.0f;
        float const y = f->GetPositionY();
        bool const atEnd = std::fabs(y - 703.0f) < 14.0f || std::fabs(y - 517.0f) < 14.0f;
        if (!atEnd && !f->HasAura(SPELL_SPEED_BURST))
            return 0.0f;
        for (float lx : LANES_X)
            if (std::fabs(f->GetPositionX() - lx) < 7.0f)
                return lx;
        return 0.0f;
    }
}

class FelmystVaporTrigger : public Trigger
{
public:
    FelmystVaporTrigger(PlayerbotAI* botAI) : Trigger(botAI, "felmyst vapor") {}
    bool IsActive() override
    {
        if (!SunwellFelmyst::Boss(bot))
            return false;
        std::list<Creature*> hz;
        SunwellFelmyst::Hazards(bot, hz);
        for (Creature* c : hz)
            if (bot->GetExactDist2d(c) < SunwellFelmyst::VAPOR_CLEAR)
                return true;
        return false;
    }
};

class FelmystVaporAction : public MovementAction
{
public:
    FelmystVaporAction(PlayerbotAI* botAI) : MovementAction(botAI, "felmyst vapor") {}
    bool Execute(Event /*event*/) override
    {
        std::list<Creature*> hz;
        SunwellFelmyst::Hazards(bot, hz);
        if (hz.empty())
            return false;
        SunwellFelmyst::ClearStaleMoveWait(bot, context);
        for (float r = 4.0f; r <= 16.0f; r += 3.0f)
            for (int i = 0; i < 16; ++i)
            {
                float const a = float(i) * float(M_PI) / 8.0f;
                float const x = bot->GetPositionX() + r * std::cos(a), y = bot->GetPositionY() + r * std::sin(a);
                bool clear = true;
                for (Creature* c : hz)
                    if (c->GetExactDist2d(x, y) < SunwellFelmyst::VAPOR_CLEAR + 1.5f)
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

class FelmystDeepBreathTrigger : public Trigger
{
public:
    FelmystDeepBreathTrigger(PlayerbotAI* botAI) : Trigger(botAI, "felmyst deep breath") {}
    bool IsActive() override
    {
        Creature* f = SunwellFelmyst::Boss(bot);
        if (!f)
            return false;
        float const lx = SunwellFelmyst::BreathLaneX(f);
        // Air-phase trace (tr-20261128-105153-3: Fog charms happened but the breath action never fired).
        if (f->GetPositionZ() > 35.0f)
        {
            static uint32 lastTrace = 0;
            if (getMSTimeDiff(lastTrace, getMSTime()) > 2000)
            {
                lastTrace = getMSTime();
                LOG_INFO("playerbots", "[SWP Felmyst air] at {:.1f},{:.1f},{:.1f} gravityOff {} canFly {} flying {} burst {} -> lane {:.0f} | {} x {:.1f}",
                         f->GetPositionX(), f->GetPositionY(), f->GetPositionZ(),
                         f->HasUnitMovementFlag(MOVEMENTFLAG_DISABLE_GRAVITY), f->HasUnitMovementFlag(MOVEMENTFLAG_CAN_FLY),
                         f->HasUnitMovementFlag(MOVEMENTFLAG_FLYING), f->HasAura(SunwellFelmyst::SPELL_SPEED_BURST), lx,
                         bot->GetName(), bot->GetPositionX());
            }
        }
        return lx != 0.0f && std::fabs(bot->GetPositionX() - lx) < 15.0f;
    }
};

class FelmystDeepBreathAction : public MovementAction
{
public:
    FelmystDeepBreathAction(PlayerbotAI* botAI) : MovementAction(botAI, "felmyst deep breath") {}
    bool Execute(Event /*event*/) override
    {
        Creature* f = SunwellFelmyst::Boss(bot);
        if (!f)
            return false;
        float const lx = SunwellFelmyst::BreathLaneX(f);
        if (lx == 0.0f)
            return false;
        float best = 0.0f, bestD = 1e9f;
        for (float cand : SunwellFelmyst::LANES_X)
            if (std::fabs(cand - lx) >= 20.0f && std::fabs(cand - bot->GetPositionX()) < bestD)
            {
                bestD = std::fabs(cand - bot->GetPositionX());
                best = cand;
            }
        if (best == 0.0f)
            return false;
        SunwellFelmyst::ClearStaleMoveWait(bot, context);
        // 3 of 4 breath moves were refused mid-cast (tr-20261128-115315-1); the breath kills, the cast does not matter.
        if (bot->IsNonMeleeSpellCast(false))
            bot->InterruptNonMeleeSpells(false);
        // Spread along y a little by GUID so the raid does not stack in one spot.
        float const y = bot->GetPositionY() + (float(bot->GetGUID().GetCounter() % 5) - 2.0f) * 2.0f;
        bool const moved = MoveTo(bot->GetMapId(), best, y, bot->GetPositionZ(), false, false, false, false,
                                  MovementPriority::MOVEMENT_FORCED);
        // Deep Breath lane trace (brief 11-28): breath lane, bot lane, chosen lane, move result.
        static std::unordered_map<uint64, uint32> lastTrace;
        uint32& t = lastTrace[bot->GetGUID().GetRawValue()];
        if (getMSTimeDiff(t, getMSTime()) > 2000)
        {
            t = getMSTime();
            LOG_INFO("playerbots", "[SWP Felmyst breath] {} breath lane x {:.0f}, bot x {:.1f} -> lane x {:.0f} ({:.1f}yd): {}",
                     bot->GetName(), lx, bot->GetPositionX(), best, std::fabs(best - bot->GetPositionX()),
                     moved ? "moving" : "move refused");
        }
        return moved;
    }
};

// M'uru (25741). The local core's npc_dark_fiend is unkillable by damage (DamageTaken leaves 1%) and despawns as soon
// as its Dark Fiend aura 45934 (Magic, dispel type 1) is gone; reaching its victim (2 yd) casts 45944 (5k + DoT,
// 50 yd). There was no playerbots M'uru strategy at all, so nobody dispelled (ledger 11-23). Offensive dispel by
// priests (Dispel Magic), shamans (Purge) and mages (Spellsteal) within 30 yd; the fiend's victim kites it (speed 0.43).
namespace SunwellMuru
{
    constexpr uint32 DARK_FIEND = 25744, FIEND_AURA = 45934;

    inline char const* DispelSpell(Player* bot)
    {
        switch (bot->getClass())
        {
            case CLASS_PRIEST: return "dispel magic";
            case CLASS_SHAMAN: return "purge";
            case CLASS_MAGE: return "spellsteal";
            default: return nullptr;
        }
    }

    inline void Fiends(Player* bot, std::list<Creature*>& out)
    {
        bot->GetCreatureListWithEntryInGrid(out, DARK_FIEND, 40.0f);
        out.remove_if([](Creature* c) { return !c->IsAlive() || !c->HasAura(FIEND_AURA); });
    }
}

// Felmyst Fog of Corruption (charm 45717 / 45726): charmed bots killed healers (11-27). Friendly handling: healers and
// ranged keep 20 yd from a charmed ally (they are not attacked; the charm ends on its own / on Felmyst landing).
namespace SunwellFelmyst
{
    inline Player* CharmedAllyNear(Player* bot, float range)
    {
        if (Group* g = bot->GetGroup())
            for (GroupReference* ref = g->GetFirstMember(); ref; ref = ref->next())
                if (Player* m = ref->GetSource())
                    if (m != bot && m->IsAlive() && (m->HasAura(45717) || m->HasAura(45726)) && bot->GetExactDist(m) < range)
                        return m;
        return nullptr;
    }
}

class FelmystCharmedAllyTrigger : public Trigger
{
public:
    FelmystCharmedAllyTrigger(PlayerbotAI* botAI) : Trigger(botAI, "felmyst charmed ally") {}
    bool IsActive() override
    {
        if (bot->HasAura(45717) || bot->HasAura(45726) || PlayerbotAI::IsTank(bot) || !SunwellFelmyst::Boss(bot))
            return false;
        return (botAI->IsHeal(bot) || botAI->IsRanged(bot)) && SunwellFelmyst::CharmedAllyNear(bot, 18.0f);
    }
};

class FelmystCharmedAllyAction : public MovementAction
{
public:
    FelmystCharmedAllyAction(PlayerbotAI* botAI) : MovementAction(botAI, "felmyst charmed ally") {}
    bool Execute(Event /*event*/) override
    {
        Player* c = SunwellFelmyst::CharmedAllyNear(bot, 18.0f);
        if (!c)
            return false;
        SunwellFelmyst::ClearStaleMoveWait(bot, context);
        bool const moved = MoveAway(c, 20.0f, true);
        LOG_INFO("playerbots", "[SWP Felmyst charm] {} ({}) {:.1f}yd from charmed {} -> {}", bot->GetName(),
                 botAI->IsHeal(bot) ? "healer" : "ranged", bot->GetExactDist(c), c->GetName(), moved ? "moving away" : "move refused");
        return moved;
    }
};

// M'uru Darkness (45996): a 15 yd persistent area on M'uru every 45 s (Spell.dbc radius 15; boss_muru.cpp
// SPELL_DARKNESS_PERIODIC), ~3k/s and unhealable (Warcraft Wiki). 5-8 Darkness deaths in every 12-01 M'uru wipe.
// While he casts it or the area is up, anyone within 17 yd steps out to 19 yd.
class MuruDarknessTrigger : public Trigger
{
public:
    MuruDarknessTrigger(PlayerbotAI* botAI) : Trigger(botAI, "muru darkness") {}
    bool IsActive() override
    {
        if (bot->GetMapId() != 580)
            return false;
        Creature* m = bot->FindNearestCreature(25741, 40.0f, true);
        if (!m || !m->IsInCombat() || bot->GetExactDist2d(m) > 17.0f)
            return false;
        return m->GetDynObject(45996) || m->FindCurrentSpellBySpellId(45996);
    }
};

class MuruDarknessAction : public MovementAction
{
public:
    MuruDarknessAction(PlayerbotAI* botAI) : MovementAction(botAI, "muru darkness") {}
    bool Execute(Event /*event*/) override
    {
        Creature* m = bot->FindNearestCreature(25741, 40.0f, true);
        if (!m)
            return false;
        // No cast interrupt and below the fiend dispel: with both, fiend explosions rose to 21 (tp-20261201-050152-1).
        if (bot->IsNonMeleeSpellCast(false))
            return false;
        context->GetValue<LastMovement&>("last movement")->Get().lastdelayTime = 0;
        float const a = m->GetAngle(bot);
        return MoveTo(bot->GetMapId(), m->GetPositionX() + 19.5f * std::cos(a), m->GetPositionY() + 19.5f * std::sin(a),
                      bot->GetPositionZ(), false, false, false, true, MovementPriority::MOVEMENT_FORCED);
    }
};

class MuruDarkFiendTrigger : public Trigger
{
public:
    MuruDarkFiendTrigger(PlayerbotAI* botAI) : Trigger(botAI, "muru dark fiend") {}
    bool IsActive() override
    {
        std::list<Creature*> f;
        SunwellMuru::Fiends(bot, f);
        for (Creature* c : f)
            if (c->GetVictim() == bot || (SunwellMuru::DispelSpell(bot) && bot->GetExactDist(c) <= 30.0f))
                return true;
        return false;
    }
};

class MuruDarkFiendAction : public MovementAction
{
public:
    MuruDarkFiendAction(PlayerbotAI* botAI) : MovementAction(botAI, "muru dark fiend") {}
    bool Execute(Event /*event*/) override
    {
        std::list<Creature*> f;
        SunwellMuru::Fiends(bot, f);
        if (f.empty())
            return false;
        // Hunted: keep away (it is slow), dispellers handle it.
        for (Creature* c : f)
            if (c->GetVictim() == bot && bot->GetExactDist(c) < 15.0f)
            {
                if (!bot->isMoving())
                    context->GetValue<LastMovement&>("last movement")->Get().lastdelayTime = 0;
                bool const moved = MoveAway(c, 15.0f, true);
                LOG_INFO("playerbots", "[SWP M'uru fiend] {} kiting fiend {} at {:.1f}yd -> {}", bot->GetName(),
                         c->GetGUID().GetCounter(), bot->GetExactDist(c), moved ? "moving" : "move refused");
                return moved;
            }
        char const* spell = SunwellMuru::DispelSpell(bot);
        if (!spell)
            return false;
        f.sort([this](Creature* a, Creature* b) { return a->GetExactDist(bot) < b->GetExactDist(bot); });
        for (Creature* c : f)
        {
            if (bot->GetExactDist(c) > 30.0f)
                continue;
            // 11-28 trace (tr-20261128-100653-1): 87 of 193 attempts were "can true, cast false" - the bot was mid-cast.
            // A Fiend reaching its victim costs the raid more than any cast, so interrupt first.
            if (bot->IsNonMeleeSpellCast(false))
                bot->InterruptNonMeleeSpells(false);
            bool const can = botAI->CanCastSpell(spell, c);
            bool const cast = can && botAI->CastSpell(spell, c);
            LOG_INFO("playerbots", "[SWP M'uru fiend] {} {} on fiend {} at {:.1f}yd (victim {} {:.1f}yd): can {} cast {}",
                     bot->GetName(), spell, c->GetGUID().GetCounter(), bot->GetExactDist(c),
                     c->GetVictim() ? c->GetVictim()->GetName() : std::string("-"),
                     c->GetVictim() ? c->GetExactDist(c->GetVictim()) : -1.0f, can, cast);
            if (cast)
                return true;
        }
        return false;
    }
};

// Kil'jaeden (25315) Darkness of a Thousand Souls (46605: 8 s aura on KJ, removal casts 45657 on the whole raid).
// Prototype: one assigned bot uses an empowered Orb of the Blue Flight (GO 187869/188114-6, goober spell 45833 ->
// summons and possesses Blue Drake 25653 for 120 s, 45839), casts the drake's Shield of the Blue (45848: 12 yd
// persistent area, 5 s, damage taken reduced) in the last 4 s of Darkness, and the raid stacks on the drake while
// Darkness is up. Assignment: the first alive ranged DPS in group order that is not already possessing; if the
// controller dies or the drake expires, the next empowered orb goes to the next eligible bot.
namespace SunwellKj
{
    constexpr uint32 KILJAEDEN = 25315, DRAKE = 25653, DARKNESS = 46605, SHIELD = 45848;
    constexpr uint32 ORBS[] = { 187869, 188114, 188115, 188116 };

    inline Creature* Kj(Player* bot) { return bot->FindNearestCreature(KILJAEDEN, 120.0f, true); }

    inline Player* OrbUser(Player* bot)
    {
        Group* group = bot->GetGroup();
        if (!group)
            return nullptr;
        for (GroupReference* ref = group->GetFirstMember(); ref; ref = ref->next())
            if (Player* m = ref->GetSource())
                if (m->IsAlive() && m->GetMapId() == bot->GetMapId() && !PlayerbotAI::IsTank(m) && !PlayerbotAI::IsHeal(m) &&
                    PlayerbotAI::IsRanged(m))
                    return m;
        return nullptr;
    }

    inline GameObject* EmpoweredOrb(Player* bot)
    {
        GameObject* best = nullptr;
        for (uint32 e : ORBS)
            if (GameObject* go = bot->FindNearestGameObject(e, 120.0f))
                if (!go->HasGameObjectFlag(GO_FLAG_NOT_SELECTABLE) && (!best || bot->GetExactDist(go) < bot->GetExactDist(best)))
                    best = go;
        return best;
    }

    inline Creature* RaidDrake(Player* bot)
    {
        std::list<Creature*> l;
        bot->GetCreatureListWithEntryInGrid(l, DRAKE, 120.0f);
        for (Creature* c : l)
            if (c->IsAlive() && c->GetCharmerGUID() && c->GetCharmer() && c->GetCharmer()->IsInRaidWith(bot))
                return c;
        return nullptr;
    }

    inline int32 DarknessRemainingMs(Creature* kj)
    {
        Aura* a = kj ? kj->GetAura(DARKNESS) : nullptr;
        return a ? a->GetDuration() : -1;
    }
}

class KjOrbTrigger : public Trigger
{
public:
    KjOrbTrigger(PlayerbotAI* botAI) : Trigger(botAI, "kj orb") {}
    bool IsActive() override
    {
        Creature* kj = SunwellKj::Kj(bot);
        return kj && kj->IsInCombat() && SunwellKj::OrbUser(bot) == bot && !bot->GetCharmGUID() &&
               !SunwellKj::RaidDrake(bot) && SunwellKj::EmpoweredOrb(bot);
    }
};

class KjOrbAction : public MovementAction
{
public:
    KjOrbAction(PlayerbotAI* botAI) : MovementAction(botAI, "kj orb") {}
    bool Execute(Event /*event*/) override
    {
        GameObject* orb = SunwellKj::EmpoweredOrb(bot);
        if (!orb)
            return false;
        if (bot->GetExactDist(orb) > 4.0f)
        {
            if (!bot->isMoving())
                context->GetValue<LastMovement&>("last movement")->Get().lastdelayTime = 0;
            return MoveTo(bot->GetMapId(), orb->GetPositionX(), orb->GetPositionY(), orb->GetPositionZ(), false, false,
                          false, true, MovementPriority::MOVEMENT_FORCED);
        }
        orb->Use(bot);
        Unit* charm = bot->GetCharm();
        LOG_INFO("playerbots", "[SWP KJ orb] {} used orb {} -> charm {} (Darkness {} ms)", bot->GetName(), orb->GetEntry(),
                 charm ? charm->GetEntry() : 0u, SunwellKj::DarknessRemainingMs(SunwellKj::Kj(bot)));
        return true;
    }
};

class KjShieldTrigger : public Trigger
{
public:
    KjShieldTrigger(PlayerbotAI* botAI) : Trigger(botAI, "kj shield") {}
    bool IsActive() override
    {
        Unit* charm = bot->GetCharm();
        if (!charm || charm->GetEntry() != SunwellKj::DRAKE)
            return false;
        // Active the whole time the drake is possessed: park it on the main tank so it is already with the raid when
        // Darkness starts (tr-20261128-102500-1: 61 yd away at the first Darkness -> 1/20 covered; parked -> 8/8).
        return !charm->HasUnitState(UNIT_STATE_CASTING);
    }
};

class KjShieldAction : public Action
{
public:
    KjShieldAction(PlayerbotAI* botAI) : Action(botAI, "kj shield") {}
    bool Execute(Event /*event*/) override
    {
        Unit* charm = bot->GetCharm();
        if (!charm)
            return false;
        // Bring the shield to the raid (tr-20261128-101329-2: the one in-time Shield of the Blue had 0 raid inside
        // 12 yd; walking 20+ bots to the drake inside the 8 s window does not work). The raid is around the main tank.
        // Park on the controller's own body: a possessing player's body stays at the orb, and the controller died
        // outside a shield parked on the tank (tr-20261128-103054-1: Tianshu dead at 66%, no drake for the next
        // Darkness, 14 deaths). The raid comes to the drake when Darkness starts.
        Player* mt = bot;
        int32 const leftNow = SunwellKj::DarknessRemainingMs(SunwellKj::Kj(bot));
        if (mt && charm->GetExactDist2d(mt) > 3.0f)
        {
            charm->GetMotionMaster()->MovePoint(0, mt->GetPositionX(), mt->GetPositionY(), mt->GetPositionZ() + 2.0f);
            static std::unordered_map<uint64, uint32> lastMoveLog;
            uint32& lm = lastMoveLog[charm->GetGUID().GetRawValue()];
            if (getMSTimeDiff(lm, getMSTime()) > 2000)
            {
                lm = getMSTime();
                LOG_INFO("playerbots", "[SWP KJ shield] {} flying drake to {} ({:.1f}yd, drake z {:.1f} vs {:.1f}), Darkness {} ms",
                         bot->GetName(), mt->GetName(), charm->GetExactDist2d(mt), charm->GetPositionZ(), mt->GetPositionZ(), leftNow);
            }
            if (leftNow < 0 || leftNow > 4000)
                return true;
        }
        if (leftNow < 0 || leftNow > 4000)
            return false;
        static std::unordered_map<uint64, uint32> lastCast;
        uint32& last = lastCast[charm->GetGUID().GetRawValue()];
        uint32 const now = getMSTime();
        if (last && getMSTimeDiff(last, now) < 6000)
            return false;
        SpellCastResult const r = charm->CastSpell(charm, SunwellKj::SHIELD, false);
        if (r == SPELL_CAST_OK)
            last = now;
        uint32 inside = 0, total = 0;
        if (Group* g = bot->GetGroup())
            for (GroupReference* ref = g->GetFirstMember(); ref; ref = ref->next())
                if (Player* m = ref->GetSource())
                    if (m->IsAlive() && m != bot)
                    {
                        ++total;
                        inside += m->GetExactDist(charm) <= 12.0f;
                    }
        LOG_INFO("playerbots", "[SWP KJ shield] {} drake cast Shield of the Blue: result {} (Darkness {} ms left), {}/{} raid within 12 yd",
                 bot->GetName(), uint32(r), SunwellKj::DarknessRemainingMs(SunwellKj::Kj(bot)), inside, total);
        return r == SPELL_CAST_OK;
    }
};

class KjStackTrigger : public Trigger
{
public:
    KjStackTrigger(PlayerbotAI* botAI) : Trigger(botAI, "kj stack on drake") {}
    bool IsActive() override
    {
        if (bot->GetCharmGUID())
            return false;
        Creature* drake = SunwellKj::RaidDrake(bot);
        return drake && SunwellKj::DarknessRemainingMs(SunwellKj::Kj(bot)) >= 0 && bot->GetExactDist2d(drake) > 6.0f;
    }
};

class KjStackAction : public MovementAction
{
public:
    KjStackAction(PlayerbotAI* botAI) : MovementAction(botAI, "kj stack on drake") {}
    bool Execute(Event /*event*/) override
    {
        Creature* drake = SunwellKj::RaidDrake(bot);
        if (!drake)
            return false;
        if (!bot->isMoving())
            context->GetValue<LastMovement&>("last movement")->Get().lastdelayTime = 0;
        float const a = frand(0.0f, 2.0f * float(M_PI)), r = frand(1.0f, 4.0f);
        float const x = drake->GetPositionX() + r * std::cos(a), y = drake->GetPositionY() + r * std::sin(a);
        float z = bot->GetPositionZ();
        bot->UpdateAllowedPositionZ(x, y, z);
        return MoveTo(bot->GetMapId(), x, y, z, false, false, false, false, MovementPriority::MOVEMENT_FORCED);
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
        creators["brutallus meteor slash"] = &RaidSunwellTriggerContext::brutallus_slash;
        creators["kalecgos enter realm"] = &RaidSunwellTriggerContext::kalec_enter;
        creators["kalecgos attack sathrovarr"] = &RaidSunwellTriggerContext::kalec_sath;
        creators["kalecgos hold dps"] = &RaidSunwellTriggerContext::kalec_hold;
        creators["felmyst vapor"] = &RaidSunwellTriggerContext::felmyst_vapor;
        creators["felmyst deep breath"] = &RaidSunwellTriggerContext::felmyst_breath;
        creators["muru dark fiend"] = &RaidSunwellTriggerContext::muru_fiend;
        creators["muru darkness"] = &RaidSunwellTriggerContext::muru_darkness;
        creators["felmyst charmed ally"] = &RaidSunwellTriggerContext::felmyst_charm;
        creators["kj orb"] = &RaidSunwellTriggerContext::kj_orb;
        creators["kj shield"] = &RaidSunwellTriggerContext::kj_shield;
        creators["kj stack on drake"] = &RaidSunwellTriggerContext::kj_stack;
    }

private:
    static Trigger* blaze(PlayerbotAI* ai) { return new EredarBlazeTrigger(ai); }
    static Trigger* spread(PlayerbotAI* ai) { return new EredarConflagrationSpreadTrigger(ai); }
    static Trigger* brutallus_swap(PlayerbotAI* ai) { return new BrutallusTankSwapTrigger(ai); }
    static Trigger* brutallus_burn(PlayerbotAI* ai) { return new BrutallusBurnTrigger(ai); }
    static Trigger* brutallus_slash(PlayerbotAI* ai) { return new BrutallusMeteorSlashTrigger(ai); }
    static Trigger* kalec_enter(PlayerbotAI* ai) { return new KalecgosEnterRealmTrigger(ai); }
    static Trigger* kalec_sath(PlayerbotAI* ai) { return new KalecgosAttackSathrovarrTrigger(ai); }
    static Trigger* kalec_hold(PlayerbotAI* ai) { return new KalecgosHoldDpsTrigger(ai); }
    static Trigger* felmyst_vapor(PlayerbotAI* ai) { return new FelmystVaporTrigger(ai); }
    static Trigger* felmyst_breath(PlayerbotAI* ai) { return new FelmystDeepBreathTrigger(ai); }
    static Trigger* muru_fiend(PlayerbotAI* ai) { return new MuruDarkFiendTrigger(ai); }
    static Trigger* muru_darkness(PlayerbotAI* ai) { return new MuruDarknessTrigger(ai); }
    static Trigger* felmyst_charm(PlayerbotAI* ai) { return new FelmystCharmedAllyTrigger(ai); }
    static Trigger* kj_orb(PlayerbotAI* ai) { return new KjOrbTrigger(ai); }
    static Trigger* kj_shield(PlayerbotAI* ai) { return new KjShieldTrigger(ai); }
    static Trigger* kj_stack(PlayerbotAI* ai) { return new KjStackTrigger(ai); }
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
        creators["brutallus meteor slash position"] = &RaidSunwellActionContext::brutallus_slash;
        creators["kalecgos enter realm"] = &RaidSunwellActionContext::kalec_enter;
        creators["kalecgos attack sathrovarr"] = &RaidSunwellActionContext::kalec_sath;
        creators["kalecgos hold dps"] = &RaidSunwellActionContext::kalec_hold;
        creators["felmyst vapor"] = &RaidSunwellActionContext::felmyst_vapor;
        creators["felmyst deep breath"] = &RaidSunwellActionContext::felmyst_breath;
        creators["muru dark fiend"] = &RaidSunwellActionContext::muru_fiend;
        creators["muru darkness"] = &RaidSunwellActionContext::muru_darkness;
        creators["felmyst charmed ally"] = &RaidSunwellActionContext::felmyst_charm;
        creators["kj orb"] = &RaidSunwellActionContext::kj_orb;
        creators["kj shield"] = &RaidSunwellActionContext::kj_shield;
        creators["kj stack on drake"] = &RaidSunwellActionContext::kj_stack;
    }

private:
    static Action* blaze(PlayerbotAI* ai) { return new EredarMoveOutOfBlazeAction(ai); }
    static Action* spread(PlayerbotAI* ai) { return new EredarConflagrationSpreadAction(ai); }
    static Action* brutallus_taunt(PlayerbotAI* ai) { return new BrutallusTauntAction(ai); }
    static Action* brutallus_burn(PlayerbotAI* ai) { return new BrutallusBurnSpreadAction(ai); }
    static Action* brutallus_slash(PlayerbotAI* ai) { return new BrutallusMeteorSlashPositionAction(ai); }
    static Action* kalec_enter(PlayerbotAI* ai) { return new KalecgosEnterRealmAction(ai); }
    static Action* kalec_sath(PlayerbotAI* ai) { return new KalecgosAttackSathrovarrAction(ai); }
    static Action* kalec_hold(PlayerbotAI* ai) { return new KalecgosHoldDpsAction(ai); }
    static Action* felmyst_vapor(PlayerbotAI* ai) { return new FelmystVaporAction(ai); }
    static Action* felmyst_breath(PlayerbotAI* ai) { return new FelmystDeepBreathAction(ai); }
    static Action* muru_fiend(PlayerbotAI* ai) { return new MuruDarkFiendAction(ai); }
    static Action* muru_darkness(PlayerbotAI* ai) { return new MuruDarknessAction(ai); }
    static Action* felmyst_charm(PlayerbotAI* ai) { return new FelmystCharmedAllyAction(ai); }
    static Action* kj_orb(PlayerbotAI* ai) { return new KjOrbAction(ai); }
    static Action* kj_shield(PlayerbotAI* ai) { return new KjShieldAction(ai); }
    static Action* kj_stack(PlayerbotAI* ai) { return new KjStackAction(ai); }
};

#endif
