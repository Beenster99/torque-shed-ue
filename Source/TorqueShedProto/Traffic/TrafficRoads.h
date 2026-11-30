// [AI traffic] Rails made from a ride's roads (TrafficCore.h's Rail): the road a rider is on, as one line.
//
// On the ride's own road (road 0) the rail is that road, end to end. On any other road it is that road from junction to
// junction carried on through its junctions both ways: along the through road where it is one of a junction's through
// arms, else the straightest way on (no turn sharper than TurnMost), onto the ride's road where it meets it, as far as
// ReachM or the roads laid so far. Traffic on it passes through junctions as through traffic (stage 2: no turning yet).
//
// Each rail has a Key that says exactly what it is made of, so a co-op client makes the same rail from it (RailFromKey).
// Plain C++ (SimTest's world_ride runs the traffic along its rides with WORLD_RIDE_TRAFFIC=1).
#pragma once

#include "TrafficCore.h"

#include <string>

namespace TorqueWorld { class RidePlan; }

namespace TorqueTraffic
{
constexpr double ReachM = 3000.0;    // a side road's rail carried on this far each way
constexpr double TurnMost = 0.9;     // radians (about 50 degrees): the most it turns where no road is the through road

// The rail for a rider at (X, Z) (ride frame): false if it is on no road (a car park, a field). Out's Key says what it is
// made of; Out.Id is left 0.
bool RailFor(const TorqueWorld::RidePlan& Plan, double X, double Z, Rail& Out);
// The rail a Key says (a co-op client: the host's rail). False if any of its roads isn't laid here yet.
bool RailFromKey(const TorqueWorld::RidePlan& Plan, const std::string& Key, Rail& Out);
} // namespace TorqueTraffic
