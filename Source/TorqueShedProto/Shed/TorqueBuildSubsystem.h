// The shed, as Torque Shed's shed_state.gd keeps it: every part is an item (a part id from the
// catalogue, its dirt, rust, wear and paint, whether it's still boxed, and where it is: on a bike,
// on an engine, in someone's hands, on the bench or a machine, on the floor, or on a wheel), and
// each bay's bike has slots holding item ids, each bolted up or not. It lives on the game
// instance, so it survives riding out of the shed (ServerTravel to Buttertubs) and coming back.
//
// Everything a player does is a request: unbolt, bolt, remove, install, take, drop, place, bin,
// clean, repair, paint, wash, order a part or a project bike, unpack, start a build from a frame,
// fit and lever off tyres. The host owns the shed (shed_state's is_authority): Check says why a
// request can't be done, Apply does it, saves, tells the player who did it (OnTell) and fires
// OnHostChange so the net layer sends the shed to everyone (SaveShed / LoadShedFromHost). On a
// client the net layer binds Forward and Request hands requests to it. The shed's actors only
// read the state, so they look the same on every machine.
//
// The one bike model so far is the Speed Twin; its own parts are items "speed_twin_<slot>". A bay's
// build for drawing (Get) shows a catalogue part as the Speed Twin's fit option for it where the
// model has one; slots with nothing in them aren't drawn (ShowsModelPart).
#pragma once

#include "CoreMinimal.h"
#include "Containers/Ticker.h"
#include "Subsystems/GameInstanceSubsystem.h"
#include "Shed/TorqueFitApi.h"
#include "Shed/TorquePaintBay.h"
#include "Shed/TorqueShedPower.h"
#include "Shed/TorqueFurniture.h"
#include "TorqueBuildSubsystem.generated.h"

class APawn;
class UTorqueShedSave;
namespace TorqueFit { class BikeTune; }

// Where an item is (shed_state's "at"), and what Ref means there.
enum class ETorqueAt : uint8
{
	Bike,     // fitted to the bike in bay Ref
	Engine,   // fitted to the engine block with item id Ref
	Held,     // in the hands of player Ref
	Spot,     // on a place in the shed (Spot: "bench_2", "repair_0", "changer", "stand")
	Floor,    // on the floor, the yard or a box pile (Place, world cm)
	Wheel,    // a tyre on the wheel with item id Ref (off the bike)
};

struct FTorqueItem
{
	int32 Id = 0;
	FName Part, Kind;
	float Rust = 0.0f, Dirt = 0.0f, Wear = 0.0f;   // 0 .. 1
	FLinearColor Colour = FLinearColor(0.5f, 0.5f, 0.5f);
	FName Finish;                // NAME_None: as it came; else "gloss", "matte", "metallic", "chrome", "patina"
	bool bBoxed = false;         // as delivered: unpack it first
	ETorqueAt At = ETorqueAt::Floor;
	int32 Ref = 0;
	FName Spot;
	FTransform Place;            // on the floor: where (world cm)
	// An engine block: what's fitted to it, which travels with it.
	TMap<FName, int32> Slots;
	TMap<FName, bool> Bolted;
	int32 Tyre = 0;              // a wheel off a bike: the tyre on it
	// Its paint job (shed_state's paint_quality, primer, primer_top, coat, coat_q): how well the
	// colour went on (-1: as the factory left it), grey primer (how good, and whether it's the top
	// coat, the colour kept under it), and a protective coat over it (clear lacquer, an engine enamel).
	float PaintQ = -1.0f;
	float Primer = 0.0f;
	bool bPrimerTop = false;
	FName Coat;
	float CoatQ = 0.0f;
	// Paint mixed in the mixing bay, sprayed from the gun's cup (paint_bay.gd's mix, mix_coats,
	// mix_under, flat): the recipe's code and name, its effect, how many coats of it, the colour
	// that was under the first, and a lacquer's flattener over it (0 gloss .. 0.4 matt).
	FString MixCode, MixName;
	FName MixEffect;
	int32 MixCoats = 0;
	FLinearColor MixUnder = FLinearColor(0.5f, 0.5f, 0.5f);
	float Flat = 0.0f;
	// Masking tape (paint_bay.gd tape, mask): the pattern taped on it (0: none), and the pattern
	// of the colour that was under the tape when the next colour went over it, with that colour's
	// metal and roughness (0: none).
	// A delivery: who ordered it (their name and player colour), for the sticky note on its box.
	FString OrderedBy;
	FLinearColor OrderedTint = FLinearColor(0.98f, 0.85f, 0.2f);
	int32 Tape = 0;
	int32 Mask = 0;
	FLinearColor MaskColour = FLinearColor::White;
	float MaskMetal = 0.05f, MaskRough = 0.15f;
	// A fade's middle along its way across the part (cm in the part's frame from its middle) and
	// which end the mask's colour is at (+1: the front or the top; -1: the back or the bottom): where
	// the second cup went on in the spray game (beenster, 19 Nov 2026).
	float FadeAt = 0.0f;
	float FadeDir = 1.0f;
	// A tank's badge (bike_badge.gd, chosen in the New bike configurator): its logo and brand name
	// as Fit/BikeShop's badge text ("" for none). It goes wherever the tank goes.
	FString Badge;
	// Decals the player placed on it in decal mode (F3; the decals plan): Fit/BikeDecal text ("" for
	// none). They go wherever the part goes, and stay put when it's repainted.
	FString Decals;
	// The dyno desk's settings kept on the part they adjust (shed_state TUNE_HOME: a fork's or
	// shock's preload / bump / rebound, a tyre's pressure, the sprockets' front / rear teeth, a
	// cassette gearbox's spread, a steering damper's clicks, the chain's slack), so they go with it
	// when it's swapped; a field missing is stock. And whether it's been drilled and trimmed for
	// lightness (once: lighter, a little weaker).
	TMap<FName, float> Tune;
	bool bLightened = false;
	// [fluids] What's in it, for a tank, an engine, a master cylinder or a can or bottle of fluid
	// (shed_state's fluid{type, litres, age}): the grade (a part id, "unleaded_95"; none when it's
	// empty), how many litres, and how old (0 fresh .. 1 stale petrol, black oil, wet brake fluid).
	// A chain's lube (shed_state's chain lube: 1 freshly lubed .. 0 dry) and which lube it was.
	FName FluidType;
	float Litres = 0.0f;
	float FluidAge = 0.0f;
	float Lube = 1.0f;
	FName LubeType;
	// [tyre] A tyre fitted on the tyre changer: how well its bead was seated in the tyre fitting game
	// (shed_state's tyre "bead", 0..1; -1: never fitted there, seated as it came). Below
	// UTorqueBuildSubsystem::BeadOk it grips less (BikeBuild.bead_grip).
	float Bead = -1.0f;
};

// One bay's bike.
struct FTorqueShedBike
{
	bool bExists = false;
	int32 Id = 0;
	FString Name;
	FName Model;                 // the model it's drawn as (the Speed Twin)
	TMap<FName, int32> Slots;    // bike slots -> item id (0: empty)
	TMap<FName, bool> Bolted;
	bool bRode = false;          // ridden out: comes back dirtier
	// Fabrication (shed_state fab_owed / fab_done): jobs a part fitted here needs made before the
	// bike rides ("engine mounts made for a V-twin"), and those made already.
	TArray<FString> FabOwed, FabDone;
	// Wheeled out of its bay (shed_state's bike "xf" and "pusher"): where it stands (world cm, on
	// the dyno rig or on its stand somewhere), and who's wheeling it now (0: no one).
	bool bAway = false;
	FTransform Xf;
	int32 Pusher = 0;
	// Its last two dyno runs (the latest last), and how many it's had.
	TArray<FTorqueDynoRun> DynoRuns;
	int32 DynoN = 0;
	// Its fit from geometry mode (shed_state's bike "geo": Fit/BikeGeometry text, "" for none):
	// the rig's range handles and each slot's free offset, how it's drawn. Looks only.
	FString Geo;
	// The dyno desk's settings kept on the bike (shed_state TUNE_HOME "bike": the fuel map, the
	// ignition, the rev limiter and the ECU's rider aid levels); a setting missing is stock.
	TMap<FName, float> Tune;
};

