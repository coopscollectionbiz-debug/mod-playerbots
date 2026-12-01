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

#include <algorithm>
#include <cmath>
#include <vector>
#include <cstring>
#include <string>
#include <list>
#include <map>

#include "AttackAction.h"
#include "Creature.h"
#include "GameObject.h"
#include "Group.h"
#include "RtiTargetValue.h"
#include "Log.h"
#include "Map.h"
#include "ScriptMgr.h"
#include "Spell.h"
#include "SpellAuras.h"
#include "SpellInfo.h"
#include "LastMovementValue.h"
#include "MovementActions.h"
#include "NamedObjectContext.h"
#include "ObjectAccessor.h"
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

    inline bool CastingNamed(Creature* twin, char const* name)
    {
        if (!twin || !twin->IsAlive())
            return false;
        // Vortex sits in the CHANNELED slot (trace tr-20261128-0852: "Eydis Dark Vortex/66058(ch)"); check both.
        for (CurrentSpellTypes t : { CURRENT_GENERIC_SPELL, CURRENT_CHANNELED_SPELL })
            if (Spell* sp = twin->GetCurrentSpell(t))
                if (sp->GetSpellInfo()->SpellName[0] && std::strcmp(sp->GetSpellInfo()->SpellName[0], name) == 0)
                    return true;
        return false;
    }

    // Wanted essence NPC entry, or 0 when the fight is not on. Either twin can cast Dark Vortex: EVENT_SPECIAL runs on
    // one twin and has its sister cast it (boss_twin_valkyr.cpp case 1), so checking Eydis alone missed it
    // (tr-20261128-075941-1: no Dark takes at all, Dark Vortex deaths next to the Dark portal).
    inline uint32 WantedEssence(Player* bot)
    {
        Creature* eydis = bot->FindNearestCreature(EYDIS, 120.0f, true);
        Creature* fjola = bot->FindNearestCreature(FJOLA, 120.0f, true);
        if (!eydis || !fjola || !(eydis->IsInCombat() || fjola->IsInCombat()))
            return 0;
        uint32 const want =
            (CastingNamed(eydis, "Dark Vortex") || CastingNamed(fjola, "Dark Vortex")) ? DARK_ESSENCE_NPC : LIGHT_ESSENCE_NPC;
        // Diagnostic (tp-20261128-082436-1: 9 Dark Vortex deaths, 0 Dark takes): what the twins are casting.
        static uint32 lastTrace = 0;
        if (getMSTimeDiff(lastTrace, getMSTime()) > 2000)
        {
            auto cur = [](Creature* c) -> std::string {
                for (CurrentSpellTypes t : { CURRENT_GENERIC_SPELL, CURRENT_CHANNELED_SPELL })
                    if (Spell* sp = c->GetCurrentSpell(t))
                        return std::string(sp->GetSpellInfo()->SpellName[0]) + "/" + std::to_string(sp->GetSpellInfo()->Id) + (t == CURRENT_CHANNELED_SPELL ? "(ch)" : "");
                return c->HasUnitState(UNIT_STATE_CASTING) ? "casting?" : "-";
            };
            std::string const e = cur(eydis), f = cur(fjola);
            if (e != "-" || f != "-")
            {
                lastTrace = getMSTime();
                LOG_INFO("playerbots", "[ToC Val'kyr cast] Eydis {} | Fjola {} -> want {}", e, f,
                         want == DARK_ESSENCE_NPC ? "Dark" : "Light");
            }
        }
        return want;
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
        // Casters died to Dark Vortex 8 yd from the Dark portal (tr-20261128-072836-1: Rakkohs, Neastorm, Grootiam;
        // 5 Vortex ticks, no essence): a cast in progress kept them from moving or clicking. Stop casting, click from 5 yd.
        if (bot->IsNonMeleeSpellCast(false))
            bot->InterruptNonMeleeSpells(false);
        if (bot->GetExactDist2d(portal) <= 5.0f)
        {
            sScriptMgr->OnGossipHello(bot, portal);
            LOG_INFO("playerbots", "[ToC Val'kyr essence] {} took {} essence ({:.1f}yd from the portal{})", bot->GetName(),
                     want == TocValkyr::DARK_ESSENCE_NPC ? "Dark" : "Light", bot->GetExactDist2d(portal),
                     want == TocValkyr::DARK_ESSENCE_NPC ? ", Dark Vortex" : "");
            return true;
        }
        if (!bot->isMoving())
            context->GetValue<LastMovement&>("last movement")->Get().lastdelayTime = 0;
        return MoveTo(bot->GetMapId(), portal->GetPositionX(), portal->GetPositionY(), portal->GetPositionZ(), false,
                      false, false, true, MovementPriority::MOVEMENT_FORCED);
    }
};

// Hold beside a Dark portal. tp-20261128-051753-1 run 1 still lost 5 to Dark Vortex: from the arena centre every
// portal is ~32 yd away and bots were late. The raid (and Eydis, on the main tank) sits 4 yd from Dark essence 1
// (586.1,117.5), the assist tank keeps Fjola at Light essence 1 (541.0,117.3); switching to Light after the Vortex is
// not urgent, the Dark one is a few steps away.
namespace TocValkyr
{
    // Fjola was held at 544.5, 38 yd from the raid and its healers, and her tank died first in every 11-30 Val'kyr
    // wipe (tr-20261130-164019-4 at 88%, tr-20261130-171420-6). 562 keeps 20 yd between the twins, inside heal range.
    constexpr float RAID_X = 582.5f, RAID_Y = 120.5f, FJOLA_X = 562.0f, FJOLA_Y = 120.5f, HOLD_Z = 394.4f;
    inline void HoldSpot(Player* bot, float& x, float& y)
    {
        bool const at = PlayerbotAI::IsAssistTank(bot);
        x = at ? FJOLA_X : RAID_X;
        y = at ? FJOLA_Y : RAID_Y;
    }
}

class TocValkyrHoldTrigger : public Trigger
{
public:
    TocValkyrHoldTrigger(PlayerbotAI* botAI) : Trigger(botAI, "toc valkyr hold") {}
    bool IsActive() override
    {
        if (!TocValkyr::WantedEssence(bot))
            return false;
        float x, y;
        TocValkyr::HoldSpot(bot, x, y);
        return bot->GetExactDist2d(x, y) > 9.0f;
    }
};

class TocValkyrHoldAction : public MovementAction
{
public:
    TocValkyrHoldAction(PlayerbotAI* botAI) : MovementAction(botAI, "toc valkyr hold") {}
    bool Execute(Event /*event*/) override
    {
        float x, y;
        TocValkyr::HoldSpot(bot, x, y);
        if (!bot->isMoving())
            context->GetValue<LastMovement&>("last movement")->Get().lastdelayTime = 0;
        return MoveTo(bot->GetMapId(), x + frand(-3.0f, 3.0f), y + frand(-3.0f, 3.0f), TocValkyr::HOLD_Z, false, false,
                      false, false, MovementPriority::MOVEMENT_COMBAT);
    }
};

// Concentrated Light (34630) / Darkness (34628) orbs. Warcraft Wiki (Val'kyr Twins): touching the opposite colour does
// 7k and the orb explodes for ~12.5k within 8 yd (Unleashed Light/Dark deaths in the 11-30 wipes); your own colour is
// safe. A bot steps away from an opposite-colour orb within 7 yd.
namespace TocValkyr
{
    // Tanks never dodge (they dragged the twins) and healers only at touch range: ~90 dodges per bot in two runs
    // raised Dark Surge deaths from ~1 to 5-6 per wipe (tp-20261130-201634-1).
    inline Creature* BadOrb(Player* bot)
    {
        if (PlayerbotAI::IsTank(bot))
            return nullptr;
        float const range = PlayerbotAI::IsHeal(bot) ? 3.5f : 7.0f;
        bool const light = HasAuraNamed(bot, "Light Essence");
        bool const dark = HasAuraNamed(bot, "Dark Essence");
        if (!light && !dark)
            return nullptr;
        std::list<Creature*> l;
        bot->GetCreatureListWithEntryInGrid(l, light ? 34628 : 34630, range);
        for (Creature* c : l)
            if (c->IsAlive())
                return c;
        return nullptr;
    }
}

