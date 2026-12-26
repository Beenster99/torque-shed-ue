// [junctions, opus56] The roads' tarmac welded into one surface (beenster, Dec 23: "finally remove those niggly junctions").
// Every road is drawn as its own strip, every junction as a piece, a fan or a mouth laid between strips, and each kind of
// junction had its own rules for how those meet. Wherever the rules missed a case two sheets of tarmac lay over each other
// at two heights: a step, a lip, grass or a kerb across a mouth. Here, whatever drew them, the finished meshes of all the
// roads round a place are taken together:
//  1. one height for the tarmac everywhere (WeldTile): the sheets' own heights where only one lies, a blend where several
//     do, and the difference let out smoothly into the roads around (a gradient-domain blend, as pictures are stitched
//     without a seam), the ride's road and whole junctions giving least, side roads most;
//  2. every bit of tarmac covered by a sheet that comes before it cut away, so exactly one is left at every point, and
//     grass, kerbs and pavement cut away wherever any tarmac lies;
//  3. what is left re-cut on the height's own 1 m grid and set to it, paint and all, so the seams between two roads'
//     meshes are one line at one height; the land kept under it (WeldGround).
// Road pieces are welded as they are made (RoadPiece), each on its own, on any thread: a tile's heights come only from the
// unwelded pieces round it, so two pieces either side of a seam agree without knowing of each other. Decks and bores
// over or under another road (over WeldStorey apart in height) are left alone.
#include "WorldRide.h"
#include "WorldRoadLine.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <list>
#include <map>
#include <mutex>
#include <tuple>
#include <unordered_map>
#include <unordered_set>

namespace TorqueWorld
{
namespace
{
#if defined(_MSC_VER)
const bool WeldOff = false, CornersOld = false;
#else
const bool WeldOff = std::getenv("WELD_OFF") != nullptr;   // (the cloud checker can compare without it; never in the game)
const bool CornersOld = std::getenv("WELD_CORNERSOLD") != nullptr;
#endif

constexpr double WeldStep = 0.5;       // the solve's grid (m); every second point is the mesh's lattice
constexpr double WeldLattice = 1.0;
constexpr int WeldSize = 32;           // a tile (m)
constexpr double WeldPad = 13.0;       // the solve's margin round a tile (m): a difference past it has faded
constexpr double WeldSteepest = 0.35;  // no welded tarmac rises faster than this along the grid
constexpr double WeldBank = 1.0;      // roads side by side, not touching, further apart than this in height have a bank between them
constexpr double WeldStorey = 4.5;     // sheets further apart than this in height are two storeys, not one surface
constexpr double WeldDeck = 3.6;       // (by a bridge or a tunnel: this far)
constexpr double PaintTuck = 0.35;    // paint runs on this far over another road's edge: a give-way line along it kept whole
constexpr double WeldTuck = 0.02;      // a cut sheet runs on this far under the one that cuts it, so no hairline shows
constexpr double WeldCell = 4.0;       // the triangles' own finding grid (m)

// (while a raw piece is being made: the land as the roads alone cut it, or making it would ask for itself)
thread_local int WeldRawDepth = 0;
struct RawScope
{
	RawScope() { ++WeldRawDepth; }
	~RawScope() { --WeldRawDepth; }
};

enum class ELook { Base, Soft, Line, Other };

bool Like(const float* C, float R, float G, float B)
{
	return std::fabs(C[0] - R) < 0.004f && std::fabs(C[1] - G) < 0.004f && std::fabs(C[2] - B) < 0.004f;
}
// (on the line between two of the road's key colours: a fade's middle)
bool Fading(const float* C, const float (&A)[3], const float (&B)[3])
{
	double Dot = 0.0, Len = 0.0;
	for (int K = 0; K < 3; ++K) { Dot += double(C[K] - A[K]) * double(B[K] - A[K]); Len += double(B[K] - A[K]) * double(B[K] - A[K]); }
	const double T = Dot / Len;
	if (T < -0.02 || T > 1.02) return false;
	for (int K = 0; K < 3; ++K)
		if (std::fabs(double(C[K]) - double(A[K]) - T * double(B[K] - A[K])) > 0.003) return false;
	return true;
}
// What a bit of a road's mesh is, by its colour (the keys M_RideRoad draws by).
ELook LookOf(const float* C)
{
	static constexpr float Tar[3] = {0.022f, 0.022f, 0.025f}, Grit[3] = {0.095f, 0.088f, 0.07f}, Verge[3] = {0.072f, 0.078f, 0.045f}, Grass[3] = {0.10f, 0.16f, 0.03f};
	if (Like(C, 0.038f, 0.037f, 0.036f)) return ELook::Line;   // (an old patch, on top on purpose)
	if (Like(C, 0.022f, 0.022f, 0.025f) || Like(C, 0.010f, 0.010f, 0.011f) || Like(C, 0.09f, 0.095f, 0.11f)) return ELook::Base;
	if (Fading(C, Verge, Grass)) return ELook::Soft;
	if (Like(C, 0.16f, 0.16f, 0.15f) || Like(C, 0.12f, 0.118f, 0.11f)) return ELook::Soft;   // (kerb, pavement)
	if (Fading(C, Tar, Grit)) return ELook::Base;
	if (Like(C, 0.83f, 0.83f, 0.75f) || Like(C, 0.78f, 0.52f, 0.03f) || Like(C, 0.55f, 0.04f, 0.03f) || Like(C, 0.06f, 0.062f, 0.085f)) return ELook::Line;
	return ELook::Other;
}

struct BaseTri
{
	double X[3], Z[3], Y[3];
	bool Rim[3] = {false, false, false};   // the edge from K to K+1 is the sheet's own edge
	int Part = 0;
	int Kind = 0;   // its surface: SurfaceKeys
};
// (the surfaces a road piece is drawn in, by M_RideRoad's keys: tarmac, a circuit's, setts, gravel)
constexpr float SurfaceKeys[4][3] = {{0.022f, 0.022f, 0.025f}, {0.010f, 0.010f, 0.011f}, {0.09f, 0.095f, 0.11f}, {0.095f, 0.088f, 0.07f}};
int SurfaceOf(const float* C) { return Like(C, 0.010f, 0.010f, 0.011f) ? 1 : Like(C, 0.09f, 0.095f, 0.11f) ? 2 : C[0] > 0.05f ? 3 : 0; }

long long CellKey(long long I, long long J) { return I * 4000037LL + J; }
} // namespace

// One road piece's tarmac before welding, by the sheets it is made of.
struct RidePlan::WeldRaw
{
	std::vector<BaseTri> Tris;
	std::vector<long long> Parts;   // each sheet's id (WeldPart)
	std::vector<double> Gives;      // how stiff it is: a stiff sheet keeps its height, the rest come to it
	std::vector<double> Rank;       // which comes first (the lowest covers the rest)
	std::vector<std::array<float, 2>> Paved;   // where its pavements lie (the middle of each of their triangles)
	double X0 = 1e18, Z0 = 1e18, X1 = -1e18, Z1 = -1e18;
};

struct RidePlan::WeldTile
{
	// The lattice (WeldSize + 1 points a side): the welded height; what the tarmac is raised by; how much the one height
	// takes the place of each sheet's own (S: 1 where several lie or a corner is filled, 0 where a road lies alone, which
	// only rises by D); whether tarmac lies there; its slope. Fine: by 2 m block, one the lattice's own 1 m squares cut
	// (the rest are cut on 2 m, their points between set straight between the corners: a third of the triangles).
	bool Any = false;     // (some of it applies)
	bool Two = false;     // (more than one sheet lies here: cut, whether or not the heights differ)
	std::vector<float> H, D, S, Gx, Gz;
	std::vector<char> On, Fine;
	std::vector<std::shared_ptr<const WeldRaw>> Round;   // the pieces whose tarmac reaches it
	// The corners between its roads rounded (FillCorners): their tarmac, and the verge round it (Verge: three corners,
	// Lift: how far out each is on grass, 0 the tarmac's edge, 1 the ground, or how high it stands on a kerb), and the road piece they are drawn with.
	std::vector<BaseTri> Fill;
	struct Out3 { double X[3], Z[3], Y[3], Ex[3], Ez[3], Lift[3]; int Look = 0; };   // (E, Y: the edge it goes out from, unwelded; Look: 0 grass, 1 kerb, 2 pavement)
	std::vector<Out3> Verge;
	double Apart = WeldStorey;      // sheets further apart than this here are two storeys
	long long FillKey = 0, Owner = -1;
};

namespace
{
// Whether a triangle's box, 2.5 m bigger, reaches a tile: the tiles a piece is welded by.
bool WeldTouches(const BaseTri& B, int Ti, int Tj)
{
	return std::max({B.X[0], B.X[1], B.X[2]}) + 2.5 >= double(Ti) * WeldSize && std::min({B.X[0], B.X[1], B.X[2]}) - 2.5 < double(Ti + 1) * WeldSize
		&& std::max({B.Z[0], B.Z[1], B.Z[2]}) + 2.5 >= double(Tj) * WeldSize && std::min({B.Z[0], B.Z[1], B.Z[2]}) - 2.5 < double(Tj + 1) * WeldSize;
}
// (std::hypot guards against overflow, at four times the cost)
inline double Length2(double X, double Z) { return std::sqrt(X * X + Z * Z); }
double ToSeg(double Px, double Pz, double Ax, double Az, double Bx, double Bz)
{
	const double Dx = Bx - Ax, Dz = Bz - Az, L2 = Dx * Dx + Dz * Dz;
	const double T = L2 > 1e-12 ? std::clamp(((Px - Ax) * Dx + (Pz - Az) * Dz) / L2, 0.0, 1.0) : 0.0;
	return Length2(Px - Ax - T * Dx, Pz - Az - T * Dz);
}
double ToTri(double Px, double Pz, const BaseTri& B)
{
	bool In = true;
	for (int K = 0; K < 3 && In; ++K)
		In = (B.X[(K + 1) % 3] - B.X[K]) * (Pz - B.Z[K]) - (B.Z[(K + 1) % 3] - B.Z[K]) * (Px - B.X[K]) >= -1e-9;
	if (In) return 0.0;
	return std::fmin(ToSeg(Px, Pz, B.X[0], B.Z[0], B.X[1], B.Z[1]), std::fmin(ToSeg(Px, Pz, B.X[1], B.Z[1], B.X[2], B.Z[2]), ToSeg(Px, Pz, B.X[2], B.Z[2], B.X[0], B.Z[0])));
}
// How far each point of an N by N grid is from the nearest of some things, each point trying its neighbours' nearest
// (two sweeps down and two back), those within Most: D and What set at the points beside them to start with.
template <class T, class F>
void Spread(int N, std::vector<float>& D, std::vector<T>& What, const T& None, float Most, const F& DistOf)
{
	const auto Try = [&](int I, int J, int Di, int Dj)
	{
		if (I + Di < 0 || J + Dj < 0 || I + Di >= N || J + Dj >= N) return;
		const size_t C = size_t(J) * N + size_t(I), Q = size_t(J + Dj) * N + size_t(I + Di);
		if (D[Q] > Most || D[C] <= 0.0f || What[Q] == None || What[Q] == What[C]) return;   // (no further than Most from it)
		const float Dq = float(DistOf(I, J, What[Q]));
		if (Dq < D[C]) { D[C] = Dq; What[C] = What[Q]; }
	};
	for (int Pass = 0; Pass < 2; ++Pass)
	{
		for (int J = 0; J < N; ++J) for (int I = 0; I < N; ++I) { Try(I, J, -1, 0); Try(I, J, 0, -1); Try(I, J, -1, -1); Try(I, J, 1, -1); }
		for (int J = N - 1; J >= 0; --J) for (int I = N - 1; I >= 0; --I) { Try(I, J, 1, 0); Try(I, J, 0, 1); Try(I, J, 1, 1); Try(I, J, -1, 1); }
	}
}
} // namespace

struct RidePlan::WeldStore
{
	std::mutex Lock;
	struct RawSlot { std::shared_ptr<const WeldRaw> Raw; std::list<long long>::iterator Age; };
	std::unordered_map<long long, RawSlot> Raws;
	std::list<long long> RawAge;
	struct TileSlot { std::shared_ptr<const WeldTile> Tile; std::list<long long>::iterator Age; };
	std::unordered_map<long long, TileSlot> Tiles;
	std::list<long long> TileAge;
	static constexpr size_t MostRaws = 1500, MostTiles = 6000;
};

void RidePlan::MakeWeldStore() { Weld = std::make_shared<WeldStore>(); }

// A made piece's tarmac, sorted into sheets.
void RidePlan::WeldRawOf(const RideMesh& M, WeldRaw& Raw) const
{
	std::unordered_map<long long, int> PartOf;
	size_t At = 0;
	long long Id = 0;
	std::unordered_map<unsigned long long, int> Edges;
	const auto PointKey = [](double X, double Z) { return static_cast<unsigned long long>(static_cast<long long>(std::llround(X * 200.0))) * 73856093ULL ^ static_cast<unsigned long long>(static_cast<long long>(std::llround(Z * 200.0))) * 19349663ULL; };
	for (size_t T = 0; T + 2 < M.Idx.size(); T += 3)
	{
		while (At < M.Parts.size() && M.Parts[At].first <= T) Id = M.Parts[At++].second;
		const float* C = &M.Col[size_t(M.Idx[T]) * 3];
		if (LookOf(C) != ELook::Base)
		{
			if (Like(C, 0.12f, 0.118f, 0.11f))
				Raw.Paved.push_back({float(M.OriginX + (double(M.Pos[size_t(M.Idx[T]) * 3]) + double(M.Pos[size_t(M.Idx[T + 1]) * 3]) + double(M.Pos[size_t(M.Idx[T + 2]) * 3])) / 3.0),
					float(M.OriginZ + (double(M.Pos[size_t(M.Idx[T]) * 3 + 2]) + double(M.Pos[size_t(M.Idx[T + 1]) * 3 + 2]) + double(M.Pos[size_t(M.Idx[T + 2]) * 3 + 2])) / 3.0)});
			continue;
		}
		BaseTri B;
		B.Kind = SurfaceOf(C);
		for (int K = 0; K < 3; ++K)
		{
			const size_t V = size_t(M.Idx[T + size_t(K)]) * 3;
			B.X[K] = M.OriginX + double(M.Pos[V]); B.Y[K] = double(M.Pos[V + 1]); B.Z[K] = M.OriginZ + double(M.Pos[V + 2]);
		}
		const double Area2 = (B.X[1] - B.X[0]) * (B.Z[2] - B.Z[0]) - (B.X[2] - B.X[0]) * (B.Z[1] - B.Z[0]);
		if (std::fabs(Area2) < 1e-5) continue;
		if (Area2 < 0.0) { std::swap(B.X[1], B.X[2]); std::swap(B.Y[1], B.Y[2]); std::swap(B.Z[1], B.Z[2]); }
		const auto It = PartOf.find(Id);
		if (It == PartOf.end())
		{
			B.Part = int(Raw.Parts.size());
			PartOf[Id] = B.Part;
			Raw.Parts.push_back(Id);
			double Gives = 1.0, Rank = 0.0;
			WeldRankOf(Id, Gives, Rank);
			Raw.Gives.push_back(Gives);
			Raw.Rank.push_back(Rank);
		}
		else B.Part = It->second;
		for (int K = 0; K < 3; ++K)
		{
			Raw.X0 = std::fmin(Raw.X0, B.X[K]); Raw.X1 = std::fmax(Raw.X1, B.X[K]);
			Raw.Z0 = std::fmin(Raw.Z0, B.Z[K]); Raw.Z1 = std::fmax(Raw.Z1, B.Z[K]);
			const unsigned long long A = PointKey(B.X[K], B.Z[K]), E = PointKey(B.X[(K + 1) % 3], B.Z[(K + 1) % 3]);
			++Edges[(A ^ E) * 31ULL + (A + E) + static_cast<unsigned long long>(B.Part)];
		}
		Raw.Tris.push_back(B);
	}
	for (BaseTri& B : Raw.Tris)
		for (int K = 0; K < 3; ++K)
		{
			const unsigned long long A = PointKey(B.X[K], B.Z[K]), E = PointKey(B.X[(K + 1) % 3], B.Z[(K + 1) % 3]);
			B.Rim[K] = Edges[(A ^ E) * 31ULL + (A + E) + static_cast<unsigned long long>(B.Part)] == 1;
		}
}

// Which sheet comes first where two lie over each other, and how little it gives: a junction built whole, the ride's
// road, then the wider road and the first laid, then the mouths, the old fans, and last the pull-offs and forecourts.
void RidePlan::WeldRankOf(long long Part, double& Gives, double& Rank) const
{
	const int Kind = int(Part & 7);
	const int Which = int(Part >> 3);
	const auto HalfOf = [this](int W) { const std::vector<RoadPoint>& Pts = RoadOf(W); return Pts.empty() ? 2.0 : Pts[Pts.size() / 2].Half; };
	if (Kind == WeldWhole) { Rank = 0.0; Gives = 8.0; }
	else if (Kind == WeldStrip && Which == 0) { Rank = 1.0; Gives = 10.0; }
	else if (Kind == WeldStrip)
	{
		const SideRoad* Sd = SideOf(Which);
		const double Half = HalfOf(Which);
		const bool Loose = Sd != nullptr && (Sd->Gravel || Sd->Track);
		Rank = 100.0 - std::floor(Half * 4.0) + (Loose ? 40.0 : 0.0);
		Gives = Loose ? 0.5 : 0.6 * Half;
	}
	else if (Kind == WeldMouth) { Rank = 200.0; Gives = 0.3; }
	else if (Kind == WeldKnot) { Rank = 300.0; Gives = 0.2; }
	else if (Kind == WeldFill) { Rank = 500.0; Gives = 0.1; }
	else { Rank = 400.0; Gives = 0.2; }
}

std::shared_ptr<const RidePlan::WeldRaw> RidePlan::WeldRawAt(int Which, int Chunk) const
{
	const long long Key = static_cast<long long>(Which) * 4096 + Chunk;
	{
		std::lock_guard<std::mutex> Hold(Weld->Lock);
		const auto It = Weld->Raws.find(Key);
		if (It != Weld->Raws.end()) { Weld->RawAge.splice(Weld->RawAge.begin(), Weld->RawAge, It->second.Age); return It->second.Raw; }
	}
	RideMesh M;
	RoadPieceRaw(Which, Chunk * WeldPoints, std::min(Chunk * WeldPoints + WeldPoints, int(RoadOf(Which).size()) - 1), M);
	const std::shared_ptr<WeldRaw> Made = std::make_shared<WeldRaw>();
	WeldRawOf(M, *Made);
	return WeldKeep(Key, Made);
}

std::shared_ptr<const RidePlan::WeldRaw> RidePlan::WeldKeep(long long Key, const std::shared_ptr<const WeldRaw>& Made) const
{
	std::lock_guard<std::mutex> Hold(Weld->Lock);
	const auto It = Weld->Raws.find(Key);
	if (It != Weld->Raws.end()) return It->second.Raw;
	Weld->RawAge.push_front(Key);
	Weld->Raws[Key] = {Made, Weld->RawAge.begin()};
	while (Weld->Raws.size() > WeldStore::MostRaws) { Weld->Raws.erase(Weld->RawAge.back()); Weld->RawAge.pop_back(); }
	return Made;
}

std::shared_ptr<const RidePlan::WeldTile> RidePlan::WeldTileAt(int Ti, int Tj, bool Make) const
{
	const long long Key = CellKey(Ti, Tj);
	{
		std::lock_guard<std::mutex> Hold(Weld->Lock);
		const auto It = Weld->Tiles.find(Key);
		if (It != Weld->Tiles.end()) { Weld->TileAge.splice(Weld->TileAge.begin(), Weld->TileAge, It->second.Age); return It->second.Tile; }
	}
	if (!Make) return nullptr;
	const std::shared_ptr<WeldTile> Made = std::make_shared<WeldTile>();
#if !defined(_MSC_VER)
	const auto T0 = std::chrono::steady_clock::now();
#endif
	SolveWeldTile(Ti, Tj, *Made);
#if !defined(_MSC_VER)
	if (std::getenv("WELD_DBG") != nullptr) std::printf("weld solve %d %d: %.1f ms, %s\n", Ti, Tj, std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - T0).count(), Made->H.empty() ? "nothing" : "welded");
#endif
	std::lock_guard<std::mutex> Hold(Weld->Lock);
	const auto It = Weld->Tiles.find(Key);
	if (It != Weld->Tiles.end()) return It->second.Tile;
	Weld->TileAge.push_front(Key);
	Weld->Tiles[Key] = {Made, Weld->TileAge.begin()};
	while (Weld->Tiles.size() > WeldStore::MostTiles) { Weld->Tiles.erase(Weld->TileAge.back()); Weld->TileAge.pop_back(); }
	return Made;
}

