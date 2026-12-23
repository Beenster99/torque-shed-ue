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
#include <cmath>
#include <cstdlib>
#include <list>
#include <mutex>
#include <unordered_map>
#include <unordered_set>

namespace TorqueWorld
{
namespace
{
#if defined(_MSC_VER)
const bool WeldOff = false;
#else
const bool WeldOff = std::getenv("WELD_OFF") != nullptr;   // (the cloud checker can compare without it; never in the game)
#endif

constexpr double WeldStep = 0.5;       // the solve's grid (m); every second point is the mesh's lattice
constexpr double WeldLattice = 1.0;
constexpr int WeldSize = 32;           // a tile (m)
constexpr double WeldPad = 13.0;       // the solve's margin round a tile (m): a difference past it has faded
constexpr double WeldStorey = 1.2;     // sheets further apart than this in height are two storeys, not one surface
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
};

long long CellKey(long long I, long long J) { return I * 4000037LL + J; }
} // namespace

// One road piece's tarmac before welding, by the sheets it is made of.
struct RidePlan::WeldRaw
{
	std::vector<BaseTri> Tris;
	std::vector<long long> Parts;   // each sheet's id (WeldPart)
	std::vector<double> Gives;      // how stiff it is: a stiff sheet keeps its height, the rest come to it
	std::vector<double> Rank;       // which comes first (the lowest covers the rest)
	double X0 = 1e18, Z0 = 1e18, X1 = -1e18, Z1 = -1e18;
};