class TocValkyrOrbTrigger : public Trigger
{
public:
    TocValkyrOrbTrigger(PlayerbotAI* botAI) : Trigger(botAI, "toc valkyr orb") {}
    bool IsActive() override { return bot->GetMapId() == 649 && TocValkyr::WantedEssence(bot) && TocValkyr::BadOrb(bot); }
};

class TocValkyrOrbAction : public MovementAction
{
public:
    TocValkyrOrbAction(PlayerbotAI* botAI) : MovementAction(botAI, "toc valkyr orb") {}
    bool Execute(Event /*event*/) override
    {
        Creature* o = TocValkyr::BadOrb(bot);
        if (!o)
            return false;
        if (!bot->isMoving())
            context->GetValue<LastMovement&>("last movement")->Get().lastdelayTime = 0;
        return MoveAway(o, 10.0f, true);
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

// Faction Champions (10N: 2 healers + 4 others, boss_faction_champions.cpp). The champions ignore tank threat: every
// ~9 s RecalculateThreat() re-ranks players by distance, health under 60k and armor, so melee champions run to cloth
// healers and casters. On normal they have no PvP trinket, so stuns, fears and polymorphs hold.
// Guides (Mythic Trap, Icy Veins, Warcraft Tavern): one kill target at a time, healers first (Resto Shaman > Resto
// Druid > Disc > Holy), CC and interrupt the rest. The 11-28 healer-first attempt had no peel and lost 0/3.
// Here: one raid-wide focus (same pick on every bot, immunities skipped), and bots CC melee champions that reach a
// healer or caster.
namespace TocChamps
{
    // Kill order, Alliance and Horde entries side by side. Healer-first lost twice (11-28 0/3; 11-30
    // tp-20261130-153650-1: the Resto Druid stayed at 96% while the melee champions killed both healers in 129 s), so
    // the melee champions that do the killing go first, then the casters, then the healers.
    constexpr uint32 ORDER[] = {
        34463, 34455, /*Enh Shaman*/ 34472, 34454, /*Rogue*/ 34475, 34453, /*Warrior*/ 34471, 34456, /*Ret Paladin*/
        34461, 34458, /*Death Knight*/ 34467, 34448, /*Hunter*/ 34468, 34449, /*Mage*/ 34473, 34441, /*Shadow Priest*/
        34460, 34451, /*Boomkin*/ 34474, 34450, /*Warlock*/ 34470, 34444, /*Resto Shaman*/ 34469, 34459, /*Resto Druid*/
        34466, 34447, /*Disc Priest*/ 34465, 34445 /*Holy Paladin*/ };
    constexpr uint32 MELEE[] = { 34463, 34455, 34472, 34454, 34475, 34453, 34471, 34456, 34461, 34458 };

    // Divine Shield, Hand of Protection (physical only), Ice Block, Deterrence, Cloak of Shadows (spells only).
    inline bool Immune(Unit* c, bool physical)
    {
        if (c->HasAura(66010) || c->HasAura(65802) || c->HasAura(65871))
            return true;
        return physical ? c->HasAura(66009) : c->HasAura(65961);
    }

    inline bool IsMeleeChamp(uint32 entry)
    {
        for (uint32 e : MELEE)
            if (e == entry)
                return true;
        return false;
    }

    inline Creature* Focus(Player* bot, bool physical)
    {
        for (uint32 e : ORDER)
        {
            Creature* c = bot->FindNearestCreature(e, 120.0f, true);
            if (c && c->IsInCombat() && !Immune(c, physical))
                return c;
        }
        return nullptr;
    }

    inline bool Fighting(Player* bot)
    {
        if (bot->GetMapId() != 649 || !bot->IsAlive() || !bot->IsInCombat())
            return false;
        for (uint32 e : ORDER)
            if (Creature* c = bot->FindNearestCreature(e, 120.0f, true))
                if (c->IsInCombat())
                    return true;
        return false;
    }

    inline bool Controlled(Unit* c)
    {
        return c->HasUnitState(UNIT_STATE_STUNNED | UNIT_STATE_CONFUSED | UNIT_STATE_FLEEING) ||
               c->HasAuraType(SPELL_AURA_MOD_STUN) || c->HasAuraType(SPELL_AURA_MOD_FEAR) ||
               c->HasAuraType(SPELL_AURA_MOD_CONFUSE) || c->HasAuraType(SPELL_AURA_MOD_PACIFY_SILENCE);
    }

    // A melee champion on a healer or a cloth caster, not already controlled.
    inline Creature* PeelTarget(Player* bot, PlayerbotAI* botAI)
    {
        Creature* best = nullptr;
        for (uint32 e : MELEE)
        {
            Creature* c = bot->FindNearestCreature(e, 30.0f, true);
            if (!c || !c->IsInCombat() || Controlled(c) || Immune(c, false))
                continue;
            Unit* v = c->GetVictim();
            Player* p = v ? v->ToPlayer() : nullptr;
            if (!p || PlayerbotAI::IsTank(p) || c->GetDistance(p) > 8.0f)
                continue;
            if (!best || c->GetDistance(bot) < best->GetDistance(bot))
                best = c;
        }
        (void)botAI;
        return best;
    }

    // Stuns and horrors hold through damage, so they may land on the kill target too. The breakable CC (polymorph,
    // fear, hex, blind...) only goes on a champion that is not the focus. The champion healers dispel magic CC.
    constexpr char const* STUNS[] = { "hammer of justice", "deep freeze", "death coil", "kidney shot", "bash", "maim",
                                      "concussion blow", "shockwave", "psychic horror", "intimidating shout" };
    constexpr char const* SOFT[] = { "repentance", "polymorph", "hex", "fear", "blind", "gouge", "cyclone",
                                     "wyvern sting", "scatter shot", "hungering cold", "psychic scream" };

    inline char const* PickCc(PlayerbotAI* botAI, Player* bot, Creature* c)
    {
        for (char const* s : STUNS)
            if (botAI->CanCastSpell(s, c))
                return s;
        if (Focus(bot, botAI->IsMelee(bot)) == c)
            return nullptr;
        for (char const* s : SOFT)
            if (botAI->CanCastSpell(s, c))
                return s;
        return nullptr;
    }
}

class TocChampionsTargetTrigger : public Trigger
{
public:
    TocChampionsTargetTrigger(PlayerbotAI* botAI) : Trigger(botAI, "toc champions target") {}
    bool IsActive() override
    {
        // Tanks keep "tank assist" (it goes for the skull when a champion is on a non-tank); a second target action
        // on them flapped against it. DPS assist follows the skull, so the mark itself stops the flapping
        // (tp-20261130-154148-1: dps assist and this action alternated, every champion still at 99% after 147 s).
        if (botAI->IsHeal(bot) || botAI->IsTank(bot) || !TocChamps::Fighting(bot))
            return false;
        Creature* f = TocChamps::Focus(bot, botAI->IsMelee(bot));
        if (!f)
            return false;
        Group* g = bot->GetGroup();
        if (g && g->GetTargetIcon(RtiTargetValue::skullIndex) != f->GetGUID())
            return true;
        Unit* cur = botAI->GetUnit(bot->GetTarget());
        return cur != f;
    }
};

class TocChampionsTargetAction : public AttackAction
{
public:
    TocChampionsTargetAction(PlayerbotAI* botAI) : AttackAction(botAI, "toc champions target") {}
    bool Execute(Event /*event*/) override
    {
        Creature* f = TocChamps::Focus(bot, botAI->IsMelee(bot));
        if (!f)
            return false;
        if (Group* g = bot->GetGroup())
            if (g->GetTargetIcon(RtiTargetValue::skullIndex) != f->GetGUID())
                g->SetTargetIcon(RtiTargetValue::skullIndex, bot->GetGUID(), f->GetGUID());
        static std::map<uint32, ObjectGuid> lastFocus;
        ObjectGuid& last = lastFocus[bot->GetInstanceId()];
        if (last != f->GetGUID())
        {
            last = f->GetGUID();
            std::list<Creature*> all;
            for (uint32 e : TocChamps::ORDER)
                bot->GetCreatureListWithEntryInGrid(all, e, 200.0f);
            std::string roster;
            uint32 alive = 0;
            for (Creature* c : all)
                if (c->IsAlive())
                {
                    ++alive;
                    roster += " " + c->GetName() + "#" + std::to_string(c->GetGUID().GetCounter()) + "@" +
                              std::to_string(uint32(c->GetHealthPct())) + (c->IsInCombat() ? "" : "(ooc)");
                }
            LOG_INFO("playerbots", "[ToC Champions] {} sets focus {}#{} ({}) {:.0f}% | {} alive:{}", bot->GetName(),
                     f->GetName(), f->GetGUID().GetCounter(), f->GetEntry(), f->GetHealthPct(), alive, roster);
        }
        return Attack(f);
    }
};

class TocChampionsPeelTrigger : public Trigger
{
public:
    TocChampionsPeelTrigger(PlayerbotAI* botAI) : Trigger(botAI, "toc champions peel") {}
    bool IsActive() override
    {
        if (botAI->IsHeal(bot) || !TocChamps::Fighting(bot))
            return false;
        Creature* c = TocChamps::PeelTarget(bot, botAI);
        if (!c)
            return false;
        return TocChamps::PickCc(botAI, bot, c) != nullptr;
    }
};

class TocChampionsPeelAction : public Action
{
public:
    TocChampionsPeelAction(PlayerbotAI* botAI) : Action(botAI, "toc champions peel") {}
    bool Execute(Event /*event*/) override
    {
        Creature* c = TocChamps::PeelTarget(bot, botAI);
        if (!c)
            return false;
        char const* s = TocChamps::PickCc(botAI, bot, c);
        if (!s)
            return false;
        if (bot->IsNonMeleeSpellCast(false))
            bot->InterruptNonMeleeSpells(false);
        if (!botAI->CastSpell(s, c))
            return false;
        Unit* v = c->GetVictim();
        LOG_INFO("playerbots", "[ToC Champions] {} peels {} off {} with {}", bot->GetName(), c->GetName(),
                 v ? v->GetName() : "-", s);
        return true;
    }
};

// Anub'arak floor collapse. EVENT_SCENE_409 sets the Argent Coliseum Floor (GO 195527) to GO_DESTRUCTIBLE_DAMAGED.
// A player's client then falls through it; a server-moved bot keeps standing at the arena's z ~394 (11-28 stalls).
// Ordinary bot raids: a bot above the broken floor drops to the ground below, as a client would.
class TocFloorCollapseTrigger : public Trigger
{
public:
    TocFloorCollapseTrigger(PlayerbotAI* botAI) : Trigger(botAI, "toc floor collapse") {}
    bool IsActive() override
    {
        if (bot->GetMapId() != 649 || bot->GetPositionZ() < 380.0f || !bot->IsAlive())
            return false;
        GameObject* floor = bot->FindNearestGameObject(195527, 120.0f);
        return floor && floor->GetDestructibleState() == GO_DESTRUCTIBLE_DAMAGED && bot->GetExactDist2d(563.5f, 140.0f) < 80.0f;
    }
};

class TocFloorCollapseAction : public Action
{
public:
    TocFloorCollapseAction(PlayerbotAI* botAI) : Action(botAI, "toc floor collapse") {}
    bool Execute(Event /*event*/) override
    {
        // The raid waits at Barrett, on the arena's edge (59 yd from the centre); falling straight down there landed on a
        // ledge at z 172.5 (tr-20261128-064119-1), and walking to the centre over the broken floor is refused
        // (MoveTo FAILED x100, tr-20261128-065558-1). Drop through the middle of the arena instead.
        bool const central = bot->GetExactDist2d(563.5f, 140.0f) <= 12.0f;
        float const x = central ? bot->GetPositionX() : 563.5f + frand(-6.0f, 6.0f);
        float const y = central ? bot->GetPositionY() : 140.0f + frand(-6.0f, 6.0f);
        float const z = bot->GetMap()->GetHeight(bot->GetPhaseMask(), x, y, 300.0f, true, 200.0f);
        if (z < 100.0f || z > 200.0f)
        {
            static uint32 lastLog = 0;
            if (getMSTimeDiff(lastLog, getMSTime()) > 5000)
            {
                lastLog = getMSTime();
                LOG_INFO("playerbots", "[ToC floor] {} above the broken floor at {:.1f},{:.1f},{:.1f}: no chamber ground below (height {:.1f})",
                         bot->GetName(), x, y, bot->GetPositionZ(), z);
            }
            return false;
        }
        bot->NearTeleportTo(x, y, z + 0.5f, bot->GetOrientation());
        LOG_INFO("playerbots", "[ToC floor] {} fell through the collapsed floor to {:.1f},{:.1f},{:.1f}", bot->GetName(), x, y, z);
        return true;
    }
};

// Anub'arak (34564) submerge phase. Pursuing Spikes (NPC 34660) chase one marked player (aura 67574) and cast Impale
// (65919, 6 yd) around themselves; they fail only when a grounded Frost Sphere (34606, NOT_SELECTABLE after its
// "death": permafrost) is within 8 yd (spell_pursuing_spikes_aura). First fight (tr-20261128-072141-1): Impale 11 of 12
// deaths. Marked bot: stand on a grounded sphere, else kite. Others: stay out of 9 yd of a spike. Ranged DPS: keep two
// spheres grounded.
namespace TocAnub
{
    constexpr uint32 ANUB = 34564, SPIKE = 34660, SPHERE = 34606, MARK = 67574;

    inline Creature* GroundedSphere(Player* bot, float range)
    {
        std::list<Creature*> l;
        bot->GetCreatureListWithEntryInGrid(l, SPHERE, range);
        Creature* best = nullptr;
        for (Creature* c : l)
            if (c->IsAlive() && c->HasUnitFlag(UNIT_FLAG_NOT_SELECTABLE) && (!best || bot->GetExactDist2d(c) < bot->GetExactDist2d(best)))
                best = c;
        return best;
    }

    // The spike fails only when a frost sphere is within 8 yd of the SPIKE on its periodic tick, and Impale hits 6 yd
    // around the spike (boss_anubarak_trial.cpp HandleEffectPeriodic; Spell.dbc 65919 radius 6). A bot 3 yd beside a
    // patch was impaled while the spike was still ~9 yd from the sphere (tr-20261130-224659-3: 10 Impale deaths with bots
    // 2.8-3.6 yd from a sphere). Stand 2 yd past the sphere, away from the spike: the spike is then within 8 yd of the
    // sphere before it is within 6 yd of the bot. Warcraft Wiki: "on the far side of it from the spikes".
    inline void FarSide(Player* bot, Creature* sphere, float& x, float& y)
    {
        std::list<Creature*> sp;
        bot->GetCreatureListWithEntryInGrid(sp, SPIKE, 80.0f);
        Creature* spike = nullptr;
        for (Creature* c : sp)
            if (c->IsAlive())
                spike = c;
        float fx = spike ? spike->GetPositionX() : bot->GetPositionX(), fy = spike ? spike->GetPositionY() : bot->GetPositionY();
        float dx = sphere->GetPositionX() - fx, dy = sphere->GetPositionY() - fy, d = std::sqrt(dx * dx + dy * dy);
        if (d < 0.5f)
        {
            x = sphere->GetPositionX();
            y = sphere->GetPositionY();
            return;
        }
        x = sphere->GetPositionX() + dx / d * 2.0f;
        y = sphere->GetPositionY() + dy / d * 2.0f;
    }

    inline Creature* NearSpike(Player* bot, float range)
    {
        std::list<Creature*> l;
        bot->GetCreatureListWithEntryInGrid(l, SPIKE, range);
        for (Creature* c : l)
            if (c->IsAlive())
                return c;
        return nullptr;
    }
}

class TocAnubSpikeTrigger : public Trigger
{
public:
    TocAnubSpikeTrigger(PlayerbotAI* botAI) : Trigger(botAI, "toc anub spikes") {}
    bool IsActive() override
    {
        if (bot->GetMapId() != 649)
            return false;
        if (bot->HasAura(TocAnub::MARK))
        {
            Creature* sphere = TocAnub::GroundedSphere(bot, 100.0f);
            if (!sphere)
                return true;
            float x, y;
            TocAnub::FarSide(bot, sphere, x, y);
            return bot->GetExactDist2d(x, y) > 1.5f;
        }
        return TocAnub::NearSpike(bot, 9.0f) != nullptr;
    }
};

class TocAnubSpikeAction : public MovementAction
{
public:
    TocAnubSpikeAction(PlayerbotAI* botAI) : MovementAction(botAI, "toc anub spikes") {}
    bool Execute(Event /*event*/) override
    {
        if (!bot->isMoving())
            context->GetValue<LastMovement&>("last movement")->Get().lastdelayTime = 0;
        Creature* spike = TocAnub::NearSpike(bot, 60.0f);
        if (bot->HasAura(TocAnub::MARK))
        {
            if (Creature* sphere = TocAnub::GroundedSphere(bot, 100.0f))
            {
                static uint32 lastLog = 0;
                if (getMSTimeDiff(lastLog, getMSTime()) > 3000)
                {
                    lastLog = getMSTime();
                    LOG_INFO("playerbots", "[ToC Anub spikes] {} marked: running to grounded sphere {:.1f}yd (spike {:.1f}yd)",
                             bot->GetName(), bot->GetExactDist2d(sphere), spike ? bot->GetExactDist2d(spike) : -1.0f);
                }
                float x, y;
                TocAnub::FarSide(bot, sphere, x, y);
                return MoveTo(bot->GetMapId(), x, y, sphere->GetPositionZ(), false, false, false, true,
                              MovementPriority::MOVEMENT_FORCED);
            }
            return spike && MoveAway(spike, 20.0f, true);
        }
        return spike && MoveAway(spike, 12.0f, true);
    }
};

// Frost Spheres. 12-01 trace (tp-20261201-053027-1): with a stock target of 6 there were only 0-2 grounded spheres
// in phase 1 and 0-1 in the submerge, while all 6 flying ones were up. The sphere action and "dps assist" swapped the
// target back and forth (as with the Faction Champions), so 3k-HP spheres rarely died. Now one designated shooter (the
// first living ranged DPS) gets rti "cross" and the sphere gets the cross icon, so its own dps assist stays on it; back
// to "skull" when the stock is full or nothing is in range. Core: a slot re-summons a flying sphere 4 s after its
// sphere is down (EVENT_RESPAWN_SPHERE), grounded ones stay as patches.
namespace TocAnub
{
    constexpr uint32 SPHERE_STOCK = 6;

    inline Player* SphereShooter(Player* bot, PlayerbotAI* botAI)
    {
        if (Group* g = bot->GetGroup())
            for (GroupReference* ref = g->GetFirstMember(); ref; ref = ref->next())
                if (Player* m = ref->GetSource())
                    if (m->IsAlive() && m->GetMapId() == bot->GetMapId() && botAI->IsRangedDps(m))
                        return m;
        return nullptr;
    }

    inline Creature* SphereToShoot(Player* bot, uint32& grounded)
    {
        std::list<Creature*> l;
        bot->GetCreatureListWithEntryInGrid(l, SPHERE, 80.0f);
        grounded = 0;
        Creature* best = nullptr;
        for (Creature* c : l)
            if (c->IsAlive())
            {
                if (c->HasUnitFlag(UNIT_FLAG_NOT_SELECTABLE))
                    ++grounded;
                else if (bot->GetExactDist(c) < 60.0f && (!best || bot->GetExactDist(c) < bot->GetExactDist(best)))
                    best = c;
            }
        return best;
    }
}

class TocAnubSphereTrigger : public Trigger
{
public:
    TocAnubSphereTrigger(PlayerbotAI* botAI) : Trigger(botAI, "toc anub spheres") {}
    bool IsActive() override
    {
        if (bot->GetMapId() != 649 || bot->GetPositionZ() > 300.0f || !bot->FindNearestCreature(TocAnub::ANUB, 120.0f, true) ||
            TocAnub::SphereShooter(bot, botAI) != bot)
        {
            // Bots are reused across runs: never leave the shooter on the cross icon outside this fight.
            if (context->GetValue<std::string>("rti")->Get() == "cross")
                context->GetValue<std::string>("rti")->Set("skull");
            return false;
        }
        uint32 grounded = 0;
        Creature* s = TocAnub::SphereToShoot(bot, grounded);
        std::string const rti = context->GetValue<std::string>("rti")->Get();
        bool const want = s && grounded < TocAnub::SPHERE_STOCK;
        if (!want)
        {
            if (rti != "skull")
                context->GetValue<std::string>("rti")->Set("skull");
            return false;
        }
        Group* g = bot->GetGroup();
        return rti != "cross" || !g || g->GetTargetIcon(RtiTargetValue::crossIndex) != s->GetGUID();
    }
};

class TocAnubSphereAction : public MovementAction
{
public:
    TocAnubSphereAction(PlayerbotAI* botAI) : MovementAction(botAI, "toc anub spheres") {}
    bool Execute(Event /*event*/) override
    {
        uint32 grounded = 0;
        Creature* s = TocAnub::SphereToShoot(bot, grounded);
        Group* g = bot->GetGroup();
        if (!s || !g)
            return false;
        if (g->GetTargetIcon(RtiTargetValue::crossIndex) != s->GetGUID())
            g->SetTargetIcon(RtiTargetValue::crossIndex, bot->GetGUID(), s->GetGUID());
        context->GetValue<std::string>("rti")->Set("cross");
        // The spheres fly well above the floor: 29-36 yd in 3D was out of shooting range and grounded patches stayed at
        // 0-2 (tr-20261201-054201-1). Close to ~24 yd first.
        if (bot->GetExactDist(s) > 28.0f && !bot->IsNonMeleeSpellCast(false))
        {
            float const a = s->GetAngle(bot);
            context->GetValue<LastMovement&>("last movement")->Get().lastdelayTime = 0;
            MoveTo(bot->GetMapId(), s->GetPositionX() + 18.0f * std::cos(a), s->GetPositionY() + 18.0f * std::sin(a),
                   bot->GetPositionZ(), false, false, false, false, MovementPriority::MOVEMENT_COMBAT);
        }
        static uint32 lastLog = 0;
        if (getMSTimeDiff(lastLog, getMSTime()) > 4000)
        {
            lastLog = getMSTime();
            LOG_INFO("playerbots", "[ToC Anub spheres] {} shoots a sphere {:.1f}yd away ({} grounded)", bot->GetName(),
                     bot->GetExactDist(s), grounded);
        }
        return true;
    }
};

// Anub'arak's Nerubian Burrowers (34607) stack Expose Weakness (67720, armor down) on whatever they hit. With them on
// the main tank his melee reached 23-34k per hit (tr-20261130-171420-6: bear tank 2x 47.8k with 3 stacks, DK tank
// 3x 102.6k with 7). The assist tank holds them away from Anub'arak; DPS kill them before him.
namespace TocAnub
{
    constexpr uint32 BURROWER = 34607;
    // Warcraft Wiki (Anub'arak tactics): burrowers must be tanked ON permafrost, or they submerge and heal to full.
    // Hold spot = the grounded sphere nearest the bot that is at least 10 yd from Anub'arak.
    inline Creature* BurrowerPatch(Player* bot)
    {
        Creature* anub = bot->FindNearestCreature(34564, 80.0f, true);
        std::list<Creature*> l;
        bot->GetCreatureListWithEntryInGrid(l, 34606, 60.0f);
        Creature* best = nullptr;
        for (Creature* c : l)
            // 20 yd (was 10): at 10 the main tank's AoE threat pulled them back despite taunts (tp-20261201-074745-1:
            // 8 taunts, Expose Weakness still on the main tank).
            if (c->IsAlive() && c->HasUnitFlag(UNIT_FLAG_NOT_SELECTABLE) && (!anub || c->GetExactDist2d(anub) >= 20.0f) &&
                (!best || bot->GetExactDist2d(c) < bot->GetExactDist2d(best)))
                best = c;
        return best;
    }
    // The assist tank first takes a burrower that is on someone else (overnight trace tr-20261130-214638-1: with two
    // up, the nearest was on him and the other stayed on the main tank); everyone else takes the nearest.
    inline bool HasPermafrost(Unit* u)
    {
        for (auto const& [id, app] : u->GetAppliedAuras())
            if (std::strcmp(app->GetBase()->GetSpellInfo()->SpellName[0], "Permafrost") == 0)
                return true;
        return false;
    }

    inline Creature* Burrower(Player* bot, float range)
    {
        std::list<Creature*> l;
        bot->GetCreatureListWithEntryInGrid(l, BURROWER, range);
        bool const at = PlayerbotAI::IsAssistTank(bot);
        Creature* best = nullptr;
        for (Creature* c : l)
        {
            if (!c->IsAlive() || c->HasUnitFlag(UNIT_FLAG_NOT_SELECTABLE) || !c->IsInCombat())
                continue;
            // DPS only hit a burrower standing in Permafrost: off it, below 80% it submerges and heals
            // (boss_anubarak_trial.cpp burrower UpdateAI). The tp-20261130-225256-1 trace had 3-5 of 5 DPS on burrowers
            // and 0-2 on Anub'arak for most of the fight.
            if (!at && !HasPermafrost(c))
                continue;
            // Phase 3 (<31%): burn Anub'arak; Leeching Swarm heals him while DPS sat on a burrower (tr-20261201-072800-6:
            // 31% -> 33%, then Berserk at 25%).
            if (!at)
                if (Creature* anub = bot->FindNearestCreature(34564, 120.0f, true))
                    if (anub->GetHealthPct() < 31.0f)
                        continue;
            if (!best)
            {
                best = c;
                continue;
            }
            bool const loose = at && c->GetVictim() != bot, bestLoose = at && best->GetVictim() != bot;
            if (loose != bestLoose ? loose : bot->GetExactDist2d(c) < bot->GetExactDist2d(best))
                best = c;
        }
        return best;
    }
}

class TocAnubBurrowerTrigger : public Trigger
{
public:
    TocAnubBurrowerTrigger(PlayerbotAI* botAI) : Trigger(botAI, "toc anub burrower") {}
    bool IsActive() override
    {
        if (bot->GetMapId() != 649 || bot->GetPositionZ() > 300.0f || botAI->IsHeal(bot) || PlayerbotAI::IsMainTank(bot))
            return false;
        Creature* b = TocAnub::Burrower(bot, 60.0f);
        if (!b)
            return false;
        if (PlayerbotAI::IsAssistTank(bot))
        {
            Creature* anub = bot->FindNearestCreature(TocAnub::ANUB, 60.0f, true);
            if (b->GetVictim() == bot)
            {
                Creature* patch = TocAnub::BurrowerPatch(bot);
                if (patch ? bot->GetExactDist2d(patch) > 3.0f : (anub && bot->GetExactDist2d(anub) < 12.0f))
                    return true;
            }
            if (b->GetVictim() && b->GetVictim() != bot)
                for (char const* t : { "growl", "taunt", "dark command", "hand of reckoning", "righteous defense" })
                    if (botAI->CanCastSpell(t, b))
                        return true;
        }
        Unit* cur = botAI->GetUnit(bot->GetTarget());
        return !cur || cur->GetEntry() != TocAnub::BURROWER;
    }
};

class TocAnubBurrowerAction : public AttackAction
{
public:
    TocAnubBurrowerAction(PlayerbotAI* botAI) : AttackAction(botAI, "toc anub burrower") {}
    bool Execute(Event /*event*/) override
    {
        Creature* b = TocAnub::Burrower(bot, 60.0f);
        if (!b)
            return false;
        if (PlayerbotAI::IsAssistTank(bot) && b->GetVictim() == bot)
        {
            Creature* anub = bot->FindNearestCreature(TocAnub::ANUB, 60.0f, true);
            if (Creature* patch = TocAnub::BurrowerPatch(bot))
            {
                if (bot->GetExactDist2d(patch) > 3.0f)
                {
                    if (!bot->isMoving())
                        context->GetValue<LastMovement&>("last movement")->Get().lastdelayTime = 0;
                    static uint32 lastPatchLog = 0;
                    if (getMSTimeDiff(lastPatchLog, getMSTime()) > 3000)
                    {
                        lastPatchLog = getMSTime();
                        LOG_INFO("playerbots", "[ToC Anub burrower] {} drags burrower onto permafrost {:.1f}yd", bot->GetName(),
                                 bot->GetExactDist2d(patch));
                    }
                    return MoveTo(bot->GetMapId(), patch->GetPositionX(), patch->GetPositionY(), patch->GetPositionZ(), false,
                                  false, false, true, MovementPriority::MOVEMENT_COMBAT);
                }
            }
            else if (anub && bot->GetExactDist2d(anub) < 12.0f)
            {
                if (!bot->isMoving())
                    context->GetValue<LastMovement&>("last movement")->Get().lastdelayTime = 0;
                return MoveAway(anub, 18.0f, true);
            }
        }
        // The main tank still died with Expose Weakness x3 (tr-20261130-185949-1): attacking alone did not pull the
        // burrower. The assist tank taunts one that is on someone else.
        if (PlayerbotAI::IsAssistTank(bot) && b->GetVictim() && b->GetVictim() != bot)
            for (char const* t : { "growl", "taunt", "dark command", "hand of reckoning", "righteous defense" })
                if (botAI->CanCastSpell(t, b) && botAI->CastSpell(t, b))
                {
                    LOG_INFO("playerbots", "[ToC Anub burrower] {} taunts burrower off {} ({})", bot->GetName(),
                             b->GetVictim()->GetName(), t);
                    return true;
                }
        Unit* cur = botAI->GetUnit(bot->GetTarget());
        if (cur == b)
            return false;
        static uint32 lastLog = 0;
        if (getMSTimeDiff(lastLog, getMSTime()) > 3000)
        {
            lastLog = getMSTime();
            Unit* v = b->GetVictim();
            LOG_INFO("playerbots", "[ToC Anub burrower] {} on burrower ({}% , on {})", bot->GetName(),
                     uint32(b->GetHealthPct()), v ? v->GetName() : "-");
        }
        return Attack(b);
    }
};

// Swarm Scarabs (34605) come up during the submerge, pick random targets and stack Acid-Drenched Mandibles: 11 of 20
// deaths in tr-20261130-183541-1 (tanks and healers at 14-45k from 2-3 stacks). Everyone but the main tank and the
// healers kills the scarabs that are on a player, nearest first.
namespace TocAnub
{
    constexpr uint32 SCARAB = 34605;
    inline Creature* Scarab(Player* bot, float range)
    {
        std::list<Creature*> l;
        bot->GetCreatureListWithEntryInGrid(l, SCARAB, range);
        Creature* best = nullptr;
        for (Creature* c : l)
        {
            if (!c->IsAlive() || c->HasUnitFlag(UNIT_FLAG_NON_ATTACKABLE) || !c->IsInCombat() || !c->GetVictim() ||
                !c->GetVictim()->IsPlayer())
                continue;
            if (!best || bot->GetExactDist2d(c) < bot->GetExactDist2d(best))
                best = c;
        }
        return best;
    }
}

class TocAnubScarabTrigger : public Trigger
{
public:
    TocAnubScarabTrigger(PlayerbotAI* botAI) : Trigger(botAI, "toc anub scarabs") {}
    bool IsActive() override
    {
        if (bot->GetMapId() != 649 || bot->GetPositionZ() > 300.0f || botAI->IsHeal(bot) || PlayerbotAI::IsMainTank(bot))
            return false;
        if (!TocAnub::Scarab(bot, 30.0f))
            return false;
        Unit* cur = botAI->GetUnit(bot->GetTarget());
        return !cur || (cur->GetEntry() != TocAnub::SCARAB && cur->GetEntry() != TocAnub::BURROWER);
    }
};

class TocAnubScarabAction : public AttackAction
{
public:
    TocAnubScarabAction(PlayerbotAI* botAI) : AttackAction(botAI, "toc anub scarabs") {}
    bool Execute(Event /*event*/) override
    {
        Creature* c = TocAnub::Scarab(bot, 30.0f);
        return c && Attack(c);
    }
};

// Submerge: pre-position on permafrost. Marked bots started 20-45 yd from the nearest grounded sphere with the spike
// already 7-15 yd behind them (tr-20261130-221919-3: 8 Impale deaths in the first submerge). Warcraft Wiki: standing
// on permafrost (or behind it from the spikes) stops the Impale. While Anub'arak is submerged every non-tank waits
// within 4 yd of a grounded sphere, the raid split across the patches by group order.
namespace TocAnub
{
    inline bool Submerged(Player* bot)
    {
        Creature* anub = bot->FindNearestCreature(ANUB, 150.0f, true);
        return anub && (anub->HasAura(65981) || anub->HasUnitFlag(UNIT_FLAG_NOT_SELECTABLE));
    }

    inline Creature* AssignedPatch(Player* bot)
    {
        std::list<Creature*> l;
        bot->GetCreatureListWithEntryInGrid(l, SPHERE, 100.0f);
        std::vector<Creature*> patches;
        for (Creature* c : l)
            if (c->IsAlive() && c->HasUnitFlag(UNIT_FLAG_NOT_SELECTABLE))
                patches.push_back(c);
        if (patches.empty())
            return nullptr;
        std::sort(patches.begin(), patches.end(), [](Creature* a, Creature* b) { return a->GetGUID() < b->GetGUID(); });
        uint32 idx = 0, n = 0;
        if (Group* g = bot->GetGroup())
            for (GroupReference* ref = g->GetFirstMember(); ref; ref = ref->next())
                if (Player* m = ref->GetSource())
                {
                    if (m == bot)
                        idx = n;
                    ++n;
                }
        return patches[idx % patches.size()];
    }
}

class TocAnubSubmergeTrigger : public Trigger
{
public:
    TocAnubSubmergeTrigger(PlayerbotAI* botAI) : Trigger(botAI, "toc anub submerge") {}
    bool IsActive() override
    {
        if (bot->GetMapId() != 649 || bot->GetPositionZ() > 300.0f || PlayerbotAI::IsTank(bot) || bot->HasAura(TocAnub::MARK))
            return false;
        if (!TocAnub::Submerged(bot))
            return false;
        Creature* p = TocAnub::AssignedPatch(bot);
        return p && bot->GetExactDist2d(p) > 2.5f;
    }
};

class TocAnubSubmergeAction : public MovementAction
{
public:
    TocAnubSubmergeAction(PlayerbotAI* botAI) : MovementAction(botAI, "toc anub submerge") {}
    bool Execute(Event /*event*/) override
    {
        Creature* p = TocAnub::AssignedPatch(bot);
        if (!p)
            return false;
        if (!bot->isMoving())
            context->GetValue<LastMovement&>("last movement")->Get().lastdelayTime = 0;
        float const a = frand(0.0f, 2.0f * float(M_PI)), r = frand(0.0f, 1.5f);
        return MoveTo(bot->GetMapId(), p->GetPositionX() + r * std::cos(a), p->GetPositionY() + r * std::sin(a),
                      p->GetPositionZ(), false, false, false, false, MovementPriority::MOVEMENT_COMBAT);
    }
};

// Main-tank spot. tr-20261201-062030-1: the main tank held Anub'arak where the raid lands (711,134) and all three healers
// had NO line of sight to him at 5-13 yd (trace "noLOS"); he died at 71%. In the traces where the tank lived he stood
// around (720-738, 115-128). Phase 1: the main tank drags Anub'arak to (738,128), out in the open chamber.
class TocAnubTankSpotTrigger : public Trigger
{
public:
    TocAnubTankSpotTrigger(PlayerbotAI* botAI) : Trigger(botAI, "toc anub tank spot") {}
    bool IsActive() override
    {
        if (bot->GetMapId() != 649 || bot->GetPositionZ() > 300.0f || !PlayerbotAI::IsMainTank(bot) || TocAnub::Submerged(bot))
            return false;
        Creature* anub = bot->FindNearestCreature(TocAnub::ANUB, 80.0f, true);
        return anub && anub->IsInCombat() && anub->GetVictim() == bot && bot->GetExactDist2d(738.0f, 128.0f) > 6.0f;
    }
};

class TocAnubTankSpotAction : public MovementAction
{
public:
    TocAnubTankSpotAction(PlayerbotAI* botAI) : MovementAction(botAI, "toc anub tank spot") {}
    bool Execute(Event /*event*/) override
    {
        if (!bot->isMoving())
            context->GetValue<LastMovement&>("last movement")->Get().lastdelayTime = 0;
        return MoveTo(bot->GetMapId(), 738.0f, 128.0f, 142.6f, false, false, false, false, MovementPriority::MOVEMENT_COMBAT);
    }
};

// Phase 3 (Warcraft Wiki, Anub'arak tactics): Leeching Swarm drains 10% of each player's CURRENT health per second
// (10N) and heals Anub'arak, so keep non-tanks low (~50%) and the tanks topped; Bloodlust here. Bots healed everyone to
// full: Anub'arak went 31% -> 33% and hit Berserk at 25% (tr-20261201-072800-6). Below 30%, healers heal the tanks
// (< 85%) and non-tanks only under 40%, and otherwise hold; shamans use Bloodlust / Heroism.
namespace TocAnub
{
    inline Creature* Phase3(Player* bot)
    {
        Creature* a = bot->FindNearestCreature(ANUB, 120.0f, true);
        return a && a->IsInCombat() && a->GetHealthPct() < 30.0f && !a->HasUnitFlag(UNIT_FLAG_NOT_SELECTABLE) ? a : nullptr;
    }

    constexpr char const* HEALS[] = { "flash of light", "holy light", "holy shock", "flash heal", "greater heal",
                                      "penance", "renew", "nourish", "regrowth", "rejuvenation", "healing touch",
                                      "riptide", "lesser healing wave", "healing wave" };

    inline Player* LeechHealTarget(Player* bot)
    {
        Player* best = nullptr;
        float bestPct = 101.0f;
        if (Group* g = bot->GetGroup())
            for (GroupReference* ref = g->GetFirstMember(); ref; ref = ref->next())
                if (Player* m = ref->GetSource())
                {
                    if (!m->IsAlive() || m->GetMapId() != bot->GetMapId() || bot->GetExactDist(m) > 40.0f)
                        continue;
                    float const pct = m->GetHealthPct();
                    float const limit = PlayerbotAI::IsTank(m) ? 85.0f : 40.0f;
                    // Tanks first: compare tanks against a 50-point bonus.
                    float const score = PlayerbotAI::IsTank(m) ? pct - 50.0f : pct;
                    if (pct < limit && score < bestPct)
                    {
                        best = m;
                        bestPct = score;
                    }
                }
        return best;
    }
}

class TocAnubLeechHealTrigger : public Trigger
{
public:
    TocAnubLeechHealTrigger(PlayerbotAI* botAI) : Trigger(botAI, "toc anub leech heal") {}
    bool IsActive() override
    {
        return bot->GetMapId() == 649 && botAI->IsHeal(bot) && bot->IsAlive() && TocAnub::Phase3(bot) != nullptr;
    }
};

class TocAnubLeechHealAction : public Action
{
public:
    TocAnubLeechHealAction(PlayerbotAI* botAI) : Action(botAI, "toc anub leech heal") {}
    bool Execute(Event /*event*/) override
    {
        Player* t = TocAnub::LeechHealTarget(bot);
        if (!t)
            return true;  // hold: topping non-tanks up feeds Leeching Swarm
        if (bot->IsNonMeleeSpellCast(false))
            return true;
        for (char const* h : TocAnub::HEALS)
            if (botAI->CanCastSpell(h, t) && botAI->CastSpell(h, t))
            {
                static uint32 lastLog = 0;
                if (getMSTimeDiff(lastLog, getMSTime()) > 3000)
                {
                    lastLog = getMSTime();
                    LOG_INFO("playerbots", "[ToC Anub leech] {} {} on {} ({}%{})", bot->GetName(), h, t->GetName(),
                             uint32(t->GetHealthPct()), PlayerbotAI::IsTank(t) ? ", tank" : "");
                }
                return true;
            }
        return true;
    }
};

class TocAnubLustTrigger : public Trigger
{
public:
    TocAnubLustTrigger(PlayerbotAI* botAI) : Trigger(botAI, "toc anub lust") {}
    bool IsActive() override
    {
        if (bot->getClass() != CLASS_SHAMAN || !TocAnub::Phase3(bot))
            return false;
        return botAI->CanCastSpell("bloodlust", bot) || botAI->CanCastSpell("heroism", bot);
    }
};

class TocAnubLustAction : public Action
{
public:
    TocAnubLustAction(PlayerbotAI* botAI) : Action(botAI, "toc anub lust") {}
    bool Execute(Event /*event*/) override
    {
        for (char const* s : { "bloodlust", "heroism" })
            if (botAI->CanCastSpell(s, bot) && botAI->CastSpell(s, bot))
            {
                LOG_INFO("playerbots", "[ToC Anub leech] {} casts {} in phase 3", bot->GetName(), s);
                return true;
            }
        return false;
    }
};

// Diagnostic only (never fires an action): every 2 s while Anub'arak fights, one line per raid with the main tank's
// state and each healer's cast, range and LOS to the main tank, to reconstruct early tank deaths (11-30 overnight).
class TocAnubTraceTrigger : public Trigger
{
public:
    TocAnubTraceTrigger(PlayerbotAI* botAI) : Trigger(botAI, "toc anub trace") {}
    bool IsActive() override
    {
        if (bot->GetMapId() != 649 || bot->GetPositionZ() > 300.0f || !PlayerbotAI::IsMainTank(bot))
            return false;
        Creature* anub = bot->FindNearestCreature(TocAnub::ANUB, 120.0f, true);
        if (!anub || !anub->IsInCombat())
            return false;
        static std::map<uint32, uint32> last;
        uint32& l = last[bot->GetInstanceId()];
        uint32 const now = getMSTime();
        if (getMSTimeDiff(l, now) < 2000)
            return false;
        l = now;
        uint32 mand = 0, ew = 0;
        for (auto const& [id, app] : bot->GetAppliedAuras())
        {
            char const* n = app->GetBase()->GetSpellInfo()->SpellName[0];
            if (std::strstr(n, "Acid-Drenched"))
                mand = app->GetBase()->GetStackAmount();
            else if (std::strstr(n, "Expose Weakness"))
                ew = app->GetBase()->GetStackAmount();
        }
        static std::map<uint32, uint32> start;
        uint32& st = start[anub->GetGUID().GetCounter()];
        if (!st)
            st = now;
        // What the DPS are on: Anub'arak / burrower / scarab / sphere / other / nothing.
        uint32 onA = 0, onB = 0, onS = 0, onF = 0, onO = 0, onN = 0;
        std::string idle;
        if (Group* g = bot->GetGroup())
            for (GroupReference* ref = g->GetFirstMember(); ref; ref = ref->next())
                if (Player* m = ref->GetSource())
                    if (m->IsAlive() && !PlayerbotAI::IsHeal(m) && !PlayerbotAI::IsTank(m))
                    {
                        // Selected target: casters have no melee victim while casting.
                        Unit* t = m->GetVictim();
                        if (!t)
                            t = ObjectAccessor::GetUnit(*m, m->GetTarget());
                        if (!t) { ++onN; idle += " " + m->GetName(); }
                        else if (t->GetEntry() == TocAnub::ANUB) ++onA;
                        else if (t->GetEntry() == TocAnub::BURROWER) ++onB;
                        else if (t->GetEntry() == TocAnub::SCARAB) ++onS;
                        else if (t->GetEntry() == TocAnub::SPHERE) ++onF;
                        else ++onO;
                    }
        uint32 gr = 0, fl = 0;
        {
            std::list<Creature*> sp;
            bot->GetCreatureListWithEntryInGrid(sp, TocAnub::SPHERE, 120.0f);
            for (Creature* c : sp)
                if (c->IsAlive())
                    (c->HasUnitFlag(UNIT_FLAG_NOT_SELECTABLE) ? gr : fl)++;
        }
        std::string dps = " | spheres ground" + std::to_string(gr) + " air" + std::to_string(fl) + " | dps A" + std::to_string(onA) + " B" + std::to_string(onB) + " S" + std::to_string(onS) + " F" +
                          std::to_string(onF) + " O" + std::to_string(onO) + " -" + std::to_string(onN) + (idle.empty() ? "" : "(" + idle + " )") + " hp" +
                          std::to_string(anub->GetMaxHealth() / 1000) + "k t+" + std::to_string(getMSTimeDiff(st, now) / 1000) + "s";
        Unit* av = anub->GetVictim();
        std::string heals;
        if (Group* g = bot->GetGroup())
            for (GroupReference* ref = g->GetFirstMember(); ref; ref = ref->next())
                if (Player* m = ref->GetSource())
                    if (PlayerbotAI::IsHeal(m))
                    {
                        std::string cast = "-";
                        if (Spell* sp = m->GetCurrentSpell(CURRENT_GENERIC_SPELL))
                        {
                            Unit* t = sp->m_targets.GetUnitTarget();
                            cast = std::string(sp->GetSpellInfo()->SpellName[0]) + ">" + (t ? t->GetName() : "?");
                        }
                        heals += " | " + m->GetName() + (m->IsAlive() ? "" : "(dead)") + " " +
                                 std::to_string(uint32(m->GetExactDist(bot))) + "yd" + (m->IsWithinLOSInMap(bot) ? "" : "(noLOS)") +
                                 " mana" + std::to_string(m->GetMaxPower(POWER_MANA) ? m->GetPower(POWER_MANA) * 100 / m->GetMaxPower(POWER_MANA) : 0) +
                                 " " + cast;
                    }
        std::string adds;
        std::list<Creature*> l2;
        bot->GetCreatureListWithEntryInGrid(l2, TocAnub::BURROWER, 80.0f);
        for (Creature* c : l2)
            if (c->IsAlive())
                adds += " burrower" + std::to_string(uint32(c->GetHealthPct())) + "%>" + (c->GetVictim() ? c->GetVictim()->GetName() : "-") +
                        (c->HasUnitFlag(UNIT_FLAG_NOT_SELECTABLE) ? "(under)" : "");
        LOG_INFO("playerbots", "[ToC Anub trace] t={} anub {}%{} victim {} | MT {} {}% {}yd from anub at {:.0f},{:.0f} EW{} mand{}{}{}",
                 now, uint32(anub->GetHealthPct()), anub->HasUnitFlag(UNIT_FLAG_NOT_SELECTABLE) ? "(sub)" : "",
                 av ? av->GetName() : "-", bot->GetName(), uint32(bot->GetHealthPct()), uint32(bot->GetExactDist(anub)),
                 bot->GetPositionX(), bot->GetPositionY(), ew, mand, adds, dps + heals);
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
        triggers.push_back(new TriggerNode("toc anub spikes", { NextAction("toc anub spikes", ACTION_EMERGENCY + 5) }));
        triggers.push_back(new TriggerNode("toc anub spheres", { NextAction("toc anub spheres", ACTION_RAID + 1) }));
        triggers.push_back(new TriggerNode("toc anub burrower", { NextAction("toc anub burrower", ACTION_RAID + 2) }));
        triggers.push_back(new TriggerNode("toc anub scarabs", { NextAction("toc anub scarabs", ACTION_RAID + 1) }));
        triggers.push_back(new TriggerNode("toc anub submerge", { NextAction("toc anub submerge", ACTION_RAID + 4) }));
        triggers.push_back(new TriggerNode("toc anub tank spot", { NextAction("toc anub tank spot", ACTION_RAID + 3) }));
        triggers.push_back(new TriggerNode("toc anub leech heal", { NextAction("toc anub leech heal", ACTION_EMERGENCY + 1) }));
        triggers.push_back(new TriggerNode("toc anub lust", { NextAction("toc anub lust", ACTION_EMERGENCY + 1) }));
        triggers.push_back(new TriggerNode("toc anub trace", { NextAction("toc anub scarabs", ACTION_RAID + 1) }));
        triggers.push_back(new TriggerNode("toc floor collapse", { NextAction("toc floor collapse", ACTION_EMERGENCY + 9) }));
        triggers.push_back(
            new TriggerNode("toc valkyr essence", { NextAction("toc valkyr essence", ACTION_EMERGENCY + 3) }));
        triggers.push_back(new TriggerNode("toc valkyr target", { NextAction("toc valkyr target", ACTION_RAID + 1) }));
        triggers.push_back(new TriggerNode("toc valkyr hold", { NextAction("toc valkyr hold", ACTION_RAID + 2) }));
        triggers.push_back(new TriggerNode("toc valkyr orb", { NextAction("toc valkyr orb", ACTION_EMERGENCY + 1) }));
        triggers.push_back(
            new TriggerNode("toc champions target", { NextAction("toc champions target", ACTION_RAID + 1) }));
        triggers.push_back(new TriggerNode("toc champions peel", { NextAction("toc champions peel", ACTION_RAID + 3) }));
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
        creators["toc valkyr hold"] = &RaidTocTriggerContext::hold;
        creators["toc valkyr orb"] = &RaidTocTriggerContext::orb;
        creators["toc floor collapse"] = &RaidTocTriggerContext::floor;
        creators["toc anub spikes"] = &RaidTocTriggerContext::spikes;
        creators["toc anub spheres"] = &RaidTocTriggerContext::spheres;
        creators["toc anub burrower"] = &RaidTocTriggerContext::burrower;
        creators["toc anub scarabs"] = &RaidTocTriggerContext::scarabs;
        creators["toc anub submerge"] = &RaidTocTriggerContext::submerge;
        creators["toc anub tank spot"] = &RaidTocTriggerContext::tank_spot;
        creators["toc anub leech heal"] = &RaidTocTriggerContext::leech_heal;
        creators["toc anub lust"] = &RaidTocTriggerContext::lust;
        creators["toc anub trace"] = &RaidTocTriggerContext::anub_trace;
        creators["toc champions target"] = &RaidTocTriggerContext::champ_target;
        creators["toc champions peel"] = &RaidTocTriggerContext::champ_peel;
    }

private:
    static Trigger* fire_bomb(PlayerbotAI* ai) { return new TocFireBombTrigger(ai); }
    static Trigger* essence(PlayerbotAI* ai) { return new TocValkyrEssenceTrigger(ai); }
    static Trigger* target(PlayerbotAI* ai) { return new TocValkyrTargetTrigger(ai); }
    static Trigger* hold(PlayerbotAI* ai) { return new TocValkyrHoldTrigger(ai); }
    static Trigger* orb(PlayerbotAI* ai) { return new TocValkyrOrbTrigger(ai); }
    static Trigger* floor(PlayerbotAI* ai) { return new TocFloorCollapseTrigger(ai); }
    static Trigger* spikes(PlayerbotAI* ai) { return new TocAnubSpikeTrigger(ai); }
    static Trigger* spheres(PlayerbotAI* ai) { return new TocAnubSphereTrigger(ai); }
    static Trigger* burrower(PlayerbotAI* ai) { return new TocAnubBurrowerTrigger(ai); }
    static Trigger* scarabs(PlayerbotAI* ai) { return new TocAnubScarabTrigger(ai); }
    static Trigger* submerge(PlayerbotAI* ai) { return new TocAnubSubmergeTrigger(ai); }
    static Trigger* tank_spot(PlayerbotAI* ai) { return new TocAnubTankSpotTrigger(ai); }
    static Trigger* leech_heal(PlayerbotAI* ai) { return new TocAnubLeechHealTrigger(ai); }
    static Trigger* lust(PlayerbotAI* ai) { return new TocAnubLustTrigger(ai); }
    static Trigger* anub_trace(PlayerbotAI* ai) { return new TocAnubTraceTrigger(ai); }
    static Trigger* champ_target(PlayerbotAI* ai) { return new TocChampionsTargetTrigger(ai); }
    static Trigger* champ_peel(PlayerbotAI* ai) { return new TocChampionsPeelTrigger(ai); }
};

class RaidTocActionContext : public NamedObjectContext<Action>
{
public:
    RaidTocActionContext()
    {
        creators["toc fire bomb"] = &RaidTocActionContext::fire_bomb;
        creators["toc valkyr essence"] = &RaidTocActionContext::essence;
        creators["toc valkyr target"] = &RaidTocActionContext::target;
        creators["toc valkyr hold"] = &RaidTocActionContext::hold;
        creators["toc valkyr orb"] = &RaidTocActionContext::orb;
        creators["toc floor collapse"] = &RaidTocActionContext::floor;
        creators["toc anub spikes"] = &RaidTocActionContext::spikes;
        creators["toc anub spheres"] = &RaidTocActionContext::spheres;
        creators["toc anub burrower"] = &RaidTocActionContext::burrower;
        creators["toc anub scarabs"] = &RaidTocActionContext::scarabs;
        creators["toc anub submerge"] = &RaidTocActionContext::submerge;
        creators["toc anub tank spot"] = &RaidTocActionContext::tank_spot;
        creators["toc anub leech heal"] = &RaidTocActionContext::leech_heal;
        creators["toc anub lust"] = &RaidTocActionContext::lust;
        creators["toc champions target"] = &RaidTocActionContext::champ_target;
        creators["toc champions peel"] = &RaidTocActionContext::champ_peel;
    }

private:
    static Action* fire_bomb(PlayerbotAI* ai) { return new TocFireBombAction(ai); }
    static Action* essence(PlayerbotAI* ai) { return new TocValkyrEssenceAction(ai); }
    static Action* target(PlayerbotAI* ai) { return new TocValkyrTargetAction(ai); }
    static Action* hold(PlayerbotAI* ai) { return new TocValkyrHoldAction(ai); }
    static Action* orb(PlayerbotAI* ai) { return new TocValkyrOrbAction(ai); }
    static Action* floor(PlayerbotAI* ai) { return new TocFloorCollapseAction(ai); }
    static Action* spikes(PlayerbotAI* ai) { return new TocAnubSpikeAction(ai); }
    static Action* spheres(PlayerbotAI* ai) { return new TocAnubSphereAction(ai); }
    static Action* burrower(PlayerbotAI* ai) { return new TocAnubBurrowerAction(ai); }
    static Action* scarabs(PlayerbotAI* ai) { return new TocAnubScarabAction(ai); }
    static Action* submerge(PlayerbotAI* ai) { return new TocAnubSubmergeAction(ai); }
    static Action* tank_spot(PlayerbotAI* ai) { return new TocAnubTankSpotAction(ai); }
    static Action* leech_heal(PlayerbotAI* ai) { return new TocAnubLeechHealAction(ai); }
    static Action* lust(PlayerbotAI* ai) { return new TocAnubLustAction(ai); }
    static Action* champ_target(PlayerbotAI* ai) { return new TocChampionsTargetAction(ai); }
    static Action* champ_peel(PlayerbotAI* ai) { return new TocChampionsPeelAction(ai); }
};

#endif