// The dyno room's kit (shed_state's dyno): the rig's four straps, the cooling fan, the lights,
// and how hot the engine on the rig has got from run after run (it fades without the fan).
struct FTorqueDynoRoom
{
	bool Straps[4] = {false, false, false, false};
	bool bFan = false;
	bool bLights = true;
	float Heat = 0.0f;
	int32 StrapsDone() const { int32 N = 0; for (bool B : Straps) N += B ? 1 : 0; return N; }
};

// What a player asks of the shed (shed_state's actions).
enum class ETorqueShedAct : uint8
{
	Unbolt, Bolt, Remove, Install,      // Bay (or Engine) + Slot
	Take,                                // Item (on the floor) or Spot
	Drop,                                // what's in your hands onto the floor at Place
	Place,                               // ... onto Spot
	Bin,                                 // ... into Bin ("general", "plastic", "metal")
	Clean,                               // Items: scrubbed clean with the brush
	Repair,                              // Items: on the repair bench, rust and wear ground off
	Paint,                               // Item: sprayed Colour (an index into Paints()) and Finish
	Wash,                                // Items: the pressure washer takes some muck off each
	OrderPart,                           // Part: delivered boxed to the deliveries bay
	OrderBike,                           // a project bike, into the first empty bay (Text: a new bike
	                                     // from the configurator instead, Fit/BikeShop's order text)
	Unpack,                              // Item: a box opened where it is
	StartBuild,                          // the frame in your hands onto bay Bay's stand
	TyreFit, TyreRemove,                 // the tyre changer (Spot "changer"); TyreFit's Amount: how well the bead went on, 0..1 (TorqueTyreGame)
	RodeOut,                             // bay Bay's bike was ridden out
	Fabricate,                           // the grinder and welder make bay Bay's next owed job
	GrabBike,                            // take hold of bay Bay's bike to wheel it about (hold F)
	MoveBike,                            // ... wheeling it: it's at Place now
	ReleaseBike,                         // ... let go at Place: into its bay, onto the dyno rig, or on its stand
	DynoStrap,                           // strap Item (0 .. 3) on the dyno rig done up or undone
	DynoFan,                             // the dyno room's cooling fan on or off
	DynoLights,                          // its lights on or off
	DynoRun,                             // a run on the dyno for the bike on the rig (Bay)
	GeoSave,                             // geometry mode's fit (Text) kept with bay Bay's bike
	Prime,                               // Item: grey primer (bGun: the spray gun, on a booth hook)
	Coat,                                // Item: a protective coat, Finish its id (Coats()): a lacquer or an engine enamel
	// The paint mixing bay (paint_bay.gd's paint_* actions, TorquePaintBay.cpp). Item, Colour,
	// Amount, Tilt and Text say which tin, base, tint, how much and what name, as each notes.
	PaintBench,                          // step up to the bench (Item 1) or away from it (Item 0)
	PaintTinNew,                         // a litre of base Colour on the scale
	PaintPour,                           // Amount grams of tint Colour poured, the bottle tipped to Tilt
	PaintPourStop,                       // the bottle back on the rack
	PaintStir,                           // the tin on the scale stirred by Amount (of an even mix)
	PaintTare,                           // the scale zeroed
	PaintAddBase,                        // 250 g more base, to bring an over-pour back
	PaintTinEmpty,                       // the tin on the scale tipped away
	PaintTest,                           // a test card sprayed from it
	PaintShake,                          // it into the shaker
	PaintTinSave,                        // named Text, onto the tin shelf and the swatch wall
	PaintRecipe,                         // recipe Item's card on the bench (Colour 1: match it by eye)
	PaintTarget,                         // the card and the colour to match put away
	PaintBuy,                            // Item tins or bottles more of stock Colour (FTorquePaintBay::Stock)
	PaintTinTake,                        // tin Item off the shelf into your hands
	PaintTinPut,                         // the tin in your hands onto shelf slot Item
	PaintTinBench,                       // ... onto the scale
	PaintTinBin,                         // ... into the bin
	PaintCup,                            // the gun's cup filled from it
	PaintHook,                           // booth hook Item's tip set to Amount cm off the floor
	Radio,                               // the shed radio on (Item 1) or off (Item 0), tuned to station Colour
	// Masking tape (paint_bay.gd paint_tape_*): the roll off its hook by the mixing bay door, back
	// on it, its pattern picked (Colour, 1 .. TorquePaintMix::TapePatterns), a part Item taped, the
	// tape peeled off part Item.
	PaintTapeTake,
	PaintTapePut,
	PaintTapePattern,
	PaintTape,
	PaintPeel,
	// A bike lift (workshop_upgrades.gd / shed_state.gd "lift"): lift Item (a bay, or WashLift)
	// raised (Colour 1) or lowered (Colour 0).
	Lift,
	// [kit] The shed's own kit (ATorqueShedKit). The switch boxes right of the roller door
	// (workshop.gd _build_door_and_switches): the main lights on (Item 1) or off (Item 0), the roller
	// door up (Item 1) or down (Item 0). The engine stand on its castors: taken hold of (hold F),
	// let go of at Place. The fire extinguisher by the workbench: taken (Item 1) or hung back
	// (Item 0); sprayed (Item 1) or not (Item 0), its foam seen by everyone.
	ShedLights,
	Door,
	GrabStand,
	ReleaseStand,
	Extinguisher,
	ExtinguisherSpray,
	// Bay Bay's bike scrapped: it and every part on it gone for good, the bay free (shed_state.gd
	// remove_bike; the UE shed has no money, so nothing is paid for it).
	ScrapBike,
	// The dyno desk (tuning_computer.gd's "tune" and "lighten"): bay Bay's setting Text (a
	// TorqueFit::TuneLimits key) set to Amount, or back to stock (Item 1); part Item drilled and
	// trimmed for lightness.
	Tune,
	Lighten,
	// [furniture] The shed's and the yard's movable kit (TorqueFurniture.h): piece Item taken hold of
	// (hold F), turned by Amount degrees while it's moved (R), put down at Place (F); a new piece of
	// model Part ordered from the parts computer (free: it's left by the door or in the yard's drop-off).
	GrabFurniture,
	TurnFurniture,
	ReleaseFurniture,
	OrderFurniture,
	// [fluids] (TorqueShedFluids.cpp; shed_state.gd pour, drain, lube, tip; shed_pump.gd): the can or
	// bottle in your hands poured into Item (a tank, an engine, a master cylinder), or Item drained
	// into it (the drain pan under an engine, the bleed bottle on a brake, an empty jerry can on a
	// tank); a can of chain lube swept along chain Item (Amount: how well it went on, 0 .. 1; Tilt:
	// how much was overdone and flung off); what's in your can tipped away in the general waste; the
	// petrol pump's nozzle lifted off the pump (Item 1) or hung back on it (Item 0); a squeeze of the
	// nozzle into bay Bay's tank (Amount litres); the petrol bay Bay's bike has left after a ride
	// (Amount litres, from the bike's own dash).
	Pour,
	Drain,
	Lube,
	Tip,
	PumpNozzle,
	PumpFill,
	RideFuel,
	// [tv] The shed's YouTube video (Text: its id, TorqueShedTv::VideoId; empty: none), started now
	// for everyone (UTorqueBuildSubsystem::TvVideoStart).
	TvVideo,
	// [tv] Wall TV Item (TorqueShedTv: 0 .. 3 on the back wall over the bays, 4 the big one over the
	// workbench) turned to channel Colour (TorqueShedTv::EChannel), for everyone in the shed.
	TvChannel,
	// [label] Shelving unit Item's label plate written as Text (an empty Text wipes it): label_dialog.gd
	// and shed_state.gd "label".
	LabelFurniture,
	// Decal mode (F3, ATorqueDecalMode): part Item's decals set to Text (Fit/BikeDecal text, "" for none).
	DecalSave,
	// [garage] At a Ride UK forecourt's garage (World/TorqueForecourtGarage.h, Shed/TorqueGarageActs.cpp):
	// part Part bought at the garage's wall computer, unboxed into your hands; the part in your hands
	// fitted to bay Bay's bike and bolted up in one go with the spanner (its slot: the one looked at,
	// Slot, if it takes it), whatever was in that slot sent back to the shed; slot Slot's part unbolted
	// and taken off with the spanner and sent back to the shed; the part in your hands sent back to the
	// shed. What's sent back waits unboxed in the shed's delivery area. No roadside spannering (beenster,
	// Nov 17): the ride only sends these from inside a garage.
	GarageBuy,
	GarageFit,
	GarageOff,
	GarageStow,
	// Bay Bay's bike renamed Text (TorqueFurniture::CleanLabel: printable, trimmed, 24 at most; never
	// empty): N (D-pad up) next to a bike, as Torque Shed's rename box (beenster, Nov 19).
	NameBike,
	Count
};