void RidePlan::SolveWeldTile(int Ti, int Tj, WeldTile& Out) const
{
	const double X0 = double(Ti) * WeldSize - WeldPad, Z0 = double(Tj) * WeldSize - WeldPad;
	const int N = int(std::lround((WeldSize + 2.0 * WeldPad) / WeldStep)) + 1;
	const double X1 = X0 + (N - 1) * WeldStep, Z1 = Z0 + (N - 1) * WeldStep;
	Rect Box;
	Box.X0 = X0 - 24.0; Box.Z0 = Z0 - 24.0; Box.X1 = X1 + 24.0; Box.Z1 = Z1 + 24.0;
	LayBlocks(Box);
	// The pieces that may reach it: every road's with a point near, and those that draw a whole junction over it.
	std::vector<std::pair<int, int>> Pieces;
	const std::vector<int> Roads = RoadsNear(Box, false);
	int Near = 0;
	for (int W : Roads)
	{
		const std::vector<RoadPoint>& Pts = RoadOf(W);
		bool Lies = false;
		for (int C = 0; C * WeldPoints < int(Pts.size()) - 1; ++C)
		{
			bool Close = false;
			for (int I = C * WeldPoints; I <= std::min((C + 1) * WeldPoints, int(Pts.size()) - 1) ; ++I)
			{
				if (Close && Out.Apart < WeldStorey) break;
				const P2& P = Pts[size_t(I)].At;
				if ((Pts[size_t(I)].Bridge || Pts[size_t(I)].Tunnel) && P.X > X0 && P.X < X1 && P.Z > Z0 && P.Z < Z1) Out.Apart = WeldDeck;
				Close = Close || (P.X > X0 - 20.0 && P.X < X1 + 20.0 && P.Z > Z0 - 20.0 && P.Z < Z1 + 20.0);
			}
			if (Close) Pieces.emplace_back(W, C);
			Lies = Lies || Close;
		}
		Near += Lies ? 1 : 0;
	}
	const auto OwnerPiece = [&](int Ji)
	{
		const WholePlan& W = WholeOf[size_t(Ji)];
		if (!W.Ok || JunctionPlaces[size_t(Ji)].At.DistanceTo(P2((X0 + X1) * 0.5, (Z0 + Z1) * 0.5)) > W.Reach + 60.0) return;
		const std::vector<RoadPoint>& Pts = RoadOf(W.Owner);
		if (Pts.size() < 2) return;
		int Index = W.OwnerEnd == 0 ? 0 : int(Pts.size()) - 1;
		if (W.Owner == 0) while (Index > 0 && Pts[size_t(Index)].Along > W.Hide[0]) --Index;
		if (W.Owner == 0 && Pts[0].Along <= W.Hide[0]) { Index = 0; while (Index + 1 < int(Pts.size()) && Pts[size_t(Index) + 1].Along <= W.Hide[0]) ++Index; }
		Pieces.emplace_back(W.Owner, std::min(Index, int(Pts.size()) - 2) / WeldPoints);
	};
	for (long long Cx = static_cast<long long>(std::floor(X0 / 64.0)); Cx <= static_cast<long long>(std::floor(X1 / 64.0)); ++Cx)
		for (long long Cz = static_cast<long long>(std::floor(Z0 / 64.0)); Cz <= static_cast<long long>(std::floor(Z1 / 64.0)); ++Cz)
		{
			const auto It = WholeCells.find(CellKey(Cx, Cz));
			if (It != WholeCells.end()) for (int Ji : It->second) OwnerPiece(Ji);
		}
	if (Near < 2) return;   // (one road alone: nothing to weld)
	std::sort(Pieces.begin(), Pieces.end());
	Pieces.erase(std::unique(Pieces.begin(), Pieces.end()), Pieces.end());
	// Every sheet's height on the grid.
	struct Sheet { long long Id = 0; double Gives = 1.0; std::vector<int> At; std::vector<float> H, Gx, Gz, Edge; };
	std::vector<Sheet> Sheets;
	std::unordered_map<long long, size_t> SheetOf;
	std::vector<int> Slot(size_t(N) * N, -1);
	std::vector<std::vector<const BaseTri*>> Of;
	std::vector<const BaseTri*> Under(size_t(N) * N, nullptr);   // (a sheet's triangle at each point, for how far off the tarmac is)
	for (const std::pair<int, int>& P : Pieces)
	{
		const std::shared_ptr<const WeldRaw> Raw = WeldRawAt(P.first, P.second);
		if (Raw->Tris.empty() || Raw->X1 < X0 || Raw->X0 > X1 || Raw->Z1 < Z0 || Raw->Z0 > Z1) continue;
		if (Raw->X1 > X0 + WeldPad - 1.5 && Raw->X0 < X1 - WeldPad + 1.5 && Raw->Z1 > Z0 + WeldPad - 1.5 && Raw->Z0 < Z1 - WeldPad + 1.5) Out.Round.push_back(Raw);
		for (const BaseTri& B : Raw->Tris)
		{
			if (std::max({B.X[0], B.X[1], B.X[2]}) < X0 || std::min({B.X[0], B.X[1], B.X[2]}) > X1 || std::max({B.Z[0], B.Z[1], B.Z[2]}) < Z0 || std::min({B.Z[0], B.Z[1], B.Z[2]}) > Z1) continue;
			const long long Id = Raw->Parts[size_t(B.Part)];
			auto It = SheetOf.find(Id);
			if (It == SheetOf.end())
			{
				It = SheetOf.emplace(Id, Sheets.size()).first;
				Sheet S;
				S.Id = Id;
				S.Gives = Raw->Gives[size_t(B.Part)];
				Sheets.push_back(S);
				Of.emplace_back();
			}
			Of[It->second].push_back(&B);
			if (Out.Owner < 0 && WeldTouches(B, Ti, Tj)) Out.Owner = static_cast<long long>(P.first) * 4096 + P.second;
		}
	}
	// Roads left undrawn between two pieces (a short road inside a junction, cut away by both): their own strips there
	// again, as sheets that give way to any other, their tarmac drawn with the corners (Missed: how far in from its edge).
	const size_t Nn0 = size_t(N) * N;
	std::vector<float> Missed(Nn0, -9.0f);
	std::vector<std::vector<BaseTri>> Laid;
	bool Misses = false;
	if (Sheets.size() >= 2 && !CornersOld)
	{
		std::vector<char> Has(Nn0, 0);
		for (size_t K = 0; K < Of.size(); ++K)
			for (const BaseTri* B : Of[K])
			{
				const int I0 = std::max(0, int(std::floor((std::min({B->X[0], B->X[1], B->X[2]}) - X0) / WeldStep))), I1 = std::min(N - 1, int(std::ceil((std::max({B->X[0], B->X[1], B->X[2]}) - X0) / WeldStep)));
				const int J0 = std::max(0, int(std::floor((std::min({B->Z[0], B->Z[1], B->Z[2]}) - Z0) / WeldStep))), J1 = std::min(N - 1, int(std::ceil((std::max({B->Z[0], B->Z[1], B->Z[2]}) - Z0) / WeldStep)));
				for (int J = J0; J <= J1; ++J)
					for (int I = I0; I <= I1; ++I)
						if (Has[size_t(J) * N + size_t(I)] == 0 && ToTri(X0 + I * WeldStep, Z0 + J * WeldStep, *B) < 0.36) Has[size_t(J) * N + size_t(I)] = 1;
			}
		// (not where another road's pavement lies: a lane running into a street beside it, its last metres on the kerb)
		for (const std::shared_ptr<const WeldRaw>& R : Out.Round)
			for (const std::array<float, 2>& Pv : R->Paved)
			{
				const int Ci = int(std::lround((double(Pv[0]) - X0) / WeldStep)), Cj = int(std::lround((double(Pv[1]) - Z0) / WeldStep));
				for (int J = std::max(0, Cj - 3); J <= std::min(N - 1, Cj + 3); ++J)
					for (int I = std::max(0, Ci - 3); I <= std::min(N - 1, Ci + 3); ++I) Has[size_t(J) * N + size_t(I)] = 1;
			}
		for (int W : Roads)
		{
			const std::vector<RoadPoint>& Pts = RoadOf(W);
			const SideRoad* Sd = SideOf(W);
			if (W == 0 || Sd == nullptr || Pts.size() < 2) continue;
			// (a roundabout's own stretch of road is drawn as the roundabout, its laid line cutting across the island)
			bool OfRing = false;
			for (size_t Rg = 0; Rg < RoadRings.size() && !OfRing; ++Rg)
				if (RoadRings[Rg].Mid.DistanceTo(P2((X0 + X1) * 0.5, (Z0 + Z1) * 0.5)) < RoadRings[Rg].Radius + 90.0)
					OfRing = std::find(RoadRings[Rg].Edges.begin(), RoadRings[Rg].Edges.end(), Sd->Edge) != RoadRings[Rg].Edges.end();
			if (OfRing) continue;
			for (size_t K = 0; K + 1 < Pts.size(); ++K)
			{
				const RoadPoint& A = Pts[K];
				const RoadPoint& B = Pts[K + 1];
				if (A.Bridge || B.Bridge || A.Tunnel || B.Tunnel) continue;
				if (std::max(A.At.X, B.At.X) < X0 || std::min(A.At.X, B.At.X) > X1 || std::max(A.At.Z, B.At.Z) < Z0 || std::min(A.At.Z, B.At.Z) > Z1) continue;
				const double Long = A.At.DistanceTo(B.At);
				if (Long < 1e-6) continue;
				const P2 Dir = (B.At - A.At) * (1.0 / Long), Right(-Dir.Z, Dir.X);
				double T0 = -1.0;
				const int Steps = std::max(1, int(std::ceil(Long / 0.5)));
				for (int S = 0; S <= Steps; ++S)
				{
					const double T = Long * S / Steps;
					const P2 P = A.At + Dir * T;
					const int I = int(std::lround((P.X - X0) / WeldStep)), J = int(std::lround((P.Z - Z0) / WeldStep));
					const bool Bare = I >= 0 && J >= 0 && I < N && J < N && Has[size_t(J) * N + size_t(I)] == 0;
					if (Bare && T0 < 0.0) T0 = T;
					if (T0 < 0.0 || (Bare && S < Steps)) continue;
					// (a bare stretch, T0 to T: its strip, 1.2 m on at each end under what it meets)
					const double Ta = T0 - 1.2, Tb = T + 1.2;
					T0 = -1.0;
					const double Half = std::fmax(1.2, std::fmin(A.Half, B.Half));
					const auto High1 = [&](double At) { return A.Height + (B.Height - A.Height) * At / Long; };
					const P2 Ca = A.At + Dir * Ta, Cb = A.At + Dir * Tb;
					const P2 Q[4] = {Ca - Right * Half, Ca + Right * Half, Cb + Right * Half, Cb - Right * Half};
					const double Y[4] = {High1(Ta), High1(Ta), High1(Tb), High1(Tb)};
					if (!Misses) Laid.emplace_back();
					Misses = true;
					for (int Tr = 0; Tr < 2; ++Tr)
					{
						const int V[3] = {0, Tr == 0 ? 1 : 2, Tr == 0 ? 2 : 3};
						BaseTri L;
						for (int M = 0; M < 3; ++M) { L.X[M] = Q[V[M]].X; L.Z[M] = Q[V[M]].Z; L.Y[M] = Y[V[M]]; }
						const double Area2 = (L.X[1] - L.X[0]) * (L.Z[2] - L.Z[0]) - (L.X[2] - L.X[0]) * (L.Z[1] - L.Z[0]);
						if (Area2 < 0.0) { std::swap(L.X[1], L.X[2]); std::swap(L.Z[1], L.Z[2]); std::swap(L.Y[1], L.Y[2]); }
						Laid.back().push_back(L);
					}
					for (int Gj = 0; Gj < N; ++Gj)
						for (int Gi = 0; Gi < N; ++Gi)
						{
							const double Gx1 = X0 + Gi * WeldStep, Gz1 = Z0 + Gj * WeldStep;
							if (std::fabs(Gx1 - 0.5 * (Ca.X + Cb.X)) > Long + Half + 4.0 || std::fabs(Gz1 - 0.5 * (Ca.Z + Cb.Z)) > Long + Half + 4.0) continue;
							float& Mi = Missed[size_t(Gj) * N + size_t(Gi)];
							Mi = std::fmax(Mi, float(Half - ToSeg(Gx1, Gz1, Ca.X, Ca.Z, Cb.X, Cb.Z)));
						}
				}
			}
		}
		if (Misses)
		{
			Sheet S;
			S.Id = WeldPart(WeldFill, 0);
			S.Gives = 0.15;
			Sheets.push_back(S);
			Of.emplace_back();
			for (const BaseTri& B : Laid.back()) Of.back().push_back(&B);
		}
	}
	if (Sheets.size() < 2) return;
	const size_t Nn = size_t(N) * N;
	std::vector<unsigned char> Count(Nn, 0);
	std::vector<char> Rough(Nn, 0);
	std::vector<float> Low(Nn, 1e9f), High(Nn, -1e9f);
	for (size_t K = 0; K < Sheets.size(); ++K)
	{
		Sheet& S = Sheets[K];
		for (const BaseTri* B : Of[K])
		{
			const double Det = (B->X[1] - B->X[0]) * (B->Z[2] - B->Z[0]) - (B->X[2] - B->X[0]) * (B->Z[1] - B->Z[0]);
			const double Gx = ((B->Y[1] - B->Y[0]) * (B->Z[2] - B->Z[0]) - (B->Y[2] - B->Y[0]) * (B->Z[1] - B->Z[0])) / Det;
			const double Gz = ((B->X[1] - B->X[0]) * (B->Y[2] - B->Y[0]) - (B->X[2] - B->X[0]) * (B->Y[1] - B->Y[0])) / Det;
			// (a sliver's own slope means nothing)
			const double Longest = std::fmax(Length2(B->X[1] - B->X[0], B->Z[1] - B->Z[0]), std::fmax(Length2(B->X[2] - B->X[1], B->Z[2] - B->Z[1]), Length2(B->X[0] - B->X[2], B->Z[0] - B->Z[2])));
			const bool Sliver = Det < 0.1 * Longest || Length2(Gx, Gz) > 0.6;
			// (a step in the sheet itself, often a sliver between the grid's points: the ones round it marked)
			const double Stands = std::max({B->Y[0], B->Y[1], B->Y[2]}) - std::min({B->Y[0], B->Y[1], B->Y[2]});
			if (Stands > 0.04 && Length2(Gx, Gz) > 0.6)
				for (int J = std::max(0, int(std::floor((std::min({B->Z[0], B->Z[1], B->Z[2]}) - Z0) / WeldStep))); J <= std::min(N - 1, int(std::ceil((std::max({B->Z[0], B->Z[1], B->Z[2]}) - Z0) / WeldStep))); ++J)
					for (int I = std::max(0, int(std::floor((std::min({B->X[0], B->X[1], B->X[2]}) - X0) / WeldStep))); I <= std::min(N - 1, int(std::ceil((std::max({B->X[0], B->X[1], B->X[2]}) - X0) / WeldStep))); ++I)
						Rough[size_t(J) * N + size_t(I)] = 1;
			const int I0 = std::max(0, int(std::ceil((std::min({B->X[0], B->X[1], B->X[2]}) - X0) / WeldStep))), I1 = std::min(N - 1, int(std::floor((std::max({B->X[0], B->X[1], B->X[2]}) - X0) / WeldStep)));
			const int J0 = std::max(0, int(std::ceil((std::min({B->Z[0], B->Z[1], B->Z[2]}) - Z0) / WeldStep))), J1 = std::min(N - 1, int(std::floor((std::max({B->Z[0], B->Z[1], B->Z[2]}) - Z0) / WeldStep)));
			for (int J = J0; J <= J1; ++J)
				for (int I = I0; I <= I1; ++I)
				{
					const double Px = X0 + I * WeldStep, Pz = Z0 + J * WeldStep;
					const double W1 = ((Px - B->X[0]) * (B->Z[2] - B->Z[0]) - (B->X[2] - B->X[0]) * (Pz - B->Z[0])) / Det;
					const double W2 = ((B->X[1] - B->X[0]) * (Pz - B->Z[0]) - (Px - B->X[0]) * (B->Z[1] - B->Z[0])) / Det;
					if (W1 < -1e-9 || W2 < -1e-9 || W1 + W2 > 1.0 + 1e-9) continue;
					const float Y = float(B->Y[0] + W1 * (B->Y[1] - B->Y[0]) + W2 * (B->Y[2] - B->Y[0]));
					const size_t C = size_t(J) * N + size_t(I);
					if (S.Id != WeldPart(WeldFill, 0)) Under[C] = B;
					if (Slot[C] >= 0 && size_t(Slot[C]) < S.At.size() && S.At[size_t(Slot[C])] == int(C))
					{
						const size_t Q = size_t(Slot[C]);
						if (std::fabs(Y - S.H[Q]) > 0.03f) Rough[C] = 1;   // (the sheet lies over itself there)
						if (Y < S.H[Q]) { S.H[Q] = Y; if (!Sliver) { S.Gx[Q] = float(Gx); S.Gz[Q] = float(Gz); } }   // (a decal in the road's own colour lies on it: the road is the lowest)
						continue;
					}
					Slot[C] = int(S.At.size());
					S.At.push_back(int(C)); S.H.push_back(Y); S.Gx.push_back(Sliver ? 0.0f : float(Gx)); S.Gz.push_back(Sliver ? 0.0f : float(Gz));
				}
		}
		// (how far in from its edge each of its points is, to 2 m)
		S.Edge.assign(S.At.size(), 2.0f);
		std::vector<float> In(Nn, 0.0f);
		for (int C : S.At) In[size_t(C)] = 9.0f;
		for (int Pass = 0; Pass < 4; ++Pass)
			for (int C : S.At)
			{
				const int I = C % N, J = C / N;
				float Best = In[size_t(C)];
				for (int Dj = -1; Dj <= 1; ++Dj)
					for (int Di = -1; Di <= 1; ++Di)
						if ((Di != 0 || Dj != 0) && I + Di >= 0 && J + Dj >= 0 && I + Di < N && J + Dj < N)
							Best = std::fmin(Best, In[size_t((J + Dj) * N + I + Di)] + (Di != 0 && Dj != 0 ? 0.707f : 0.5f));
				In[size_t(C)] = Best;
			}
		for (size_t Q = 0; Q < S.At.size(); ++Q)
		{
			const size_t C = size_t(S.At[Q]);
			S.Edge[Q] = std::fmin(In[C], 2.0f);
			++Count[C];
			Low[C] = std::fmin(Low[C], S.H[Q]);
			High[C] = std::fmax(High[C], S.H[Q]);
		}
	}
	// (roads all well clear of each other, and none with a step in it: nothing to weld)
	{
		std::vector<int> First(Nn, -1);
		bool Meets = false;
		for (size_t K = 0; K < Sheets.size(); ++K)
			for (int C : Sheets[K].At) { if (First[size_t(C)] >= 0 || Rough[size_t(C)]) Meets = true; First[size_t(C)] = int(K); }
		for (int J = 0; J < N && !Meets; ++J)
			for (int I = 0; I < N && !Meets; ++I)
			{
				const int Own1 = First[size_t(J) * N + size_t(I)];
				if (Own1 < 0) continue;
				for (int Dj = 0; Dj <= 4 && !Meets; ++Dj)
					for (int Di = Dj == 0 ? 1 : -4; Di <= 4; ++Di)
						if (I + Di >= 0 && I + Di < N && J + Dj < N && First[size_t(J + Dj) * N + size_t(I + Di)] >= 0 && First[size_t(J + Dj) * N + size_t(I + Di)] != Own1) { Meets = true; break; }
			}
		if (!Meets) { Out.Round.clear(); Out.Owner = -1; return; }
	}
	bool Differ = false;
	std::vector<char> Storey(Nn, 0);
	const int Skip = int(WeldPad / WeldStep) - 2;
	for (int J = 0; J < N; ++J)
		for (int I = 0; I < N; ++I)
		{
			const size_t C = size_t(J) * N + size_t(I);
			if (Count[C] < 2) continue;
			if (I >= Skip && J >= Skip && I < N - Skip && J < N - Skip) Out.Two = true;
			if (High[C] - Low[C] > float(Out.Apart)) Storey[C] = 1;
			else if (High[C] - Low[C] > 0.003f) Differ = true;
		}
	const int Ln = WeldSize + 1;
	Out.H.assign(size_t(Ln) * Ln, 0.0f); Out.D = Out.H; Out.S = Out.H; Out.Gx = Out.H; Out.Gz = Out.H;
	Out.On.assign(size_t(Ln) * Ln, 0);
	// The blend where several lie (each let in from its own edge, so it never jumps), its slope, and how stiff it is there.
	std::vector<double> Sum(Nn, 0.0), Ws(Nn, 0.0), Gxs(Nn, 0.0), Gzs(Nn, 0.0), Stiff(Nn, 0.0);
	for (const Sheet& S : Sheets)
		for (size_t Q = 0; Q < S.At.size(); ++Q)
		{
			const size_t C = size_t(S.At[Q]);
			const double T = S.Edge[Q] / 2.0, W = S.Gives * S.Gives * (T * T * (3.0 - 2.0 * T) + 1e-4);
			Sum[C] += W * S.H[Q]; Gxs[C] += W * S.Gx[Q]; Gzs[C] += W * S.Gz[Q]; Stiff[C] += W * S.Gives; Ws[C] += W;
		}
	for (size_t C = 0; C < Nn; ++C)
		if (Ws[C] > 0.0) { Sum[C] /= Ws[C]; Gxs[C] /= Ws[C]; Gzs[C] /= Ws[C]; Stiff[C] /= Ws[C]; }
	// (what each point rises to the next along and the next down: the sheets' own rise where one has both, else its slope)
	std::vector<double> Rise[2] = {std::vector<double>(Nn, 0.0), std::vector<double>(Nn, 0.0)}, RiseW[2] = {std::vector<double>(Nn, 0.0), std::vector<double>(Nn, 0.0)};
	if (Differ)
	{
		std::vector<float> Hs(Nn, 1e9f), Ew(Nn, 0.0f);
		for (const Sheet& S : Sheets)
		{
			for (size_t Q = 0; Q < S.At.size(); ++Q) { Hs[size_t(S.At[Q])] = S.H[Q]; Ew[size_t(S.At[Q])] = S.Edge[Q]; }
			for (size_t Q = 0; Q < S.At.size(); ++Q)
			{
				const int C = S.At[Q], I = C % N, J = C / N;
				for (int A = 0; A < 2; ++A)
				{
					const int Nx = A == 0 ? (I + 1 < N ? C + 1 : -1) : (J + 1 < N ? C + N : -1);
					if (Nx < 0 || Hs[size_t(Nx)] > 1e8f) continue;
					const double T = std::fmin(Ew[size_t(C)], Ew[size_t(Nx)]) / 2.0, W = S.Gives * S.Gives * (T * T + 1e-3);
					const double R = double(Hs[size_t(Nx)]) - S.H[Q];
					if (std::fabs(R) > 0.3) continue;   // (a wall in the sheet itself: let it be smoothed)
					Rise[A][size_t(C)] += W * R;
					RiseW[A][size_t(C)] += W;
				}
			}
			for (int C : S.At) Hs[size_t(C)] = 1e9f;
		}
	}
	// Out past the tarmac's edge, its nearest heights carried on level with their slope, 4 m (the lattice's points beside
	// the edge, the verge).
	std::vector<char> Known(Nn, 0);
	std::vector<int> Front;
	for (size_t C = 0; C < Nn; ++C) if (Ws[C] > 0.0) { Known[C] = 1; Front.push_back(int(C)); }
	for (int Ring = 0; Ring < 8 && !Front.empty(); ++Ring)
	{
		std::vector<int> Next;
		for (int C : Front)
		{
			const int I = C % N, J = C / N;
			for (int Dj = -1; Dj <= 1; ++Dj)
				for (int Di = -1; Di <= 1; ++Di)
					if (I + Di >= 0 && J + Dj >= 0 && I + Di < N && J + Dj < N && Known[size_t((J + Dj) * N + I + Di)] == 0)
					{
						Known[size_t((J + Dj) * N + I + Di)] = 2;
						Next.push_back((J + Dj) * N + I + Di);
					}
		}
		for (int C : Next)
		{
			const int I = C % N, J = C / N;
			double Hh = 0.0, Gx = 0.0, Gz = 0.0, W = 0.0;
			for (int Dj = -1; Dj <= 1; ++Dj)
				for (int Di = -1; Di <= 1; ++Di)
				{
					if (I + Di < 0 || J + Dj < 0 || I + Di >= N || J + Dj >= N) continue;
					const size_t Q = size_t((J + Dj) * N + I + Di);
					if (Known[Q] != 1) continue;
					Hh += Sum[Q] - (Gxs[Q] * Di + Gzs[Q] * Dj) * WeldStep; Gx += Gxs[Q]; Gz += Gzs[Q]; W += 1.0;
				}
			if (W > 0.0) { Sum[size_t(C)] = Hh / W; Gxs[size_t(C)] = 0.8 * Gx / W; Gzs[size_t(C)] = 0.8 * Gz / W; }
		}
		for (int C : Next) Known[size_t(C)] = 1;
		Front.swap(Next);
	}
	std::vector<float> D(Nn, 0.0f);
	std::vector<char> Bars(Nn, 0);
	// (two roads side by side with a bank or a wall between them: each left at its own height by it)
	for (int J = 0; J < N; ++J)
		for (int I = 0; I < N; ++I)
		{
			const size_t C = size_t(J) * N + size_t(I);
			if (Ws[C] <= 0.0) continue;
			static constexpr int Ways[8][2] = {{1, 0}, {0, 1}, {1, 1}, {1, -1}, {2, 1}, {1, 2}, {2, -1}, {1, -2}};
			for (const auto& Way : Ways)
				for (int Far = 1; Far <= 3; ++Far)
				{
					const int Ni = I + Way[0] * Far, Nj = J + Way[1] * Far;
					const double Off = Length2(Way[0], Way[1]) * Far * WeldStep;
					if (Ni < 0 || Nj < 0 || Ni >= N || Nj >= N || Off > 1.6) break;
					const size_t Q = size_t(Nj) * N + size_t(Ni);
					if (Ws[Q] <= 0.0 || std::fabs(Sum[Q] - Sum[C]) < WeldBank + 0.3 * Off) continue;
					bool Gap = false;
					for (int K = 1; K < 2 * Far * std::max(Way[0], std::abs(Way[1])) && !Gap; ++K)
					{
						const double T = double(K) / (2.0 * Far * std::max(Way[0], std::abs(Way[1])));
						Gap = Ws[size_t(std::lround(J + T * (Nj - J))) * N + size_t(std::lround(I + T * (Ni - I)))] <= 0.0;
					}
					if (!Gap) break;
					for (const std::pair<int, int>& At : {std::pair<int, int>(I, J), std::pair<int, int>(Ni, Nj)})
						for (int Dj = -2; Dj <= 2; ++Dj)
							for (int Di = -2; Di <= 2; ++Di)
								if (At.first + Di >= 0 && At.second + Dj >= 0 && At.first + Di < N && At.second + Dj < N)
								{
									// (but a step in the road itself is still evened out)
									const size_t B = size_t((At.second + Dj) * N + At.first + Di);
									if (Ws[B] <= 0.0 || (!Rough[B] && High[B] - Low[B] < 0.05f)) Bars[B] = 1;
								}
				}
		}
	if (Differ)
	{
		// (near two storeys: left as they are)
		const int Clear = 6;
		for (size_t C = 0; C < Nn; ++C)
			if (Storey[C])
			{
				const int I = int(C) % N, J = int(C) / N;
				for (int Dj = -Clear; Dj <= Clear; ++Dj)
					for (int Di = -Clear; Di <= Clear; ++Di)
						if (I + Di >= 0 && J + Dj >= 0 && I + Di < N && J + Dj < N) Bars[size_t((J + Dj) * N + I + Di)] = 1;
			}
		// The difference let out: as near the sheets' own slopes as can be, tied to their heights more the stiffer they are
		// (a stiff road's height comes back within a metre or so, a side road's over three or four).
		std::vector<float> Ex(Nn, 0.0f), Ez(Nn, 0.0f), Tie(Nn, 0.0f), Div(Nn, 0.0f);
		for (int J = 0; J < N; ++J)
			for (int I = 0; I < N; ++I)
			{
				const size_t C = size_t(J) * N + size_t(I);
				if (!Known[C]) continue;
				for (int A = 0; A < 2; ++A)
				{
					if (A == 0 ? I + 1 >= N : J + 1 >= N) continue;
					const size_t Nx = A == 0 ? C + 1 : C + size_t(N);
					if (!Known[Nx]) continue;
					const double Want = RiseW[A][C] > 0.0 ? Rise[A][C] / RiseW[A][C] : 0.5 * WeldStep * (A == 0 ? Gxs[C] + Gxs[Nx] : Gzs[C] + Gzs[Nx]);
					(A == 0 ? Ex : Ez)[C] = Ws[C] > 0.0 || Ws[Nx] > 0.0 ? float((Sum[Nx] - Sum[C]) - Want) : 0.0f;
				}
				const double Reach = Ws[C] > 0.0 ? std::clamp(4.2 - 0.4 * Stiff[C], 1.2, 4.0) : 3.0;
				Tie[C] = float((WeldStep / Reach) * (WeldStep / Reach));
			}
		std::vector<int> Go;
		for (int J = 0; J < N; ++J)
			for (int I = 0; I < N; ++I)
			{
				const size_t C = size_t(J) * N + size_t(I);
				if (!Known[C] || Bars[C]) continue;
				Go.push_back(int(C));
				float Dv = Tie[C];
				if (I + 1 < N && Known[C + 1]) Dv += 1.0f;
				if (I > 0 && Known[C - 1]) Dv += 1.0f;
				if (J + 1 < N && Known[C + size_t(N)]) Dv += 1.0f;
				if (J > 0 && Known[C - size_t(N)]) Dv += 1.0f;
				Div[C] = Dv;
			}
		const float Over = 1.7f;
		for (int Pass = 0; Pass < 90; ++Pass)
		{
			float Most = 0.0f;
			for (int Ci : Go)
			{
				const size_t C = size_t(Ci);
				const int I = Ci % N, J = Ci / N;
				float T = 0.0f;
				if (I + 1 < N && Known[C + 1]) T += D[C + 1] + Ex[C];
				if (I > 0 && Known[C - 1]) T += D[C - 1] - Ex[C - 1];
				if (J + 1 < N && Known[C + size_t(N)]) T += D[C + size_t(N)] + Ez[C];
				if (J > 0 && Known[C - size_t(N)]) T += D[C - size_t(N)] - Ez[C - size_t(N)];
				const float Step = Over * (T / Div[C] - D[C]);
				D[C] += Step;
				Most = std::fmax(Most, std::fabs(Step));
			}
			if (Most < 2e-4f) break;
		}
	}
	// No tarmac steeper than any road is: where two roads' heights are far apart close by (a lane off a hillside, met by
	// the road below), or a road's own heights jump, the rise is let out along them till none is over WeldSteepest, the
	// lighter road giving more. (each pair of points side by side set right in turn, there and back)
	std::vector<char> Eased(Nn, 0);
	{
		const float Limit = float(WeldSteepest * WeldStep);
		const auto Held = [&](size_t C) { return !Known[C]; };
		std::vector<float> F(Nn, 0.0f), Give(Nn, 0.0f);
		for (size_t C = 0; C < Nn; ++C) if (!Held(C)) { F[C] = float(Sum[C]) + D[C]; Give[C] = Bars[C] ? 0.0f : Ws[C] > 0.0 ? float(1.0 / (0.3 + Stiff[C])) : 12.0f; }
		std::vector<std::pair<int, int>> Links;
		bool Any = false;
		for (int J = 0; J < N; ++J)
			for (int I = 0; I < N; ++I)
			{
				const size_t C = size_t(J) * N + size_t(I);
				if (Held(C)) continue;
				for (int A = 0; A < 2; ++A)
				{
					if (A == 0 ? I + 1 >= N : J + 1 >= N) continue;
					const size_t Nx = A == 0 ? C + 1 : C + size_t(N);
					if (Held(Nx) || (Bars[C] && Bars[Nx])) continue;
					Links.emplace_back(int(C), int(Nx));
					Any = Any || std::fabs(F[Nx] - F[C]) > Limit + 0.005f;
				}
			}
		if (Any)
		{
			const auto Set = [&](const std::pair<int, int>& L)
			{
				const size_t A = size_t(L.first), B = size_t(L.second);
				const float Rises = F[B] - F[A], Past = std::fabs(Rises) - Limit;
				if (Past <= 0.0f) return 0.0f;
				const float Move = (Rises > 0.0f ? Past : -Past) / (Give[A] + Give[B]);
				F[A] += Move * Give[A]; F[B] -= Move * Give[B];
				return Past;
			};
			for (int Pass = 0; Pass < 80; ++Pass)
			{
				float Most = 0.0f;
				for (const auto& L : Links) Most = std::fmax(Most, Set(L));
				for (auto L = Links.rbegin(); L != Links.rend(); ++L) Set(*L);
				if (Most < 0.01f) break;
			}
			// (what was eased is left in flats and folds: rounded off, so a wheel rolls over it, 2 m or so either way)
			{
				std::vector<char> Bend(Nn, 0);
				for (int J = 0; J < N; ++J)
					for (int I = 0; I < N; ++I)
					{
						const size_t C = size_t(J) * N + size_t(I);
						if (!(Ws[C] > 0.0) || Bars[C] || std::fabs(F[C] - float(Sum[C]) - D[C]) < 0.01f) continue;
						for (int Dj = -3; Dj <= 3; ++Dj)
							for (int Di = -3; Di <= 3; ++Di)
								if (I + Di >= 0 && J + Dj >= 0 && I + Di < N && J + Dj < N) Bend[size_t((J + Dj) * N + I + Di)] = 1;
					}
				std::vector<float> Was(Nn, 0.0f);
				for (int Pass = 0; Pass < 10; ++Pass)
				{
					Was = F;
					for (int J = 1; J + 1 < N; ++J)
						for (int I = 1; I + 1 < N; ++I)
						{
							const size_t C = size_t(J) * N + size_t(I);
							if (!Bend[C] || !(Ws[C] > 0.0) || Bars[C]) continue;
							// (straight across it each way, so a slope stays as it is up to the road's edge)
							float To = 0.0f, W = 0.0f;
							for (const size_t Step1 : {size_t(1), size_t(N)})
								if (Ws[C - Step1] > 0.0 && Ws[C + Step1] > 0.0) { To += Was[C - Step1] + Was[C + Step1]; W += 2.0f; }
							if (W > 0.0f) F[C] = 0.4f * Was[C] + 0.6f * To / W;
						}
				}
			}
			// (the ground by a road goes with that road, whatever lies further off: ring by ring out from it)
			std::vector<char> Ring(Nn, 0);
			for (size_t C = 0; C < Nn; ++C) Ring[C] = Ws[C] > 0.0 ? 1 : 0;
			for (char Out1 = 2; Out1 <= 4; ++Out1)
				for (int J = 1; J + 1 < N; ++J)
					for (int I = 1; I + 1 < N; ++I)
					{
						const size_t C = size_t(J) * N + size_t(I);
						if (Ring[C] != 0 || !Known[C]) continue;
						float Least = -1e9f, Most = 1e9f;
						for (int Dj = -1; Dj <= 1; ++Dj)
							for (int Di = -1; Di <= 1; ++Di)
							{
								const size_t Q = size_t((J + Dj) * N + I + Di);
								if (Ring[Q] != Out1 - 1) continue;
								const float Room = Limit * (Di != 0 && Dj != 0 ? 1.414f : 1.0f);
								Least = std::fmax(Least, F[Q] - Room); Most = std::fmin(Most, F[Q] + Room);
							}
						if (Most > 1e8f) continue;
						Ring[C] = Out1;
						F[C] = Least > Most ? 0.5f * (Least + Most) : std::clamp(F[C], Least, Most);
					}
			for (size_t C = 0; C < Nn; ++C)
			{
				if (Held(C)) continue;
				const float Was = float(Sum[C]) + D[C];
				if (std::fabs(F[C] - Was) > 0.01f) Eased[C] = 1;
				D[C] += F[C] - Was;
			}
		}
	}
	// [corners] The corners between the roads rounded, and notches and slivers of ground between them closed, the same
	// way whatever drew them: the tarmac grown by a radius and shrunk back by it (what a disc that big can't reach into is
	// filled), for a full corner's radius, then smaller ones where that would run far up a fork or fill an island. A
	// filled bit is kept only if the open ground it was cut from is close by: a median, a splitter island and a
	// roundabout's middle have none, and stay.
	std::vector<float> Shape(Nn, -9.0f);   // (over 0 inside a kept corner: how far in from its curve)
	std::vector<char> Filled(Nn, 0), ByFill(Nn, 0);
	std::vector<float> Off(Nn, 1e9f);
	std::vector<const BaseTri*> Nearest1(Under);
	const auto NearTri = [&Nearest1](size_t C) { return Nearest1[C]; };
	if (!CornersOld)
	{
		for (size_t C = 0; C < Nn; ++C) if (Under[C] != nullptr) Off[C] = 0.0f;
		Spread(N, Off, Nearest1, static_cast<const BaseTri*>(nullptr), 6.0f, [&](int I, int J, const BaseTri* B) { return ToTri(X0 + I * WeldStep, Z0 + J * WeldStep, *B); });
		struct Seg { double Ax, Az, Bx, Bz; };
		for (const double Radius : {5.0, 3.0, 1.5, 0.7})
		{
			std::vector<Seg> Segs;
			std::vector<float> Dc(Nn, 1e9f);
			std::vector<int> Which(Nn, -1);
			for (int J = 0; J + 1 < N; ++J)
				for (int I = 0; I + 1 < N; ++I)
				{
					const size_t C[4] = {size_t(J) * N + size_t(I), size_t(J) * N + size_t(I) + 1, size_t(J + 1) * N + size_t(I) + 1, size_t(J + 1) * N + size_t(I)};
					double Px[4], Pz[4];
					int Got = 0;
					for (int K = 0; K < 4; ++K)
					{
						const double Va = std::fmin(Off[C[K]], 99.0f) - Radius, Vb = std::fmin(Off[C[(K + 1) % 4]], 99.0f) - Radius;
						if ((Va < 0.0) == (Vb < 0.0)) continue;
						const double T = Va / (Va - Vb);
						const int Ax = I + (K == 1 || K == 2), Az = J + (K >= 2), Bx = I + (K == 0 || K == 1), Bz = J + (K == 1 || K == 2);
						Px[Got] = X0 + (Ax + T * (Bx - Ax)) * WeldStep; Pz[Got] = Z0 + (Az + T * (Bz - Az)) * WeldStep;
						++Got;
					}
					for (int K = 0; K + 1 < Got; K += 2)
					{
						const int Id = int(Segs.size());
						Segs.push_back({Px[K], Pz[K], Px[K + 1], Pz[K + 1]});
						for (int Q = 0; Q < 4; ++Q)
						{
							const int Qi = I + (Q == 1 || Q == 2), Qj = J + (Q >= 2);
							const float Dq = float(ToSeg(X0 + Qi * WeldStep, Z0 + Qj * WeldStep, Px[K], Pz[K], Px[K + 1], Pz[K + 1]));
							if (Dq < Dc[C[Q]]) { Dc[C[Q]] = Dq; Which[C[Q]] = Id; }
						}
					}
				}
			if (Segs.empty()) continue;
			Spread(N, Dc, Which, -1, 10.0f, [&](int I, int J, int Id) { const Seg& Sg = Segs[size_t(Id)]; return ToSeg(X0 + I * WeldStep, Z0 + J * WeldStep, Sg.Ax, Sg.Az, Sg.Bx, Sg.Bz); });
			const double Far = Radius * (Radius > 2.0 ? 1.75 : 2.6);
			std::vector<char> Seen(Nn, 0);
			for (size_t Start = 0; Start < Nn; ++Start)
			{
				if (Seen[Start] || Under[Start] != nullptr || Off[Start] >= Radius || Dc[Start] <= Radius) continue;
				std::vector<int> Comp{int(Start)};
				Seen[Start] = 1;
				bool Good = true;
				double Most = 0.0;
				for (size_t K = 0; K < Comp.size(); ++K)
				{
					const int I = Comp[K] % N, J = Comp[K] / N;
					Most = std::fmax(Most, double(Dc[size_t(Comp[K])]));
					if (I < 2 || J < 2 || I >= N - 2 || J >= N - 2 || Storey[size_t(Comp[K])]) Good = false;
					for (int Q = 0; Q < 4; ++Q)
					{
						const int Ni = I + (Q == 0) - (Q == 1), Nj = J + (Q == 2) - (Q == 3);
						if (Ni < 0 || Nj < 0 || Ni >= N || Nj >= N) continue;
						const size_t C = size_t(Nj) * N + size_t(Ni);
						// (between two roads one well over the other: a bank or a wall, not a corner)
						if (Known[C] && Known[size_t(Comp[K])] && std::fabs((Sum[C] + D[C]) - (Sum[size_t(Comp[K])] + D[size_t(Comp[K])])) > 0.45) Good = false;
						if (Seen[C] || Under[C] != nullptr || Off[C] >= Radius || Dc[C] <= Radius) continue;
						Seen[C] = 1;
						Comp.push_back(int(C));
					}
				}
				// (nor one a few centimetres deep: its squares would only show through the pavement beside it)
				if (!Good || Most > Far || Most < Radius + 0.12) continue;
				for (int Cm : Comp)
				{
					Filled[size_t(Cm)] = 1;
					const int I = Cm % N, J = Cm / N;
					for (int Dj = -4; Dj <= 4; ++Dj)
						for (int Di = -4; Di <= 4; ++Di)
							if (I + Di >= 0 && J + Dj >= 0 && I + Di < N && J + Dj < N)
							{
								const size_t C = size_t(J + Dj) * N + size_t(I + Di);
								const float Here = (Off[C] >= Radius ? -Dc[C] : Dc[C]) - float(Radius);
								if (std::abs(Di) <= 1 && std::abs(Dj) <= 1) ByFill[C] = 1;
								if (ByFill[C] == 0) ByFill[C] = 2;
								Shape[C] = std::fmax(Shape[C], Here);
							}
				}
			}
		}
	}
	// (the undrawn roads' strips)
	if (Misses)
		for (size_t C = 0; C < Nn; ++C)
		{
			if (Missed[C] < -2.0f) continue;
			if (Missed[C] >= 0.0f && Under[C] == nullptr) Filled[C] = 1;
			ByFill[C] = Missed[C] > -0.75f ? 1 : ByFill[C] == 0 ? 2 : ByFill[C];
			Shape[C] = std::fmax(Shape[C], Missed[C]);
		}
	// (and a scrap of ground left with tarmac all round it, too small to be an island, is tarmac too)
	if (!CornersOld)
	{
		static constexpr double IslandLeast = 9.0;   // m2
		std::vector<char> Seen(Nn, 0);
		for (size_t Start = 0; Start < Nn; ++Start)
		{
			if (Seen[Start] || Under[Start] != nullptr || Filled[Start]) continue;
			std::vector<int> Comp{int(Start)};
			Seen[Start] = 1;
			bool Good = true;
			double Deep = 0.0;
			for (size_t K = 0; K < Comp.size(); ++K)
			{
				const int I = Comp[K] % N, J = Comp[K] / N;
				Deep = std::fmax(Deep, double(Off[size_t(Comp[K])]));
				if (I < 2 || J < 2 || I >= N - 2 || J >= N - 2 || !Known[size_t(Comp[K])] || Bars[size_t(Comp[K])]) Good = false;
				// (cornerwise too: a wedge of pavement between two roads that come together is one, not a row of scraps)
				for (int Q = 0; Q < 9; ++Q)
				{
					const int Ni = I + Q % 3 - 1, Nj = J + Q / 3 - 1;
					if (Ni < 0 || Nj < 0 || Ni >= N || Nj >= N) continue;
					const size_t C = size_t(Nj) * N + size_t(Ni);
					if (Known[C] && Known[size_t(Comp[K])] && std::fabs((Sum[C] + D[C]) - (Sum[size_t(Comp[K])] + D[size_t(Comp[K])])) > 0.45) Good = false;
					if (Seen[C] || Under[C] != nullptr || Filled[C]) continue;
					Seen[C] = 1;
					Comp.push_back(int(C));
				}
			}
			if (!Good || Deep < 0.12 || double(Comp.size()) * WeldStep * WeldStep > IslandLeast) continue;
			for (int Cm : Comp)
			{
				Filled[size_t(Cm)] = 1;
				for (int Dj = -1; Dj <= 1; ++Dj)
					for (int Di = -1; Di <= 1; ++Di)
					{
						const size_t C = size_t(Cm + Dj * N + Di);
						ByFill[C] = 1;
						Shape[C] = std::fmax(Shape[C], 1.0f);
					}
			}
		}
	}
	// (its tarmac and verge as triangles, this tile's own squares of the grid)
	{
		// (the pavements near: a corner by one is given its kerb and pavement, not grass)
		std::vector<P2> Pavings;
		for (const std::shared_ptr<const WeldRaw>& R : Out.Round)
			for (const std::array<float, 2>& Pv : R->Paved)
				if (double(Pv[0]) > X0 + WeldPad - 5.0 && double(Pv[0]) < X1 - WeldPad + 5.0 && double(Pv[1]) > Z0 + WeldPad - 5.0 && double(Pv[1]) < Z1 - WeldPad + 5.0) Pavings.push_back(P2(Pv[0], Pv[1]));
		const int First = int(std::lround(WeldPad / WeldStep)), Last = First + int(std::lround(WeldSize / WeldStep));
		Out.FillKey = WeldPart(WeldFill, CellKey(Ti, Tj));
		static constexpr double VergeWide = 1.3;
		// (its 1 m squares wholly inside drawn as one each, the rest by the half metre)
		std::vector<char> Drawn(Nn, 0);
		for (int J = First; J < Last; J += 2)
			for (int I = First; I < Last; I += 2)
			{
				bool Inside = true, Close = false;
				for (int Dj = 0; Dj <= 2; ++Dj) for (int Di = 0; Di <= 2; ++Di) { const size_t Q = size_t(J + Dj) * N + size_t(I + Di); Inside = Inside && ByFill[Q] && Known[Q] && Shape[Q] >= 0.0f; Close = Close || ByFill[Q] == 1; }
				if (!Inside) continue;
				for (int Dj = 0; Dj < 2; ++Dj) for (int Di = 0; Di < 2; ++Di) Drawn[size_t(J + Dj) * N + size_t(I + Di)] = 1;
				const size_t Cs[4] = {size_t(J) * N + size_t(I), size_t(J) * N + size_t(I) + 2, size_t(J + 2) * N + size_t(I) + 2, size_t(J + 2) * N + size_t(I)};
				bool AllUnder = true;
				for (size_t Q : Cs) AllUnder = AllUnder && Off[Q] <= 0.0f;
				if (!Close || (AllUnder && Off[size_t(J + 1) * N + size_t(I) + 1] <= 0.0f)) continue;
				for (int Tr = 0; Tr < 2; ++Tr)
				{
					BaseTri B;
					const int V[3] = {Tr == 0 ? 0 : 1, Tr == 0 ? 1 : 2, 3};
					for (int K = 0; K < 3; ++K) { B.X[K] = X0 + (I + (V[K] == 1 || V[K] == 2 ? 2 : 0)) * WeldStep; B.Z[K] = Z0 + (J + (V[K] >= 2 ? 2 : 0)) * WeldStep; B.Y[K] = Sum[Cs[V[K]]]; }   // (unmoved, as every road's own: moved with them)
					double Best = 1e18;
					for (size_t Q : Cs) if (NearTri(Q) != nullptr && Off[Q] < Best) { Best = Off[Q]; B.Kind = NearTri(Q)->Kind; }
					Out.Fill.push_back(B);
				}
			}
		for (int J = First; J < Last; ++J)
			for (int I = First; I < Last; ++I)
			{
				if (Drawn[size_t(J) * N + size_t(I)]) continue;
				const size_t C[4] = {size_t(J) * N + size_t(I), size_t(J) * N + size_t(I) + 1, size_t(J + 1) * N + size_t(I) + 1, size_t(J + 1) * N + size_t(I)};
				if (!ByFill[C[0]] || !ByFill[C[1]] || !ByFill[C[2]] || !ByFill[C[3]] || !Known[C[0]] || !Known[C[1]] || !Known[C[2]] || !Known[C[3]]) continue;
				const bool Close = (Off[C[0]] > 0.0f || Off[C[1]] > 0.0f || Off[C[2]] > 0.0f || Off[C[3]] > 0.0f) && (ByFill[C[0]] == 1 || ByFill[C[1]] == 1 || ByFill[C[2]] == 1 || ByFill[C[3]] == 1);
				struct Pt { double X, Z, Y, S; };
				Pt Q[4];
				for (int K = 0; K < 4; ++K)
					Q[K] = {X0 + (I + (K == 1 || K == 2)) * WeldStep, Z0 + (J + (K >= 2)) * WeldStep, Sum[C[K]], double(Shape[C[K]])};
				const auto Slice = [](const std::vector<Pt>& P, double At, bool Over)
				{
					std::vector<Pt> R;
					for (size_t K = 0; K < P.size(); ++K)
					{
						const Pt& A = P[K];
						const Pt& B = P[(K + 1) % P.size()];
						const double Da = Over ? A.S - At : At - A.S, Db = Over ? B.S - At : At - B.S;
						if (Da >= 0.0) R.push_back(A);
						if ((Da > 0.0 && Db < 0.0) || (Da < 0.0 && Db > 0.0)) { const double T = Da / (Da - Db); R.push_back({A.X + T * (B.X - A.X), A.Z + T * (B.Z - A.Z), A.Y + T * (B.Y - A.Y), At}); }
					}
					return R;
				};
				for (int Tr = 0; Tr < 2; ++Tr)
				{
					const std::vector<Pt> P = Tr == 0 ? std::vector<Pt>{Q[0], Q[1], Q[3]} : std::vector<Pt>{Q[1], Q[2], Q[3]};
					if (Close)
					{
						const std::vector<Pt> In = Slice(P, 0.0, true);
						for (size_t K = 1; K + 1 < In.size(); ++K)
						{
							const Pt* V[3] = {&In[0], &In[K], &In[K + 1]};
							if ((V[1]->X - V[0]->X) * (V[2]->Z - V[0]->Z) - (V[2]->X - V[0]->X) * (V[1]->Z - V[0]->Z) < 1e-6) continue;
							BaseTri B;
							for (int M = 0; M < 3; ++M) { B.X[M] = V[M]->X; B.Y[M] = V[M]->Y; B.Z[M] = V[M]->Z; }
							double Best = 1e18;
							for (int M = 0; M < 4; ++M) if (NearTri(C[M]) != nullptr && Off[C[M]] < Best) { Best = Off[C[M]]; B.Kind = NearTri(C[M])->Kind; }
							Out.Fill.push_back(B);
						}
					}
				}
				// (the verge: a quad out from each bit of the curve, the way the shape falls)
				Pt Ends[2];
				P2 Way[2];
				int Got = 0;
				const auto Fall = [&](size_t Cn)
				{
					const int Gi = int(Cn) % N, Gj = int(Cn) / N;
					const auto At = [&](int A, int B2) { const size_t Qn = size_t(B2) * N + size_t(A); return ByFill[Qn] ? double(Shape[Qn]) : double(Shape[Cn]); };
					return P2(At(Gi - 1, Gj) - At(Gi + 1, Gj), At(Gi, Gj - 1) - At(Gi, Gj + 1));
				};
				for (int K = 0; K < 4 && Got < 2; ++K)
				{
					const int Kn = (K + 1) % 4;
					if ((Q[K].S < 0.0) == (Q[Kn].S < 0.0)) continue;
					const double T = Q[K].S / (Q[K].S - Q[Kn].S);
					Ends[Got] = {Q[K].X + T * (Q[Kn].X - Q[K].X), Q[K].Z + T * (Q[Kn].Z - Q[K].Z), Q[K].Y + T * (Q[Kn].Y - Q[K].Y), 0.0};
					const P2 Fa = Fall(C[K]), Fb = Fall(C[Kn]);
					P2 W = Fa * (1.0 - T) + Fb * T;
					const double Wl = W.Length();
					Way[Got++] = Wl > 1e-6 ? W * (1.0 / Wl) : P2(0.0, 0.0);
				}
				if (Got == 2)
				{
					// (out from the curve in bands: grass falling to the ground, or a kerb and a pavement and its back)
					struct Band { double In, Out, LiftIn, LiftOut; int Look; };
					static constexpr Band Grass[1] = {{0.0, VergeWide, 0.0, 1.0, 0}};
					static constexpr Band Pave[4] = {{0.0, KerbHigh, 0.0, KerbHigh, 1}, {KerbHigh, KerbHigh + 0.15, KerbHigh, KerbHigh, 1}, {KerbHigh + 0.15, PaveWide, KerbHigh, KerbHigh + 0.02, 2}, {PaveWide, PaveWide + 0.3, KerbHigh + 0.02, -ShoulderDrop, 2}};
					bool Paved = false;
					for (const P2& Pv : Pavings) if (std::fabs(Pv.X - Ends[0].X) < 3.0 && std::fabs(Pv.Z - Ends[0].Z) < 3.0) { Paved = true; break; }
					for (int Bn = 0; Bn < (Paved ? 4 : 1); ++Bn)
					{
						const Band& Bd = Paved ? Pave[Bn] : Grass[Bn];
						struct Rim { double X, Z, Y, Ex, Ez, Lift; };
						Rim Rm[4];
						for (int K = 0; K < 4; ++K)
						{
							const int E = K == 1 || K == 2 ? 1 : 0;
							const double Off1 = K < 2 ? Bd.In : Bd.Out;
							Rm[K] = {Ends[E].X + Way[E].X * Off1, Ends[E].Z + Way[E].Z * Off1, Ends[E].Y, Ends[E].X, Ends[E].Z, K < 2 ? Bd.LiftIn : Bd.LiftOut};
						}
						for (int Tr = 0; Tr < 2; ++Tr)
						{
							const Rim* V[3] = {&Rm[0], Tr == 0 ? &Rm[1] : &Rm[2], Tr == 0 ? &Rm[2] : &Rm[3]};
							const double Ar = (V[1]->X - V[0]->X) * (V[2]->Z - V[0]->Z) - (V[2]->X - V[0]->X) * (V[1]->Z - V[0]->Z);
							if (std::fabs(Ar) < 1e-5) continue;
							if (Ar < 0.0) std::swap(V[1], V[2]);
							WeldTile::Out3 B;
							B.Look = Bd.Look;
							for (int M = 0; M < 3; ++M) { B.X[M] = V[M]->X; B.Y[M] = V[M]->Y; B.Z[M] = V[M]->Z; B.Ex[M] = V[M]->Ex; B.Ez[M] = V[M]->Ez; B.Lift[M] = V[M]->Lift; }
							Out.Verge.push_back(B);
						}
					}
				}
			}
	}
	// The lattice. (D let down by 2 mm, so it ends: past that every road is as it was made.)
	for (float& V : D) V = V > 0.002f ? V - 0.002f : V < -0.002f ? V + 0.002f : 0.0f;
	const int Pad = int(std::lround(WeldPad / WeldStep));
	const int Two = int(std::lround(WeldLattice / WeldStep));
	std::vector<char> Hot(Nn, 0);
	for (size_t C = 0; C < Nn; ++C)
		Hot[C] = Known[C] && !Bars[C] && ((Count[C] > 1 && High[C] - Low[C] > 0.004f) || ((Eased[C] || Rough[C]) && Ws[C] > 0.0) || Filled[C]) ? 1 : 0;
	// (and where what a road is moved by changes fast: one road's end butted on another's side, not over it)
	for (int J = 0; J + 1 < N; ++J)
		for (int I = 0; I + 1 < N; ++I)
		{
			const size_t C = size_t(J) * N + size_t(I);
			for (const size_t Nx : {C + 1, C + size_t(N)})
				if (Ws[C] > 0.0 && Ws[Nx] > 0.0 && !Bars[C] && !Bars[Nx] && std::fabs(D[Nx] - D[C]) > 0.05f) Hot[C] = Hot[Nx] = 1;
		}
	// (one block more all round than the tile's own, so its edge's points are settled as its neighbour settles them)
	const int En = Ln + 4;
	std::vector<float> Es(size_t(En) * En, 0.0f), Ed(size_t(En) * En, 0.0f), Eh(size_t(En) * En, 0.0f);
	for (int J = 0; J < En; ++J)
		for (int I = 0; I < En; ++I)
		{
			const int Gi = Pad + (I - 2) * Two, Gj = Pad + (J - 2) * Two;
			const size_t C = size_t(Gj) * N + size_t(Gi), L = size_t(J) * En + size_t(I);
			if (!Known[C]) continue;
			Ed[L] = D[C];
			Eh[L] = float(Sum[C]) + D[C];
			double Best = 1e9;
			for (int Dj = -4; Dj <= 4; ++Dj)
				for (int Di = -4; Di <= 4; ++Di)
					if (Hot[size_t((Gj + Dj) * N + Gi + Di)]) Best = std::fmin(Best, Length2(Di, Dj) * WeldStep);
			Es[L] = float(std::clamp((2.0 - Best) / 0.5, 0.0, 1.0));
		}
#if !defined(_MSC_VER)
	// (WELD_AT=x,z: the grid's workings 4 m round a place)
	if (const char* Spot = std::getenv("WELD_AT"))
	{
		double Sx = 0.0, Sz = 0.0;
		if (std::sscanf(Spot, "%lf,%lf", &Sx, &Sz) == 2 && int(std::floor(Sx / WeldSize)) == Ti && int(std::floor(Sz / WeldSize)) == Tj)
		{
			const int Ci = int(std::lround((Sx - X0) / WeldStep)), Cj = int(std::lround((Sz - Z0) / WeldStep));
			for (int J = Cj - 6; J <= Cj + 6; ++J)
				for (int I = Ci - 6; I <= Ci + 6; ++I)
				{
					if (I < 0 || J < 0 || I >= N || J >= N) continue;
					const size_t C = size_t(J) * N + size_t(I);
					std::printf("weldat %.1f %.1f: n %d low %.2f high %.2f set %.2f %s%s%s%s%s\n", X0 + I * WeldStep - Sx, Z0 + J * WeldStep - Sz, int(Count[C]), double(Low[C]), double(High[C]), Sum[C] + D[C],
						Bars[C] ? "bar " : "", Eased[C] ? "eased " : "", Rough[C] ? "rough " : "", Hot[C] ? "hot " : "", Storey[C] ? "storey" : "");
				}
		}
	}
#endif
	std::vector<float> Snapped = Ed, Level = Eh;
	Out.Fine.assign(size_t(WeldSize / 2) * size_t(WeldSize / 2), 0);
	for (int Bj = 0; Bj + 2 < En; Bj += 2)
		for (int Bi = 0; Bi + 2 < En; Bi += 2)
		{
			// (all one height and flat there, to 1 cm: a coarse block too)
			bool Fine = false, All = true;
			for (int J = 0; J <= 2; ++J) for (int I = 0; I <= 2; ++I) { const float Sv = Es[size_t(Bj + J) * En + size_t(Bi + I)]; Fine = Fine || Sv > 0.0f; All = All && Sv >= 1.0f; }
			if (Fine && All)
			{
				const auto Hh = [&](int I, int J) { return Eh[size_t(Bj + J) * En + size_t(Bi + I)]; };
				Fine = std::fabs(Hh(1, 0) - 0.5f * (Hh(0, 0) + Hh(2, 0))) > 0.010f || std::fabs(Hh(1, 2) - 0.5f * (Hh(0, 2) + Hh(2, 2))) > 0.010f || std::fabs(Hh(0, 1) - 0.5f * (Hh(0, 0) + Hh(0, 2))) > 0.010f
					|| std::fabs(Hh(2, 1) - 0.5f * (Hh(2, 0) + Hh(2, 2))) > 0.010f || std::fabs(Hh(1, 1) - 0.5f * (Hh(2, 0) + Hh(0, 2))) > 0.010f;
			}
			if (Fine)
			{
				if (Bi >= 2 && Bj >= 2 && Bi < 2 + WeldSize && Bj < 2 + WeldSize) Out.Fine[size_t(Bj / 2 - 1) * (WeldSize / 2) + size_t(Bi / 2 - 1)] = 1;
				continue;
			}
			const auto At = [&](int I, int J) -> size_t { return size_t(Bj + J) * En + size_t(Bi + I); };
			Snapped[At(1, 0)] = 0.5f * (Ed[At(0, 0)] + Ed[At(2, 0)]);
			Snapped[At(1, 2)] = 0.5f * (Ed[At(0, 2)] + Ed[At(2, 2)]);
			Snapped[At(0, 1)] = 0.5f * (Ed[At(0, 0)] + Ed[At(0, 2)]);
			Snapped[At(2, 1)] = 0.5f * (Ed[At(2, 0)] + Ed[At(2, 2)]);
			Snapped[At(1, 1)] = 0.5f * (Ed[At(2, 0)] + Ed[At(0, 2)]);
			if (Es[At(1, 1)] < 1.0f) continue;
			Level[At(1, 0)] = 0.5f * (Eh[At(0, 0)] + Eh[At(2, 0)]);
			Level[At(1, 2)] = 0.5f * (Eh[At(0, 2)] + Eh[At(2, 2)]);
			Level[At(0, 1)] = 0.5f * (Eh[At(0, 0)] + Eh[At(0, 2)]);
			Level[At(2, 1)] = 0.5f * (Eh[At(2, 0)] + Eh[At(2, 2)]);
			Level[At(1, 1)] = 0.5f * (Eh[At(2, 0)] + Eh[At(0, 2)]);
		}
	for (int J = 0; J < Ln; ++J)
		for (int I = 0; I < Ln; ++I)
		{
			const int Gi = Pad + I * Two, Gj = Pad + J * Two;
			const size_t C = size_t(Gj) * N + size_t(Gi), L = size_t(J) * Ln + size_t(I), E = size_t(J + 2) * En + size_t(I + 2);
			Out.D[L] = Snapped[E];
			Out.S[L] = Es[E];
			if (Out.S[L] > 0.0f || Out.D[L] != 0.0f) Out.Any = true;
			if (!Known[C]) continue;
			Out.On[L] = Ws[C] > 0.0 || Filled[C] ? 1 : 0;
			Out.H[L] = Level[E];
			const auto DAt = [&](int A, int B) { const size_t Q = size_t(B) * N + size_t(A); return Known[Q] ? double(D[Q]) : double(D[C]); };
			Out.Gx[L] = float(Gxs[C] + (DAt(Gi + 1, Gj) - DAt(Gi - 1, Gj)) / (2.0 * WeldStep));
			Out.Gz[L] = float(Gzs[C] + (DAt(Gi, Gj + 1) - DAt(Gi, Gj - 1)) / (2.0 * WeldStep));
		}
#if !defined(_MSC_VER)
	if (std::getenv("WELD_DBG") != nullptr)
	{
		int Sn = 0, Dn = 0, On = 0, Fn = 0; float Dm = 0.0f;
		for (size_t L = 0; L < Out.S.size(); ++L) { Sn += Out.S[L] > 0.0f; Dn += Out.D[L] != 0.0f; On += Out.On[L]; Dm = std::fmax(Dm, std::fabs(Out.D[L])); }
		for (char F : Out.Fine) Fn += F;
		std::printf("weld tile %d %d: %zu sheets, on %d, one height %d, raised %d (most %.3f), fine blocks %d, fill %zu verge %zu\n", Ti, Tj, Sheets.size(), On, Sn, Dn, double(Dm), Fn, Out.Fill.size(), Out.Verge.size());
	}
#endif
}

