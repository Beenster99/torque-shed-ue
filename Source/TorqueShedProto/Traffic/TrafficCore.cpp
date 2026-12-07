// [AI traffic] The traffic's driving, spawning and co-op snapshots (TrafficCore.h). A port of the Godot game's
// scripts/traffic_stream.gd onto rails made from the UE port's roads.
#include "TrafficCore.h"

#include <algorithm>
#include <cstring>

namespace TorqueTraffic
{
// (named, not anonymous: Unreal's unity builds put several .cpp files in one)
namespace CoreBits
{
constexpr double Gravity = 9.81;
double Lerp(double A, double B, double T) { return A + (B - A) * T; }
double Clamp(double V, double Lo, double Hi) { return std::max(Lo, std::min(Hi, V)); }
double MoveToward(double From, double To, double By)
{
	return From < To ? std::min(To, From + By) : std::max(To, From - By);
}
// The speed from which it stops in Dist m (gently).
double StopFor(double Dist, double Brake) { return std::sqrt(2.0 * Brake * 0.6 * std::max(Dist - 0.5, 0.0)); }
// [stage 8] Whether S going Dir is within Before m short of (or 10 m past) a stop line that holds traffic (a light, a
// give way, a crossing): no vehicle starts there, at speed, too close to stop.
bool ShortOfStop(const Rail& R, double S, int Dir, double Before)
{
	for (const RailStop& St : R.Stops)
	{
		if (St.Dir != Dir || St.Kind == EStop::Signal || St.Kind == EStop::Bus) continue;
		const double D = (St.S - S) * Dir;
		if (D > -10.0 && D < Before) return true;
	}
	return false;
}
// [stage 7] A number 0 to 1 from a vehicle's id and a stop's place along its rail (whether a bus calls there, how long).
double StopChance(uint32_t Id, double S)
{
	uint32_t H = Id * 2654435761u ^ uint32_t(int64_t(std::floor(S))) * 2246822519u;
	H ^= H >> 15;
	H *= 0x2c1b3c6du;
	H ^= H >> 12;
	return double(H & 0xffffffu) / double(0x1000000);
}

// traffic_vehicle.gd TRAITS + vehicle_model.gd SPECS (len, half width), and stage 5's kinds as starting guesses.
const KindSpec Specs[size_t(EKind::Count)] = {
	//  pace  grip brake accel power  len  halfw  h    town open heavy
	{1.00, 3.2, 3.2, 2.2, 55.0, 4.06, 0.87, 1.46, 26, 18, false},   // Hatchback
	{1.03, 3.2, 3.2, 2.2, 70.0, 4.70, 0.92, 1.45, 18, 20, false},   // Saloon
	{1.00, 3.1, 3.1, 2.0, 60.0, 4.80, 0.92, 1.50, 13, 15, false},   // Estate
	{1.00, 2.9, 3.1, 2.0, 60.0, 4.60, 0.95, 1.70, 15, 15, false},   // Suv
	{0.97, 2.8, 3.0, 1.9, 40.0, 4.72, 0.92, 1.90, 6, 5, false},     // VanSmall (stage 5's sizes: traffic.json)
	{0.95, 2.7, 2.8, 1.7, 30.0, 5.75, 1.00, 2.51, 8, 9, false},     // VanPanel
	{0.90, 2.4, 2.6, 1.4, 22.0, 6.82, 1.08, 3.31, 3, 4, true},      // VanLuton
	{0.78, 2.0, 2.2, 0.9, 8.0, 10.31, 1.275, 4.01, 3, 6, true},     // LorryRigid
	{0.78, 1.8, 2.0, 0.8, 7.0, 17.21, 1.275, 4.30, 1, 5, true},     // Artic (unit and trailer)
	{0.80, 2.0, 2.2, 1.0, 11.0, 12.79, 1.275, 3.55, 2, 4, true},    // Coach
	{0.75, 2.0, 2.2, 1.0, 11.0, 11.39, 1.275, 3.31, 6, 2, true},    // BusSingle
	{0.72, 1.8, 2.2, 0.9, 10.0, 11.19, 1.275, 4.30, 3, 0, true},    // BusDouble
	{0.55, 1.6, 2.4, 0.9, 9.0, 12.50, 1.225, 3.62, 0, 3, true},     // Tractor (with its trailer, when it has one)
	{1.45, 7.0, 7.5, 5.5, 250.0, 4.50, 0.98, 1.20, 0, 0, false},    // Supercar
	{1.08, 5.5, 6.0, 4.0, 150.0, 2.20, 0.45, 1.50, 0, 0, false},    // Biker
};
const char* Names[size_t(EKind::Count)] = {"hatchback", "saloon", "estate", "suv", "van_small", "van_panel", "van_luton", "lorry_rigid",
	"artic", "coach", "bus_single", "bus_double", "tractor", "supercar", "biker"};
} // namespace CoreBits
using namespace CoreBits;

const char* KindName(EKind K) { return size_t(K) < size_t(EKind::Count) ? Names[size_t(K)] : "?"; }
bool KindFromName(const std::string& Name, EKind& Out)
{
	for (size_t I = 0; I < size_t(EKind::Count); ++I)
		if (Name == Names[I])
		{
			Out = EKind(I);
			return true;
		}
	return false;
}
const KindSpec& SpecOf(EKind K) { return Specs[std::min(size_t(K), size_t(EKind::Count) - 1)]; }

// ================================================================================================= rails

void Rail::Measure(double FirstS)
{
	double S = FirstS;
	for (size_t I = 0; I < Pts.size(); ++I)
	{
		if (I > 0)
		{
			const double Dx = Pts[I].X - Pts[I - 1].X, Dz = Pts[I].Z - Pts[I - 1].Z;
			S += std::sqrt(Dx * Dx + Dz * Dz);
		}
		Pts[I].S = S;
	}
}

size_t Rail::Below(double S) const
{
	// The last point at or before S (0 before the first).
	auto It = std::upper_bound(Pts.begin(), Pts.end(), S, [](double V, const RailPoint& P) { return V < P.S; });
	if (It == Pts.begin()) return 0;
	return std::min(size_t(It - Pts.begin()) - 1, Pts.size() - 2);
}

void Rail::Averaged(double S, double W, double& X, double& Z) const
{
	// (the laid line's average place over S - W to S + W: each piece between by its length)
	auto Flat = [this](double Sat, size_t K, double& Px, double& Pz) {
		const RailPoint& P = Pts[K];
		const RailPoint& Q = Pts[K + 1];
		const double U = Clamp((Sat - P.S) / std::max(Q.S - P.S, 1e-6), -2.0, 3.0);
		Px = Lerp(P.X, Q.X, U);
		Pz = Lerp(P.Z, Q.Z, U);
	};
	const double S0 = S - W, S1 = S + W;
	size_t K = Below(S0);
	double Sx = 0.0, Sz = 0.0, From = S0, X0 = 0.0, Z0 = 0.0;
	Flat(S0, K, X0, Z0);
	while (From < S1 - 1e-9)
	{
		const double To = K + 2 < Pts.size() ? std::min(S1, Pts[K + 1].S) : S1;
		double Tx = 0.0, Tz = 0.0;
		Flat(To, K, Tx, Tz);
		Sx += (X0 + Tx) * 0.5 * (To - From);
		Sz += (Z0 + Tz) * 0.5 * (To - From);
		From = std::max(From, To);
		X0 = Tx;
		Z0 = Tz;
		if (K + 2 < Pts.size()) ++K;
		else break;
	}
	X = Sx / std::max(2.0 * W, 1e-9);
	Z = Sz / std::max(2.0 * W, 1e-9);
}

Rail::Sample Rail::At(double S, bool Laid) const
{
	Sample Out;
	if (Pts.size() < 2) return Out;
	const size_t I = Below(S);
	const RailPoint& A = Pts[I];
	const RailPoint& B = Pts[I + 1];
	const double Len = std::max(B.S - A.S, 1e-6);
	const double T = Clamp((S - A.S) / Len, -2.0, 3.0);   // (a little past either end: straight on)
	Out.X = Lerp(A.X, B.X, T);
	Out.Y = Lerp(A.Y, B.Y, T);
	Out.Z = Lerp(A.Z, B.Z, T);
	Out.Fx = (B.X - A.X) / Len;
	Out.Fz = (B.Z - A.Z) / Len;
	const double F = std::sqrt(Out.Fx * Out.Fx + Out.Fz * Out.Fz);
	if (F > 1e-6)
	{
		Out.Fx /= F;
		Out.Fz /= F;
	}
	// [178] (beenster: "the AI have a tendency to 'jolt' around a corner, turning a small amount instantly") The line
	// as driven is the laid one smoothed: its place the laid line averaged over SmoothM either side (a corner's apex cut by
	// a little, as a driver does), its heading the way from that smoothed line SmoothM behind to SmoothM ahead. So it turns
	// into a corner and out of it gradually over about 4 SmoothM (its turn rate builds and eases off, as a driver's wheel
	// is wound on and off), however close the points are. The points stay as laid.
	if (Pts.size() >= 3 && !Laid)
	{
		const double W = std::min({SmoothM, (S - Pts.front().S) * 0.5, (Pts.back().S - S) * 0.5});
		if (W > 0.25)
		{
			double Bx = 0.0, Bz = 0.0, Fx1 = 0.0, Fz1 = 0.0;
			Averaged(S - W, W, Bx, Bz);
			Averaged(S + W, W, Fx1, Fz1);
			const double Hx = Fx1 - Bx, Hz = Fz1 - Bz, Hl = std::hypot(Hx, Hz);
			if (Hl > 1e-6)
			{
				Out.Fx = Hx / Hl;
				Out.Fz = Hz / Hl;
			}
			// (its place the same smoothing as its heading, so it goes the way it faces: the averaged line averaged again,
			// by Simpson's rule over the three)
			double Mx = 0.0, Mz = 0.0;
			Averaged(S, W, Mx, Mz);
			Out.X = (Bx + 4.0 * Mx + Fx1) / 6.0;
			Out.Z = (Bz + 4.0 * Mz + Fz1) / 6.0;
		}
	}
	Out.Grade = (B.Y - A.Y) / Len;
	const RailPoint& N = T < 0.5 ? A : B;
	Out.Half = Lerp(A.Half, B.Half, Clamp(T, 0.0, 1.0));
	Out.Limit = std::min(A.Limit, B.Limit);
	Out.Busy = std::max(A.Busy, B.Busy);
	Out.OneWay = N.OneWay;
	Out.Junction = A.Junction || B.Junction;
	return Out;
}

double Rail::Curvature(double S) const
{
	const Sample A = At(S - 4.0), B = At(S + 4.0);
	return (A.Fx * B.Fz - A.Fz * B.Fx) / 8.0;
}

bool Rail::Project(double X, double Z, double Reach, double& OutS, double& OutLeft, double Hint, double Window) const
{
	double Best = Reach * Reach;
	bool Got = false;
	size_t From = 0, To = Pts.size();
	if (!std::isnan(Hint) && Pts.size() >= 2)
	{
		From = Below(Hint - Window);
		To = std::min(Pts.size(), Below(Hint + Window) + 2);
	}
	for (size_t I = From; I + 1 < To; ++I)
	{
		const RailPoint& A = Pts[I];
		const RailPoint& B = Pts[I + 1];
		// (a quick reject: both ends well away)
		const double Ax = X - A.X, Az = Z - A.Z;
		const double Seg = B.S - A.S;
		if (Ax * Ax + Az * Az > (Reach + Seg) * (Reach + Seg)) continue;
		const double Dx = B.X - A.X, Dz = B.Z - A.Z;
		const double L2 = std::max(Dx * Dx + Dz * Dz, 1e-9);
		const double T = Clamp((Ax * Dx + Az * Dz) / L2, 0.0, 1.0);
		const double Px = A.X + Dx * T - X, Pz = A.Z + Dz * T - Z;
		const double D2 = Px * Px + Pz * Pz;
		if (D2 < Best)
		{
			Best = D2;
			Got = true;
			OutS = A.S + T * Seg;
			// left of the heading (Fx, Fz) is (Fz, -Fx) (x east, z south, seen from above)
			const double L = std::sqrt(L2);
			OutLeft = ((X - (A.X + Dx * T)) * Dz - (Z - (A.Z + Dz * T)) * Dx) / L;
		}
	}
	return Got;
}

// ================================================================================================= the stream

Stream::Stream() : Rng(1) {}

double Stream::Rand(double A, double B) { return std::uniform_real_distribution<double>(A, B)(Rng); }
double Stream::Gauss(double Mean, double Sd) { return std::normal_distribution<double>(Mean, Sd)(Rng); }

uint32_t Stream::NewId()
{
	// (below 2^24, so a float carries it exactly in co-op)
	for (;;)
	{
		const uint32_t Id = 1 + uint32_t(Rng() % 16000000u);
		if (!Find(Id)) return Id;
	}
}

Rail& Stream::AddRail(Rail R)
{
	if (R.Id <= 0) R.Id = NextRail++;
	else NextRail = std::max(NextRail, R.Id + 1);
	RemoveRail(R.Id);
	RailList.push_back(std::make_unique<Rail>(std::move(R)));
	return *RailList.back();
}

const Rail* Stream::RailOf(int Id) const
{
	for (const std::unique_ptr<Rail>& R : RailList)
		if (R->Id == Id) return R.get();
	return nullptr;
}
Rail* Stream::RailOf(int Id)
{
	for (std::unique_ptr<Rail>& R : RailList)
		if (R->Id == Id) return R.get();
	return nullptr;
}

void Stream::RemoveRail(int Id)
{
	RailList.erase(std::remove_if(RailList.begin(), RailList.end(), [Id](const std::unique_ptr<Rail>& R) { return R->Id == Id; }), RailList.end());
	List.erase(std::remove_if(List.begin(), List.end(), [Id](const Vehicle& V) { return V.Rail == Id; }), List.end());
}

void Stream::SetRiderRail(int RiderId, int RailId)
{
	for (std::pair<int, int>& P : RiderRails)
		if (P.first == RiderId)
		{
			P.second = RailId;
			return;
		}
	RiderRails.push_back({RiderId, RailId});
}

void Stream::Clear() { List.clear(); }

double Stream::LaneOffset(const Rail& R, double S, int Dir, EKind Kind) const
{
	const double HalfW = SpecOf(Kind).HalfWidth;
	const double Keep = R.KeepLeft ? -1.0 : 1.0;   // its side of the road, to the right of the way it goes: -1 its left
	auto LaneAt = [&R, HalfW](double Sat) {
		const Rail::Sample At = R.At(Sat, true);
		if (At.OneWay != 0)
			// One way: the nearside lane of two (or the middle of a narrow one-way street).
			return At.Half >= 3.0 ? std::max(At.Half * 0.5, HalfW + 0.2) : std::max(0.0, At.Half - HalfW - 0.4);
		// (on a single-track lane that is near the middle: it keeps its wheels on the tarmac)
		return std::min({std::max(At.Half * LaneShare, HalfW + 0.2), std::max(At.Half - HalfW - 0.1, HalfW + 0.1), std::max(0.0, At.Half - HalfW - 0.15)});
	};
	// [178] (no sideways step where the road turns one way or changes width: eased over 24 m, a triangle of samples
	// 2 m apart, so even at 70 mph it drifts across a width change rather than stepping)
	double Lane = 0.0;
	for (int K = -6; K <= 6; ++K) Lane += double(7 - (K < 0 ? -K : K)) * LaneAt(S + 2.0 * K);
	Lane /= 49.0;
	// (right of the middle the way S grows: its own right is that times Dir)
	return Keep * double(Dir) * Lane;
}

double Stream::DriveLimit(const Rail::Sample& At) const
{
	// The posted limit, but a narrow road is driven slower whatever its sign says (adventure_traffic.gd WIDTH_LIMITS:
	// two lanes 60 mph, a road 50, a narrow road 40, single track 30).
	const double W = At.Half * 2.0;
	const double ByWidth = At.OneWay != 0 ? 31.3 : W >= 7.0 ? 31.3 : W >= 5.5 ? 22.4 : W >= 4.0 ? 17.9 : 13.4;
	return std::max(4.0, std::min(At.Limit, ByWidth));
}

EKind Stream::PickKind(double Busy, double Half)
{
	const bool Town = Busy > 0.5;
	int Total = 0;
	for (size_t K = 0; K < size_t(EKind::Count); ++K) Total += Town ? Specs[K].Town : Specs[K].Open;
	int Roll = int(Rng() % uint32_t(std::max(Total, 1)));
	EKind Kind = EKind::Hatchback;
	for (size_t K = 0; K < size_t(EKind::Count); ++K)
	{
		Roll -= Town ? Specs[K].Town : Specs[K].Open;
		if (Roll < 0)
		{
			Kind = EKind(K);
			break;
		}
	}
	if (Half < 2.0 && SpecOf(Kind).Heavy && Kind != EKind::Tractor) Kind = EKind::VanSmall;   // nothing that big down a single-track lane
	// (a kind not drawn here yet: a small van, else a hatchback)
	auto Drawn = [this](EKind K) { return (Set.Kinds >> uint32_t(K) & 1u) != 0; };
	if (!Drawn(Kind)) Kind = Drawn(EKind::VanSmall) && (Kind == EKind::VanPanel || Kind == EKind::VanLuton) ? EKind::VanSmall : EKind::Hatchback;
	return Kind;
}

double Stream::PickPace(EKind K, bool OpenRoad)
{
	// beenster Nov 30: "Some drivers like to break the speed limit". At every setting a share of drivers go over: a few
	// by a little at the low end of the slider, more of them by more at the top, and the odd one well over on the open
	// road. The rest a little under, the slider moving the whole spread.
	const double Sp = Clamp(Set.Speed, 0.0, 1.0);
	double Driver;
	const double Roll = Rand(0.0, 1.0);
	if (OpenRoad && Roll < Lerp(0.01, 0.04, Sp)) Driver = Rand(1.25, Lerp(1.35, 1.5, Sp));
	else if (Roll < Lerp(0.10, 0.35, Sp)) Driver = 1.0 + Lerp(0.03, 0.08, Sp) + std::fabs(Gauss(0.0, Lerp(0.04, 0.1, Sp)));
	else Driver = Clamp(Gauss(Lerp(0.82, 0.96, Sp), 0.06), 0.65, 1.0);
	Driver = std::min(Driver, 1.5);
	const KindSpec& S = SpecOf(K);
	// (lorries, coaches and tractors keep their own slower pace: the driver's share only nudges it)
	return S.Pace < 0.9 ? S.Pace * Lerp(1.0, Driver, 0.4) : S.Pace * Driver;
}

void Stream::Gather(const std::vector<Rider>& Riders)
{
	RidersNow = Riders;
	Foci.clear();
	Blocks.clear();
	for (const Rider& R : Riders)
	{
		if (R.Ghost) continue;
		// Its group: on the rail it spawns on.
		int RailId = -1;
		for (const std::pair<int, int>& P : RiderRails)
			if (P.first == R.Id) RailId = P.second;
		if (const Rail* Ra = RailId >= 0 ? RailOf(RailId) : nullptr)
		{
			double S = 0.0, Left = 0.0;
			if (Ra->Project(R.X, R.Z, 60.0, S, Left, HintOf(R.Id, RailId)) || Ra->Project(R.X, R.Z, 60.0, S, Left))
			{
				SetHint(R.Id, RailId, S);
				bool Merged = false;
				for (Focus& F : Foci)
					if (F.Rail == RailId && std::fabs(F.S - S) < GroupM) Merged = true;
				if (!Merged)
				{
					Focus F;
					F.Rail = RailId;
					F.S = S;
					for (int K = 0; K < 5; ++K) F.Busy = std::max(F.Busy, Ra->At(S + (K - 2) * 150.0).Busy);
					Foci.push_back(F);
				}
			}
		}
		// In the lanes of every rail it is on.
		for (const std::unique_ptr<Rail>& Ra : RailList)
		{
			double S = 0.0, Left = 0.0;
			if (!Ra->Project(R.X, R.Z, 8.0, S, Left, HintOf(R.Id, Ra->Id)) && !Ra->Project(R.X, R.Z, 8.0, S, Left)) continue;
			SetHint(R.Id, Ra->Id, S);
			const Rail::Sample At = Ra->At(S);
			if (std::fabs(Left) > At.Half + 1.0) continue;
			Block B;
			B.Rail = Ra->Id;
			B.S = S;
			B.Left = Left;
			B.RiderId = R.Id;
			B.Gesture = R.Gesture;
			B.V = R.Vx * At.Fx + R.Vz * At.Fz;
			// Its lane: left of the middle is the +S lane where they keep left. Near the middle it is in both.
			const int LeftDir = Ra->KeepLeft ? 1 : -1;
			B.Dir = std::fabs(Left) < 0.8 ? 0 : (Left > 0.0 ? LeftDir : -LeftDir);
			if (At.OneWay != 0) B.Dir = At.OneWay;
			Blocks.push_back(B);
		}
	}
}

double Stream::HintOf(int RiderId, int RailId) const
{
	const long long Key = (long long)RiderId * 4096 + RailId;
	for (const std::pair<long long, double>& P : LastS)
		if (P.first == Key) return P.second;
	return NaN;
}

void Stream::SetHint(int RiderId, int RailId, double S)
{
	const long long Key = (long long)RiderId * 4096 + RailId;
	for (std::pair<long long, double>& P : LastS)
		if (P.first == Key)
		{
			P.second = S;
			return;
		}
	LastS.push_back({Key, S});
}

double Stream::FromFocus(int RailId, double S) const
{
	double Best = 1e18;
	bool Any = false;
	for (const Focus& F : Foci)
		if (F.Rail == RailId)
		{
			Best = std::min(Best, std::fabs(F.S - S));
			Any = true;
		}
	if (Any) return Best;
	// (a rail no group is on, a side road's or one a rider has left: how far it is from the riders as the crow flies)
	const Rail* R = RailOf(RailId);
	if (!R || !R->Valid()) return Best;
	const Rail::Sample At = R->At(S);
	return FromRiders(At.X, At.Z);
}

double Stream::FromRiders(double X, double Z) const
{
	double Best = 1e18;
	for (const Rider& Ri : RidersNow)
		if (!Ri.Ghost) Best = std::min(Best, std::hypot(Ri.X - X, Ri.Z - Z));
	return Best;
}

int Stream::WantedNow() const
{
	if (!Set.On && !Set.Bikers) return 0;
	const double A = Clamp(Set.Amount, 0.0, 1.0);
	const double Times = A < 0.5 ? Lerp(0.25, 1.0, A * 2.0) : Lerp(1.0, 2.0, (A - 0.5) * 2.0);
	// The hour: dawn and late night quiet, mid-morning and early evening busy.
	const double H = std::fmod(std::fmod(Set.Hour, 24.0) + 24.0, 24.0);
	static const double ByHour[25] = {0.15, 0.1, 0.08, 0.08, 0.1, 0.2, 0.45, 0.8, 1.15, 1.1, 1.0, 0.95, 1.0, 1.0, 0.95, 1.0, 1.1, 1.2, 1.15,
		0.9, 0.7, 0.55, 0.4, 0.25, 0.15};
	const int Hi = int(H);
	const double Hour = Lerp(ByHour[Hi], ByHour[Hi + 1], H - Hi);
	int Total = 0;
	for (const Focus& F : Foci)
	{
		if (Set.Force >= 0)
		{
			Total += Set.Force;
			continue;
		}
		const Rail* R = RailOf(F.Rail);
		const double Half = R ? R->At(F.S).Half : 2.5;
		double N = Lerp(OpenCount, TownCount, F.Busy) * Times * Hour;
		if (Half < 2.0) N *= 0.4;   // a single-track lane is quiet at any setting
		if (!Set.On) N *= Brains[size_t(EKind::Biker)] ? 0.15 : 0.0;     // bikers alone
		Total += std::max(Set.Amount > 0.0 && N > 0.0 ? 1 : 0, int(std::lround(N)));
	}
	return std::min({Total, MaxVehicles, std::max(Set.Cap, 0)});
}

bool Stream::SeenAt(const Rail& R, double S, int Dir, EKind K) const
{
	Vehicle Probe;
	Probe.Rail = R.Id;
	Probe.S = S;
	Probe.Dir = Dir;
	Probe.Kind = K;
	const VehicleView V = ViewOf(Probe);
	if (Unseen) return !Unseen(V.X, V.Y, V.Z);
	for (const Rider& Ri : RidersNow)
	{
		const double Dx = Ri.X - V.X, Dz = Ri.Z - V.Z;
		if (Dx * Dx + Dz * Dz < UnseenM * UnseenM) return true;
	}
	return false;
}

bool Stream::ClearAt(int RailId, double S, int Dir, double GapM) const
{
	for (const Vehicle& O : List)
		if (O.Rail == RailId && O.Dir == Dir && std::fabs(O.S - S) < GapM + SpecOf(O.Kind).Length) return false;
	return true;
}

bool Stream::SpawnFeeder(bool PairOnly)
{
	// [stage 4] Out of a side road towards the rider's road (or along it away), so junctions have traffic coming out.
	// (a dual carriageway's other half as busy as a side road four times over)
	std::vector<const Rail*> Feeders;
	for (const std::unique_ptr<Rail>& Ra : RailList)
		if (Ra->Feeder && Ra->Valid() && (!PairOnly || Ra->Pair))
			for (int K = 0; K < (Ra->Pair ? 4 : 1); ++K) Feeders.push_back(Ra.get());
	if (Feeders.empty() || !Set.On) return false;
	const Rail* R = Feeders[Rng() % Feeders.size()];
	// (out of sight along it from where it passes nearest the riders, else anywhere on it)
	double S = Rand(R->SMin() + 20.0, R->SMax() - 20.0);
	for (const Rider& Ri : RidersNow)
	{
		double Sr = 0.0, Left = 0.0;
		if (Ri.Ghost || !R->Project(Ri.X, Ri.Z, SpawnFar, Sr, Left)) continue;
		S = Sr + Rand(SpawnNear * 0.6, SpawnFar) * (Rand(0.0, 1.0) < 0.5 ? 1.0 : -1.0);
		break;
	}
	if (S < R->SMin() + 20.0 || S > R->SMax() - 20.0) return false;
	const Rail::Sample At = R->At(S);
	const double From = FromRiders(At.X, At.Z);
	if (At.Junction || From < SpawnNear * 0.5 || From > SpawnFar) return false;
	// (mostly heading the way that comes nearer the riders)
	const Rail::Sample On = R->At(S + 30.0);
	int Dir = FromRiders(On.X, On.Z) < From ? 1 : -1;
	if (Rand(0.0, 1.0) < 0.25) Dir = -Dir;
	if (At.OneWay != 0) Dir = At.OneWay;
	if (AgainstAhead(*R, S, Dir, 300.0) <= 300.0) return false;
	if (ShortOfStop(*R, S, Dir, 80.0)) return false;
	if (!ClearAt(R->Id, S, Dir, 30.0)) return false;
	for (const Vehicle& O : List)
	{
		const VehicleView Ov = ViewOf(O);
		if (std::hypot(Ov.X - At.X, Ov.Z - At.Z) < 30.0) return false;   // (another rail's over the same road)
	}
	const EKind Kind = PickKind(At.Busy, At.Half);
	if (SeenAt(*R, S, Dir, Kind)) return false;
	Vehicle V;
	V.Id = NewId();
	V.Kind = Kind;
	V.Rail = R->Id;
	V.S = S;
	V.Dir = Dir;
	V.Pace = PickPace(Kind, At.Busy < 0.3);
	V.V = std::min(V.Pace * DriveLimit(At), std::sqrt(SpecOf(Kind).Grip / std::max(std::fabs(R->Curvature(S)), 0.0005))) * 0.9;
	V.LastV = V.V;
	List.push_back(V);
	return true;
}

bool Stream::SpawnOne()
{
	if (Foci.empty() || int(List.size()) >= MaxVehicles) return false;
	// (on a dual carriageway half the traffic is on its other half: its own side kept to half the count)
	bool OnDual = false;
	if (const Rail* Fr = RailOf(Foci.front().Rail)) OnDual = Fr->At(Foci.front().S).OneWay != 0;
	if (OnDual)
	{
		int Own = 0, Paired = 0;
		bool AnyPair = false;
		for (const std::unique_ptr<Rail>& Ra : RailList) AnyPair = AnyPair || Ra->Pair;
		for (const Vehicle& O : List)
		{
			const Rail* Or = RailOf(O.Rail);
			Own += Or && !Or->Feeder ? 1 : 0;
			Paired += Or && Or->Pair ? 1 : 0;
		}
		if (AnyPair && Paired * 2 < LastWanted)
		{
			if (SpawnFeeder(true)) return true;
			if (Own * 2 > LastWanted) return false;
		}
		else if (AnyPair && Own * 2 > LastWanted + 1)
			return SpawnFeeder(false);
	}
	if (Rand(0.0, 1.0) < FeederShare && SpawnFeeder(false)) return true;
	const Focus& F = Foci[Rng() % Foci.size()];
	const Rail* R = RailOf(F.Rail);
	if (!R || !R->Valid()) return false;
	const double S = F.S + Rand(SpawnNear, SpawnFar) * (Rand(0.0, 1.0) < 0.5 ? 1.0 : -1.0);
	if (S < R->SMin() + 20.0 || S > R->SMax() - 20.0 || FromFocus(R->Id, S) < SpawnNear - 0.01) return false;
	const Rail::Sample At = R->At(S);
	if (At.Junction) return false;
	int Dir = Rand(0.0, 1.0) < 0.5 ? 1 : -1;
	if (At.OneWay != 0) Dir = At.OneWay;
	// (none sent towards the riders along a road that turns one way against it before it gets to them, nor away along
	// one that does within sight: traffic_stream.gd's slip road rule)
	if (AgainstAhead(*R, S, Dir, SpawnFar + 200.0) <= SpawnFar + 200.0)
	{
		if (At.OneWay != 0) return false;
		Dir = -Dir;
		if (AgainstAhead(*R, S, Dir, SpawnFar + 200.0) <= SpawnFar + 200.0) return false;
	}
	if (ShortOfStop(*R, S, Dir, 80.0)) return false;
	if (!ClearAt(R->Id, S, Dir, 30.0)) return false;
	for (const Vehicle& O : List)
		if (O.Rail != R->Id)
		{
			const VehicleView Ov = ViewOf(O);
			if (std::hypot(Ov.X - At.X, Ov.Z - At.Z) < 30.0) return false;   // (one on another rail over the same road)
		}
	EKind Kind = PickKind(At.Busy, At.Half);
	if (Set.Bikers && Brains[size_t(EKind::Biker)] && (!Set.On || Rand(0.0, 1.0) < (At.Busy > 0.5 ? 0.05 : 0.12))) Kind = EKind::Biker;
	else if (!Set.On) return false;
	if (Kind != EKind::Biker && At.Half >= 2.5 && At.Busy > 0.25 && Rand(0.0, 1.0) < 0.13 * Clamp(At.Busy, 0.0, 1.0))
	{
		// [stage 7] Along a bus route (the map's stops within 400 m): a bus more often, most in town (a double-decker one time in three).
		const EKind B = Rand(0.0, 1.0) < 0.33 ? EKind::BusDouble : EKind::BusSingle;
		const bool Route = std::any_of(R->Stops.begin(), R->Stops.end(), [S](const RailStop& St) { return St.Kind == EStop::Bus && std::fabs(St.S - S) < 400.0; });
		if (Route && (Set.Kinds >> uint32_t(B) & 1u) != 0) Kind = B;
	}
	if (Kind != EKind::Biker && At.Busy < 0.3 && At.Half >= 2.5 && Rand(0.0, 1.0) < 0.035
		&& std::none_of(List.begin(), List.end(), [](const Vehicle& O) { return O.Kind == EKind::Supercar; }))
		Kind = EKind::Supercar;
	if (SeenAt(*R, S, Dir, Kind))
	{
		return false;
	}
	Vehicle V;
	V.Id = NewId();
	V.Kind = Kind;
	V.Rail = R->Id;
	V.S = S;
	V.Dir = Dir;
	V.Pace = PickPace(Kind, At.Busy < 0.3);
	V.V = std::min(V.Pace * DriveLimit(At), std::sqrt(SpecOf(Kind).Grip / std::max(std::fabs(R->Curvature(S)), 0.0005))) * 0.9;
	V.LastV = V.V;
	List.push_back(V);
	// Bikers ride alone or two or three together: the rest behind the first, 15 to 20 m apart, at its pace.
	if (Kind == EKind::Biker && int(List.size()) + 1 < MaxVehicles && Rand(0.0, 1.0) < 0.4)
	{
		List.back().Group = V.Id;
		const int More = Rand(0.0, 1.0) < 0.6 ? 1 : 2;
		for (int K = 1; K <= More && int(List.size()) < MaxVehicles; ++K)
		{
			Vehicle Next = V;
			Next.Id = NewId();
			Next.Group = V.Id;
			Next.S = V.S - V.Dir * K * Rand(15.0, 20.0);
			if (Next.S < R->SMin() + 20.0 || Next.S > R->SMax() - 20.0 || !ClearAt(R->Id, Next.S, Dir, 8.0) || SeenAt(*R, Next.S, Dir, Kind)) break;
			List.push_back(Next);
		}
	}
	return true;
}

double Stream::AgainstAhead(const Rail& R, double S, int Dir, double Look) const
{
	auto Bad = [&](double D) {
		const double At = S + Dir * D;
		if (At < R.SMin() || At > R.SMax()) return true;
		const signed char One = R.At(At).OneWay;
		return One != 0 && One != Dir;
	};
	for (double D = 0.0; D <= Look; D += 8.0)
		if (Bad(D))
		{
			// (to the metre: back from where it was found)
			double Back = D;
			while (Back > 0.0 && Bad(Back - 1.0)) Back -= 1.0;
			return std::max(0.0, Back - 1.0);
		}
	return Look + 1.0;
}

uint32_t Stream::SpawnAt(EKind Kind, int RailId, double S, int Dir, double Speed)
{
	const Rail* R = RailOf(RailId);
	if (!Host || !R || int(List.size()) >= MaxVehicles + 2 || S < R->SMin() || S > R->SMax()) return 0;
	if (!ClearAt(RailId, S, Dir >= 0 ? 1 : -1, SpecOf(Kind).Length * 0.5 + 2.0)) return 0;   // (not on top of one already there)
	const Rail::Sample At = R->At(S);
	Vehicle V;
	V.Id = NewId();
	V.Kind = Kind;
	V.Rail = RailId;
	V.S = S;
	V.Dir = Dir >= 0 ? 1 : -1;
	V.Pace = PickPace(Kind, At.Busy < 0.3);
	V.V = Speed >= 0.0 ? Speed : V.Pace * DriveLimit(At) * 0.9;
	V.LastV = V.V;
	List.push_back(V);
	return V.Id;
}

const Vehicle* Stream::Find(uint32_t Id) const
{
	for (const Vehicle& V : List)
		if (V.Id == Id) return &V;
	return nullptr;
}

Vehicle* Stream::Take(uint32_t Id)
{
	for (Vehicle& V : List)
		if (V.Id == Id)
		{
			V.Scripted = true;
			return &V;
		}
	return nullptr;
}

void Stream::Release(uint32_t Id)
{
	for (Vehicle& V : List)
		if (V.Id == Id)
		{
			V.Scripted = false;
			V.Shift = 0.0;
			V.Ind = 0;
			V.BendT = 0.0;
		}
}

void Stream::Remove(uint32_t Id)
{
	List.erase(std::remove_if(List.begin(), List.end(), [Id](const Vehicle& V) { return V.Id == Id; }), List.end());
}

void Stream::Bump(uint32_t Id)
{
	for (Vehicle& V : List)
		if (V.Id == Id)
		{
			V.Stopped = BumpStand;
			V.Hazards = true;
		}
}

void Stream::SetBrain(EKind Kind, Brain B)
{
	if (size_t(Kind) < size_t(EKind::Count)) Brains[size_t(Kind)] = std::move(B);
}

// ------------------------------------------------------------------------------------------------- driving

void Stream::Follow(const Vehicle& V, double OtherS, double OtherHalf, double Half, double OtherV, double& Hold) const
{
	// Hangs back a headway behind what is ahead in its lane, and is never closer than it could stop behind it from (were
	// it to brake now): the Godot game's gap, with the stopping rule so a quick one coming up on a slow one never runs in.
	const double Along = (OtherS - V.S) * V.Dir;
	const double Clear = Along - Half - OtherHalf;
	const double Brake = SpecOf(V.Kind).Brake;
	const double Reach = std::max(50.0, V.V * V.V / (2.0 * Brake * 0.7) + Gap + 15.0);
	if (Along > 0.0 && Clear < Reach)
	{
		const double U = std::max(0.0, OtherV);
		const double Room = std::max(0.0, Clear - Gap);
		const double H = std::min(Room / Headway, std::sqrt(U * U + 2.0 * Brake * 0.7 * Room));
		Hold = std::min(Hold, H);
	}
}

void Stream::Drive(Vehicle& V, double Dt)
{
	const Rail* R = RailOf(V.Rail);
	if (!R) return;
	const KindSpec& Sp = SpecOf(V.Kind);
	const Rail::Sample At = R->At(V.S);
	V.BendT -= Dt;
	if (V.BendT <= 0.0)
	{
		// The bends ahead, as far as it needs to stop in (rechecked now and then), and the hill.
		V.BendT = BendEvery;
		double Best = 1e9;
		const double Look = std::max(40.0, V.V * V.V / (2.0 * Sp.Brake) + 15.0);
		for (double Dist = 0.0; Dist <= Look; Dist += BendStep)
		{
			const double K = std::fabs(R->Curvature(V.S + V.Dir * Dist));
			const double Bend = std::sqrt(Sp.Grip / std::max(K, 0.0005));
			Best = std::min(Best, std::sqrt(Bend * Bend + 2.0 * Sp.Brake * std::max(Dist - V.V * BendEvery, 0.0)));
		}
		V.Bend = Best;
		const double Grade = At.Grade * V.Dir;
		V.Climb = Sp.Power / (Gravity * std::max(Grade, 0.0) + ClimbDrag);
		if (Grade < -0.05 && Sp.Power < 20.0)
			// Down a steep hill a lorry or coach holds back in a low gear.
			V.Climb = std::min(V.Climb, Lerp(16.0, 8.0, Clamp((-Grade - 0.05) / 0.07, 0.0, 1.0)));
	}
	double Allow = std::min({V.Bend, V.Climb, V.Pace * DriveLimit(At)});
	const double Half = Sp.Length * 0.5;
	double Hold = 1e9;
	for (const Vehicle& O : List)
		if (&O != &V && O.Rail == V.Rail && O.Dir == V.Dir && (!O.Out || InWayOf(V, O))) Follow(V, O.S, SpecOf(O.Kind).Length * 0.5, Half, O.V * O.Dir * V.Dir, Hold);
	// [178] (hub, build 177: ten cars stood nose to tail behind a bike stood in the road at Leyburn) A rider stood in its
	// lane: after a few seconds stood behind them it goes round them, slowly, wide of them, when nothing is coming the
	// other way (a two-way road wide enough, out of a junction); once out it carries on round.
	const Block* Round = nullptr;
	double RoundShift = 0.0;
	{
		const Block* Stood = nullptr;
		for (const Block& B : Blocks)
		{
			if (B.Rail != V.Rail || !(B.Dir == 0 || B.Dir == V.Dir) || std::fabs(B.V) > 0.5) continue;
			const double Along = (B.S - V.S) * V.Dir;
			if (Along < -Half - 3.0 || Along > 30.0) continue;
			if (!Stood || Along < (Stood->S - V.S) * V.Dir) Stood = &B;
		}
		if (!Stood) V.HeldT = 0.0;
		else if (V.V < 0.5) V.HeldT += Dt;
		if (Stood && At.OneWay == 0 && At.Half >= 2.5 && !At.Junction && (V.HeldT > 3.0 || V.Shift > 0.3))
		{
			const double Keep = R->KeepLeft ? -1.0 : 1.0;
			const double Lane = LaneOffset(*R, V.S, V.Dir, V.Kind);
			// (wide of them on the crown side: its right of the middle the way S grows, then the shift that puts it there)
			const double Want = -Stood->Left + (-Keep * V.Dir) * (Sp.HalfWidth + 1.4);
			const double Edge = At.Half - Sp.HalfWidth - 0.1;
			const double Put = Clamp(Want, -Edge, Edge);
			RoundShift = std::max(0.0, (Lane - Put) * Keep * V.Dir);
			bool Clear = V.Shift > 0.3;   // (out already: carries on)
			if (!Clear)
			{
				Clear = std::fabs(Put - Want) < 0.3;   // (room on the road for it)
				for (const Vehicle& O : List)
					if (Clear && O.Rail == V.Rail && O.Dir != V.Dir && (O.S - V.S) * V.Dir > -10.0 && (O.S - V.S) * V.Dir < 250.0) Clear = false;
				// [stage 6, 178] (and not out into one going its way that's already out there, alongside or coming up
				// behind: a biker filtering past, or another going round; 177 had a van pull out onto a biker)
				for (const Vehicle& O : List)
					if (Clear && &O != &V && O.Rail == V.Rail && O.Dir == V.Dir && (O.Out || O.Shift > 0.3)
						&& (O.S - V.S) * V.Dir > -(Sp.Length * 0.5 + SpecOf(O.Kind).Length * 0.5 + 12.0) && (O.S - V.S) * V.Dir < Sp.Length * 0.5 + SpecOf(O.Kind).Length * 0.5 + 2.0)
						Clear = false;
				for (const Block& B : Blocks)
					if (Clear && &B != Stood && B.Rail == V.Rail && (B.S - V.S) * V.Dir > -10.0 && (B.S - V.S) * V.Dir < 250.0 && B.V * V.Dir < -1.0) Clear = false;
			}
			if (Clear) Round = Stood;
		}
	}
	for (const Block& B : Blocks)
		if (B.Rail == V.Rail && (B.Dir == 0 || B.Dir == V.Dir))
		{
			if (&B == Round && V.Shift >= RoundShift - 0.3) continue;   // (out round them: not in its way)
			Follow(V, B.S, 1.1, Half, B.V * V.Dir, Hold);
		}
	if (Round) Hold = std::min(Hold, 6.0);
	FollowOthers(V, *R, Half, Hold);
	Allow = std::min(Allow, Hold);
	if (Dt > 0.0) Allow = std::min(Allow, Junctions(V, *R, Dt));
	V.ShiftWant = Round ? RoundShift : 0.0;
	if (V.Kerb)
	{
		// (a bus pulling in to its stop: its kerb side 0.3 m in from the road's edge)
		const double Lane = std::fabs(LaneOffset(*R, V.S, V.Dir, V.Kind));
		V.ShiftWant = -std::max(0.0, (At.Half - Sp.HalfWidth - 0.3) - Lane);
	}
	if (Dt > 0.0 && At.OneWay == 0) Allow = std::min(Allow, Meet(V, *R));
	// The end of its rail, or a stretch one way against it: stop short (it is gone once nobody is looking).
	V.EndT -= Dt;
	if (V.EndT <= 0.0)
	{
		V.EndT = 1.0;
		V.ToEnd = AgainstAhead(*R, V.S + V.Dir * Half, V.Dir, std::max(60.0, V.V * V.V / (2.0 * Sp.Brake * 0.5) + 60.0));
	}
	else
		V.ToEnd -= V.V * Dt;
	Allow = std::min(Allow, StopFor(V.ToEnd - 2.0, Sp.Brake));
	if (V.Stopped > 0.0)
	{
		V.Stopped -= Dt;
		Allow = 0.0;
		if (V.Stopped <= 0.0) V.Hazards = false;
	}
	V.V = MoveToward(V.V, Allow, (Allow < V.V ? Sp.Brake * 1.6 : Sp.Accel) * Dt);
	V.S += V.Dir * V.V * Dt;
	V.Shift = MoveToward(V.Shift, V.ShiftWant, ShiftRate * Dt);
	V.Out = false;
}

// ------------------------------------------------------------------------------------------------- junctions (stage 4)

void Stream::PlaceAll()
{
	Places.resize(List.size());
	for (size_t I = 0; I < List.size(); ++I)
	{
		const Vehicle& V = List[I];
		PlaceAt(V, V.S, Places[I]);
	}
}

bool Stream::PlaceAt(const Vehicle& V, double S, Place& P) const
{
	const Rail* R = RailOf(V.Rail);
	if (!R || !R->Valid()) return false;
	const Rail::Sample At = R->At(S);
	const double Keep = R->KeepLeft ? -1.0 : 1.0;
	const double Right = LaneOffset(*R, S, V.Dir, V.Kind) - Keep * V.Dir * V.Shift;
	P.X = At.X - At.Fz * Right;
	P.Z = At.Z + At.Fx * Right;
	P.Hx = At.Fx * V.Dir;
	P.Hz = At.Fz * V.Dir;
	P.Y = At.Y;
	return true;
}

bool Stream::InWayOf(const Vehicle& V, const Vehicle& O) const
{
	// [stage 6, 178] (one out of its lane, overtaking or filtering, but not yet clear of this one's path: a biker part
	// way out or back in on a narrow road; a van ran into one in 178's biker test, ignoring it as out)
	const Rail* R = RailOf(V.Rail);
	if (!R || (O.S - V.S) * V.Dir < (SpecOf(V.Kind).Length + SpecOf(O.Kind).Length) * 0.5) return false;   // (ahead of it, not beside)
	const double Keep = R->KeepLeft ? -1.0 : 1.0;
	const double Mine = LaneOffset(*R, V.S, V.Dir, V.Kind) - Keep * V.Dir * V.Shift, Its = LaneOffset(*R, O.S, O.Dir, O.Kind) - Keep * O.Dir * O.Shift;
	return std::fabs(Mine - Its) < SpecOf(V.Kind).HalfWidth + SpecOf(O.Kind).HalfWidth + 0.3;
}

void Stream::FollowOthers(const Vehicle& V, const Rail& R, double Half, double& Hold) const
{
	const size_t Me = size_t(&V - List.data());
	if (Me >= Places.size() || Places.size() != List.size()) return;
	const Place& Mp = Places[Me];
	const KindSpec& Sp = SpecOf(V.Kind);
	const bool MeFeeder = R.Feeder;
	for (size_t I = 0; I < List.size(); ++I)
	{
		const Vehicle& O = List[I];
		if (I == Me || O.Rail == V.Rail) continue;
		const Place& Op = Places[I];
		const double Dx = Op.X - Mp.X, Dz = Op.Z - Mp.Z;
		if (Dx * Dx + Dz * Dz > 150.0 * 150.0 || std::fabs(Op.Y - Mp.Y) > 3.5) continue;   // (far off, or over or under it on a bridge)
		const double Same = Op.Hx * Mp.Hx + Op.Hz * Mp.Hz;
		const KindSpec& So = SpecOf(O.Kind);
		if (Same < 0.6)
		{
			// (not going its way: only one stood or crawling across its path ahead, not waiting at a line of its own, is
			// stopped behind as a thing in the road; one moving across is the junction's to sort out)
			if (Same < -0.6) continue;
			if (O.V > 2.0 || O.Pending != 0)
			{
				// [178] (moving: the junction sorts those out, all but one turning off ahead of it whose back end is still in
				// its lane, an artic's trailer swinging round into a side road: it hangs back behind that till it is clear. Only
				// one it is behind (not one coming at its side), so the two never wait for each other.)
				if ((Mp.X - Op.X) * Op.Hx + (Mp.Z - Op.Z) * Op.Hz > 0.0) continue;
				// (its body from the middle back, where it is along its rail: a long one's back half follows the bend round)
				const int Bits = So.Length > 6.0 ? 4 : 2;
				for (int K = 0; K <= Bits; ++K)
				{
					Place Bit;
					if (!PlaceAt(O, O.S - O.Dir * So.Length * 0.5 * double(K) / double(Bits), Bit)) continue;
					const double Tx = Bit.X - Mp.X, Tz = Bit.Z - Mp.Z;
					const double TAhead = Tx * Mp.Hx + Tz * Mp.Hz, TAside = std::fabs(-Tx * Mp.Hz + Tz * Mp.Hx);
					if (TAhead <= 0.0 || TAhead > 80.0 || TAside > Sp.HalfWidth + So.HalfWidth + 0.3) continue;
					Follow(V, V.S + V.Dir * TAhead, So.Length * 0.25 / double(Bits), Half, std::max(0.0, O.V * Same), Hold);
				}
				continue;
			}
			const double Cr = std::fabs(Op.Hx * Mp.Hz - Op.Hz * Mp.Hx), Dt2 = std::fabs(Same);
			const double AlongExt = Dt2 * So.Length * 0.5 + Cr * So.HalfWidth, AcrossExt = Cr * So.Length * 0.5 + Dt2 * So.HalfWidth;
			const double Ahead = Dx * Mp.Hx + Dz * Mp.Hz, Aside = std::fabs(-Dx * Mp.Hz + Dz * Mp.Hx);
			if (Ahead <= 0.0 || Ahead > 80.0 || Aside > Sp.HalfWidth + AcrossExt + 0.3) continue;
			Follow(V, V.S + V.Dir * Ahead, AlongExt, Half, 0.0, Hold);
			continue;
		}
		double Along = Dx * Mp.Hx + Dz * Mp.Hz, Across = std::fabs(-Dx * Mp.Hz + Dz * Mp.Hx);
		double OtherS = V.S + V.Dir * Along;
		{
			// (where it is along its own rail and across it, where it can tell: right round a bend, where a straight line
			// from its nose would put the one ahead off to the side)
			const double Reach = R.At(V.S).Half + 4.0;
			double So2 = 0.0, Lo = 0.0, Sm = 0.0, Lm = 0.0;
			if (R.Project(Op.X, Op.Z, Reach, So2, Lo, V.S, 200.0) && R.Project(Mp.X, Mp.Z, Reach, Sm, Lm, V.S, 50.0))
			{
				OtherS = So2;
				Along = (So2 - V.S) * V.Dir;
				Across = std::fabs(Lo - Lm);
			}
		}
		const double Halves = Half + So.Length * 0.5;
		if (Along <= -Halves || Across > Sp.HalfWidth + So.HalfWidth + 1.0) continue;   // (behind it, or in a lane of its own)
		if (Along > 0.0)
			// Ahead in its lane (or coming into it): hangs back behind it, as behind one on its own rail.
			Follow(V, OtherS, So.Length * 0.5, Half, O.V * Same, Hold);
		else
		{
			// Alongside, merging: the one coming off a side road (else the later one) drops back behind.
			const Rail* Orl = RailOf(O.Rail);
			const bool OFeeder = Orl && Orl->Feeder;
			// (one coming up to a give-way line of its own yields first of all)
			const bool IYield = (V.Pending != 0) != (O.Pending != 0) ? V.Pending != 0 : MeFeeder != OFeeder ? MeFeeder : V.Id > O.Id;
			if (IYield) Hold = std::min(Hold, std::max(0.0, O.V * Same - 2.0));
		}
	}
}

bool Stream::Blocked(const Vehicle& V, const Rail& R, const RailStop& St) const
{
	const size_t Me = size_t(&V - List.data());
	const bool HavePlaces = Places.size() == List.size();
	// [178] (the way its road goes coming up to the line, as laid: the smoothed line it drives is already swinging into
	// the turn there, and the oncoming must still read as oncoming)
	const Rail::Sample Up = R.At(St.S - V.Dir * 6.0, true);
	const double MyHx = Up.Fx * V.Dir, MyHz = Up.Fz * V.Dir;
	// Something in the junction, or coming to it within a few seconds (as a driver at the line sees it). [178] A long one
	// (a lorry, a bus, an artic) takes longer to pull out and clear the road, so it wants a longer gap: about 7.5 s for an
	// artic against 4.5 s for a car.
	const double Wait = 4.5 + std::max(0.0, SpecOf(V.Kind).Length - 5.0) * 0.25;
	auto Holds = [&](double X, double Z, double Hx, double Hz, double Speed, double Reach) {
		if (St.Kind == EStop::TurnAcross && Hx * MyHx + Hz * MyHz > -0.3) return false;   // (turning across: only the oncoming)
		const double Dx = St.X - X, Dz = St.Z - Z;
		const double D = std::sqrt(Dx * Dx + Dz * Dz);
		if (D < St.Clear + Reach) return true;
		if (D > 120.0) return false;
		const double Closing = Speed * (Hx * Dx + Hz * Dz) / std::max(D, 1e-6);
		return Closing > 0.5 && (D - St.Clear) / Closing < Wait;
	};
	for (size_t I = 0; I < List.size(); ++I)
	{
		const Vehicle& O = List[I];
		if (I == Me || !HavePlaces) continue;
		if (O.Rail == V.Rail && O.Dir == V.Dir) continue;   // (its own lane: it follows them)
		// (one waiting at a line of its own here, or anywhere, stood: no hold-up)
		if (O.Pending != 0 && O.V < 0.5) continue;
		if (O.Pending == St.Junction && St.Junction != 0) continue;
		const Place& P = Places[I];
		if (Me < Places.size() && std::fabs(P.Y - Places[Me].Y) > 3.5) continue;   // (on a bridge over the junction, or under it)
		if (Holds(P.X, P.Z, P.Hx, P.Hz, O.V, SpecOf(O.Kind).Length * 0.5)) return true;
	}
	for (const Rider& Rd : RidersNow)
	{
		if (Rd.Ghost) continue;
		const double Sp = std::hypot(Rd.Vx, Rd.Vz);
		const double Hx = Sp > 0.5 ? Rd.Vx / Sp : 0.0, Hz = Sp > 0.5 ? Rd.Vz / Sp : 0.0;
		if (St.Kind == EStop::TurnAcross && Sp <= 0.5) continue;
		if (Holds(Rd.X, Rd.Z, Hx, Hz, Sp, 1.1)) return true;
	}
	// Others waiting at this junction's lines: the one that has stood longest goes first.
	if (St.Junction != 0)
		for (size_t I = 0; I < List.size(); ++I)
		{
			const Vehicle& O = List[I];
			if (I == Me || O.Pending != St.Junction || O.V >= 0.5) continue;
			if (O.WaitT > V.WaitT + 1e-9 || (std::fabs(O.WaitT - V.WaitT) <= 1e-9 && O.Id < V.Id)) return true;
		}
	return false;
}

double Stream::Junctions(Vehicle& V, const Rail& R, double Dt)
{
	// The nearest stop as it is, and a red light or a shut crossing just past it seen to as well (one through the first
	// at its pace would else come on the second too fast to stop).
	const double Allow = NextStop(V, R, Dt);
	return std::min(Allow, StopsBeyond(V, R));
}

double Stream::StopsBeyond(const Vehicle& V, const Rail& R) const
{
	const KindSpec& Sp = SpecOf(V.Kind);
	const double Front = V.S + V.Dir * Sp.Length * 0.5;
	const double Look = std::max(60.0, V.V * V.V / (2.0 * Sp.Brake * 0.6) + 40.0);
	double Allow = 1e9;
	bool First = true;
	std::vector<std::pair<double, const RailStop*>> Ahead;
	for (const RailStop& St : R.Stops)
	{
		if (St.Dir != V.Dir || (St.Kind != EStop::Lights && St.Kind != EStop::Crossing)) continue;
		const double Dd = (St.S - Front) * V.Dir;
		if (Dd < 0.0 || Dd > Look) continue;
		if (!std::isnan(V.ClearedS) && std::fabs(St.S - V.ClearedS) < 0.01) continue;
		Ahead.emplace_back(Dd, &St);
	}
	std::sort(Ahead.begin(), Ahead.end(), [](const auto& A, const auto& B) { return A.first < B.first; });
	for (const auto& Dd : Ahead)
	{
		// (the nearest is NextStop's: only those past it)
		if (First)
		{
			First = false;
			continue;
		}
		const RailStop& St = *Dd.second;
		bool Hold = false;
		if (St.Kind == EStop::Lights)
		{
			const double T = std::fmod(std::fmod(Set.Clock + St.Start, SignalCycle) + SignalCycle, SignalCycle) / SignalCycle;
			Hold = !(T >= 0.55 && T < 0.95);
		}
		else
			Hold = CrossingShut && CrossingShut(St.Junction);
		if (Hold && V.V * V.V / (2.0 * Sp.Brake * 1.5) <= Dd.first + 0.5) Allow = std::min(Allow, StopFor(Dd.first + 0.5, Sp.Brake * 1.5));
	}
	return Allow;
}

double Stream::NextStop(Vehicle& V, const Rail& R, double Dt)
{
	if (R.Stops.empty())
	{
		V.Pending = 0;
		V.WaitT = 0.0;
		if (!std::isnan(V.IndUntil))
		{
			V.Ind = 0;
			V.IndUntil = NaN;
		}
		return 1e9;
	}
	const KindSpec& Sp = SpecOf(V.Kind);
	const double Front = V.S + V.Dir * Sp.Length * 0.5;
	const double Look = std::max(60.0, V.V * V.V / (2.0 * Sp.Brake * 0.6) + 40.0);
	const bool Bus = V.Kind == EKind::BusSingle || V.Kind == EKind::BusDouble;
	const RailStop* Next = nullptr;
	double D = 0.0;
	V.Kerb = false;
	for (const RailStop& St : R.Stops)
	{
		if (St.Dir != V.Dir) continue;
		// (a bus stop: only a bus, and not at every one: nobody waiting, nobody to get off)
		if (St.Kind == EStop::Bus && (!Bus || StopChance(V.Id, St.S) > 0.65)) continue;
		const double Dd = (St.S - Front) * V.Dir;
		if (Dd < -1.5 || Dd > Look) continue;
		if (!std::isnan(V.ClearedS) && std::fabs(St.S - V.ClearedS) < 0.01) continue;
		if (!Next || Dd < D)
		{
			Next = &St;
			D = Dd;
		}
	}
	// Its indicator: on from 70 m before a turn, off once it is round.
	if (Next && Next->Turn != 0 && D < 70.0)
	{
		V.Ind = Next->Turn;
		V.IndUntil = Next->S + V.Dir * 30.0;
	}
	else if (V.Ind != 0 && !std::isnan(V.IndUntil) && (V.S - V.IndUntil) * V.Dir > 0.0)
	{
		V.Ind = 0;
		V.IndUntil = NaN;
	}
	if (!Next)
	{
		V.Pending = 0;
		V.WaitT = 0.0;
		return 1e9;
	}
	if (Next->Kind == EStop::Signal)
	{
		V.Pending = 0;
		if (D < 1.0) V.ClearedS = Next->S;
		return 1e9;
	}
	if (Next->Kind == EStop::Bus)
	{
		// [stage 7] A bus at its stop: in to the kerb (indicating), stands a while, then out (indicating the other way).
		V.Pending = 0;
		const int KerbSide = R.KeepLeft ? -1 : 1;
		if (D < 60.0)
		{
			V.Kerb = true;
			V.Ind = KerbSide;
			V.IndUntil = Next->S + V.Dir * 2.0;
		}
		if (D < 1.5 && V.V < 0.3)
		{
			if (std::isnan(V.Dwell))
			{
				V.Dwell = 8.0 + 17.0 * StopChance(V.Id ^ 0x9e3779b9u, Next->S);
				++Checks.BusCalls;
			}
			V.Dwell -= Dt;
			if (V.Dwell > 0.0) return 0.0;
			V.Dwell = NaN;
			V.ClearedS = Next->S;
			V.Kerb = false;
			V.Ind = -KerbSide;
			V.IndUntil = Next->S + V.Dir * 20.0;
			return 1e9;
		}
		const double Pull = 6.0;
		return std::min(std::sqrt(Pull * Pull + 2.0 * Sp.Brake * 0.5 * std::max(D - 1.0, 0.0)), StopFor(D + 0.3, Sp.Brake * 0.8));
	}
	if (Next->Kind == EStop::Crossing)
	{
		// [stage 7] A level crossing: stops while it warns of a train (one too close to stop when it starts goes over).
		V.Pending = 0;
		const bool Shut = CrossingShut && CrossingShut(Next->Junction);
		if (!Shut)
		{
			if (D < 1.0) V.ClearedS = Next->S;
			V.WaitT = 0.0;
			return 1e9;
		}
		if (V.V * V.V / (2.0 * Sp.Brake * 1.5) > D + 0.5)
		{
			V.ClearedS = Next->S;
			return 1e9;
		}
		if (V.V < 0.3 && D < 4.0) V.WaitT += Dt;
		return StopFor(D + 0.5, Sp.Brake * 1.5);
	}
	if (Next->Kind == EStop::Lights)
	{
		V.Pending = 0;
		const double T = std::fmod(std::fmod(Set.Clock + Next->Start, SignalCycle) + SignalCycle, SignalCycle) / SignalCycle;
		const bool Green = T >= 0.55 && T < 0.95;
		if (Green)
		{
			if (D < 1.0) V.ClearedS = Next->S;
			V.WaitT = 0.0;
			return 1e9;
		}
		// Red, or amber: stops if it can (firmly); one too close to stop goes on through.
		const bool CanStop = V.V * V.V / (2.0 * Sp.Brake * 1.5) <= D + 0.5;
		if (!CanStop)
		{
			if (T < 0.5 && V.WaitT <= 0.0)
			{
				++Checks.RanRed;
				if (Checks.Note) Checks.Note("over on red", V, V);
			}
			V.ClearedS = Next->S;
			return 1e9;
		}
		if (V.V < 0.3 && D < 4.0)
		{
			if (V.WaitT <= 0.0) ++Checks.StoppedAtRed;
			V.WaitT += Dt;
			Checks.LongestWait = std::max(Checks.LongestWait, V.WaitT);
		}
		return StopFor(D + 0.5, Sp.Brake * 1.5);
	}
	// A give-way line, a roundabout's entry, or turning across the oncoming lane: up to it at a pace it can look at, then
	// on if it is clear, else it stands at the line until it is.
	V.Pending = Next->Junction ? Next->Junction : 1u;
	const double Creep = Next->Kind == EStop::GiveWay ? 4.5 : Next->Kind == EStop::Ring ? 6.0 : 3.5;
	double Allow = std::sqrt(Creep * Creep + 2.0 * Sp.Brake * 0.6 * std::max(D - 0.5, 0.0));
	// [178] (it looks from far enough back to stop at the line: an artic's weaker brakes need more than a car's 6 m)
	if (D < std::max(6.0, V.V * V.V / (2.0 * Sp.Brake) + 1.5))
	{
		if (!Blocked(V, R, *Next))
		{
			if (V.WaitT > 0.5) ++Checks.GaveWay;
			V.ClearedS = Next->S;
			V.Pending = 0;
			V.WaitT = 0.0;
			return Allow;
		}
		Allow = std::min(Allow, StopFor(D + 0.5, Sp.Brake));
		if (V.V < 0.5)
		{
			V.WaitT += Dt;
			Checks.LongestWait = std::max(Checks.LongestWait, V.WaitT);
		}
	}
	return Allow;
}

// ------------------------------------------------------------------------------------------------- single track (stage 7)

bool Stream::Yields(const Vehicle& V, const Vehicle& O, double OS, const Rail& R) const
{
	// (the same answer worked out from either side) A lorry, bus or tractor doesn't back down for a car; the one going
	// downhill gives way to the one climbing; else the later one (the higher id).
	const bool Hv = SpecOf(V.Kind).Heavy, Ho = SpecOf(O.Kind).Heavy;
	if (Hv != Ho) return Ho;
	const double Mid = (V.S + OS) * 0.5;   // (OS: where O is along R)
	const double Climb = R.At(Mid).Grade * V.Dir;   // (+ V climbing towards the middle)
	if (std::fabs(Climb) > 0.03) return Climb < 0.0;
	return V.Id > O.Id;
}

double Stream::Meet(Vehicle& V, const Rail& R)
{
	const KindSpec& Sp = SpecOf(V.Kind);
	double Allow = 1e9;
	const double Look = std::max(80.0, V.V * V.V / (2.0 * Sp.Brake * 0.6) + 50.0);
	// How far it moves over from its lane's line to sit Over m out from the road's edge (+ onto the verge).
	auto ShiftTo = [&](double Over) {
		const Rail::Sample A = R.At(V.S);
		const double Lane = std::fabs(LaneOffset(R, V.S, V.Dir, V.Kind));
		return -std::max(0.0, (A.Half - Sp.HalfWidth + Over) - Lane);
	};
	auto Tight = [&](double Along, double OtherHalfW) {
		for (double D = 0.0; D <= Along; D += 4.0)
			if (R.At(V.S + V.Dir * D).Half * 2.0 < (Sp.HalfWidth + OtherHalfW) * 2.0 + 0.5) return true;
		return false;
	};
	bool Pulled = false;
	uint32_t Letting = 0;
	const size_t Me = size_t(&V - List.data());
	const bool HavePlaces = Places.size() == List.size() && Me < Places.size();
	for (size_t Oi = 0; Oi < List.size(); ++Oi)
	{
		const Vehicle& O = List[Oi];
		if (&O == &V) continue;
		double OS = O.S;
		if (O.Rail == V.Rail)
		{
			if (O.Dir == V.Dir) continue;
		}
		else
		{
			// (one on another rail over the same road, coming the other way: met the same)
			if (!HavePlaces) continue;
			const Place& Mp = Places[Me];
			const Place& Op = Places[Oi];
			const double Dx = Op.X - Mp.X, Dz = Op.Z - Mp.Z;
			if (Dx * Dx + Dz * Dz > (Look + 20.0) * (Look + 20.0) || Op.Hx * Mp.Hx + Op.Hz * Mp.Hz > -0.6) continue;
			double Sp2 = 0.0, Left = 0.0;
			if (!R.Project(Op.X, Op.Z, 6.0, Sp2, Left, V.S, Look + 20.0)) continue;
			if (std::fabs(Left) > R.At(Sp2).Half + 1.0) continue;
			OS = Sp2;
		}
		const KindSpec& So = SpecOf(O.Kind);
		// (ahead, or still alongside: kept over till it is past)
		const double Along = (OS - V.S) * V.Dir;
		const double Beside = (Sp.Length + So.Length) * 0.5 + 2.0;
		if (Along <= -Beside || Along > Look) continue;
		if (!Tight(std::max(Along, 0.0), So.HalfWidth) && !(Along <= 0.0 && (V.YieldTo == O.Id || O.YieldTo == V.Id))) continue;
		const double Clear = Along - (Sp.Length + So.Length) * 0.5;
		const bool Mine = V.YieldTo == O.Id || (O.YieldTo != V.Id && Yields(V, O, OS, R));
		if (Along <= 0.0)
		{
			// (alongside: both stay over)
			V.ShiftWant = std::min(V.ShiftWant, ShiftTo(Mine ? 0.9 : -0.05));
			if (Mine)
			{
				Letting = O.Id;
				Pulled = true;
				Allow = std::min(Allow, 1.0);
			}
			continue;
		}
		if (Mine)
		{
			Letting = O.Id;
			// Pulls in onto the verge and stops a little short of it.
			Allow = std::min(Allow, StopFor(Clear - 10.0, Sp.Brake));
			V.ShiftWant = std::min(V.ShiftWant, ShiftTo(0.9));
			Pulled = true;
		}
		else
		{
			// Creeps by on its own edge, once the other has pulled in.
			const double Crawl = 3.5;
			V.ShiftWant = std::min(V.ShiftWant, ShiftTo(-0.05));
			Allow = std::min(Allow, std::sqrt(Crawl * Crawl + 2.0 * Sp.Brake * 0.6 * std::max(Clear - 30.0, 0.0)));
			if (O.V > 1.0 && Clear < 25.0) Allow = std::min(Allow, StopFor(Clear - 8.0, Sp.Brake));
		}
	}
	// A rider coming the other way on a narrow road: it pulls over and lets them by.
	for (const Block& B : Blocks)
	{
		if (B.Rail != V.Rail) continue;
		const double Along = (B.S - V.S) * V.Dir;
		if (Along <= 0.0 || Along > 90.0) continue;
		const bool Coming = B.V * V.Dir < -1.0 || (std::fabs(B.V) <= 1.0 && B.Dir == -V.Dir);
		if (!Coming || !Tight(Along, 0.5)) continue;
		Allow = std::min(Allow, StopFor(Along - Sp.Length * 0.5 - 12.0, Sp.Brake));
		V.ShiftWant = std::min(V.ShiftWant, ShiftTo(0.9));
		Pulled = true;
	}
	V.YieldTo = Letting;
	if (Pulled && V.V < 0.5 && !V.Pulled)
	{
		++Checks.PulledOver;
		V.Pulled = true;
	}
	else if (!Pulled)
		V.Pulled = false;
	return Allow;
}

bool Stream::Look(uint32_t Id, BrainIn& In) const
{
	const Vehicle* Me = Find(Id);
	const Rail* R = Me ? RailOf(Me->Rail) : nullptr;
	if (!R) return false;
	In = BrainIn();
	In.Me = Me;
	In.Road = R;
	const Rail::Sample At = R->At(Me->S);
	const KindSpec& Sp = SpecOf(Me->Kind);
	In.Limit = DriveLimit(At);
	In.RoadHalf = At.Half;
	In.LaneHalf = At.OneWay != 0 ? At.Half * 0.5 : At.Half * 0.5;
	In.LaneCentre = std::fabs(LaneOffset(*R, Me->S, Me->Dir, Me->Kind));
	In.Grade = At.Grade * Me->Dir;
	In.Junction = At.Junction;
	In.BendSpeed = Me->Bend;
	// Sight: as far ahead as the road runs straight enough to see along (no bend tighter than 250 m radius), to 400 m.
	double Sight = 0.0;
	for (; Sight < 400.0; Sight += BendStep)
	{
		const Rail::Sample A = R->At(Me->S + Me->Dir * Sight);
		if (std::fabs(R->Curvature(Me->S + Me->Dir * Sight)) > 1.0 / 250.0 || A.Junction) break;
	}
	In.SightClear = Sight;
	(void)Sp;
	const double Keep = R->KeepLeft ? -1.0 : 1.0;
	const double MyLane = LaneOffset(*R, Me->S, Me->Dir, Me->Kind);
	const size_t MeI = size_t(Me - List.data());
	const bool bPlaced = Places.size() == List.size() && MeI < Places.size();
	// [stage 6, 178] (one close by: where its body is beside this one, as it is drawn, a rigid thing on its middle's
	// heading; a bus's back swings across the inside of a tight corner, and a biker beside it there was drawn inside it)
	auto Body = [&](size_t I, Near& N) {
		if (!bPlaced) return;
		const Place& Mp = Places[MeI];
		const Place& Op = Places[I];
		const double L = SpecOf(List[I].Kind).Length;
		const double Dx = Mp.X - Op.X, Dz = Mp.Z - Op.Z;
		// (only alongside, overlapping along the road: one ahead or behind is where its lane says, on a bend too)
		if (std::fabs(N.Along) > (L + SpecOf(Me->Kind).Length) * 0.5 + 0.5) return;
		if (Dx * Dx + Dz * Dz > (L * 0.5 + 6.0) * (L * 0.5 + 6.0) || std::fabs(Op.Y - Mp.Y) > 3.5) return;
		const double A = Clamp(Dx * Op.Hx + Dz * Op.Hz, -L * 0.5, L * 0.5);
		const Rail::Sample Here = R->At(Me->S);
		const double Right = (Op.X + Op.Hx * A - Here.X) * -Here.Fz + (Op.Z + Op.Hz * A - Here.Z) * Here.Fx;
		N.Across = (MyLane - Right) * Keep * Me->Dir;
	};
	for (const Vehicle& O : List)
	{
		if (&O == Me || O.Rail != Me->Rail) continue;
		Near N;
		N.Id = O.Id;
		N.Kind = O.Kind;
		N.Along = (O.S - Me->S) * Me->Dir;
		N.V = O.V * O.Dir * Me->Dir;
		N.Length = SpecOf(O.Kind).Length;
		N.Shift = O.Shift;
		N.Out = O.Out;
		N.Group = O.Group;
		N.Dir = O.Dir == Me->Dir ? 1 : -1;
		// (its middle right of the road's: its lane's line less its shift towards the crown; then off this one's lane)
		N.Across = (MyLane - (LaneOffset(*R, O.S, O.Dir, O.Kind) - Keep * O.Dir * O.Shift)) * Keep * Me->Dir;
		Body(size_t(&O - List.data()), N);
		if (O.Dir == Me->Dir && std::fabs(N.Along) < 200.0) In.Same.push_back(N);
		else if (O.Dir != Me->Dir && N.Along > -50.0 && N.Along < 400.0) In.Oncoming.push_back(N);
	}
	// [stage 6, 178] Those on other rails over the same road (a side road's rail carrying on along this one, a van gone
	// wide round a stood rider on its own rail), placed along this rail as if on it: going its way or coming at it. The
	// AI bikers rode through them in 177 ("two bikes conjoined"). Ones crossing its path are DriveBrain's (FollowOthers).
	if (bPlaced)
	{
		const Place& Mp = Places[MeI];
		for (size_t I = 0; I < List.size(); ++I)
		{
			const Vehicle& O = List[I];
			if (I == MeI || O.Rail == Me->Rail) continue;
			const Place& Op = Places[I];
			const double Dx = Op.X - Mp.X, Dz = Op.Z - Mp.Z;
			if (Dx * Dx + Dz * Dz > 400.0 * 400.0 || std::fabs(Op.Y - Mp.Y) > 3.5) continue;   // (far, or over or under it on a bridge)
			const double Way = Op.Hx * Mp.Hx + Op.Hz * Mp.Hz;
			if (std::fabs(Way) < 0.6) continue;
			double Os = 0.0, Left = 0.0;
			if (!R->Project(Op.X, Op.Z, R->At(Me->S).Half + 4.0, Os, Left, Me->S, 420.0)) continue;
			if (std::fabs(Left) > R->At(Os).Half + 1.0) continue;   // (off this road: a road of its own beside it)
			const int ODir = Way > 0.0 ? Me->Dir : -Me->Dir;
			Near N;
			N.Id = O.Id;
			N.Kind = O.Kind;
			N.Along = (Os - Me->S) * Me->Dir;
			N.V = O.V * (Way > 0.0 ? 1.0 : -1.0);
			N.Length = SpecOf(O.Kind).Length;
			// (off its own lane's centre on this rail, towards the crown: from where it is across this road)
			N.Shift = (LaneOffset(*R, Os, ODir, O.Kind) - (-Left)) * Keep * ODir;
			N.Across = (MyLane - (-Left)) * Keep * Me->Dir;
			Body(I, N);
			N.Out = O.Out;
			N.Group = O.Group;
			N.Dir = Way > 0.0 ? 1 : -1;
			if (N.Dir > 0 && std::fabs(N.Along) < 200.0) In.Same.push_back(N);
			else if (N.Dir < 0 && N.Along > -50.0 && N.Along < 400.0) In.Oncoming.push_back(N);
		}
	}
	for (const Block& B : Blocks)
	{
		if (B.Rail != Me->Rail) continue;
		Near N;
		N.Player = true;
		N.RiderId = B.RiderId;
		N.Gesture = B.Gesture;
		N.Kind = EKind::Biker;
		N.Length = 2.2;
		N.Along = (B.S - Me->S) * Me->Dir;
		N.V = B.V * Me->Dir;
		N.Dir = std::fabs(B.V) > 1.0 ? (N.V > 0.0 ? 1 : -1) : (B.Dir == 0 || B.Dir == Me->Dir ? 1 : -1);
		// (its offset right of the middle is -Left; off this vehicle's lane centre towards the crown)
		N.Shift = (MyLane - (-B.Left)) * Keep * Me->Dir;
		N.Across = N.Shift;
		if (N.Dir > 0)
		{
			if (std::fabs(N.Along) < 200.0) In.Same.push_back(N);
		}
		else if (N.Along > -50.0 && N.Along < 400.0)
			In.Oncoming.push_back(N);
	}
	return true;
}

void Stream::DriveBrain(Vehicle& V, double Dt)
{
	// The bends and the hill as the cars see them (Drive's first part), then the brain's say.
	const double Shift = V.Shift;
	const double S0 = V.S, V0 = V.V;
	V.BendT -= Dt;
	Drive(V, 0.0);   // (Dt 0: only its Bend and Climb refreshed when due)
	V.S = S0;
	V.V = V0;
	V.Shift = Shift;
	BrainIn In;
	if (!Look(V.Id, In)) return;
	In.Dt = Dt;
	BrainOut Out;
	Out.TargetV = std::min(V.Bend, V.Pace * In.Limit);
	Brains[size_t(V.Kind)](In, Out);
	const KindSpec& Sp = SpecOf(V.Kind);
	double Want = std::max(0.0, Out.TargetV);
	if (const Rail* R = RailOf(V.Rail))
	{
		Want = std::min(Want, Junctions(V, *R, Dt));
		// [stage 6, 178] and one stood or crawling across its path, or merging alongside off another rail: as the cars
		double Hold = 1e9;
		FollowOthers(V, *R, SpecOf(V.Kind).Length * 0.5, Hold);
		Want = std::min(Want, Hold);
	}
	if (V.Stopped > 0.0)
	{
		V.Stopped -= Dt;
		Want = 0.0;
		if (V.Stopped <= 0.0) V.Hazards = false;
	}
	V.V = MoveToward(V.V, Want, (Want < V.V ? Sp.Brake * 1.6 : Sp.Accel) * Dt);
	V.S += V.Dir * V.V * Dt;
	V.Shift = MoveToward(V.Shift, Out.TargetShift, ShiftRate * Dt);
	V.Out = Out.Overtaking;
	V.Overtaking = Out.Overtaking;
	V.Ind = Out.Ind;
	V.Aux = Out.Aux;
}

void Stream::Step(double Dt, const std::vector<Rider>& Riders)
{
	if (!Seeded)
	{
		Rng.seed(SeedRng);
		Seeded = true;
	}
	Gather(Riders);
	if (Host)
	{
		LastWanted = WantedNow();
		// Gone: far from every rider, off its rail, the wrong way down a one-way road; or more out than wanted (the
		// governor, the slider moved, the hour) and out of sight. Never in view if it can be helped.
		int Extra = int(List.size()) - LastWanted;
		std::vector<size_t> Far;
		for (size_t I = 0; I < List.size(); ++I) Far.push_back(I);
		std::sort(Far.begin(), Far.end(), [this](size_t A, size_t B) { return FromFocus(List[A].Rail, List[A].S) > FromFocus(List[B].Rail, List[B].S); });
		std::vector<bool> Drop(List.size(), false);
		for (size_t I : Far)
		{
			const Vehicle& V = List[I];
			if (V.Scripted) continue;
			const Rail* R = RailOf(V.Rail);
			const bool Off = !R || V.S < R->SMin() + 1.0 || V.S > R->SMax() - 1.0;
			const bool Wrong = R && R->At(V.S).OneWay != 0 && R->At(V.S).OneWay != V.Dir;
			const double From = FromFocus(V.Rail, V.S);
			const bool Seen = R && SeenAt(*R, V.S, V.Dir, V.Kind);
			const bool Stuck = V.V < 0.3 && V.Stopped <= 0.0 && R && V.ToEnd < 40.0;
			const bool SwitchedOff = (!Set.On && V.Kind != EKind::Biker) || (!Set.Bikers && V.Kind == EKind::Biker);
			const bool Must = From > Despawn || !R || SwitchedOff;
			const bool May = !Seen && ((Extra > 0 && From > 200.0) || Stuck || Wrong || Off);
			if (Must || May)
			{
				if (Seen && !SwitchedOff && From <= Despawn) ++Checks.RemovedInView;
				Drop[I] = true;
				--Extra;
			}
		}
		size_t W = 0;
		for (size_t I = 0; I < List.size(); ++I)
			if (!Drop[I]) List[W++] = List[I];
		List.resize(W);
		SpawnTimer -= Dt;
		if (SpawnTimer <= 0.0)
		{
			SpawnTimer = SpawnEvery;
			// (a few tries, so a busy road fills in a reasonable time)
			for (int Try = 0; Try < 3 && int(List.size()) < LastWanted; ++Try)
				if (SpawnOne()) break;
		}
	}
	PlaceAll();
	for (Vehicle& V : List)
	{
		V.LastV = V.V;
		if (Host)
		{
			if (V.Scripted) continue;
			if (Brains[size_t(V.Kind)]) DriveBrain(V, Dt);
			else Drive(V, Dt);
		}
		else
		{
			// A client: on at its speed, eased onto where the host says it has got to.
			V.S += V.Dir * V.V * Dt;
			if (!std::isnan(V.Target))
			{
				V.S += (V.Target - V.S) * (1.0 - std::exp(-4.0 * Dt));
				V.Target += V.Dir * V.V * Dt;
			}
		}
		V.Accel = Dt > 0.0 ? (V.V - V.LastV) / Dt : 0.0;
		V.Braking = V.Accel < -0.8 || V.V < 0.3;
	}
	CountChecks();
}

void Stream::CountChecks()
{
	Checks.Vehicles = std::max(Checks.Vehicles, int(List.size()));
	// [stage 4] two vehicles on different rails in each other's space (crossing at a junction, or the same road)
	PlaceAll();
	for (size_t I = 0; I < List.size(); ++I)
		for (size_t J = I + 1; J < List.size(); ++J)
		{
			const Vehicle& A = List[I];
			const Vehicle& B = List[J];
			if (A.Rail == B.Rail) continue;
			const double Dx = Places[J].X - Places[I].X, Dz = Places[J].Z - Places[I].Z;
			const double La = SpecOf(A.Kind).Length * 0.5, Lb = SpecOf(B.Kind).Length * 0.5;
			if (Dx * Dx + Dz * Dz > (La + Lb) * (La + Lb)) continue;
			if (std::fabs(Places[J].Y - Places[I].Y) > 3.5) continue;   // (one on a bridge over the other)
			// (in A's frame: B's middle within A's box grown by B's half width, or the other way; a long one as two halves,
			// each along the road where it is, as it is drawn with its axles on the road)
			auto Inside = [](const Place& P, double Half, double HalfW, double X, double Z, double Grow) {
				const double Ex = X - P.X, Ez = Z - P.Z;
				return std::fabs(Ex * P.Hx + Ez * P.Hz) < Half + Grow * 0.5 && std::fabs(-Ex * P.Hz + Ez * P.Hx) < HalfW + Grow * 0.5;
			};
			auto Pieces = [this](const Vehicle& V, const Place& Whole, double L, Place* Out, double* Halves) {
				if (L <= 4.0)
				{
					Out[0] = Whole;
					Halves[0] = L;
					return 1;
				}
				for (int K = 0; K < 2; ++K)
				{
					if (!PlaceAt(V, V.S + V.Dir * (K ? -L * 0.5 : L * 0.5), Out[K])) Out[K] = Whole;
					Halves[K] = L * 0.5;
				}
				return 2;
			};
			Place Ap[2], Bp[2];
			double Ah[2], Bh[2];
			const int Na = Pieces(A, Places[I], La, Ap, Ah), Nb = Pieces(B, Places[J], Lb, Bp, Bh);
			const double Wa = SpecOf(A.Kind).HalfWidth, Wb = SpecOf(B.Kind).HalfWidth;
			bool Hit = false;
			for (int Ka = 0; Ka < Na && !Hit; ++Ka)
				for (int Kb = 0; Kb < Nb && !Hit; ++Kb)
					Hit = Inside(Ap[Ka], Ah[Ka], Wa, Bp[Kb].X, Bp[Kb].Z, Wb) || Inside(Bp[Kb], Bh[Kb], Wb, Ap[Ka].X, Ap[Ka].Z, Wa);
			if (Hit)
			{
				++Checks.Collisions;
				if (Checks.Note) Checks.Note("crash", A, B);
			}
		}
	for (size_t I = 0; I < List.size(); ++I)
	{
		const Vehicle& A = List[I];
		const Rail* R = RailOf(A.Rail);
		if (!R) continue;
		const Rail::Sample At = R->At(A.S);
		if (At.OneWay != 0 && At.OneWay != A.Dir)
		{
			++Checks.WrongWay;
			if (Checks.Note) Checks.Note("wrong way", A, A);
		}
		if (A.Shift == 0.0 && std::fabs(LaneOffset(*R, A.S, A.Dir, A.Kind)) + SpecOf(A.Kind).HalfWidth > At.Half + 0.35) ++Checks.OffLane;
		for (size_t J = I + 1; J < List.size(); ++J)
		{
			const Vehicle& B = List[J];
			if (B.Rail == A.Rail && B.Dir != A.Dir && !A.Out && !B.Out && std::fabs(A.S - B.S) < (SpecOf(A.Kind).Length + SpecOf(B.Kind).Length) * 0.5)
			{
				// [stage 7] side by side coming past each other: room between them?
				const double Keep = R->KeepLeft ? -1.0 : 1.0;
				const double Ra = LaneOffset(*R, A.S, A.Dir, A.Kind) - Keep * A.Dir * A.Shift, Rb = LaneOffset(*R, B.S, B.Dir, B.Kind) - Keep * B.Dir * B.Shift;
				const double Short = SpecOf(A.Kind).HalfWidth + SpecOf(B.Kind).HalfWidth - std::fabs(Ra - Rb);
				if (Short > 0.05)
				{
					++Checks.Squeezed;
					Checks.WorstSqueeze = std::max(Checks.WorstSqueeze, Short);
					if (Checks.Note) Checks.Note("squeezed", A, B);
				}
			}
			if (B.Rail != A.Rail || B.Dir != A.Dir || A.Out || B.Out) continue;
			// [stage 6, 178] (side by side, clear of each other: a biker going by one pulled in to the verge for an oncoming one)
			if (std::fabs((LaneOffset(*R, A.S, A.Dir, A.Kind) - A.Shift * (R->KeepLeft ? -1.0 : 1.0) * A.Dir) - (LaneOffset(*R, B.S, B.Dir, B.Kind) - B.Shift * (R->KeepLeft ? -1.0 : 1.0) * B.Dir))
				> SpecOf(A.Kind).HalfWidth + SpecOf(B.Kind).HalfWidth + 0.1)
				continue;
			const double Clear = std::fabs(A.S - B.S) - (SpecOf(A.Kind).Length + SpecOf(B.Kind).Length) * 0.5;
			if (Clear < -0.05)
			{
				++Checks.Overlaps;
				Checks.WorstOverlap = std::max(Checks.WorstOverlap, -Clear);
				if (Checks.Note) Checks.Note("overlap", A, B);
			}
		}
	}
}

// ------------------------------------------------------------------------------------------------- drawing

VehicleView Stream::ViewOf(const Vehicle& V) const
{
	VehicleView Out;
	Out.Id = V.Id;
	Out.Kind = V.Kind;
	Out.V = V.V;
	Out.Accel = V.Accel;
	Out.Ind = V.Ind;
	Out.Hazards = V.Hazards;
	Out.Braking = V.Braking;
	Out.Aux = V.Aux;
	const Rail* R = RailOf(V.Rail);
	if (!R || !R->Valid()) return Out;
	const Rail::Sample At = R->At(V.S);
	const double Keep = R->KeepLeft ? -1.0 : 1.0;
	// Right of the middle the way S grows, its lane's offset less its shift towards the crown.
	const double Right = LaneOffset(*R, V.S, V.Dir, V.Kind) - Keep * V.Dir * V.Shift;
	Out.X = At.X - At.Fz * Right;
	Out.Z = At.Z + At.Fx * Right;
	Out.Y = At.Y;
	Out.Yaw = std::atan2(At.Fz * V.Dir, At.Fx * V.Dir);
	Out.Pitch = std::atan(At.Grade * V.Dir);
	const double K = R->Curvature(V.S) * V.Dir;
	Out.Lean = std::atan(V.V * V.V * K / Gravity);
	Out.Steer = Clamp(std::atan(SpecOf(V.Kind).Length * 0.6 * K), -0.6, 0.6);
	return Out;
}

void Stream::Views(std::vector<VehicleView>& Out) const
{
	Out.clear();
	for (const Vehicle& V : List) Out.push_back(ViewOf(V));
}

// ------------------------------------------------------------------------------------------------- co-op

void Stream::Pack(std::vector<float>& Out) const
{
	Out.clear();
	for (const Vehicle& V : List)
	{
		const int Flags = (V.Ind + 1) | (V.Hazards ? 4 : 0) | (V.Braking ? 8 : 0) | (V.Kerb ? 16 : 0) | (V.Out ? 32 : 0) | (int(V.Aux) << 8);
		Out.insert(Out.end(), {float(V.Rail), float(V.S), float(V.Dir), float(V.V), float(V.Id), float(int(V.Kind)), float(Flags), float(V.Shift)});
	}
}

void Stream::Unpack(const std::vector<float>& In, double Late)
{
	std::vector<uint32_t> Seen;
	for (size_t B = 0; B + Packed <= In.size(); B += Packed)
	{
		const int RailId = int(In[B]);
		const uint32_t Id = uint32_t(In[B + 4]);
		const int Ki = int(In[B + 5]);
		if (!RailOf(RailId) || Ki < 0 || Ki >= int(EKind::Count)) continue;   // (a rail not made here yet)
		Seen.push_back(Id);
		const int Flags = int(In[B + 6]);
		const double On = double(In[B + 1]) + double(In[B + 2]) * double(In[B + 3]) * Late;
		Vehicle* V = nullptr;
		for (Vehicle& O : List)
			if (O.Id == Id) V = &O;
		if (!V || V->Kind != EKind(Ki) || V->Rail != RailId)
		{
			if (V) Remove(Id);
			Vehicle N;
			N.Id = Id;
			N.Kind = EKind(Ki);
			N.Rail = RailId;
			N.S = On;
			List.push_back(N);
			V = &List.back();
		}
		V->Dir = In[B + 2] < 0.0f ? -1 : 1;
		V->V = In[B + 3];
		V->Target = On;
		if (std::fabs(V->S - On) > 25.0) V->S = On;
		V->Ind = (Flags & 3) - 1;
		V->Hazards = (Flags & 4) != 0;
		V->Braking = (Flags & 8) != 0;
		V->Kerb = (Flags & 16) != 0;
		V->Out = (Flags & 32) != 0;
		V->Aux = uint8_t((Flags >> 8) & 255);
		V->Shift = In[B + 7];
	}
	List.erase(std::remove_if(List.begin(), List.end(), [&Seen](const Vehicle& V) { return std::find(Seen.begin(), Seen.end(), V.Id) == Seen.end(); }), List.end());
}

// ------------------------------------------------------------------------------------------------- the robot rider (178)

bool AimRider(const Rail& R, double X, double Z, double Hx, double Hz, double Look, double Hint, RiderAim& Out, double Lean, double Brake)
{
	if (!R.Valid()) return false;
	double S = 0.0, Left = 0.0;
	if (!R.Project(X, Z, 25.0, S, Left, Hint, 200.0) && !R.Project(X, Z, 25.0, S, Left)) return false;
	const Rail::Sample Here = R.At(S);
	const int Dir = Hx * Here.Fx + Hz * Here.Fz >= 0.0 ? 1 : -1;
	// (a bike's place in its lane: a little left of the lane's middle on a two-lane road, clear of the edge on a narrow one;
	// one way: the nearside lane)
	const double Keep = R.KeepLeft ? -1.0 : 1.0;
	auto LaneAt = [&](double At) {
		const Rail::Sample A = R.At(At);
		const double Lane = A.OneWay != 0 ? (A.Half >= 3.0 ? A.Half * 0.5 : std::max(0.0, A.Half - 1.0))
		                                  : Clamp(A.Half * 0.5, std::min(0.6, A.Half * 0.3), std::max(0.0, A.Half - 0.8));
		return Keep * Dir * Lane;   // (right of the middle the way S grows)
	};
	const double Ahead = S + Dir * Look;
	const Rail::Sample A = R.At(Clamp(Ahead, R.SMin(), R.SMax()));
	const double Right = LaneAt(Ahead);
	Out.X = A.X - A.Fz * Right;
	Out.Z = A.Z + A.Fx * Right;
	Out.S = S;
	Out.Dir = Dir;
	Out.Right = -Left * Dir;
	Out.Lane = LaneAt(S) * Dir;
	// The bends ahead (the lane's, 90 m): each one's speed at Lean, plus what braking at Brake takes off getting to it.
	Out.Speed = 1e9;
	for (double D = 0.0; D <= 90.0; D += 3.0)
	{
		const double K = std::fabs(R.Curvature(S + Dir * D));
		if (K < 1e-4) continue;
		Out.Speed = std::min(Out.Speed, std::sqrt(9.81 * std::tan(Lean) / K + 2.0 * Brake * std::max(0.0, D - 3.0)));
	}
	return true;
}

double RiderHoldFor(const std::vector<VehicleView>& Shown, double X, double Z, double Hx, double Hz, double V, double Brake)
{
	double Most = 1e9;
	for (const VehicleView& O : Shown)
	{
		const double Dx = O.X - X, Dz = O.Z - Z;
		const double Along = Dx * Hx + Dz * Hz, Across = std::fabs(-Dx * Hz + Dz * Hx);
		if (Along <= 0.0 || Along > 120.0) continue;
		const KindSpec& So = SpecOf(O.Kind);
		if (Across > So.HalfWidth + 0.4 + 0.6) continue;   // (not in its path: a bike's half width and a little room)
		const double Ox = std::cos(O.Yaw), Oz = std::sin(O.Yaw);
		const double Same = Ox * Hx + Oz * Hz;
		if (Same < -0.3 && O.V > 1.0) continue;   // (coming the other way: the lane line keeps them apart)
		const double Theirs = std::max(0.0, O.V * Same);
		const double Gap = Along - So.Length * 0.5 - 1.0 - 6.0 - Theirs * 2.0 * 0.5;
		Most = std::min(Most, std::sqrt(Theirs * Theirs + 2.0 * Brake * std::max(0.0, Gap)));
	}
	(void)V;
	return Most;
}

// ------------------------------------------------------------------------------------------------- car paint (178)

const char* CarPaint(uint32_t Id, float Out[3])
{
	struct Paint { const char* Name; float R, G, B; int Weight; };
	static const Paint Paints[] = {
		{"mid grey", 0.12f, 0.125f, 0.13f, 9},
		{"dark grey", 0.045f, 0.047f, 0.05f, 7},
		{"black", 0.006f, 0.006f, 0.007f, 11},
		{"white", 0.8f, 0.8f, 0.78f, 11},
		{"pearl white", 0.7f, 0.68f, 0.62f, 3},
		{"silver", 0.55f, 0.56f, 0.57f, 7},
		{"navy", 0.008f, 0.018f, 0.07f, 5},
		{"bright blue", 0.03f, 0.12f, 0.45f, 6},
		{"pale blue", 0.2f, 0.32f, 0.5f, 3},
		{"red", 0.42f, 0.012f, 0.01f, 6},
		{"deep red", 0.16f, 0.006f, 0.008f, 4},
		{"racing green", 0.006f, 0.04f, 0.015f, 3},
		{"lime green", 0.2f, 0.4f, 0.05f, 1},
		{"teal", 0.01f, 0.12f, 0.12f, 2},
		{"orange", 0.6f, 0.12f, 0.008f, 3},
		{"yellow", 0.65f, 0.45f, 0.02f, 2},
		{"bronze", 0.22f, 0.12f, 0.05f, 2},
		{"beige", 0.38f, 0.32f, 0.22f, 1},
		{"purple", 0.08f, 0.02f, 0.14f, 1},
	};
	int Total = 0;
	for (const Paint& P : Paints) Total += P.Weight;
	uint32_t H = Id * 2246822519u ^ 0x5bd1e995u;
	H ^= H >> 13;
	H *= 0x85ebca6bu;
	H ^= H >> 16;
	int Roll = int(H % uint32_t(Total));
	for (const Paint& P : Paints)
	{
		Roll -= P.Weight;
		if (Roll < 0)
		{
			Out[0] = P.R;
			Out[1] = P.G;
			Out[2] = P.B;
			return P.Name;
		}
	}
	Out[0] = Paints[0].R;
	Out[1] = Paints[0].G;
	Out[2] = Paints[0].B;
	return Paints[0].Name;
}
} // namespace TorqueTraffic