// [tv] The shed's big wall TVs and their channels (ATorqueShedScreens draws them).
namespace TorqueShedTv
{
constexpr int32 Tvs = 5;   // 0 .. 3 the back wall's, over bays 1 .. 4; 4 the one over the workbench
enum EChannel : uint8
{
	Players,   // retired (beenster, build 141: the TV shows the others only while they ride): a TV on it shows the rider cam
	Rider,     // a third-person chase camera on a rider out on their bike
	Bikes,     // every bike in the shed at a glance
	BayPage,   // the bay's own bike, part by part (the back wall's TVs only)
	YouTube,   // the video pasted in (UTorqueBuildSubsystem::TvVideo), in YouTube's own embedded player
	Channels
};
// What a new garage's TVs show: each back wall TV its own bay's bike (on over a bike in its bay,
// blank over an empty one: beenster, build 134), the workbench's a mate out riding.
constexpr uint8 Default[Tvs] = {BayPage, BayPage, BayPage, BayPage, Rider};
// Whether TV Tv has channel Channel: every TV has them all bar the bay's own page, which only the
// back wall's (0 .. 3) have (Tv -1: a bought TV).
// The shed cam (Players) is no longer a channel to turn to; a save with it reads as the rider cam.
inline bool Has(int32 Tv, int32 Channel) { return Channel > Players && Channel < Channels && (Channel != BayPage || (Tv >= 0 && Tv < 4)); }
inline int32 Shown(int32 Channel) { return Channel == Players ? (int32)Rider : Channel; }
inline bool Valid(int32 Tv, int32 Channel) { return Tv >= 0 && Tv < Tvs && Has(Tv, Channel); }
// The channel after Channel on TV Tv (right mouse at a TV).
inline int32 Next(int32 Tv, int32 Channel)
{
	int32 N = Channel;
	for (int32 I = 0; I < Channels; ++I)
	{
		N = (N + 1) % (int32)Channels;
		if (Has(Tv, N)) return N;
	}
	return Rider;
}
// A YouTube video's id (11 letters, digits, - and _) from a pasted link (youtu.be/ID, watch?v=ID,
// /shorts/ID, /embed/ID, /live/ID) or the id itself; empty if it isn't one.
FString VideoId(const FString& Pasted);
const TCHAR* Name(int32 Channel);
// A bought TV (a piece of kit) is turned by a TvChannel request with this Spot, Item its piece id.
inline const FName PieceSpot(TEXT("piece"));
inline int32 NextPiece(int32 Channel) { return Next(-1, Channel); }
}

struct FTorqueShedRequest
{
	ETorqueShedAct Kind = ETorqueShedAct::Take;
	int32 Bay = -1;
	int32 Engine = 0;             // an engine block's item id, for work on an engine off the bike
	FName Slot;
	int32 Item = 0;
	TArray<int32> Items;
	FName Spot, Part, Bin, Finish;
	int32 Colour = 0;
	FTransform Place;
	bool bCrouched = false;
	FString Text;                 // GeoSave: the fit (Fit/BikeGeometry text)
	bool bGun = false;            // Paint, Prime, Coat: with the spray gun (it runs off the booth's air line)
	float Amount = 0.0f;          // the mixing bay: grams poured, how much stirred
	float Tilt = 0.0f;            // ... how far the bottle's tipped
	TArray<float> Amounts;        // Wash: each of Items' dirt times this (the wash game, TorqueWashJob); none: a timed pass
};

DECLARE_MULTICAST_DELEGATE_OneParam(FTorqueBikeEvent, int32 /*Bay*/);
DECLARE_MULTICAST_DELEGATE_OneParam(FTorqueActivityEvent, const FString& /*What*/);
DECLARE_MULTICAST_DELEGATE_ThreeParams(FTorqueTellEvent, int32 /*Peer*/, const FString& /*Text*/, bool /*bOk*/);
DECLARE_MULTICAST_DELEGATE_TwoParams(FTorqueRequestEvent, const FTorqueShedRequest& /*Request*/, int32 /*HeldBefore*/);
DECLARE_DELEGATE_RetVal_OneParam(bool, FTorqueShedForward, const FTorqueShedRequest&);
DECLARE_DELEGATE_RetVal_OneParam(int32, FTorqueBikeOfPawn, const APawn*);

UCLASS()
class UTorqueBuildSubsystem : public UGameInstanceSubsystem
{
	GENERATED_BODY()

public:
	// Loads the shed's save (or, on a test run, starts the test slot afresh) and saves changes
	// a couple of seconds after they're made, and on the way out.
	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	virtual void Deinitialize() override;
	// The save slot in use: "Shed", or "ShedTest" on a test run.
	const FString& SlotName() const { return SaveSlot; }
	static bool IsTestRun();

	// --- Saved games (the title screen's New, Load and Delete Game) -------------------------
	// Each game is its own save slot: "Shed" is game 1 (the slot every earlier build saved to),
	// then "Shed_2", "Shed_3"... The game starts on the most recently saved one.
	struct FSavedGame
	{
		FString Slot;
		int32 Number = 1;
		FDateTime Saved;      // the file's time (UTC)
		int32 BikeCount = -1; // -1: couldn't read it
	};
	// The games saved on this PC, newest first.
	static TArray<FSavedGame> SavedGames();
	// The slot a new game goes in: the first free number.
	static FString NewGameSlot();
	static int32 GameNumber(const FString& Slot);
	// "Shed", or "TitleTest" under -TorqueTitleTest= (its games are TitleTest, TitleTest_2...).
	static FString SlotBase();
	// Switches the shed to Slot: a new shed there (saved straight away, so it's listed), or the one
	// saved in it. Changes still owed to the slot in use are saved there first.
	void UseGame(const FString& Slot, bool bNew);
	// Deletes a saved game. If it's the one in use, the shed switches to the newest one left (or a
	// new, unsaved shed in "Shed" when none is), so the deleted one is never saved again.
	bool DeleteGame(const FString& Slot);

