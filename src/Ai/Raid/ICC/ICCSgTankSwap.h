/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

// ICC Sindragosa tank swap. Mystic Buffet stacks raid-wide in phase 3 and nothing swapped her (the main tank taunted
// her back from anyone): the tank stacked until it died and she turned on the raid (upstream issue #1219 item 5.1;
// 11-23 runs wiped at 32%, 22%, 6% with melee/Cleave on healers and ranged). A tank taunts her off a tank carrying
// 5+ stacks when it has 2 or fewer, and off any non-tank at once.

#ifndef PLAYERBOTS_ICCSGTANKSWAP_H
#define PLAYERBOTS_ICCSGTANKSWAP_H

#include "Action.h"
#include "ICCTriggers.h"
#include "Playerbots.h"
#include "SpellAuras.h"
#include "Trigger.h"

namespace IccSgTankSwap
{
    inline uint32 BuffetStacks(Unit* u)
    {
        uint32 n = 0;
        if (!u)
            return 0;
        for (auto const& [id, app] : u->GetAppliedAuras())
            if (Aura const* a = app->GetBase())
                if (a->GetSpellInfo() && a->GetSpellInfo()->SpellName[0] &&
                    std::string(a->GetSpellInfo()->SpellName[0]) == "Mystic Buffet")
                    n = std::max<uint32>(n, a->GetStackAmount());
        return n;
    }

    inline Creature* Sindragosa(Player* bot)
    {
        Creature* s = bot->FindNearestCreature(NPC_SINDRAGOSA, 100.0f, true);
        return s && s->IsInCombat() ? s : nullptr;
    }
}

class IccSindragosaTankSwapTrigger : public Trigger
{
public:
    IccSindragosaTankSwapTrigger(PlayerbotAI* botAI) : Trigger(botAI, "icc sindragosa tank swap") {}
    bool IsActive() override
    {
        // Only the two tanks that hold the tank spot swap. In 25-player a third tank stands elsewhere, and its taunt
        // dragged her ~40 yd off the spot so her melee and Cleave landed on the raid (tr-20261125-171830-6).
        if (!botAI->IsMainTank(bot) && !botAI->IsAssistTankOfIndex(bot, 0, true))
            return false;
        Creature* boss = IccSgTankSwap::Sindragosa(bot);
        if (!boss)
            return false;
        Unit* victim = boss->GetVictim();
        if (!victim || victim == bot || !victim->IsPlayer())
            return false;
        if (!botAI->IsTank(victim->ToPlayer()))
            return true;
        return IccSgTankSwap::BuffetStacks(victim) >= 5 && IccSgTankSwap::BuffetStacks(bot) <= 2;
    }
};

class IccSindragosaTankSwapAction : public Action
{
public:
    IccSindragosaTankSwapAction(PlayerbotAI* botAI) : Action(botAI, "icc sindragosa tank swap") {}
    bool Execute(Event /*event*/) override
    {
        Creature* boss = IccSgTankSwap::Sindragosa(bot);
        if (!boss)
            return false;
        for (char const* spell : { "taunt", "growl", "hand of reckoning", "dark command" })
            if (botAI->CanCastSpell(spell, boss) && botAI->CastSpell(spell, boss))
                return true;
        return false;
    }
};

#endif
