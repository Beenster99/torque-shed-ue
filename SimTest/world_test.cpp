// Reading the real world (Ride UK stage 1): the grid and map-tile maths, the height tiles' pictures
// (WebP lossless and PNG, read by the game's own code), two cells of the world store stitched into
// one road graph, and the ground's height, each checked against what the Godot game answers on the
// same files (data/world/godot_world.json, written by Tools/make_godot_reference.py --world).
#include "WorldFerries.h"
#include "WorldRideHouseKit.h"
#include "CellStore.h"
#include "FitJson.h"
#include "HeightTiles.h"
#include "WorldFiles.h"
#include "WorldGeo.h"
#include "WorldImage.h"
#include "WorldInflate.h"
#include "WorldLoad.h"
#include "WorldRide.h"
#include "WorldRideChurches.h"
#include "WorldRideWarehouses.h"
#include "WorldRideFarms.h"
#include "WorldRideVillage.h"
#include "WorldCache.h"
#include "WorldRideDiary.h"
#include "WorldRideSigns.h"
#include "WorldRoadLine.h"
#include "WorldRouteMap.h"
#include "WorldRegion.h"
#include "WorldRideForecourtKit.h"
#include "WorldSha256.h"
#include "WorldTerrain.h"
#include "WorldZip.h"

#include <algorithm>
#include <chrono>
#include <map>
#include <set>
#include <cmath>
#include <functional>
#include <cstdlib>
#include <cstdio>
#include <string>
#include <thread>
#include <mutex>
#include <atomic>

using namespace TorqueWorld;
using TorqueFit::Json;

static int Fails = 0;
static void Check(bool Ok, const char* What)
{
	std::printf("%s  %s\n", Ok ? "ok  " : "FAIL", What);
	if (!Ok) ++Fails;
}
static bool Near(double A, double B, double Tol) { return std::fabs(A - B) <= Tol; }
static const std::string Data = TORQUE_WORLD_DATA;
static double Num(const Json& Row, size_t I) { return Row.A[I].N; }
// A height Godot wrote: null where it had none.
static bool SameHeight(const Json& Want, double Got, double Tol, double& Worst)
{
	if (Want.IsNull()) return std::isnan(Got);
	if (std::isnan(Got)) return false;
	Worst = std::fmax(Worst, std::fabs(Want.N - Got));
	return std::fabs(Want.N - Got) <= Tol;
}

// [ride anywhere] The roads laid with a plan (those near its road), the first few with the ride's own,
// and the junctions along it (its blocks laid first).
static std::vector<int> FirstRoads(const TorqueWorld::RidePlan& P, size_t Most)
{
	std::vector<int> Out = {0};
	for (int W : P.PlanSides())
	{
		if (Out.size() >= Most) break;
		Out.push_back(W);
	}
	return Out;
}

static std::vector<std::reference_wrapper<const TorqueWorld::RidePlan::SideRoad>> PlanSideRoads(const TorqueWorld::RidePlan& P)
{
	std::vector<std::reference_wrapper<const TorqueWorld::RidePlan::SideRoad>> Out;
	for (int W : P.PlanSides()) Out.push_back(std::cref(*P.SideOf(W)));
	return Out;
}

static std::vector<TorqueWorld::RidePlan::Knot> LaidKnots(const TorqueWorld::RidePlan& P)
{
	TorqueWorld::Rect Box;
	Box.X0 = Box.Z0 = 1e18;
	Box.X1 = Box.Z1 = -1e18;
	for (const TorqueWorld::RoadPoint& R : P.Road)
	{
		Box.X0 = std::fmin(Box.X0, R.At.X - 300.0); Box.X1 = std::fmax(Box.X1, R.At.X + 300.0);
		Box.Z0 = std::fmin(Box.Z0, R.At.Z - 300.0); Box.Z1 = std::fmax(Box.Z1, R.At.Z + 300.0);
	}
	P.LayBlocks(Box);
	return P.KnotsLaid();
}

