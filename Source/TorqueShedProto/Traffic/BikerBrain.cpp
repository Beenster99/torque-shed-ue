// [AI traffic, stage 6] The AI bikers' riding. See BikerBrain.h.
#include "BikerBrain.h"
#include "TrafficCore.h"

#include <algorithm>
#include <cmath>
#include <memory>
#include <unordered_map>

namespace TorqueTraffic
{
namespace Bikers
{
namespace
{
constexpr double BikeLength = 2.2;      // m, bike and rider
constexpr double BikeHalfWidth = 0.45;  // m, at the bars and the rider's knees
constexpr double NodLength = 0.75;      // s
constexpr double WaveLength = 1.9;      // s

double Clamp(double V, double Lo, double Hi) { return V < Lo ? Lo : (V > Hi ? Hi : V); }

// The room an overtaker leaves when it pulls back in at speed V: behind it (to what it passed) and in front of it.
double ReturnBack(double V) { return 3.0 + 0.3 * V; }
double ReturnFront(double V) { return 4.0 + 0.3 * V; }

// A small, fixed random stream (splitmix64): the same seed rides the same way everywhere.
uint64_t Mix(uint64_t& X)
{
	X += 0x9E3779B97F4A7C15ull;
	uint64_t Z = X;
	Z = (Z ^ (Z >> 30)) * 0xBF58476D1CE4E5B9ull;
	Z = (Z ^ (Z >> 27)) * 0x94D049BB133111EBull;
	return Z ^ (Z >> 31);
}
double Uniform(uint64_t& X) { return double(Mix(X) >> 11) * (1.0 / 9007199254740992.0); }

// Eased towards a target at no more than Rate per second.
double Toward(double V, double Target, double Rate, double Dt)
{
	const double Step = Rate * Dt;
	return V + Clamp(Target - V, -Step, Step);
}

// Whether another vehicle is in the strip the biker rides along at Across (its lane, or out over the crown).
bool InPath(const Other& O, double Across)
{
	return std::fabs(O.Across - Across) < O.Width * 0.5 + BikeHalfWidth + 0.35;
}

// The oncoming lane's centre, m from the biker's lane centre.
double OtherLaneCentre(const Road& Rd) { return 0.5 * (Rd.LaneWidth + Rd.OtherLaneWidth); }

// The gap the biker keeps behind a vehicle (IDM's s*): a short one, bikers sit closer than drivers.
double WantedGap(const Rider& R, double V, double Dv)
{
	const double Headway = 0.9 + 0.7 * (1.0 - R.Boldness);
	return 2.0 + V * Headway + V * Dv / (2.0 * std::sqrt(R.Accel * R.Brake));
}

// Intelligent driver model: the acceleration towards V0 behind a vehicle Gap m ahead closing at Dv.
double Idm(const Rider& R, double A, double V, double V0, bool bLeader, double Gap, double Dv)
{
	const double Free = 1.0 - std::pow(std::max(V, 0.0) / std::max(V0, 0.5), 4.0);
	double Acc = A * Free;
	if (V0 < V) Acc = std::max(Acc, -R.Brake * 0.6);   // (slowing for a bend or a limit: a steady brake, not a stamp)
	if (bLeader)
	{
		const double S = std::max(Gap, 0.1);
		const double Star = std::max(0.0, WantedGap(R, V, Dv));
		Acc -= A * (Star / S) * (Star / S);
	}
	return Clamp(Acc, -9.0, A);
}

State::Met& MetOf(State& S, int32_t Id, double Ahead)
{
	for (State::Met& M : S.MetPlayers)
		if (M.PlayerId == Id) return M;
	S.MetPlayers.push_back({Id, Ahead, false});
	return S.MetPlayers.back();
}
}

const char* ModeName(Mode M)
{
	switch (M)
	{
	case Mode::Cruise: return "cruise";
	case Mode::Follow: return "follow";
	case Mode::Pass: return "pass";
	case Mode::Return: return "return";
	case Mode::Filter: return "filter";
	case Mode::Yield: return "yield";
	}
	return "?";
}

double GestureLength(Gesture G)
{
	return G == Gesture::Nod ? NodLength : (G == Gesture::Wave ? WaveLength : 0.0);
}

Pose GesturePose(Gesture G, double T)
{
	Pose P;
	if (G == Gesture::Nod)
	{
		// (a single deliberate dip: down quickly, held a moment, back up)
		const double U = Clamp(T / NodLength, 0.0, 1.0);
		const double Down = U < 0.3 ? U / 0.3 : (U < 0.5 ? 1.0 : 1.0 - (U - 0.5) / 0.5);
		P.NodDeg = 16.0 * (Down * Down * (3.0 - 2.0 * Down));
	}
	else if (G == Gesture::Wave)
	{
		// (the left hand off the bar, the arm swung down and out, held with a small to and fro, then back)
		const double Up = Clamp(T / 0.35, 0.0, 1.0), Back = Clamp((WaveLength - T) / 0.4, 0.0, 1.0);
		const double W = std::min(Up, Back);
		P.Wave = W * W * (3.0 - 2.0 * W);
		P.WaveSwing = std::sin(T * 2.0 * 3.14159265358979 * 1.6) * P.Wave;
		P.NodDeg = 5.0 * P.Wave;   // (a little dip of the head with it)
	}
	return P;
}

Rider MakeRider(uint64_t Seed, double SpeedBias, double Limit, double PlayerPace)
{
	Rider R;
	R.Seed = Seed ? Seed : 1;
	uint64_t X = R.Seed;
	const double U = Uniform(X);
	// (bikers ride a little quicker than drivers: centred a touch over the limit, moved by the speed slider, and a
	// share well over it at the brisk end, as with the drivers)
	const double Bias = Clamp(SpeedBias, -1.0, 1.0);
	R.Pace = 0.98 + 0.10 * Bias + (U - 0.5) * 0.22;
	if (Uniform(X) < 0.12 + 0.18 * std::max(0.0, Bias)) R.Pace += 0.12 + 0.12 * Uniform(X);
	R.Boldness = Clamp(0.25 + 0.6 * Uniform(X) + 0.15 * Bias, 0.0, 1.0);
	R.Accel = 2.6 + 1.4 * R.Boldness;
	R.PassAccel = 4.5 + 2.5 * R.Boldness;
	R.Brake = 5.5 + 1.5 * Uniform(X);
	R.RidePos = 0.35 + 0.4 * Uniform(X);
	KeepClearOf(R, X, Limit, PlayerPace);
	return R;
}

void KeepClearOf(Rider& R, uint64_t& X, double Limit, double PlayerPace)
{
	// (never made at a player's pace: at least 12% either side of it, so it passes or falls behind and never rides
	// alongside; bikers mostly come past, so a clash goes quicker two times in three)
	if (PlayerPace > 1.0 && Limit > 1.0)
	{
		const double Their = PlayerPace / Limit;
		if (std::fabs(R.Pace - Their) < 0.12 * Their)
			R.Pace = Uniform(X) < 0.67 ? Their * 1.14 : Their * 0.86;
	}
	R.Pace = Clamp(R.Pace, 0.7, 1.32);
}

PassPlan PassNeeds(const Rider& R, double Speed, double Gap, double QueueLength, double QueueSpeed, double Limit)
{
	PassPlan P;
	// (the speed it passes at: well clear of the queue's, at least its own pace, never silly in a 30)
	P.Speed = std::max(QueueSpeed + 7.0 + 5.0 * R.Boldness, R.Pace * Limit * 1.05);
	P.Speed = std::min({P.Speed, R.MaxSpeed, Limit * (1.25 + 0.2 * R.Boldness), QueueSpeed + 18.0});
	P.Speed = std::max(P.Speed, Speed);
	// (how far it must go past the queue: up to it, along it, its own length and a return gap in front of it)
	const double Rel = std::max(Gap, 0.0) + QueueLength + BikeLength + ReturnBack(P.Speed) + 1.0;
	// (accelerating from its speed at PassAccel to the pass speed, relative to the queue)
	const double V0 = std::max(Speed - QueueSpeed, 0.0), V1 = std::max(P.Speed - QueueSpeed, 0.5);
	const double TAcc = std::max(V1 - V0, 0.0) / R.PassAccel;
	const double DAcc = (V0 + V1) * 0.5 * TAcc;
	double T = DAcc >= Rel ? (-V0 + std::sqrt(V0 * V0 + 2.0 * R.PassAccel * Rel)) / R.PassAccel : TAcc + (Rel - DAcc) / V1;
	T += 1.2;   // (pulling out and back in)
	P.Time = T;
	P.Own = QueueSpeed * T + Rel;
	const double Unseen = Limit * 1.05;
	P.Need = P.Own + Unseen * T + 15.0 + 25.0 * (1.0 - R.Boldness);
	return P;
}

bool CanFilter(const Road& Rd, double Width, bool bOncomingNear)
{
	// (along the crown line between the queue and the oncoming lane: the queue's car sits in the middle of its lane,
	// the bike needs its own width and a little either side; with nothing oncoming close it can use the other lane)
	const double Room = Rd.LaneWidth * 0.5 - Width * 0.5 + (bOncomingNear ? Rd.OtherLaneWidth * 0.5 - 0.95 : Rd.OtherLaneWidth);
	return Rd.OtherLaneWidth > 0.0 && Room >= 2.0 * BikeHalfWidth + 0.5;
}

Out Step(const Rider& R, State& S, const Road& Rd, const std::vector<Other>& Near, double Dt)
{
	Out O;
	Dt = Clamp(Dt, 0.0, 0.25);
	if (S.Rng == 0) S.Rng = R.Seed * 0x2545F4914F6CDD1Dull + 7;
	S.ModeTime += Dt;
	S.EaseOff = std::max(0.0, S.EaseOff - Dt);
	if (S.G != Gesture::None)
	{
		S.GTime += Dt;
		if (S.GTime >= GestureLength(S.G)) { S.G = Gesture::None; S.GTime = 0.0; S.GFor = -1; }
	}
	const double V = S.Speed;
	const double OtherCentre = OtherLaneCentre(Rd);
	const bool bCanUseOtherLane = Rd.OtherLaneWidth > 0.0;
	// (a group rides staggered; [179] whoever's on the crown side of the stagger still in its own lane)
	const double Home = std::min(R.RidePos + (R.Group >= 0 && (R.GroupSlot % 2) == 1 ? 0.75 : 0.0), Rd.HomeMax);

	// --- The speed it wants: its pace, the bend ahead, a player it's letting go -------------------------------------
	double Want = std::min(R.Pace * Rd.Limit * (Rd.bTown ? 0.97 : 1.0), R.MaxSpeed);
	{
		const double Vb = Rd.BendSpeed * 1.08;   // (a biker takes a bend a little quicker than a car)
		if (Vb < 1e8) Want = std::min(Want, std::sqrt(Vb * Vb + 2.0 * R.Brake * 0.55 * std::max(0.0, Rd.BendAhead - 4.0)));
	}
	const Other* PlayerAhead = nullptr;
	for (const Other& X : Near)
		if (X.Kind == OtherKind::Player && X.bSameWay && X.Ahead > 0.0 && X.Ahead < 250.0 && (!PlayerAhead || X.Ahead < PlayerAhead->Ahead))
			PlayerAhead = &X;
	if (S.EaseOff > 0.0 && PlayerAhead) Want = std::min(Want, std::max(PlayerAhead->Speed * 0.82, 4.0));

	// --- What's ahead in its lane, and the queue it would have to pass ------------------------------------------------
	const double LaneAcross = Home;
	const Other* Leader = nullptr;
	for (const Other& X : Near)
		if (X.bSameWay && X.Ahead > -0.5 && InPath(X, LaneAcross) && (!Leader || X.Ahead < Leader->Ahead)) Leader = &X;
	// (the queue: the leader and whatever is close in front of it, until there's a gap it could return into)
	double QueueFront = 0.0, QueueSpeed = 0.0, QueueBack = 0.0;
	bool bQueueOwnGroup = false, bQueueHasPlayer = false;
	int32_t QueueCount = 0;
	if (Leader)
	{
		std::vector<const Other*> Lane;
		for (const Other& X : Near)
			if (X.bSameWay && X.Ahead >= Leader->Ahead && std::fabs(X.Across) < Rd.LaneWidth * 0.5 + 0.3) Lane.push_back(&X);
		std::sort(Lane.begin(), Lane.end(), [](const Other* A, const Other* B) { return A->Ahead < B->Ahead; });
		QueueBack = Leader->Ahead;
		QueueFront = Leader->Ahead + Leader->Length;
		QueueSpeed = Leader->Speed;
		QueueCount = 1;
		bQueueOwnGroup = R.Group >= 0 && Leader->Group == R.Group;
		bQueueHasPlayer = Leader->Kind == OtherKind::Player;
		for (const Other* X : Lane)
		{
			if (X == Leader) continue;
			const double Gap = X->Ahead - QueueFront;
			const double Vp = std::min(QueueSpeed + 12.0, Rd.Limit * 1.3);
			if (Gap > ReturnBack(Vp) + BikeLength + ReturnFront(Vp) + 3.0) break;   // (room to slot back in before it)
			QueueFront = std::max(QueueFront, X->Ahead + X->Length);
			QueueSpeed = std::max(QueueSpeed, X->Speed);   // (the queue moves at its front's pace, near enough)
			bQueueHasPlayer = bQueueHasPlayer || X->Kind == OtherKind::Player;
			++QueueCount;
		}
	}

	// --- Never ride with a player: sat behind one at their pace for a while, go past or drop right back ---------------
	if (Leader && Leader->Kind == OtherKind::Player && Leader->Ahead < 90.0 && std::fabs(Leader->Speed - V) < 2.5 && S.M != Mode::Pass)
		S.BehindPlayer += Dt;
	else
		S.BehindPlayer = std::max(0.0, S.BehindPlayer - Dt * 0.5);
	if (S.BehindPlayer > 6.0)
	{
		S.BehindPlayer = 0.0;
		uint64_t X = S.Rng;
		if (Uniform(X) < 0.35 + 0.5 * R.Boldness && Leader) Want = std::max(Want, Leader->Speed + 4.0);   // (go past)
		else S.EaseOff = 45.0;                                                                           // (or let them go)
		S.Rng = X;
	}

	// --- Oncoming in the lane it would pass in; and someone already overtaking it ---------------------------------------
	auto OncomingClear = [&](double Own, double Time, double Margin) -> bool
	{
		for (const Other& X : Near)
		{
			if (X.bSameWay || !InPath(X, OtherCentre)) continue;
			if (X.Ahead < 0.0) continue;
			if (X.Ahead < Own + std::fabs(X.Speed) * Time + Margin) return false;
		}
		return true;
	};
	auto BeingPassed = [&]() -> bool
	{
		for (const Other& X : Near)
			if (X.bSameWay && X.Ahead < 6.0 && X.Ahead > -40.0 && X.Across > Rd.LaneWidth * 0.5 && X.Speed > V - 1.0) return true;
		return false;
	};

	// --- The plan for this tick --------------------------------------------------------------------------------------
	double TargetAcross = Home, TargetSpeed = Want, LatRate = 1.1;
	double A = R.Accel;
	const Other* Follow = Leader;
	// (what it leaves spare: the oncoming lane clear for this long after it's back in, more for a timid rider)
	const double SpareTime = 1.8 + 1.2 * (1.0 - R.Boldness);
	const double SightMargin = SpareTime * (V + Rd.Limit);

	auto TryPass = [&]() -> bool
	{
		if (!Leader || !bCanUseOtherLane || bQueueOwnGroup || QueueCount > 5) return false;
		if (Leader->Speed > Want - 1.0) return false;   // (not slower than it wants to go)
		if (Leader->Ahead > 45.0 + V * 1.5) return false;   // (close up first)
		if (BeingPassed()) return false;
		const PassPlan P = PassNeeds(R, V, Leader->Ahead, QueueFront - QueueBack, QueueSpeed, Rd.Limit);
		if (Rd.bOneWay)
		{
			if (Rd.NoPassAhead < P.Own) return false;
		}
		else
		{
			if (Rd.SightClear < P.Need - SightMargin * 0.5 || Rd.NoPassAhead < P.Own) return false;
			if (Rd.BendSpeed * 1.08 < P.Speed && Rd.BendAhead < P.Own) return false;   // (a bend in the way)
			if (!OncomingClear(P.Own, P.Time, SightMargin)) return false;
		}
		S.PassUntil = QueueFront;
		return true;
	};

	switch (S.M)
	{
	case Mode::Cruise:
	case Mode::Follow:
	{
		if (TryPass())
		{
			S.M = Mode::Pass;
			S.ModeTime = 0.0;
		}
		else if (Leader && Leader->Speed < 6.5 && Leader->Ahead < 25.0 && !bQueueOwnGroup && !Rd.bOneWay && Rd.NoPassAhead > 12.0)
		{
			bool bNear = false;
			for (const Other& X : Near)
				if (!X.bSameWay && X.Ahead > -5.0 && X.Ahead < 60.0) bNear = true;
			if (CanFilter(Rd, Leader->Width, bNear) && !BeingPassed())
			{
				S.M = Mode::Filter;
				S.ModeTime = 0.0;
			}
		}
		if (S.M == Mode::Cruise || S.M == Mode::Follow) S.M = Leader && Leader->Ahead < 80.0 ? Mode::Follow : Mode::Cruise;
		break;
	}
	default: break;
	}

	if (S.M == Mode::Pass)
	{
		O.bOutOfLane = true;
		O.bIndicateOut = S.ModeTime < 1.2;
		TargetAcross = bCanUseOtherLane ? std::min(OtherCentre - 0.4, Rd.LaneWidth * 0.5 + Rd.OtherLaneWidth * 0.5) : Home;
		LatRate = 1.4;
		const PassPlan P = PassNeeds(R, V, 0.0, 0.0, QueueSpeed, Rd.Limit);
		TargetSpeed = std::max(P.Speed, Want);
		A = R.PassAccel;
		// (whatever is in the lane it passes in, ahead and going its way: another overtaker)
		Follow = nullptr;
		for (const Other& X : Near)
			if (X.bSameWay && X.Ahead > -0.5 && InPath(X, S.Across) && std::fabs(X.Across) > 0.8 && (!Follow || X.Ahead < Follow->Ahead)) Follow = &X;
		// (back in when everything in its lane is behind by a safe gap, and the lane ahead has room)
		double BesideOrAhead = -1e9;
		bool bRoom = true;
		const double BackGap = ReturnBack(V);
		for (const Other& X : Near)
		{
			if (!X.bSameWay || std::fabs(X.Across) > Rd.LaneWidth * 0.5 + 0.3) continue;
			if (X.Ahead < 0.0 && X.Ahead > -BackGap - X.Length - BikeLength) bRoom = false;   // (still beside, or not far enough past)
			// (in front: room to settle behind it without braking hard; and whatever is behind not left closing on it)
			const double Slow = std::max(V - X.Speed, 0.0);
			if (X.Ahead >= 0.0 && X.Ahead < ReturnFront(V) + Slow * Slow / 6.0) { bRoom = false; BesideOrAhead = std::max(BesideOrAhead, X.Ahead); }
			const double Gain = std::max(X.Speed - V, 0.0);
			if (X.Ahead < 0.0 && X.Ahead > -BackGap - X.Length - BikeLength - Gain * 2.0) bRoom = false;
		}
		// (keep going past the next slow one if it's close and the road's still clear for it)
		bool bDone = bRoom;
		if (bRoom)
		{
			const Other* Next = nullptr;
			for (const Other& X : Near)
				if (X.bSameWay && X.Ahead > 0.0 && std::fabs(X.Across) < Rd.LaneWidth * 0.5 + 0.3 && (!Next || X.Ahead < Next->Ahead)) Next = &X;
			if (Next && Next->Speed < Want - 1.0 && Next->Ahead < 30.0 && !(R.Group >= 0 && Next->Group == R.Group))
			{
				const PassPlan P2 = PassNeeds(R, V, Next->Ahead, Next->Length, Next->Speed, Rd.Limit);
				if (OncomingClear(P2.Own, P2.Time, SightMargin) && Rd.NoPassAhead > P2.Own && (Rd.bOneWay || Rd.SightClear > P2.Need - SightMargin * 0.5))
					bDone = false;
			}
		}
		// (oncoming closing: complete if past the middle of what it's passing, else drop back in behind)
		double Meet = 1e9;
		for (const Other& X : Near)
			if (!X.bSameWay && X.Ahead > 0.0 && InPath(X, S.Across)) Meet = std::min(Meet, X.Ahead / std::max(V - X.Speed, 1.0));
		if (bDone || S.ModeTime > 16.0)
		{
			S.M = Mode::Return;
			S.ModeTime = 0.0;
		}
		else if (Meet < 3.0)
		{
			bool bPastMiddle = true;
			for (const Other& X : Near)
				if (X.bSameWay && std::fabs(X.Across) < Rd.LaneWidth * 0.5 + 0.3 && X.Ahead > -X.Length * 0.5 && X.Ahead < 2.0) bPastMiddle = false;
			if (!bPastMiddle || Meet < 1.6)
			{
				S.M = Mode::Yield;
				S.ModeTime = 0.0;
			}
		}
	}
	if (S.M == Mode::Yield)
	{
		// (an overtake abandoned: off the throttle, back in behind whatever it was passing)
		O.bOutOfLane = S.Across > Rd.LaneWidth * 0.5;
		TargetSpeed = std::max(QueueSpeed - 3.0, 0.0);
		A = R.Accel;
		bool bClearBehind = true;
		double Edge = 0.0;
		for (const Other& X : Near)
			if (X.bSameWay && std::fabs(X.Across) < Rd.LaneWidth * 0.5 + 0.3 && X.Ahead < 2.0 && X.Ahead > -X.Length - BikeLength - 2.0)
			{
				bClearBehind = false;
				Edge = std::max(Edge, X.Across + X.Width * 0.5);
			}
		// (still beside it: tuck in to the crown line beside it, out of the oncoming lane, until it's by)
		TargetAcross = bClearBehind ? Home : std::max(Home, Edge + 0.2 + BikeHalfWidth);
		LatRate = 2.5;
		Follow = Leader;
		if (bClearBehind && std::fabs(S.Across - Home) < 0.3)
		{
			S.M = Mode::Follow;
			S.ModeTime = 0.0;
		}
	}
	if (S.M == Mode::Filter)
	{
		// (along the crown line past the queue, at filtering pace; the vehicles beside it are ignored for spacing)
		O.bOutOfLane = true;
		bool bNear = false;
		double MaxW = 1.8;
		const Other* Oncoming = nullptr;
		for (const Other& X : Near)
		{
			if (!X.bSameWay && X.Ahead > -5.0 && X.Ahead < 60.0) { bNear = true; if (!Oncoming || X.Ahead < Oncoming->Ahead) Oncoming = &X; }
			if (X.bSameWay && std::fabs(X.Across) < Rd.LaneWidth * 0.5 + 0.3 && X.Ahead > -8.0 && X.Ahead < 15.0) MaxW = std::max(MaxW, 2.0 * X.Across + X.Width);
		}
		const double Edge = MaxW * 0.5 + 0.35 + BikeHalfWidth;   // (clear of the queue's mirrors: MaxW is twice its right edge)
		TargetAcross = bNear ? std::min(Edge, Rd.LaneWidth * 0.5 + Rd.OtherLaneWidth * 0.5 - 0.95 - BikeHalfWidth) : std::max(Edge, Rd.LaneWidth * 0.5 + 0.2);
		TargetAcross = std::max(TargetAcross, Edge - 0.15);
		LatRate = 0.9;
		TargetSpeed = std::min(Want, std::max(QueueSpeed, 0.0) + 5.5);
		TargetSpeed = std::min(TargetSpeed, 9.0);   // (about 20 mph: never faster than that past a queue)
		A = R.Accel;
		// (what's ahead in its own filtering strip: something oncoming that's over the line, a stopped bike)
		Follow = nullptr;
		for (const Other& X : Near)
			if (X.Ahead > -0.5 && InPath(X, S.Across) && std::fabs(X.Across) > 0.9 && (!Follow || X.Ahead < Follow->Ahead)) Follow = &X;
		if (Oncoming && !CanFilter(Rd, MaxW, true)) TargetSpeed = std::min(TargetSpeed, QueueSpeed);   // (no room: hold beside)
		// (the front of the queue, the queue moving off, or a junction close: slot in at the next gap)
		bool bQueueAhead = false, bGapHere = true;
		for (const Other& X : Near)
		{
			if (!X.bSameWay || std::fabs(X.Across) > Rd.LaneWidth * 0.5 + 0.3) continue;
			if (X.Ahead > 0.0 && X.Ahead < 35.0) bQueueAhead = true;
			// (178: and one closing from behind given the room to slow: a car came on at 11 m/s into one slotting in at 4)
			if (X.Ahead < 4.0 && X.Ahead > -X.Length - BikeLength - 3.0 - 2.5 * std::max(X.Speed - V, 0.0)) bGapHere = false;
		}
		// (up to the line, and wait: but never on into a junction beside the queue, where a bus or lorry swings across
		// the inside of its turn; 178, two bikers in York filtered round a bus's corner and ended up inside it, stood)
		if (Rd.NoPassAhead < 12.0) TargetSpeed = std::min(TargetSpeed, bGapHere ? 2.0 : 0.0);
		if ((!bQueueAhead || QueueSpeed > 10.0) && bGapHere)
		{
			S.M = Mode::Return;
			S.ModeTime = 0.0;
		}
	}
	if (S.M == Mode::Return)
	{
		O.bOutOfLane = S.Across > Rd.LaneWidth * 0.5;
		O.bIndicateIn = S.Across > Home + 0.5;
		TargetAcross = Home;
		LatRate = 1.3;
		Follow = Leader;
		if (std::fabs(S.Across - Home) < 0.15)
		{
			S.M = Leader && Leader->Ahead < 80.0 ? Mode::Follow : Mode::Cruise;
			S.ModeTime = 0.0;
		}
	}

	// (178: never out across into the path of one coming the other way, near or alongside: a group's stagger, a filter
	// up the crown line, a wait at a junction's line all give way to its width; 177 had bikers drawn inside oncoming
	// buses. A pass sorts its own out: it yields back in.)
	if (S.M != Mode::Pass && S.M != Mode::Yield)
	{
		double Cap = 1e9;
		for (const Other& X : Near)
			if (!X.bSameWay && X.Ahead > -(X.Length + BikeLength + 2.0) && X.Ahead < 60.0) Cap = std::min(Cap, X.Across - X.Width * 0.5 - 0.45 - BikeHalfWidth);
		if (Cap < TargetAcross)
		{
			TargetAcross = std::max(Cap, -(Rd.LaneWidth * 0.5 - BikeHalfWidth - 0.2));
			LatRate = std::max(LatRate, 2.0);
			if (S.M == Mode::Filter && S.Across > TargetAcross + 0.3) TargetSpeed = 0.0;   // (no room beside the queue: wait)
		}
	}
	// (178: never across onto one going its way beside it, whichever way it moves over: a queue it's filtering past,
	// another biker filtering alongside. The soak had two filtering side by side at a junction squeezed into one by
	// an oncoming car, and one put down the kerb side of a queue. With no room it stays put and waits.)
	{
		double Floor = -1e9, Ceil = 1e9;
		for (const Other& X : Near)
			if (X.bSameWay && X.Ahead < 1.0 && X.Ahead > -X.Length - BikeLength - 1.0)
			{
				const double Clear = X.Width * 0.5 + 0.3 + BikeHalfWidth;
				if (X.Across < S.Across - 0.1) Floor = std::max(Floor, X.Across + Clear);
				else if (X.Across > S.Across + 0.1) Ceil = std::min(Ceil, X.Across - Clear);
			}
		const double Was = TargetAcross;
		if (TargetAcross < S.Across && TargetAcross < Floor) TargetAcross = std::min(Floor, S.Across);
		if (TargetAcross > S.Across && TargetAcross > Ceil) TargetAcross = std::max(Ceil, S.Across);
		// (held off the line it wanted, for one coming the other way: it waits there)
		if (TargetAcross > Was + 0.3 && (S.M == Mode::Filter || S.M == Mode::Follow || S.M == Mode::Cruise)) TargetSpeed = std::min(TargetSpeed, 0.0);
	}
	// --- Speed: towards the target, keeping a gap behind whatever is in its strip ------------------------------------
	{
		// (a stopped or slow thing in the lane right ahead always counts, whatever the mode: never ride into it)
		const Other* Block = Follow;
		if (S.M != Mode::Pass && S.M != Mode::Filter && Leader && (!Block || Leader->Ahead < Block->Ahead)) Block = Leader;
		if (S.M == Mode::Filter || S.M == Mode::Pass)
			for (const Other& X : Near)
				if (X.Ahead > -0.5 && InPath(X, S.Across) && (!Block || X.Ahead < Block->Ahead)) Block = &X;
		// (178: and whatever going its way is in the line it's riding or about to ride, wherever that is: moved over
		// for one coming the other way on a narrow road, it rode through a van pulled onto the verge for it)
		for (const Other& X : Near)
			if (X.bSameWay && X.Ahead > -0.5 && (InPath(X, S.Across) || InPath(X, TargetAcross)) && (!Block || X.Ahead < Block->Ahead)) Block = &X;
		const bool bLeader = Block != nullptr && Block->Ahead < 200.0;
		const double Gap = bLeader ? Block->Ahead : 1e9;
		const double Dv = bLeader ? V - Block->Speed : 0.0;
		double Acc = Idm(R, A, V, TargetSpeed, bLeader, Gap, Dv);
		if (S.M == Mode::Filter && bLeader && Gap < 3.0) Acc = std::min(Acc, -R.Brake);
		S.Speed = std::max(0.0, V + Acc * Dt);
	}
	S.Across = Toward(S.Across, TargetAcross, LatRate, Dt);
	if (S.M == Mode::Pass && !bCanUseOtherLane) { S.M = Mode::Return; S.ModeTime = 0.0; }

	// --- Nods and waves -----------------------------------------------------------------------------------------------
	for (const Other& X : Near)
	{
		if (X.Kind != OtherKind::Player || X.PlayerId < 0) continue;
		// (centre to centre along the road, + the player ahead)
		const double C = X.bSameWay ? X.Ahead + 0.5 * (X.Length + BikeLength) : X.Ahead;
		State::Met& M = MetOf(S, X.PlayerId, C);
		const double Was = M.Was;
		M.Was = C;
		if (std::fabs(C) > MeetResetM) { M.bGreeted = false; continue; }
		if (M.bGreeted || S.G != Gesture::None) continue;
		bool bGreet = false;
		double WaveShare = 0.0;
		if (!X.bSameWay)
		{
			// (oncoming: about a second before they meet)
			const double Closing = std::max(V - X.Speed, 1.0);
			if (X.Ahead > 8.0 && X.Ahead / Closing < 1.3) { bGreet = true; WaveShare = 0.3; }
		}
		else
		{
			if (Was > 1.5 && C <= 1.5) { bGreet = true; WaveShare = 0.45; }   // (it draws alongside a player it's passing)
			if (Was < -1.5 && C >= -1.5)                                      // (a player draws alongside it)
			{
				bGreet = true;
				WaveShare = 0.5;
				S.EaseOff = std::max(S.EaseOff, 40.0);   // (and it lets them go)
			}
		}
		if (X.bPlayerGesture && std::fabs(C) < 60.0) { bGreet = true; WaveShare = std::max(WaveShare, 0.2); }   // (back at them)
		if (!bGreet) continue;
		M.bGreeted = true;
		// (a wave takes the left hand off the bar: only in its lane, on a straight, not braking hard or too fast)
		const bool bCalm = (S.M == Mode::Cruise || S.M == Mode::Follow) && S.Speed < 29.0 && (Rd.BendAhead > 70.0 || Rd.BendSpeed > S.Speed * 1.3);
		uint64_t Rx = S.Rng;
		const Gesture G = bCalm && Uniform(Rx) < WaveShare ? Gesture::Wave : Gesture::Nod;
		S.Rng = Rx;
		S.G = G;
		S.GTime = 0.0;
		S.GFor = X.PlayerId;
		O.StartGesture = G;
		O.GestureFor = X.PlayerId;
	}
	// (riders long gone are forgotten)
	S.MetPlayers.erase(std::remove_if(S.MetPlayers.begin(), S.MetPlayers.end(), [&](const State::Met& M)
	{
		for (const Other& X : Near)
			if (X.Kind == OtherKind::Player && X.PlayerId == M.PlayerId) return false;
		return true;
	}), S.MetPlayers.end());

	O.Speed = S.Speed;
	O.Across = S.Across;
	return O;
}

// --- In the traffic stream -------------------------------------------------------------------------------------------

namespace
{
OtherKind KindOf(EKind K)
{
	switch (K)
	{
	case EKind::Biker: return OtherKind::Bike;
	case EKind::Tractor: return OtherKind::Tractor;
	case EKind::VanSmall: case EKind::VanPanel: case EKind::VanLuton: return OtherKind::Van;
	case EKind::LorryRigid: case EKind::Artic: case EKind::Coach: case EKind::BusSingle: case EKind::BusDouble: return OtherKind::Heavy;
	default: return OtherKind::Car;
	}
}

struct Entry
{
	Rider R;
	State S;
	uint64_t Seen = 0;
	double NoPass = 1e9;      // m to the next junction mouth or one-way change ahead (refreshed every Recheck s)
	double Recheck = 0.0;
	uint8_t Count = 0;        // gestures begun (Aux's top six bits)
	bool bCleared = false;    // its pace set clear of the player's it's near
};

struct Brains
{
	std::unordered_map<uint32_t, Entry> Of;
	uint64_t Calls = 0;
	std::vector<Other> Near;   // (reused)
};
}

void Install(Stream& Traffic)
{
	std::shared_ptr<Brains> B = std::make_shared<Brains>();
	Traffic.SetBrain(EKind::Biker, [B](const BrainIn& In, BrainOut& Out)
	{
		const Vehicle* Me = In.Me;
		if (!Me || !In.Road) return;
		++B->Calls;
		const double MyLength = SpecOf(EKind::Biker).Length;
		auto Found = B->Of.find(Me->Id);
		if (Found == B->Of.end())
		{
			// (a new biker: its traits from its id; its pace from the stream's (the driver speed slider's spread), a
			// touch quicker, and clear of any player's it was made near)
			Entry E;
			uint64_t Seed = 0x51ED270B27F1A3C5ull ^ (uint64_t(Me->Id) * 0x9E3779B97F4A7C15ull);
			E.R = MakeRider(Seed, 0.0, In.Limit, 0.0);
			E.R.Pace = Me->Pace * 1.03;
			double PlayerV = 0.0;
			for (const Near& N : In.Same)
				if (N.Player && std::fabs(N.Along) < 300.0) PlayerV = std::max(PlayerV, std::fabs(N.V));
			KeepClearOf(E.R, Seed, In.Limit, PlayerV);
			// (as hard as the stream will let a biker accelerate and brake, so its plans hold)
			const KindSpec& Sp = SpecOf(EKind::Biker);
			E.R.Accel = std::min(E.R.Accel, Sp.Accel);
			E.R.PassAccel = std::min(E.R.PassAccel, Sp.Accel);
			E.R.Brake = std::min(E.R.Brake, Sp.Brake * 1.6);
			// (riding in a group: the first leads, the rest follow in a staggered line)
			if (Me->Group != 0)
			{
				E.R.Group = int32_t(Me->Group & 0x7fffffffu);
				E.R.GroupSlot = Me->Group == Me->Id ? 0 : int32_t(1 + (Me->Id & 1u));
			}
			E.S.Across = Me->Shift;
			Found = B->Of.emplace(Me->Id, E).first;
		}
		Entry& E = Found->second;
		E.Seen = B->Calls;
		// (a player met going its way at much its own pace: its pace moved clear of theirs, once while they're near)
		{
			double PlayerV = -1.0;
			for (const TorqueTraffic::Near& N : In.Same)
				if (N.Player && N.Dir > 0 && std::fabs(N.Along) < 200.0) PlayerV = std::max(PlayerV, N.V);
			if (PlayerV > 1.0 && !E.bCleared)
			{
				uint64_t X = E.S.Rng ? E.S.Rng : E.R.Seed;
				KeepClearOf(E.R, X, In.Limit, PlayerV);
				E.S.Rng = X;
				E.bCleared = true;
			}
			else if (PlayerV < 0.0)
				E.bCleared = false;
		}
		E.S.Speed = Me->V;
		E.S.Across = Me->Shift;

		const Rail::Sample At = In.Road->At(Me->S);
		Road Rd;
		Rd.Limit = In.Limit;
		Rd.LaneWidth = 2.0 * In.LaneHalf;
		Rd.bOneWay = At.OneWay != 0;
		Rd.OtherLaneWidth = std::max(0.0, 2.0 * (In.RoadHalf - In.LaneHalf));
		if (In.RoadHalf < 2.3 && !Rd.bOneWay) Rd.OtherLaneWidth = 0.0;   // (a single-track lane: no overtaking)
		// [179] (two-way with a lane each: its edge stays on its own side of the middle unless it is passing)
		if (!Rd.bOneWay && Rd.OtherLaneWidth > 0.0) Rd.HomeMax = std::max(0.0, In.LaneCentre - BikeHalfWidth - 0.3);
		Rd.SightClear = In.SightClear;
		Rd.BendSpeed = In.BendSpeed;
		Rd.BendAhead = 0.0;   // (the stream's BendSpeed is already what can be ridden now)
		Rd.bTown = At.Busy > 0.5;
		// (the next junction mouth or change of one-way along its way, looked for every 0.3 s)
		E.Recheck -= In.Dt;
		if (E.Recheck <= 0.0)
		{
			E.Recheck = 0.3;
			E.NoPass = 1e9;
			for (double D = 0.0; D <= 300.0; D += 10.0)
			{
				const double S = Me->S + Me->Dir * D;
				if (S < In.Road->SMin() || S > In.Road->SMax()) { E.NoPass = D; break; }
				const Rail::Sample A = In.Road->At(S);
				if (A.Junction || A.OneWay != At.OneWay) { E.NoPass = D; break; }
			}
		}
		Rd.NoPassAhead = In.Junction ? 0.0 : E.NoPass;

		std::vector<Other>& Near = B->Near;
		Near.clear();
		auto Add = [&](const TorqueTraffic::Near& N)
		{
			Other O;
			O.Kind = N.Player ? OtherKind::Player : KindOf(N.Kind);
			O.Length = N.Length;
			O.Width = N.Player ? 0.9 : 2.0 * SpecOf(N.Kind).HalfWidth;
			O.Ahead = N.Along - 0.5 * (N.Length + MyLength);
			O.Speed = N.V;
			O.bSameWay = N.Dir > 0;
			// (across from its lane's centre: a rider's is given so; a vehicle's own Shift is off its own lane's centre)
			// (178: where it really is across, from the stream: a bus's lane line isn't a bike's)
			O.Across = N.Across;
			O.PlayerId = N.Player ? N.RiderId : -1;
			O.Group = N.Group != 0 ? int32_t(N.Group & 0x7fffffffu) : -1;
			O.bPlayerGesture = N.Player && N.Gesture;
			Near.push_back(O);
		};
		for (const TorqueTraffic::Near& N : In.Same) Add(N);
		for (const TorqueTraffic::Near& N : In.Oncoming) Add(N);

		const Bikers::Out O = Step(E.R, E.S, Rd, Near, In.Dt);
		Out.TargetV = O.Speed;
		Out.TargetShift = O.Across;
		Out.Overtaking = O.bOutOfLane;
		Out.Ind = O.bIndicateOut ? 1 : (O.bIndicateIn ? -1 : 0);
		if (O.StartGesture != Gesture::None) E.Count = uint8_t((E.Count + 1) & 63);
		Out.Aux = uint8_t(uint8_t(E.S.G) | uint8_t(E.Count << 2));

		// (the bikers long gone are forgotten: every so often, those not driven for a while)
		if (B->Of.size() > 48 && (B->Calls & 255) == 0)
			for (auto It = B->Of.begin(); It != B->Of.end();)
				It = B->Calls - It->second.Seen > 4000 ? B->Of.erase(It) : std::next(It);
	});
}
}
}

