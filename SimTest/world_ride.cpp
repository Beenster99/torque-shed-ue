// The stage 1 gate of Ride UK, run from a desk: the roads between two places fetched from the
// world's store, the way by road between them found, its ground fetched, and the road's height read
// all the way along, with the real network (through the curl on the path). The game runs the same
// check itself with -TorqueWorldTest (World/TorqueWorldSubsystem).
//
//   world_ride <folder to keep what is fetched> [latA lonA latB lonB]     (Hawes to Leyburn if none)
#include "CellStore.h"
#include "HeightTiles.h"
#include "WorldFiles.h"
#include "WorldRideSigns.h"
#include <deque>
#include <map>
#include "WorldLoad.h"
#include "WorldRide.h"
#include "WorldRideChurches.h"
#include "WorldRideWarehouses.h"
#include "WorldRideFarms.h"
#include "WorldRideVillage.h"
#include "WorldRideHouseKit.h"
#include "WorldRideCircuits.h"
#include "WorldRoadLine.h"
#include "WorldFerries.h"
#include "WorldTrains.h"
#include "WorldRideForecourtKit.h"
#include "WorldLevelCrossing.h"
#include "WorldRoute.h"
#include "WorldRouteMap.h"
#include <set>

#include <atomic>
#include <functional>
#include <chrono>
#include "Dash/TftPlannerMap.h"
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>

using namespace TorqueWorld;

// [ride anywhere] The roads laid with the plan, the network's blocks along the ride laid and their
// junctions, and every road laid so far.
static std::vector<std::reference_wrapper<const RidePlan::SideRoad>> PlanSideRoads(const RidePlan& P)
{
	std::vector<std::reference_wrapper<const RidePlan::SideRoad>> Out;
	for (int W : P.PlanSides()) Out.push_back(std::cref(*P.SideOf(W)));
	return Out;
}

static std::vector<RidePlan::Knot> LaidKnots(const RidePlan& P)
{
	TorqueWorld::Rect Box;
	Box.X0 = Box.Z0 = 1e18;
	Box.X1 = Box.Z1 = -1e18;
	for (const RoadPoint& R : P.Road)
	{
		Box.X0 = std::fmin(Box.X0, R.At.X - 300.0); Box.X1 = std::fmax(Box.X1, R.At.X + 300.0);
		Box.Z0 = std::fmin(Box.Z0, R.At.Z - 300.0); Box.Z1 = std::fmax(Box.Z1, R.At.Z + 300.0);
	}
	P.LayBlocks(Box);
	return P.KnotsLaid();
}

static std::vector<int> LaidRoads(const RidePlan& P)
{
	std::vector<int> Out = {0};
	for (int W = 1; W < P.RoadCount(); ++W)
		if (P.SideOf(W) != nullptr) Out.push_back(W);
	return Out;
}

static std::string GTmp;

// [road rulebook stage 2] (rules_dump.cpp) WORLD_RIDE_RULES=<file>: what the road rules checker reads.
void RulesDump(const RidePlan& Plan, const std::string& Path);
// [AI traffic] (traffic_ride.cpp) WORLD_RIDE_TRAFFIC=1: the traffic along the ride, checked; nothing else is made.
int TrafficRide(const RidePlan& Plan);

// [stage 8] The landmark bridges a ride carries, made as hero pieces.
static void SayHeroes(const RidePlan& Plan)
{
	std::string Text;
	std::vector<RidePlan::Landmark> Marks;
	if (!Files::Read(std::string(TORQUE_SIMTEST) + "/../Data/RideUK/landmark_bridges.json", Text) || !RidePlan::ReadLandmarks(Text, Marks)) { std::printf("  no landmark bridges file\n"); return; }
	std::vector<RidePlan::HeroPiece> Heroes;
	Plan.HeroBridges(Marks, Heroes);
	for (const RidePlan::HeroPiece& H : Heroes)
	{
		std::printf("     landmark bridge: %s, %d points\n", H.Name.c_str(), int(H.Mesh->Vertices()));
		// (WORLD_RIDE_HERO_DIR=folder: each as an OBJ with the deck's road beside it, to look at)
		if (const char* Dir = std::getenv("WORLD_RIDE_HERO_DIR"))
		{
			std::string Obj;
			const RideMesh& M = *H.Mesh;
			for (size_t I = 0; I + 2 < M.Pos.size(); I += 3) Obj += "v " + std::to_string(M.Pos[I] + M.OriginX) + " " + std::to_string(M.Pos[I + 1]) + " " + std::to_string(M.Pos[I + 2] + M.OriginZ) + "\n";
			for (size_t I = 0; I + 2 < M.Idx.size(); I += 3) Obj += "f " + std::to_string(M.Idx[I] + 1) + " " + std::to_string(M.Idx[I + 1] + 1) + " " + std::to_string(M.Idx[I + 2] + 1) + "\n";
			for (const int Which : LaidRoads(Plan))
				for (const RoadPoint& P : Plan.RoadOf(Which))
					if (P.Bridge && std::hypot(P.At.X - M.OriginX, P.At.Z - M.OriginZ) < 2500.0)
						Obj += "# deck " + std::to_string(P.At.X) + " " + std::to_string(P.Height) + " " + std::to_string(P.At.Z) + " " + std::to_string(P.Half) + "\n";
			Files::Write(std::string(Dir) + "/" + H.Name + ".obj", Obj);
		}
	}
}
static std::atomic<int> GAsked{0};

// A blocking GET through curl: the HTTP code (0 for no answer) and the body.
static int CurlGet(const std::string& Url, std::string& Body)
{
	for (char C : Url)
		if (C == '\'' || C == '\\' || C == ' ') return 0;
	const std::string Out = Files::Join(GTmp, "get_" + std::to_string(++GAsked));
	const std::string Cmd = "curl -sS -L --max-time 120 -A '" + std::string(CellStore::UserAgent) + "' -o '" + Out + "' -w '%{http_code}' '" + Url + "'";
	FILE* P = popen(Cmd.c_str(), "r");
	if (P == nullptr) return 0;
	char Buf[32] = {0};
	const size_t N = fread(Buf, 1, sizeof(Buf) - 1, P);
	pclose(P);
	Buf[N] = 0;
	Body.clear();
	Files::Read(Out, Body);
	Files::Remove(Out);
	return std::atoi(Buf);
}

// [OSM stage 4] WORLD_RIDE_GROUND=<folder of ground_ROW_COL.json and paths_ROW_COL.json, as Tools' bakers
// wrote them>: the store's index is given their hashes and the files are served from there, as if the
// world's store had them already.
static std::string GGround;
static int FixtureGet(const std::string& Url, std::string& Body)
{
	if (!GGround.empty())
		for (const char* Kind : {"ground", "paths"})
		{
			const std::string Mark = std::string("/") + Kind + "/c";
			const size_t At = Url.find(Mark);
			if (At == std::string::npos) continue;
			const std::string Cell = Url.substr(At + Mark.size(), Url.size() - At - Mark.size() - 5);
			if (Files::Read(Files::Join(GGround, std::string(Kind) + "_" + Cell + ".json"), Body)) return 200;
		}
	const int Code = CurlGet(Url, Body);
	if (GGround.empty()) return Code;
	const auto Ends = [&Url](const std::string& Tail) { return Url.size() >= Tail.size() && Url.compare(Url.size() - Tail.size(), Tail.size(), Tail) == 0; };
	if (Ends("index.json") && Code == 200)
	{
		std::string Grounds, PathsJ;
		for (const Files::FileFound& F : Files::Walk(GGround))
		{
			const std::string Base = F.Path.substr(F.Path.find_last_of('/') + 1);
			std::string Text;
			if (Base.size() < 6 || Base.compare(Base.size() - 5, 5, ".json") != 0 || (!Files::Read(F.Path, Text) && !Files::Read(Files::Join(GGround, F.Path), Text))) continue;
			const bool IsGround = Base.rfind("ground_", 0) == 0, IsPaths = Base.rfind("paths_", 0) == 0;
			if (!IsGround && !IsPaths) continue;
			const std::string Cell = Base.substr(IsGround ? 7 : 6, Base.size() - 5 - (IsGround ? 7 : 6));
			std::string& Into = IsGround ? Grounds : PathsJ;
			Into += std::string(Into.empty() ? "" : ",") + "\"" + Cell + "\":\"" + CellStore::TextHash(Text) + "\"";
		}
		const size_t Last = Body.find_last_of('}');
		if (Last != std::string::npos) Body.insert(Last, ",\"grounds\":{" + Grounds + "},\"paths\":{" + PathsJ + "}");
		return Code;
	}
	return Code;
}

int main(int Argc, char** Argv)
{
	if (Argc != 2 && Argc != 6)
	{
		std::printf("usage: world_ride <folder> [latA lonA latB lonB]\n");
		return 2;
	}
	const std::string Root = Argv[1];
	{
		// [towns stage 1] (the famous towns' looks, as the game sets them)
		std::string TownText;
		if (Files::Read(Files::Join(Files::Join(TORQUE_SIMTEST, ".."), "Data/RideUK/town_looks.json"), TownText)) SetTownTable(TownText);
		std::string AtlasText;   // [towns stage 5]
		if (Files::Read(Files::Join(Files::Join(TORQUE_SIMTEST, ".."), "Data/RideUK/materials_atlas.json"), AtlasText)) SetMaterialsAtlas(AtlasText);
		std::string FerryText;   // [ferries stage 5] (the ferries the planner may take, as the game sets them)
		if (Files::Read(Files::Join(Files::Join(TORQUE_SIMTEST, ".."), "Data/RideUK/ferries.json"), FerryText)) Ferries::SetList(FerryText);
		std::string CircuitText;   // [circuits]
		if (Files::Read(Files::Join(Files::Join(TORQUE_SIMTEST, ".."), "Data/RideUK/circuits.json"), CircuitText)) SetCircuitNotes(CircuitText);
		std::string TypesText;   // [towns stage 4]
		if (Files::Read(Files::Join(Files::Join(TORQUE_SIMTEST, ".."), "Data/RideUK/house_types.json"), TypesText)) SetHouseTypes(TypesText);
		std::string KitText, KitBin;   // [churches stage 3] (WORLD_RIDE_CHURCHES=0: the drawn churches, to compare)
		const char* KitOff = std::getenv("WORLD_RIDE_CHURCHES");
		if ((!KitOff || std::string(KitOff) != "0") && Files::Read(Files::Join(Files::Join(TORQUE_SIMTEST, ".."), "Data/RideUK/church_kit.json"), KitText)
			&& Files::Read(Files::Join(Files::Join(TORQUE_SIMTEST, ".."), "Data/RideUK/church_kit.bin"), KitBin)) SetChurchKit(KitText, KitBin);
		std::string WhText, WhBin;   // [warehouses] (WORLD_RIDE_WAREHOUSES=0: the plain drawn sheds, to compare; WORLD_RIDE_WAREHOUSE_YARDS=0: no yard props)
		const char* WhOff = std::getenv("WORLD_RIDE_WAREHOUSES");
		if ((!WhOff || std::string(WhOff) != "0") && Files::Read(Files::Join(Files::Join(TORQUE_SIMTEST, ".."), "Data/RideUK/warehouse_kit.json"), WhText)
			&& Files::Read(Files::Join(Files::Join(TORQUE_SIMTEST, ".."), "Data/RideUK/warehouse_kit.bin"), WhBin)) SetWarehouseKit(WhText, WhBin, !std::getenv("WORLD_RIDE_WAREHOUSE_YARDS") || std::string(std::getenv("WORLD_RIDE_WAREHOUSE_YARDS")) != "0");
		std::string FmText, FmBin;   // [everyday kits stage 4] (WORLD_RIDE_FARMS=0: the drawn barns, to compare)
		const char* FmOff = std::getenv("WORLD_RIDE_FARMS");
		if ((!FmOff || std::string(FmOff) != "0") && Files::Read(Files::Join(Files::Join(TORQUE_SIMTEST, ".."), "Data/RideUK/farm_kit.json"), FmText)
			&& Files::Read(Files::Join(Files::Join(TORQUE_SIMTEST, ".."), "Data/RideUK/farm_kit.bin"), FmBin)) SetFarmKit(FmText, FmBin);
		std::string VkText, VkBin;   // [everyday kits stage 6] (WORLD_RIDE_VILLAGE=0: the drawn schools, and no village set props, to compare)
		const char* VkOff = std::getenv("WORLD_RIDE_VILLAGE");
		if ((!VkOff || std::string(VkOff) != "0") && Files::Read(Files::Join(Files::Join(TORQUE_SIMTEST, ".."), "Data/RideUK/village_kit.json"), VkText)
			&& Files::Read(Files::Join(Files::Join(TORQUE_SIMTEST, ".."), "Data/RideUK/village_kit.bin"), VkBin)) SetVillageKit(VkText, VkBin);
		std::string HkText, HkBin;   // [house kit] (WORLD_RIDE_HOUSE_KIT=0: the drawn houses, to compare)
		const char* HkOff = std::getenv("WORLD_RIDE_HOUSE_KIT");
		if ((!HkOff || std::string(HkOff) != "0") && Files::Read(Files::Join(Files::Join(TORQUE_SIMTEST, ".."), "Data/RideUK/house_kit.json"), HkText)
			&& Files::Read(Files::Join(Files::Join(TORQUE_SIMTEST, ".."), "Data/RideUK/house_kit.bin"), HkBin) && SetHouseKit(HkText, HkBin))
			std::printf("house kit: %d designs\n", HouseKitNow() ? (int)HouseKitNow()->Designs.size() : 0);
		std::string HeightsText;   // [churches stage 6]
		const char* HeightsOff = std::getenv("WORLD_RIDE_CHURCH_HEIGHTS");   // (=0: the kit's own towers, to compare)
		if ((!KitOff || std::string(KitOff) != "0") && (!HeightsOff || std::string(HeightsOff) != "0")
			&& Files::Read(Files::Join(Files::Join(TORQUE_SIMTEST, ".."), "Data/RideUK/church_heights.json"), HeightsText)) SetChurchHeights(HeightsText);
		// [LiDAR stage 2] (WORLD_RIDE_LIDAR=0: the map's heights only, to compare; else a folder, or the repo's)
		if (const char* Pri = std::getenv("WORLD_RIDE_PRIORITY"); Pri && std::string(Pri) == "0") RidePlan::NoJunctionPriority = true;   // [junction priority]
		if (const char* Wh = std::getenv("WORLD_RIDE_WHOLE"); Wh && std::string(Wh) == "0") RidePlan::WholeJunctions = false;   // [smooth junctions] the old drawing, for before/after totals
		if (const char* Et = std::getenv("WORLD_RIDE_EDGETRUE"); Et && std::string(Et) == "0") RidePlan::EdgeTrueRide = false;   // [road rulebook stage 3a] the old one-piece ride line, for before/after totals
		if (const char* Mo = std::getenv("WORLD_RIDE_MONTH")) RidePlan::SeasonMonth = std::atoi(Mo);   // [farm machinery] (the ride's month: the fields' machines by season)
		const char* LidarAt = std::getenv("WORLD_RIDE_LIDAR");
		if (!LidarAt || std::string(LidarAt) != "0") SetLidarDirs({LidarAt ? std::string(LidarAt) : Files::Join(Files::Join(TORQUE_SIMTEST, ".."), "Data/RideUK/lidar")});
		{
			const char* RsOff = std::getenv("WORLD_RIDE_ROADSIDE");   // [everyday kits stage 5b] (=0: no lay-bys or roadside cafes)
			SetRoadsideOn(!RsOff || std::string(RsOff) != "0");
			const char* BkOff = std::getenv("WORLD_RIDE_BRIDGEKIT");   // [everyday kits stage 7] (=0: no bridge set)
			SetBridgeKitOn(!BkOff || std::string(BkOff) != "0");
		}
		std::string FcText, FcBin;   // [forecourts] (WORLD_RIDE_FORECOURTS=0: the plain drawn forecourts, to compare)
		const char* FcOff = std::getenv("WORLD_RIDE_FORECOURTS");
		if ((!FcOff || std::string(FcOff) != "0") && Files::Read(Files::Join(Files::Join(TORQUE_SIMTEST, ".."), "Data/RideUK/forecourt_kit.json"), FcText)
			&& Files::Read(Files::Join(Files::Join(TORQUE_SIMTEST, ".."), "Data/RideUK/forecourt_kit.bin"), FcBin)) SetForecourtKit(FcText, FcBin);
		std::string GlyphText;   // [OSM stage 6A]
		if (Files::Read(Files::Join(Files::Join(TORQUE_SIMTEST, ".."), "Data/RideUK/sign_glyphs.json"), GlyphText)) SetSignFont(GlyphText);
		std::string PlaceText;   // [OSM stage 6C]
		if (Files::Read(Files::Join(Files::Join(TORQUE_SIMTEST, ".."), "Data/World/uk_places.tsv"), PlaceText)) SetSignPlaces(PlaceText);
		std::string SiteText;
		if (Files::Read(Files::Join(Files::Join(TORQUE_SIMTEST, ".."), "Data/RideUK/landmarks_uk.json"), SiteText) && SetSiteTable(SiteText))
		{
			std::printf("site notes: %d\n", int(SiteTable().size()));
			// [places stage 6] (and their own models, as the game reads them)
			std::vector<std::shared_ptr<const SiteModel>> Models;
			for (const SiteNote& N : SiteTable())
			{
				if (N.Model.empty()) continue;
				std::string Bytes, Why;
				std::shared_ptr<SiteModel> M = std::make_shared<SiteModel>();
				M->Id = N.Model;
				if (Files::Read(Files::Join(Files::Join(TORQUE_SIMTEST, ".."), "Data/RideUK/Sites/" + N.Model + ".glb"), Bytes) && ReadSiteModel(Bytes, *M, &Why)) Models.push_back(M);
				else std::printf("site model %s not read: %s\n", N.Model.c_str(), Why.c_str());
			}
			std::printf("site models: %d\n", int(Models.size()));
			SetSiteModels(std::move(Models));
		}
	}
	// Hawes market place to Leyburn market place.
	double At[4] = {54.3040, -2.1965, 54.3103, -1.8290};
	for (int I = 0; I < 4 && Argc == 6; ++I) At[I] = std::atof(Argv[2 + I]);
	GTmp = Files::Join(Root, "tmp");
	Files::Write(Files::Join(GTmp, "here"), "");
	CellStore Cells;
	Cells.Dir = Files::Join(Root, "cells");
	Cells.Get = FixtureGet;
	if (const char* Fixtures = std::getenv("WORLD_RIDE_GROUND")) GGround = Fixtures;
	HeightStore Heights;
	Heights.Disk = Files::Join(Root, "heights");
	// [build 147] WORLD_RIDE_MAP=lat,lon,zoom[,file.ppm]: the route planner's relief there (with the
	// coast known, as the game draws it) and how much of it is sea; WORLD_RIDE_MAP_NOCOAST=1 without.
	if (const char* MapAt = std::getenv("WORLD_RIDE_MAP"))
	{
		Route::MapView V;
		char File[512] = {0};
		if (std::sscanf(MapAt, "%lf,%lf,%lf,%511s", &V.Lat, &V.Lon, &V.Zoom, File) < 3) { std::printf("WORLD_RIDE_MAP=lat,lon,zoom[,file]\n"); return 2; }
		V.W = 1024; V.H = 768;
		if (const char* Layer = std::getenv("WORLD_RIDE_MAP_LAYER")) V.Layer = std::atoi(Layer);
		Route::MapRoads Roads;
		Route::MapStreets Streets;   // [map detail] (zoomed in, every road of the cells in view, fetched as the game does)
		Route::MapImagery Imagery;   // (WORLD_RIDE_MAP_LAYER=3/4: the pictures; plain C++ has no JPEG, so none here)
		const std::vector<TileKey> Keys = V.Tiles();
		Cells.Index();
		if (std::getenv("WORLD_RIDE_MAP_NOCOAST") == nullptr)
		{
			std::set<CellId> Under;
			for (const TileKey& K : Keys)
				for (const CellId& C : CellsUnder(K)) Under.insert(C);
			KnowCoasts(Cells, Heights, std::vector<CellId>(Under.begin(), Under.end()), 24, &Roads);
		}
		Heights.Fetch(Keys, Cells.Get, 6);
		const auto T0 = std::chrono::steady_clock::now();
		const int Missing = Route::RoadLayer(V.Layer) ? KnowStreets(Cells, Streets, V, Route::MapStreets::MostCells) : 0;
		const auto T1 = std::chrono::steady_clock::now();
		std::vector<uint8_t> Px;
		Route::DrawRelief(Heights, V, Px, &Roads, &Imagery, &Streets);
		if (V.Layer == Route::SatNav)
		{
			// [planner map] (WORLD_RIDE_MAP_LAYER=5: the sat nav's map, as the game's planner draws it)
			TorqueTft::PlannerMap SatNav;
			const auto S0 = std::chrono::steady_clock::now();
			const int NavMissing = SatNav.Know(Cells, V, TorqueTft::PlannerMap::MostCells);
			const auto S1 = std::chrono::steady_clock::now();
			Route::MapView Plain = V;
			Plain.Layer = Route::RoadMap;
			Route::DrawRelief(Heights, Plain, Px);
			const bool Drew = SatNav.Draw(V, Px);
			if (Drew) Route::DrawFerryLines(V, Px);
			std::printf("sat nav map: %d cells, %d missing, read in %.0f ms; %s in %.0f ms\n", int(TorqueTft::PlannerMap::CellsFor(V).size()), NavMissing,
				std::chrono::duration<double, std::milli>(S1 - S0).count(), Drew ? "drawn" : "NOT drawn", std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - S1).count());
		}
		const auto T2 = std::chrono::steady_clock::now();
		std::printf("streets: %d cells for the view, %d missing, read in %.0f ms; drawn in %.0f ms\n", int(Route::MapStreets::CellsFor(V).size()), Missing,
			std::chrono::duration<double, std::milli>(T1 - T0).count(), std::chrono::duration<double, std::milli>(T2 - T1).count());
		// (the roads' names the planner writes over it: WORLD_RIDE_MAP_NAMES=file gets them as "x y kind name" lines)
		const std::vector<Route::MapStreets::Label> Names = Streets.Labels(V);
		std::printf("street names: %d in %.1f ms\n", int(Names.size()), std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - T2).count());
		if (const char* NamesFile = std::getenv("WORLD_RIDE_MAP_NAMES"))
		{
			std::string Text;
			for (const Route::MapStreets::Label& L : Names)
			{
				const P2 Pix = V.PixelOf(L.Lat, L.Lon);
				Text += std::to_string(int(Pix.X)) + " " + std::to_string(int(Pix.Z)) + " " + std::to_string(L.Kind) + " " + L.Name + "\n";
			}
			Files::Write(NamesFile, Text);
		}
		size_t Sea = 0, All = 0;
		for (int J = 0; J < V.H; ++J)
			for (int I = 0; I < V.W; ++I)
			{
				++All;
				const uint8_t* C = &Px[(size_t(J) * size_t(V.W) + size_t(I)) * 4];
				if (C[0] > C[1] && C[0] > C[2] + 30) ++Sea;   // (blue: B over G and R)
			}
		std::printf("Map at %.4f, %.4f zoom %.1f: %zu tiles, sea %.1f%% of it\n", V.Lat, V.Lon, V.Zoom, Keys.size(), 100.0 * double(Sea) / double(All));
		if (File[0] != 0)
		{
			std::string Ppm = "P6\n" + std::to_string(V.W) + " " + std::to_string(V.H) + "\n255\n";
			for (size_t P = 0; P < size_t(V.W) * size_t(V.H); ++P) { Ppm += char(Px[P * 4 + 2]); Ppm += char(Px[P * 4 + 1]); Ppm += char(Px[P * 4]); }
			Files::Write(File, Ppm);
		}
		return 0;
	}
	// [stage 8] WORLD_RIDE_JOURNEYS=<a file of journeys, as the famous roads'> plans each in turn (the
	// Land's End to John o' Groats legs): how far, how long to plan, the bridges and the thin data.
	// WORLD_RIDE_FROM=n starts at the nth (1 the first).
	if (const char* JourneysFile = std::getenv("WORLD_RIDE_JOURNEYS"))
	{
		std::string Text;
		std::vector<Route::FamousRoad> Legs;
		if (!Files::Read(JourneysFile, Text) || !Route::ReadFamousRoads(Text, Legs)) { std::printf("can't read %s\n", JourneysFile); return 2; }
		const int First = std::getenv("WORLD_RIDE_FROM") != nullptr ? std::max(1, std::atoi(std::getenv("WORLD_RIDE_FROM"))) : 1;
		double AllKm = 0.0, AllMin = 0.0;
		int Failed = 0;
		for (size_t L = size_t(First - 1); L < Legs.size(); ++L)
		{
			const auto T0 = std::chrono::steady_clock::now();
			const std::shared_ptr<RidePlan> Leg = RidePlan::Make(Cells, Heights, Legs[L].Journey);
			const double Secs = std::chrono::duration<double>(std::chrono::steady_clock::now() - T0).count();
			if (!Leg->Ok)
			{
				++Failed;
				std::printf("%2d %-44s FAIL in %.0f s: %s\n", int(L + 1), Legs[L].Name.c_str(), Secs, Leg->Why.c_str());
				std::fflush(stdout);
				continue;
			}
			const RideSummary Sum = Leg->Summary();
			AllKm += Sum.Metres / 1000.0;
			AllMin += Sum.Minutes;
			int LongBridges = 0;
			double Longest = 0.0;
			for (size_t I = 1; I < Leg->Road.size(); ++I)
				if (Leg->Road[I].Bridge && !Leg->Road[I - 1].Bridge)
				{
					size_t J = I;
					while (J + 1 < Leg->Road.size() && Leg->Road[J + 1].Bridge) ++J;
					const double Long = Leg->Road[J].Along - Leg->Road[I].Along;
					Longest = std::fmax(Longest, Long);
					if (Long > 150.0)
					{
						++LongBridges;
						const Geo G = Frame(Leg->Area.Roads.FrameLat, Leg->Area.Roads.FrameLon).ToGeo(Leg->Road[(I + J) / 2].At.X, Leg->Road[(I + J) / 2].At.Z);
						std::printf("     a bridge of %.0f m at %.1f km (%.5f, %.5f)\n", Long, Leg->Road[I].Along / 1000.0, G.Lat, G.Lon);
					}
				}
			std::printf("%2d %-44s %6.1f km, %4.0f min, climb %4.0f m, %d cells, planned in %3.0f s; %d bridges over 150 m (longest %.0f m); %d thin\n", int(L + 1), Legs[L].Name.c_str(),
				Sum.Metres / 1000.0, Sum.Minutes, Sum.Climb, int(Leg->Area.Cells.size()), Secs, LongBridges, Longest, int(Sum.Thin.size()));
			for (const ThinSpot& T : Sum.Thin) std::printf("     thin at %.1f km (%.4f, %.4f): %s\n", T.Along / 1000.0, T.At.Lat, T.At.Lon, T.Why.c_str());
			SayHeroes(*Leg);
			std::fflush(stdout);
		}
		std::printf("All: %.0f km, about %.1f h riding; %d failed\n", AllKm, AllMin / 60.0, Failed);
		return Failed == 0 ? 0 : 1;
	}
	const RideCheck R = CheckRide(Cells, Heights, At[0], At[1], At[2], At[3], [](const std::string& Text) { std::printf("  %s\n", Text.c_str()); std::fflush(stdout); });
	std::printf("%s\n", R.Dump().c_str());
	std::printf("%d fetches. %s\n", GAsked.load(), R.Ok ? "PASS" : ("FAIL: " + R.Why).c_str());
	if (!R.Ok && !(Ferries::ListNow() && R.Why == "There is no way by road between them.")) return 1;   // ([ferries stage 5] a ferry may be the way)
	// Stage 2: the ride itself planned (all of it kept by now), its road laid and a first square of ground made.
	const std::shared_ptr<RidePlan> Plan = RidePlan::Make(Cells, Heights, At[0], At[1], At[2], At[3]);
	// [house foot] WORLD_RIDE_HOUSEBLEND=0: the buildings without their weathered feet, darker ground and rank grass.
	if (Plan && std::getenv("WORLD_RIDE_EAVES") != nullptr) Plan->EavesLevel = std::clamp(std::atoi(std::getenv("WORLD_RIDE_EAVES")), 0, 2);   // [eaves]
	if (Plan && std::getenv("WORLD_RIDE_HOUSEBLEND") != nullptr) Plan->HouseBlend = std::clamp(std::atof(std::getenv("WORLD_RIDE_HOUSEBLEND")), 0.0, 1.0);
	// [fps plan step 2] WORLD_RIDE_FACADE=1: the houses' windows and doors as the facade kit's models, as
	// the game places them when it has them all.
	if (Plan && std::getenv("WORLD_RIDE_FACADE") != nullptr)
	{
		Plan->FacadeKit = std::atoi(std::getenv("WORLD_RIDE_FACADE")) != 0;
		for (int K = RidePlan::FirstFacade; K < RidePlan::PropKinds; ++K) Plan->PropModelled[K] = Plan->FacadeKit;
	}
	// [everyday kits stage 1] WORLD_RIDE_PROPKIT=1: the prop kit's kinds with a model in Data/RideUK/Props drawn as
	// props (as the game does with them listed in its kit), for WORLD_RIDE_MESH.kitprops.
	if (Plan && std::getenv("WORLD_RIDE_PROPKIT") != nullptr && std::string(std::getenv("WORLD_RIDE_PROPKIT")) == "1")
	{
		Plan->RealTrees = Plan->RealHedges = true;   // (trees and hedges as the game's own models: left out of the pictures)
		for (int K = 0; K < RidePlan::PropKinds; ++K)
		{
			if (K >= RidePlan::FirstFacade && K <= RidePlan::PropWallEnd) continue;
			if (Files::Exists(Files::Join(Files::Join(TORQUE_SIMTEST, ".."), std::string("Data/RideUK/Props/SM_Prop_") + RidePlan::PropName(K) + "_0.glb"))) Plan->PropModelled[K] = true;
		}
		// ([everyday kits stage 6] WORLD_RIDE_VILLAGE=0: without the village set, to compare)
		if (std::getenv("WORLD_RIDE_VILLAGE") != nullptr && std::string(std::getenv("WORLD_RIDE_VILLAGE")) == "0")
			for (int K = RidePlan::PropPlaySwings; K <= RidePlan::PropVillageSign; ++K) Plan->PropModelled[K] = false;
		// ([everyday kits stage 9] WORLD_RIDE_POWER=0: the skyline's code shapes, to compare)
		if (std::getenv("WORLD_RIDE_POWER") != nullptr && std::string(std::getenv("WORLD_RIDE_POWER")) == "0")
			for (int K = RidePlan::PropPowerPylon; K <= RidePlan::PropPowerPalisade; ++K) Plan->PropModelled[K] = false;
		// ([everyday kits stage 10] WORLD_RIDE_COAST=0: without the coast set)
		if (std::getenv("WORLD_RIDE_COAST") != nullptr && std::string(std::getenv("WORLD_RIDE_COAST")) == "0")
			for (int K = RidePlan::PropCoastBeachHut; K <= RidePlan::PropCoastLifebuoy; ++K) Plan->PropModelled[K] = false;
		// ([farm machinery] WORLD_RIDE_MACHINES=0: without the farm machines)
		if (std::getenv("WORLD_RIDE_MACHINES") != nullptr && std::string(std::getenv("WORLD_RIDE_MACHINES")) == "0")
			for (int K = RidePlan::PropMachCombine; K <= RidePlan::PropMachCultivator; ++K) Plan->PropModelled[K] = false;
		std::printf("Coast things from the kits files: %d\n", int(Plan->Area.Roads.KitThings.size()));
		std::printf("Lay-bys: %d made of %d mapped; roadside cafes signed: %d; roadside things: %d\n", int(Plan->RoadLaybys.size()), Plan->LaybysSeen, Plan->RoadCafes,
			int(Plan->RoadsideThings.size()));
		std::printf("Fast road set: %d gantries, %d speed cameras, %d emergency phones, %d marker posts; barriers as models: %s\n", Plan->FastGantries, Plan->FastCameras,   // [everyday kits stage 8]
			Plan->FastPhones, Plan->FastMarkers, Plan->FastBarriersOn() ? "yes" : "no");
		{
			int Halls = 0, Pylons = 0, Lorries = 0;   // [everyday kits stage 8b]
			for (size_t Ai = 0; Ai < Plan->ServiceAreas.size(); ++Ai) { const RidePlan::ServiceArea& A = Plan->ServiceAreas[Ai]; Building H; Halls += Plan->HallOf(Ai, H) ? 1 : 0; Pylons += A.Pylon ? 1 : 0; Lorries += int(A.LorryAt.size()); }
			std::printf("Motorway services: %d areas, %d main buildings, %d pylons, %d lorries\n", int(Plan->ServiceAreas.size()), Halls, Pylons, Lorries);
			for (const RidePlan::ServiceArea& A : Plan->ServiceAreas) std::printf("  %s at %.1f, %.1f\n", A.Name.c_str(), A.Mid.X, A.Mid.Z);
		}
		{
			int Seats = 0, Things = 0;   // [cafes]
			for (const RidePlan::CafeSite& C : Plan->Cafes) { Seats += int(C.Seats.size()); Things += int(C.Things.size()); }
			std::printf("Cafes: %d of %d mapped out of town made (%d on the map's buildings), %d terrace things, %d seats\n", int(Plan->Cafes.size()), Plan->CafesSeen,
				Plan->CafesOnBoxes, Things, Seats);
			for (const RidePlan::CafeSite& C : Plan->Cafes)
				std::printf("  %s: design %d at %.1f, %.1f facing %.2f, %.2f, %s, stretch %.2f x %.2f, %d seats\n", C.Name.c_str(), C.Design, C.At.X, C.At.Z, C.Front.X, C.Front.Z,
					C.OnMapBox ? "on the map's box" : "set back from the road", C.Stretch, C.Across, int(C.Seats.size()));
		}
	}
	if (!Plan->Ok) { std::printf("The ride: FAIL: %s\n", Plan->Why.c_str()); return 1; }
	if (std::getenv("WORLD_RIDE_TRAFFIC") != nullptr) return TrafficRide(*Plan);   // [AI traffic]
	// [Nov 20] WORLD_RIDE_BRIDGES=<folder>: the bridges' walls as the game lays them with the wall kit in: every road
	// piece with a deck, its road and stone as an .obj and its wall lengths listed (kind variant x y z yaw pitch
	// scale stretch across) for a picture; then the slab's way without the kit.
	if (const char* BridgeDir = std::getenv("WORLD_RIDE_BRIDGES"))
	{
		for (const bool Kit : {true, false})
		{
			Plan->PropModelled[RidePlan::PropWallStone] = Plan->PropModelled[RidePlan::PropWallEnd] = Kit;
			int Pieces = 0, Walls = 0, Heads = 0;
			for (const int W : LaidRoads(*Plan))
			{
				const std::vector<RoadPoint>& Pts = Plan->RoadOf(W);
				for (int First = 0; First < int(Pts.size()) - 1; First += 64)
				{
					const int Last = std::min(First + 64, int(Pts.size()) - 1);
					bool Deck = false;
					for (int I = First; I <= Last; ++I) Deck = Deck || Pts[size_t(I)].Bridge;
					if (!Deck) continue;
					RideMesh Piece;
					Plan->RoadPiece(W, First, Last, Piece);
					++Pieces;
					std::string Obj, List;
					char Ln[256];
					int Base = 1;
					for (const RideMesh* M : {&Piece, Piece.Stone.get()})
					{
						if (M == nullptr) continue;
						std::snprintf(Ln, sizeof(Ln), "o %s\n", M == &Piece ? "road" : "stone");
						Obj += Ln;
						for (size_t V = 0; V < M->Vertices(); ++V)
						{
							std::snprintf(Ln, sizeof(Ln), "v %.3f %.3f %.3f\nvn %.3f %.3f %.3f\n", M->Pos[V * 3] + M->OriginX - Piece.OriginX, M->Pos[V * 3 + 1], M->Pos[V * 3 + 2] + M->OriginZ - Piece.OriginZ,
								M->Nrm[V * 3], M->Nrm[V * 3 + 1], M->Nrm[V * 3 + 2]);
							Obj += Ln;
						}
						for (size_t T = 0; T + 2 < M->Idx.size(); T += 3)
						{
							std::snprintf(Ln, sizeof(Ln), "f %u//%u %u//%u %u//%u\n", M->Idx[T] + Base, M->Idx[T] + Base, M->Idx[T + 1] + Base, M->Idx[T + 1] + Base, M->Idx[T + 2] + Base, M->Idx[T + 2] + Base);
							Obj += Ln;
						}
						Base += int(M->Vertices());
					}
					for (const RideProp& Pr : Piece.Props)
					{
						if (Pr.Kind == RidePlan::PropWallStone) ++Walls;
						if (Pr.Kind == RidePlan::PropWallEnd) ++Heads;
						std::snprintf(Ln, sizeof(Ln), "%d %d %.3f %.3f %.3f %.4f %.4f %.4f %.4f %.4f\n", int(Pr.Kind), int(Pr.Variant), Pr.X, Pr.Y, Pr.Z, Pr.Yaw, Pr.Pitch, Pr.Scale, Pr.Stretch, Pr.Across);
						List += Ln;
					}
					const std::string Name = std::string(BridgeDir) + "/bridge_" + (Kit ? "kit_" : "slab_") + std::to_string(W) + "_" + std::to_string(First);
					Files::Write(Name + ".obj", Obj);
					if (Kit) Files::Write(Name + ".walls", List);
				}
			}
			std::printf("Bridges (%s): %d road pieces with a deck, %d wall lengths, %d wall heads\n", Kit ? "wall kit" : "slab", Pieces, Walls, Heads);
		}
		Plan->PropModelled[RidePlan::PropWallStone] = Plan->PropModelled[RidePlan::PropWallEnd] = false;
	}
	if (Plan->Ferry)
	{
		// [ferries stage 5] (the way by a ferry: the ride's road to its slipway, and the sat nav's way on from where it lands)
		const RidePlan::FerryLink& Fl = *Plan->Ferry;
		std::printf("ferry link: %s (%s), boarded at end %d: road %.0f m to %.1f,%.1f (finish '%s'), lands at %.1f,%.1f, %zu pins on, %.0f m on by road\n", Fl.Name.c_str(), Fl.Id.c_str(),
			Fl.BoardEnd, Plan->Length, Fl.Board.X, Fl.Board.Z, Plan->Turns.empty() ? "" : Plan->Turns.back().Onto.c_str(), Fl.Land.X, Fl.Land.Z, Fl.Pins.size(), Fl.OnM);
		Rect Round;
		Round.X0 = Fl.Land.X - 600.0; Round.Z0 = Fl.Land.Z - 600.0; Round.X1 = Fl.Land.X + 600.0; Round.Z1 = Fl.Land.Z + 600.0;
		Plan->LayBlocks(Round);
		const P2 To = Fl.Pins.back();
		const double Heading = std::atan2(-(To.X - Fl.Land.X), -(To.Z - Fl.Land.Z));
		std::shared_ptr<const RideDetour> On = Plan->FerryOnward(Fl.Land.X, Fl.Land.Z, Heading);
		if (!On) On = Plan->FerryOnward(Fl.Land.X, Fl.Land.Z, Heading + 3.14159265);
		if (On)
		{
			std::printf("ferry way on: %.0f m, %zu turns:", On->Length, On->Turns.size());
			for (const RidePlan::RideTurn& T : On->Turns) std::printf(" [%.0f %d %s]", T.Along, T.Turn, T.Onto.c_str());
			std::printf("\n");
		}
		else std::printf("ferry way on: NONE\n");
	}
	{
		int Urban = 0, All = 0;
		for (size_t I = 0; I < Plan->Road.size(); I += 12, ++All) Urban += Plan->Land->Cover(Plan->Road[I].At.X + 60.0, Plan->Road[I].At.Z) == 5 ? 1 : 0;
		std::printf("Thin map data: %d spots (the land beside the road built on at %d of %d points)\n", int(Plan->Thin.size()), Urban, All);
	}
	for (const ThinSpot& T : Plan->Thin) std::printf("  at %.1f km (%.4f, %.4f): %s\n", T.Along / 1000.0, T.At.Lat, T.At.Lon, T.Why.c_str());
	{
		// The railways near it (stage 5).
		int Pts = 0, Kinds[4] = {0, 0, 0, 0}, Old = 0;
		for (const RidePlan::RailLine& Run : Plan->Rails)
		{
			Pts += int(Run.At.size());
			Old += Run.Disused ? 1 : 0;
			for (unsigned char O : Run.On) ++Kinds[O & 3];
		}
		std::printf("  railways: %d lines (%d disused), %.1f km; %.1f km bridged, %.1f km in tunnels, %d level crossing points; %d platforms:", int(Plan->Rails.size()), Old,
			Pts * RidePlan::RailStep / 1000.0, Kinds[1] * RidePlan::RailStep / 1000.0, Kinds[2] * RidePlan::RailStep / 1000.0, Kinds[3], int(Plan->Platforms.size()));
		for (const RidePlan::Platform& Pl : Plan->Platforms) std::printf(" %s", Pl.Name.c_str());
		std::printf("\n");
		double Cut = 0.0, Bank = 0.0;
		for (const RidePlan::RailLine& Run : Plan->Rails)
			for (size_t I = 0; I < Run.At.size(); ++I)
			{
				if (Run.On[I] != 0) continue;
				const double Lie = Plan->Land->Height(Run.At[I].X, Run.At[I].Z) - (Run.Top[I] - 0.47);
				Cut = std::fmax(Cut, Lie);
				Bank = std::fmax(Bank, -Lie);
			}
		std::printf("  railways: deepest cutting %.1f m, highest bank %.1f m\n", Cut, Bank);
		// [level crossings] Each one, its road and type (World/WorldLevelCrossing).
		for (const RidePlan::LevelCrossing& X : Plan->LevelCrossings)
			{ const Geo Gx = Plan->Area.Roads.FrameOf().ToGeo(X.Mid.X, X.Mid.Z); std::printf("  level crossing at %.0f, %.0f (%.5f N, %.5f E): %s road %.1f m wide, %s (key %u)\n", X.Mid.X, X.Mid.Z, Gx.Lat, Gx.Lon, X.Class.c_str(), X.Half * 2.0, LevelX::TypeName(X.Type), X.Key); }
	}
	double Steep = 0.0, Crest = 0.0, Off = 0.0;
	if (std::getenv("WORLD_RIDE_PROFILE") != nullptr)   // (debug: the ride's road's height against the land, every 4th point)
		for (size_t I = 0; I < Plan->Road.size(); I += 4)
			std::printf("profile %zu along %.0f y %.2f land %.2f%s%s\n", I, Plan->Road[I].Along, Plan->Road[I].Height, Plan->Land->Height(Plan->Road[I].At.X, Plan->Road[I].At.Z), Plan->Road[I].Bridge ? " bridge" : "", Plan->Road[I].Tunnel ? " tunnel" : "");
	for (size_t I = 1; I + 1 < Plan->Road.size(); ++I)
	{
		const RoadPoint& P = Plan->Road[I];
		const double D = P.At.DistanceTo(Plan->Road[I - 1].At);
		if (D > 0.5) Steep = std::fmax(Steep, std::fabs(P.Height - Plan->Road[I - 1].Height) / D);
		Crest = std::fmax(Crest, std::fabs(Plan->Road[I + 1].Height - 2.0 * P.Height + Plan->Road[I - 1].Height));
		Off = std::fmax(Off, std::fabs(P.Height - Plan->Land->Height(P.At.X, P.At.Z)));
	}
	// The bends: the radius through each three points 8 m apart; the tight ones said.
	{
		int Tight = 0;
		double Least = 1e9;
		for (size_t I = 2; I + 2 < Plan->Road.size(); ++I)
		{
			const P2 A = Plan->Road[I - 2].At, B = Plan->Road[I].At, C = Plan->Road[I + 2].At;
			const double La = A.DistanceTo(B), Lb = B.DistanceTo(C), Lc = A.DistanceTo(C);
			const double Cross = std::fabs((B.X - A.X) * (C.Z - A.Z) - (B.Z - A.Z) * (C.X - A.X));
			const double Radius = Cross > 1e-9 ? La * Lb * Lc / (2.0 * Cross) : 1e9;
			if (Radius < Least) Least = Radius;
			if (Radius < 10.0)
			{
				++Tight;
				if (Tight <= 40) std::printf("  a bend of %.1f m radius at %.2f km (%.0f, %.0f)\n", Radius, Plan->Road[I].Along / 1000.0, B.X, B.Z);
			}
		}
		std::printf("The bends: tightest %.1f m radius; %d points tighter than 10 m\n", Least, Tight);
	}
	const auto T0 = std::chrono::steady_clock::now();
	RideMesh Tile;
	const double X0 = std::floor(Plan->Road[0].At.X / 256.0) * 256.0, Z0 = std::floor(Plan->Road[0].At.Z / 256.0) * 256.0;
	Plan->LandTile(X0, Z0, 256.0, 64, Tile);
	const double Ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - T0).count();
	std::printf("The ride: %.1f km of road in %d points, steepest %.3f, sharpest crest %.3f m in 4 m, %.2f m off the land at most; a 256 m square of ground in %.1f ms\n",
		Plan->Length / 1000.0, int(Plan->Road.size()), Steep, Crest, Off, Ms);
	{
		size_t SidePts = 0;
		for (const RidePlan::SideRoad& Sd : PlanSideRoads(*Plan)) SidePts += Sd.Pts.size();
		std::printf("Beside it: %d roads in %d points; %d bridges and %d tunnels on the way\n", int(Plan->PlanSides().size()), int(SidePts), Plan->Bridges, Plan->Tunnels);
		for (size_t I = 1; I < Plan->Road.size(); ++I)
			if (Plan->Road[I].Bridge && !Plan->Road[I - 1].Bridge)
			{
				size_t J = I;
				double Deep = 0.0;
				while (J + 1 < Plan->Road.size() && Plan->Road[J + 1].Bridge) { ++J; Deep = std::fmax(Deep, Plan->Road[J].Height - Plan->Land->Height(Plan->Road[J].At.X, Plan->Road[J].At.Z)); }
				std::printf("  a bridge at %.2f km, %.0f m long, %.1f m over the land at most\n", Plan->Road[I].Along / 1000.0, Plan->Road[J].Along - Plan->Road[I].Along, Deep);
			}
	}
	{
		// The other roads' bridges and tunnels, and where one goes over or under the ride's road.
		std::printf("On the roads beside it: %d bridges and %d tunnels\n", Plan->SideBridges, Plan->SideTunnels);
		int Shown = 0;
		for (const RidePlan::SideRoad& Sd : PlanSideRoads(*Plan))
			for (size_t I = 1; I < Sd.Pts.size(); ++I)
			{
				const RoadPoint& P = Sd.Pts[I];
				RidePlan::NearOpts MainOnly;
				MainOnly.MainOnly = true;
				RidePlan::NearHit Hit;
				if (!Plan->NearestOf(P.At.X, P.At.Z, MainOnly, Hit) || Hit.Dist > 2.0) continue;
				if (!(P.Bridge || P.Tunnel || Hit.Deck || Hit.Bore)) continue;
				if (++Shown <= 40)
					std::printf("  at %.2f km a road %s the ride's: %.1f m %s it\n", Plan->Road[size_t(Hit.Index)].Along / 1000.0, P.Bridge || Hit.Bore ? "goes over" : "goes under",
						std::fabs(P.Height - Hit.Height), P.Height > Hit.Height ? "above" : "below");
			}
	}
	{
		int Mouths = 0, GiveWays = 0;
		for (const RidePlan::SideRoad& Sd : PlanSideRoads(*Plan))
			for (const RidePlan::Mouth& M : Sd.Mouths) { if (M.Is) ++Mouths; if (M.Is && M.GiveWay) ++GiveWays; }
		int AtStart = 0;
		const std::vector<RidePlan::Knot> Knots = LaidKnots(*Plan);
		for (const RidePlan::Knot& K : Knots) if (K.Owner == 0) ++AtStart;
		std::printf("Junction mouths on the ride's road: %d, %d of them with give-way lines; %d junctions off it (%d at its ends)\n", Mouths, GiveWays, int(Knots.size()), AtStart);
		// [towns stage 3] The buildings drawn round the ride's start (WORLD_RIDE_OUTLINES=1): how many
		// came from true outlines, how long the squares took, and their tally.
		if (std::getenv("WORLD_RIDE_OUTLINES") != nullptr)
		{
			RidePlan::BuildingTally Tally;
			size_t Tris = 0;
			const auto OutT0 = std::chrono::steady_clock::now();
			const double Cx = std::floor(Plan->Road[0].At.X / 256.0) * 256.0, Cz = std::floor(Plan->Road[0].At.Z / 256.0) * 256.0;
			for (int Dz = -2; Dz <= 2; ++Dz)
				for (int Dx = -2; Dx <= 2; ++Dx)
				{
					RideMesh Body, Wash, Homes, Tops, Brick;
					const double Sx = Cx + Dx * 256.0, Sz = Cz + Dz * 256.0;
					Plan->BuildingsTile(Sx, Sz, 256.0, true, Plan->LookHere(Sx + 128.0, Sz + 128.0), Body, Wash, Homes, Tops, Brick, &Tally);
					Tris += (Body.Idx.size() + Wash.Idx.size() + Homes.Idx.size() + Tops.Idx.size() + Brick.Idx.size()) / 3;
				}
			const double OutMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - OutT0).count();
			std::printf("Buildings round the start (25 squares of 256 m): %d boxes from true outlines, %d drawn, %d terraces, %zu triangles, in %.0f ms\n",
				Tally.Outlined, Tally.Drawn, Tally.Terraces, Tris, OutMs);
			std::printf("Houses (not rows): 1 storey %d (%d from the map's height), 2 storeys %d (%d), 3+ %d (%d); by a road %d, a long side towards it %d\n",
				Tally.HouseFloors[0], Tally.HouseMapped[0], Tally.HouseFloors[1], Tally.HouseMapped[1], Tally.HouseFloors[2], Tally.HouseMapped[2],
				Tally.HousesByRoad, Tally.LongSideToRoad);
			std::printf("House roofs: %d hipped, %d lean-to of %d drawn\n", Tally.Hipped, Tally.LeanTo, Tally.Drawn);
			std::printf("Eaves (level %d): %d boxed, %d stone or flush, %d cornices, %d works gutters, %d felt trims\n", Plan->EavesLevel, Tally.EavesStyles[1], Tally.EavesStyles[2],
				Tally.EavesStyles[3], Tally.EavesStyles[4], Tally.EavesStyles[5]);   // [eaves]
			std::printf("House types: %d cottages, %d in village rows, %d detached, %d semis, %d terraced, %d tenements; %d bay windows; doors: %d set down to the ground, %d with steps\n", Tally.HouseKinds[0], Tally.HouseKinds[1],
				Tally.HouseKinds[2], Tally.HouseKinds[3], Tally.HouseKinds[4], Tally.HouseKinds[5], Tally.BayWindows, Tally.DoorsDropped, Tally.DoorSteps);
			std::printf("Shop fronts: %d units; front garden walls: %d houses\n", Tally.ShopFronts, Tally.FrontWalls);   // [towns stage 6]
			std::printf("House kit: %d detached houses from the kit; %d buildings out in a lake's water left out\n", Tally.HouseKit, Tally.Drowned);   // [house kit] [Ladybower]
			{
				// [towns stage 6] (the heritage lamps among the street lamps there, with WORLD_RIDE_FACADE)
				int Heritage = 0;
				std::vector<RideProp> Stood;
				for (int Dz = -2; Dz <= 2; ++Dz)
					for (int Dx = -2; Dx <= 2; ++Dx)
					{
						Plan->PropsTile(Cx + Dx * 256.0, Cz + Dz * 256.0, 256.0, Stood);
						for (const RideProp& Pr : Stood) Heritage += Pr.Kind == RidePlan::PropLampHeritage ? 1 : 0;
					}
				std::printf("Heritage street lamps: %d (shopping streets: %zu pieces)\n", Heritage, Plan->ShopPlaces.size());
			}
			// [towns stage 5] (the coverage: where the walls and roofs came from)
			const auto Share = [](const int* From, int K)
			{
				int All = 0;
				for (int I = 0; I < 7; ++I) All += From[I];
				return All > 0 ? 100.0 * From[K] / All : 0.0;
			};
			std::printf("Walling of houses, shops and flats: own tags %.0f%%, the street's %.0f%%, the town counted from tags %.0f%%, the town table %.0f%%, the atlas %.0f%%, the region %.0f%% (data: %.0f%%); %d sooted, %d painted by the sea\n",
				Share(Tally.WallFrom, 0), Share(Tally.WallFrom, 1), Share(Tally.WallFrom, 2), Share(Tally.WallFrom, 3), Share(Tally.WallFrom, 4), Share(Tally.WallFrom, 5),
				Share(Tally.WallFrom, 0) + Share(Tally.WallFrom, 1) + Share(Tally.WallFrom, 2), Tally.Sooted, Tally.Painted);
			std::printf("Their roofs: own tags %.0f%%, the street's %.0f%%, the town counted %.0f%%, the town table %.0f%%, the atlas %.0f%%, the region %.0f%%, by period %.0f%%\n",
				Share(Tally.RoofFrom, 0), Share(Tally.RoofFrom, 1), Share(Tally.RoofFrom, 2), Share(Tally.RoofFrom, 3), Share(Tally.RoofFrom, 4), Share(Tally.RoofFrom, 5), Share(Tally.RoofFrom, 6));
			{
				const LocalLook& L = Plan->LookHere(Cx + 128.0, Cz + 128.0);
				std::printf("The look at the start: %s, from %s; stone tint %.2f %.2f %.2f, brick %.3f %.3f %.3f, render %.0f%% brick %.0f%%, soot %.2f, paint %.2f\n", L.Name,
					L.From == LocalLook::FromTags ? "the map's tags" : L.From == LocalLook::FromTable ? "the town table" : L.From == LocalLook::FromAtlas ? "the atlas" : "the region",
					L.HouseStone.R, L.HouseStone.G, L.HouseStone.B, L.BrickColour.R, L.BrickColour.G, L.BrickColour.B, 100.0 * L.RenderShare, 100.0 * L.BrickShare, L.Soot, L.Paint);
				for (const auto& Src : Plan->TownSources) if (Src.rfind("atlas", 0) == 0) std::printf("  area: %s\n", Src.c_str());
			}
		}
		// [ride anywhere 3] The ride grown round a place (WORLD_RIDE_GROW=x,z in the frame, m): the cells
		// added, how long it took, and that every old road and the ride's own road are as they were.
		if (const char* GrowAt = std::getenv("WORLD_RIDE_GROW"))
		{
			double Gx = 0.0, Gz = 0.0;
			if (std::sscanf(GrowAt, "%lf,%lf", &Gx, &Gz) == 2)
			{
				const std::vector<CellId> Near = Plan->CellsToGrow(Gx, Gz, RidePlan::GrowPad);
				const auto GrowT0 = std::chrono::steady_clock::now();
				std::string GrowWhy;
				const std::shared_ptr<RidePlan> Big = RidePlan::Grow(Cells, Heights, *Plan, Gx, Gz, &GrowWhy);
				const double GrowMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - GrowT0).count();
				if (!Big) std::printf("Growing at (%.0f, %.0f): %zu cells near not read; not grown: %s\n", Gx, Gz, Near.size(), GrowWhy.c_str());
				else
				{
					const Region& G0 = Plan->Area.Roads;
					const Region& G1 = Big->Area.Roads;
					int Moved = 0;
					for (size_t E = 0; E < G0.Edges.size(); ++E)
					{
						const RoadEdge& A = G0.Edges[E];
						const RoadEdge& B = G1.Edges[E];
						if (A.A != B.A || A.B != B.B || A.Line.size() != B.Line.size()) { ++Moved; continue; }
						for (size_t K = 0; K < A.Line.size(); ++K)
							if (A.Line[K].X != B.Line[K].X || A.Line[K].Z != B.Line[K].Z) { ++Moved; break; }
					}
					double RoadOff = Plan->Road.size() == Big->Road.size() ? 0.0 : 1e9;
					for (size_t I = 0; I < Plan->Road.size() && I < Big->Road.size(); ++I)
						RoadOff = std::fmax(RoadOff, std::fabs(Plan->Road[I].At.X - Big->Road[I].At.X) + std::fabs(Plan->Road[I].At.Z - Big->Road[I].At.Z)
							+ std::fabs(Plan->Road[I].Height - Big->Road[I].Height));
					std::printf("Growing at (%.0f, %.0f): %zu cells near not read; grown from %zu to %zu cells, %zu to %zu roads in %.0f ms; "
						"%d old roads changed, the ride's road %.3f m off; %zu roads to draw again\n",
						Gx, Gz, Near.size(), Plan->Area.Cells.size(), Big->Area.Cells.size(), G0.Edges.size(), G1.Edges.size(), GrowMs, Moved, RoadOff,
						Big->RedrawRoads.size());
				}
			}
		}
		// [ride anywhere] The network round a place off the ride (WORLD_RIDE_ROAM=x,z in the frame, m):
		// its blocks within 1.2 km laid, and how long that took.
		if (const char* Roam = std::getenv("WORLD_RIDE_ROAM"))
		{
			double Rx = 0.0, Rz = 0.0;
			if (std::sscanf(Roam, "%lf,%lf", &Rx, &Rz) == 2)
			{
				TorqueWorld::Rect Around;
				Around.X0 = Rx - 1200.0; Around.Z0 = Rz - 1200.0; Around.X1 = Rx + 1200.0; Around.Z1 = Rz + 1200.0;
				const auto RoamT0 = std::chrono::steady_clock::now();
				const int Before = Plan->BlocksLaid();
				const std::vector<int> Roads = Plan->RoadsNear(Around, true);
				const double RoamMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - RoamT0).count();
				size_t Pts = 0;
				double Worst = 0.0;
				int NoGround = 0;
				for (int W : Roads)
				{
					Pts += Plan->RoadOf(W).size();
					for (const RoadPoint& P : Plan->RoadOf(W))
					{
						const double G = Plan->Land->Height(P.At.X, P.At.Z);
						if (std::isnan(G)) { ++NoGround; continue; }
						if (!P.Bridge && !P.Tunnel) Worst = std::fmax(Worst, std::fabs(P.Height - G));
					}
				}
				std::printf("  the roads there sit within %.1f m of the ground (%d points with none)\n", Worst, NoGround);
				{
					// [ride anywhere 4] the network's furniture there, made and then asked again (kept)
					std::vector<std::shared_ptr<const std::vector<RidePlan::Furnish>>> FurnHeld;
					std::vector<const RidePlan::Furnish*> FurnHere;
					const auto FurnT0 = std::chrono::steady_clock::now();
					Plan->NetworkFurniture(Around.X0, Around.Z0, Around.X1 - Around.X0, FurnHeld, FurnHere);
					const double FurnMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - FurnT0).count();
					std::map<int, int> ByKind;
					for (const RidePlan::Furnish* F : FurnHere) ++ByKind[F->Kind];
					std::printf("  the network's furniture there: %zu in %.0f ms (lamps %d, chevrons %d, post boxes %d, bus stops %d, benches %d, cattle grids %d, traffic lights %d, beacons %d, warnings %d)\n",
						FurnHere.size(), FurnMs, ByKind[RidePlan::StreetLamp], ByKind[RidePlan::Chevron], ByKind[RidePlan::PostBox], ByKind[RidePlan::BusStop],
						ByKind[RidePlan::Seat], ByKind[RidePlan::CattleGrid], ByKind[RidePlan::TrafficSignal], ByKind[RidePlan::Beacon], ByKind[RidePlan::WarnSign]);
				}
				RidePlan::NearHit Hit;
				const bool On = Plan->NearestOf(Rx, Rz, RidePlan::NearOpts(), Hit);
				std::printf("Roaming at (%.0f, %.0f): %d blocks laid in %.0f ms, %d roads in %d points; nearest road %s %.1f m off\n", Rx, Rz, Plan->BlocksLaid() - Before, RoamMs,
					int(Roads.size()), int(Pts), On ? std::to_string(Hit.Which).c_str() : "none", On ? Hit.Dist : -1.0);
				// (the sat nav's way back from a road there, heading north and then south)
				for (const int W : Roads)
				{
					if (W == 0) continue;
					const std::vector<RoadPoint>& On2 = Plan->RoadOf(W);
					if (On2.size() < 4) continue;
					const P2 At2 = On2[On2.size() / 2].At;
					for (const double Heading : {0.0, 3.14159265})
					{
						const auto WayT0 = std::chrono::steady_clock::now();
						const std::shared_ptr<const RideDetour> D = Plan->DetourFrom(At2.X, At2.Z, Heading, 0.0);
						const double DMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - WayT0).count();
						if (D == nullptr) { std::printf("  no way back from road %d\n", W); continue; }
						std::printf("  the way back from road %d at (%.0f, %.0f) heading %.0f: %.2f km, %d turns, rejoins at %.2f km (%.1f ms)\n", W, At2.X, At2.Z, Heading, D->Length / 1000.0,
							int(D->Turns.size()), D->RejoinAlong / 1000.0, DMs);
						for (const RidePlan::RideTurn& Tn : D->Turns) std::printf("    at %.2f km turn %d onto %s\n", Tn.Along / 1000.0, Tn.Turn, Tn.Onto.c_str());
						const RidePlan::RideNav Nv = Plan->NavDetour(*D, At2.X, At2.Z);
						std::printf("    nav: turn %d in %.0f m onto %s; %.2f km to the finish; on %s\n", Nv.Turn, Nv.ToTurn, Nv.Onto.c_str(), Nv.ToFinish / 1000.0, Nv.Road.c_str());
					}
					break;
				}
			}
		}
		// [waypoint] WORLD_RIDE_VIA=lat,lon[,name]: the sat nav's way by a waypoint from a quarter of the
		// way along, and how it says it as the rider goes (the info panel's click, beenster build 146).
		if (const char* ViaEnv = std::getenv("WORLD_RIDE_VIA"))
		{
			double VLat = 0.0, VLon = 0.0;
			char VName[64] = "the waypoint";
			if (std::sscanf(ViaEnv, "%lf,%lf,%63[^\n]", &VLat, &VLon, VName) >= 2 && Plan->Road.size() > 8)
			{
				const P2 V = Plan->Area.Roads.FrameOf().FromGeo(VLat, VLon);
				const RoadPoint& Rv = Plan->Road[Plan->Road.size() / 4];
				const RoadPoint& Rv2 = Plan->Road[Plan->Road.size() / 4 + 1];
				const double Hd = std::atan2(-(Rv2.At.X - Rv.At.X), -(Rv2.At.Z - Rv.At.Z));
				const auto ViaT0 = std::chrono::steady_clock::now();
				const std::shared_ptr<const RideDetour> Dv = Plan->DetourVia(Rv.At.X, Rv.At.Z, Hd, Rv.Along, V.X, V.Z, VName);
				const double ViaMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - ViaT0).count();
				if (Dv == nullptr) std::printf("Waypoint %s: no way by it from %.2f km (%.1f ms)\n", VName, Rv.Along / 1000.0, ViaMs);
				else
				{
					std::printf("Waypoint %s at (%.0f, %.0f): from %.2f km of %.2f, %.2f km there and back to the ride's road at %.2f km; reached at %.2f km, %.0f m from the place; %d turns (%.1f ms)\n",
						VName, V.X, V.Z, Rv.Along / 1000.0, Plan->FinishM / 1000.0, Dv->Length / 1000.0, Dv->RejoinAlong / 1000.0, Dv->ViaAlong / 1000.0, Dv->Via.DistanceTo(V),
						int(Dv->Turns.size()), ViaMs);
					for (const RidePlan::RideTurn& Tn : Dv->Turns) std::printf("    at %.2f km turn %d onto %s\n", Tn.Along / 1000.0, Tn.Turn, Tn.Onto.c_str());
					for (const double Frac : {0.0, 0.25, 0.5, 0.75, 0.99})
					{
						const size_t I = std::min(Dv->Line.size() - 1, size_t(Frac * double(Dv->Line.size() - 1)));
						const RidePlan::RideNav Nv = Plan->NavDetour(*Dv, Dv->Line[I].X, Dv->Line[I].Z);
						std::printf("    nav at %.2f km of the way: turn %d in %.0f m onto %s; %.2f km to the finish%s\n", Dv->Along[I] / 1000.0, Nv.Turn, Nv.ToTurn, Nv.Onto.c_str(),
							Nv.ToFinish / 1000.0, Nv.OffRoute ? " (off route!)" : "");
					}
					std::printf("    the ride's own from there: %.2f km to the finish\n", (Plan->FinishM - Rv.Along) / 1000.0);
				}
			}
		}
		int Shown = 0;
		for (const RidePlan::SideRoad& Sd : PlanSideRoads(*Plan))
			for (const RidePlan::Mouth& M : Sd.Mouths)
				if (M.Is && ++Shown <= 12) std::printf("  a mouth at %.2f km%s\n", Plan->Road[size_t(M.MainIndex)].Along / 1000.0, M.GiveWay ? ", give way" : "");
	}
	{
		// The ground's 4 m mesh against the road's edge: where the land's squares, straight between their
		// corners, stand over the tarmac just inside its edge, or leave the shoulder's foot in the air.
		const auto Mesh4 = [&Plan](double X, double Z)
		{
			const double Gx = std::floor(X / 4.0) * 4.0, Gz = std::floor(Z / 4.0) * 4.0, U = (X - Gx) / 4.0, V = (Z - Gz) / 4.0;
			const double H00 = Plan->Ground(Gx, Gz, 4.0), H10 = Plan->Ground(Gx + 4.0, Gz, 4.0), H01 = Plan->Ground(Gx, Gz + 4.0, 4.0), H11 = Plan->Ground(Gx + 4.0, Gz + 4.0, 4.0);
			// (the land's squares are cut corner to corner: A C B, B C D)
			return U + V <= 1.0 ? H00 + (H10 - H00) * U + (H01 - H00) * V : H11 + (H01 - H11) * (1.0 - U) + (H10 - H11) * (1.0 - V);
		};
		int Over = 0, Asked2 = 0, Air = 0, OverFlat = 0;
		double Worst = 0.0, WorstAir = 0.0;
		for (size_t I = 2; I + 2 < Plan->Road.size(); ++I)
		{
			const RoadPoint& P = Plan->Road[I];
			if (P.Bridge || P.Tunnel) continue;
			P2 D = Plan->Road[I + 1].At - Plan->Road[I - 1].At;
			D = D * (1.0 / D.Length());
			const P2 L(D.Z, -D.X);
			for (double Side : {1.0, -1.0})
			{
				++Asked2;
				const P2 In = P.At + L * (Side * (P.Half - 0.15)), Foot = P.At + L * (Side * (P.Half + RidePlan::Shoulder));
				const double Up = Mesh4(In.X, In.Z) - (P.Height + RoadLine::CrossHeight(Side * (P.Half - 0.15), P.Half, P.Bank));
				if (Up > 0.0) { ++Over; Worst = std::fmax(Worst, Up); }
				const double Gap = (P.Height + RoadLine::CrossHeight(Side * P.Half, P.Half, P.Bank) - RidePlan::ShoulderDrop) - Mesh4(Foot.X, Foot.Z);
				if (Gap > 0.0) { ++Air; WorstAir = std::fmax(WorstAir, Gap); }
				const P2 OnFlat = P.At + L * (Side * (P.Half + RidePlan::ShoulderFlat * 0.75));
				if (Mesh4(OnFlat.X, OnFlat.Z) > P.Height + RoadLine::CrossHeight(Side * P.Half, P.Half, P.Bank) - RidePlan::ShoulderDip) ++OverFlat;
			}
		}
		std::printf("The road's edges against the land's mesh: grass over the tarmac at %d of %d (%.3f m at most); over the shoulder's level part at %d; the shoulder's foot in the air at %d (%.3f m at most)\n", Over, Asked2, Worst, OverFlat, Air, WorstAir);
	}
	{
		// [OSM stage 4] The ground and paths the cells brought (none until the store has them, or WORLD_RIDE_GROUND).
		const GroundData& Gd = Plan->Area.Roads.Ground;
		std::map<std::string, int> ByKind;
		for (const GroundShape& Sh : Gd.Areas) ++ByKind[Sh.Kind];
		for (const GroundShape& Sh : Gd.Lines) ++ByKind[Sh.Kind];
		for (const GroundShape& Sh : Gd.Points) ++ByKind[Sh.Kind];
		for (const GroundShape& Sh : Gd.Paths) ++ByKind[Sh.Kind];
		std::printf("Ground: %d areas, %d lines, %d points, %d paths;", int(Gd.Areas.size()), int(Gd.Lines.size()), int(Gd.Points.size()), int(Gd.Paths.size()));
		for (const auto& Kv : ByKind) std::printf(" %s %d", Kv.first.c_str(), Kv.second);
		std::printf("\n");
	}
	{
		// [OSM stage 5] The road itself the cells brought (roadx): how much each rule will have to carry.
		const Region& G = Plan->Area.Roads;
		int Tagged = 0, WithLanes = 0, Single = 0, Widths = 0, Rings = 0, Lit = 0, Paved = 0, Halves = 0, Snapped = 0;
		for (int E = 0; E < int(G.Edges.size()); ++E)
			if (const RoadExtra* X = G.ExtraOf(E))
			{
				++Tagged;
				WithLanes += X->Lanes > 0 ? 1 : 0;
				Single += X->Lanes == 1 && X->Has(RoadExtra::Oneway) == false ? 1 : 0;
				Widths += X->Width > 0.0 ? 1 : 0;
				Rings += X->Has(RoadExtra::Roundabout) ? 1 : 0;
				Lit += X->Has(RoadExtra::Lit) ? 1 : 0;
				Paved += X->Has(RoadExtra::PaveLeft) || X->Has(RoadExtra::PaveRight) ? 1 : 0;
				Halves += X->Half.empty() ? 0 : 1;
			}
		std::map<std::string, int> ByKind;
		for (const MappedPoint& P : G.RoadPoints)
		{
			++ByKind[P.Kind];
			Snapped += P.Edge >= 0 ? 1 : 0;
		}
		std::printf("Road itself: %d of %d edges tagged (%d with lanes, %d single track, %d widths, %d roundabout, %d lit, %d paved, %d dual halves); %d points, %d on a road;",
			Tagged, int(G.Edges.size()), WithLanes, Single, Widths, Rings, Lit, Paved, Halves, int(G.RoadPoints.size()), Snapped);
		for (const auto& Kv : ByKind) std::printf(" %s %d", Kv.first.c_str(), Kv.second);
		std::printf("; %d barrier lines\n", int(G.Barriers.size()));
	}
	{
		// [OSM stage 5] The mapped marks on the ride's own road, and none of their paint off its edge.
		std::map<std::string, int> ByKind;
		for (const RidePlan::MappedMark& M : Plan->MainMapped) ++ByKind[M.Kind];
		std::vector<RidePlan::RoadMark> Marks;
		const double Len = Plan->Road.empty() ? 0.0 : Plan->Road.back().Along;
		Plan->MappedMarks(0, 0.0, Len, Marks);
		int OffEdge = 0, Paint = 0, Humps = 0, Bays = 0;
		for (const RidePlan::RoadMark& Mk : Marks)
		{
			Paint += Mk.Kind == RidePlan::MarkPaint ? 1 : 0;
			Humps += Mk.Kind == RidePlan::MarkHump ? 1 : 0;
			Bays += Mk.Kind == RidePlan::MarkBay ? 1 : 0;
			if (Mk.Kind == RidePlan::MarkBay) continue;
			double Half = 0.0;
			for (size_t I = 0; I + 1 < Plan->Road.size(); ++I)
				if (Plan->Road[I].Along <= Mk.From && Plan->Road[I + 1].Along > Mk.From) { Half = std::fmin(Plan->Road[I].Half, Plan->Road[I + 1].Half); break; }
			if (Mk.Left > Half + 0.01 || Mk.Right < -Half - 0.01) ++OffEdge;
		}
		if (std::getenv("WORLD_RIDE_MAPPED") != nullptr)
			for (const RidePlan::MappedMark& Mm : Plan->MainMapped) std::printf("MAPPED %s at %.1f dir %d drawn %d slant %.2f\n", Mm.Kind.c_str(), Mm.Along, Mm.Dir, Mm.LinesDrawn ? 1 : 0, Mm.Slant);
		std::printf("Mapped on the ride: %d;", int(Plan->MainMapped.size()));
		for (const auto& Kv : ByKind) std::printf(" %s %d", Kv.first.c_str(), Kv.second);
		std::printf("; marks: %d paint, %d hump slices, %d bay slices; paint off the road's edge: %d\n", Paint, Humps, Bays, OffEdge);
	}
	if (std::getenv("WORLD_RIDE_SIGHTS_FROM_LANDMARKS") != nullptr && Plan->Area.Roads.Sights.empty())
	{
		// (no places file baked here yet: the cells' landmarks stand in for them, to try the stops)
		Region& G = Plan->Area.Roads;
		for (const TorqueFit::Json& Lm : G.Landmarks)
		{
			Sight S;
			const std::string K = Lm.Str("kind");
			S.Kind = K == "worship" ? "church" : K;
			S.Name = Lm.Str("name");
			S.Qid = K == "castle" || K == "worship" ? "Q" + std::to_string(G.Sights.size() + 1) : "";
			S.At = P2(Lm.Num("x"), Lm.Num("z"));
			G.Sights.push_back(S);
		}
		const auto Began = std::chrono::steady_clock::now();
		Plan->IndexPlaces();
		std::printf("IndexPlaces: %.0f ms\n", std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - Began).count());
		Plan->IndexFields();
		if (std::getenv("WORLD_RIDE_RECIPES") != nullptr)
		{
			// (one of each recipe's kind in a row 40 m off the ride's road from 300 m along, 70 m apart)
			const char* Kinds[] = {"stone_circle", "standing_stone", "cross", "obelisk", "memorial", "church", "tower", "lighthouse", "windmill", "chimney", "castle_ruin", "castle", "hillfort",
				"stone_circle henge", "stone_circle arbor", "standing_stone arrows", "lighthouse hoad"};
			int K = 0;
			std::string TestSites;
			for (const char* Kd : Kinds)
			{
				const double Want = 300.0 + 70.0 * K++;
				for (size_t I = 1; I < Plan->Road.size(); ++I)
					if (Plan->Road[I].Along >= Want)
					{
						const P2 D = Plan->Road[I].At - Plan->Road[I - 1].At;
						const double L = std::fmax(1e-6, D.Length());
						Sight S;
						const std::string Full = Kd;
						S.Kind = Full.substr(0, Full.find(' '));
						S.Name = std::string("Test ") + Kd;
						S.Qid = "QT" + std::to_string(K);
						S.At = Plan->Road[I].At + P2(D.Z / L, -D.X / L) * (std::string(Kd) == "hillfort" ? 90.0 : 40.0);
						if (std::string(Kd) == "castle_ruin")
							for (const P2& C : {P2(-22, -15), P2(20, -18), P2(24, 12), P2(5, 20), P2(-20, 14)}) S.Outline.push_back(S.At + C);
						G.Sights.push_back(S);
						std::printf("recipe test %s at %.1f, %.1f\n", Kd, S.At.X, S.At.Z);
						if (Full.find(' ') != std::string::npos)
						{
							// [places stage 5] (a site note for it, as landmarks_uk.json's famous ones)
							const Geo Where = Frame(G.FrameLat, G.FrameLon).ToGeo(S.At.X, S.At.Z);
							const std::string Word = Full.substr(Full.find(' ') + 1);
							const char* Extra = Word == "henge" ? "\"radius\": 16.5, \"tall\": 4.1, \"stones\": 30, \"lintels\": true"
								: Word == "arbor" ? "\"radius\": 19, \"tall\": 2.0, \"stones\": 46, \"fallen\": true"
								: Word == "arrows" ? "\"radius\": 60, \"tall\": 6.0, \"stones\": 3" : "\"tall\": 30, \"banded\": false, \"unlit\": true";
							char Row[512];
							std::snprintf(Row, sizeof(Row), "%s{\"name\": \"%s\", \"match\": \"%s\", \"at\": [%.7f, %.7f], \"note\": \"test %s\", %s}", TestSites.empty() ? "" : ",",
								S.Name.c_str(), Word.c_str(), Where.Lat, Where.Lon, Word.c_str(), Extra);
							TestSites += Row;
						}
						break;
					}
			}
			if (!TestSites.empty()) SetSiteTable("{\"sites\": [" + TestSites + "]}");
		}
		if (std::getenv("WORLD_RIDE_RECIPES") != nullptr)
		{
			Plan->NoteSites();
			int Noted = 0;
			for (int N : Plan->SightNote) Noted += N >= 0 ? 1 : 0;
			std::printf("site notes on this ride's places: %d\n", Noted);
		}
		Plan->IndexPlaceRecipes();
		{
			int Dams = 0;
			for (const RidePlan::WildLine& W : Plan->WildLines) Dams += W.Kind == 1 ? 1 : 0;
			std::printf("Dams in the region: %d\n", Dams);
		}
		std::printf("Models: %d; recipes:", Plan->ModelCount);
		for (int Rk = 0; Rk < RidePlan::RecipeKinds; ++Rk) std::printf(" %d", Plan->RecipeCount[Rk]);
		std::printf("\n");
	}
	{
		// [build 171 cenotaph] (beenster: a war memorial in the middle of the A686) No place drawn on a road's
		// surface. (WORLD_RIDE_ONROAD=1: memorials, a cross, a stone and an obelisk mapped right on the ride's
		// road's middle and at its edge as well; each must end up off it)
		if (std::getenv("WORLD_RIDE_ONROAD") != nullptr)
		{
			Region& G = Plan->Area.Roads;
			const char* OnRoad[] = {"memorial", "memorial", "cross", "standing_stone", "obelisk"};
			for (int Q = 0; Q < 5; ++Q)
			{
				const double Want = 1600.0 + 90.0 * Q;
				for (size_t I = 1; I < Plan->Road.size(); ++I)
					if (Plan->Road[I].Along >= Want)
					{
						const P2 D = Plan->Road[I].At - Plan->Road[I - 1].At;
						const double L = std::fmax(1e-6, D.Length());
						Sight S;
						S.Kind = OnRoad[Q];
						S.Name = std::string("Test on the road ") + OnRoad[Q];
						S.At = Plan->Road[I].At + P2(D.Z / L, -D.X / L) * (Q % 2 == 0 ? 0.0 : Plan->Road[I].Half * 0.9);
						G.Sights.push_back(S);
						std::printf("recipe test on the road %s at %.1f, %.1f\n", OnRoad[Q], S.At.X, S.At.Z);
						break;
					}
			}
			Plan->NoteSites();
			Plan->IndexPlaceRecipes();
		}
		int OnRoad = 0;
		for (const RidePlan::PlaceRecipe& Pr : Plan->PlaceRecipes)
		{
			if (RidePlan::PlaceFootprint(Pr) <= 0.0) continue;
			// (against the roads as drawn: the blocks round it laid first, as when a rider comes near)
			Rect Box;
			Box.X0 = Pr.At.X - 40.0; Box.Z0 = Pr.At.Z - 40.0; Box.X1 = Pr.At.X + 40.0; Box.Z1 = Pr.At.Z + 40.0;
			Plan->LayBlocks(Box);
			if (Plan->PlaceOnRoad(Pr))
			{
				++OnRoad;
				RidePlan::NearOpts No;
				No.NoBores = true;
				RidePlan::NearHit Nh;
				Plan->NearestOf(Pr.At.X, Pr.At.Z, No, Nh);
				const Sight& Ps = Plan->Area.Roads.Sights[size_t(Pr.Sight)];
				std::printf("  PLACE ON ROAD: %s (%s %s) at %.1f, %.1f: %.1f m from road %d's middle, its half %.1f, reach %.1f%s\n", Ps.Name.c_str(), Ps.Kind.c_str(), Ps.Sub.c_str(),
					Pr.At.X, Pr.At.Z, Nh.Dist, Nh.Which, Nh.Half, RidePlan::PlaceFootprint(Pr), Nh.Deck ? " (on a bridge)" : "");
			}
		}
		for (int Ds : Plan->PlacesDroppedSights)
		{
			const Sight& Ps = Plan->Area.Roads.Sights[size_t(Ds)];
			std::printf("  place not drawn (on a road all round): %s (%s %s) at %.1f, %.1f\n", Ps.Name.c_str(), Ps.Kind.c_str(), Ps.Sub.c_str(), Ps.At.X, Ps.At.Z);
		}
		std::printf("Places on a road: %d of %d drawn (moved off %d, dropped %d)%s\n", OnRoad, int(Plan->PlaceRecipes.size()), Plan->PlacesMoved, Plan->PlacesDropped, OnRoad > 0 ? "  FAIL" : "");
	}
	{
		// [places stage 2] The stops made at the places worth riding to.
		std::printf("Places: %d looked at (of %d mapped), %d too far from a road; stops: %d made pull-offs, %d car parks, %d lay-bys, %d boards in streets\n", Plan->PlacesSeen,
			int(Plan->Area.Roads.Sights.size()), Plan->PlacesFar, Plan->PlaceStopCount[RidePlan::PlaceMade], Plan->PlaceStopCount[RidePlan::PlaceCarPark],
			Plan->PlaceStopCount[RidePlan::PlaceLayby], Plan->PlaceStopCount[RidePlan::PlaceStreet]);
		std::printf("Places stage 7: %d paths in to the places, %d kissing gates on them\n", Plan->PlacePaths, Plan->PlaceGates);
		// [roads stage 7] The petrol stations.
		{
			const Frame Fc(Plan->Area.Roads.FrameLat, Plan->Area.Roads.FrameLon);
			int Kiosks = 0, Three = 0, Garages = 0;
			for (const RidePlan::Forecourt& F : Plan->Forecourts) { Kiosks += F.Kiosk ? 1 : 0; Three += F.Islands == 3 ? 1 : 0; Garages += F.Garage ? 1 : 0; }
			std::printf("Forecourts: %d made of %d fuel stops (%d with a kiosk, %d with three islands, %d with a garage)\n", int(Plan->Forecourts.size()), Plan->FuelSeen, Kiosks, Three, Garages);
			// [garage] each garage clear of the canopy, the kiosk and the forecourt's edge
			for (size_t I = 0; I < Plan->Forecourts.size(); ++I)
			{
				RidePlan::GarageSpot G;
				if (!Plan->GarageOf(int(I), G)) continue;
				const RidePlan::Forecourt& F = Plan->Forecourts[I];
				const double Gu = F.GarageU, Gv0 = F.GarageV, Gv1 = F.GarageV + RidePlan::GarageDeep;
				const bool UnderCanopy = Gv0 < 5.0 + 9.0 && std::fabs(Gu) < F.CanopyLong * 0.5 + RidePlan::GarageWide * 0.5;
				const bool PastDepth = Gv1 > F.Depth - 0.5;
				const bool PastEnd = std::fabs(Gu) + RidePlan::GarageWide * 0.5 > F.Length * 0.5 - 5.0;
				bool OffRing = false;
				for (double U : {-0.5, 0.5})
					for (double V : {0.0, 1.0})
					{
						const P2 Q = F.RoadMid + F.Out * (F.Half + Gv0 + V * RidePlan::GarageDeep) + F.RoadDir * (Gu + U * RidePlan::GarageWide);
						OffRing = OffRing || !Plan->OnForecourt(Q.X, Q.Z);
					}
				if (UnderCanopy || PastDepth || PastEnd || OffRing)
					std::printf("  GARAGE FAIL %s: under canopy %d, past depth %d, past end %d, off the forecourt %d\n", F.Name.c_str(), UnderCanopy, PastDepth, PastEnd, OffRing);
			}
			std::printf("Town life: %d of %d campsites with pitches (%d tents, %d caravans, %d statics), %d fountains, %d chargers\n", Plan->CampsMade, Plan->CampsSeen,
				Plan->ThingCount[RidePlan::ThingTent], Plan->ThingCount[RidePlan::ThingCaravan], Plan->ThingCount[RidePlan::ThingStatic], Plan->ThingCount[RidePlan::ThingFountain],
				Plan->ThingCount[RidePlan::ThingCharger]);
			{
				// [car parks] How many, and the biggest near the ride's start (WORLD_RIDE_CARPARKS=n lists n with their bays
				// and cars, laid out as the squares lay them).
				std::printf("Car parks: %d tarmac, %d setts, %d gravel\n", Plan->CarParkCount[RidePlan::ParkTarmac], Plan->CarParkCount[RidePlan::ParkSetts], Plan->CarParkCount[RidePlan::ParkGravel]);
				const int Show = std::getenv("WORLD_RIDE_CARPARKS") != nullptr ? std::atoi(std::getenv("WORLD_RIDE_CARPARKS")) : 0;
				std::vector<std::pair<double, int>> Big;
				for (size_t I = 0; I < Plan->CarParks.size(); ++I) Big.push_back({-Plan->CarParks[I].Area, int(I)});
				std::sort(Big.begin(), Big.end());
				std::vector<RidePlan::ParkBay> Bays;
				for (int K = 0; K < Show && K < int(Big.size()); ++K)
				{
					const RidePlan::CarPark& C = Plan->CarParks[size_t(Big[size_t(K)].second)];
					Plan->CarParkBays(Big[size_t(K)].second, Bays);
					int Cars = 0, Badges = 0;
					for (const RidePlan::ParkBay& B : Bays) { Cars += B.Car ? 1 : 0; Badges += B.Badge ? 1 : 0; }
					P2 Mid;
					RideShapes::RingArea(C.Ring, Mid);
					const Geo ParkGeo = Plan->Area.Roads.FrameOf().ToGeo(Mid.X, Mid.Z);
					std::printf("  car park %d at %.5f,%.5f (%.0f, %.0f): %.0f m2, surface %d, %d bays (%d badge), %d cars, way in %s (%.0f, %.0f, in %.2f, %.2f)\n", Big[size_t(K)].second, ParkGeo.Lat, ParkGeo.Lon, Mid.X, Mid.Z,
						C.Area, C.Surface, int(Bays.size()), Badges, Cars, C.HasEntry ? "found" : "none", C.Entry.X - Mid.X, C.Entry.Z - Mid.Z, C.EntryIn.X, C.EntryIn.Z);
				}
				// [build 157 feedback] (banks inside car parks: WORLD_RIDE_CARPARKS_STEEP=n lists the n with most of
				// their ground too steep to be car park, left as land)
				const int ShowSteep = std::getenv("WORLD_RIDE_CARPARKS_STEEP") != nullptr ? std::atoi(std::getenv("WORLD_RIDE_CARPARKS_STEEP")) : 0;
				if (ShowSteep > 0)
				{
					std::vector<std::pair<double, int>> ByBank;
					int AnySteep = 0;
					for (size_t I = 0; I < Plan->CarParks.size(); ++I)
					{
						const RidePlan::CarPark& C = Plan->CarParks[I];
						int Inside = 0, Banked = 0;
						for (double Z = C.MinZ + 2.0; Z < C.MaxZ; Z += 4.0)
							for (double X = C.MinX + 2.0; X < C.MaxX; X += 4.0)
								if (RideShapes::InRing(C.Ring, X, Z)) { ++Inside; Banked += Plan->CarParkSteep(X, Z) ? 1 : 0; }
						if (Banked > 0) ++AnySteep;
						if (Inside > 0) ByBank.push_back({-double(Banked) / Inside, int(I)});
					}
					std::sort(ByBank.begin(), ByBank.end());
					{
						// (how level their ground is drawn: the share of points falling under 1 in 15 across 4 m)
						long long Flat = 0, All = 0;
						for (const RidePlan::CarPark& C : Plan->CarParks)
							for (double Z = C.MinZ + 2.0; Z < C.MaxZ; Z += 4.0)
								for (double X = C.MinX + 2.0; X < C.MaxX; X += 4.0)
								{
									if (!RideShapes::InRing(C.Ring, X, Z)) continue;
									const double A = Plan->LandDrawnAt(X - 2.0, Z), B = Plan->LandDrawnAt(X + 2.0, Z), Cc = Plan->LandDrawnAt(X, Z - 2.0), D = Plan->LandDrawnAt(X, Z + 2.0);
									if (std::isnan(A) || std::isnan(B) || std::isnan(Cc) || std::isnan(D)) continue;
									++All;
									Flat += std::hypot(B - A, D - Cc) < 4.0 / 15.0 ? 1 : 0;
								}
						std::printf("Car parks' ground: %.1f%% of %lld points level (under 1 in 15)\n", All ? 100.0 * double(Flat) / double(All) : 0.0, All);
					}
					std::printf("Car parks with steep ground in: %d\n", AnySteep);
					for (int K = 0; K < ShowSteep && K < int(ByBank.size()); ++K)
					{
						const RidePlan::CarPark& C = Plan->CarParks[size_t(ByBank[size_t(K)].second)];
						P2 Mid;
						RideShapes::RingArea(C.Ring, Mid);
						const Geo SteepGeo = Plan->Area.Roads.FrameOf().ToGeo(Mid.X, Mid.Z);
						Plan->CarParkBays(ByBank[size_t(K)].second, Bays);
						std::printf("  steep car park %d at %.5f,%.5f: %.0f m2, %.0f%% too steep, %d bays\n", ByBank[size_t(K)].second, SteepGeo.Lat, SteepGeo.Lon, C.Area, -ByBank[size_t(K)].first * 100.0, int(Bays.size()));
					}
				}
			}
			for (size_t I = 0; I < Plan->Forecourts.size() && I < 8; ++I)
			{
				const RidePlan::Forecourt& F = Plan->Forecourts[I];
				const Geo Gp = Fc.ToGeo(F.Canopy.X, F.Canopy.Z);
				std::printf("  forecourt %s at %.5f,%.5f: %.0f m deep, %d islands%s\n", F.Name.c_str(), Gp.Lat, Gp.Lon, F.Depth, F.Islands, F.Kiosk ? ", kiosk" : "");
			}
		}
		const Frame Fr(Plan->Area.Roads.FrameLat, Plan->Area.Roads.FrameLon);
		int Shown = 0;
		for (size_t I = 0; I < Plan->PlaceStops.size() && Shown < 12; ++I)
		{
			const RidePlan::PlaceStop& S = Plan->PlaceStops[I];
			const Sight& First = Plan->Area.Roads.Sights[size_t(S.Sights[0])];
			const Geo Where = Fr.ToGeo(S.At.X, S.At.Z);
			static const char* Hows[] = {"pull-off", "car park", "lay-by", "street"};
			std::printf("  stop '%s' (%s, %zu place%s): %s at %.5f,%.5f, %.0f m from it, depth %.1f m\n", Plan->PlaceStopName(int(I)).c_str(), First.Kind.c_str(), S.Sights.size(),
				S.Sights.size() == 1 ? "" : "s", Hows[S.How], Where.Lat, Where.Lon, S.At.DistanceTo(First.At), S.Depth);
			++Shown;
		}
	}
	if (const char* ProbeAt = std::getenv("WORLD_RIDE_PROBE"))
	{
		// (the roads round a point x,z: each one's nearest bit, how far, how wide, which way)
		P2 Q;
		std::sscanf(ProbeAt, "%lf,%lf", &Q.X, &Q.Z);
		Rect Round;
		Round.X0 = Q.X - 300.0; Round.Z0 = Q.Z - 300.0; Round.X1 = Q.X + 300.0; Round.Z1 = Q.Z + 300.0;
		Plan->LayBlocks(Round);
		RidePlan::NearOpts O;
		for (int Guard = 0; Guard < 6; ++Guard)
		{
			RidePlan::NearHit H;
			if (!Plan->NearestOf(Q.X, Q.Z, O, H) || H.Dist > 30.0) break;
			const std::vector<RoadPoint>& Pts = Plan->RoadOf(H.Which);
			std::printf("  probe: road %d (%zu points, %.0f m) at %.1f m along, %.2f m off its middle (half %.2f), height %.2f, one way %d dual %d\n", H.Which, Pts.size(), Pts.empty() ? 0.0 : Pts.back().Along, H.Along, H.Dist, H.Half,
				H.Height, int(Pts[size_t(H.Index)].OneWay), int(Pts[size_t(H.Index)].Dual));
			std::printf("    ground there %.2f\n", Plan->Ground(Q.X, Q.Z));
			O.NotRoad = H.Which;
			// (only one road can be left out at a time: the next nearest after this one)
		}
	}
	// [trains] WORLD_RIDE_TRAINS=1: the railways as the trains' routes (class, double track, wires, stops) and the
	// timetable's trains past the ride's start over two hours; WORLD_RIDE_TRAINS_PPM=file the routes from above,
	// coloured by class (main red, secondary orange, branch green, freight purple, heritage blue; lead ins grey,
	// buffers white dots); WORLD_RIDE_TRAINS_AT=lat,lon the place watched instead of the start.
	if (std::getenv("WORLD_RIDE_TRAINS") != nullptr)
	{
		const auto TrT0 = std::chrono::steady_clock::now();
		const std::shared_ptr<Trains::Network> Net = Trains::Network::Build(*Plan);
		const double TrMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - TrT0).count();
		std::printf("Trains: %s; built in %.0f ms\n", Net->Summary().c_str(), TrMs);
		for (size_t Ri = 0; Ri < Net->Routes.size(); ++Ri)
		{
			const Trains::Route& Rt = Net->Routes[Ri];
			std::string Stops;
			for (const Trains::Stop& Sp : Rt.Stops) Stops += (Stops.empty() ? "" : ", ") + Sp.Name + (Sp.Major ? "*" : "");
			std::printf("  route %zu %-9s %-40s %6.1f km own %6.1f km%s%s way %+d start %s end %s, %zu services; stops: %s\n", Ri, Trains::ClassName(Rt.Class), Rt.Name.empty() ? "(unnamed)" : Rt.Name.c_str(),
				(Rt.S[size_t(Rt.OwnTo)] - Rt.S[size_t(Rt.OwnFrom)]) / 1000.0, Rt.Length() / 1000.0, Rt.Double ? " double" : "", Rt.Electric ? " wired" : "", Rt.Way, Rt.OpenStart ? "open" : "BUFFERS", Rt.OpenEnd ? "open" : "BUFFERS",
				Net->Services[Ri].size(), Stops.c_str());
			// (WORLD_RIDE_TRAINS_RAILS=1: the drawn railway lines it runs along, in order, and the km on each)
			if (std::getenv("WORLD_RIDE_TRAINS_RAILS") != nullptr && Rt.Length() > 5000.0)
			{
				size_t From = 0;
				for (size_t K = 1; K <= Rt.Rail.size(); ++K)
					if (K == Rt.Rail.size() || Rt.Rail[K] != Rt.Rail[From])
					{
						const P2 A = Rt.At[From];
						std::printf("      rail %d %.1f-%.1f km (at %.0f,%.0f)\n", Rt.Rail[From], Rt.S[From] / 1000.0, Rt.S[K - 1] / 1000.0, A.X, A.Z);
						From = K;
					}
			}
		}
		P2 Watch = Plan->Road[0].At;
		if (const char* AtEnv = std::getenv("WORLD_RIDE_TRAINS_AT"))
		{
			double La = 0.0, Lo = 0.0;
			if (std::sscanf(AtEnv, "%lf,%lf", &La, &Lo) == 2) Watch = Plan->Area.Roads.FrameOf().FromGeo(La, Lo);
			// (or a station by name: stop:Levisham)
			else if (std::string(AtEnv).rfind("stop:", 0) == 0)
				for (const Trains::Route& Rt : Net->Routes)
					for (const Trains::Stop& St : Rt.Stops)
						if (St.Name == AtEnv + 5) Watch = Rt.At[size_t(St.At)];
		}
		// (two hours from 08:00 (WORLD_RIDE_TRAINS_HOUR=h: from h) in 10 s steps: each train seen within 400 m, once)
		const double FromHour = std::getenv("WORLD_RIDE_TRAINS_HOUR") ? std::atof(std::getenv("WORLD_RIDE_TRAINS_HOUR")) : 8.0;
		std::set<uint64_t> Seen;
		std::vector<Trains::TrainNow> Now;
		int Passed = 0;
		double Worst = 0.0;
		for (double T = 0.0; T < 7200.0; T += 10.0)
		{
			Trains::Clock C;
			C.T = 1.0e6 + T;
			C.Hour = FromHour + T / 3600.0;
			C.Day = 180;
			const auto Q0 = std::chrono::steady_clock::now();
			Net->Near(C, Watch.X, Watch.Z, 400.0, Now);
			Worst = std::fmax(Worst, std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - Q0).count());
			for (const Trains::TrainNow& Tr : Now)
			{
				if (!Seen.insert(Tr.Id).second) continue;
				++Passed;
				const Trains::Route& Rt = Net->Routes[size_t(Tr.Route)];
				const Trains::Service& Sv = Net->Services[size_t(Tr.Route)][size_t(Tr.Service)];
				std::printf("    %02d:%02d %-10s on %-34s %s %3.0f mph, %zu vehicles, %.0f m away%s\n", int(C.Hour), int(std::fmod(C.Hour, 1.0) * 60.0), Trains::KindName(Tr.Train), Rt.Name.c_str(),
					Sv.Dir > 0 ? "along" : "back ", Tr.Speed * 2.23694, Tr.Cars.size(), Tr.Dist, Tr.Standing ? " (standing)" : "");
			}
		}
		std::printf("Trains past the watched place %02d:00 for two hours: %d; worst Near() %.3f ms\n", int(FromHour), Passed, Worst);
		// (the level crossings: how long each is shut over the same two hours, by the timetable)
		if (!Plan->LevelCrossings.empty())
		{
			int Ever = 0;
			double ShutS = 0.0, LongestS = 0.0;
			for (const RidePlan::LevelCrossing& Lx : Plan->LevelCrossings)
			{
				double Run = 0.0, Sum = 0.0;
				for (double T = 0.0; T < 7200.0; T += 5.0)
				{
					Trains::Clock C;
					C.T = 1.0e6 + T;
					C.Hour = FromHour + T / 3600.0;
					if (Net->Closed(C, Lx.Line, Lx.First, Lx.Last, 30.0)) { Sum += 5.0; Run += 5.0; LongestS = std::fmax(LongestS, Run); }
					else Run = 0.0;
				}
				if (Sum > 0.0) ++Ever;
				ShutS += Sum;
			}
			std::printf("Level crossings: %zu, %d shut for a train in the two hours; shut %.1f min an hour on average, longest %.0f s\n", Plan->LevelCrossings.size(), Ever,
				ShutS / 60.0 / 2.0 / double(Plan->LevelCrossings.size()), LongestS);
		}
		if (const char* Ppm = std::getenv("WORLD_RIDE_TRAINS_PPM"))
		{
			double Mx0 = 1e18, Mz0 = 1e18, Mx1 = -1e18, Mz1 = -1e18;
			for (const Trains::Route& Rt : Net->Routes) { Mx0 = std::fmin(Mx0, Rt.X0); Mz0 = std::fmin(Mz0, Rt.Z0); Mx1 = std::fmax(Mx1, Rt.X1); Mz1 = std::fmax(Mz1, Rt.Z1); }
			const int W = 2000;
			const double Scale = double(W) / std::fmax(1.0, std::fmax(Mx1 - Mx0, Mz1 - Mz0));
			const int H = std::max(1, int((Mz1 - Mz0) * Scale) + 1), Wd = std::max(1, int((Mx1 - Mx0) * Scale) + 1);
			std::vector<unsigned char> Px(size_t(Wd) * size_t(H) * 3, 18);
			const auto Dot = [&](double X, double Z, int Cr, int Cg, int Cb, int Rad)
			{
				const int Cx = int((X - Mx0) * Scale), Cz = int((Z - Mz0) * Scale);
				for (int Dz = -Rad; Dz <= Rad; ++Dz)
					for (int Dx = -Rad; Dx <= Rad; ++Dx)
					{
						const int Ix = Cx + Dx, Iz = Cz + Dz;
						if (Ix < 0 || Iz < 0 || Ix >= Wd || Iz >= H) continue;
						unsigned char* P = &Px[(size_t(Iz) * size_t(Wd) + size_t(Ix)) * 3];
						P[0] = (unsigned char)Cr; P[1] = (unsigned char)Cg; P[2] = (unsigned char)Cb;
					}
			};
			// (the drawn railways under them, dim: a broken run shows as dim track without colour)
			for (const RidePlan::RailLine& Run : Plan->Rails)
				for (const P2& Q : Run.At) Dot(Q.X, Q.Z, Run.Disused ? 45 : 90, Run.Disused ? 40 : 90, Run.Disused ? 35 : 90, 0);
			static const int Col[6][3] = {{90, 90, 90}, {230, 40, 40}, {250, 150, 30}, {60, 200, 60}, {170, 80, 220}, {60, 140, 255}};
			for (const Trains::Route& Rt : Net->Routes)
				for (size_t I = 0; I < Rt.At.size(); ++I)
				{
					const bool Own = int(I) >= Rt.OwnFrom && int(I) <= Rt.OwnTo;
					const int* C = Col[int(Rt.Class)];
					if (Own) Dot(Rt.At[I].X, Rt.At[I].Z, C[0], C[1], C[2], Rt.Class == Trains::LineClass::Main ? 1 : 0);
				}
			for (const Trains::Route& Rt : Net->Routes)
			{
				if (!Rt.OpenStart) Dot(Rt.At.front().X, Rt.At.front().Z, 255, 255, 255, 3);
				if (!Rt.OpenEnd) Dot(Rt.At.back().X, Rt.At.back().Z, 255, 255, 255, 3);
				for (const Trains::Stop& Sp : Rt.Stops) Dot(Rt.At[size_t(Sp.At)].X, Rt.At[size_t(Sp.At)].Z, 255, 255, 0, 2);
			}
			if (FILE* F = std::fopen(Ppm, "wb"))
			{
				std::fprintf(F, "P6\n%d %d\n255\n", Wd, H);
				std::fwrite(Px.data(), 1, Px.size(), F);
				std::fclose(F);
				std::printf("Trains: routes drawn to %s (%d x %d, %.2f px a metre)\n", Ppm, Wd, H, Scale);
			}
		}
	}
	if (const char* RailsNear = std::getenv("WORLD_RIDE_RAILS_NEAR"))
	{
		// (the railways within r m of the ride's start: each sample's place from the start, what it is on,
		// its rails' top, the land's own height and the ground the game draws under it; and how many
		// samples anywhere stand clear of the ground off a bridge)
		const double Reach = std::atof(RailsNear);
		const P2 Start = Plan->Road[0].At;
		Rect Round;
		Round.X0 = Start.X - Reach - 100.0; Round.Z0 = Start.Z - Reach - 100.0; Round.X1 = Start.X + Reach + 100.0; Round.Z1 = Start.Z + Reach + 100.0;
		Plan->LayBlocks(Round);
		int Floating = 0, Looked = 0;
		for (size_t L = 0; L < Plan->Rails.size(); ++L)
		{
			const RidePlan::RailLine& Run = Plan->Rails[L];
			for (size_t I = 0; I < Run.At.size(); ++I)
			{
				const P2 A = Run.At[I];
				if (A.DistanceTo(Start) > Reach) continue;
				const double G = Plan->Ground(A.X, A.Z), Lie = Plan->Land ? Plan->Land->Height(A.X, A.Z) : 0.0;
				// (and 4 m to its side: the bank it stands on)
				const P2 Next = Run.At[I + 1 < Run.At.size() ? I + 1 : I - 1];
				P2 D = Next - A;
				const double Len = std::fmax(1e-6, std::hypot(D.X, D.Z));
				D = D * (1.0 / Len);
				const double Gs = std::fmin(Plan->Ground(A.X + D.Z * 4.0, A.Z - D.X * 4.0), Plan->Ground(A.X - D.Z * 4.0, A.Z + D.X * 4.0));
				++Looked;
				const bool Hangs = (Run.On[I] == 0 || Run.On[I] == 3) && G < Run.Top[I] - 1.5;   // (a side that falls away has its retaining wall)
				Floating += Hangs ? 1 : 0;
				std::printf("  rail %zu.%zu at %.0f, %.0f: on %d top %.1f land %.1f ground %.1f side %.1f%s\n", L, I, A.X - Start.X, A.Z - Start.Z, int(Run.On[I]), Run.Top[I], Lie, G, Gs, Hangs ? "  FLOATING" : "");
			}
		}
		std::printf("Rails near the start: %d samples, %d floating off a bridge\n", Looked, Floating);
	}
	// [pub signs] (WORLD_RIDE_PUBS=1: every pub sign of the ride measured in the buildings as they are drawn:
	// BuildingsTile's square for the pub, which draws the board with the building. The board found among
	// its triangles (its back plate, 3 cm out from the wall's plane); from half a metre in front of its
	// middle and both its ends, at its top, middle and foot, a ray straight back at the wall: each must meet
	// a drawn wall within 10 cm of the board's back. And the board upright: its ends' tops and feet level,
	// every point of its back plate in the one plane. WORLD_RIDE_PUBS_EACH=1 lists each sign.)
	if (std::getenv("WORLD_RIDE_PUBS") != nullptr)
	{
		const Region& Gr = Plan->Area.Roads;
		int Signs = 0, Placed = 0, OnWall = 0, OffWall = 0, Upright = 0, Shared = 0, NoBoard = 0;
		std::vector<const Building*> UsedWalls;
		int Why[6] = {0, 0, 0, 0, 0, 0};
		double WorstGap = 0.0, WorstTilt = 0.0, OldWorst = 0.0;
		std::map<std::pair<long long, long long>, std::vector<std::array<double, 10>>> Drawn;   // (each square's buildings' triangles, world metres; [9] 1 for a pub board's back plate by its colour, 2 its face)
		const double Sq = 256.0;
		const auto DrawnIn = [&](double X, double Z) -> const std::vector<std::array<double, 10>>&
		{
			const long long Kx = (long long)std::floor(X / Sq), Kz = (long long)std::floor(Z / Sq);
			auto It = Drawn.find({Kx, Kz});
			if (It != Drawn.end()) return It->second;
			std::vector<std::array<double, 10>>& Tris = Drawn[{Kx, Kz}];
			RideMesh M, Washed, Houses, Roofs, Bricks;
			for (RideMesh* Mm : {&M, &Washed, &Houses, &Roofs, &Bricks}) { Mm->OriginX = double(Kx) * Sq; Mm->OriginZ = double(Kz) * Sq; }
			Plan->BuildingsTile(double(Kx) * Sq, double(Kz) * Sq, Sq, true, Plan->LookHere(double(Kx) * Sq + Sq * 0.5, double(Kz) * Sq + Sq * 0.5), M, Washed, Houses, Roofs, Bricks);
			const std::function<void(const RideMesh*)> Take = [&](const RideMesh* Mm)
			{
				if (!Mm) return;
				for (size_t T = 0; T + 2 < Mm->Idx.size(); T += 3)
				{
					std::array<double, 10> Tri;
					Tri[9] = 0.0;
					for (size_t K = 0; K < 3; ++K)
					{
						const size_t V = Mm->Idx[T + K];
						// (DrawPubBoard's paints: its back plate each of them at 0.6)
						static const float Paints[4][3] = {{0.01f, 0.06f, 0.025f}, {0.12f, 0.012f, 0.015f}, {0.008f, 0.015f, 0.07f}, {0.012f, 0.012f, 0.012f}};
						double Kind = 0.0;
						if (Mm->Col.size() >= (V + 1) * 3)
							for (const float* Pt : Paints)
								for (double By : {0.6, 1.0})
									if (std::fabs(double(Mm->Col[V * 3]) - double(float(Pt[0] * By))) < 1e-6 && std::fabs(double(Mm->Col[V * 3 + 1]) - double(float(Pt[1] * By))) < 1e-6
										&& std::fabs(double(Mm->Col[V * 3 + 2]) - double(float(Pt[2] * By))) < 1e-6) Kind = By < 1.0 ? 1.0 : 2.0;
						Tri[9] = K == 0 ? Kind : (Tri[9] == Kind ? Kind : 0.0);
						Tri[K * 3] = double(Mm->Pos[V * 3]) + Mm->OriginX;
						Tri[K * 3 + 1] = double(Mm->Pos[V * 3 + 1]);
						Tri[K * 3 + 2] = double(Mm->Pos[V * 3 + 2]) + Mm->OriginZ;
					}
					Tris.push_back(Tri);
				}
				for (const RideMesh* Sub : {Mm->Extra.get(), Mm->Stone.get(), Mm->Masonry.get(), Mm->Render.get(), Mm->Roofing.get(), Mm->Brickwork.get(), Mm->Signs.get()}) Take(Sub);
			};
			for (const RideMesh* Mm : {&M, &Washed, &Houses, &Roofs, &Bricks}) Take(Mm);
			return Tris;
		};
		for (const RidePlan::Furnish& F : Plan->Furniture)
		{
			if (F.Kind != RidePlan::PubSign) continue;
			++Signs;
			RidePlan::PubWall Wall;
			const int Res = Plan->PubSignWall(F, Wall);
			++Why[std::clamp(Res, 0, 5)];
			// (where build 169 hung it: the wall's way out times the other side's half)
			if (F.Home >= 0)
			{
				const Building& Hb0 = Gr.Buildings[size_t(F.Home)];
				OldWorst = std::fmax(OldWorst, std::fabs(Hb0.W - Hb0.D) * 0.5);
			}
			if (Res != 0) continue;
			// (one board to a wall: the first pub's)
			if (std::find(UsedWalls.begin(), UsedWalls.end(), Wall.Pub) != UsedWalls.end()) { ++Shared; continue; }
			UsedWalls.push_back(Wall.Pub);
			++Placed;
			const std::vector<std::array<double, 10>>& Tris = DrawnIn(Wall.Pub->X, Wall.Pub->Z);
			const P2 U(Wall.Face.Z, -Wall.Face.X);
			const auto DepthOf = [&](double X, double Z) { return (X - Wall.At.X) * Wall.Face.X + (Z - Wall.At.Z) * Wall.Face.Z; };
			const auto AlongOf = [&](double X, double Z) { return (X - Wall.At.X) * U.X + (Z - Wall.At.Z) * U.Z; };
			// (the board: the triangles standing within 2 to 10 cm of the wall's plane, within 4 m of its middle)
			double TopL = -1e9, TopR = -1e9, BotL = 1e9, BotR = 1e9, Lo = 1e9, Hi = -1e9, Left = 1e9, Right = -1e9, Bow = 0.0;
			std::vector<char> IsBoard(Tris.size(), 0);
			for (size_t T = 0; T < Tris.size(); ++T)
			{
				bool In = true;
				for (size_t K = 0; K < 3 && In; ++K)
				{
					const double Dp = DepthOf(Tris[T][K * 3], Tris[T][K * 3 + 2]);
					In = Tris[T][9] > 0.0 && Dp > -0.2 && Dp < 0.3 && std::fabs(AlongOf(Tris[T][K * 3], Tris[T][K * 3 + 2])) < 4.0 && std::fabs(Tris[T][K * 3 + 1] - Wall.Foot) < 12.0;
				}
				if (!In) continue;
				IsBoard[T] = 1;
				if (Tris[T][9] != 1.0) continue;   // (the back plate)
				for (size_t K = 0; K < 3; ++K)
				{
					const double X = Tris[T][K * 3], Y = Tris[T][K * 3 + 1], Z = Tris[T][K * 3 + 2];
					const double Dp = DepthOf(X, Z), Su = AlongOf(X, Z);
					Bow = std::fmax(Bow, std::fabs(Dp - 0.03));
					Lo = std::fmin(Lo, Y); Hi = std::fmax(Hi, Y);
					Left = std::fmin(Left, Su); Right = std::fmax(Right, Su);
					if (Su > 0.0) { TopR = std::fmax(TopR, Y); BotR = std::fmin(BotR, Y); }
					else { TopL = std::fmax(TopL, Y); BotL = std::fmin(BotL, Y); }
				}
			}
			if (Hi < Lo || TopL < -1e8 || TopR < -1e8)
			{
				++NoBoard;
				int Near = 0;
				for (const std::array<double, 10>& Tr : Tris)
					if (std::fabs(DepthOf(Tr[0], Tr[2])) < 0.5 && std::fabs(AlongOf(Tr[0], Tr[2])) < 3.0) ++Near;
				std::printf("  pub sign not drawn: '%s' (%d of the square's triangles by its wall; building %.1f x %.1f m at %.1f,%.1f)\n", F.Text.c_str(), Near, Wall.Pub->W, Wall.Pub->D, Wall.Pub->X, Wall.Pub->Z);
				continue;
			}
			const double W = Right - Left, MidY = (Lo + Hi) * 0.5, Hb = Hi - Lo;
			const double Tilt = std::fmax(std::atan2(std::fabs(TopL - TopR), W), std::atan2(std::fabs(BotL - BotR), W)) * 57.29578;
			if (Tilt < 0.5 && Bow < 0.005) ++Upright;
			WorstTilt = std::fmax(WorstTilt, Tilt);
			// (the wall behind the board, the board's own triangles left out: the nearest of its top, middle and
			// foot at each of its middle and its ends, so a window's reveal behind it doesn't count as a gap)
			double Gap = 0.0;
			for (double Su : {(Left + Right) * 0.5, Left + 0.05, Right - 0.05})
			{
				double Behind = 1e9;
				for (double Sv : {-0.4, 0.0, 0.4})
				{
					const double O[3] = {Wall.At.X + U.X * Su + Wall.Face.X * 0.53, MidY + Sv * Hb, Wall.At.Z + U.Z * Su + Wall.Face.Z * 0.53};
					const double D[3] = {-Wall.Face.X, 0.0, -Wall.Face.Z};
					double Best = 1e9;
					for (size_t T = 0; T < Tris.size(); ++T)
					{
						if (IsBoard[T]) continue;
						const std::array<double, 10>& Tr = Tris[T];
						const double E1[3] = {Tr[3] - Tr[0], Tr[4] - Tr[1], Tr[5] - Tr[2]}, E2[3] = {Tr[6] - Tr[0], Tr[7] - Tr[1], Tr[8] - Tr[2]};
						const double Pv[3] = {D[1] * E2[2] - D[2] * E2[1], D[2] * E2[0] - D[0] * E2[2], D[0] * E2[1] - D[1] * E2[0]};
						const double Det = E1[0] * Pv[0] + E1[1] * Pv[1] + E1[2] * Pv[2];
						if (std::fabs(Det) < 1e-12) continue;
						const double Tv[3] = {O[0] - Tr[0], O[1] - Tr[1], O[2] - Tr[2]};
						const double Uu = (Tv[0] * Pv[0] + Tv[1] * Pv[1] + Tv[2] * Pv[2]) / Det;
						if (Uu < -1e-6 || Uu > 1.0 + 1e-6) continue;
						const double Qv[3] = {Tv[1] * E1[2] - Tv[2] * E1[1], Tv[2] * E1[0] - Tv[0] * E1[2], Tv[0] * E1[1] - Tv[1] * E1[0]};
						const double Vv = (D[0] * Qv[0] + D[1] * Qv[1] + D[2] * Qv[2]) / Det;
						if (Vv < -1e-6 || Uu + Vv > 1.0 + 1e-6) continue;
						const double Tt = (E2[0] * Qv[0] + E2[1] * Qv[1] + E2[2] * Qv[2]) / Det;
						if (Tt > 0.0 && Tt < Best) Best = Tt;
					}
					Behind = std::fmin(Behind, std::fabs(Best - 0.5));
				}
				Gap = std::fmax(Gap, Behind);
			}
			if (std::getenv("WORLD_RIDE_PUBS_EACH")) std::printf("    '%s': gap %.3f, tilt %.2f, bow %.3f, board %.1f x %.2f m, its middle %.2f m up, wall %.1f m\n", F.Text.c_str(), Gap, Tilt, Bow, W, Hb, MidY - Wall.Foot, Wall.Wall);
			WorstGap = std::fmax(WorstGap, Gap);
			if (Gap <= 0.10) ++OnWall;
			else
			{
				++OffWall;
				const Geo Where = Gr.FrameOf().ToGeo(Wall.At.X, Wall.At.Z);
				std::printf("  pub sign off its wall: '%s' at %.5f,%.5f, %.2f m from the drawn wall\n", F.Text.c_str(), Where.Lat, Where.Lon, Gap > 1e8 ? -1.0 : Gap);
			}
		}
		std::printf("Pub signs: %d; drawn %d, on a drawn wall %d (%d off it, worst gap %.3f m), upright %d (worst tilt %.2f deg), %d not drawn; none where: no building %d, building not drawn %d, wall too short %d, on the road %d, no ground %d; %d share a wall with another pub's\n",
			Signs, Placed - NoBoard, OnWall, OffWall, WorstGap, Upright, WorstTilt, NoBoard, Why[1], Why[2], Why[3], Why[4], Why[5], Shared);
		std::printf("  (build 169's way: up to %.2f m out from the wall, and the signs whose buildings aren't drawn hung up anyway)\n", OldWorst);
		// (a board not drawn can't hang in the air: BuildingsTile draws it only with its building. Those are
		// listed above, as pubs whose building the square left out after all)
		std::printf("Pub signs check: %s\n", OffWall == 0 && Upright == Placed - NoBoard ? "PASS" : "FAIL");
	}
	if (const char* TallNear = std::getenv("WORLD_RIDE_TALL"))
	{
		// (what stands more than 6 m over the ground within r m of the ride's start, by layer, in 8 m squares:
		// each square's top, its colour and how many triangles)
		const double Reach = std::atof(TallNear);
		const P2 Start = Plan->Road[0].At;
		std::map<std::string, std::map<std::pair<int, int>, std::array<double, 5>>> Seen;
		const std::function<void(const RideMesh*, const std::string&)> Walk = [&](const RideMesh* M, const std::string& Tag)
		{
			if (M == nullptr) return;
			for (size_t T = 0; T + 2 < M->Idx.size(); T += 3)
			{
				const uint32_t V = M->Idx[T];
				const double X = M->OriginX + M->Pos[V * 3], Y = M->Pos[V * 3 + 1], Z = M->OriginZ + M->Pos[V * 3 + 2];
				if (std::hypot(X - Start.X, Z - Start.Z) > Reach) continue;
				const double G = Plan->Ground(X, Z);
				if (std::isnan(G) || Y - G < (std::getenv("WORLD_RIDE_TALL_M") ? std::atof(std::getenv("WORLD_RIDE_TALL_M")) : 6.0)) continue;
				std::array<double, 5>& A = Seen[Tag][{int(std::floor((X - Start.X) / 8.0)), int(std::floor((Z - Start.Z) / 8.0))}];
				A[0] = std::fmax(A[0], Y - G);
				if (!M->Col.empty()) { A[1] = M->Col[V * 3]; A[2] = M->Col[V * 3 + 1]; A[3] = M->Col[V * 3 + 2]; }
				A[4] += 1.0;
			}
			Walk(M->Extra.get(), Tag + ".extra");
			Walk(M->Stone.get(), Tag + ".stone");
			Walk(M->Masonry.get(), Tag + ".masonry");
			Walk(M->Render.get(), Tag + ".render");
			Walk(M->Roofing.get(), Tag + ".roof");
			Walk(M->Brickwork.get(), Tag + ".brick");
		};
		for (double Tz = std::floor((Start.Z - Reach) / 256.0) * 256.0; Tz < Start.Z + Reach; Tz += 256.0)
			for (double Tx = std::floor((Start.X - Reach) / 256.0) * 256.0; Tx < Start.X + Reach; Tx += 256.0)
			{
				RideMesh LandHere;
				Plan->LandTile(Tx, Tz, 256.0, 64, LandHere);
				Walk(&LandHere, "land");
			}
		for (double Tz = std::floor((Start.Z - Reach) / 64.0) * 64.0; Tz < Start.Z + Reach; Tz += 64.0)
			for (double Tx = std::floor((Start.X - Reach) / 64.0) * 64.0; Tx < Start.X + Reach; Tx += 64.0)
			{
				RideMesh Stands;
				Plan->SceneryTile(Tx, Tz, 64.0, 2.0, Stands);
				Walk(&Stands, "scenery");
			}
		for (const RidePlan::TallThing& T : Plan->Talls)
			if (T.At.DistanceTo(Start) < Reach) std::printf("  tall thing kind %d at %.0f, %.0f: %.1f m high, radius %.1f\n", T.Kind, T.At.X - Start.X, T.At.Z - Start.Z, T.Height, T.Radius);
		for (const auto& [Tag, Squares] : Seen)
			for (const auto& [Key, A] : Squares)
				std::printf("  tall %s at %d, %d: %.1f m up, colour %.2f %.2f %.2f, %d triangles\n", Tag.c_str(), Key.first * 8, Key.second * 8, A[0], A[1], A[2], A[3], int(A[4]));
	}
	if (std::getenv("WORLD_RIDE_DRAW") != nullptr)
	{
		// (what the game draws standing at the ride's start, as ATorqueRideWorld::Wanted and UpdateRoad
		// choose it: every square of ground at its level and every piece of road within reach, its
		// triangles and sections by layer, and how long each level's squares take to make)
		const P2 Start = Plan->Road[0].At;
		const int Levels = 4;
		const double Finest = 256.0, Reach = 16000.0, RoadReach = 2500.0;
		const int CellsOf[Levels] = {64, 128, 64, 64};
		const double SplitWithin[Levels] = {0.0, 400.0, 1500.0, 6000.0};
		const auto SizeOf = [&](int Lv) { double Sz = Finest; for (int Q = 0; Q < Lv; ++Q) Sz *= 4.0; return Sz; };
		const auto Away = [&](int Lv, long long Kx, long long Kz)
		{
			const double Sz = SizeOf(Lv), Ax = double(Kx) * Sz, Az = double(Kz) * Sz;
			const double Dx = std::max({Ax - Start.X, 0.0, Start.X - (Ax + Sz)}), Dz = std::max({Az - Start.Z, 0.0, Start.Z - (Az + Sz)});
			return std::hypot(Dx, Dz);
		};
		std::vector<std::array<long long, 3>> Keys, Open;
		const double TopSize = SizeOf(Levels - 1);
		for (long long Kz = (long long)std::floor((Start.Z - Reach) / TopSize); Kz <= (long long)std::floor((Start.Z + Reach) / TopSize); ++Kz)
			for (long long Kx = (long long)std::floor((Start.X - Reach) / TopSize); Kx <= (long long)std::floor((Start.X + Reach) / TopSize); ++Kx)
				if (Away(Levels - 1, Kx, Kz) <= Reach) Open.push_back({Levels - 1, Kx, Kz});
		while (!Open.empty())
		{
			const std::array<long long, 3> Key = Open.back();
			Open.pop_back();
			if (Key[0] > 0 && Away(int(Key[0]), Key[1], Key[2]) < SplitWithin[Key[0]])
			{
				for (int Dz = 0; Dz < 4; ++Dz)
					for (int Dx = 0; Dx < 4; ++Dx) Open.push_back({Key[0] - 1, Key[1] * 4 + Dx, Key[2] * 4 + Dz});
			}
			else Keys.push_back(Key);
		}
		Rect Round;
		Round.X0 = Start.X - RoadReach - 600.0; Round.Z0 = Start.Z - RoadReach - 600.0; Round.X1 = Start.X + RoadReach + 600.0; Round.Z1 = Start.Z + RoadReach + 600.0;
		Plan->LayBlocks(Round);
		struct Tally { double Tris = 0.0, Verts = 0.0, Sections = 0.0; };
		std::map<std::string, Tally> ByLayer[Levels + 1];
		double Plants[Levels] = {0, 0, 0, 0}, Seconds[Levels] = {0, 0, 0, 0};
		int Squares[Levels] = {0, 0, 0, 0};
		std::map<int, int> PlantKinds;
		double LightsAt = 0.0, Animals = 0.0, PropsAt = 0.0;
		const std::function<void(const RideMesh*, const std::string&, int)> Count = [&](const RideMesh* M, const std::string& Tag, int Lv)
		{
			if (M == nullptr) return;
			if (!M->Idx.empty())
			{
				Tally& Tl = ByLayer[Lv][Tag];
				Tl.Tris += double(M->Idx.size() / 3);
				Tl.Verts += double(M->Vertices());
				Tl.Sections += 1.0;
			}
			Count(M->Extra.get(), Tag == "ground" ? "scenery" : Tag + ".extra", Lv);
			Count(M->Stone.get(), "walls (stone)", Lv);
			Count(M->Masonry.get(), "stone houses", Lv);
			Count(M->Render.get(), "rendered houses", Lv);
			Count(M->Roofing.get(), "roofs", Lv);
			Count(M->Brickwork.get(), "brick", Lv);
			Count(M->Water.get(), "water", Lv);
			Count(M->Night.get(), "night", Lv);
			Count(M->Signals.get(), "signals", Lv);
			Count(M->Signs.get(), "signs", Lv);
			Count(M->Glow.get(), "glow", Lv);
		};
		for (const std::array<long long, 3>& Key : Keys)
		{
			const int Lv = int(Key[0]);
			const double Sz = SizeOf(Lv);
			RideMesh Mesh;
			const auto Made = std::chrono::steady_clock::now();
			Plan->LandTile(double(Key[1]) * Sz, double(Key[2]) * Sz, Sz, CellsOf[Lv], Mesh);
			Seconds[Lv] += std::chrono::duration<double>(std::chrono::steady_clock::now() - Made).count();
			++Squares[Lv];
			Plants[Lv] += double(Mesh.Plants.size());
			for (const RidePlant& Pl : Mesh.Plants) ++PlantKinds[Pl.Kind];
			LightsAt += double(Mesh.Lights.size() / 3) + (Mesh.Extra ? double(Mesh.Extra->Lights.size() / 3) : 0.0);
			Animals += double(Mesh.Animals.size());
			PropsAt += double(Mesh.Props.size());
			Count(&Mesh, "ground", Lv);
		}
		// (WORLD_RIDE_DRAW_PARTS=1: the levels 0 and 1 squares' standing things by what draws them, and
		// how long each takes)
		if (std::getenv("WORLD_RIDE_DRAW_PARTS") != nullptr)
			for (int Lv = 0; Lv <= 1; ++Lv)
			{
				std::map<std::string, std::array<double, 2>> Parts;
				const auto Tris = [](const RideMesh& M)
				{
					double T = 0.0;
					const std::function<void(const RideMesh*)> Add = [&](const RideMesh* Mm)
					{
						if (!Mm) return;
						T += double(Mm->Idx.size() / 3);
						for (const RideMesh* Sub : {Mm->Extra.get(), Mm->Stone.get(), Mm->Masonry.get(), Mm->Render.get(), Mm->Roofing.get(), Mm->Brickwork.get(), Mm->Night.get(), Mm->Signals.get(), Mm->Signs.get()}) Add(Sub);
					};
					Add(&M);
					return T;
				};
				for (const std::array<long long, 3>& Key : Keys)
				{
					if (Key[0] != Lv) continue;
					const double Sz = SizeOf(Lv), Kx = double(Key[1]) * Sz, Kz = double(Key[2]) * Sz;
					const double StepHere = Sz / CellsOf[Lv];
					const int Detail = StepHere <= 4.5 ? 2 : 1;
					const auto Time = [&](const char* Name, const std::function<void(RideMesh&)>& Make)
					{
						RideMesh M;
						M.OriginX = Kx;
						M.OriginZ = Kz;
						const auto Began = std::chrono::steady_clock::now();
						Make(M);
						Parts[Name][0] += Tris(M);
						Parts[Name][1] += std::chrono::duration<double>(std::chrono::steady_clock::now() - Began).count();
					};
					Time("scenery (all)", [&](RideMesh& M) { Plan->SceneryTile(Kx, Kz, Sz, StepHere, M); });
					Time("buildings", [&](RideMesh& M)
					{
						RideMesh Washed, Houses, Roofs, Bricks;
						Plan->BuildingsTile(Kx, Kz, Sz, StepHere <= 4.5, Plan->LookHere(Kx + Sz * 0.5, Kz + Sz * 0.5), M, Washed, Houses, Roofs, Bricks);
						for (RideMesh* Sub : {&Washed, &Houses, &Roofs, &Bricks}) { M.Idx.insert(M.Idx.end(), Sub->Idx.begin(), Sub->Idx.end()); }
					});
					Time("skyline", [&](RideMesh& M) { Plan->SkylineTile(Kx, Kz, Sz, Detail, M); });
					Time("fields", [&](RideMesh& M) { Plan->FieldsTile(Kx, Kz, Sz, Detail, M); });
					Time("wild", [&](RideMesh& M) { Plan->WildTile(Kx, Kz, Sz, Detail, M); });
					Time("towers", [&](RideMesh& M) { Plan->TowersTile(Kx, Kz, Sz, Detail, M); });
					Time("places", [&](RideMesh& M) { Plan->PlacesTile(Kx, Kz, Sz, Detail, M); });
					Time("town life", [&](RideMesh& M) { Plan->TownLifeTile(Kx, Kz, Sz, Detail, M); });
					Time("rings", [&](RideMesh& M) { Plan->RingsTile(Kx, Kz, Sz, Detail, M); });
				}
				for (const auto& [Name, A] : Parts) std::printf("Draw parts level %d: %-14s %9.0f triangles, %.2f s\n", Lv, Name.c_str(), A[0], A[1]);
			}
		int Pieces = 0;
		for (const int Which : Plan->RoadsNear(Round, false))
		{
			const std::vector<RoadPoint>& Pts = Plan->RoadOf(Which);
			const int Points = int(Pts.size());
			if (Points < 2) continue;
			for (int First = 0; First < Points - 1; First += 64)
			{
				const int Last = std::min(First + 64, Points - 1);
				const RoadPoint& Mid = Pts[size_t((First + Last) / 2)];
				if (Mid.At.DistanceTo(Start) >= RoadReach) continue;
				RideMesh Mesh;
				Plan->RoadPiece(Which, First, Last, Mesh);
				++Pieces;
				Count(&Mesh, "road", Levels);
			}
		}
		double AllTris = 0.0, AllSections = 0.0;
		for (int Lv = 0; Lv <= Levels; ++Lv)
		{
			if (Lv < Levels) std::printf("Draw level %d: %d squares of %.0f m, %.0f plants, made in %.2f s\n", Lv, Squares[Lv], SizeOf(Lv), Plants[Lv], Seconds[Lv]);
			else std::printf("Draw roads: %d pieces within %.0f m\n", Pieces, RoadReach);
			for (const auto& [Tag, Tl] : ByLayer[Lv])
			{
				std::printf("  %-18s %9.0f triangles %9.0f vertices %5.0f sections\n", Tag.c_str(), Tl.Tris, Tl.Verts, Tl.Sections);
				AllTris += Tl.Tris;
				AllSections += Tl.Sections;
			}
		}
		std::printf("Draw total: %.0f triangles in %.0f sections; %.0f real lights, %.0f animals, %.0f props\n", AllTris, AllSections, LightsAt, Animals, PropsAt);
		for (const auto& [Kind, Many] : PlantKinds) std::printf("  plants of kind %d: %d\n", Kind, Many);
	}
	if (const char* WaterAt = std::getenv("WORLD_RIDE_WATER"))
	{
		// (the water runs and lakes within r m of the ride's start: each run's points there with its level,
		// half width and the land's own height; each lake's level)
		const double Reach = std::atof(WaterAt);
		const P2 Start = Plan->Road[0].At;
		std::printf("  water near the start, %.1f, %.1f in the frame\n", Start.X, Start.Z);
		for (size_t Wr = 0; Wr < Plan->WaterRuns.size(); ++Wr)
		{
			const RidePlan::WaterRun& Run = Plan->WaterRuns[Wr];
			for (size_t I = 0; I < Run.At.size(); I += 3)
				if (Run.At[I].DistanceTo(Start) < Reach)
					std::printf("  water run %zu (kind %d) at %.0f, %.0f: level %.2f half %.1f depth %.1f ground %.2f land %.2f\n", Wr, Run.Kind, Run.At[I].X - Start.X, Run.At[I].Z - Start.Z, double(Run.Surface[I]), double(Run.Half[I]), double(Run.Depth[I]), Plan->Ground(Run.At[I].X, Run.At[I].Z),
						Plan->Land->Height(Run.At[I].X, Run.At[I].Z));
		}
		for (const RidePlan::FieldArea& F : Plan->FieldAreas)
			if (F.Kind == RidePlan::FieldReservoir && std::hypot((F.MinX + F.MaxX) * 0.5 - Start.X, (F.MinZ + F.MaxZ) * 0.5 - Start.Z) < Reach + 200.0)
				std::printf("  water area %s at %.0f, %.0f (%.0f x %.0f m): level %.2f\n", F.Flowing ? "flowing" : "still", (F.MinX + F.MaxX) * 0.5 - Start.X, (F.MinZ + F.MaxZ) * 0.5 - Start.Z, F.MaxX - F.MinX, F.MaxZ - F.MinZ, F.Level);
	}
	if (std::getenv("WORLD_RIDE_DUALS") != nullptr)
	{
		// [OSM stage 5C] The dual carriageways: the region's edges the map pairs, and how much of the
		// ride's road is one half of one, with its other half found across from it.
		int Edges = 0, Paired = 0;
		std::map<std::string, int> ByClass;
		for (size_t E = 0; E < Plan->Area.Roads.Edges.size(); ++E)
		{
			const RoadExtra* X = Plan->Area.Roads.ExtraOf(int(E));
			if (X == nullptr || X->Half.empty()) continue;
			++Edges;
			Paired += X->Has(RoadExtra::Roundabout) ? 0 : 1;
			char Key[96];
			std::snprintf(Key, sizeof(Key), "%s lanes %d width %.0f", Plan->Area.Roads.ClassOf(int(E)).c_str(), X->Lanes, X->Width);
			++ByClass[Key];
		}
		for (const auto& Kv : ByClass)
			if (Kv.second >= 5) std::printf("  %d halves: %s\n", Kv.second, Kv.first.c_str());
		// (where slip roads meet a dual carriageway's half: the first few)
		int Slips = 0;
		const Region& G = Plan->Area.Roads;
		for (size_t E = 0; E < G.Edges.size() && Slips < 6; ++E)
		{
			const std::string& Class = G.ClassOf(int(E));
			const RoadExtra* Xe = G.ExtraOf(int(E));
			if (G.Edges[E].Oneway == 0 || (Xe != nullptr && (!Xe->Half.empty() || Xe->Has(RoadExtra::Roundabout))) || (Class != "motorway" && Class != "trunk")) continue;
			for (int Nd : {G.Edges[E].A, G.Edges[E].B})
				for (size_t F = 0; F < G.Edges.size(); ++F)
				{
					const RoadExtra* X = G.ExtraOf(int(F));
					if (F == E || X == nullptr || X->Half.empty() || (G.Edges[F].A != Nd && G.Edges[F].B != Nd)) continue;
					if (Slips++ < 6) std::printf("  %s meets %s at %.0f, %.0f\n", Class.c_str(), G.ClassOf(int(F)).c_str(), G.Nodes[size_t(Nd)].X, G.Nodes[size_t(Nd)].Z);
					break;
				}
		}
		// (the ride's road on a high embankment: a barrier along its nearside)
		double Banked = 0.0, Highest = -1e9;
		P2 BankAt;
		for (size_t I = 1; I < Plan->Road.size(); ++I)
		{
			const RoadPoint& P = Plan->Road[I];
			if (!P.Dual || P.Near == 0 || P.Bridge || P.Tunnel) continue;
			const P2 Dir = P.At - Plan->Road[I - 1].At;
			const double Len = Dir.Length();
			if (Len < 1e-9) continue;
			const P2 Out6 = P.At + P2(Dir.Z / Len, -Dir.X / Len) * (double(P.Near) * (P.Half + 6.0));
			const double Lie = Plan->Land->Height(Out6.X, Out6.Z);
			if (!std::isnan(Lie)) Highest = std::fmax(Highest, P.Height - Lie);
			if (!std::isnan(Lie) && P.Height - Lie > RidePlan::EmbankBarrier) { if (Banked == 0.0) BankAt = P.At; Banked += Len; }
		}
		std::printf("  the ride's road on an embankment over %.0f m high for %.0f m (first at %.0f, %.0f; at most %.1f m over the land)\n", RidePlan::EmbankBarrier, Banked, BankAt.X, BankAt.Z, Highest);
		// (the map's traffic lights and zebra crossings: how many say which way they face)
		{
			int Lights = 0, LightsFacing = 0, Zebras = 0, OnEdge = 0;
			for (const MappedPoint& Mp : G.RoadPoints)
			{
				if (Mp.Kind == "traffic_signals") { if (Lights < 3) std::printf("  a traffic light at %.1f, %.1f heading %.0f\n", Mp.At.X, Mp.At.Z, Mp.Heading); ++Lights; LightsFacing += Mp.Heading >= 0.0 ? 1 : 0; OnEdge += Mp.Edge >= 0 ? 1 : 0; }
				if (Mp.Kind == "crossing_zebra") { if (Zebras < 3) std::printf("  a zebra crossing at %.0f, %.0f\n", Mp.At.X, Mp.At.Z); ++Zebras; }
			}
			std::printf("  %d traffic lights (%d facing a way, %d on a road), %d zebra crossings\n", Lights, LightsFacing, OnEdge, Zebras);
			int Embanked = 0, Cut = 0, NoPark = 0, Bays = 0;
			double EmbankedM = 0.0, CutM = 0.0;
			for (size_t E = 0; E < G.Edges.size(); ++E)
				if (const RoadExtra* X = G.ExtraOf(int(E)))
				{
					for (int Kd = 0; Kd < 2; ++Kd)
						if (X->Has(Kd == 0 ? RoadExtra::Embankment : RoadExtra::Cutting) && G.Edges[E].Length > 60.0 && (Kd == 0 ? Embanked : Cut) < 3)
						{
							const P2& Mid = G.Edges[E].Line[G.Edges[E].Line.size() / 2];
							std::printf("  a mapped %s (%s, %.0f m) at %.0f, %.0f\n", Kd == 0 ? "embankment" : "cutting", G.ClassOf(int(E)).c_str(), G.Edges[E].Length, Mid.X, Mid.Z);
						}
					if (X->Has(RoadExtra::Embankment)) { ++Embanked; EmbankedM += G.Edges[E].Length; }
					if (X->Has(RoadExtra::Cutting)) { ++Cut; CutM += G.Edges[E].Length; }
					if (Bays == 0 && (X->ParkLeft == RoadExtra::ParkBays || X->ParkRight == RoadExtra::ParkBays))
					{
						const P2& Mid = G.Edges[E].Line[G.Edges[E].Line.size() / 2];
						std::printf("  mapped parking bays (%s) at %.0f, %.0f\n", G.ClassOf(int(E)).c_str(), Mid.X, Mid.Z);
					}
					for (int Pk : {X->ParkLeft, X->ParkRight}) { NoPark += Pk == RoadExtra::NoParking || Pk == RoadExtra::NoStopping ? 1 : 0; Bays += Pk == RoadExtra::ParkBays ? 1 : 0; }
				}
			std::printf("  mapped embankments %d (%.0f m), cuttings %d (%.0f m); kerbs mapped no parking %d, parking bays %d\n", Embanked, EmbankedM, Cut, CutM, NoPark, Bays);
			double BankedOnRide[3] = {0.0, 0.0, 0.0}, FirstAt[3] = {-1.0, -1.0, -1.0};
			for (size_t I = 1; I < Plan->Road.size(); ++I)
			{
				const int B = Plan->Road[I].Banked;
				BankedOnRide[B] += Plan->Road[I].Along - Plan->Road[I - 1].Along;
				if (FirstAt[B] < 0.0) FirstAt[B] = Plan->Road[I].Along;
			}
			std::printf("  the ride on a mapped embankment for %.0f m (first %.0f m along), in a cutting for %.0f m (first %.0f m along)\n", BankedOnRide[1], FirstAt[1], BankedOnRide[2], FirstAt[2]);
		}
		// (the map's crash barriers: where the first few are)
		for (size_t B = 0; B < G.Barriers.size() && B < 4; ++B)
			std::printf("  %s, %zu points, from %.0f, %.0f\n", G.Barriers[B].Kind.c_str(), G.Barriers[B].Pts.size(), G.Barriers[B].Pts[0].X, G.Barriers[B].Pts[0].Z);
		// (the ride's way by class, where the class changes: onto and off the fast roads)
		std::string Was;
		double Run = 0.0;
		for (const auto& St : Plan->MadeSteps)
		{
			const std::string& Class = Plan->Area.Roads.ClassOf(St.Edge);
			if (Class != Was) std::printf("  at %.0f m along the way: %s\n", Run, Class.c_str());
			Was = Class;
			Run += Plan->Area.Roads.Edges[size_t(St.Edge)].Length;
		}
		double DualM = 0.0, FoundM = 0.0, GapSum = 0.0, Proud = -1e9;
		P2 ProudAt;
		for (size_t I = 1; I < Plan->Road.size(); ++I)
		{
			if (!Plan->Road[I].Dual) continue;
			const double Step = Plan->Road[I].Along - Plan->Road[I - 1].Along;
			DualM += Step;
			RidePlan::DualHit D;
			if (Plan->DualAcross(0, int(I), 0, D))
			{
				FoundM += Step;
				GapSum += D.Gap * Step;
				if (std::getenv("WORLD_RIDE_DUAL_GAPS")) std::printf("    gap %.1f half %.2f\n", D.Gap, Plan->Road[I].Half);
				// (the land across the reservation against the line from one edge to the other: never over it)
				const P2 Dir = Plan->Road[I].At - Plan->Road[I - 1].At;
				const double Len = Dir.Length();
				if (Len < 1e-9) continue;
				const P2 Left(Dir.Z / Len, -Dir.X / Len);
				for (double T = 0.1; T < 0.95 && D.Gap <= RidePlan::MedianMost; T += 0.2)
				{
					const P2 Q = Plan->Road[I].At + Left * (double(D.Side) * (Plan->Road[I].Half + D.Gap * T));
					RidePlan::NearOpts Any;
					RidePlan::NearHit On;
					if (Plan->NearestOf(Q.X, Q.Z, Any, On) && On.Dist <= On.Half + 0.5) continue;   // (on tarmac: the road edge checks' business)
					const double Over = Plan->Ground(Q.X, Q.Z) - std::fmax(D.Near + (D.Far - D.Near) * T, T < 0.5 ? D.Near : D.Far);
					if (Over > Proud) { Proud = Over; ProudAt = Q; }
				}
			}
		}
		std::printf("Duals: %d edges name another half (%d not on a ring); the ride's road %.0f m on a dual carriageway, its other half found across for %.0f m (reservation %.1f m on average)\n",
			Edges, Paired, DualM, FoundM, FoundM > 0.0 ? GapSum / FoundM : 0.0);
		std::printf("  the reservation's ground (up to MedianMost wide) at most %.2f m over the line between its edges (at %.0f, %.0f)\n", Proud, ProudAt.X, ProudAt.Z);
	}
	if (std::getenv("WORLD_RIDE_RINGS") != nullptr)
	{
		// [OSM stage 5B] The roundabouts the map marks, and how round each is.
		Plan->IndexRings();
		int Round = 0, Mini = 0;
		for (const RidePlan::RoadRing& Rg : Plan->RoadRings) { Round += Rg.Circle ? 1 : 0; Mini += Rg.Mini ? 1 : 0; }
		std::printf("Rings: %d (%d near a circle, %d mini)\n", int(Plan->RoadRings.size()), Round, Mini);
		// (the rings the ride goes round: how well its smoothed road keeps to each)
		for (size_t I = 0; I < Plan->RoadRings.size(); ++I)
		{
			const RidePlan::RoadRing& Rg = Plan->RoadRings[I];
			bool Ridden = false;
			for (const auto& St : Plan->MadeSteps)
				for (int E : Rg.Edges) Ridden = Ridden || St.Edge == E;
			if (!Ridden) continue;
			double Least = 1e9, Most = 0.0, Tightest = 1e9;
			int On = 0;
			for (size_t K = 2; K + 2 < Plan->Road.size(); ++K)
			{
				const double D = Plan->Road[K].At.DistanceTo(Rg.Mid);
				if (D > Rg.Radius + 12.0) continue;
				++On;
				Least = std::fmin(Least, D);
				Most = std::fmax(Most, D);
				// (the bend: the circle through this point and those two either side)
				const P2 A = Plan->Road[K - 2].At, B = Plan->Road[K].At, C = Plan->Road[K + 2].At;
				const double Ab = A.DistanceTo(B), Bc = B.DistanceTo(C), Ac = A.DistanceTo(C);
				const double Cross = std::fabs((B.X - A.X) * (C.Z - A.Z) - (B.Z - A.Z) * (C.X - A.X));
				if (Cross > 1e-9) Tightest = std::fmin(Tightest, Ab * Bc * Ac / (2.0 * Cross));
			}
			// [roundabouts] (which way round the ride goes: clockwise seen from above is Britain's way)
			double Turn = 0.0;
			for (size_t K = 1; K < Plan->Road.size(); ++K)
			{
				const P2 A = Plan->Road[K - 1].At - Rg.Mid, B = Plan->Road[K].At - Rg.Mid;
				if (A.Length() > Rg.Radius + 8.0 || B.Length() > Rg.Radius + 8.0) continue;
				Turn += A.X * B.Z - A.Z * B.X;
			}
			std::printf("  ridden ring %zu goes round %s\n", I, Turn > 0.0 ? "clockwise" : "ANTICLOCKWISE");
			std::printf("  ridden ring %zu (radius %.1f%s): %d road knots within 12 m, %.1f to %.1f m from its middle, tightest bend %.1f m\n", I, Rg.Radius,
				Rg.Circle ? ", a circle" : "", On, Least, Most, Tightest);
		}
		for (const RidePlan::RideTurn& T : Plan->Turns)
			if (T.Exit > 0) std::printf("  sat nav: at %.0f m, roundabout, exit %d (turn %d) onto '%s'\n", T.Along, T.Exit, T.Turn, T.Onto.c_str());
		const bool AllRings = std::getenv("WORLD_RIDE_RINGS_ALL") != nullptr;
		for (size_t I = 0; I < Plan->RoadRings.size() && (I < 20 || AllRings); ++I)
		{
			const RidePlan::RoadRing& Rg = Plan->RoadRings[I];
			double Near = 1e18;
			for (const RoadPoint& P : Plan->Road) Near = std::fmin(Near, P.At.DistanceTo(Rg.Mid));
			if (AllRings) std::printf("  ring %zu is %.0f m from the ride's road\n", I, Near);
			std::printf("  ring %zu at %.0f, %.0f: radius %.1f m, strays %.1f m, %zu edges, %zu points%s%s\n", I, Rg.Mid.X, Rg.Mid.Z, Rg.Radius, Rg.Stray, Rg.Edges.size(), Rg.Line.size(),
				Rg.Circle ? ", a circle" : "", Rg.Clockwise ? ", clockwise" : ", anticlockwise");
		}
	}
	if (const char* LinesAt = std::getenv("WORLD_RIDE_LINES_AT"))
	{
		// The walls, hedges and fences mapped within 80 m of lat,lon, and the roads' points there.
		double La = 0.0, Lo = 0.0;
		std::sscanf(LinesAt, "%lf,%lf", &La, &Lo);
		const Region& G = Plan->Area.Roads;
		const P2 C = Frame(G.FrameLat, G.FrameLon).FromGeo(La, Lo);
		for (const FeatureLine& F : G.Scenery.Lines)
		{
			bool Near = false;
			for (const P2& Q : F.Line) Near = Near || Q.DistanceTo(C) < 80.0;
			if (!Near) continue;
			std::printf("  line %s:", F.Kind.c_str());
			for (const P2& Q : F.Line) std::printf(" (%.1f %.1f)", Q.X - C.X, Q.Z - C.Z);
			std::printf("\n");
		}
		int Shown = 0;
		for (const FeatureLine& F : G.Scenery.Lines)
		{
			if (Shown >= 12 || (F.Kind != "hedge" && F.Kind != "wall")) continue;
			for (const RoadPoint& P : Plan->Road)
				if (P.At.DistanceTo(F.Line[0]) < 15.0) { std::printf("  %s near the ride at %.0f m\n", F.Kind.c_str(), P.Along); ++Shown; break; }
		}
		for (const RoadPoint& P : Plan->Road)
			if (P.At.DistanceTo(C) < 80.0) std::printf("  ride road %.1f %.1f at %.0f h %.1f half %.1f%s%s\n", P.At.X - C.X, P.At.Z - C.Z, P.Along, P.Height, P.Half, P.Bridge ? " bridge" : "", P.Tunnel ? " tunnel" : "");
	}
	if (const char* WorshipNear = std::getenv("WORLD_RIDE_WORSHIP"))
	{
		// [churches stage 3] (debug: the map's places of worship within WORLD_RIDE_WORSHIP m of the ride's start, as lat, lon)
		const double Wr = std::atof(WorshipNear);
		const P2 S0 = Plan->Road.empty() ? P2(0.0, 0.0) : Plan->Road[0].At;
		for (const TorqueFit::Json& Mark : Plan->Area.Roads.Landmarks)
		{
			if (Mark.Str("kind") != "worship" || std::hypot(Mark.Num("x") - S0.X, Mark.Num("z") - S0.Z) > Wr) continue;
			const Geo WAt = Plan->Area.Roads.FrameOf().ToGeo(Mark.Num("x"), Mark.Num("z"));
			std::printf("worship %.5f,%.5f %s\n", WAt.Lat, WAt.Lon, Mark.Str("name").c_str());
		}
		// [churches stage 5] (and their churchyards: mapped or made, walls, yews, lychgate)
		size_t Made = 0, Lych = 0, Yews = 0, Runs = 0;
		for (const RidePlan::Churchyard& Yd : Plan->Churchyards)
		{
			Made += Yd.Made ? 1 : 0; Lych += Yd.Lych ? 1 : 0; Yews += Yd.Yews.size(); Runs += Yd.Walls.size();
			if (std::hypot(Yd.Church.X - S0.X, Yd.Church.Z - S0.Z) > Wr && !(Yd.Made && std::getenv("WORLD_RIDE_MADE"))) continue;
			const Geo YAt = Plan->Area.Roads.FrameOf().ToGeo(Yd.Church.X, Yd.Church.Z);
			const Geo GAt = Plan->Area.Roads.FrameOf().ToGeo(Yd.Gate.X, Yd.Gate.Z);
			std::printf("churchyard %.5f,%.5f %s%s, %zu wall runs, %zu yews, path %.0f m, gate %.5f,%.5f\n", YAt.Lat, YAt.Lon, Yd.Made ? "made" : "mapped", Yd.Lych ? ", lychgate" : "",
				Yd.Walls.size(), Yd.Yews.size(), Yd.Gate.DistanceTo(Yd.PathEnd), GAt.Lat, GAt.Lon);
		}
		std::printf("churchyards: %zu (%zu made, %zu lychgates, %zu yews, %zu wall runs)\n", Plan->Churchyards.size(), Made, Lych, Yews, Runs);
	}
	if (const char* EdgeAt = std::getenv("WORLD_RIDE_EDGE_AT"))
	{
		// (debug: the roads nearest a place on the map, lat,lon: their class, name, width and distance)
		double La = 0.0, Lo = 0.0;
		std::sscanf(EdgeAt, "%lf,%lf", &La, &Lo);
		const Region& Gr = Plan->Area.Roads;
		const P2 Q = Gr.FrameOf().FromGeo(La, Lo);
		std::vector<std::pair<double, int>> Near;
		for (size_t E = 0; E < Gr.Edges.size(); ++E)
		{
			double Best = 1e18;
			const std::vector<P2>& L = Gr.Edges[E].Line;
			for (size_t K = 0; K + 1 < L.size(); ++K) { const P2 D = L[K + 1] - L[K]; const double L2 = D.X * D.X + D.Z * D.Z; const double T = L2 > 1e-12 ? std::clamp(((Q.X - L[K].X) * D.X + (Q.Z - L[K].Z) * D.Z) / L2, 0.0, 1.0) : 0.0; Best = std::fmin(Best, (L[K] + D * T).DistanceTo(Q)); }
			if (Best < 60.0) Near.push_back({Best, int(E)});
		}
		std::sort(Near.begin(), Near.end());
		for (const auto& Nr : Near)
			std::printf("edge %d %.1f m: %s '%s' surface %s%s\n", Nr.second, Nr.first, Gr.ClassOf(Nr.second).c_str(), Gr.NameOf(Nr.second).c_str(), Gr.SurfaceOf(Nr.second).c_str(),
				Gr.CircuitFirst >= 0 && Nr.second >= Gr.CircuitFirst ? " (circuit)" : "");
	}
	if (const char* FerryOut = std::getenv("WORLD_RIDE_FERRY"))
	{
		// [ferries] (the listed crossings in the ride's area, each laid on the real shore: its water, both slipways,
		// the approaches, the berths and a sailing; with WORLD_RIDE_FERRY=<file> each end's ground along its slipway's
		// axis and the approach, for a picture)
		std::string ListText;
		std::vector<Ferries::Listed> List;
		if (!Files::Read(Files::Join(Files::Join(TORQUE_SIMTEST, ".."), "Data/RideUK/ferries.json"), ListText) || !Ferries::ReadList(ListText, List))
			std::printf("ferries: no list\n");
		const std::vector<Ferries::Crossing> Here = Ferries::InPlan(*Plan, List);
		const Ferries::WorldAsk Ask = Ferries::AskOf(*Plan);
		std::printf("ferries: %zu listed, %zu in the area\n", List.size(), Here.size());
		FILE* Dump = std::string(FerryOut).size() > 1 ? std::fopen(FerryOut, "w") : nullptr;
		for (const Ferries::Crossing& C : Here)
		{
			Ferries::Layout L;
			const std::shared_ptr<const Ferries::Layout> Laid = Plan->FerryLayOf(C.Listed);
			if (Laid) L = *Laid;
			const bool Ok = Laid ? true : Ferries::Lay(C, Ask, L);
			if (Laid) std::printf("  (laid with the plan: the land cut down along its approaches)\n");
			if (Laid && std::getenv("WORLD_RIDE_FERRY_DEBUG"))
				for (const RidePlan::FerryLaid& F : Plan->FerryLays)
					for (const Ferries::End& N : F.Lay->Ends)
						if (!N.Approach.empty())
						{
							const auto& A = N.Approach.front();
							std::printf("    debug row %d approach0 %.2f %.3f %.2f uncut %.3f fine %.3f ground %.3f\n", F.Listed, A[0], A[1], A[2], Plan->GroundUncut(A[0], A[2], 0.0, false, false), Plan->GroundOf(A[0], A[2], 0.0, false), Plan->Ground(A[0], A[2]));
							// (across the approach's middle and the slipway's head: the land laid either side)
							const auto& M = N.Approach[N.Approach.size() / 2];
							const auto& M1 = N.Approach[std::min(N.Approach.size() - 1, N.Approach.size() / 2 + 1)];
							const P2 Dir = (P2(M1[0], M1[2]) - P2(M[0], M[2])) * (1.0 / std::max(1e-6, P2(M1[0], M1[2]).DistanceTo(P2(M[0], M[2]))));
							std::printf("    debug across the approach (y %.2f):", M[1]);
							for (double O = -14.0; O <= 14.0; O += 2.0)
								std::printf(" %+.0f:%.2f/%.2f%s", O, Plan->GroundUncut(M[0] - Dir.Z * O, M[2] + Dir.X * O, 0.0, false, false), Plan->Ground(M[0] - Dir.Z * O, M[2] + Dir.X * O), Plan->OnFerryWay(M[0] - Dir.Z * O, M[2] + Dir.X * O, 0.8) ? "*" : "");
							std::printf("\n    debug across the head (y %.2f):", N.HeadY);
							for (double O = -14.0; O <= 14.0; O += 2.0)
								std::printf(" %+.0f:%.2f/%.2f", O, Plan->GroundUncut(N.Head.X - N.Axis.Z * O, N.Head.Z + N.Axis.X * O, 0.0, false, false), Plan->Ground(N.Head.X - N.Axis.Z * O, N.Head.Z + N.Axis.X * O));
							std::printf("\n");
						}
			std::printf("  %s (%s, %s): %.0f m%s, %zu points, from the map %d\n", C.Name.c_str(), C.Id.c_str(), Ferries::KindName(C.Kind), C.Length, C.Long ? " long" : "", C.Line.size(), int(C.FromMap));
			if (!Ok)
			{
				std::printf("    not laid: %s (water %.2f%s)\n", L.Why.c_str(), L.Water, L.Sea ? " sea" : "");
				for (int E = 0; E < 2 && C.Line.size() >= 2; ++E)
				{
					const P2 A0 = E == 0 ? C.Line.front() : C.Line.back();
					const P2 A1 = E == 0 ? C.Line[1] : C.Line[C.Line.size() - 2];
					const P2 Ax = (A1 - A0) * (1.0 / std::max(1e-6, A1.DistanceTo(A0)));
					std::printf("    end %d ground along the route:", E);
					for (double D = -160.0; D <= 90.0; D += 10.0)
					{
						const P2 Q = A0 + Ax * D;
						std::printf(" %.0f:%.1f%s", D, Ask.Height(Q.X, Q.Z), Ask.Sea(Q.X, Q.Z) ? "s" : "");
					}
					std::printf("\n");
					// (the nearest open water and dry land round the end)
					double WetR = -1.0, DryR = -1.0, SeaR = -1.0, LowR = -1.0;
					for (double Rr = 10.0; Rr <= 1500.0 && (WetR < 0.0 || DryR < 0.0 || SeaR < 0.0 || LowR < 0.0); Rr += 10.0)
						for (int K = 0; K < 72; ++K)
						{
							const P2 Q = A0 + P2(std::cos(K * 0.0872665), std::sin(K * 0.0872665)) * Rr;
							const double H = Ask.Height(Q.X, Q.Z);
							if (std::isnan(H)) continue;
							if (WetR < 0.0 && H <= -0.5 && Ask.Sea(Q.X, Q.Z)) WetR = Rr;
							if (DryR < 0.0 && H > 1.0) DryR = Rr;
							if (SeaR < 0.0 && Ask.Sea(Q.X, Q.Z)) SeaR = Rr;
							if (LowR < 0.0 && H <= 0.2) LowR = Rr;
						}
					std::printf("    end %d: open sea (under -0.5) %.0f m off, any sea %.0f, ground under 0.2 %.0f, land (over 1) %.0f m off; the end's own ground %.1f%s\n", E, WetR, SeaR, LowR, DryR, Ask.Height(A0.X, A0.Z), Ask.Sea(A0.X, A0.Z) ? " sea" : "");
				}
				continue;
			}
			std::printf("    water %.2f (%s), path %.0f m, a sailing %.0f s\n", L.Water, L.Sea ? "sea" : "loch", L.PathLength, L.Seconds);
			if (std::getenv("WORLD_RIDE_FERRY_MAP"))
				for (int E = 0; E < 2 && C.Line.size() >= 2; ++E)
				{
					// (a map round each end of the route, 20 m squares: # land over 1, + land, ~ sea, - wet not sea, o the
					// route's end, B the berth, H the head)
					const P2 A0 = E == 0 ? C.Line.front() : C.Line.back();
					std::printf("    end %d map round %.0f,%.0f (x across, z down):\n", E, A0.X, A0.Z);
					for (int Zi = -20; Zi <= 20; ++Zi)
					{
						std::string Row = "      ";
						for (int Xi = -30; Xi <= 30; ++Xi)
						{
							const double Sq = std::getenv("WORLD_RIDE_FERRY_MAP")[0] == '2' ? 100.0 : 20.0;
							const P2 Q = A0 + P2(Xi * Sq, Zi * Sq);
							const auto Near = [&Q, Sq](const P2& T) { return std::fabs(T.X - Q.X) <= 10.0 * Sq / 20.0 && std::fabs(T.Z - Q.Z) <= 10.0 * Sq / 20.0; };
							const double H = Ask.Height(Q.X, Q.Z);
							char Ch = std::isnan(H) ? '?' : Ask.Sea(Q.X, Q.Z) ? '~' : H <= L.Water + 0.2 ? '-' : H > 1.0 ? '#' : '+';
							if (Near(L.Ends[E].Head)) Ch = 'H';
							if (Near(L.Ends[E].Berth)) Ch = 'B';
							if (Near(A0)) Ch = 'o';
							Row += Ch;
						}
						std::printf("%s\n", Row.c_str());
					}
					std::printf("      across the end:");
					for (int Xi = -30; Xi <= 30; Xi += 2) std::printf(" %.1f", Ask.Height(A0.X + Xi * 100.0, A0.Z));
					std::printf("\n      up the end:");
					for (int Zi = -20; Zi <= 20; Zi += 2) std::printf(" %.1f", Ask.Height(A0.X, A0.Z + Zi * 100.0));
					std::printf("\n");
				}
			for (int E = 0; E < 2; ++E)
			{
				const Ferries::End& N = L.Ends[E];
				std::printf("    end %d: axis %.2f,%.2f shore %.1f,%.1f head %.1f,%.1f y %.2f (ground %.2f) tip y %.2f foot y %.2f grade 1 in %.1f ramp %.1f deg\n", E, N.Axis.X, N.Axis.Z, N.Shore.X, N.Shore.Z, N.Head.X, N.Head.Z, N.HeadY, Ask.Height(N.Head.X, N.Head.Z), N.TipY, N.FootY, N.Grade > 0 ? 1.0 / N.Grade : 0.0, N.RampDown * 57.29578);
				std::printf("           approach %zu points from road %.1f,%.1f y %.2f (%.0f m from the head); berth %.1f,%.1f\n", N.Approach.size(), N.Road.X, N.Road.Z, N.RoadY, N.Road.DistanceTo(N.Head), N.Berth.X, N.Berth.Z);
				if (Dump)
				{
					for (double D = -60.0; D <= 60.0; D += 1.0)
					{
						const P2 Q(N.Shore.X - N.Axis.X * D, N.Shore.Z - N.Axis.Z * D);
						std::fprintf(Dump, "profile %s %d %.1f %.3f %d\n", C.Id.c_str(), E, D, Ask.Height(Q.X, Q.Z), int(Ask.Sea(Q.X, Q.Z)));
					}
					for (const auto& A : N.Approach) std::fprintf(Dump, "approach %s %d %.2f %.3f %.2f %.3f\n", C.Id.c_str(), E, A[0], A[1], A[2], Ask.Height(A[0], A[2]));
					std::fprintf(Dump, "end %s %d %.2f %.2f %.2f %.2f %.3f %.2f %.2f %.3f %.2f %.2f %.3f %.2f %.2f %.2f %.2f %.3f\n", C.Id.c_str(), E, N.Axis.X, N.Axis.Z, N.Head.X, N.Head.Z, N.HeadY, N.Tip.X, N.Tip.Z, N.TipY, N.Foot.X, N.Foot.Z, N.FootY, N.Berth.X, N.Berth.Z, N.Shore.X, N.Shore.Z, L.Water);
				}
			}
			// [build 174 feedback] (beenster, Ardrossan: no road joining the slipway, the boat through the ground) Each end
			// joined to the map's road (the approach, or the road at the head), the boat's berth and deck over the water,
			// the sailing off the land.
			{
				int OnLand = 0;
				for (int I = 0; I <= 40; ++I)
				{
					P2 Pos, Bow;
					Ferries::Sail(L, C.Long, I / 40.0, Pos, Bow);
					for (double Hull : {-Ferries::HalfDeck, 0.0, Ferries::HalfDeck})
					{
						const P2 Q = Pos + Bow * Hull;
						if (!Ask.Sea(Q.X, Q.Z) && Ask.Height(Q.X, Q.Z) > L.Water + Ferries::DeckY - 0.3) ++OnLand;
					}
				}
				for (int E = 0; E < 2; ++E)
				{
					const Ferries::End& N = L.Ends[E];
					const bool Joined = !N.Approach.empty() || ((N.Road.X != 0.0 || N.Road.Z != 0.0) && N.Road.DistanceTo(N.Head) < 6.0);
					double Worst = -1e9;
					for (double D = -Ferries::HalfDeck; D <= Ferries::HalfDeck; D += 2.0)
					{
						const P2 Q = N.Berth + N.Axis * D;
						Worst = std::max(Worst, Ask.Height(Q.X, Q.Z));
					}
					std::printf("    ferry check %s end %d: road %s, deck %s (highest ground under the berth %.2f, the deck at %.2f)\n", C.Id.c_str(), E, Joined ? "joined" : "NOT JOINED", Worst > L.Water + Ferries::DeckY - 0.3 ? "OVER LAND" : "over water", Worst, L.Water + Ferries::DeckY);
				}
				std::printf("    ferry check %s sailing: %s (%d of 123 hull points over land)\n", C.Id.c_str(), OnLand > 0 ? "OVER LAND" : "clear", OnLand);
			}
			for (int I = 0; I <= 10; ++I)
			{
				P2 Pos, Bow;
				Ferries::Sail(L, C.Long, I / 10.0, Pos, Bow);
				std::printf("    sail %.1f: %.1f,%.1f bow %.2f,%.2f%s\n", I / 10.0, Pos.X, Pos.Z, Bow.X, Bow.Z, Ask.Sea(Pos.X, Pos.Z) || Ask.Height(Pos.X, Pos.Z) < L.Water + 0.2 ? "" : "  ON LAND");
				if (Dump) std::fprintf(Dump, "sail %s %.2f %.2f %.2f\n", C.Id.c_str(), Pos.X, Pos.Z, Ask.Height(Pos.X, Pos.Z));
			}
			if (Dump)
				for (const P2& Q : C.Line) std::fprintf(Dump, "line %s %.2f %.2f\n", C.Id.c_str(), Q.X, Q.Z);
		}
		if (Dump)
		{
			// the ground around each crossing on a 4 m grid, for the picture
			for (const Ferries::Crossing& C : Here)
			{
				double Gx0 = 1e18, Gx1 = -1e18, Gz0 = 1e18, Gz1 = -1e18;
				for (const P2& Q : C.Line) { Gx0 = std::min(Gx0, Q.X); Gx1 = std::max(Gx1, Q.X); Gz0 = std::min(Gz0, Q.Z); Gz1 = std::max(Gz1, Q.Z); }
				for (double Z = Gz0 - 250.0; Z <= Gz1 + 250.0; Z += 4.0)
					for (double X = Gx0 - 250.0; X <= Gx1 + 250.0; X += 4.0)
						std::fprintf(Dump, "g %s %.0f %.0f %.2f %d\n", C.Id.c_str(), X, Z, Ask.Height(X, Z), int(Ask.Sea(X, Z)));
				for (const RoadEdge& Ed : Plan->Area.Roads.Edges)
				{
					bool Near = false;
					for (const P2& Q : Ed.Line) Near = Near || (Q.X > Gx0 - 250 && Q.X < Gx1 + 250 && Q.Z > Gz0 - 250 && Q.Z < Gz1 + 250);
					if (!Near) continue;
					std::fprintf(Dump, "road %s", C.Id.c_str());
					for (const P2& Q : Ed.Line) std::fprintf(Dump, " %.1f %.1f", Q.X, Q.Z);
					std::fprintf(Dump, "\n");
				}
			}
			std::fclose(Dump);
		}
	}
	if (std::getenv("WORLD_RIDE_CIRCUITS") != nullptr)
	{
		// [circuits] (debug: the race circuits in the ride's area, joined to its roads or not, their start and sector
		// lines, and two laps of each ridden round its track at 40 m/s through the lap timer)
		const Region& G = Plan->Area.Roads;
		std::printf("circuits: %zu (%zu ways, %zu areas), circuit roads from edge %d of %zu\n", G.Circuits.size(), G.CircuitWays.size(), G.CircuitAreas.size(), G.CircuitFirst, G.Edges.size());
		for (size_t C = 0; C < G.Circuits.size(); ++C)
		{
			int Track = 0, Pit = 0, Links = 0;
			double TrackM = 0.0;
			for (int E = G.CircuitFirst; E >= 0 && E < int(G.Edges.size()); ++E)
			{
				const int Of = G.CircuitOf[size_t(E - G.CircuitFirst)];
				if (Of < 0) { ++Links; continue; }
				if (Of != int(C)) continue;
				if (G.ClassOf(E) == "raceway") { ++Track; for (size_t K = 1; K < G.Edges[size_t(E)].Line.size(); ++K) TrackM += G.Edges[size_t(E)].Line[K].DistanceTo(G.Edges[size_t(E)].Line[K - 1]); }
				else ++Pit;
			}
			const Geo CAt = G.FrameOf().ToGeo(G.Circuits[C].At.X, G.Circuits[C].At.Z);
			std::printf("circuit %zu '%s' at %.4f,%.4f: %d track roads (%.0f m), %d pit lane roads; %d links to the public roads in all\n", C, G.Circuits[C].Name.c_str(), CAt.Lat, CAt.Lon, Track, TrackM, Pit, Links);
		}
		if (Plan->CircuitIx)
			for (const CircuitIndex::Line& L : Plan->CircuitIx->Lines)
			{
				const Geo CAt = G.FrameOf().ToGeo(L.At.X, L.At.Z);
				std::printf("  line circuit %d kind %d '%s' at %.5f,%.5f half %.1f\n", L.Circuit, L.Kind, L.Name.c_str(), CAt.Lat, CAt.Lon, L.Half);
			}
		if (const std::shared_ptr<const CircuitNotes> RoadNotes = CircuitNotesNow())
			for (const CircuitNote& Nt : RoadNotes->Circuits)
			{
				if (!Nt.Road) continue;
				// (each gate of a road course: how far the timer's place for it is from its note's)
				if (!Plan->CircuitIx) continue;
				const auto Found = Plan->CircuitIx->RoadGates.find(Nt.Name);
				if (Found == Plan->CircuitIx->RoadGates.end()) continue;
				for (size_t K = 0; K < Nt.Gates.size() && K < Found->second.size(); ++K)
				{
					const P2 Gp = G.FrameOf().FromGeo(Nt.Gates[K].Lat, Nt.Gates[K].Lon);
					const Geo Sg = G.FrameOf().ToGeo(Found->second[K].X, Found->second[K].Z);
					std::printf("  gate '%s' %zu '%s': on the main road %.0f m off, at %.5f,%.5f\n", Nt.Name.c_str(), K + 1, Nt.GateNames[K].c_str(), Found->second[K].DistanceTo(Gp), Sg.Lat, Sg.Lon);
					if (std::getenv("WORLD_RIDE_GATE_ROADS") != nullptr)
					{
						std::map<std::string, std::pair<double, P2>> Near;
						for (size_t E = 0; E < G.Edges.size(); ++E)
						{
							const std::string& Cl = G.ClassOf(int(E));
							if (Cl != "trunk" && Cl != "primary" && Cl != "secondary" && Cl != "tertiary") continue;
							for (const P2& Q : G.Edges[E].Line)
							{
								const double Dq = Q.DistanceTo(Gp);
								const std::string Key = G.NameOf(int(E)) + " (" + Cl + ")";
								if (Dq < 1500.0 && (Near.find(Key) == Near.end() || Dq < Near[Key].first)) Near[Key] = {Dq, Q};
							}
						}
						for (const auto& KV : Near) { const Geo Qg = G.FrameOf().ToGeo(KV.second.second.X, KV.second.second.Z); std::printf("      %s %.0f m at %.5f,%.5f\n", KV.first.c_str(), KV.second.first, Qg.Lat, Qg.Lon); }
					}
				}
			}
		if (Plan->CircuitIx)
		{
			std::map<int, int> Kinds;
			for (const CircuitIndex::Prop& Pr : Plan->CircuitIx->Props) ++Kinds[Pr.Kind];
			std::printf("trackside:");
			for (const auto& KV : Kinds) std::printf(" %s %d", RidePlan::PropName(KV.first), KV.second);
			std::printf("\n");
			// [gravel traps] the traps the game shaped (the map's own: "areas" above)
			double Square = 0.0;
			for (const CircuitArea& Ar : Plan->CircuitIx->Made)
			{
				double A2 = 0.0;
				for (size_t K = 0; K < Ar.Ring.size(); ++K)
				{
					const P2& Pa = Ar.Ring[K];
					const P2& Pb = Ar.Ring[(K + 1) % Ar.Ring.size()];
					A2 += Pa.X * Pb.Z - Pb.X * Pa.Z;
				}
				Square += std::fabs(A2) * 0.5;
			}
			std::printf("gravel traps shaped: %zu (%.0f m2)\n", Plan->CircuitIx->Made.size(), Square);
		}
		// Ride round each circuit from its start: straight on at every fork along its track.
		for (size_t C = 0; Plan->CircuitIx && C < G.Circuits.size(); ++C)
		{
			P2 CAt;
			double Heading = 0.0;
			std::string Name;
			if (!Plan->CircuitStartNear(G.Circuits[C].At.X, G.Circuits[C].At.Z, 6000.0, 30.0, CAt, Heading, Name)) continue;
			// the track edge nearest the start, then walk it the way the heading says
			const P2 Fwd(-std::sin(Heading), -std::cos(Heading));
			int E0 = -1;
			double Best = 30.0;
			for (int E = G.CircuitFirst; E >= 0 && E < int(G.Edges.size()); ++E)
			{
				if (!G.CircuitEdge(E) || G.CircuitOf[size_t(E - G.CircuitFirst)] != int(C) || G.ClassOf(E) != "raceway") continue;
				for (const P2& P : G.Edges[size_t(E)].Line) if (P.DistanceTo(CAt) < Best) { Best = P.DistanceTo(CAt); E0 = E; }
			}
			if (E0 < 0) { std::printf("laps '%s': no track by the start\n", Name.c_str()); continue; }
			std::vector<P2> L0 = G.Edges[size_t(E0)].Line;
			const P2 Dir = L0.back() - L0.front();
			int Node = G.Edges[size_t(E0)].B;
			if (Dir.X * Fwd.X + Dir.Z * Fwd.Z < 0.0) { std::reverse(L0.begin(), L0.end()); Node = G.Edges[size_t(E0)].A; }
			std::vector<P2> Walk = L0;
			int Edge = E0;
			std::vector<int> Walked = {E0};   // [circuits, build 169] (the pieces in lap order, for the smoothness below)
			for (int Step = 0; Step < 600; ++Step)
			{
				const std::vector<P2> In = G.LineFrom(Edge, Node);
				const P2 InDir = In[0] - In[1];
				int Next = -1;
				double Straightest = -2.0;
				for (int E : G.Adjacent[size_t(Node)])
				{
					if (E == Edge || !G.CircuitEdge(E) || G.ClassOf(E) != "raceway" || G.CircuitOf[size_t(E - G.CircuitFirst)] != int(C)) continue;
					const std::vector<P2> Lx = G.LineFrom(E, Node);
					const P2 Out = Lx[1] - Lx[0];
					const double Cos = (InDir.X * Out.X + InDir.Z * Out.Z) / std::fmax(InDir.Length() * Out.Length(), 1e-9);
					if (Cos > Straightest) { Straightest = Cos; Next = E; }
				}
				if (Next < 0 || Next == E0) break;
				const std::vector<P2> Lx = G.LineFrom(Next, Node);
				Walk.insert(Walk.end(), Lx.begin() + 1, Lx.end());
				Walked.push_back(Next);
				Node = G.OtherEnd(Next, Node);
				Edge = Next;
			}
			const std::vector<P2> Once = Walk;
			{
				// (its bends: each apex tighter than 160 m, how far round the lap from the start, where, how tight, which way)
				std::vector<double> Run(Once.size(), 0.0);
				for (size_t K = 1; K < Once.size(); ++K) Run[K] = Run[K - 1] + Once[K].DistanceTo(Once[K - 1]);
				const P2 Line0 = CAt;
				double Near0 = 1e18, Start = 0.0;
				for (size_t K = 0; K < Once.size(); ++K) if (Once[K].DistanceTo(Line0) < Near0) { Near0 = Once[K].DistanceTo(Line0); Start = Run[K]; }
				std::vector<double> Curve(Once.size(), 0.0);
				for (size_t K = 0; K < Once.size(); ++K)
				{
					size_t A = K, B = K;
					while (A > 0 && Run[K] - Run[A] < 10.0) --A;
					while (B + 1 < Once.size() && Run[B] - Run[K] < 10.0) ++B;
					if (A == K || B == K) continue;
					const P2 U = Once[K] - Once[A], V = Once[B] - Once[K];
					Curve[K] = std::atan2(U.X * V.Z - U.Z * V.X, U.X * V.X + U.Z * V.Z) / std::fmax(Run[B] - Run[A], 1e-6);
				}
				for (size_t K = 1; K + 1 < Once.size(); ++K)
				{
					if (std::fabs(Curve[K]) < 1.0 / 160.0 || std::fabs(Curve[K]) < std::fabs(Curve[K - 1]) || std::fabs(Curve[K]) < std::fabs(Curve[K + 1])) continue;
					bool Peak = true;
					for (size_t J = 0; J < Once.size() && Peak; ++J) Peak = std::fabs(Run[J] - Run[K]) > 30.0 || std::fabs(Curve[J]) <= std::fabs(Curve[K]) + 1e-12;
					if (!Peak) continue;
					const Geo Ga = G.FrameOf().ToGeo(Once[K].X, Once[K].Z);
					const double Lap = Run.back() > 0.0 ? std::fmod(Run[K] - Start + Run.back(), Run.back()) : 0.0;
					std::printf("  bend '%s' %.0f m round: %.5f,%.5f radius %.0f m %s, height %.1f\n", Name.c_str(), Lap, Ga.Lat, Ga.Lon, 1.0 / std::fabs(Curve[K]),
						Curve[K] > 0.0 ? "right" : "left", Plan->Ground(Once[K].X, Once[K].Z));
				}
			}
			{
				// [circuits, build 169] How smooth it rides: the surface every metre round the lap (RoadHeight, and the
				// land's drawn height where that stands over it, as the wheels' trace would find), against its own mean
				// over 25 m: the worst steps, how many over 2 and 5 cm, and where the land comes up through.
				std::vector<double> Hs, Runs;
				std::vector<P2> Ps;
				std::vector<char> Poke;
				// (along each piece's own drawn points, in lap order, each turned to run the way the lap does)
				double Run0 = 0.0;
				P2 Prev(1e18, 1e18);
				for (const int E : Walked)
				{
					std::vector<RoadPoint> Rp = Plan->RoadOf(1 + E);
					if (std::getenv("WORLD_RIDE_PIECE") != nullptr && E == Walked.front())
					{
						// (one piece's own points: its height, the circuit field's there, and deck or bore)
						const int Pc = std::atoi(std::getenv("WORLD_RIDE_PIECE"));
						const std::vector<RoadPoint> Pp = Plan->RoadOf(Pc);
						for (const RoadPoint& Q : Pp)
							std::printf("    point %.0f: height %.3f field %.3f bank %.4f half %.2f%s%s\n", Q.Along, Q.Height, Plan->CircuitGround(Q.At.X, Q.At.Z), Q.Bank, Q.Half, Q.Bridge ? " bridge" : "", Q.Tunnel ? " tunnel" : "");
					}
					if (std::getenv("WORLD_RIDE_BUMP_AT") != nullptr && !Rp.empty())
						std::printf("    piece %d (%s, circuit %d) from %.0f m: %zu points, %.3f to %.3f\n", 1 + E, G.ClassOf(E).c_str(), G.CircuitEdge(E) ? 1 : 0, Run0, Rp.size(), Rp.front().Height, Rp.back().Height);
					if (Rp.size() < 2) continue;
					if (Prev.X < 1e17 && Rp.back().At.DistanceTo(Prev) < Rp.front().At.DistanceTo(Prev)) std::reverse(Rp.begin(), Rp.end());
					for (size_t K = 1; K < Rp.size(); ++K)
					{
						const double Seg = Rp[K].At.DistanceTo(Rp[K - 1].At);
						for (double T = 0.0; T < Seg; T += 1.0)
						{
							// (WORLD_RIDE_ACROSS: that share of the half-width off the middle, + left, as the mesh's
							// vertices settle onto any other road they meet: JoinedHeight)
							static const double Across = std::getenv("WORLD_RIDE_ACROSS") != nullptr ? std::atof(std::getenv("WORLD_RIDE_ACROSS")) : 0.0;
							const P2 Way = (Rp[K].At - Rp[K - 1].At) * (1.0 / std::fmax(1e-6, Seg));
							const double HalfHere = Rp[K - 1].Half + (Rp[K].Half - Rp[K - 1].Half) * (T / Seg), Aside = Across * HalfHere;
							const double BankHere = Rp[K - 1].Bank + (Rp[K].Bank - Rp[K - 1].Bank) * (T / Seg);
							const P2 P = Rp[K - 1].At + (Rp[K].At - Rp[K - 1].At) * (T / Seg) + P2(Way.Z, -Way.X) * Aside;
							const double Mid = Rp[K - 1].Height + (Rp[K].Height - Rp[K - 1].Height) * (T / Seg);
							const double Rh = Plan->JoinedHeight(1 + E, P, Mid + RoadLine::CrossHeight(Aside, HalfHere, BankHere)), L = Plan->LandDrawnAt(P.X, P.Z);
							Hs.push_back(std::isnan(L) ? Rh : std::fmax(Rh, L));
							Poke.push_back(!std::isnan(L) && L > Rh + 0.005);
							Ps.push_back(P);
							Runs.push_back(Run0 + T);
						}
						Run0 += Seg;
					}
					Prev = Rp.back().At;
				}
				{
					// [circuits, build 169] (its racing line and braking zones, CircuitLine's: how far off the middle on
					// average, how far round it braking, and the line's biggest step from one point to the next)
					double Wide = 0.0, Braking = 0.0, Total = 0.0, Step = 0.0;
					for (const int E : Walked)
					{
						std::vector<double> Lo, Bk;
						Plan->CircuitLine(1 + E, Lo, Bk);
						const std::vector<RoadPoint> Rq = Plan->RoadOf(1 + E);
						static FILE* Csv = std::getenv("WORLD_RIDE_LINE_CSV") != nullptr ? std::fopen(std::getenv("WORLD_RIDE_LINE_CSV"), "w") : nullptr;
						for (size_t K = 0; Csv != nullptr && K < Rq.size() && K < Lo.size(); ++K)
							std::fprintf(Csv, "%d,%.2f,%.2f,%.2f,%.3f,%.3f\n", 1 + E, Rq[K].At.X, Rq[K].At.Z, Rq[K].Half, Lo[K], Bk[K]);
						if (Csv != nullptr) std::fflush(Csv);
						for (size_t K = 1; K < Rq.size() && K < Lo.size(); ++K)
						{
							const double Seg = Rq[K].Along - Rq[K - 1].Along;
							Total += Seg;
							Wide += std::fabs(Lo[K]) * Seg;
							Braking += Bk[K] > 0.5 ? Seg : 0.0;
							Step = std::fmax(Step, std::fabs(Lo[K] - Lo[K - 1]));
						}
					}
					std::printf("racing line '%s': %.1f m off the middle on average, braking hard over %.0f m of %.0f, biggest step %.2f m\n", Name.c_str(), Total > 0.0 ? Wide / Total : 0.0, Braking, Total, Step);
				}
				std::vector<std::pair<double, size_t>> Worst;
				int Over2 = 0, Over5 = 0, Pokes = 0;
				for (size_t K = 0; K < Hs.size(); ++K)
				{
					// (against a parabola fitted over 12 m either side: a hill's even curve is no bump)
					double S0 = 0.0, S1 = 0.0, S2 = 0.0, S3 = 0.0, S4 = 0.0, Q0 = 0.0, Q1 = 0.0, Q2 = 0.0;
					for (size_t J = K >= 12 ? K - 12 : 0; J < std::min(Hs.size(), K + 13); ++J)
					{
						const double X = Runs[J] - Runs[K], X2 = X * X;
						S0 += 1.0; S1 += X; S2 += X2; S3 += X2 * X; S4 += X2 * X2;
						Q0 += Hs[J]; Q1 += Hs[J] * X; Q2 += Hs[J] * X2;
					}
					// (solve the 3 x 3 normal equations for the fit's value at X = 0)
					const double Det = S0 * (S2 * S4 - S3 * S3) - S1 * (S1 * S4 - S3 * S2) + S2 * (S1 * S3 - S2 * S2);
					const double Fit = std::fabs(Det) < 1e-12 ? Hs[K] : (Q0 * (S2 * S4 - S3 * S3) - S1 * (Q1 * S4 - S3 * Q2) + S2 * (Q1 * S3 - S2 * Q2)) / Det;
					const double Dev = std::fabs(Hs[K] - Fit);
					Over2 += Dev > 0.01 ? 1 : 0;
					Over5 += Dev > 0.03 ? 1 : 0;
					Pokes += Poke[K] ? 1 : 0;
					Worst.push_back({Dev, K});
				}
				if (std::getenv("WORLD_RIDE_BUMP_AT") != nullptr)
				{
					const double Want = std::atof(std::getenv("WORLD_RIDE_BUMP_AT"));
					for (size_t K = 0; K < Hs.size(); ++K)
					{
						if (std::fabs(Runs[K] - Want) > 30.0) continue;
						double Dd = 0.0, Hh = 0.0, Hf = 0.0, Cr = 0.0;
						int Ix = -1, Wh = -1;
						Plan->Nearest(Ps[K].X, Ps[K].Z, Dd, Hh, &Ix, &Hf, &Wh, false, nullptr, &Cr);
						std::printf("    %.0f m: h %.3f road %d pt %d dist %.1f half %.1f height %.3f cross %.3f field %.3f\n", Runs[K], Hs[K], Wh, Ix, Dd, Hf, Hh, Cr, Plan->CircuitGround(Ps[K].X, Ps[K].Z));
					}
				}
				{
					// (and how hard the hills' curves push at 30 m/s: the bend up or down over 4 m either side, as g)
					int Hard = 0;
					double MaxG = 0.0, MaxCut = 0.0;
					for (size_t K = 4; K + 4 < Hs.size(); ++K)
					{
						const double Curv = (Hs[K + 4] - 2.0 * Hs[K] + Hs[K - 4]) / 16.0, Gs = std::fabs(Curv) * 900.0 / 9.81;
						MaxG = std::fmax(MaxG, Gs);
						Hard += Gs > 0.5 ? 1 : 0;
					}
					for (size_t K = 0; K < Hs.size(); ++K)
					{
						const double L = Plan->Land ? Plan->Land->Height(Ps[K].X, Ps[K].Z) : std::nan("");
						if (!std::isnan(L)) MaxCut = std::fmax(MaxCut, std::fabs(Hs[K] - L));
					}
					std::printf("smooth '%s': at 30 m/s the hills push up to %.2f g, over 0.5 g for %d m; most off the land %.2f m\n", Name.c_str(), MaxG, Hard, MaxCut);
				}
				std::sort(Worst.rbegin(), Worst.rend());
				std::printf("smooth '%s': %zu m sampled, off a 25 m curve: over 1 cm %d m, over 3 cm %d m, land through %d m\n", Name.c_str(), Hs.size(), Over2, Over5, Pokes);
				double LastRun = -1e9;
				int Shown = 0;
				for (const auto& W : Worst)
				{
					if (Shown >= 8 || W.first < 0.01) break;
					if (std::fabs(Runs[W.second] - LastRun) < 20.0) continue;
					LastRun = Runs[W.second];
					const Geo Gw = G.FrameOf().ToGeo(Ps[W.second].X, Ps[W.second].Z);
					std::printf("  bump %.0f m round: %.5f,%.5f off %.2f m%s\n", Runs[W.second], Gw.Lat, Gw.Lon, W.first, Poke[W.second] ? " (land through)" : "");
					++Shown;
				}
			}
			for (int Lap = 0; Lap < 2; ++Lap) Walk.insert(Walk.end(), Once.begin() + 1, Once.end());
			CircuitLaps Laps;
			double Clock = 0.0;
			int Done = 0;
			for (size_t K = 1; K < Walk.size(); ++K)
			{
				const double Seg = Walk[K].DistanceTo(Walk[K - 1]);
				for (double T = 0.0; T < Seg; T += 2.0)
				{
					const P2 P = Walk[K - 1] + (Walk[K] - Walk[K - 1]) * (T / Seg);
					Clock += 2.0 / 40.0;
					CircuitLaps::Lap Finished;
					if (Laps.Step(*Plan, P.X, P.Z, Clock, Finished))
					{
						++Done;
						std::printf("laps '%s': lap %s%s, sectors", Finished.Circuit.c_str(), LapText(Finished.Seconds).c_str(), Finished.Counted ? "" : " (not counted)");
						for (double Sp : Finished.Splits) std::printf(" %s", LapText(Sp).c_str());
						std::printf("\n");
					}
				}
			}
			std::printf("laps '%s': %d laps from a walk of %.0f m (once round %zu points)%s\n", Name.c_str(), Done, Clock * 40.0, Once.size(), Laps.Now().Spoilt ? " spoilt" : "");
		}
	}
	if (std::getenv("WORLD_RIDE_OFFMAP"))
	{
		// [junction priority 168] (how far the ride's road as laid strays from the map's line of its route)
		const Region& G = Plan->Area.Roads;
		std::vector<P2> Raw;
		for (const RidePlan::PathNode& N : Plan->PathNodes)
			if (N.Next >= 0)
				for (const P2& P : G.LineFrom(N.Next, N.Node)) Raw.push_back(P);
		const Frame Fr(G.FrameLat, G.FrameLon);
		double Worst = 0.0;
		bool In = false;
		double RunFrom = 0.0, RunWorst = 0.0;
		P2 RunAt;
		for (size_t I = 0; I < Plan->Road.size(); ++I)
		{
			const P2 Q = Plan->Road[I].At;
			double Near = 1e18;
			for (size_t K = 0; K + 1 < Raw.size(); ++K)
			{
				const P2 A = Raw[K], D = Raw[K + 1] - A, V = Q - A;
				const double L2 = D.X * D.X + D.Z * D.Z, T = L2 > 1e-9 ? std::clamp((V.X * D.X + V.Z * D.Z) / L2, 0.0, 1.0) : 0.0;
				Near = std::fmin(Near, Q.DistanceTo(A + D * T));
			}
			Worst = std::fmax(Worst, Near);
			if (Near > 4.0 && !In) { In = true; RunFrom = Plan->Road[I].Along; RunWorst = 0.0; }
			if (In && Near > RunWorst) { RunWorst = Near; RunAt = Q; }
			if (In && (Near < 4.0 || I + 1 == Plan->Road.size()))
			{
				In = false;
				const Geo W = Fr.ToGeo(RunAt.X, RunAt.Z);
				std::printf("OFFMAP %.0f..%.0f m: up to %.1f m off the map at %.5f,%.5f (%s)\n", RunFrom, Plan->Road[I].Along, RunWorst, W.Lat, W.Lon, Plan->FactAt(RunFrom) ? Plan->FactAt(RunFrom)->Name.c_str() : "");
			}
		}
		std::printf("OFFMAP worst %.1f m\n", Worst);
	}
	if (const char* MapDump = std::getenv("WORLD_RIDE_MAPDUMP"))
	{
		// [junction priority 168] (the map's roads within R m of lat,lon, for a plain map beside a picture:
		// "E class|name x z x z ...", "R x z ..." the ride's road as laid, "J x z" the point; m east and south of it)
		double La = 0.0, Lo = 0.0, Rr = 150.0;
		std::sscanf(MapDump, "%lf,%lf,%lf", &La, &Lo, &Rr);
		const Region& G = Plan->Area.Roads;
		const Frame Fr(G.FrameLat, G.FrameLon);
		const P2 C = Fr.FromGeo(La, Lo);
		for (size_t E = 0; E < G.Edges.size(); ++E)
		{
			bool Near1 = false;
			for (const P2& P : G.Edges[E].Line) Near1 = Near1 || P.DistanceTo(C) < Rr;
			if (!Near1) continue;
			std::printf("MAPE %s|%s", G.ClassOf(int(E)).c_str(), G.NameOf(int(E)).c_str());
			for (const P2& P : G.Edges[E].Line) std::printf(" %.1f %.1f", P.X - C.X, P.Z - C.Z);
			std::printf("\n");
		}
		std::printf("MAPR");
		for (const RoadPoint& P : Plan->Road)
			if (P.At.DistanceTo(C) < Rr * 1.5) std::printf(" %.1f %.1f", P.At.X - C.X, P.At.Z - C.Z);
		std::printf("\n");
		// (debug: the laid roads with their half widths, "MAPL which x z half ...", and the far edges, "MAPF x z ...")
		for (const int W : LaidRoads(*Plan))
		{
			const std::vector<RoadPoint>& Pts = Plan->RoadOf(W);
			bool NearC = false;
			for (const RoadPoint& P : Pts) NearC = NearC || P.At.DistanceTo(C) < Rr;
			if (!NearC) continue;
			std::printf("MAPL %d", W);
			for (const RoadPoint& P : Pts) if (P.At.DistanceTo(C) < Rr * 1.5) std::printf(" %.2f %.2f %.2f", P.At.X - C.X, P.At.Z - C.Z, P.Half);
			std::printf("\n");
		}
		for (const auto& F : Plan->FarEdges)
		{
			std::printf("MAPF");
			for (const P2& P : F.second.Pts) std::printf(" %.2f %.2f", P.X - C.X, P.Z - C.Z);
			std::printf("\n");
		}
	}
	if (const char* GroundAt = std::getenv("WORLD_RIDE_GROUND_AT"))
	{
		// (debug: lat,lon,dx,dz: the ground and the roads by a point dx east and dz south of lat,lon)
		double La = 0.0, Lo = 0.0, Dx = 0.0, Dz = 0.0;
		std::sscanf(GroundAt, "%lf,%lf,%lf,%lf", &La, &Lo, &Dx, &Dz);
		const Frame Fr(Plan->Area.Roads.FrameLat, Plan->Area.Roads.FrameLon);
		const P2 C = Fr.FromGeo(La, Lo) + P2(Dx, Dz);
		for (const double Coarse : {1.0, 4.0, 8.0})
			std::printf("GROUND coarse %.0f: %.3f (land %.3f)\n", Coarse, Plan->Ground(C.X, C.Z, Coarse), Plan->Land ? Plan->Land->Height(C.X, C.Z) : 0.0);
		RidePlan::NearOpts Opts;
		for (int Pass = 0; Pass < 4; ++Pass)
		{
			RidePlan::NearHit Hit;
			if (!Plan->NearestOf(C.X, C.Z, Opts, Hit)) break;
			std::printf("GROUND near road %d dist %.2f half %.2f height %.3f deck %d bore %d\n", Hit.Which, Hit.Dist, Hit.Half, Hit.Height + Hit.Cross, int(Hit.Deck), int(Hit.Bore));
			Opts.NotRoad = Hit.Which;
			if (Pass == 1) break;
		}
	}
	if (const char* RoadsAt = std::getenv("WORLD_RIDE_ROADS_AT"))
	{
		// (debug: the laid roads within R of a point X,Z off the ride's start, X,Z,R, with their setts flags)
		double Qx = 0.0, Qz = 0.0, Qr = 40.0;
		std::sscanf(RoadsAt, "%lf,%lf,%lf", &Qx, &Qz, &Qr);
		const P2 Q = Plan->Road.empty() ? P2(Qx, Qz) : Plan->Road[0].At + P2(Qx, Qz);   // (from the ride's start)
		for (const int W : LaidRoads(*Plan))
		{
			const std::vector<RoadPoint>& Pts = Plan->RoadOf(W);
			bool NearQ = false;
			for (const RoadPoint& P : Pts) NearQ = NearQ || P.At.DistanceTo(Q) < Qr;
			if (!NearQ) continue;
			const RidePlan::SideRoad* Sd = W > 0 ? Plan->SideOf(W) : nullptr;
			std::printf("road %d%s setts %d:", W, W == 0 ? " (ride)" : "", Sd ? int(Sd->Setts) : -1);
			for (const RoadPoint& P : Pts) if (P.At.DistanceTo(Q) < Qr) { const RidePlan::RoadFact* Fa = W == 0 ? Plan->FactAt(P.Along) : nullptr; std::printf(" (%.1f %.1f h%.1f%s %s)", P.At.X - Q.X, P.At.Z - Q.Z, P.Half, Fa && Fa->Setts ? " S" : "", Fa ? Fa->Name.c_str() : ""); }
			std::printf("\n");
		}
	}
	if (std::getenv("WORLD_RIDE_STATS") != nullptr)
	{
		// How much stands on the squares along the ride: the finest (256 m) and the middle (1 km) ones.
		for (int Level = 0; Level < 2; ++Level)
		{
			const double Size = Level == 0 ? 256.0 : 1024.0;
			const int Across = Level == 0 ? 64 : 128;
			std::map<std::pair<long long, long long>, int> Seen;
			size_t Most = 0, Sum = 0;
			double AllMs = 0.0, WorstMs = 0.0;
			for (size_t I = 0; I < Plan->Road.size(); I += 40)
			{
				const std::pair<long long, long long> Key(static_cast<long long>(std::floor(Plan->Road[I].At.X / Size)), static_cast<long long>(std::floor(Plan->Road[I].At.Z / Size)));
				if (Seen.count(Key) != 0) continue;
				Seen[Key] = 1;
				const auto T1 = std::chrono::steady_clock::now();
				RideMesh Land;
				Plan->LandTile(double(Key.first) * Size, double(Key.second) * Size, Size, Across, Land);
				const double Took = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - T1).count();
				AllMs += Took;
				WorstMs = std::fmax(WorstMs, Took);
				size_t N = Land.Extra ? Land.Extra->Vertices() : 0;
				if (Land.Extra && Land.Extra->Stone) N += Land.Extra->Stone->Vertices();
				if (Land.Extra && Land.Extra->Masonry) N += Land.Extra->Masonry->Vertices();
				Most = std::max(Most, N);
				Sum += N;
			}
			std::printf("Squares of %.0f m along the ride: %d; what stands on one is %d points on average, %d at most; a square with it takes %.0f ms on average, %.0f at most\n", Size, int(Seen.size()),
				int(Sum / std::max<size_t>(1, Seen.size())), int(Most), AllMs / double(std::max<size_t>(1, Seen.size())), WorstMs);
		}

		// What the cells hold round the ride: buildings, scenery by kind, cover and trees along the road.
		const Region& G = Plan->Area.Roads;
		std::map<std::string, int> Kinds;
		for (const FeaturePoint& F : G.Scenery.Points) ++Kinds["point " + F.Kind];
		for (const FeatureLine& F : G.Scenery.Lines) ++Kinds["line " + F.Kind];
		for (const FeatureArea& F : G.Scenery.Areas) ++Kinds["area " + F.Kind];
		std::printf("Buildings %d (looks %d), streams %d, pois %d, landmarks %d, places %d\n", int(G.Buildings.size()), int(G.Scenery.Buildings.size()), int(G.Streams.size()), int(G.Pois.size()), int(G.Landmarks.size()), int(G.Places.size()));
		if (std::getenv("WORLD_RIDE_POI_KINDS") != nullptr)
		{
			std::map<std::string, int> PoiKinds;
			for (const TorqueFit::Json& Poi : G.Pois) ++PoiKinds[Poi.Str("kind")];
			for (const auto& Pk : PoiKinds) std::printf("  poi %s: %d\n", Pk.first.c_str(), Pk.second);
		}
		for (const auto& K : Kinds) std::printf("  %s: %d\n", K.first.c_str(), K.second);
		int CoverN[11] = {0}, Treed = 0, Pts = 0;
		for (size_t I = 0; I < Plan->Road.size(); I += 5)
			for (double Aside : {-30.0, 30.0})
			{
				const RoadPoint& P = Plan->Road[I];
				const int C = Plan->Land->Cover(P.At.X + Aside, P.At.Z + Aside);
				++CoverN[C >= 0 && C < 10 ? C : 10];
				const int T = Plan->Land->TreesAt(P.At.X + Aside, P.At.Z + Aside);
				if (T > 0 && ((T >> 5) & 7) > 0) ++Treed;
				++Pts;
			}
		for (int C = 0; C < 10; ++C) std::printf("  cover %s: %d\n", Terrain::CoverName(C), CoverN[C]);
		std::printf("  no cover: %d; under trees: %d of %d\n", CoverN[10], Treed, Pts);
		if (!G.Buildings.empty()) { const Building& B = G.Buildings[0]; std::printf("  a building: %.0f %.0f, %.1f x %.1f, yaw %.2f, height %.1f, %d more\n", B.X, B.Z, B.W, B.D, B.Yaw, B.Height, int(B.More.size())); }
	}
	// [OSM stage 5E] WORLD_RIDE_SECTION=x,z: the ground across the road nearest there, against the land as it lies.
	// [build 149 smoke] WORLD_RIDE_ALONG=from,to (km): the ride's road points between, with their height,
	// grade, turn, tilt, width, bridges and the furniture near (the robot fell twice on the same spots).
	if (const char* AlongEnv = std::getenv("WORLD_RIDE_ALONG"))
	{
		double FromKm = 0.0, ToKm = 0.0;
		if (std::sscanf(AlongEnv, "%lf,%lf", &FromKm, &ToKm) == 2)
		{
			const std::vector<RoadPoint>& Rd = Plan->Road;
			std::printf("ride length %.2f km\n", Rd.empty() ? 0.0 : Rd.back().Along / 1000.0);
			for (size_t I = 1; I + 1 < Rd.size(); ++I)
			{
				if (Rd[I].Along < FromKm * 1000.0 || Rd[I].Along > ToKm * 1000.0) continue;
				const double D = Rd[I + 1].Along - Rd[I - 1].Along;
				const double Grade = (Rd[I + 1].Height - Rd[I - 1].Height) / std::fmax(D, 1e-6);
				const P2 A = Rd[I].At - Rd[I - 1].At, B = Rd[I + 1].At - Rd[I].At;
				const double Turn = std::atan2(A.X * B.Z - A.Z * B.X, A.X * B.X + A.Z * B.Z);
				const double Hump = Rd[I].Height - 0.5 * (Rd[I - 1].Height + Rd[I + 1].Height);
				const auto G = Plan->Area.Roads.FrameOf().ToGeo(Rd[I].At.X, Rd[I].At.Z);
				std::printf("  %.3f km  h %.2f  grade %+.3f  crest %+.3f  turn %+.3f  bank %+.3f  half %.2f%s%s  (%.5f, %.5f)\n", Rd[I].Along / 1000.0, Rd[I].Height, Grade, Hump, Turn, Rd[I].Bank, Rd[I].Half,
					Rd[I].Bridge ? " BRIDGE" : "", Rd[I].Tunnel ? " TUNNEL" : "", G.Lat, G.Lon);
			}
			for (const RidePlan::Furnish& F : Plan->Furniture)
			{
				RidePlan::NearHit H;
				RidePlan::NearOpts O;
				O.MainOnly = true;
				if (!Plan->NearestOf(F.At.X, F.At.Z, O, H) || H.Along < FromKm * 1000.0 || H.Along > ToKm * 1000.0 || H.Dist > H.Half + 1.0) continue;
				std::printf("  furniture kind %d at %.3f km, %.2f m off the middle (half %.2f)\n", F.Kind, H.Along / 1000.0, H.Dist, H.Half);
			}
		}
	}
	// [fps plan step 2] WORLD_RIDE_BUDGET=lat,lon: the triangles of the near square (256 m) there, by what
	// makes them: the scenery as drawn and each of its layers, the buildings and the furniture alone, the
	// roads' pieces through it and how much of them is paint.
	if (const char* BudgetAt = std::getenv("WORLD_RIDE_BUDGET"))
	{
		double La = 0.0, Lo = 0.0;
		if (std::sscanf(BudgetAt, "%lf,%lf", &La, &Lo) == 2)
		{
			const P2 C = Plan->Area.Roads.FrameOf().FromGeo(La, Lo);
			Rect Round;
			Round.X0 = C.X - 600.0; Round.Z0 = C.Z - 600.0; Round.X1 = C.X + 600.0; Round.Z1 = C.Z + 600.0;
			Plan->LayBlocks(Round);
			const double Bx0 = std::floor(C.X / 256.0) * 256.0, Bz0 = std::floor(C.Z / 256.0) * 256.0;
			const auto Tris = [](const RideMesh* M) { return M ? M->Idx.size() / 3 : size_t(0); };
			RideMesh Scen;
			Plan->SceneryTile(Bx0, Bz0, 256.0, 2.0, Scen);
			const RideMesh* E = Scen.Extra.get();
			size_t Sub = Tris(Scen.Signs.get()) + Tris(Scen.Night.get()) + Tris(Scen.Signals.get());
			std::printf("budget square %.0f,%.0f: scenery %zu tris in its own layer; stone %zu, masonry %zu, render %zu, roofing %zu, brick %zu, signs+night+signals %zu; props %zu\n",
				Bx0, Bz0, Tris(&Scen), Tris(E ? E->Stone.get() : nullptr), Tris(E ? E->Masonry.get() : nullptr), Tris(E ? E->Render.get() : nullptr), Tris(E ? E->Roofing.get() : nullptr),
				Tris(E ? E->Brickwork.get() : nullptr), Sub, Scen.Props.size());
			RideMesh BOut, BWash, BHouse, BRoof, BBrick;
			for (RideMesh* M : {&BOut, &BWash, &BHouse, &BRoof, &BBrick}) { M->OriginX = Bx0; M->OriginZ = Bz0; }
			Plan->BuildingsTile(Bx0, Bz0, 256.0, true, Plan->LookHere(Bx0 + 128.0, Bz0 + 128.0), BOut, BWash, BHouse, BRoof, BBrick);
			size_t KitTris = 0;
			for (const RideProp& P : BOut.Props) KitTris += P.Facade ? 1 : 0;
			std::printf("  buildings alone: plain/trim %zu, render %zu, stone %zu, roofs %zu, brick %zu; %zu facade kit models\n", Tris(&BOut), Tris(&BWash), Tris(&BHouse), Tris(&BRoof), Tris(&BBrick), KitTris);
			size_t RoadTris = 0, PaintTris = 0;
			for (const int W : LaidRoads(*Plan))
			{
				const std::vector<RoadPoint>& Pts = Plan->RoadOf(W);
				for (int First = 0; First < int(Pts.size()) - 1; First += 64)
				{
					const int Last = std::min(First + 64, int(Pts.size()) - 1);
					bool In = false;
					for (int I = First; I <= Last && !In; ++I) In = Pts[size_t(I)].At.X >= Bx0 && Pts[size_t(I)].At.X < Bx0 + 256.0 && Pts[size_t(I)].At.Z >= Bz0 && Pts[size_t(I)].At.Z < Bz0 + 256.0;
					if (!In) continue;
					RideMesh Piece;
					Plan->RoadPiece(W, First, Last, Piece);
					RoadTris += Tris(&Piece);
					for (size_t T = 0; T + 2 < Piece.Idx.size(); T += 3)
					{
						const uint32_t V = Piece.Idx[T];
						const float Cr = Piece.Col[V * 3], Cg = Piece.Col[V * 3 + 1], Cb = Piece.Col[V * 3 + 2];
						if (Cr > 0.3f && Cg > 0.2f && Cb < Cr * 0.7f) ++PaintTris;   // (yellow)
						else if (Cr > 0.3f && Cg > 0.3f && Cb > 0.3f) ++PaintTris;   // (white)
					}
				}
			}
			std::printf("  roads' pieces through it: %zu tris, %zu of them paint\n", RoadTris, PaintTris);
		}
	}
	// [towns stage 4] WORLD_RIDE_ROWS=lat,lon: the houses in the 512 m round there by the rows MarkRows finds
	// (alone, semis, terraces by length).
	if (const char* RowsAt = std::getenv("WORLD_RIDE_ROWS"))
	{
		double La = 0.0, Lo = 0.0;
		if (std::sscanf(RowsAt, "%lf,%lf", &La, &Lo) == 2)
		{
			const P2 C = Plan->Area.Roads.FrameOf().FromGeo(La, Lo);
			std::vector<std::shared_ptr<const std::vector<RidePlan::OutlinePiece>>> Hold;
			std::vector<const RidePlan::OutlinePiece*> Got;
			std::vector<CellId> Covered;
			Plan->OutlinesIn(C.X - 256.0, C.Z - 256.0, 512.0, Hold, Got, Covered);
			int Houses = 0, Alone = 0, Semis = 0, Terraced = 0, Longest = 0, LongAlone = 0, GapHist[4] = {};
			std::map<int, int> BySize;
			for (const RidePlan::OutlinePiece* P : Got)
			{
				if (!P->Main || P->B.More.empty() || int(P->B.More[0]) != 0) continue;
				++Houses;
				(P->RowSize <= 1 ? Alone : P->RowSize == 2 ? Semis : Terraced) += 1;
				Longest = std::max(Longest, P->RowSize);
				if (P->RowPos == 0) ++BySize[std::min(P->RowSize, 12)];
				if (P->RowSize <= 1 && std::fmax(P->B.W, P->B.D) >= 12.0 && std::fmax(P->B.W, P->B.D) > 2.5 * std::fmin(P->B.W, P->B.D)) ++LongAlone;
				if (P->RowSize <= 1)
				{
					// (how near its nearest other house's middle is, against their sizes)
					double Gap = 1e9;
					for (const RidePlan::OutlinePiece* Q : Got)
						if (Q != P && Q->Main && !Q->B.More.empty() && int(Q->B.More[0]) == 0)
							Gap = std::fmin(Gap, std::hypot(Q->B.X - P->B.X, Q->B.Z - P->B.Z) - 0.5 * (std::sqrt(P->B.W * P->B.D) + std::sqrt(Q->B.W * Q->B.D)));
					++GapHist[Gap < 0.0 ? 0 : Gap < 1.0 ? 1 : Gap < 3.0 ? 2 : 3];
				}
			}
			std::printf("  alone: %d long single outlines (drawn as terraces by length); centre gaps <0 %d, <1 m %d, <3 m %d, more %d\n", LongAlone, GapHist[0], GapHist[1], GapHist[2], GapHist[3]);
			std::printf("rows round %.5f,%.5f: %d houses: %d alone, %d semis, %d in terraces (longest %d); rows by size:", La, Lo, Houses, Alone, Semis, Terraced, Longest);
			for (const auto& Kv : BySize) std::printf(" %d:%d", Kv.first, Kv.second);
			std::printf("\n");
		}
	}
	// [build 150] WORLD_RIDE_PIECETIME=1: how long each road piece (64 knots) takes to make, the slowest listed.
	if (std::getenv("WORLD_RIDE_PIECETIME") != nullptr)
	{
		std::vector<std::pair<double, std::string>> Times;
		double Sum = 0.0, Check = 0.0;
		size_t TurfAll = 0, TrisAll = 0, KnotsAll = 0, RoadsAll = 0;
		for (const int W : LaidRoads(*Plan))
		{
			const std::vector<RoadPoint>& Pts = Plan->RoadOf(W);
			for (int First = 0; First < int(Pts.size()) - 1; First += 64)
			{
				const int Last = std::min(First + 64, int(Pts.size()) - 1);
				RideMesh Piece;
				const auto PieceT0 = std::chrono::steady_clock::now();
				Plan->RoadPiece(W, First, Last, Piece);
				const double PieceMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - PieceT0).count();
				Sum += PieceMs;
				for (size_t V = 0; V < Piece.Pos.size(); ++V) Check += double(Piece.Pos[V]) * double((V % 7) + 1);
				char Line[200];
				std::snprintf(Line, sizeof(Line), "road %d knots %d-%d at %.0f,%.0f: %zu tris, turf %zu verts", W, First, Last, Pts[size_t(First)].At.X, Pts[size_t(First)].At.Z, Piece.Idx.size() / 3, Piece.Turf ? Piece.Turf->Vertices() : size_t(0));
				TurfAll += Piece.Turf ? Piece.Turf->Vertices() : size_t(0); TrisAll += Piece.Idx.size() / 3;
				KnotsAll += size_t(Last - First); if (First == 0) ++RoadsAll;
				Times.emplace_back(PieceMs, Line);
			}
		}
		std::sort(Times.begin(), Times.end(), [](const std::pair<double, std::string>& A, const std::pair<double, std::string>& B) { return A.first > B.first; });
		std::printf("road pieces: %zu, %.0f ms in all (check %.3f), %zu tris, turf %zu verts, %zu roads, %zu knots\n", Times.size(), Sum, Check, TrisAll, TurfAll, RoadsAll, KnotsAll);

		for (size_t I = 0; I < Times.size() && I < 12; ++I) std::printf("  %.1f ms  %s\n", Times[I].first, Times[I].second.c_str());
		// (=2: then all of them again and again, for a profiler to sample)
		if (std::atoi(std::getenv("WORLD_RIDE_PIECETIME")) == 2)
			for (int Again = 0; Again < 1000; ++Again)
				for (const int W : LaidRoads(*Plan))
				{
					const std::vector<RoadPoint>& Pts = Plan->RoadOf(W);
					for (int First = 0; First < int(Pts.size()) - 1; First += 64)
					{
						RideMesh Piece;
						Plan->RoadPiece(W, First, std::min(First + 64, int(Pts.size()) - 1), Piece);
					}
				}
	}
	if (const char* Sect = std::getenv("WORLD_RIDE_SECTION"))
	{
		double Sx = 0.0, Sz = 0.0;
		if (std::sscanf(Sect, "%lf,%lf", &Sx, &Sz) == 2)
		{
			RideMesh Lay;
			Plan->LandTile(std::floor(Sx / 256.0) * 256.0, std::floor(Sz / 256.0) * 256.0, 256.0, 4, Lay);
			RidePlan::NearHit Hit;
			if (Plan->NearestOf(Sx, Sz, RidePlan::NearOpts(), Hit) && Hit.Index >= 0)
			{
				const std::vector<RoadPoint>& On = Plan->RoadOf(Hit.Which);
				const size_t K = std::min(size_t(Hit.Index), On.size() - 2);
				P2 Dir = On[K + 1].At - On[K].At;
				Dir = Dir * (1.0 / std::fmax(1e-9, Dir.Length()));
				const P2 Left(Dir.Z, -Dir.X);
				std::printf("Section across road %d (half %.1f, banked %d, parking %d, height %.2f):\n", Hit.Which, Hit.Half, Hit.Banked, int(On[size_t(Hit.Index)].Park), Hit.Height);
				for (double Across = -40.0; Across <= 40.0; Across += 2.0)
				{
					const P2 P = Hit.Foot + Left * Across;
					std::printf("  %+5.0f  ground %7.2f  land %7.2f\n", Across, Plan->Ground(P.X, P.Z), Plan->Land->Height(P.X, P.Z));
				}
			}
		}
	}
	// [build 149] WORLD_RIDE_GROWCHECK=lat,lon: the ride grown there (as the game grows it when a rider
	// roams near the edge of what was read), and how far its roads' heights moved from the old plan's,
	// for the roads already laid round that place (the game's pieces drawn before the growth).
	if (const char* GrowAt = std::getenv("WORLD_RIDE_GROWCHECK"))
	{
		double La = 0.0, Lo = 0.0;
		if (std::sscanf(GrowAt, "%lf,%lf", &La, &Lo) == 2)
		{
			const P2 C = Plan->Area.Roads.FrameOf().FromGeo(La, Lo);
			Rect Round;
			Round.X0 = C.X - 1500.0; Round.Z0 = C.Z - 1500.0; Round.X1 = C.X + 1500.0; Round.Z1 = C.Z + 1500.0;
			Plan->LayBlocks(Round);
			std::string Why;
			const std::shared_ptr<RidePlan> Grown = RidePlan::Grow(Cells, Heights, *Plan, C.X, C.Z, &Why);
			if (!Grown) std::printf("growcheck: not grown: %s\n", Why.c_str());
			else
			{
				int Roads = 0, Moved = 0, Points = 0, MovedPoints = 0;
				double Worst = 0.0;
				int WorstRoad = -1;
				for (const int W : Plan->RoadsNear(Round, false))
				{
					const std::vector<RoadPoint>& A = Plan->RoadOf(W);
					const std::vector<RoadPoint>& B = Grown->RoadOf(W);
					if (A.empty() || B.empty()) continue;
					++Roads;
					bool Any = A.size() != B.size();
					for (size_t K = 0; K < std::min(A.size(), B.size()); ++K)
					{
						++Points;
						const double D = std::fabs(A[K].Height - B[K].Height) + A[K].At.DistanceTo(B[K].At);
						if (D > 0.03) { Any = true; ++MovedPoints; }
						if (D > Worst) { Worst = D; WorstRoad = W; }
					}
					Moved += Any ? 1 : 0;
				}
				std::printf("growcheck: %zu cells to %zu; %d roads laid in both, %d moved (%d of %d points by over 3 cm; worst %.2f m on road %d), %zu redrawn by the game's rule\n",
					Plan->Area.Cells.size(), Grown->Area.Cells.size(), Roads, Moved, MovedPoints, Points, Worst, WorstRoad, Grown->RedrawRoads.size());
			}
		}
	}
	// [build 149] WORLD_RIDE_COVER=lat,lon,R: the land over the laid roads within R m of a place, at the finest
	// level (256 m squares, 4 m cells) and the middle one (1 km, 8 m): every road point whose land, as its
	// square's mesh draws it, stands over the road's surface (beenster, build 148: the road in slabs with
	// the ground between them, at Brierley Green).
	if (const char* Cover = std::getenv("WORLD_RIDE_COVER"))
	{
		double La = 0.0, Lo = 0.0, Reach = 150.0;
		if (std::sscanf(Cover, "%lf,%lf,%lf", &La, &Lo, &Reach) >= 2)
		{
			const P2 C = Plan->Area.Roads.FrameOf().FromGeo(La, Lo);
			Rect Round;
			Round.X0 = C.X - Reach - 300.0; Round.Z0 = C.Z - Reach - 300.0; Round.X1 = C.X + Reach + 300.0; Round.Z1 = C.Z + Reach + 300.0;
			Plan->LayBlocks(Round);
			for (int Level = 0; Level < 2; ++Level)
			{
				const double Size = Level == 0 ? 256.0 : 1024.0;
				const int Across = Level == 0 ? 64 : 128, N = Across + 1;
				std::map<std::pair<long long, long long>, std::shared_ptr<RideMesh>> Made;
				const auto LandAt = [&](double X, double Z)
				{
					const long long Sx = (long long)std::floor(X / Size), Sz = (long long)std::floor(Z / Size);
					std::shared_ptr<RideMesh>& M = Made[{Sx, Sz}];
					if (!M) { M = std::make_shared<RideMesh>(); Plan->LandTile(double(Sx) * Size, double(Sz) * Size, Size, Across, *M); }
					if (M->Vertices() < size_t(N) * N) return std::nan("");
					const double Step = Size / Across, U = (X - double(Sx) * Size) / Step, V = (Z - double(Sz) * Size) / Step;
					const int I = std::min(int(U), Across - 1), J = std::min(int(V), Across - 1);
					const double Tu = U - I, Tv = V - J;
					const auto Y = [&](int Ii, int Jj) { return double(M->Pos[(size_t(Jj) * N + Ii) * 3 + 1]); };
					const double A = Y(I, J), B = Y(I + 1, J), Cc = Y(I, J + 1), D = Y(I + 1, J + 1);
					return Tu + Tv <= 1.0 ? A + (B - A) * Tu + (Cc - A) * Tv : D + (Cc - D) * (1.0 - Tu) + (B - D) * (1.0 - Tv);
				};
				int Points = 0, Over = 0;
				double Worst = 0.0;
				P2 WorstAt;
				for (const int W : Plan->RoadsNear(Round, false))
				{
					const std::vector<RoadPoint>& Pts = Plan->RoadOf(W);
					for (size_t K = 0; K + 1 < Pts.size(); ++K)
					{
						const P2 Dir0 = Pts[K + 1].At - Pts[K].At;
						const double Len = Dir0.Length();
						if (Len < 1e-6) continue;
						const P2 Side(Dir0.Z / Len, -Dir0.X / Len);
						for (double T = 0.0; T < 1.0; T += 0.25)
						{
							const P2 P = Pts[K].At + Dir0 * T;
							if (P.DistanceTo(C) > Reach || Pts[K].Bridge || Pts[K].Tunnel) continue;
							const double Road = Pts[K].Height + (Pts[K + 1].Height - Pts[K].Height) * T;
							for (double Aside : {-0.7, 0.0, 0.7})
							{
								const P2 Q = P + Side * (Aside * Pts[K].Half);
								const double L = LandAt(Q.X, Q.Z);
								if (std::isnan(L)) continue;
								++Points;
								if (L > Road + 0.08) { ++Over; if (L - Road > Worst) { Worst = L - Road; WorstAt = Q; } }
							}
						}
					}
				}
				// (every road with a point within 12 m of the worst spot: which, how far, its height there)
				if (Worst > 0.0)
					for (const int W : Plan->RoadsNear(Round, false))
					{
						const std::vector<RoadPoint>& Pts = Plan->RoadOf(W);
						for (size_t K = 0; K < Pts.size(); ++K)
							if (Pts[K].At.DistanceTo(WorstAt) < 12.0)
							{
								std::printf("  near the worst: road %d point %zu of %zu, %.1f m off, height %.2f%s%s\n", W, K, Pts.size(), Pts[K].At.DistanceTo(WorstAt), Pts[K].Height,
									Pts[K].Bridge ? " bridge" : "", Pts[K].Tunnel ? " tunnel" : "");
								for (size_t Q = 0; Q < Pts.size(); ++Q)
									if (Pts[Q].At.DistanceTo(WorstAt) < 30.0) std::printf("      %zu: %.1f, %.1f along %.1f height %.2f ground %.2f land %.2f half %.1f\n", Q, Pts[Q].At.X - WorstAt.X, Pts[Q].At.Z - WorstAt.Z, Pts[Q].Along, Pts[Q].Height,
										Plan->Ground(Pts[Q].At.X, Pts[Q].At.Z), Plan->Land->Height(Pts[Q].At.X, Pts[Q].At.Z), Pts[Q].Half);
								break;
							}
					}
				const Geo G = Plan->Area.Roads.FrameOf().ToGeo(WorstAt.X, WorstAt.Z);
				std::printf("cover, %s level: %d of %d road points under the land (worst %.2f m at %.5f, %.5f)\n", Level == 0 ? "finest" : "middle", Over, Points, Worst, G.Lat, G.Lon);
			}
		}
	}
	// [junction check, build 169 feedback] (beenster at Kirkstone Pass, 169: "some odd crunched up junctions": road
	// meshes folded over, torn edges, a grass hole in the middle.) WORLD_RIDE_JCHECK=1: every junction of the map
	// (three roads or more) within 60 m of the ride's road, its roads laid round it and drawn, measured within
	// 25 m: tarmac folded back on itself (a strip's triangles wound backwards, m2), tarmac over tarmac at another
	// height (steps over 8 cm, m2), tarmac standing steeper than 45 degrees over 5 cm (spikes, how many), the map's line of each road into it
	// not under any surface (holes, m), the land drawn through the tarmac (m2) and verge grass laid over the
	// tarmac (m2). WORLD_RIDE_JCHECK_DUMP=prefix: the worst few's meshes as WORLD_RIDE_MESH writes them.
	// [smooth junctions stage 2] WORLD_RIDE_JINDEX=lat,lon,r: the map tidied into whole junctions round a place: how many
	// of each kind, and how many map points went into them; WORLD_RIDE_JINDEX_DUMP=file: the raw map and the tidied
	// junctions there, for the sheets (jindex_sheet.py).
	if (const char* Jx = std::getenv("WORLD_RIDE_JINDEX"))
	{
		double La = 0.0, Lo = 0.0, Rr = 0.0;
		if (std::sscanf(Jx, "%lf,%lf,%lf", &La, &Lo, &Rr) == 3)
		{
			const Region& G = Plan->Area.Roads;
			const P2 Cn = G.FrameOf().FromGeo(La, Lo);
			std::map<std::string, int> Count;
			int Points = 0, Places = 0, Merged = 0;
			std::string Dump;
			char Buf[256];
			for (int N = 0; N < int(G.Nodes.size()); ++N)
			{
				if (G.Nodes[size_t(N)].DistanceTo(Cn) > Rr) continue;
				if (G.Adjacent[size_t(N)].size() >= 3) ++Points;
				std::snprintf(Buf, sizeof(Buf), "N %.1f %.1f %zu\n", G.Nodes[size_t(N)].X - Cn.X, G.Nodes[size_t(N)].Z - Cn.Z, G.Adjacent[size_t(N)].size());
				Dump += Buf;
			}
			for (int E = 0; E < int(G.Edges.size()); ++E)
			{
				const RoadEdge& Ed = G.Edges[size_t(E)];
				if (G.Nodes[size_t(Ed.A)].DistanceTo(Cn) > Rr + 100.0 && G.Nodes[size_t(Ed.B)].DistanceTo(Cn) > Rr + 100.0) continue;
				const RoadExtra* X = G.ExtraOf(E);
				Dump += "E " + G.ClassOf(E) + (X != nullptr && !X->Half.empty() ? " dual" : " single");
				for (const P2& P : Ed.Line) { std::snprintf(Buf, sizeof(Buf), " %.1f %.1f", P.X - Cn.X, P.Z - Cn.Z); Dump += Buf; }
				Dump += "\n";
			}
			for (const RidePlan::JunctionPlace& J : Plan->JunctionPlaces)
			{
				if (J.At.DistanceTo(Cn) > Rr) continue;
				++Places;
				Merged += J.Nodes.size() > 1 ? 1 : 0;
				++Count[RidePlan::JunctionKindName(J.Kind)];
				std::snprintf(Buf, sizeof(Buf), "J %s %.1f %.1f %.1f %zu %d %d%s%s%s", RidePlan::JunctionKindName(J.Kind), J.At.X - Cn.X, J.At.Z - Cn.Z, J.Span, J.Nodes.size(), J.Roads, int(J.Arms.size()),
					J.Dual ? " dual" : "", J.Lights ? " lights" : "", J.Unpaved ? " unpaved" : "");
				Dump += Buf;
				for (const RidePlan::JunctionArm& A : J.Arms)
				{
					const P2 Fr = G.Nodes[size_t(A.Node)];
					std::snprintf(Buf, sizeof(Buf), " | %.1f %.1f %.2f %.2f %d %d", Fr.X - Cn.X, Fr.Z - Cn.Z, A.Away.X, A.Away.Z, A.Through ? 1 : 0, A.Pair);
					Dump += Buf;
				}
				Dump += "\n";
			}
			std::printf("jindex: %d map junction points within %.0f m -> %d junctions (%d of them merged from several points)\n", Points, Rr, Places, Merged);
			for (const auto& Kc : Count) std::printf("jindex kind %s: %d\n", Kc.first.c_str(), Kc.second);
			if (const char* Df = std::getenv("WORLD_RIDE_JINDEX_DUMP")) Files::Write(Df, Dump);
		}
	}
	if (const char* RulesOut = std::getenv("WORLD_RIDE_RULES")) RulesDump(*Plan, RulesOut);   // [road rulebook stage 2]
	if (std::getenv("WORLD_RIDE_JCHECK") != nullptr)
	{
		const Region& G = Plan->Area.Roads;
		std::set<int> OnRide;
		for (const auto& St : Plan->MadeSteps) OnRide.insert(St.Edge);
		// [smooth junctions stage 1] (and each junction's kind, and the robot ride through every turn it allows: metres
		// off any surface, the worst kink under a wheel (m), the worst up/down pull at the turn's speed (m/s2))
		struct Fault
		{
			int Node = -1; double Fold = 0, Step = 0, Spike = 0, Hole = 0, Land = 0, Grass = 0, Extra = 0;
			std::string Type; int Turns = 0, BadTurns = 0; double Off = 0, Jolt = 0, Pull = 0;
			double Over = 0;   // (tarmac over tarmac 5 mm to 3 cm apart: two surfaces where there should be one, flickering far off, m2)
			// (the plan's standard: nothing folded, stepped, doubled, spiked, holed or grassed over, and every turn rides clean)
			bool Meets() const { return Fold <= 0.1 && Step <= 0.5 && Over <= 1.0 && Spike < 0.5 && Hole <= 0.5 && Land <= 0.5 && Grass <= 0.5 && BadTurns == 0; }
			double Score() const { return Fold + Step + Spike + Hole * 3.0 + Land + Grass + BadTurns * 2.0; }
		};
		std::map<std::pair<int, int>, RideMesh> PiecesMade;
		std::deque<std::pair<int, int>> PiecesOrder;
		std::vector<Fault> All;
		// (WORLD_RIDE_JCHECK_AT=lat,lon,r: the junctions within r m of a place instead, as a teleport there lays them)
		double AtLa = 0.0, AtLo = 0.0, AtR = 0.0;
		P2 AtC;
		const bool AtPlace = std::getenv("WORLD_RIDE_JCHECK_AT") != nullptr && std::sscanf(std::getenv("WORLD_RIDE_JCHECK_AT"), "%lf,%lf,%lf", &AtLa, &AtLo, &AtR) == 3;
		if (AtPlace) AtC = Plan->Area.Roads.FrameOf().FromGeo(AtLa, AtLo);
		const auto Near = [&](const P2& Pn) { if (AtPlace) return Pn.DistanceTo(AtC) < AtR; RidePlan::NearOpts O; O.MainOnly = true; RidePlan::NearHit H; return Plan->NearestOf(Pn.X, Pn.Z, O, H) && H.Dist < 60.0; };
		const auto Colour = [](const float* Cv, float Rv, float Gv, float Bv) { return std::fabs(Cv[0] - Rv) < 0.004f && std::fabs(Cv[1] - Gv) < 0.004f && std::fabs(Cv[2] - Bv) < 0.004f; };
		const double Reach = 25.0, Cell = 0.25;
		const int JCells = int(2.0 * Reach / Cell);
		std::string DumpPrefix = std::getenv("WORLD_RIDE_JCHECK_DUMP") ? std::getenv("WORLD_RIDE_JCHECK_DUMP") : "";
		// (WORLD_RIDE_JCHECK_NODE=a,b,c: only those, each with its workings)
		std::vector<int> OnlyNodes;
		if (const char* On = std::getenv("WORLD_RIDE_JCHECK_NODE"))
			for (const char* Q = On; *Q != 0;) { OnlyNodes.push_back(std::atoi(Q)); while (*Q != 0 && *Q != ',') ++Q; if (*Q == ',') ++Q; }
		const int Only = OnlyNodes.empty() ? -1 : OnlyNodes.front();
		std::map<int, std::string> Dumps;
		for (int Nd = 0; Nd < int(G.Nodes.size()); ++Nd)
		{
			if (Only >= 0 && std::find(OnlyNodes.begin(), OnlyNodes.end(), Nd) == OnlyNodes.end()) continue;
			if (G.Adjacent[size_t(Nd)].size() < 3 || !Near(G.Nodes[size_t(Nd)])) continue;
			const P2 C = G.Nodes[size_t(Nd)];
			Rect Box{C.X - 60.0, C.Z - 60.0, C.X + 60.0, C.Z + 60.0};
			Plan->LayBlocks(Box);
			// (its roads: each laid, not a track, setts or gravel, no bridge or tunnel near it, as the junctions the game
			// draws; a junction with a road not laid at all (a path the game leaves out) is measured on the rest)
			// ([smooth junctions stage 1] gravel, track and setts junctions measured too, their own surface the cover)
			bool Skip = false, Unpaved = false;
			int Laid = 0;
			for (int E : G.Adjacent[size_t(Nd)])
			{
				const RidePlan::SideRoad* Sd = Plan->SideOf(E + 1);
				if (Sd == nullptr && OnRide.count(E) == 0) continue;
				if (Sd != nullptr && (Sd->Track || Sd->Gravel || Sd->Setts)) Unpaved = true;
				++Laid;
			}
			if (Laid < 2) continue;
			Rect Round{C.X - Reach - 20.0, C.Z - Reach - 20.0, C.X + Reach + 20.0, C.Z + Reach + 20.0};
			const std::vector<int> Roads = Plan->RoadsNear(Round, false);
			for (int W : Roads)
				for (const RoadPoint& P : Plan->RoadOf(W))
					if ((P.Bridge || P.Tunnel) && P.At.DistanceTo(C) < Reach + 10.0) Skip = true;
			if (Skip) continue;
			// (WORLD_RIDE_JCHECK_NODE: its roads' points within 30 m, as laid, with the land there)
			if (Only >= 0)
				for (int W : Roads)
				{
					const RidePlan::SideRoad* Sd = W > 0 ? Plan->SideOf(W) : nullptr;
					std::printf("jroad %d edge %d%s%s:", W, Sd ? Sd->Edge : -1, Sd && Sd->Mouths[0].Is ? " mouth0" : "", Sd && Sd->Mouths[1].Is ? " mouth1" : "");
					const std::vector<RoadPoint>& Pts = Plan->RoadOf(W);
					for (size_t I = 0; I < Pts.size(); ++I)
						if (Pts[I].At.DistanceTo(C) < 30.0)
							std::printf(" [%zu %.1f,%.1f y%.2f land%.2f%s]", I, Pts[I].At.X - C.X, Pts[I].At.Z - C.Z, Pts[I].Height, Plan->Land ? Plan->Land->Height(Pts[I].At.X, Pts[I].At.Z) : -1.0, Pts[I].Bridge ? " B" : "");
					std::printf("\n");
				}
			// (the tarmac's heights in each cell, and how many triangles of each kind cover it)
			std::vector<float> Lo(size_t(JCells) * JCells, 1e9f), Hi(size_t(JCells) * JCells, -1e9f), Grass(size_t(JCells) * JCells, -1e9f), Any(size_t(JCells) * JCells, -1e9f);
			std::vector<char> Back(size_t(JCells) * JCells, 0), Fore(size_t(JCells) * JCells, 0);
			std::vector<char> Rough(size_t(JCells) * JCells, 0);   // ([smooth junctions stage 1] gravel there: bumpy on purpose)
			std::vector<char> Painted(size_t(JCells) * JCells, 0);   // ([3b] a line painted there)
			Fault F;
			F.Node = Nd;
			std::string Dump;
			char Buf[160];
			// ([smooth junctions stage 4] a road inside a junction built whole: that junction's piece, drawn with its owner's end,
			// which may be across a roundabout from here)
			std::vector<int> Owners;
			for (int W : Roads)
			{
				const auto It = Plan->WholeInside.find(W);
				if (It == Plan->WholeInside.end() || !Plan->WholeOf[size_t(It->second)].Ok) continue;
				const int Ow = Plan->WholeOf[size_t(It->second)].Owner;
				if (std::find(Owners.begin(), Owners.end(), Ow) == Owners.end()) Owners.push_back(Ow);
			}
			std::vector<int> Drawn = Roads;
			for (int Ow : Owners) if (std::find(Roads.begin(), Roads.end(), Ow) == Roads.end()) Drawn.push_back(Ow);
			for (int W : Drawn)
			{
				const std::vector<RoadPoint>& Pts = Plan->RoadOf(W);
				const bool Owner = std::find(Owners.begin(), Owners.end(), W) != Owners.end();
				for (int First = 0; First < int(Pts.size()) - 1; First += 64)
				{
					const int Last = std::min(First + 64, int(Pts.size()) - 1);
					bool Close = Owner;
					for (int I = First; I <= Last && !Close; ++I) Close = Pts[size_t(I)].At.DistanceTo(C) < Reach + 20.0;
					if (!Close) continue;
					// (one piece lies by many junctions: made once, the last few hundred kept)
					const std::pair<int, int> PieceId(W, First);
					auto MadeIt = PiecesMade.find(PieceId);
					if (MadeIt == PiecesMade.end())
					{
						if (PiecesMade.size() > 500) { PiecesMade.erase(PiecesOrder.front()); PiecesOrder.pop_front(); }
						MadeIt = PiecesMade.emplace(PieceId, RideMesh()).first;
						PiecesOrder.push_back(PieceId);
						Plan->RoadPiece(W, First, Last, MadeIt->second);
					}
					RideMesh M = MadeIt->second;
					// (which way round the piece's own strips are wound: most of its tarmac's area)
					double Wound = 0.0;
					std::vector<double> Signed(M.Idx.size() / 3, 0.0);
					for (size_t T = 0; T + 2 < M.Idx.size(); T += 3)
					{
						const float* A = &M.Pos[size_t(M.Idx[T]) * 3], * B = &M.Pos[size_t(M.Idx[T + 1]) * 3], * Cc = &M.Pos[size_t(M.Idx[T + 2]) * 3];
						Signed[T / 3] = 0.5 * (double(B[0] - A[0]) * double(Cc[2] - A[2]) - double(B[2] - A[2]) * double(Cc[0] - A[0]));
						if (Colour(&M.Col[size_t(M.Idx[T]) * 3], 0.022f, 0.022f, 0.025f)) Wound += Signed[T / 3];
					}
					for (size_t T = 0; T + 2 < M.Idx.size(); T += 3)
					{
						const float* Cl = &M.Col[size_t(M.Idx[T]) * 3];
						// ([smooth junctions stage 5c] the fade from a mouth's tarmac into a gravel track, its colours between the two: cover,
						// not a hole the robot rode off into on every track turn)
						const float Fade = (Cl[0] - 0.022f) / (0.095f - 0.022f);
						const bool Faded = Fade > 0.0f && Fade < 1.0f && std::fabs(Cl[1] - (0.022f + Fade * 0.066f)) < 0.004f && std::fabs(Cl[2] - (0.025f + Fade * 0.045f)) < 0.004f
							&& !Colour(Cl, 0.038f, 0.037f, 0.036f);   // (not an old patch's grey, which lies on top on purpose)
						const bool Tar = Faded || Colour(Cl, 0.022f, 0.022f, 0.025f) || Colour(Cl, 0.010f, 0.010f, 0.011f) || Colour(Cl, 0.06f, 0.062f, 0.085f)
							|| Colour(Cl, 0.095f, 0.088f, 0.07f) || Colour(Cl, 0.09f, 0.095f, 0.11f)   // ([smooth junctions stage 1] gravel and setts are its cover too)
							|| Colour(Cl, 0.83f, 0.83f, 0.75f) || Colour(Cl, 0.78f, 0.52f, 0.03f);   // ([3b] and the lines painted in it: without them the robot read holes under every line and knocked on the grid)
						const bool Grit = Colour(Cl, 0.095f, 0.088f, 0.07f);
						const bool Paint = Colour(Cl, 0.83f, 0.83f, 0.75f) || Colour(Cl, 0.78f, 0.52f, 0.03f);
						const bool Gr = Colour(Cl, 0.10f, 0.16f, 0.03f) || Colour(Cl, 0.072f, 0.078f, 0.045f);
						double X[3], Y[3], Z[3];
						bool In = false;
						for (int K = 0; K < 3; ++K)
						{
							const uint32_t V = M.Idx[T + size_t(K)];
							X[K] = M.OriginX + M.Pos[V * 3] - C.X; Y[K] = M.Pos[V * 3 + 1]; Z[K] = M.OriginZ + M.Pos[V * 3 + 2] - C.Z;
							In = In || std::hypot(X[K], Z[K]) < Reach + 3.0;
						}
						if (!In) continue;
						if (!DumpPrefix.empty())
							for (int K = 0; K < 3; ++K)
							{
								const uint32_t V = M.Idx[T + size_t(K)];
								std::snprintf(Buf, sizeof(Buf), "%.3f %.3f %.3f %.3f %.3f %.3f %d\n", X[K], Z[K], Y[K], double(M.Col[V * 3]), double(M.Col[V * 3 + 1]), double(M.Col[V * 3 + 2]), W);
								Dump += Buf;
							}
						const double Area = std::fabs(Signed[T / 3]);
						if (Area < 1e-6) continue;
						const bool Reversed = Tar && Signed[T / 3] * Wound < 0.0 && std::fabs(Wound) > 1.0;
						// (steepness: the plane's rise per metre)
						const double Ax = X[1] - X[0], Az = Z[1] - Z[0], Ay = Y[1] - Y[0], Bx = X[2] - X[0], Bz = Z[2] - Z[0], By = Y[2] - Y[0];
						const double Nx = Ay * Bz - Az * By, Ny = Az * Bx - Ax * Bz, Nz = Ax * By - Ay * Bx;
						const double Slope = std::hypot(Nx, Nz) / std::fmax(1e-9, std::fabs(Ny));
						const double Mx = (X[0] + X[1] + X[2]) / 3.0, Mz = (Z[0] + Z[1] + Z[2]) / 3.0;
						// ([smooth junctions stage 7] and standing over 8 cm (a step's height) across its narrowest: a sliver a few cm wide along a run of points
						// (a mouth's stub) read steep from its tilt alone, flat along its length, unseen; a real wall is a step anyway)
						const double Longest = std::sqrt(std::max({Ax * Ax + Az * Az, Bx * Bx + Bz * Bz, (Bx - Ax) * (Bx - Ax) + (Bz - Az) * (Bz - Az)}));
						const double Narrow = 2.0 * Area / std::fmax(1e-9, Longest);
						if (Tar && std::hypot(Mx, Mz) < Reach && Slope > 1.0 && std::max({Y[0], Y[1], Y[2]}) - std::min({Y[0], Y[1], Y[2]}) > 0.05 && (std::getenv("JSPIKE_OLD") || Slope * Narrow > 0.08))
						{
							F.Spike += 1.0;
							if (Only >= 0 && F.Spike < 1.5) std::printf("jspike round %.2f %.2f\n", C.X, C.Z);
							if (Only >= 0) std::printf("jspike road %d [%.3f %.3f %.3f]: (%.2f %.2f %.3f) (%.2f %.2f %.3f) (%.2f %.2f %.3f)\n", W, double(M.Col[size_t(M.Idx[T]) * 3]), double(M.Col[size_t(M.Idx[T]) * 3 + 1]), double(M.Col[size_t(M.Idx[T]) * 3 + 2]), X[0], Z[0], Y[0], X[1], Z[1], Y[1], X[2], Z[2], Y[2]);
						}
						// (its cells)
						const double Tx0 = std::min({X[0], X[1], X[2]}), X1 = std::max({X[0], X[1], X[2]}), Tz0 = std::min({Z[0], Z[1], Z[2]}), Z1 = std::max({Z[0], Z[1], Z[2]});
						for (int Cz = std::max(0, int((Tz0 + Reach) / Cell)); Cz <= std::min(JCells - 1, int((Z1 + Reach) / Cell)); ++Cz)
							for (int Cx = std::max(0, int((Tx0 + Reach) / Cell)); Cx <= std::min(JCells - 1, int((X1 + Reach) / Cell)); ++Cx)
							{
								const double Px = -Reach + (Cx + 0.5) * Cell, Pz = -Reach + (Cz + 0.5) * Cell;
								const double D = (X[1] - X[0]) * (Z[2] - Z[0]) - (X[2] - X[0]) * (Z[1] - Z[0]);
								const double W0 = ((X[1] - Px) * (Z[2] - Pz) - (X[2] - Px) * (Z[1] - Pz)) / D;
								const double W1 = ((X[2] - Px) * (Z[0] - Pz) - (X[0] - Px) * (Z[2] - Pz)) / D;
								const double W2 = 1.0 - W0 - W1;
								if (W0 < 0.0 || W1 < 0.0 || W2 < 0.0) continue;
								const float H = float(W0 * Y[0] + W1 * Y[1] + W2 * Y[2]);
								const size_t K = size_t(Cz) * JCells + Cx;
								Any[K] = std::max(Any[K], H);
								if (Gr) Grass[K] = std::max(Grass[K], H);
								if (!Tar) continue;
								Lo[K] = std::min(Lo[K], H); Hi[K] = std::max(Hi[K], H);
								if (Grit) Rough[K] = 1;
								if (Paint) Painted[K] = 1;   // (a line lies a few mm on its road: not doubled tarmac)
								if (Reversed) Back[K] = 1;
								else Fore[K] = 1;
							}
					}
				}
			}
			const double A1 = Cell * Cell;
			for (int Cz = 0; Cz < JCells; ++Cz)
				for (int Cx = 0; Cx < JCells; ++Cx)
				{
					const size_t K = size_t(Cz) * JCells + Cx;
					const double Px = -Reach + (Cx + 0.5) * Cell, Pz = -Reach + (Cz + 0.5) * Cell;
					if (std::hypot(Px, Pz) > Reach || Hi[K] < -1e8f) continue;
					if (Back[K] && !Fore[K]) F.Fold += A1;   // (only the backwards tarmac there: the game culls it, a hole)
					if (Hi[K] - Lo[K] > 0.08f) { F.Step += A1; if (Only >= 0 && std::getenv("JSTEP")) std::printf("jstep at %.1f, %.1f: %.3f to %.3f\n", Px, Pz, double(Lo[K]), double(Hi[K])); }
					else if (Hi[K] - Lo[K] > 0.005f && Hi[K] - Lo[K] < 0.03f && !Rough[K] && !Painted[K]) F.Over += A1;
					if (Grass[K] > Hi[K] + 0.005f) { F.Grass += A1; if (Only >= 0 && std::getenv("JGRASS") && (Cx + Cz) % 4 == 0) std::printf("jgrass at %.1f, %.1f: grass %.3f over tarmac %.3f\n", Px, Pz, double(Grass[K]), double(Hi[K])); }
					if ((Cx + Cz) % 2 == 0)
					{
						const double L = Plan->LandDrawnAt(C.X + Px, C.Z + Pz);
						if (!std::isnan(L) && L > Hi[K] + 0.03)
						{
							F.Land += 2.0 * A1;
							if (Only >= 0 && (F.Land < 0.6 || std::getenv("JLAND"))) std::printf("jland at %.1f, %.1f: land %.3f over tarmac %.3f\n", Px, Pz, L, double(Hi[K]));
						}
					}
				}
			// ([smooth junctions stage 7] tarmac where no road is: further than 4 m beyond every laid road's edge (a corner's
			// curve stays within 3), an island filled in; every third cell each way)
			{
				struct Seg { double Ax, Az, Bx, Bz, Half; };
				std::vector<Seg> Segs;
				for (int W : Roads)
				{
					const std::vector<RoadPoint>& Pts = Plan->RoadOf(W);
					for (size_t I = 1; I < Pts.size(); ++I)
						if (Pts[I].At.DistanceTo(C) < Reach + 40.0 || Pts[I - 1].At.DistanceTo(C) < Reach + 40.0)
							Segs.push_back({Pts[I - 1].At.X - C.X, Pts[I - 1].At.Z - C.Z, Pts[I].At.X - C.X, Pts[I].At.Z - C.Z, std::fmax(Pts[I - 1].Half, Pts[I].Half)});
				}
				const double Allow = 4.0;
				for (int Cz = 1; Cz < JCells; Cz += 3)
					for (int Cx = 1; Cx < JCells; Cx += 3)
					{
						const size_t K = size_t(Cz) * JCells + Cx;
						const double Px = -Reach + (Cx + 0.5) * Cell, Pz = -Reach + (Cz + 0.5) * Cell;
						if (std::hypot(Px, Pz) > Reach || Hi[K] < -1e8f || Rough[K]) continue;
						if (Plan->InCarPark(C.X + Px, C.Z + Pz) || Plan->OnForecourt(C.X + Px, C.Z + Pz)) continue;   // (their own tarmac)
						bool Close = false;
						for (const Seg& Sg : Segs)
						{
							const double Dx = Sg.Bx - Sg.Ax, Dz = Sg.Bz - Sg.Az, L2 = Dx * Dx + Dz * Dz;
							const double T = L2 > 1e-9 ? std::clamp(((Px - Sg.Ax) * Dx + (Pz - Sg.Az) * Dz) / L2, 0.0, 1.0) : 0.0;
							if (std::hypot(Px - Sg.Ax - T * Dx, Pz - Sg.Az - T * Dz) <= Sg.Half + Allow) { Close = true; break; }
						}
						if (!Close) { F.Extra += 9.0 * Cell * Cell; if (Only >= 0 && std::getenv("JEXTRA")) std::printf("jextra at %.1f, %.1f\n", Px, Pz); }
					}
			}
			// ([smooth junctions stage 5c] along a laid side road's own line, as a rider follows it, not the map's:
			// a sharp map corner near the junction the laying rounds off read as riding off the road, Whaley Bridge)
			const auto LaidFrom = [&](int E)
			{
				std::vector<P2> L = G.LineFrom(E, Nd);
				const RidePlan::SideRoad* Sr = Plan->SideOf(E + 1);
				if (Sr == nullptr || Sr->Pts.size() < 2 || std::getenv("WORLD_RIDE_MAPLINE") != nullptr) return L;
				// ([smooth junctions] a whole ring's own edges: the ring is drawn to its map line's shape, and the side
				// road laid along that edge, cutting across the island, is hidden under it: Whitby)
				{
					const int Rg = Plan->RingAt(Nd);
					const auto It = Rg >= 0 ? Plan->WholeRingOf.find(Rg) : Plan->WholeRingOf.end();
					if (It != Plan->WholeRingOf.end() && Plan->WholeOf[size_t(It->second)].Ok)
					{
						const std::vector<int>& Es = Plan->RoadRings[size_t(Rg)].Edges;
						if (std::find(Es.begin(), Es.end(), E) != Es.end()) return L;
					}
				}
				std::vector<P2> Own;
				for (const RoadPoint& Rp : Sr->Pts) Own.push_back(Rp.At);
				if (Own.back().DistanceTo(C) < Own.front().DistanceTo(C)) std::reverse(Own.begin(), Own.end());
				return Own.front().DistanceTo(C) < 16.0 ? Own : L;
			};
			// (each laid road's line, 1 m to 12 m out of the junction, under some surface)
			for (int E : G.Adjacent[size_t(Nd)])
			{
				if (Plan->SideOf(E + 1) == nullptr && OnRide.count(E) == 0) continue;
				const std::vector<P2> Line = LaidFrom(E);
				double Gone = 0.0;
				for (size_t I = 1; I < Line.size() && Gone < 12.0; ++I)
				{
					const double Seg = Line[I].DistanceTo(Line[I - 1]);
					for (double S = 0.0; S < Seg && Gone + S < 12.0; S += 0.5)
					{
						if (Gone + S < 1.0) continue;
						const P2 P = Line[I - 1] + (Line[I] - Line[I - 1]) * (S / std::fmax(Seg, 1e-9)) - C;
						bool Covered = false;
						for (int Dz = -2; Dz <= 2 && !Covered; ++Dz)
							for (int Dx = -2; Dx <= 2 && !Covered; ++Dx)
							{
								const int Cx = int((P.X + Reach) / Cell) + Dx, Cz = int((P.Z + Reach) / Cell) + Dz;
								if (Cx < 0 || Cz < 0 || Cx >= JCells || Cz >= JCells) continue;
								Covered = Hi[size_t(Cz) * JCells + Cx] > -1e8f;
							}
						if (!Covered) F.Hole += 0.5;
					}
					Gone += Seg;
				}
			}
			// [smooth junctions stage 1] Its kind: a ring or mini roundabout, on a dual carriageway, one of a cluster of
			// junctions (another within 15 m), at lights, where gravel or setts meet, five roads or more, crossroads, a
			// fork (two roads under 50 degrees apart) or a T.
			{
				const int Ring = Plan->RingAt(Nd);
				bool Mini = Ring >= 0 && Plan->RoadRings[size_t(Ring)].Mini, Dual = false, Lights = false, Cluster = false;
				for (const MappedPoint& Mp : G.RoadPoints)
				{
					if (Mp.At.DistanceTo(C) > 20.0) continue;
					if (Mp.Kind == "mini_roundabout" && Mp.At.DistanceTo(C) < 12.0) Mini = true;
					if (Mp.Kind == "traffic_signals") Lights = true;
				}
				for (int E : G.Adjacent[size_t(Nd)])
					if (const RoadExtra* X = G.ExtraOf(E)) Dual = Dual || !X->Half.empty();
				for (int E : G.Adjacent[size_t(Nd)])
				{
					const RoadEdge& Ed = G.Edges[size_t(E)];
					const int Other = Ed.A == Nd ? Ed.B : Ed.A;
					if (Ed.Length < 15.0 && G.Adjacent[size_t(Other)].size() >= 3) Cluster = true;
				}
				double Tightest = 10.0;
				std::vector<P2> Heads;
				for (int E : G.Adjacent[size_t(Nd)])
				{
					const std::vector<P2> L = G.LineFrom(E, Nd);
					P2 Far = L.back();
					double Gone = 0.0;
					for (size_t I = 1; I < L.size(); ++I) { Gone += L[I].DistanceTo(L[I - 1]); if (Gone >= 10.0) { Far = L[I]; break; } }
					const double Dl = std::fmax(1e-6, Far.DistanceTo(C));
					Heads.push_back(P2{(Far.X - C.X) / Dl, (Far.Z - C.Z) / Dl});
				}
				for (size_t I = 0; I < Heads.size(); ++I)
					for (size_t J = I + 1; J < Heads.size(); ++J)
						Tightest = std::fmin(Tightest, std::acos(std::fmax(-1.0, std::fmin(1.0, Heads[I].X * Heads[J].X + Heads[I].Z * Heads[J].Z))));
				const size_t N = G.Adjacent[size_t(Nd)].size();
				F.Type = Mini ? "mini" : Ring >= 0 ? (Plan->RoadRings[size_t(Ring)].Circle ? "ring" : "ringmap") : Dual ? "dual" : Cluster ? "cluster" : Lights ? "lights" : Unpaved ? "unpaved"
					: N >= 5 ? "multi" : N == 4 ? "cross" : Tightest < 0.87 ? "fork" : "T";
			}
			// [smooth junctions stage 1] The robot ride: every turn the rules allow, from 22 m out along one road to 22 m
			// out along another, kept 1.2 m to the left of the middle (the right where traffic keeps right), its corner
			// rounded 7 m out; the surface under it read every 25 cm from the highest cover. Off: metres with nothing
			// under it. Jolt: the worst step over 25 cm (felt as a knock; 2 cm the limit). Pull: the worst up or down pull over the
			// bike's 1.5 m wheelbase at 13 m/s straight on, 6 m/s round a turn (a crest or dip taken too sharp; 4 m/s2 the limit).
			{
				const std::vector<int>& Adj = G.Adjacent[size_t(Nd)];
				const auto Into = [&](int E) { const RoadEdge& Ed = G.Edges[size_t(E)]; return Ed.Oneway == 0 || (Ed.Oneway == 1 && Ed.B == Nd) || (Ed.Oneway == -1 && Ed.A == Nd); };
				const auto OutOf = [&](int E) { const RoadEdge& Ed = G.Edges[size_t(E)]; return Ed.Oneway == 0 || (Ed.Oneway == 1 && Ed.A == Nd) || (Ed.Oneway == -1 && Ed.B == Nd); };
				const auto Along = [&](const std::vector<P2>& L, double Want)
				{
					double Gone = 0.0;
					for (size_t I = 1; I < L.size(); ++I)
					{
						const double Seg = L[I].DistanceTo(L[I - 1]);
						if (Gone + Seg >= Want) return L[I - 1] + (L[I] - L[I - 1]) * ((Want - Gone) / std::fmax(Seg, 1e-9));
						Gone += Seg;
					}
					return L.back();
				};
				// (the highest cover between the cells' middles, so a slope reads smooth, not in 25 cm stairs; the nearest
				// cell's where a neighbour has none)
				const auto HiAt = [&](const P2& Pp)
				{
					const double Fx = (Pp.X - C.X + Reach) / Cell - 0.5, Fz = (Pp.Z - C.Z + Reach) / Cell - 0.5;
					const int Cx = int(std::floor(Fx)), Cz = int(std::floor(Fz));
					if (Cx < 0 || Cz < 0 || Cx + 1 >= JCells || Cz + 1 >= JCells) return std::nan("");
					const double Ux = Fx - Cx, Uz = Fz - Cz;
					const float H00 = Hi[size_t(Cz) * JCells + Cx], H10 = Hi[size_t(Cz) * JCells + Cx + 1], H01 = Hi[size_t(Cz + 1) * JCells + Cx], H11 = Hi[size_t(Cz + 1) * JCells + Cx + 1];
					if (H00 > -1e8f && H10 > -1e8f && H01 > -1e8f && H11 > -1e8f)
						return (1 - Uz) * ((1 - Ux) * H00 + Ux * H10) + Uz * ((1 - Ux) * H01 + Ux * H11);
					const float Hv = Hi[size_t(Cz + (Uz > 0.5 ? 1 : 0)) * JCells + Cx + (Ux > 0.5 ? 1 : 0)];
					return Hv < -1e8f ? std::nan("") : double(Hv);
				};
				for (int Ein : Adj)
					for (int Eout : Adj)
					{
						if (Ein == Eout) continue;
						if (Plan->SideOf(Ein + 1) == nullptr && OnRide.count(Ein) == 0) continue;
						if (Plan->SideOf(Eout + 1) == nullptr && OnRide.count(Eout) == 0) continue;
						if (!Into(Ein) || !OutOf(Eout)) continue;
						if (std::binary_search(G.Bans.begin(), G.Bans.end(), std::array<int, 3>{Ein, Nd, Eout})) continue;
						const std::vector<P2> Lin = LaidFrom(Ein), Lout = LaidFrom(Eout);
						if (Lin.size() < 2 || Lout.size() < 2) continue;
						const double Corner = 5.0, Out = Reach - 3.0;
						std::vector<P2> Path;
						for (double S = Out; S > Corner; S -= 0.25) Path.push_back(Along(Lin, S));
						const P2 Pa = Along(Lin, Corner), Pb = Along(Lout, Corner);
						for (double T = 0.0; T <= 1.0; T += 0.02) Path.push_back(Pa * ((1 - T) * (1 - T)) + C * (2 * T * (1 - T)) + Pb * (T * T));
						for (double S = Corner + 0.25; S < Out; S += 0.25) Path.push_back(Along(Lout, S));
						// (resampled every 25 cm, then moved to its side of the road)
						std::vector<P2> Even{Path[0]};
						double Carry = 0.0;
						for (size_t I = 1; I < Path.size(); ++I)
						{
							P2 From = Path[I - 1];
							double Seg = Path[I].DistanceTo(From);
							while (Carry + Seg >= 0.25)
							{
								const double Need = 0.25 - Carry;
								From = From + (Path[I] - From) * (Need / std::fmax(Seg, 1e-9));
								Even.push_back(From);
								Seg -= Need;
								Carry = 0.0;
							}
							Carry += Seg;
						}
						if (Even.size() < 20) continue;
						const double Keep = Plan->KeepLeft() ? 1.0 : -1.0;
						std::vector<double> H(Even.size());
						std::vector<char> Bumpy(Even.size(), 0);
						// (the line a rider takes: the map's, its kinks evened out over 2 m either way, as the road is laid; the
						// map's own corners swung the 1 m offset across the crown, a 2 to 4 cm knock that was not there)
						{
							std::vector<P2> Smooth(Even.size());
							for (size_t I = 0; I < Even.size(); ++I)
							{
								const size_t A = I >= 8 ? I - 8 : 0, B = std::min(Even.size() - 1, I + 8);
								const size_t Half = std::min(I - A, B - I);
								P2 Sum{0.0, 0.0};
								for (size_t K = I - Half; K <= I + Half; ++K) Sum = Sum + Even[K];
								Smooth[I] = Sum * (1.0 / double(2 * Half + 1));
							}
							Even.swap(Smooth);
						}
						for (size_t I = 0; I < Even.size(); ++I)
						{
							const P2 Dv = Even[std::min(I + 4, Even.size() - 1)] - Even[I >= 4 ? I - 4 : 0];
							const double Dl = std::fmax(1e-6, std::hypot(Dv.X, Dv.Z));
							// (the rider steers onto the surface: none under the line, the nearest within 1.5 m either side)
							const P2 Side{-Dv.Z / Dl, Dv.X / Dl};
							H[I] = HiAt(Even[I] + Side * Keep);
							{
								const int Rx = int((Even[I].X + Side.X * Keep - C.X + Reach) / Cell), Rz = int((Even[I].Z + Side.Z * Keep - C.Z + Reach) / Cell);
								for (int Dz = -2; Dz <= 2; ++Dz)
									for (int Dx = -2; Dx <= 2; ++Dx)
										if (Rx + Dx >= 0 && Rz + Dz >= 0 && Rx + Dx < JCells && Rz + Dz < JCells && Rough[size_t(Rz + Dz) * JCells + Rx + Dx]) Bumpy[I] = 1;
							}
							for (double Sw = 0.25; Sw <= 1.5 && std::isnan(H[I]); Sw += 0.25)
							{
								H[I] = HiAt(Even[I] + Side * (Keep - Sw));
								if (std::isnan(H[I])) H[I] = HiAt(Even[I] + Side * (Keep + Sw));
							}
						}
						const P2 Hin = Along(Lin, 10.0) - C, Hout = Along(Lout, 10.0) - C;
						const double Turn = std::acos(std::fmax(-1.0, std::fmin(1.0, -(Hin.X * Hout.X + Hin.Z * Hout.Z) / std::fmax(1e-6, std::hypot(Hin.X, Hin.Z) * std::hypot(Hout.X, Hout.Z)))));
						// (13 m/s straight on along the through road; 6 m/s turning, or coming out of a lesser road over or
						// across it, given way as the law of the road has it: build 167, stop at Ts)
						bool Minor = false;
						{
							const int Pi = size_t(Nd) < Plan->JunctionOfNode.size() ? Plan->JunctionOfNode[size_t(Nd)] : -1;
							if (Pi >= 0)
							{
								const RidePlan::JunctionPlace& Jp = Plan->JunctionPlaces[size_t(Pi)];
								bool AnyThrough = false, InThrough = false, OutThrough = false;
								for (const RidePlan::JunctionArm& Ar : Jp.Arms)
								{
									AnyThrough = AnyThrough || Ar.Through;
									if (Ar.Edge == Ein && Ar.Through) InThrough = true;
									if (Ar.Edge == Eout && Ar.Through) OutThrough = true;
								}
								Minor = AnyThrough && !(InThrough && OutThrough);
							}
						}
						const double V = Turn < 0.52 && !Minor ? 13.0 : 6.0;
						double OffBy = 0.0, Jolt = 0.0, Pull = 0.0;
						size_t JoltAt = 0, PullAt = 0;
						for (size_t I = 0; I < H.size(); ++I)
						{
							if (std::isnan(H[I])) { OffBy += 0.25; if (Only >= 0 && std::getenv("JOFF_PTS")) std::printf("joff %d->%d at (%.1f, %.1f)\n", Ein, Eout, Even[I].X - C.X, Even[I].Z - C.Z); continue; }
							if (I >= 1 && I + 2 < H.size() && !std::isnan(H[I - 1]) && !std::isnan(H[I + 1]) && !std::isnan(H[I + 2]) && !Bumpy[I] && !Bumpy[I + 1])
							{
								const double Jv = std::fabs((H[I + 1] - H[I]) - 0.5 * ((H[I] - H[I - 1]) + (H[I + 2] - H[I + 1])));   // (a step, not a crown's kink: half that)
								if (Jv > Jolt) { Jolt = Jv; JoltAt = I; }
							}
							if (I >= 6 && I + 6 < H.size() && !std::isnan(H[I - 6]) && !std::isnan(H[I + 6])) {
								const double Pv = V * V * std::fabs(H[I + 6] - 2.0 * H[I] + H[I - 6]) / (1.5 * 1.5);
								if (Pv > Pull) { Pull = Pv; PullAt = I; }
							}
						}
						// (WORLD_RIDE_JCHECK_NODE: each turn, and where its worst step is)
						if (Only >= 0)
						{
							std::printf("jturn %d: %d -> %d: off %.1f jolt %.3f at %.1f m (%.1f, %.1f) pull %.1f |", Nd, Ein, Eout, OffBy, Jolt, JoltAt * 0.25, Even[JoltAt].X - C.X, Even[JoltAt].Z - C.Z, Pull);
							for (size_t I = JoltAt >= 4 ? JoltAt - 4 : 0; I < std::min(H.size(), JoltAt + 6); ++I) std::printf(" %.3f", H[I]);
							if (std::getenv("JTURN_PTS"))
								for (size_t I = JoltAt >= 4 ? JoltAt - 4 : 0; I < std::min(H.size(), JoltAt + 6); ++I)
								{
									const P2 Dv = Even[std::min(I + 4, Even.size() - 1)] - Even[I >= 4 ? I - 4 : 0];
									const double Dl = std::fmax(1e-6, std::hypot(Dv.X, Dv.Z));
									const P2 Pp = Even[I] + P2{-Dv.Z / Dl, Dv.X / Dl} * Keep;
									const double Fx = (Pp.X - C.X + Reach) / Cell - 0.5, Fz = (Pp.Z - C.Z + Reach) / Cell - 0.5;
									const int Cx = int(std::floor(Fx)), Cz = int(std::floor(Fz));
									std::printf("\n   at (%.2f,%.2f) cells %.3f %.3f %.3f %.3f lo %.3f", Pp.X - C.X, Pp.Z - C.Z, Hi[size_t(Cz) * JCells + Cx], Hi[size_t(Cz) * JCells + Cx + 1], Hi[size_t(Cz + 1) * JCells + Cx], Hi[size_t(Cz + 1) * JCells + Cx + 1], Lo[size_t(Cz) * JCells + Cx]);
								}
							std::printf(" | pull at %.1f m (%.1f, %.1f) from the middle %.1f m |", PullAt * 0.25, Even[PullAt].X - C.X, Even[PullAt].Z - C.Z, std::hypot(Even[PullAt].X - C.X, Even[PullAt].Z - C.Z));
							for (size_t I = PullAt >= 12 ? PullAt - 12 : 0; I < std::min(H.size(), PullAt + 13); I += 2) std::printf(" %.3f", H[I]);
							std::printf("\n");
						}
						++F.Turns;
						F.Off += OffBy; F.Jolt = std::fmax(F.Jolt, Jolt); F.Pull = std::fmax(F.Pull, Pull);
						if (OffBy > 0.5 || Jolt > 0.02 || Pull > 4.0) ++F.BadTurns;
					}
			}
			All.push_back(F);
			if (!DumpPrefix.empty())
			{
				// (and the map's line of each of its roads, "#L x z x z ..." from the junction out, for the pictures)
				for (int E : G.Adjacent[size_t(Nd)])
				{
					Dump += "#L";
					for (const P2& P : G.LineFrom(E, Nd))
					{
						if (P.DistanceTo(C) > Reach + 10.0) break;
						std::snprintf(Buf, sizeof(Buf), " %.2f %.2f", P.X - C.X, P.Z - C.Z);
						Dump += Buf;
					}
					Dump += Plan->SideOf(E + 1) == nullptr && OnRide.count(E) == 0 ? " unlaid\n" : "\n";
				}
				Dumps[Nd] = Dump;
			}
		}
		Fault Sum;
		int Bad = 0, RideBad = 0, Turns = 0, BadTurns = 0, Meet = 0;
		// (by kind: junctions, bad, bad on the ride)
		std::map<std::string, std::array<int, 4>> Kinds;
		for (const Fault& F : All)
		{
			Sum.Fold += F.Fold; Sum.Step += F.Step; Sum.Spike += F.Spike; Sum.Hole += F.Hole; Sum.Land += F.Land; Sum.Grass += F.Grass;
			const bool IsBad = F.Fold > 0.5 || F.Step > 2.0 || F.Spike > 0.5 || F.Hole > 1.0 || F.Land > 2.0 || F.Grass > 2.0;
			Bad += IsBad ? 1 : 0;
			RideBad += F.BadTurns > 0 ? 1 : 0; Turns += F.Turns; BadTurns += F.BadTurns;
			std::array<int, 4>& Kd = Kinds[F.Type];
			++Kd[0]; Kd[1] += IsBad ? 1 : 0; Kd[2] += F.BadTurns > 0 ? 1 : 0; Kd[3] += F.Meets() ? 1 : 0;
			Meet += F.Meets() ? 1 : 0; Sum.Over += F.Over;
			const Geo Ll = G.FrameOf().ToGeo(G.Nodes[size_t(F.Node)].X, G.Nodes[size_t(F.Node)].Z);
			{
				const int Jw = size_t(F.Node) < Plan->JunctionOfNode.size() ? Plan->JunctionOfNode[size_t(F.Node)] : -1;
				int Why = Jw >= 0 && size_t(Jw) < Plan->WholeWhy.size() ? int(Plan->WholeWhy[size_t(Jw)]) : -1;
				// ([smooth junctions stage 7] a ring's node: why its ring, a place of its own, was not built whole (20 + code))
				if (Jw >= 0 && Plan->JunctionPlaces[size_t(Jw)].Ring >= 0)
					for (size_t Jm = 0; Jm < Plan->JunctionPlaces.size(); ++Jm)
						if (Plan->JunctionPlaces[Jm].Made && Plan->JunctionPlaces[Jm].Ring == Plan->JunctionPlaces[size_t(Jw)].Ring) { Why = Plan->WholeOf[Jm].Ok ? 0 : int(Plan->WholeWhy[Jm]); break; }
				if (Why >= 0) std::printf("jwhy %d %d\n", F.Node, Why);   // [smooth junctions stage 5]
			}
			std::printf("jcheck node %d (%.5f, %.5f) %zu roads: fold %.1f step %.1f spike %.1f hole %.1f land %.1f grass %.1f%s | %s over %.1f ride %d/%d bad off %.1f jolt %.3f pull %.1f%s%s%s%s | extra %.1f\n", F.Node, Ll.Lat, Ll.Lon, G.Adjacent[size_t(F.Node)].size(),
				F.Fold, F.Step, F.Spike, F.Hole, F.Land, F.Grass, IsBad ? "  BAD" : "", F.Type.c_str(), F.Over, F.BadTurns, F.Turns, F.Off, F.Jolt, F.Pull, F.BadTurns > 0 ? "  RIDEBAD" : "", F.Meets() ? "  MEETS" : "",
				(size_t(F.Node) < Plan->JunctionOfNode.size() && Plan->JunctionOfNode[size_t(F.Node)] >= 0 && size_t(Plan->JunctionOfNode[size_t(F.Node)]) < Plan->WholeOf.size() && Plan->WholeOf[size_t(Plan->JunctionOfNode[size_t(F.Node)])].Ok) ? "  WHOLE" : ([&] { const int Rg = Plan->RingAt(F.Node); const auto It = Rg >= 0 ? Plan->WholeRingOf.find(Rg) : Plan->WholeRingOf.end(); return It != Plan->WholeRingOf.end() && Plan->WholeOf[size_t(It->second)].Ok; }() ? "  WHOLE" : ""),
				std::any_of(G.Adjacent[size_t(F.Node)].begin(), G.Adjacent[size_t(F.Node)].end(), [&OnRide](int E) { return OnRide.count(E) > 0; }) ? "  ONRIDE" : "", F.Extra);
		}
		for (const auto& Kd : Kinds) std::printf("jcheck kind %s: %d junctions, %d bad, %d bad to ride, %d meet the standard\n", Kd.first.c_str(), Kd.second[0], Kd.second[1], Kd.second[2], Kd.second[3]);
		std::printf("jcheck ride: %d turns, %d bad; %d junctions bad to ride; doubled tarmac %.1f m2; %d of %zu meet the standard\n", Turns, BadTurns, RideBad, Sum.Over, Meet, All.size());
		std::printf("jcheck total: %zu junctions, %d bad; fold %.1f m2, step %.1f m2, spikes %.0f, hole %.1f m, land %.1f m2, grass %.1f m2\n", All.size(), Bad, Sum.Fold, Sum.Step, Sum.Spike, Sum.Hole, Sum.Land, Sum.Grass);
		if (!DumpPrefix.empty())
		{
			std::vector<Fault> Worst = All;
			std::sort(Worst.begin(), Worst.end(), [](const Fault& A, const Fault& B) { return A.Score() > B.Score(); });
			const size_t Keep = std::getenv("WORLD_RIDE_JCHECK_WORST") ? size_t(std::atoi(std::getenv("WORLD_RIDE_JCHECK_WORST"))) : 6;
			for (size_t I = 0; I < Worst.size() && I < Keep; ++I) Files::Write(DumpPrefix + "_" + std::to_string(Worst[I].Node) + ".txt", Dumps[Worst[I].Node]);
		}
	}
	if (std::getenv("WORLD_RIDE_MESH") != nullptr)
	{
		// Every road's triangles within 45 m of a place along the ride (WORLD_RIDE_MESH_KM, or the first
		// give-way mouth): x z y r g b a corner, for a picture from above.
		P2 Centre = Plan->Road[0].At;
		bool Found = false;
		if (std::getenv("WORLD_RIDE_MESH_KM") != nullptr)
		{
			const double Want = std::atof(std::getenv("WORLD_RIDE_MESH_KM")) * 1000.0;
			for (const RoadPoint& P : Plan->Road) if (P.Along <= Want) Centre = P.At;
		}
		else if (std::getenv("WORLD_RIDE_FURNISH") != nullptr)
		{
			// (or a piece of the road's furniture: WORLD_RIDE_FURNISH=kind,n, the nth of RidePlan::EFurnish's kind)
			int Kind = 0, Nth = 0;
			std::sscanf(std::getenv("WORLD_RIDE_FURNISH"), "%d,%d", &Kind, &Nth);
			for (const RidePlan::Furnish& F : Plan->Furniture)
				if (F.Kind == Kind && Nth-- == 0)
				{
					Centre = F.At;
					std::printf("furnish %d at %.1f, %.1f facing %.2f, %.2f: %s\n", Kind, F.At.X, F.At.Z, F.Face.X, F.Face.Z, F.Text.c_str());
					break;
				}
		}
		else if (std::getenv("WORLD_RIDE_DAM") != nullptr)
		{
			// [places stage 4] (or the nth dam)
			int Nth = std::atoi(std::getenv("WORLD_RIDE_DAM"));
			for (const RidePlan::WildLine& W : Plan->WildLines)
				if (W.Kind == 1 && Nth-- == 0)
				{
					Centre = W.Line[W.Line.size() / 2];
					double Long = 0.0;
					for (size_t I = 1; I < W.Line.size(); ++I) Long += W.Line[I].DistanceTo(W.Line[I - 1]);
					std::printf("dam %.0f m long at %.0f, %.0f\n", Long, Centre.X, Centre.Z);
					break;
				}
		}
		else if (std::getenv("WORLD_RIDE_RECIPE") != nullptr)
		{
			// [places stage 3] (or the nth place drawn by a recipe)
			const std::string Want = std::getenv("WORLD_RIDE_RECIPE");
			size_t Nth = size_t(std::atoi(Want.c_str()));
			if (!Want.empty() && (Want[0] < '0' || Want[0] > '9'))
				for (size_t I = 0; I < Plan->PlaceRecipes.size(); ++I)
					if (Plan->Area.Roads.Sights[size_t(Plan->PlaceRecipes[I].Sight)].Name.find(Want) != std::string::npos) { Nth = I; break; }
			if (Nth < Plan->PlaceRecipes.size())
			{
				Centre = Plan->PlaceRecipes[Nth].At;
				std::printf("recipe %d for '%s'\n", Plan->PlaceRecipes[Nth].Kind, Plan->Area.Roads.Sights[size_t(Plan->PlaceRecipes[Nth].Sight)].Name.c_str());
			}
		}
		else if (std::getenv("WORLD_RIDE_SHED") != nullptr)
		{
			// [warehouses] (or the nth big shed outline from the ride's start: industrial, warehouse or retail, 1500 m2 and more)
			int Nth = std::atoi(std::getenv("WORLD_RIDE_SHED"));
			std::vector<std::pair<double, size_t>> Sheds;
			for (size_t I = 0; I < Plan->TowerShapes.size(); ++I)
			{
				const RidePlan::TowerShape& T = Plan->TowerShapes[I];
				if ((T.Class == "industrial" || T.Class == "warehouse" || T.Class == "retail") && T.Floor >= 1500.0 && T.Ring.size() >= 4 && T.Ring.size() <= (std::getenv("WORLD_RIDE_SHED_OBLONG") ? 5u : 12u))
					Sheds.push_back({T.Mid.DistanceTo(Plan->Road[0].At), I});
			}
			std::sort(Sheds.begin(), Sheds.end());
			{
				const std::shared_ptr<const WarehouseKit> Wk = WarehouseKitNow();
				std::printf("warehouse kit: %zu designs\n", Wk ? Wk->Designs.size() : size_t(0));
				for (size_t K = 0; K < Sheds.size() && K < 12; ++K)
				{
					const RidePlan::TowerShape& T = Plan->TowerShapes[Sheds[K].second];
					std::printf("  shed %zu: %s %.0f m2 base %.1f %zu corners at %.0f, %.0f\n", K, T.Class.c_str(), T.Floor, T.Base, T.Ring.size(), T.Mid.X, T.Mid.Z);
				}
			}
			if (Nth >= 0 && size_t(Nth) < Sheds.size())
			{
				const RidePlan::TowerShape& T = Plan->TowerShapes[Sheds[size_t(Nth)].second];
				Centre = T.Mid;
				std::printf("shed %d of %zu: %s, %.0f m2, %zu corners, at %.0f, %.0f\n", Nth, Sheds.size(), T.Class.c_str(), T.Floor, T.Ring.size(), Centre.X, Centre.Z);
			}
			Rect Round;
			Round.X0 = Centre.X - 300.0; Round.Z0 = Centre.Z - 300.0; Round.X1 = Centre.X + 300.0; Round.Z1 = Centre.Z + 300.0;
			Plan->LayBlocks(Round);
		}
		else if (std::getenv("WORLD_RIDE_MESH_AT") != nullptr)
		{
			// (or a place: x,z in the ride's frame, its roads laid round it; "ll:lat,lon" a place on the map)
			const char* MeshAt = std::getenv("WORLD_RIDE_MESH_AT");
			double La = 0.0, Lo = 0.0;
			if (std::sscanf(MeshAt, "ll:%lf,%lf", &La, &Lo) == 2)
			{
				Centre = Plan->Area.Roads.FrameOf().FromGeo(La, Lo);
				std::printf("mesh at %.5f, %.5f: %.1f, %.1f in the frame\n", La, Lo, Centre.X, Centre.Z);
			}
			else std::sscanf(MeshAt, "%lf,%lf", &Centre.X, &Centre.Z);
			Rect Round;
			Round.X0 = Centre.X - 300.0; Round.Z0 = Centre.Z - 300.0; Round.X1 = Centre.X + 300.0; Round.Z1 = Centre.Z + 300.0;
			Plan->LayBlocks(Round);
		}
		else if (std::getenv("WORLD_RIDE_DUAL") != nullptr)
		{
			// [OSM stage 5C] (or the ride's road where it has gone WORLD_RIDE_DUAL m along its dual
			// carriageway, counting only the dual parts)
			double Want = std::atof(std::getenv("WORLD_RIDE_DUAL")), Run = 0.0;
			for (size_t I = 1; I < Plan->Road.size(); ++I)
			{
				if (!Plan->Road[I].Dual) continue;
				Run += Plan->Road[I].Along - Plan->Road[I - 1].Along;
				if (Run < Want) continue;
				Centre = Plan->Road[I].At;
				Rect Round;
				Round.X0 = Centre.X - 300.0; Round.Z0 = Centre.Z - 300.0; Round.X1 = Centre.X + 300.0; Round.Z1 = Centre.Z + 300.0;
				Plan->LayBlocks(Round);
				RidePlan::DualHit D;
				const bool Has = Plan->DualAcross(0, int(I), 0, D);
				std::printf("dual at %.0f, %.0f (%.0f m along): other half %s, side %d, road %d, reservation %.1f m, edges %.2f / %.2f m\n", Centre.X, Centre.Z, Plan->Road[I].Along,
					Has ? "found" : "NOT found", D.Side, D.Which, D.Gap, D.Near, D.Far);
				break;
			}
		}
		else if (std::getenv("WORLD_RIDE_RING") != nullptr)
		{
			// [OSM stage 5B] (or the nth roundabout the ride goes round)
			int Nth = std::atoi(std::getenv("WORLD_RIDE_RING"));
			for (const RidePlan::RoadRing& Rg : Plan->RoadRings)
			{
				bool Ridden = false;
				for (const auto& St : Plan->MadeSteps)
					for (int E : Rg.Edges) Ridden = Ridden || St.Edge == E;
				if (!Ridden || Nth-- > 0) continue;
				Rect Round;
				Round.X0 = Rg.Mid.X - 300.0; Round.Z0 = Rg.Mid.Z - 300.0; Round.X1 = Rg.Mid.X + 300.0; Round.Z1 = Rg.Mid.Z + 300.0;
				Plan->LayBlocks(Round);
				Centre = Rg.Mid;
				std::printf("ring at %.0f, %.0f, radius %.1f\n", Rg.Mid.X, Rg.Mid.Z, Rg.Radius);
				break;
			}
		}
		else if (std::getenv("WORLD_RIDE_RINGAT") != nullptr)
		{
			// [roundabouts] (or the nth roundabout the map has, ridden or not)
			const size_t Nth = size_t(std::atoi(std::getenv("WORLD_RIDE_RINGAT")));
			if (Plan->RoadRings.empty()) Plan->IndexRings();
			if (Nth < Plan->RoadRings.size())
			{
				const RidePlan::RoadRing& Rg = Plan->RoadRings[Nth];
				Rect Round;
				Round.X0 = Rg.Mid.X - 300.0; Round.Z0 = Rg.Mid.Z - 300.0; Round.X1 = Rg.Mid.X + 300.0; Round.Z1 = Rg.Mid.Z + 300.0;
				Plan->LayBlocks(Round);
				Centre = Rg.Mid;
				std::printf("ring %zu at %.0f, %.0f, radius %.1f%s%s\n", Nth, Rg.Mid.X, Rg.Mid.Z, Rg.Radius, Rg.Circle ? ", a circle" : "", Rg.Mini ? ", mini" : "");
			}
		}
		else if (std::getenv("WORLD_RIDE_PLACEPATH") != nullptr)
		{
			// [places stage 7] (or the nth stop with a path in to its place: centred halfway along it)
			int Nth = std::atoi(std::getenv("WORLD_RIDE_PLACEPATH"));
			for (const RidePlan::PlaceStop& S : Plan->PlaceStops)
			{
				if (!S.HasView || Nth-- > 0) continue;
				Rect Round;
				Round.X0 = S.At.X - 300.0; Round.Z0 = S.At.Z - 300.0; Round.X1 = S.At.X + 300.0; Round.Z1 = S.At.Z + 300.0;
				Plan->LayBlocks(Round);
				Centre = (S.Board + S.View) * 0.5;
				std::printf("place path for '%s', %.0f m long, view spot at %.0f, %.0f\n", Plan->Area.Roads.Sights[size_t(S.Sights[0])].Name.c_str(), S.Board.DistanceTo(S.View), S.View.X - Centre.X, S.View.Z - Centre.Z);
				break;
			}
		}
		else if (std::getenv("WORLD_RIDE_PULLOFF") != nullptr)
		{
			// [places stage 2] (or the nth pull-off made beside a laid road)
			int Nth = std::atoi(std::getenv("WORLD_RIDE_PULLOFF"));
			RidePlan::NearOpts Opts;
			for (const RidePlan::PlaceStop& S : Plan->PlaceStops)
			{
				RidePlan::NearHit Hit;
				if (S.How != RidePlan::PlaceMade || Nth-- > 0) continue;
				// (the network's roads round it laid, as the game lays them when a rider comes near)
				Rect Round;
				Round.X0 = S.At.X - 300.0; Round.Z0 = S.At.Z - 300.0; Round.X1 = S.At.X + 300.0; Round.Z1 = S.At.Z + 300.0;
				Plan->LayBlocks(Round);
				if (!Plan->NearestOf(S.RoadMid.X, S.RoadMid.Z, Opts, Hit)) Hit.Which = -1;
				Centre = S.At;
				std::printf("pull-off by road %d for '%s', depth %.1f m\n", Hit.Which, Plan->Area.Roads.Sights[size_t(S.Sights[0])].Name.c_str(), S.Depth);
				break;
			}
		}
		else if (std::getenv("WORLD_RIDE_LAYBY") != nullptr || std::getenv("WORLD_RIDE_ROADTHING") != nullptr || std::getenv("WORLD_RIDE_SPOT") != nullptr
			|| std::getenv("WORLD_RIDE_DECK") != nullptr)
		{
			// [everyday kits stage 5b] (or the nth lay-by made; or WORLD_RIDE_ROADTHING=kind,n: the nth roadside thing
			// of that prop kind, RidePlan::PropRoadCafeSign's say)
			P2 Spot(0.0, 0.0);
			bool Got = false;
			if (std::getenv("WORLD_RIDE_SPOT") != nullptr)   // (or WORLD_RIDE_SPOT=x,z: there, to compare with the set off)
				Got = std::sscanf(std::getenv("WORLD_RIDE_SPOT"), "%lf,%lf", &Spot.X, &Spot.Z) == 2;
			else if (std::getenv("WORLD_RIDE_DECK") != nullptr)
			{
				// ([everyday kits stage 7] or the nth bridge on the ride's own road: its deck's middle; "w,n": the nth wide
				// one, more than 9 m across, on any road laid)
				int Nth = std::atoi(std::getenv("WORLD_RIDE_DECK"));
				if (std::getenv("WORLD_RIDE_DECK")[0] == 'w')
				{
					Nth = std::atoi(std::getenv("WORLD_RIDE_DECK") + 2);
					for (const int W : LaidRoads(*Plan))
					{
						const std::vector<RoadPoint>& Rp = Plan->RoadOf(W);
						for (size_t I = 0; I < Rp.size() && !Got; ++I)
						{
							if (!Rp[I].Bridge || (I > 0 && Rp[I - 1].Bridge) || Rp[I].Half <= 4.5) continue;
							size_t J = I;
							while (J + 1 < Rp.size() && Rp[J + 1].Bridge) ++J;
							if (J == I || Nth-- > 0) continue;
							Spot = Rp[(I + J) / 2].At;
							Got = true;
							std::printf("wide deck on road %d: %.0f m at %.1f, %.1f, half %.1f\n", W, Rp[J].Along - Rp[I].Along, Spot.X, Spot.Z, Rp[I].Half);
						}
						if (Got) break;
					}
					Nth = 1 << 30;
				}
				for (size_t I = 0; I < Plan->Road.size() && !Got; ++I)
				{
					if (!Plan->Road[I].Bridge || (I > 0 && Plan->Road[I - 1].Bridge)) continue;
					size_t J = I;
					while (J + 1 < Plan->Road.size() && Plan->Road[J + 1].Bridge) ++J;
					if (Nth-- > 0) continue;
					Spot = Plan->Road[(I + J) / 2].At;
					Got = true;
					std::printf("deck %d: %.0f m at %.1f, %.1f, half %.1f, %.1f km along\n", std::atoi(std::getenv("WORLD_RIDE_DECK")), Plan->Road[J].Along - Plan->Road[I].Along,
						Spot.X, Spot.Z, Plan->Road[I].Half, Plan->Road[I].Along / 1000.0);
				}
			}
			else if (std::getenv("WORLD_RIDE_LAYBY") != nullptr)
			{
				const size_t Nth = size_t(std::atoi(std::getenv("WORLD_RIDE_LAYBY")));
				if (Nth < Plan->RoadLaybys.size())
				{
					const RidePlan::Layby& L = Plan->RoadLaybys[Nth];
					Spot = L.RoadMid + L.Out * (L.Half + L.Depth * 0.5);
					Got = true;
					std::printf("lay-by %d of %d at %.1f, %.1f, %.1f m deep\n", int(Nth), int(Plan->RoadLaybys.size()), Spot.X, Spot.Z, L.Depth);
				}
			}
			else
			{
				int Kind = 0, Nth = 0;
				std::sscanf(std::getenv("WORLD_RIDE_ROADTHING"), "%d,%d", &Kind, &Nth);
				for (const RidePlan::RoadsideThing& T : Plan->RoadsideThings)
					if (T.Kind == Kind && Nth-- == 0) { Spot = T.At; Got = true; std::printf("%s at %.1f, %.1f\n", RidePlan::PropName(Kind), Spot.X, Spot.Z); break; }
			}
			if (Got)
			{
				Rect Round;
				Round.X0 = Spot.X - 300.0; Round.Z0 = Spot.Z - 300.0; Round.X1 = Spot.X + 300.0; Round.Z1 = Spot.Z + 300.0;
				Plan->LayBlocks(Round);
				Centre = Spot;
			}
		}
		else if (std::getenv("WORLD_RIDE_CHURCH") != nullptr)
		{
			// (or the nth church the map has, with its tower)
			int Nth = std::atoi(std::getenv("WORLD_RIDE_CHURCH"));
			for (size_t B = 0; B < Plan->BuildingRole.size(); ++B)
				if (Plan->BuildingRole[B] == 1 && Nth-- == 0) { Centre = P2(Plan->Area.Roads.Buildings[B].X, Plan->Area.Roads.Buildings[B].Z); std::printf("church at %.0f, %.0f\n", Centre.X, Centre.Z); }
		}
		else if (std::getenv("WORLD_RIDE_RAIL") != nullptr)
		{
			// (or a railway: WORLD_RIDE_RAIL=p a station's platform, b a bridge, c a level crossing, then the nth)
			char Want = 'p';
			int Nth = 0;
			std::sscanf(std::getenv("WORLD_RIDE_RAIL"), "%c,%d", &Want, &Nth);
			if (Want == 'p')
			{
				if (size_t(Nth) < Plan->Platforms.size())
				{
					const RidePlan::Platform& Pl = Plan->Platforms[size_t(Nth)];
					Centre = Plan->Rails[size_t(Pl.Line)].At[size_t((Pl.First + Pl.Last) / 2)];
					std::printf("platform %s\n", Pl.Name.c_str());
				}
			}
			else
			{
				const unsigned char Kind = Want == 'b' ? 1 : 3;
				for (const RidePlan::RailLine& Run : Plan->Rails)
					for (size_t I = 0; I < Run.At.size(); ++I)
						if (Run.On[I] == Kind && (I == 0 || Run.On[I - 1] != Kind) && Nth-- == 0) { Centre = Run.At[I]; std::printf("rail %c at %.0f, %.0f\n", Want, Run.At[I].X, Run.At[I].Z); }
			}
		}
		else if (std::getenv("WORLD_RIDE_KNOT") != nullptr)
		{
			// (or a junction off it: WORLD_RIDE_KNOT=n, the nth nearest the ride's start)
			std::vector<P2> Spots;
			for (const RidePlan::Knot& K : LaidKnots(*Plan)) Spots.push_back(K.At);
			const P2 Start = Plan->Road[0].At;
			std::sort(Spots.begin(), Spots.end(), [&Start](const P2& A, const P2& B) { return A.DistanceTo(Start) < B.DistanceTo(Start); });
			const size_t Want = size_t(std::atoi(std::getenv("WORLD_RIDE_KNOT")));
			if (Want < Spots.size()) Centre = Spots[Want];
		}
		else
			for (const RidePlan::SideRoad& Sd : PlanSideRoads(*Plan))
				for (const RidePlan::Mouth& M : Sd.Mouths) if (!Found && M.Is && M.GiveWay) { Centre = M.At; Found = true; }
		std::string Text, PropText, WallText, TurfText, PlantText, RoadUvText, KitPropText;   // ([road edges, Nov 18] the turf with the land, after it)
		char Buf[128];
		for (const int W : LaidRoads(*Plan))
		{
			const std::vector<RoadPoint>& Pts = Plan->RoadOf(W);
			for (int First = 0; First < int(Pts.size()) - 1; First += 64)
			{
				const int Last = std::min(First + 64, int(Pts.size()) - 1);
				bool NearIt = false;
				const double Reach2 = std::getenv("WORLD_RIDE_MESH_R") != nullptr ? std::atof(std::getenv("WORLD_RIDE_MESH_R")) : 45.0;
				for (int I = First; I <= Last && !NearIt; ++I) NearIt = Pts[size_t(I)].At.DistanceTo(Centre) < Reach2 + 15.0;
				if (!NearIt) continue;
				RideMesh Piece;
				Plan->RoadPiece(W, First, Last, Piece);
				// ([everyday kits stage 7] the bridge set's models the piece lays, to WORLD_RIDE_MESH.kitprops: name variant
				// x z y yaw pitch stretch scale across)
				for (const RideProp& P : Piece.Props)
				{
					if (P.Kind < RidePlan::PropBridgeArch || P.Kind > RidePlan::PropFastMarker) continue;   // ([stage 8] and the fast road set's barriers)
					if (std::hypot(Piece.OriginX + P.X - Centre.X, Piece.OriginZ + P.Z - Centre.Z) > Reach2 + 40.0) continue;
					std::snprintf(Buf, sizeof(Buf), "%s %d %.3f %.3f %.3f %.4f %.4f %.4f %.4f %.4f\n", RidePlan::PropName(P.Kind), int(P.Variant), Piece.OriginX + P.X - Centre.X,
						Piece.OriginZ + P.Z - Centre.Z, double(P.Y), double(P.Yaw), double(P.Pitch), double(P.Stretch), double(P.Scale), double(P.Across));
					KitPropText += Buf;
				}
				// ([road edges, Nov 18] with its country shoulders' turf, drawn as the land)
				for (const RideMesh* Sub : {&Piece, Piece.Turf.get(), Piece.Stone.get()})   // ([Nov 18] and its bridge parapets, with the walls)
				{
				if (Sub == nullptr) continue;
				const RideMesh& Mesh = *Sub;
				std::string& Lines = Sub == &Piece ? Text : Sub == Piece.Stone.get() ? WallText : TurfText;
				for (size_t T = 0; T + 2 < Mesh.Idx.size(); T += 3)
				{
					bool In = false;
					for (int C = 0; C < 3; ++C) In = In || std::hypot(Mesh.OriginX + Mesh.Pos[Mesh.Idx[T + C] * 3] - Centre.X, Mesh.OriginZ + Mesh.Pos[Mesh.Idx[T + C] * 3 + 2] - Centre.Z) < Reach2;
					if (!In) continue;
					for (int C = 0; C < 3; ++C)
					{
						const uint32_t V = Mesh.Idx[T + C];
						std::snprintf(Buf, sizeof(Buf), "%.3f %.3f %.3f %.3f %.3f %.3f\n", Mesh.OriginX + Mesh.Pos[V * 3] - Centre.X, Mesh.OriginZ + Mesh.Pos[V * 3 + 2] - Centre.Z, double(Mesh.Pos[V * 3 + 1]),
							double(Mesh.Col[V * 3]), double(Mesh.Col[V * 3 + 1]), double(Mesh.Col[V * 3 + 2]));
						Lines += Buf;
						// ([circuits, build 169] a circuit track's vertices with their UVs too, to WORLD_RIDE_MESH.road:
						// x z y r g b u0 v0 u1 v1 alpha, for the racing line's pictures; [road edges, Nov 30] and the verge's land colour)
						if (Sub == &Piece && Mesh.Uv1.size() >= Mesh.Vertices() * 2)
						{
							std::snprintf(Buf, sizeof(Buf), "%.3f %.3f %.3f %.4f %.4f %.4f %.4f %.4f %.3f %.3f %.3f\n", Mesh.OriginX + Mesh.Pos[V * 3] - Centre.X, Mesh.OriginZ + Mesh.Pos[V * 3 + 2] - Centre.Z,
								double(Mesh.Pos[V * 3 + 1]), double(Mesh.Col[V * 3]), double(Mesh.Col[V * 3 + 1]), double(Mesh.Col[V * 3 + 2]), double(Mesh.Uv[V * 2]), double(Mesh.Uv[V * 2 + 1]),
								double(Mesh.Uv1[V * 2]), double(Mesh.Uv1[V * 2 + 1]), Mesh.Alpha.size() > V ? double(Mesh.Alpha[V]) : 1.0);
							RoadUvText += Buf;
						}
					}
				}
				}
			}
		}
		// (WORLD_RIDE_WHO=x,z: which of the finest square's scenery makers draws its biggest flat triangle there)
		if (const char* Who = std::getenv("WORLD_RIDE_WHO"))
		{
			double Wx = 0.0, Wz = 0.0;
			std::sscanf(Who, "%lf,%lf", &Wx, &Wz);
			const double Tx = std::floor((Centre.X + Wx) / 256.0) * 256.0, Tz = std::floor((Centre.Z + Wz) / 256.0) * 256.0;
			const auto Biggest = [](const RideMesh& M)
			{
				double Best = 0.0;
				for (size_t T = 0; T + 2 < M.Idx.size(); T += 3)
				{
					const float* A = &M.Pos[M.Idx[T] * 3]; const float* B = &M.Pos[M.Idx[T + 1] * 3]; const float* C = &M.Pos[M.Idx[T + 2] * 3];
					Best = std::fmax(Best, std::fabs((B[0] - A[0]) * (C[2] - A[2]) - (B[2] - A[2]) * (C[0] - A[0])) * 0.5);
				}
				return Best;
			};
			const auto Try = [&](const char* Name, auto&& Make) { RideMesh M; M.OriginX = Tx; M.OriginZ = Tz; Make(M); std::printf("who: %s biggest %.0f m2, %zu tris\n", Name, Biggest(M), M.Idx.size() / 3); };
			Try("scenery", [&](RideMesh& M) { Plan->SceneryTile(Tx, Tz, 256.0, 4.0, M); });
			Try("skyline", [&](RideMesh& M) { Plan->SkylineTile(Tx, Tz, 256.0, 2, M); });
			Try("fields", [&](RideMesh& M) { Plan->FieldsTile(Tx, Tz, 256.0, 2, M); });
			Try("wild", [&](RideMesh& M) { Plan->WildTile(Tx, Tz, 256.0, 2, M); });
			Try("towers", [&](RideMesh& M) { Plan->TowersTile(Tx, Tz, 256.0, 2, M); });
			Try("places", [&](RideMesh& M) { Plan->PlacesTile(Tx, Tz, 256.0, 2, M); });
			Try("townlife", [&](RideMesh& M) { Plan->TownLifeTile(Tx, Tz, 256.0, 2, M); });
			Try("carparks", [&](RideMesh& M) { Plan->CarParksTile(Tx, Tz, 256.0, 2, M); });
			Try("rings", [&](RideMesh& M) { Plan->RingsTile(Tx, Tz, 256.0, 2, M); });
			for (const auto& T : Plan->TowerShapes)
				if (T.Floor > 5000.0 && std::hypot(T.Mid.X - Centre.X - Wx, T.Mid.Z - Centre.Z - Wz) < 400.0)
					std::printf("who: tower '%s' id %s class '%s' floor %.0f m2 ground %.1f top %.1f guessed %d outline %d ring %zu\n", T.Name.c_str(), T.Id.c_str(), T.Class.c_str(), T.Floor, T.Ground, T.Top, int(T.Guessed), int(T.Outline), T.Ring.size());
		}
		// [real water] (WORLD_RIDE_PROBE=x,z[;x,z..] metres from the place: the ground there raw, cut, troughed and
		// drawn, and the nearest water's level, to see why a stream stands over its banks)
		if (const char* Probe = std::getenv("WORLD_RIDE_PROBE"))
		{
			std::string Spec = Probe;
			size_t At0 = 0;
			while (At0 < Spec.size())
			{
				const size_t End = Spec.find(';', At0);
				const std::string One = Spec.substr(At0, End == std::string::npos ? std::string::npos : End - At0);
				At0 = End == std::string::npos ? Spec.size() : End + 1;
				double Px = 0.0, Pz = 0.0;
				if (std::sscanf(One.c_str(), "%lf,%lf", &Px, &Pz) != 2) continue;
				const double X = Centre.X + Px, Z = Centre.Z + Pz;
				double Wd = 0.0, Ws = 0.0, Wh = 0.0, Wdp = 0.0;
				int Wk = -1;
				bool Beside = false;
				const bool Wet = Plan->NearWater(X, Z, Wd, Ws, Wh, Wdp, &Wk, &Beside);
				std::printf("probe %.1f,%.1f: raw %.2f uncut %.2f trough %.2f drawn %.2f | water %d kind %d dist %.2f half %.2f level %.2f depth %.2f beside %d\n", Px, Pz,
					Plan->Land ? Plan->Land->Height(X, Z) : -1.0, Plan->GroundUncut(X, Z, 0.0, false, false), Plan->GroundUncut(X, Z, 4.0, false, true),
					Plan->LandDrawnAt(X, Z), int(Wet), Wk, Wd, Wh, Ws, Wdp, int(Beside));
				// ([real water, Blairgowrie] the buildings whose boxes reach it: what ends a river's width)
				std::vector<Building> Near;
				Plan->HouseFootBoxes(X - 1.0, Z - 1.0, 2.0, Near);
				int Inside = 0;
				for (const Building& B : Near)
				{
					const double Cs = std::cos(B.Yaw), Sn = std::sin(B.Yaw), Dx = X - B.X, Dz = Z - B.Z;
					if (std::fabs(Dx * Cs - Dz * Sn) < B.W * 0.5 && std::fabs(Dx * Sn + Dz * Cs) < B.D * 0.5) ++Inside;
				}
				std::printf("    buildings near %zu, inside %d\n", Near.size(), Inside);
				if (const int Fa = Plan->FieldAt(X, Z); Fa >= 0)
				{
					const auto& F = Plan->FieldAreas[size_t(Fa)];
					std::printf("    field %d kind %d flowing %d level %.2f box %.0f,%.0f..%.0f,%.0f\n", Fa, int(F.Kind), int(F.Flowing), F.Level, F.MinX - Centre.X, F.MinZ - Centre.Z, F.MaxX - Centre.X, F.MaxZ - Centre.Z);
				}
				if (std::getenv("WORLD_RIDE_PROBE_BOXES") != nullptr)
					for (const Building& B : Near) std::printf("      box at %.1f,%.1f %.1f x %.1f yaw %.2f\n", B.X - Centre.X, B.Z - Centre.Z, B.W, B.D, B.Yaw);
			}
		}
		// With WORLD_RIDE_MESH_R (metres round the place): the ground's finest squares there and what stands on them.
		if (std::getenv("WORLD_RIDE_MESH_R") != nullptr)
		{
			const double Round = std::atof(std::getenv("WORLD_RIDE_MESH_R"));
			// ([real water] WORLD_RIDE_MESH_TILE=1024: the game's next squares out instead, 8 m apart, 400 m to 1.5 km off)
			const double TileM = std::getenv("WORLD_RIDE_MESH_TILE") != nullptr ? std::atof(std::getenv("WORLD_RIDE_MESH_TILE")) : 256.0;
			const int TileCells = TileM > 300.0 ? 128 : 64;
			for (double Tz = std::floor((Centre.Z - Round) / TileM) * TileM; Tz < Centre.Z + Round; Tz += TileM)
				for (double Tx = std::floor((Centre.X - Round) / TileM) * TileM; Tx < Centre.X + Round; Tx += TileM)
				{
					RideMesh Land;
					Plan->LandTile(Tx, Tz, TileM, TileCells, Land);
					// ([house foot] the square's plants to WORLD_RIDE_MESH.plants: kind x z y scale height yaw)
					for (const RidePlant& Pl : Land.Plants)
					{
						const double Px = Land.OriginX + Pl.X - Centre.X, Pz = Land.OriginZ + Pl.Z - Centre.Z;
						if (std::hypot(Px, Pz) > Round) continue;
						std::snprintf(Buf, sizeof(Buf), "%d %.3f %.3f %.3f %.3f %.3f %.3f\n", int(Pl.Kind), Px, Pz, double(Pl.Y), double(Pl.Scale), double(Pl.Height), double(Pl.Yaw));
						PlantText += Buf;
					}
					const RideMesh* Extra = Land.Extra.get();
					const RideMesh* Walls = Extra ? Extra->Stone.get() : nullptr;
					const RideMesh* Houses = Extra ? Extra->Masonry.get() : nullptr;
					const RideMesh* Washed = Extra ? Extra->Render.get() : nullptr;
					const RideMesh* Wet = Land.Water.get();
					const RideMesh* Tops = Extra ? Extra->Roofing.get() : nullptr;
					const RideMesh* Brick = Extra ? Extra->Brickwork.get() : nullptr;
					for (const RideMesh* Mesh : {static_cast<const RideMesh*>(&Land), Extra, Walls, Houses, Washed, Wet, Tops, Brick})
					{
						if (Mesh == nullptr) continue;
						// (the stone's vertex colours are the scanned material's masks: shown as limestone of that brightness, a little lighter where lichened)
						const bool Masks = Mesh == Walls || Mesh == Houses;
						for (size_t T = 0; T + 2 < Mesh->Idx.size(); T += 3)
						{
							bool In = false;
							for (int C = 0; C < 3; ++C) In = In || std::hypot(Mesh->OriginX + Mesh->Pos[Mesh->Idx[T + C] * 3] - Centre.X, Mesh->OriginZ + Mesh->Pos[Mesh->Idx[T + C] * 3 + 2] - Centre.Z) < Round;
							if (!In) continue;
							// (WORLD_RIDE_MESH_BIG=m2: which of the square's meshes a flat triangle bigger than that is in)
							if (const char* BigAt = std::getenv("WORLD_RIDE_MESH_BIG"))
							{
								const float* A = &Mesh->Pos[Mesh->Idx[T] * 3]; const float* B = &Mesh->Pos[Mesh->Idx[T + 1] * 3]; const float* Cc = &Mesh->Pos[Mesh->Idx[T + 2] * 3];
								const double Ux = B[0] - A[0], Uz = B[2] - A[2], Vx = Cc[0] - A[0], Vz = Cc[2] - A[2];
								const double Area = std::fabs(Ux * Vz - Uz * Vx) * 0.5;
								if (Area > std::atof(BigAt))
								{
									const char* Names[8] = {"land", "extra", "walls", "houses", "washed", "water", "roofs", "brick"};
									int Which = 0;
									for (const RideMesh* M2 : {static_cast<const RideMesh*>(&Land), Extra, Walls, Houses, Washed, Wet, Tops, Brick}) { if (M2 == Mesh) break; ++Which; }
									std::printf("big triangle %.0f m2 in %s at %.0f,%.0f height %.1f\n", Area, Names[Which], Mesh->OriginX + A[0] - Centre.X, Mesh->OriginZ + A[2] - Centre.Z, double(A[1]));
								}
							}
							for (int C = 0; C < 3; ++C)
							{
								const uint32_t V = Mesh->Idx[T + C];
								double Cr = Mesh->Col[V * 3], Cg = Mesh->Col[V * 3 + 1], Cb = Mesh->Col[V * 3 + 2];
								if (Masks)
								{
									const double Lit = Cr * 2.0 * (1.0 + 0.25 * Cb);
									Cr = 0.235 * Lit; Cg = 0.225 * Lit; Cb = 0.205 * Lit;
									// ([towns stage 5] the houses' stone in the square's own tint)
									if (Mesh == Houses && Extra) { Cr *= Extra->MasonryTint.R; Cg *= Extra->MasonryTint.G; Cb *= Extra->MasonryTint.B; }
									else if (Mesh == Walls && Extra) { Cr *= Extra->StoneTint.R; Cg *= Extra->StoneTint.G; Cb *= Extra->StoneTint.B; }
								}
								// ([house foot] the walls' dirt as M_RideRender and M_RideBrick lay it from the alpha; a stone house's moss)
								if ((Mesh == Washed || Mesh == Brick || Mesh == Houses) && Mesh->Alpha.size() > V)
								{
									const double A = Mesh->Alpha[V];
									if (Mesh == Houses) { Cr += (0.045 - Cr) * A * 0.6; Cg += (0.055 - Cg) * A * 0.6; Cb += (0.025 - Cb) * A * 0.6; }
									else { Cr *= 1.0 - 0.58 * A; Cg *= 1.0 - 0.58 * A; Cb *= 1.0 - 0.67 * A; }
								}
								std::snprintf(Buf, sizeof(Buf), "%.3f %.3f %.3f %.3f %.3f %.3f\n", Mesh->OriginX + Mesh->Pos[V * 3] - Centre.X, Mesh->OriginZ + Mesh->Pos[V * 3 + 2] - Centre.Z, double(Mesh->Pos[V * 3 + 1]),
									Cr, Cg, Cb);
								Text += Buf;
							}
						}
					}
				}
		}
		// (and with WORLD_RIDE_MESH_R, the scenery standing there: traffic lights lit as at WORLD_RIDE_SIGNALS seconds)
		if (std::getenv("WORLD_RIDE_MESH_R") != nullptr)
		{
			const double Round = std::atof(std::getenv("WORLD_RIDE_MESH_R"));
			const double Clock = std::getenv("WORLD_RIDE_SIGNALS") != nullptr ? std::atof(std::getenv("WORLD_RIDE_SIGNALS")) : 0.0;
			for (double Tz = std::floor((Centre.Z - Round) / 64.0) * 64.0; Tz < Centre.Z + Round; Tz += 64.0)
				for (double Tx = std::floor((Centre.X - Round) / 64.0) * 64.0; Tx < Centre.X + Round; Tx += 64.0)
				{
					RideMesh Stands;
					Plan->SceneryTile(Tx, Tz, 64.0, 2.0, Stands);
					{
						// ([everyday kits stage 4] the farmyards' things, which the game places with the road's props)
						std::vector<RideProp> Yard;
						Plan->PropsTile(Tx, Tz, 64.0, Yard);
						for (const RideProp& P : Yard)
							if ((P.Kind >= RidePlan::PropFarmBales && P.Kind <= RidePlan::PropVillageSign) || (P.Kind >= RidePlan::PropCoastBeachHut && P.Kind <= RidePlan::PropRoadCafeSign) || (P.Kind >= RidePlan::PropMachCombine && P.Kind <= RidePlan::PropMachCultivator) || P.Kind == RidePlan::PropPicnicTable
								|| (P.Kind >= RidePlan::PropFastGantry && P.Kind <= RidePlan::PropFastMarker))   // ([stage 8] the fast road set's gantries and roadside things)
							{
								std::snprintf(Buf, sizeof(Buf), "%s %d %.3f %.3f %.3f %.4f %.4f %.4f %.4f %.4f\n", RidePlan::PropName(P.Kind), int(P.Variant), Tx + P.X - Centre.X,
									Tz + P.Z - Centre.Z, double(P.Y), double(P.Yaw), double(P.Pitch), double(P.Stretch), double(P.Scale), double(P.Across));
								KitPropText += Buf;
							}
						// ([everyday kits stage 9] the power set's models, which SkylineTile lays near: ... stretch scale)
						RideMesh Sky;
						Sky.OriginX = Tx;
						Sky.OriginZ = Tz;
						Plan->SkylineTile(Tx, Tz, 64.0, 2, Sky);
						for (const RideProp& P : Sky.Props)
						{
							std::snprintf(Buf, sizeof(Buf), "%s %d %.3f %.3f %.3f %.4f %.4f %.4f %.4f\n", RidePlan::PropName(P.Kind), int(P.Variant), Sky.OriginX + P.X - Centre.X,
								Sky.OriginZ + P.Z - Centre.Z, double(P.Y), double(P.Yaw), double(P.Pitch), double(P.Stretch), double(P.Scale));
							KitPropText += Buf;
						}
					}
					// (the facade kit's models there, a line each, to WORLD_RIDE_MESH.props: name size x z y yaw, 9 colours)
					for (const RideProp& P : Stands.Props)
					{
						// ([build 154] and the dry stone walls' lengths and heads, to WORLD_RIDE_MESH.walls: name variant x z y yaw pitch stretch)
						if (P.Kind == RidePlan::PropWallStone || P.Kind == RidePlan::PropWallEnd)
						{
							std::snprintf(Buf, sizeof(Buf), "%s %d %.3f %.3f %.3f %.4f %.4f %.4f\n", RidePlan::PropName(P.Kind), int(P.Variant), Stands.OriginX + P.X - Centre.X,
								Stands.OriginZ + P.Z - Centre.Z, double(P.Y), double(P.Yaw), double(P.Pitch), double(P.Stretch));
							WallText += Buf;
							continue;
						}
						if (!P.Facade)
						{
							// ([everyday kits] the prop kit's other models, to WORLD_RIDE_MESH.kitprops: name variant x z y yaw pitch stretch
							// scale across)
							std::snprintf(Buf, sizeof(Buf), "%s %d %.3f %.3f %.3f %.4f %.4f %.4f %.4f %.4f\n", RidePlan::PropName(P.Kind), int(P.Variant), Stands.OriginX + P.X - Centre.X,
								Stands.OriginZ + P.Z - Centre.Z, double(P.Y), double(P.Yaw), double(P.Pitch), double(P.Stretch), double(P.Scale), double(P.Across));
							KitPropText += Buf;
							continue;
						}
						std::snprintf(Buf, sizeof(Buf), "%s %d %.3f %.3f %.3f %.4f", RidePlan::PropName(P.Kind), int(P.Variant), Stands.OriginX + P.X - Centre.X, Stands.OriginZ + P.Z - Centre.Z, double(P.Y), double(P.Yaw));
						PropText += Buf;
						for (const float Tc : P.Tint) { std::snprintf(Buf, sizeof(Buf), " %.3f", double(Tc)); PropText += Buf; }
						PropText += "\n";
					}
					const RideMesh* Extra = Stands.Extra.get();
					for (const RideMesh* Mesh : std::initializer_list<const RideMesh*>{&Stands, Extra, Stands.Signals.get(), Extra ? Extra->Signals.get() : nullptr, Stands.Signs.get()})
					{
						if (Mesh == nullptr) continue;
						const bool Lamps = Mesh == Stands.Signals.get() || (Extra && Mesh == Extra->Signals.get());
						for (size_t T = 0; T + 2 < Mesh->Idx.size(); T += 3)
						{
							bool In = false;
							for (int C = 0; C < 3; ++C) In = In || std::hypot(Mesh->OriginX + Mesh->Pos[Mesh->Idx[T + C] * 3] - Centre.X, Mesh->OriginZ + Mesh->Pos[Mesh->Idx[T + C] * 3 + 2] - Centre.Z) < Round;
							if (!In) continue;
							for (int C = 0; C < 3; ++C)
							{
								const uint32_t V = Mesh->Idx[T + C];
								double Cr = Mesh->Col[V * 3], Cg = Mesh->Col[V * 3 + 1], Cb = Mesh->Col[V * 3 + 2];
								if (Lamps && Mesh->Uv.size() >= V * 2 + 2)
								{
									// (as M_RideSignal lights them)
									const double Tc = std::fmod((Clock + Mesh->Uv[V * 2]) / RidePlan::SignalCycle, 1.0);
									const int Lamp = int(std::lround(Mesh->Uv[V * 2 + 1]));
									const bool Red = Tc < 0.55, Amber = (Tc >= 0.5 && Tc < 0.55) || Tc >= 0.95, Green = Tc >= 0.55 && Tc < 0.95;
									const bool On = Lamp == RidePlan::SignalRed ? Red : Lamp == RidePlan::SignalAmber ? Amber : Lamp == RidePlan::SignalGreen ? Green : std::fmod(Clock * 0.8, 1.0) < 0.5;
									const double K = On ? 1.0 : 0.15;
									Cr *= K; Cg *= K; Cb *= K;
								}
								std::snprintf(Buf, sizeof(Buf), "%.3f %.3f %.3f %.3f %.3f %.3f\n", Mesh->OriginX + Mesh->Pos[V * 3] - Centre.X, Mesh->OriginZ + Mesh->Pos[V * 3 + 2] - Centre.Z, double(Mesh->Pos[V * 3 + 1]), Cr, Cg, Cb);
								Text += Buf;
							}
						}
					}
				}
		}
		if (std::getenv("WORLD_RIDE_MESH_R") != nullptr) Text += TurfText;
		Files::Write(std::getenv("WORLD_RIDE_MESH"), Text);
		if (!PlantText.empty()) Files::Write(std::string(std::getenv("WORLD_RIDE_MESH")) + ".plants", PlantText);
		if (!RoadUvText.empty()) Files::Write(std::string(std::getenv("WORLD_RIDE_MESH")) + ".road", RoadUvText);
		// [real water] (with WORLD_RIDE_MESH_R: the land's and the water's vertices with their UV1 and alpha, to
		// WORLD_RIDE_MESH.uv1: L|W x z y u0 v0 u1 v1 alpha, for the water's pictures)
		if (std::getenv("WORLD_RIDE_MESH_R") != nullptr)
		{
			const double Round = std::atof(std::getenv("WORLD_RIDE_MESH_R"));
			std::string Uvs;
			// ([real water] WORLD_RIDE_MESH_TILE=1024: the game's next squares out instead, 8 m apart, 400 m to 1.5 km off)
			const double TileM = std::getenv("WORLD_RIDE_MESH_TILE") != nullptr ? std::atof(std::getenv("WORLD_RIDE_MESH_TILE")) : 256.0;
			const int TileCells = TileM > 300.0 ? 128 : 64;
			for (double Tz = std::floor((Centre.Z - Round) / TileM) * TileM; Tz < Centre.Z + Round; Tz += TileM)
				for (double Tx = std::floor((Centre.X - Round) / TileM) * TileM; Tx < Centre.X + Round; Tx += TileM)
				{
					RideMesh Land;
					Plan->LandTile(Tx, Tz, TileM, TileCells, Land);
					for (const RideMesh* Mesh : {static_cast<const RideMesh*>(&Land), static_cast<const RideMesh*>(Land.Water.get())})
					{
						if (Mesh == nullptr) continue;
						for (size_t T = 0; T + 2 < Mesh->Idx.size(); T += 3)
							for (int C = 0; C < 3; ++C)
							{
								const uint32_t V = Mesh->Idx[T + C];
								const bool U1 = Mesh->Uv1.size() >= Mesh->Vertices() * 2, Al = Mesh->Alpha.size() >= Mesh->Vertices();
								char Line[256];
								std::snprintf(Line, sizeof(Line), "%c %.3f %.3f %.3f %.4f %.4f %.3f %.3f %.3f\n", Mesh == &Land ? 'L' : 'W', Mesh->OriginX + Mesh->Pos[V * 3] - Centre.X,
									Mesh->OriginZ + Mesh->Pos[V * 3 + 2] - Centre.Z, double(Mesh->Pos[V * 3 + 1]), double(Mesh->Uv[V * 2]), double(Mesh->Uv[V * 2 + 1]),
									U1 ? double(Mesh->Uv1[V * 2]) : 0.0, U1 ? double(Mesh->Uv1[V * 2 + 1]) : 0.0, Al ? double(Mesh->Alpha[V]) : 1.0);
								Uvs += Line;
							}
					}
				}
			Files::Write(std::string(std::getenv("WORLD_RIDE_MESH")) + ".uv1", Uvs);
		}
		if (!PropText.empty()) Files::Write(std::string(std::getenv("WORLD_RIDE_MESH")) + ".props", PropText);
		if (!WallText.empty()) Files::Write(std::string(std::getenv("WORLD_RIDE_MESH")) + ".walls", WallText);
		if (!KitPropText.empty()) Files::Write(std::string(std::getenv("WORLD_RIDE_MESH")) + ".kitprops", KitPropText);
		// [circuits] (the circuits' trackside kit within WORLD_RIDE_MESH_R, to WORLD_RIDE_MESH.trackside: name variant x z y yaw pitch length)
		if (std::getenv("WORLD_RIDE_MESH_R") != nullptr && Plan->CircuitIx)
		{
			const double Round = std::atof(std::getenv("WORLD_RIDE_MESH_R"));
			std::string Side;
			for (const CircuitIndex::Prop& Pr : Plan->CircuitIx->Props)
			{
				if (Pr.At.DistanceTo(Centre) > Round) continue;
				const double Y = Plan->Ground(Pr.At.X, Pr.At.Z);
				double Pitch = 0.0;
				if (Pr.Length > 0.0)
				{
					const double Y1 = Plan->Ground(Pr.At.X + std::cos(Pr.Yaw) * Pr.Length, Pr.At.Z + std::sin(Pr.Yaw) * Pr.Length);
					if (!std::isnan(Y1) && !std::isnan(Y)) Pitch = std::atan2(Y1 - Y, Pr.Length);
				}
				std::snprintf(Buf, sizeof(Buf), "%s %d %.3f %.3f %.3f %.4f %.4f %.3f\n", RidePlan::PropName(Pr.Kind), Pr.Variant, Pr.At.X - Centre.X, Pr.At.Z - Centre.Z, Y, Pr.Yaw, Pitch, Pr.Length);
				Side += Buf;
			}
			Files::Write(std::string(std::getenv("WORLD_RIDE_MESH")) + ".trackside", Side);
		}
	}
	{
		// [OSM stage 3] What the map says of the buildings: how many of each kind the baker gave, and
		// the share with a mapped class, roof shape, roof or wall material (matched by position, as
		// BuildingsTile matches them).
		static const char* Kinds[8] = {"house", "shed", "barn", "shop", "block", "industrial", "worship", "civic"};
		const Region& G = Plan->Area.Roads;
		int ByKind[9] = {}, Classed = 0, Shaped = 0, Material = 0;
		std::map<std::string, int> Classes;
		std::unordered_map<long long, std::vector<int>> LookAt;
		const auto Key = [](double X, double Z) { return static_cast<long long>(std::floor(X / 64.0)) * 4000037LL + static_cast<long long>(std::floor(Z / 64.0)); };
		for (size_t L = 0; L < G.Scenery.Buildings.size(); ++L) LookAt[Key(G.Scenery.Buildings[L].At.X, G.Scenery.Buildings[L].At.Z)].push_back(int(L));
		for (const Building& B : G.Buildings)
		{
			const int K = !B.More.empty() && B.More[0] >= 0 && B.More[0] < 8 ? int(B.More[0]) : 8;
			++ByKind[K];
			const double Cs = std::cos(B.Yaw), Sn = std::sin(B.Yaw);
			const BuildingLook* Tags = nullptr;
			for (int Dz = -1; Dz <= 1 && !Tags; ++Dz)
				for (int Dx = -1; Dx <= 1 && !Tags; ++Dx)
				{
					const auto It = LookAt.find(Key(B.X + Dx * 64.0, B.Z + Dz * 64.0));
					if (It == LookAt.end()) continue;
					for (int L : It->second)
					{
						const BuildingLook& Lo = G.Scenery.Buildings[size_t(L)];
						const double Ddx = Lo.At.X - B.X, Ddz = Lo.At.Z - B.Z;
						if (std::fabs(Ddx * Cs - Ddz * Sn) <= B.W * 0.5 + 0.5 && std::fabs(Ddx * Sn + Ddz * Cs) <= B.D * 0.5 + 0.5) { Tags = &Lo; break; }
					}
				}
			if (!Tags) continue;
			if (!Tags->Words[0].empty() && Tags->Words[0] != "yes") { ++Classed; ++Classes[Tags->Words[0]]; }
			Shaped += Tags->Words[1].empty() ? 0 : 1;
			Material += Tags->Words[3].empty() && Tags->Words[4].empty() ? 0 : 1;
		}
		const double All = std::max<size_t>(1, G.Buildings.size());
		std::printf("Buildings: %zu (", G.Buildings.size());
		for (int K = 0; K < 8; ++K) std::printf("%s%s %d", K ? ", " : "", Kinds[K], ByKind[K]);
		std::printf("); mapped: class %.1f%%, roof shape %.1f%%, material %.1f%%\n", 100.0 * Classed / All, 100.0 * Shaped / All, 100.0 * Material / All);
		std::vector<std::pair<int, std::string>> Top;
		for (const auto& C : Classes) Top.emplace_back(-C.second, C.first);
		std::sort(Top.begin(), Top.end());
		std::printf("  mapped classes:");
		for (size_t I = 0; I < Top.size() && I < 12; ++I) std::printf(" %s %d", Top[I].second.c_str(), -Top[I].first);
		std::printf("\n");
	}
	{
		// [towns stage 1] Which squares took a town's look, and from what.
		std::map<std::string, int> From;
		for (const auto& Sq : Plan->TownGrid) ++From[Plan->TownSources[size_t(Sq.second)]];
		std::printf("Town looks: %zu km squares (%d counted from tags, %d of the table's towns):", Plan->TownGrid.size(), Plan->TownsCounted, Plan->TownsTabled);
		for (const auto& F : From) std::printf(" %s x%d;", F.first.c_str(), F.second);
		std::printf("\n");
		for (size_t I = 0; I < Plan->TownLooks.size() && I < 6; ++I)
		{
			const LocalLook& L = Plan->TownLooks[I];
			std::printf("  %s: brick %.2f render %.2f (stone the rest); tile %.2f stone slate %.2f thatch %.2f (slate the rest); brick colour %.3f %.3f %.3f\n", Plan->TownSources[I].c_str(),
				double(L.BrickShare), double(L.RenderShare), double(L.TileShare), double(L.StoneSlateShare), double(L.ThatchShare), double(L.BrickColour.R), double(L.BrickColour.G), double(L.BrickColour.B));
		}
		// [towns stage 2] The towers.
		int Tall = 0, Parts = 0;
		for (const RidePlan::TowerShape& T : Plan->TowerShapes) { Tall += T.Top >= 40.0 ? 1 : 0; Parts += !T.Group.empty() && T.Group != T.Id ? 1 : 0; }
		int Under = 0;
		for (const Building& B : Plan->Area.Roads.Buildings) Under += Plan->UnderTower(B.X, B.Z) ? 1 : 0;
		std::printf("Towers: %zu (%d 40 m or more, %d parts, %d outlines drawn as their parts, %d heights guessed); %d box buildings left to them\n", Plan->TowerShapes.size(), Tall, Parts,
			Plan->TowersOutlines, Plan->TowersGuessed, Under);
	}
	{
		// [junction priority] (each junction of the map the ride passes with a through road: where the ride gives way)
		int CameMinor = 0, OntoMinor = 0, Through = 0;
		for (const RidePlan::JunctionRule& J : Plan->Junctions)
		{
			CameMinor += J.CameMinor ? 1 : 0;
			OntoMinor += J.OntoMinor ? 1 : 0;
			Through += !J.CameMinor && !J.OntoMinor ? 1 : 0;
			if (std::getenv("WORLD_RIDE_JUNCTIONS") && (J.CameMinor || J.OntoMinor))
			{
				const Geo NodeAt = Frame(Plan->Area.Roads.FrameLat, Plan->Area.Roads.FrameLon).ToGeo(Plan->Area.Roads.Nodes[size_t(J.Node)].X, Plan->Area.Roads.Nodes[size_t(J.Node)].Z);
				std::printf("  junction at %.0f m (%.5f,%.5f): %s %s, turn %.0f deg, %s -> %s\n", J.Along, NodeAt.Lat, NodeAt.Lon, J.CameMinor ? "comes in giving way" : "comes in on the through road",
					J.OntoMinor ? "leaves by a road that gives way" : "leaves on the through road", J.Turn * 57.3,
					Plan->Area.Roads.ClassOf(J.Came).c_str(), Plan->Area.Roads.ClassOf(J.Onto).c_str());
			}
		}
		std::printf("Junctions: %zu with a through road; the ride on it through %d, comes in giving way at %d, leaves by a lesser road at %d; %d give-way lines on its own road\n",
			Plan->Junctions.size(), Through, CameMinor, OntoMinor, Plan->JunctionGiveWayCount);
		// [junction priority 168]
		int Ahead = 0, Stops = 0;
		for (const RidePlan::MappedMark& M : Plan->MainMapped)
			if (M.Dir > 0 && (M.Kind == "give_way" || M.Kind == "stop")) { ++Ahead; Stops += M.Kind == "stop" ? 1 : 0; }
		std::printf("Junctions: the through road's lines painted across the ride's at %d (%zu pieces); %d Give Way and Stop signs; %d lines the sat nav warns of (%d stops)\n",
			Plan->JunctionThroughCount, Plan->JunctionPaint.size(), Plan->JunctionSignCount, Ahead, Stops);
		std::printf("Junctions: the through road's far edge drawn on across at %zu\n", Plan->FarEdges.size());
		if (std::getenv("WORLD_RIDE_JUNCTIONS"))
			for (const auto& F : Plan->FarEdges)
				std::printf("  far edge of road %lld end %lld: corner %+.0f, along the ride %.1f to %.1f m, %zu points\n", F.first / 2, F.first % 2, F.second.Sigma, F.second.RideFrom, F.second.RideTo, F.second.Pts.size());
	}
	for (const std::string& Note : Plan->TakeOutlineNotes()) std::printf("Outlines: %s\n", Note.c_str());   // [LiDAR stage 2]
	{
		// [OSM stage 1] The road's facts: the limit all along it, the stops, the place at the start.
		std::printf("Limits along the ride (%s):\n", Plan->Britain() ? "mph" : "km/h");
		for (const RidePlan::LimitStretch& L : Plan->Limits)
		{
			bool National = false;
			const int Shown = Plan->ShownLimit(L.Kmh, &National);
			const RidePlan::RoadFact* F = Plan->FactAt((L.From + L.To) * 0.5);
			std::printf("  %6.2f-%6.2f km  %3d%s%s  %s\n", L.From / 1000.0, L.To / 1000.0, Shown, National ? " (national)" : "", L.Assumed ? " assumed" : "",
				F != nullptr ? F->Name.c_str() : "");
		}
		std::printf("Limit signs: %d roundels, %d national\n", Plan->FurnitureCount(RidePlan::Limit30), Plan->FurnitureCount(RidePlan::LimitNational));
		{
			// [OSM stage 6B] the warnings by symbol, and the street name plates
			int BySym[TorqueWorld::SignPlate::SymKinds] = {};
			for (const RidePlan::Furnish& F : Plan->Furniture)
				if (F.Kind == RidePlan::WarnSign && F.Size >= 0.0 && F.Size < TorqueWorld::SignPlate::SymKinds) ++BySym[int(F.Size)];
			std::printf("Warning signs: %d (bends %d, double bends %d, hills %d, junctions %d, roundabouts %d, lights %d, humps %d, cattle grids %d); street name plates %d; direction signs %d before junctions, %d after; %d brown signs, %d fingerposts, %d countdown markers, %d boundary boards\n",
				Plan->FurnitureCount(RidePlan::WarnSign), BySym[0] + BySym[1], BySym[2] + BySym[3], BySym[10] + BySym[11], BySym[4] + BySym[5] + BySym[6] + BySym[7], BySym[8], BySym[9], BySym[12], BySym[14],
				Plan->FurnitureCount(RidePlan::StreetPlate), Plan->FurnitureCount(RidePlan::DirAdvance), Plan->FurnitureCount(RidePlan::DirConfirm), Plan->FurnitureCount(RidePlan::BrownFlag), Plan->FurnitureCount(RidePlan::Fingerpost), Plan->FurnitureCount(RidePlan::Countdown), Plan->FurnitureCount(RidePlan::BoundarySign));
			if (std::getenv("WORLD_RIDE_WARNINGS") != nullptr)
				for (const RidePlan::Furnish& F : Plan->Furniture)
					if (F.Kind == RidePlan::WarnSign || F.Kind == RidePlan::StreetPlate || F.Kind == RidePlan::DirAdvance || F.Kind == RidePlan::DirConfirm || F.Kind == RidePlan::BrownFlag || F.Kind == RidePlan::Fingerpost)
						std::printf("  %s %d %s at %.0f,%.0f facing %.2f,%.2f size %.2f\n", F.Kind == RidePlan::WarnSign ? "warn" : F.Kind == RidePlan::StreetPlate ? "plate" : F.Kind == RidePlan::DirAdvance ? "ads" : F.Kind == RidePlan::DirConfirm ? "confirm" : F.Kind == RidePlan::BrownFlag ? "brown" : "finger", int(F.Size), F.Text.c_str(), F.At.X, F.At.Z, F.Face.X, F.Face.Z, F.Big);
		}
		for (const RidePlan::RideStop& S : Plan->Stops)
			if (S.Kind >= RidePlan::StopInn) std::printf("  stop %s at %.2f km: %s\n", RidePlan::StopName(S.Kind), S.Along / 1000.0, S.Name.c_str());
		const RidePlan::RideNav N0 = Plan->NavAt(Plan->Road[0].At.X, Plan->Road[0].At.Z);
		std::printf("At the start: %s, limit %d%s, road '%s'; ride time %.0f min\n", N0.Place.c_str(), N0.Limit, N0.LimitMph ? " mph" : " km/h", N0.Road.c_str(),
			Plan->Summary().Minutes);
		std::printf("On the way: %s\n", Plan->Summary().StopsLine.c_str());
	}
	if (std::getenv("WORLD_RIDE_DUMP") != nullptr)
	{
		// Every road's knots (x z height half), a road a line, for a picture.
		std::string Text;
		char Buf[96];
		for (const int W : LaidRoads(*Plan))
		{
			for (const RoadPoint& P : Plan->RoadOf(W))
			{
				std::snprintf(Buf, sizeof(Buf), "%.2f %.2f %.2f %.2f ", P.At.X, P.At.Z, P.Height, P.Half);
				Text += Buf;
			}
			Text += "\n";
		}
		Files::Write(std::getenv("WORLD_RIDE_DUMP"), Text);
	}
	if (Argc == 2) Files::Write(Files::Join(Root, "route.json"), Plan->RouteJson());
	return 0;
}