namespace
{
// A corner of a bit being cut: its place, and how much of each of the triangle's own corners it is.
struct CutPt { double X, Z, Y, W[3]; };
using CutPoly = std::vector<CutPt>;

CutPt Mix(const CutPt& A, const CutPt& B, double T)
{
	CutPt P;
	P.X = A.X + (B.X - A.X) * T; P.Z = A.Z + (B.Z - A.Z) * T; P.Y = A.Y + (B.Y - A.Y) * T;
	for (int K = 0; K < 3; ++K) P.W[K] = A.W[K] + (B.W[K] - A.W[K]) * T;
	return P;
}
// The parts of a convex polygon on each side of a line (Nx, Nz, Nd: over 0 is In).
void Halve(const CutPoly& P, double Nx, double Nz, double Nd, CutPoly* In, CutPoly* Out)
{
	if (In) In->clear();
	if (Out) Out->clear();
	const size_t N = P.size();
	for (size_t I = 0; I < N; ++I)
	{
		const CutPt& A = P[I];
		const CutPt& B = P[(I + 1) % N];
		const double Da = A.X * Nx + A.Z * Nz - Nd, Db = B.X * Nx + B.Z * Nz - Nd;
		if (In && Da >= -1e-9) In->push_back(A);
		if (Out && Da <= 1e-9) Out->push_back(A);
		if ((Da > 1e-9 && Db < -1e-9) || (Da < -1e-9 && Db > 1e-9))
		{
			const CutPt M = Mix(A, B, Da / (Da - Db));
			if (In) In->push_back(M);
			if (Out) Out->push_back(M);
		}
	}
}
// The bits a triangle was cut into joined up again where two make one convex piece (all of one plane and one paint): cut by
// a finely split sheet, a triangle was left in tens of slivers.
void Rejoin(std::vector<CutPoly>& Bits, double Near = 1e-6)
{
	const auto Same = [Near](const CutPt& A, const CutPt& B) { return std::fabs(A.X - B.X) < Near && std::fabs(A.Z - B.Z) < Near && std::fabs(A.Y - B.Y) < Near; };
	const auto Tidy = [Near](CutPoly& P)
	{
		// (points on a straight run between their neighbours left out)
		for (size_t I = 0; I < P.size() && P.size() > 3;)
		{
			const CutPt& A = P[(I + P.size() - 1) % P.size()];
			const CutPt& B = P[I];
			const CutPt& C = P[(I + 1) % P.size()];
			const double Cr = (B.X - A.X) * (C.Z - A.Z) - (C.X - A.X) * (B.Z - A.Z), L = Length2(C.X - A.X, C.Z - A.Z);
			if (std::fabs(Cr) <= 2.0 * Near * std::fmax(L, 1e-3) && L > 1e-6) P.erase(P.begin() + long(I)); else ++I;
		}
	};
	if (Bits.size() > 400) return;
	for (CutPoly& B : Bits) Tidy(B);
	bool Again = true;
	while (Again && Bits.size() > 1)
	{
		Again = false;
		for (size_t A = 0; A < Bits.size(); ++A)
			for (size_t B = A + 1; B < Bits.size();)
			{
				CutPoly& P = Bits[A];
				const CutPoly& Q = Bits[B];
				bool Joined = false;
				for (size_t I = 0; I < P.size() && !Joined; ++I)
					for (size_t J = 0; J < Q.size() && !Joined; ++J)
					{
						if (!Same(P[I], Q[(J + 1) % Q.size()]) || !Same(P[(I + 1) % P.size()], Q[J])) continue;
						CutPoly U;
						for (size_t K = 1; K <= P.size(); ++K) U.push_back(P[(I + K) % P.size()]);
						for (size_t K = 2; K < Q.size(); ++K) U.push_back(Q[(J + K) % Q.size()]);
						Tidy(U);
						double Turn = 0.0;
						bool Convex = true;
						for (size_t K = 0; K < U.size() && Convex; ++K)
						{
							const CutPt& X = U[K];
							const CutPt& Y = U[(K + 1) % U.size()];
							const CutPt& Z = U[(K + 2) % U.size()];
							const double Cr = (Y.X - X.X) * (Z.Z - Y.Z) - (Z.X - Y.X) * (Y.Z - X.Z);
							if (Cr * Turn < 0.0 && std::fabs(Cr) > Near * 0.01) Convex = false;
							if (std::fabs(Cr) > Near * 0.01) Turn = Cr;
						}
						if (Convex && Turn != 0.0) { P.swap(U); Joined = true; }
					}
				if (Joined) { Bits.erase(Bits.begin() + long(B)); Again = true; } else ++B;
			}
	}
}
// A pile of triangles of one plane drawn as its outline alone, filled with as few as will do, on its own points. False, and
// nothing added, where the outline is no plain loop (a hole in it, bits over one another): the pile is drawn as it is.
bool Outline(const std::vector<float>& Pos, const std::vector<uint32_t>& Pile, std::vector<uint32_t>& Out)
{
	constexpr double Near = 4e-4, Straight = 2e-3;
	struct Pt { double X, Z, Y; uint32_t V; };
	std::vector<Pt> Pts;
	std::vector<int> Of(Pile.size());
	for (size_t K = 0; K < Pile.size(); ++K)
	{
		const size_t V = size_t(Pile[K]) * 3;
		const Pt P{double(Pos[V]), double(Pos[V + 2]), double(Pos[V + 1]), Pile[K]};
		size_t At = 0;
		while (At < Pts.size() && !(std::fabs(Pts[At].X - P.X) < Near && std::fabs(Pts[At].Z - P.Z) < Near)) ++At;
		if (At == Pts.size()) Pts.push_back(P);
		Of[K] = int(At);
	}
	const auto Cross = [&Pts](int A, int B, int C)
	{
		const Pt& Pa = Pts[size_t(A)];
		const Pt& Pb = Pts[size_t(B)];
		const Pt& Pc = Pts[size_t(C)];
		return (Pb.X - Pa.X) * (Pc.Z - Pa.Z) - (Pc.X - Pa.X) * (Pb.Z - Pa.Z);
	};
	// The edges, split where another's corner lies on them; one there and back is inside.
	std::map<std::pair<int, int>, int> Edges;
	std::vector<std::pair<double, int>> On;
	double Area = 0.0;
	for (size_t K = 0; K + 2 < Pile.size(); K += 3)
	{
		int T[3] = {Of[K], Of[K + 1], Of[K + 2]};
		if (T[0] == T[1] || T[1] == T[2] || T[0] == T[2]) continue;
		const double Cr = Cross(T[0], T[1], T[2]);
		if (Cr > 0.0) std::swap(T[1], T[2]);
		Area += 0.5 * std::fabs(Cr);
		for (int E = 0; E < 3; ++E)
		{
			const int A = T[E], B = T[(E + 1) % 3];
			const Pt& Pa = Pts[size_t(A)];
			const double Dx = Pts[size_t(B)].X - Pa.X, Dz = Pts[size_t(B)].Z - Pa.Z, Len = Length2(Dx, Dz);
			On.clear();
			for (int Q = 0; Q < int(Pts.size()); ++Q)
			{
				if (Q == A || Q == B) continue;
				const double Qx = Pts[size_t(Q)].X - Pa.X, Qz = Pts[size_t(Q)].Z - Pa.Z, Along = (Qx * Dx + Qz * Dz) / Len;
				if (Along > 0.0 && Along < Len && std::fabs(Qx * Dz - Qz * Dx) / Len < Near) On.emplace_back(Along, Q);
			}
			std::sort(On.begin(), On.end());
			On.emplace_back(Len, B);
			int From = A;
			for (const std::pair<double, int>& O : On)
			{
				const auto Back = Edges.find({O.second, From});
				if (Back == Edges.end()) ++Edges[{From, O.second}];
				else if (--Back->second == 0) Edges.erase(Back);
				From = O.second;
			}
		}
	}
	std::unordered_map<int, int> Next;
	for (const auto& E : Edges)
		if (E.second != 1 || !Next.emplace(E.first.first, E.first.second).second) return false;
	std::vector<uint32_t> Made;
	double Drawn = 0.0;
	while (!Next.empty())
	{
		std::vector<int> Loop;
		for (int At = Next.begin()->first;;)
		{
			const auto It = Next.find(At);
			if (It == Next.end()) break;
			Loop.push_back(At);
			At = It->second;
			Next.erase(It);
		}
		if (Loop.size() < 3) return false;
		// (points on a straight run between their neighbours left out)
		for (size_t I = 0; I < Loop.size() && Loop.size() > 3;)
		{
			const int A = Loop[(I + Loop.size() - 1) % Loop.size()], B = Loop[I], C = Loop[(I + 1) % Loop.size()];
			const double Len = Length2(Pts[size_t(C)].X - Pts[size_t(A)].X, Pts[size_t(C)].Z - Pts[size_t(A)].Z);
			if (Len > Near && std::fabs(Cross(A, B, C)) < Straight * 0.5 * Len) Loop.erase(Loop.begin() + long(I)); else ++I;
		}
		while (Loop.size() >= 3)
		{
			// (the ear with the least slender triangle)
			size_t Best = Loop.size();
			double Most = 0.0;
			for (size_t I = 0; I < Loop.size(); ++I)
			{
				const int A = Loop[(I + Loop.size() - 1) % Loop.size()], B = Loop[I], C = Loop[(I + 1) % Loop.size()];
				const double Cr = -Cross(A, B, C);
				if (Cr <= 0.0) continue;
				bool Clear = true;
				for (size_t K = 0; K < Loop.size() && Clear; ++K)
				{
					const int Q = Loop[K];
					if (Q != A && Q != B && Q != C) Clear = !(Cross(A, B, Q) <= 0.0 && Cross(B, C, Q) <= 0.0 && Cross(C, A, Q) <= 0.0);
				}
				if (!Clear) continue;
				const auto Sq = [&Pts](int P, int Q) { const double Dx = Pts[size_t(P)].X - Pts[size_t(Q)].X, Dz = Pts[size_t(P)].Z - Pts[size_t(Q)].Z; return Dx * Dx + Dz * Dz; };
				const double Shape = Cr / (Sq(A, B) + Sq(B, C) + Sq(C, A));
				if (Shape > Most) { Most = Shape; Best = I; }
			}
			if (Best == Loop.size()) break;
			const int A = Loop[(Best + Loop.size() - 1) % Loop.size()], B = Loop[Best], C = Loop[(Best + 1) % Loop.size()];
			Made.insert(Made.end(), {Pts[size_t(A)].V, Pts[size_t(B)].V, Pts[size_t(C)].V});
			Drawn -= 0.5 * Cross(A, B, C);
			Loop.erase(Loop.begin() + long(Best));
		}
	}
	if (std::fabs(Drawn - Area) > 0.003 + 0.01 * Area || Made.size() >= Pile.size()) return false;
	Out.insert(Out.end(), Made.begin(), Made.end());
	return true;
}
double Size(const CutPoly& P)
{
	// (its area as it stands, so a kerb's upright face counts)
	double Ax = 0.0, Ay = 0.0, Az = 0.0;
	for (size_t I = 1; I + 1 < P.size(); ++I)
	{
		const double Ux = P[I].X - P[0].X, Uy = P[I].Y - P[0].Y, Uz = P[I].Z - P[0].Z, Vx = P[I + 1].X - P[0].X, Vy = P[I + 1].Y - P[0].Y, Vz = P[I + 1].Z - P[0].Z;
		Ax += Uy * Vz - Uz * Vy; Ay += Uz * Vx - Ux * Vz; Az += Ux * Vy - Uy * Vx;
	}
	return 0.5 * std::sqrt(Ax * Ax + Ay * Ay + Az * Az);
}
} // namespace

