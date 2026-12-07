// [AI traffic, stage 6] The AI bikers' riding: how one AI biker rides its lane, when it overtakes and filters, and when
// it nods or waves (beenster, Nov 30 2026, on the plan https://claude.ai/code/artifact/bc25348b-c815-43c7-93a5-f8fb4235845d:
// "We dont want other riders with us - but we do want them to wave or nod at us as we pass them"; "Bikers like to
// overtake more often").
//
// Plain C++, no Unreal (SimTest/biker_test.cpp). The traffic system owns the rails, spawning and drawing order; for
// each of its vehicles that is a biker it calls Step once a tick with what the biker can see (View), and applies what
// comes back (Out): the speed to ride at and where across the road to be. Everything is in the biker's own frame:
// distances along its direction of travel (ahead +), speeds along it (oncoming are -), and across the road from its own
// lane's centre (towards the crown line +, so an overtaking biker is at about one lane width).
//
// The rules (the plan's stage 6):
//   - each biker has a pace of its own, quicker than the drivers', never above what the bend ahead allows;
//   - it never sits behind a car, lorry or slower rider: it closes up, waits for a stretch it can see along that is
//     clear for the whole move (no oncoming vehicle needs to brake, none could appear from beyond the sight line, no
//     junction or no-overtaking mark in the way), and goes, passing a short queue in one go if it can; that includes
//     the player;
//   - where the road is wide enough it filters past a slow or stopped queue along the crown line, at filtering pace;
//   - it never rides with the player or their group: it does not hang on behind a player at the player's pace (it
//     passes, or drops right back), and after a player overtakes it it eases off and lets them go;
//   - it nods or waves as it passes a player: oncoming, overtaking them, and being overtaken; and back when a player
//     nods or waves at it. A wave only on a straight at a sensible speed (the left hand leaves the bar); otherwise a nod.
//
// Deterministic: a biker's choices come from its own Seed and the inputs, so the co-op host's and a test's runs agree.
#pragma once

#include <cstdint>
#include <vector>