namespace TorqueTraffic
{
namespace Bikers
{
Engine EngineFor(const char* Named, const char* Family, double LeanDeg, int Model)
{
	auto Is = [](const char* A, const char* B) {
		if (!A) return false;
		for (; *A && *B; ++A, ++B)
			if ((*A | 32) != (*B | 32)) return false;
		return *A == 0 && *B == 0;
	};
	static const char* Names[] = {"twin360", "triple", "inline4", "vtwin", "single", "parallel", "boxer"};
	for (int K = 0; K < int(Engine::Count); ++K)
		if (Is(Named, Names[K])) return Engine(K);
	if (Is(Family, "Sport")) return Engine::Inline4;
	if (Is(Family, "Naked")) return (Model & 1) ? Engine::Inline4 : Engine::Triple;
	if (Is(Family, "Adventure")) return (Model & 1) ? Engine::Parallel : Engine::Boxer;
	if (Is(Family, "Cruiser") || Is(Family, "Chopper")) return Engine::VTwin;
	if (Is(Family, "Cafe")) return Engine::Twin360;
	if (Is(Family, "Classic")) return Engine::Parallel;
	if (Is(Family, "MX") || Is(Family, "Scrambler")) return Engine::Single;
	// (by how it's ridden: tucked in, a sports four; laid back, a V twin; upright, a twin or a triple)
	if (LeanDeg >= 20.0) return Engine::Inline4;
	if (LeanDeg <= -1.0) return Engine::VTwin;
	if (LeanDeg >= 8.0) return (Model & 1) ? Engine::Inline4 : Engine::Triple;
	return Engine::Parallel;
}

const Revs& RevsOf(Engine E)
{
	static const Revs Table[int(Engine::Count)] = {
		{{10, 16, 22, 28, 34, 55}, 0.55, 0.72, 1.45},   // twin360: a cafe racer's, revs a little
		{{11, 18, 25, 32, 40, 65}, 0.58, 0.72, 1.6},    // triple
		{{13, 21, 29, 37, 46, 80}, 0.6, 0.7, 1.85},     // inline4: rung out high
		{{9, 15, 21, 27, 33, 52}, 0.5, 0.68, 1.22},     // vtwin: short revs, long gears, a lope
		{{8, 13, 18, 23, 28, 40}, 0.55, 0.72, 1.45},    // single
		{{10, 16, 23, 30, 37, 58}, 0.55, 0.72, 1.5},    // parallel twin
		{{10, 17, 24, 31, 38, 62}, 0.55, 0.7, 1.4},     // boxer
	};
	return Table[std::min(std::max(int(E), 0), int(Engine::Count) - 1)];
}
}
}
