// Hands-off tests of the shed, for runs on the PC with nobody at the controls:
//   -TorqueShedAction=loop
// runs Torque Shed's loop end to end on bay 1's bike (see LoopSteps in the .cpp): unbolt the
// exhaust with the wrench, take it off, restore it on the repair bench, spray it, pressure wash it
// in the wash bay, put it on the workbench, order a slip-on from the parts computer, unpack the
// box, fit it and bolt it up, ride out (Buttertubs, showing the slip-on) and come back. Or give the
// steps yourself, separated by commas. Each runs about two seconds after the last (four after a
// map has loaded), through the walker's own targeting, plan and request, as a player's would, and
// logs "Torque test: ..." lines:
//   loop                  the steps above
//   fab                   a scratch build that needs fabrication: a steel backbone frame set up in bay 3,
//                         finished as an mx with a 660 triple and no fork, a USD sport fork fitted (a
//                         job owed), the grinder and welder making it (fabricate), and a ride out on it.
//                         loop and fab can sit anywhere in a list; alone, they quit at the end
//   finish[:<style>][:<slot>=<part>|none]...  (a test shortcut, not a player's move) the bay's catalogue
//                         bike's empty slots filled from a style's reference bike (its own style if none
//                         is given) with those slots changed, and everything bolted up
//   fabricate             the repair tool on the frame once for each job the bike owes
//   dyno                  the dyno room on bay 1's bike: wheel it onto the rig, strap it at the four posts,
//                         a run with the fan on, the dyno desk's page (the map and ignition tuned and run
//                         again, the pressures, gearing, clickers and Weight tabs), one with the fan off,
//                         the big screen mid-run and after,
//                         the straps undone and the bike wheeled home (alone, it quits at the end)
//   booth                 the paint shop's spray bay on bay 1's bike: its exhaust restored, hung on a hook and
//                         sprayed with the gun (primer, gloss red, clear lacquer), the gun refused on the
//                         tank (off the hooks), the can on it, and the exhaust back on (alone, it quits at the end)
//   bay:<n>               the steps after work on bay n's bike (1-4; 1 to start with)
//   boughtname            [V3 bikes] a bought bike (bay n's, else the first) named by its class again, then the load's
//                         rename by model: logs PASS when it reads "<who>'s <model name>"
//   wheel:rig|home        take hold of the bay's bike, walk it onto the dyno's rig or back to its bay, let go
//   strap:<0-3>           the work button at that strap post on the rig (does it up, or undoes it)
//   fan:on|off, lights:on|off, switch:fan|lights   the dyno room's switches by the door (F)
//   dynorun[:mid]         F at the dyno desk, Run the dyno on its page, and wait out the run (mid: about 60%
//                         of it, for a shot); the page closes again unless it was up already
//   desk[:open|close|log], desk:tab:<name>   the dyno desk's page (TorqueDynoDesk): opened, walked away from,
//                         logged (the tab's settings and what the bike makes), or a tab picked (Engine,
//                         Suspension, Tyres & chain, Gearing, Rider aids, Weight)
//   tune:<key>:<value|stock>   a setting on the desk moved (map 0.25, psi_r 1.6, sprocket_r 48, aid_traction 2)
//                         or put back to stock, as its slider would
//   shedlights:on|off, rollerdoor:up|down   the switch boxes right of the roller door (F)
//   extinguisher:take|spray|stop|put        the fire extinguisher: F takes it, the work button sprays, F puts it back
//   standmove:<x>:<y>[:<yaw>]               wheel the engine stand there (world cm) and let go
//   dynolog               log every run on the rig's bike (peak hp and Nm, limiter, temperature, fan)
//   tool:<tool>           hands, wrench, brush, repair, lance or gun (the spray gun; spray is taken as gun)
//   crouch:<0|1>          crouch (C) or stand
//   spray:<colour>[:<load>]  the spray gun's paint: 0-15 or a name (Red, Teal...); gloss, matte, metallic, chrome,
//                         patina, primer, or a coat: clear, satin_clear, enamel_black, enamel_silver (the gun)
//   part:<slot>           stand by the bay's bike and look at that slot's part (exhaust, tank, front_wheel...)
//   item:<what>           look at the newest part off the bikes that is <what>: a part id, a kind or a slot
//   place:<name>          look at a place: bench_0-7, repair_0-2, washer_0-1, changer, stand, general,
//                         plastic, metal (the bins), computer, bay_0-3, hook_0-9 (the spray bay), dyno_strap_0-3, dyno_desk
//   floor:<x>:<y>         look at the floor there (world cm; the wash bay is round -900:100)
//   door                  stand in the roller door
//   look:<what>           stand back and look, for a screenshot: bench, washer, repair, computer,
//                         changer, stand, bins, bike, screen, board, monitor, dyno (the big
//                         screen), dynoroom (the whole room), booth (the spray bay), deliveries, washbay,
//                         or any place name; player: 3 m back from the nearest other player, facing them
//                         wheel[:front|rear] (or tyre): a close-up of the bay's bike's tyre tread, from the
//                         side open to the floor and ahead, aimed at the crown (crouch:1 first for more side on)
//   act[:alt]             what the work button (or the second button) does to what's looked at, at once
//   hold:<seconds>        hold the work button that long (the pressure washer's passes)
//   f                     press F at what's looked at (unpack a box, the parts computer, ride out)
//   order:<part>|bike     order from the parts computer (delivered outside the roller door)
//   newbike[:<style>][:<slot>=<part>]...[:order]  the parts computer's New bike aisle (the configurator):
//                         that style's bike with those parts on, a colour of its own, ordered built into a free bay
//   rideout               stand in the roller door and set off on Buttertubs (the host's pause menu choice;
//                         loads Buttertubs with the bike as built)
//   yard                  stand in the roller door and press F: ride your bike out onto the yard's concrete
//   back                  on the road: back to the shed (as Backspace); in the yard, as walkin
//   walkin                in the yard: park the bike and walk back in through the door
//   log                   log every bay's bike and the loose parts
//   shot                  a screenshot (HighResShot 1, into Saved/Screenshots)
//   shot:ui               a screenshot of the viewport with the HUD and menus (FScreenshotRequest)
//   drone:up | drone:shot | drone:set:<zoom|ev|fstop|filter|pitch|yaw>:<v> | drone:fly:<x>:<y>:<z> | drone:status | drone:land
//                         [drone] the drone camera (Photo/TorqueDrone.h): photos go to Pictures/Torque Shed
//   album:open | album:print:<n> | album:close   [drone] the photo album; print the n'th newest into your hands
//   wait:<seconds>        wait longer
//   geo                   geometry mode on a catalogue bike (a steel backbone set up in bay 3, finished as a
//                         cafe racer): a rig handle slid, the bars up 2 cm and the seat back 1 cm, saved,
//                         shots of the panel and the bike, the shed saved, forgotten and loaded back,
//                         the map opened again, and whether the fit survived (alone, it quits at the end)
//   geotwin               the same on bay 1's Speed Twin (no rig: the bars and seat moved), then ridden out
//                         to Buttertubs for a shot with the fit on, and back (alone, it quits at the end)
//   geo:open              F2 on the bay's bike (geometry mode)
//   geo:rig:<handle>:<v>  a rig handle (tank_up, pegs, hoop_up in mm; hoop_deg)
//   geo:move:<slot>:<x>:<y>:<z>  that part moved, cm in Godot's frame (x right, y up, z back)
//   geo:select:<slot>     select that part (its gizmo shows)
//   geo:save, geo:exit    "Save to this bike"; leave geometry mode (discarding what isn't saved)
//   geo:check             whether the bay's saved fit is the one geo:save sent, and how far its
//                         moved parts are drawn from where they'd be without it
//   ride                  a scratch-built bike ridden: a steel backbone set up in bay 3 and finished as a cafe
//                         racer, ridden out on its own physics, its spec logged, the robot rider taking it
//                         10 s down the road, logged again (speed, gear, wheel spin, bars, suspension), and
//                         back (alone, it quits at the end)
//   rides                 the rider sat on four styles in turn: the ride test's scratch bike remade as a cafe
//                         racer, chopper, sport bike and MX bike, each ridden out and logged with a shot
//                         at the start and after 10 s of the robot, plus a side-on shot (alone, it quits at the end)
//   physics               physics stage 4: the ride test's scratch bike remade as each of the 14 styles' reference
//                         bikes in turn, each ridden out for a launch, a stop from 60 on the test pad and a
//                         full-lean bend at 45 (launch, brakestop:60:flat, lean:max), and back (alone, it quits)
//   washride              ridden from the yard into the wash bay: out of the door, put on the pad, at the wash bay's
//                         mouth, on its lift's ramp and platform (logging the ground under the wheels), off (parked
//                         onto the wash lift), washed with the lance, back on (turned round at its mouth), walked in
//   yardoff               in the yard, stopped: F, off the bike (parked where it stands, onto a lift it's over), on foot
//   ridepos[:<x>:<y>[:<yaw>]]  in the yard: our bike put there (world cm, facing yaw, -90 by default), stopped; logs
//                         where it is and what its wheels stand on (alone: where it is now)
//   kit                   the movable shed and yard kit: the test area, a cone taken hold of, turned, carried
//                         and put down, a ramp and a stool ordered and moved (alone, it quits at the end)
//   walkto:<x>:<y>[:<x>:<y>...]  walk (not put) through those points (world cm), steering as a player would;
//                         logs each point reached, or "stuck at" where a gap or a wall stopped it
//   furn:look:<model|id>, furn:grab, furn:turn:<deg>, furn:walk:<x>:<y>, furn:drop, furn:order:<model>, furn:sit, furn:stand, furn:log
//                         the movable kit (TorqueFurniture): stand back from the nearest one and look at it, take
//                         hold of it, turn it, carry it there, put it down, order it from the Shed aisle; each logs
//                         where the piece is (look:testarea, look:dropoff, look:kitdrop frame the yard)
//   restyle:<style>       (a test shortcut) every part of the bay's catalogue bike that isn't that style's
//                         reference part (the frame too) thrown away, and the bike finished as that style
//   ridelog               on the road: our bike's riding spec, what it's doing now, its drawn groups and
//                         where the rider sits (seat, pegs, grips and the pose's hips, wrists and ankles)
//   camera:<mode>[:<yaw>[:<cm>[:<fov>]]]  on the road: 0 chase, 1 first person, 2 chin, 3 the showroom orbit
//                         held at yaw degrees round from ahead (90 side on from the right), cm out (270)
//                         with that field of view (40); rides uses 3:90:450:60, the whole rider and bike;
//                         then :<rise> cm above (below 0: from under) and :bike|lhand|rhand to look at,
//                         e.g. camera:3:60:35:40:-20:rhand, the right hand on its grip from below
//   lever:clutch|brake[:<pull>]  on the road: hold that lever, the rider's fingers over it, pulled 0..1 (1);
//                         lever:off lets both go back to the riding
//   stop                  on the road: brakes on, the robot steering, until the bike stands still (up to 40 s),
//                         then the robot's off; before foot:off after robot:on, which only stops the steering
//   foot:off|on|walk:<cm> on the road: get off (as F, stopped; the bike on its stand, the engine left as it was),
//                         back on (as F by the bike), or walk that far ahead on foot; logs where the bike stands
//   gear:up|down, ignition, clutch:1|0, bikestate   on the road: a click of the gear lever (the box goes
//                         manual), the key (I), the clutch held or let go (Left Alt), or nothing; each logs the gear,
//                         speed, engine, revs and clutch after it, e.g. "gear N at 0.0 mph, engine running"
//   stall:test            on the road, stopped, engine running: manual gears, 3rd, clutch out, throttle 0.4 (over the
//                         robot too); logs "Torque: stall test: PASS|FAIL ..." within 3.5 s (it must stall: build 167)
//   robot[:off]           on the road: the hands-off robot rider (-TorqueAutoRide's) rides our bike, or stops
//   brakestop[:<mph>][:flat]  on the road: the robot holds mph (60) on a straight, then brakes as a road test
//                         does (front full, rear 0.6, realism 0.5) to a stop; logs the distance, time, average g,
//                         nose dive, the road's grade and the level stop from 60 it comes to, and the brakes and
//                         tyres. :flat stops on a level test pad (SimTest's flat ground) instead of the road
//   crash:wall|bike[:<mph>]  on the road: the robot holds mph (30) on a straight, then on the test pad rides
//                         straight into a drystone wall (or a stopped bike of the same build, drawn as a debug
//                         outline) 12 m ahead; logs the hit's speed, whether the rider came off, and where the
//                         front tyre stopped; then back on the road where it began
//   launch[:<mph>]        on the road: the robot rolls at mph (10) onto the test pad, stops, stands a second, then
//                         goes flat out (weight forward, automatic box) for 10 s; logs 0-30 and 0-60 mph and
//                         0-100 km/h, as SimTest/realism_test's launch; then back on the road where it began
//   lean:max[:<mph>]      on the road: the robot holds mph (45) on a level straight, then on the test pad the
//                         steer input is held full for 6 s; logs the lean and sideways g it settles at, the
//                         peaks, and whether it slid or stood up; then back on the road where it began.
//                         Both wait until done (up to about two minutes); the bike's own log says the same
//   coop:players:<n>[:<s>]  [co-op join] wait until n players are in the game (up to s seconds, 180)
//   coop:check            [co-op join] (asked again each second for up to 90 s, while joining) our pawn is ours to move: the
//                         controller's JoinState says nothing stops it (no menu, not paused, the walker handed over
//                         and not inside anything); logs "COOP TEST PASS" or "COOP TEST FAILED"
//   coop:walk[:<cm>]      [co-op join] the walker walks cm (300) towards the middle of the shed and must get most of
//                         the way (proves a joined player can move: build 169's friend couldn't)
//   coop:seen[:<cm>]      [co-op join] (the host) another player's pawn is seen to move cm (150) within 90 s
//   coop:ride[:<spec>]    [co-op join] (the host) a Ride UK journey (rideuk's specs; hawes by default) shared as the
//                         Route planner shares it, everyone's game planning it, the host setting off once all are
//                         ready; passes when every player is on Ride UK on a bike of their own
//   coop:onride[:<s>]     [co-op join] (a joined copy) followed the host onto Ride UK on our own bike within s (600)
//   coop:stay[:<s>]       [co-op join] (the host) keep hosting until everyone else has left (up to s seconds, 900),
//                         so a guest still loading or checking itself isn't cut off
//   georeload             (a test shortcut) the shed saved to its slot, forgotten and loaded back from
//                         it, then the shed map opened again
//   quit
// Every bay's bike is logged at every map load, so the log shows it survive riding out and coming
// back. It lives on the game instance, so it carries on across the map changes.
#pragma once