	// --- The bays --------------------------------------------------------------------------
	static constexpr int32 Bays = 4;
	static constexpr int32 StartBikes = 2;   // a test run's new shed (ShedTest): a project bike in each of the first two bays; a real new game starts empty
	int32 NumBikes() const { return Bikes.Num(); }
	bool Exists(int32 Bay) const { return Bikes.IsValidIndex(Bay) && Bikes[Bay].bExists; }
	const FTorqueShedBike& Bike(int32 Bay) const;
	// The names a project bike can come in with (shed_state BIKE_NAMES), for the rename box's ideas.
	static int32 BikeNameIdeas();
	static FString BikeNameIdea(int32 Index);
	// A bay's bike as the fitment API draws it (a stock Speed Twin for an empty or unknown bay).
	const FTorqueBuild& Get(int32 Bay) const;
	// Whether a part of the drawn model is on the bike (its slot has something in it).
	bool ShowsModelPart(int32 Bay, const FTorqueResolvedPart& Part) const;
	// The bike's slots: what's in one (item id, 0 for none) and whether it's bolted. Engine slots
	// are the fitted engine's; with Engine set, that engine block's (on the stand or anywhere).
	int32 ItemOn(int32 Bay, FName Slot, int32 Engine = 0) const;
	bool IsBolted(int32 Bay, FName Slot, int32 Engine = 0) const;
	// Empty slots that need a part, and parts fitted but not bolted: a bike rides with neither.
	TArray<FName> MissingSlots(int32 Bay) const;
	TArray<FName> LooseSlots(int32 Bay) const;
	bool RigidBay(int32 Bay) const;   // [rigid choppers] the bay's frame has no rear suspension
	bool IsComplete(int32 Bay) const;
	// The fabrication the bike still owes, the next job first (only jobs its parts still need), and
	// how long the grinder and welder take over one (shed_state fab_time: 4 s + its hours).
	TArray<FString> FabOwed(int32 Bay) const;
	static float FabTime(const FString& What);
	FString FabOwedText(int32 Bay) const;
	// For TorqueShedTest's "finish" only (host): every empty slot of a catalogue bike gets a
	// style's reference part (fitting's layout; Style empty: the bike's own style), or what Set
	// says for that slot ("none" leaves it empty), and everything on the bike is bolted up. Owed
	// fabrication stays owed. Says what it did.
	FString TestFinish(int32 Bay, const FString& Style, const TMap<FString, FString>& Set);
	// For TorqueShedTest's "restyle" only (host): every part of a catalogue bike that isn't Style's
	// reference part (the frame too) thrown away, then the bike finished as Style (TestFinish), so
	// one bay rides each style in turn. Says what it did.
	FString TestRestyle(int32 Bay, const FString& Style);
	// A test shortcut (UTorqueShedTest georeload): the shed saved to its slot, forgotten, and loaded
	// back from the slot, as the game coming back up would. Says what came back.
	FString TestReload();
	// The bike's parts as fitting's layout reads them (Godot slot -> catalogue id, "none"); false if
	// any isn't a catalogue part (a Speed Twin's own), or there's no layout. Such a bike is drawn
	// from the Blender parts (TorqueShedCatalogue).
	bool LayoutParts(int32 Bay, TMap<FString, FString>& Out) const;
	// The bay a fitted item is on (through its engine), or INDEX_NONE.
	int32 BayOf(int32 ItemId) const;

	// --- Wheeling bikes and the dyno room (shed_state's bike xf, pusher and dyno) ----------
	// Where a bay's bike stands: its bay's paddock stand, or wherever it was wheeled to.
	static FTransform HomeOf(int32 Bay);
	FTransform BikeTransform(int32 Bay) const;
	bool IsAway(int32 Bay) const { return Exists(Bay) && Bikes[Bay].bAway; }
	// Left ticking over by its rider (beenster, Nov 12: "bikes should remain on and idling when you
	// get off"): heard idling where it stands (UTorqueSfx) until it's ridden again or switched off.
	// Each machine's own (not saved, not sent): the rider's and the host's know.
	void SetIdling(int32 Bay, bool bOn) { if (Bay >= 0 && Bay < 32) IdlingBays = bOn ? (IdlingBays | (1u << Bay)) : (IdlingBays & ~(1u << Bay)); }
	bool IsIdling(int32 Bay) const { return Exists(Bay) && Bay < 32 && (IdlingBays & (1u << Bay)) != 0; }
	// The bay whose bike Peer is wheeling, or INDEX_NONE.
	int32 PushedBy(int32 Peer) const;
	// The dyno rig (dyno_room.gd rig_transform: on the drum, nose to the far wall), its strap posts.
	static FTransform RigTransform();
	static FVector StrapPost(int32 Point);
	bool OnDyno(int32 Bay) const;
	int32 DynoBay() const;   // the bike on the rig (not being wheeled), or INDEX_NONE
	bool Strapped() const { return DynoBay() != INDEX_NONE && Dyno.StrapsDone() == 4; }
	const FTorqueDynoRoom& DynoRoom() const { return Dyno; }
	// The shed radio everyone hears (shed_state.gd radio): on or off, and its station
	// (TorqueShedRadio::Stations). Each player's game streams it itself (ATorqueShedRadio).
	bool RadioOn() const { return bRadioOn; }
	// [kit] The main shed's lights and roller door, the engine stand (where it stands, who's
	// pushing it, 0: no one) and the fire extinguisher (who has it, and whether it's spraying).
	bool ShedLightsOn() const { return bShedLights; }
	// [kit] The other rooms' lights, each on its own switch inside its door (beenster, build 141):
	// Room 1 the paint shop, 2 the mixing bay, 3 the storage room (a ShedLights request's Colour).
	static constexpr int32 PaintRoom = 1, MixingRoom = 2, StorageRoom = 3;
	bool RoomLightsOn(int32 Room) const { return Room <= 0 ? bShedLights : (RoomLightsOff & (1 << (Room - 1))) == 0; }
	static const TCHAR* RoomLightsName(int32 Room);
	bool DoorUp() const { return bDoorUp; }
	const FTransform& StandTransform() const { return StandXf; }
	int32 StandPushedBy() const { return StandPusher; }
	int32 ExtinguisherHeldBy() const { return ExtinguisherBy; }
	bool ExtinguisherSpraying() const { return ExtinguisherBy != 0 && bFoaming; }
	// [furniture] The movable shed and yard kit (TorqueFurniture.h): every piece, one by id, and the
	// piece Peer is moving (0: none).
	const TArray<FTorqueFurniture>& Furniture() const { return Furnishings; }
	const FTorqueFurniture* FurnitureById(int32 Id) const;
	int32 FurnitureMovedBy(int32 Peer) const;
	static bool IsFurnitureAct(ETorqueShedAct A);
	// Where the engine stand starts (ue_build_shed.py / swaps.json engine_stand: at 560, -40, facing +y).
	static FTransform StandHome() { return FTransform(FVector(560.0, -40.0, 0.0)); }
	int32 RadioStation() const { return RadioTuned; }
	// [tv] The video the TVs' YouTube channel plays (an id, empty: none pasted yet), and when it
	// started on the shared clock (SharedNow), so everyone's is at the same point.
	const FString& TvVideo() const { return TvVideoId; }
	double TvVideoStart() const { return TvVideoAt; }
	// [tv] The channel wall TV Tv is on (TorqueShedTv::EChannel).
	int32 TvChannel(int32 Tv) const { return Tv >= 0 && Tv < TorqueShedTv::Tvs ? TorqueShedTv::Shown(TvChannels[Tv]) : (int32)TorqueShedTv::Rider; }
	// The bike lifts (shed_state.gd lifts): one under each bay's paddock stand (its id the bay) and
	// the wash bay's (WashLift), up or down; ATorqueBikeLift draws them and moves them on every
	// player's game. A bike standing on one goes up with it, and can't be wheeled off or ridden
	// till it's down.
	static constexpr int32 WashLift = 7;   // TorqueShedLayout::WashLiftId
	static bool IsLift(int32 Lift) { return (Lift >= 0 && Lift < Bays) || Lift == WashLift; }
	bool LiftUp(int32 Lift) const { return IsLift(Lift) && (LiftsUp & (1 << Lift)) != 0; }
	static FString LiftName(int32 Lift);   // "Bay 2's lift", "The wash bay lift"
	// The lift bay Bay's bike is standing on (within 50 cm of its middle), or INDEX_NONE.
	int32 LiftOf(int32 Bay) const;
	bool LiftRaised(int32 Bay) const { return LiftUp(LiftOf(Bay)); }
	// The bike standing on that lift (other than Besides), or INDEX_NONE.
	int32 BikeOnLift(int32 Lift, int32 Besides = INDEX_NONE) const;
	bool HasDynoRun(int32 Bay) const { return Exists(Bay) && Bikes[Bay].DynoRuns.Num() > 0; }
	const FTorqueDynoRun& DynoRunOf(int32 Bay) const;
	// The game's clock everyone shares (the server's world time), that runs are played back by.
	double SharedNow() const;
	// The bike's numbers, as Torque Shed works them out (power, torque, mass).
	FTorqueEngineNumbers NumbersOf(int32 Bay) const { return TorqueShedPower::Numbers(*this, Bay); }
	// --- The dyno desk's tune (shed_state tune_of, TUNE_HOME) -------------------------------
	// Bay Bay's tune gathered from where each setting is kept: setting -> value, those never
	// touched left out (stock). The chain's slack isn't in it: ChainSlackOf.
	TMap<FName, float> TuneOf(int32 Bay) const;
	float ChainSlackOf(int32 Bay) const;
	// The bike's slots whose parts were drilled and trimmed for lightness.
	TArray<FName> LightenedOf(int32 Bay) const;
	// Fn handed the bike's tune rules (Fit/BikeTune: its parts as Torque Shed sees them, with its
	// tune); false (Fn not called) when it isn't a bike of catalogue parts.
	bool WithTune(int32 Bay, TFunctionRef<void(const TorqueFit::BikeTune&)> Fn) const;

