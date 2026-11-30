#include "Shed/TorqueShedTest.h"
#include "Photo/TorqueDrone.h"
#include "Photo/TorquePhotoAlbum.h"
#include "Shed/TorqueAvatar.h"
#include "Shed/TorqueAvatarDemo.h"
#include "Shed/TorqueProfile.h"
#include "Shed/TorqueShedRadio.h"
#include "Shed/TorqueBikeLift.h"
#include "Shed/TorqueBoothHooks.h"
#include "Coop/TorquePlayerController.h"
#include "Coop/TorqueSettings.h"
#include "Coop/TorqueGameState.h"
#include "Coop/TorquePlayerState.h"
#include "GameFramework/GameStateBase.h"

#include "GameFramework/PlayerState.h"
#include "Shed/TorqueBuildSubsystem.h"
#include "Shed/TorqueDynoRoom.h"
#include "Shed/TorqueFlow.h"
#include "Shed/TorqueYard.h"
#include "Shed/TorqueDecalMode.h"
#include "Shed/TorqueDecals.h"
#include "Fit/BikeDecal.h"
#include "Shed/TorqueGeometryMode.h"
#include "Shed/TorqueShedBike.h"
#include "Shed/TorqueShedItems.h"
#include "Shed/TorqueShedLayout.h"
#include "Shed/TorqueShedParts.h"
#include "Shed/TorqueShedPick.h"
#include "Shed/TorqueShedPower.h"
#include "Shed/TorqueWalker.h"
#include "TorqueBikePawn.h"
#include "World/TorqueFerry.h"
#include "World/TorqueTrains.h"   // [trains]
#include "World/TorqueTraffic.h"   // [AI traffic]
#include "World/TorqueRideWorld.h"
#include "World/WorldRide.h"
#include "World/WorldRoute.h"
#include "World/TorqueWorldSubsystem.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/HUD.h"
#include "GameFramework/PlayerController.h"
#include "HAL/PlatformTime.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "UnrealClient.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "UnrealClient.h"

namespace TorqueShedTestImpl
{
// Torque Shed's loop on bay 1's bike, end to end: every tool, the repair bench, the
// wash bay, the workbench, the parts computer, a delivery, fitting and bolting, riding out and back.
const TCHAR* const LoopSteps =
	TEXT("bay:1,restyle:cafe,log,look:bike,shot,look:screen,shot,look:board,shot,look:bench,shot,look:computer,shot,look:monitor,shot,")
	TEXT("place:radio,act,wait:8,radio,shot:ui,act,wait:6,radio,f,radio,")   // the radio: on, retuned, off
	TEXT("tool:wrench,part:exhaust,act,")                    // unbolt the exhaust
	TEXT("tool:hands,part:exhaust,act,")                     // take it off: in your hands
	TEXT("place:repair_0,act,")                              // onto the repair bench
	TEXT("tool:repair,item:exhaust,act,")                    // grind off the rust
	TEXT("tool:hands,item:exhaust,act,")                     // pick it up
	TEXT("floor:-900:100,act,")                              // down in the wash bay
	TEXT("tool:lance,item:exhaust,hold:3,")                  // pressure wash it
	TEXT("tool:hands,item:exhaust,act,place:bench_0,act,")   // onto the workbench
	TEXT("look:computer,f,computer:exhaust:slip_on,shot:ui,computer:paint:tints,shot:ui,computer:close,")   // the computer's page
	TEXT("order:slip_on,order:v2_hartwell_cafe,look:deliveries,shot,item:slip_on,f,item:slip_on,act,")   // order a slip-on (and a frame: a crate), the boxes, unpack it, pick it up
	TEXT("floor:300:700,act,item:slip_on,act,")               // put it down in the yard and pick it up again
	TEXT("part:tank,act,")                                   // fit it to the bike
	TEXT("tool:wrench,part:exhaust,act,log,")                // bolt it up
	TEXT("tool:hands,rideout,wait:10,shot,back,wait:6,log");

// A scratch build that needs fabrication. In Torque Shed (bike_rig part_fit) only a frame, engine,
// tank or fork going onto a bike that already has a frame and an engine can owe jobs, so: order a
// steel backbone frame and set it up in the empty bay 3, finish the rest as the mx's reference bike
// with a 660 triple and no fork (a test shortcut: "finish"), then order an upside-down sport fork
// and fit it (owes "downtubes reshaped to clear the front tyre"), make the job with the grinder and
// welder (fabricate) and ride it out.
const TCHAR* const FabSteps =
	TEXT("bay:3,order:steel_backbone,item:steel_backbone,f,item:steel_backbone,act,")
	TEXT("place:bay_2,act,look:bike,shot,")
	TEXT("finish:mx:engine=triple_660:fork=none,log,")
	TEXT("order:usd_sport,item:usd_sport,f,item:usd_sport,act,")
	TEXT("part:frame,act,log,look:bike,shot,")
	TEXT("tool:repair,fabricate,log,")
	TEXT("tool:wrench,part:fork,act,log,look:bike,shot,look:screen,shot,")   // the fork goes on loose: bolt it up
	TEXT("tool:hands,rideout,wait:10,shot,back,wait:6,log");

// The dyno room, end to end on bay 1's bike: wheel it onto the rig, strap it down at the four posts,
// a run with the cooling fan on and one with it off (heat soaked, down on power), the big screen
// part way through the second run and after it, then the straps undone and the bike wheeled home.
const TCHAR* const DynoSteps =
	TEXT("bay:1,restyle:cafe,tool:hands,wheel:floor,wait:2,bikelog,look:bikenow,shot,wheel:home,wait:2,bikelog,")
	TEXT("wheel:rig,wait:2,bikelog,look:dynoroom,shot,")
	TEXT("strap:0,strap:1,strap:2,strap:3,look:dynoroom,shot,")
	TEXT("fan:on,dynorun,dynolog,look:dyno,shot,")
	TEXT("desk:tab:engine,tune:map:0.25,tune:ignition:0.25,shot:ui,dynorun,dynolog,desk:tab:Tyres & chain,tune:psi_r:1.6,")
	TEXT("desk:tab:Gearing,tune:sprocket_r:48,shot:ui,desk:tab:Suspension,desk:log,desk:tab:Weight,shot:ui,desk:close,")
	TEXT("fan:off,dynorun:mid,look:dyno,shot,dynolog,look:dyno,shot,look:dynoroom,shot,")
	TEXT("strap:0,strap:1,strap:2,strap:3,wheel:home,wait:2,bikelog,log");

// The paint shop's spray bay on bay 1's bike: take the exhaust off, grind its rust off on the
// repair bench (too rusty to paint otherwise), hang it on the first hook and spray it with the gun
// in the booth: grey primer, gloss red, then clear lacquer, a shot after each; then the exhaust back
// on and the gun tried on it there (refused: it runs off the booth's air line) and the rattle can
// (works anywhere; the exhaust's ground back, where the tank's too rusty for paint).
const TCHAR* const BoothSteps =
	TEXT("bay:1,restyle:cafe,tool:wrench,part:exhaust,act,tool:hands,part:exhaust,act,")
	TEXT("place:repair_0,act,tool:repair,item:exhaust,act,tool:hands,item:exhaust,act,")
	TEXT("place:hook_0,act,look:booth,shot,look:boothceiling,shot,")
	TEXT("tool:gun,spray:0:primer,item:exhaust,act,log,look:hook_0,shot,")
	TEXT("spray:0:gloss,item:exhaust,act,look:hook_0,shot,")
	TEXT("spray:0:clear,item:exhaust,act,log,look:hook_0,shot,look:booth,shot,")
	TEXT("paint:hook:1:185,wait:2,look:hook:1,shot,paint:hook:1:138,wait:2,look:hook:1,shot,")
	TEXT("tool:hands,item:exhaust,act,part:tank,act,tool:wrench,part:exhaust,act,")
	TEXT("tool:gun,spray:3:gloss,part:exhaust,act,")
	TEXT("look:bike,shot,log");

// The spray mini game (TorqueSprayJob, TorqueWalkerSpray.cpp) on the exhaust hung in the booth: the
// gun's primer put on in passes all round, then red: one pass (thin, wet, with the scan on it), the
// rest, and lacquer held too far off (dry) and too close (runs), a shot after each.
const TCHAR* const SprayGameSteps =
	TEXT("bay:1,restyle:cafe,tool:wrench,part:exhaust,act,tool:hands,part:exhaust,act,")
	TEXT("place:repair_0,act,tool:repair,item:exhaust,act,tool:hands,item:exhaust,act,")
	TEXT("place:hook_0,act,tool:gun,spray:0:primer,item:exhaust,shot,spraypass:2:80,item:exhaust,shot,")
	TEXT("item:exhaust,spraypass:12:80,item:exhaust,shot,wait:3,item:exhaust,shot,")
	TEXT("spray:0:gloss,item:exhaust,spraypass:1:80,item:exhaust,shot,sprayscan:1,wait:1,shot,sprayscan:0,")
	TEXT("item:exhaust,spraypass:12:80,item:exhaust,shot,wait:3,item:exhaust,shot,")
	TEXT("spray:0:clear,item:exhaust,spraypass:1:170,item:exhaust,shot,item:exhaust,spraypass:3:35,item:exhaust,shot,")
	TEXT("item:exhaust,spraypass:12:80,wait:3,item:exhaust,shot,log");

// The tyre fitting game (TorqueTyreGame, TorqueWalkerTyre.cpp) on the tyre changer: a new 19" wire
// wheel ordered, unpacked and clamped on the changer; a 160 mm tyre refused (too wide for the rim)
// and put down; a 100 mm one worked on a little behind the marker (bead seated well), levered off
// again and worked on right on the marker (perfectly); then off once more and the work button just
// held with the lever left where it starts (badly seated).   [tyre]
const TCHAR* const TyreGameSteps =
	TEXT("tool:hands,order:wire_19_chrome,item:wire_19_chrome,f,item:wire_19_chrome,act,place:changer,act,look:changer,shot,")
	TEXT("order:touring_road,item:touring_road,f,item:touring_road,act,place:changer,tyregame:1,place:bench_0,act,")
	TEXT("order:vintage_ribbed_100,item:vintage_ribbed_100,f,item:vintage_ribbed_100,act,place:changer,tyregame:0.7,tyrelog,look:changer,shot,")
	TEXT("item:wire_19_chrome,act,place:changer,tyregame:1,tyrelog,")
	TEXT("item:wire_19_chrome,act,place:changer,hold:7,tyrelog,look:changer,shot,log");

// The Esc menu and your profile (the pages are put up for the shots: key presses don't reach a
// test run): the pause menu, the Profile page (Settings > Profile) with the jaw and chin moved and the figure taller, its helmet view with the colour picker, then
// the Settings. The face isn't saved, so your own comes back next time.
const TCHAR* const MenuSteps =
	TEXT("menu:pause,wait:1,shot:ui,menu:profile,wait:2,shot:ui,face:jaw:0.8,face:chin:-0.6,face:height:0.8,wait:2,shot:ui,")
	TEXT("face:jaw:0,face:chin:0,face:height:0,menu:profile:helmet,wait:2,shot:ui,menu:settings,wait:1,shot:ui,menu:close");

// The paint mixing bay (paint_bay.gd): at the bench a litre of white with phthalo blue and lemon
// yellow poured in (a green), stirred, a test card, saved as Mix 1 (its card on the swatch wall);
// that card on the bench and mixed again to it as Mix 2; a satin lacquer (10% flattener); a silver with ultramarine
// in the shaker. Then the bay's exhaust (off bay 1's bike, ground back on the repair bench) hung in
// the spray bay and sprayed with Mix 1 from the gun's cup, two coats, then the satin lacquer over it.
// Then a fade from the gun's two cups, picked as [ and ] do: matt black in cup 1, metallic gold in
// cup 2, front to back, medium: the base coat, then cup 2 (beenster, 19 Nov 2026). Then hook 1 wound
// up and down.
const TCHAR* const MixSteps =
	TEXT("bay:1,restyle:cafe,look:paintbay,shot,bench:on,paint:newtin:W,paint:pour:PB:40,paint:pour:LY:12,paintlog,shot:ui,look:mixbench,shot,")
	TEXT("paint:stir:1,paint:test,paint:save,paintlog,look:swatches,shot,look:teststand,shot,")
	TEXT("bench:on,paint:recipe:0,paint:newtin:W,paint:pour:PB:38,paint:pour:LY:13,paint:stir:1,paint:save,paintlog,")
	TEXT("paint:newtin:L,paint:pour:FL:100,paint:stir:1,paint:save:Satin clear,")
	TEXT("paint:newtin:S,paint:pour:UB:20,paint:shake,wait:22,paintlog,paint:save,bench:off,paintlog,look:mixbench,shot,")
	TEXT("bench:on,paint:newtin:C,paint:pour:CR:30,paint:stir:1,paint:save:Candy red,paint:newtin:W,paint:pour:PW:20,paint:pour:XP:12,paint:stir:1,paint:save,paintlog,bench:off,")   // the effects rack
	TEXT("tool:wrench,part:exhaust,act,tool:hands,part:exhaust,act,place:repair_0,act,tool:repair,item:exhaust,act,")
	TEXT("tool:hands,item:exhaust,act,place:hook_0,act,")
	TEXT("paint:take:0,paint:cup,paint:put:0,paintlog,tool:gun,spray:0:cup,item:exhaust,act,item:exhaust,act,log,look:hook_0,shot,")
	TEXT("tool:hands,paint:take:2,paint:cup,paint:put:2,tool:gun,spray:0:cup,item:exhaust,act,log,paintlog,look:hook_0,shot,")
	TEXT("tool:hands,paint:pick:1:6:matte,paint:pick:2:#C9A23A:metallic,paintlog,")   // the fade: matt black in cup 1, metallic gold in cup 2 ([ and ])
	TEXT("tool:gun,spray:6:fade,item:exhaust,act,item:exhaust,act,log,look:hook_0,shot,")
	TEXT("tool:hands,paint:hook:1:200,look:hook:1,shot,paint:hook:1:90,look:hook:1,shot,paint:hook:1:138,log");

// The bike lifts on bay 1's bike: its post, raised (the bike rides up), wheeling it off refused,
// a part off it standing (no crouching), lowered, wheeled out, onto the wash bay's lift and up on
// that, down and home.
const TCHAR* const LiftSteps =
	TEXT("bay:1,restyle:cafe,tool:hands,lifts,look:lift_0,shot,place:lift_0,f,wait:4,lifts,look:bike,shot,")
	TEXT("wheel:floor,lifts,tool:wrench,part:exhaust,act,log,")
	TEXT("place:lift_0,f,wait:4,lifts,tool:hands,wheel:floor,wait:2,bikelog,wheel:wash,wait:2,bikelog,")
	TEXT("place:lift_wash,f,wait:5,lifts,look:washbay,shot,place:lift_wash,f,wait:5,lifts,wheel:home,wait:2,bikelog,lifts,log");

// The wash game: bay 1's bike wheeled into the wash bay, the lance held on its tank and its engine (the
// muck coming off where the jet goes, the shed told), the scan on and off, the bike raised on the
// wash lift and its underside washed crouched, then home. The bike's shot in its bay first: it should
// look the same arriving in the wash bay.   [wash]
const TCHAR* const WashGameSteps =
	TEXT("bay:1,tool:hands,look:bike,shot,wheel:wash,wait:2,bikelog,tool:lance,look:washbay,shot,washstate,")
	TEXT("part:tank,hold:3,washstate,shot,washscan:1,wait:1,shot,washscan:0,part:engine,hold:3,washstate,shot,washpass:1:60,shot,washpass:1:60,look:washbay,shot,log,")
	TEXT("tool:hands,place:lift_wash,f,wait:5,lifts,tool:lance,crouch:1,part:engine,hold:3,washstate,washpass:1:60,shot,crouch:0,look:washbay,shot,")
	TEXT("tool:hands,place:lift_wash,f,wait:5,wheel:home,wait:2,bikelog,log");

// Scrapping a bike: bay 2's project bike, its screen on, right mouse held on its frame, the bike
// and its parts gone and the screen blank.
const TCHAR* const ScrapSteps =
	TEXT("bay:2,tool:hands,log,look:screen,shot,part:frame,act:alt,log,wait:2,look:screen,shot,look:bike,shot");

// Geometry mode on a catalogue bike: a V2 cafe frame set up in the empty bay 3 and finished as a cafe
// racer (a test shortcut), a rig handle slid, the bars up 2 cm and the seat back 1 cm, saved; then
// the shed saved, forgotten and loaded back, the map opened again, and the fit checked on the bike.
const TCHAR* const GeoSteps =
	TEXT("bay:3,order:v2_hartwell_cafe,item:v2_hartwell_cafe,f,item:v2_hartwell_cafe,act,")
	TEXT("place:bay_2,act,finish:cafe,log,look:bike,shot,")
	TEXT("geo:open,wait:3,geo:rig:tank_up:12,wait:3,geo:move:handlebars:0:2:0,geo:move:saddle:0:0:1,")
	TEXT("geo:select:handlebars,shot:ui,geo:save,wait:3,shot:ui,geo:exit,look:bike,shot,geo:check,")
	TEXT("georeload,wait:8,log,geo:check,look:bike,shot");

// The same on bay 1's project bike (remade as a cafe racer first, so every run's the same bike), then
// ridden out: Buttertubs shows the fit.
const TCHAR* const GeoTwinSteps =
	TEXT("bay:1,restyle:cafe,log,look:bike,shot,geo:open,wait:3,geo:move:handlebars:0:2:0,geo:move:saddle:0:0:1,")
	TEXT("geo:select:handlebars,shot:ui,geo:save,wait:3,geo:exit,look:bike,shot,geo:check,")
	TEXT("tool:hands,rideout,wait:10,shot,back,wait:6,geo:check");

// A scratch-built bike ridden: a V2 cafe frame set up in the empty bay 3 and finished as a cafe
// racer (a test shortcut), ridden out on its own physics; its spec logged at the start, then the
// robot rider (-TorqueAutoRide's) takes it 10 s down the road, logged again (speed, gear, the
// wheels' spin, the bars' turn, the suspension), and back to the shed.
const TCHAR* const RideSteps =
	TEXT("bay:3,order:v2_hartwell_cafe,item:v2_hartwell_cafe,f,item:v2_hartwell_cafe,act,")
	TEXT("place:bay_2,act,finish:cafe,log,look:bike,shot,")
	TEXT("tool:hands,rideout,wait:6,ridelog,robot:on,wait:10,ridelog,shot,robot:off,back,wait:6,log");

// The rider sat on four styles in turn, one bay: the scratch bike above made a cafe racer, then
// remade as a chopper, a sport bike and an MX bike (a test shortcut), each ridden out, logged at
// the start and after 10 s of the robot riding (spec, groups, the rider's seat, pegs, grips and
// pose), a shot of it on the road and one side on from its right, and back.
#define TORQUE_RIDE_STYLE(S) TEXT("restyle:") TEXT(S) TEXT(",log,look:bike,shot,tool:hands,rideout,wait:6,ridelog,shot,robot:on,wait:10,ridelog,shot,") \
	TEXT("camera:3:90:450:60,wait:1,shot,camera:0,robot:off,back,wait:6,")
const TCHAR* const RidesSteps =
	TEXT("bay:3,order:v2_hartwell_cafe,item:v2_hartwell_cafe,f,item:v2_hartwell_cafe,act,place:bay_2,act,finish:cafe,")
	TORQUE_RIDE_STYLE("cafe") TORQUE_RIDE_STYLE("chopper") TORQUE_RIDE_STYLE("sport") TORQUE_RIDE_STYLE("mx")
	TEXT("log");
#undef TORQUE_RIDE_STYLE

// Physics stage 4: every style's reference bike (the scratch bike above remade as each), ridden out
// and measured as SimTest/realism_test measures it: a launch, a stop from 60 on the level test pad
// and a full-lean bend at 45, each logged; then back.
#define TORQUE_PHYSICS_STYLE(S) TEXT("restyle:") TEXT(S) TEXT(",tool:hands,rideout,wait:6,ridelog,launch,brakestop:60:flat,lean:max,back,wait:6,")
const TCHAR* const PhysicsSteps =
	TEXT("bay:3,order:v2_hartwell_cafe,item:v2_hartwell_cafe,f,item:v2_hartwell_cafe,act,place:bay_2,act,finish:cafe,")
	// [bikes v2] the eight families that have V2 bikes (the old bike types are retired): each style's lead V2 bike
	TORQUE_PHYSICS_STYLE("classic") TORQUE_PHYSICS_STYLE("cafe") TORQUE_PHYSICS_STYLE("naked") TORQUE_PHYSICS_STYLE("sport")
	TORQUE_PHYSICS_STYLE("chopper") TORQUE_PHYSICS_STYLE("cruiser") TORQUE_PHYSICS_STYLE("adventure") TORQUE_PHYSICS_STYLE("mx")
	TEXT("log");
#undef TORQUE_PHYSICS_STYLE

// [tests off Buttertubs] The same on Ride UK (beenster, Nov 15: the Buttertubs level is to be retired):
// each style's reference bike ridden out onto the real road from Hawes to Thwaite over the Buttertubs
// Pass (planned once, from what is kept on disk with -TorqueWorldOffline), the launch, the stop from 60
// and the full-lean bend on the level test pad laid at the ride's straightest stretch (so measured as
// the old test area's were), then the climb up the pass's steepest 300 m on the real road; then back.
#define TORQUE_PHYSICS_UK_STYLE(S) TEXT("restyle:") TEXT(S) TEXT(",tool:hands,rideuk:buttertubs,wait:6,ridelog,launch,brakestop:60:flat,lean:max,climb,back,wait:6,")
const TCHAR* const PhysicsUkSteps =
	TEXT("bay:3,order:v2_hartwell_cafe,item:v2_hartwell_cafe,f,item:v2_hartwell_cafe,act,place:bay_2,act,finish:cafe,")
	// [bikes v2] the eight families that have V2 bikes (the old bike types are retired): each style's lead V2 bike
	TORQUE_PHYSICS_UK_STYLE("classic") TORQUE_PHYSICS_UK_STYLE("cafe") TORQUE_PHYSICS_UK_STYLE("naked") TORQUE_PHYSICS_UK_STYLE("sport")
	TORQUE_PHYSICS_UK_STYLE("chopper") TORQUE_PHYSICS_UK_STYLE("cruiser") TORQUE_PHYSICS_UK_STYLE("adventure") TORQUE_PHYSICS_UK_STYLE("mx")
	TEXT("log");
#undef TORQUE_PHYSICS_UK_STYLE

// [rider pose] The MetaHuman sat on every style's reference bike (the scratch bike above remade as
// each), the robot riding it down the road, pictured side on from its right, from the front on the
// left and from behind on the right, first as the pose was before the fit per bike
// (riderpose:old) and then fitted (riderpose:new), the same moment of the same ride, logged both
// ways. The pictures go to Saved/Screenshots/RiderPose as <style>_<old|new>_<side|front|rear>.png.
#define TORQUE_RIDER_VIEWS(S, W) TEXT("riderpose:") TEXT(W) TEXT(",wait:1,hud:off,") \
	TEXT("camera:3:90:520:40:20,wait:1,shot:as:") TEXT(S) TEXT("_") TEXT(W) TEXT("_side,") \
	TEXT("camera:3:-40:480:40:40,wait:1,shot:as:") TEXT(S) TEXT("_") TEXT(W) TEXT("_front,") \
	TEXT("camera:3:150:480:40:60,wait:1,shot:as:") TEXT(S) TEXT("_") TEXT(W) TEXT("_rear,hud:on,ridelog,")
#define TORQUE_RIDER_STYLE(S) TEXT("restyle:") TEXT(S) TEXT(",tool:hands,rideout,wait:6,robot:on,wait:8,") \
	TORQUE_RIDER_VIEWS(S, "old") TORQUE_RIDER_VIEWS(S, "new") TEXT("camera:0,robot:off,back,wait:6,")
const TCHAR* const RiderPoseSteps =
	TEXT("bay:3,order:v2_hartwell_cafe,item:v2_hartwell_cafe,f,item:v2_hartwell_cafe,act,place:bay_2,act,finish:cafe,")
	// [bikes v2] the eight families that have V2 bikes (the old bike types are retired): each style's lead V2 bike
	TORQUE_RIDER_STYLE("classic") TORQUE_RIDER_STYLE("cafe") TORQUE_RIDER_STYLE("naked") TORQUE_RIDER_STYLE("sport")
	TORQUE_RIDER_STYLE("chopper") TORQUE_RIDER_STYLE("cruiser") TORQUE_RIDER_STYLE("adventure") TORQUE_RIDER_STYLE("mx")
	TEXT("riderpose:new,log");
#undef TORQUE_RIDER_STYLE
#undef TORQUE_RIDER_VIEWS

// The movable kit: the yard's test area, a cone looked at, taken hold of, turned both ways, carried
// and put down; a ramp ordered from the Shed aisle into the drop-off and a stool into the shed's;
// the shed saved and the kit logged.
// [fluids] The pump and the cans: the bike wheeled up to the pump and filled, an oil bottle carried
// and sloshed, oil poured in and drained into the pan, the chain lubed, the levels on the bay TV.
const TCHAR* const FluidSteps =
	TEXT("fluid:log,look:pump,shot,wheel:pump,pump:burn:8,pump:lift,pump:state,pump:fill:20,pump:state,shot,pump:hang,pump:state,wheel:home,")
	TEXT("fluid:carry:drain_pan,crouch:1,part:chain,act,fluid:log,crouch:0,fluid:drop,")
	TEXT("fluid:carry:oil,fluid:slosh,fluid:slosh:3,wait:0.4,fluid:slosh,shot,wait:4,fluid:slosh,part:chain,act,fluid:log,fluid:drop,")
	TEXT("fluid:carry:bleed_bottle,part:front_wheel,act,fluid:log,fluid:drop,")
	TEXT("fluid:carry:brake,part:fork,act,fluid:log,fluid:drop,")
	TEXT("fluid:set:lube:0.3,fluid:carry:chain_lube,crouch:1,part:chain,act,crouch:0,fluid:log,fluid:drop,")
	TEXT("fluid:set:petrol:0.2,fluid:set:oil:0.5,look:screen,shot,fluid:log");

// [washride] Ridden from the yard into the wash bay (beenster, Nov 10): out of the door onto the pad,
// put by the test area's west end, then at the wash bay's mouth facing in, on its lift's ramp and on
// its platform (each logs the ground under the wheels: the lift's parts while it's down), off the bike
// (parked onto the wash lift), washed there with the lance, back on (turned round at the bay's mouth)
// and walked back in.
const TCHAR* const WashRideSteps =
	TEXT("yard,wait:3,ridepos,ridepos:3000:6000:180,wait:1,ridepos:-930:700:-90,wait:1,shot,ridepos:-930:420:-90,wait:1,ridepos,")
	TEXT("ridepos:-930:255:-90,wait:1,ridepos,ridepos:-930:120:-90,wait:2,ridepos,shot,yardoff,wait:2,log,look:washbay,shot,")
	TEXT("tool:lance,part:tank,hold:3,washstate,tool:hands,part:tank,f,wait:3,ridepos,shot,walkin,wait:2,log");

const TCHAR* const KitSteps =
	TEXT("furn:log,look:testarea,shot,look:dropoff,shot,furn:look:cone,furn:grab,furn:turn:15,furn:turn:-30,furn:walk:20500:6200,furn:drop,")
	TEXT("furn:look:cone,shot,furn:order:ramp_medium,look:dropoff,shot,furn:look:ramp_medium,furn:grab,furn:walk:21000:9500,furn:drop,")
	TEXT("furn:order:seat_stool,look:kitdrop,shot,furn:look:seat_stool,furn:grab,furn:drop,")
	TEXT("furn:look:seat_chair,furn:sit,shot,furn:stand,furn:look:seat_stool,furn:sit,shot,furn:stand,")
	TEXT("furn:look:shelf_standard,furn:label:Engine:spares,shot,")
	// A bought TV (beenster, Nov 10: "purchased TV should act like the others"): delivered, then its channels.
	TEXT("furn:order:tv_120,look:kitdrop,shot,furn:look:tv_120,furn:channel,shot,furn:channel,furn:channel,shot,")
	// The walkway past the workbench's end to the storage room (beenster, Nov 10): from the middle of the
	// shed, between the bench's end and bay 1's bike, along the west wall and through the door.
	TEXT("floor:-300:0,walkto:-500:-160:-590:-220:-600:-420:-760:-450,shot,furn:log");

// The look outline must draw (beenster, Nov 10: "I dont want any regression with this"): bike parts
// looked at from beside the bike, the screen read with the line and without it each time. Any
// "OUTLINE CHECK FAILED" line fails the build: don't promote it. Run alone with
// -TorqueShedAction=outline (it quits after), or the steps folded into a round's smoke.
const TCHAR* const OutlineSteps =
	TEXT("bay:1,restyle:cafe,tool:hands,part:tank,wait:2,outlinecheck,shot:ui,part:exhaust,wait:2,outlinecheck,")
	TEXT("part:front_wheel,wait:2,outlinecheck,outlinecheck:summary");

// [radio flip] The shed radio clicked quickly through its stations (build 134 froze beenster's PC
// doing that: the engine's media player blocked the game thread as a station closed mid-start). The
// radio now decodes its own stream; this wants no stalled frame and the last station on air. Any
// "RADIO CHECK FAILED" line fails the build. Run alone with -TorqueShedAction=radioflip.
const TCHAR* const RadioFlipSteps = TEXT("radio,radio:flip:30,wait:10,radio,radio:check");

// The look outline's orange (M_ShedOutline Color / DarkColor, after tonemapping) over anything.
bool Orange(const FColor& C)
{
	return C.R >= 150 && (int32)C.R - (int32)C.B >= 80 && (int32)C.R - (int32)C.G >= 40;
}

FVector Flat(const FVector& V) { return FVector(V.X, V.Y, 0.0); }

// Away from a point towards the middle of the shed: where to stand to look at it.
FVector TowardsMiddle(const FVector& At) { return Flat(FVector(0.0, 120.0, 0.0) - At).GetSafeNormal(); }
} // namespace TorqueShedTestImpl