void RidePlan::WeldPiece(long long Key, RideMesh& M) const
{
	// (Key: the road times 4096 and which piece of it, -1 for a bit that is none of the game's own pieces)
	const std::shared_ptr<WeldRaw> Own = std::make_shared<WeldRaw>();
	WeldRawOf(M, *Own);
	if (M.Idx.empty()) return;
	// The tiles this piece touches, and the sheets of others over them.
	std::unordered_map<long long, std::shared_ptr<const WeldTile>> Tiles;
	bool Any = false;
	const auto Touch = [&](double X, double Z)
	{
		const int Ti = int(std::floor(X / WeldSize)), Tj = int(std::floor(Z / WeldSize));
		std::shared_ptr<const WeldTile>& T = Tiles[CellKey(Ti, Tj)];
		if (!T) { T = WeldTileAt(Ti, Tj, true); Any = Any || T->Any || T->Two; }
	};
	for (const BaseTri& B : Own->Tris)
	{
		const double Bx0 = std::min({B.X[0], B.X[1], B.X[2]}), Bx1 = std::max({B.X[0], B.X[1], B.X[2]}), Bz0 = std::min({B.Z[0], B.Z[1], B.Z[2]}), Bz1 = std::max({B.Z[0], B.Z[1], B.Z[2]});
		for (double X : {Bx0 - 2.5, Bx1 + 2.5}) for (double Z : {Bz0 - 2.5, Bz1 + 2.5}) Touch(X, Z);
	}
	if (!Any) return;
	const auto Node = [&](int Gi, int Gj, const WeldTile*& T, size_t& L)
	{
		const int Ti = int(std::floor(double(Gi) / WeldSize)), Tj = int(std::floor(double(Gj) / WeldSize));
		const auto It = Tiles.find(CellKey(Ti, Tj));
		if (It == Tiles.end())
		{
			std::shared_ptr<const WeldTile>& Got = Tiles[CellKey(Ti, Tj)];
			Got = WeldTileAt(Ti, Tj, true);
			T = Got.get();
		}
		else T = It->second.get();
		L = size_t(Gj - Tj * WeldSize) * (WeldSize + 1) + size_t(Gi - Ti * WeldSize);
		return !T->H.empty();
	};
	struct Sampled { double H = 0.0, D = 0.0, S = 0.0, Gx = 0.0, Gz = 0.0; };
	// (Block: the lattice's square it is read from, where that is drawn as a bigger one: tarmac, paint and all then lie on
	// the same two triangles)
	struct Block { int I = 0, J = 0, Cell = 0; };
	const auto Sample = [&](double X, double Z, const Block* In = nullptr)
	{
		// (as the lattice's triangles lie: A B across the top, C D below, A C B and B C D)
		const int Cell = In != nullptr ? In->Cell : 1, I = In != nullptr ? In->I : int(std::floor(X)), J = In != nullptr ? In->J : int(std::floor(Z));
		const double Fx = std::clamp((X - I) / Cell, 0.0, 1.0), Fz = std::clamp((Z - J) / Cell, 0.0, 1.0);
		const bool Upper = Fx + Fz <= 1.0;
		const double Wt[4] = {Upper ? 1.0 - Fx - Fz : 0.0, Upper ? Fx : 1.0 - Fz, Upper ? Fz : 1.0 - Fx, Upper ? 0.0 : Fx + Fz - 1.0};
		Sampled Out;
		const WeldTile* Ts[4] = {nullptr, nullptr, nullptr, nullptr};
		size_t Ls[4] = {0, 0, 0, 0};
		for (int K = 0; K < 4; ++K)
			if (Wt[K] <= 0.0 || !Node(I + (K & 1) * Cell, J + (K >> 1) * Cell, Ts[K], Ls[K])) Ts[K] = nullptr;
		for (int K = 0; K < 4; ++K)
		{
			if (Ts[K] == nullptr) continue;
			const WeldTile* T = Ts[K];
			const size_t L = Ls[K];
			const double W = Wt[K];
			Out.H += W * T->S[L] * T->H[L]; Out.D += W * T->D[L]; Out.S += W * T->S[L]; Out.Gx += W * T->Gx[L]; Out.Gz += W * T->Gz[L];
		}
		if (Out.S > 0.0) Out.H /= Out.S;   // (the height of the points that set one: one past the road's reach has none)
		return Out;
	};
	// Whether a 4 or 8 m block of the lattice lies flat enough to be drawn as its two triangles alone: one height set all
	// over it, or none, and to 6 mm on them.
	std::unordered_map<long long, bool> Flats[2];
	const auto FlatBlock = [&](int I, int J, int Cell)
	{
		const auto Put = Flats[Cell == 8].emplace(CellKey(I, J), false);
		if (!Put.second) return Put.first->second;
		const WeldTile* T = nullptr;
		size_t L = 0;
		if (!Node(I, J, T, L)) return false;
		const size_t Row = size_t(WeldSize) + 1;
		const bool Level = T->S[L] >= 1.0f;
		if (!Level && T->S[L] > 0.0f) return false;
		const std::vector<float>& F = Level ? T->H : T->D;
		const double A = F[L], B = F[L + size_t(Cell)], C = F[L + Row * size_t(Cell)], D = F[L + Row * size_t(Cell) + size_t(Cell)];
		for (int Q = 0; Q <= Cell; ++Q)
			for (int P = 0; P <= Cell; ++P)
			{
				const size_t K = L + Row * size_t(Q) + size_t(P);
				if (Level ? T->S[K] < 1.0f : T->S[K] > 0.0f) return false;
				const double Fx = double(P) / Cell, Fz = double(Q) / Cell;
				const double On = Fx + Fz <= 1.0 ? A + (B - A) * Fx + (C - A) * Fz : D + (C - D) * (1.0 - Fx) + (B - D) * (1.0 - Fz);
				if (std::fabs(On - double(F[K])) > 0.006) return false;
			}
		Flats[Cell == 8][CellKey(I, J)] = true;
		return true;
	};
	// The corners this piece draws for the tiles that chose it, added to it to be cut with the rest (its
	// heights set here: a verge's foot goes by its corner's own edge).
	const auto AddCorners = [&]()
	{
		static constexpr float VergeIn[3] = {0.072f, 0.078f, 0.045f}, VergeOut[3] = {0.10f, 0.16f, 0.03f};
		std::unordered_map<long long, double> Cache;
		const auto Put = [&M](double X, double Y, double Z, const float* C)
		{
			M.Pos.push_back(float(X - M.OriginX)); M.Pos.push_back(float(Y)); M.Pos.push_back(float(Z - M.OriginZ));
			M.Nrm.push_back(0.0f); M.Nrm.push_back(1.0f); M.Nrm.push_back(0.0f);
			// (its UVs from the tile's own corner's whole 32 m, so they stay small: KEY GOTCHA 147)
			M.Uv.push_back(float(X - std::floor(M.OriginX / 32.0) * 32.0) / 4.0f); M.Uv.push_back(float(Z - std::floor(M.OriginZ / 32.0) * 32.0) / 4.0f);
			M.Col.push_back(C[0]); M.Col.push_back(C[1]); M.Col.push_back(C[2]);
		};
		for (const auto& Tl : Tiles)
		{
			const WeldTile& T = *Tl.second;
			if (T.Owner != Key || (T.Fill.empty() && T.Verge.empty())) continue;
			M.Parts.emplace_back(uint32_t(M.Idx.size()), T.FillKey);
			for (const BaseTri& B : T.Fill)
			{
				const uint32_t V = uint32_t(M.Vertices());
				for (int K : {0, 2, 1}) { const Sampled S = Sample(B.X[K], B.Z[K]); Put(B.X[K], S.S * S.H + (1.0 - S.S) * (B.Y[K] + S.D), B.Z[K], SurfaceKeys[B.Kind]); }
				M.Idx.insert(M.Idx.end(), {V, V + 1, V + 2});
			}
			for (const WeldTile::Out3& B : T.Verge)
			{
				const uint32_t V = uint32_t(M.Vertices());
				for (int K : {0, 2, 1})
				{
					// (its corner's own edge there, then up or down from that)
					const Sampled S = Sample(B.Ex[K], B.Ez[K]);
					const double Edge = S.S * S.H + (1.0 - S.S) * (B.Y[K] + S.D);
					if (B.Look != 0)
					{
						static constexpr float KerbStone[3] = {0.16f, 0.16f, 0.15f}, Paving[3] = {0.12f, 0.118f, 0.11f};
						Put(B.X[K], Edge + B.Lift[K], B.Z[K], B.Look == 1 ? KerbStone : Paving);
						continue;
					}
					const double Drawn = LandDrawnAt(B.X[K], B.Z[K], &Cache), F = B.Lift[K];
					const double Foot = std::isnan(Drawn) ? Edge - ShoulderDrop : std::clamp(Drawn - MeetUnder, Edge - ShoulderDrop, Edge + 0.1);
					float C[3];
					for (int Q = 0; Q < 3; ++Q) C[Q] = VergeIn[Q] + (VergeOut[Q] - VergeIn[Q]) * float(std::fmin(1.0, F * 2.0));
					Put(B.X[K], Edge - 0.01 + (Foot - Edge + 0.01) * F, B.Z[K], C);
				}
				M.Idx.insert(M.Idx.end(), {V, V + 1, V + 2});
			}
		}
		if (!M.Alpha.empty()) M.Alpha.resize(M.Vertices(), 1.0f);
		if (!M.Uv1.empty()) M.Uv1.resize(M.Vertices() * 2, 1e3f);
	};
	AddCorners();
	// Every sheet's triangles by cell: this piece's own and the others'.
	struct Cover { const BaseTri* B; long long Id; double Rank; };
	std::vector<Cover> Covers;
	std::unordered_map<long long, std::vector<int>> Cells;
	std::unordered_set<long long> OwnIds(Own->Parts.begin(), Own->Parts.end());
	std::vector<std::shared_ptr<const WeldRaw>> Round{Own};
	{
		std::unordered_set<const WeldRaw*> Have;
		for (const auto& T : Tiles)
			for (const std::shared_ptr<const WeldRaw>& R : T.second->Round)
				if (Have.insert(R.get()).second) Round.push_back(R);
	}
	for (const std::shared_ptr<const WeldRaw>& R : Round)
	{
		if (R->Tris.empty() || R->X1 < Own->X0 - 4.0 || R->X0 > Own->X1 + 4.0 || R->Z1 < Own->Z0 - 4.0 || R->Z0 > Own->Z1 + 4.0) continue;
		for (const BaseTri& B : R->Tris)
		{
			const long long Id = R->Parts[size_t(B.Part)];
			if (R != Own && OwnIds.count(Id) != 0 && (Id & 7) != WeldStrip) continue;   // (this piece's own junction, kept for its neighbours)
			const double Bx0 = std::min({B.X[0], B.X[1], B.X[2]}), Bx1 = std::max({B.X[0], B.X[1], B.X[2]}), Bz0 = std::min({B.Z[0], B.Z[1], B.Z[2]}), Bz1 = std::max({B.Z[0], B.Z[1], B.Z[2]});
			if (Bx1 < Own->X0 - 4.0 || Bx0 > Own->X1 + 4.0 || Bz1 < Own->Z0 - 4.0 || Bz0 > Own->Z1 + 4.0) continue;
			for (long long Cj = static_cast<long long>(std::floor(Bz0 / WeldCell)); Cj <= static_cast<long long>(std::floor(Bz1 / WeldCell)); ++Cj)
				for (long long Ci = static_cast<long long>(std::floor(Bx0 / WeldCell)); Ci <= static_cast<long long>(std::floor(Bx1 / WeldCell)); ++Ci)
					Cells[CellKey(Ci, Cj)].push_back(int(Covers.size()));
			Covers.push_back({&B, Id, R->Rank[size_t(B.Part)]});
		}
	}
	for (const auto& T : Tiles)
		for (const BaseTri& B : T.second->Fill)
		{
			for (long long Cj = static_cast<long long>(std::floor(std::min({B.Z[0], B.Z[1], B.Z[2]}) / WeldCell)); Cj <= static_cast<long long>(std::floor(std::max({B.Z[0], B.Z[1], B.Z[2]}) / WeldCell)); ++Cj)
				for (long long Ci = static_cast<long long>(std::floor(std::min({B.X[0], B.X[1], B.X[2]}) / WeldCell)); Ci <= static_cast<long long>(std::floor(std::max({B.X[0], B.X[1], B.X[2]}) / WeldCell)); ++Ci)
					Cells[CellKey(Ci, Cj)].push_back(int(Covers.size()));
			Covers.push_back({&B, T.second->FillKey, 500.0});
		}
	// A sheet's own height at a point (its lowest there; within 3 cm of its edge too), false off it.
	struct OwnTri { double X0, X1, Z0, Z1, Ax, Az, Ay, Ux, Uz, Vx, Vz, Y1, Y2, Slack; long long Id; };
	std::vector<OwnTri> OwnTris;
	std::unordered_map<long long, std::vector<int>> OwnCells;   // (by the 2 m square: asked for every point drawn)
	for (const Cover& Cv : Covers)
	{
		if (OwnIds.count(Cv.Id) == 0 && (Cv.Id & 7) != WeldFill) continue;
		const BaseTri& B = *Cv.B;
		const double Det = (B.X[1] - B.X[0]) * (B.Z[2] - B.Z[0]) - (B.X[2] - B.X[0]) * (B.Z[1] - B.Z[0]);
		const double Slack = 0.03 * std::fmax(Length2(B.X[1] - B.X[0], B.Z[1] - B.Z[0]), Length2(B.X[2] - B.X[0], B.Z[2] - B.Z[0])) / Det;
		OwnTri O;
		O.X0 = std::min({B.X[0], B.X[1], B.X[2]}) - 0.1; O.X1 = std::max({B.X[0], B.X[1], B.X[2]}) + 0.1;
		O.Z0 = std::min({B.Z[0], B.Z[1], B.Z[2]}) - 0.1; O.Z1 = std::max({B.Z[0], B.Z[1], B.Z[2]}) + 0.1;
		O.Ax = B.X[0]; O.Az = B.Z[0]; O.Ay = B.Y[0]; O.Y1 = B.Y[1] - B.Y[0]; O.Y2 = B.Y[2] - B.Y[0];
		O.Ux = (B.Z[2] - B.Z[0]) / Det; O.Uz = -(B.X[2] - B.X[0]) / Det; O.Vx = -(B.Z[1] - B.Z[0]) / Det; O.Vz = (B.X[1] - B.X[0]) / Det;
		O.Slack = Slack; O.Id = Cv.Id;
		for (long long Cj = static_cast<long long>(std::floor(O.Z0 / 2.0)); Cj <= static_cast<long long>(std::floor(O.Z1 / 2.0)); ++Cj)
			for (long long Ci = static_cast<long long>(std::floor(O.X0 / 2.0)); Ci <= static_cast<long long>(std::floor(O.X1 / 2.0)); ++Ci)
				OwnCells[CellKey(Ci, Cj)].push_back(int(OwnTris.size()));
		OwnTris.push_back(O);
	}
	const auto OwnHeight = [&](long long Id, double X, double Z, double Y, double& H)
	{
		const auto It = OwnCells.find(CellKey(static_cast<long long>(std::floor(X / 2.0)), static_cast<long long>(std::floor(Z / 2.0))));
		if (It == OwnCells.end()) return false;
		double Best = 1e18;
		for (int K : It->second)
		{
			const OwnTri& O = OwnTris[size_t(K)];
			if (X < O.X0 || X > O.X1 || Z < O.Z0 || Z > O.Z1 || O.Id != Id) continue;
			const double Px = X - O.Ax, Pz = Z - O.Az, W1 = Px * O.Ux + Pz * O.Uz, W2 = Px * O.Vx + Pz * O.Vz;
			if (W1 < -O.Slack || W2 < -O.Slack || W1 + W2 > 1.0 + O.Slack) continue;
			const double Yb = O.Ay + W1 * O.Y1 + W2 * O.Y2;
			if (std::fabs(Yb - Y) < 0.6) Best = std::fmin(Best, Yb);
		}
		if (Best > 1e17) return false;
		H = Best;
		return true;
	};
	const auto ApartAt = [&](double X, double Z)
	{
		const auto It = Tiles.find(CellKey(int(std::floor(X / WeldSize)), int(std::floor(Z / WeldSize))));
		return It == Tiles.end() ? WeldStorey : It->second->Apart;
	};
	const auto Rework = [&](RideMesh& From, bool Turf)
	{
		RideMesh To;
		To.OriginX = From.OriginX; To.OriginZ = From.OriginZ;
		const size_t Vn = From.Vertices();
		const bool HasA = From.Alpha.size() >= Vn, HasU = From.Uv1.size() >= Vn * 2;
		std::vector<uint32_t> Moved(Vn, uint32_t(-1));
		const auto Keep = [&](uint32_t V)
		{
			if (Moved[V] != uint32_t(-1)) return Moved[V];
			Moved[V] = uint32_t(To.Vertices());
			for (size_t K = 0; K < 3; ++K) { To.Pos.push_back(From.Pos[V * 3 + K]); To.Nrm.push_back(From.Nrm[V * 3 + K]); To.Col.push_back(From.Col[V * 3 + K]); }
			for (size_t K = 0; K < 2; ++K) To.Uv.push_back(From.Uv[V * 2 + K]);
			if (HasA) To.Alpha.push_back(From.Alpha[V]);
			if (HasU) { To.Uv1.push_back(From.Uv1[V * 2]); To.Uv1.push_back(From.Uv1[V * 2 + 1]); }
			return Moved[V];
		};
		size_t PartAt = 0;
		long long Id = 0;
		std::vector<int> Cut;
		std::vector<CutPoly> Bits, Next;
		std::vector<std::pair<uint32_t, long long>> Parts;
		struct Whole { std::vector<uint32_t> Pile; double Covered = 0.0; uint32_t Colour = 0; bool Mixed = false; };
		std::map<std::tuple<int, int, int>, Whole> Wholes;
		// (bits of one sheet: those of one plane drawn as their outline alone, each point's own looks kept)
		const auto Fewer = [&](const std::vector<uint32_t>& Pile, double Even)
		{
			std::vector<uint32_t> Left = Pile, Flush, Rest;
			while (!Left.empty())
			{
				double Big = 0.0, Pl[2] = {0.0, 0.0}, Po[3] = {0.0, 0.0, 0.0};
				const auto PosOf = [&To](uint32_t Q, int K) { return double(To.Pos[size_t(Q) * 3 + size_t(K)]); };
				for (size_t K = 0; K + 2 < Left.size(); K += 3)
				{
					const uint32_t A = Left[K], B = Left[K + 1], C = Left[K + 2];
					const double Ux = PosOf(B, 0) - PosOf(A, 0), Uy = PosOf(B, 1) - PosOf(A, 1), Uz = PosOf(B, 2) - PosOf(A, 2);
					const double Vx = PosOf(C, 0) - PosOf(A, 0), Vy = PosOf(C, 1) - PosOf(A, 1), Vz = PosOf(C, 2) - PosOf(A, 2), Det = Ux * Vz - Vx * Uz;
					if (std::fabs(Det) <= Big) continue;
					Big = std::fabs(Det);
					Pl[0] = (Uy * Vz - Vy * Uz) / Det; Pl[1] = (Ux * Vy - Vx * Uy) / Det;
					for (int Q = 0; Q < 3; ++Q) Po[Q] = PosOf(A, Q);
				}
				if (Big < 1e-6) { To.Idx.insert(To.Idx.end(), Left.begin(), Left.end()); break; }
				Flush.clear(); Rest.clear();
				for (size_t K = 0; K + 2 < Left.size(); K += 3)
				{
					bool Level = true;
					for (size_t Q = K; Q < K + 3; ++Q)
						Level = Level && std::fabs(Po[1] + Pl[0] * (PosOf(Left[Q], 0) - Po[0]) + Pl[1] * (PosOf(Left[Q], 2) - Po[2]) - PosOf(Left[Q], 1)) < Even;
					std::vector<uint32_t>& Into = Level ? Flush : Rest;
					Into.insert(Into.end(), {Left[K], Left[K + 1], Left[K + 2]});
				}
				if (Flush.empty()) { To.Idx.insert(To.Idx.end(), Left.begin(), Left.end()); break; }
				if (Flush.size() <= 6 || !Outline(To.Pos, Flush, To.Idx)) To.Idx.insert(To.Idx.end(), Flush.begin(), Flush.end());
				Left.swap(Rest);
			}
		};
		// (a sheet's tarmac done: each of the lattice's triangles it covers whole, once, drawn as one, the rest as cut)
		const auto Settle = [&]()
		{
			for (const auto& Wh : Wholes)
			{
				const int I = std::get<0>(Wh.first), J = std::get<1>(Wh.first), Hf = std::get<2>(Wh.first) & 1, Cell0 = std::get<2>(Wh.first) >> 1;
				const Whole& W = Wh.second;
				const double Cx[3] = {double(Hf == 0 ? I : I + Cell0), double(I + Cell0), double(I)}, Cz[3] = {double(J), double(Hf == 0 ? J : J + Cell0), double(J + Cell0)};
				uint32_t At[3] = {uint32_t(-1), uint32_t(-1), uint32_t(-1)};
				if (Cell0 > 0 && !W.Mixed && W.Pile.size() > 3 && std::fabs(W.Covered - 0.5 * Cell0 * Cell0) < 4e-3)
					for (uint32_t Q : W.Pile)
						for (int K = 0; K < 3; ++K)
							if (std::fabs(To.OriginX + double(To.Pos[Q * 3]) - Cx[K]) < 2e-3 && std::fabs(To.OriginZ + double(To.Pos[Q * 3 + 2]) - Cz[K]) < 2e-3) At[K] = Q;
				// (and only where it is flat: a road's crown runs through it)
				bool Flat = At[0] != uint32_t(-1) && At[1] != uint32_t(-1) && At[2] != uint32_t(-1);
				if (Flat)
				{
					const double Yo = To.Pos[At[2] * 3 + 1] + (Hf == 0 ? 0.0 : double(To.Pos[At[0] * 3 + 1]) - double(To.Pos[At[1] * 3 + 1]));
					const double Y00 = Hf == 0 ? double(To.Pos[At[0] * 3 + 1]) : Yo;
					const double Gx = (Hf == 0 ? double(To.Pos[At[1] * 3 + 1]) - Y00 : double(To.Pos[At[1] * 3 + 1]) - double(To.Pos[At[2] * 3 + 1])) / Cell0;
					const double Gz = (Hf == 0 ? double(To.Pos[At[2] * 3 + 1]) - Y00 : double(To.Pos[At[1] * 3 + 1]) - double(To.Pos[At[0] * 3 + 1])) / Cell0;
					const double Bx = Cx[Hf == 0 ? 0 : 1], Bz = Cz[Hf == 0 ? 0 : 1], By = Hf == 0 ? Y00 : double(To.Pos[At[1] * 3 + 1]);
					for (uint32_t Q : W.Pile)
					{
						// (it may pass under the bits by more than over them: paint lies on their heights)
						const double Over = By + Gx * (To.OriginX + double(To.Pos[Q * 3]) - Bx) + Gz * (To.OriginZ + double(To.Pos[Q * 3 + 2]) - Bz) - double(To.Pos[Q * 3 + 1]);
						if (Over > 0.003 || Over < -0.010) { Flat = false; break; }
					}
				}
				if (Flat) To.Idx.insert(To.Idx.end(), {At[0], At[2], At[1]});
				else if (W.Mixed || W.Pile.size() <= 6 || W.Pile.size() > 2400) To.Idx.insert(To.Idx.end(), W.Pile.begin(), W.Pile.end());
				else
				{
					Fewer(W.Pile, 0.007);
				}
			}
			Wholes.clear();
		};
		// (the painted marks, each a run of triangles that touch: a short one that another road hides much of is left out
		// altogether, not drawn as shards)
		std::vector<int> MarkOf(From.Idx.size() / 3, -1);
		struct Mark { double X0 = 1e18, X1 = -1e18, Z0 = 1e18, Z1 = -1e18, Whole = 0.0, Kept = 0.0; };
		std::vector<Mark> Marks;
		struct Run { size_t Begin, End; int Of; };
		std::vector<Run> Runs;
		if (!Turf)
		{
			std::vector<int> Up;
			const auto Root = [&Up](int A) { while (Up[size_t(A)] != A) { Up[size_t(A)] = Up[size_t(Up[size_t(A)])]; A = Up[size_t(A)]; } return A; };
			std::unordered_map<long long, int> Corners;
			size_t PartIn = 0;
			for (size_t T = 0; T + 2 < From.Idx.size(); T += 3)
			{
				for (; PartIn < From.Parts.size() && From.Parts[PartIn].first <= T; ++PartIn) Corners.clear();
				if (LookOf(&From.Col[From.Idx[T] * 3]) != ELook::Line) continue;
				const int Me = int(Up.size());
				Up.push_back(Me);
				MarkOf[T / 3] = Me;
				for (size_t K = 0; K < 3; ++K)
				{
					const size_t Vk = size_t(From.Idx[T + K]) * 3;
					const auto Put = Corners.emplace(CellKey(static_cast<long long>(std::lround(double(From.Pos[Vk]) * 50.0)), static_cast<long long>(std::lround(double(From.Pos[Vk + 2]) * 50.0))), Me);
					if (!Put.second) Up[size_t(Root(Me))] = Root(Put.first->second);
				}
			}
			Marks.resize(Up.size());
			for (size_t T = 0; T < MarkOf.size(); ++T)
			{
				if (MarkOf[T] < 0) continue;
				MarkOf[T] = Root(MarkOf[T]);
				Mark& Mk = Marks[size_t(MarkOf[T])];
				for (size_t K = 0; K < 3; ++K)
				{
					const size_t Vk = size_t(From.Idx[T * 3 + K]) * 3;
					Mk.X0 = std::fmin(Mk.X0, double(From.Pos[Vk])); Mk.X1 = std::fmax(Mk.X1, double(From.Pos[Vk]));
					Mk.Z0 = std::fmin(Mk.Z0, double(From.Pos[Vk + 2])); Mk.Z1 = std::fmax(Mk.Z1, double(From.Pos[Vk + 2]));
				}
			}
		}
		for (size_t T = 0; T + 2 < From.Idx.size(); T += 3)
		{
			while (PartAt < From.Parts.size() && From.Parts[PartAt].first <= T) { Settle(); Id = From.Parts[PartAt++].second; Parts.emplace_back(uint32_t(To.Idx.size()), Id); }
			uint32_t V[3] = {From.Idx[T], From.Idx[T + 1], From.Idx[T + 2]};
			ELook Look = Turf ? ELook::Soft : LookOf(&From.Col[V[0] * 3]);
			// (a post in the paint's white is no paint)
			if (Look == ELook::Line)
			{
				const float* Pa = &From.Pos[V[0] * 3], * Pb = &From.Pos[V[1] * 3], * Pc = &From.Pos[V[2] * 3];
				const double Ux = Pb[0] - Pa[0], Uy = Pb[1] - Pa[1], Uz = Pb[2] - Pa[2], Vx = Pc[0] - Pa[0], Vy = Pc[1] - Pa[1], Vz = Pc[2] - Pa[2];
				const double Nx = Uy * Vz - Uz * Vy, Ny = Uz * Vx - Ux * Vz, Nz = Ux * Vy - Uy * Vx;
				if (Ny * Ny < 0.5 * (Nx * Nx + Ny * Ny + Nz * Nz) && std::fmax(std::fabs(Uy), std::fabs(Vy)) > 0.08) Look = ELook::Other;
			}
			// (tarmac folded back under itself turned face up: the game culls it, a hole)
			if (Look == ELook::Base)
			{
				const float* Pa = &From.Pos[V[0] * 3], * Pb = &From.Pos[V[1] * 3], * Pc = &From.Pos[V[2] * 3];
				if ((Pb[0] - Pa[0]) * (Pc[2] - Pa[2]) - (Pc[0] - Pa[0]) * (Pb[2] - Pa[2]) > 0.0f) std::swap(V[1], V[2]);
			}
			CutPoly P(3);
			for (int K = 0; K < 3; ++K)
			{
				P[size_t(K)].X = From.OriginX + double(From.Pos[V[K] * 3]); P[size_t(K)].Y = double(From.Pos[V[K] * 3 + 1]); P[size_t(K)].Z = From.OriginZ + double(From.Pos[V[K] * 3 + 2]);
				for (int W = 0; W < 3; ++W) P[size_t(K)].W[W] = W == K ? 1.0 : 0.0;
			}
			const double Px0 = std::min({P[0].X, P[1].X, P[2].X}), Px1 = std::max({P[0].X, P[1].X, P[2].X}), Pz0 = std::min({P[0].Z, P[1].Z, P[2].Z}), Pz1 = std::max({P[0].Z, P[1].Z, P[2].Z});
			const double Apart = ApartAt(0.5 * (Px0 + Px1), 0.5 * (Pz0 + Pz1));
			// The sheets that cut it: tarmac and paint by any that comes before its own, grass and kerbs by every one.
			Cut.clear();
			if (Look != ELook::Other)
			{
				double Gives = 0.0, Rank = 0.0;
				WeldRankOf(Id, Gives, Rank);
				for (long long Cj = static_cast<long long>(std::floor(Pz0 / WeldCell)); Cj <= static_cast<long long>(std::floor(Pz1 / WeldCell)); ++Cj)
					for (long long Ci = static_cast<long long>(std::floor(Px0 / WeldCell)); Ci <= static_cast<long long>(std::floor(Px1 / WeldCell)); ++Ci)
					{
						const auto It = Cells.find(CellKey(Ci, Cj));
						if (It == Cells.end()) continue;
						for (int K : It->second)
						{
							const Cover& Cv = Covers[size_t(K)];
							if (Cv.Id == Id) continue;
							if (Look != ELook::Soft && !(Cv.Rank < Rank || (Cv.Rank == Rank && Cv.Id < Id))) continue;
							const BaseTri& B = *Cv.B;
							if (std::max({B.X[0], B.X[1], B.X[2]}) < Px0 || std::min({B.X[0], B.X[1], B.X[2]}) > Px1 || std::max({B.Z[0], B.Z[1], B.Z[2]}) < Pz0 || std::min({B.Z[0], B.Z[1], B.Z[2]}) > Pz1) continue;
							const double Ym = (P[0].Y + P[1].Y + P[2].Y) / 3.0, Yb = (B.Y[0] + B.Y[1] + B.Y[2]) / 3.0;
							// (its height there on the other's plane, held within it)
							if (std::fabs(Ym - Yb) > Apart + 0.12 * (Length2(Px1 - Px0, Pz1 - Pz0) + Length2(B.X[1] - B.X[0], B.Z[1] - B.Z[0]))) continue;
							Cut.push_back(K);
						}
					}
				std::sort(Cut.begin(), Cut.end());
				Cut.erase(std::unique(Cut.begin(), Cut.end()), Cut.end());
			}
			// Whether the welded height applies to it.
			bool Set = false;
			const bool Corner = (Id & 7) == WeldFill;   // (set already)
			for (int J = int(std::floor(Pz0)); J <= int(std::floor(Pz1)) + 1 && !Set && !Corner; ++J)
				for (int I = int(std::floor(Px0)); I <= int(std::floor(Px1)) + 1 && !Set; ++I)
				{
					const WeldTile* Tl = nullptr;
					size_t L = 0;
					Set = Node(I, J, Tl, L) && (Tl->S[L] > 0.0f || Tl->D[L] != 0.0f);
				}
			Mark* const Mine = Look == ELook::Line && MarkOf[T / 3] >= 0 ? &Marks[size_t(MarkOf[T / 3])] : nullptr;
			const size_t Began = To.Idx.size();
			if (Mine != nullptr) { Mine->Whole += Size(P); if (Cut.empty()) Mine->Kept += Size(P); }
			if (Cut.empty() && !Set)
			{
				for (int K = 0; K < 3; ++K) { const uint32_t Q = Keep(V[K]); To.Idx.push_back(Q); }
				if (Mine != nullptr) Runs.push_back({Began, To.Idx.size(), MarkOf[T / 3]});
				continue;
			}
			Bits.assign(1, P);
			CutPoly In, Rest;
			bool Touched = false;
			for (int K : Cut)
			{
				const BaseTri& B = *Covers[size_t(K)].B;
				Next.clear();
				for (const CutPoly& Bit : Bits)
				{
					// (clear of it altogether: whole; else what lies outside each of its edges in turn is kept)
					CutPoly Left = Bit;
					std::vector<CutPoly> Kept;
					for (int E = 0; E < 3 && !Left.empty(); ++E)
					{
						const double Dx = B.X[(E + 1) % 3] - B.X[E], Dz = B.Z[(E + 1) % 3] - B.Z[E], Len = Length2(Dx, Dz);
						if (Len < 1e-9) continue;
						const double Nx = -Dz / Len, Nz = Dx / Len, Nd = B.X[E] * Nx + B.Z[E] * Nz + (B.Rim[E] ? (Look == ELook::Line ? PaintTuck : WeldTuck) : 0.0);
						Halve(Left, Nx, Nz, Nd, &In, &Rest);
						if (Rest.size() >= 3 && Size(Rest) > 1e-6) Kept.push_back(Rest);
						Left = In;
					}
					if (Left.size() < 3 || Size(Left) <= 1e-6) { Next.push_back(Bit); continue; }
					Touched = true;
					Next.insert(Next.end(), Kept.begin(), Kept.end());
				}
				Bits.swap(Next);
				if (Bits.empty()) break;
			}
			if (Mine != nullptr && !Cut.empty()) for (const CutPoly& Bit : Bits) Mine->Kept += Size(Bit);
			if (Touched && Bits.size() > 1) Rejoin(Bits);
			if (!Touched && !Set)
			{
				for (int K = 0; K < 3; ++K) { const uint32_t Q = Keep(V[K]); To.Idx.push_back(Q); }
				if (Mine != nullptr) Runs.push_back({Began, To.Idx.size(), MarkOf[T / 3]});
				continue;
			}
			// (Pile: the tarmac's bits kept by the lattice's triangles, a whole one's drawn as one: a finely split junction's
			// piece cut on the lattice was six times its own triangles)
			const auto Emit = [&](const CutPoly& Bit, const Block* By = nullptr, std::vector<uint32_t>* Pile = nullptr, double* Covered = nullptr)
			{
				if (Bit.size() < 3 || Size(Bit) < 1e-6) return;
				const uint32_t First = uint32_t(To.Vertices());
				for (const CutPt& C : Bit)
				{
					double Y = C.Y, Nr[3];
					for (size_t K = 0; K < 3; ++K) Nr[K] = C.W[0] * From.Nrm[V[0] * 3 + K] + C.W[1] * From.Nrm[V[1] * 3 + K] + C.W[2] * From.Nrm[V[2] * 3 + K];
					if (Set)
					{
						const Sampled S = Sample(C.X, C.Z, By);
						double Hs = 0.0;
						if (S.S > 0.0 && (OwnHeight(Id, C.X, C.Z, C.Y, Hs) || (std::fabs(S.H - C.Y) < (Look == ELook::Base ? Apart : Look == ELook::Line ? 0.5 : -1.0) && (Hs = C.Y) == C.Y)))
						{
							// (tarmac on the surface itself, but a hair over it for a decal in its colour: a sheet lying over itself, or
							// standing in a wall between its own points, comes down flat; a line a little over it, a kerb as high as it is)
							const double Lift = Look == ELook::Base ? std::clamp(C.Y - Hs, 0.0, 0.008) : Look == ELook::Line ? std::clamp(C.Y - Hs, 0.006, 0.03) : C.Y - Hs;
							Y += S.S * (S.H + Lift - C.Y) + (1.0 - S.S) * S.D;
						}
						else Y += S.D;
						if (Look != ELook::Other && Nr[1] > 0.7 && S.S > 0.0)
						{
							const double Nl = std::sqrt(S.Gx * S.Gx + 1.0 + S.Gz * S.Gz);
							Nr[0] += (-S.Gx / Nl - Nr[0]) * S.S; Nr[1] += (1.0 / Nl - Nr[1]) * S.S; Nr[2] += (-S.Gz / Nl - Nr[2]) * S.S;
						}
					}
					To.Pos.push_back(float(C.X - To.OriginX)); To.Pos.push_back(float(Y)); To.Pos.push_back(float(C.Z - To.OriginZ));
					for (size_t K = 0; K < 3; ++K)
					{
						To.Nrm.push_back(float(Nr[K]));
						To.Col.push_back(float(C.W[0] * From.Col[V[0] * 3 + K] + C.W[1] * From.Col[V[1] * 3 + K] + C.W[2] * From.Col[V[2] * 3 + K]));
					}
					for (size_t K = 0; K < 2; ++K) To.Uv.push_back(float(C.W[0] * From.Uv[V[0] * 2 + K] + C.W[1] * From.Uv[V[1] * 2 + K] + C.W[2] * From.Uv[V[2] * 2 + K]));
					if (HasA) To.Alpha.push_back(float(C.W[0] * From.Alpha[V[0]] + C.W[1] * From.Alpha[V[1]] + C.W[2] * From.Alpha[V[2]]));
					if (HasU) for (size_t K = 0; K < 2; ++K) To.Uv1.push_back(float(C.W[0] * From.Uv1[V[0] * 2 + K] + C.W[1] * From.Uv1[V[1] * 2 + K] + C.W[2] * From.Uv1[V[2] * 2 + K]));
				}
				for (uint32_t K = 1; K + 1 < Bit.size(); ++K) (Pile != nullptr ? *Pile : To.Idx).insert((Pile != nullptr ? *Pile : To.Idx).end(), {First, First + K, First + K + 1});
				if (Covered != nullptr)
					for (size_t K = 1; K + 1 < Bit.size(); ++K) *Covered += 0.5 * std::fabs((Bit[K].X - Bit[0].X) * (Bit[K + 1].Z - Bit[0].Z) - (Bit[K + 1].X - Bit[0].X) * (Bit[K].Z - Bit[0].Z));
			};
			// (tarmac cut but not moved: piled by the 2 m square its middle lies in, to be drawn as few)
			const auto Loose = [&](const CutPoly& Bit)
			{
				if (Bit.size() < 3) return;
				double Mx = 0.0, Mz = 0.0;
				for (const CutPt& C : Bit) { Mx += C.X; Mz += C.Z; }
				Whole& Wh = Wholes[std::make_tuple(int(std::floor(Mx / double(Bit.size()) / 2.0)), int(std::floor(Mz / double(Bit.size()) / 2.0)), 0)];
				if (Wh.Pile.empty()) Wh.Colour = V[0];
				else if (std::fabs(From.Col[V[0] * 3] - From.Col[Wh.Colour * 3]) > 1e-4f) Wh.Mixed = true;
				Emit(Bit, nullptr, &Wh.Pile, &Wh.Covered);
			};
			std::vector<uint32_t> Bitty;   // (grass's and paint's bits, from this one triangle: its looks run even over them)
			const bool Fuse = Look == ELook::Soft || Look == ELook::Line;
			for (const CutPoly& Bit : Bits)
			{
				if (!Set || Look == ELook::Other) { if (Look == ELook::Base && !Turf) Loose(Bit); else Emit(Bit, nullptr, Fuse ? &Bitty : nullptr); continue; }
				// (cut on the lattice: 2 m blocks, each its two triangles, or its four squares' where it is a fine one)
				const auto CutBy = [&](const auto& Again, const CutPoly& Whole0, int Cell0) -> void
				{
					double Bx0 = 1e18, Bx1 = -1e18, Bz0 = 1e18, Bz1 = -1e18;
					for (const CutPt& C : Whole0) { Bx0 = std::fmin(Bx0, C.X); Bx1 = std::fmax(Bx1, C.X); Bz0 = std::fmin(Bz0, C.Z); Bz1 = std::fmax(Bz1, C.Z); }
					CutPoly Row = Whole0, Up, Down, Left, Right, Half0, Half1;
					for (int J = int(std::floor((Bz0 + 1e-9) / Cell0)) * Cell0; double(J) < Bz1 - 1e-9 && !Row.empty(); J += Cell0)
					{
						Halve(Row, 0.0, 1.0, double(J + Cell0), &Down, &Up);
						Row = Down;
						CutPoly Col = Up;
						for (int I = int(std::floor((Bx0 + 1e-9) / Cell0)) * Cell0; double(I) < Bx1 - 1e-9 && !Col.empty(); I += Cell0)
						{
							Halve(Col, 1.0, 0.0, double(I + Cell0), &Right, &Left);
							Col = Right;
							if (Left.size() < 3) continue;
							if (Cell0 >= 2)
							{
								// (nothing moves in it: as it is; a fine block in it, or bigger than 2 m: cut on)
								bool Moves = false, Finer = Cell0 > 2;
								for (int Bj = J; Bj < J + Cell0 && !Moves; Bj += 2)
									for (int Bi = I; Bi < I + Cell0 && !Moves; Bi += 2)
									{
										const WeldTile* Tl = nullptr;
										size_t L = 0;
										if (!Node(Bi, Bj, Tl, L)) continue;
										const int Fi = (Bi - int(std::floor(double(Bi) / WeldSize)) * WeldSize) / 2, Fj = (Bj - int(std::floor(double(Bj) / WeldSize)) * WeldSize) / 2;
										if (Tl->Fine[size_t(Fj) * (WeldSize / 2) + size_t(Fi)]) { Moves = Finer = true; break; }
										for (int K = 0; K < 4 && !Moves; ++K) { const WeldTile* Tk = nullptr; size_t Lk = 0; Moves = Node(Bi + (K & 1) * 2, Bj + (K >> 1) * 2, Tk, Lk) && (Tk->D[Lk] != 0.0f || Tk->S[Lk] > 0.0f); }
									}
								if (!Moves) { if (Look == ELook::Base && !Turf) Loose(Left); else Emit(Left, nullptr, Fuse ? &Bitty : nullptr); continue; }
								if (Finer && (Cell0 == 2 || !FlatBlock(I, J, Cell0))) { const CutPoly Inner = Left; Again(Again, Inner, Cell0 / 2); continue; }
							}
							const Block Here{I, J, Cell0};
							Halve(Left, 1.0, 1.0, double(I + J + Cell0), &Half1, &Half0);
							for (int Hf = 0; Hf < 2; ++Hf)
							{
								const CutPoly& Hp = Hf == 0 ? Half0 : Half1;
								if (Hp.size() < 3) continue;
								if (Look != ELook::Base || Turf) { Emit(Hp, &Here, Fuse ? &Bitty : nullptr); continue; }
								Whole& Wh = Wholes[std::make_tuple(I, J, Hf + Cell0 * 2)];
								if (Wh.Pile.empty()) Wh.Colour = V[0];
								else if (std::fabs(From.Col[V[0] * 3] - From.Col[Wh.Colour * 3]) > 1e-4f) Wh.Mixed = true;
								Emit(Hp, &Here, &Wh.Pile, &Wh.Covered);
							}
						}
					}
				};
				CutBy(CutBy, Bit, 8);
			}
			if (Bitty.size() > 6 && Bitty.size() < 6000) Fewer(Bitty, 0.004); else To.Idx.insert(To.Idx.end(), Bitty.begin(), Bitty.end());
			if (Mine != nullptr) Runs.push_back({Began, To.Idx.size(), MarkOf[T / 3]});
		}
		Settle();
		{
			std::vector<uint32_t> Left;
			size_t At = 0, PartNow = 0;
			for (const Run& Rn : Runs)
			{
				const Mark& Mk = Marks[size_t(Rn.Of)];
				if (Mk.Kept > 0.75 * Mk.Whole || Length2(Mk.X1 - Mk.X0, Mk.Z1 - Mk.Z0) > 9.0 || Rn.End == Rn.Begin) continue;
				for (; PartNow < Parts.size() && Parts[PartNow].first <= Rn.Begin; ++PartNow) Parts[PartNow].first = uint32_t(Left.size() + Parts[PartNow].first - At);
				Left.insert(Left.end(), To.Idx.begin() + long(At), To.Idx.begin() + long(Rn.Begin));
				At = Rn.End;
			}
			if (At > 0)
			{
				for (; PartNow < Parts.size(); ++PartNow) Parts[PartNow].first = uint32_t(Left.size() + Parts[PartNow].first - At);
				Left.insert(Left.end(), To.Idx.begin() + long(At), To.Idx.end());
				To.Idx.swap(Left);
			}
		}
		// (the points no triangle uses any more left out)
		{
			const size_t Tn = To.Vertices();
			std::vector<uint32_t> New(Tn, uint32_t(-1));
			uint32_t Next1 = 0;
			for (uint32_t& Q : To.Idx) { if (New[Q] == uint32_t(-1)) New[Q] = 0; }
			for (size_t Q = 0; Q < Tn; ++Q)
			{
				if (New[Q] == uint32_t(-1)) continue;
				const size_t At = Next1;
				New[Q] = Next1++;
				if (At == Q) continue;
				for (size_t K = 0; K < 3; ++K) { To.Pos[At * 3 + K] = To.Pos[Q * 3 + K]; To.Nrm[At * 3 + K] = To.Nrm[Q * 3 + K]; To.Col[At * 3 + K] = To.Col[Q * 3 + K]; }
				for (size_t K = 0; K < 2; ++K) { To.Uv[At * 2 + K] = To.Uv[Q * 2 + K]; if (HasU) To.Uv1[At * 2 + K] = To.Uv1[Q * 2 + K]; }
				if (HasA) To.Alpha[At] = To.Alpha[Q];
			}
			To.Pos.resize(size_t(Next1) * 3); To.Nrm.resize(size_t(Next1) * 3); To.Col.resize(size_t(Next1) * 3); To.Uv.resize(size_t(Next1) * 2);
			if (HasA) To.Alpha.resize(Next1);
			if (HasU) To.Uv1.resize(size_t(Next1) * 2);
			for (uint32_t& Q : To.Idx) Q = New[Q];
		}
		To.Parts = Parts;
		From.Pos.swap(To.Pos); From.Nrm.swap(To.Nrm); From.Uv.swap(To.Uv); From.Col.swap(To.Col); From.Idx.swap(To.Idx); From.Parts.swap(To.Parts);
		if (HasA) From.Alpha.swap(To.Alpha);
		if (HasU) From.Uv1.swap(To.Uv1);
	};
#if !defined(_MSC_VER)
	const size_t Before = M.Idx.size() / 3;
#endif
#if !defined(_MSC_VER)
	int Seen[2][4] = {};
	const auto CountLooks = [&](int W) { for (size_t T = 0; T + 2 < M.Idx.size(); T += 3) ++Seen[W][int(LookOf(&M.Col[M.Idx[T] * 3]))]; };
	if (std::getenv("WELD_DBG") != nullptr) CountLooks(0);
#endif
	Rework(M, false);
#if !defined(_MSC_VER)
	if (std::getenv("WELD_DBG") != nullptr) CountLooks(1);
	if (std::getenv("WELD_DBG") != nullptr) std::printf("weld piece %lld: %zu triangles to %zu looks %d>%d %d>%d %d>%d %d>%d\n", Key, Before, M.Idx.size() / 3, Seen[0][0], Seen[1][0], Seen[0][1], Seen[1][1], Seen[0][2], Seen[1][2], Seen[0][3], Seen[1][3]);
#endif
	if (M.Turf && M.Turf->Vertices() > 0) Rework(*M.Turf, true);
}