	// --- The items ---------------------------------------------------------------------------
	const FTorqueItem* Item(int32 Id) const { return Items.Find(Id); }
	const TMap<int32, FTorqueItem>& AllItems() const { return Items; }
	int32 HeldBy(int32 Peer) const;
	int32 ItemAtSpot(FName Spot) const;
	// "Speed Twin exhaust"; "Condition 62%   Rust 20%   Dirt 45%   Wear 12%   factory finish".
	FString ItemTitle(int32 Id) const;
	FString ConditionText(int32 Id) const;
	static float Health(const FTorqueItem& It) { return FMath::Clamp(1.0f - 0.6f * It.Rust - 0.4f * It.Wear, 0.0f, 1.0f); }
	// How long the grinder and welder take over these (shed_state repair_time).
	float RepairTime(const TArray<int32>& Ids) const;

	// How the bike's model looks: road dirt and rust (0 .. 1) and paint, by slot (or by a stock
	// model part's name, for the ridden bike's parts that aren't tagged with a slot).
	float DirtOf(int32 Bay, FName Slot) const;
	float RustOf(int32 Bay, FName Slot) const;
	bool PaintOf(int32 Bay, FName Slot, FLinearColor& Out) const;
	// [bikes v2] Whether the part in the slot has been painted or primed by someone (Repainted).
	bool RepaintedOn(int32 Bay, FName Slot) const;
	// The badge on bay Bay's tank (Fit/BikeShop's badge text), "" for none.
	FString BadgeOf(int32 Bay) const;
	// The decals on the part in bay Bay's Slot (Fit/BikeDecal text, "" for none).
	FString DecalsOf(int32 Bay, FName Slot) const;
	// How a repainted part's finish looks (bike_model.gd _apply_finish): gloss is wet-look, matte
	// soaks up the light, metallic has flake under the lacquer, chrome is a tinted mirror, patina is
	// faded old paint; primer is flat grey, and a lacquer's flattener takes the shine off. The colour
	// as the finish shows it, its metal and roughness. False for a part as it came (the model's own).
	static bool FinishLook(const FTorqueItem& It, FLinearColor& OutColour, float& OutMetallic, float& OutRoughness);
	// A part sprayed with an effect paint from the mixing bay (pearl, candy, flake, chameleon), or
	// with a masked stripe or tape on it: how it's drawn (TorqueEffectPaint.h). False for anything
	// else, which keeps the part's own material.
	static bool EffectLook(const FTorqueItem& It, TorquePaintMix::FPaintLook& Out);
	// Who player Peer is, for a delivery's sticky note: their name and player colour.
	void OrdererOf(int32 Peer, FString& OutName, FLinearColor& OutTint) const;
	bool EffectOf(int32 Bay, FName Slot, TorquePaintMix::FPaintLook& Out) const;
	bool FinishOf(int32 Bay, FName Slot, FLinearColor& OutColour, float& OutMetallic, float& OutRoughness) const;
	static constexpr float RideDirt = 0.3f;    // added by each ride (shed_state ROAD_DIRT)
	static constexpr float JetClean = 0.07f;   // the pressure washer, each pass (JET_CLEAN)
	static constexpr float MaxPaintRust = 0.2f;
	// The spray can's colours and finishes (shed_state PAINTS, PAINT_NAMES, FINISHES).
	static const TArray<FLinearColor>& Paints();
	static FString PaintName(int32 Index);
	static const TArray<FName>& Finishes();
	static FString FinishName(FName Finish);
	// The spray gun's protective coats (shed_state COATS, COAT_ORDER): clear and satin clear
	// lacquer, black and silver engine enamel. The lacquers go on with a rattle can too.
	static const TArray<FName>& Coats();
	static FString CoatName(FName Coat);
	static bool IsLacquer(FName Coat);
	// Grey primer, as it shows (shed_state PRIMER_COLOR).
	static FLinearColor PrimerColour() { return FLinearColor(0.42f, 0.43f, 0.44f); }
	// The colour a part shows: grey while primer is its top coat, else its paint.
	static FLinearColor ShownColour(const FTorqueItem& It) { return It.bPrimerTop ? PrimerColour() : It.Colour; }
	// Painted or primed by someone (not as it came): the model takes its colour.
	static bool Repainted(const FTorqueItem& It) { return !It.Finish.IsNone() || It.bPrimerTop; }
	// "Paint job: a good coat (91%), over primer, lacquered", or "" for a factory finish.
	FString PaintJobText(const FTorqueItem& It) const;
	// shed_state PRIMER_BONUS, LACQUER_BONUS; the booth_shop's finish (no dust in the wet paint).
	static constexpr float PrimerBonus = 0.08f;
	static constexpr float LacquerBonus = 0.06f;
	static constexpr float BoothFinish = 0.12f;
	// How well a coat goes on when no score comes with it (a test's act: the spray game sends its
	// own, TorqueSprayJob, as the request's Amount and its runs as Tilt); the booth makes it better.
	static constexpr float HandCoat = 0.82f;
	// Paint mixed in the mixing bay: Paint with this Finish and bGun sprays from the gun's cup 1,
	// Cup2Finish from cup 2, and FadeFinish blends cup 1 into cup 2 across the part (Colour: the
	// fade's pattern, TorquePaintMix::FirstFade ..; beenster, 18 Nov 2026, in place of masking tape).
	static FName CupFinish() { return FName(TEXT("cup")); }
	static FName Cup2Finish() { return FName(TEXT("cup2")); }
	static FName FadeFinish() { return FName(TEXT("fade")); }
	static bool IsCupFinish(FName F) { return F == CupFinish() || F == Cup2Finish() || F == FadeFinish(); }
	// The cup a cup finish sprays (a fade: cup 2, the colour that goes over).
	static int32 CupWhich(FName F) { return F == CupFinish() ? 0 : 1; }
	// One of the gun's colours (Paints()) in one of its finishes, as paint for a cup: what [ and ]
	// pick into cup 1 and cup 2 (beenster, 19 Nov 2026).
	// Colour < 0 is any colour from the cups picker's colour square (beenster, 20 Nov 2026: "a colour
	// picker, not the limited palette"): -(1 + 0xRRGGBB), sRGB (OwnColour makes it).
	static TorquePaintMix::FPaintSpec PaletteSpec(int32 Colour, FName Finish);
	static int32 OwnColour(const FColor& Srgb) { return -(1 + (int32)(((uint32)Srgb.R << 16) | ((uint32)Srgb.G << 8) | (uint32)Srgb.B)); }