struct RidePlan::WeldTile
{
	// The lattice (WeldSize + 1 points a side): the welded height, what the tarmac was raised by, how much of it
	// applies (0: every sheet's own height), whether tarmac lies there and its slope.
	bool Any = false;     // (some of it applies)
	bool Two = false;     // (more than one sheet lies here: cut, whether or not the heights differ)
	std::vector<float> H, D, S, Gx, Gz;
	std::vector<char> On;
	std::vector<std::shared_ptr<const WeldRaw>> Round;   // the pieces whose tarmac reaches it
};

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
		if (LookOf(C) != ELook::Base) continue;
		BaseTri B;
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
	SolveWeldTile(Ti, Tj, *Made);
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
			for (int I = C * WeldPoints; I <= std::min((C + 1) * WeldPoints, int(Pts.size()) - 1) && !Close; ++I)
			{
				const P2& P = Pts[size_t(I)].At;
				Close = P.X > X0 - 20.0 && P.X < X1 + 20.0 && P.Z > Z0 - 20.0 && P.Z < Z1 + 20.0;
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
	std::vector<std::vector<int>> TrisOf;
	std::vector<std::vector<const BaseTri*>> Of;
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
		}
	}
	if (Sheets.size() < 2) return;
	const size_t Nn = size_t(N) * N;
	std::vector<unsigned char> Count(Nn, 0);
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
			const double Longest = std::fmax(std::hypot(B->X[1] - B->X[0], B->Z[1] - B->Z[0]), std::fmax(std::hypot(B->X[2] - B->X[1], B->Z[2] - B->Z[1]), std::hypot(B->X[0] - B->X[2], B->Z[0] - B->Z[2])));
			const bool Sliver = Det < 0.1 * Longest || std::hypot(Gx, Gz) > 0.6;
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
					if (Slot[C] >= 0 && size_t(Slot[C]) < S.At.size() && S.At[size_t(Slot[C])] == int(C))
					{
						const size_t Q = size_t(Slot[C]);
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
	bool Differ = false;
	std::vector<char> Storey(Nn, 0);
	const int Skip = int(WeldPad / WeldStep) - 2;
	for (int J = 0; J < N; ++J)
		for (int I = 0; I < N; ++I)
		{
			const size_t C = size_t(J) * N + size_t(I);
			if (Count[C] < 2) continue;
			if (I >= Skip && J >= Skip && I < N - Skip && J < N - Skip) Out.Two = true;
			if (High[C] - Low[C] > float(WeldStorey)) Storey[C] = 1;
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
	// The lattice: where it applies (a difference here or within 2 m, easing out).
	const int Pad = int(std::lround(WeldPad / WeldStep));
	const int Two = int(std::lround(WeldLattice / WeldStep));
	std::vector<char> Hot(Nn, 0);
	if (Differ)
		for (size_t C = 0; C < Nn; ++C)
			Hot[C] = Known[C] && !Bars[C] && (std::fabs(D[C]) > 0.003f || (Count[C] > 1 && High[C] - Low[C] > 0.003f)) ? 1 : 0;
	for (int J = 0; J < Ln; ++J)
		for (int I = 0; I < Ln; ++I)
		{
			const int Gi = Pad + I * Two, Gj = Pad + J * Two;
			const size_t C = size_t(Gj) * N + size_t(Gi), L = size_t(J) * Ln + size_t(I);
			if (!Known[C]) continue;
			Out.On[L] = Ws[C] > 0.0 ? 1 : 0;
			Out.D[L] = D[C];
			Out.H[L] = float(Sum[C]) + D[C];
			const auto DAt = [&](int A, int B) { const size_t Q = size_t(B) * N + size_t(A); return Known[Q] ? double(D[Q]) : double(D[C]); };
			Out.Gx[L] = float(Gxs[C] + (DAt(Gi + 1, Gj) - DAt(Gi - 1, Gj)) / (2.0 * WeldStep));
			Out.Gz[L] = float(Gzs[C] + (DAt(Gi, Gj + 1) - DAt(Gi, Gj - 1)) / (2.0 * WeldStep));
			if (!Differ || Bars[C]) continue;
			double Best = 1e9;
			for (int Dj = -8; Dj <= 8; ++Dj)
				for (int Di = -8; Di <= 8; ++Di)
					if (Hot[size_t((Gj + Dj) * N + Gi + Di)]) Best = std::fmin(Best, std::hypot(Di, Dj) * WeldStep);
			Out.S[L] = float(std::clamp((4.0 - Best) / 2.0, 0.0, 1.0));
			if (Out.S[L] > 0.0f) Out.Any = true;
		}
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

void RidePlan::WeldPiece(int Which, RideMesh& M) const
{
	(void)Which;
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
	const auto Sample = [&](double X, double Z)
	{
		// (as the lattice's triangles lie: A B across the top, C D below, A C B and B C D)
		const int I = int(std::floor(X)), J = int(std::floor(Z));
		const double Fx = X - I, Fz = Z - J;
		const bool Upper = Fx + Fz <= 1.0;
		const double Wt[4] = {Upper ? 1.0 - Fx - Fz : 0.0, Upper ? Fx : 1.0 - Fz, Upper ? Fz : 1.0 - Fx, Upper ? 0.0 : Fx + Fz - 1.0};
		Sampled Out;
		for (int K = 0; K < 4; ++K)
		{
			if (Wt[K] <= 0.0) continue;
			const WeldTile* T = nullptr;
			size_t L = 0;
			if (!Node(I + (K & 1), J + (K >> 1), T, L)) continue;
			Out.H += Wt[K] * T->H[L]; Out.D += Wt[K] * T->D[L]; Out.S += Wt[K] * T->S[L]; Out.Gx += Wt[K] * T->Gx[L]; Out.Gz += Wt[K] * T->Gz[L];
		}
		return Out;
	};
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
	// A sheet's own height at a point (its lowest there; within 3 cm of its edge too), false off it.
	const auto OwnHeight = [&](long long Id, double X, double Z, double Y, double& H)
	{
		const auto It = Cells.find(CellKey(static_cast<long long>(std::floor(X / WeldCell)), static_cast<long long>(std::floor(Z / WeldCell))));
		if (It == Cells.end()) return false;
		double Best = 1e18;
		for (int K : It->second)
		{
			if (Covers[size_t(K)].Id != Id) continue;
			const BaseTri& B = *Covers[size_t(K)].B;
			const double Det = (B.X[1] - B.X[0]) * (B.Z[2] - B.Z[0]) - (B.X[2] - B.X[0]) * (B.Z[1] - B.Z[0]);
			const double Slack = 0.03 * std::fmax(std::hypot(B.X[1] - B.X[0], B.Z[1] - B.Z[0]), std::hypot(B.X[2] - B.X[0], B.Z[2] - B.Z[0])) / Det;
			const double W1 = ((X - B.X[0]) * (B.Z[2] - B.Z[0]) - (B.X[2] - B.X[0]) * (Z - B.Z[0])) / Det, W2 = ((B.X[1] - B.X[0]) * (Z - B.Z[0]) - (X - B.X[0]) * (B.Z[1] - B.Z[0])) / Det;
			if (W1 < -Slack || W2 < -Slack || W1 + W2 > 1.0 + Slack) continue;
			const double Yb = B.Y[0] + W1 * (B.Y[1] - B.Y[0]) + W2 * (B.Y[2] - B.Y[0]);
			if (std::fabs(Yb - Y) < 0.6) Best = std::fmin(Best, Yb);
		}
		if (Best > 1e17) return false;
		H = Best;
		return true;
	};
	std::unordered_map<long long, double> RawLand, NewLand;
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
		for (size_t T = 0; T + 2 < From.Idx.size(); T += 3)
		{
			while (PartAt < From.Parts.size() && From.Parts[PartAt].first <= T) { Id = From.Parts[PartAt++].second; Parts.emplace_back(uint32_t(To.Idx.size()), Id); }
			const uint32_t V[3] = {From.Idx[T], From.Idx[T + 1], From.Idx[T + 2]};
			CutPoly P(3);
			for (int K = 0; K < 3; ++K)
			{
				P[size_t(K)].X = From.OriginX + double(From.Pos[V[K] * 3]); P[size_t(K)].Y = double(From.Pos[V[K] * 3 + 1]); P[size_t(K)].Z = From.OriginZ + double(From.Pos[V[K] * 3 + 2]);
				for (int W = 0; W < 3; ++W) P[size_t(K)].W[W] = W == K ? 1.0 : 0.0;
			}
			const double Px0 = std::min({P[0].X, P[1].X, P[2].X}), Px1 = std::max({P[0].X, P[1].X, P[2].X}), Pz0 = std::min({P[0].Z, P[1].Z, P[2].Z}), Pz1 = std::max({P[0].Z, P[1].Z, P[2].Z});
			const ELook Look = Turf ? ELook::Soft : LookOf(&From.Col[V[0] * 3]);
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
							if (std::fabs(Ym - Yb) > WeldStorey + 0.12 * (std::hypot(Px1 - Px0, Pz1 - Pz0) + std::hypot(B.X[1] - B.X[0], B.Z[1] - B.Z[0]))) continue;
							Cut.push_back(K);
						}
					}
				std::sort(Cut.begin(), Cut.end());
				Cut.erase(std::unique(Cut.begin(), Cut.end()), Cut.end());
			}
			// Whether the welded height applies to it.
			bool Set = false;
			for (int J = int(std::floor(Pz0)); J <= int(std::floor(Pz1)) + 1 && !Set; ++J)
				for (int I = int(std::floor(Px0)); I <= int(std::floor(Px1)) + 1 && !Set; ++I)
				{
					const WeldTile* Tl = nullptr;
					size_t L = 0;
					Set = Node(I, J, Tl, L) && Tl->S[L] > 0.0f;
				}
			if (Cut.empty() && !Set)
			{
				for (int K = 0; K < 3; ++K) { const uint32_t Q = Keep(V[K]); To.Idx.push_back(Q); }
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
						const double Dx = B.X[(E + 1) % 3] - B.X[E], Dz = B.Z[(E + 1) % 3] - B.Z[E], Len = std::hypot(Dx, Dz);
						if (Len < 1e-9) continue;
						const double Nx = -Dz / Len, Nz = Dx / Len, Nd = B.X[E] * Nx + B.Z[E] * Nz + (B.Rim[E] ? WeldTuck : 0.0);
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
			if (!Touched && !Set)
			{
				for (int K = 0; K < 3; ++K) { const uint32_t Q = Keep(V[K]); To.Idx.push_back(Q); }
				continue;
			}
			const auto Emit = [&](const CutPoly& Bit)
			{
				if (Bit.size() < 3 || Size(Bit) < 1e-6) return;
				const uint32_t First = uint32_t(To.Vertices());
				for (const CutPt& C : Bit)
				{
					double Y = C.Y, Nr[3];
					for (size_t K = 0; K < 3; ++K) Nr[K] = C.W[0] * From.Nrm[V[0] * 3 + K] + C.W[1] * From.Nrm[V[1] * 3 + K] + C.W[2] * From.Nrm[V[2] * 3 + K];
					if (Set)
					{
						const Sampled S = Sample(C.X, C.Z);
						if (S.S > 0.0)
						{
							double Hs = 0.0;
							if (OwnHeight(Id, C.X, C.Z, C.Y, Hs))
							{
								// (tarmac on the surface itself, but a hair over it for a decal in its colour: a sheet lying over itself, or
								// standing in a wall between its own points, comes down flat; a line a little over it, a kerb as high as it is)
								const double Lift = Look == ELook::Base ? std::clamp(C.Y - Hs, 0.0, 0.008) : Look == ELook::Line ? std::clamp(C.Y - Hs, 0.003, 0.03) : C.Y - Hs;
								Y += S.S * (S.H + Lift - C.Y);
							}
							else Y += S.S * S.D;
							if (Look != ELook::Other && Nr[1] > 0.7)
							{
								const double Nl = std::sqrt(S.Gx * S.Gx + 1.0 + S.Gz * S.Gz);
								Nr[0] += (-S.Gx / Nl - Nr[0]) * S.S; Nr[1] += (1.0 / Nl - Nr[1]) * S.S; Nr[2] += (-S.Gz / Nl - Nr[2]) * S.S;
							}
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
				for (uint32_t K = 1; K + 1 < Bit.size(); ++K) To.Idx.insert(To.Idx.end(), {First, First + K, First + K + 1});
			};
			for (const CutPoly& Bit : Bits)
			{
				if (!Set || Look == ELook::Other) { Emit(Bit); continue; }
				// (cut on the lattice, each square's two triangles)
				double Bx0 = 1e18, Bx1 = -1e18, Bz0 = 1e18, Bz1 = -1e18;
				for (const CutPt& C : Bit) { Bx0 = std::fmin(Bx0, C.X); Bx1 = std::fmax(Bx1, C.X); Bz0 = std::fmin(Bz0, C.Z); Bz1 = std::fmax(Bz1, C.Z); }
				CutPoly Row = Bit, Up, Down, Left, Right, Half0, Half1;
				for (int J = int(std::floor(Bz0 + 1e-9)); double(J) < Bz1 - 1e-9 && !Row.empty(); ++J)
				{
					Halve(Row, 0.0, 1.0, double(J + 1), &Down, &Up);
					Row = Down;
					CutPoly Col = Up;
					for (int I = int(std::floor(Bx0 + 1e-9)); double(I) < Bx1 - 1e-9 && !Col.empty(); ++I)
					{
						Halve(Col, 1.0, 0.0, double(I + 1), &Right, &Left);
						Col = Right;
						if (Left.size() < 3) continue;
						Halve(Left, 1.0, 1.0, double(I + J + 1), &Half1, &Half0);
						Emit(Half0);
						Emit(Half1);
					}
				}
			}
		}
		To.Parts = Parts;
		From.Pos.swap(To.Pos); From.Nrm.swap(To.Nrm); From.Uv.swap(To.Uv); From.Col.swap(To.Col); From.Idx.swap(To.Idx); From.Parts.swap(To.Parts);
		if (HasA) From.Alpha.swap(To.Alpha);
		if (HasU) From.Uv1.swap(To.Uv1);
	};
	(void)RawLand; (void)NewLand;
	Rework(M, false);
	if (M.Turf && M.Turf->Vertices() > 0) Rework(*M.Turf, true);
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
			Set = Set || T->S[L] > 0.0f;
			Gx += T->Gx[L]; Gz += T->Gz[L]; W += 1.0;
			Pts[Count++] = {double(I) - X, double(J) - Z, T->H[L]};
		}
	if (!Set) return Out;
	Gx /= W; Gz /= W;
	double Least = 1e18;
	for (int K = 0; K < Count; ++K) Least = std::fmin(Least, Pts[K].H - Gx * Pts[K].Dx - Gz * Pts[K].Dz);
	return std::fmin(Out, Least - FlushSink);
}

bool RidePlan::WeldsRoads() const { return !WeldOff && WeldRawDepth == 0 && Weld != nullptr && WholeJunctions; }

void RidePlan::RoadPieceRaw(int Which, int First, int Last, RideMesh& Out) const
{
	RawScope Raw;
	RoadPieceUnwelded(Which, First, Last, Out);
}

void RidePlan::RoadPiece(int Which, int First, int Last, RideMesh& Out) const
{
	if (!WeldsRoads()) { RoadPieceUnwelded(Which, First, Last, Out); return; }
	RoadPieceRaw(Which, First, Last, Out);
	if (First % WeldPoints == 0 && Last == std::min(First + WeldPoints, int(RoadOf(Which).size()) - 1))
	{
		// (kept for its neighbours, who need it unwelded)
		const std::shared_ptr<WeldRaw> Made = std::make_shared<WeldRaw>();
		WeldRawOf(Out, *Made);
		WeldKeep(static_cast<long long>(Which) * 4096 + First / WeldPoints, Made);
	}
	WeldPiece(Which, Out);
}
} // namespace TorqueWorld