double RidePlan::WeldHeight(double X, double Z, double Own) const
{
	// (never made for the asking: the traffic asks on the game's own thread, and only near the rider does it show, where
	// the road pieces have made it)
	if (!WeldsRoads()) return Own;
	const int Ti = int(std::floor(X / WeldSize)), Tj = int(std::floor(Z / WeldSize));
	const std::shared_ptr<const WeldTile> T = WeldTileAt(Ti, Tj, false);
	if (!T || T->H.empty()) return Own;
	const int I = std::clamp(int(std::floor(X)) - Ti * WeldSize, 0, WeldSize - 1), J = std::clamp(int(std::floor(Z)) - Tj * WeldSize, 0, WeldSize - 1);
	const double Fx = X - Ti * double(WeldSize) - I, Fz = Z - Tj * double(WeldSize) - J;
	const double Wt[4] = {(1.0 - Fx) * (1.0 - Fz), Fx * (1.0 - Fz), (1.0 - Fx) * Fz, Fx * Fz};
	double S = 0.0, H = 0.0, D = 0.0;
	for (int K = 0; K < 4; ++K)
	{
		const size_t L = size_t(J + (K >> 1)) * (WeldSize + 1) + size_t(I + (K & 1));
		S += Wt[K] * T->S[L]; H += Wt[K] * T->S[L] * T->H[L]; D += Wt[K] * T->D[L];
	}
	const double Set = H + (1.0 - S) * (Own + D);
	return std::fabs(Set - Own) < T->Apart ? Set : Own;   // (another storey's)
}