	// --- The paint mixing bay (TorquePaintBay.h) ---------------------------------------------
	const FTorquePaintBay& PaintBay() const { return Paint; }
	// How high booth hook n's tip is set (cm off the floor), as everyone sees it.
	float HookTipOf(int32 Hook) const;
	static bool IsPaintBayAct(ETorqueShedAct A);
	// [kit] The shed's lights, roller door, engine stand and extinguisher (TorqueShedKit.cpp).
	static bool IsKitAct(ETorqueShedAct A);
	// [garage] The forecourt garage's (TorqueGarageActs.cpp).
	static bool IsGarageAct(ETorqueShedAct A);

	// --- [fluids] Fluids, the drain pan and the petrol pump (TorqueShedFluids.cpp) -------------
	static bool IsFluidAct(ETorqueShedAct A);
	// A bay's fluids as Torque Shed's TV shows them (dashboard.gd's fluid bars): each level 0 .. 1 and
	// how old it is; Has* false when the part isn't on the bike.
	struct FFluidLevels
	{
		bool bTank = false, bEngine = false, bFrontBrake = false, bRearBrake = false, bChain = false;
		float FuelLitres = 0.0f, FuelCapacity = 0.0f, FuelAge = 0.0f;
		float Oil = 0.0f, OilAge = 0.0f;
		float FrontBrake = 0.0f, RearBrake = 0.0f, BrakeAge = 0.0f;
		float Lube = 0.0f;
	};
	FFluidLevels FluidsOf(int32 Bay) const;
	// The petrol in a bay's tanks (the main one and any auxiliary), what they hold, and the room left.
	float FuelOf(int32 Bay) const;
	float FuelCapacityOf(int32 Bay) const;
	float FuelSpace(int32 Bay) const { return FMath::Max(0.0f, FuelCapacityOf(Bay) - FuelOf(Bay)); }
	// "Petrol: 3.2 of 15 L  ·  Unleaded petrol (95), fresh" (shed_state fluid_text), "" for a part that
	// holds none; "Chain lube 20% (dry)" for a chain.
	FString FluidText(const FTorqueItem& It) const;
	// What holds Kind of fluid on a bike (or the engine block Engine): the tank, the engine, the master
	// cylinder looked at (Slot) else the front one (shed_state fluid_holder). 0 for none.
	int32 FluidHolder(int32 Bay, int32 Engine, FName Slot, FName Kind) const;
	// How long pouring from one holder into another takes (shed_state pour_time), seconds.
	static float PourTime(const FTorqueItem& From, const FTorqueItem& Into);
	// The petrol pump on the shed's front wall outside (shed_pump.gd): who has its nozzle (0: it's
	// hung on the pump), the litres on its display (this sale, from lifting the nozzle), where the hose
	// comes out of the cabinet and how far it reaches, and whether a bay's bike is within its reach.
	int32 PumpHeldBy() const { return PumpBy; }
	float PumpSale() const { return PumpLitres; }
	static FTransform PumpAt();            // the cabinet: its origin on the wall at the ground, facing out
	static FVector PumpHoseRoot();
	static FVector PumpHolster();
	static constexpr double PumpHose = 340.0;     // cm (ShedPump.HOSE)
	static constexpr float PumpRate = 2.5f;      // litres a second (FuelStop.FILL_RATE was 0.6: beenster, build 156, "petrol pump should be faster to fill")
	FVector FillerOf(int32 Bay) const;           // where a bay's bike's filler cap is (world cm)
	bool PumpReaches(int32 Bay) const;
	// The bike pawn: the petrol its own dash says is left (sent each quarter litre burnt, and as the
	// ride ends), kept in the shed's tank.
	void ReportRideFuel(int32 Bay, float Litres);
	// For the tests (fluid:set): a bay's bike's Kind ("petrol", "oil", "brake" both masters, "lube"
	// the chain) set to Level (0 .. 1 of what it holds), on the host. Says what it did.
	FString TestSetFluid(int32 Bay, const FString& Kind, float Level);
	static constexpr float LubeUse = 0.03f;      // litres of chain lube a full coat takes (LUBE_USE)
	// [tyre] The tyre changer (shed_state bead_text, BikeBuild.BEAD_OK): a bead seated at least this
	// well holds and grips fully; "Bead seated well (88%)" for a tyre fitted there ("" otherwise).
	static constexpr float BeadOk = 0.6f;
	static FString BeadText(const FTorqueItem& It);
	// PartsDB.tyre_fit_reason: why Tyre won't go on Wheel's rim ("" when it will).
	static FString TyreFitReason(FName Tyre, FName Wheel);
	// The tyres that go on a wheel (beenster, Nov 12: "when you hover over a wheel rim, it should tell
	// you what tyres fit it"): its rim and the widths it takes, then the catalogue's tyres for it.
	static FString TyresThatFit(FName Wheel);
	// [shop bay] The parts computer cut to the bike in a bay (beenster, Nov 20: "the frame you buy then defines the
	// engines, the engines you buy then defines some of the engine parts... the same with the wheels, tyres"): for
	// each of Parts that won't go on bay Bay's bike, why (as fitting it would say: a V2 part's mounting standard,
	// the frame / engine / tank / fork layout check, a tyre that no wheel the bike has or can take will carry). Parts
	// it can't judge, and frames (a frame starts a bike, it doesn't go on one), stay out of the map. Sides: for each
	// wheel and tyre, 1 it goes on the front, 2 the rear, 3 either (a tyre: on this bike's wheels, or the wheels its
	// frame takes when there's none on yet). False when there's no catalogue bike in the bay (nothing judged).
	// With no engine in the frame, the parts that bolt to an engine go by both (beenster, Nov 20: "both"): the loose
	// engine being built up for it (one that fits the frame, the one on the engine stand first) and the frame;
	// OutEngine says which engine that was (NAME_None: none, they go by the frame's own engine layout).
	bool ShopFit(int32 Bay, const TArray<FName>& Parts, TMap<FName, FString>& OutWhyNot, TMap<FName, int32>& OutSides, FName* OutEngine = nullptr) const;
	// [shop bay] (beenster after 171: a gearbox "incompatible with the engine. Somehow this should have been captured
	// before I bought it") With no bay's bike to judge by (Any bike, or an empty bay), the parts that bolt to an
	// engine still go by the engine on the engine stand: those that won't go on it, with why. False (nothing judged)
	// when there's no engine on the stand. OutEngine: the stand's engine.
	bool StandFit(const TArray<FName>& Parts, TMap<FName, FString>& OutWhyNot, FName& OutEngine) const;
	// A tyre's sides on any bike in the game (every wheel the shop sells): 1 front, 2 rear, 3 either, 0 none.
	static int32 TyreSides(FName Tyre);
	// How well bay Bay's front (or rear) tyre's bead is seated, 0..1 (1: as it came, or no tyre).
	float BeadOf(int32 Bay, bool bFront) const;