namespace TSTI = TorqueShedTestImpl;

void UTorqueShedTest::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);
	FString Spec;
	if (!FParse::Value(FCommandLine::Get(), TEXT("TorqueShedAction="), Spec, false)) return;
	// "loop", "fab", "dyno" and "booth" stand for their steps anywhere in the list; alone, they quit at the end.
	TArray<FString> Given;
	Spec.ParseIntoArray(Given, TEXT(","), true);
	for (const FString& G : Given)
	{
		const FString T = G.TrimStartAndEnd();
		TArray<FString> Preset;
		if (T == TEXT("loop")) FString(TSTI::LoopSteps).ParseIntoArray(Preset, TEXT(","), true);
		else if (T == TEXT("fab")) FString(TSTI::FabSteps).ParseIntoArray(Preset, TEXT(","), true);
		else if (T == TEXT("dyno")) FString(TSTI::DynoSteps).ParseIntoArray(Preset, TEXT(","), true);
		else if (T == TEXT("booth")) FString(TSTI::BoothSteps).ParseIntoArray(Preset, TEXT(","), true);
		else if (T == TEXT("spraygame")) FString(TSTI::SprayGameSteps).ParseIntoArray(Preset, TEXT(","), true);
		else if (T == TEXT("tyregame")) FString(TSTI::TyreGameSteps).ParseIntoArray(Preset, TEXT(","), true);   // [tyre]
		else if (T == TEXT("mix")) FString(TSTI::MixSteps).ParseIntoArray(Preset, TEXT(","), true);
		else if (T == TEXT("lift")) FString(TSTI::LiftSteps).ParseIntoArray(Preset, TEXT(","), true);
		else if (T == TEXT("scrap")) FString(TSTI::ScrapSteps).ParseIntoArray(Preset, TEXT(","), true);
		else if (T == TEXT("washgame")) FString(TSTI::WashGameSteps).ParseIntoArray(Preset, TEXT(","), true);   // [wash]
		else if (T == TEXT("menus")) FString(TSTI::MenuSteps).ParseIntoArray(Preset, TEXT(","), true);
		else if (T == TEXT("geo")) FString(TSTI::GeoSteps).ParseIntoArray(Preset, TEXT(","), true);
		else if (T == TEXT("geotwin")) FString(TSTI::GeoTwinSteps).ParseIntoArray(Preset, TEXT(","), true);
		else if (T == TEXT("ride")) FString(TSTI::RideSteps).ParseIntoArray(Preset, TEXT(","), true);
		else if (T == TEXT("rides")) FString(TSTI::RidesSteps).ParseIntoArray(Preset, TEXT(","), true);
		else if (T == TEXT("riderposes")) FString(TSTI::RiderPoseSteps).ParseIntoArray(Preset, TEXT(","), true);   // [rider pose]
		else if (T == TEXT("fluids")) FString(TSTI::FluidSteps).ParseIntoArray(Preset, TEXT(","), true);   // [fluids]
		else if (T == TEXT("kit")) FString(TSTI::KitSteps).ParseIntoArray(Preset, TEXT(","), true);
		else if (T == TEXT("washride")) FString(TSTI::WashRideSteps).ParseIntoArray(Preset, TEXT(","), true);   // [washride]
		else if (T == TEXT("outline")) FString(TSTI::OutlineSteps).ParseIntoArray(Preset, TEXT(","), true);   // [outline test]
		else if (T == TEXT("radioflip")) FString(TSTI::RadioFlipSteps).ParseIntoArray(Preset, TEXT(","), true);   // [radio flip]
		else if (T == TEXT("physics")) FString(TSTI::PhysicsSteps).ParseIntoArray(Preset, TEXT(","), true);
		else if (T == TEXT("physicsuk")) FString(TSTI::PhysicsUkSteps).ParseIntoArray(Preset, TEXT(","), true);   // [tests off Buttertubs]
		else Preset.Add(T);
		Steps.Append(Preset);
	}
	if (Given.Num() == 1 && Steps.Num() > 1) Steps.Add(TEXT("quit"));
	Spec = FString::Join(Steps, TEXT(","));
	UE_LOG(LogTemp, Log, TEXT("Torque test: %d shed steps: %s"), Steps.Num(), *Spec);
	Ticker = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateUObject(this, &UTorqueShedTest::Step), 0.0f);
}

void UTorqueShedTest::Deinitialize()
{
	if (Ticker.IsValid()) FTSTicker::GetCoreTicker().RemoveTicker(Ticker);
	Super::Deinitialize();
}

ATorqueWalker* UTorqueShedTest::Walker() const
{
	UWorld* World = GetGameInstance() ? GetGameInstance()->GetWorld() : nullptr;
	APlayerController* PC = World ? World->GetFirstPlayerController() : nullptr;
	return PC ? Cast<ATorqueWalker>(PC->GetPawn()) : nullptr;
}

void UTorqueShedTest::LogBuild(const TCHAR* Where) const
{
	const UTorqueBuildSubsystem* B = GetGameInstance() ? GetGameInstance()->GetSubsystem<UTorqueBuildSubsystem>() : nullptr;
	if (!B)
	{
		UE_LOG(LogTemp, Log, TEXT("Torque test: %s, no shed"), Where);
		return;
	}
	UE_LOG(LogTemp, Log, TEXT("Torque test: %s, the shed:"), Where);
	for (int32 Bay = 0; Bay < B->NumBikes(); ++Bay)
	{
		if (!B->Exists(Bay))
		{
			UE_LOG(LogTemp, Log, TEXT("Torque test:   bay %d empty"), Bay + 1);
			continue;
		}
		const FTorqueShedBike& Bike = B->Bike(Bay);
		FString Text;
		for (const TPair<FName, int32>& KV : Bike.Slots)
		{
			if (KV.Value == 0) continue;
			const FTorqueItem* It = B->Item(KV.Value);
			Text += FString::Printf(TEXT(" %s=%s%s"), *KV.Key.ToString(), It ? *It->Part.ToString() : TEXT("?"), B->IsBolted(Bay, KV.Key, 0) ? TEXT("") : TEXT("(loose)"));   // (as the game reads it: a rigid chopper's hidden shock is held)
		}
		const TArray<FName> Missing = B->MissingSlots(Bay);
		FString MissingText;
		for (const FName& S : Missing) MissingText += TEXT(" ") + S.ToString();
		UE_LOG(LogTemp, Log, TEXT("Torque test:   bay %d %s%s%s:%s%s"), Bay + 1, *Bike.Name, Bay == B->MyBike() ? TEXT(", mine") : TEXT(""),
			B->IsComplete(Bay) ? TEXT(", ready to ride") : TEXT(""), *Text, Missing.Num() ? *(TEXT("   missing:") + MissingText) : TEXT(""));
	}
	FString Loose;
	for (const TPair<int32, FTorqueItem>& KV : B->AllItems())
	{
		const FTorqueItem& It = KV.Value;
		if (It.At == ETorqueAt::Bike || It.At == ETorqueAt::Engine || It.At == ETorqueAt::Wheel) continue;
		const FString At = It.At == ETorqueAt::Held ? FString(TEXT("held")) : (It.At == ETorqueAt::Spot ? It.Spot.ToString() : FString(TEXT("floor")));
		Loose += FString::Printf(TEXT(" %d:%s@%s%s(rust %.0f%% dirt %.0f%%%s)"), It.Id, *It.Part.ToString(), *At, It.bBoxed ? TEXT(",boxed") : TEXT(""),
			100.0f * It.Rust, 100.0f * It.Dirt, It.Finish.IsNone() ? TEXT("") : *FString::Printf(TEXT(" %s"), *It.Finish.ToString()));
		const FString Job = B->PaintJobText(It);   // the paint job, primer and coat, once it's been sprayed
		if (!Job.IsEmpty()) Loose += TEXT(" [") + Job + TEXT("]");
	}
	UE_LOG(LogTemp, Log, TEXT("Torque test:   loose:%s"), Loose.IsEmpty() ? TEXT(" none") : *Loose);
}

