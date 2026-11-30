// [AI traffic] Rails from a ride's roads (TrafficRoads.h).
#include "TrafficRoads.h"

#include "World/WorldRide.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <sstream>
#include <unordered_map>
#include <unordered_set>

namespace TorqueTraffic
{
using TorqueWorld::P2;
using TorqueWorld::RidePlan;
using TorqueWorld::RoadPoint;

// (named, not anonymous: Unreal's unity builds put several .cpp files in one)
namespace RoadsBits
{
constexpr double MphToMs = 0.44704;

// One stretch of a rail: road Which, its points From..To (inclusive, indices into RoadOf), run backwards when Rev.
struct Part
{
	int Which = 0;
	bool Rev = false;
	int From = 0, To = 0;
};

std::string KeyOf(const std::vector<Part>& Parts)
{
	std::string K;
	for (const Part& P : Parts)
	{
		if (!K.empty()) K += ';';
		K += std::to_string(P.Which) + ',' + (P.Rev ? "1" : "0") + ',' + std::to_string(P.From) + ',' + std::to_string(P.To);
	}
	return K;
}

bool PartsOf(const std::string& Key, std::vector<Part>& Out)
{
	Out.clear();
	std::stringstream Ss(Key);
	std::string Item;
	while (std::getline(Ss, Item, ';'))
	{
		Part P;
		int Rev = 0;
		if (std::sscanf(Item.c_str(), "%d,%d,%d,%d", &P.Which, &Rev, &P.From, &P.To) != 4) return false;
		P.Rev = Rev != 0;
		Out.push_back(P);
	}
	return !Out.empty();
}

int NodeNear(const TorqueWorld::Region& G, int Edge, const P2& At)
{
	const TorqueWorld::RoadEdge& E = G.Edges[size_t(Edge)];
	return G.Nodes[size_t(E.A)].DistanceTo(At) <= G.Nodes[size_t(E.B)].DistanceTo(At) ? E.A : E.B;
}

P2 Unit(const P2& V)
{
	const double L = V.Length();
	return L > 1e-9 ? V * (1.0 / L) : P2(1.0, 0.0);
}

// The heading out of a road's points from its end at At (the first few metres).
P2 HeadingFrom(const std::vector<RoadPoint>& Pts, bool FromFront)
{
	const size_t N = Pts.size();
	const size_t K = std::min<size_t>(5, N - 1);
	return FromFront ? Unit(Pts[K].At - Pts[0].At) : Unit(Pts[N - 1 - K].At - Pts[N - 1].At);
}

// The ride's road as a rail, for finding where a road meets it.
struct RideIndex
{
	Rail R;
	explicit RideIndex(const RidePlan& Plan)
	{
		for (const RoadPoint& P : Plan.Road)
		{
			RailPoint Q;
			Q.X = P.At.X;
			Q.Z = P.At.Z;
			R.Pts.push_back(Q);
		}
		R.Measure(0.0);
	}
};

// Carries a rail on from Node, heading Heading, having come along road ArrivedWhich: the parts outward, up to Reach m.
void CarryOn(const RidePlan& Plan, const RideIndex& Ride, int Node, P2 Heading, int ArrivedWhich, double Reach, std::unordered_set<int>& Used,
	std::vector<Part>& Out)
{
	const TorqueWorld::Region& G = Plan.Area.Roads;
	for (int Guard = 0; Guard < 200 && Reach > 0.0; ++Guard)
	{
		const P2 At = G.Nodes[size_t(Node)];
		// Onto the ride's road where it meets it: along it the way nearer straight on.
		double S = 0.0, Left = 0.0;
		if (Ride.R.Valid() && Ride.R.Project(At.X, At.Z, 10.0, S, Left))
		{
			const size_t I = Ride.R.Below(S);
			const P2 Along = Unit(P2(Ride.R.Pts[I + 1].X - Ride.R.Pts[I].X, Ride.R.Pts[I + 1].Z - Ride.R.Pts[I].Z));
			const bool Back = Along.X * Heading.X + Along.Z * Heading.Z < 0.0;
			Part P;
			P.Which = 0;
			P.Rev = Back;
			const double Want = Back ? S - Reach : S + Reach;
			const size_t J = Ride.R.Below(std::max(Ride.R.SMin(), std::min(Ride.R.SMax(), Want)));
			P.From = int(Back ? I + 1 : I);
			P.To = int(Back ? J : J + 1);
			if (P.From != P.To) Out.push_back(P);
			return;
		}
		// Which way on: the through road at a junction we came along the through road of, else the straightest.
		const std::vector<int>& Adj = G.Adjacent[size_t(Node)];
		const RidePlan::JunctionPlace* J = size_t(Node) < Plan.JunctionOfNode.size() && Plan.JunctionOfNode[size_t(Node)] >= 0
			? &Plan.JunctionPlaces[size_t(Plan.JunctionOfNode[size_t(Node)])] : nullptr;
		auto ThroughArm = [J](int Edge) {
			if (!J) return false;
			for (const RidePlan::JunctionArm& A : J->Arms)
				if (A.Edge == Edge) return A.Through;
			return false;
		};
		const bool CameThrough = ArrivedWhich > 0 && ThroughArm(ArrivedWhich - 1);
		const bool CameOneWay = ArrivedWhich > 0 && G.Edges[size_t(ArrivedWhich - 1)].Oneway != 0;
		int Best = -1;
		double BestTurn = 1e9;
		bool BestThrough = false;
		for (int Edge : Adj)
		{
			if (Edge + 1 == ArrivedWhich || Used.count(Edge + 1)) continue;
			const TorqueWorld::RoadEdge& E = G.Edges[size_t(Edge)];
			// (no one-way road unless we came along one, and it runs on our way)
			if (E.Oneway != 0 && (!CameOneWay || !G.Passable(Edge, Node))) continue;
			const std::vector<RoadPoint>& Pts = Plan.RoadOf(Edge + 1);
			if (Pts.size() < 2) continue;
			const bool Front = Pts.front().At.DistanceTo(At) <= Pts.back().At.DistanceTo(At);
			const P2 H = HeadingFrom(Pts, Front);
			const double Turn = std::acos(std::max(-1.0, std::min(1.0, H.X * Heading.X + H.Z * Heading.Z)));
			const bool Through = CameThrough && ThroughArm(Edge);
			if ((Through && !BestThrough) || (Through == BestThrough && Turn < BestTurn))
			{
				Best = Edge;
				BestTurn = Turn;
				BestThrough = Through;
			}
		}
		if (Best < 0 || (!BestThrough && BestTurn > TurnMost)) return;
		const std::vector<RoadPoint>& Pts = Plan.RoadOf(Best + 1);
		const bool Front = Pts.front().At.DistanceTo(At) <= Pts.back().At.DistanceTo(At);
		Part P;
		P.Which = Best + 1;
		P.Rev = !Front;
		P.From = Front ? 0 : int(Pts.size()) - 1;
		P.To = Front ? int(Pts.size()) - 1 : 0;
		Out.push_back(P);
		Used.insert(Best + 1);
		Reach -= std::fabs(Pts.back().Along - Pts.front().Along);
		Node = G.OtherEnd(Best, Node);
		Heading = Unit(Front ? Pts.back().At - Pts[Pts.size() - 2].At : Pts.front().At - Pts[1].At);
		ArrivedWhich = Best + 1;
	}
}

bool Build(const RidePlan& Plan, const std::vector<Part>& Parts, Rail& Out)
{
	const TorqueWorld::Region& G = Plan.Area.Roads;
	Out = Rail();
	Out.KeepLeft = Plan.KeepLeft();
	Out.Key = KeyOf(Parts);
	// The junctions (three or more roads) by 50 m squares, to mark the points in their mouths.
	std::unordered_map<long long, std::vector<P2>> Junctions;
	auto Cell = [](double V) { return (long long)std::floor(V / 50.0); };
	auto CellKey = [](long long X, long long Z) { return X * 1000003LL + Z; };
	for (const RidePlan::JunctionPlace& J : Plan.JunctionPlaces)
		if (J.Roads >= 3) Junctions[CellKey(Cell(J.At.X), Cell(J.At.Z))].push_back(J.At);
	auto NearJunction = [&](const P2& At, double Reach) {
		for (long long Dx = -1; Dx <= 1; ++Dx)
			for (long long Dz = -1; Dz <= 1; ++Dz)
			{
				auto It = Junctions.find(CellKey(Cell(At.X) + Dx, Cell(At.Z) + Dz));
				if (It == Junctions.end()) continue;
				for (const P2& J : It->second)
					if (J.DistanceTo(At) < Reach) return true;
			}
		return false;
	};
	for (const Part& P : Parts)
	{
		const std::vector<RoadPoint>& Pts = Plan.RoadOf(P.Which);
		if (Pts.size() < 2 || P.From < 0 || P.To < 0 || size_t(P.From) >= Pts.size() || size_t(P.To) >= Pts.size()) return false;
		// The one-way sense of the edge's points (+1 the way they run), and its limit.
		signed char EdgeOneWay = 0;
		if (P.Which > 0)
		{
			const RidePlan::SideRoad* Sd = Plan.SideOf(P.Which);
			if (Sd && Sd->Edge >= 0)
			{
				const TorqueWorld::RoadEdge& E = G.Edges[size_t(Sd->Edge)];
				if (E.Oneway != 0)
				{
					const bool RunsAB = NodeNear(G, Sd->Edge, Pts.front().At) == E.A;
					EdgeOneWay = (signed char)((E.Oneway == 1) == RunsAB ? 1 : -1);
				}
			}
		}
		const int Step = P.To >= P.From ? 1 : -1;
		const signed char Sense = (signed char)(P.Rev ? -1 : 1);
		for (int I = P.From;; I += Step)
		{
			const RoadPoint& Rp = Pts[size_t(I)];
			if (!Out.Pts.empty() && std::hypot(Out.Pts.back().X - Rp.At.X, Out.Pts.back().Z - Rp.At.Z) < 0.5)
			{
				if (I == P.To) break;
				continue;
			}
			RailPoint Q;
			Q.X = Rp.At.X;
			Q.Z = Rp.At.Z;
			Q.Y = Rp.Height;
			Q.Half = std::max(1.2, Rp.Half);
			const int Mph = Plan.PaintMph(P.Which, Rp.Along, false);
			Q.Limit = std::max(10, Mph) * MphToMs;
			const bool Built = P.Which == 0 && size_t(I) < Plan.BuiltUp.size() && Plan.BuiltUp[size_t(I)] != 0;
			Q.Busy = Built || Mph <= 30 ? 1.0 : Mph <= 40 ? 0.4 : 0.0;
			if (P.Which == 0) Q.OneWay = Rp.OneWay ? Sense : 0;   // (the ride's road is ridden the way it runs)
			else Q.OneWay = (signed char)(EdgeOneWay * Sense);
			Q.Junction = NearJunction(Rp.At, 15.0);
			Out.Pts.push_back(Q);
			if (I == P.To) break;
		}
	}
	Out.Measure(0.0);
	return Out.Valid();
}
} // namespace RoadsBits
using namespace RoadsBits;

bool RailFor(const RidePlan& Plan, double X, double Z, Rail& Out)
{
	if (!Plan.Ok || Plan.Road.size() < 2) return false;
	RidePlan::NearOpts Opts;
	RidePlan::NearHit Hit;
	if (!Plan.NearestOf(X, Z, Opts, Hit) || Hit.Dist > Hit.Half + 4.0 || Hit.Index < 0) return false;
	std::vector<Part> Parts;
	if (Hit.Which == 0)
	{
		Part P;
		P.From = 0;
		P.To = int(Plan.Road.size()) - 1;
		Parts.push_back(P);
		return Build(Plan, Parts, Out);
	}
	const std::vector<RoadPoint>& Pts = Plan.RoadOf(Hit.Which);
	const RidePlan::SideRoad* Sd = Plan.SideOf(Hit.Which);
	if (Pts.size() < 2 || !Sd || Sd->Edge < 0) return false;
	const TorqueWorld::Region& G = Plan.Area.Roads;
	const RideIndex Ride(Plan);
	std::unordered_set<int> Used{Hit.Which};
	const int NodeFront = NodeNear(G, Sd->Edge, Pts.front().At), NodeBack = G.OtherEnd(Sd->Edge, NodeFront);
	std::vector<Part> Ahead, Behind;
	CarryOn(Plan, Ride, NodeBack, Unit(Pts.back().At - Pts[Pts.size() - 2].At), Hit.Which, ReachM, Used, Ahead);
	CarryOn(Plan, Ride, NodeFront, Unit(Pts.front().At - Pts[1].At), Hit.Which, ReachM, Used, Behind);
	// (behind, outward from the road: turned round to run towards it)
	for (auto It = Behind.rbegin(); It != Behind.rend(); ++It)
	{
		Part P = *It;
		std::swap(P.From, P.To);
		P.Rev = !P.Rev;
		Parts.push_back(P);
	}
	Part Mine;
	Mine.Which = Hit.Which;
	Mine.From = 0;
	Mine.To = int(Pts.size()) - 1;
	Parts.push_back(Mine);
	Parts.insert(Parts.end(), Ahead.begin(), Ahead.end());
	return Build(Plan, Parts, Out);
}

bool RailFromKey(const RidePlan& Plan, const std::string& Key, Rail& Out)
{
	std::vector<Part> Parts;
	return PartsOf(Key, Parts) && Build(Plan, Parts, Out);
}
} // namespace TorqueTraffic
