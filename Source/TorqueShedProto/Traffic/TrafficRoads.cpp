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

// The ride's road as a rail, for finding where a road meets it (its segments by 25 m squares: quick to look up).
struct RideIndex
{
	Rail R;
	std::unordered_map<long long, std::vector<int>> Cells;
	static long long CellOf(double X, double Z) { return (long long)std::floor(X / 25.0) * 1000003LL + (long long)std::floor(Z / 25.0); }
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
		for (size_t I = 0; I + 1 < R.Pts.size(); ++I)
		{
			const long long A = CellOf(R.Pts[I].X, R.Pts[I].Z), B = CellOf(R.Pts[I + 1].X, R.Pts[I + 1].Z);
			Cells[A].push_back(int(I));
			if (B != A) Cells[B].push_back(int(I));
		}
	}
	// Rail::Project's answer within Reach (at most 25 m) of (X, Z).
	bool Project(double X, double Z, double Reach, double& OutS, double& OutLeft) const
	{
		double Best = Reach * Reach;
		bool Got = false;
		for (int Dx = -1; Dx <= 1; ++Dx)
			for (int Dz = -1; Dz <= 1; ++Dz)
			{
				auto It = Cells.find(CellOf(X + Dx * 25.0, Z + Dz * 25.0));
				if (It == Cells.end()) continue;
				for (const int I : It->second)
				{
					const RailPoint& A = R.Pts[size_t(I)];
					const RailPoint& B = R.Pts[size_t(I) + 1];
					const double Dxs = B.X - A.X, Dzs = B.Z - A.Z;
					const double L2 = std::max(Dxs * Dxs + Dzs * Dzs, 1e-9);
					const double T = std::max(0.0, std::min(1.0, ((X - A.X) * Dxs + (Z - A.Z) * Dzs) / L2));
					const double Px = A.X + Dxs * T, Pz = A.Z + Dzs * T;
					const double D2 = (Px - X) * (Px - X) + (Pz - Z) * (Pz - Z);
					if (D2 < Best)
					{
						Best = D2;
						Got = true;
						OutS = A.S + T * (B.S - A.S);
						OutLeft = ((X - Px) * Dzs - (Z - Pz) * Dxs) / std::sqrt(L2);
					}
				}
			}
		return Got;
	}
};

// [stage 4] Whether traffic may turn at a junction (beenster: only where the junction checker passes it): the junctions
// thread's runtime grade (RidePlan::JunctionPasses: built whole, its stand-in for the checker), and a plain one at that
// (a T, a crossroads, a fork, a bend or a roundabout, not sprawling, paved, not a dual carriageway's gap or a slip).
bool TurnOk(const RidePlan& Plan, const RidePlan::JunctionPlace& J)
{
	using EJ = RidePlan::EJunction;
	const bool Plain = J.Kind == EJ::T || J.Kind == EJ::Cross || J.Kind == EJ::Bend || J.Kind == EJ::Fork || J.Kind == EJ::Ring || J.Kind == EJ::Mini;
	const int Place = int(&J - Plan.JunctionPlaces.data());
	return Plain && J.Span <= RidePlan::JunctionSpanMost && !J.Unpaved && !J.Dual && Plan.JunctionPasses(Place);
}
const RidePlan::JunctionPlace* PlaceAt(const RidePlan& Plan, int Node)
{
	return Node >= 0 && size_t(Node) < Plan.JunctionOfNode.size() && Plan.JunctionOfNode[size_t(Node)] >= 0
		? &Plan.JunctionPlaces[size_t(Plan.JunctionOfNode[size_t(Node)])] : nullptr;
}
constexpr double TurnAt = 0.35;   // (a change of heading more than this at a junction is a turn: about 20 degrees)