bool UTorqueShedTest::Step(float Dt)
{
	UWorld* World = GetGameInstance() ? GetGameInstance()->GetWorld() : nullptr;
	if (!World || !World->HasBegunPlay()) return true;
	if (SeenWorld.Get() != World)
	{
		// A new map: let it settle (the bikes and parts draw at BeginPlay, the camera exposes).
		SeenWorld = World;
		Wait = FMath::Max(Wait, 4.0);
		LogBuild(*FString::Printf(TEXT("in %s"), *World->GetMapName()));
	}
	Wait -= Dt;
	StepGame += Dt;
	++StepFrames;
	if (FlipLastReal > 0.0)
	{
		// [radio flip] Each frame's real length while the dial's clicked through, and the next click.
		const double RealAt = FPlatformTime::Seconds();
		FlipWorst = FMath::Max(FlipWorst, RealAt - FlipLastReal);
		FlipLastReal = RealAt;
		if (FlipLeft > 0)
		{
			if (RealAt >= FlipNextAt)
			{
				UTorqueBuildSubsystem* FB = UTorqueBuildSubsystem::Of(World);
				FTorqueShedRequest Q;
				Q.Kind = ETorqueShedAct::Radio;
				Q.Item = 1;
				FlipStation = (FlipStation + 1) % FMath::Max(1, TorqueShedRadio::Stations().Num());
				Q.Colour = FlipStation;
				FString WhyNot;
				if (FB && FB->Request(Q, WhyNot)) ++FlipClicks;
				--FlipLeft;
				// Mostly quick clicks; every third a pause long enough for it to connect, so streams
				// are dropped as they start too (where build 134 froze).
				FlipNextAt = RealAt + (FlipLeft % 3 == 0 ? 0.9 : 0.12);
			}
			Wait = FMath::Max(Wait, 0.05);
		}
		else if (Wait <= 0.0)
		{
			UE_LOG(LogTemp, Log, TEXT("Torque test: radio flip: %d station changes, the longest frame %.0f ms"), FlipClicks, 1000.0 * FlipWorst);
			FlipLastReal = 0.0;
		}
	}
	if (Wait > 0.0) return true;
	// The last step and the wait after it: real time against game time (the hub's run timed out
	// once with every step fine: this says where the time went).
	const double RealNow = FPlatformTime::Seconds();
	if (RunRealAt == 0.0) RunRealAt = RealNow;
	if (!StepWas.IsEmpty())
	{
		const double Real = RealNow - StepRealAt;
		if (Real > StepGame + 3.0)
		{
			UE_LOG(LogTemp, Warning, TEXT("Torque test: slow step: '%s' took %.1f s real, %.1f s game, %d frames (%.0f fps)"), *StepWas, Real, StepGame, StepFrames,
				StepFrames / FMath::Max(Real, 0.001));
		}
		SlowSteps.Add(TPair<double, FString>(Real, StepWas));
	}
	StepRealAt = RealNow;
	StepGame = 0.0;
	StepFrames = 0;
	StepWas.Reset();
	// The run's time and its slowest steps: at the end, or before a "quit" ends it (a preset run alone).
	const bool bEnd = Next >= Steps.Num();
	if (bEnd || Steps[Next].TrimStartAndEnd() == TEXT("quit"))
	{
		SlowSteps.Sort([](const TPair<double, FString>& X, const TPair<double, FString>& Y) { return X.Key > Y.Key; });
		FString Slowest;
		for (int32 I = 0; I < SlowSteps.Num() && I < 5; ++I)
			Slowest += FString::Printf(TEXT("%s'%s' %.1f s"), I == 0 ? TEXT("") : TEXT(", "), *SlowSteps[I].Value, SlowSteps[I].Key);
		UE_LOG(LogTemp, Log, TEXT("Torque test: all shed steps done in %.0f s real; slowest: %s"), RealNow - RunRealAt, *Slowest);
	}
	if (bEnd) return false;   // stop ticking
	const FString S = Steps[Next].TrimStartAndEnd();
	StepWas = S;
	Wait = 2.0;
	if (RunStep(S)) ++Next;
	else Wait = 1.0;   // not ready (no walker yet): try again in a second, but not for ever
	return true;
}