	// --- Requests ----------------------------------------------------------------------------
	// This machine's player (a PlayerState's player id; 1 until the walker says).
	int32 Me() const { return LocalPeer; }
	void SetLocalPeer(int32 Peer) { LocalPeer = Peer; }
	// Why Peer can't do it right now, or "" when they can (shed_state check).
	FString Check(int32 Peer, const FTorqueShedRequest& Request) const;
	// This machine's player asks: checked here, then done (the host) or sent to the host (a client).
	bool Request(const FTorqueShedRequest& Request, FString& WhyNot);
	// The host: does Peer's request if it can and saves (shed_state _apply).
	bool Apply(int32 Peer, const FTorqueShedRequest& Request, FString& WhyNot);
	// A player gone: what was in their hands goes down on the floor where they were.
	void DropHeldBy(int32 Peer, const FVector& At);
	// Riding out marks the bike to come back dirtier; the shed's bike calls Arrived when it's back.
	void RodeOut(int32 Bay);
	void Arrived(int32 Bay);

	// --- Co-op hooks -------------------------------------------------------------------------
	// Bound by the net layer on a client: requests go to the host through it (return true if sent).
	FTorqueShedForward Forward;
	// Fires on the host after any change, for the net layer to send the shed to everyone.
	FSimpleMulticastDelegate OnHostChange;
	// What the host says to the player who asked ("Fitted the clubman bars as the handlebars..."),
	// or why it couldn't (bOk false). The net layer passes other players' on to them.
	FTorqueTellEvent OnTell;
	// This machine's player's request went through (done here, or sent to the host), with what was in
	// their hands before it: the sound of the job (TorqueAudio/TorqueSfx, sfx.gd job_done).
	FTorqueRequestEvent OnRequestDone;
	// The whole shed as bytes (every bike and item, versioned), and the host's copy coming in
	// (sets it, no save, tells everyone). Until LeaveHostShed a client keeps the host's shed and
	// never saves it over its own.
	bool SaveShed(TArray<uint8>& Out) const;
	bool LoadShedFromHost(const TArray<uint8>& Data);
	void LeaveHostShed();
	bool IsHostCopy() const { return bHostCopy; }
	// What this machine's player is doing ("fitting the clubman bars to bay 2", "" when idle).
	void ReportActivity(const FString& What);
	const FString& Activity() const { return LastActivity; }
	FTorqueActivityEvent OnActivity;

	// --- Whose bike ---------------------------------------------------------------------------
	// This machine's player's bike: the bay they last worked on or claimed. It's the one they ride.
	int32 MyBike() const { return Mine; }
	void SetMyBike(int32 Bay);
	FTorqueBikeEvent OnMyBike;
	// Bound by the net layer: which bay a (ridden) pawn's player has. Unbound or -1: MyBike.
	FTorqueBikeOfPawn BikeOfPawn;
	// The bay of whoever is asking (a pawn: its player's; anything else: MyBike).
	static int32 BikeFor(const UObject* WorldContext);
	// That bay's build (a default build without a game instance).
	static const FTorqueBuild& BuildFor(const UObject* WorldContext);
	// Whether that bike has a part of the model on it (true without a shed: a stock bike).
	static bool RidesWith(const UObject* WorldContext, const FTorqueResolvedPart& Part);
	static UTorqueBuildSubsystem* Of(const UObject* WorldContext);

	// A bay's parts changed (redraw it), or only its dirt, rust or paint (cheap: the parts stay);
	// the loose items changed (on the bench, the floor, in someone's hands).
	FTorqueBikeEvent OnChanged;
	FTorqueBikeEvent OnLooks;
	FSimpleMulticastDelegate OnItems;

	// [engine parts] The robot's v2fit:SLOT:PART check (TorqueShedTest): V2FitReason on bay Bay's bike.
	FString TestV2FitReason(int32 Bay, FName Slot, FName Part) const { return V2FitReason(Bay, 0, Slot, Part); }
	// [V3 bikes] The robot's boughtname check (TorqueShedTest): bay Bay's bike (else the first bay with a bought bike)
	// given back its class name as it came ("<who>'s adventure bike"), then the load's rename run on it. Logs both.
	FString TestBoughtName(int32 Bay);

private:
	TArray<FTorqueShedBike> Bikes;
	FTorqueDynoRoom Dyno;
	bool bRadioOn = false;
	int32 RadioTuned = 0;
	FString TvVideoId;   // [tv]
	double TvVideoAt = 0.0;
	uint8 TvChannels[TorqueShedTv::Tvs] = {TorqueShedTv::BayPage, TorqueShedTv::BayPage, TorqueShedTv::BayPage, TorqueShedTv::BayPage, TorqueShedTv::Players};   // [tv]
	int32 LiftsUp = 0;               // a bit per lift id that's up
	// [kit]
	bool bShedLights = true;
	uint8 RoomLightsOff = 0;   // a bit per room (RoomLightsOn): set while its lights are off
	bool bDoorUp = true;
	FTransform StandXf = FTransform(FVector(560.0, -40.0, 0.0));
	uint32 IdlingBays = 0;   // SetIdling
	int32 StandPusher = 0;
	int32 ExtinguisherBy = 0;
	bool bFoaming = false;
	// [furniture] (TorqueFurniture.cpp)
	TArray<FTorqueFurniture> Furnishings;
	int32 FurnitureNextId = 1;
	bool bFurnished = false;   // the starting kit's been put out (an older save gets it when it loads)
	void FurnishFresh();
	// [fluids] (TorqueShedFluids.cpp)
	int32 PumpBy = 0;
	float PumpLitres = 0.0f;
	float RideFuelSent = -1.0f;   // the last fuel ReportRideFuel sent (this machine's)
	void NewItemFluid(FTorqueItem& It) const;          // shed_state _new_item's fluid: a can full (unless it comes empty), a holder dry
	void FillFluids(int32 Bay, float Age);             // shed_state _fill_fluids: an old bike's tank, oil, brakes and chain
	void ReadyToRide(int32 Bay, float FuelShare);      // shed_state _ready_to_ride and top_up_fuel
	void FluidsForOldSave();                           // shed_state _brim_old_tanks, and oil and brakes too
	float FillTanks(int32 Bay, float Litres);          // shed_state _fill_tanks: fresh unleaded, the main tank first
	static float Transfer(FTorqueItem& From, FTorqueItem& Into);   // shed_state _transfer
	FString CheckFluid(int32 Peer, const FTorqueShedRequest& R) const;
	FString ApplyFluid(int32 Peer, const FTorqueShedRequest& R, TSet<int32>& LooksOf, bool& bItems);
	void DropFluidOf(int32 Peer);                      // someone's left: the nozzle back on the pump
	FVector FurnitureDropAt(const TorqueFurniture::FModel& M) const;
	FString CheckFurniture(int32 Peer, const FTorqueShedRequest& R) const;
	FString ApplyFurniture(int32 Peer, const FTorqueShedRequest& R);
	void DropFurnitureOf(int32 Peer);
	static void SerializeFurniture(FArchive& Ar, bool bNet, TArray<FTorqueFurniture>& List, int32& NextIdIo);
	FTorquePaintBay Paint;
	// A co-op guest's own winding of a booth hook, shown at once while the host catches up (the
	// hook's height, and when it was wound there).
	TMap<int32, TPair<float, double>> HookWound;
	double DynoBusyUntil = 0.0;      // the host's: no new run until this one is done (SharedNow)
	TMap<int32, FTorqueItem> Items;
	TArray<FTorqueBuild> Builds;     // per bay, for drawing
	int32 NextId = 1;
	int32 LocalPeer = 1;
	int32 Mine = 0;
	FString LastActivity;
	bool bHostCopy = false;
	FRandomStream Rng;