// Carries a rail on from Node, heading Heading, having come along road ArrivedWhich: the parts outward, up to Reach m.
void CarryOn(const RidePlan& Plan, const RideIndex& Ride, int Node, P2 Heading, int ArrivedWhich, double Reach, std::unordered_set<int>& Used,
	std::vector<Part>& Out, bool& Refused, P2& RefusedAt)
{
	Refused = false;
	const TorqueWorld::Region& G = Plan.Area.Roads;
	for (int Guard = 0; Guard < 200 && Reach > 0.0; ++Guard)
	{
		const P2 At = G.Nodes[size_t(Node)];
		// Onto the ride's road where it meets it: along it the way nearer straight on.
		double S = 0.0, Left = 0.0;
		if (Ride.R.Valid() && Ride.Project(At.X, At.Z, 10.0, S, Left))
		{
			const size_t I = Ride.R.Below(S);
			const P2 Along = Unit(P2(Ride.R.Pts[I + 1].X - Ride.R.Pts[I].X, Ride.R.Pts[I + 1].Z - Ride.R.Pts[I].Z));
			const bool Back = Along.X * Heading.X + Along.Z * Heading.Z < 0.0;
			// (turning onto it: only at a junction traffic may turn at)
			const RidePlan::JunctionPlace* Jr = PlaceAt(Plan, Node);
			if (Jr && Jr->Roads >= 3 && std::fabs(Along.X * Heading.X + Along.Z * Heading.Z) < std::cos(TurnAt) && !TurnOk(Plan, *Jr))
			{
				Refused = true;
				RefusedAt = At;
				return;
			}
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
		const RidePlan::JunctionPlace* J = PlaceAt(Plan, Node);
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
		// (a turn at a junction traffic may not turn at: the rail ends there)
		if (J && J->Roads >= 3 && BestTurn > TurnAt && !TurnOk(Plan, *J))
		{
			Refused = true;
			RefusedAt = At;
			return;
		}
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

// [stage 4] A rail that ends at a junction it may not turn at stops short of it (its last part ends EndBack m back from
// the junction), so nothing waits at its end out in the road it meets. AtTo: the part's To end is the junction's.
constexpr double EndBack = 14.0;
void TrimPart(const RidePlan& Plan, Part& P, const P2& Junction)
{
	const std::vector<RoadPoint>& Pts = Plan.RoadOf(P.Which);
	const int Step = P.To >= P.From ? 1 : -1;
	while (P.To != P.From && P.To - Step != P.From && size_t(P.To) < Pts.size() && Pts[size_t(P.To)].At.DistanceTo(Junction) < EndBack) P.To -= Step;
}

// [stage 4] The traffic lights' cycle start, as the scenery lays them (WorldRideScenery.cpp, OSM stage 5D): the same
// hash of the junction's middle (RideSceneBits::Chance, salt 61), so a car stops on the red the rider sees.
double SignalChance(double X, double Z, int Salt)
{
	uint32_t H = static_cast<uint32_t>(static_cast<int32_t>(std::floor(X * 8.0))) * 73856093u ^ static_cast<uint32_t>(static_cast<int32_t>(std::floor(Z * 8.0))) * 19349663u
		^ static_cast<uint32_t>(Salt) * 83492791u;
	H ^= H >> 13;
	H *= 0x5bd1e995u;
	H ^= H >> 15;
	return double(H & 0xffffffu) / double(0x1000000);
}

uint32_t JunctionKey(double X, double Z, uint32_t Salt)
{
	uint32_t H = static_cast<uint32_t>(std::lround(X * 2.0)) * 73856093u ^ static_cast<uint32_t>(std::lround(Z * 2.0)) * 19349663u ^ Salt * 83492791u;
	return H == 0 ? 1u : H;
}

// A rail's points by 32 m squares (for Passes).
struct PointGrid
{
	std::unordered_map<long long, std::vector<int>> Cells;
	static long long CellOf(double X, double Z) { return (long long)std::floor(X / 32.0) * 1000003LL + (long long)std::floor(Z / 32.0); }
	explicit PointGrid(const Rail& R)
	{
		for (size_t I = 0; I < R.Pts.size(); ++I) Cells[CellOf(R.Pts[I].X, R.Pts[I].Z)].push_back(int(I));
	}
};

// The runs of the rail within Reach of (X, Z): each one's nearest S.
std::vector<double> Passes(const Rail& R, const PointGrid& Grid, double X, double Z, double Reach)
{
	std::vector<int> Near;
	const int Span = int(std::ceil(Reach / 32.0));
	for (int Dx = -Span; Dx <= Span; ++Dx)
		for (int Dz = -Span; Dz <= Span; ++Dz)
		{
			auto It = Grid.Cells.find(PointGrid::CellOf(X + Dx * 32.0, Z + Dz * 32.0));
			if (It == Grid.Cells.end()) continue;
			for (const int I : It->second)
				if (std::hypot(R.Pts[size_t(I)].X - X, R.Pts[size_t(I)].Z - Z) < Reach) Near.push_back(I);
		}
	std::sort(Near.begin(), Near.end());
	std::vector<double> Out;
	double BestD = 1e18, BestS = 0.0;
	for (size_t K = 0; K < Near.size(); ++K)
	{
		if (K > 0 && Near[K] != Near[K - 1] + 1)
		{
			Out.push_back(BestS);
			BestD = 1e18;
		}
		const RailPoint& P = R.Pts[size_t(Near[K])];
		const double D = std::hypot(P.X - X, P.Z - Z);
		if (D < BestD)
		{
			BestD = D;
			BestS = P.S;
		}
	}
	if (!Near.empty()) Out.push_back(BestS);
	return Out;
}

// Back along the rail from S (going Dir towards the middle (X, Z)) to where it is Dist from it: that S (NaN if the rail
// runs out first).
double BackTo(const Rail& R, double S, int Dir, double X, double Z, double Dist)
{
	for (double Back = 0.0; Back < Dist + 60.0; Back += 0.5)
	{
		const double At = S - Dir * Back;
		if (At < R.SMin() || At > R.SMax()) return NaN;
		const Rail::Sample A = R.At(At);
		if (std::hypot(A.X - X, A.Z - Z) >= Dist) return At;
	}
	return NaN;
}

// Which way the rail turns past S going Dir (over Ahead m): -1 left, +1 right, 0 on about straight.
int TurnOf(const Rail& R, double S, int Dir, double Ahead)
{
	const double S2 = std::max(R.SMin(), std::min(R.SMax(), S + Dir * Ahead));
	const Rail::Sample A = R.At(S), B = R.At(S2);
	const double Ax = A.Fx * Dir, Az = A.Fz * Dir, Bx = B.Fx * Dir, Bz = B.Fz * Dir;
	const double Cross = Ax * Bz - Az * Bx;   // (+ a right turn: x east, z south)
	const double Dot = Ax * Bx + Az * Bz;
	if (Dot > std::cos(0.6)) return 0;
	return Cross > 0.0 ? 1 : -1;
}

void AddStops(const RidePlan& Plan, Rail& Out)
{
	const TorqueWorld::Region& G = Plan.Area.Roads;
	Out.Stops.clear();
	if (!Out.Valid()) return;
	double X0 = 1e18, Z0 = 1e18, X1 = -1e18, Z1 = -1e18;
	for (const RailPoint& P : Out.Pts)
	{
		X0 = std::min(X0, P.X);
		Z0 = std::min(Z0, P.Z);
		X1 = std::max(X1, P.X);
		Z1 = std::max(Z1, P.Z);
	}
	const PointGrid Grid(Out);
	auto InBox = [&](const P2& At, double Pad) { return At.X > X0 - Pad && At.X < X1 + Pad && At.Z > Z0 - Pad && At.Z < Z1 + Pad; };
	auto Way = [&](double S, int Dir) {
		const signed char Ow = Out.At(S).OneWay;
		return Ow == 0 || Ow == Dir;
	};

	// 1. Traffic lights (the map's signal nodes, grouped as the scenery groups them: within 45 m of the group's first).
	std::vector<P2> LitAt;
	static constexpr double SignalReach = 45.0;
	for (size_t Mi = 0; Mi < G.RoadPoints.size(); ++Mi)
	{
		const TorqueWorld::MappedPoint& Mp = G.RoadPoints[Mi];
		if (Mp.Kind != "traffic_signals" && Mp.Kind != "crossing_signals") continue;
		if (!InBox(Mp.At, 80.0)) continue;
		std::vector<P2> Nodes;
		bool First = true;
		for (size_t Oi = 0; Oi < G.RoadPoints.size() && First; ++Oi)
		{
			const TorqueWorld::MappedPoint& O = G.RoadPoints[Oi];
			if (O.Kind != "traffic_signals" && O.Kind != "crossing_signals") continue;
			if (O.At.DistanceTo(Mp.At) > SignalReach) continue;
			if (Oi < Mi) First = false;
			Nodes.push_back(O.At);
		}
		if (!First) continue;
		P2 Centre(0.0, 0.0);
		for (const P2& Q : Nodes) Centre = Centre + Q;
		Centre = Centre * (1.0 / double(Nodes.size()));
		// (the widest road there, as the scenery measures it, for the stop line)
		double Across = 0.0;
		TorqueWorld::Rect Round;
		Round.X0 = Centre.X - 60.0;
		Round.Z0 = Centre.Z - 60.0;
		Round.X1 = Centre.X + 60.0;
		Round.Z1 = Centre.Z + 60.0;
		for (const int Wr : Plan.RoadsNear(Round, false))
		{
			const std::vector<RoadPoint>& Pts = Plan.RoadOf(Wr);
			if (Pts.size() < 2) continue;
			size_t Best = 0;
			double BestD = 1e18;
			for (size_t Pk = 0; Pk < Pts.size(); ++Pk)
			{
				const double Dk = Pts[Pk].At.DistanceTo(Centre);
				if (Dk < BestD)
				{
					BestD = Dk;
					Best = Pk;
				}
			}
			if (BestD > Pts[Best].Half + 8.0 || Pts[Best].Bridge || Pts[Best].Tunnel) continue;
			Across = std::max(Across, Pts[Best].Half);
		}
		if (Across <= 0.0) continue;
		const double Stop = std::clamp(Across + 2.5, 5.0, 25.0);
		const double Start = std::fmod(SignalChance(std::floor(Centre.X / 40.0), std::floor(Centre.Z / 40.0), 61) * SignalCycle, SignalCycle);
		const uint32_t Key = JunctionKey(Centre.X, Centre.Z, 7u);
		bool Any = false;
		for (const double Sc : Passes(Out, Grid, Centre.X, Centre.Z, Across + 6.0))
		{
			for (const int Dir : {1, -1})
			{
				const double S = BackTo(Out, Sc, Dir, Centre.X, Centre.Z, Stop);
				if (std::isnan(S) || !Way(S, Dir)) continue;
				const Rail::Sample A = Out.At(S);
				const double Gx = A.Fx * Dir, Gz = A.Fz * Dir;   // (the way its traffic goes)
				RailStop St;
				St.S = S;
				St.Dir = Dir;
				St.Kind = EStop::Lights;
				St.X = Centre.X;
				St.Z = Centre.Z;
				St.Start = std::fmod(Start + (std::fabs(Gx) > std::fabs(Gz) ? SignalCycle * 0.5 : 0.0), SignalCycle);
				St.Junction = Key;
				St.Turn = TurnOf(Out, S, Dir, Stop * 2.0 + 10.0);
				Out.Stops.push_back(St);
				Any = true;
			}
		}
		if (Any) LitAt.push_back(Centre);
	}
	auto Lit = [&](const P2& At) {
		for (const P2& L : LitAt)
			if (L.DistanceTo(At) < 35.0) return true;
		return false;
	};

	// [stage 7] Level crossings: a line each side, back from the rails' bed (stopped at while it warns of a train).
	for (const RidePlan::LevelCrossing& C : Plan.LevelCrossings)
	{
		if (!InBox(C.Mid, 40.0)) continue;
		const double Back = RidePlan::RailBedHalf + C.Spread * 0.5 + 2.0;
		for (const double Sc : Passes(Out, Grid, C.Mid.X, C.Mid.Z, C.Half + 6.0))
			for (const int Dir : {1, -1})
			{
				const double S = BackTo(Out, Sc, Dir, C.Mid.X, C.Mid.Z, Back);
				if (std::isnan(S) || !Way(S, Dir)) continue;
				RailStop St;
				St.S = S;
				St.Dir = Dir;
				St.Kind = EStop::Crossing;
				St.X = C.Mid.X;
				St.Z = C.Mid.Z;
				St.Junction = C.Key;
				Out.Stops.push_back(St);
			}
	}

	// 2. Roundabouts: give way to the ring where the rail joins it.
	for (size_t Ri = 0; Ri < Plan.RoadRings.size(); ++Ri)
	{
		const RidePlan::RoadRing& Rg = Plan.RoadRings[Ri];
		if (!InBox(Rg.Mid, Rg.Radius + 40.0)) continue;
		const double Band = std::max(Rg.Half, 3.0) + 1.0;
		// (runs of the rail on the ring)
		auto OnRing = [&](const RailPoint& P) { return std::fabs(Rg.OffOf(P2(P.X, P.Z))) < Band; };
		for (size_t I = 1; I < Out.Pts.size(); ++I)
		{
			const bool Was = OnRing(Out.Pts[I - 1]), Is = OnRing(Out.Pts[I]);
			if (Was == Is) continue;
			// Joining it going + (off then on at I), or going - (on at I-1 then off at I).
			const int Dir = Is ? 1 : -1;
			const RailPoint& Join = Is ? Out.Pts[I] : Out.Pts[I - 1];
			const double S = Join.S - Dir * 2.0;
			if (S < Out.SMin() || S > Out.SMax() || !Way(S, Dir)) continue;
			RailStop St;
			St.S = S;
			St.Dir = Dir;
			St.Kind = EStop::Ring;
			// (what it waits for: the ring just before it joins, upstream: traffic coming round)
			St.X = Join.X;
			St.Z = Join.Z;
			St.Clear = Rg.Mini ? 4.0 : 6.0;
			St.Junction = JunctionKey(Join.X, Join.Z, 11u + uint32_t(Ri));
			Out.Stops.push_back(St);
		}
	}

	// 3. The junctions (three roads or more, not a roundabout's, not lit): give way from a lesser road onto the through
	// road, and turning right off it across the oncoming lane.
	for (const RidePlan::JunctionPlace& J : Plan.JunctionPlaces)
	{
		if (J.Roads < 3 || J.Ring >= 0 || J.Kind == RidePlan::EJunction::Ring || J.Kind == RidePlan::EJunction::Mini) continue;
		if (!InBox(J.At, 30.0) || Lit(J.At) || J.Arms.size() < 3) continue;
		const double Reach = std::max(15.0, J.Span * 0.5 + 10.0);
		// (the through road's half width, for the give-way line)
		double MajorHalf = 0.0;
		bool AnyThrough = false;
		for (const RidePlan::JunctionArm& A : J.Arms)
		{
			if (!A.Through || A.Edge < 0) continue;
			AnyThrough = true;
			const std::vector<RoadPoint>& Pts = Plan.RoadOf(A.Edge + 1);
			if (!Pts.empty())
				MajorHalf = std::max(MajorHalf, Pts.front().At.DistanceTo(J.At) < Pts.back().At.DistanceTo(J.At) ? Pts.front().Half : Pts.back().Half);
		}
		const uint32_t Key = JunctionKey(J.At.X, J.At.Z, 3u);
		for (const double Sc : Passes(Out, Grid, J.At.X, J.At.Z, std::max(8.0, J.Span * 0.5 + 4.0)))
		{
			for (const int Dir : {1, -1})
			{
				const double Sin = Sc - Dir * Reach, Sout = Sc + Dir * Reach;
				if (Sin < Out.SMin() || Sin > Out.SMax() || Sout < Out.SMin() || Sout > Out.SMax() || !Way(Sc, Dir)) continue;
				const Rail::Sample Pi = Out.At(Sin), Po = Out.At(Sout);
				const P2 Ain = Unit(P2(Pi.X - J.At.X, Pi.Z - J.At.Z)), Aout = Unit(P2(Po.X - J.At.X, Po.Z - J.At.Z));
				int ArmIn = -1, ArmOut = -1;
				double BestIn = 0.5, BestOut = 0.5;
				for (size_t K = 0; K < J.Arms.size(); ++K)
				{
					const P2& Aw = J.Arms[K].Away;
					const double Ci = Aw.X * Ain.X + Aw.Z * Ain.Z, Co = Aw.X * Aout.X + Aw.Z * Aout.Z;
					if (Ci > BestIn) { BestIn = Ci; ArmIn = int(K); }
					if (Co > BestOut) { BestOut = Co; ArmOut = int(K); }
				}
				if (ArmIn < 0 || ArmOut < 0 || ArmIn == ArmOut) continue;
				const bool InThrough = J.Arms[size_t(ArmIn)].Through, OutThrough = J.Arms[size_t(ArmOut)].Through;
				RailStop St;
				St.Dir = Dir;
				St.X = J.At.X;
				St.Z = J.At.Z;
				St.Clear = std::max(5.0, J.Span * 0.5 + 3.0) + MajorHalf * 0.5;
				St.Junction = Key;
				{
					const P2 Go(-Ain.X, -Ain.Z);
					const double Cr = Go.X * Aout.Z - Go.Z * Aout.X;   // (+ a right turn: x east, z south)
					St.Turn = Go.X * Aout.X + Go.Z * Aout.Z > std::cos(0.6) ? 0 : (Cr > 0.0 ? 1 : -1);
				}
				if (!InThrough || !AnyThrough)
				{
					// From a lesser road (or one where none is greater): its give-way line at the through road's edge.
					const double S = BackTo(Out, Sc, Dir, J.At.X, J.At.Z, std::max(MajorHalf, Out.At(Sc).Half) + 2.0);
					if (std::isnan(S)) continue;
					St.S = S;
					St.Kind = EStop::GiveWay;
				}
				else if (!OutThrough)
				{
					// Off the through road: across the oncoming lane when it turns to the far side (right in Britain).
					const P2 Go(-Ain.X, -Ain.Z);
					const double Cross = Go.X * Aout.Z - Go.Z * Aout.X;   // (+ a right turn: x east, z south)
					const bool Far = Out.KeepLeft ? Cross > 0.3 : Cross < -0.3;
					const bool NearSide = Out.KeepLeft ? Cross < -0.3 : Cross > 0.3;
					if (!Far && !NearSide) continue;
					// [178] (turning across, it waits a little back from the middle, 1.5 m plus the smoothing's reach: the line it
					// drives starts swinging into the turn that far before the corner, and it must wait in its own lane, not with
					// its nose in the oncoming one)
					const double S = BackTo(Out, Sc, Dir, J.At.X, J.At.Z, Far ? 1.5 + 1.5 * SmoothM : Reach * 0.5);
					if (std::isnan(S)) continue;
					St.S = S;
					// (to the near side it only indicates: nothing to cross)
					St.Kind = Far ? EStop::TurnAcross : EStop::Signal;
				}
				else
					continue;
				Out.Stops.push_back(St);
			}
		}
	}
	// 4. [stage 7] Bus stops (the map's): on the kerb side of the way they are for (one on the road's line: both ways),
	// the bus's front stopping just past the flag. None within 25 m of a junction's or a light's line.
	const size_t Lines = Out.Stops.size();
	for (const TorqueWorld::FeaturePoint& Fp : G.Scenery.Points)
	{
		if (Fp.Kind != "bus_stop" || !InBox(Fp.At, 20.0)) continue;
		for (const double Sc : Passes(Out, Grid, Fp.At.X, Fp.At.Z, 18.0))
		{
			double S = 0.0, Left = 0.0;
			if (!Out.Project(Fp.At.X, Fp.At.Z, 18.0, S, Left, Sc, 30.0)) continue;
			const Rail::Sample At = Out.At(S);
			if (At.Junction || std::fabs(Left) > At.Half + 10.0) continue;
			for (const int Dir : {1, -1})
			{
				const bool KerbSide = std::fabs(Left) < 1.0 || ((Left > 0.0) == (Dir > 0)) == Out.KeepLeft;
				const double Line = S + Dir * 4.0;
				if (!KerbSide || Line < Out.SMin() + 30.0 || Line > Out.SMax() - 30.0 || !Way(Line, Dir)) continue;
				bool Clear = true;
				for (size_t K = 0; K < Lines && Clear; ++K)
					Clear = std::fabs(Out.Stops[K].S - Line) > 25.0;
				if (!Clear) continue;
				RailStop St;
				St.S = Line;
				St.Dir = Dir;
				St.Kind = EStop::Bus;
				St.X = Fp.At.X;
				St.Z = Fp.At.Z;
				Out.Stops.push_back(St);
			}
		}
	}
	std::sort(Out.Stops.begin(), Out.Stops.end(), [](const RailStop& A, const RailStop& B) { return A.S < B.S; });
}

bool Build(const RidePlan& Plan, const std::vector<Part>& Parts, Rail& Out)
{
	const TorqueWorld::Region& G = Plan.Area.Roads;
	Out = Rail();
	Out.KeepLeft = Plan.KeepLeft();
	Out.Key = KeyOf(Parts);
	// The junctions (three or more roads) about its points, by x, to mark the points in their mouths.
	double X0 = 1e18, Z0 = 1e18, X1 = -1e18, Z1 = -1e18;
	for (const Part& P : Parts)
	{
		const std::vector<RoadPoint>& Pts = Plan.RoadOf(P.Which);
		const int Lo = std::max(0, std::min(P.From, P.To)), Hi = std::min(int(Pts.size()) - 1, std::max(P.From, P.To));
		for (int I = Lo; I <= Hi; ++I)
		{
			X0 = std::min(X0, Pts[size_t(I)].At.X);
			Z0 = std::min(Z0, Pts[size_t(I)].At.Z);
			X1 = std::max(X1, Pts[size_t(I)].At.X);
			Z1 = std::max(Z1, Pts[size_t(I)].At.Z);
		}
	}
	std::vector<P2> Junctions;
	for (const RidePlan::JunctionPlace& J : Plan.JunctionPlaces)
		if (J.Roads >= 3 && J.At.X > X0 - 20.0 && J.At.X < X1 + 20.0 && J.At.Z > Z0 - 20.0 && J.At.Z < Z1 + 20.0) Junctions.push_back(J.At);
	std::sort(Junctions.begin(), Junctions.end(), [](const P2& A, const P2& B) { return A.X < B.X; });
	auto NearJunction = [&](const P2& At, double Reach) {
		auto It = std::lower_bound(Junctions.begin(), Junctions.end(), At.X - Reach, [](const P2& J, double X) { return J.X < X; });
		for (; It != Junctions.end() && It->X <= At.X + Reach; ++It)
			if (It->DistanceTo(At) < Reach) return true;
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
	AddStops(Plan, Out);
	return Out.Valid();
}
} // namespace RoadsBits
using namespace RoadsBits;

bool PartsFor(const RidePlan& Plan, double X, double Z, std::vector<Part>& Parts)
{
	Parts.clear();
	if (!Plan.Ok || Plan.Road.size() < 2) return false;
	RidePlan::NearOpts Opts;
	RidePlan::NearHit Hit;
	if (!Plan.NearestOf(X, Z, Opts, Hit) || Hit.Dist > Hit.Half + 4.0 || Hit.Index < 0) return false;
	if (Hit.Which == 0)
	{
		Part P;
		P.From = 0;
		P.To = int(Plan.Road.size()) - 1;
		Parts.push_back(P);
		return true;
	}
	const std::vector<RoadPoint>& Pts = Plan.RoadOf(Hit.Which);
	const RidePlan::SideRoad* Sd = Plan.SideOf(Hit.Which);
	if (Pts.size() < 2 || !Sd || Sd->Edge < 0) return false;
	const TorqueWorld::Region& G = Plan.Area.Roads;
	const RideIndex Ride(Plan);
	std::unordered_set<int> Used{Hit.Which};
	const int NodeFront = NodeNear(G, Sd->Edge, Pts.front().At), NodeBack = G.OtherEnd(Sd->Edge, NodeFront);
	std::vector<Part> Ahead, Behind;
	bool EndAhead = false, EndBehind = false;
	P2 AtAhead, AtBehind;
	CarryOn(Plan, Ride, NodeBack, Unit(Pts.back().At - Pts[Pts.size() - 2].At), Hit.Which, ReachM, Used, Ahead, EndAhead, AtAhead);
	CarryOn(Plan, Ride, NodeFront, Unit(Pts.front().At - Pts[1].At), Hit.Which, ReachM, Used, Behind, EndBehind, AtBehind);
	// (short of a junction it may not turn at)
	Part Mine;
	Mine.Which = Hit.Which;
	Mine.From = 0;
	Mine.To = int(Pts.size()) - 1;
	if (EndAhead)
	{
		if (!Ahead.empty()) TrimPart(Plan, Ahead.back(), AtAhead);
		else TrimPart(Plan, Mine, AtAhead);
	}
	if (EndBehind)
	{
		if (!Behind.empty()) TrimPart(Plan, Behind.back(), AtBehind);
		else
		{
			std::swap(Mine.From, Mine.To);
			TrimPart(Plan, Mine, AtBehind);
			std::swap(Mine.From, Mine.To);
		}
	}
	// (behind, outward from the road: turned round to run towards it)
	for (auto It = Behind.rbegin(); It != Behind.rend(); ++It)
	{
		Part P = *It;
		std::swap(P.From, P.To);
		P.Rev = !P.Rev;
		Parts.push_back(P);
	}
	Parts.push_back(Mine);
	Parts.insert(Parts.end(), Ahead.begin(), Ahead.end());
	return true;
}

bool RailFor(const RidePlan& Plan, double X, double Z, Rail& Out)
{
	std::vector<Part> Parts;
	return PartsFor(Plan, X, Z, Parts) && Build(Plan, Parts, Out);
}

void FeedersFor(const RidePlan& Plan, const Rail& On, double S, double Along, int Most, const std::vector<std::string>& Have, std::vector<Rail>& Out)
{
	Out.clear();
	if (!On.Valid() || Most <= 0) return;
	// The junctions along it within Along of S, nearest first.
	struct Cand { double From; const RidePlan::JunctionPlace* J; double Sc; };
	std::vector<Cand> Cands;
	const double Lo = std::max(On.SMin(), S - Along), Hi = std::min(On.SMax(), S + Along);
	const size_t I0 = On.Below(Lo), I1 = std::min(On.Pts.size() - 1, On.Below(Hi) + 1);
	double X0 = 1e18, Z0 = 1e18, X1 = -1e18, Z1 = -1e18;
	for (size_t I = I0; I <= I1; ++I)
	{
		X0 = std::min(X0, On.Pts[I].X);
		Z0 = std::min(Z0, On.Pts[I].Z);
		X1 = std::max(X1, On.Pts[I].X);
		Z1 = std::max(Z1, On.Pts[I].Z);
	}
	for (const RidePlan::JunctionPlace& J : Plan.JunctionPlaces)
	{
		if (J.Roads < 3 || J.At.X < X0 - 40.0 || J.At.X > X1 + 40.0 || J.At.Z < Z0 - 40.0 || J.At.Z > Z1 + 40.0) continue;
		double Best = 1e18, BestS = 0.0;
		for (size_t I = I0; I <= I1; I += 2)
		{
			const double D = std::hypot(On.Pts[I].X - J.At.X, On.Pts[I].Z - J.At.Z);
			if (D < Best)
			{
				Best = D;
				BestS = On.Pts[I].S;
			}
		}
		if (Best < std::max(10.0, J.Span * 0.5 + 6.0)) Cands.push_back({std::fabs(BestS - S), &J, BestS});
	}
	std::sort(Cands.begin(), Cands.end(), [](const Cand& A, const Cand& B) { return A.From < B.From; });
	std::vector<std::string> Keys = Have;
	// [stage 7] A dual carriageway's other half (its traffic the other way, across the central reservation): from a
	// one-way stretch of it near S, looked for on its offside.
	for (double D = 0.0; D <= std::min(Along, 600.0) && int(Out.size()) < Most; D += 150.0)
		for (const int Sd : {1, -1})
		{
			if (D == 0.0 && Sd < 0) continue;
			const double At = S + Sd * D;
			if (At < On.SMin() || At > On.SMax()) continue;
			const Rail::Sample A = On.At(At);
			if (A.OneWay == 0 || int(Out.size()) >= Most) continue;
			const double Hx = A.Fx * A.OneWay, Hz = A.Fz * A.OneWay;
			const double Off = On.KeepLeft ? 1.0 : -1.0;   // (its offside: the right where they keep left)
			for (const double Far : {A.Half + 4.0, A.Half + 9.0, A.Half + 16.0, A.Half + 26.0})
			{
				const double Px = A.X - Hz * Far * Off, Pz = A.Z + Hx * Far * Off;
				std::vector<Part> Parts;
				if (!PartsFor(Plan, Px, Pz, Parts)) continue;
				const std::string Key = KeyOf(Parts);
				if (std::find(Keys.begin(), Keys.end(), Key) != Keys.end()) break;
				Rail Made;
				if (!Build(Plan, Parts, Made)) continue;
				// (one way, the other way: the other half)
				double Ms = 0.0, Ml = 0.0;
				if (!Made.Project(Px, Pz, 6.0, Ms, Ml)) continue;
				const Rail::Sample B = Made.At(Ms);
				if (B.OneWay == 0 || (B.Fx * B.OneWay) * Hx + (B.Fz * B.OneWay) * Hz > -0.5) continue;
				Keys.push_back(Key);
				Made.Feeder = true;
				Made.Pair = true;
				Out.push_back(std::move(Made));
				break;
			}
		}
	for (const Cand& C : Cands)
	{
		for (const RidePlan::JunctionArm& A : C.J->Arms)
		{
			if (int(Out.size()) >= Most) return;
			if (A.Edge < 0) continue;
			// (an arm the rail itself runs along is no side road)
			const P2 Probe = C.J->At + A.Away * 25.0;
			double Ps = 0.0, Pl = 0.0;
			if (On.Project(Probe.X, Probe.Z, 6.0, Ps, Pl, C.Sc, 60.0)) continue;
			const std::vector<RoadPoint>& Pts = Plan.RoadOf(A.Edge + 1);
			if (Pts.size() < 4) continue;
			const bool Front = Pts.front().At.DistanceTo(C.J->At) <= Pts.back().At.DistanceTo(C.J->At);
			// 40 m up it (or its middle, a short one)
			const double Len = std::fabs(Pts.back().Along - Pts.front().Along);
			const double Want = std::min(40.0, Len * 0.5);
			size_t K = Front ? 0 : Pts.size() - 1;
			while (Front ? K + 1 < Pts.size() : K > 0)
			{
				if (std::fabs(Pts[K].Along - (Front ? Pts.front().Along : Pts.back().Along)) >= Want) break;
				K = Front ? K + 1 : K - 1;
			}
			std::vector<Part> Parts;
			if (!PartsFor(Plan, Pts[K].At.X, Pts[K].At.Z, Parts)) continue;
			const std::string Key = KeyOf(Parts);
			if (std::find(Keys.begin(), Keys.end(), Key) != Keys.end()) continue;
			Keys.push_back(Key);
			Rail Made;
			if (!Build(Plan, Parts, Made)) continue;
			Made.Feeder = true;
			Out.push_back(std::move(Made));
		}
	}
}

bool RailFromKey(const RidePlan& Plan, const std::string& Key, Rail& Out)
{
	std::vector<Part> Parts;
	return PartsOf(Key, Parts) && Build(Plan, Parts, Out);
}
} // namespace TorqueTraffic