bool UTorqueShedTest::RunStep(const FString& S)
{
	TArray<FString> P;
	S.ParseIntoArray(P, TEXT(":"), true);
	if (P.Num() == 0) return true;
	UWorld* World = GetGameInstance()->GetWorld();
	const FString& Verb = P[0];
	// What's in hand is hidden from look: until the next step that isn't a shot or a wait, so a
	// stand-back shot shows the bike, not the part held up in front of the camera.
	if (Verb != TEXT("shot") && Verb != TEXT("wait"))
		for (TActorIterator<ATorqueShedItems> It(World); It; ++It) It->bHideHeld = Verb == TEXT("look");
	auto Said = [&S](const FString& What) { UE_LOG(LogTemp, Log, TEXT("Torque test: %s: %s"), *S, *What); };
	auto Warn = [&S](const FString& What) { UE_LOG(LogTemp, Warning, TEXT("Torque test: %s: %s"), *S, *What); };

	if (Verb == TEXT("wait")) { Wait = P.Num() > 1 ? FCString::Atod(*P[1]) : 2.0; Said(FString::Printf(TEXT("%.1f s"), Wait)); return true; }
	if (Verb == TEXT("quit"))
	{
		Said(TEXT("quitting"));
		if (APlayerController* PC = World->GetFirstPlayerController()) PC->ConsoleCommand(TEXT("quit"));
		return true;
	}
	if (Verb == TEXT("set") || Verb == TEXT("key"))
	{
		// [settings] "set:FIELD:VALUE" (set:fov:100, set:timeofday:19.5, set:telemetry:on, set:units:metric)
		// changes a setting for the run; "key:F3" is the telemetry key (keys don't reach a test run).
		ATorquePlayerController* PC = Cast<ATorquePlayerController>(World->GetFirstPlayerController());
		if (!PC) { Warn(TEXT("no player controller")); return true; }
		if (Verb == TEXT("key"))
		{
			if (P.Num() > 1 && P[1].Equals(TEXT("F3"), ESearchCase::IgnoreCase))
				Said(PC->TestSet(TEXT("telemetry"), FTorqueSettings::Get().bTelemetry ? TEXT("off") : TEXT("on")));
			else Warn(TEXT("key what? key:F3"));
		}
		else if (P.Num() >= 3) Said(PC->TestSet(P[1], P[2].ToLower()));
		else Warn(TEXT("set what? set:fov:100, set:timeofday:19.5, set:telemetry:on"));
		return true;
	}
	if (Verb == TEXT("weatherhere"))
	{
		// [weather] the weather where the camera is (the live grid made local), every number.
		const ATorqueGameState* GS = World->GetGameState<ATorqueGameState>();
		if (GS) Said(GS->WeatherHereText());
		else Warn(TEXT("no game state"));
		return true;
	}
	if (Verb == TEXT("menu") || Verb == TEXT("face"))
	{
		// The Esc menu's pages for a screenshot (key presses don't reach the game in a test run):
		// "menu:pause", "menu:profile", "menu:settings", "menu:close"; "face:SLIDER:V" sets a face
		// slider on your profile (its name's first word: jaw, chin, nose, ...; or height, avatar).
		ATorquePlayerController* PC = Cast<ATorquePlayerController>(World->GetFirstPlayerController());
		if (!PC) { Warn(TEXT("no player controller")); return true; }
		if (Verb == TEXT("menu")) Said(PC->TestMenu(P.Num() > 2 ? (P[1] + TEXT(":") + P[2]).ToLower() : P.Num() > 1 ? P[1].ToLower() : FString(TEXT("pause"))));
		else if (P.Num() >= 3) Said(PC->TestFace(P[1].ToLower(), FCString::Atof(*P[2])));
		else Warn(TEXT("face what? face:jaw:0.8, face:height:-0.5, face:avatar:2"));
		return true;
	}
	if (Verb == TEXT("limit"))
	{
		// [OSM stage 1] "limit:40" (20..70), "limit:nsl" (the national limit), "limit:road" (the road's
		// own again): the speed limit sign on a Ride UK ride's HUD, for a picture of each.
		const FString What = P.Num() > 1 ? P[1].ToLower() : FString(TEXT("road"));
		ATorqueRideWorld::TestLimit = What == TEXT("nsl") ? -1 : What == TEXT("road") ? INDEX_NONE : FMath::Clamp(FCString::Atoi(*What), 10, 130);
		Said(TEXT("limit sign: ") + What);
		return true;
	}
	if (Verb == TEXT("hud"))
	{
		// [rider pose] "hud:off" / "hud:on": the riding HUD and its text hidden for clean pictures.
		const bool bOn = P.Num() < 2 || P[1] != TEXT("off");
		if (APlayerController* HudPC = World->GetFirstPlayerController())
			if (AHUD* Hud = HudPC->GetHUD()) Hud->bShowHUD = bOn;
		Said(bOn ? TEXT("HUD on") : TEXT("HUD off"));
		return true;
	}
	if (Verb == TEXT("shot"))
	{
		// "shot:ui": the viewport as the player sees it, HUD and menus included (HighResShot
		// leaves them out).
		// "shot:as:<name>": the same, saved as Saved/Screenshots/RiderPose/<name>.png.   [rider pose]
		if (P.Num() > 2 && P[1] == TEXT("as"))
		{
			const FString File = FPaths::ConvertRelativePathToFull(FPaths::ScreenShotDir() / TEXT("RiderPose") / (P[2] + TEXT(".png")));
			Said(TEXT("screenshot ") + File);
			if (APlayerController* PC = World->GetFirstPlayerController()) PC->ConsoleCommand(FString::Printf(TEXT("HighResShot 1 filename=\"%s\""), *File));
			return true;
		}
		if (P.Num() > 1 && P[1] == TEXT("ui"))
		{
			Said(TEXT("screenshot with the HUD (Saved/Screenshots)"));
			FScreenshotRequest::RequestScreenshot(FString(), true, true);
		}
		else
		{
			Said(TEXT("screenshot (Saved/Screenshots)"));
			if (APlayerController* PC = World->GetFirstPlayerController()) PC->ConsoleCommand(TEXT("HighResShot 1"));
		}
		return true;
	}
	if (Verb == TEXT("log")) { LogBuild(*S); return true; }
	// [rider pose] riderpose:old|new: the MetaHuman rider sat as before the fit per bike, or fitted.
	if (Verb == TEXT("riderpose"))
	{
		FTorqueAvatar::bOldRidePose = P.Num() > 1 && P[1].ToLower() == TEXT("old");
		Said(FTorqueAvatar::bOldRidePose ? TEXT("rider posed as before the fit per bike") : TEXT("rider fitted to each bike"));
		return true;
	}
	if (Verb == TEXT("bay") && P.Num() >= 2)
	{
		TestBay = FMath::Clamp(FCString::Atoi(*P[1]) - 1, 0, UTorqueBuildSubsystem::Bays - 1);
		Said(FString::Printf(TEXT("working on bay %d"), TestBay + 1));
		return true;
	}
	if (Verb == TEXT("yardoff"))
	{
		// [washride] On a bike in the shed's yard, stopped: F, off it, parked where it stands (onto a lift
		// it's over) and on foot beside it, as the key does (TorqueYard::GetOff; foot:off is the road's).
		APlayerController* PC = World->GetFirstPlayerController();
		const ATorqueBikePawn* YardBike = PC ? Cast<ATorqueBikePawn>(PC->GetPawn()) : nullptr;
		if (!YardBike || !YardBike->InYard()) { Warn(TEXT("yardoff: not riding in the yard")); return true; }
		TorqueYard::GetOff(PC);
		Said(TEXT("off the bike, parked where it stands"));
		return true;
	}
	if (Verb == TEXT("coop")) return RunCoopStep(P, S);   // [co-op join]
	if (Verb == TEXT("rideuk"))
	{
		// [tests off Buttertubs] rideuk[:SPEC] (default "hawes"; "buttertubs", or four numbers as
		// rideuk:LAT:LON:LAT:LON): the bay's bike (bay:N) ridden out onto Ride UK, the ride planned
		// the first time and ridden again after (the same spec); waits up to 5 minutes for our bike on it.
		UTorqueWorldSubsystem* WS = GetGameInstance()->GetSubsystem<UTorqueWorldSubsystem>();
		if (!WS) { Warn(TEXT("no world subsystem")); return true; }
		if (!bRideUkAsked)
		{
			TArray<FString> Rest;
			for (int32 I = 1; I < P.Num(); ++I) Rest.Add(P[I]);
			const FString Spec = Rest.Num() > 0 ? FString::Join(Rest, TEXT(",")) : FString(TEXT("hawes"));
			if (UTorqueBuildSubsystem* RB = UTorqueBuildSubsystem::Of(World))
			{
				if (RB->Exists(TestBay)) RB->SetMyBike(TestBay);
			}
			// (RideAgain refuses a ride that failed to plan: planned afresh then)
			const bool bAgain = Spec == RideUkSpec && WS->Ride() != nullptr && WS->RideAgain();
			const bool bAsked = bAgain || WS->StartRide(Spec);
			if (!bAsked) { Warn(TEXT("refused (a ride is being planned already?)")); return true; }
			RideUkSpec = Spec;
			bRideUkAsked = true;
			RideUkWaited = 0;
			Said(FString::Printf(TEXT("riding bay %d's bike out onto Ride UK (%s)%s"), TestBay + 1, *Spec, bAgain ? TEXT(", planned already") : TEXT("")));
			return false;
		}
		bool bOnIt = false;
		if (World->GetMapName().Contains(TEXT("RideUK")))
		{
			for (TActorIterator<ATorqueBikePawn> It(World); It; ++It)
				if (It->IsLocallyControlled()) bOnIt = true;
		}
		if (bOnIt)
		{
			bRideUkAsked = false;
			Said(FString::Printf(TEXT("on Ride UK after %d s"), RideUkWaited));
			return true;
		}
		if (!WS->IsPlanningRide() && !WS->RideNote().IsEmpty() && !World->GetMapName().Contains(TEXT("RideUK")) && RideUkWaited > 5)
		{
			// (planned and failed: the note says why, as the log's "Torque ride UK: FAIL" did)
			bRideUkAsked = false;
			Warn(TEXT("RIDE UK FAILED: ") + WS->RideNote());
			return true;
		}
		if (++RideUkWaited > 300)
		{
			bRideUkAsked = false;
			Warn(TEXT("RIDE UK FAILED: never on the road after 5 minutes: ") + WS->RideNote());
			return true;
		}
		return false;
	}
	if (Verb == TEXT("back") || Verb == TEXT("walkin"))
	{
		// [yard] On a bike in the shed's yard: park it and walk back in.
		APlayerController* PC = World->GetFirstPlayerController();
		const ATorqueBikePawn* YardBike = PC ? Cast<ATorqueBikePawn>(PC->GetPawn()) : nullptr;
		if (YardBike && YardBike->InYard())
		{
			TorqueYard::WalkBackIn(PC);
			Said(TEXT("parked in the yard, walking back in"));
			return true;
		}
		if (Verb == TEXT("walkin")) { Warn(TEXT("walkin: not riding in the yard")); return true; }
		const bool bOk = TorqueFlow::BackToShed(World);
		Said(bOk ? TEXT("going back to the shed") : TEXT("refused (no shed map, or a client)"));
		return true;
	}

	// On the road: our own bike's spec and what it's doing ("ridelog"), and the robot rider on or off.
	if (Verb == TEXT("ridelog") || Verb == TEXT("robot") || Verb == TEXT("camera") || Verb == TEXT("lever") || Verb == TEXT("brakestop") || Verb == TEXT("lean") || Verb == TEXT("crash") ||
		Verb == TEXT("launch") || Verb == TEXT("foot") || Verb == TEXT("gear") || Verb == TEXT("ignition") || Verb == TEXT("clutch") || Verb == TEXT("bikestate") || Verb == TEXT("stall") ||
		Verb == TEXT("ridepos") || Verb == TEXT("lights") || Verb == TEXT("tft") || Verb == TEXT("stop") || Verb == TEXT("climb") || Verb == TEXT("placestop") ||
		Verb == TEXT("helmet") || Verb == TEXT("garage") || Verb == TEXT("ferry") || Verb == TEXT("trains") || Verb == TEXT("crossings") ||
		Verb == TEXT("traffic"))
	{
		ATorqueBikePawn* Bike = nullptr;
		for (TActorIterator<ATorqueBikePawn> It(World); It; ++It)
			if (It->IsLocallyControlled()) { Bike = *It; break; }
		if (!Bike)
		{
			if (++Tries < 20) return false;
			Warn(TEXT("skipped: no bike of ours (not on the road?)"));
			Tries = 0;
			return true;
		}
		Tries = 0;
		// [washride] ridepos[:<x>:<y>[:<yaw>]]: our bike put there (world cm, facing yaw), stopped, and
		// what its wheels stand on.
		if (Verb == TEXT("ridepos"))
		{
			if (P.Num() >= 3) Said(Bike->TestPlaceAt(FCString::Atod(*P[1]), FCString::Atod(*P[2]), P.Num() > 3 ? FCString::Atod(*P[3]) : -90.0));
			else Said(Bike->TestPlaceAt(0.0, 0.0, 0.0, false));
			return true;
		}
		// [build 148] placestop[:N] (Ride UK): our bike put at the nearest place's stop (its car park,
		// lay-by or pull-off), or stop N, stopped, so the sat nav says "Arrived: ..." and the log
		// "Torque places: arrived at ..." (the robot keeps to the road and never rides into one).
		if (Verb == TEXT("placestop"))
		{
			const ATorqueRideWorld* RideWorld = nullptr;
			for (TActorIterator<ATorqueRideWorld> It(World); It; ++It) { RideWorld = *It; break; }
			const TorqueWorld::RidePlan* RidePlanNow = RideWorld ? RideWorld->GetPlan() : nullptr;
			if (!RidePlanNow || RidePlanNow->PlaceStops.empty()) { Warn(TEXT("no place stops here (not on Ride UK, or none on this ride)")); return true; }
			const FVector Here = Bike->GetActorLocation();
			int32 Pick = P.Num() > 1 ? FCString::Atoi(*P[1]) : -1;
			if (Pick < 0 || Pick >= int32(RidePlanNow->PlaceStops.size()))
			{
				double Nearest = 1e30;
				for (int32 K = 0; K < int32(RidePlanNow->PlaceStops.size()); ++K)
				{
					const TorqueWorld::P2& At = RidePlanNow->PlaceStops[size_t(K)].At;
					const double D = FVector2D(At.X * 100.0 - Here.X, At.Z * 100.0 - Here.Y).Size();
					if (D < Nearest) { Nearest = D; Pick = K; }
				}
			}
			const TorqueWorld::RidePlan::PlaceStop& Stop = RidePlanNow->PlaceStops[size_t(Pick)];
			// (facing its board, as a rider pulled in would)
			const double Yaw = FMath::RadiansToDegrees(FMath::Atan2(Stop.Board.Z - Stop.At.Z, Stop.Board.X - Stop.At.X));
			Bike->TestPlaceAt(Stop.At.X * 100.0, Stop.At.Z * 100.0, Yaw);
			Said(FString::Printf(TEXT("at stop %d of %d, '%s'"), Pick, int32(RidePlanNow->PlaceStops.size()), UTF8_TO_TCHAR(RidePlanNow->PlaceStopName(Pick).c_str())));
			return true;
		}
		// [lights] lights[:state|dipped|main|fog|off|cycle|left|right|hazard|cancel|brake|nobrake|night|day]:
		// set the lamps as the switches do, then everything about them in one line (lens glow, the lights,
		// the HUD's tell-tales).
		if (Verb == TEXT("lights"))
		{
			Said(Bike->TestLights(P.Num() > 1 ? P[1] : FString(TEXT("state"))));
			return true;
		}
		// [tft] tft[:state|left|right|up|down|overlay|map|arrange|cruise|linked0|linked1|linked2]: the bike's screen worked as its
		// buttons do, then what it is and shows.
		if (Verb == TEXT("tft"))
		{
			Said(Bike->TestTft(P.Num() > 1 ? P[1] : FString(TEXT("state"))));
			return true;
		}
		// stop: brakes on (the robot still steering along the road) until the bike stands still, up to
		// 40 s; then the robot's off and the brakes stay on, ready for foot:off.
		if (Verb == TEXT("stop"))
		{
			if (!bMoveStarted)
			{
				Bike->TestStop(true);
				bMoveStarted = true;
				StopTries = 0;
				Said(FString::Printf(TEXT("braking to a stop from %.1f mph"), Bike->TestSpeedMph()));
				return false;
			}
			const double Mph = Bike->TestSpeedMph();
			if (Mph > 0.5 && ++StopTries < 40) return false;   // (a crawl under 2 mph after that still lets foot:off get off: F does to 4.5)
			bMoveStarted = false;
			Bike->TestStop(false);
			if (Mph > 2.0) Warn(FString::Printf(TEXT("stop: still rolling at %.1f mph after 40 s"), Mph));
			else Said(FString::Printf(TEXT("stopped (%.1f mph), the robot's off"), Mph));
			return true;
		}
		// [garage] garage:goto|state|computer|buy:<part>|fit[:<slot>]|off:<slot>|stow: our bike put in the
		// nearest forecourt garage and off it, or a garage job as the spanner and the wall computer do it.
		if (Verb == TEXT("garage"))
		{
			const FString What = P.Num() > 2 ? P[1].ToLower() + TEXT(":") + P[2] : P.Num() > 1 ? P[1].ToLower() : FString(TEXT("state"));
			Said(Bike->TestGarage(What));
			return true;
		}
		// [ferries] ferry[:where|goto:<end>|board]: the nearest ferry's state; our bike put at that end's slipway head
		// facing down it; or in the tied-up boat's bike bay (then foot:off, and it sails once we're aboard).
		if (Verb == TEXT("ferry"))
		{
			const FString What = P.Num() > 2 ? P[1].ToLower() + TEXT(":") + P[2] : P.Num() > 1 ? P[1].ToLower() : FString(TEXT("where"));
			Said(ATorqueFerry::Test(World, What, Bike));
			return true;
		}
		// [trains] trains[:where|count|draw|goto]: the nearest train in sight and its route, how many are in sight,
		// what's laid as instances, or our bike put beside the line ahead of the nearest moving train.
		if (Verb == TEXT("trains"))
		{
			Said(ATorqueTrains::Test(World, P.Num() > 1 ? P[1].ToLower() : FString(TEXT("where")), Bike));
			return true;
		}
		// [AI traffic] traffic:status|check|near: how many out, wanted and the cap; the stream's checks; the nearest vehicle.
		if (Verb == TEXT("traffic"))
		{
			Said(ATorqueTraffic::Test(World, P.Num() > 1 ? P[1].ToLower() : FString(TEXT("status")), Bike));
			return true;
		}
		// [trains] crossings:next: our bike put on the road short of the level crossing that closes soonest.
		if (Verb == TEXT("crossings"))
		{
			Said(ATorqueTrains::NextCrossing(World, Bike));
			return true;
		}
		// foot:off|on|walk:<cm>: get off (stopped), back on (by the bike), or walk that far ahead on foot.
		if (Verb == TEXT("foot"))
		{
			const FString What = P.Num() > 2 ? P[1].ToLower() + TEXT(":") + P[2] : P.Num() > 1 ? P[1].ToLower() : FString(TEXT("off"));
			Said(Bike->TestFoot(What));
			return true;
		}
		// stall:test: manual, 3rd at a standstill, clutch out, throttle open; logs "Torque: stall test: PASS|FAIL".
		if (Verb == TEXT("stall"))
		{
			Said(Bike->TestControl(TEXT("stall"), 1));
			return true;
		}
		// gear:up|down, ignition, clutch:1|0 and bikestate: the stage 3 controls as their keys work them.
		if (Verb == TEXT("gear") || Verb == TEXT("ignition") || Verb == TEXT("clutch") || Verb == TEXT("bikestate"))
		{
			const FString Arg = P.Num() > 1 ? P[1].ToLower() : FString();
			const int32 N = Verb == TEXT("gear") ? (Arg == TEXT("down") ? -1 : 1) : (Arg == TEXT("0") || Arg == TEXT("off") ? 0 : 1);
			Said(Bike->TestControl(Verb == TEXT("bikestate") ? FString(TEXT("state")) : Verb, N));
			return true;
		}
		if (Verb == TEXT("lever"))
		{
			// lever:clutch:1 / lever:brake:0.5 hold it (fingers over, pulled that far); lever:throttle:1 rolls the
			// right grip (pose only); lever:off lets all of them go.
			const FString Which = P.Num() > 1 ? P[1].ToLower() : FString(TEXT("off"));
			if (Which == TEXT("off"))
			{
				Bike->TestLever(0, -1.0);
				Bike->TestLever(1, -1.0);
				Bike->TestGripThrottle(-1.0);
				Said(TEXT("levers let go"));
				return true;
			}
			if (Which == TEXT("throttle"))
			{
				// lever:throttle:0.8 rolls the rider's right grip that far (the pose only; the bike's throttle is its own).
				const double Roll = P.Num() > 2 ? FCString::Atod(*P[2]) : 1.0;
				Bike->TestGripThrottle(Roll);
				Said(FString::Printf(TEXT("throttle grip rolled %.2f"), Roll));
				return true;
			}
			const int32 LeverSide = Which == TEXT("clutch") ? 0 : 1;
			const double Pull = P.Num() > 2 ? FCString::Atod(*P[2]) : 1.0;
			Bike->TestLever(LeverSide, Pull);
			Said(FString::Printf(TEXT("%s held, pulled %.2f"), LeverSide == 0 ? TEXT("clutch") : TEXT("brake"), Pull));
			return true;
		}
		// brakestop[:MPH][:flat] (default 60): the robot holds MPH on a straight, then stops as hard as a
		// road test does (on the road, or :flat on the level test pad); lean:max[:MPH] (default 45): a
		// full-lean bend held 6 s at MPH on the test pad. Each waits until
		// it's done (up to about two minutes) and logs what it measured.
		// crash:wall|bike[:MPH] (default 30): on the test pad, the robot rides straight into a drystone
		// wall, or a stopped bike, stood across its path 12 m ahead; logs the hit and whether the rider
		// came off, then back on the road where it began.
		if (Verb == TEXT("crash"))
		{
			const bool bBikeHit = P.Num() > 1 && P[1].ToLower() == TEXT("bike");
			const double Mph = P.Num() > 2 ? FCString::Atod(*P[2]) : 30.0;
			if (!bMoveStarted)
			{
				Bike->TestStartMove(bBikeHit ? 3 : 2, Mph, true);
				bMoveStarted = true;
				Said(FString::Printf(TEXT("getting up to %.0f mph to ride into %s"), Mph, bBikeHit ? TEXT("a stopped bike") : TEXT("a wall")));
				Tries = 0;
				return false;
			}
			if (Bike->TestMoveBusy())
			{
				Tries = 0;
				return false;
			}
			bMoveStarted = false;
			Said(Bike->TestMoveResult());
			return true;
		}
		// [tests off Buttertubs] climb[:MPH] (default 30): up the ride's steepest 300 m on the real road
		// (TestStartMove's Kind 5); CLIMB PASS or CLIMB FAIL in its line.
		if (Verb == TEXT("climb"))
		{
			const double Mph = P.Num() > 1 ? FCString::Atod(*P[1]) : 30.0;
			if (!bMoveStarted)
			{
				Bike->TestStartMove(5, Mph, false);
				bMoveStarted = true;
				Said(FString::Printf(TEXT("up the ride's steepest climb at up to %.0f mph"), Mph));
				Tries = 0;
				return false;
			}
			if (Bike->TestMoveBusy())
			{
				Tries = 0;
				return false;
			}
			bMoveStarted = false;
			Said(Bike->TestMoveResult());
			return true;
		}
		// launch[:MPH] (rolling at 10 before it): on the test pad, stopped, then flat out for 10 s.
		if (Verb == TEXT("launch"))
		{
			const double Mph = P.Num() > 1 ? FCString::Atod(*P[1]) : 10.0;
			if (!bMoveStarted)
			{
				Bike->TestStartMove(4, Mph, true);
				bMoveStarted = true;
				Said(TEXT("rolling onto the test pad for a launch"));
				Tries = 0;
				return false;
			}
			if (Bike->TestMoveBusy())
			{
				Tries = 0;
				return false;
			}
			bMoveStarted = false;
			Said(Bike->TestMoveResult());
			return true;
		}
		if (Verb == TEXT("brakestop") || Verb == TEXT("lean"))
		{
			const bool bBrake = Verb == TEXT("brakestop");
			const int32 MphAt = bBrake ? 1 : 2;
			const FString MphArg = P.Num() > MphAt && P[MphAt].ToLower() != TEXT("flat") ? P[MphAt] : FString();
			const double Mph = MphArg.IsEmpty() ? (bBrake ? 60.0 : 45.0) : FCString::Atod(*MphArg);
			const bool bFlat = P.Last().ToLower() == TEXT("flat");
			if (!bMoveStarted)
			{
				Bike->TestStartMove(bBrake ? 0 : 1, Mph, bFlat);
				bMoveStarted = true;
				Said(FString::Printf(TEXT("getting up to %.0f mph on a straight"), Mph));
				Tries = 0;
				return false;
			}
			if (Bike->TestMoveBusy())
			{
				Tries = 0;   // (it takes as long as it takes; the bike gives up by itself)
				return false;
			}
			bMoveStarted = false;
			Said(Bike->TestMoveResult());
			return true;
		}
		// [helmet plan] helmet:N[:F]: our helmet in named colour N (1..16, FTorqueProfile::HelmetSwatches;
		// 0 as it came) and finish F (1 gloss, 2 matt, 3 metallic, 4 pearl), for the colour sheet. Only
		// for this run: the profile on disk is left as it was.
		if (Verb == TEXT("helmet"))
		{
			FTorqueProfile& Me = FTorqueProfile::Mine();
			Me.SetHelmetSwatch(P.Num() > 1 ? FCString::Atoi(*P[1]) - 1 : -1);
			if (P.Num() > 2) Me.HelmetFinish = FMath::Clamp(FCString::Atoi(*P[2]) - 1, 0, (int32)FTorqueProfile::NumHelmetFinish - 1);
			const int32 Swatch = Me.HelmetSwatch();
			Said(FString::Printf(TEXT("helmet %s, %s"), Swatch >= 0 ? FTorqueProfile::HelmetSwatches[Swatch].Name : TEXT("as it came"),
				FTorqueProfile::HelmetFinishName(Me.HelmetFinish)));
			return true;
		}
		if (Verb == TEXT("camera"))
		{
			const int32 Mode = P.Num() > 1 ? FCString::Atoi(*P[1]) : 0;
			const double Yaw = P.Num() > 2 ? FCString::Atod(*P[2]) : 40.0;
			const double Dist = P.Num() > 3 ? FCString::Atod(*P[3]) : 0.0, Fov = P.Num() > 4 ? FCString::Atod(*P[4]) : 0.0;
			const double Rise = P.Num() > 5 ? FCString::Atod(*P[5]) : 0.0;
			const FString AtName = P.Num() > 6 ? P[6].ToLower() : FString(TEXT("bike"));
			const int32 AtIndex = AtName == TEXT("lhand") ? 1 : AtName == TEXT("rhand") ? 2 : 0;
			Bike->TestCamera(Mode, Yaw, Dist, Fov, Rise, AtIndex);
			Said(FString::Printf(TEXT("camera %d, %.0f deg round, %.0f cm out, %.0f deg view, %.0f cm up, at %s"), Mode, Yaw, Dist, Fov, Rise, *AtName));
			return true;
		}
				if (Verb == TEXT("robot"))
		{
			if (P.Num() >= 3 && P[1] == TEXT("mph"))
			{
				ATorqueBikePawn::TestRobotMph = FMath::Clamp((float)FCString::Atod(*P[2]), 1.f, 150.f);
				Bike->TestAutoRide(true);
				Said(FString::Printf(TEXT("the robot rides at %.0f mph"), ATorqueBikePawn::TestRobotMph));
				return true;
			}
			const bool bOn = P.Num() < 2 || P[1] != TEXT("off");
			Bike->TestAutoRide(bOn);
			Said(bOn ? TEXT("the robot rides") : TEXT("the robot's off"));
			return true;
		}
		TArray<FString> Lines;
		Bike->TestRideLog().ParseIntoArray(Lines, TEXT("\n"), true);
		for (const FString& L : Lines) Said(L);
		return true;
	}

	// The rest need the walker in the shed.
	ATorqueWalker* W = Walker();
	UTorqueBuildSubsystem* B = UTorqueBuildSubsystem::Of(World);
	if (!W || !B)
	{
		if (Tries == 0) Warn(TEXT("waiting for the walker (up to 20 s)"));
		if (++Tries < 20) return false;
		Warn(TEXT("skipped: no walker (not in the shed?)"));
		Tries = 0;
		return true;
	}
	Tries = 0;
	if (Verb == TEXT("item") || Verb == TEXT("place") || Verb == TEXT("floor") || Verb == TEXT("door") || Verb == TEXT("look")) bAimLost = false;

	// [ping test] "ping": the middle mouse ping from where the walker looks now (after look:..., floor,
	// item:..., place:...). The marker shows for 6 s, so a shot straight after shows it.
	if (Verb == TEXT("ping"))
	{
		const FString Pinged = W->TestPing();
		if (Pinged.IsEmpty()) Warn(TEXT("ping: nothing there to ping"));
		else Said(TEXT("pinged ") + Pinged);
		return true;
	}

	if (Verb == TEXT("tool") && P.Num() >= 2)
	{
		static const TCHAR* const Names[] = {TEXT("hands"), TEXT("wrench"), TEXT("brush"), TEXT("repair"), TEXT("spray"), TEXT("lance"), TEXT("gun")};
		int32 Index = INDEX_NONE;
		for (int32 I = 0; I < (int32)UE_ARRAY_COUNT(Names); ++I)
			if (P[1].Equals(Names[I], ESearchCase::IgnoreCase)) Index = I;
		if (Index == INDEX_NONE) { Warn(TEXT("no such tool (hands, wrench, brush, repair, lance, gun)")); return true; }
		if (Index == (int32)ETorqueTool::Spray) Index = (int32)ETorqueTool::Gun;   // the spray can is gone
		W->TestTool((ETorqueTool)Index);
		Said(TEXT("in hand"));
		return true;
	}
	if (Verb == TEXT("outlinecheck"))
	{
		// [outline test] Does the look outline draw on screen? Its set-up first (the material after
		// tonemapping, the post-process, r.CustomDepth, the marks), then the live viewport (what the
		// player sees, TSR and all; HighResShot isn't proof: it showed the line when play didn't) read
		// with the outline on and a second later with it off: enough pixels must turn orange.
		if (P.Num() > 1 && P[1] == TEXT("summary"))
		{
			if (OutlineFails > 0 || OutlineChecks == 0)
			{
				UE_LOG(LogTemp, Error, TEXT("Torque test: OUTLINE CHECK FAILED: %d of %d looks drew no outline: do not promote this build"), OutlineFails, OutlineChecks);
			}
			else
			{
				UE_LOG(LogTemp, Log, TEXT("Torque test: OUTLINE CHECK PASSED: all %d looks drew the outline"), OutlineChecks);
			}
			return true;
		}
		auto Fail = [&](const FString& Why)
		{
			UE_LOG(LogTemp, Error, TEXT("Torque test: %s: OUTLINE CHECK FAILED: %s"), *S, *Why);
			++OutlineFails;
			++OutlineChecks;
			W->bTestNoOutline = false;
			OutlinePhase = 0;
			OutlineOn.Reset();
			OutlineShotDone();
		};
		if (!GEngine || !GEngine->GameViewport) { Fail(TEXT("no game viewport to read")); return true; }
		if (OutlinePhase == 0)
		{
			bool bOk = false;
			const FString Status = W->TestOutlineStatus(bOk);
			if (!bOk) { Fail(Status); return true; }
			Said(Status);
			W->bTestNoOutline = false;
			OutlinePhase = 1;
			return false;   // a second on (TSR settles), then a screenshot of it
		}
		if (OutlinePhase == 1 || OutlinePhase == 3)
		{
			OutlineShotAsk();
			++OutlinePhase;
			return false;   // taken at the end of the next drawn frame
		}
		if (!bOutlineShot)
		{
			if (++OutlineShotWaits <= 5) return false;
			Fail(TEXT("the screenshot of the frame never came"));
			return true;
		}
		TArray<FColor> Px = MoveTemp(OutlineShot);
		OutlineShotDone();
		if (Px.Num() == 0) { Fail(TEXT("the screenshot of the frame was empty")); return true; }
		if (OutlinePhase == 2)
		{
			OutlineOn = MoveTemp(Px);
			W->bTestNoOutline = true;
			OutlinePhase = 3;
			return false;   // a second off, then a screenshot again
		}
		W->bTestNoOutline = false;
		OutlinePhase = 0;
		int32 Turned = 0, OrangeOn = 0, OrangeOff = 0;
		const int32 N = FMath::Min(Px.Num(), OutlineOn.Num());
		for (int32 I = 0; I < N; ++I)
		{
			const bool bOn = TSTI::Orange(OutlineOn[I]), bOff = TSTI::Orange(Px[I]);
			OrangeOn += bOn ? 1 : 0;
			OrangeOff += bOff ? 1 : 0;
			if (bOn && !bOff) ++Turned;
		}
		OutlineOn.Reset();
		const int32 Need = FMath::Max(60, (int32)(N * 2.0e-5));
		if (Turned < Need)
		{
			Fail(FString::Printf(TEXT("only %d pixel(s) turned orange with the outline on (need %d of %d; orange on %d, off %d): the line isn't drawing"),
				Turned, Need, N, OrangeOn, OrangeOff));
			return true;
		}
		++OutlineChecks;
		Said(FString::Printf(TEXT("outline draws: %d pixel(s) orange with it on, not off (need %d)"), Turned, Need));
		return true;
	}
	if (Verb == TEXT("crouch"))
	{
		const bool bOn = P.Num() < 2 || P[1] != TEXT("0");
		W->TestCrouch(bOn);
		Said(bOn ? TEXT("crouching") : TEXT("standing"));
		return true;
	}
	if (Verb == TEXT("spray") && P.Num() >= 2)
	{
		int32 Colour = FCString::Atoi(*P[1]);
		for (int32 I = 0; I < UTorqueBuildSubsystem::Paints().Num(); ++I)
			if (P[1].Equals(UTorqueBuildSubsystem::PaintName(I), ESearchCase::IgnoreCase)) Colour = I;
		const FName Finish = P.Num() > 2 ? FName(*P[2].ToLower()) : FName(TEXT("gloss"));
		W->TestSpray(Colour, Finish);
		Said(FString::Printf(TEXT("loaded: %s, colour %s"), *W->SprayFinishText(), *UTorqueBuildSubsystem::PaintName(Colour)));
		return true;
	}
	if (Verb == TEXT("spraypass"))
	{
		// spraypass:PASSES:CM: steady passes of the spray game's controls over the item looked at,
		// from CM off; the coverage and its faults after.
		const int32 Passes = P.Num() > 1 ? FMath::Max(FCString::Atoi(*P[1]), 1) : 5;
		const double Distance = P.Num() > 2 ? FMath::Clamp(FCString::Atod(*P[2]), 10.0, 300.0) : 80.0;
		Said(W->TestSprayPasses(Passes, Distance));
		LogBuild(TEXT("after it"));
		return true;
	}
	if (Verb == TEXT("tyregame"))   // [tyre] tyregame:SKILL, the tyre game played at once (1: lever right on the marker)
	{
		if (bAimLost)
		{
			Warn(TEXT("skipped: the look before it missed"));
			bAimLost = false;
			return true;
		}
		Said(W->TestTyreGame(P.Num() > 1 ? FCString::Atod(*P[1]) : 1.0));
		return true;
	}
	if (Verb == TEXT("tyrelog"))   // [tyre] every tyre: where it is and how well its bead was seated
	{
		for (const TPair<int32, FTorqueItem>& KV : B->AllItems())
			if (KV.Value.Kind == FName(TEXT("tyre")))
				UE_LOG(LogTemp, Log, TEXT("Torque test:   tyre %d %s at %d (ref %d): bead %.2f %s"), KV.Key, *KV.Value.Part.ToString(), (int32)KV.Value.At,
					KV.Value.Ref, KV.Value.Bead, *UTorqueBuildSubsystem::BeadText(KV.Value));
		return true;
	}
	if (Verb == TEXT("washpass"))   // [wash] washpass:PASSES:CM sweeps the lance over the whole bike
	{
		Said(W->TestWashPasses(P.Num() > 1 ? FCString::Atoi(*P[1]) : 1, P.Num() > 2 ? FCString::Atod(*P[2]) : 60.0));
		return true;
	}
	if (Verb == TEXT("washscan"))   // [wash] washscan:1/0, the X scan of the muck still to do
	{
		const bool bOn = P.Num() < 2 || P[1] != TEXT("0");
		W->TestWashScan(bOn);
		Said(bOn ? TEXT("wash scan on") : TEXT("wash scan off"));
		return true;
	}
	if (Verb == TEXT("washstate"))   // [wash] how the wash game on the wash bay's bike is going
	{
		const FString State = W->TestWashState();
		Said(State.IsEmpty() ? FString(TEXT("no wash going")) : State);
		return true;
	}
	if (Verb == TEXT("sprayscan"))
	{
		const bool bOn = P.Num() < 2 || P[1] != TEXT("0");
		W->TestSprayScan(bOn);
		Said(bOn ? TEXT("scan on") : TEXT("scan off"));
		return true;
	}
	if (Verb == TEXT("part") && P.Num() >= 2)
	{
		// The biggest mesh of that slot on the bay's bike, looked at from beside the bike.
		const FName Slot(*P[1]);
		const UStaticMeshComponent* Best = nullptr;
		const ATorqueShedBike* Bike = nullptr;
		for (TActorIterator<ATorqueShedBike> It(World); It; ++It)
		{
			if (It->Bay != TestBay) continue;
			Bike = *It;
			double BestVol = -1.0;
			for (const UStaticMeshComponent* C : It->Parts)
			{
				if (!C || !C->IsVisible() || TorqueShedModel::SlotTag(C) != Slot) continue;
				const double Vol = C->Bounds.GetBox().GetVolume();
				if (Vol > BestVol) { BestVol = Vol; Best = C; }
			}
		}
		if (!Best) { Warn(FString::Printf(TEXT("bay %d's bike has nothing drawn in that slot"), TestBay + 1)); return true; }
		// Each of the slot's meshes (the biggest first), from beside the bike on its side first, then
		// round it, aiming at the mesh's own surface on the side looked from, until the walker's look
		// lands on that slot.
		TArray<const UStaticMeshComponent*> Meshes;
		for (const UStaticMeshComponent* C : Bike->Parts)
			if (C && C->IsVisible() && TorqueShedModel::SlotTag(C) == Slot) Meshes.Add(C);
		Meshes.Sort([](const UStaticMeshComponent& X, const UStaticMeshComponent& Y) { return X.Bounds.GetBox().GetVolume() > Y.Bounds.GetBox().GetVolume(); });
		FString Seen, Candidates;
		const double Distances[] = {90.0, 130.0, 60.0};
		for (const UStaticMeshComponent* C : Meshes)
		{
			FVector Out = TSTI::Flat(C->Bounds.Origin - Bike->GetActorLocation()).GetSafeNormal();
			if (Out.IsNearlyZero()) Out = FVector(1.0, 0.0, 0.0);
			const FVector Sides[] = {Out, FVector(1.0, 0.0, 0.0), FVector(-1.0, 0.0, 0.0), (Out + FVector(0.0, 1.0, 0.0)).GetSafeNormal(),
				(Out - FVector(0.0, 1.0, 0.0)).GetSafeNormal(), FVector(0.0, 1.0, 0.0), FVector(0.0, -1.0, 0.0)};
			for (const double D : Distances)
				for (const FVector& Away : Sides)
				{
					if (Away.IsNearlyZero()) continue;
					FVector At = C->Bounds.Origin;
					TorqueShedPick::SurfacePoint(C, Away, At);
					Seen = W->TestLookAt(At, Away, D);
					if (W->TestTargetSlot() == Slot)
					{
						bAimLost = false;
						Said(TEXT("looking at ") + Seen);
						return true;
					}
					if (Candidates.IsEmpty()) Candidates = FString::Printf(TEXT("from %.0f cm along (%.1f, %.1f) at %s: %s"), D, Away.X, Away.Y,
						*C->GetStaticMesh()->GetName(), *W->TestCandidates());
				}
		}
		bAimLost = true;
		Warn(TEXT("couldn't get a look at it: last saw ") + Seen + TEXT(". First try went into: ") + Candidates);
		return true;
	}
	if (Verb == TEXT("item") && P.Num() >= 2)
	{
		// The newest part off the bikes matching a part id, a kind or a slot.
		const FName What(*P[1]);
		const FName Kind = TorqueShedParts::KindOf(What);
		int32 Found = 0;
		for (const TPair<int32, FTorqueItem>& KV : B->AllItems())
		{
			const FTorqueItem& It = KV.Value;
			if (It.At != ETorqueAt::Spot && It.At != ETorqueAt::Floor) continue;
			if (It.Part == What || It.Kind == What || It.Kind == Kind || It.Part == TorqueShedParts::StockPart(What)) Found = FMath::Max(Found, It.Id);
		}
		FVector At;
		bool bDrawn = false;
		TArray<const UStaticMeshComponent*> Meshes;
		for (TActorIterator<ATorqueShedItems> It(World); It && !bDrawn; ++It)
		{
			bDrawn = It->WhereIs(Found, At);
			if (bDrawn) It->MeshesOf(Found, Meshes);
		}
		if (Found == 0 || !bDrawn) { Warn(Found == 0 ? TEXT("no such part off the bikes") : TEXT("it isn't drawn")); return true; }
		// From the middle of the shed first, then round it, aiming at the part's own surface (a
		// frame's box is mostly air), until the walker's look lands on the item.
		Meshes.Sort([](const UStaticMeshComponent& X, const UStaticMeshComponent& Y) { return X.Bounds.GetBox().GetVolume() > Y.Bounds.GetBox().GetVolume(); });
		const FVector Middle = TSTI::TowardsMiddle(At);
		const FVector Sides[] = {Middle, (Middle + FVector(0.0, 1.0, 0.0)).GetSafeNormal(), (Middle - FVector(0.0, 1.0, 0.0)).GetSafeNormal(),
			FVector(1.0, 0.0, 0.0), FVector(-1.0, 0.0, 0.0), FVector(0.0, 1.0, 0.0), FVector(0.0, -1.0, 0.0)};
		const double Distances[] = {90.0, 130.0, 60.0};
		FString Seen, Candidates;
		for (const double D : Distances)
			for (const FVector& Away : Sides)
			{
				if (Away.IsNearlyZero()) continue;
				FVector Aim = At;
				for (const UStaticMeshComponent* C : Meshes)
					if (TorqueShedPick::SurfacePoint(C, Away, Aim)) break;
				Seen = W->TestLookAt(Aim, Away, D);
				if (W->TestTargetItem() == Found)
				{
					bAimLost = false;
					Said(TEXT("looking at ") + Seen);
					return true;
				}
				if (Candidates.IsEmpty()) Candidates = FString::Printf(TEXT("from %.0f cm along (%.1f, %.1f): %s"), D, Away.X, Away.Y, *W->TestCandidates());
			}
		bAimLost = true;
		Warn(FString::Printf(TEXT("couldn't get a look at item %d: last saw "), Found) + Seen + TEXT(". First try went into: ") + Candidates);
		return true;
	}
	if (Verb == TEXT("finish"))
	{
		// A test shortcut, not a player's move: the rest of the bike from its style's reference parts.
		// finish[:<style>][:<slot>=<part>|none]...
		FString Style;
		TMap<FString, FString> Set;
		for (int32 I = 1; I < P.Num(); ++I)
		{
			FString Slot, Part;
			if (P[I].Split(TEXT("="), &Slot, &Part)) Set.Add(Slot, Part);
			else Style = P[I];
		}
		Said(TEXT("finished from the catalogue (test shortcut): ") + B->TestFinish(TestBay, Style, Set));
		return true;
	}
	if (Verb == TEXT("restyle") && P.Num() >= 2)
	{
		Said(TEXT("remade from the catalogue (test shortcut): ") + B->TestRestyle(TestBay, P[1]));
		return true;
	}
		if (Verb == TEXT("fabricate"))
	{
		// Each job the bike owes, made with the repair tool on its frame (the grinder and welder).
		const int32 Jobs = B->FabOwed(TestBay).Num();
		TArray<FString> More;
		for (int32 J = 0; J < Jobs; ++J)
		{
			More.Add(TEXT("part:frame"));
			More.Add(TEXT("act"));
		}
		Steps.Insert(More, Next + 1);   // after this step
		Said(FString::Printf(TEXT("%d jobs owed: %s"), Jobs, *B->FabOwedText(TestBay)));
		return true;
	}
	if (Verb == TEXT("place") && P.Num() >= 2)
	{
		const FTorquePlace* Place = TorqueShedLayout::FindPlace(FName(*P[1]));
		if (!Place) { Warn(TEXT("no such place")); return true; }
		const FVector At = Place->Kind == ETorquePlace::Bay ? Place->Put + FVector(110.0, 40.0, 0.0) : Place->Box.GetCenter() + FVector(0.0, 0.0, Place->Box.GetExtent().Z);
		Said(TEXT("looking at ") + W->TestLookAt(At, TSTI::TowardsMiddle(At), Place->Kind == ETorquePlace::Bay ? 120.0 : 90.0));
		return true;
	}
	// Carrying a part (the wheel and R): carry:reach:<cm>, carry:wheel:<+-clicks>, carry:turn:<deg>,
	// carry:turntap:<quarters>, carry:aim:<place> or carry:aim:<x>:<y> (stand 2.2 m back facing it,
	// so the wheel pushes the drop box towards it), carry:show (say where the box is). Each says
	// the plan, the drop and the box (blue, red or hidden).
	if (Verb == TEXT("carry") && P.Num() >= 2)
	{
		if (P[1] == TEXT("aim") && P.Num() >= 3)
		{
			FVector At;
			if (P.Num() >= 4) At = FVector(FCString::Atod(*P[2]), FCString::Atod(*P[3]), 0.0);
			else
			{
				const FTorquePlace* Place = TorqueShedLayout::FindPlace(FName(*P[2]));
				if (!Place) { Warn(TEXT("no such place")); return true; }
				At = Place->Box.GetCenter();
				At.Z = 0.0;
			}
			Said(TEXT("facing ") + W->TestLookAt(At + FVector(0.0, 0.0, 60.0), TSTI::TowardsMiddle(At), 220.0));
			bAimLost = false;
			Said(W->TestCarry(TEXT("show"), 0.0));
			return true;
		}
		const double Value = P.Num() >= 3 ? FCString::Atod(*P[2]) : 0.0;
		const FString Out = W->TestCarry(P[1].ToLower(), Value);
		if (Out.StartsWith(TEXT("not "))) Warn(Out);
		else Said(Out);
		return true;
	}
	if (Verb == TEXT("floor") && P.Num() >= 3)
	{
		const FVector At(FCString::Atod(*P[1]), FCString::Atod(*P[2]), 0.0);
		Said(TEXT("looking at ") + W->TestLookAt(At, TSTI::TowardsMiddle(At), 100.0));
		return true;
	}
	if (Verb == TEXT("door") || Verb == TEXT("rideout") || Verb == TEXT("yard"))
	{
		AActor* Door = nullptr;
		for (TActorIterator<AActor> It(World); It; ++It)
			if (It->ActorHasTag(TEXT("RideOut"))) { Door = *It; break; }
		if (!Door) { Warn(TEXT("no RideOut point in this map")); return true; }
		// In the opening, looking out.
		const FVector Out = Door->GetActorLocation() + FVector(0.0, 300.0, 120.0);
		Said(TEXT("looking at ") + W->TestLookAt(Out, FVector(0.0, -1.0, 0.0), 300.0));
		// F at the door rides out into the yard; Buttertubs is the host's menu choice (as the pause menu).
		if (Verb == TEXT("yard")) Said(W->TestInteract());
		if (Verb == TEXT("rideout"))
		{
			// [bikes v2] The bike of the bay being worked on ("bay:N"), as rideuk does; without this a bike
			// ordered whole into a bay (newbike) was never ridden: the ride took the player's last bike.
			if (UTorqueBuildSubsystem* OutB = UTorqueBuildSubsystem::Of(World))
			{
				if (OutB->Exists(TestBay)) OutB->SetMyBike(TestBay);
			}
			W->StartAdventure();
			Said(W->IsRidingOut() ? TEXT("setting off on Buttertubs") : TEXT("not setting off (see the walker's note)"));
		}
		return true;
	}
	if (Verb == TEXT("look") && P.Num() >= 2)
	{
		// Stand back from something and look at it, for a screenshot.
		const FString What = P[1].ToLower();
		if (What == TEXT("avatars"))
		{
			// look:avatars[:body|legs|face|back[:N]]: the -TorqueAvatarDemo row held still and turned
			// to face the camera; the whole row from the front (body), or puppet N's (1 is A) legs and
			// feet, face, or the whole row from behind (back). N left out: the whole row's middle.
			ATorqueAvatarDemo* Demo = nullptr;
			for (TActorIterator<ATorqueAvatarDemo> It(W->GetWorld()); It; ++It) { Demo = *It; break; }
			if (!Demo || Demo->PuppetCount() == 0) { Warn(TEXT("look:avatars: no avatar demo here (start with -TorqueAvatarDemo)")); return true; }
			Demo->Hold(true);
			const FString Shot = P.Num() >= 3 ? P[2].ToLower() : FString(TEXT("body"));
			const int32 Pick = P.Num() >= 4 ? FCString::Atoi(*P[3]) - 1 : -1;
			FVector Centre = Demo->GetActorLocation(), One = FVector::ZeroVector;
			const bool bOne = Pick >= 0 && Demo->PuppetAt(Pick, One);
			if (bOne) Centre = One;
			// The puppets face back along the row's -forward, so the camera stands out that way.
			const FVector Front = -Demo->GetActorForwardVector();
			FVector At = Centre + FVector(0.0, 0.0, 90.0), Away = Front;
			double Distance = bOne ? 230.0 : 120.0 * Demo->PuppetCount() + 120.0;
			if (Shot == TEXT("legs")) { At = Centre + FVector(0.0, 0.0, 40.0); Distance = bOne ? 140.0 : 90.0 * Demo->PuppetCount() + 60.0; }
			else if (Shot == TEXT("face")) { At = Centre + FVector(0.0, 0.0, 160.0); Distance = bOne ? 90.0 : 80.0 * Demo->PuppetCount(); }
			else if (Shot == TEXT("back")) Away = -Front;
			Said(FString::Printf(TEXT("avatar demo %s%s from %.0f cm: %s"), *Shot,
				bOne ? *FString::Printf(TEXT(" of avatar %c"), TCHAR('A' + Pick)) : TEXT(" of the row"), Distance,
				*W->TestLookAt(At, Away, Distance)));
			return true;
		}
		if (What == TEXT("player"))
		{
			// Co-op: stand back about 3 m from the nearest other player and face them, so a screenshot
			// takes in all of them and the name tag over their head.
			const APawn* Nearest = nullptr;
			double Best = 1e30;
			for (TActorIterator<APawn> It(W->GetWorld()); It; ++It)
			{
				if (*It == W || !It->GetPlayerState()) continue;
				const double D = FVector::DistSquared(It->GetActorLocation(), W->GetActorLocation());
				if (D < Best) { Best = D; Nearest = *It; }
			}
			AController* C = W->GetController();
			if (!Nearest || !C) { Warn(TEXT("look:player: no other player here")); return true; }
			const FVector Them = Nearest->GetActorLocation();
			// From where we are now, or round to the first clear side (a wall or a bench in the way).
			const FVector Back = FVector(W->GetActorLocation() - Them).GetSafeNormal2D();
			FVector Away = Back.IsNearlyZero() ? FVector(1.0, 0.0, 0.0) : Back;
			FCollisionQueryParams Ignore(TEXT("TorqueLookPlayer"), false, W);
			Ignore.AddIgnoredActor(Nearest);
			for (int32 Turn = 0; Turn < 8; ++Turn)
			{
				const FVector Try = Away.RotateAngleAxis(45.0 * ((Turn + 1) / 2) * (Turn % 2 ? 1.0 : -1.0), FVector::UpVector);
				if (!W->GetWorld()->LineTraceTestByChannel(Them, Them + Try * 340.0, ECC_Visibility, Ignore)) { Away = Try; break; }
			}
			Said(FString::Printf(TEXT("facing %s from 3 m: %s"), *Nearest->GetPlayerState()->GetPlayerName(),
				*W->TestLookAt(Them + FVector(0.0, 0.0, 50.0), Away, 300.0)));
			return true;
		}
		FVector At = FVector::ZeroVector, Away = FVector::ZeroVector;
		double Distance = 220.0;
		FName PlaceName = NAME_None;
		if (What == TEXT("bench")) PlaceName = TEXT("bench_3");
		else if (What == TEXT("washer")) PlaceName = TEXT("washer_0");
		else if (What == TEXT("repair")) PlaceName = TEXT("repair_1");
		else if (What == TEXT("bins")) PlaceName = TEXT("plastic");
		else if (What == TEXT("hook") && P.Num() >= 3)
		{
			// look:hook:N: the part hung on spray booth hook N (1 .. 10), wherever it's wound to.
			const int32 Hook = FCString::Atoi(*P[2]) - 1;
			const FVector Pivot = ATorqueBoothHooks::PivotOf(Hook);
			At = FVector(Pivot.X, Pivot.Y, FMath::Max(B ? B->HookTipOf(Hook) - 25.0 : 120.0, 40.0));
			Away = TSTI::TowardsMiddle(At);
			Distance = 170.0;
			Said(FString::Printf(TEXT("hook %d's tip at %.0f cm"), Hook + 1, B ? B->HookTipOf(Hook) : 0.0f));
		}
		else if (TorqueShedLayout::FindPlace(FName(*What))) PlaceName = FName(*What);
		if (!PlaceName.IsNone())
		{
			const FTorquePlace* Place = TorqueShedLayout::FindPlace(PlaceName);
			At = Place->Box.GetCenter() + FVector(0.0, 0.0, Place->Box.GetExtent().Z);
			Away = TSTI::TowardsMiddle(At);
		}
		else if (What == TEXT("bike"))
		{
			At = TorqueShedLayout::BayAt(TestBay) + FVector(0.0, 0.0, 70.0);
			Away = FVector(0.6, 1.0, 0.0).GetSafeNormal();
			Distance = 300.0;
		}
		// [fluids] The petrol pump on the front wall outside, from the yard (its display and holster).
		else if (What == TEXT("pump")) { At = UTorqueBuildSubsystem::PumpAt().TransformPosition(FVector(0.0, 25.0, 115.0)); Away = FVector(0.25, 1.0, 0.0).GetSafeNormal(); Distance = 200.0; }
		else if (What == TEXT("paintbay")) { At = FVector(1565.0, 0.0, 120.0); Away = FVector(-0.35, -1.0, 0.0).GetSafeNormal(); Distance = 420.0; }
		// The scale and its read-out on the bench's front edge, from where you'd stand at the bench.
		else if (What == TEXT("mixbench")) { At = FVector(1645.0, -40.0, 90.0); Away = FVector(-1.0, -0.15, 0.0).GetSafeNormal(); Distance = 95.0; }
		// The swatch wall's first cards (the newest top left, SwatchAt), from across the room.
		else if (What == TEXT("swatches")) { At = FVector(1433.0, -250.0, 195.0); Away = FVector(1.0, 0.25, 0.0).GetSafeNormal(); Distance = 240.0; }
		else if (What == TEXT("teststand")) { At = TorquePaintBayLayout::TestCardAt; Away = FVector(0.6, 0.6, 0.0).GetSafeNormal(); Distance = 110.0; }
		else if (What == TEXT("bikenow"))
		{
			// The bike wherever it is now (mid-floor, the rig), from its front quarter.
			const UTorqueBuildSubsystem* NowShed = W->GetWorld()->GetGameInstance()->GetSubsystem<UTorqueBuildSubsystem>();
			At = (NowShed ? NowShed->BikeTransform(TestBay).GetLocation() : TorqueShedLayout::BayAt(TestBay)) + FVector(0.0, 0.0, 70.0);
			Away = FVector(0.6, 1.0, 0.0).GetSafeNormal();
			Distance = 300.0;
		}
		else if (What == TEXT("wheel") || What == TEXT("tyre"))
		{
			// look:wheel[:front|rear]: a close-up of the bay's bike's tyre, from the side open to the
			// floor and a little ahead, aimed at the crown on top so the tread shows (crouch:1 first for side on).
			const bool bRearTyre = P.Num() >= 3 && P[2] == TEXT("rear");
			const FName TyreSlot(bRearTyre ? TEXT("rear_tyre") : TEXT("front_tyre"));
			const FName RimSlot(bRearTyre ? TEXT("rear_wheel") : TEXT("front_wheel"));
			FBox TyreBox(ForceInit), RimBox(ForceInit);
			const ATorqueShedBike* TyreBike = nullptr;
			for (TActorIterator<ATorqueShedBike> It(World); It; ++It)
			{
				if (It->Bay != TestBay) continue;
				TyreBike = *It;
				for (const UStaticMeshComponent* C : It->Parts)
				{
					if (!C || !C->IsVisible()) continue;
					const FName CSlot = TorqueShedModel::SlotTag(C);
					if (CSlot == TyreSlot) TyreBox += C->Bounds.GetBox();
					else if (CSlot == RimSlot) RimBox += C->Bounds.GetBox();
				}
			}
			const FBox& WheelBox = TyreBox.IsValid ? TyreBox : RimBox;
			if (!TyreBike || !WheelBox.IsValid) { Warn(FString::Printf(TEXT("bay %d's bike has no %s drawn"), TestBay + 1, *TyreSlot.ToString())); return true; }
			const FVector Ahead = TSTI::Flat(TyreBike->GetActorForwardVector()).GetSafeNormal() * (bRearTyre ? -1.0 : 1.0);   // away from the bike
			FVector Right = TSTI::Flat(TyreBike->GetActorRightVector()).GetSafeNormal();
			if ((Right | TSTI::TowardsMiddle(WheelBox.GetCenter())) < 0.0) Right = -Right;   // the side open to the floor
			const double Radius = WheelBox.GetExtent().Z;
			At = WheelBox.GetCenter() + Ahead * (Radius * 0.35) + FVector(0.0, 0.0, Radius * 0.9);
			Away = (Right + Ahead * 0.6).GetSafeNormal();
			Distance = 75.0;
			Said(FString::Printf(TEXT("%s: %.0f cm across"), *TyreSlot.ToString(), Radius * 2.0));
		}
		else if (What == TEXT("screen"))
		{
			// The bay's screen on the back wall, whole (ATorqueShedScreens), from the middle of the shed.
			const double ScreenX[4] = {-504.0, -232.0, 232.0, 504.0};
			At = FVector(ScreenX[FMath::Clamp(TestBay, 0, 3)], -543.0, 245.0);
			Away = FVector(0.0, 1.0, 0.0);
			Distance = 260.0;
		}
		else if (What == TEXT("board")) { At = FVector(-643.0, 60.0, 255.0); Away = FVector(1.0, 0.0, 0.0); Distance = 300.0; }
		// [posters] The makers' logo posters inside the front wall either side of the roller door
		// (TorqueFurniture::BrandPosters): the west three, and the east three, from the bays' side.
		else if (What == TEXT("posters")) { At = FVector(-440.0, 547.0, 215.0); Away = FVector(0.15, -1.0, 0.0).GetSafeNormal(); Distance = 330.0; }
		else if (What == TEXT("posterseast")) { At = FVector(440.0, 547.0, 215.0); Away = FVector(-0.15, -1.0, 0.0).GetSafeNormal(); Distance = 330.0; }
		else if (What == TEXT("monitor")) { At = FVector(613.5, 190.0, 110.0); Away = FVector(-1.0, 0.0, 0.0); Distance = 110.0; }
		else if (What == TEXT("booth")) { At = FVector(1160.0, 0.0, 110.0); Away = FVector(-1.0, 0.25, 0.0).GetSafeNormal(); Distance = 430.0; }
		// The hall from the back wall (between bays 2 and 3) to the open roller door: the daylight in
		// the doorway and the dust in it.
		else if (What == TEXT("hall")) { At = FVector(0.0, 520.0, 150.0); Away = FVector(0.0, -1.0, 0.0); Distance = 1000.0; }
		// The shed's back west corner (behind bay 1), from the middle of the floor: how dark it goes.
		else if (What == TEXT("corner")) { At = FVector(-620.0, -520.0, 200.0); Away = FVector(1.0, 1.0, 0.0).GetSafeNormal(); Distance = 600.0; }
		// The hex LED ceiling over the spray bay, looking up from inside the paint shop's door.
		else if (What == TEXT("boothceiling")) { At = FVector(1080.0, -40.0, 335.0); Away = FVector(-1.0, 0.35, 0.0).GetSafeNormal(); Distance = 330.0; }
		else if (What == TEXT("dyno")) { At = FVector(0.0, -1290.0, 225.0); Away = FVector(0.35, 1.0, 0.0).GetSafeNormal(); Distance = 250.0; }
		// The rig from beside it, desk side: the cooling fan's housing and blades, the wheel clamp,
		// the posts and the desk, for their finishes and the blades' set.
		else if (What == TEXT("dynofan")) { At = FVector(0.0, -1100.0, 70.0); Away = FVector(0.6, 1.0, 0.0).GetSafeNormal(); Distance = 300.0; }
		else if (What == TEXT("dynoroom")) { At = FVector(0.0, -980.0, 80.0); Away = FVector(-0.45, 1.0, 0.0).GetSafeNormal(); Distance = 360.0; }
		else if (What == TEXT("deliveries")) { At = TorqueShedLayout::DeliveryAt(0) + FVector(110.0, 50.0, 30.0); Away = FVector(-0.5, -1.0, 0.0).GetSafeNormal(); Distance = 350.0; }
		else if (What == TEXT("testarea")) { At = FVector(9000.0, 8000.0, 100.0); Away = FVector(-1.0, -0.35, 0.0).GetSafeNormal(); Distance = 1800.0; }
		else if (What == TEXT("dropoff")) { At = FVector(19600.0, 7780.0, 60.0); Away = FVector(-1.0, -0.5, 0.0).GetSafeNormal(); Distance = 700.0; }
		else if (What == TEXT("kitdrop")) { At = FVector(680.0, 1000.0, 40.0); Away = FVector(-0.45, -1.0, 0.0).GetSafeNormal(); Distance = 520.0; }   // the delivery area
		else if (What == TEXT("washbay")) { At = FVector(-930.0, 150.0, 60.0); Away = FVector(1.0, 0.4, 0.0).GetSafeNormal(); Distance = 300.0; }
		else { Warn(TEXT("look at what? player, wheel[:front|rear], bench, washer, repair, computer, changer, stand, bins, bike, screen, board, monitor, dyno, dynofan, dynoroom, booth, boothceiling, hall, corner, deliveries, washbay, testarea, dropoff, kitdrop, or a place name")); return true; }
		// A view for a shot: what the crosshair lands on doesn't matter (a screen or the bike's middle).
		const FString Seen = W->TestLookAt(At, Away, Distance);
		Said(Seen.Contains(TEXT("nothing")) ? FString::Printf(TEXT("framing the %s"), *What) : TEXT("looking at ") + Seen);
		return true;
	}
	if (Verb == TEXT("act"))
	{
		if (bAimLost)
		{
			Warn(TEXT("skipped: the look before it missed"));
			bAimLost = false;
			return true;
		}
		Said(W->TestAct(P.Num() > 1 && P[1] == TEXT("alt")));
		LogBuild(TEXT("after it"));
		return true;
	}
	if (Verb == TEXT("hold") && P.Num() >= 2)
	{
		const double Seconds = FMath::Max(FCString::Atod(*P[1]), 0.1);
		W->TestHoldAct(Seconds);
		Wait = Seconds + 1.0;
		Said(FString::Printf(TEXT("holding the work button on %s for %.1f s"), *W->Describe(), Seconds));
		return true;
	}
	if (Verb == TEXT("f"))
	{
		Said(W->TestInteract());
		return true;
	}
	if (Verb == TEXT("walkto") && P.Num() >= 3)
	{
		// walkto:<x>:<y>[:<x>:<y>...]: walk (not put) through those points, world cm; the walker logs
		// each it reaches, or where it got stuck.
		TArray<FVector> Points;
		for (int32 I = 1; I + 1 < P.Num(); I += 2) Points.Add(FVector(FCString::Atod(*P[I]), FCString::Atod(*P[I + 1]), 0.0));
		Wait = W->TestWalkTo(Points);
		Said(FString::Printf(TEXT("walking %d point(s) from %.0f, %.0f (about %.0f s)"), Points.Num(), W->GetActorLocation().X, W->GetActorLocation().Y, Wait));
		return true;
	}
	if (Verb == TEXT("furn") && P.Num() >= 2)
	{
		TArray<FString> Args(P);
		Args.RemoveAt(0, 2);
		const FString Out = W->TestFurniture(P[1].ToLower(), Args);
		if (Out.StartsWith(TEXT("not "))) Warn(Out);
		else Said(Out);
		return true;
	}
	if (Verb == TEXT("v2fit") && P.Num() >= 3)
	{
		// [engine parts] "v2fit:SLOT:PART": would that V2 part go on bay N's bike now (the fit rule the wrench asks:
		// family, engine block, cross-brand twin, carb/pod order)? Logs "fits" or the reason.
		const FString Why = B->TestV2FitReason(TestBay, FName(*P[1].ToLower()), FName(*P[2].ToLower()));
		Said(FString::Printf(TEXT("v2fit bay %d %s %s: %s"), TestBay + 1, *P[1], *P[2], Why.IsEmpty() ? TEXT("fits") : *Why));
		return true;
	}
	if (Verb == TEXT("boughtname"))
	{
		// [V3 bikes] "boughtname": a bought bike (bay N's, else the first there is) given its class name back, then the
		// load's rename: logs "... now \"Simon's Ducati Multistrada V4 S\" ...: PASS" (or FAIL, or "not checked").
		const FString Out = B->TestBoughtName(TestBay);
		if (Out.EndsWith(TEXT("PASS"))) Said(Out);
		else Warn(Out);
		return true;
	}
	if (Verb == TEXT("order") && P.Num() >= 2)
	{
		Said(W->TestOrder(FName(*P[1])));
		LogBuild(TEXT("after the order"));
		return true;
	}
	if (Verb == TEXT("computer"))
	{
		// The parts computer's page: "computer" opens it, "computer:KIND[:PART[:order]]" picks a kind
		// (bikes, paint:bases, paint:tints or a part kind) and a model and orders it, "computer:close",
		// "computer:type:<style>" cuts the part lists to a bike type ("computer:type:all" for every type).
		if (P.Num() >= 2 && P[1] == TEXT("close"))
		{
			Said(W->TestComputer(NAME_None, NAME_None, false) + TEXT(" (closing)"));
			W->TestCloseComputer();
			return true;
		}
		// "computer:type:<style>" (or "computer:type:all"): the part lists cut to a bike type; "computer:type:size=2" (layout=, maker=, sort=) the engine list's filters.
		if (P.Num() >= 3 && P[1] == TEXT("type"))
		{
			Said(W->TestComputerType(P[2]));
			return true;
		}
		// (paint:bases has a colon in it: put it back together)
		FString KindText = P.Num() >= 2 ? P[1] : FString();
		int32 Next2 = 2;
		if (KindText == TEXT("paint") && P.Num() >= 3) { KindText += TEXT(":") + P[2]; Next2 = 3; }
		const FName KindName = KindText.IsEmpty() ? NAME_None : FName(*KindText);
		const FName PartName = P.Num() > Next2 ? FName(*P[Next2]) : NAME_None;
		const bool bOrder = P.Num() > Next2 + 1 && P[Next2 + 1] == TEXT("order");
		Said(W->TestComputer(KindName, PartName, bOrder));
		if (bOrder) LogBuild(TEXT("after the order"));
		return true;
	}
	if (Verb == TEXT("newbike"))
	{
		// The parts computer's New bike aisle: "newbike[:STYLE[:SLOT=PART]...][:order]" configures a
		// style's bike (cafe to start), puts those parts on, colours it and orders it built
		// (logo=ID, brand=NAME and font=ID put a badge on its tank; paint=own leaves it uncoloured, in its own colours).
		const FString Style = P.Num() >= 2 && !P[1].Contains(TEXT("=")) && P[1] != TEXT("order") ? P[1] : FString();
		TArray<FString> Swaps;
		bool bOrder = false;
		for (int32 I = 1; I < P.Num(); ++I)
		{
			if (P[I] == TEXT("order")) bOrder = true;
			else if (P[I].Contains(TEXT("="))) Swaps.Add(P[I]);
		}
		Said(W->TestNewBike(Style, Swaps, bOrder));
		if (bOrder) LogBuild(TEXT("after the order"));
		return true;
	}
	if (Verb == TEXT("colour") && P.Num() >= 2)
	{
		// The New bike page's colour picker: "colour:open:SLOT", "colour:sv:S:V", "colour:hue:H",
		// "colour:hex:RRGGBB", "colour:was", "colour:close".
		TArray<FString> Args(P);
		Args.RemoveAt(0);
		Said(W->TestColour(Args));
		return true;
	}
	if (Verb == TEXT("pump") || Verb == TEXT("fluid"))
	{
		// [fluids] pump:lift|fill[:seconds]|hang|burn[:litres]|state, fluid:carry:<kind or part>|set:<kind>:<0..1>|drop|log|slosh[:kick]
		// (ATorqueWalker::TestFluid); each logs the litres, the nozzle and the can's slosh.
		TArray<FString> Args;
		for (int32 I = 1; I < P.Num(); ++I) Args.Add(P[I].ToLower());
		const FString Out = W->TestFluid(Verb, Args, TestBay);
		if (Out.StartsWith(TEXT("not ")) || Out.StartsWith(TEXT("can't ")) || Out.StartsWith(TEXT("failed "))) Warn(Out);
		else Said(Out);
		return true;
	}
	if (Verb == TEXT("wheel") && P.Num() >= 2)
	{
		int32 Where = 0;
		if (P[1] == TEXT("rig")) Where = 1;
		else if (P[1] == TEXT("floor")) Where = 2;
		else if (P[1] == TEXT("wash")) Where = 3;
		else if (P[1] == TEXT("pump")) Where = 4;   // [fluids]
		Said(W->TestWheel(TestBay, Where));
		LogBuild(TEXT("after it"));
		return true;
	}
	if (Verb == TEXT("bench") && P.Num() >= 2)
	{
		// Step up to the mixing bench (its view) or back from it.
		Said(W->TestBench(P[1] == TEXT("on")));
		return true;
	}
	if (Verb == TEXT("paintlog"))
	{
		Said(B->PaintBay().Summary());
		return true;
	}
	if (Verb == TEXT("paint") && P.Num() >= 2)
	{
		// The mixing bay's requests, as the bench's rows and the tins' keys make them.
		const FString& What = P[1];
		const FTorquePaintBay& Bay = B->PaintBay();
		FTorqueShedRequest R;
		if (What == TEXT("pour") && P.Num() >= 4)
		{
			Said(W->TestPour(P[2], FCString::Atof(*P[3])));
			return true;
		}
		if (What == TEXT("stir"))
		{
			// An even mix: stirred in the bench's flushes until it's done (or a turn's worth, given less).
			float Left = P.Num() > 2 ? FCString::Atof(*P[2]) : 1.0f;
			FString Last;
			while (Left > 0.0f)
			{
				R.Kind = ETorqueShedAct::PaintStir;
				R.Amount = FMath::Min(Left, 0.25f);
				Last = W->TestPaint(R);
				Left -= 0.25f;
			}
			Said(Last);
			return true;
		}
		if (What == TEXT("newtin") && P.Num() >= 3) { R.Kind = ETorqueShedAct::PaintTinNew; R.Colour = TorquePaintMix::BaseIndex(P[2]); }
		else if (What == TEXT("tare")) R.Kind = ETorqueShedAct::PaintTare;
		else if (What == TEXT("addbase")) R.Kind = ETorqueShedAct::PaintAddBase;
		else if (What == TEXT("test")) R.Kind = ETorqueShedAct::PaintTest;
		else if (What == TEXT("shake")) R.Kind = ETorqueShedAct::PaintShake;
		else if (What == TEXT("empty")) R.Kind = ETorqueShedAct::PaintTinEmpty;
		else if (What == TEXT("save"))
		{
			R.Kind = ETorqueShedAct::PaintTinSave;
			R.Text = P.Num() > 2 ? P[2] : FString::Printf(TEXT("Mix %d"), Bay.Mixed + 1);
		}
		else if (What == TEXT("recipe") && P.Num() >= 3)
		{
			// The n-th card on the swatch wall (newest first); "eye" after it: match it by eye.
			const TArray<const FTorquePaintRecipe*> Cards = Bay.Swatches();
			const int32 N = FCString::Atoi(*P[2]);
			if (!Cards.IsValidIndex(N)) { Warn(TEXT("no such card")); return true; }
			R.Kind = ETorqueShedAct::PaintRecipe;
			R.Item = Cards[N]->Id;
			R.Colour = P.Num() > 3 && P[3] == TEXT("eye") ? 1 : 0;
		}
		else if (What == TEXT("target")) R.Kind = ETorqueShedAct::PaintTarget;
		else if (What == TEXT("buy") && P.Num() >= 3)
		{
			R.Kind = ETorqueShedAct::PaintBuy;
			R.Item = 1;
			const int32 Base = TorquePaintMix::BaseIndex(P[2]);
			R.Colour = Base != INDEX_NONE ? FTorquePaintBay::BaseStock(Base) : FTorquePaintBay::TintStock(TorquePaintMix::TintIndex(P[2]));
		}
		else if (What == TEXT("take") && P.Num() >= 3) { R.Kind = ETorqueShedAct::PaintTinTake; R.Item = Bay.TinInSlot(FCString::Atoi(*P[2])); }
		else if (What == TEXT("put") && P.Num() >= 3) { R.Kind = ETorqueShedAct::PaintTinPut; R.Item = FCString::Atoi(*P[2]); }
		else if (What == TEXT("tobench")) R.Kind = ETorqueShedAct::PaintTinBench;
		else if (What == TEXT("bin")) R.Kind = ETorqueShedAct::PaintTinBin;
		else if (What == TEXT("pick") && P.Num() >= 5)
		{
			// paint:pick:CUP:COLOUR:FINISH: cup 1 or 2 filled with a gun colour (0 ..) and finish, as [ and ] do.
			R.Kind = ETorqueShedAct::PaintCup;
			R.Item = FCString::Atoi(*P[2]) == 2 ? 1 : 0;
			// (COLOUR: a gun colour's number, or any colour as #RRGGBB, as the picker's colour square gives.)
			R.Colour = P[3].StartsWith(TEXT("#")) ? UTorqueBuildSubsystem::OwnColour(FColor::FromHex(P[3])) : FCString::Atoi(*P[3]);
			R.Finish = FName(*P[4].ToLower());
		}
		else if (What == TEXT("cup")) { R.Kind = ETorqueShedAct::PaintCup; R.Item = P.Num() >= 3 && P[2] == TEXT("2") ? 1 : 0; }   // paint:cup[:2]
		else if (What == TEXT("hook") && P.Num() >= 4)
		{
			// paint:hook:N:CM: spray booth hook N (1 .. 10) wound to CM off the floor.
			R.Kind = ETorqueShedAct::PaintHook;
			R.Item = FCString::Atoi(*P[2]) - 1;
			R.Amount = FCString::Atof(*P[3]);
		}
		else { Warn(TEXT("paint what? newtin:W, pour:PB:40, stir, tare, addbase, test, shake, empty, save[:name], recipe:N[:eye], target, buy:CODE, take:N, put:N, tobench, bin, cup[:2], pick:CUP:COLOUR:FINISH, hook:N:CM")); return true; }
		Said(W->TestPaint(R));
		return true;
	}
	if (Verb == TEXT("radio") && P.Num() >= 3 && P[1] == TEXT("flip"))
	{
		// [radio flip] radio:flip:N: N stations clicked through (on from wherever it's tuned).
		FlipLeft = FMath::Clamp(FCString::Atoi(*P[2]), 1, 200);
		FlipStation = B->RadioStation();
		FlipClicks = 0;
		FlipWorst = 0.0;
		FlipLastReal = FlipNextAt = FPlatformTime::Seconds();
		Said(FString::Printf(TEXT("clicking through %d stations"), FlipLeft));
		return true;
	}
	if (Verb == TEXT("radio") && P.Num() >= 2 && P[1] == TEXT("check"))
	{
		// [radio flip] On air after the clicking, and no frame stuck while it went on.
		const FString Now = ATorqueShedRadio::NowPlaying(World).Replace(TEXT("\n"), TEXT(" / "));
		const bool bStuck = FlipWorst > 0.5;
		const bool bOffAir = Now == TEXT("Off") || Now.Contains(TEXT("Tuning in")) || Now.Contains(TEXT("No signal"));
		if (bStuck || bOffAir)
		{
			UE_LOG(LogTemp, Error, TEXT("Torque test: %s: RADIO CHECK FAILED: %s (longest frame %.0f ms over %d changes; %s)"), *S,
				bStuck ? TEXT("the game stalled while the station changed") : TEXT("not on air after the clicking (is the PC online?)"),
				1000.0 * FlipWorst, FlipClicks, *Now);
		}
		else Said(FString::Printf(TEXT("ok: on air, longest frame %.0f ms over %d changes: %s"), 1000.0 * FlipWorst, FlipClicks, *Now));
		return true;
	}
	if (Verb == TEXT("radio"))
	{
		// What the shed radio's playing (its station and song, or why not).
		Said(ATorqueShedRadio::NowPlaying(World).Replace(TEXT("\n"), TEXT(" / ")));
		return true;
	}
	if (Verb == TEXT("tv"))
	{
		// [tv] tv: each wall TV's channel; tv:N: TV N (1 .. 5) on to its next channel, as right mouse at it;
		// tv:video:ID[:N]: the YouTube video (an id), as Ctrl+V at a TV, and TV N (1 .. 5, default 1:
		// the back wall's leftmost, over bay 1) put on YouTube.
		if (P.Num() >= 3 && P[1] == TEXT("video"))
		{
			FTorqueShedRequest V;
			V.Kind = ETorqueShedAct::TvVideo;
			V.Text = TorqueShedTv::VideoId(P[2]);
			FString WhyNot;
			if (!B->Request(V, WhyNot)) { Warn(TEXT("tv: ") + WhyNot); return true; }
			FTorqueShedRequest R;
			R.Kind = ETorqueShedAct::TvChannel;
			R.Item = FMath::Clamp(P.Num() >= 4 ? FCString::Atoi(*P[3]) - 1 : 0, 0, TorqueShedTv::Tvs - 1);
			R.Colour = TorqueShedTv::YouTube;
			if (!B->Request(R, WhyNot)) { Warn(TEXT("tv: ") + WhyNot); return true; }
		}
		else if (P.Num() >= 2)
		{
			FTorqueShedRequest R;
			R.Kind = ETorqueShedAct::TvChannel;
			R.Item = FCString::Atoi(*P[1]) - 1;
			R.Colour = TorqueShedTv::Next(R.Item, B->TvChannel(R.Item));
			FString WhyNot;
			if (!B->Request(R, WhyNot)) { Warn(TEXT("tv: ") + WhyNot); return true; }
		}
		FString Line;
		for (int32 T = 0; T < TorqueShedTv::Tvs; ++T)
			Line += FString::Printf(TEXT("%sTV %d: %s"), T == 0 ? TEXT("") : TEXT("; "), T + 1, TorqueShedTv::Name(B->TvChannel(T)));
		Line += FString::Printf(TEXT("; video %s"), B->TvVideo().IsEmpty() ? TEXT("none") : *B->TvVideo());
		Said(Line);
		return true;
	}
	if (Verb == TEXT("lifts"))
	{
		// Each lift: up or down as the shed has it, how high it's got, and the test bay's bike's height.
		FString Line;
		for (int32 L = 0; L <= UTorqueBuildSubsystem::WashLift; ++L)
		{
			if (!UTorqueBuildSubsystem::IsLift(L)) continue;
			const ATorqueBikeLift* Lift = ATorqueBikeLift::Find(World, L);
			Line += FString::Printf(TEXT("%s%s %s %.0f cm"), Line.IsEmpty() ? TEXT("") : TEXT("; "), *UTorqueBuildSubsystem::LiftName(L),
				B->LiftUp(L) ? TEXT("up") : TEXT("down"), Lift ? Lift->Height() : -1.0);
		}
		for (TActorIterator<ATorqueShedBike> It(World); It; ++It)
			if (It->Bay == TestBay)
				Line += FString::Printf(TEXT("; bay %d's bike at z %.1f (on lift %d)"), TestBay + 1, It->GetActorLocation().Z, B->LiftOf(TestBay));
		Said(Line);
		return true;
	}
	if (Verb == TEXT("bikelog"))
	{
		// Where the bike's ended up once it's settled (after a wait), and how it's standing.
		Said(W->BikeWhere(TestBay));
		return true;
	}
	if (Verb == TEXT("strap") && P.Num() >= 2)
	{
		// One of the rig's four posts, looked at from outside the rig (the bike behind it), and the
		// work button: done up if it was undone, undone if it was done up.
		const int32 Point = FMath::Clamp(FCString::Atoi(*P[1]), 0, 3);
		const FName Name(*FString::Printf(TEXT("dyno_strap_%d"), Point));
		const FTorquePlace* Place = TorqueShedLayout::FindPlace(Name);
		if (!Place) { Warn(TEXT("no such strap post")); return true; }
		const FVector At = Place->Box.GetCenter() + FVector(0.0, 0.0, Place->Box.GetExtent().Z * 0.6);
		const FVector Away(At.X < 0.0 ? -1.0 : 1.0, 0.0, 0.0);
		const FString Seen = W->TestLookAt(At, Away, 75.0);
		if (W->TestTargetPlace() != Name) { Warn(TEXT("couldn't get a look at it: saw ") + Seen); return true; }
		Said(W->TestAct());
		Said(FString::Printf(TEXT("%d of 4 straps done up"), B->DynoRoom().StrapsDone()));
		return true;
	}
	if (Verb == TEXT("fan") || Verb == TEXT("lights") || Verb == TEXT("switch"))
	{
		// fan:on|off, lights:on|off: the switch by the dyno room's door, flicked (F) if it isn't so
		// already; switch:fan|lights flicks it either way.
		const bool bFan = Verb == TEXT("fan") || (Verb == TEXT("switch") && P.Num() >= 2 && P[1] == TEXT("fan"));
		const bool bNow = bFan ? B->DynoRoom().bFan : B->DynoRoom().bLights;
		if (Verb != TEXT("switch") && P.Num() >= 2 && (P[1] == TEXT("on")) == bNow)
		{
			Said(bNow ? TEXT("already on") : TEXT("already off"));
			return true;
		}
		const FName Name = bFan ? FName(TEXT("dyno_fan")) : FName(TEXT("dyno_lights"));
		const FTorquePlace* Place = TorqueShedLayout::FindPlace(Name);
		if (!Place) { Warn(TEXT("no such switch")); return true; }
		const FString Seen = W->TestLookAt(Place->Box.GetCenter(), FVector(0.0, -1.0, 0.0), 70.0);
		if (W->TestTargetPlace() != Name) { Warn(TEXT("couldn't get a look at it: saw ") + Seen); return true; }
		Said(W->TestInteract());
		const bool bAfter = bFan ? B->DynoRoom().bFan : B->DynoRoom().bLights;
		Said(bAfter ? TEXT("now on") : TEXT("now off"));
		return true;
	}
	if (Verb == TEXT("shedlights") || Verb == TEXT("rollerdoor") || Verb == TEXT("extinguisher"))
	{
		// [kit] shedlights:on|off, rollerdoor:up|down: F at the switch boxes right of the roller door
		// (if it isn't so already); extinguisher:take|spray|stop|put: F at it, the work button held
		// or let go, F to put it back.
		const FString Arg = P.Num() >= 2 ? P[1] : FString();
		if (Verb == TEXT("extinguisher") && (Arg == TEXT("spray") || Arg == TEXT("stop")))
		{
			FTorqueShedRequest R;
			R.Kind = ETorqueShedAct::ExtinguisherSpray;
			R.Item = Arg == TEXT("spray") ? 1 : 0;
			FString WhyNot;
			if (!B->Request(R, WhyNot)) Warn(WhyNot);
			else Said(Arg == TEXT("spray") ? TEXT("spraying") : TEXT("stopped"));
			return true;
		}
		if (Verb == TEXT("extinguisher") && Arg == TEXT("put"))
		{
			FTorqueShedRequest R;
			R.Kind = ETorqueShedAct::Extinguisher;
			R.Item = 0;
			FString WhyNot;
			if (!B->Request(R, WhyNot)) Warn(WhyNot);
			else Said(TEXT("put back"));
			return true;
		}
		const bool bLights = Verb == TEXT("shedlights");
		if (!bLights && Verb == TEXT("rollerdoor") && (Arg == TEXT("up")) == B->DoorUp()) { Said(TEXT("already so")); return true; }
		if (bLights && (Arg == TEXT("on")) == B->ShedLightsOn()) { Said(TEXT("already so")); return true; }
		const FName Name = Verb == TEXT("extinguisher") ? FName(TEXT("extinguisher")) : (bLights ? FName(TEXT("shed_lights")) : FName(TEXT("door_button")));
		const FTorquePlace* Place = TorqueShedLayout::FindPlace(Name);
		if (!Place) { Warn(TEXT("no such place")); return true; }
		const FVector Away = Verb == TEXT("extinguisher") ? FVector(1.0, 0.0, 0.0) : FVector(0.0, -1.0, 0.0);
		const FString Seen = W->TestLookAt(Place->Box.GetCenter(), Away, 80.0);
		if (W->TestTargetPlace() != Name) { Warn(TEXT("couldn't get a look at it: saw ") + Seen); return true; }
		Said(W->TestInteract());
		Said(FString::Printf(TEXT("lights %s, door %s, extinguisher held by %d"), B->ShedLightsOn() ? TEXT("on") : TEXT("off"),
			B->DoorUp() ? TEXT("up") : TEXT("down"), B->ExtinguisherHeldBy()));
		return true;
	}
	if (Verb == TEXT("standmove") && P.Num() >= 3)
	{
		// [kit] standmove:<x>:<y>[:<yaw>]: take hold of the engine stand and let go of it there.
		FTorqueShedRequest R;
		R.Kind = ETorqueShedAct::GrabStand;
		FString WhyNot;
		if (!B->Request(R, WhyNot)) { Warn(WhyNot); return true; }
		R.Kind = ETorqueShedAct::ReleaseStand;
		R.Place = FTransform(FRotator(0.0, P.Num() >= 4 ? FCString::Atod(*P[3]) : 0.0, 0.0), FVector(FCString::Atod(*P[1]), FCString::Atod(*P[2]), 0.0));
		if (!B->Request(R, WhyNot)) { Warn(WhyNot); return true; }
		Said(FString::Printf(TEXT("engine stand at (%.0f, %.0f)"), B->StandTransform().GetLocation().X, B->StandTransform().GetLocation().Y));
		return true;
	}
	if (Verb == TEXT("dynorun"))
	{
		// F at the dyno desk, then wait out the run (dynorun:mid stops about 60% of the way in, for a
		// shot of the graph growing).
		const FTorquePlace* Place = TorqueShedLayout::FindPlace(TEXT("dyno_desk"));
		if (!Place) { Warn(TEXT("no dyno desk")); return true; }
		const FVector At = Place->Box.GetCenter() + FVector(0.0, 0.0, Place->Box.GetExtent().Z);
		const FString Seen = W->TestLookAt(At, FVector(-1.0, 0.0, 0.0), 90.0);
		if (W->TestTargetPlace() != FName(TEXT("dyno_desk"))) { Warn(TEXT("couldn't get a look at the desk: saw ") + Seen); return true; }
		const int32 Bay = B->DynoBay();
		const int32 Before = Bay != INDEX_NONE && B->HasDynoRun(Bay) ? B->DynoRunOf(Bay).N : 0;
		// F opens the desk's page (tuning_computer.gd); its Run the dyno starts the run.
		const bool bWasUp = W->AtDesk();
		if (!bWasUp) Said(W->TestInteract());
		Said(W->TestDesk(TEXT("run"), FString(), 0.0f));
		if (!bWasUp) W->TestDesk(TEXT("close"), FString(), 0.0f);
		if (Bay == INDEX_NONE || !B->HasDynoRun(Bay) || B->DynoRunOf(Bay).N == Before) { Warn(TEXT("no run started")); return true; }
		const float Length = TorqueShedPower::RunTime(B->DynoRunOf(Bay));
		const bool bMid = P.Num() >= 2 && P[1] == TEXT("mid");
		Wait = bMid ? Length * 0.6 : Length + 1.0;
		Said(FString::Printf(TEXT("run %d started, %.1f s long"), B->DynoRunOf(Bay).N, Length));
		return true;
	}
	if (Verb == TEXT("desk") || Verb == TEXT("tune"))
	{
		// The dyno desk's page: desk[:open|close|log], desk:tab:<name>, tune:<key>:<value|stock>.
		FString What = P.Num() >= 2 ? P[1] : FString(TEXT("log"));
		FString Key;
		float Value = 0.0f;
		if (Verb == TEXT("desk") && What == TEXT("tab")) Key = P.Num() >= 3 ? P[2] : FString();
		if (Verb == TEXT("tune"))
		{
			if (P.Num() < 3) { Warn(TEXT("tune:<key>:<value|stock>")); return true; }
			Key = P[1];
			What = P[2] == TEXT("stock") ? TEXT("stock") : TEXT("set");
			Value = FCString::Atof(*P[2]);
		}
		Said(W->TestDesk(What, Key, Value));
		return true;
	}
	if (Verb == TEXT("dynolog"))
	{
		// The rig's bike's runs, once the latest has finished playing.
		float Rpm = 0.0f, Progress = 0.0f;
		int32 Gear = 0;
		if (ATorqueDynoRoom::Live(World, Rpm, Gear, Progress)) return false;   // still running: try again in a second
		const int32 Bay = B->DynoBay();
		if (Bay == INDEX_NONE || !B->HasDynoRun(Bay)) { Warn(TEXT("no runs on the rig's bike")); return true; }
		for (const FTorqueDynoRun& Run : B->Bike(Bay).DynoRuns)
		{
			FString Line = FString::Printf(TEXT("bay %d run %d: %.1f hp @ %.0f rpm, %.1f Nm @ %.0f rpm, limiter %.0f rpm, engine %.0f C, heat %.2f"),
				Bay + 1, Run.N, Run.PeakHp, Run.PeakHpRpm, Run.PeakNm, Run.PeakNmRpm, Run.Redline, Run.TempC, Run.Heat);
			Line += Run.bFan ? TEXT(", fan on") : TEXT(", fan off");
			Said(Line);
		}
		return true;
	}
	if (Verb == TEXT("georeload"))
	{
		Said(B->TestReload());
		const bool bOk = TorqueFlow::BackToShed(World);
		Said(bOk ? TEXT("opening the shed again") : TEXT("couldn't open the shed again (no shed map, or a client)"));
		return true;
	}
	// [drone] drone:up | drone:shot | drone:set:<zoom|ev|fstop|filter|pitch|yaw>:<value> | drone:fly:<x>:<y>:<z> (cm)
	// | drone:status | drone:land; album:open | album:print:<n> (0 the newest) | album:close
	if (Verb == TEXT("drone") && P.Num() >= 2)
	{
		const FString& What = P[1];
		ATorqueDrone* D = ATorqueDrone::For(W->GetController());
		if (What == TEXT("up"))
		{
			FString Why;
			if (D) Said(TEXT("the drone's already up"));
			else if (ATorqueDrone::Launch(W, Why) && ATorqueDrone::For(W->GetController())) Said(ATorqueDrone::For(W->GetController())->TestStatus());
			else Warn(TEXT("the drone didn't go up: ") + Why);
			return true;
		}
		if (!D)
		{
			Warn(TEXT("the drone isn't up (drone:up first)"));
			return true;
		}
		if (What == TEXT("shot")) Said(D->TestShot());
		else if (What == TEXT("set") && P.Num() >= 4) Said(D->TestSet(P[2], FCString::Atod(*P[3])));
		else if (What == TEXT("fly") && P.Num() >= 5) Said(D->TestFly(FVector(FCString::Atod(*P[2]), FCString::Atod(*P[3]), FCString::Atod(*P[4]))));
		else if (What == TEXT("status")) Said(D->TestStatus());
		else if (What == TEXT("land"))
		{
			D->Land();
			Said(TEXT("the drone's back down"));
		}
		else Warn(TEXT("drone: up, shot, set:<what>:<value>, fly:<x>:<y>:<z>, status or land"));
		return true;
	}
	if (Verb == TEXT("album") && P.Num() >= 2)
	{
		const FString& What = P[1];
		if (What == TEXT("open"))
		{
			ATorquePhotoAlbum::Open(W);
			if (ATorquePhotoAlbum* A = ATorquePhotoAlbum::For(W->GetController())) Said(A->TestStatus());
			else Warn(TEXT("the album didn't open"));
			return true;
		}
		ATorquePhotoAlbum* A = ATorquePhotoAlbum::For(W->GetController());
		if (!A)
		{
			Warn(TEXT("the album isn't open (album:open first)"));
			return true;
		}
		if (What == TEXT("print")) Said(A->TestPrint(P.Num() > 2 ? FCString::Atoi(*P[2]) : 0));
		else if (What == TEXT("close"))
		{
			A->Close();
			Said(TEXT("album closed"));
		}
		else Said(A->TestStatus());
		return true;
	}
	// decal:open | decal:place:<slot>:<what>:<side +1/-1> | decal:save | decal:exit | decal:check:<slot>
	// (what: a library id, or text=<face>=<words>, as ':' splits the verb)
	if (Verb == TEXT("decal") && P.Num() >= 2)
	{
		const FString& What = P[1];
		ATorqueDecalMode* Dm = ATorqueDecalMode::For(W->GetController());
		if (What == TEXT("open"))
		{
			FString Why;
			if (Dm) Said(TEXT("already open"));
			else if (ATorqueDecalMode::Open(W, TestBay, Why)) Said(FString::Printf(TEXT("decal mode open on bay %d"), TestBay + 1));
			else Warn(TEXT("refused: ") + Why);
			return true;
		}
		// decal:helmet: Settings > Profile > Helmet decals (the helmet's own page), for decal:place:helmet:...
		if (What == TEXT("helmet"))
		{
			ATorquePlayerController* HPC = Cast<ATorquePlayerController>(W->GetController());
			if (Dm) Said(TEXT("already open"));
			else if (!HPC) Warn(TEXT("refused: no player controller"));
			else
			{
				HPC->TestMenu(TEXT("profile:helmet"));
				HPC->OpenHelmetDecals();
				if (ATorqueDecalMode* Hm = ATorqueDecalMode::For(HPC); Hm && Hm->IsHelmetOnly()) Said(TEXT("helmet decals open"));
				else Warn(TEXT("refused: the helmet's decals didn't open"));
			}
			return true;
		}
		if (What == TEXT("check"))
		{
			const FName Slot(P.Num() > 2 ? *P[2] : TEXT("tank"));
			const FString Now = Slot == FName(TEXT("helmet")) ? TorqueDecals::MyHelmet() : B->DecalsOf(TestBay, Slot);
			const std::vector<TorqueFit::Decals::Decal> L = TorqueFit::Decals::Parse(TorqueDecals::ToStd(Now));
			if (!L.empty()) Said(FString::Printf(TEXT("Decals survived: yes, %d on the %s"), (int32)L.size(), *Slot.ToString()));
			else Warn(FString::Printf(TEXT("Decals survived: NO, the %s has %s"), *Slot.ToString(), Now.IsEmpty() ? TEXT("none") : *Now));
			return true;
		}
		if (!Dm)
		{
			Warn(TEXT("decal mode isn't open (decal:open first)"));
			return true;
		}
		if (What == TEXT("place") && P.Num() >= 4)
		{
			const FString Pick = P[3].Replace(TEXT("="), TEXT(":"));
			const int32 Side = P.Num() > 4 && P[4].StartsWith(TEXT("-")) ? -1 : 1;
			const FString R = Dm->TestPlace(FName(*P[2]), Pick, Side);
			if (R.Contains(TEXT(" on the "))) Said(R);
			else Warn(R);
			return true;
		}
		if (What == TEXT("save"))
		{
			Said(Dm->TestSave());
			return true;
		}
		if (What == TEXT("exit"))
		{
			Dm->TestExit();
			Said(TEXT("decal mode closed"));
			return true;
		}
	}
	if (Verb == TEXT("geo") && P.Num() >= 2)
	{
		const FString& What = P[1];
		ATorqueGeometryMode* G = ATorqueGeometryMode::For(W->GetController());
		if (What == TEXT("open"))
		{
			FString Why;
			if (G) Said(TEXT("already open"));
			else if (ATorqueGeometryMode::Open(W, TestBay, Why)) Said(FString::Printf(TEXT("geometry mode open on bay %d"), TestBay + 1));
			else Warn(TEXT("refused: ") + Why);
			return true;
		}
		if (What == TEXT("check"))
		{
			const FString Now = B->Exists(TestBay) ? B->Bike(TestBay).Geo : FString();
			const bool bSame = !GeoSent.IsEmpty() && Now == GeoSent;
			if (bSame) Said(TEXT("Geo survived: yes, the bay's fit is the one saved: ") + Now);
			else Warn(FString::Printf(TEXT("Geo survived: NO. Sent %s, the bay has %s"), GeoSent.IsEmpty() ? TEXT("nothing") : *GeoSent,
				Now.IsEmpty() ? TEXT("nothing") : *Now));
			// And drawn with it: each moved slot's first part, from where it'd be without the fit.
			for (TActorIterator<ATorqueShedBike> It(World); It; ++It)
			{
				if (It->Bay != TestBay) continue;
				TSet<FName> Seen;
				for (int32 I = 0; I < It->Parts.Num() && I < It->FitView.Rest.Num(); ++I)
				{
					const UStaticMeshComponent* C = It->Parts[I];
					const FName Slot = C ? TorqueShedModel::SlotTag(C) : NAME_None;
					if (Slot.IsNone() || Seen.Contains(Slot) || !Now.Contains(FString::Printf(TEXT("\"%s\""), *Slot.ToString()))) continue;
					Seen.Add(Slot);
					const FVector D = C->GetRelativeLocation() - It->FitView.Rest[I].GetLocation();
					Said(FString::Printf(TEXT("%s drawn moved by (%.1f, %.1f, %.1f) cm (bike's frame: forward, right, up)"), *Slot.ToString(), D.X, D.Y, D.Z));
				}
			}
			return true;
		}
		if (!G) { Warn(TEXT("geometry mode isn't open (geo:open first)")); return true; }
		if (What == TEXT("rig") && P.Num() >= 4) { Said(G->TestRig(P[2], FCString::Atod(*P[3]))); return true; }
		if (What == TEXT("move") && P.Num() >= 6)
		{
			Said(G->TestMove(FName(*P[2]), FVector(FCString::Atod(*P[3]), FCString::Atod(*P[4]), FCString::Atod(*P[5]))));
			return true;
		}
		if (What == TEXT("select") && P.Num() >= 3) { Said(G->TestSelect(FName(*P[2]))); return true; }
		if (What == TEXT("save")) { GeoSent = G->TestSave(); Said(TEXT("saved: ") + GeoSent); return true; }
		if (What == TEXT("exit")) { G->TestExit(); Said(TEXT("left geometry mode")); return true; }
		Warn(TEXT("geo what? open, rig, move, select, save, exit, check"));
		return true;
	}
	Warn(TEXT("unknown step (see TorqueShedTest.h)"));
	return true;
}

