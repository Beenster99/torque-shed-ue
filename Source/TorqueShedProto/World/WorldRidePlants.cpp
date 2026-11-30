// The grass and trees on a ride's land (Ride UK stage 3: the look of the hand-built ride, made as you
// go). Tools/make_foliage.py lays Buttertubs' plants out once from its own maps; this does the same
// for any square of the world, from nothing but the cells (cover, canopy, the ground's slope and the
// roads), so every rider has the same tufts in the same places. The game draws them with Buttertubs'
// own plant and tree models (World/TorqueRideWorld: the RideUK level's kit).
#include "WorldRide.h"

#include <algorithm>
#include <cmath>

namespace TorqueWorld
{
namespace
{
const char* const KindNames[RidePlan::PlantKinds] = {
	"carpet_green", "carpet_moor", "carpet_far_green", "carpet_far_moor", "tuft_a", "tuft_b", "tussock_a", "tussock_b", "matgrass", "far_a", "far_b",
	"rush_a", "rush_b", "heather_twig_a", "heather_twig_b", "heather_a", "heather_b", "bracken",
	"ash", "sycamore", "alder", "birch", "hawthorn", "spruce", "oak", "beech", "willow", "rowan", "pine", "hazel", "holly", "larch", "hedge",
	"garden_rose", "garden_shrub", "garden_flowers", "garden_low", "garden_tree", "garden_hedge"};

enum Kind : uint16_t
{
	CarpetGreen, CarpetMoor, CarpetFarGreen, CarpetFarMoor, TuftA, TuftB, TussockA, TussockB, MatGrass, FarA, FarB, RushA, RushB,
	TwigA, TwigB, HeatherA, HeatherB, Bracken, Ash, Sycamore, Alder, Birch, Hawthorn, Spruce, Oak, Beech, Willow, Rowan, Pine, Hazel, Holly, Larch, Hedge
};

// The cover ids the baker writes (Terrain::Cover).
enum CoverId : int { CGrass = 0, CForest = 1, CCrop = 2, CShrub = 3, CBarren = 4, CUrban = 5, CSand = 6, CWetland = 7, CWater = 8, CRock = 9 };

uint32_t Mix(uint32_t H)
{
	H ^= H >> 16; H *= 0x7feb352dU; H ^= H >> 15; H *= 0x846ca68bU; H ^= H >> 16;
	return H;
}

// A number from 0 to 1, always the same for the same grid point, layer and salt.
double Hash(int64_t I, int64_t J, uint32_t Salt)
{
	const uint32_t H = Mix(static_cast<uint32_t>(I) * 73856093u ^ Mix(static_cast<uint32_t>(J) * 19349663u ^ Salt * 83492791u));
	return double(H & 0xffffffu) / double(0x1000000);
}

double Smooth(double Lo, double Hi, double V)
{
	const double T = std::fmin(1.0, std::fmax(0.0, (V - Lo) / (Hi - Lo)));
	return T * T * (3.0 - 2.0 * T);
}

// Smooth value noise, 0..1, features about Scale metres across, and three octaves of it.
double Noise(double X, double Z, double Scale, uint32_t Salt)
{
	const double U = X / Scale, V = Z / Scale;
	const double Fu = std::floor(U), Fv = std::floor(V);
	const int64_t I = static_cast<int64_t>(Fu), J = static_cast<int64_t>(Fv);
	double Tu = U - Fu, Tv = V - Fv;
	Tu = Tu * Tu * (3.0 - 2.0 * Tu);
	Tv = Tv * Tv * (3.0 - 2.0 * Tv);
	const double A = Hash(I, J, Salt), B = Hash(I + 1, J, Salt), C = Hash(I, J + 1, Salt), D = Hash(I + 1, J + 1, Salt);
	return A + (B - A) * Tu + (C - A) * Tv + (A - B - C + D) * Tu * Tv;
}

double Fbm(double X, double Z, double Scale, uint32_t Salt)
{
	return (Noise(X, Z, Scale, Salt) * 0.57 + Noise(X, Z, Scale * 0.5, Salt + 1) * 0.29 + Noise(X, Z, Scale * 0.25, Salt + 2) * 0.14);
}
} // namespace

const char* RidePlan::PlantName(int Kind)
{
	return Kind >= 0 && Kind < PlantKinds ? KindNames[Kind] : "";
}

int RidePlan::PlantStandIn(int Kind)
{
	switch (Kind)
	{
	case Oak: return Ash;
	case Beech: return Sycamore;
	case Willow: return Alder;
	case Rowan: return Birch;
	case Pine: return Spruce;
	case Hazel: return Hawthorn;
	case Holly: return Hawthorn;
	case Larch: return Spruce;
	default: return Kind;
	}
}

void RidePlan::PlantsTile(double X0, double Z0, double Size, int Cells, const RideMesh& Mesh, std::vector<RidePlant>& Out) const
{
	Out.clear();
	if (!Land || Cells < 1) return;
	const int N = Cells + 1;
	if (Mesh.Vertices() < size_t(N) * size_t(N)) return;
	const double Step = Size / Cells;
	const bool Fine = Step <= 4.5;
	if (Step > 8.5) return;

	const double Keep = std::fmin(1.0, std::fmax(0.0, GrassDensity));
	if (!(Fine && Keep > 0.0) && !(RealTrees && Land->HasTrees()) && !(Fine && RealGardens)) return;

	// The ground drawn: its height and its tilt anywhere on the square, from the mesh's own points.
	const auto GridY = [&Mesh, N](int I, int J) { return double(Mesh.Pos[(size_t(J) * N + I) * 3 + 1]); };
	const auto Surface = [&](double X, double Z, double& Y, double& Nx, double& Nz)
	{
		const double U = std::fmin(std::fmax((X - X0) / Step, 0.0), Cells - 1e-6), V = std::fmin(std::fmax((Z - Z0) / Step, 0.0), Cells - 1e-6);
		const int I = int(U), J = int(V);
		const double Tu = U - I, Tv = V - J;
		const double A = GridY(I, J), B = GridY(I + 1, J), C = GridY(I, J + 1), D = GridY(I + 1, J + 1);
		// (the same two triangles LandTile draws: A B C and B D C)
		if (Tu + Tv <= 1.0)
		{
			Y = A + (B - A) * Tu + (C - A) * Tv;
			Nx = -(B - A) / Step; Nz = -(C - A) / Step;
		}
		else
		{
			Y = D + (C - D) * (1.0 - Tu) + (B - D) * (1.0 - Tv);
			Nx = -(D - C) / Step; Nz = -(D - B) / Step;
		}
		const double Len = std::sqrt(Nx * Nx + 1.0 + Nz * Nz);
		Nx /= Len; Nz /= Len;
	};

	// How far each point of a 4 m grid over the square (and a little past it) is from the nearest
	// road's edge, from the roads' own points (no further than Reach: past that, "far").
	constexpr double Reach = 150.0, Cell = 4.0;
	const int G = int(std::ceil(Size / Cell)) + 1;
	std::vector<float> Edge(size_t(G) * G, float(Reach));
	{
		const double Bx0 = X0 - Reach, Bz0 = Z0 - Reach, Bx1 = X0 + Size + Reach, Bz1 = Z0 + Size + Reach;
		Rect Around;
		Around.X0 = Bx0; Around.Z0 = Bz0; Around.X1 = Bx1; Around.Z1 = Bz1;
		for (const int W : RoadsNear(Around, false))
		{
			const std::vector<RoadPoint>& Pts = RoadOf(W);
			for (size_t K = 0; K < Pts.size(); ++K)
			{
				const RoadPoint& P = Pts[K];
				// (the point and every 2 m on to the next: a side road's points can be far apart)
				const P2 Next = K + 1 < Pts.size() ? Pts[K + 1].At : P.At;
				if (std::fmax(P.At.X, Next.X) < Bx0 || std::fmin(P.At.X, Next.X) > Bx1 || std::fmax(P.At.Z, Next.Z) < Bz0 || std::fmin(P.At.Z, Next.Z) > Bz1) continue;
				const int Bits = std::max(1, int(std::ceil(P.At.DistanceTo(Next) / 2.0)));
				for (int Bit = 0; Bit < Bits; ++Bit)
				{
					const P2 At = P.At + (Next - P.At) * (double(Bit) / Bits);
					const int I0 = std::max(0, int(std::floor((At.X - Reach - X0) / Cell))), I1 = std::min(G - 1, int(std::ceil((At.X + Reach - X0) / Cell)));
					const int J0 = std::max(0, int(std::floor((At.Z - Reach - Z0) / Cell))), J1 = std::min(G - 1, int(std::ceil((At.Z + Reach - Z0) / Cell)));
					for (int J = J0; J <= J1; ++J)
						for (int I = I0; I <= I1; ++I)
						{
							const double D = std::hypot(X0 + I * Cell - At.X, Z0 + J * Cell - At.Z) - P.Half;
							float& E = Edge[size_t(J) * G + I];
							if (D < E) E = float(D);
						}
				}
			}
		}
	}
	const auto RoadEdge = [&](double X, double Z)
	{
		const double U = std::fmin(std::fmax((X - X0) / Cell, 0.0), G - 1.000001), V = std::fmin(std::fmax((Z - Z0) / Cell, 0.0), G - 1.000001);
		const int I = int(U), J = int(V);
		const double Tu = U - I, Tv = V - J;
		const double A = Edge[size_t(J) * G + I], B = Edge[size_t(J) * G + I + 1], C = Edge[size_t(J + 1) * G + I], D = Edge[size_t(J + 1) * G + I + 1];
		return A + (B - A) * Tu + (C - A) * Tv + (A - B - C + D) * Tu * Tv;
	};

	// Where nothing grows: in a building (and 0.6 m round it) or a wall, hedge or fence's line; no tree
	// within 3 m of a building's walls either. A metre grid over the square: bit 1 grass, bit 2 trees.
	const int Mg = int(std::ceil(Size));
	std::vector<unsigned char> Bare(size_t(Mg) * size_t(Mg), 0);
	if (Scene)
	{
		const Region& Rg = Area.Roads;
		const auto Mark = [&](double X, double Z, unsigned char Bits)
		{
			const int I = int(std::floor(X - X0)), J = int(std::floor(Z - Z0));
			if (I >= 0 && J >= 0 && I < Mg && J < Mg) Bare[size_t(J) * Mg + I] |= Bits;
		};
		const int Cx0 = int(std::floor((X0 - 40.0) / 256.0)), Cx1 = int(std::floor((X0 + Size + 40.0) / 256.0));
		const int Cz0 = int(std::floor((Z0 - 40.0) / 256.0)), Cz1 = int(std::floor((Z0 + Size + 40.0) / 256.0));
		for (int Cz = Cz0; Cz <= Cz1; ++Cz)
			for (int Cx = Cx0; Cx <= Cx1; ++Cx)
			{
				const long long Key = static_cast<long long>(Cx) * 4000037LL + static_cast<long long>(Cz);
				if (const auto It = Scene->Buildings.find(Key); It != Scene->Buildings.end())
					for (int Index : It->second)
					{
						const Building& B = Rg.Buildings[size_t(Index)];
						// (its own frame as SceneryTile draws it: x across W, z deep D, turned by Yaw)
						const double Cs = std::cos(B.Yaw), Sn = std::sin(B.Yaw), Hw = B.W * 0.5 + 3.0, Hd = B.D * 0.5 + 3.0;
						const double Span = std::sqrt(Hw * Hw + Hd * Hd);
						if (B.X + Span < X0 || B.X - Span > X0 + Size || B.Z + Span < Z0 || B.Z - Span > Z0 + Size) continue;
						for (double Z = std::floor(B.Z - Span) + 0.5; Z < B.Z + Span; Z += 1.0)
							for (double X = std::floor(B.X - Span) + 0.5; X < B.X + Span; X += 1.0)
							{
								// (back into its frame: the inverse of x' = x cos + z sin, z' = -x sin + z cos)
								const double Dx = X - B.X, Dz = Z - B.Z;
								const double Lx = std::fabs(Dx * Cs - Dz * Sn), Lz = std::fabs(Dx * Sn + Dz * Cs);
								if (Lx > Hw + 0.71 || Lz > Hd + 0.71) continue;
								const bool Grass = Lx < B.W * 0.5 + 0.6 + 0.71 && Lz < B.D * 0.5 + 0.6 + 0.71;
								Mark(X, Z, static_cast<unsigned char>(Grass ? 3 : 2));
							}
					}
				if (const auto It = Scene->Lines.find(Key); It != Scene->Lines.end())
					for (int L : It->second)
					{
						const FeatureLine& F = Rg.Scenery.Lines[size_t(L)];
						for (size_t I = 0; I + 1 < F.Line.size(); ++I)
						{
							const P2 A = F.Line[I], B = F.Line[I + 1];
							const double Len = A.DistanceTo(B);
							for (double T = 0.0; T <= Len; T += 0.5)
							{
								const P2 P = A + (B - A) * (Len > 1e-9 ? T / Len : 0.0);
								Mark(P.X, P.Z, 1);
							}
						}
					}
			}
	}
	const auto Put = [&](uint16_t What, double X, double Z, double Yaw, double Scale, double Down, bool Tilt, double Height, double Pick, bool Far)
	{
		{
			const int Bi = int(std::floor(X - X0)), Bj = int(std::floor(Z - Z0));
			if (Bi >= 0 && Bj >= 0 && Bi < Mg && Bj < Mg && (Bare[size_t(Bj) * Mg + Bi] & (Height > 0.0 ? 2 : 1)) != 0) return;
		}
		if (CircuitGroundAt(X, Z) >= 0) return;   // [circuits] (nothing grows in a gravel trap or on paved run-off)
		double Y = 0.0, Nx = 0.0, Nz = 0.0;
		Surface(X, Z, Y, Nx, Nz);
		// ([real water, beenster on 170 at Aysgarth: trees standing in the Ure] the map's canopy reaches out
		// over a river from the trees on its banks, and a tree was planted wherever it said, in the channel
		// too. Now no tree stands in a river's, a stream's or a canal's water or within a metre of its edge,
		// nor on a lake's bed.)
		if (Height > 0.0)
		{
			double WDist = 0.0, WSurf = 0.0, WHalf = 0.0, WDepth = 0.0;
			if (NearWater(X, Z, WDist, WSurf, WHalf, WDepth) && WDist < WHalf + 1.0) return;
			const double Still = StillLevel(X, Z);
			if (!std::isnan(Still) && Y < Still + 0.2) return;
		}
		// ([road edges, build 155] the PC saw a see-through dark green band along every road's edges: the
		// verge's grass mats stood on the field's 4 m grid, which lies a few centimetres under the road's
		// own grass shoulder (and 10 under its tarmac), so only their blades' tips came through it. On the
		// shoulder's flat they stand on the shoulder instead.)
		if (RoadEdge(X, Z) < 2.5)
		{
			NearOpts Opts;
			NearHit Hit;
			if (NearestOf(X, Z, Opts, Hit) && !Hit.Deck && !Hit.Bore)
			{
				const double Beyond = Hit.Dist - Hit.Half;
				if (Beyond >= 0.0 && Beyond < ShoulderFlat)
					Y = std::fmax(Y, Hit.Height + Hit.Cross - 0.012 - ShoulderDip * Beyond / ShoulderFlat);
			}
		}
		RidePlant P;
		P.Kind = What;
		P.Far = Far;
		P.X = float(X - Mesh.OriginX);
		// (sunk a little more on a slope, so an upright plant's downhill side doesn't float)
		const double Slope = std::sqrt(Nx * Nx + Nz * Nz);
		P.Y = float(Y - Down - (Tilt ? 0.0 : std::fmin(Slope, 0.7) * 0.12 * Scale * (Height > 0.0 ? 4.0 : 1.0)));
		P.Z = float(Z - Mesh.OriginZ);
		P.Yaw = float(Yaw);
		P.Scale = float(Scale);
		P.Nx = Tilt ? float(Nx) : 0.0f;
		P.Nz = Tilt ? float(Nz) : 0.0f;
		P.Height = float(Height);
		P.Pick = float(Pick);
		Out.push_back(P);
	};

	// Points on a jittered grid Spacing apart over the square; Each(X, Z, Edge, Hash) for every one
	// within Within of a road's edge. A staggered, barely jittered grid for mats laid edge to edge.
	const auto Scatter = [&](double Spacing, double Within, uint32_t Salt, double Jitter, auto&& Each)
	{
		const int64_t I0 = static_cast<int64_t>(std::ceil(X0 / Spacing)), I1 = static_cast<int64_t>(std::ceil((X0 + Size) / Spacing));
		const int64_t J0 = static_cast<int64_t>(std::ceil(Z0 / Spacing)), J1 = static_cast<int64_t>(std::ceil((Z0 + Size) / Spacing));
		for (int64_t J = J0; J < J1; ++J)
			for (int64_t I = I0; I < I1; ++I)
			{
				const double Stagger = Jitter < 1.0 ? double(J & 1) * 0.5 : 0.0;
				const double X = (double(I) + Stagger + Hash(I, J, Salt) * Jitter) * Spacing, Z = (double(J) + Hash(I, J, Salt + 101u) * Jitter) * Spacing;
				if (X < X0 || X >= X0 + Size || Z < Z0 || Z >= Z0 + Size) continue;
				double D = RoadEdge(X, Z);
				if (D > Within) continue;
				// (nothing on a railway's ballast)
				double RailDist = 0.0, RailTop = 0.0;
				int RailOn = 0;
				bool Old = false;
				if (NearRail(X, Z, RailDist, RailTop, RailOn, &Old) && !Old && RailOn != 2 && RailDist < 2.4) continue;
				if (!FerryLays.empty() && OnFerryWay(X, Z, 0.8)) continue;   // [ferries] (nothing through a slipway's tarmac)
				if (D < 1.5)
				{
					// (right by a road's edge the 4 m grid is too coarse a guide: how far from it exactly)
					NearOpts Opts;
					NearHit Hit;
					D = NearestOf(X, Z, Opts, Hit) ? std::fmin(D + 1.0, Hit.Dist - Hit.Half) : D;
				}
				Each(X, Z, D, Hash(I, J, Salt + 202u), Hash(I, J, Salt + 303u), Hash(I, J, Salt + 404u));
			}
	};

	// What the ground is like at a point: its cover, steepness, and the moor's patches.
	struct Here
	{
		int Cover = -1;
		double Slope = 0.0, Wet = 0.0, Molinia = 0.0, Heath = 0.0, Dry = 0.0, Speckle = 0.0;
		bool Ok = true;   // grass grows here (not water, sand, a town's hard ground, sheer rock)
	};
	// The cover and the moor's patches change over metres, not centimetres: worked out once on a 2 m
	// grid over the square and read back from the nearest point of it (the noise is the slow part).
	constexpr double Fg = 2.0;
	const int F = int(std::ceil(Size / Fg)) + 1;
	struct Field { int Cover = -1; float Wet = 0.0f, Molinia = 0.0f, Heath = 0.0f, Dry = 0.0f; };
	std::vector<Field> Fields(size_t(F) * F);
	for (int J = 0; J < F; ++J)
		for (int I = 0; I < F; ++I)
		{
			const double X = X0 + I * Fg, Z = Z0 + J * Fg;
			Field& Fd = Fields[size_t(J) * F + I];
			Fd.Cover = Land->Cover(X, Z);
			Fd.Molinia = float(Fbm(X, Z, 45.0, 10u));
			Fd.Heath = float(Fbm(X, Z, 30.0, 20u));
			Fd.Dry = float(Fbm(X, Z, 60.0, 30u));
			const double WetBase = Fd.Cover == CWetland ? 0.75 : Fd.Cover == CShrub ? 0.4 : 0.2;
			Fd.Wet = float(WetBase + (Fbm(X, Z, 18.0, 50u) - 0.5) * 0.6);
		}
	// [OSM stage 2 batch C] (no grass on a quarry's bare stone)
	std::vector<int> FieldsHere;
	FieldsIn(X0, Z0, Size, FieldsHere);
	bool Quarried = false;
	for (int Fi : FieldsHere) Quarried = Quarried || FieldAreas[size_t(Fi)].Kind == FieldQuarry || FieldAreas[size_t(Fi)].Kind == FieldPullOff
		|| FieldAreas[size_t(Fi)].Kind == FieldForecourt;   // [places stage 2] (nor on a pull-off)
	// (the land's shore, UV1 from LandTile: Cells + 1 squared grid points first)
	const int ShoreGrid = Mesh.Uv1.size() >= size_t(Cells + 1) * size_t(Cells + 1) * 2 ? Cells + 1 : 0;
	const double ShoreStep = Size / Cells;
	const auto Look = [&](double X, double Z)
	{
		const int I = std::min(F - 1, std::max(0, int(std::lround((X - X0) / Fg)))), J = std::min(F - 1, std::max(0, int(std::lround((Z - Z0) / Fg))));
		const Field& Fd = Fields[size_t(J) * F + I];
		Here H;
		H.Cover = Fd.Cover;
		double Y = 0.0, Nx = 0.0, Nz = 0.0;
		Surface(X, Z, Y, Nx, Nz);
		const double Ny = std::sqrt(std::fmax(0.0, 1.0 - Nx * Nx - Nz * Nz));
		H.Slope = Ny > 1e-6 ? std::sqrt(Nx * Nx + Nz * Nz) / Ny : 10.0;
		H.Molinia = Fd.Molinia;
		H.Heath = Fd.Heath;
		H.Dry = Fd.Dry;
		H.Speckle = Noise(X, Z, 3.0, 40u);
		H.Wet = std::fmin(1.0, std::fmax(0.0, double(Fd.Wet) + (H.Slope < 0.05 ? 0.1 : 0.0)));
		H.Ok = H.Cover != CWater && H.Cover != CSand && H.Cover != CRock && H.Cover != CUrban && H.Slope < 1.1;
		// ([real water, beenster on 168 at Uig: fronds of bracken all along the pier's edge into the sea] the
		// shore as the land's UV1 has it: nothing grows on a beach, on shingle or rock by the sea, nor on a
		// bank under a loch's or a river's water line; the ground there reads as sand)
		if (ShoreGrid > 0)
		{
			const int Si = std::min(Cells, std::max(0, int(std::lround((X - X0) / ShoreStep)))), Sj = std::min(Cells, std::max(0, int(std::lround((Z - Z0) / ShoreStep))));
			const size_t Sv = (size_t(Sj) * size_t(Cells + 1) + size_t(Si)) * 2;
			const double Su = double(Mesh.Uv1[Sv]);
			if (Su != 0.0)
			{
				const double Above = ShoreZero - Su, Sv1 = double(Mesh.Uv1[Sv + 1]);
				const double Sk = std::floor(Sv1 / 10.0 + 0.05);
				const double Top = Sk >= double(ShoreSand) ? (Sv1 - Sk * 10.0) * 1.3 + 1.5 : 0.4;
				if (Above < Top) { H.Ok = false; H.Cover = CSand; }
			}
		}
		if (Quarried && H.Ok)
		{
			const int Fa = FieldAt(X, Z);
			H.Ok = Fa < 0 || (FieldAreas[size_t(Fa)].Kind != FieldQuarry && FieldAreas[size_t(Fa)].Kind != FieldPullOff
				&& FieldAreas[size_t(Fa)].Kind != FieldForecourt);
		}
		return H;
	};
	const double Pi2 = 6.283185307179586;
	// (the carpet mats' reach at full size, as Tools/make_foliage.py makes them)
	constexpr double CarpetRadius = 0.95, CarpetFarRadius = 2.0;

	if (Fine && Keep > 0.0)
	{
		// The carpet: grass mats edge to edge, fine ones near the road and coarse ones further out.
		struct Band { double Spacing, Reach, Clear; uint16_t Green, Moor; uint32_t Salt; };
		for (const Band& B : {Band{1.45, 48.0, 1.1, CarpetGreen, CarpetMoor, 1000u}, Band{3.0, 140.0, 2.1, CarpetFarGreen, CarpetFarMoor, 2000u}})
			Scatter(B.Spacing, B.Reach, B.Salt, 0.25, [&](double X, double Z, double D, double H1, double H2, double H3)
			{
				if (D < B.Clear) return;
				const Here H = Look(X, Z);
				if (!(H.Ok || H.Cover == CUrban) || H.Cover == CForest) return;
				if (H.Cover == CUrban && H2 > 0.4) return;   // (gardens and greens, not the yards and lanes)
				if (H1 > Keep) return;
				const bool Moor = (Smooth(0.4, 0.6, H.Molinia + 0.3 * H.Dry - 0.15) * (D > 4.0 ? 1.0 : 0.0) + (H.Cover == CShrub ? 0.3 : 0.0)) > H2;
				const double Radius = B.Spacing < 2.0 ? CarpetRadius : CarpetFarRadius;
				Put(Moor ? B.Moor : B.Green, X, Z, H3 * Pi2, std::fmin(0.9 + 0.25 * Hash(int64_t(X * 10.0), int64_t(Z * 10.0), 7u), (D - 0.05) / Radius), 0.02, true, 0.0, 0.0, false);
			});
		// ...and a closer row along the verge, so the grass runs up to the tarmac's edge.
		Scatter(0.85, 1.5, 3000u, 0.2, [&](double X, double Z, double D, double H1, double, double H3)
		{
			if (D < 0.75 || H1 > Keep) return;
			const Here H = Look(X, Z);
			if (H.Cover == CWater || H.Cover == CRock) return;
			// ([road edges, build 155] a mat is 0.95 m round at full size: never reaching over the tarmac)
			Put(CarpetGreen, X, Z, H3 * Pi2, std::fmin(0.75 + 0.15 * H1, (D - 0.05) / CarpetRadius), 0.02, true, 0.0, 0.0, false);
		});

		// [road edges, Nov 30] (beenster on 176: "maybe add some grass plants to help blur the line") The verge's fringe:
		// small cut tufts right along the tarmac's edge, rooted from 4 cm off it to 0.5 m out, where the clumps
		// below and the mats above leave a bare band. Laid walking each road's own edge (a few candidates a metre a
		// side, so it costs next to nothing to place), in loose runs along it (a few metres of tufts, then a gap, by a
		// slow noise), thinner further out where the clumps take over. None on a bridge or in a tunnel, a town street
		// (its kerb), within 14 m of a junction's middle (its corners' tarmac is the junction's, not a road's edge), on
		// another road's tarmac, or where nothing grows. The verge's own instanced tufts, culled and drawn as every
		// other plant is.
		{
			Rect Box;
			Box.X0 = X0 - 2.0; Box.Z0 = Z0 - 2.0; Box.X1 = X0 + Size + 2.0; Box.Z1 = Z0 + Size + 2.0;
			const std::vector<int> FringeRoads = RoadsNear(Box, false);
			std::vector<P2> FringeJunctions;
			if (!FringeRoads.empty())
				for (const JunctionPlace& Jp : JunctionPlaces)
					if (Jp.At.X > Box.X0 - 16.0 && Jp.At.X < Box.X1 + 16.0 && Jp.At.Z > Box.Z0 - 16.0 && Jp.At.Z < Box.Z1 + 16.0) FringeJunctions.push_back(Jp.At);
			constexpr double FringeStep = 0.3;
			for (const int W : FringeRoads)
			{
				const std::vector<RoadPoint>& Pts = RoadOf(W);
				for (size_t K = 0; K + 1 < Pts.size(); ++K)
				{
					const RoadPoint& P = Pts[K];
					const RoadPoint& Q = Pts[K + 1];
					if (P.Bridge || P.Tunnel || Q.Bridge || Q.Tunnel) continue;
					if (W == 0 && !BuiltUp.empty() && BuiltUp[std::min(K, BuiltUp.size() - 1)] != 0) continue;
					const double Len = P.At.DistanceTo(Q.At);
					if (Len < 1e-6) continue;
					const double FringeReach = std::fmax(P.Half, Q.Half) + 1.0;
					if (std::fmax(P.At.X, Q.At.X) + FringeReach < X0 || std::fmin(P.At.X, Q.At.X) - FringeReach > X0 + Size
						|| std::fmax(P.At.Z, Q.At.Z) + FringeReach < Z0 || std::fmin(P.At.Z, Q.At.Z) - FringeReach > Z0 + Size) continue;
					const double Dx = (Q.At.X - P.At.X) / Len, Dz = (Q.At.Z - P.At.Z) / Len;
					const int64_t S0 = static_cast<int64_t>(std::ceil(P.Along / FringeStep)), S1 = static_cast<int64_t>(std::ceil(Q.Along / FringeStep));
					for (int64_t St = S0; St < S1; ++St)
						for (int Side = -1; Side <= 1; Side += 2)
						{
							const uint32_t Salt = 3500u + uint32_t(W & 0xffff) * 2u + (Side > 0 ? 1u : 0u);
							const double H1 = Hash(St, W, Salt), H2 = Hash(St, W, Salt + 101u), H3 = Hash(St, W, Salt + 202u), H4 = Hash(St, W, Salt + 303u);
							if (H1 > Keep) continue;
							const double Along = (double(St) + H4) * FringeStep;
							const double T = std::clamp((Along - P.Along) / std::fmax(1e-6, Q.Along - P.Along), 0.0, 1.0);
							const double Half = P.Half + (Q.Half - P.Half) * T;
							const double Lean = 0.04 + 0.45 * H2 * H2;   // (more of them near the tarmac than out; rooted off it, their blades reaching over)
							const double X = P.At.X + (Q.At.X - P.At.X) * T + Side * Dz * (Half + Lean), Z = P.At.Z + (Q.At.Z - P.At.Z) * T - Side * Dx * (Half + Lean);
							if (X < X0 || X >= X0 + Size || Z < Z0 || Z >= Z0 + Size) continue;
							bool AtJunction = false;
							for (const P2& J : FringeJunctions) AtJunction = AtJunction || (std::fabs(J.X - X) < 14.0 && std::fabs(J.Z - Z) < 14.0 && std::hypot(J.X - X, J.Z - Z) < 14.0);
							if (AtJunction) continue;
							// (in runs along the road, and fewer out from the edge)
							const double Run = Fbm(X, Z, 6.0, 3600u);
							if (H3 >= Smooth(0.36, 0.6, Run) * (0.9 - 0.5 * Smooth(0.2, 0.45, Lean))) continue;
							const Here H = Look(X, Z);
							if (!H.Ok || H.Cover == CForest) continue;
							if (H.Cover == CCrop && H3 > 0.7 * Smooth(0.36, 0.6, Run)) continue;
							// (rooted on no road's tarmac: this one's, nor another's where two roads meet; their blades reach over it)
							NearOpts Opts;
							NearHit Hit;
							if (!std::isnan(RoadHeight(X, Z)) || (NearestOf(X, Z, Opts, Hit) && Hit.Dist - Hit.Half < 0.02)) continue;
							const double Scale = Lean < 0.1 ? 0.3 + 0.2 * H3 : 0.36 + 0.3 * H3;   // (the ones over the tarmac's lip the smallest)
							Put(H2 < 0.5 ? TuftA : TuftB, X, Z, H4 * Pi2, Scale, 0.015, false, 0.0, 0.0, false);
						}
				}
			}
		}

		// Grass clumps, the main cover, within 58 m of a road.
		Scatter(0.6, 58.0, 4000u, 1.0, [&](double X, double Z, double D, double H1, double H2, double H3)
		{
			if (D < 0.4) return;
			const Here H = Look(X, Z);
			if (!H.Ok || H.Cover == CForest) return;
			double P = (1.0 - 0.6 * Smooth(12.0, 58.0, D)) * (0.6 + 0.4 * H.Speckle);
			P *= 1.0 - 0.7 * Smooth(0.55, 0.85, H.Wet);
			const double Heath = (H.Cover == CShrub ? 1.0 : 0.0) * Smooth(0.6, 0.72, H.Heath) * (H.Wet < 0.6 ? 1.0 : 0.0);
			P *= 1.0 - 0.75 * Heath;
			if (H.Cover == CCrop) P *= 0.6;
			if (H1 >= P * Keep) return;
			const bool Verge = D < 2.5;
			const double Mol = Smooth(0.45, 0.65, H.Molinia) * (D > 3.0 ? 1.0 : 0.0) * (H.Cover == CShrub ? 1.0 : 0.45);
			const double Mat = Smooth(0.55, 0.7, H.Dry) * (1.0 - Mol) * (D > 2.0 ? 1.0 : 0.0);
			uint16_t What = H2 < 0.5 ? TuftA : TuftB;
			if (!Verge && H2 < Mol) What = H3 < 0.5 ? TussockA : TussockB;
			else if (!Verge && H2 < Mol + Mat) What = MatGrass;
			const double Scale = (0.75 + 0.55 * Hash(int64_t(X * 10.0), int64_t(Z * 10.0), 8u)) * (Verge ? 0.7 : 1.0);   // (the verge is cut and grazed)
			Put(What, X, Z, H3 * Pi2, Scale, 0.03, false, 0.0, 0.0, false);
		});

		// Coarse clumps for the middle distance, out to 140 m.
		Scatter(2.1, 140.0, 5000u, 1.0, [&](double X, double Z, double D, double H1, double H2, double H3)
		{
			if (D < 0.8) return;
			const Here H = Look(X, Z);
			if (!H.Ok || H.Cover == CForest) return;
			if (H1 >= 0.85 * (1.0 - 0.8 * Smooth(0.6, 0.85, H.Wet)) * Keep) return;
			Put(H2 < 0.5 ? FarA : FarB, X, Z, H3 * Pi2, 0.8 + 0.5 * H2, 0.03, false, 0.0, 0.0, false);
		});

		// Soft rush where it is wet, and the odd clump anywhere, as in every Dales pasture.
		Scatter(1.4, 95.0, 6000u, 1.0, [&](double X, double Z, double D, double H1, double H2, double H3)
		{
			if (D < 1.2) return;
			const Here H = Look(X, Z);
			if (!H.Ok) return;
			if (H1 >= (Smooth(0.5, 0.8, H.Wet) * 0.9 + 0.02) * Keep) return;
			Put(H2 < 0.5 ? RushA : RushB, X, Z, H3 * Pi2, 0.75 + 0.5 * H2, 0.05, false, 0.0, 0.0, false);
		});

		// Heather in patches on the moor (shrub) and a little on rough grazing; twiggy bushes near the road.
		Scatter(0.85, 75.0, 7000u, 1.0, [&](double X, double Z, double D, double H1, double H2, double H3)
		{
			if (D < 1.5) return;
			const Here H = Look(X, Z);
			if (!H.Ok) return;
			const double Heath = ((H.Cover == CShrub ? 1.0 : 0.0) + (H.Cover == CGrass ? 0.25 : 0.0)) * Smooth(0.6, 0.7, H.Heath) * (1.0 - Smooth(0.5, 0.75, H.Wet));
			if (H1 >= Heath * Keep) return;
			const bool A = H2 < 0.6;
			const uint16_t What = D < 22.0 ? (A ? TwigA : TwigB) : (A ? HeatherA : HeatherB);
			Put(What, X, Z, H3 * Pi2, 0.75 + 0.55 * Hash(int64_t(X * 10.0), int64_t(Z * 10.0), 9u), 0.04, false, 0.0, 0.0, false);
		});

		// Bracken on the steeper, drier slopes and under the woods' edges.
		Scatter(1.1, 105.0, 8000u, 1.0, [&](double X, double Z, double D, double H1, double H2, double H3)
		{
			if (D < 2.0) return;
			const Here H = Look(X, Z);
			if (!(H.Ok || H.Cover == CForest)) return;
			const double Steep = H.Cover == CForest ? 0.5 : Smooth(0.25, 0.45, H.Slope);
			const double P = Steep * (1.0 - Smooth(0.4, 0.6, H.Wet)) * Smooth(0.4, 0.6, Fbm(X, Z, 35.0, 60u)) * 0.9;
			if (H1 >= P * Keep) return;
			Put(Bracken, X, Z, H3 * Pi2, 0.8 + 0.45 * H2, 0.03, false, 0.0, 0.0, false);
		});
	}

	// [gardens] On the towns' and villages' own grass (the map's built-up cover, not a field), 3 to 14 m from
	// a road: now and then a clump of low cover, flowers or a shrub, as on a green or a planted verge. The
	// houses' own gardens are BuildingsTile's (GardenPlants). Never within 3 m of a building (Put's bare
	// ground for anything with a height), on a car park, a yard or a forecourt.
	if (Fine && RealGardens && GardenShare > 0.0)
		Scatter(5.5, 14.0, 9000u, 1.0, [&](double X, double Z, double D, double H1, double H2, double H3)
		{
			if (D < 3.0) return;
			if (H1 >= 0.2 * std::fmin(1.0, GardenShare)) return;
			const Here H = Look(X, Z);
			if (H.Cover != CUrban || H.Slope > 0.5) return;
			const int Fa = FieldAt(X, Z);
			if (Fa >= 0 && FieldAreas[size_t(Fa)].Kind != FieldLawn && FieldAreas[size_t(Fa)].Kind != FieldPark) return;
			const uint16_t What = uint16_t(FirstGarden + (H2 < 0.45 ? 3 : H2 < 0.8 ? 2 : 1));   // (low cover, flowers, a shrub)
			const double Tall = What == FirstGarden + 1 ? 1.1 + 0.8 * H3 : 0.3 + 0.3 * H3;
			// (a clump: two or three of a kind together)
			const int Many = 1 + int(H3 * 2.99);
			for (int K = 0; K < Many; ++K)
			{
				const double A = (H2 * 7.0 + K * 2.4), R = K == 0 ? 0.0 : 0.7;
				const double Px = X + std::cos(A) * R, Pz = Z + std::sin(A) * R;
				if (Px < X0 || Px >= X0 + Size || Pz < Z0 || Pz >= Z0 + Size) continue;   // (the square's bare ground is all Put knows)
				Put(What, Px, Pz, Hash(int64_t(Px * 10.0), int64_t(Pz * 10.0), 91u) * Pi2, 1.0, 0.06, false, Tall * (0.85 + 0.3 * Hash(int64_t(Px * 10.0), int64_t(Pz * 10.0), 92u)),
					Hash(int64_t(Px * 10.0), int64_t(Pz * 10.0), 93u), false);
			}
		});

	// (the share of a region's unmapped woods that are conifer: the Forestry Commission's country figures,
	// rounded, plantations being where the conifers are)
	const auto ConiferShare = [](const char* Region)
	{
		const std::string R = Region ? Region : "";
		if (R == "highlands") return 0.7;
		if (R == "lowlands") return 0.55;
		if (R == "wales") return 0.5;
		if (R == "lakes" || R == "northumberland" || R == "ulster") return 0.45;
		if (R == "peak" || R == "dales" || R == "moors") return 0.35;
		return 0.2;
	};
	// Trees where the map's canopy says there are some, as tall as it says: broadleaved ones (ash and
	// sycamore mostly, alder in the wet, birch now and then, hawthorn where they are short) or spruce.
	if (RealTrees && Land->HasTrees())
	{
		const double Grid = Fine ? 7.0 : 14.0;
		double Conifer = -1.0;
		const int64_t Gx0 = static_cast<int64_t>(std::ceil(X0 / Grid)), Gx1 = static_cast<int64_t>(std::ceil((X0 + Size) / Grid));
		const int64_t Gz0 = static_cast<int64_t>(std::ceil(Z0 / Grid)), Gz1 = static_cast<int64_t>(std::ceil((Z0 + Size) / Grid));
		for (int64_t Gz = Gz0; Gz < Gz1; ++Gz)
			for (int64_t Gx = Gx0; Gx < Gx1; ++Gx)
			{
				const double X = (double(Gx) + Hash(Gx, Gz, 11u) * 0.8) * Grid, Z = (double(Gz) + Hash(Gx, Gz, 12u) * 0.8) * Grid;
				if (X < X0 || X >= X0 + Size || Z < Z0 || Z >= Z0 + Size) continue;
				const int Trees = Land->TreesAt(X, Z);
				if (Trees <= 0) continue;
				const double Tall = double(Trees & 31) * 2.0, Share = double((Trees >> 5) & 7) / 8.0;
				if (Tall < 3.0 || Hash(Gx, Gz, 13u) > Share * (Fine ? 0.8 : 1.0) * 1.2) continue;
				if (RoadEdge(X, Z) < 5.0) continue;
				if (!FerryLays.empty() && OnFerryWay(X, Z, 4.0)) continue;
				const int Leaf = (Trees >> 8) & 3;
				const double Roll = Hash(Gx, Gz, 14u);
				uint16_t What = Ash;
				bool Needle = Leaf == 2 || (Leaf == 3 && Roll < 0.5);
				// ([Nov 19] beenster, watching 157: "they all seem to be deciduous, the UK have many evergreen
				// trees through winter". The leaf type is OpenStreetMap's and most woods don't say, so an
				// unmapped wood was all broadleaf. Now a wood the map is silent on (a tall, thick one, not a
				// hedgerow or field tree) is conifer in stands of a few hundred metres, as the plantations are,
				// as often as in that part of the country: most of the Highlands' woods, half of Wales', a third
				// of the Peak's and the Dales'.)
				if (Leaf == 0 && Tall >= 8.0 && Share >= 0.5)
				{
					if (Conifer < 0.0) Conifer = ConiferShare(LookHere(X0 + Size * 0.5, Z0 + Size * 0.5).Name);   // (once a square)
					Needle = Fbm(X, Z, 260.0, 41u) > 0.5 + (0.5 - Conifer) * 0.45;
				}
				// (a second roll for which broadleaf or which conifer, so the first's split stays as it was)
				const double Which = Hash(Gx, Gz, 18u);
				// ([Nov 20] and larch, gold in autumn and bare in winter, among the plantations; holly in the
				// understorey and the scrub, green all year)
				if (Needle) What = Which < 0.5 ? Spruce : Which < 0.8 ? Pine : Larch;   // (the plantations' spruce, Scots pine, larch)
				else if (Tall < 6.5) What = Which < 0.55 ? Hawthorn : Which < 0.78 ? Hazel : Which < 0.9 ? Holly : Rowan;
				else
				{
					// A Dales wood: ash and sycamore, oak, some beech and birch, the odd rowan; alder and
					// willow by the becks and in the wet.
					const Here H = Look(X, Z);
					const double Wet = H.Wet + (H.Cover == CWetland ? 0.3 : 0.0);
					if (Roll < 0.1 + 0.4 * Smooth(0.45, 0.8, Wet)) What = Which < 0.7 ? Alder : Willow;
					else What = Which < 0.32 ? Ash : Which < 0.55 ? Sycamore : Which < 0.77 ? Oak : Which < 0.86 ? Beech : Which < 0.94 ? Birch : Which < 0.97 ? Holly : Rowan;
				}
				double Height = Tall * (0.8 + 0.35 * Hash(Gx, Gz, 15u));
				double Pick = Hash(Gx, Gz, 16u);
				if (!Needle && Tall >= 6.5)
				{
					// ([Nov 20, build 166] beenster: "none of them look very large or mature (an oak or ash tree is
					// huge)". A lone field or hedgerow broadleaf (a thin share of canopy) stands taller than the
					// map's cell gives it, and a broadleaf's model follows its height: young and slim when short,
					// the broad-crowned veteran (Tools/tree_models.py VETERAN) when it is over about 20 m.)
					if (Share <= 0.375) Height *= 1.1 + 0.25 * Hash(Gx, Gz, 19u);
					Pick = std::fmin(std::fmax((Height - 6.0) / 17.0 + (Pick - 0.5) * 0.3, 0.0), 0.999);
				}
				Put(What, X, Z, Hash(Gx, Gz, 17u) * Pi2, 1.0, 0.15, false, Height, Pick, !Fine);
			}
	}
	// [OSM stage 2 batch C] An orchard's fruit trees, in rows 6 m apart and 5 m along them, low and
	// spreading (drawn as the hawthorns are), a gap here and there where one has gone.
	if (RealTrees)
		for (int Fi : FieldsHere)
		{
			const FieldArea& A = FieldAreas[size_t(Fi)];
			if (A.Kind != FieldOrchard) continue;
			for (double Z = std::ceil(std::fmax(A.MinZ, Z0) / 5.0) * 5.0; Z < std::fmin(A.MaxZ, Z0 + Size); Z += 5.0)
				for (double X = std::ceil(std::fmax(A.MinX, X0) / 6.0) * 6.0; X < std::fmin(A.MaxX, X0 + Size); X += 6.0)
				{
					const int64_t Gx = static_cast<int64_t>(std::lround(X)), Gz = static_cast<int64_t>(std::lround(Z));
					if (Hash(Gx, Gz, 21u) < 0.08 || !RideShapes::InRing(A.Ring, X, Z) || RoadEdge(X, Z) < 4.0) continue;
					Put(Hawthorn, X, Z, Hash(Gx, Gz, 22u) * Pi2, 1.0, 0.15, false, 3.5 + 1.5 * Hash(Gx, Gz, 23u), Hash(Gx, Gz, 24u), !Fine);
				}
		}
}
} // namespace TorqueWorld
