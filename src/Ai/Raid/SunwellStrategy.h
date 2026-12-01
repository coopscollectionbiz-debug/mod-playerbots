/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

// Sunwell Plateau (580) has no playerbots raid strategy. This one only hosts the raid resistance buff
// (RaidResistanceBuff.h; its trigger and action are registered in the shared Naxx/AQ40 contexts).

#ifndef PLAYERBOTS_SUNWELLSTRATEGY_H
#define PLAYERBOTS_SUNWELLSTRATEGY_H

#include "Strategy.h"

class RaidSunwellStrategy : public Strategy
{
public:
    RaidSunwellStrategy(PlayerbotAI* ai) : Strategy(ai) {}
    std::string const getName() override { return "sunwell"; }
    void InitTriggers(std::vector<TriggerNode*>& triggers) override
    {
        triggers.push_back(
            new TriggerNode("raid resistance buff", { NextAction("raid resistance buff", ACTION_RAID + 5) }));
        // Eredar Twins: out of Alythess's Blaze patches, and ranged/healers spread against Conflagration (SunwellActions.h).
        triggers.push_back(
            new TriggerNode("eredar blaze", { NextAction("eredar move out of blaze", ACTION_RAID + 3) }));
        triggers.push_back(
            new TriggerNode("eredar conflagration spread", { NextAction("eredar conflagration spread", ACTION_RAID + 2) }));
        // Brutallus: tank swap on Stomp (SunwellActions.h).
        triggers.push_back(new TriggerNode("brutallus tank swap", { NextAction("brutallus taunt", ACTION_EMERGENCY + 2) }));
        // Brutallus: a Burn carrier steps away from neighbours (2 yd spread).
        triggers.push_back(new TriggerNode("brutallus burn", { NextAction("brutallus burn spread", ACTION_RAID + 3) }));
        // Brutallus: Meteor Slash soak rotation (3 DPS groups in front, everyone else out of the cone).
        triggers.push_back(new TriggerNode("brutallus meteor slash", { NextAction("brutallus meteor slash position", ACTION_RAID + 2) }));
        // Kalecgos: fill the spectral realm on each Rift, fight Sathrovarr inside, hold Kalecgos at low HP.
        triggers.push_back(new TriggerNode("kalecgos enter realm", { NextAction("kalecgos enter realm", ACTION_EMERGENCY + 1) }));
        triggers.push_back(new TriggerNode("kalecgos attack sathrovarr", { NextAction("kalecgos attack sathrovarr", ACTION_RAID + 4) }));
        triggers.push_back(new TriggerNode("kalecgos hold dps", { NextAction("kalecgos hold dps", ACTION_RAID + 4) }));
        // Felmyst air phase: out of Demonic Vapor clouds; sideways out of a Deep Breath lane.
        triggers.push_back(new TriggerNode("felmyst deep breath", { NextAction("felmyst deep breath", ACTION_EMERGENCY + 6) }));
        triggers.push_back(new TriggerNode("felmyst vapor", { NextAction("felmyst vapor", ACTION_EMERGENCY + 5) }));
        triggers.push_back(new TriggerNode("felmyst charmed ally", { NextAction("felmyst charmed ally", ACTION_EMERGENCY + 3) }));
        triggers.push_back(new TriggerNode("muru dark fiend", { NextAction("muru dark fiend", ACTION_EMERGENCY + 4) }));
        // "muru darkness" (step out of the 15 yd Darkness) is not registered: Darkness deaths fell 5-8 -> 0-1 but Dark
        // Fiend explosions rose to 12-21 (tp-20261201-050152-1, -050656-1) as fiends chased the bots that left.
        triggers.push_back(new TriggerNode("kj shield", { NextAction("kj shield", ACTION_EMERGENCY + 8) }));
        triggers.push_back(new TriggerNode("kj stack on drake", { NextAction("kj stack on drake", ACTION_EMERGENCY + 7) }));
        triggers.push_back(new TriggerNode("kj orb", { NextAction("kj orb", ACTION_RAID + 5) }));
    }
};

#endif