void UTorqueShedTest::OutlineShotAsk()
{
	// [outline test] One screenshot of the next drawn frame, handed to us instead of saved.
	OutlineShotDone();
	OutlineShotHandle = UGameViewportClient::OnScreenshotCaptured().AddWeakLambda(this,
		[this](int32 /*ShotW*/, int32 /*ShotH*/, const TArray<FColor>& Colours)
		{
			OutlineShot = Colours;
			bOutlineShot = true;
		});
	FScreenshotRequest::RequestScreenshot(false);
}

void UTorqueShedTest::OutlineShotDone()
{
	// Unbound straight after, or every later shot:ui would come here instead of to a file.
	if (OutlineShotHandle.IsValid()) UGameViewportClient::OnScreenshotCaptured().Remove(OutlineShotHandle);
	OutlineShotHandle.Reset();
	bOutlineShot = false;
	OutlineShotWaits = 0;
}

// --- [co-op join] Two copies, one hosting and one joined (Tools/coop_join_test.ps1) ----------------------
// Build 169: a friend joined beenster's shed, saw it and couldn't move or do anything, so they never
// rode together. These steps prove a joined player is handed their walker, can walk, is seen walking
// by the host, and follows the host onto a Ride UK journey on a bike of their own.

bool UTorqueShedTest::RunCoopStep(const TArray<FString>& P, const FString& S)
{
	UWorld* World = GetGameInstance()->GetWorld();
	const FString What = P.Num() > 1 ? P[1].ToLower() : FString(TEXT("check"));
	auto Pass = [&S](const FString& Text) { UE_LOG(LogTemp, Log, TEXT("Torque test: %s: COOP TEST PASS: %s"), *S, *Text); };
	auto Fail = [&S](const FString& Text) { UE_LOG(LogTemp, Warning, TEXT("Torque test: %s: COOP TEST FAILED: %s"), *S, *Text); };
	auto Done = [this]() { CoopWaited = 0; bCoopWalking = false; CoopSeen.Reset(); CoopRideStage = 0; return true; };
	APlayerController* PC = World ? World->GetFirstPlayerController() : nullptr;
	ATorquePlayerController* TPC = Cast<ATorquePlayerController>(PC);
	const AGameStateBase* GS = World ? World->GetGameState() : nullptr;
	const int32 Players = GS ? GS->PlayerArray.Num() : 0;
	// (each call that isn't done waits a second: Step tries again)
	if (What == TEXT("players"))
	{
		const int32 Want = P.Num() > 2 ? FCString::Atoi(*P[2]) : 2;
		const int32 Limit = P.Num() > 3 ? FCString::Atoi(*P[3]) : 180;
		if (Players >= Want) { Pass(FString::Printf(TEXT("%d players in after %d s"), Players, CoopWaited)); return Done(); }
		if (++CoopWaited > Limit) { Fail(FString::Printf(TEXT("only %d of %d players after %d s"), Players, Want, Limit)); return Done(); }
		return false;
	}
	if (What == TEXT("check"))
	{
		// A joined copy starts in an empty world while it connects: wait to be in, with a pawn.
		// (round 173: a check straight after joining found the spectator, not yet our walker: asked
		// again each second until nothing stops us, and only failed after 90 s of it)
		const bool bIn = World && World->GetNetMode() != NM_Standalone && PC && PC->GetPawn() && GS;
		FString Problem;
		const FString State = TPC ? TPC->JoinState(&Problem) : FString(TEXT("no player controller"));
		if ((!bIn || !TPC || !Problem.IsEmpty()) && ++CoopWaited <= 90) return false;
		if (!TPC) { Fail(TEXT("no player controller")); return Done(); }
		if (!bIn) Problem = Problem.IsEmpty() ? FString(TEXT("never in a co-op game with a pawn after 90 s")) : Problem;
		if (Problem.IsEmpty()) Pass(State);
		else Fail(State + TEXT("; ") + Problem);
		return Done();
	}
	if (What == TEXT("walk"))
	{
		ATorqueWalker* W = Walker();
		if (!bCoopWalking)
		{
			if (!W)
			{
				if (++CoopWaited <= 60) return false;
				Fail(TEXT("no walker of ours to walk"));
				return Done();
			}
			CoopWant = P.Num() > 2 ? FCString::Atod(*P[2]) : 300.0;
			CoopFrom = W->GetActorLocation();
			const FVector To = CoopFrom + TSTI::TowardsMiddle(CoopFrom) * CoopWant;
			W->TestWalkTo({FVector(To.X, To.Y, CoopFrom.Z)});
			bCoopWalking = true;
			CoopWaited = 0;
			UE_LOG(LogTemp, Log, TEXT("Torque test: %s: walking %.0f cm from %s"), *S, CoopWant, *CoopFrom.ToCompactString());
			return false;
		}
		const double Moved = W ? FVector::Dist2D(W->GetActorLocation(), CoopFrom) : 0.0;
		if (W && Moved >= CoopWant * 0.6) { Pass(FString::Printf(TEXT("walked %.0f cm in %d s"), Moved, CoopWaited)); return Done(); }
		if (++CoopWaited > 20)
		{
			FString Problem;
			const FString State = TPC ? TPC->JoinState(&Problem) : FString(TEXT("no player controller"));
			Fail(FString::Printf(TEXT("only %.0f cm of %.0f in 20 s; %s%s"), Moved, CoopWant, *State, Problem.IsEmpty() ? TEXT("") : *(TEXT("; ") + Problem)));
			return Done();
		}
		return false;
	}
	if (What == TEXT("seen"))
	{
		const double Want = P.Num() > 2 ? FCString::Atod(*P[2]) : 150.0;
		if (!World) return false;
		for (TActorIterator<APawn> It(World); It; ++It)
		{
			if (It->IsLocallyControlled() || !It->GetPlayerState()) continue;
			const FString Who = It->GetPlayerState()->GetPlayerName();
			const FVector* From = CoopSeen.Find(Who);
			if (!From) { CoopSeen.Add(Who, It->GetActorLocation()); continue; }
			const double Moved = FVector::Dist2D(*From, It->GetActorLocation());
			if (Moved >= Want) { Pass(FString::Printf(TEXT("%s seen to move %.0f cm"), *Who, Moved)); return Done(); }
		}
		if (++CoopWaited > 90) { Fail(FString::Printf(TEXT("no other player seen to move %.0f cm in 90 s (%d seen)"), Want, CoopSeen.Num())); return Done(); }
		return false;
	}
	if (What == TEXT("ride"))
	{
		UTorqueWorldSubsystem* WS = GetGameInstance()->GetSubsystem<UTorqueWorldSubsystem>();
		if (!WS || !TPC || !World) { Fail(TEXT("no world subsystem or player controller")); return Done(); }
		if (World->GetNetMode() != NM_ListenServer && CoopRideStage < 2) { Fail(TEXT("coop:ride is the host's step")); return Done(); }
		++CoopWaited;
		if (CoopRideStage == 0)
		{
			// The journey as rideuk's specs give it, shared as the Route planner shares it (everyone's game plans it).
			TorqueWorld::RouteRequest Want;
			Want.Pins = {{54.3040, -2.1965, "Hawes"}, {54.3103, -1.8290, "Leyburn"}};
			FString Title = TEXT("Hawes to Leyburn");
			const FString Spec = P.Num() > 2 ? P[2] : FString();
			if (Spec.Equals(TEXT("buttertubs"), ESearchCase::IgnoreCase))
			{
				Want.Pins.back() = {54.3792, -2.1652, "Thwaite"};
				Title = TEXT("Hawes to Thwaite over the Buttertubs");
			}
			else if (!Spec.IsEmpty() && TorqueWorld::Route::FromCode(TCHAR_TO_UTF8(*Spec), Want)) Title = TEXT("Ride UK");
			if (!TorqueWorld::Route::IsStyle(Want.Mode)) Want.Mode = "main";
			CoopRideCode = UTF8_TO_TCHAR(TorqueWorld::Route::CodeOf(Want).c_str());
			if (ATorquePlayerState* PS = TPC->GetPlayerState<ATorquePlayerState>()) PS->ServerSetRideJourney(CoopRideCode, Title);
			if (!WS->StartJourney(Want, Title, false)) { Fail(TEXT("the host couldn't start planning the journey")); return Done(); }
			if (UTorqueBuildSubsystem* RB = UTorqueBuildSubsystem::Of(World); RB && RB->Exists(TestBay)) RB->SetMyBike(TestBay);
			CoopRideStage = 1;
			UE_LOG(LogTemp, Log, TEXT("Torque test: %s: journey '%s' shared (%s); waiting for everyone to plan it"), *S, *Title, *CoopRideCode);
			return false;
		}
		if (CoopRideStage == 1)
		{
			const FString Waiting = TPC->RideWaitingFor();
			if (WS->IsPlanningRide() || !Waiting.IsEmpty())
			{
				if (CoopWaited > 600) { Fail(FString::Printf(TEXT("never ready to set off after 10 minutes (waiting for %s; %s)"), Waiting.IsEmpty() ? TEXT("the host's own plan") : *Waiting, *WS->RideNote())); return Done(); }
				return false;
			}
			const std::shared_ptr<TorqueWorld::RidePlan> Made = WS->PreviewPlan();
			if (!Made || !Made->Ok || CoopRideCode != UTF8_TO_TCHAR(TorqueWorld::Route::CodeOf(Made->Request).c_str()))
			{
				Fail(TEXT("the host's plan of the journey failed: ") + WS->RideNote());
				return Done();
			}
			if (!WS->RidePreview()) { Fail(TEXT("the host couldn't set off: ") + WS->RideNote()); return Done(); }
			CoopRideStage = 2;
			CoopWaited = 0;
			UE_LOG(LogTemp, Log, TEXT("Torque test: %s: everyone planned it; the host sets off with %d players"), *S, Players);
			return false;
		}
		// Set off: everyone on Ride UK, each on a bike of their own.
		int32 Riders = 0;
		if (World->GetMapName().Contains(TEXT("RideUK")))
			for (TActorIterator<ATorqueBikePawn> It(World); It; ++It)
				if (It->GetPlayerState()) ++Riders;
		if (Riders >= Players && Players > 0) { Pass(FString::Printf(TEXT("%d riders on Ride UK, %d s after setting off"), Riders, CoopWaited)); return Done(); }
		if (CoopWaited > 300) { Fail(FString::Printf(TEXT("%d of %d players on a bike on Ride UK after 5 minutes (map %s)"), Riders, Players, *World->GetMapName())); return Done(); }
		return false;
	}
	if (What == TEXT("onride"))
	{
		const int32 Limit = P.Num() > 2 ? FCString::Atoi(*P[2]) : 600;
		const ATorqueBikePawn* Bike = PC ? Cast<ATorqueBikePawn>(PC->GetPawn()) : nullptr;
		const bool bOn = World && World->GetMapName().Contains(TEXT("RideUK")) && Bike && Bike->IsLocallyControlled();
		if (bOn)
		{
			FString Problem;
			const FString State = TPC ? TPC->JoinState(&Problem) : FString();
			if (Problem.IsEmpty()) Pass(FString::Printf(TEXT("on Ride UK on our own bike after %d s: %s"), CoopWaited, *State));
			else Fail(State + TEXT("; ") + Problem);
			return Done();
		}
		if (++CoopWaited > Limit)
		{
			FString Problem;
			const FString State = TPC ? TPC->JoinState(&Problem) : FString(TEXT("no player controller"));
			Fail(FString::Printf(TEXT("never on Ride UK on our own bike in %d s: %s%s"), Limit, *State, Problem.IsEmpty() ? TEXT("") : *(TEXT("; ") + Problem)));
			return Done();
		}
		return false;
	}
	if (What == TEXT("stay"))
	{
		// [co-op join] (the host) carry on hosting while anyone else is still in, up to s seconds (900):
		// round 173's host quit while the guest was still loading Ride UK and checking itself there.
		const int32 Limit = P.Num() > 2 ? FCString::Atoi(*P[2]) : 900;
		if (Players <= 1) { Pass(FString::Printf(TEXT("the others have left, after %d s"), CoopWaited)); return Done(); }
		if (++CoopWaited > Limit) { Fail(FString::Printf(TEXT("%d players still in after %d s"), Players, Limit)); return Done(); }
		return false;
	}
	UE_LOG(LogTemp, Warning, TEXT("Torque test: %s: unknown co-op step (players, check, walk, seen, ride, onride, stay)"), *S);
	return true;
}