int main()
{
	if (const char* Wh = std::getenv("WORLD_RIDE_WHOLE"); Wh && std::string(Wh) == "0") TorqueWorld::RidePlan::WholeJunctions = false;   // [smooth junctions] (the old drawing, to compare)
	if (const char* Et = std::getenv("WORLD_RIDE_EDGETRUE"); Et && std::string(Et) == "0") TorqueWorld::RidePlan::EdgeTrueRide = false;   // [road rulebook stage 3a] (the old one-piece ride line, to compare)
	Json Ref;
	std::string Text;
	// [towns stage 1] (the famous towns' looks, as the game sets them before any ride)
	std::string TownText;
	const bool TownsRead = Files::Read(Files::Join(TORQUE_REPO_DATA, "RideUK/town_looks.json"), TownText) && SetTownTable(TownText);
	// [towns stage 5] (the materials atlas)
	std::string AtlasText;
	const bool AtlasRead = Files::Read(Files::Join(TORQUE_REPO_DATA, "RideUK/materials_atlas.json"), AtlasText) && SetMaterialsAtlas(AtlasText);
	// [towns stage 4] (the house types)
	std::string TypesText;
	const bool TypesRead = Files::Read(Files::Join(TORQUE_REPO_DATA, "RideUK/house_types.json"), TypesText) && SetHouseTypes(TypesText);
	// [forecourts] The forecourt kit: read; six liveries; a three-island canopy, a pump island and a mirrored
	// kiosk end laid on a forecourt turned 40 degrees on a slope, inside where they belong, feet on the ground,
	// fewer triangles at each step out, lit parts only in the night mesh.
	{
		std::string FcText, FcBin;
		const bool FcRead = Files::Read(Files::Join(TORQUE_REPO_DATA, "RideUK/forecourt_kit.json"), FcText) && Files::Read(Files::Join(TORQUE_REPO_DATA, "RideUK/forecourt_kit.bin"), FcBin)
			&& SetForecourtKit(FcText, FcBin);
		const std::shared_ptr<const ForecourtKit> Fk = ForecourtKitNow();
		bool Ok = FcRead && Fk && Fk->Liveries.size() == 6 && Fk->Piece("canopy_3") >= 0 && Fk->Piece("island") >= 0;
		size_t Tris[3] = {0, 0, 0}, NightTris = 0;
		double Worst = 0.0, WorstFoot = 0.0;
		const double A = 0.6981317007977318;
		ForecourtFrame Fr;
		Fr.Ex = 500.0; Fr.Ez = -300.0; Fr.Ux = std::cos(A); Fr.Uz = std::sin(A); Fr.Vx = -std::sin(A); Fr.Vz = std::cos(A);
		const std::function<double(double, double)> Slope = [](double U, double V) { return 100.0 + U * 0.05 + V * 0.03; };
		for (int Need = 0; Ok && Need <= 2; ++Need)
		{
			RideMesh M;
			M.OriginX = 480.0;
			M.OriginZ = -290.0;
			ForecourtPlace Canopy;
			Canopy.Base = 100.0;
			Tris[size_t(Need)] += LayForecourtPiece(Fk->Pieces[size_t(Fk->Piece("canopy_3"))], Fr, Canopy, Slope, Fk->Liveries[0], Need, M);
			ForecourtPlace Isl;
			Isl.Ou = 6.5; Isl.Ov = 9.5; Isl.Base = Slope(6.5, 9.5);
			Tris[size_t(Need)] += LayForecourtPiece(Fk->Pieces[size_t(Fk->Piece("island"))], Fr, Isl, Slope, Fk->Liveries[1], Need, M);
			ForecourtPlace End;
			End.Ou = -5.0; End.Ov = 15.5; End.Xu = -1.0; End.Base = Slope(-5.0, 15.5);
			Tris[size_t(Need)] += LayForecourtPiece(Fk->Pieces[size_t(Fk->Piece("kiosk_glass_end"))], Fr, End, Slope, Fk->Liveries[1], Need, M);
			if (M.Night) NightTris = std::max(NightTris, M.Night->Idx.size() / 3);
			for (const RideMesh* Mi : {&M, M.Roofing.get(), M.Brickwork.get(), M.Render.get(), M.Night.get()})
			{
				if (!Mi) continue;
				Ok = Ok && Mi->Alpha.size() == Mi->Vertices() && Mi->Col.size() == Mi->Vertices() * 3 && Mi->Uv.size() == Mi->Vertices() * 2 && Mi->Nrm.size() == Mi->Pos.size();
				for (const uint32_t I : Mi->Idx) Ok = Ok && I < Mi->Vertices();
				for (size_t V = 0; V < Mi->Vertices(); ++V)
				{
					const double Rx = Mi->Pos[V * 3] + Mi->OriginX - Fr.Ex, Rz = Mi->Pos[V * 3 + 2] + Mi->OriginZ - Fr.Ez, Y = Mi->Pos[V * 3 + 1];
					const double U = Rx * Fr.Ux + Rz * Fr.Uz, Vo = Rx * Fr.Vx + Rz * Fr.Vz;
					// (all of it on the forecourt: 21.5 m along, 4 to 22.5 m out; nothing below the slope by more than a foot's run)
					Worst = std::fmax(Worst, std::fmax(std::fmax(-11.0 - U, U - 11.0), std::fmax(3.9 - Vo, Vo - 22.5)));
					WorstFoot = std::fmax(WorstFoot, Slope(U, Vo) - 0.62 - Y);
				}
			}
		}
		Ok = Ok && Worst < 0.05 && WorstFoot < 1.0 && Tris[0] > Tris[1] && Tris[1] > Tris[2] && Tris[2] > 100 && NightTris > 0;
		std::printf("      forecourt kit: %s, %zu pieces, %zu liveries; canopy + island + kiosk end %zu / %zu / %zu triangles (%zu lit), %.2f m past the forecourt, %.2f m below the ground\n",
			FcRead ? "read" : "unreadable", Fk ? Fk->Pieces.size() : size_t(0), Fk ? Fk->Liveries.size() : size_t(0), Tris[0], Tris[1], Tris[2], NightTris, Worst, WorstFoot);
		Check(Ok, "forecourt kit: pieces and six liveries read; laid turned and on a slope inside the forecourt, feet on the ground, fewer triangles further off, lights in the night mesh");
	}
	// [churches stage 3] (the church kit: read, a church and a chapel chosen for a building, built whole into the meshes)
	{
		std::string KitText, KitBin;
		const bool KitRead = Files::Read(Files::Join(TORQUE_REPO_DATA, "RideUK/church_kit.json"), KitText) && Files::Read(Files::Join(TORQUE_REPO_DATA, "RideUK/church_kit.bin"), KitBin)
			&& SetChurchKit(KitText, KitBin);
		const std::shared_ptr<const ChurchKit> Kit = ChurchKitNow();
		bool Ok = KitRead && Kit && Kit->Models.size() == 48;
		double Along = 0.0, Across = 0.0;
		bool Whole = false;
		const int Church = Ok ? Kit->Pick("dales", false, false, 26.0, 9.0, 0.3, 0.9, Along, Across, Whole) : -1;
		const int Chapel = Ok ? Kit->Pick("wales", false, true, 15.0, 11.5, 0.6, 0.9, Along, Across, Whole) : -1;
		Ok = Ok && Church >= 0 && Kit->Models[size_t(Church)].Kind == "church" && Chapel >= 0 && Kit->Models[size_t(Chapel)].Kind != "church";
		Ok = Ok && Kit->NameKind("Hall Green Baptist Church") == 1 && Kit->NameKind("St Michael and All Angels Church") == 0 && Kit->NameKind("Central Mosque") == 2;
		// [churches stage 4] (a Catholic church in the Dales from the Victorian ones; a Friends' meeting house; a cross-shaped outline's transepts)
		const auto Has = [&](int M, const char* Tag) { return M >= 0 && std::find(Kit->Models[size_t(M)].Tags.begin(), Kit->Models[size_t(M)].Tags.end(), Tag) != Kit->Models[size_t(M)].Tags.end(); };
		const int Catholic = Ok ? Kit->Pick("dales", false, false, 22.0, 9.0, 0.3, 0.9, Along, Across, Whole, {Kit->NameFaith("St Mary's Catholic Church")}) : -1;
		const int Meeting = Ok ? Kit->Pick("dales", false, true, 14.0, 8.0, 0.3, 0.9, Along, Across, Whole, {Kit->NameFaith("Friends Meeting House")}) : -1;
		const int Cross = Ok ? Kit->Pick("dales", false, false, 30.0, 16.0, 0.3, 0.9, Along, Across, Whole, {"cross"}) : -1;
		const int Plain = Ok ? Kit->Pick("dales", false, true, 14.0, 8.0, 0.3, 0.9, Along, Across, Whole) : -1;
		Ok = Ok && Has(Catholic, "catholic") && Meeting >= 0 && Kit->Models[size_t(Meeting)].Kind == "meeting" && Has(Cross, "cross") && Plain >= 0
			&& Kit->Models[size_t(Plain)].Kind != "meeting" && Kit->NameFaith("St Michael and All Angels Church").empty();
		// [churches stage 6] (every church tagged by what stands over its nave, towers and spires among them; a spire
		// wanted and given; a tower stretched by the LiDAR's top reaching it)
		int Towers = 0, Spires = 0, Bellcotes = 0;
		for (const ChurchModel& M : Kit ? Kit->Models : std::vector<ChurchModel>{})
			if (M.Kind != "yard") (M.Steeple == 2 ? Spires : M.Steeple == 1 ? Towers : Bellcotes) += 1;
		const int Spired = Ok ? Kit->Pick("town", true, false, 30.0, 12.0, 0.3, 0.9, Along, Across, Whole, {"spire"}) : -1;
		int Towered = -1;
		for (size_t M = 0; Kit && M < Kit->Models.size(); ++M)
			if (Kit->Models[M].Steeple == 1) { Towered = int(M); break; }
		double StretchedTop = 0.0;
		if (Towered >= 0)
		{
			const ChurchModel& Tm = Kit->Models[size_t(Towered)];
			RideMesh S0, S1, S2, S3, S4;
			const double Want = Tm.Top + 6.0, K = (Want - Tm.NaveTop) / (Tm.Top - Tm.NaveTop);
			BuildChurch(Tm, true, 0.0, 0.0, 0.0, 0.0, 1.0, 0.0, 1.0, 1.0, 1.0, false, S0, S1, S2, S3, S4, K);
			for (const RideMesh* M : {&S0, &S1, &S2, &S3, &S4})
				for (size_t V = 0; V < M->Vertices(); ++V) StretchedTop = std::fmax(StretchedTop, double(M->Pos[V * 3 + 1]));
			Ok = Ok && std::fabs(StretchedTop - Want) < 0.05;
		}
		std::printf("      church steeples: %d towers, %d spires, %d bellcotes or none; a spire wanted: %s; a tower stretched to %.1f m\n", Towers, Spires, Bellcotes,
			Spired >= 0 ? Kit->Models[size_t(Spired)].Name.c_str() : "-", StretchedTop);
		Ok = Ok && Towers > 5 && Spires > 2 && Bellcotes > 2 && Has(Spired, "spire");
		// (twice into the same meshes, one already holding vertices without alpha: every mesh's alpha whole, every triangle in range)
		RideMesh Out, Washed, Houses, Roofs, Bricks;
		Houses.Pos = {0.0f, 0.0f, 0.0f};
		Houses.Nrm = {0.0f, 1.0f, 0.0f};
		Houses.Uv = {0.0f, 0.0f};
		Houses.Col = {0.5f, 0.8f, 0.3f};
		if (Ok)
			for (const int M : {Church, Chapel})
				BuildChurch(Kit->Models[size_t(M)], true, 10.0, 100.0, 20.0, 98.0, 0.6, 0.8, 1.1, 0.9, 1.0, false, Out, Washed, Houses, Roofs, Bricks);
		size_t Tris = 0;
		for (const RideMesh* M : {&Out, &Washed, &Houses, &Roofs, &Bricks})
		{
			Ok = Ok && M->Alpha.size() == M->Vertices() && M->Col.size() == M->Vertices() * 3 && M->Uv.size() == M->Vertices() * 2 && M->Nrm.size() == M->Vertices() * 3;
			for (const uint32_t I : M->Idx) Ok = Ok && I < M->Vertices();
			Tris += M->Idx.size() / 3;
		}
		Ok = Ok && Houses.Alpha[0] == 1.0f && Roofs.Vertices() > 0 && Houses.Vertices() > 1 && Tris > 2000;
		std::printf("      church kit: %s, %zu churches; church %s, chapel %s; %zu triangles built\n", KitRead ? "read" : "unreadable", Kit ? Kit->Models.size() : size_t(0),
			Church >= 0 ? Kit->Models[size_t(Church)].Name.c_str() : "-", Chapel >= 0 ? Kit->Models[size_t(Chapel)].Name.c_str() : "-", Tris);
		Check(Ok, "church kit: forty-eight read (four of them the churchyards'); a Dales church and a Welsh chapel chosen; names say chapel or no church; Catholic, Friends and cross-shaped ones chosen by their tags; towers, spires and bellcotes told apart, a tower stretched to its height; built with whole alpha");
	}
	// [warehouses] The warehouse kit: read; patterns filled out to any number of bays; a design picked for a big
	// distribution shed, a trade terrace and a retail unit; a shed laid on an oblong 130 x 55 m turned 30 degrees,
	// inside its outline (the roof's overhangs and the docks' shelters a little past it), whole alpha, fewer
	// triangles at each step out.
	{
		std::string WhText, WhBin;
		const bool WhRead = Files::Read(Files::Join(TORQUE_REPO_DATA, "RideUK/warehouse_kit.json"), WhText) && Files::Read(Files::Join(TORQUE_REPO_DATA, "RideUK/warehouse_kit.bin"), WhBin)
			&& SetWarehouseKit(WhText, WhBin);
		const std::shared_ptr<const WarehouseKit> Wk = WarehouseKitNow();
		bool Ok = WhRead && Wk && Wk->Designs.size() == 10;
		Ok = Ok && ExpandBays("OO E D* R", 9) == "OOEDDDDDR" && ExpandBays("OO E D* R", 4) == "OOED" && ExpandBays("T*", 3) == "TTT" && ExpandBays("R .", 4) == "R...";
		const int Big = Ok ? Wk->Pick("warehouse", 130.0, 55.0, 0.4) : -1;
		const int Terrace = Ok ? Wk->Pick("industrial", 70.0, 22.0, 0.2) : -1;
		const int Shop = Ok ? Wk->Pick("retail", 60.0, 40.0, 0.5) : -1;
		const int None = Ok ? Wk->Pick("school", 60.0, 40.0, 0.5) : -1;
		Ok = Ok && Big >= 0 && Terrace >= 0 && Shop >= 0 && None < 0 && Wk->Designs[size_t(Shop)].Name == "WH_retail_park";
		size_t Tris[3] = {0, 0, 0};
		double Worst = 0.0;
		const double A = 0.5235987755982988, Ux = std::cos(A), Uz = std::sin(A), Nx = Uz, Nz = -Ux;
		for (int Detail = 2; Ok && Detail >= 0; --Detail)
		{
			RideMesh M;
			M.OriginX = 1000.0;
			M.OriginZ = 2000.0;
			Tris[2 - Detail] = BuildWarehouse(*Wk, Wk->Designs[size_t(Big)], 1000.0, 2000.0, Ux, Uz, Nx, Nz, 130.0, 55.0, 50.0, 48.0, Detail, M);
			for (const RideMesh* Mi : {&M, M.Roofing.get(), M.Brickwork.get(), M.Render.get()})
			{
				if (!Mi) continue;
				Ok = Ok && Mi->Alpha.size() == Mi->Vertices() && Mi->Col.size() == Mi->Vertices() * 3 && Mi->Uv.size() == Mi->Vertices() * 2;
				for (const uint32_t I : Mi->Idx) Ok = Ok && I < Mi->Vertices();
				for (size_t V = 0; V < Mi->Vertices(); ++V)
				{
					const double Rx = Mi->Pos[V * 3] + Mi->OriginX - 1000.0, Rz = Mi->Pos[V * 3 + 2] + Mi->OriginZ - 2000.0;
					const double Al = Rx * Ux + Rz * Uz, Out = Rx * Nx + Rz * Nz;
					Worst = std::fmax(Worst, std::fmax(std::fmax(-Al, Al - 130.0), std::fmax(Out, -Out - 55.0)));
				}
			}
		}
		Ok = Ok && Worst < 3.5 && Tris[0] > Tris[1] && Tris[1] > Tris[2] && Tris[2] > 100;
		std::printf("      warehouse kit: %s, %zu designs; picked %s, %s, %s; a 130 x 55 m shed %zu / %zu / %zu triangles, %.1f m at most past its outline\n", WhRead ? "read" : "unreadable",
			Wk ? Wk->Designs.size() : size_t(0), Big >= 0 ? Wk->Designs[size_t(Big)].Name.c_str() : "-", Terrace >= 0 ? Wk->Designs[size_t(Terrace)].Name.c_str() : "-",
			Shop >= 0 ? Wk->Designs[size_t(Shop)].Name.c_str() : "-", Tris[0], Tris[1], Tris[2], Worst);
		Check(Ok, "warehouse kit: ten designs read; bay patterns filled; sheds, a terrace and a retail unit chosen by class and size; laid inside their outline, fewer triangles further off");
	}
	// [everyday kits stage 4] The farm kit: read; the map's farm buildings sorted into its classes (a farmhouse, a
	// glasshouse and a house left alone; a big shed, a cattle shed, a stone barn in the Dales, a brick or black one in
	// the lowlands); a stone barn laid in its five meshes (masonry in the houses', its roof in the roofing), inside
	// its outline, fewer triangles further off.
	{
		std::string FmText, FmBin;
		const bool FmRead = Files::Read(Files::Join(TORQUE_REPO_DATA, "RideUK/farm_kit.json"), FmText) && Files::Read(Files::Join(TORQUE_REPO_DATA, "RideUK/farm_kit.bin"), FmBin)
			&& SetFarmKit(FmText, FmBin);
		const std::shared_ptr<const WarehouseKit> Fk = FarmKitNow();
		bool Ok = FmRead && Fk && Fk->Designs.size() == 12;
		Ok = Ok && std::string(FarmClassOf("farm", 2, 14.0, 8.0, true, 0.0, 0.3)).empty() && std::string(FarmClassOf("greenhouse", 2, 14.0, 8.0, true, 0.0, 0.3)).empty()
			&& std::string(FarmClassOf("house", 0, 12.0, 8.0, true, 0.0, 0.3)).empty() && std::string(FarmClassOf("", 0, 12.0, 8.0, false, 0.0, 0.3)).empty()
			&& std::string(FarmClassOf("farm_auxiliary", 2, 40.0, 20.0, true, 0.0, 0.3)) == "farm_shed" && std::string(FarmClassOf("cowshed", 2, 40.0, 20.0, true, 0.0, 0.9)) == "farm_livestock"
			&& std::string(FarmClassOf("barn", 2, 14.0, 7.0, false, 0.0, 0.7)) == "barn_stone" && std::string(FarmClassOf("barn", 2, 20.0, 9.0, false, 0.65, 0.7)).rfind("barn_", 0) == 0
			&& std::string(FarmClassOf("barn", 2, 20.0, 9.0, false, 0.65, 0.7)) != "barn_stone";
		const int Stone = Ok ? Fk->Pick("barn_stone", 14.0, 7.0, 0.3) : -1;
		Ok = Ok && Stone >= 0 && Fk->Pick("farm_shed", 36.0, 18.0, 0.4) >= 0 && Fk->Pick("barn_brick", 24.0, 9.0, 0.4) >= 0 && Fk->Pick("barn_boarded", 24.0, 10.0, 0.4) >= 0;
		size_t Tris[3] = {0, 0, 0};
		double Worst = 0.0;
		bool Masonry = false, Roofed = false;
		const double A = 0.5235987755982988, Ux = std::cos(A), Uz = std::sin(A), Nx = Uz, Nz = -Ux;
		for (int Detail = 2; Ok && Detail >= 0; --Detail)
		{
			RideMesh M, Houses, Roofs, Bricks, Washed;
			for (RideMesh* Mi : {&M, &Houses, &Roofs, &Bricks, &Washed}) { Mi->OriginX = 1000.0; Mi->OriginZ = 2000.0; }
			RideMesh* const Into[5] = {&M, &Houses, &Roofs, &Bricks, &Washed};
			Tris[2 - Detail] = BuildWarehouse(*Fk, Fk->Designs[size_t(Stone)], 1000.0, 2000.0, Ux, Uz, Nx, Nz, 14.0, 7.0, 50.0, 49.5, Detail, Into);
			Masonry = Masonry || Houses.Vertices() > 0;
			Roofed = Roofed || Roofs.Vertices() > 0;
			for (const RideMesh* Mi : {&M, &Houses, &Roofs, &Bricks, &Washed})
			{
				Ok = Ok && Mi->Alpha.size() == Mi->Vertices() && Mi->Col.size() == Mi->Vertices() * 3 && Mi->Uv.size() == Mi->Vertices() * 2;
				for (const uint32_t I : Mi->Idx) Ok = Ok && I < Mi->Vertices();
				for (size_t V = 0; V < Mi->Vertices(); ++V)
				{
					const double Rx = Mi->Pos[V * 3] + Mi->OriginX - 1000.0, Rz = Mi->Pos[V * 3 + 2] + Mi->OriginZ - 2000.0;
					const double Al = Rx * Ux + Rz * Uz, Out = Rx * Nx + Rz * Nz;
					Worst = std::fmax(Worst, std::fmax(std::fmax(-Al, Al - 14.0), std::fmax(Out, -Out - 7.0)));
				}
			}
		}
		Ok = Ok && Masonry && Roofed && Worst < 1.0 && Tris[0] > Tris[2] && Tris[2] > 20;
		std::printf("      farm kit: %s, %zu designs; a 14 x 7 m stone barn %s: %zu / %zu / %zu triangles, %.1f m at most past its outline\n", FmRead ? "read" : "unreadable",
			Fk ? Fk->Designs.size() : size_t(0), Stone >= 0 ? Fk->Designs[size_t(Stone)].Name.c_str() : "-", Tris[0], Tris[1], Tris[2], Worst);
		Check(Ok, "farm kit: twelve designs read; farm buildings sorted into its classes, farmhouses and glasshouses left alone; a stone barn laid in its meshes inside its outline, fewer triangles further off");
	}
	// [everyday kits stage 6] The village kit: read; schools sorted into its classes (a house and a tall school left
	// alone; a small one old, stone in stone country, brick elsewhere; a big one new); each class has a design.
	{
		std::string VkText, VkBin;
		const bool VkRead = Files::Read(Files::Join(TORQUE_REPO_DATA, "RideUK/village_kit.json"), VkText) && Files::Read(Files::Join(TORQUE_REPO_DATA, "RideUK/village_kit.bin"), VkBin)
			&& SetVillageKit(VkText, VkBin);
		const std::shared_ptr<const WarehouseKit> Vk = VillageKitNow();
		bool Ok = VkRead && Vk && Vk->Designs.size() == 5;
		Ok = Ok && std::string(VillageClassOf("house", 20.0, 9.0, 1.0, true, 0.5)).empty() && std::string(VillageClassOf("school", 60.0, 20.0, 4.0, false, 0.5)).empty()
			&& std::string(VillageClassOf("school", 20.0, 8.0, 1.0, true, 0.5)) == "school_old_stone" && std::string(VillageClassOf("school", 20.0, 8.0, 1.0, false, 0.5)) == "school_old_brick"
			&& std::string(VillageClassOf("school", 50.0, 16.0, 1.0, false, 0.5)) == "school_new";
		for (const char* C : {"school_old_stone", "school_old_brick", "school_new", "school_small"})
			Ok = Ok && Vk->Pick(C, 20.0, 9.0, 0.4) >= 0;
		std::printf("      village kit: %d designs\n", Vk ? int(Vk->Designs.size()) : 0);
		Check(Ok, "village kit: five school designs read; schools sorted into its classes, houses and tall schools left alone");
	}
	// [house kit] The detached house kit: read whole; a design picked for a footprint it fits and none for one it
	// doesn't; the weatherboarded ones only where allowed; each design's look lighter further off; one laid into
	// the meshes (instancing off) as many triangles as its finest look.
	{
		std::string HkText, HkBin;
		const bool HkRead = Files::Read(Files::Join(TORQUE_REPO_DATA, "RideUK/house_kit.json"), HkText) && Files::Read(Files::Join(TORQUE_REPO_DATA, "RideUK/house_kit.bin"), HkBin)
			&& SetHouseKit(HkText, HkBin);
		const std::shared_ptr<const HouseKit> Hk = HouseKitNow();
		bool Ok = HkRead && Hk && Hk->Designs.size() >= 24;
		int Lighter = 0, Boarded = 0;
		size_t Laid = 0, Look0 = 0;
		if (Ok)
		{
			const HouseDesign& E0 = Hk->Designs[0];
			Ok = Ok && Hk->Pick(E0.Set, E0.L, E0.W, 0.3, false) >= 0 && Hk->Pick("estate", 40.0, 30.0, 0.3, false) < 0;
			for (int S = 0; S < 40; ++S)
			{
				const int P = Hk->Pick("render", 9.0, 8.0, S / 40.0, false);
				Boarded += P >= 0 && Hk->Designs[size_t(P)].Boards() ? 1 : 0;
			}
			for (int D = 0; D < int(Hk->Designs.size()); ++D)
			{
				RideMesh M0, M1, M2;
				const size_t T0 = HouseLookMesh(*Hk, D, 0, 0, M0), T1 = HouseLookMesh(*Hk, D, 0, 1, M1), T2 = HouseLookMesh(*Hk, D, 0, 2, M2);
				Lighter += T0 > T1 && T1 > T2 && T2 > 0 ? 1 : 0;
			}
			SetHouseInstancing(false);
			RideMesh A, B, C, Dm, E, F;
			RideMesh* const Into[6] = {&A, &B, &C, &Dm, &E, &F};
			RideMesh L0;
			Look0 = HouseLookMesh(*Hk, 0, 0, 0, L0);
			Laid = PlaceHouse(*Hk, 0, 0, 100.0, 50.0, 10.0, 1.0, 0.0, 0.0, -1.0, 1.0, 1.0, Into);
		}
		Ok = Ok && Boarded == 0 && Lighter == int(Hk->Designs.size()) && Laid == Look0 && Laid > 2000;
		std::printf("      house kit: %d designs, %d lighter further off, %zu triangles laid (finest look %zu), %d weatherboarded where not allowed\n",
			Hk ? int(Hk->Designs.size()) : 0, Lighter, Laid, Look0, Boarded);
		Check(Ok, "house kit: designs read; picked by footprint; weatherboarding only where allowed; each look lighter further off; a house laid whole");
		SetHouseInstancing(Ok);   // (from here on as in the game: the kit's houses handed over as instances, not in the square's meshes)
	}
	// [LiDAR stage 2] A cell's LiDAR file: rows kept for their release only, a row found by its tile, index and
	// first latitude (one that has moved, or a nonsense height, left out); the repo's York file read whole.
	{
		RidePlan::LidarTiles T, Old;
		const std::string LidarText = R"({"v":1,"cell":"575_715","release":"2026-10-21.0","tiles":{"5_6":[12,4321,58,81, 13,77,3,2],"0_1":[0,9,95,120]}})";
		const size_t Kept = RidePlan::ReadLidar(LidarText, "2026-10-21.0", T), None = RidePlan::ReadLidar(LidarText, "2026-11-01.0", Old);
		float E = 0.0f, Rg = 0.0f, E2 = 0.0f, Rg2 = 0.0f;
		const bool Found = RidePlan::LidarOfRow(T, "5_6", 12, 53964321LL, E, Rg);
		const bool Moved = RidePlan::LidarOfRow(T, "5_6", 12, 53964322LL, E2, Rg2) || RidePlan::LidarOfRow(T, "5_6", 13, 53960077LL, E2, Rg2) || RidePlan::LidarOfRow(T, "1_1", 0, 9LL, E2, Rg2);
		RidePlan::LidarTiles York;
		std::string YorkText;
		const size_t YorkRows = Files::Read(Files::Join(TORQUE_REPO_DATA, "RideUK/lidar/c575_715.lidar.json"), YorkText) ? RidePlan::ReadLidar(YorkText, "2026-10-21.0", York) : 0;
		std::printf("      LiDAR file: %zu rows kept (%zu for another release); row found %s (%.1f, %.1f m); York's file %zu rows\n", Kept, None, Found ? "yes" : "no", E, Rg, YorkRows);
		Check(Kept == 2 && None == 0 && Found && std::fabs(E - 5.8f) < 0.01f && std::fabs(Rg - 8.1f) < 0.01f && !Moved && YorkRows > 3000,
			"LiDAR heights: a cell's file read for its release only, each outline's eaves and ridge found by its row, none for a row that has moved");
	}
	// [OSM stage 6A] (the signs' alphabet, as the game sets it)
	std::string GlyphText;
	const bool GlyphsRead = Files::Read(Files::Join(TORQUE_REPO_DATA, "RideUK/sign_glyphs.json"), GlyphText) && SetSignFont(GlyphText);
	// [OSM stage 6C] (the places direction signs name)
	std::string PlaceText;
	const bool SignPlacesRead = Files::Read(Files::Join(TORQUE_REPO_DATA, "World/uk_places.tsv"), PlaceText) && SetSignPlaces(PlaceText);
	(void)SignPlacesRead;
	// [warehouses stage 3] The retail park and the yards: a supermarket chosen for a big supermarket outline, its
	// signs given made-up names; a distribution shed's yard dressed (trailers at its docks, a fence, a gate) on
	// open ground with a road 45 m off its front, nothing over the road or inside the shed, no more than the
	// budget; none with the yards switched off, nor far off.
	{
		std::string WhText, WhBin;
		const bool WhRead = Files::Read(Files::Join(TORQUE_REPO_DATA, "RideUK/warehouse_kit.json"), WhText) && Files::Read(Files::Join(TORQUE_REPO_DATA, "RideUK/warehouse_kit.bin"), WhBin)
			&& SetWarehouseKit(WhText, WhBin);
		std::shared_ptr<const WarehouseKit> Wk = WarehouseKitNow();
		bool Ok = WhRead && Wk && Wk->Props.size() >= 19 && Wk->Prop("trailer_white") >= 0 && Wk->Prop("estate_board") >= 0;
		const int Market = Ok ? Wk->Pick("supermarket", 100.0, 70.0, 0.5) : -1;
		Ok = Ok && Market >= 0 && Wk->Designs[size_t(Market)].Name == "WH_supermarket" && Wk->Designs[size_t(Market)].Retail();
		const std::string Shop = WarehouseName("shop", 0.31, 0.62), Store = WarehouseName("store", 0.7, 0.1), Estate = WarehouseName("estate", 0.2, 0.9);
		Ok = Ok && !Shop.empty() && !Store.empty() && Estate.find(' ') != std::string::npos && WarehouseName("shop", 0.9, 0.1) != Shop;
		size_t Letters = 0;
		if (Ok)
		{
			RideMesh M;
			BuildWarehouse(*Wk, Wk->Designs[size_t(Market)], 0.0, 0.0, 1.0, 0.0, 0.0, -1.0, 100.0, 70.0, 10.0, 10.0, 2, M);
			Letters = M.Signs ? M.Signs->Idx.size() / 3 : 0;
		}
		// (a 130 x 55 m shed along x, its front facing -z at z = 0; the road 45 m off its front)
		int Big = Ok ? Wk->Pick("warehouse", 130.0, 55.0, 0.4) : -1;
		for (size_t I = 0; Ok && I < Wk->Designs.size(); ++I)
			if (Wk->Designs[I].Name == "WH_big_box") Big = int(I);
		const auto Clear = [](double X, double Z) { return Z > -43.0 && !(X > 0.0 && X < 130.0 && Z > 0.0 && Z < 55.0); };
		const auto Flat = [](double, double) { return 20.0; };
		const auto Road = [](double X, double Z) { return std::fabs(Z + 45.0) + std::fabs(X - 40.0) * 0.1; };
		size_t Yard[3] = {0, 0, 0};
		long long Spent = 0;
		bool Inside = false;
		for (int Way = 0; Ok && Way < 3; ++Way)
		{
			if (Way == 2) { SetWarehouseKit(WhText, WhBin, false); Wk = WarehouseKitNow(); }
			RideMesh M;
			long long Budget = 200000;
			Yard[Way] = DressYard(*Wk, Wk->Designs[size_t(Big)], 0.0, 0.0, 1.0, 0.0, 0.0, -1.0, 130.0, 55.0, Way == 1 ? 0 : 2, Clear, Flat, Road, Budget, M);
			if (Way == 0) Spent = 200000 - Budget;
			for (const RideMesh* Mm : {static_cast<const RideMesh*>(&M), static_cast<const RideMesh*>(M.Paint.get())})
				for (size_t V = 0; Mm && V < Mm->Vertices(); ++V)
				{
					const double X = Mm->Pos[V * 3] + Mm->OriginX, Z = Mm->Pos[V * 3 + 2] + Mm->OriginZ;
					Inside = Inside || Z < -44.0 || (X > 0.5 && X < 129.5 && Z > 0.5 && Z < 54.5);
				}
		}
		SetWarehouseKit(WhText, WhBin);
		long long Small = 900;
		RideMesh Few;
		const size_t Capped = Ok ? DressYard(*WarehouseKitNow(), WarehouseKitNow()->Designs[size_t(Big)], 0.0, 0.0, 1.0, 0.0, 0.0, -1.0, 130.0, 55.0, 2, Clear, Flat, Road, Small, Few) : 0;
		std::printf("      retail park and yards: %s, %s and %s; a supermarket's signs %zu letter triangles; a big shed's yard %zu triangles (%zu far off, %zu yards off, %zu on a 900 budget)%s\n",
			Shop.c_str(), Store.c_str(), Estate.c_str(), Letters, Yard[0], Yard[1], Yard[2], Capped, Inside ? ", SOME OVER THE ROAD OR IN THE SHED" : "");
		// [round 175 fps] The same shed and yard handed over as instances: every piece as an instance with a proper
		// turn, little left laid, and the instances' points where the laid ones were (to a hand's width over a roof).
		size_t Instances = 0, LeftLaid = 0;
		double Apart = 0.0;
		bool Proper = true;
		if (Ok)
		{
			const auto Bounds = [](const RideMesh& M, double* Lo, double* Hi) {
				const RideMesh* All[5] = {&M, M.Roofing.get(), M.Brickwork.get(), M.Render.get(), M.Paint.get()};
				for (const RideMesh* Mi : All)
					if (Mi)
						for (size_t V = 0; V < Mi->Vertices(); ++V)
							for (int K = 0; K < 3; ++K)
							{
								const double Q = Mi->Pos[V * 3 + size_t(K)] + (K == 0 ? Mi->OriginX : K == 2 ? Mi->OriginZ : 0.0);
								Lo[K] = std::fmin(Lo[K], Q); Hi[K] = std::fmax(Hi[K], Q);
							}
			};
			double Lo0[3] = {1e9, 1e9, 1e9}, Hi0[3] = {-1e9, -1e9, -1e9}, Lo1[3] = {1e9, 1e9, 1e9}, Hi1[3] = {-1e9, -1e9, -1e9};
			const std::shared_ptr<const WarehouseKit> Kk = WarehouseKitNow();
			const WarehouseDesign& Bd = Kk->Designs[size_t(Big)];
			RideMesh Laid0;
			Laid0.OriginX = 10.0; Laid0.OriginZ = -20.0;
			BuildWarehouse(*Kk, Bd, 0.0, 0.0, 1.0, 0.0, 0.0, -1.0, 130.0, 55.0, 20.0, 20.0, 2, Laid0);
			Bounds(Laid0, Lo0, Hi0);
			SetWarehouseInstancing(true);
			RideMesh Inst;
			Inst.OriginX = 10.0; Inst.OriginZ = -20.0;
			BuildWarehouse(*Kk, Bd, 0.0, 0.0, 1.0, 0.0, 0.0, -1.0, 130.0, 55.0, 20.0, 20.0, 2, Inst);
			long long Budget2 = 200000;
			DressYard(*Kk, Bd, 0.0, 0.0, 1.0, 0.0, 0.0, -1.0, 130.0, 55.0, 2, Clear, Flat, Road, Budget2, Inst);
			SetWarehouseInstancing(false);
			Instances = Inst.KitParts.size();
			LeftLaid = Inst.Idx.size() / 3 + (Inst.Roofing ? Inst.Roofing->Idx.size() / 3 : 0) + (Inst.Brickwork ? Inst.Brickwork->Idx.size() / 3 : 0);
			std::map<std::pair<int, bool>, RideMesh> Looks;
			RideMesh Shed;   // (the shed's own instances only, laid out from their pieces' meshes)
			for (const RideKitPart& Kp : Inst.KitParts)
			{
				Proper = Proper && Kp.Ax * Kp.Nz - Kp.Az * Kp.Nx > 0.99f;
				if (Kk->Pieces[size_t(Kp.Piece)].Vertices() == 0) continue;
				RideMesh& L = Looks[{Kp.Piece, Kp.Near}];
				if (L.Vertices() == 0) WarehousePieceMesh(*Kk, Kp.Piece, Kp.Near, L);
				bool IsProp = false;
				for (const WarehouseProp& Pr : Kk->Props) IsProp = IsProp || Pr.Piece == Kp.Piece;
				if (IsProp) continue;
				const RideMesh* LookParts[5] = {&L, L.Roofing.get(), L.Brickwork.get(), L.Render.get(), L.Paint.get()};
				for (const RideMesh* Mi : LookParts)
					if (Mi)
						for (size_t V = 0; V < Mi->Vertices(); ++V)
						{
							const double Lx = Mi->Pos[V * 3], Ly = Mi->Pos[V * 3 + 1], Lz = Mi->Pos[V * 3 + 2];
							const double Q[3] = {Inst.OriginX + Kp.X + Lx * Kp.Sx * Kp.Ax + Lz * Kp.Sz * Kp.Nx, Kp.Y + Ly * Kp.Sy, Inst.OriginZ + Kp.Z + Lx * Kp.Sx * Kp.Az + Lz * Kp.Sz * Kp.Nz};
							for (int K = 0; K < 3; ++K) { Lo1[K] = std::fmin(Lo1[K], Q[K]); Hi1[K] = std::fmax(Hi1[K], Q[K]); }
						}
			}
			for (int K = 0; K < 3; ++K) Apart = std::fmax(Apart, std::fmax(std::fabs(Lo0[K] - Lo1[K]), std::fabs(Hi0[K] - Hi1[K])));
			if (std::getenv("WT_DEBUG")) for (int K = 0; K < 3; ++K) std::printf("        axis %d: laid %.2f..%.2f, instances %.2f..%.2f\n", K, Lo0[K], Hi0[K], Lo1[K], Hi1[K]);
		}
		std::printf("      as instances: %zu pieces, %zu triangles left laid, the shed's outer points %.2f m from the laid shed's%s\n", Instances, LeftLaid, Apart, Proper ? "" : ", A MIRRORED TURN");
		Ok = Ok && Instances > 100 && LeftLaid < 200 && Apart < 0.3 && Proper;
		Check(Ok && (Letters > 0 || !GlyphsRead) && Yard[0] > 3000 && size_t(Spent) == Yard[0] && Yard[1] == 0 && Yard[2] == 0 && Capped <= 900 && !Inside,
			"retail park and yards: a supermarket for a supermarket, names on its signs; a shed's yard dressed clear of the road and the shed, within its budget; none far off or switched off");
	}
	if (!Files::Read(Files::Join(Data, "godot_world.json"), Text) || !Json::Parse(Text, Ref))
	{
		std::printf("FAIL  no godot_world.json in %s\n", Data.c_str());
		return 1;
	}

	// ------------------------------------------------------------------ [OSM stage 6A] the signs' lettering
	{
		// Every letter of three names set, none missing; each letter starts past the one before (a hair of
		// overlap allowed, as the font's own spacing has); the triangles face the reader.
		bool Ok = GlyphsRead && SignFontNow() != nullptr;
		size_t Tris = 0;
		for (const char* Name : {"Leyburn", "Llanfairpwllgwyngyll", "A684", "Ystradgynlais", "Ŵyddgrug", "Àird a’ Bhàigh"})
		{
			RideMesh M;
			const float Ink[3] = {0.0f, 0.0f, 0.0f};
			double Wide = 0.0;
			const bool Set = SignText::Set(M, 10.0, 2.0, 5.0, 0.0, 1.0, 0.1, Name, Ink, -1) && SignText::Width(Name, 0.1, Wide);
			Ok = Ok && Set && M.Idx.size() >= 3 && Wide > 0.0;
			if (!Set) { std::printf("      not set: %s\n", Name); continue; }
			// (each letter's span along the face: the font's glyphs in turn)
			const std::shared_ptr<const SignFont> Font = SignFontNow();
			double Pen = 0.0, LastEnd = -1e9;
			for (const uint32_t C : SignText::CodePoints(Name))
			{
				if (C == 0x20u) { Pen += Font->Space; continue; }
				const SignGlyph& G = Font->Glyphs.at(C);
				double Lo = 1e9, Hi = -1e9;
				for (size_t P = 0; P + 1 < G.Points.size(); P += 2) { Lo = std::fmin(Lo, Pen + G.Points[P]); Hi = std::fmax(Hi, Pen + G.Points[P]); }
				if (Hi >= Lo && Lo < LastEnd - 0.06) { Ok = false; std::printf("      overlap in %s\n", Name); }
				if (Hi >= Lo) LastEnd = Hi;
				Pen += G.Width;
			}
			// (facing +z, the reader's side: every triangle's normal towards it)
			for (size_t T = 0; T + 2 < M.Idx.size(); T += 3)
			{
				const float* A = &M.Pos[M.Idx[T] * 3];
				const float* B = &M.Pos[M.Idx[T + 1] * 3];
				const float* C = &M.Pos[M.Idx[T + 2] * 3];
				const double Nz = double(B[0] - A[0]) * double(C[1] - A[1]) - double(B[1] - A[1]) * double(C[0] - A[0]);
				if (Nz < -1e-12) { Ok = false; std::printf("      a triangle faces away in %s\n", Name); break; }
			}
			// (and it runs left to right as the reader sees it: facing +z the reader looks along -z, north, their right east, +x)
			double MinX = 1e9, MaxX = -1e9;
			for (size_t V = 0; V < M.Vertices(); ++V) { MinX = std::fmin(MinX, M.Pos[V * 3]); MaxX = std::fmax(MaxX, M.Pos[V * 3]); }
			if (!(MinX >= 10.0 - 1e-4 && std::fabs((MaxX - MinX) - Wide) < Wide * 0.1 + 0.02)) { Ok = false; std::printf("      %s runs %.3f to %.3f, %.3f wide\n", Name, MinX, MaxX, Wide); }
			Tris += M.Idx.size() / 3;
		}
		std::printf("      sign lettering: %zu letters in the alphabet, %zu triangles for six names\n", SignFontNow() ? SignFontNow()->Glyphs.size() : size_t(0), Tris);
		Check(Ok, "sign lettering: Leyburn, Llanfairpwllgwyngyll, A684 and Welsh and Gaelic names set with every letter, none overlapping, facing the reader");
	}
	// [OSM stage 6A] The plates and symbols: every warning triangle drawn facing its reader (none of its
	// triangles turned away), its back facing away, within the triangle's outline; a word plate as wide as
	// its words and its border.
	{
		bool Ok = SignFontNow() != nullptr;
		size_t Tris = 0;
		for (int Sym = 0; Sym < SignPlate::SymKinds && Ok; ++Sym)
		{
			RideMesh Face, Back;
			SignPlate::Frame F;
			F.X = 10.0; F.Y = 2.0; F.Z = -5.0; F.Fx = 0.6; F.Fz = 0.8;
			SignPlate::Warning(Face, Back, F, 0.9, Sym, Sym == SignPlate::SymSteepDown ? "17%" : "");
			Ok = Ok && Face.Idx.size() >= 3 * 20 && !Back.Idx.empty();
			const auto Facing = [](const RideMesh& M, size_t T)
			{
				const float* A = &M.Pos[M.Idx[T] * 3];
				const float* B = &M.Pos[M.Idx[T + 1] * 3];
				const float* C = &M.Pos[M.Idx[T + 2] * 3];
				const double Ux = B[0] - A[0], Uy = B[1] - A[1], Uz = B[2] - A[2], Vx = C[0] - A[0], Vy = C[1] - A[1], Vz = C[2] - A[2];
				return (Uy * Vz - Uz * Vy) * 0.6 + (Ux * Vy - Uy * Vx) * 0.8;   // (the normal's x times Face.x, z times Face.z)
			};
			for (size_t T = 0; T < Face.Idx.size(); T += 3)
			{
				const double Nf = Facing(Face, T);
				const float* A = &Face.Pos[Face.Idx[T] * 3];
				// (in the triangle's plane through its middle, within its outline: 0.9 m across, its middle the centroid)
				const double Across = (A[0] - 10.0) * 0.8 - (A[2] + 5.0) * 0.6, Up = A[1] - 2.0;
				Ok = Ok && Nf >= 0.0 && std::fabs(Across) <= 0.46 && Up >= -0.27 && Up <= 0.53;
			}
			for (size_t T = 0; T < Back.Idx.size(); T += 3) Ok = Ok && Facing(Back, T) <= 0.0;
			Tris += Face.Idx.size() / 3;
		}
		RideMesh Plate, Back;
		const float Paper[3] = {1.0f, 1.0f, 1.0f}, Ink[3] = {0.0f, 0.0f, 0.0f};
		double W = 0.0, H = 0.0, Wide = 0.0;
		Ok = Ok && SignPlate::WordPlate(Plate, Back, SignPlate::Frame(), 0.1, "Frenchgate", Paper, Ink, W, H) && SignText::Width("Frenchgate", 0.1, Wide) && W > Wide && H > 0.2;
		// [OSM stage 6C] direction signs: a map-type sign, a mileage sign and a flag drawn facing the reader,
		// sized as measured; miles as signs give them
		{
			RideMesh Dir, DirBack;
			double Wm = 0.0, Hm = 0.0, Wd = 0.0, Hd = 0.0;
			const bool Measured = SignPlate::AdvanceBoard(nullptr, nullptr, SignPlate::Frame(), 0.15, SignPlate::SchemePrimary, "^Hawes;Leyburn|<Askrigg", Wm, Hm);
			Ok = Ok && Measured && SignPlate::AdvanceBoard(&Dir, &DirBack, SignPlate::Frame(), 0.15, SignPlate::SchemePrimary, "^Hawes;Leyburn|<Askrigg", Wd, Hd) && Wd == Wm && Hd == Hm && Wm > Hm;
			Ok = Ok && SignPlate::ConfirmBoard(&Dir, &DirBack, SignPlate::Frame(), 0.15, SignPlate::SchemeLocal, "Hawes\t12|Leyburn\t28", Wd, Hd);
			Ok = Ok && SignPlate::FlagBoard(&Dir, &DirBack, SignPlate::Frame(), 0.12, SignPlate::SchemeLocal, "<Askrigg\t3", Wd, Hd);
			Ok = Ok && !SignPlate::AdvanceBoard(nullptr, nullptr, SignPlate::Frame(), 0.15, 0, "^Hawes", Wd, Hd);   // (no side: no sign)
			SignPlate::Countdown(Dir, DirBack, SignPlate::Frame(), 3);   // ([6F] a motorway exit's 300 yard marker)
			for (size_t T = 0; T < Dir.Idx.size(); T += 3)
			{
				const float* A = &Dir.Pos[Dir.Idx[T] * 3];
				const float* B = &Dir.Pos[Dir.Idx[T + 1] * 3];
				const float* C = &Dir.Pos[Dir.Idx[T + 2] * 3];
				Ok = Ok && (B[0] - A[0]) * (C[1] - A[1]) - (B[1] - A[1]) * (C[0] - A[0]) >= 0.0;   // (facing +z, the frame's own)
			}
			Ok = Ok && SignPlate::Miles(100.0).empty() && SignPlate::Miles(800.0) == "\xC2\xBD" && SignPlate::Miles(2400.0) == "1\xC2\xBD" && SignPlate::Miles(19312.0) == "12";
			std::printf("      direction signs: a map-type sign %.2f by %.2f m at 150 mm capitals\n", Wm, Hm);
		}
		std::printf("      warning symbols: %d, %zu triangles; a street plate %.2f by %.2f m\n", int(SignPlate::SymKinds), Tris, W, H);
		Check(Ok, "warning signs: every symbol in its red-bordered triangle, facing the reader, its back away; a street's name plate fits its name; direction signs and miles");
	}

	// ------------------------------------------------------------------ [ferries] the list, a crossing laid, a sailing
	{
		std::string FerryText;
		std::vector<Ferries::Listed> List;
		const bool Read = Files::Read(Files::Join(TORQUE_REPO_DATA, "RideUK/ferries.json"), FerryText) && Ferries::ReadList(FerryText, List);
		bool Corran = false;
		for (const Ferries::Listed& L : List) Corran = Corran || (L.Id == "2593bd711808" && L.Places[0] == "Ardgour" && L.Kind == Ferries::EKind::Open);
		Check(Read && List.size() >= 40 && Corran, "ferries: the list read, Corran's crossing in it");
		// A sound 500 m wide running east, its shores rising 1 in 15 from the water at x 0 and x 500 (their edge, half a
		// metre up, 7.5 m back); a road on each side 60 m back, at right angles to the crossing.
		Ferries::Crossing C;
		C.Name = "Test";
		C.Line = {P2(-20.0, 0.0), P2(250.0, 3.0), P2(520.0, 0.0)};
		C.Length = 540.0;
		Ferries::WorldAsk Ask;
		Ask.Height = [](double X, double) { return X < 0.0 ? -X / 15.0 : X > 500.0 ? (X - 500.0) / 15.0 : -6.0; };
		Ask.Sea = [](double X, double) { return X > 0.0 && X < 500.0; };
		Ask.Road = [](const P2& At, double, double, P2& Foot, double& Y, double& Half)
		{
			Foot = P2(At.X < 250.0 ? -60.0 : 560.0, At.Z);
			Y = 4.0;
			Half = 3.0;
			return true;
		};
		Ferries::Layout L;
		const bool Laid = Ferries::Lay(C, Ask, L);
		bool Ok = Laid && L.Sea && L.Water == 0.0;
		for (int E = 0; Ok && E < 2; ++E)
		{
			const Ferries::End& N = L.Ends[E];
			Ok = std::fabs(N.TipY - Ferries::ToeOverWater) < 1e-9 && N.Grade >= Ferries::SlipGentlest - 1e-9 && N.Grade <= Ferries::SlipSteepest + 1e-9
				&& std::fabs(N.Shore.X - (E == 0 ? -7.5 : 507.5)) < 1.5 && N.Approach.size() >= 2 && N.RampDown > 0.0 && N.RampDown < 0.3;
			// (the slipway on or over the ground all the way down, and its approach no steeper than 1 in 7)
			for (double D = 0.0; Ok && D < N.Head.DistanceTo(N.Tip); D += 0.5)
			{
				const P2 Q = N.Head + N.Axis * D;
				Ok = N.HeadY - N.Grade * D >= Ask.Height(Q.X, Q.Z) - 1e-6;
			}
			for (size_t K = 1; Ok && K < N.Approach.size(); ++K)
			{
				const double Run = std::hypot(N.Approach[K][0] - N.Approach[K - 1][0], N.Approach[K][2] - N.Approach[K - 1][2]);
				Ok = std::fabs(N.Approach[K][1] - N.Approach[K - 1][1]) <= Run / 7.0 + 1e-6;
			}
		}
		P2 Pos, Bow, Pos1, Bow1;
		Ferries::Sail(L, false, 0.0, Pos, Bow);
		Ferries::Sail(L, false, 1.0, Pos1, Bow1);
		Ok = Ok && Pos.DistanceTo(L.Ends[0].Berth) < 0.01 && Pos1.DistanceTo(L.Ends[1].Berth) < 0.01 && Bow.X > 0.9 && Bow1.X > 0.9;
		double Was = 0.0;
		for (int K = 1; K <= 100; ++K)
		{
			const double P = Ferries::Progress(K / 100.0);
			Ok = Ok && P >= Was - 1e-12;
			Was = P;
		}
		Ok = Ok && std::fabs(Ferries::Progress(0.0)) < 1e-9 && std::fabs(Ferries::Progress(1.0) - 1.0) < 1e-9 && L.Seconds >= 55.0 && L.Seconds <= 185.0;
		Check(Ok, "ferries: a crossing laid on its shores (slipways down to the ramps' toes, never under the land, approaches no steeper than 1 in 7), sailed berth to berth bow first in a minute or two");
	}
	// ------------------------------------------------------------------ [ferries stage 5] a ferry as a link in the way
	{
		// The mainland's road along z = 0 and an island's along z = 1200 (no road between), a crossing between a
		// slipway road off each; and a road round by a long bridge for the second try.
		Json Rows;
		const bool Parsed = Json::Parse(
			"{\"classes\": [\"primary\"], \"surfaces\": [\"paved\"], \"names\": [\"\"],"
			" \"nodes\": [[0, 0], [1000, 0], [2000, 0], [1000, -150], [0, 1200], [1000, 1200], [2000, 1200], [1000, 1350]],"
			" \"edges\": [{\"a\": 0, \"b\": 1}, {\"a\": 1, \"b\": 2}, {\"a\": 1, \"b\": 3}, {\"a\": 4, \"b\": 5}, {\"a\": 5, \"b\": 6}, {\"a\": 5, \"b\": 7}]}", Rows);
		Region G;
		bool Ok = Parsed && Region::FromRows(Rows, G);
		G.FrameLat = 56.7;
		G.FrameLon = -5.24;
		const Frame F = G.FrameOf();
		std::vector<Ferries::Listed> List(1);
		const Geo A = F.ToGeo(1000.0, 150.0), B = F.ToGeo(1000.0, 1050.0);
		List[0].Id = "test";
		List[0].Name = "Test";
		List[0].LatA = A.Lat; List[0].LonA = A.Lon; List[0].LatB = B.Lat; List[0].LonB = B.Lon;
		const std::vector<double> Costs(G.Edges.size(), 1.0);
		// (no road over: the ferry, boarded at the mainland's end, landed on the island's)
		const Ferries::Link L = Ok ? Ferries::BestLink(G, Costs, 0, 6, List, G.CheapestPath(0, 6, &Costs)) : Ferries::Link();
		Ok = Ok && L.Row == 0 && L.BoardEnd == 0 && L.BoardNode == 1 && L.LandNode == 5 && L.ToBoard.size() == 1 && L.RoadsCost < 0.0;
		// (the other way round: boarded on the island)
		const Ferries::Link Back = Ferries::BestLink(G, Costs, 6, 0, List, {});
		Ok = Ok && Back.Row == 0 && Back.BoardEnd == 1 && Back.BoardNode == 5 && Back.LandNode == 1;
		// (a road round shorter than the sailing's cost: the roads)
		const Ferries::Link Roads = Ferries::BestLink(G, Costs, 0, 2, List, G.CheapestPath(0, 2, &Costs));
		Ok = Ok && Roads.Row < 0 && Roads.RoadsCost > 0.0;
		Check(Ok, "ferries: a ferry is the way to an island with no road over, boarded at the nearer side, and not where the roads are quicker");
	}
	// ------------------------------------------------------------------ [co-op route, Dec 3] a guest's game keeps to the host's road
	{
		// A square of roads: 0 to 2 the quick way by 1, the long way by 3. The host's road went by 3.
		Json Rows;
		const bool Parsed = Json::Parse(
			"{\"classes\": [\"primary\"], \"surfaces\": [\"paved\"], \"names\": [\"\"],"
			" \"nodes\": [[0, 0], [1000, 0], [1000, 1000], [-300, 1300]],"
			" \"edges\": [{\"a\": 0, \"b\": 1}, {\"a\": 1, \"b\": 2}, {\"a\": 0, \"b\": 3}, {\"a\": 3, \"b\": 2}]}", Rows);
		Region G;
		bool Ok = Parsed && Region::FromRows(Rows, G);
		G.FrameLat = 54.3;
		G.FrameLon = -2.2;
		const Frame F = G.FrameOf();
		std::vector<double> Costs(G.Edges.size(), 1.0);
		const std::vector<int> Own = Ok ? G.CheapestPath(0, 2, &Costs) : std::vector<int>();
		const std::vector<Geo> Host = {F.ToGeo(0.0, 0.0), F.ToGeo(-300.0, 1300.0), F.ToGeo(1000.0, 1000.0)};
		RidePlan::BiasToFollow(G, Host, Costs);
		const std::vector<int> Kept = Ok ? G.CheapestPath(0, 2, &Costs) : std::vector<int>();
		Ok = Ok && Own.size() == 2 && Own[0] == 0 && Kept.size() == 2 && Kept[0] == 2 && Kept[1] == 3;
		Check(Ok, "co-op route: a guest's game, given the host's road, takes it rather than its own quicker way");
	}
	// ------------------------------------------------------------------ the grid and the map tiles' maths
	{
		const Json& G = *Ref.Get("geo");
		bool Ok = true;
		for (const Json& R : G.Get("metres")->A)
		{
			const MetresPerDeg M = MetresPerDegree(Num(R, 0));
			Ok = Ok && M.Lat == Num(R, 1) && M.Lon == Num(R, 2);
		}
		Check(Ok, "a degree's metres at six latitudes are Godot's to the last bit");
		Ok = true;
		for (const Json& R : G.Get("zoom_for")->A) Ok = Ok && ZoomFor(Num(R, 0), Num(R, 1)) == int(Num(R, 2));
		Check(Ok, "the zoom for a spacing is Godot's at every latitude");
		Ok = true;
		for (const Json& R : G.Get("cell_of")->A)
		{
			const CellId C = CellOf(Num(R, 0), Num(R, 1));
			const Geo Mid = CellMiddle(C);
			CellId Back;
			Ok = Ok && C.Row == int(Num(R, 2)) && C.Col == int(Num(R, 3)) && Near(Mid.Lat, Num(R, 4), 1e-9) && Near(Mid.Lon, Num(R, 5), 1e-9) && ParseCell(C.Name(), Back) && Back == C;
		}
		Check(Ok, "40 points fall in Godot's cells, and a cell's name reads back");
		Ok = true;
		for (const Json& R : G.Get("mercator")->A)
		{
			const int Zm = int(Num(R, 2));
			Ok = Ok && Near(MercatorX(Num(R, 1), Zm), Num(R, 3), 1e-9) && Near(MercatorY(Num(R, 0), Zm), Num(R, 4), 1e-9) && Near(LatOfRow(Num(R, 4), Zm), Num(R, 5), 1e-9);
		}
		Check(Ok, "map-tile positions and back are Godot's at zooms 9, 11 and 14");
		const Frame F(54.34, -2.04);
		const P2 P = F.FromGeo(54.4, -1.9);
		const Geo Back = F.ToGeo(P.X, P.Z);
		Check(Near(Back.Lat, 54.4, 1e-12) && Near(Back.Lon, -1.9, 1e-12) && P.X > 0.0 && P.Z < 0.0, "a frame puts north-east at +x, -z and reads back");
		Check(CellsInBox(54.3, -2.15, 54.45, -1.85).size() == 2 && CellsUnder(TileKey{9, 253, 163}).size() >= 4, "a box of degrees and a tile know the cells under them");
		CellId Junk;
		Check(!ParseCell("12_", Junk) && !ParseCell("a_b", Junk) && !ParseCell("900_3", Junk), "junk is no cell's name");
	}

	// ------------------------------------------------------------------ squeezed data and pictures
	{
		const std::string Plain = "Swaledale, Wensleydale, Swaledale, Wensleydale, Buttertubs, Buttertubs, Buttertubs.";
		// (zlib's own output for that line, level 9)
		static const unsigned char Z[] = {0x78, 0xda, 0x0b, 0x2e, 0x4f, 0xcc, 0x49, 0x4d, 0x01, 0x62, 0x1d, 0x85, 0xf0, 0xd4, 0xbc, 0xe2, 0x9c, 0xd4, 0x4a, 0x08, 0x27, 0x18, 0x87, 0xb8, 0x53, 0x69, 0x49, 0x49, 0x6a, 0x51, 0x49, 0x69, 0x52, 0x31, 0x2e, 0xb6, 0x1e, 0x00, 0x00, 0x29, 0x1e, 0xb1};
		std::string Out;
		const bool Ok = ZlibInflate(Z, sizeof(Z), Out);
		std::string Cut;
		Check(Ok && Out == Plain, "a zlib stream unpacks to its text");
		Check(!ZlibInflate(Z, sizeof(Z) - 9, Cut) && !ZlibInflate(Z, sizeof(Z), Cut, 10), "a cut-off stream, or one that would be too big, is refused");
		std::string Cover, Raw;
		Check(Files::Read(Files::Join(Data, "cells/c577_711/cover/0_0.covz"), Cover) && ZlibInflate(reinterpret_cast<const uint8_t*>(Cover.data()), Cover.size(), Raw)
			&& Raw.size() == 128 * 128, "a cell's cover tile unpacks to 128 x 128 squares");
		Json Pngs;
		bool All = Files::Read(Files::Join(Data, "png/png_check.json"), Text) && Json::Parse(Text, Pngs) && Pngs.Size() == 4;
		for (const Json& P : Pngs.A)
		{
			std::string Bytes;
			Picture Pic;
			All = All && Files::Read(Files::Join(Data, "png/" + P.Str("file")), Bytes) && DecodePicture(reinterpret_cast<const uint8_t*>(Bytes.data()), Bytes.size(), Pic)
				&& Pic.Width == int(P.Num("width")) && Sha256Hex(Pic.Rgb.data(), Pic.Rgb.size()) == P.Str("rgb");
		}
		Check(All, "PNGs of each kind (colour, with alpha, grey, palette; every row filter) read to the right pixels");
		Check(Sha256Hex(std::string("abc")) == "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad"
			&& Sha256Hex(std::string()) == "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855", "SHA-256 gives the standard answers");
		Sha256 Parts;
		Parts.Update(std::string(100, 'a'));
		Parts.Update(std::string(29, 'a'));
		Parts.Update(std::string());
		Parts.Update(std::string(71, 'a'));
		Check(Parts.FinishHex() == Sha256Hex(std::string(200, 'a')), "and the same fed in pieces");
		Check(Sha1Hex("abc") == "a9993e364706816aba3e25717850c26c9cd0d89d" && Sha1Hex(std::string()) == "da39a3ee5e6b4b0d3255bfef95601890afd80709"
			&& CellStore::TextHash("abc\n") == "a9993e364706", "SHA-1 gives the standard answers, and a small file's name hash leaves its last newline out");
		Check(Crc32(reinterpret_cast<const uint8_t*>("123456789"), 9) == 0xcbf43926u, "CRC-32 gives the standard answer");
	}

	// ------------------------------------------------------------------ every fixture tile, pixel for pixel
	HeightStore Store;
	Store.Dirs.push_back(Files::Join(Data, "heights"));
	// ------------------------------------------------------------------ the Route planner's map (stage 4)
	{
		Route::MapView V;
		V.Lat = 54.30;
		V.Lon = -2.10;
		V.Zoom = 10.0;
		V.W = 320;
		V.H = 200;
		const P2 Mid = V.PixelOf(54.30, -2.10);
		const Geo Back = V.PlaceAt(37.0, 151.0);
		const P2 Again = V.PixelOf(Back.Lat, Back.Lon);
		const Route::MapView In = V.Zoomed(1.0, 40.0, 30.0);
		const Geo Under = V.PlaceAt(40.0, 30.0);
		const P2 Kept = In.PixelOf(Under.Lat, Under.Lon);
		Check(Near(Mid.X, 160.0, 1e-6) && Near(Mid.Z, 100.0, 1e-6) && Near(Again.X, 37.0, 1e-6) && Near(Again.Z, 151.0, 1e-6) && Near(In.Zoom, 11.0, 1e-12) && Near(Kept.X, 40.0, 1e-6) && Near(Kept.Z, 30.0, 1e-6)
				&& Near(V.MetresPerPixel(), 152.87 * std::cos(54.3 * 3.14159265358979 / 180.0), 0.05),
			"the planner's map: a place's pixel and a pixel's place, and zooming keeps the place under the pointer put");
		std::vector<uint8_t> Px;
		const std::vector<TileKey> Need = V.Tiles();
		const double Share = Route::DrawRelief(Store, V, Px);
		// (a hill's sunny north-west face is lighter than its shaded south-east one, on average)
		double Lit = 0.0, Dark = 0.0;
		int NLit = 0, NDark = 0;
		for (int J = 1; J + 1 < V.H; ++J)
			for (int I = 1; I + 1 < V.W; ++I)
			{
				const auto Bright = [&](int Ii, int Jj) { const uint8_t* P = &Px[(size_t(Jj) * size_t(V.W) + size_t(Ii)) * 4]; return double(P[0]) + P[1] + P[2]; };
				const double Here = Bright(I, J);
				if (Here > 520.0) { Lit += Here; ++NLit; } else { Dark += Here; ++NDark; }
			}
		std::printf("      the map round Hawes at zoom 10: %d tiles at zoom %d, %.0f%% with ground, %d light and %d shaded pixels\n", int(Need.size()), V.TileZoom(), Share * 100.0, NLit, NDark);
		Check(V.TileZoom() == 9 && Need.size() >= 1 && Share > 0.95 && NLit > 1000 && NDark > 1000 && Px.size() == size_t(V.W) * size_t(V.H) * 4,
			"and the land under it drawn from the height tiles, hills shaded");
		// [map detail] Zoomed in, every road of the cells in view drawn over the road map, with their names.
		{
			Route::MapStreets Streets;
			const std::shared_ptr<const Route::MapStreets::Cell> Hawes = Route::MapStreets::Read(Files::Join(Data, "cells/c577_711"));
			int Lanes = 0, Tracks = 0, Named = 0;
			if (Hawes)
				for (const Route::MapStreets::Line& L : Hawes->Lines)
				{
					Lanes += L.Kind == Route::MapStreets::Minor ? 1 : 0;
					Tracks += L.Kind == Route::MapStreets::Track ? 1 : 0;
					Named += L.Name > 0 ? 1 : 0;
				}
			Streets.Put({577, 711}, Hawes);
			Route::MapView Z = V;
			Z.Layer = Route::RoadMap;
			Z.Lat = 54.304;
			Z.Lon = -2.1965;
			Z.Zoom = 14.0;
			std::vector<uint8_t> Plain, Detailed;
			Route::DrawRelief(Store, Z, Plain);
			Route::DrawRelief(Store, Z, Detailed, nullptr, nullptr, &Streets);
			int White = 0;
			for (size_t K = 0; K < Detailed.size(); K += 4)
				if (Detailed[K] > 250 && Detailed[K + 1] > 250 && Detailed[K + 2] > 250 && Plain[K] < 250) ++White;
			const std::vector<Route::MapStreets::Label> Names = Streets.Labels(Z);
			Route::MapView Far = Z;
			Far.Zoom = 9.0;
			std::printf("      Hawes's cell: %d roads (%d lanes, %d tracks, %d named); at zoom 14, %d white lane pixels, %d names\n", Hawes ? int(Hawes->Lines.size()) : 0, Lanes, Tracks, Named, White, int(Names.size()));
			Check(Hawes && Lanes > 500 && Tracks > 1000 && White > 500 && !Names.empty() && Route::MapStreets::CellsFor(Far).empty() && Route::MapStreets::KindOf("primary_link") == Route::MapStreets::Primary
					&& Route::MapStreets::KindOf("residential") == Route::MapStreets::Minor && Route::MapView::MaxZoom >= 16.0,
				"[map detail] zoomed in, the road map draws every lane and track of the cells in view, and writes their names");
		}
		const char* Dump = std::getenv("WORLD_MAP_PPM");
		if (Dump)
		{
			std::string Ppm = "P6\n" + std::to_string(V.W) + " " + std::to_string(V.H) + "\n255\n";
			for (size_t K = 0; K < Px.size(); K += 4) { Ppm += char(Px[K + 2]); Ppm += char(Px[K + 1]); Ppm += char(Px[K]); }
			Files::Write(Dump, Ppm);
		}
	}
	{
		int Same = 0, SameFilled = 0, SameAt = 0, SameSea = 0, Total = 0, Filled = 0, WithSea = 0;
		const auto T0 = std::chrono::steady_clock::now();
		for (const Json& R : Ref.Get("tiles")->A)
		{
			++Total;
			const TileKey Key{int(R.Num("z")), int(R.Num("x")), int(R.Num("y"))};
			std::string Bytes;
			if (!Files::Read(Files::Join(Data, "heights/" + Key.Rel() + "." + R.Str("ext")), Bytes)) continue;
			const std::shared_ptr<HeightTile> A = Store.Decode(Bytes, &Key, false), B = Store.Decode(Bytes, &Key, true);
			if (A == nullptr || B == nullptr || A->Size != int(R.Num("size"))) continue;
			if (Sha256Hex(A->Rgb.data(), A->Rgb.size()) == R.Str("rgb")) ++Same;
			if (Sha256Hex(B->Rgb.data(), B->Rgb.size()) == R.Str("despiked")) ++SameFilled;
			if (R.Str("rgb") != R.Str("despiked")) ++Filled;
			if (A->Sea.empty() == !R.Flag("sea") && (A->Sea.empty() || Sha256Hex(A->Sea.data(), A->Sea.size()) == R.Str("sea_mask"))) ++SameSea;
			if (!A->Sea.empty()) ++WithSea;
			const Json& At = *R.Get("at");
			const int S = A->Size;
			const double Got[4] = {A->At(0, 0), A->At(S - 1, 0), A->At(17, 401), A->At(S - 1, S - 1)};
			bool Ok = true;
			for (size_t K = 0; K < 4; ++K) Ok = Ok && Got[K] == Num(At, K);
			if (Ok) ++SameAt;
		}
		const double Ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - T0).count();
		std::printf("      %d tiles read twice in %.0f ms (%.1f ms a tile); %d have pits, %d have sea\n", Total, Ms, Ms / (2.0 * Total), Filled, WithSea);
		Check(Total >= 70 && Same == Total, "every height tile's pixels are Godot's, bit for bit (WebP lossless read by the game's own code)");
		Check(SameFilled == Total && Filled > 0, "with the pits filled they are still Godot's, bit for bit");
		Check(SameSea == Total && WithSea > 0, "which tiles have sea, and the sea's smoothed floor in each, are Godot's bit for bit");
		Check(SameAt == Total, "heights sampled from the tiles (the sea's floor among them) are exactly Godot's");
		Check(Store.Decode("not a picture", nullptr, false) == nullptr && Store.Decode(std::string(), nullptr, false) == nullptr, "junk is no tile");
	}

	// ------------------------------------------------------------------ two cells stitched into one region
	Region R;
	std::string Why;
	const bool Stitched = Region::NamedArea({Files::Join(Data, "cells")}, "swaledale", R, &Why);
	Check(Stitched, "the Swaledale area stitches from its two cells");
	if (!Stitched)
	{
		std::printf("      %s\n%d failed\n", Why.c_str(), Fails + 1);
		return 1;
	}
	{
		const Json& S = *Ref.Get("stitch");
		Check(R.Id == S.Str("id") && R.Hash == S.Str("hash") && R.Country == S.Str("country") && R.Sea == S.Flag("sea"), "its id, road hash and country are Godot's");
		Check(int(R.Nodes.size()) == int(S.Num("nodes")) && int(R.Edges.size()) == int(S.Num("edges")), "it has Godot's junctions and roads (7162 and 7500): the cells' shared roads joined once");
		Check(int(R.Names.size()) == int(S.Num("names")) && int(R.Bans.size()) == int(S.Num("bans")) && int(R.ComponentSize.size()) == int(S.Num("components")),
			"its road names, banned turns and connected pieces count as Godot's");
		Check(int(R.Buildings.size()) == int(S.Num("buildings")) && int(R.Pois.size()) == int(S.Num("pois")) && int(R.Landmarks.size()) == int(S.Num("landmarks"))
			&& int(R.Places.size()) == int(S.Num("places")), "its buildings, stops, landmarks and places count as Godot's (those on the shared edge kept once)");
		const Json& Bd = *S.Get("bounds");
		Check(Near(R.Bounds.X0, Num(Bd, 0), 0.01) && Near(R.Bounds.Z0, Num(Bd, 1), 0.01) && Near(R.Bounds.X1, Num(Bd, 2), 0.01) && Near(R.Bounds.Z1, Num(Bd, 3), 0.01), "its bounds are Godot's");
		Check(R.Classes.size() == S.Get("classes")->Size() && R.Surfaces.size() == 2 && R.Credits.size() == S.Get("credits")->Size()
			&& R.Credits.back() == S.Get("credits")->A.back().S, "its classes, surfaces and credits are Godot's");
		double Sx = 0.0, Sz = 0.0, Sl = 0.0;
		for (const P2& P : R.Nodes) { Sx += P.X; Sz += P.Z; }
		for (const RoadEdge& E : R.Edges) Sl += E.Length;
		Check(Sx == Num(*S.Get("node_sum"), 0) && Sz == Num(*S.Get("node_sum"), 1), "every junction is where Godot has it, to the last bit");
		Check(Near(Sl, S.Num("length_sum"), 0.5), "the roads' total length is Godot's (1,640 km) to half a metre");
		bool Ok = true;
		for (const Json& N : S.Get("some_nodes")->A)
		{
			const size_t I = size_t(Num(N, 0));
			Ok = Ok && R.Nodes[I].X == Num(N, 1) && R.Nodes[I].Z == Num(N, 2) && int(R.Adjacent[I].size()) == int(Num(N, 3)) && R.Component[I] == int(Num(N, 4));
		}
		Check(Ok, "sampled junctions have Godot's place, roads meeting and piece");
		Ok = true;
		for (const Json& E : S.Get("some_edges")->A)
		{
			const int Ei = int(Num(E, 0));
			const RoadEdge& G = R.Edges[size_t(Ei)];
			const P2 Mid = G.Line[G.Line.size() / 2];
			Ok = Ok && G.A == int(Num(E, 1)) && G.B == int(Num(E, 2)) && G.Class == int(Num(E, 3)) && G.Surface == int(Num(E, 4)) && G.Limit == int(Num(E, 5))
				&& G.Oneway == int(Num(E, 6)) && R.NameOf(Ei) == E.A[7].S && Near(G.Length, Num(E, 8), 1e-3) && int(G.Line.size()) == int(Num(E, 9)) && Mid.X == Num(E, 10)
				&& Mid.Z == Num(E, 11);
		}
		Check(Ok, "sampled roads have Godot's ends, class, surface, limit, direction, name, length and line");
		Ok = true;
		for (const Json& B : S.Get("some_buildings")->A)
		{
			const Building& G = R.Buildings[size_t(Num(B, 0))];
			Ok = Ok && Near(G.X, Num(B, 1), 1e-9) && Near(G.Z, Num(B, 2), 1e-9) && G.W == Num(B, 3) && G.D == Num(B, 4) && G.Yaw == Num(B, 5) && G.Height == Num(B, 6)
				&& G.More.size() == B.A.size() - 7 && (G.More.empty() || G.More[0] == Num(B, 7));
		}
		Check(Ok, "sampled buildings are Godot's, in Godot's order");
		Ok = true;
		for (size_t I = 0; I < S.Get("some_places")->A.size(); ++I)
		{
			const Json& P = S.Get("some_places")->A[I];
			Ok = Ok && R.Places[I].Str("name") == P.Str("name") && R.Places[I].Str("kind") == P.Str("kind") && Near(R.Places[I].Num("x"), P.Num("x"), 1e-9) && Near(R.Places[I].Num("z"), P.Num("z"), 1e-9);
		}
		Check(Ok, "the first places are Godot's (Angram, Appersett, Arkengarthdale...)");
		Ok = true;
		for (const Json& N : S.Get("nearest")->A) Ok = Ok && R.NearestNode(Num(N, 0), Num(N, 1)) == int(Num(N, 2)) && R.NearestConnected(Num(N, 0), Num(N, 1)) == int(Num(N, 3));
		Check(Ok, "the junction nearest 42 points, and the nearest on a real road network, are Godot's");
		Ok = true;
		for (size_t I = 0; I < S.Get("some_bans")->A.size(); ++I)
		{
			const Json& B = S.Get("some_bans")->A[I];
			Ok = Ok && R.Bans[I][0] == int(Num(B, 0)) && R.Bans[I][1] == int(Num(B, 1)) && R.Bans[I][2] == int(Num(B, 2)) && R.TurnBanned(R.Bans[I][0], R.Bans[I][1], R.Bans[I][2]);
		}
		Check(Ok && !R.TurnBanned(0, 0, 1), "the banned turns are Godot's");
		// (a one-way road only from its open end; a line read from either end)
		int OneWay = -1;
		for (size_t Ei = 0; Ei < R.Edges.size() && OneWay < 0; ++Ei)
			if (R.Edges[Ei].Oneway == 1) OneWay = int(Ei);
		const RoadEdge& E0 = R.Edges[0];
		Check(R.Passable(0, E0.A) && R.Passable(0, E0.B) && (OneWay < 0 || (R.Passable(OneWay, R.Edges[size_t(OneWay)].A) && !R.Passable(OneWay, R.Edges[size_t(OneWay)].B))),
			"a two-way road goes both ways, a one-way only from its open end");
		const std::vector<P2> Rev = R.LineFrom(0, E0.B);
		Check(R.OtherEnd(0, E0.A) == E0.B && Rev.front().X == E0.Line.back().X && Rev.back().Z == E0.Line.front().Z && R.ClassOf(0) == "track" && R.SurfaceOf(0) == "gravel",
			"a road's line reads from either end, and its class and surface have their names");
		Region None;
		Check(!Region::NamedArea({Files::Join(Data, "cells")}, "atlantis", None) && !Region::Stitch("x", "x", {Files::Join(Data, "nowhere")}, 0.0, 0.0, None), "an area the game hasn't got is refused");
	}

	// ------------------------------------------------------------------ the ground
	Terrain Land(Store, R.FrameLat, R.FrameLon);
	Land.SetBuildings(R.Buildings);
	{
		const Json& Zs = *Ref.Get("zooms");
		Check(Land.Zoom(0) == int(Num(Zs, 0)) && Land.Zoom(1) == int(Num(Zs, 1)) && Land.Zoom(2) == int(Num(Zs, 2)), "the three levels' zooms in the Dales are 14, 11 and 9");
		int Ok = 0, Total = 0;
		double Worst = 0.0;
		const auto T0 = std::chrono::steady_clock::now();
		for (const Json& H : Ref.Get("heights")->A)
		{
			++Total;
			const double X = Num(H, 0), Z = Num(H, 1);
			if (SameHeight(H.A[2], Land.Height(X, Z), 2e-3, Worst) && SameHeight(H.A[3], Land.HeightAtLevel(0, X, Z), 2e-3, Worst)
				&& SameHeight(H.A[4], Land.HeightAtLevel(1, X, Z), 2e-3, Worst) && SameHeight(H.A[5], Land.HeightAtLevel(2, X, Z), 2e-3, Worst))
				++Ok;
		}
		const double Us = std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - T0).count() / (4.0 * Total);
		std::printf("      %d points, four heights each: worst %.6f m from Godot; %.2f microseconds a height\n", Total, Worst, Us);
		Check(Total > 3000 && Ok == Total, "the ground at 3,779 points (1,279 of them by buildings, on their pads) is Godot's to 2 mm at every level");
		Check(std::isnan(Land.Height(400000.0, 0.0)) && std::isnan(Land.HeightAtLevel(7, 0.0, 0.0)), "there is no ground where there are no tiles");
	}
	{
		// A ride's own view: only the tiles within reach of its road, eased into the coarser level where they end.
		const Json& Rd = *Ref.Get("ride");
		const Json& Pins = *Rd.Get("road");
		const int N = int(Num(Pins, 4));
		std::vector<P2> Road;
		for (int I = 0; I <= N; ++I)
		{
			// (as Godot's Vector2.lerp makes them, in floats)
			const float T = float(double(I) / N), Ax = float(Num(Pins, 0)), Az = float(Num(Pins, 1)), Bx = float(Num(Pins, 2)), Bz = float(Num(Pins, 3));
			Road.push_back(P2(double(Ax + (Bx - Ax) * T), double(Az + (Bz - Az) * T)));
		}
		const std::shared_ptr<Terrain> Ride = Land.ForRoad(Road);
		const std::vector<TileKey> Keys = Ride->UsedKeys();
		bool Same = Keys.size() == Rd.Get("keys")->Size();
		for (size_t I = 0; Same && I < Keys.size(); ++I)
		{
			const Json& K = Rd.Get("keys")->A[I];
			Same = Keys[I] == TileKey{int(Num(K, 0)), int(Num(K, 1)), int(Num(K, 2))};
		}
		Check(Same && Ride->IsRide() && !Land.IsRide(), "a ride from Gunnerside to Grinton uses Godot's 26 tiles, in Godot's order");
		bool Boxes = true;
		for (const Json& B : Rd.Get("boxes")->A)
		{
			const Rect Box = Ride->KeyBox(TileKey{int(Num(B, 0)), int(Num(B, 1)), int(Num(B, 2))});
			// (Godot holds a tile's corners in degrees as floats, a third of a metre out up here; these are held in doubles)
			Boxes = Boxes && Near(Box.X0, Num(B, 3), 0.5) && Near(Box.Z0, Num(B, 4), 0.5) && Near(Box.X1, Num(B, 5), 0.5) && Near(Box.Z1, Num(B, 6), 0.5) && Box.X1 > Box.X0 && Box.Z1 > Box.Z0;
		}
		Check(Boxes, "each tile's box in the ride's frame is Godot's to within its own rounding");
		int Ok = 0, Total = 0, SeaOk = 0, Eased = 0;
		double Worst = 0.0;
		for (const Json& H : Rd.Get("heights")->A)
		{
			++Total;
			const double X = Num(H, 0), Z = Num(H, 1);
			const double Got = Ride->Height(X, Z);
			if (SameHeight(H.A[2], Got, 2e-3, Worst)) ++Ok;
			if (Ride->SeaAt(X, Z) == H.A[3].B) ++SeaOk;
			if (!std::isnan(Got) && std::fabs(Got - Land.Height(X, Z)) > 0.05) ++Eased;
		}
		std::printf("      %d points along the ride: worst %.6f m from Godot; %d differ from the map's own view (eased, or past the fine tiles)\n", Total, Worst, Eased);
		Check(Total == 2500 && Ok == Total, "the ride's ground at 2,500 points is Godot's to 2 mm, eased into the coarser levels where its tiles end");
		Check(SeaOk == Total, "none of it is sea, as Godot says");
		Check(Eased > 100, "away from the road the ride's ground is the coarser levels', not whatever fine tiles are on disk");
		bool Ready = true;
		for (const Json& Q : Rd.Get("ready")->A)
		{
			const Rect Area{Num(Q, 0), Num(Q, 1), Num(Q, 0) + Num(Q, 2), Num(Q, 1) + Num(Q, 2)};
			Ready = Ready && Ride->Ready(Area, 0) == Q.A[3].B && Ride->Ready(Area, 1) == Q.A[4].B && Ride->Ready(Area, 2) == Q.A[5].B;
		}
		Check(Ready && !Ride->Ready(Rect{0, 0, 10, 10}, 5), "whether the ground over 30 boxes is final at each level is as Godot says");
		// Two riders who planned the same road get the same ground, whatever else is on their disks.
		HeightStore Other;
		Other.Dirs.push_back(Files::Join(Data, "heights"));
		Terrain Land2(Other, R.FrameLat, R.FrameLon);
		Land2.SetBuildings(R.Buildings);
		const std::shared_ptr<Terrain> Ride2 = Land2.ForRoad(Road);
		bool Bitwise = true;
		for (size_t I = 0; I < 400; ++I)
		{
			const Json& H = Rd.Get("heights")->A[I];
			const double A = Ride->Height(Num(H, 0), Num(H, 1)), B = Ride2->Height(Num(H, 0), Num(H, 1));
			Bitwise = Bitwise && ((std::isnan(A) && std::isnan(B)) || A == B);
		}
		Check(Bitwise, "a second machine reading the same tiles gets the same ground to the last bit");
	}

	// ------------------------------------------------------------------ the store on disk
	{
		const std::string Tmp = Files::Join(TORQUE_WORLD_TMP, "world_test_store");
		HeightStore Mine;
		Mine.Disk = Tmp;
		const TileKey Fine{14, 8100, 5231}, Gone{14, 1, 1}, Coarse{9, 253, 163};
		Files::Remove(Files::Join(Tmp, Fine.Rel() + ".webp"));
		Files::Remove(Files::Join(Tmp, Gone.Rel() + ".none"));
		Mine.Reset();
		std::string Bytes;
		Check(!Mine.Has(Fine) && Mine.Tile(Fine) == nullptr, "an empty store has no tile");
		Check(Files::Read(Files::Join(Data, "heights/" + Fine.Rel() + ".webp"), Bytes) && !Mine.Store(Fine, "junk", false) && Mine.Store(Fine, Bytes, false) && Mine.Has(Fine)
			&& Mine.Tile(Fine) != nullptr && Mine.Tile(Fine)->Size == 512, "a fetched tile is kept on disk and read back; junk is refused");
		Mine.MarkNone(Gone);
		Check(Mine.Has(Gone) && Mine.IsNone(Gone) && Mine.Tile(Gone) == nullptr && !Mine.IsNone(Fine), "a tile Mapterhorn has none of is known as none: had, but no ground");
		Mine.MarkNone(Coarse);
		HeightStore Again;
		Again.Disk = Tmp;
		Check(Again.IsNone(Gone) && Again.Has(Fine) && !Again.IsNone(Coarse), "the next run remembers both; a coarse tile is never none (AWS has it)");
		Check(HeightStore::Url(Fine, false) == "https://tiles.mapterhorn.com/14/8100/5231.webp" && HeightStore::Url(Coarse, true) == "https://s3.amazonaws.com/elevation-tiles-prod/terrarium/9/253/163.png",
			"tiles are asked for at Mapterhorn's and AWS's addresses");
		// Sea only where a cell's profile has it.
		Check(Store.SeaIn(CellId{577, 711}) == -1, "a cell's sea isn't known until its profile says");
		Store.KnowSea(CellId{577, 711}, false);
		Check(Store.SeaIn(CellId{577, 711}) == 0 && Store.SeaIn(CellId{577, 712}) == -1, "then it is");
		Files::Remove(Files::Join(Tmp, Fine.Rel() + ".webp"));
		Files::Remove(Files::Join(Tmp, Gone.Rel() + ".none"));
		Files::Remove(Files::Join(Tmp, Coarse.Rel() + ".none"));
	}

	// ------------------------------------------------------------------ the world's store: index, downloads, a cell's own files
	{
		const std::string Kept = Files::Join(TORQUE_WORLD_TMP, "world_test_cells");
		Files::RemoveTree(Kept);
		int Asked = 0;
		bool Swap = false, Down = false;
		// (the test's own server: the store's files as SimTest keeps them, data/world/store)
		const CellStore::Fetcher Serve = [&](const std::string& Url, std::string& Body) {
			++Asked;
			const std::string Scheme = "store://", Tiles = "https://tiles.mapterhorn.com/", Aws = "https://s3.amazonaws.com/elevation-tiles-prod/terrarium/";
			if (Down) return 0;
			// (and the two tile servers: Mapterhorn has the fixtures' tiles, AWS one coarse tile only)
			if (Url.compare(0, Tiles.size(), Tiles) == 0) return Files::Read(Files::Join(Files::Join(Data, "heights"), Url.substr(Tiles.size())), Body) ? 200 : 404;
			if (Url.compare(0, Aws.size(), Aws) == 0) return Url.substr(Aws.size()) == "9/1/1.png" && Files::Read(Files::Join(Data, "png/rgb.png"), Body) ? 200 : 404;
			if (Url.compare(0, Scheme.size(), Scheme) != 0) return 0;
			std::string Rel = Url.substr(Scheme.size());
			if (Swap && Rel == "cells/c577_712.zip") Rel = "cells/c577_711.zip";   // (the wrong cell's zip)
			return Files::Read(Files::Join(Files::Join(Data, "store"), Rel), Body) ? 200 : 404;
		};
		CellStore Cells;
		Cells.Dir = Kept;
		Cells.IndexUrl = "store://index.json";
		Cells.Get = Serve;
		const std::shared_ptr<const WorldIndex> Idx = Cells.Index();
		const CellId A{577, 711}, B{577, 712}, NotYet{577, 713}, Sea{570, 700}, Nowhere{10, 10};
		Check(Idx->Cells.size() == 4 && Idx->Format == 1 && Idx->Cell(A) != nullptr && Idx->Cell(A)->Hash == "a3e8c61cc7b8cb72" && Idx->Cell(A)->Bytes == 415902
			&& Idx->Streams.count("577_711") == 1 && Idx->Sketches.count("28_35") == 1, "the store's index reads: its cells, their hashes and their own files' hashes");
		Check(Cells.StateOf(A, *Idx) == CellStore::EState::Baked && Cells.StateOf(Sea, *Idx) == CellStore::EState::Sea
			&& Cells.StateOf(Nowhere, *Idx) == CellStore::EState::Unknown, "a cell is baked (to fetch), sea, or not baked yet");
		Check(Cells.Finishing({A, B, NotYet, Sea}, *Idx) == std::vector<CellId>{NotYet}, "a cell baked minutes ago, its profile still on its way, counts as being finished");
		const int Before = Asked;
		Check(Cells.Index() == Idx && Asked == Before, "the index isn't asked for again within a quarter of an hour");
		Check(Files::Exists(Files::Join(Kept, "index.json")) && Files::Exists(Files::Join(Kept, "areas.json")), "it is kept on disk, with the named areas");
		// Fetching cells.
		Swap = true;
		Why = Cells.FetchCells({B});
		Check(!Why.empty() && Why.find("isn't the region the index names") != std::string::npos && Cells.StateOf(B, *Idx) == CellStore::EState::Baked
			&& !Files::IsDir(Files::Join(Kept, "c577_712.part")), "a download that isn't the cell the index names is refused, and nothing of it is left");
		Swap = false;
		int Steps = 0;
		Why = Cells.FetchCells({A, B, Sea, Nowhere}, [&](int Done, int Total) { Steps += Done == Steps + 1 && Total == 2 ? 1 : 100; });
		Check(Why.empty() && Steps == 2 && Cells.StateOf(A, *Idx) == CellStore::EState::Here && Cells.StateOf(B, *Idx) == CellStore::EState::Here,
			"the two Dales cells are fetched from their zips (the real store's own), checked against their hashes and put in place");
		const Json& Ex = *Ref.Get("extras");
		Check(CellStore::HashOfDir(Files::Join(Kept, "c577_711")) == Ex.Get("hash_of_dir")->A[0].S && CellStore::HashOfDir(Files::Join(Data, "cells/c577_712")) == Ex.Get("hash_of_dir")->A[1].S
			&& Ex.Get("hash_of_dir")->A[1].S == Idx->Cell(B)->Hash, "a cell's folder hashes as Godot hashes it, which is what the store's index says");
		const int AfterCells = Asked;
		Check(Cells.FetchCells({A, B}).empty() && Asked == AfterCells, "cells already here aren't fetched again");
		Why = Cells.FetchCells({NotYet});
		Check(Why.find("HTTP 404") != std::string::npos, "a cell the store can't send says why");
		Check(CellStore::InstallZip("not a zip", "c1_1", "", Kept) == "The download isn't a region zip." && !Files::IsDir(Files::Join(Kept, "c1_1")), "junk is no zip");
		// A cell's own files.
		Json File;
		const int BeforeKept = Asked;
		Check(Cells.Kept(CellStore::EKind::Streams, "577_711", *Idx, File) && File.Get("streams") != nullptr && Asked == BeforeKept + 1 && Cells.Kept(CellStore::EKind::Streams, "577_711", *Idx, File)
			&& Asked == BeforeKept + 1, "a cell's streams are fetched once, then read from disk");
		Files::Write(Files::Join(Kept, "stream/c577_711.json"), "{\"streams\":[]}");
		Check(Cells.Kept(CellStore::EKind::Streams, "577_711", *Idx, File) && File.Get("streams")->Size() > 100 && Asked == BeforeKept + 2,
			"a kept file that isn't the one the index names is fetched again");
		Check(!Cells.Kept(CellStore::EKind::Trees, "577_713", *Idx, File) && !Cells.Kept(CellStore::EKind::Sketches, "1_1", *Idx, File), "a file the index doesn't name isn't asked for");
		// The whole area, put together to ride.
		LoadedArea Area;
		const bool Loaded = LoadArea(Cells, Store, {A, B}, 54.34, -2.04, "Swaledale", Area, &Why);
		Check(Loaded && Area.Roads.Hash == R.Hash && Area.Roads.Nodes.size() == R.Nodes.size() && Area.Roads.Edges.size() == R.Edges.size() && Area.Roads.Id == "area:@577_711,577_712"
			&& Area.Cells.size() == 2, "the area loads from the fetched cells: the same roads as from the fixtures");
		if (Loaded)
		{
			const Region& G = Area.Roads;
			const double Tol = 0.05;   // (Godot places these from a frame held in floats, a couple of centimetres out here)
			bool Ok = int(G.Spans.size()) == int(Ex.Num("spans"));
			for (const Json& Sp : Ex.Get("some_spans")->A)
			{
				const Span& Mine = G.Spans[size_t(Num(Sp, 0))];
				Ok = Ok && Mine.Kind == int(Num(Sp, 1)) && Near(Mine.A.X, Num(Sp, 2), Tol) && Near(Mine.A.Z, Num(Sp, 3), Tol) && Near(Mine.B.X, Num(Sp, 4), Tol) && Near(Mine.B.Z, Num(Sp, 5), Tol);
			}
			Check(Ok, "its 189 bridges and tunnels are where Godot has them");
			size_t StreamPoints = 0;
			for (const Stream& St : G.Streams) StreamPoints += St.Line.size();
			Ok = int(G.Streams.size()) == int(Ex.Num("streams")) && int(StreamPoints) == int(Ex.Num("stream_points"));
			for (const Json& St : Ex.Get("some_streams")->A)
			{
				const Stream& Mine = G.Streams[size_t(Num(St, 0))];
				Ok = Ok && Mine.Kind == int(Num(St, 1)) && int(Mine.Line.size()) == int(Num(St, 2)) && Near(Mine.Line.front().X, Num(St, 3), Tol) && Near(Mine.Line.front().Z, Num(St, 4), Tol)
					&& Near(Mine.Line.back().X, Num(St, 5), Tol) && Near(Mine.Line.back().Z, Num(St, 6), Tol);
			}
			Check(Ok, "its 3,779 rivers and streams (33,512 points) are Godot's");
			auto SameNum = [](const Json& Want, double Got) { return Want.IsNull() ? std::isnan(Got) : Want.N == Got; };
			Ok = int(G.Scenery.Points.size()) == int(Ex.Num("points")) && int(G.Scenery.Lines.size()) == int(Ex.Num("lines")) && int(G.Scenery.Areas.size()) == int(Ex.Num("areas"))
				&& int(G.Scenery.Buildings.size()) == int(Ex.Num("looks"));
			Check(Ok, "its scenery counts as Godot's: 7,323 points, 12,198 lines, 718 areas, 156 buildings' looks");
			Ok = true;
			for (const Json& P : Ex.Get("some_points")->A)
			{
				const FeaturePoint& Mine = G.Scenery.Points[size_t(Num(P, 0))];
				Ok = Ok && Mine.Kind == P.A[1].S && Near(Mine.At.X, Num(P, 2), Tol) && Near(Mine.At.Z, Num(P, 3), Tol) && SameNum(P.A[4], Mine.Height) && SameNum(P.A[5], Mine.Elevation)
					&& SameNum(P.A[6], Mine.Heading) && Mine.Name == P.A[7].S && Mine.Id == P.A[8].S;
			}
			for (const Json& L : Ex.Get("some_lines")->A)
			{
				const FeatureLine& Mine = G.Scenery.Lines[size_t(Num(L, 0))];
				Ok = Ok && Mine.Kind == L.A[1].S && int(Mine.Line.size()) == int(Num(L, 2)) && Near(Mine.Line.front().X, Num(L, 3), Tol) && Near(Mine.Line.front().Z, Num(L, 4), Tol)
					&& Near(Mine.Line.back().X, Num(L, 5), Tol) && Near(Mine.Line.back().Z, Num(L, 6), Tol) && SameNum(L.A[7], Mine.Height) && SameNum(L.A[8], Mine.Width)
					&& Mine.Flags == int(Num(L, 9)) && Mine.Name == L.A[10].S && Mine.Id == L.A[11].S;
			}
			int Towers = 0;
			for (const Json& Ar : Ex.Get("some_areas")->A)
			{
				const FeatureArea& Mine = G.Scenery.Areas[size_t(Num(Ar, 0))];
				Ok = Ok && Mine.Kind == Ar.A[1].S && int(Mine.Ring.size()) == int(Num(Ar, 2)) && Near(Mine.Ring.front().X, Num(Ar, 3), Tol) && Near(Mine.Ring.front().Z, Num(Ar, 4), Tol)
					&& Near(Mine.Ring.back().X, Num(Ar, 5), Tol) && Near(Mine.Ring.back().Z, Num(Ar, 6), Tol) && SameNum(Ar.A[7], Mine.Height) && SameNum(Ar.A[8], Mine.Elevation)
					&& Mine.Name == Ar.A[9].S && Mine.Id == Ar.A[10].S && Mine.Group == Ar.A[11].S;
				if (Mine.Kind == "tower") ++Towers;
			}
			for (const Json& B2 : Ex.Get("some_looks")->A)
			{
				const BuildingLook& Mine = G.Scenery.Buildings[size_t(Num(B2, 0))];
				Ok = Ok && Near(Mine.At.X, Num(B2, 1), Tol) && Near(Mine.At.Z, Num(B2, 2), Tol);
				for (size_t K = 0; K < 6; ++K) Ok = Ok && Mine.Words[K] == B2.A[3 + K].S;
			}
			Check(Ok && Towers > 0, "sampled points, lines, areas, towers and buildings' looks are Godot's: kind, place, name, id and numbers");
			int CoverOk = 0, TreesOk = 0, Total = 0, Wooded = 0;
			for (const Json& L : Ex.Get("land")->A)
			{
				++Total;
				if (Area.Land->Cover(Num(L, 0), Num(L, 1)) == int(Num(L, 2))) ++CoverOk;
				const int Trees = Area.Land->TreesAt(Num(L, 0), Num(L, 1));
				if (Trees == int(Num(L, 3))) ++TreesOk;
				if (Trees > 0) ++Wooded;
			}
			Check(Total == 2500 && CoverOk == Total, "what covers the ground at 2,500 points (moor, grass, wood, water...) is Godot's");
			Check(TreesOk == Total && Wooded > 100 && Area.Land->HasTrees(), "the trees there (canopy height, how much of the square, leaf) are Godot's");
			Check(std::string(Terrain::CoverName(Terrain::CoverWater)) == "water" && Area.Land->Cover(9e6, 0.0) == -1 && Area.Land->TreesAt(9e6, 0.0) == -1, "off the cells there is no cover and no trees");
			Check(Store.SeaIn(B) == 0 && Area.FeaturesHash.size() == 12 && Near(Area.Land->Height(-2422.0, -4363.0), Land.Height(-2422.0, -4363.0), 1e-9),
				"the cells' profiles say they have no sea; the scenery has its own hash; the ground is the same ground");
		}
		// A ride by road, and the ground fetched for it.
		if (Loaded)
		{
			const Region& G = Area.Roads;
			const int From = G.NearestConnected(-2422.0, -4363.0), To = G.NearestConnected(7187.0, -4599.0);
			const std::vector<int> Path = G.ShortestPath(From, To);
			const std::vector<P2> Line = G.PathLine(From, Path);
			double Len = 0.0;
			bool Joined = !Path.empty(), Legal = true;
			int Node = From;
			for (size_t I = 0; I < Path.size(); ++I)
			{
				Len += G.Edges[size_t(Path[I])].Length;
				Joined = Joined && (G.Edges[size_t(Path[I])].A == Node || G.Edges[size_t(Path[I])].B == Node);
				Legal = Legal && G.Passable(Path[I], Node) && (I == 0 || !G.TurnBanned(Path[I - 1], Node, Path[I]));
				Node = G.OtherEnd(Path[I], Node);
			}
			const double Straight = G.Nodes[size_t(From)].DistanceTo(G.Nodes[size_t(To)]);
			std::printf("      Gunnerside to Grinton by road: %.1f km over %d roads (%.1f km as the crow flies)\n", Len / 1000.0, int(Path.size()), Straight / 1000.0);
			Check(Joined && Legal && Node == To && Len > Straight && Len < Straight * 1.6, "the shortest way by road from Gunnerside to Grinton joins up, keeps to the road rules and is a sensible length");
			std::vector<double> Along;
			const std::vector<P2> Road = Resample(Line, 30.0, &Along);
			bool Even = !Road.empty() && Near(Along.back(), Len, 1.0) && Line.front().X == G.Nodes[size_t(From)].X && Line.back().Z == G.Nodes[size_t(To)].Z;
			for (size_t I = 1; I < Road.size(); ++I) Even = Even && Road[I].DistanceTo(Road[I - 1]) <= 30.0 + 1e-6;
			Check(Even && G.ShortestPath(From, From).empty() && G.ShortestPath(-1, To).empty(), "its line runs junction to junction, with a point at least every 30 m");
			// The ground for it, fetched into an empty store.
			const std::string TileDir = Files::Join(TORQUE_WORLD_TMP, "world_test_tiles");
			Files::RemoveTree(TileDir);
			HeightStore Net;
			Net.Disk = TileDir;
			Terrain NetLand(Net, 54.34, -2.04);
			NetLand.SetBuildings(G.Buildings);
			const std::shared_ptr<Terrain> NetRide = NetLand.ForRoad(Road);
			const std::shared_ptr<Terrain> FixRide = Area.Land->ForRoad(Road);
			const size_t Keys = NetRide->UsedKeys().size();
			int Said = 0;
			const int BeforeTiles = Asked;
			const int Failed = FetchGround(Cells, Net, *NetRide, [&](int Done, int Total) { if (Done >= 1 && Done <= Total && Total == int(Keys)) ++Said; });
			Check(Failed == 0 && Said == int(Keys) && Asked - BeforeTiles >= int(Keys) && NetRide->Ready(NetRide->KeyBox(NetRide->UsedKeys()[0]), 0),
				"the ride's tiles are all fetched (six at a time) before it starts, each said as it comes");
			Check(Net.SeaIn(A) == 0 && !NetRide->CellsUnderRide().empty(), "and the profiles of the cells under it were read first, for their sea");
			int Same = 0, Finite = 0;
			double Low = 1e9, High = -1e9;
			for (const P2& P : Road)
			{
				const double H = NetRide->Height(P.X, P.Z), H2 = FixRide->Height(P.X, P.Z);
				if (!std::isnan(H)) { ++Finite; Low = std::fmin(Low, H); High = std::fmax(High, H); }
				if (H == H2) ++Same;
			}
			std::printf("      the road's ground: %d points, %.0f m to %.0f m above the sea\n", int(Road.size()), Low, High);
			Check(Finite == int(Road.size()) && Same == Finite && Low > 150.0 && High < 400.0, "the road has ground all the way, the same from fetched tiles as from the game's own");
			const int BeforeAgain = Asked;
			Check(FetchGround(Cells, Net, *NetRide) == 0 && Asked == BeforeAgain, "nothing is fetched twice");
			// What the servers haven't got.
			const TileKey NoFine{14, 5, 5}, FromAws{9, 1, 1}, NoCoarse{11, 7, 7};
			Check(Net.Fetch({NoFine, FromAws, NoCoarse}, Cells.Get, 2) == 1 && Net.IsNone(NoFine) && Net.Has(NoFine) && Net.Tile(NoFine) == nullptr && Net.Tile(FromAws) != nullptr
				&& Net.Tile(FromAws)->Size == 64 && !Net.Has(NoCoarse) && Files::Exists(Files::Join(TileDir, "9/1/1.png")),
				"a fine tile Mapterhorn has none of is marked none; a coarse one comes from AWS instead; one neither has is a failure");
			Check(Net.Fetch({NoFine}, nullptr) == 0 && Net.Fetch({NoCoarse}, nullptr) == 1, "with no network, only what is missing counts as not got");
			// The whole of it in one go, as the game's own check does it (-TorqueWorldTest).
			{
				HeightStore Net2;
				Net2.Disk = TileDir;
				const Geo GA = G.FrameOf().ToGeo(G.Nodes[size_t(From)].X, G.Nodes[size_t(From)].Z), GB = G.FrameOf().ToGeo(G.Nodes[size_t(To)].X, G.Nodes[size_t(To)].Z);
				int Said2 = 0;
				const RideCheck Rc = CheckRide(Cells, Net2, GA.Lat, GA.Lon, GB.Lat, GB.Lon, [&Said2](const std::string&) { ++Said2; });
				Json Back;
				Check(Rc.Ok && Rc.Why.empty() && Rc.Cells == 2 && Near(Rc.Km, Len / 1000.0, 0.01) && Rc.Points == Rc.WithGround && Rc.Points == int(Road.size()) && Rc.TilesFailed == 0
					&& Rc.Low > 150.0 && Rc.High < 400.0 && Rc.Climb > 20.0 && Rc.Steepest < 0.5 && Said2 == 4 && !Rc.Names.empty() && Rc.Credits.size() >= 3
					&& Json::Parse(Rc.Dump(), Back) && Back.Flag("ok") && Near(Back.Num("km"), Rc.Km, 1e-3),
					"the ride check does all of it from two places on the map: cells, the way by road, its ground, the road's heights");
				const RideCheck AtSea = CheckRide(Cells, Net2, 10.0, -30.0, 10.1, -30.0);
				Check(!AtSea.Ok && !AtSea.Why.empty(), "and says why not for a ride in the middle of the sea");
				// The ride itself (stage 2): its road laid, the ground cut to it, both as meshes.
				const std::shared_ptr<RidePlan> Plan = RidePlan::Make(Cells, Net2, GA.Lat, GA.Lon, GB.Lat, GB.Lon);
				Check(Plan->Ok && Plan->Why.empty() && Plan->Road.size() > 100 && Plan->Length > Len * 0.9 && Plan->Length < Len * 1.5 && Near(Plan->Road.back().Along, Plan->Length, 1e-9),
					"a ride is planned between the same two places: a road of its own, the quick way, about as long as the shortest");
				// A journey through a third pin, and in each style (Ride UK stage 4: the Route planner's).
				{
					// (a junction well off the quick way's line: a mile or two north of its middle)
					const Geo Mid = G.FrameOf().ToGeo((G.Nodes[size_t(From)].X + G.Nodes[size_t(To)].X) * 0.5, (G.Nodes[size_t(From)].Z + G.Nodes[size_t(To)].Z) * 0.5 - 2000.0);
					RouteRequest Three;
					Three.Pins = {{GA.Lat, GA.Lon, "Start"}, {Mid.Lat, Mid.Lon, "Via"}, {GB.Lat, GB.Lon, "End"}};
					Three.Mode = "main";
					const std::shared_ptr<RidePlan> Via = RidePlan::Make(Cells, Net2, Three);
					double ViaOff = 1e18;
					if (Via->Ok && Via->PinNodes.size() == 3)
					{
						const P2 ViaNode = Via->Area.Roads.Nodes[size_t(Via->PinNodes[1])];
						for (const RoadPoint& P : Via->Road) ViaOff = std::fmin(ViaOff, P.At.DistanceTo(ViaNode));
					}
					std::printf("      through a third pin: %.1f km (the quick way %.1f km), %.0f m from its junction at most; the last pin at %.1f km, the road runs on %.0f m\n",
						Via->Length / 1000.0, Plan->Length / 1000.0, ViaOff, Via->FinishM / 1000.0, Via->Length - Via->FinishM);
					Check(Via->Ok && Via->Length > Plan->Length + 500.0 && ViaOff < RidePlan::SpurM && Via->FinishM < Via->Length - 100.0 && Via->Length - Via->FinishM < RidePlan::RunOutM * 2.5 && Via->Request.Pins.size() == 3,
						"a journey goes through every pin in order (or within a short dead end of one), and its road runs on a little past the last");
					double Twist[4] = {0, 0, 0, 0}, Km[4] = {0, 0, 0, 0};
					bool AllOk = true;
					for (int Sty = 0; Sty < Route::StyleCount; ++Sty)
					{
						RouteRequest Two;
						Two.Pins = {{GA.Lat, GA.Lon, ""}, {GB.Lat, GB.Lon, ""}};
						Two.Mode = Route::Styles[Sty];
						const std::shared_ptr<RidePlan> Styled = RidePlan::Make(Cells, Net2, Two);
						AllOk = AllOk && Styled->Ok;
						std::vector<P2> StyledLine;
						for (const RoadPoint& P : Styled->Road) StyledLine.push_back(P.At);
						Twist[Sty] = Route::Twistiness(StyledLine);
						Km[Sty] = Styled->FinishM / 1000.0;
					}
					std::printf("      by style: main %.1f km (%.0f deg/km), scenic %.1f km (%.0f), tracks %.1f km (%.0f), curvy %.1f km (%.0f)\n", Km[0], Twist[0], Km[1], Twist[1], Km[2], Twist[2], Km[3], Twist[3]);
					Check(AllOk && Twist[3] >= Twist[0] * 0.95, "every style plans a ride between the same places, the curvy one no straighter than the quick way");
					// [co-op route] The quick way planned again given the scenic one's road: the scenic road.
					{
						RouteRequest Scenic;
						Scenic.Pins = {{GA.Lat, GA.Lon, ""}, {GB.Lat, GB.Lon, ""}};
						Scenic.Mode = "scenic";
						const std::shared_ptr<RidePlan> Host = RidePlan::Make(Cells, Net2, Scenic);
						RouteRequest Guest;
						Guest.Pins = Scenic.Pins;
						Guest.Mode = "main";
						Guest.Follow = Host->FollowPoints();
						const std::shared_ptr<RidePlan> Followed = RidePlan::Make(Cells, Net2, Guest);
						const double Alike = Route::FollowMatch(Followed->FollowPoints(), Host->FollowPoints()), Plain = Route::FollowMatch(Plan->FollowPoints(), Host->FollowPoints());
						std::printf("      co-op route: given the host's road %.3f alike (planned alone %.3f), %d junctions\n", Alike, Plain, int(Guest.Follow.size()));
						Check(Host->Ok && Followed->Ok && Alike > 0.99 && Near(Followed->Length, Host->Length, 1.0), "co-op route: a game given the host's road plans the very same road");
					}
					// What the planner shows of it before it is ridden.
					const RideSummary Sum = Via->Summary();
					const double Mph = Sum.Minutes > 0.0 ? Sum.Metres / 1609.344 / (Sum.Minutes / 60.0) : 0.0;
					std::printf("      summary: %.1f km, climb %.0f m, highest %.0f m, %.0f deg/km, %.0f min (%.0f mph on average), %.2f l at 5 l/100 km, %d map points\n",
						Sum.Metres / 1000.0, Sum.Climb, Sum.Highest, Sum.Twist, Sum.Minutes, Mph, Sum.Litres(5.0), int(Sum.Line.size()));
					Check(Near(Sum.Metres, Via->FinishM, 5.0) && Sum.Climb > 10.0 && Sum.Highest > Sum.Lowest && Sum.Highest < 800.0 && Mph > 20.0 && Mph < 60.0
							&& double(Sum.Line.size()) > Sum.Metres / 60.0 && Near(Sum.Line.front().Lat, GA.Lat, 0.01) && Near(Sum.Litres(5.0), Sum.Metres / 20000.0, 1e-9),
						"a ride is summed up to its finish: how far, the climb, the highest point, how twisty, about how long, the fuel, and its line for the map");
					// [OSM stage 2] The prop layer: with a kit for every kind, a square's props are the same each
					// time it is made, all inside it, none on a road; stiles and kissing gates stand in their lines.
					{
						std::shared_ptr<RidePlan> Kitted = std::make_shared<RidePlan>(*Plan);
						for (bool& M : Kitted->PropModelled) M = true;
						const P2 Middle = Plan->Road[Plan->Road.size() / 2].At;
						const double X0 = std::floor(Middle.X / 512.0) * 512.0 - 512.0, Z0 = std::floor(Middle.Z / 512.0) * 512.0 - 512.0;
						std::vector<RideProp> First, Again;
						int Total = 0, Inside = 0, OnRoad = 0;
						for (int Sq = 0; Sq < 9; ++Sq)
						{
							const double Sx = X0 + (Sq % 3) * 512.0, Sz = Z0 + (Sq / 3) * 512.0;
							Kitted->PropsTile(Sx, Sz, 512.0, First);
							Kitted->PropsTile(Sx, Sz, 512.0, Again);
							bool Alike = First.size() == Again.size();
							for (size_t K = 0; Alike && K < First.size(); ++K) Alike = First[K].X == Again[K].X && First[K].Kind == Again[K].Kind && First[K].Variant == Again[K].Variant;
							Check(Alike, "a square's props are the same each time it is made");
							for (const RideProp& P : First)
							{
								++Total;
								Inside += P.X >= 0.0f && P.X < 512.0f && P.Z >= 0.0f && P.Z < 512.0f ? 1 : 0;
								double Dist = 0.0, H = 0.0, Half = 0.0;
								int Which = 0;
								if (P.Kind != RidePlan::PropStreetLamp && Plan->Nearest(Sx + P.X, Sz + P.Z, Dist, H, nullptr, &Half, &Which) && Dist < Half + 0.3) ++OnRoad;
							}
						}
						std::printf("      props: %d in 9 squares (%d inside their square, %d on a road); %d stiles, %d kissing gates, %d bollards, %d benches, %d boards\n", Total, Inside, OnRoad,
							Plan->FurnitureCount(RidePlan::Stile), Plan->FurnitureCount(RidePlan::KissingGate), Plan->FurnitureCount(RidePlan::Bollard), Plan->FurnitureCount(RidePlan::Seat),
							Plan->FurnitureCount(RidePlan::InfoBoard));
						Check(Total > 0 && Inside == Total && OnRoad == 0, "the prop layer: a square's props inside it, none on a road");
						std::vector<RidePlan::PropKitRow> KitRows;
						std::string KitText;
						Check(Files::Read(Files::Join(TORQUE_REPO_DATA, "RideUK/prop_kit.json"), KitText) && RidePlan::ReadPropKit(KitText, KitRows) && int(KitRows.size()) == RidePlan::PropKinds,
							"Data/RideUK/prop_kit.json has a row for every kind of prop");
					}
					// [OSM stage 2 batch B] The power and the skyline: no telegraph wire longer than 120 m, none
					// lower than 5 m over a road, every pole on a wire turned to it; the tall things drawn near and
					// far, the same each time.
					{
						int Long = 0, Sagging = 0, Poles = 0, Turned = 0;
						for (const RidePlan::Wire& W : Plan->Wires)
						{
							const double Span = W.A.DistanceTo(W.B);
							if (Span > (W.High ? 500.0 : 120.0) + 1e-6) ++Long;
							for (int K = 1; K < 40; ++K)
							{
								const double T = K / 40.0;
								const P2 P = W.A + (W.B - W.A) * T;
								double Dist = 0.0, H = 0.0, Half = 0.0;
								int Which = 0;
								if (Plan->Nearest(P.X, P.Z, Dist, H, nullptr, &Half, &Which) && Dist < Half && W.Ya + (W.Yb - W.Ya) * T - 4.0 * W.Sag * T * (1.0 - T) - H < 4.99) { ++Sagging; break; }
							}
						}
						for (const RidePlan::Furnish& F : Plan->Furniture)
						{
							if (F.Kind != RidePlan::PowerPole) continue;
							++Poles;
							for (const RidePlan::Wire& W : Plan->Wires)
								if (!W.High && (W.A.DistanceTo(F.At) < 0.01 || W.B.DistanceTo(F.At) < 0.01))
								{
									const P2 D = W.B - W.A;
									Turned += std::fabs(D.X * F.Face.Z - D.Z * F.Face.X) / std::fmax(D.Length(), 1e-9) < 0.5 ? 1 : 0;
									break;
								}
						}
						int Kinds[RidePlan::TallKinds] = {};
						for (const RidePlan::TallThing& T : Plan->Talls) ++Kinds[T.Kind];
						int Solar = 0;
						for (const RidePlan::Yard& Y : Plan->Yards) Solar += Y.Solar ? 1 : 0;
						const P2 Middle = Plan->Road[Plan->Road.size() / 2].At;
						size_t NearTris = 0, FarTris = 0;
						bool Repeat = true;
						for (int Sq = 0; Sq < 9; ++Sq)
						{
							const double Sx = std::floor(Middle.X / 512.0) * 512.0 + (Sq % 3 - 1) * 512.0, Sz = std::floor(Middle.Z / 512.0) * 512.0 + (Sq / 3 - 1) * 512.0;
							RideMesh One, Two;
							One.OriginX = Two.OriginX = Sx;
							One.OriginZ = Two.OriginZ = Sz;
							Plan->SkylineTile(Sx, Sz, 512.0, 2, One);
							Plan->SkylineTile(Sx, Sz, 512.0, 2, Two);
							Repeat = Repeat && One.Pos == Two.Pos && One.Idx == Two.Idx;
							NearTris += One.Idx.size() / 3;
						}
						{
							RideMesh Far;
							Far.OriginX = Middle.X - 8192.0;
							Far.OriginZ = Middle.Z - 8192.0;
							Plan->SkylineTile(Middle.X - 8192.0, Middle.Z - 8192.0, 16384.0, 0, Far);
							FarTris = Far.Idx.size() / 3;
						}
						std::printf("      skyline: %d wires (%d left out), %d poles (%d turned to their wire), %d masts, %d monopoles, %d turbines, %d silos, %d tanks, %d pylons, %d kiosks, %d substations, %d solar farms; %zu triangles in 9 near squares, %zu far over 16 km\n",
							int(Plan->Wires.size()), Plan->WiresDropped, Poles, Turned, Kinds[RidePlan::TallMast], Kinds[RidePlan::TallMonopole], Kinds[RidePlan::TallTurbine], Kinds[RidePlan::TallSilo],
							Kinds[RidePlan::TallTank], Kinds[RidePlan::TallPylon], Kinds[RidePlan::TallKiosk], int(Plan->Yards.size()) - Solar, Solar, NearTris, FarTris);
						Check(!Plan->Wires.empty() && Long == 0 && Sagging == 0 && Repeat, "the power and the skyline: wires between the poles, none too long or low over a road, the same each time");
					}
					// [OSM stage 2 batch C] Field areas: each kind found, the ground tinted inside them, headstones
					// in the graveyards (none on a road), worked faces in the quarries.
					{
						int Kinds[RidePlan::FieldKinds] = {};
						for (const RidePlan::FieldArea& F : Plan->FieldAreas) ++Kinds[F.Kind];
						int Tinted = 0, Graves = 0, Faces = 0, Tested = 0, Each[RidePlan::FieldKinds] = {};
						for (size_t I = 0; I < Plan->FieldAreas.size(); ++I)
						{
							const RidePlan::FieldArea& F = Plan->FieldAreas[I];
							if ((F.Kind != RidePlan::FieldGraves && F.Kind != RidePlan::FieldQuarry) || Each[F.Kind] >= 10) continue;
							P2 Centre;
							RideShapes::RingArea(F.Ring, Centre);
							float Rgb[3] = {0.1f, 0.1f, 0.1f};
							if (!RideShapes::InRing(F.Ring, Centre.X, Centre.Z)) continue;
							++Tested;
							++Each[F.Kind];
							Tinted += Plan->FieldTint(Centre.X, Centre.Z, Rgb) ? 1 : 0;
							const double Sx = std::floor(Centre.X / 256.0) * 256.0, Sz = std::floor(Centre.Z / 256.0) * 256.0;
							RideMesh Stands;
							Stands.OriginX = Sx;
							Stands.OriginZ = Sz;
							Plan->FieldsTile(Sx, Sz, 256.0, 2, Stands);
							(F.Kind == RidePlan::FieldGraves ? Graves : Faces) += int(Stands.Idx.size() / 3);
						}
						std::printf("      fields: %d quarries, %d graveyards, %d allotments, %d orchards; %d of %d tested tinted inside; %d triangles of headstones, %d of quarry faces\n",
							Kinds[RidePlan::FieldQuarry], Kinds[RidePlan::FieldGraves], Kinds[RidePlan::FieldAllotments], Kinds[RidePlan::FieldOrchard], Tinted, Tested, Graves, Faces);
						Check(Kinds[RidePlan::FieldGraves] > 0 && Tinted == Tested && Graves > 0, "field areas: graveyards and quarries found and tinted, headstones stood in the graveyards");
					}
					// [churches stage 5] Churchyards: each one's gate on its yard's edge, its path from there to the
					// church's walk (1.5 m out, a corner's 2.1), its ground a graveyard pointing back at it; no wall run across the path; no headstone
					// on the path; and every mesh whole once a square's yards are built.
					{
						int Yards = 0, Made = 0, Bad = 0, OnPath = 0, Walls = 0, Whole = 1;
						for (size_t I = 0; I < Plan->Churchyards.size(); ++I)
						{
							const RidePlan::Churchyard& Y = Plan->Churchyards[I];
							++Yards;
							Made += Y.Made ? 1 : 0;
							Walls += int(Y.Walls.size());
							if (Y.Field < 0 || size_t(Y.Field) >= Plan->FieldAreas.size() || Plan->FieldAreas[size_t(Y.Field)].Yard != int(I)) { ++Bad; continue; }
							const RidePlan::FieldArea& F = Plan->FieldAreas[size_t(Y.Field)];
							bool OnEdge = false;
							for (size_t K = 0; K < F.Ring.size() && !OnEdge; ++K)
							{
								const P2 Ea = F.Ring[K], Eb = F.Ring[(K + 1) % F.Ring.size()];
								const double L2 = (Eb.X - Ea.X) * (Eb.X - Ea.X) + (Eb.Z - Ea.Z) * (Eb.Z - Ea.Z);
								const double T = L2 > 1e-9 ? std::clamp(((Y.Gate.X - Ea.X) * (Eb.X - Ea.X) + (Y.Gate.Z - Ea.Z) * (Eb.Z - Ea.Z)) / L2, 0.0, 1.0) : 0.0;
								OnEdge = std::hypot(Ea.X + (Eb.X - Ea.X) * T - Y.Gate.X, Ea.Z + (Eb.Z - Ea.Z) * T - Y.Gate.Z) < 0.05;
							}
							if (!OnEdge || Plan->OffChurch(Y, Y.PathEnd.X, Y.PathEnd.Z) > 2.13 || std::fabs(std::hypot(Y.Out.X, Y.Out.Z) - 1.0) > 1e-6) ++Bad;
							for (const auto& W : Y.Walls)
							{
								// (a wall run crossing the path: the two lines' ends either side of each other)
								const auto Side = [](const P2& La, const P2& Lb, const P2& P) { return (Lb.X - La.X) * (P.Z - La.Z) - (Lb.Z - La.Z) * (P.X - La.X); };
								if (Side(Y.Gate, Y.PathEnd, W.first) * Side(Y.Gate, Y.PathEnd, W.second) < 0.0 && Side(W.first, W.second, Y.Gate) * Side(W.first, W.second, Y.PathEnd) < 0.0) ++Bad;
							}
							if (I < 6)
							{
								// (its square's headstones, none within a metre of its path)
								const double Sx = std::floor(Y.Gate.X / 256.0) * 256.0, Sz = std::floor(Y.Gate.Z / 256.0) * 256.0;
								RideMesh Stones;
								Stones.OriginX = Sx;
								Stones.OriginZ = Sz;
								Plan->FieldsTile(Sx, Sz, 256.0, 2, Stones);
								const double Ux = Y.PathEnd.X - Y.Gate.X, Uz = Y.PathEnd.Z - Y.Gate.Z, L2 = Ux * Ux + Uz * Uz;
								for (size_t V = 0; V < Stones.Vertices(); ++V)
								{
									const double Px = Stones.Pos[V * 3] + Sx, Pz = Stones.Pos[V * 3 + 2] + Sz;
									const double T = L2 > 1e-9 ? std::clamp(((Px - Y.Gate.X) * Ux + (Pz - Y.Gate.Z) * Uz) / L2, 0.0, 1.0) : 0.0;
									if (std::hypot(Y.Gate.X + Ux * T - Px, Y.Gate.Z + Uz * T - Pz) < 0.8 && RideShapes::InRing(F.Ring, Px, Pz)) { ++OnPath; break; }
								}
								RideMesh Out, Washed, Houses, Roofs, Bricks;
								for (RideMesh* M : {&Out, &Washed, &Houses, &Roofs, &Bricks}) { M->OriginX = Sx; M->OriginZ = Sz; }
								Plan->BuildingsTile(Sx, Sz, 256.0, true, Plan->LookHere(Sx + 128.0, Sz + 128.0), Out, Washed, Houses, Roofs, Bricks);
								for (const RideMesh* M : {&Out, &Washed, &Houses, &Roofs, &Bricks})
									if ((!M->Alpha.empty() && M->Alpha.size() != M->Vertices()) || M->Uv.size() != M->Vertices() * 2 || M->Col.size() != M->Vertices() * 3) Whole = 0;
							}
						}
						std::printf("      churchyards: %d (%d made round their churches), %d wall runs; %d wrong, %d with a headstone on the path\n", Yards, Made, Walls, Bad, OnPath);
						Check(Yards > 0 && Walls > 0 && Bad == 0 && OnPath == 0 && Whole == 1,
							"churchyards: each gate on its yard's edge, its path to the church, no wall across it nor a headstone on it, the meshes whole");
					}
					// [OSM stage 2 batch D] Wild ground: cliffs, peaks, dams and weirs found and drawn near and far.
					{
						int Cliffs = 0, Dams = 0, Weirs = 0, Trigs = 0, Screes = 0, Reservoirs = 0;
						for (const RidePlan::WildLine& W : Plan->WildLines) (W.Kind == 0 ? Cliffs : W.Kind == 1 ? Dams : Weirs) += 1;
						for (const RidePlan::Summit& S : Plan->Summits) Trigs += S.Trig ? 1 : 0;
						for (const RidePlan::FieldArea& F : Plan->FieldAreas) { Screes += F.Kind == RidePlan::FieldScree ? 1 : 0; Reservoirs += F.Kind == RidePlan::FieldReservoir ? 1 : 0; }
						size_t NearWild = 0, FarWild = 0;
						for (const RidePlan::WildLine& W : Plan->WildLines)
						{
							if (W.Kind != 0 || NearWild > 0) continue;
							const double Sx = std::floor(W.Line[0].X / 256.0) * 256.0, Sz = std::floor(W.Line[0].Z / 256.0) * 256.0;
							RideMesh Near1;
							Near1.OriginX = Sx; Near1.OriginZ = Sz;
							Plan->WildTile(Sx, Sz, 256.0, 2, Near1);
							NearWild = Near1.Idx.size() / 3 + (Near1.Stone ? Near1.Stone->Idx.size() / 3 : 0);   // ([Nov 30] near cliffs in the scanned stone)
							RideMesh Far1;
							Far1.OriginX = Sx - 2048.0; Far1.OriginZ = Sz - 2048.0;
							Plan->WildTile(Sx - 2048.0, Sz - 2048.0, 4096.0, 0, Far1);
							FarWild = Far1.Idx.size() / 3;
						}
						std::printf("      wild: %d cliffs, %d dams, %d weirs, %d peaks (%d trig pillars), %d scree areas, %d reservoirs; %zu triangles near a cliff, %zu in its 4 km square far off\n",
							Cliffs, Dams, Weirs, int(Plan->Summits.size()), Trigs, Screes, Reservoirs, NearWild, FarWild);
						Check(Cliffs > 0 && !Plan->Summits.empty() && NearWild > 0 && FarWild > 0, "wild ground: cliffs drawn near and far, peaks marked");
					}
					// [OSM stage 3] Buildings by kind: every square with buildings in it drawn, terraces split into
					// houses, chimneys up, most doors on a road; no square over 150,000 triangles.
					{
						std::map<std::pair<int, int>, int> Squares;
						for (const Building& Bd : Plan->Area.Roads.Buildings) ++Squares[{int(std::floor(Bd.X / 256.0)), int(std::floor(Bd.Z / 256.0))}];
						RidePlan::BuildingTally Tally;
						size_t MostTris = 0, RoofTris = 0, BrickTris = 0, RoofFaces = 0, LevelFaces = 0;
						int Tiles = 0;
						for (const auto& Sq : Squares)
						{
							const double Sx = Sq.first.first * 256.0, Sz = Sq.first.second * 256.0;
							RideMesh Body, Wash, Homes, Tops, Brick;
							Body.OriginX = Wash.OriginX = Homes.OriginX = Tops.OriginX = Brick.OriginX = Sx;
							Body.OriginZ = Wash.OriginZ = Homes.OriginZ = Tops.OriginZ = Brick.OriginZ = Sz;
							const int KitBefore = Tally.KitChurches;
							const int FarmBefore = Tally.FarmKit;   // [everyday kits stage 4]
							Plan->BuildingsTile(Sx, Sz, 256.0, true, Plan->LookHere(Sx + 128.0, Sz + 128.0), Body, Wash, Homes, Tops, Brick, &Tally);
							MostTris = std::max(MostTris, (Body.Idx.size() + Wash.Idx.size() + Homes.Idx.size() + Tops.Idx.size() + Brick.Idx.size()) / 3);
							RoofTris += Tops.Idx.size() / 3;
							BrickTris += Brick.Idx.size() / 3;
							// (each roof's courses level: along the eaves, V the same at both ends of each face's eaves; a
							// square with a kit church or a farm kit building left out, its roofs' triangles not in quads)
							for (size_t Vq = 0; Tally.KitChurches == KitBefore && Tally.FarmKit == FarmBefore && Vq + 3 < Tops.Vertices(); Vq += 4)
							{
								++RoofFaces;
								if (std::fabs(Tops.Uv[Vq * 2 + 1] - Tops.Uv[(Vq + 1) * 2 + 1]) < 0.01f && Tops.Alpha.size() == Tops.Vertices()) ++LevelFaces;
							}
							++Tiles;
						}
						std::printf("      buildings: %d drawn in %d squares; %d terraces (%d houses), %d chimneys, %d barns, %d ruins, %d within 20 m of a road; at most %zu triangles in a square\n",
							Tally.Drawn, Tiles, Tally.Terraces, Tally.TerraceHouses, Tally.Chimneys, Tally.Barns, Tally.Ruins, Tally.NearRoad, MostTris);
						std::printf("      roofs: %zu triangles in M_RideRoof (%zu of %zu faces' courses level), %zu of brick in M_RideBrick\n", RoofTris, LevelFaces, RoofFaces, BrickTris);
						Check(Tally.Drawn > 0 && Tally.Terraces > 0 && Tally.Chimneys > Tally.Drawn / 4 && MostTris < 160000, "buildings by kind: terraces split into houses, chimneys up, no square too heavy");
						// ([eaves, Nov 24] 150000 until 171: the fascias, soffits, gutters and downpipes add about 8000 to the
						// heaviest square (147750 without them); -TorqueEaves=1 or 0 takes them back off)
						Check(RoofTris > 0 && LevelFaces == RoofFaces, "roofs drawn for their own surface, the courses level along the eaves");
					}
					// [towns stage 1] The town looks: the table read, York brick under clay tiles and Leeds brick
					// under slate as it says, a name the colours don't know refused.
					{
						const std::vector<TownEntry> Towns = TownTable();
						const TownEntry* York = nullptr;
						const TownEntry* Leeds = nullptr;
						int Unknown = 0;
						for (const TownEntry& T : Towns)
						{
							if (T.Name == "York") York = &T;
							if (T.Name == "Leeds") Leeds = &T;
							Tint Probe;
							Unknown += (!T.StoneName.empty() && !NamedStone(T.StoneName, Probe)) || (!T.BrickName.empty() && !NamedBrick(T.BrickName, Probe)) || (!T.TileName.empty() && !NamedTile(T.TileName, Probe)) ? 1 : 0;
						}
						bool Right = York != nullptr && Leeds != nullptr;
						if (Right)
						{
							const LocalLook Y = TownLook(LookAt(York->Lat, York->Lon), *York), Ld = TownLook(LookAt(Leeds->Lat, Leeds->Lon), *Leeds);
							Right = Y.BrickShare > 0.7f && Y.TileShare > 0.6f && Ld.BrickShare > 0.7f && Ld.TileShare < 0.3f && Ld.Soot >= 0.3f;
						}
						const int Squares = int(Plan->TownGrid.size());
						std::printf("      towns: %zu in the table (%d with a colour it doesn't know); %d km squares here with a town look (%d counted from tags, %d of the table's towns)\n",
							Towns.size(), Unknown, Squares, Plan->TownsCounted, Plan->TownsTabled);
						Check(TownsRead && Towns.size() >= 60 && Unknown == 0 && Right, "town looks: the table read, every colour known, York brick and clay tile, Leeds brick, slate and sooty stone");
					}
					// [towns stage 8] The famous streets' own looks: read, every colour known, each street's lines
					// together (within 1.5 km of its first point), its painted ones with their own colours; the
					// Shambles under clay tiles in setts, Tobermory painted away from the sea.
					{
						const std::vector<StreetEntry> Streets = StreetTable();
						int Unknown = 0, Apart = 0, Unwashed = 0;
						const StreetEntry* Shambles = nullptr;
						const StreetEntry* Tobermory = nullptr;
						for (const StreetEntry& S : Streets)
						{
							Tint Probe;
							const TownEntry& T = S.Look;
							Unknown += (!T.StoneName.empty() && !NamedStone(T.StoneName, Probe)) || (!T.BrickName.empty() && !NamedBrick(T.BrickName, Probe)) || (!T.TileName.empty() && !NamedTile(T.TileName, Probe)) ? 1 : 0;
							for (const auto& Way : S.Lines)
								for (const auto& Pt : Way)
									Apart += std::hypot((Pt.first - S.Lines[0][0].first) * 111.2, (Pt.second - S.Lines[0][0].second) * 111.2 * std::cos(Pt.first * 0.0174533)) > 1.5 ? 1 : 0;
							Unwashed += T.Paint > 0.5f && S.Washes.empty() ? 1 : 0;
							if (S.Name == "The Shambles, York") Shambles = &S;
							if (S.Name == "Main Street, Tobermory") Tobermory = &S;
						}
						bool Right = Shambles && Tobermory;
						if (Right)
						{
							const LocalLook Sh = StreetLook(LookAt(53.96, -1.08), *Shambles), Tob = StreetLook(LookAt(56.62, -6.07), *Tobermory);
							Right = Shambles->Setts && Sh.TileShare > 0.9f && Sh.Street && Tob.PaintAnywhere && Tob.WashCount >= 4 && Tob.RenderShare > 0.9f;
						}
						std::printf("      famous streets: %zu in the table (%d with a colour it doesn't know, %d points astray, %d painted without colours); %zu here\n",
							Streets.size(), Unknown, Apart, Unwashed, Plan->StreetsHere.size());
						Check(Streets.size() >= 25 && Unknown == 0 && Apart == 0 && Unwashed == 0 && Right, "famous streets: their looks read, every colour known, lines together, the Shambles tiled in setts, Tobermory painted");
					}
					// [towns stage 5] The materials atlas: read, every colour known; Bath in Bath stone, Aberdeen grey
					// granite, Haworth gritstone (and sooted), Ely cream gault brick, the Lancashire mill towns red
					// Accrington brick; a place no area holds keeps its region's look.
					{
						const std::vector<TownEntry> Areas = MaterialsAtlas();
						int Unknown = 0;
						for (const TownEntry& T : Areas)
						{
							Tint Probe;
							Unknown += (!T.StoneName.empty() && !NamedStone(T.StoneName, Probe)) || (!T.BrickName.empty() && !NamedBrick(T.BrickName, Probe)) || (!T.TileName.empty() && !NamedTile(T.TileName, Probe)) ? 1 : 0;
						}
						const auto TownAt = [](const char* Name, double Lat, double Lon)
						{
							for (const TownEntry& T : TownTable())
								if (T.Name == Name) return TownLook(AreaLook(T.Lat, T.Lon), T);
							return AreaLook(Lat, Lon);
						};
						Tint BathStone, Granite, Grit, Gault, Accrington;
						NamedStone("bath", BathStone); NamedStone("granite", Granite); NamedStone("gritstone", Grit); NamedBrick("gault", Gault); NamedBrick("accrington", Accrington);
						const LocalLook Bath = TownAt("Bath", 51.3811, -2.359), Aberdeen = TownAt("Aberdeen", 57.1497, -2.0943), Haworth = TownAt("Haworth", 53.8303, -1.9573);
						const LocalLook Ely = AreaLook(52.3986, 0.2627), Burnley = AreaLook(53.7893, -2.2405), NoArea = AreaLook(52.0, -4.4);
						const auto Alike = [](const Tint& P, const Tint& Q) { return std::fabs(P.R - Q.R) < 0.01f && std::fabs(P.G - Q.G) < 0.01f && std::fabs(P.B - Q.B) < 0.01f; };
						const bool Right = Alike(Bath.HouseStone, BathStone) && Bath.BrickShare < 0.2f && Alike(Aberdeen.HouseStone, Granite) && Alike(Haworth.HouseStone, Grit) && Haworth.Soot > 0.3f
							&& Alike(Ely.BrickColour, Gault) && Ely.BrickShare > 0.6f && Ely.From == LocalLook::FromAtlas && Alike(Burnley.BrickColour, Accrington) && Burnley.Soot > 0.3f
							&& NoArea.From == LocalLook::FromRegion;
						std::printf("      materials atlas: %zu areas (%d with a colour it doesn't know); %d km squares here from an area; Ely brick %.2f %.2f %.2f, Haworth soot %.2f\n",
							Areas.size(), Unknown, Plan->AtlasSquares, Ely.BrickColour.R, Ely.BrickColour.G, Ely.BrickColour.B, Haworth.Soot);
						Check(AtlasRead && Areas.size() >= 40 && Unknown == 0 && Right, "materials atlas: read, every colour known; Bath stone, Aberdeen granite, Haworth gritstone sooted, Ely gault brick, Lancashire Accrington brick");
					}
					// [towns stage 4] The house types: every kind has its periods; a terrace mostly Victorian sashes
					// with bays, an inter-war semi mostly hipped with bays; a pick always lands on a period.
					{
						const std::shared_ptr<const HouseTypes> Types = HouseTypesNow();
						bool Every = Types != nullptr, Picks = Every;
						for (int K = 0; Every && K < HouseTypes::Kinds; ++K)
						{
							Every = !Types->Periods[K].empty();
							for (double P : {0.0, 0.37, 0.999}) Picks = Picks && Types->Pick(K, P) != nullptr;
						}
						const HousePeriod* Terrace = Every ? Types->Pick(HouseTypes::Terrace, 0.1) : nullptr;
						const HousePeriod* Semi = Every ? Types->Pick(HouseTypes::Semi, 0.45) : nullptr;
						const bool Right = Terrace && Terrace->Name == "victorian" && Terrace->Window == int(LocalLook::Sash) && Terrace->Bay > 0.3
							&& Semi && Semi->Name == "interwar" && Semi->Hipped > 0.5 && Semi->Bay > 0.5;
						std::printf("      house types: %s; terrace pick %s, semi pick %s\n", TypesRead ? "read" : "built in", Terrace ? Terrace->Name.c_str() : "-", Semi ? Semi->Name.c_str() : "-");
						Check(TypesRead && Every && Picks && Right, "house types: the table read, every kind with its periods, terraces Victorian with bays, semis inter-war and hipped");
					}
					// [towns stage 2] The towers: drawn at their outlines and heights near, the tall ones far;
					// no box building drawn inside one.
					{
						size_t Near = 0;
						int Parts = 0;
						for (const RidePlan::TowerShape& T : Plan->TowerShapes) Parts += !T.Group.empty() && T.Group != T.Id ? 1 : 0;
						for (const RidePlan::TowerShape& T : Plan->TowerShapes)
						{
							if (T.Outline) continue;
							const double Sx = std::floor(T.Mid.X / 256.0) * 256.0, Sz = std::floor(T.Mid.Z / 256.0) * 256.0;
							RideMesh Near1;
							Near1.OriginX = Sx; Near1.OriginZ = Sz;
							Plan->TowersTile(Sx, Sz, 256.0, 2, Near1);
							Near += Near1.Idx.size() / 3;
						}
						RidePlan::BuildingTally Under;
						for (const RidePlan::TowerShape& T : Plan->TowerShapes)
						{
							const double Sx = std::floor(T.Mid.X / 256.0) * 256.0, Sz = std::floor(T.Mid.Z / 256.0) * 256.0;
							RideMesh Body, Wash, Homes, Tops, Brick;
							Body.OriginX = Wash.OriginX = Homes.OriginX = Tops.OriginX = Brick.OriginX = Sx;
							Body.OriginZ = Wash.OriginZ = Homes.OriginZ = Tops.OriginZ = Brick.OriginZ = Sz;
							Plan->BuildingsTile(Sx, Sz, 256.0, true, Plan->LookHere(Sx + 128.0, Sz + 128.0), Body, Wash, Homes, Tops, Brick, &Under);
						}
						std::printf("      towers: %zu (%d parts, %d drawn as their parts, %d with a height guessed); %zu triangles near them; %d box buildings left to them\n",
							Plan->TowerShapes.size(), Parts, Plan->TowersOutlines, Plan->TowersGuessed, Near, Under.UnderTowers);
						Check(!Plan->TowerShapes.empty() && Near > 0, "towers drawn at their true outlines, the box buildings under them left out");
					}
					// [OSM stage 1] The road's facts: the limit all along it, no stretch of it under 100 m, signs
					// where it changes, the place, and a ride time from the limits.
					{
						bool Short = false, Known = true;
						for (size_t K = 0; K < Plan->Limits.size(); ++K)
						{
							Short = Short || (Plan->Limits.size() > 1 && Plan->Limits[K].To - Plan->Limits[K].From < 100.0);
							Known = Known && (K == 0 || Plan->Limits[K].From == Plan->Limits[K - 1].To);
						}
						const RidePlan::RideNav N0 = Plan->NavAt(Plan->Road[0].At.X, Plan->Road[0].At.Z);
						const int Signs = Plan->FurnitureCount(RidePlan::Limit30) + Plan->FurnitureCount(RidePlan::LimitNational);
						const int Changes = int(Plan->Limits.size()) - 1;
						std::printf("      road facts: %d limit stretches, %d signs, start '%s' %d mph%s, %s\n", int(Plan->Limits.size()), Signs, N0.Road.c_str(), N0.Limit,
							N0.LimitAssumed ? " (assumed)" : "", N0.Place.c_str());
						Check(!Plan->Limits.empty() && !Short && Known && Signs <= Changes * 2 && Signs >= Changes && N0.Limit > 0 && !N0.Road.empty()
								&& N0.Place.find("England") != std::string::npos,
							"the road's facts: its limit all along it (no flicker under 100 m), a sign each way where it changes, the road's name, the county and country");
					}
					// [Nov 21] beenster, build 166 at Gigha: "ALL hedges and walls need ends". Every mapped wall, hedge and
					// bank drawn up to its own end is closed there: a face turned out of its end within half a metre
					// of it (a wall's end face, a hedge's leafy nose); and with the wall kit in, a wall head laid over
					// its end however short its last piece is. TORQUE_ENDS_DUMP=<dir> writes each end's square as .obj.
					{
						const Region& Rg = Plan->Area.Roads;
						const char* DumpTo = std::getenv("TORQUE_ENDS_DUMP");
						int Drawn = 0, Shut = 0, KitDrawn = 0, KitHeaded = 0, Dumped = 0;
						for (size_t Li = 0; Li < Rg.Scenery.Lines.size() && Drawn < 60; ++Li)
						{
							const FeatureLine& Fl = Rg.Scenery.Lines[Li];
							if (Fl.Line.size() < 2 || !(Fl.Kind == "wall" || Fl.Kind == "hedge")) continue;
							if (Fl.Line.front().DistanceTo(Fl.Line.back()) < 0.05) continue;
							for (int Which = 0; Which < 2; ++Which)
							{
								const P2 E = Which == 0 ? Fl.Line.front() : Fl.Line.back(), In = Which == 0 ? Fl.Line[1] : Fl.Line[Fl.Line.size() - 2];
								const double Lw = E.DistanceTo(In);
								if (Lw < 0.5) continue;
								const P2 Way = (E - In) * (1.0 / Lw);
								const double Tx = std::floor(E.X / 64.0) * 64.0, Tz = std::floor(E.Z / 64.0) * 64.0;
								// (an end in from its square's edges, so the square draws all of it)
								if (E.X - Tx < 3.0 || Tx + 64.0 - E.X < 3.0 || E.Z - Tz < 3.0 || Tz + 64.0 - E.Z < 3.0) continue;
								RideMesh Sq;
								Plan->SceneryTile(Tx, Tz, 64.0, 2.0, Sq);
								bool Near1 = false, Out1 = false;
								double Best = -1.0;
								for (const RideMesh* M : {&Sq, Sq.Stone.get()})
								{
									if (!M) continue;
									for (size_t T = 0; T + 2 < M->Idx.size(); T += 3)
									{
										double Cx = 0.0, Cz = 0.0;
										for (int Vk = 0; Vk < 3; ++Vk) { Cx += M->Pos[M->Idx[T + Vk] * 3] + M->OriginX; Cz += M->Pos[M->Idx[T + Vk] * 3 + 2] + M->OriginZ; }
										const P2 C(Cx / 3.0, Cz / 3.0);
										const double Off = (C - E).X * Way.X + (C - E).Z * Way.Z, Across = std::fabs((C - E).X * Way.Z - (C - E).Z * Way.X);
										if (Across > 1.3 || Off < -1.0 || Off > 0.6) continue;
										const uint32_t V0 = M->Idx[T];
										// (this line's own sides just short of its end: faces turned across it, a hedge's in its leaf
										// green, a wall's in the stone mesh; not some other thing standing there)
										const bool Leafy = M == &Sq && M->Col.size() >= (V0 + 1) * 3 && M->Col[V0 * 3 + 1] > M->Col[V0 * 3] && M->Col[V0 * 3 + 1] > M->Col[V0 * 3 + 2] && M->Col[V0 * 3 + 1] < 0.12f;
										const bool Mine = Fl.Kind == "hedge" ? Leafy : M != &Sq;
										if (Mine && Off < -0.3 && std::fabs(M->Nrm[V0 * 3] * Way.Z - M->Nrm[V0 * 3 + 2] * Way.X) > 0.5) Near1 = true;
										if (!Mine) continue;
										const double Facing = M->Nrm[V0 * 3] * Way.X + M->Nrm[V0 * 3 + 2] * Way.Z;
										if (Off > -0.5) Best = std::fmax(Best, Facing);
										if (Off > -0.5 && Facing > 0.45) Out1 = true;
									}
								}
								if (!Near1) continue;   // (not drawn to its end: a road, a railway or a gateway there)
								++Drawn;
								Shut += Out1 ? 1 : 0;
								if (!Out1) std::printf("      open end: %s %zu at %.1f, %.1f (best facing %.2f)\n", Fl.Kind.c_str(), Li, E.X, E.Z, Best);
								if (DumpTo && Dumped < 8 && (!Out1 || Dumped < 4))
								{
									std::string Obj;
									size_t Base = 0;
									for (const RideMesh* M : {&Sq, Sq.Stone.get()})
									{
										if (!M) continue;
										for (size_t Vi = 0; Vi < M->Vertices(); ++Vi)
										{
											const float* Cv = M->Col.size() >= (Vi + 1) * 3 ? &M->Col[Vi * 3] : nullptr;
											char Ln[160];
											std::snprintf(Ln, sizeof Ln, "v %.3f %.3f %.3f %.3f %.3f %.3f\n", M->Pos[Vi * 3] + M->OriginX - E.X, M->Pos[Vi * 3 + 1], M->Pos[Vi * 3 + 2] + M->OriginZ - E.Z,
												Cv ? Cv[0] : 0.25, Cv ? Cv[1] : 0.24, Cv ? Cv[2] : 0.22);
											Obj += Ln;
										}
										for (size_t T = 0; T + 2 < M->Idx.size(); T += 3)
											Obj += "f " + std::to_string(Base + M->Idx[T] + 1) + " " + std::to_string(Base + M->Idx[T + 1] + 1) + " " + std::to_string(Base + M->Idx[T + 2] + 1) + "\n";
										Base += M->Vertices();
									}
									char Name[96];
									std::snprintf(Name, sizeof Name, "/end_%d_%s_%.2f_%.2f_%.2f.obj", Dumped, Fl.Kind.c_str(), Way.X, Way.Z, Plan->Ground(E.X, E.Z));
									Files::Write(std::string(DumpTo) + Name, Obj);
									++Dumped;
								}
								if (Fl.Kind == "wall")
								{
									// (the wall kit in: its last piece's head over the end)
									Plan->PropModelled[RidePlan::PropWallStone] = Plan->PropModelled[RidePlan::PropWallEnd] = true;
									RideMesh Kit;
									Plan->SceneryTile(Tx, Tz, 64.0, 2.0, Kit);
									Plan->PropModelled[RidePlan::PropWallStone] = Plan->PropModelled[RidePlan::PropWallEnd] = false;
									++KitDrawn;
									if (DumpTo)
									{
										// (its wall lengths and heads, each: model variant x y z yaw pitch stretch, about the end)
										std::string List;
										for (const RideProp& Pr : Kit.Props)
										{
											if (Pr.Kind != RidePlan::PropWallStone && Pr.Kind != RidePlan::PropWallEnd) continue;
											if (std::hypot(Pr.X + Kit.OriginX - E.X, Pr.Z + Kit.OriginZ - E.Z) > 30.0) continue;
											char Ln[200];
											std::snprintf(Ln, sizeof Ln, "%s %d %.3f %.3f %.3f %.4f %.4f %.4f\n", Pr.Kind == RidePlan::PropWallEnd ? "end" : "stone", int(Pr.Variant),
												Pr.X + Kit.OriginX - E.X, Pr.Y, Pr.Z + Kit.OriginZ - E.Z, Pr.Yaw, Pr.Pitch, Pr.Stretch);
											List += Ln;
										}
										char Name[96];
										std::snprintf(Name, sizeof Name, "/wall_%d_%.2f_%.2f_%.2f.txt", KitDrawn, Way.X, Way.Z, Plan->Ground(E.X, E.Z));
										Files::Write(std::string(DumpTo) + Name, List);
									}
									for (const RideProp& Pr : Kit.Props)
										if (Pr.Kind == RidePlan::PropWallEnd && std::hypot(Pr.X + Kit.OriginX - E.X, Pr.Z + Kit.OriginZ - E.Z) < 0.6) { ++KitHeaded; break; }
								}
							}
						}
						std::printf("      wall and hedge ends drawn to their end: %d, closed %d; with the wall kit, walls %d, headed %d\n", Drawn, Shut, KitDrawn, KitHeaded);
						Check(Drawn > 0 && Shut == Drawn && KitHeaded == KitDrawn, "every wall and hedge is closed where it stops: an end face or a hedge's leafy end, a wall head with the kit in");
					}
					// The road's furniture (stage 5).
					{
						int Built = 0;
						for (unsigned char Bu : Plan->BuiltUp) Built += Bu;
						int OnRoad = 0, Labels = 0;
						for (const RidePlan::Furnish& F : Plan->Furniture)
						{
							// (gates and stiles stand in walls; one a road laid later runs through is not drawn: the prop layer's check)
							if (F.Kind == RidePlan::CattleGrid || F.Kind == RidePlan::FieldGate || F.Kind == RidePlan::Stile || F.Kind == RidePlan::KissingGate) continue;
							double H = Plan->RoadHeight(F.At.X, F.At.Z);
							if (!std::isnan(H) && F.Kind == RidePlan::PowerPole)
							{
								// ([smooth junctions] a pole placed before a junction built whole laid its arm through it: not drawn)
								double D0 = 0.0, H0 = 0.0, Hf0 = 0.0;
								int W0 = 0;
								if (Plan->Nearest(F.At.X, F.At.Z, D0, H0, nullptr, &Hf0, &W0) && Plan->WholeArmsOf.count(W0) != 0) continue;
							}
							if (!std::isnan(H)) ++OnRoad;
						}
						// (a square of ground with signs on it has their words: [OSM stage 6A] lettered in its signs'
						// layer, as many triangles as the name set alone has, and no text component for it)
						for (const RidePlan::Furnish& F : Plan->Furniture)
							if (F.Kind == RidePlan::NameSign)
							{
								RideMesh Stands, Alone;
								Plan->SceneryTile(std::floor(F.At.X / 64.0) * 64.0, std::floor(F.At.Z / 64.0) * 64.0, 64.0, 2.0, Stands);
								const float Ink[3] = {0.0f, 0.0f, 0.0f};
								SignText::Set(Alone, 0.0, 0.0, 0.0, 1.0, 0.0, 0.1, F.Text, Ink);
								bool Labelled = false;
								for (const RideMesh::Label& L : Stands.Labels) Labelled = Labelled || L.Text == F.Text;
								Labels = !Labelled && Stands.Signs && Alone.Idx.size() > 0 && Stands.Signs->Idx.size() >= Alone.Idx.size() ? 1 : 0;
								std::printf("      the name sign '%s': %zu triangles of lettering, %zu in its square's signs\n", F.Text.c_str(), Alone.Idx.size() / 3, Stands.Signs ? Stands.Signs->Idx.size() / 3 : size_t(0));
								break;
							}
						std::printf("      furniture: %d of %d road points built up; %d name signs, %d 30s, %d national limits, %d chevrons, %d lamps, %d cattle grids, %d poles, %d gates, %d post boxes; %d on a road\n",
							Built, int(Plan->Road.size()), Plan->FurnitureCount(RidePlan::NameSign), Plan->FurnitureCount(RidePlan::Limit30), Plan->FurnitureCount(RidePlan::LimitNational),
							Plan->FurnitureCount(RidePlan::Chevron), Plan->FurnitureCount(RidePlan::StreetLamp), Plan->FurnitureCount(RidePlan::CattleGrid), Plan->FurnitureCount(RidePlan::PowerPole),
							Plan->FurnitureCount(RidePlan::FieldGate), Plan->FurnitureCount(RidePlan::PostBox), OnRoad);
						Check(Built > 0 && Plan->FurnitureCount(RidePlan::NameSign) >= 2 && Plan->FurnitureCount(RidePlan::Limit30) >= 2 && Plan->FurnitureCount(RidePlan::LimitNational) >= 2
								&& Plan->FurnitureCount(RidePlan::StreetLamp) > 3 && Plan->FurnitureCount(RidePlan::PowerPole) > 10 && Plan->FurnitureCount(RidePlan::FieldGate) > 10 && OnRoad == 0 && Labels == 1,
							"the road's furniture: villages named and signed 30 coming in and national limit going out, lamps through them, poles, gates in the walls, none of it on a road");
						// [OSM stage 6B] The warnings: a triangle of a size Britain's signs come in, 0.5 m or more off the
						// road, none within 10 m of another sign facing the same way, each drawn in its square's signs.
						{
							int Warns = 0, Hills = 0, Bad = 0, Crowded = 0, Drawn = 0;
							std::vector<const RidePlan::Furnish*> Standing;
							for (const RidePlan::Furnish& F : Plan->Furniture)
							{
								const bool Sign = F.Kind == RidePlan::NameSign || F.Kind == RidePlan::Limit30 || F.Kind == RidePlan::LimitNational || F.Kind == RidePlan::WarnSign;
								if (!Sign) continue;
								for (const RidePlan::Furnish* O : Standing)
									if (O->At.DistanceTo(F.At) < 10.0 && O->Face.X * F.Face.X + O->Face.Z * F.Face.Z > 0.5 && (O->Kind == RidePlan::WarnSign || F.Kind == RidePlan::WarnSign)) ++Crowded;
								Standing.push_back(&F);
								if (F.Kind != RidePlan::WarnSign) continue;
								++Warns;
								Hills += F.Size == SignPlate::SymSteepDown || F.Size == SignPlate::SymSteepUp ? 1 : 0;
								RidePlan::NearHit Hit;
								const bool Near = Plan->NearestOf(F.At.X, F.At.Z, RidePlan::NearOpts(), Hit);
								const bool SizeOk = F.Big == 0.6 || F.Big == 0.75 || F.Big == 0.9 || F.Big == 1.2;
								if (!SizeOk || (Near && Hit.Dist < Hit.Half + 0.5 + F.Big * 0.5 - 0.05) || F.Size < 0.0 || F.Size >= SignPlate::SymKinds) ++Bad;
								if (Drawn == 0)
								{
									RideMesh Stands;
									Plan->SceneryTile(std::floor(F.At.X / 64.0) * 64.0, std::floor(F.At.Z / 64.0) * 64.0, 64.0, 2.0, Stands);
									Drawn = Stands.Signs && Stands.Signs->Idx.size() >= 3 * 40 ? 1 : -1;
								}
							}
							std::printf("      warnings: %d (%d hills), %d street name plates; %d too near the road or of a wrong size, %d crowding another sign\n", Warns, Hills,
								Plan->FurnitureCount(RidePlan::StreetPlate), Bad, Crowded);
							Check(Warns > 0 && Bad == 0 && Crowded == 0 && Drawn == 1, "the warnings: Britain's sizes, back from the road, never crowding another sign, drawn in the signs' layer");
						}
						int Churches = 0, Pubs = 0;
						for (unsigned char Role : Plan->BuildingRole) { Churches += Role == 1 ? 1 : 0; Pubs += Role == 2 ? 1 : 0; }
						std::printf("      and %d phone boxes, %d pub signs (%d pubs), %d churches with towers, %d level crossing barriers\n", Plan->FurnitureCount(RidePlan::PhoneBox),
							Plan->FurnitureCount(RidePlan::PubSign), Pubs, Churches, Plan->FurnitureCount(RidePlan::CrossingBarrier));
						// The livestock (stage 6): flocks and herds in the fields along the ride, lambs in spring, none on a road.
						{
							int Kinds[RidePlan::AnimalKinds] = {}, Trampled = 0, Squares = 0, Close = 0;
							const int Was = Plan->Month;
							int Spring = 0, Winter = 0;
							for (int M : {5, 1})
							{
								const_cast<RidePlan&>(*Plan).Month = M;
								// (the squares along it and those either side: they keep their distance from the roads)
								std::set<std::pair<long long, long long>> Done;
								for (size_t I = 0; I < Plan->Road.size(); I += 60)
									for (int Dx = -1; Dx <= 1; ++Dx)
										for (int Dz = -1; Dz <= 1; ++Dz)
										{
											const long long Cx = static_cast<long long>(std::floor(Plan->Road[I].At.X / 256.0)) + Dx, Cz = static_cast<long long>(std::floor(Plan->Road[I].At.Z / 256.0)) + Dz;
											if (!Done.insert({Cx, Cz}).second) continue;
											const double Tx = double(Cx) * 256.0, Tz = double(Cz) * 256.0;
											std::vector<RideAnimal> Herd;
											Plan->AnimalsTile(Tx, Tz, 256.0, Herd);
											Squares += M == 5 ? 1 : 0;
											for (const RideAnimal& Beast : Herd)
											{
												if (M == 5) ++Kinds[Beast.Kind];
												(M == 5 ? Spring : Winter) += Beast.Kind >= RidePlan::CowGraze ? 1 : 0;
												if (!std::isnan(Plan->RoadHeight(Tx + Beast.X, Tz + Beast.Z))) ++Trampled;
												for (const RoadPoint& Rp : Plan->Road)
													if (Rp.At.DistanceTo(P2(Tx + Beast.X, Tz + Beast.Z)) < RidePlan::FarFromRoad) { ++Close; break; }
											}
										}
							}
							const_cast<RidePlan&>(*Plan).Month = Was;
							std::printf("      animals in %d squares along it (May): %d ewes, %d lambs, %d cattle (January: %d cattle out); %d on a road, %d near the ride's road\n", Squares,
								Kinds[RidePlan::EweGraze] + Kinds[RidePlan::EweLook] + Kinds[RidePlan::EweLie], Kinds[RidePlan::Lamb], Spring, Winter, Trampled, Close);
							Check(Kinds[RidePlan::EweGraze] > 20 && Kinds[RidePlan::Lamb] > 5 && Spring > 0 && Winter < Spring && Trampled == 0 && Close == 0,
								"sheep in the fields with lambs in spring, cattle out in summer and mostly in for the winter, all well away from the roads");
						}
						// After dark (stage 7): lit windows and street lamps in the town squares, cat's eyes on the road
						// out of them.
						{
							size_t Glowing = 0, Lamps = 0, Eyes = 0;
							for (size_t I = 0; I < Plan->Road.size(); I += 64)
							{
								RideMesh Sq;
								Plan->LandTile(std::floor(Plan->Road[I].At.X / 256.0) * 256.0, std::floor(Plan->Road[I].At.Z / 256.0) * 256.0, 256.0, 64, Sq);
								if (Sq.Extra && Sq.Extra->Night) { Glowing += Sq.Extra->Night->Vertices(); Lamps += Sq.Extra->Lights.size() / 3; }
							}
							for (size_t I = 0; I + 1 < Plan->Road.size(); I += 400)
							{
								RideMesh Piece;
								Plan->RoadPiece(0, int(I), int(std::min(I + 400, Plan->Road.size() - 1)), Piece);
								if (Piece.Night) Eyes += Piece.Night->Vertices() / 4;
							}
							std::printf("      after dark: %zu glowing points (windows, lamp heads), %zu street lamp lights, %zu cat's eyes\n", Glowing, Lamps, Eyes);
							Check(Glowing > 100 && Lamps > 0 && Eyes > 100, "after dark the windows and street lamps light up and the cat's eyes line the road");
						}
						// The ride diary (stage 7): the road ridden kept, photos pinned, saved and read back.
						{
							DiaryRide Diary;
							Diary.Id = DiaryRide::IdFor(1700000000);
							Diary.Title = "Ride UK";
							const Frame F = Plan->Area.Roads.FrameOf();
							long long Clock = 1700000000;
							for (size_t I = 0; I < Plan->Road.size(); I += 3)
							{
								const Geo Spot = F.ToGeo(Plan->Road[I].At.X, Plan->Road[I].At.Z);
								Diary.Step(Spot.Lat, Spot.Lon, 20.0, 0.6, Clock++);
								if (I / 3 == Plan->Road.size() / 6) Diary.AddPhoto("photo_1.png", Clock);
							}
							DiaryRide Again;
							const bool Read = DiaryRide::FromJson(Diary.ToJson(), Again);
							std::printf("      diary: %s, %.1f km of %.1f ridden, %d track points, %d photo at %.1f km; read back %s\n", Diary.Id.c_str(), Diary.Metres / 1000.0,
								Plan->Length / 1000.0, int(Diary.Track.size()), int(Diary.Photos.size()), Diary.Photos.empty() ? 0.0 : Diary.Photos[0].Metres / 1000.0, Read ? "whole" : "FAILED");
							Check(Diary.Id == "20231114-221320" && DiaryRide::IdFor(0) == "19700101-000000" && std::fabs(Diary.Metres - Plan->Length) < Plan->Length * 0.03 && Read
									&& Again.Track.size() == Diary.Track.size() && Again.Photos.size() == 1 && Again.Photos[0].File == "photo_1.png" && std::fabs(Again.Metres - Diary.Metres) < 1.0,
								"the ride diary keeps the road ridden and the photo where it was taken, and reads back whole");
						}
						// The sat nav (stage 7): the turns along the ride and the stops by it.
						{
							std::string Spoken;
							for (const RidePlan::RideTurn& T : Plan->Turns)
							{
								char Buf[160];
								std::snprintf(Buf, sizeof Buf, "%s%.1f km %s%s", Spoken.empty() ? "" : "; ", T.Along / 1000.0,
									T.Turn == RidePlan::Finish ? "finish" : T.Turn < 0 ? (T.Turn == -1 ? "bear left" : T.Turn == -2 ? "left" : "sharp left") : T.Turn > 0 ? (T.Turn == 1 ? "bear right" : T.Turn == 2 ? "right" : "sharp right") : "straight on",
									T.Onto.empty() ? "" : (" onto " + T.Onto).c_str());
								Spoken += Buf;
							}
							int Kinds[RidePlan::StopKinds] = {};
							for (const RidePlan::RideStop& S : Plan->Stops) ++Kinds[S.Kind];
							std::printf("      sat nav: %d turns (%s)\n      stops: %d fuel, %d cafes, %d pubs, %d viewpoints, %d lay-bys\n", int(Plan->Turns.size()) - 1, Spoken.c_str(),
								Kinds[RidePlan::StopFuel], Kinds[RidePlan::StopCafe], Kinds[RidePlan::StopPub], Kinds[RidePlan::StopView], Kinds[RidePlan::StopLayby]);
							const RidePlan::RideNav Start = Plan->NavAt(Plan->Road[2].At.X, Plan->Road[2].At.Z);
							const RidePlan::RideNav Half = Plan->NavAt(Plan->Road[Plan->Road.size() / 2].At.X, Plan->Road[Plan->Road.size() / 2].At.Z, Plan->Road[Plan->Road.size() / 2].Along);
							std::printf("      at the start: %.1f km to go, next turn in %.0f m; half way %.1f km to go, next cafe %.0f m\n", Start.ToFinish / 1000.0, Start.ToTurn,
								Half.ToFinish / 1000.0, Half.ToStop[RidePlan::StopCafe]);
							bool Ordered = !Plan->Turns.empty() && Plan->Turns.back().Turn == RidePlan::Finish;
							for (size_t I = 1; I < Plan->Turns.size(); ++I) Ordered = Ordered && Plan->Turns[I].Along >= Plan->Turns[I - 1].Along;
							Check(Ordered && !Start.OffRoute && std::fabs(Start.ToFinish + Start.Along - Plan->FinishM) < 1.0 && Kinds[RidePlan::StopCafe] + Kinds[RidePlan::StopPub] > 2,
								"the sat nav: its turns in order to the finish, the stops by the road, the way left from the start");
						}
						// The road's surface (stage 7): patches, tar, grit, covers and paint under the wheels, along
						// the ride's road and a side road, each where RoadMarks lays it.
						{
							int Kinds[4] = {}, Proud = 0, Sunk = 0, Samples = 0, Grit = 0, Covers = 0;
							for (const int Which : FirstRoads(*Plan, 6))
							{
								const std::vector<RoadPoint>& Pts = Plan->RoadOf(Which);
								for (size_t I = 0; I + 1 < Pts.size(); ++I)
								{
									const P2 Dir = (Pts[I + 1].At - Pts[I].At) * (1.0 / std::max(Pts[I].At.DistanceTo(Pts[I + 1].At), 1e-6));
									const P2 Left(Dir.Z, -Dir.X);
									for (double Off = -Pts[I].Half + 0.1; Off < Pts[I].Half - 0.1; Off += 0.2)
									{
										const P2 At = Pts[I].At + Left * Off;
										const RidePlan::RideSurface S = Plan->SurfaceAt(At.X, At.Z);
										++Kinds[S.Kind];
										++Samples;
										Proud += S.Lift > 0.001 ? 1 : 0;
										Sunk += S.Lift < -0.001 ? 1 : 0;
									}
								}
								std::vector<RidePlan::RoadMark> Marks;
								Plan->RoadMarks(Which, 0.0, Pts.back().Along, Marks);
								for (const RidePlan::RoadMark& M : Marks) { Grit += M.Kind == RidePlan::MarkGrit ? 1 : 0; Covers += M.Kind == RidePlan::MarkCover ? 1 : 0; }
							}
							std::printf("      surface at %d points across the roads: tarmac %d, slick (paint, tar) %d, grit %d, steel %d; %d proud, %d sunk; %d grit stretches, %d covers\n",
								Samples, Kinds[0], Kinds[1], Kinds[2], Kinds[3], Proud, Sunk, Grit, Covers);
							Check(Kinds[1] > Samples / 200 && Kinds[1] < Samples / 8 && Kinds[3] > 0 && Proud > Samples / 100 && Sunk > 0 && Covers > 0 && Kinds[0] > Samples * 3 / 4,
								"the road's surface: mostly tarmac, with paint and tar, patches standing proud, iron covers in the towns");
						}
						// The sound of the place (stage 6): along the ride, the most town, water and sheep heard.
						{
							RidePlace Most;
							int Heard = 0;
							const auto Began = std::chrono::steady_clock::now();
							for (size_t I = 0; I < Plan->Road.size(); I += 25)
							{
								const RidePlace P = Plan->SoundsAt(Plan->Road[I].At.X, Plan->Road[I].At.Z);
								Most.Sea = std::max(Most.Sea, P.Sea); Most.Water = std::max(Most.Water, P.Water); Most.Town = std::max(Most.Town, P.Town);
								Most.Sheep = std::max(Most.Sheep, P.Sheep); Most.Cattle = std::max(Most.Cattle, P.Cattle);
								++Heard;
							}
							const double Each = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - Began).count() / std::max(Heard, 1);
							std::printf("      sounds at %d places along it (%.2f ms each), the most: sea %.2f, water %.2f, town %.2f, sheep %.2f, cattle %.2f\n", Heard, Each, Most.Sea, Most.Water, Most.Town, Most.Sheep, Most.Cattle);
							Check(Most.Sea == 0.0 && Most.Water > 0.5 && Most.Town > 0.5 && Most.Sheep > 0.3, "the dale sounds of its becks, its towns and its sheep, not the sea");
						}
						Check(Plan->FurnitureCount(RidePlan::PhoneBox) > 0 && Plan->FurnitureCount(RidePlan::PubSign) > 0 && Churches > 0, "villages have their phone boxes, pubs their signs by the road, churches their towers");
					}
					// The railways (stage 5): joined into lines, eased along, flush with a road they cross, their
					// cuttings and banks in the land, stations with their platforms and names.
					{
						int Active = 0, Crossings = 0, Flush = 0, BedOk = 0, BedN = 0;
						double Steepest = 0.0, SteepestOld = 0.0;
						for (const RidePlan::RailLine& Run : Plan->Rails)
						{
							Active += Run.Disused ? 0 : 1;
							for (size_t I = 0; I < Run.At.size(); ++I)
							{
								// ([156] a disused line, an old incline among them, as steep as 1 in 8: counted on its own)
								if (I > 0 && Run.Disused && Run.On[I] == 0 && Run.On[I - 1] == 0) SteepestOld = std::fmax(SteepestOld, std::fabs(Run.Top[I] - Run.Top[I - 1]) / RidePlan::RailStep);
								if (I > 0 && !Run.Disused && Run.On[I] == 0 && Run.On[I - 1] == 0 && std::fabs(Run.Top[I] - Run.Top[I - 1]) / RidePlan::RailStep > Steepest)
								{
									Steepest = std::fabs(Run.Top[I] - Run.Top[I - 1]) / RidePlan::RailStep;
									if (std::getenv("RAIL_DEBUG")) std::printf("steep %.3f at %zu of %zu (%.0f, %.0f) disused %d\n", Steepest, I, Run.At.size(), Run.At[I].X, Run.At[I].Z, int(Run.Disused));
								}
								if (Run.On[I] == 3)
								{
									++Crossings;
									const double Surface = Plan->RoadHeight(Run.At[I].X, Run.At[I].Z);
									Flush += !std::isnan(Surface) && std::fabs(Run.Top[I] + 0.27 - Surface) < 0.08 ? 1 : 0;
								}
								// (the land 4 m to the side of a stretch on the ground, away from any road, is its bed)
								if (Run.On[I] == 0 && I > 0 && I + 1 < Run.At.size() && Run.On[I - 1] == 0 && Run.On[I + 1] == 0 && I % 25 == 0)
								{
									const P2 D = Run.At[I + 1] - Run.At[I - 1];
									const P2 Side = P2(D.Z, -D.X) * (4.0 / D.Length());
									const P2 Q = Run.At[I] + Side;
									double Dist = 0.0, Top = 0.0;
									int On = 0;
									if (std::isnan(Plan->RoadHeight(Q.X, Q.Z)) && std::isnan(Plan->Ground(Q.X, Q.Z)) == false && Plan->NearRail(Q.X, Q.Z, Dist, Top, On) && On == 0
										&& std::isnan(Plan->RoadHeight(Run.At[I].X, Run.At[I].Z)))
									{
										RidePlan::NearOpts Opts;
										RidePlan::NearHit Hit;
										const bool ByRoad = Plan->NearestOf(Q.X, Q.Z, Opts, Hit) && Hit.Dist < Hit.Half + 25.0;
										if (!ByRoad)
										{
											++BedN;
											BedOk += std::fabs(Plan->Ground(Q.X, Q.Z) - (Top - 0.47)) < 0.05 ? 1 : 0;
										}
									}
								}
							}
						}
						int Named = 0;
						for (const RidePlan::Platform& Pl : Plan->Platforms)
						{
							const P2 Middle = Plan->Rails[size_t(Pl.Line)].At[size_t((Pl.First + Pl.Last) / 2)];
							RideMesh Stands;
							Plan->SceneryTile(std::floor(Middle.X / 64.0) * 64.0, std::floor(Middle.Z / 64.0) * 64.0, 64.0, 2.0, Stands);
							bool Has = false;
							for (const RideMesh::Label& L : Stands.Labels) Has = Has || L.Text == Pl.Name;
							// ([OSM stage 6A] or its name lettered in triangles: as many cream points as the name set alone)
							RideMesh Alone;
							const float Cream[3] = {0.9f, 0.9f, 0.9f};
							if (!Has && SignText::Set(Alone, 0.0, 0.0, 0.0, 1.0, 0.0, 0.2, Pl.Name, Cream))
							{
								size_t CreamPoints = 0;
								for (size_t V = 0; V < Stands.Vertices(); ++V) CreamPoints += Stands.Col[V * 3] == 0.9f && Stands.Col[V * 3 + 1] == 0.9f && Stands.Col[V * 3 + 2] == 0.9f ? 1 : 0;
								Has = CreamPoints >= Alone.Vertices();
							}
							Named += Has ? 1 : 0;
						}
						std::printf("      railways: %d lines (%d in use), %d level crossing points (%d flush), steepest %.1f%% (disused %.1f%%), bed beside the line %d of %d, %d platforms (%d named boards)\n",
							int(Plan->Rails.size()), Active, Crossings, Flush, Steepest * 100.0, SteepestOld * 100.0, BedOk, BedN, int(Plan->Platforms.size()), Named);
						Check(Active > 0 && Flush == Crossings && Steepest < 0.032 && SteepestOld < 0.13 && BedN > 3 && BedOk == BedN && !Plan->Platforms.empty() && Named == int(Plan->Platforms.size()),
							"the railways: eased to a railway's gradient, flush with the roads they cross, their beds cut and banked into the land, stations with platforms and named boards");
					}
				}
				if (Plan->Ok)
				{
					double Gap = 0.0, Step = 0.0, Off = 0.0, Under = 0.0, Kink = 0.0;
					int Welded = 0, OnRoad = 0;
					for (size_t I = 0; I < Plan->Road.size(); ++I)
					{
						const RoadPoint& P = Plan->Road[I];
						if (I > 0)
						{
							const double D = P.At.DistanceTo(Plan->Road[I - 1].At);
							Gap = std::fmax(Gap, D);
							if (D > 0.5) Step = std::fmax(Step, std::fabs(P.Height - Plan->Road[I - 1].Height) / D);
						}
						if (I > 0 && I + 1 < Plan->Road.size())
						{
							// (the change of grade from one stretch to the next, as over 4 m: points unevenly apart where a road's
							// run ends (road rulebook stage 3a) read a steady grade as a crest when their heights were only differenced)
							const double D0 = P.Along - Plan->Road[I - 1].Along, D1 = Plan->Road[I + 1].Along - P.Along;
							if (D0 > 0.5 && D1 > 0.5)
								Kink = std::fmax(Kink, 4.0 * std::fabs((Plan->Road[I + 1].Height - P.Height) / D1 - (P.Height - Plan->Road[I - 1].Height) / D0));
						}
						Off = std::fmax(Off, std::fabs(P.Height - Plan->Land->Height(P.At.X, P.At.Z)));
						double Rh = Plan->RoadHeight(P.At.X, P.At.Z);
						if (!std::isnan(Rh) && std::fabs(Rh - P.Height) < 0.05) { ++OnRoad; if (RidePlan::WholeJunctions) Rh = P.Height; }
						// (by a junction it is read back as welded to the other roads there: moved from its own by some, not far)
						else if (!std::isnan(Rh) && RidePlan::WholeJunctions && std::fabs(Rh - P.Height) < 0.6) { ++Welded; Rh = P.Height; }
						// ([smooth junctions] by a junction built whole the land is kept under the lowest of the tarmac near (its
						// piece, a mouth's two roads, 30 cm under the lower), so with junctions built whole it may lie lower under
						// the ride's road, by 80 cm at most, never higher)
						if (!P.Bridge && RidePlan::WholeJunctions)
						{
							const double Below = Plan->Ground(P.At.X, P.At.Z) - (Rh - RidePlan::Sink);
							Under = std::fmax(Under, Below > 0.0 ? Below : std::fmax(0.0, -Below - 0.8));
						}
						else if (!P.Bridge) Under = std::fmax(Under, std::fabs(Plan->Ground(P.At.X, P.At.Z) - (Rh - RidePlan::Sink)));
						else if (I > 0 && I + 1 < Plan->Road.size() && Plan->Road[I - 1].Bridge && Plan->Road[I + 1].Bridge && !(Plan->Ground(P.At.X, P.At.Z) <= Rh - 1.5 + 1e-9)) Under = 1e9;   // (under a deck the land is well clear of it)
					}
					std::printf("      the ride's road: %d points, %.2f m apart at most, steepest %.3f, sharpest crest %.3f m, %.2f m off the land at most\n",
						int(Plan->Road.size()), Gap, Step, Kink, Off);
					Check(Gap <= 4.0 + 1e-6 && Step < 0.35 && Kink < 0.08 && Off < 6.0, "its points are 4 m apart at most, its height smooth, and never far off the land");
					if (OnRoad + Welded != int(Plan->Road.size()) || Welded * 20 >= int(Plan->Road.size()) || Under >= 0.02) std::printf("      %d on the road, %d welded, of %d; the ground %.3f m over it at worst\n", OnRoad, Welded, int(Plan->Road.size()), Under);
					Check(OnRoad + Welded == int(Plan->Road.size()) && Welded * 20 < int(Plan->Road.size()) && Under < 0.02, "the road's height is read back along its middle, and the ground lies just under it");
					// Away from the road the ground is the land's own; beside it, the road's bench.
					const RoadPoint& Mid = Plan->Road[Plan->Road.size() / 2];
					const RoadPoint& Nx = Plan->Road[Plan->Road.size() / 2 + 1];
					P2 Dir = Nx.At - Mid.At;
					Dir = Dir * (1.0 / Dir.Length());
					const P2 Left(Dir.Z, -Dir.X);
					const P2 Far = Mid.At + Left * 200.0, Beside = Mid.At + Left * (Mid.Half + 2.0), Edge = Mid.At + Left * (Mid.Half - 0.5), Verge = Mid.At + Left * (Mid.Half + 0.6);
					double Dn = 0.0, Hn = 0.0;
					const bool FarIsFar = !Plan->Nearest(Far.X, Far.Z, Dn, Hn);
					Check((!FarIsFar || Plan->Ground(Far.X, Far.Z) == Plan->Land->Height(Far.X, Far.Z)) && std::fabs(Plan->Ground(Beside.X, Beside.Z) - (Mid.Height + RoadLine::CrossHeight(Mid.Half, Mid.Half, Mid.Bank) - RidePlan::Sink)) < 0.3
						&& !std::isnan(Plan->RoadHeight(Edge.X, Edge.Z)) && std::isnan(Plan->RoadHeight(Verge.X, Verge.Z)),
						"the bench beside the road is level with it, the road ends at its edge, and far from it the land lies as it did");
					// A square of ground and a piece of road as meshes.
					RideMesh Tile, Piece;
					const double X0 = std::floor(Mid.At.X / 256.0) * 256.0, Z0 = std::floor(Mid.At.Z / 256.0) * 256.0;
					Plan->LandTile(X0, Z0, 256.0, 64, Tile);
					// (any brook's or river's bank strips come after the grid and its skirt)
					bool Sound = Tile.Vertices() >= size_t(65 * 65 + 4 * 65) && Tile.Idx.size() >= size_t(64 * 64 * 6 + 4 * 64 * 6) && Tile.Nrm.size() == Tile.Pos.size() && Tile.Uv.size() == Tile.Vertices() * 2;
					int Up = 0, Tris = 0;
					double Worst = 0.0;
					for (size_t T = 0; T + 2 < Tile.Idx.size() && T < size_t(64 * 64 * 6); T += 3)
					{
						const float* A3 = &Tile.Pos[Tile.Idx[T] * 3], * B3 = &Tile.Pos[Tile.Idx[T + 1] * 3], * C3 = &Tile.Pos[Tile.Idx[T + 2] * 3];
						// (the y of the cross product of its two edges: up for a triangle wound as said)
						const double Ny = double(B3[2] - A3[2]) * double(C3[0] - A3[0]) - double(B3[0] - A3[0]) * double(C3[2] - A3[2]);
						++Tris;
						if (Ny > 0.0) ++Up;
					}
					for (size_t V = 0; V < size_t(65 * 65); ++V)
					{
						Sound = Sound && Tile.Nrm[V * 3 + 1] > 0.3f;
						Worst = std::fmax(Worst, std::fabs(double(Tile.Pos[V * 3 + 1]) - Plan->LandGround(X0 + double(Tile.Pos[V * 3]), Z0 + double(Tile.Pos[V * 3 + 2]), 4.0)));
					}
					Check(Sound && Up == Tris && Worst < 0.01, "a 256 m square of ground comes as a mesh with its skirt: every triangle facing up, every height the ground's");
					{
						// The far hills: a 16 km square (a point every 256 m) at the skyline heights' edge, 16 km
						// off the ride's road, is drawn where it has heights and stops where they end.
						RideMesh Far16;
						const P2 Out16 = Mid.At + Left * 16000.0;
						Plan->LandTile(std::floor(Out16.X / 16384.0) * 16384.0, std::floor(Out16.Z / 16384.0) * 16384.0, 16384.0, 64, Far16);
						bool AllHeights = true;
						for (size_t V = 0; V < Far16.Vertices(); ++V) AllHeights = AllHeights && !std::isnan(Far16.Pos[V * 3 + 1]);
						const size_t Quads = Far16.Idx.size() / 6;
						std::printf("      a 16 km square of the far hills 16 km off: %d of %d quads have heights\n", int(Quads), 64 * 64 + 4 * 64);
						Check(Quads > 300 && AllHeights, "the far hills come in 16 km squares out to the skyline heights' reach, stopping where those end");
					}
					Plan->RoadPiece(0, 100, 164, Piece);
					int RoadUp = 0, RoadTris = 0;
					for (size_t T = 0; T + 2 < Piece.Idx.size(); T += 3)
					{
						const float* A3 = &Piece.Pos[Piece.Idx[T] * 3], * B3 = &Piece.Pos[Piece.Idx[T + 1] * 3], * C3 = &Piece.Pos[Piece.Idx[T + 2] * 3];
						const double Ny = double(B3[2] - A3[2]) * double(C3[0] - A3[0]) - double(B3[0] - A3[0]) * double(C3[2] - A3[2]);
						++RoadTris;
						if (Ny > 0.0) ++RoadUp;
					}
					// (three strips a step: two shoulders and the tarmac; then any paint)
					Check(Piece.Vertices() >= 64 * 12 && Piece.Vertices() % 4 == 0 && RoadTris >= 64 * 6 && RoadUp == RoadTris && Piece.Col.size() == Piece.Pos.size()
						&& Mid.Half >= 1.6 && Mid.Half <= 3.7 && Plan->WidestHalf >= Mid.Half,
						"a piece of road comes as tarmac as wide as its class with a shoulder each side, coloured, every triangle facing up");
					// The road's line: no bend tighter than a bike can take.
					double Tightest = 1e9;
					{
						std::vector<double> Kx, Kz;
						for (const RoadPoint& P : Plan->Road) { Kx.push_back(P.At.X); Kz.push_back(P.At.Z); }
						for (size_t I = 2; I + 2 < Kx.size(); ++I)
						{
							const double Bd = RoadLine::Bend(Kx, Kz, I);
							if (Bd > 1e-9) Tightest = std::fmin(Tightest, 1.0 / Bd);
						}
					}
					// The roads that meet it.
					{
						int Meeting = 0, Level = 0, SidePts = 0;
						double WorstStep = 0.0;
						for (const RidePlan::SideRoad& Sd : PlanSideRoads(*Plan))
						{
							SidePts += int(Sd.Pts.size());
							for (int End = 0; End < 2; ++End)
							{
								const RoadPoint& Tip = End == 0 ? Sd.Pts.front() : Sd.Pts.back();
								double Dn2 = 0.0, Hn2 = 0.0, Half2 = 0.0;
								if (!Plan->Nearest(Tip.At.X, Tip.At.Z, Dn2, Hn2, nullptr, &Half2, nullptr, true) || Dn2 > Half2) continue;
								++Meeting;
								if (std::fabs(Tip.Height - Hn2) < 0.02) ++Level;
								else if (std::getenv("WT_DBG_LEVEL")) std::printf("      DBG side end at %.1f,%.1f: %.3f, the ride's road %.3f (%.2f m off its middle, half %.2f)\n", Tip.At.X, Tip.At.Z, Tip.Height, Hn2, Dn2, Half2);
							}
							for (size_t I = 1; I < Sd.Pts.size(); ++I)
							{
								const double D = Sd.Pts[I].At.DistanceTo(Sd.Pts[I - 1].At);
								if (D > 0.5) WorstStep = std::fmax(WorstStep, std::fabs(Sd.Pts[I].Height - Sd.Pts[I - 1].Height) / D);
							}
						}
						RideMesh SideMesh;
						if (!Plan->PlanSides().empty()) Plan->RoadPiece(Plan->PlanSides().front(), 0, 64, SideMesh);
						std::printf("      %d roads beside it in %d points; %d ends meet the ride's road, %d of them level with it; steepest %.2f\n", int(Plan->PlanSides().size()), SidePts, Meeting, Level, WorstStep);
						Check(Plan->PlanSides().size() > 20 && Meeting > 10 && Level == Meeting && WorstStep < 0.6 && SideMesh.Vertices() >= 12 && Plan->SideOf(Plan->PlanSides().back()) != nullptr,
							"the roads near the ride are laid too, each level with the ride's road where it meets it");
					}
					// Its bridges: the fixture's spans it crosses, each a deck with parapets.
					{
						int First = -1, Last = -1;
						for (size_t I = 0; I < Plan->Road.size(); ++I)
							if (Plan->Road[I].Bridge) { if (First < 0) First = int(I); Last = int(I); if (I + 1 < Plan->Road.size() && !Plan->Road[I + 1].Bridge) break; }
						RideMesh Deck, Plain;
						if (First >= 0) Plan->RoadPiece(0, First, Last, Deck);
						Plan->RoadPiece(0, 100, 100 + std::max(Last - First, 1), Plain);
						float Highest = -1e9f, Lowest = 1e9f;
						// ([Nov 18] the parapets and underside in the deck's stone, Deck.Stone)
						for (const RideMesh* Part : {&Deck, Deck.Stone.get()})
							for (size_t V = 0; Part && V < Part->Vertices(); ++V) { Highest = std::fmax(Highest, Part->Pos[V * 3 + 1]); Lowest = std::fmin(Lowest, Part->Pos[V * 3 + 1]); }
						std::printf("      %d bridges and %d tunnels on it; the first deck is %d knots\n", Plan->Bridges, Plan->Tunnels, First >= 0 ? Last - First + 1 : 0);
						Check(Plan->Bridges == 0 || (First >= 0 && Last > First && Deck.Stone && Deck.Stone->Vertices() >= 24 && Highest - Lowest > 2.0 && Highest - Lowest < 2.2 + std::fabs(Plan->Road[size_t(Last)].Height - Plan->Road[size_t(First)].Height) + 0.5),
							"where the road crosses a mapped bridge it is a deck with parapets a metre high, the land under it left alone");
					}
					// A tunnel (the fixture's ride has none, so 30 knots of it are called one): a tube with the
					// hill laid back over it and a headwall at each mouth.
					{
						size_t T0 = 0;
						for (size_t I = 150; I + 40 < Plan->Road.size() && T0 == 0; ++I)
						{
							bool Clear = true;
							for (size_t J = I - 12; J < I + 42 && Clear; ++J) Clear = !Plan->Road[J].Bridge;
							// (and no other road near its middle, so the hill over it is the land's own)
							RidePlan::NearOpts Others;
							Others.NotRoad = 0;
							RidePlan::NearHit Hit;
							if (Clear && !Plan->NearestOf(Plan->Road[I + 15].At.X, Plan->Road[I + 15].At.Z, Others, Hit)) T0 = I;
						}
						RideMesh Open, Bore;
						Plan->RoadPiece(0, int(T0) - 4, int(T0) + 34, Open);
						for (size_t I = T0; I < T0 + 30; ++I) Plan->Road[I].Tunnel = true;
						Plan->RoadPiece(0, int(T0) - 4, int(T0) + 34, Bore);
						const RoadPoint& Pm = Plan->Road[T0 + 15];
						const double Top = RidePlan::TubeWall + RidePlan::TubeArch;
						double Roof = -1e9, LidLow = 1e9;
						int Grass = 0, Wall = 0;
						for (size_t V = 0; V < Bore.Vertices(); ++V)
						{
							const double X = Bore.OriginX + Bore.Pos[V * 3], Y = Bore.Pos[V * 3 + 1], Z = Bore.OriginZ + Bore.Pos[V * 3 + 2];
							// (the hill's grass, not the verge's brighter grass on the shoulders: build 147)
							const bool Green = Bore.Col[V * 3 + 1] > Bore.Col[V * 3] * 1.15 && Bore.Col[V * 3 + 1] > Bore.Col[V * 3 + 2] * 1.5 && Bore.Col[V * 3 + 1] < 0.13f;
							if (Green) ++Grass;
							else if (Bore.Col[V * 3] > 0.3f && Bore.Col[V * 3] < 0.4f) ++Wall;
							const double D = std::hypot(X - Pm.At.X, Z - Pm.At.Z);
							if (!Green && D < 0.5) Roof = std::fmax(Roof, Y - Pm.Height);
							if (Green && D < 0.5) LidLow = std::fmin(LidLow, Y - Pm.Height);
						}
						int LidTris = 0, LidUp = 0;
						for (size_t T = 0; T + 2 < Bore.Idx.size(); T += 3)
						{
							const uint32_t Va = Bore.Idx[T], Vb = Bore.Idx[T + 1], Vc = Bore.Idx[T + 2];
							if (!(Bore.Col[Va * 3 + 1] > Bore.Col[Va * 3] * 1.15 && Bore.Col[Va * 3 + 1] > Bore.Col[Va * 3 + 2] * 1.5 && Bore.Col[Va * 3 + 1] < 0.13f)) continue;
							const float* A3 = &Bore.Pos[Va * 3], * B3 = &Bore.Pos[Vb * 3], * C3 = &Bore.Pos[Vc * 3];
							++LidTris;
							if (double(B3[2] - A3[2]) * double(C3[0] - A3[0]) - double(B3[0] - A3[0]) * double(C3[2] - A3[2]) > 0.0) ++LidUp;
						}
						const double Cut = Plan->Ground(Pm.At.X, Pm.At.Z), FarOff = Plan->Ground(Pm.At.X, Pm.At.Z, 64.0), Lie = Plan->Land->Height(Pm.At.X, Pm.At.Z);
						std::printf("      a tunnel of 30 knots at %.2f km: its roof %.1f m over the road, the hill's lid %.1f m; %d more points than the open road\n",
							Pm.Along / 1000.0, Roof, LidLow, int(Bore.Vertices()) - int(Open.Vertices()));
						Check(T0 > 0 && Bore.Vertices() > 29 * 4 * 20 &&   /* (the open road's ragged country edges are finer than its pieces) */ Bore.Vertices() % 4 == 0 && Near(Roof, Top, 0.01) && LidLow >= Top + 0.59 && Grass > 29 * 14 * 4 - 1 && Wall > 0 && LidTris == 29 * 14 * 2 && LidUp == LidTris
							&& Near(Cut, Pm.Height + RoadLine::CrossHeight(0.0, Pm.Half, Pm.Bank) - RidePlan::Sink, 1e-6) && FarOff == Lie,
							"a tunnel is a tube with an arched roof, the hill laid back over it clear of the arch and a headwall at each mouth; the far-off land has no cutting there");
						{
							// Its lamps: a pair every 10 m high on the arch, inside the tube, and a real light every 30 m.
							const double Span = Plan->Road[T0 + 29].Along - Plan->Road[T0].Along;
							const int Lamps = Bore.Glow ? int(Bore.Glow->Vertices() / 4) : 0;
							bool Inside = Bore.Glow != nullptr;
							if (Bore.Glow)
								for (size_t V = 0; V < Bore.Glow->Vertices(); ++V)
								{
									double D = 0.0, H = 0.0;
									const double X = Bore.Glow->OriginX + Bore.Glow->Pos[V * 3], Z = Bore.Glow->OriginZ + Bore.Glow->Pos[V * 3 + 2];
									if (!Plan->Nearest(X, Z, D, H, nullptr, nullptr, nullptr, true)) { Inside = false; continue; }
									const double LampUp = Bore.Glow->Pos[V * 3 + 1] - H;
									if (LampUp < RidePlan::TubeWall || LampUp > RidePlan::TubeWall + RidePlan::TubeArch) Inside = false;
								}
							std::printf("      its lamps: %d along %.0f m, %d real lights\n", Lamps, Span, int(Bore.Lights.size() / 3));
							Check(Lamps >= int(Span / RidePlan::LampStep) * 2 - 2 && Lamps <= int(Span / RidePlan::LampStep) * 2 + 4 && Inside && Bore.Lights.size() / 3 >= size_t(Span / RidePlan::LightStep) - 1 && Open.Glow == nullptr,
								"and lamps along it, high on the arch inside, with a few real lights; none on the open road");
						}
						for (size_t I = T0; I < T0 + 30; ++I) Plan->Road[I].Tunnel = false;
					}
					// Junction mouths: corners rounded, give-way lines across the lesser road, the edge line broken.
					{
						int Mouths = 0, GiveWays = 0, Painted = 0, Tested = 0, FacingUp = 0, Broken = 0, Wide = 0;
						for (size_t W = 0; W < Plan->PlanSides().size(); ++W)
						{
							const RidePlan::SideRoad& Sd = (*Plan->SideOf(Plan->PlanSides()[W]));
							if (Plan->WholeHidden(Plan->PlanSides()[W])) continue;   // ([smooth junctions] inside a junction built whole: its mouths are the piece's)
							bool Decked = false;
							for (const RoadPoint& P : Sd.Pts) Decked = Decked || P.Bridge || P.Tunnel;
							for (int End = 0; End < 2; ++End)
							{
								const RidePlan::Mouth& M = Sd.Mouths[End];
								if (!M.Is) continue;
								++Mouths;
								if (!M.GiveWay || Decked) continue;
								++GiveWays;
								RideMesh Mesh;
								const int Count = int(Sd.Pts.size());
								Plan->RoadPiece(Plan->PlanSides()[W], End == 0 ? 0 : std::max(0, Count - 1 - 64), End == 0 ? std::min(64, Count - 1) : Count - 1, Mesh);
								bool Marks = false, AllUp = true;
								for (size_t V = 0; V < Mesh.Vertices(); ++V)
									if (Mesh.Col[V * 3] > 0.8f && std::hypot(Mesh.OriginX + Mesh.Pos[V * 3] - M.At.X, Mesh.OriginZ + Mesh.Pos[V * 3 + 2] - M.At.Z) < Sd.Pts[0].Half * 2.5 + 1.0) Marks = true;
								for (size_t T = 0; T + 2 < Mesh.Idx.size(); T += 3)
								{
									const float* A3 = &Mesh.Pos[Mesh.Idx[T] * 3], * B3 = &Mesh.Pos[Mesh.Idx[T + 1] * 3], * C3 = &Mesh.Pos[Mesh.Idx[T + 2] * 3];
									if (!(double(B3[2] - A3[2]) * double(C3[0] - A3[0]) - double(B3[0] - A3[0]) * double(C3[2] - A3[2]) >= -0.1))
									{
										AllUp = false;   // (but for a sliver where a road is cut off at the mouth: [156] a little more with the wider streets)
										if (std::getenv("UP_DEBUG")) std::printf("down tri at %.1f %.1f col %.3f %.3f %.3f area %.3f\n", Mesh.OriginX + A3[0] - M.At.X, Mesh.OriginZ + A3[2] - M.At.Z, Mesh.Col[Mesh.Idx[T] * 3], Mesh.Col[Mesh.Idx[T] * 3 + 1], Mesh.Col[Mesh.Idx[T] * 3 + 2], double(B3[2] - A3[2]) * double(C3[0] - A3[0]) - double(B3[0] - A3[0]) * double(C3[2] - A3[2]));
									}
								}
								++Tested;
								if (Marks) ++Painted;
								if (AllUp) ++FacingUp;
								if (M.MainHalf < 2.95) continue;
								// (the ride's road's edge line, 0.3 m in from its edge, is not there across the mouth)
								++Wide;
								RideMesh Main;
								Plan->RoadPiece(0, M.MainIndex - 6, M.MainIndex + 6, Main);
								const P2 OnLine = M.At - M.Across * 0.3;
								bool Lined = false;
								for (size_t V = 0; V < Main.Vertices(); ++V)
									if (Main.Col[V * 3] > 0.8f && std::hypot(Main.OriginX + Main.Pos[V * 3] - OnLine.X, Main.OriginZ + Main.Pos[V * 3 + 2] - OnLine.Z) < 1.2) Lined = true;
								if (!Lined) ++Broken;
							}
						}
						std::printf("      %d junction mouths; %d give way (%d marked, %d all facing up); the edge line broken at %d of %d on a wide road\n", Mouths, Tested, Painted, FacingUp, Broken, Wide);
						// ([smooth junctions] with junctions built whole most mouths on the ride's road are drawn in their pieces)
						Check(Mouths > (RidePlan::WholeJunctions ? 5 : 10) && Tested > 3 && Painted == Tested && FacingUp == Tested && Broken == Wide,
							"a side road's mouth on the ride's road has rounded corners, give-way lines where it is the lesser road, and the ride's road's edge line broken across it");
						(void)GiveWays;
					}
					// [junction priority] The real road's priority at each junction the ride passes: its own roads
					// ranked as the rule says, none of its own lines across a through road it gives way to, and no
					// side road that is the through road marked to give way.
					{
						int Rules = 0, Minor = 0, Wrong = 0, Lined = 0, SidesThrough = 0, SidesWrong = 0;
						for (const RidePlan::JunctionRule& J : Plan->Junctions)
						{
							++Rules;
							Wrong += Plan->ArmRankOf(J.Node, J.Came) != (J.CameMinor ? 1 : 2) || Plan->ArmRankOf(J.Node, J.Onto) != (J.OntoMinor ? 1 : 2) ? 1 : 0;
							if (!J.CameMinor && !J.OntoMinor) continue;
							++Minor;
							Lined += Plan->LinesStopAt(J.Along + (J.CameMinor ? -0.5 : 0.5)) ? 0 : 1;
						}
						for (size_t W = 0; W < Plan->PlanSides().size(); ++W)
						{
							const RidePlan::SideRoad& Sd = (*Plan->SideOf(Plan->PlanSides()[W]));
							const RoadEdge& Ed = Plan->Area.Roads.Edges[size_t(Sd.Edge)];
							for (int End = 0; End < 2; ++End)
								if (Sd.Mouths[End].Is && Plan->ArmRankOf(End == 0 ? Ed.A : Ed.B, Sd.Edge) == 2)
								{
									++SidesThrough;
									SidesWrong += Sd.Mouths[End].GiveWay ? 1 : 0;
								}
						}
						std::printf("      junction priority: %d junctions with a through road, %d where the ride's road gives way (%d give-way lines); %d ranked wrong, %d with its lines across; %d side roads the through road, %d marked to give way\n",
							Rules, Minor, Plan->JunctionGiveWayCount, Wrong, Lined, SidesThrough, SidesWrong);
						Check(Rules > 0 && Wrong == 0 && Lined == 0 && SidesWrong == 0,
							"junction priority: the real road's (the map's classes), the ride's own road giving way where it is the lesser, its lines stopping at the through road");
					}
					// Where a side road lies on the ride's road it is just under that road's surface, never over
					// it (two surfaces fought there and a flat side road on a slope stood proud: build 140's bump).
					{
						int OnMain = 0, Proud = 0, Leaning = 0;
						double WorstProud = 0.0, WorstLean = 0.0;
						RidePlan::NearOpts MainOnly;
						MainOnly.MainOnly = true;
						for (size_t W = 0; W < Plan->PlanSides().size(); ++W)
						{
							const int Count = int((*Plan->SideOf(Plan->PlanSides()[W])).Pts.size());
							RideMesh Mesh;
							Plan->RoadPiece(Plan->PlanSides()[W], 0, Count - 1, Mesh);
							for (size_t V = 0; V < Mesh.Vertices(); ++V)
							{
								const double X = Mesh.OriginX + Mesh.Pos[V * 3], Y = Mesh.Pos[V * 3 + 1], Z = Mesh.OriginZ + Mesh.Pos[V * 3 + 2];
								RidePlan::NearHit Hit;
								if (!Plan->NearestOf(X, Z, MainOnly, Hit) || Hit.Deck || Hit.Bore) continue;
								const double Theirs = Hit.Height + Hit.Cross;
								if (std::fabs(Y - Theirs) > 1.0 || Mesh.Col[V * 3] > 0.05f) continue;   // (over or under it on a bridge; paint and the shoulder aside)
								if (!std::isnan(Plan->WholeTop(X, Z))) continue;   // ([smooth junctions] a junction's piece, built whole: its own surface, the ride's road hidden under it)
								// ([smooth junctions 3b] a mouth on the ride's road drawn whole: its corners blend the two roads' heights
								// up to the ride's road's edge, a few cm either way in its last 30 cm)
								if (RidePlan::WholeJunctions && Hit.Dist > Hit.Half - 0.3 && (Plan->MouthCut(Plan->PlanSides()[W], 0) > 0.0 || Plan->MouthCut(Plan->PlanSides()[W], 1) > 0.0)) continue;
								if (Hit.Dist < Hit.Half - 0.05)
								{
									++OnMain;
									if (Y > Theirs + 0.016) { ++Proud; WorstProud = std::fmax(WorstProud, Y - Theirs); }
								}
								else if (Hit.Dist < Hit.Half + 0.5)
								{
									++Leaning;
									WorstLean = std::fmax(WorstLean, std::fabs(Y - Theirs));
								}
							}
						}
						std::printf("      side roads' tarmac on the ride's road: %d points, %d over its surface (worst %.3f m); just past its edge %d, at most %.3f m off it\n", OnMain, Proud, WorstProud, Leaning, WorstLean);
						Check(OnMain > 100 && Proud == 0 && WorstLean < 0.12, "a side road where it lies on the ride's road is just under its surface, and meets its edge level");
					}
					// Junctions off the ride's road (side roads meeting each other, the ride's own ends): a fan
					// over all their roads, rounded between them, facing up, never under its roads' surfaces.
					{
						int Fans = 0, FansUp = 0, FansUnder = 0, Arms = 0;
						for (const RidePlan::Knot& K : LaidKnots(*Plan))
						{
							RideMesh Mesh;
							Mesh.OriginX = K.At.X;
							Mesh.OriginZ = K.At.Z;
							Plan->KnotPiece(K, Mesh);
							if (Mesh.Idx.empty()) continue;
							++Fans;
							Arms += int(K.Arms.size());
							bool AllUp = true, AllOver = true;
							for (size_t T = 0; T + 2 < Mesh.Idx.size(); T += 3)
							{
								const float* A3 = &Mesh.Pos[Mesh.Idx[T] * 3], * B3 = &Mesh.Pos[Mesh.Idx[T + 1] * 3], * C3 = &Mesh.Pos[Mesh.Idx[T + 2] * 3];
								if (double(B3[2] - A3[2]) * double(C3[0] - A3[0]) - double(B3[0] - A3[0]) * double(C3[2] - A3[2]) < 0.0) AllUp = false;
							}
							for (size_t V = 0; V < Mesh.Vertices(); ++V)
							{
								if (Mesh.Col[V * 3] > 0.05f) continue;   // (the tarmac: the shoulders go down into the ground)
								const double X = Mesh.OriginX + Mesh.Pos[V * 3], Z = Mesh.OriginZ + Mesh.Pos[V * 3 + 2];
								for (const RidePlan::KnotArm& Arm : K.Arms)
								{
									RidePlan::NearOpts Only;
									Only.OnlyRoad = Arm.Which;
									RidePlan::NearHit Hit;
									if (Plan->NearestOf(X, Z, Only, Hit) && Hit.Dist < Hit.Half - 0.1 && Arm.Which == 0 && Mesh.Pos[V * 3 + 1] < Hit.Height + Hit.Cross - 0.005) AllOver = false;
								}
							}
							if (AllUp) ++FansUp;
							if (!AllOver) ++FansUnder;
						}
						std::printf("      %d junctions off the ride's road (%d roads' ends), %d all facing up, %d under the ride's road\n", Fans, Arms, FansUp, FansUnder);
						Check(Fans >= 5 && FansUp == Fans && FansUnder == 0, "where side roads meet each other (or the ride's road ends among them) one fan of tarmac covers the junction, rounded, facing up, over the ride's road");
					}
					// The ground's colour and what stands on it.
					{
						size_t Stands = 0, StoneGrey = 0, Squares = 0, Alike = 0, OnTarmac = 0, InScan = 0;
						bool Coloured = true, Masked = true;
						const auto AlikeMesh = [](const RideMesh* Ma, const RideMesh* Mb) { return (!Ma && !Mb) || (Ma && Mb && Ma->Pos == Mb->Pos && Ma->Col == Mb->Col && Ma->Alpha == Mb->Alpha); };
						for (size_t I = 0; I < Plan->Road.size() && Squares < 12; I += 120)
						{
							const double Tx = std::floor(Plan->Road[I].At.X / 256.0) * 256.0, Tz = std::floor(Plan->Road[I].At.Z / 256.0) * 256.0;
							RideMesh Sq, Again;
							Plan->LandTile(Tx, Tz, 256.0, 64, Sq);
							Plan->LandTile(Tx, Tz, 256.0, 64, Again);
							++Squares;
							Coloured = Coloured && Sq.Col.size() == Sq.Pos.size() && !Sq.Col.empty();
							if (!Sq.Extra) { if (!Again.Extra) ++Alike; continue; }
							if (Again.Extra && AlikeMesh(Sq.Extra.get(), Again.Extra.get()) && AlikeMesh(Sq.Extra->Stone.get(), Again.Extra->Stone.get()) && AlikeMesh(Sq.Extra->Masonry.get(), Again.Extra->Masonry.get())) ++Alike;
							for (const RideMesh* Part : {Sq.Extra.get(), Sq.Extra->Stone.get(), Sq.Extra->Masonry.get()})
							{
								if (!Part) continue;
								const bool Scanned = Part != Sq.Extra.get();
								Stands += Part->Vertices();
								Coloured = Coloured && Part->Col.size() == Part->Pos.size() && Part->Idx.size() % 3 == 0 && Part->Uv.size() == Part->Vertices() * 2;
								// (the scanned stone's masks: brightness about the scan's own, moss in the alpha, UVs metres of a square's walls)
								if (Scanned) Masked = Masked && Part->Alpha.size() == Part->Vertices() && Part->OriginX == Sq.OriginX && Part->OriginZ == Sq.OriginZ;
								for (size_t V = 0; V < Part->Vertices(); ++V)
								{
									const float* C = &Part->Col[V * 3];
									if (Scanned)
									{
										++InScan;
										Masked = Masked && C[0] > 0.3f && C[0] < 0.7f && C[1] >= 0.0f && C[1] <= 1.0f && Part->Alpha[V] >= 0.0f && Part->Alpha[V] <= 1.0f
											&& std::fabs(Part->Uv[V * 2]) < 1000.0f && std::fabs(Part->Uv[V * 2 + 1]) < 2000.0f;
									}
									else if (std::fabs(C[0] - C[1]) < 0.03f && C[0] > 0.15f) ++StoneGrey;
									// (nothing stands on a road's tarmac)
									const double Rh = Plan->RoadHeight(Part->OriginX + Part->Pos[V * 3], Part->OriginZ + Part->Pos[V * 3 + 2]);
									// (but for a cattle grid's bars, which lie across it)
									bool Grid = false;
									for (const RidePlan::Furnish& F : Plan->Furniture)
										Grid = Grid || (F.Kind == RidePlan::CattleGrid && std::hypot(F.At.X - Part->OriginX - Part->Pos[V * 3], F.At.Z - Part->OriginZ - Part->Pos[V * 3 + 2]) < F.Size);
									if (!std::isnan(Rh) && Part->Pos[V * 3 + 1] < Rh + 2.5 && !Grid) ++OnTarmac;   // (a tree's crown may reach over)
								}
							}
						}
						RideMesh FarSq;
						Plan->LandTile(std::floor(Plan->Road[0].At.X / 4096.0) * 4096.0, std::floor(Plan->Road[0].At.Z / 4096.0) * 4096.0, 4096.0, 64, FarSq);
						std::printf("      %d squares of ground along it: %d points of walls, buildings and trees stand on them, %d of them in the scanned stone and %d plain grey; %d on a road\n", int(Squares), int(Stands), int(InScan), int(StoneGrey), int(OnTarmac));
						Check(Coloured && Masked && Stands > 2000 && InScan > 500 && Alike == Squares && OnTarmac == 0 && (!FarSq.Extra || (!FarSq.Extra->Stone && !FarSq.Extra->Masonry && FarSq.Extra->Idx.size() < 60000)) && FarSq.Col.size() == FarSq.Pos.size(),
							"the ground is coloured by what covers it, and its finer squares carry their walls, buildings and trees (walls and stone houses in the scanned stone's masks): the same every time, none in a rider's way on a road, on the far-off squares only the skyline's far shapes (no walls or houses)");
					}
					// The grass and trees on the land, for the game to draw with Buttertubs' own plants.
					{
						size_t Squares = 0, PlantOnRoad = 0, PlantAstray = 0, Total = 0, Trees = 0, Alike = 0, Kinds = 0, InHouse = 0;
						size_t PerKind[RidePlan::PlantKinds] = {0};
						// (the buildings by 32 m square, to ask whether a plant stands in one)
						std::unordered_map<long long, std::vector<const Building*>> Houses;
						for (const Building& House : Plan->Area.Roads.Buildings)
						{
							const double Span = 0.5 * std::hypot(House.W, House.D);
							for (double Z = House.Z - Span; Z <= House.Z + Span + 32.0; Z += 32.0)
								for (double X = House.X - Span; X <= House.X + Span + 32.0; X += 32.0)
								{
									std::vector<const Building*>& Row = Houses[static_cast<long long>(std::floor(X / 32.0)) * 4000037LL + static_cast<long long>(std::floor(Z / 32.0))];
									if (Row.empty() || Row.back() != &House) Row.push_back(&House);
								}
						}
						const auto InBuilding = [&Houses](double X, double Z)
						{
							const auto It = Houses.find(static_cast<long long>(std::floor(X / 32.0)) * 4000037LL + static_cast<long long>(std::floor(Z / 32.0)));
							if (It == Houses.end()) return false;
							for (const Building* House : It->second)
							{
								const double Cs = std::cos(House->Yaw), Sn = std::sin(House->Yaw), Dx = X - House->X, Dz = Z - House->Z;
								if (std::fabs(Dx * Cs - Dz * Sn) < House->W * 0.5 && std::fabs(Dx * Sn + Dz * Cs) < House->D * 0.5) return true;
							}
							return false;
						};
						double PlantWorst = 0.0, AllMs = 0.0;
						for (size_t I = 0; I < Plan->Road.size() && Squares < 6; I += 200)
						{
							const double Tx = std::floor(Plan->Road[I].At.X / 256.0) * 256.0, Tz = std::floor(Plan->Road[I].At.Z / 256.0) * 256.0;
							RideMesh Sq, Again;
							const auto T0 = std::chrono::steady_clock::now();
							Plan->LandTile(Tx, Tz, 256.0, 64, Sq);
							AllMs += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - T0).count();
							Plan->LandTile(Tx, Tz, 256.0, 64, Again);
							++Squares;
							bool PlantSame = Sq.Plants.size() == Again.Plants.size();
							for (size_t K = 0; PlantSame && K < Sq.Plants.size(); ++K)
								PlantSame = Sq.Plants[K].Kind == Again.Plants[K].Kind && Sq.Plants[K].X == Again.Plants[K].X && Sq.Plants[K].Y == Again.Plants[K].Y && Sq.Plants[K].Z == Again.Plants[K].Z;
							if (PlantSame) ++Alike;
							for (const RidePlant& P : Sq.Plants)
							{
								++Total;
								if (P.Kind < RidePlan::PlantKinds) ++PerKind[P.Kind];
								if (P.Kind >= RidePlan::FirstTree) ++Trees;
								const double X = Sq.OriginX + P.X, Z = Sq.OriginZ + P.Z;
								// (nothing grows on a road's tarmac)
								if (!std::isnan(Plan->RoadHeight(X, Z))) ++PlantOnRoad;
								if (InBuilding(X, Z)) ++InHouse;
								// (and each stands on the ground drawn: no higher than it, no deeper than a slope's sinking)
								const int Ci = std::min(63, std::max(0, int(P.X / 4.0f))), Cj = std::min(63, std::max(0, int(P.Z / 4.0f)));
								float Lo = 1e9f, Hi = -1e9f;
								for (int Dj = 0; Dj < 2; ++Dj)
									for (int Di = 0; Di < 2; ++Di) { const float Hy = Sq.Pos[(size_t(Cj + Dj) * 65 + size_t(Ci + Di)) * 3 + 1]; Lo = std::fmin(Lo, Hy); Hi = std::fmax(Hi, Hy); }
								// ([road edges, build 155] or, on a road's grass shoulder, on the shoulder)
								{
									RidePlan::NearOpts Opts;
									RidePlan::NearHit Hit;
									if (Plan->NearestOf(X, Z, Opts, Hit) && !Hit.Deck && !Hit.Bore && Hit.Dist >= Hit.Half && Hit.Dist - Hit.Half < RidePlan::ShoulderFlat)
										Hi = std::fmax(Hi, float(Hit.Height + Hit.Cross - 0.012));
								}
								PlantWorst = std::fmax(PlantWorst, double(std::fmax(P.Y - Hi, Lo - P.Y)));
								if (P.Y > Hi + 0.01f || P.Y < Lo - 1.0f) ++PlantAstray;
							}
						}
						for (size_t K = 0; K < size_t(RidePlan::PlantKinds); ++K) if (PerKind[K] > 0) ++Kinds;
						// The trees, with the real models asked for (and the stand-in shapes then left out).
						Plan->RealTrees = true;
						size_t RealTrees = 0, StandIns = 0, FarTrees = 0, Without = 0;
						for (size_t I = 0; I < Plan->Road.size(); I += 100)
						{
							RideMesh Sq, Coarse, Plain;
							Plan->RealTrees = false;
							Plan->LandTile(std::floor(Plan->Road[I].At.X / 256.0) * 256.0, std::floor(Plan->Road[I].At.Z / 256.0) * 256.0, 256.0, 64, Plain);
							Plan->RealTrees = true;
							if (Plain.Extra) Without += Plain.Extra->Vertices();
							Plan->LandTile(std::floor(Plan->Road[I].At.X / 256.0) * 256.0, std::floor(Plan->Road[I].At.Z / 256.0) * 256.0, 256.0, 64, Sq);
							Plan->LandTile(std::floor(Plan->Road[I].At.X / 1024.0) * 1024.0, std::floor(Plan->Road[I].At.Z / 1024.0) * 1024.0, 1024.0, 128, Coarse);
							for (const RidePlant& P : Sq.Plants) if (P.Kind >= RidePlan::FirstTree) { ++RealTrees; if (P.Height < 3.0f || P.Far) ++PlantAstray; if (InBuilding(Sq.OriginX + P.X, Sq.OriginZ + P.Z)) ++InHouse; }
							for (const RidePlant& P : Coarse.Plants) if (P.Kind >= RidePlan::FirstTree) { ++FarTrees; if (!P.Far) ++PlantAstray; } else ++PlantAstray;   // (no grass on the coarser squares)
							if (Sq.Extra) StandIns += Sq.Extra->Vertices();
						}
						Plan->RealTrees = false;
						std::printf("      %d squares: %d plants of %d kinds (%d carpet, %d tufts, %d far clumps, %d rush, %d heather, %d bracken), %.0f ms a square with them; %d on a road, %d not on the ground (worst %.2f m)\n",
							int(Squares), int(Total), int(Kinds), int(PerKind[0] + PerKind[1] + PerKind[2] + PerKind[3]), int(PerKind[4] + PerKind[5] + PerKind[6] + PerKind[7] + PerKind[8]),
							int(PerKind[9] + PerKind[10]), int(PerKind[11] + PerKind[12]), int(PerKind[13] + PerKind[14] + PerKind[15] + PerKind[16]), int(PerKind[17]), AllMs / double(std::max<size_t>(1, Squares)),
							int(PlantOnRoad), int(PlantAstray), PlantWorst);
						std::printf("      real trees asked for: %d near and %d far along it; what stands on the squares %d points with them, %d with the stand-ins; %d plants in a building\n", int(RealTrees), int(FarTrees), int(StandIns), int(Without), int(InHouse));
						Check(Total > 20000 && Kinds >= 8 && Trees == 0 && PlantOnRoad == 0 && PlantAstray == 0 && InHouse == 0 && Alike == Squares && RealTrees > 20 && FarTrees > 20 && StandIns < Without,
							"grass, rushes, heather and bracken lie on the finest squares near the roads and none on a road, each on the ground drawn, the same every time; real trees (near and far models) in place of the stand-ins when the game has them");
						// [gardens] The villages' and towns' garden planting, when the game has its models: roses, shrubs,
						// flowers and low cover round the houses and on the towns' grass; none on a road or in a building,
						// none without it asked for, the same every time.
						{
							size_t Garden = 0, GardenOnRoad = 0, GardenInHouse = 0, GardenOff = 0, GardenSquares = 0, GardenAlike = 0, GardenKinds[5] = {0, 0, 0, 0, 0};
							double GardenMs = 0.0;
							for (size_t I = 0; I < Plan->Road.size(); I += 100)
							{
								const double Tx = std::floor(Plan->Road[I].At.X / 256.0) * 256.0, Tz = std::floor(Plan->Road[I].At.Z / 256.0) * 256.0;
								RideMesh GardenNo, On, Again;
								Plan->LandTile(Tx, Tz, 256.0, 64, GardenNo);
								for (const RidePlant& P : GardenNo.Plants) if (P.Kind >= RidePlan::FirstGarden) ++GardenOff;
								Plan->RealGardens = true;
								const auto T0 = std::chrono::steady_clock::now();
								Plan->LandTile(Tx, Tz, 256.0, 64, On);
								GardenMs += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - T0).count();
								Plan->LandTile(Tx, Tz, 256.0, 64, Again);
								Plan->RealGardens = false;
								++GardenSquares;
								bool GardenSame = On.Plants.size() == Again.Plants.size();
								for (size_t K = 0; GardenSame && K < On.Plants.size(); ++K) GardenSame = On.Plants[K].Kind == Again.Plants[K].Kind && On.Plants[K].X == Again.Plants[K].X && On.Plants[K].Z == Again.Plants[K].Z;
								if (GardenSame) ++GardenAlike;
								for (const RidePlant& P : On.Plants)
								{
									if (P.Kind < RidePlan::FirstGarden) continue;
									++Garden;
									if (P.Kind < RidePlan::PlantKinds) ++GardenKinds[P.Kind - RidePlan::FirstGarden];
									const double X = On.OriginX + P.X, Z = On.OriginZ + P.Z;
									if (!std::isnan(Plan->RoadHeight(X, Z))) ++GardenOnRoad;
									if (InBuilding(X, Z)) ++GardenInHouse;
								}
							}
							std::printf("      garden planting asked for: %d plants on %d squares (%d roses, %d shrubs, %d flowers, %d low cover, %d garden trees), %.0f ms a square with it; %d on a road, %d in a building, %d without it asked for\n",
								int(Garden), int(GardenSquares), int(GardenKinds[0]), int(GardenKinds[1]), int(GardenKinds[2]), int(GardenKinds[3]), int(GardenKinds[4]), GardenMs / double(std::max<size_t>(1, GardenSquares)),
								int(GardenOnRoad), int(GardenInHouse), int(GardenOff));
							Check(Garden > 50 && GardenOnRoad == 0 && GardenInHouse == 0 && GardenOff == 0 && GardenAlike == GardenSquares,
								"the villages' and towns' gardens are planted (roses, shrubs, flowers, low cover) when the game has the models: none on a road or in a building, none when not asked for, the same every time");
						}
					}
					// Bridges on the roads beside it.
					{
						int Decks = 0, Crossings = 0;
						double Least = 1e9;
						for (const RidePlan::SideRoad& Sd : PlanSideRoads(*Plan))
							for (size_t I = 1; I < Sd.Pts.size(); ++I)
							{
								if (Sd.Pts[I].Bridge && !Sd.Pts[I - 1].Bridge) ++Decks;
								if (!Sd.Pts[I].Bridge) continue;
								double Dm = 0.0, Hm = 0.0, HalfM = 0.0;
								if (Plan->Nearest(Sd.Pts[I].At.X, Sd.Pts[I].At.Z, Dm, Hm, nullptr, &HalfM, nullptr, true) && Dm < HalfM) { ++Crossings; Least = std::fmin(Least, std::fabs(Sd.Pts[I].Height - Hm)); }
							}
						std::printf("      %d bridges and %d tunnels on the roads beside it (%d decks begin; %d deck knots over the ride's road)\n", Plan->SideBridges, Plan->SideTunnels, Decks, Crossings);
						Check(Plan->SideBridges >= Decks && (Plan->SideBridges == 0 || Decks > 0), "the roads beside it have their mapped bridges as decks too, but none at a junction with the ride's road");
					}
					// Its banking: the surface read back either side of the middle at the most banked knot.
					{
						size_t Most = 2;
						for (size_t I = 2; I + 2 < Plan->Road.size(); ++I)
							if (!Plan->Road[I].Bridge && std::fabs(Plan->Road[I].Bank) > std::fabs(Plan->Road[Most].Bank)) Most = I;
						const RoadPoint& Pm = Plan->Road[Most];
						P2 Dm = Plan->Road[Most + 1].At - Plan->Road[Most - 1].At;
						Dm = Dm * (1.0 / Dm.Length());
						const P2 Lm(Dm.Z, -Dm.X);
						const double Out3 = Pm.Half - 0.3;
						const double Hl = Plan->RoadHeight(Pm.At.X + Lm.X * Out3, Pm.At.Z + Lm.Z * Out3), Hr = Plan->RoadHeight(Pm.At.X - Lm.X * Out3, Pm.At.Z - Lm.Z * Out3);
						std::printf("      its most banked knot: %.1f%%, the left edge %.2f m and the right %.2f m off the middle's height\n", Pm.Bank * 100.0, Hl - Pm.Height, Hr - Pm.Height);
						Check(std::fabs(Pm.Bank) > 0.03 && std::fabs(Pm.Bank) <= RoadLine::MaxBank + 1e-9 && Near(Hl - Hr, 2.0 * Out3 * Pm.Bank, 0.03)
							&& [&] { const double Below = Plan->Ground(Pm.At.X + Lm.X * Out3, Pm.At.Z + Lm.Z * Out3) - (Hl - RidePlan::Sink);
								return RidePlan::WholeJunctions ? Below < 0.03 && Below > -0.8 : std::fabs(Below) < 0.03; }(),   // ([smooth junctions] lower by a mouth: as above)
							"its bends are banked: the surface is tilted across and the ground lies just under it both sides");
					}
					std::printf("      its tightest bend: %.1f m radius\n", Tightest);
					Check(Tightest > 9.0, "and no bend of it is tighter than 9 m, mapped corners and junctions rounded");
					Json Route;
					Check(Json::Parse(Plan->RouteJson(), Route) && Near(Route.Num("length_m"), Plan->Length, 1e-3) && Route.Get("line_sim") != nullptr && Route.Get("line_sim")->A.size() > 30
						&& Route.Get("spawn") != nullptr && Route.Get("spawn")->Get("sim") != nullptr && Near(Route.Get("spawn")->Get("sim")->A[1].N, Plan->Road[0].Height + 0.35, 1e-3),
						"and the route is written as the bike reads the Buttertubs one, its start a little above the road");
				}
			}
			Files::RemoveTree(TileDir);
		}
		// Offline, the next run still has what was fetched.
		CellStore Later;
		Later.Dir = Kept;
		Later.IndexUrl = "store://index.json";
		Later.Offline = true;
		Later.Get = Serve;
		const int BeforeLater = Asked;
		const std::shared_ptr<const WorldIndex> Saved = Later.Index();
		Check(Saved->Cells.size() == 4 && Later.StateOf(A, *Saved) == CellStore::EState::Here && Later.Kept(CellStore::EKind::Streams, "577_711", *Saved, File)
			&& !Later.FetchCells({NotYet}).empty() && Asked == BeforeLater, "offline, the next run has the index, the cells and their files as they were kept, and asks for nothing");
		// The disk is kept within bounds: the cell used longest ago goes, never one used this run.
		Later.Keep = 1;
		Check(Later.Prune() == 1 && (Files::IsDir(Files::Join(Kept, "c577_711")) != Files::IsDir(Files::Join(Kept, "c577_712"))), "past the limit the cell used longest ago is deleted");
		Cells.Keep = 0;
		Check(Cells.Prune() == 0, "but never a cell this run has used");
		Down = true;
		CellStore Cold;
		Cold.Dir = Files::Join(TORQUE_WORLD_TMP, "world_test_none");
		Cold.Get = Serve;
		Check(Cold.Index()->Empty() && Cold.FetchCells({A}).empty(), "with no network and nothing kept there is no index, and nothing to fetch");
		Files::RemoveTree(Kept);
	}

	{
		// The road's line made ridable (WorldRoadLine): a right-angled corner of a lane, a kink, a dead end.
		std::printf("\nThe road's line\n");
		const auto Tight = [](const std::vector<P2>& L)
		{
			std::vector<double> Kx, Kz;
			for (const P2& P : L) { Kx.push_back(P.X); Kz.push_back(P.Z); }
			double Least = 1e9;
			for (size_t I = 2; I + 2 < Kx.size(); ++I)
			{
				const double B = RoadLine::Bend(Kx, Kz, I);
				if (B > 1e-9) Least = std::fmin(Least, 1.0 / B);
			}
			return Least;
		};
		const std::vector<P2> Corner = {P2(0, 0), P2(200, 0), P2(200, 200)};
		const std::vector<P2> Round = RoadLine::SmoothLine(Corner);
		double Gap = 0.0, Off = 0.0;
		for (size_t I = 1; I < Round.size(); ++I) Gap = std::fmax(Gap, Round[I].DistanceTo(Round[I - 1]));
		for (const P2& P : Round) Off = std::fmax(Off, std::fmin(std::fabs(P.Z), std::fabs(P.X - 200.0)));
		std::printf("      a right angle: %d knots, tightest %.1f m, %.1f m off the map's line at most\n", int(Round.size()), Tight(Round), Off);
		Check(Round.size() > 90 && Round.front().DistanceTo(Corner.front()) < 1e-9 && Round.back().DistanceTo(Corner.back()) < 4.0 && Gap < 4.0 + 1e-6 && Tight(Round) >= 9.5 && Off < 12.0,
			"a right-angled corner becomes a bend of 10 m or more, knots 4 m apart, the ends kept, near the map's line");
		const std::vector<double> Main(Corner.size(), RoadLine::FairOf("primary"));
		Check(Tight(RoadLine::SmoothLine(Corner, RoadLine::MinRadius, Main)) > Tight(Round) + 3.0, "wider on a main road than a lane");
		std::vector<P2> Zig;
		for (int I = 0; I <= 40; ++I) Zig.push_back(P2(I * 15.0, (I % 2) * 6.0));
		Check(Tight(RoadLine::SmoothLine(Zig)) >= 9.5, "a road drawn as a zigzag flows");
		const std::vector<P2> There = {P2(0, 0), P2(300, 0), P2(0, 0.001), P2(-200, 0.001)};
		const std::vector<P2> Back = RoadLine::SmoothLine(There);
		double Reached = 0.0;
		for (const P2& P : Back) Reached = std::fmax(Reached, P.X);
		// (the turning place is drawn back down the road as it is pulled open, as in the Godot game: only a
		// ride with a stop up a dead end has one)
		Check(Tight(Back) >= 6.0 && Reached > 150.0, "an out-and-back gets a turning place, not a needle");
		Check(RoadLine::WidthOf("primary") == 7.4 && RoadLine::WidthOf("track") == 3.3 && RoadLine::WidthOf("?") == 4.6 && RoadLine::MainCostOf("motorway") < RoadLine::MainCostOf("residential"),
			"each class of road has the Godot game's width and cost");
		// Banking: a crown on the straight, a bend tilted to its inside by the UK's rule.
		{
			std::vector<P2> RightBend, Straight;
			for (int I = 0; I <= 100; ++I)
			{
				const double Ang = I * 4.0 / 500.0;   // a 500 m radius, turning from east towards south: right
				RightBend.push_back(P2(500.0 * std::sin(Ang), 500.0 * (1.0 - std::cos(Ang))));
				Straight.push_back(P2(I * 4.0, 0.0));
			}
			const std::vector<double> Banked = RoadLine::BankOf(RightBend, {95.0}), Flat = RoadLine::BankOf(Straight, {95.0}), Steep = RoadLine::BankOf(RightBend, {200.0});
			double FlatMost = 0.0;
			for (double B : Flat) FlatMost = std::fmax(FlatMost, std::fabs(B));
			std::printf("      a 500 m bend at 95 km/h is banked %.1f%% (the rule says %.1f%%)\n", Banked[50] * 100.0, 95.0 * 95.0 / (2.828 * 500.0));
			Check(Near(Banked[50], 95.0 * 95.0 / (282.8 * 500.0), 0.002) && Banked[50] > 0.0 && Banked.front() == 0.0 && Banked[3] < Banked[50] * 0.8 && FlatMost < 1e-9 && Near(Steep[50], RoadLine::MaxBank, 1e-9),
				"a bend to the right is banked left side up by V squared over 2.828 R per cent, eased in from its ends, 7% at most; a straight not at all");
			const double H = 3.0;
			Check(Near(RoadLine::CrossHeight(H, H, 0.0), -H * 0.025, 1e-12) && Near(RoadLine::CrossHeight(-H, H, 0.0), -H * 0.025, 1e-12) && RoadLine::CrossHeight(0.0, H, 0.05) == 0.0
				&& Near(RoadLine::CrossHeight(H, H, 0.05), H * 0.05, 1e-12) && Near(RoadLine::CrossHeight(-H, H, 0.05), -H * 0.05, 1e-12) && Near(RoadLine::CrossHeight(H + 5.0, H, 0.05), H * 0.05, 1e-12)
				&& Near(RoadLine::CrossHeight(H, H, 0.0125), -H * 0.00625, 1e-12) && Near(RoadLine::CrossHeight(-H, H, 0.0125), -H * 0.025, 1e-12),
				"across the road: a crown falling 2.5% each side on the straight, one plane tilted to the inside in a bend, the outside's fall taken out first");
		}
		const std::vector<double> Steps = {0, 0, 0, 5, 5, 5, 5};
		const std::vector<double> Graded = RoadLine::GradeLimit(Steps);
		double Steepest = 0.0;
		for (size_t I = 1; I < Graded.size(); ++I) Steepest = std::fmax(Steepest, std::fabs(Graded[I] - Graded[I - 1]) / RoadLine::Step);
		Check(Steepest <= RoadLine::MaxGrade + 1e-9, "a step in the ground is graded to MaxGrade (30%) at most");
	}

	// ------------------------------------------------------------------ [towns stage 3] outlines as boxes
	{
		// (a 10 x 6 m house turned 30 degrees; an L of 12 x 4 m and 4 x 8 m; a round tower of 64 sides)
		const double Tw = 0.5235987755982988;
		std::vector<P2> House;
		for (const P2& C : {P2(-5, -3), P2(5, -3), P2(5, 3), P2(-5, 3)}) House.push_back(P2(100.0 + C.X * std::cos(Tw) - C.Z * std::sin(Tw), 50.0 + C.X * std::sin(Tw) + C.Z * std::cos(Tw)));
		const std::vector<Building> One = RidePlan::PiecesOf(House, 7.5, 0);
		bool HouseOk = One.size() == 1 && Near(One[0].X, 100.0, 1e-6) && Near(One[0].Z, 50.0, 1e-6) && Near(One[0].W, 10.0, 1e-6) && Near(One[0].D, 6.0, 1e-6) && One[0].Height == 7.5;
		if (HouseOk)
		{
			// (its corners where the drawer puts them: x across along (cos, -sin) of its yaw, z deep along (sin, cos))
			const double Cs = std::cos(One[0].Yaw), Sn = std::sin(One[0].Yaw);
			for (const P2& C : House)
			{
				bool Hit = false;
				for (int Sx : {-1, 1})
					for (int Sz : {-1, 1})
					{
						const double Lx = Sx * One[0].W * 0.5, Lz = Sz * One[0].D * 0.5;
						Hit = Hit || (Near(One[0].X + Lx * Cs + Lz * Sn, C.X, 1e-6) && Near(One[0].Z - Lx * Sn + Lz * Cs, C.Z, 1e-6));
					}
				HouseOk = HouseOk && Hit;
			}
		}
		const std::vector<P2> El = {P2(0, 0), P2(12, 0), P2(12, 4), P2(4, 4), P2(4, 12), P2(0, 12)};
		const std::vector<Building> Two = RidePlan::PiecesOf(El, 0.0, 0);
		double ElArea = 0.0;
		for (const Building& B : Two) ElArea += B.W * B.D;
		std::vector<P2> Round;
		for (int K = 0; K < 64; ++K) Round.push_back(P2(10.0 * std::cos(K * 6.283185307179586 / 64.0), 10.0 * std::sin(K * 6.283185307179586 / 64.0)));
		const std::vector<Building> Few = RidePlan::PiecesOf(Round, 0.0, 6);
		double RoundArea = 0.0;
		for (const Building& B : Few) RoundArea += B.W * B.D;
		std::printf("      outlines: a house as %zu box, an L as %zu (%.0f m2 of 80), a round tower as %zu (%.0f m2 of 314)\n", One.size(), Two.size(), ElArea, Few.size(), RoundArea);
		Check(HouseOk && Two.size() == 2 && Near(ElArea, 80.0, 0.5) && !Few.empty() && Few.size() <= 8 && RoundArea > 250.0 && RoundArea < 380.0 && Few[0].More[0] == 6.0,
			"[towns stage 3] an outline is cut into the boxes it is drawn with: a house one, an L two, a round tower a few of about its area");
		Check(RidePlan::KindOfClass("church", 200.0) == 6 && RidePlan::KindOfClass("garage", 20.0) == 1 && RidePlan::KindOfClass("terrace", 300.0) == 0
			&& RidePlan::KindOfClass("residential", 900.0) == 4 && RidePlan::KindOfClass("", 60.0) == 0 && RidePlan::KindOfClass("warehouse", 900.0) == 5,
			"[towns stage 3] the map's class of a building is the baker's kind");
	}

	// ------------------------------------------------------------------ [places stage 6] the famous places' own models
	{
		// (a glb of one triangle facing up, as Tools/make_ride_sites.py writes them: its node a stone to drop)
		std::string Bin;
		const float Tri[9] = {0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, -1.0f};   // (CCW seen from above in glTF: x east, z south)
		const float Up[9] = {0.0f, 1.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 1.0f, 0.0f};
		const uint8_t Rgba[12] = {128, 0, 64, 255, 128, 0, 64, 255, 128, 0, 64, 255};
		const uint16_t Ix[4] = {0, 1, 2, 0};
		Bin.append(reinterpret_cast<const char*>(Tri), 36);
		Bin.append(reinterpret_cast<const char*>(Up), 36);
		Bin.append(reinterpret_cast<const char*>(Rgba), 12);
		Bin.append(reinterpret_cast<const char*>(Ix), 8);
		std::string Js = "{\"asset\":{\"version\":\"2.0\"},\"nodes\":[{\"mesh\":0,\"name\":\"stone_1#drop\"}],\"materials\":[{\"name\":\"stone\"}],"
			"\"meshes\":[{\"primitives\":[{\"attributes\":{\"POSITION\":0,\"NORMAL\":1,\"COLOR_0\":2},\"indices\":3,\"material\":0}]}],"
			"\"buffers\":[{\"byteLength\":92}],\"bufferViews\":[{\"buffer\":0,\"byteOffset\":0,\"byteLength\":36},{\"buffer\":0,\"byteOffset\":36,\"byteLength\":36},"
			"{\"buffer\":0,\"byteOffset\":72,\"byteLength\":12},{\"buffer\":0,\"byteOffset\":84,\"byteLength\":6}],"
			"\"accessors\":[{\"bufferView\":0,\"componentType\":5126,\"count\":3,\"type\":\"VEC3\"},{\"bufferView\":1,\"componentType\":5126,\"count\":3,\"type\":\"VEC3\"},"
			"{\"bufferView\":2,\"componentType\":5121,\"normalized\":true,\"count\":3,\"type\":\"VEC4\"},{\"bufferView\":3,\"componentType\":5123,\"count\":3,\"type\":\"SCALAR\"}]}";
		while (Js.size() % 4) Js += ' ';
		const auto Le = [](std::string& To, uint32_t V) { To.append(reinterpret_cast<const char*>(&V), 4); };
		std::string Glb;
		Le(Glb, 0x46546C67u); Le(Glb, 2u); Le(Glb, uint32_t(12 + 8 + Js.size() + 8 + Bin.size()));
		Le(Glb, uint32_t(Js.size())); Le(Glb, 0x4E4F534Au); Glb += Js;
		Le(Glb, uint32_t(Bin.size())); Le(Glb, 0x004E4942u); Glb += Bin;
		SiteModel One;
		std::string Fail;
		const bool Read = ReadSiteModel(Glb, One, &Fail);
		bool Wound = false, Masks = false;
		RideMesh Put;
		Put.OriginX = 100.0;
		Put.OriginZ = 200.0;
		if (Read && One.Parts.size() == 1)
		{
			const SiteModel::Part& P = One.Parts[0];
			Masks = P.Layer == SiteModel::Stone && P.Drop && !P.Far && Near(P.Col[0], 128.0 / 255.0, 1e-5) && Near(P.Col[2], 64.0 / 255.0, 1e-5) && Near(P.Alpha[0], 1.0, 1e-6);
			// (put a quarter turn round, at (110, 5, 220): its north point goes east)
			PutSitePart(Put, P, 110.0, 5.0, 220.0, 1.5707963267948966);
			// (wound as the ride's quads: (b - a) x (c - a) against the side seen)
			const auto V = [&Put](uint32_t I, int K) { return double(Put.Pos[I * 3 + uint32_t(K)]); };
			const uint32_t A = Put.Idx[0], B = Put.Idx[1], C = Put.Idx[2];
			const double Ux = V(B, 0) - V(A, 0), Uz = V(B, 2) - V(A, 2), Wx = V(C, 0) - V(A, 0), Wz = V(C, 2) - V(A, 2);
			const double Ny = Uz * Wx - Ux * Wz;
			Wound = Ny < 0.0 && Near(V(2, 0), 11.0, 1e-4) && Near(V(2, 2), 20.0, 1e-4) && Near(V(2, 1), 5.0, 1e-4);
		}
		std::printf("      site model: read %s (%s), %zu part, wound %s\n", Read ? "yes" : "no", Fail.c_str(), One.Parts.size(), Wound ? "yes" : "no");
		Check(Read && Masks && Wound && Put.Idx.size() == 3, "[places stage 6] a site model's glb is read with its parts' layers, masks and flags, turned and put in the ride's frame and winding");
		// Every model a site note names reads, in budget, its size near the note's.
		std::string Notes;
		int Named = 0, Good = 0;
		size_t All = 0;
		if (Files::Read(Files::Join(TORQUE_REPO_DATA, "RideUK/landmarks_uk.json"), Notes) && SetSiteTable(Notes))
			for (const SiteNote& N : SiteTable())
			{
				if (N.Model.empty()) continue;
				++Named;
				std::string Bytes;
				SiteModel M;
				std::string Fault;
				const bool Ok = Files::Read(Files::Join(TORQUE_REPO_DATA, "RideUK/Sites/" + N.Model + ".glb"), Bytes) && ReadSiteModel(Bytes, M, &Fault);
				const bool Sized = Ok && (N.Tall <= 0.0 || N.Kind == "stone_circle" || std::fabs(M.Tall - N.Tall) <= 0.2 * N.Tall + 0.5);   // (a circle's note is its ring's height, not its tallest)
				const bool Light = Ok && M.Triangles() <= 120000;
				std::printf("      %-28s %s: %zu parts, %zu triangles, %.1f m tall (note %.1f), %.0f m across%s%s\n", N.Name.c_str(), N.Model.c_str(), M.Parts.size(), M.Triangles(), M.Tall, N.Tall,
					2.0 * M.Reach, Ok ? "" : (" NOT READ: " + Fault).c_str(), Sized ? "" : " WRONG SIZE");
				All += M.Triangles();
				Good += Ok && Sized && Light ? 1 : 0;
			}
		std::printf("      site models: %d of %d good, %zu triangles in all\n", Good, Named, All);
		Check(Named > 0 && Good == Named, "[places stage 6] every site model the notes name reads, near its noted height (a circle's: its tallest stone aside), under 120k triangles");
	}

	// ------------------------------------------------------------------ what is kept on disk (stage 8)
	{
		const std::string Root = Files::Join(TORQUE_WORLD_TMP, "world_test_cache");
		const std::string CellDir = Files::Join(Root, "cells"), HeightDir = Files::Join(Root, "heights");
		Cache::Clear(CellDir, HeightDir);
		Files::Write(Files::Join(CellDir, "c577_711/roads.json"), std::string(3000, 'r'));
		Files::Write(Files::Join(CellDir, "index.json"), std::string(500, 'i'));
		for (int I = 0; I < 10; ++I) Files::Write(Files::Join(HeightDir, "14/" + std::to_string(I) + ".webp"), std::string(1000, 'h'));
		const Cache::Use Before = Cache::Measure(CellDir, HeightDir);
		// (a limit of 10 kB keeps 6 kB of tiles: four of the ten go)
		const long long Freed = Cache::PruneHeights(HeightDir, 10000);
		const Cache::Use After = Cache::Measure(CellDir, HeightDir);
		Cache::Clear(CellDir, HeightDir);
		const Cache::Use Cleared = Cache::Measure(CellDir, HeightDir);
		std::printf("      cache: %s in %d cell and %d tiles; pruned %lld bytes to %d tiles; cleared to %lld bytes\n", Cache::Words(Before.Total()).c_str(), Before.Cells, Before.Tiles,
			Freed, After.Tiles, Cleared.Total());
		Check(Before.CellBytes == 3500 && Before.HeightBytes == 10000 && Before.Cells == 1 && Before.Tiles == 10 && Freed == 4000 && After.Tiles == 6 && Cleared.Total() == 0
			&& Cache::CellsToKeep(10000000000LL) == 1250 && Cache::CellsToKeep(0) == 24,
			"what is kept on disk is weighed, its oldest ground let go to stay under the limit, and all of it cleared");
	}

	// [build 157] beenster's two hard freezes in 156: a worker reading a cell's building outlines held the
	// outline store's lock through the fetch, and the fetch waits for the game thread to send it, while the
	// game thread waited for that lock (TakeOutlineNotes). Here the main thread plays the game thread: it
	// sends every fetch, asks for the notes and reads a square itself, and must never be held up by a cell
	// a worker is fetching.
	{
		using namespace std::chrono;
		std::mutex QLock;
		std::vector<std::function<void()>> Queue;   // (what only the "game thread" may do)
		const std::thread::id Game = std::this_thread::get_id();
		CellStore Cells;
		Cells.IndexUrl = "https://test/index.json";
		Cells.MayFetch = [Game]() { return std::this_thread::get_id() != Game; };
		RidePlan Plan;
		Plan.Area.Roads.FrameLat = 54.3;
		Plan.Area.Roads.FrameLon = -2.2;
		const Frame F = Plan.Area.Roads.FrameOf();
		const Geo A = F.ToGeo(0.0, 50.0), B = F.ToGeo(50.0, 0.0);
		std::string Index = "{\"format\": 1, \"cells\": {\"1_1\": {\"hash\": \"x\", \"url\": \"https://test/c1_1.zip\"}}, \"buildings\": {";
		bool FirstCell = true;
		for (const CellId& C : CellsInBox(A.Lat, A.Lon, B.Lat, B.Lon))
		{
			Index += std::string(FirstCell ? "" : ", ") + "\"" + C.Name() + "\": {\"hash\": \"0123456789ab\", \"url\": \"https://test/b" + C.Name() + ".zip\"}";
			FirstCell = false;
		}
		Index += "}}";
		Cells.Get = [&](const std::string& Url, std::string& Body) -> int
		{
			if (Url == Cells.IndexUrl) { Body = Index; return 200; }
			if (std::this_thread::get_id() == Game) return 0;   // (as the game's BlockingGet: refused there)
			// (as BlockingGet: the game thread sends it; the answer waited for, given up after 3 s)
			auto Done = std::make_shared<std::atomic<bool>>(false);
			{
				std::lock_guard<std::mutex> G(QLock);
				Queue.push_back([Done]() { std::this_thread::sleep_for(milliseconds(300)); *Done = true; });
			}
			const auto GiveUp = steady_clock::now() + seconds(3);
			while (!*Done && steady_clock::now() < GiveUp) std::this_thread::sleep_for(milliseconds(5));
			Body = "not the zip the index names";
			return *Done ? 200 : 0;
		};
		Cells.Index();
		Plan.CellsFrom = &Cells;
		std::atomic<bool> WorkerDone(false);
		std::thread Worker([&]()
		{
			std::vector<std::shared_ptr<const std::vector<RidePlan::OutlinePiece>>> Hold;
			std::vector<const RidePlan::OutlinePiece*> Out;
			std::vector<CellId> Covered;
			Plan.OutlinesIn(0.0, 0.0, 50.0, Hold, Out, Covered);
			WorkerDone = true;
		});
		double Worst = 0.0;
		int Notes = 0, Sent = 0;
		const auto Start = steady_clock::now();
		while (!WorkerDone && steady_clock::now() - Start < seconds(10))
		{
			const auto T0 = steady_clock::now();
			Notes += int(Plan.TakeOutlineNotes().size());
			std::vector<std::shared_ptr<const std::vector<RidePlan::OutlinePiece>>> Hold;
			std::vector<const RidePlan::OutlinePiece*> Out;
			std::vector<CellId> Covered;
			Plan.OutlinesIn(0.0, 0.0, 50.0, Hold, Out, Covered);
			Worst = std::max(Worst, duration<double>(steady_clock::now() - T0).count());
			std::vector<std::function<void()>> Now;
			{
				std::lock_guard<std::mutex> G(QLock);
				Now.swap(Queue);
			}
			for (auto& Job : Now) { Job(); ++Sent; }
			std::this_thread::sleep_for(milliseconds(2));
		}
		Worker.join();
		Notes += int(Plan.TakeOutlineNotes().size());
		std::printf("      outlines: game thread's longest wait %.3f s, %d fetch(es) sent by it, %d note(s), worker %s\n", Worst, Sent, Notes, WorkerDone ? "done" : "stuck");
		Check(WorkerDone && Worst < 0.25 && Sent >= 1 && Notes >= 1,
			"a cell's building outlines fetched by a worker never hold up the game thread (the 156 hard freeze)");
		// [build 158] A fetch the game thread couldn't send in time (NotNow) leaves the cell to be asked
		// again: boxes for that square, the outlines on a later one.
		RidePlan Later;
		Later.Area.Roads.FrameLat = Plan.Area.Roads.FrameLat;
		Later.Area.Roads.FrameLon = Plan.Area.Roads.FrameLon;
		Later.CellsFrom = &Cells;
		int Asked = 0;
		bool SayNotNow = true;
		Cells.Get = [&](const std::string& Url, std::string& Body) -> int
		{
			if (Url == Cells.IndexUrl) { Body = Index; return 200; }
			++Asked;
			Body = "not the zip the index names";
			return SayNotNow ? CellStore::NotNow : 200;
		};
		int FirstNotes = 0, SecondNotes = 0, AskedFirst = 0;
		std::thread([&]()
		{
			std::vector<std::shared_ptr<const std::vector<RidePlan::OutlinePiece>>> Hold;
			std::vector<const RidePlan::OutlinePiece*> Out;
			std::vector<CellId> Covered;
			Later.OutlinesIn(0.0, 0.0, 50.0, Hold, Out, Covered);
			FirstNotes = int(Later.TakeOutlineNotes().size());
			AskedFirst = Asked;
			SayNotNow = false;
			Later.OutlinesIn(0.0, 0.0, 50.0, Hold, Out, Covered);
			SecondNotes = int(Later.TakeOutlineNotes().size());
		}).join();
		std::printf("      outlines: a fetch not sent in time: %d note(s), asked %d; asked again: %d note(s), asked %d\n", FirstNotes, AskedFirst, SecondNotes, Asked);
		Check(FirstNotes == 0 && AskedFirst >= 1 && SecondNotes >= 1 && Asked > AskedFirst,
			"a cell's buildings fetch the game couldn't send in time is asked again later, its boxes meanwhile");
	}

	std::printf("\n%s\n", Fails == 0 ? "world_test: all passed" : "world_test: FAILED");
	return Fails == 0 ? 0 : 1;
}