double RidePlan::WeldGround(double X, double Z, double Step, double Out) const
{
	if (WeldOff || WeldRawDepth > 0 || Weld == nullptr || std::isnan(Out) || Step > 4.5) return Out;
	// The tarmac's lattice points one square of the land's round this point: their mean slope, and the land here kept
	// under the plane of that slope through the lowest of them, so no straight edge of the land's stands through.
	const int Reach = 5;
	const int Ci = int(std::lround(X)), Cj = int(std::lround(Z));
	std::shared_ptr<const WeldTile> T;
	int Hi = 0, Hj = 0;
	double Gx = 0.0, Gz = 0.0, W = 0.0;
	struct Pt { double Dx, Dz, H; };
	Pt Pts[(2 * Reach + 1) * (2 * Reach + 1)];
	int Count = 0;
	bool Set = false;
	for (int J = Cj - Reach; J <= Cj + Reach; ++J)
		for (int I = Ci - Reach; I <= Ci + Reach; ++I)
		{
			const int Ti = int(std::floor(double(I) / WeldSize)), Tj = int(std::floor(double(J) / WeldSize));
			if (!T || Ti != Hi || Tj != Hj) { T = WeldTileAt(Ti, Tj, true); Hi = Ti; Hj = Tj; }
			if (T->H.empty()) continue;
			const size_t L = size_t(J - Tj * WeldSize) * (WeldSize + 1) + size_t(I - Ti * WeldSize);
			if (!T->On[L]) continue;
			Set = Set || T->S[L] > 0.0f || T->D[L] != 0.0f;
			Gx += T->Gx[L]; Gz += T->Gz[L]; W += 1.0;
			Pts[Count++] = {double(I) - X, double(J) - Z, T->H[L]};
		}
	if (!Set) return Out;
	Gx /= W; Gz /= W;
	double Least = 1e18;
	for (int K = 0; K < Count; ++K) Least = std::fmin(Least, Pts[K].H - Gx * Pts[K].Dx - Gz * Pts[K].Dz);
	return std::fmin(Out, Least - FlushSink);
}