namespace TorqueTraffic
{
class Stream;
namespace Bikers
{
// What a vehicle near the biker is.
enum class OtherKind : unsigned char { Car, Van, Heavy, Tractor, Bike, Player };

// Something near the biker, in its frame.
struct Other
{
	double Ahead = 0.0;     // m along the biker's way from its front to this one's back (going its way: negative once
	                        // that is level with or behind the biker; fully behind below -(Length + 2.2)); oncoming:
	                        // from the biker's front to this one's front
	double Speed = 0.0;     // m/s along the biker's direction (oncoming negative)
	double Across = 0.0;    // its middle, m across from the biker's lane centre (+ towards the crown)
	double Length = 4.5;    // m
	double Width = 1.8;     // m
	OtherKind Kind = OtherKind::Car;
	bool bSameWay = true;   // travelling the biker's way
	int32_t PlayerId = -1;  // a rider's id (Kind Player), for the nods
	int32_t Group = -1;     // an AI biker's group (Kind Bike): bikers never overtake their own group
	bool bPlayerGesture = false;   // that rider is nodding or waving now
};

// The road as the biker sees it.
struct Road
{
	double Limit = 26.8;          // m/s (60 mph)
	double LaneWidth = 3.2;       // m, its own lane
	double OtherLaneWidth = 3.2;  // m, the oncoming lane (0: one-way or single track, no overtaking)
	double SightClear = 300.0;    // m it can see along the road ahead (bends, crests, hedges)
	double NoPassAhead = 1e9;     // m to the next place no overtaking is allowed (a junction, solid centre line, a
	                              // crossing, a narrowing, the end of the clear road); 0 if it's here now
	double BendSpeed = 1e9;       // m/s the next bend can be taken at (for a car; a biker takes a little more)
	double BendAhead = 1e9;       // m to it
	bool bOneWay = false;
	bool bTown = false;
	double HomeMax = 1e9;         // [179] the most it rides out from its lane's centre when not overtaking or filtering
	                              // (its outside edge kept 0.3 m short of the centre line: beenster, 177 co-op ride,
	                              // "riders coming in the opposite direction need to stay in lane unless overtaking")
};

// One AI biker's settings, fixed when it is made.
struct Rider
{
	uint64_t Seed = 1;
	double Pace = 1.08;      // its cruising speed against the limit (1.0 = the limit)
	double Boldness = 0.5;   // 0..1: how much clear road it wants before going, how close it sits
	double Accel = 3.2;      // m/s/s it uses when cruising up to pace
	double PassAccel = 5.5;  // m/s/s overtaking
	double Brake = 6.0;      // m/s/s it will brake at
	double MaxSpeed = 60.0;  // m/s the bike can do
	double RidePos = 0.55;   // m from its lane centre it likes to ride (UK: a little in from the kerb)
	int32_t Group = -1;      // a group it rides in (others with the same), or -1
	int32_t GroupSlot = 0;   // 0 leads, 1.. follow in a staggered line
};

enum class Mode : unsigned char { Cruise, Follow, Pass, Return, Filter, Yield };
const char* ModeName(Mode M);

enum class Gesture : unsigned char { None, Nod, Wave };

// What one biker carries from tick to tick.
struct State
{
	double Speed = 0.0;        // m/s
	double Across = 0.0;       // m from its lane centre (towards the crown +)
	Mode M = Mode::Cruise;
	double ModeTime = 0.0;     // s in this mode
	double PassUntil = 0.0;    // m along the biker's way, relative to now: the front of the queue it's passing
	double EaseOff = 0.0;      // s left of letting a player who passed it get away
	double BehindPlayer = 0.0; // s it has sat behind a player at their pace
	// The gesture under way (kind, s since it began) and who it's for.
	Gesture G = Gesture::None;
	double GTime = 0.0;
	int32_t GFor = -1;
	// The riders it has already greeted on this meeting (until they are well apart again).
	struct Met { int32_t PlayerId; double Was; bool bGreeted; };
	std::vector<Met> MetPlayers;
	uint64_t Rng = 0;
};

// What the traffic system does with the biker this tick.
struct Out
{
	double Speed = 0.0;          // m/s to ride at now (already eased by its acceleration and braking)
	double Across = 0.0;         // m from its lane centre to be at now (already eased)
	bool bOutOfLane = false;     // over the crown line (overtaking, filtering): followers ignore it, oncoming see it
	bool bIndicateOut = false;   // indicating to pull out (right) or back in (left)
	bool bIndicateIn = false;
	Gesture StartGesture = Gesture::None;   // a gesture began this tick (for co-op: send it)
	int32_t GestureFor = -1;
};

// Ride one tick of Dt seconds.
Out Step(const Rider& R, State& S, const Road& Rd, const std::vector<Other>& Near, double Dt);

// The gesture's pose now: the head's nod (degrees down) and the left arm's wave (0 on the bar, 1 out and down at full
// stretch; WaveSwing, -1..1, its small to and fro). Drawing calls this with the state's G and GTime.
struct Pose { double NodDeg = 0.0, Wave = 0.0, WaveSwing = 0.0; };
Pose GesturePose(Gesture G, double T);
double GestureLength(Gesture G);

// A new biker's settings from a seed: its pace (from the traffic's driver-speed slider's spread, SpeedBias -1..1,
// always a little quicker than drivers), boldness, its riding line. PlayerPace (m/s, 0 if none) keeps it from
// being made at a player's speed: its pace is set clear of it, so it passes or is passed and never rides alongside.
Rider MakeRider(uint64_t Seed, double SpeedBias, double Limit, double PlayerPace);

// An overtake from here worked out: the speed it would go at, how long it takes (s), how far the biker travels (m)
// and how much clear road it needs (m): its own travel, plus how far an unseen oncoming vehicle coming at a little
// over the limit would travel meanwhile, plus a margin (more for a timid rider). Gap: m to the queue's back;
// QueueLength: m from its back to its front. Exposed for the tests.
struct PassPlan { double Speed = 0.0, Time = 0.0, Own = 0.0, Need = 0.0; };
PassPlan PassNeeds(const Rider& R, double Speed, double Gap, double QueueLength, double QueueSpeed, double Limit);

// Whether a lane pair is wide enough to filter along the crown line beside vehicles of Width (m).
bool CanFilter(const Road& Rd, double Width, bool bOncomingNear);

// How far apart (m) a rider and a biker must be before they count as having met again (gestures reset).
constexpr double MeetResetM = 160.0;

// A rider's pace moved clear of a player's (at least 12% either side), so it never rides alongside them.
void KeepClearOf(Rider& R, uint64_t& Rng, double Limit, double PlayerPace);

// Puts this brain in charge of the stream's bikers (EKind::Biker): each keeps its own State, and the gesture under way
// goes out in the vehicle's Aux (AuxGesture / AuxCount read it back), so co-op clients and the drawing see the same nod.
void Install(Stream& S);
inline Gesture AuxGesture(uint8_t Aux) { return Gesture(Aux & 3u); }
inline int AuxCount(uint8_t Aux) { return int(Aux >> 2); }

// [179] (beenster, 177 co-op ride: "Bikers need to have rev sounds matching their speeds and appropriate sounds for
// their bike type") The engine an AI bike model has: our own recordings, Data/Audio/Traffic traffic_biker_<n>.
enum class Engine : int { Twin360 = 0, Triple = 1, Inline4 = 2, VTwin = 3, Single = 4, Parallel = 5, Boxer = 6, Count = 7 };
// From its json entry (Data/RideUK/Traffic/ai_bikers.json, the bought ones'): "engine" if it names one (twin360,
// triple, inline4, vtwin, single, parallel, boxer), else by its family (Naked, Sport, Adventure, Cruiser, Cafe,
// Classic, MX), else by how its rider sits (lean_deg: tucked in a sports bike's, upright, laid back on a cruiser).
// Model: its number, to tell two of a family apart.
Engine EngineFor(const char* Named, const char* Family, double LeanDeg, int Model);
// How it revs: the road speed (m/s) at the top of each gear and the loop's pitch at idle, at the bottom and the top of
// a gear (the recordings are made at about the middle). A sports four screams, a cruiser twin lopes.
struct Revs { double Gears[6]; double Idle, Low, High; };
const Revs& RevsOf(Engine E);
}
}