	FString SaveSlot;
	bool bSaveDue = false;
	double SaveIn = 0.0;
	FTSTicker::FDelegateHandle Ticker;
	double LastTickAt = 0.0;   // FPlatformTime::Seconds when TickSave last ran
	bool IsClient() const { return Forward.IsBound(); }
	void StartFresh();
	void Load();
	void Save();
	void ToSave(UTorqueShedSave& S) const;
	bool FromSave(const UTorqueShedSave& S);
	bool TickSave(float Dt);
	void MarkSave() { bSaveDue = true; SaveIn = 2.0; }

	// shed_state's host_of: the slots of a bike, or of an engine (its own, or the one in the bike).
	struct FHost
	{
		TMap<FName, int32>* Slots = nullptr;
		TMap<FName, bool>* Bolted = nullptr;
		int32 Bay = INDEX_NONE;      // the bike's bay (or the bay the engine is in)
		int32 Engine = 0;            // the engine block, for an engine slot
	};
	FHost HostOf(int32 Bay, FName Slot, int32 Engine);
	FHost HostOf(int32 Bay, FName Slot, int32 Engine) const { return const_cast<UTorqueBuildSubsystem*>(this)->HostOf(Bay, Slot, Engine); }
	FString PartsOnIt(const FHost& Host, FName Slot) const;
	FName InstallSlot(const FTorqueShedRequest& R, const FTorqueItem& It, FString& Error) const;
	// What fitting's BikeLayout says of part Part in Slot on bay Bay's bike (BikeRig.part_tier, for the
	// frame, engine, tank and fork): false when it can't judge (a Speed Twin part on it: those
	// aren't in the catalogue), else the tier ("bolts on", "fabricate", "won't fit"), why, and the jobs.
	bool FitTier(int32 Bay, FName Slot, FName Part, FString& OutTier, FString& OutReason, TArray<FString>& OutWork) const;

	int32 NewItem(FName Part, float Rust, float Dirt, float Wear);
	int32 AgedItem(FName Part, float Age);
	void Move(int32 Id, ETorqueAt At, int32 Ref, FName Spot = NAME_None);
	void EraseItem(int32 Id);
	void NewStockBike(int32 Bay, float Age);
	// A project bike from the part list: a style's reference bike (any style when Style is empty),
	// every part aged. False (the bay left as it was) without the fitting layout.
	bool NewProjectBike(int32 Bay, float Age, const FString& Style = FString());
	// A bike in bay Bay built of Parts (slot -> catalogue part, "none" for empty), every part as worn
	// as Age (0: new). NewProjectBike's and the New bike configurator's (OrderBike with an order).
	void FillBike(int32 Bay, const TMap<FName, FName>& Parts, float Age);
	// The New bike configurator's order (Fit/BikeShop's text): built new into bay Bay in its colours,
	// its fabrication done by the works, named after who ordered it. Why not, or "".
	FString NewOrderedBike(int32 Peer, int32 Bay, const FString& Order);
	// A loaded shed's Speed Twins become project bikes and its loose Speed Twin parts go. How many.
	int32 DropSpeedTwins();
	// [V3 bikes] Base, or "Base 2"... when another bay's bike goes by it; and the bought bikes still named by their
	// class renamed by their model (on load). Returns how many were renamed.
	FString FreeBikeName(int32 Bay, const FString& Base) const;
	int32 NameBoughtBikes();
	int32 DropRetiredParts();   // [tft] the ECUs and the old sat nav units
	// [bare frame] Why a V2 bike's part won't go in Slot on the bay's bike, or on the loose engine Engine (empty: it fits).
	FString V2FitReason(int32 Bay, int32 Engine, FName Slot, FName Part) const;
	int32 FreeBay() const;
	// [co-op] A bay whose bike is parked away from it (wheeled out, in the wash bay) is free for a
	// frame: that bike's record goes to an empty bay's place, standing where it is. Empty when it
	// can, else why not (every bay has a bike, or that one's being wheeled, ridden or washed).
	FString WhyBayNotFree(int32 Bay) const;
	void MoveAwayBike(int32 From, int32 To);
	// Where a delivery of Size (cm) goes down in the delivery area: on the floor clear of every box,
	// crate and piece of kit there (8 cm apart), the nearest the door first, else on top of a box
	// it fits on (a pile no higher than DeliveryPileTop). bFarFirst: from the far corner (the shed kit,
	// leaving the near end to the boxes); bStack false: the floor only. False: it's full.
	bool FreeDeliverySpot(const FVector& Size, bool bFarFirst, bool bStack, FVector& Out) const;
	bool FreeDelivery(FName Part, FVector& Out) const;
	FString DoApply(int32 Peer, const FTorqueShedRequest& R);
	// The mixing bay's requests and the gun's cup (TorquePaintBay.cpp).
	FString CheckKit(int32 Peer, const FTorqueShedRequest& R) const;   // [kit] TorqueShedKit.cpp
	// [garage] The forecourt garage's requests (TorqueGarageActs.cpp): GarageSlot is the slot a part in
	// your hands goes in (the one looked at if it takes it, else a free one, else the first), NAME_None
	// with Why; GarageOffWhy why a fitted part can't come off at a garage ("" if it can); SendHome puts
	// a part in the shed's delivery area, unboxed.
	FString CheckGarage(int32 Peer, const FTorqueShedRequest& R) const;
	FString ApplyGarage(int32 Peer, const FTorqueShedRequest& R);
	FName GarageSlot(int32 Bay, FName Looked, const FTorqueItem& It, FString& Why) const;
	FString GarageOffWhy(int32 Bay, FName Slot) const;
	void SendHome(int32 Id);
	FString ApplyKit(int32 Peer, const FTorqueShedRequest& R);
	void DropKitOf(int32 Peer);   // someone's left: the stand let go, the extinguisher back in its place
	FString CheckPaintBay(int32 Peer, const FTorqueShedRequest& R) const;
	FString ApplyPaintBay(int32 Peer, const FTorqueShedRequest& R);
	FString CheckCup(int32 Peer, const FTorqueItem& It, FName Finish) const;
	float SprayFromCup(int32 Peer, FTorqueItem& It, int32 Which, float Share = 1.0f);
	float FadeFromCups(int32 Peer, FTorqueItem& It, int32 Pattern, float At, float Dir);
	static float LaySpec(FTorqueItem& It, const TorquePaintMix::FPaintSpec& S);
	// After a change: redraw what changed, save, tell the net layer.
	void RebuildBuild(int32 Bay);
	// What's on a bay (and how it looks), and the loose parts, as text: the host's shed coming in
	// redraws only what changed.
	FString BaySignature(int32 Bay, bool bLooks) const;
	FString LooseSignature() const;
};
