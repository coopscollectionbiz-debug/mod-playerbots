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
#include <cstring>
#include <list>

#include "AttackAction.h"
#include "Creature.h"
#include "ScriptMgr.h"
#include "Spell.h"
#include "SpellAuras.h"
#include "SpellInfo.h"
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

// Twin Val'kyr. First fight (tr-20261128-025446-1, generic bots, nobody took an essence): wipe, Dark Vortex 4,
// Dark Surge 3, Light Surge 1, Twin Spike 2. Light Essence (portal NPC 34568) makes a player immune to Light damage
// and doubles their damage to Eydis Darkbane (34496); Dark Essence (34567) is the mirror. Standard plan: everyone
// Light, kill Eydis; switch to Dark while Eydis casts Dark Vortex, back to Light after. One tank on each twin.
namespace TocValkyr
{
    constexpr uint32 FJOLA = 34497, EYDIS = 34496, LIGHT_ESSENCE_NPC = 34568, DARK_ESSENCE_NPC = 34567;

    inline bool HasAuraNamed(Unit* u, char const* name)
    {
        for (auto const& [id, app] : u->GetAppliedAuras())
            if (app->GetBase()->GetSpellInfo()->SpellName[0] && std::strstr(app->GetBase()->GetSpellInfo()->SpellName[0], name))
                return true;
        return false;
    }

    inline bool CastingVortex(Creature* twin)
    {
        if (!twin || !twin->IsAlive())
            return false;
        Spell* s = twin->GetCurrentSpell(CURRENT_GENERIC_SPELL);
        return s && s->GetSpellInfo()->SpellName[0] && std::strstr(s->GetSpellInfo()->SpellName[0], "Vortex");
    }

    // Wanted essence NPC entry, or 0 when the fight is not on.
    inline uint32 WantedEssence(Player* bot)
    {
        Creature* eydis = bot->FindNearestCreature(EYDIS, 120.0f, true);
        Creature* fjola = bot->FindNearestCreature(FJOLA, 120.0f, true);
        if (!eydis || !fjola || !(eydis->IsInCombat() || fjola->IsInCombat()))
            return 0;
        return CastingVortex(eydis) ? DARK_ESSENCE_NPC : LIGHT_ESSENCE_NPC;
    }

    inline bool HasWanted(Player* bot, uint32 npc)
    {
        return HasAuraNamed(bot, npc == LIGHT_ESSENCE_NPC ? "Light Essence" : "Dark Essence");
    }
}

class TocValkyrEssenceTrigger : public Trigger
{
public:
    TocValkyrEssenceTrigger(PlayerbotAI* botAI) : Trigger(botAI, "toc valkyr essence") {}
    bool IsActive() override
    {
        uint32 const want = TocValkyr::WantedEssence(bot);
        return want && !TocValkyr::HasWanted(bot, want);
    }
};

class TocValkyrEssenceAction : public MovementAction
{
public:
    TocValkyrEssenceAction(PlayerbotAI* botAI) : MovementAction(botAI, "toc valkyr essence") {}
    bool Execute(Event /*event*/) override
    {
        uint32 const want = TocValkyr::WantedEssence(bot);
        if (!want || TocValkyr::HasWanted(bot, want))
            return false;
        Creature* portal = bot->FindNearestCreature(want, 150.0f, true);
        if (!portal)
            return false;
        if (bot->GetExactDist2d(portal) <= 3.0f)
        {
            sScriptMgr->OnGossipHello(bot, portal);
            return true;
        }
        if (!bot->isMoving())
            context->GetValue<LastMovement&>("last movement")->Get().lastdelayTime = 0;
        return MoveTo(bot->GetMapId(), portal->GetPositionX(), portal->GetPositionY(), portal->GetPositionZ(), false,
                      false, false, true, MovementPriority::MOVEMENT_FORCED);
    }
};

class TocValkyrTargetTrigger : public Trigger
{
public:
    TocValkyrTargetTrigger(PlayerbotAI* botAI) : Trigger(botAI, "toc valkyr target") {}
    bool IsActive() override
    {
        if (!TocValkyr::WantedEssence(bot) || botAI->IsHeal(bot))
            return false;
        uint32 const entry = PlayerbotAI::IsAssistTank(bot) ? TocValkyr::FJOLA : TocValkyr::EYDIS;
        Unit* cur = botAI->GetUnit(bot->GetTarget());
        return !cur || cur->GetEntry() != entry;
    }
};

class TocValkyrTargetAction : public AttackAction
{
public:
    TocValkyrTargetAction(PlayerbotAI* botAI) : AttackAction(botAI, "toc valkyr target") {}
    bool Execute(Event /*event*/) override
    {
        uint32 const entry = PlayerbotAI::IsAssistTank(bot) ? TocValkyr::FJOLA : TocValkyr::EYDIS;
        Creature* t = bot->FindNearestCreature(entry, 120.0f, true);
        return t && Attack(t);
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
        triggers.push_back(
            new TriggerNode("toc valkyr essence", { NextAction("toc valkyr essence", ACTION_EMERGENCY + 3) }));
        triggers.push_back(new TriggerNode("toc valkyr target", { NextAction("toc valkyr target", ACTION_RAID + 1) }));
    }
};

class RaidTocTriggerContext : public NamedObjectContext<Trigger>
{
public:
    RaidTocTriggerContext()
    {
        creators["toc fire bomb"] = &RaidTocTriggerContext::fire_bomb;
        creators["toc valkyr essence"] = &RaidTocTriggerContext::essence;
        creators["toc valkyr target"] = &RaidTocTriggerContext::target;
    }

private:
    static Trigger* fire_bomb(PlayerbotAI* ai) { return new TocFireBombTrigger(ai); }
    static Trigger* essence(PlayerbotAI* ai) { return new TocValkyrEssenceTrigger(ai); }
    static Trigger* target(PlayerbotAI* ai) { return new TocValkyrTargetTrigger(ai); }
};

class RaidTocActionContext : public NamedObjectContext<Action>
{
public:
    RaidTocActionContext()
    {
        creators["toc fire bomb"] = &RaidTocActionContext::fire_bomb;
        creators["toc valkyr essence"] = &RaidTocActionContext::essence;
        creators["toc valkyr target"] = &RaidTocActionContext::target;
    }

private:
    static Action* fire_bomb(PlayerbotAI* ai) { return new TocFireBombAction(ai); }
    static Action* essence(PlayerbotAI* ai) { return new TocValkyrEssenceAction(ai); }
    static Action* target(PlayerbotAI* ai) { return new TocValkyrTargetAction(ai); }
};

#endif