bool RidePlan::WeldMaking() { return WeldRawDepth > 0; }

bool RidePlan::WeldsRoads() const { return !WeldOff && WeldRawDepth == 0 && Weld != nullptr && WholeJunctions; }

void RidePlan::RoadPieceRaw(int Which, int First, int Last, RideMesh& Out) const
{
	RawScope Raw;
	RoadPieceUnwelded(Which, First, Last, Out);
}

void RidePlan::RoadPiece(int Which, int First, int Last, RideMesh& Out) const
{
	if (!WeldsRoads()) { RoadPieceUnwelded(Which, First, Last, Out); return; }
#if !defined(_MSC_VER)
	const auto T0 = std::chrono::steady_clock::now();
#endif
	RoadPieceRaw(Which, First, Last, Out);
#if !defined(_MSC_VER)
	const auto T1 = std::chrono::steady_clock::now();
#endif
	long long Key = -1;
	if (First % WeldPoints == 0 && Last == std::min(First + WeldPoints, int(RoadOf(Which).size()) - 1))
	{
		// (kept for its neighbours, who need it unwelded)
		const std::shared_ptr<WeldRaw> Made = std::make_shared<WeldRaw>();
		WeldRawOf(Out, *Made);
		Key = static_cast<long long>(Which) * 4096 + First / WeldPoints;
		WeldKeep(Key, Made);
	}
	WeldPiece(Key, Out);
#if !defined(_MSC_VER)
	if (std::getenv("WELD_DBG") != nullptr)
		std::printf("weld time %lld: made %.1f ms, welded %.1f ms\n", Key, std::chrono::duration<double, std::milli>(T1 - T0).count(), std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - T1).count());
#endif
	VergeLandColours(Out);
}
} // namespace TorqueWorld
