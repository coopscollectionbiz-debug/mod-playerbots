/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

// Hodir helpers (10N: 4 NPCs start in Flash Freeze ice blocks, NPC 32938; frozen players sit in 32926).
// Warcraft Wiki (Hodir tactics): attack the ice blocks to free them, the mage first (Toasty Fire, Melt Ice); free frozen
// allies immediately, because a second Flash Freeze kills anyone already frozen. 11-28 Hodir reached 48% with the freeze
// timing fixed and no helpers ever freed (Frozen Blows killed the tank). boss_hodir.cpp: ice blocks are attackable
// summons that despawn when the trapped unit loses the freeze aura.

#ifndef PLAYERBOTS_ULDHODIRHELPERS_H
#define PLAYERBOTS_ULDHODIRHELPERS_H

#include <cstring>
#include <list>

#include "AttackAction.h"
#include "Creature.h"
#include "Log.h"
#include "Player.h"
#include "PlayerbotAI.h"
#include "Trigger.h"

namespace UldHodirHelp
{
    constexpr uint32 HODIR = 32845, BLOCK_NPC = 32938, BLOCK_PLR = 32926;
    constexpr uint32 MAGES[] = { 32893, 33327, 32946, 33331 };

    inline bool IsMageBlock(Creature* block)
    {
        for (uint32 e : MAGES)
            if (block->FindNearestCreature(e, 3.0f, true))
                return true;
        return false;
    }

    // Frozen players first, then the mage helper, then the other helpers; nearest within each group.
    inline Creature* Block(Player* bot)
    {
        Creature* hodir = bot->FindNearestCreature(HODIR, 120.0f, true);
        if (!hodir || !hodir->IsInCombat())
            return nullptr;
        Creature* best = nullptr;
        int bestRank = 99;
        for (uint32 entry : { BLOCK_PLR, BLOCK_NPC })
        {
            std::list<Creature*> l;
            bot->GetCreatureListWithEntryInGrid(l, entry, 70.0f);
            for (Creature* c : l)
            {
                if (!c->IsAlive() || !bot->IsValidAttackTarget(c))
                    continue;
                int const rank = entry == BLOCK_PLR ? 0 : (IsMageBlock(c) ? 1 : 2);
                if (rank < bestRank || (rank == bestRank && bot->GetExactDist(c) < bot->GetExactDist(best)))
                {
                    best = c;
                    bestRank = rank;
                }
            }
        }
        return best;
    }
}

class HodirFreeHelpersTrigger : public Trigger
{
public:
    HodirFreeHelpersTrigger(PlayerbotAI* botAI) : Trigger(botAI, "hodir free helpers") {}
    bool IsActive() override
    {
        if (bot->GetMapId() != 603 || botAI->IsHeal(bot) || botAI->IsTank(bot))
            return false;
        Creature* b = UldHodirHelp::Block(bot);
        if (!b)
            return false;
        Unit* cur = botAI->GetUnit(bot->GetTarget());
        return !cur || (cur->GetEntry() != UldHodirHelp::BLOCK_NPC && cur->GetEntry() != UldHodirHelp::BLOCK_PLR);
    }
};

class HodirFreeHelpersAction : public AttackAction
{
public:
    HodirFreeHelpersAction(PlayerbotAI* botAI) : AttackAction(botAI, "hodir free helpers") {}
    bool Execute(Event /*event*/) override
    {
        Creature* b = UldHodirHelp::Block(bot);
        if (!b)
            return false;
        static uint32 lastLog = 0;
        if (getMSTimeDiff(lastLog, getMSTime()) > 3000)
        {
            lastLog = getMSTime();
            LOG_INFO("playerbots", "[Uld Hodir helpers] {} breaks {} ice block ({}%)", bot->GetName(),
                     b->GetEntry() == UldHodirHelp::BLOCK_PLR ? "player" : (UldHodirHelp::IsMageBlock(b) ? "mage" : "helper"),
                     uint32(b->GetHealthPct()));
        }
        return Attack(b);
    }
};

// Frozen Blows (62478 / difficulty variant, 20 s): Hodir's melee gains ~31k Frost and the raid takes 4k every 2 s
// (Warcraft Wiki). The tanks died first in every 11-30/12-01 wipe (4-5 Frozen Blows hits of 10-12k on top of melee,
// 2 and 3 healers alike). Tanks fire one defensive cooldown while Hodir has Frozen Blows; Anti-Magic Shell and
// Icebound Fortitude suit the Frost part.
namespace UldHodirHelp
{
    inline bool FrozenBlows(Player* bot)
    {
        Creature* hodir = bot->FindNearestCreature(HODIR, 60.0f, true);
        if (!hodir || !hodir->IsInCombat())
            return false;
        for (auto const& [id, app] : hodir->GetAppliedAuras())
            if (std::strcmp(app->GetBase()->GetSpellInfo()->SpellName[0], "Frozen Blows") == 0)
                return true;
        return false;
    }
    constexpr char const* TANK_CDS[] = { "anti-magic shell", "icebound fortitude", "vampiric blood", "survival instincts",
                                         "barkskin", "frenzied regeneration", "shield wall", "last stand",
                                         "divine protection", "ardent defender" };
}

class HodirFrozenBlowsTankTrigger : public Trigger
{
public:
    HodirFrozenBlowsTankTrigger(PlayerbotAI* botAI) : Trigger(botAI, "hodir frozen blows tank") {}
    bool IsActive() override
    {
        if (bot->GetMapId() != 603 || !botAI->IsTank(bot) || !UldHodirHelp::FrozenBlows(bot))
            return false;
        for (char const* s : UldHodirHelp::TANK_CDS)
            if (botAI->CanCastSpell(s, bot))
                return true;
        return false;
    }
};

class HodirFrozenBlowsTankAction : public Action
{
public:
    HodirFrozenBlowsTankAction(PlayerbotAI* botAI) : Action(botAI, "hodir frozen blows tank") {}
    bool Execute(Event /*event*/) override
    {
        for (char const* s : UldHodirHelp::TANK_CDS)
            if (botAI->CanCastSpell(s, bot) && botAI->CastSpell(s, bot))
            {
                LOG_INFO("playerbots", "[Uld Hodir frozen blows] {} uses {} ({}% hp)", bot->GetName(), s,
                         uint32(bot->GetHealthPct()));
                return true;
            }
        return false;
    }
};

#endif