#include "CoreMinimal.h"
#include "Containers/Ticker.h"
#include "Subsystems/GameInstanceSubsystem.h"
#include "TorqueShedTest.generated.h"

class ATorqueWalker;

UCLASS()
class UTorqueShedTest : public UGameInstanceSubsystem
{
	GENERATED_BODY()

public:
	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	virtual void Deinitialize() override;

private:
	bool Step(float Dt);
	bool RunStep(const FString& S);
	ATorqueWalker* Walker() const;
	void LogBuild(const TCHAR* Where) const;

	TArray<FString> Steps;
	FString GeoSent;          // the fit geo:save sent, for geo:check
	int32 Next = 0;
	int32 TestBay = 0;
	int32 Tries = 0;
	int32 StopTries = 0;   // a stop step's seconds waited
	// [tests off Buttertubs] 'rideuk': asked for, how long it has waited (s), and the spec last ridden.
	bool bRideUkAsked = false;
	int32 RideUkWaited = 0;
	FString RideUkSpec;
	// [co-op join] The coop:* steps: seconds waited, where the walk began, where the others were first
	// seen, and the shared ride's code and stage (0 not asked, 1 planning, 2 set off).
	int32 CoopWaited = 0;
	bool bCoopWalking = false;
	FVector CoopFrom = FVector::ZeroVector;
	double CoopWant = 0.0;
	TMap<FString, FVector> CoopSeen;
	int32 CoopRideStage = 0;
	FString CoopRideCode;
	bool RunCoopStep(const TArray<FString>& P, const FString& S);
	bool bMoveStarted = false;   // a brakestop or lean step has started its manoeuvre and is waiting for it
	bool bAimLost = false;   // the last look missed what it was after: the next act is skipped
	// [outline test] 'outlinecheck': the screen read with the look outline on, then off.
	int32 OutlinePhase = 0;
	TArray<FColor> OutlineOn;
	// The frame itself, as shot:ui gets it (UGameViewportClient's screenshot, taken at the end of a
	// drawn frame): a game-thread ReadPixels of the viewport read the swap chain after it was shown,
	// and saw no outline in rounds 129-130 while shot:ui of the same frames showed it.
	TArray<FColor> OutlineShot;
	bool bOutlineShot = false;
	int32 OutlineShotWaits = 0;
	FDelegateHandle OutlineShotHandle;
	void OutlineShotAsk();
	void OutlineShotDone();
	int32 OutlineFails = 0, OutlineChecks = 0;
	// [radio flip] 'radio:flip:N': the shed radio's dial clicked through N stations quickly (build 134
	// froze beenster's PC doing that), the longest frame watched meanwhile; 'radio:check' then wants it
	// on air and no frame stuck. A "RADIO CHECK FAILED" line fails the build.
	int32 FlipLeft = 0, FlipStation = 0, FlipClicks = 0;
	double FlipNextAt = 0.0, FlipLastReal = 0.0, FlipWorst = 0.0;
	double Wait = 0.0;
	// How long each step (and the wait after it) took, real and game time, and in how many frames:
	// a slow one is logged ("Torque test: slow step"), and the slowest at the end.
	double StepRealAt = 0.0, StepGame = 0.0, RunRealAt = 0.0;
	int32 StepFrames = 0;
	FString StepWas;
	TArray<TPair<double, FString>> SlowSteps;
	TWeakObjectPtr<UWorld> SeenWorld;
	FTSTicker::FDelegateHandle Ticker;
};
