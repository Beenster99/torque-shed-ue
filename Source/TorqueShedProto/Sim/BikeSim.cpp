// Port of the riding core of the Godot game's scripts/bike.gd. Function names follow the GDScript
// ones (_update_steering is UpdateSteering, and so on); the comments carry over the reasons.
#include "BikeSim.h"

#include <vector>

namespace TorqueSim
{
namespace
{
const double MAX_LEAN = DegToRad(52.0);
const double ROAD_LEAN = DegToRad(30.0);
const double ROAD_INPUT = 0.75;
const double LONG_SLIP_SPEED = 3.0;
const double LAT_SLIP_SPEED = 2.5;
const double RELAX_SPEED = 4.0;
const double STEER_LOCK = DegToRad(38.0);
const double TIGHT_TURN = 2.4;
const double TIGHT_TURN_OPEN = 0.065;
const double TIGHT_SPEED = 4.4704;
const double LOCK_SHARE = 0.97;
const double HEAD_DAMPING = 1.2;
const double ARM_DAMPING = 2.5;
const double ARM_DAMPING_SLOW = 12.0;
const double ARM_TRIM = 0.12;
const double ARM_INERTIA = 0.35;
const double ARM_HOLD = 120.0;
const double ARM_HOLD_SLOW = 500.0;
const double MAX_BAR_TORQUE = 45.0;
// How much harder a rider pushes the bars for each unit of the bike's Flick over 1 (a classic's).
const double BAR_FLICK = 1.0;
// Past this share of the tyre's lean the rider stops leaning on the extra shove once the bike is rolling as fast
// as they want: a flick right to the edge of the tyre has to land exactly, or it carries on past the grip.
const double BAR_FLICK_EDGE = 0.8;
const double BAR_PUSH_FAST = 1.0;
const double BAR_PUSH_FROM = 15.0;
const double BAR_PUSH_FULL = 40.0;
const double TYRE_RATE = 180000.0;
const double PNEUMATIC_TRAIL = 0.022;
const double BODY_SWAY = 0.5;
const double RIDER_FEEL = 0.035;
const double LEAN_RATE_GAIN = 3.0;
const double LEAN_RATE_MAX = 1.0;
const double LEAN_CATCH = 2.0;
const double STEER_CATCH = 30.0;
const double STEER_CATCH_FAST = 0.8;
// The share of the tyres' grip a rider leans on in a steady turn (the rest kept in hand). Godot's 0.8
// left road bikes short of the sideways g road tests get (a naked or sports bike 1.04 g against
// 1.1-1.2); 0.86 brings every style into its real range (SimTest/realism_test).
const double GRIP_IN_HAND = 0.86;
const double BALANCE_FROM = 0.35;
const double BALANCE_RATE_GAIN = 5.5;
const double BALANCE_RATE_MAX = 1.5;
const double BALANCE_CATCH = 3.0;
const double HANG_OFF = 0.12;
const double CRASH_LEAN = DegToRad(78.0);
const double CRASH_PITCH = DegToRad(72.0);
const double WHEELIE_PITCH = DegToRad(22.0);
const double STOPPIE_PITCH = DegToRad(14.0);
const double STOPPIE_SKIM = DegToRad(4.0);
// Pulling hard, the rider feels the back step out and rolls off from a little short of the tyre's
// peak slip (RIDER_SPIN_FROM of it), firmly enough to hold it near the peak, as a good road tester
// does. Godot's 1.5 from the peak itself let dual-sport and bias-ply tyres spin at 1.4-2x their peak
// all the way through first gear (smoking the tyre where the testers don't).
const double RIDER_SPIN_FEEL = 4.0;
const double RIDER_SPIN_FROM = 0.8;
const double CARELESS_SLIP = 0.9;
// The clutch lever: seconds to pull it in and to let it out, and how hard the drive pulls the free
// revs round to the back wheel's as it bites (1/s, times how far it's out). Neutral sits between
// first and second: at a walking pace or slower one click finds it.
const double CLUTCH_PULL = 0.08;
const double CLUTCH_LET_OUT = 0.35;
const double CLUTCH_BITE = 25.0;
// The rider's pull on the bars with their weight right back, on the road (N m of pitch, front up).
const double PITCH_HAUL = 190.0;
// [wheelies, beenster Nov 30: "it only seems to be naked and sports bikes that can do this. Most bikes can
// wheelie in real life"] The adventure, cruiser, classic and cafe bikes sat at the tipping point flat out with
// the weight right back, the front just touching (their road tyres grip less than the sports rubber, and they're
// longer and heavier). The rider's haul to get the front up is sized to the bike: PITCH_LIFT for a 345 kg
// (with rider), 1.45 m bike, by the square of mass x wheelbase against that. It's only there with the throttle
// open and the bike near upright, and it fades out from PITCH_LIFT_FROM to PITCH_LIFT_FROM + PITCH_LIFT_FADE of
// pitch (the haul gets the front up; holding it there is the throttle and the rider's weight, as before, so a
// heavy bike isn't flung over).
const double PITCH_LIFT = 600.0;
const double PITCH_LIFT_REF = 345.0 * 1.45;
const double PITCH_LIFT_FROM = DegToRad(8.0);
const double PITCH_LIFT_FADE = DegToRad(12.0);
// A clutch-up: the lever let out on high revs, the engine's flywheel gives up its spin to the back wheel as the
// revs are pulled down (kg m^2 of crank and clutch per N m of the engine's peak torque).
const double FLYWHEEL_PER_NM = 0.0005;
const double NEUTRAL_FIND_SPEED = 2.0;
// In neutral the engine spins only itself: it makes this share of its torque to do it (fuel, heat).
const double FREE_REV_LOAD = 0.12;
// Seconds on the starter before it fires, and how much longer a struggling start cranks.
const double START_TIME = 0.7;
// Paddling backwards (walking pace, after holding the front brake this long at a standstill), a
// burnout (below this speed, front brake and throttle) and how fast a full-lock one swings round.
const double PADDLE_SPEED = 1.1;
// [build 167] "when my riders foot is down the bike shouldnt move": stopped (slower than this, m/s) with
// the throttle shut, or nothing driving, the rider's feet are planted and hold the bike where it is, on a
// hill too (the locked tyres alone let it slide downhill at about 0.1 m/s). Let go above FEET_LET_GO.
// ([168 robot] On Buttertubs it crept back at 0.4 m/s, the locked tyres' own creep on a steep hill, too quick
// to plant them: rolling backwards, or braking, they go down from FEET_CATCH_SPEED.)
const double FEET_HOLD_SPEED = 0.3;
const double FEET_CATCH_SPEED = 1.0;
const double FEET_LET_GO = 1.5;
// [build 167] "bikes should [not] pull away in 3rd gear or higher, they should stall": with the gears
// changed by hand, the clutch all the way out in this gear or higher and the back wheel turning the engine
// slower than this share of its tickover, it stalls (pulling away, or stopping without the clutch).
const int STALL_GEAR = 3;
const double STALL_SHARE = 0.7;
const double PADDLE_HOLD = 0.45;
const double BURNOUT_SPEED = 2.5;
const double DONUT_RATE = 2.2;
const double SKID_LEAN_HOLD = 0.52;   // rad: past this, a locked-rear slide is held up (ApplyFeet)
// Lean-angle traction control tightens to its leaned-over allowance by this lean (50 degrees), and
// stability control damps the lean rate's departures from itself smoothed over STAB_SETTLE s.
const double LEAN_TC_FULL = 0.873;
const double STAB_SETTLE = 0.08;
const double STRUGGLE_FROM = 0.35;
const double STRUGGLE_CRANK = 1.8;
// How near the tyre's peak slip a hard stop works (the rider, or ABS), front and back. Godot's 0.55 on
// both stopped every road bike 1-3 m shorter from 60 mph than road tests do (a naked bike 32.7 m
// against 34-37), and 0.45 on both put them in range but left the front brake alone soft: 0.74 g, where
// a real bike's front alone does 0.8-0.9 g and the back adds little once it goes light (build 146,
// beenster: "braking was weak", riding on the front only). The front works nearer its peak and the back
// further from its own, so both together still stop in the road tests' range (SimTest/realism_test).
const double BRAKE_KEEP_FRONT = 0.55;
const double BRAKE_KEEP_REAR = 0.2;
// Linked brakes (a ride mode setting): how much of the front lever the back brake gets, and of the
// pedal the front, as Honda's and BMW's linked systems share them.
const double LINK_FRONT_TO_REAR = 0.5;
const double LINK_REAR_TO_FRONT = 0.3;
const double AIR_DENSITY = 1.2;
const double AIR_REV_PITCH = 7.0;
} // namespace

namespace
{
// Where the fallen bike touches the ground, body space (x right, y up, z back; the origin is at axle
// height midway between the wheels): the tyres' edges, bar ends, mirrors, pegs, engine covers,
// silencers, headlight, tank and tail.
// The first CRASH_TYRE_POINTS are the tyres' treads.
const size_t CRASH_TYRE_POINTS = 32;
std::vector<V3> CrashPoints(const BikeSpec& B)
{
	std::vector<V3> P;
	const double Half = B.Wheelbase * 0.5;
	for (int Front = 0; Front < 2; ++Front)
	{
		const double Z = Front ? -Half : Half, R = Front ? B.FrontRadius : B.RearRadius;
		for (int A = 0; A < 8; ++A)
		{
			const double T = A * TAU / 8.0;
			for (double X : {-0.07, 0.07}) P.push_back(V3(X, R * std::sin(T), Z + R * std::cos(T)));
		}
	}
	for (double S : {-1.0, 1.0})
	{
		P.push_back(V3(0.40 * S, 0.62, -0.42));    // bar ends
		P.push_back(V3(0.33 * S, 0.85, -0.38));    // mirrors
		P.push_back(V3(0.20 * S, 0.02, 0.10));     // footpegs
		P.push_back(V3(0.22 * S, 0.12, -0.18));    // engine covers
		P.push_back(V3(0.20 * S, 0.10, 0.55));     // silencers
		P.push_back(V3(0.16 * S, 0.50, -0.10));    // tank sides
		P.push_back(V3(0.14 * S, 0.45, 0.45));     // seat and tail sides
	}
	P.push_back(V3(0.0, 0.48, -0.78));             // headlight
	P.push_back(V3(0.0, 0.62, -0.15));             // tank top
	P.push_back(V3(0.0, 0.55, 0.50));              // seat
	return P;
}
} // namespace

void BikeSim::Setup(const BikeSpec& Spec)
{
	Build = Spec;
	Heat.Setup(Build);
	BaseCom = V3(0.0, Build.ComHeight - Build.RearRadius, 0.06 + Build.ComOffset.z);
	CenterOfMass = BaseCom;
	const double Rake = DegToRad(Build.RakeDeg);
	SteerAxis = V3(0.0, std::cos(Rake), std::sin(Rake));
	const V3 Ahead(0.0, std::sin(Rake), -std::cos(Rake));
	OffsetArm = Ahead * Build.ForkOffset;
	SteerPivot = V3(0.0, 0.0, -Build.Wheelbase * 0.5) - OffsetArm;
	TrailNow = TrailSeen = TrailSprings = Build.Trail;
	RakeNow = Rake;

	auto Make = [&](bool Front) {
		Wheel W;
		W.IsFront = Front;
		W.Radius = Front ? Build.FrontRadius : Build.RearRadius;
		W.Travel = Front ? Build.FrontTravel : Build.RearTravel;
		W.Spring = Front ? Build.FrontSpring : Build.RearSpring;
		W.Bump = Front ? Build.FrontBump : Build.RearBump;
		W.Rebound = Front ? Build.FrontRebound : Build.RearRebound;
		W.Inertia = Front ? Build.FrontInertia : Build.RearInertia;
		W.Prog = Front ? Build.FrontProgression : Build.RearProgression;
		W.Preload = Front ? Build.FrontPreload : Build.RearPreload;
		W.Knee = Front ? Build.FrontKnee : Build.RearKnee;
		W.Mount = V3(0.0, W.Travel, (Front ? -0.5 : 0.5) * Build.Wheelbase);
		W.Axle = V3(0.0, W.Mount.y - W.Travel, W.Mount.z);
		W.Centre = W.Axle;
		W.REff = W.Radius;
		return W;
	};
	Wheels[0] = Make(true);
	Wheels[1] = Make(false);
	Gear = 1;
	Rpm = Build.IdleRpm;

	// The probe spheres, body space (origin at axle height midway between the wheels, -z ahead), as
	// the Godot bike's collision shapes: the frame and engine low along the wheelbase, bumpers ahead
	// of the front tyre and behind the back one, the bars' ends, and the rider (hips, chest, head).
	Probes.clear();
	const double Half = Build.Wheelbase * 0.5;
	const double Seat = Build.SeatHeight - Build.RearRadius;   // the saddle above the axles
	for (const double Z : {-0.55, 0.0, 0.55}) Probes.push_back({V3(0.0, 0.12, Z * Half), 0.24, false});
	Probes.push_back({V3(0.0, 0.0, -Half - Build.FrontRadius * 0.8), 0.15, false});
	Probes.push_back({V3(0.0, 0.0, Half + Build.RearRadius * 0.8), 0.15, false});
	const double BarHalf = Build.BarWidthMm * 0.0005;
	for (const double X : {-BarHalf, BarHalf}) Probes.push_back({V3(X, Seat + 0.2, -Half + 0.3), 0.07, false});
	Probes.push_back({V3(0.0, Seat + 0.15, 0.1), 0.2, true});
	Probes.push_back({V3(0.0, Seat + 0.5, -0.1), 0.2, true});
	Probes.push_back({V3(0.0, Seat + 0.85, -0.2), 0.15, true});
}

void BikeSim::Place(const V3& Pos, double Heading)
{
	IsCrashed = false;
	KnockedOff = false;
	CrashTimer = 0.0;
	Basis = M3::AxisAngle(UP, Heading);
	Position = Pos + UP * (Build.RearRadius + 0.05);
	LinearVelocity = AngularVelocity = V3();
	Steer = SteerVel = BarTorque = Wobble = 0.0;
	SteerAim = SteerSlow = 0.0;
	HavePrev = false;
	RoadPitch = 0.0;
	Trim = LeanI = Hang = 0.0;
	FeetHeld = false;
	for (double& S : Seen) S = 0.0;
	Gear = 1;
	Rpm = Build.IdleRpm;
	ThrottleEff = 0.0;
	Traction = 1.0;
	for (Wheel& W : Wheels)
	{
		W.Omega = W.Compression = W.Sy = W.Rx = W.Ry = 0.0;
		W.Contact = W.HasContact = false;
	}
}

// --- the rigid body (what Jolt did for the Godot body) -------------------------------------------

void BikeSim::ApplyForce(const V3& F, const V3& Offset)
{
	Force += F;
	Torque += (Offset - Basis * CenterOfMass).Cross(F);
}

V3 BikeSim::InvInertiaWorld(const V3& T) const
{
	const V3 L = Basis.Transposed() * T;
	const V3 I = Build.Inertia;
	return Basis * V3(L.x / I.x, L.y / I.y, L.z / I.z);
}

void BikeSim::Integrate(double Delta)
{
	// Semi-implicit Euler about the centre of mass, the way the physics engine stepped the body.
	const double M = Build.TotalMass;
	LinearVelocity += (Force / M - UP * G) * Delta;
	AngularVelocity += InvInertiaWorld(Torque) * Delta;
	AngularVelocity = AngularVelocity * (1.0 - 0.05 * Delta);   // Bike.setup's angular_damp
	const V3 ComWorld = Position + Basis * CenterOfMass;
	const V3 NewCom = ComWorld + LinearVelocity * Delta;
	const double W = AngularVelocity.Length();
	if (W > 1e-9) Basis = M3::AxisAngle(AngularVelocity / W, W * Delta) * Basis;
	Basis.Orthonormalize();
	Position = NewCom - Basis * CenterOfMass;
	Force = Torque = V3();
}

// --- each tick -------------------------------------------------------------------------------------

double BikeSim::GhostLook() const
{
	// Steady: full on, then a smooth fade over the last GHOST_FADE seconds. No flicker (beenster,
	// Nov 10: the old blink was too intense).
	if (GhostLeft <= 0.0) return 0.0;
	const double F = Clamp(GhostLeft / GHOST_FADE, 0.0, 1.0);
	return F * F * (3.0 - 2.0 * F);
}

void BikeSim::Step(double Delta)
{
	GhostLeft = std::max(0.0, GhostLeft - Delta);
	const V3 Fwd = -Basis.Z;
	Speed = LinearVelocity.Dot(Fwd);
	MeasureAttitude();
	if (IsCrashed)
	{
		Throttle = 0.0;
		CrashTimer += Delta;
		// The ground under each point is looked up once a tick (a ray each); the steps between use
		// it as a plane.
		if (CrashPts.empty()) CrashPts = CrashPoints(Build);
		CrashGround.resize(CrashPts.size());
		for (size_t I = 0; I < CrashPts.size(); ++I)
		{
			const V3 P = Position + Basis * CrashPts[I];
			CrashGround[I] = Ray ? Ray(P + UP * 2.0, P - UP * 1.5) : RayHit();
		}
		const int Sub = std::max(1, (int)std::ceil(Delta * 480.0));
		for (int I = 0; I < Sub; ++I) StepCrashed(Delta / Sub);
		ResolveContacts(Delta);
		return;
	}

	const double Shift = BodyShift * 0.13;
	const double HangTo = LeanInput * HANG_OFF * Clamp((std::fabs(Speed) - 3.0) / 5.0, 0.0, 1.0);
	Hang = MoveToward(Hang, HangTo, Delta * 0.4);
	CenterOfMass = BaseCom + V3(Hang * Build.RiderMass / Build.TotalMass, 0.0, -Shift);

	UpdateFeet(Delta);
	UpdateSteering(Delta);
	UpdateEngine(Delta);
	// Stopped with the throttle shut, the rider puts a foot down and holds the brakes (Torque Shed's
	// feet down, reduced to this), so the bike neither rolls back down a hill nor topples. Not while
	// they're walking it backwards.
	const bool Parked = std::fabs(Speed) < 1.0 && Throttle < 0.05 && !Paddling;
	// Linked brakes: what each wheel's brake gets from both levers.
	double RearIn = RearBrake, FrontIn = FrontBrake;
	if (Build.LinkedBrakes >= 1) RearIn = std::max(RearIn, FrontBrake * LINK_FRONT_TO_REAR);
	if (Build.LinkedBrakes >= 2) FrontIn = std::max(FrontIn, RearBrake * LINK_REAR_TO_FRONT);
	double RearGrip = Parked ? std::max(RearIn, 1.0) : RearIn;
	if (!Wheels[0].Contact && Wheels[1].Contact && PitchAngle > DegToRad(1.5))
	{
		const double Over = PitchAngle - WheelieTarget();
		const double Rising = AngularVelocity.Dot(Basis.X);
		const double Ahead = Over + std::max(Rising, 0.0) * 0.45;   // where it'll be in a moment
		if (Ahead > 0.0) RearGrip = std::max(RearGrip, Clamp(Ahead * 4.0, 0.0, 1.0) * Steadiness());
	}
	double FrontGrip = Parked ? std::max(FrontIn, 0.8) : FrontIn;
	if (!Wheels[1].Contact && Wheels[0].Contact && PitchAngle < -DegToRad(3.0))
	{
		const double Over = -PitchAngle - (BodyShift >= 0.25 ? STOPPIE_PITCH : STOPPIE_SKIM);
		const double Falling = -AngularVelocity.Dot(Basis.X);
		FrontGrip *= Clamp(1.0 - (Over * 5.0 + Falling * 0.8) * Steadiness(), 0.0, 1.0);
	}
	if (Paddling) FrontGrip = 0.0;
	// Cold pads bite a little less (BikeHeat); hot ones never fade.
	Wheels[0].BrakeTorque = FrontGrip * Build.FrontBrakeTorque * Heat.Bite[0];
	Wheels[1].BrakeTorque = Burnout > 0.0 ? 0.0 : RearGrip * Build.RearBrakeTorque * Heat.Bite[1];
	for (Wheel& W : Wheels) WheelForces(W, Delta);
	MeasureGeometry(Delta);
	ApplyWheelGyro();
	ApplyAero();
	ApplyRiderBalance(Delta);
	ApplyFeet();
	ApplyDonut(Delta);
	Heat.Step(*this, Delta);
	CheckCrash();
	Integrate(Delta);
	ResolveContacts(Delta);
}

// --- walls, props and other bikes ----------------------------------------------------------------

namespace
{
const double HIT_BOUNCE = 0.1;        // walls give back little
const double HIT_BOUNCE_BIKE = 0.3;   // bikes a little more
const double HIT_FRICTION = 0.6;      // scraping along stone or another bike
// The rider comes off when they strike something faster than this (m/s), as Torque Shed's rider
// shape did (bike.gd _on_body_shape_entered: over 4 m/s).
const double RIDER_KNOCK = 4.0;
// And when the bike itself goes into something hard faster than this (m/s into it): a rider isn't
// still sat on after a 13 mph wall. (Godot's Jolt body pitched them over instead, the rider shape
// then striking the wall.)
const double BIKE_KNOCK = 6.0;
} // namespace

void BikeSim::AsCapsules(std::vector<ContactCapsule>& Out) const
{
	const double Half = Build.Wheelbase * 0.5;
	const double Seat = Build.SeatHeight - Build.RearRadius;
	ContactCapsule Low;
	Low.A = BodyToWorld(V3(0.0, 0.1, Half + Build.RearRadius * 0.6));
	Low.B = BodyToWorld(V3(0.0, 0.1, -Half - Build.FrontRadius * 0.6));
	Low.Radius = 0.3;
	Low.Velocity = LinearVelocity;
	Out.push_back(Low);
	if (IsCrashed) return;   // the rider is off and down beside it
	ContactCapsule Up;
	Up.A = BodyToWorld(V3(0.0, Seat + 0.2, 0.05));
	Up.B = BodyToWorld(V3(0.0, Seat + 0.8, -0.15));
	Up.Radius = 0.22;
	Up.Velocity = LinearVelocity;
	Up.Rider = true;
	Out.push_back(Up);
}

void BikeSim::ResolveContacts(double Delta)
{
	SinceHit += Delta;
	if (!Contacts) return;
	const double M = Build.TotalMass;
	double Hardest = 0.0;
	bool HardestBike = false;
	for (const Probe& Pr : Probes)
	{
		if (Pr.Rider && IsCrashed) continue;   // thrown off: the rider's no longer on it
		const V3 P = Position + Basis * Pr.Local;
		Hits.clear();
		Contacts->Query(P, Pr.Radius, Hits);
		for (const ContactHit& H : Hits)
		{
			if (H.Bike && IsGhost()) continue;   // a ghost passes through other bikes
			// Out of it, and no further in: an impulse at the probe stops the motion into what was hit
			// (bouncing back a little) and drags along it, turning the bike as well where it struck.
			Position += H.Normal * H.Depth;
			const V3 Com = Position + Basis * CenterOfMass;
			const V3 R = (Position + Basis * Pr.Local) - Com;
			const V3 V = LinearVelocity + AngularVelocity.Cross(R) - H.OtherVelocity;
			const double Vn = V.Dot(H.Normal);
			if (Vn >= 0.0) continue;
			const V3 Rn = R.Cross(H.Normal);
			const double Kn = 1.0 / M + H.Normal.Dot(InvInertiaWorld(Rn).Cross(R));
			const double J = -(1.0 + (H.Bike ? HIT_BOUNCE_BIKE : HIT_BOUNCE)) * Vn / std::max(Kn, 1e-9);
			V3 Impulse = H.Normal * J;
			const V3 Vt = V - H.Normal * Vn;
			const double Slide = Vt.Length();
			if (Slide > 1e-4)
			{
				const V3 T = Vt / Slide;
				const V3 Rt = R.Cross(T);
				const double Kt = 1.0 / M + T.Dot(InvInertiaWorld(Rt).Cross(R));
				Impulse -= T * std::min(Slide / std::max(Kt, 1e-9), HIT_FRICTION * J);
			}
			LinearVelocity += Impulse / M;
			AngularVelocity += InvInertiaWorld(R.Cross(Impulse));
			const double Into = -Vn;
			if (Into > Hardest) { Hardest = Into; HardestBike = H.Bike; }
			if (!IsCrashed && !IsGhost() && ((Pr.Rider && Into > RIDER_KNOCK) || (!Pr.Rider && Into > BIKE_KNOCK)))
			{
				IsCrashed = true;
				CrashTimer = 0.0;
				KnockedOff = true;
			}
		}
	}
	if (Hardest > 0.5)
	{
		// A new knock (not the same scrape going on): for the sound and the HUD.
		if (SinceHit > 0.25 || Hardest > LastHitSpeed * 1.5) ++HitCount;
		LastHitSpeed = Hardest;
		LastHitBike = HardestBike;
		SinceHit = 0.0;
	}
}

// --- off: the bike as a tumbling body on the ground ----------------------------------------------


double BikeSim::GroundGap()
{
	if (CrashPts.empty()) CrashPts = CrashPoints(Build);
	double Gap = 1e9;
	for (const V3& Local : CrashPts)
	{
		const V3 P = Position + Basis * Local;
		const RayHit Hit = Ray ? Ray(P + UP * 2.0, P - UP * 3.0) : RayHit();
		if (Hit.Hit) Gap = std::min(Gap, (P - Hit.Position).Dot(Hit.Normal));
	}
	return Gap;
}

void BikeSim::StepCrashed(double Delta)
{
	// Gravity, and each touching point pushed out of the ground with a spring and damper and dragged
	// back by sliding friction: the bike falls, scrapes along on its side, tumbles and comes to rest.
	static const double MU_SLIDE = 0.5;
	static const double SKIN = 0.02;   // how far a point may sink before the body is lifted out
	const double M = Build.TotalMass;
	const double K = M * G / 0.03;     // three points carry the weight at 1 cm deep
	const double C = 2.0 * std::sqrt(K * M / 3.0);
	const V3 Com = Position + Basis * CenterOfMass;
	double Lift = 0.0;
	V3 LiftDir = UP;
	bool Touching = false;
	for (size_t I = 0; I < CrashPts.size() && I < CrashGround.size(); ++I)
	{
		const V3& Local = CrashPts[I];
		const V3 P = Position + Basis * Local;
		const RayHit& Hit = CrashGround[I];
		if (!Hit.Hit) continue;
		const V3 N = Hit.Normal;
		const double Depth = (Hit.Position - P).Dot(N);
		if (Depth <= 0.0) continue;
		Touching = true;
		const V3 R = P - Com;
		const V3 V = LinearVelocity + AngularVelocity.Cross(R);
		const double Vn = V.Dot(N);
		const double Fn = std::max(K * std::min(Depth, 0.1) - C * Vn, 0.0);
		V3 Vt = V - N * Vn;
		// A tyre still on its tread rolls: little drag along the bike, the full scrape across it.
		const bool Tread = I < CRASH_TYRE_POINTS && std::fabs(N.Dot(Basis.X)) < 0.5;
		double Mu = MU_SLIDE;
		if (Tread)
		{
			const V3 Along = (Basis.Z - N * Basis.Z.Dot(N)).Normalized();
			const double Roll = Vt.Dot(Along);
			Vt -= Along * (Roll * 0.95);
		}
		const double Slide = Vt.Length();
		const V3 Ft = Vt * (-Mu * Fn / std::max(Slide, 0.2));
		ApplyForce(N * Fn + Ft, P - Position);
		if (Depth - SKIN > Lift) { Lift = Depth - SKIN; LiftDir = N; }
	}
	Integrate(Delta);
	if (Lift > 0.0)
	{
		// Never left inside the ground: lift the body out and stop it moving further in.
		Position += LiftDir * Lift;
		const double In = LinearVelocity.Dot(LiftDir);
		if (In < 0.0) LinearVelocity -= LiftDir * In;
	}
	if (Touching)
	{
		AngularVelocity = AngularVelocity * std::exp(-1.5 * Delta);
		if (LinearVelocity.Length() < 0.08 && AngularVelocity.Length() < 0.08)
		{
			LinearVelocity = LinearVelocity * 0.5;
			AngularVelocity = AngularVelocity * 0.5;
		}
	}
}

void BikeSim::MeasureAttitude()
{
	const V3 Up = Basis.Y;
	const V3 Fwd = -Basis.Z;
	V3 FwdFlat(Fwd.x, 0.0, Fwd.z);
	if (FwdFlat.Length() < 0.01) FwdFlat = V3(Basis.Y.x, 0.0, Basis.Y.z);
	FwdFlat = FwdFlat.Normalized();
	const V3 RightFlat = FwdFlat.Cross(UP);
	LeanAngle = std::atan2(Up.Dot(RightFlat), Up.Dot(UP));
	LeanRate = AngularVelocity.Dot(FwdFlat);
	PitchAngle = std::asin(Clamp(Fwd.y, -1.0, 1.0));
	if (Wheels[0].Contact && Wheels[1].Contact && Wheels[0].HasContact && Wheels[1].HasContact)
	{
		const V3 D = Wheels[0].ContactPos - Wheels[1].ContactPos;
		RoadPitch = std::atan2(D.y, std::max(D.Dot(FwdFlat), 0.1));
	}
}

void BikeSim::MeasureGeometry(double Delta)
{
	const double Rake = DegToRad(Build.RakeDeg);
	const Wheel& F = Wheels[0];
	const double RiseF = F.Compression * Build.ForkPath.y;
	const double RiseR = Build.RearAxleAt(Wheels[1].Compression).y - Build.RearAxleAt(0.0).y;
	Dive = std::atan2(RiseF - RiseR, Build.Wheelbase);
	RakeNow = Rake - Dive;
	const double Offset = Build.ForkOffset + F.Compression * Build.ForkPath.Dot(V3(0.0, std::sin(Rake), -std::cos(Rake)));
	TrailSprings = (Build.FrontRadius * std::sin(RakeNow) - Offset) / std::cos(RakeNow);
	TrailSeen = Lerp(TrailSeen, TrailNow, 1.0 - std::exp(-Delta / 0.04));
}

double BikeSim::TargetLean() const
{
	const double V = std::fabs(Speed);
	const double Top = LeanForInput(1.0);
	const double Tight = std::atan(V * V / (G * TightTurn(V)));
	const double HoldBack = Lerp(0.85, 1.0, Clamp((V - 4.0) / 21.0, 0.0, 1.0)) * TyreLean();
	const double SpeedFactor = Clamp(Tight / std::max(Top, 0.01), 0.15, 1.0);
	const double Want = Sign(LeanInput) * std::min(LeanForInput(std::fabs(LeanInput)) * SpeedFactor, HoldBack);
	const double Rc = Crown();
	const double Arm = std::max(Build.ComHeight - Rc, 0.2);
	return Want + std::asin(Clamp(Rc * std::sin(Want) / Arm, -1.0, 1.0));
}

double BikeSim::TightTurn(double V) const
{
	const double Open = TIGHT_TURN + TIGHT_TURN_OPEN * V * V;
	if (V >= TIGHT_SPEED) return Open;
	const double AtTen = TIGHT_TURN + TIGHT_TURN_OPEN * TIGHT_SPEED * TIGHT_SPEED;
	const double X = V / TIGHT_SPEED;
	return Lerp(LockTurn(V), AtTen, X * X * X * X);
}

double BikeSim::LockTurn(double V) const
{
	const double Upright = Build.Wheelbase / (std::tan(STEER_LOCK * LOCK_SHARE) * std::cos(DegToRad(Build.RakeDeg)));
	double R = Upright;
	for (int i = 0; i < 3; ++i) R = Upright * std::cos(std::atan(V * V / (G * R)));
	return R;
}

double BikeSim::LeanForInput(double X) const
{
	const double Top = GripLean();
	const double Road = std::min(BalanceLean(ROAD_LEAN), Top * 0.85);
	X = Clamp(X, 0.0, 1.0);
	if (X <= ROAD_INPUT) return Road * X / ROAD_INPUT;
	const double T = (X - ROAD_INPUT) / (1.0 - ROAD_INPUT);
	const double S = Road / ROAD_INPUT * (1.0 - ROAD_INPUT);
	return std::min(Road + S * T + (Top - Road - S) * T * T, Top);
}

double BikeSim::GripLean() const { return std::min(TyreLean(), BalanceLean(Build.LeanClearance)); }

double BikeSim::TyreLean() const
{
	const int Surf = Wheels[1].Surf;
	double Mu = std::min(Build.TyreGrip(true, Surf), Build.TyreGrip(false, Surf));
	// The rider feels cold (or cooked) tyres and leans less on them, the more so with more care.
	Mu *= Lerp(1.0, std::min(Heat.TyreGrip(0, Surf), Heat.TyreGrip(1, Surf)), Clamp(Assist * 2.0, 0.0, 1.0));
	return std::min(std::atan(Mu * GRIP_IN_HAND), MAX_LEAN);
}

double BikeSim::Crown() const { return (Build.TyreFront.Crown + Build.TyreRear.Crown) * 0.5; }

double BikeSim::BalanceLean(double Lean) const
{
	const double Rc = Crown();
	const double Arm = std::max(Build.ComHeight - Rc, 0.2);
	return std::atan2(Arm * std::sin(Lean), Rc + Arm * std::cos(Lean));
}

double BikeSim::MaxSteer() const
{
	const double V = std::fabs(Speed);
	const double FastS = Lerp(DegToRad(35.0), DegToRad(3.5), Clamp(V / 45.0, 0.0, 1.0));
	return Lerp(STEER_LOCK, FastS, SmoothStep(2.5, TIGHT_SPEED, V));
}

// The front end turns about its raked steering axis, a real part of the bike with its own weight
// to swing: the road's push on the tyre, the spinning wheel, the head bearings and the rider's
// hands all act on it. The rider aims the bars where the lean they want needs them and their arms
// hold the bars on that aim. At walking pace, feet down, they just point the bars.
void BikeSim::UpdateSteering(double Delta)
{
	const double V = std::fabs(Speed);
	const double Before = Steer;
	const double Target = TargetLean();
	const double Rake = RakeNow;
	const double K = 1.0 - std::exp(-Delta / RIDER_FEEL);
	Seen[0] = Lerp(Seen[0], LeanAngle, K);
	Seen[1] = Lerp(Seen[1], Seen[0], K);
	Seen[2] = Lerp(Seen[2], LeanRate, K);
	Seen[3] = Lerp(Seen[3], Seen[2], K);
	double Cmd;
	bool Catching = false;
	if (V < 2.0)
	{
		Cmd = LeanInput * MaxSteer();
		LeanI = 0.0;
	}
	else
	{
		const double Turn = std::atan(Build.Wheelbase * G * std::tan(BalanceLean(Seen[1])) / (V * V));
		const double SteerEq = std::atan(std::tan(Turn) * std::cos(Seen[1]) / std::cos(Rake));
		const double Gain = Clamp(8.0 / V, 0.25, 2.5);
		const double Err = Target - Seen[1];
		if (std::fabs(Err) < 0.12) LeanI = Clamp(LeanI + Err * Delta, -0.25, 0.25);
		else LeanI = MoveToward(LeanI, 0.0, Delta * 0.5);
		const double Push = Clamp(std::pow(0.09 / std::max(Build.Trail * std::cos(Rake), 0.02), 2.0), 0.5, 1.3);
		const double Flick = Build.Flick;
		const double RateMax = LEAN_RATE_MAX * Flick;
		double RWant = Clamp(Err * LEAN_RATE_GAIN, -RateMax, RateMax);
		const double Stop = std::sqrt(2.0 * LEAN_CATCH * Flick * Flick * std::fabs(Err));
		RWant = Clamp(RWant, -Stop, Stop) * Push;
		Catching = Seen[3] * Err > 0.0 && std::fabs(Seen[3]) > std::fabs(RWant) && std::fabs(Target) > BAR_FLICK_EDGE * GripLean();
		const double Catch = Clamp(STEER_CATCH / (V * V), 0.004, 0.15) * (1.0 + STEER_CATCH_FAST * Fast(V));
		Cmd = SteerEq + Catch * (Seen[3] - RWant) - Push * Gain * 0.25 * LeanI;
	}
	Cmd = Clamp(Cmd, -MaxSteer(), MaxSteer());
	const double AimWas = SteerAim;
	SteerAim = MoveToward(SteerAim, Cmd, Build.SteerRate * Delta);
	const double AimRate = (SteerAim - AimWas) / Delta;
	const double Riding = Clamp((V - 2.0) / 2.5, 0.0, 1.0);

	double SelfT = FrontSelfTorque();
	SelfT += FrontCarriedTorque(Delta);
	const double Is = Build.SteerInertia + ARM_INERTIA;
	const double ArmC = Lerp(ARM_DAMPING_SLOW, ARM_DAMPING, Clamp((V - 10.0) / 15.0, 0.0, 1.0));
	double C = HEAD_DAMPING + Build.DamperDamping + ArmC;
	C += Build.DamperFriction / std::max(std::fabs(SteerVel), 0.08);
	double Ks = 0.0;
	{
		const double Lever = Build.BarWidthMm / 720.0;
		const double Hold = Lerp(ARM_HOLD_SLOW, ARM_HOLD, Riding) * Lever;
		double Most = BarStrength(V);
		const double KArm = Hold + 0.5 * FrontStiffness(V) * Riding;
		// Catching a flick to the tyre's edge, the arms' held push doesn't get the Flick extra (see BAR_FLICK_EDGE).
		const double TrimMost = Catching ? Most / (1.0 + BAR_FLICK * std::max(Build.Flick - 1.0, 0.0)) : Most;
		Trim = Riding > 0.0 ? Clamp(Trim + KArm * (SteerAim - Steer) * Delta / ARM_TRIM * Riding, -TrimMost, TrimMost) : 0.0;
		const double Raw = KArm * (SteerAim - Steer) + Trim + ArmC * AimRate;
		const double Th = std::tanh(Raw / Most);
		Ks = KArm * (1.0 - Th * Th);
		BarTorque = Most * Th;
	}
	// Stepped implicitly in the damping and the arms' hold, so stiff arms stay steady.
	const double Vel = (SteerVel + Delta * (SelfT + BarTorque) / Is) / (1.0 + Delta * C / Is + Delta * Delta * Ks / Is);
	double Dyn = Steer + Vel * Delta;
	Dyn = Clamp(Dyn, -STEER_LOCK, STEER_LOCK);
	Steer = Lerp(SteerAim, Dyn, Riding);
	const double VelWas = SteerVel;
	SteerVel = (Steer - Before) / Delta;
	// What swung the front end round its axis didn't turn the rest of the bike.
	ApplyTorque(Basis * SteerAxis * (Is * (SteerVel - VelWas) / Delta * Riding));
	SteerSlow = Lerp(SteerSlow, Steer, 1.0 - std::exp(-Delta / 0.08));
	Wobble = std::max(std::fabs(Steer - SteerSlow), Wobble * std::exp(-Delta / 0.3));
}

double BikeSim::BarStrength(double V) const
{
	const double Lever = Build.BarWidthMm / 720.0;
	const double F = Fast(V);
	// A bike made to flick (a sports or naked bike's light, quick front end and a rider tucked over it) takes a
	// harder shove on the bars than a classic's or a cruiser's (beenster, 19 Nov: "slow to tip into a corner and
	// especially through chicanes"): without it every bike topped out at the same push, so their Flick made no
	// difference (SimTest/handling_test).
	const double Flicky = 1.0 + BAR_FLICK * std::max(Build.Flick - 1.0, 0.0);
	return MAX_BAR_TORQUE * Lerp(Lever, 1.0, F) * (1.0 + BAR_PUSH_FAST * F) * Flicky;
}

double BikeSim::Fast(double V) { return Clamp((V - BAR_PUSH_FROM) / (BAR_PUSH_FULL - BAR_PUSH_FROM), 0.0, 1.0); }

double BikeSim::FrontCarriedTorque(double Delta)
{
	const V3 WNow = AngularVelocity;
	const V3 VNow = LinearVelocity;
	if (!HavePrev)
	{
		PrevW = WNow;
		PrevV = VNow;
		HavePrev = true;
	}
	const V3 WDot = (WNow - PrevW) / Delta;
	const V3 ACm = (VNow - PrevV) / Delta;
	PrevW = WNow;
	PrevV = VNow;
	const V3 Axis = Basis * SteerAxis;
	const V3 RPiv = Basis * (SteerPivot - CenterOfMass);
	const V3 APiv = ACm + WDot.Cross(RPiv) + WNow.Cross(WNow.Cross(RPiv));
	const V3 R = Basis * (M3::AxisAngle(SteerAxis, -Steer) * OffsetArm);
	return Build.SteerMass * R.Cross(APiv + UP * G).Dot(Axis) + Build.SteerInertia * WDot.Dot(Axis);
}

double BikeSim::FrontSelfTorque()
{
	Wheel& F = Wheels[0];
	double T = FrontGyro().Dot(Basis * SteerAxis);
	if (!F.Contact || !F.HasContact)
	{
		TrailNow = Build.Trail;
		return T;
	}
	const V3 Axis = SteerAxis;
	const V3 Pivot = SteerPivot;
	const V3 At = F.ContactLocal;
	const V3 LongDir = F.LongDir;
	V3 Tq = (At - Pivot).Cross(F.Force);
	const double Pt = PNEUMATIC_TRAIL * Clamp(1.0 - std::fabs(F.Sy), 0.0, 1.0) * F.SlipShare;
	Tq += (-LongDir * Pt).Cross(F.FLat);
	const V3 N = F.NormalLocal;
	const double Along = Axis.Dot(N);
	if (std::fabs(Along) > 0.2)
	{
		const V3 Meet = Pivot + Axis * ((At - Pivot).Dot(N) / Along);
		TrailNow = (Meet - At).Dot(LongDir);
	}
	return T - Tq.Dot(Axis);
}

V3 BikeSim::FrontGyro() const
{
	const V3 Axis = Basis * SteerAxis;
	const V3 H = -Basis.X.Rotated(Axis, -Steer) * Build.FrontInertia * Wheels[0].Omega;
	return (AngularVelocity - Axis * SteerVel).Cross(H);
}

void BikeSim::ApplyWheelGyro()
{
	const V3 Axis = Basis * SteerAxis;
	const V3 Front = FrontGyro();
	const V3 HRear = -Basis.X * Build.RearInertia * Wheels[1].Omega;
	ApplyTorque(-(Front - Axis * Front.Dot(Axis)) - AngularVelocity.Cross(HRear));
}

double BikeSim::FrontStiffness(double V, bool Live) const
{
	const TyreParams& Tp = Build.TyreFront;
	const double Mu = Tp.GripTarmac;
	const double Fz = Build.TotalMass * G * 0.5;
	const double Trail = Live ? TrailSprings : Build.Trail;
	const double Rake = Live ? RakeNow : DegToRad(Build.RakeDeg);
	const double CAlpha = Mu * Fz * TyreModel::StiffnessAtZero(Tp) / std::tan(Tp.AlphaPeak);
	return std::max(Trail, 0.0) * std::cos(Rake) * CAlpha * Clamp(V / 6.0, 0.15, 1.0);
}

void BikeSim::UpdateEngine(double Delta)
{
	Wheel& Rear = Wheels[1];
	const bool InNeutral = Gear == NEUTRAL;
	const double Ratio = Build.OverallRatio(std::max(Gear, 1));
	const double WheelRpm = Rear.Omega * Ratio * 60.0 / TAU;
	const double IdleRpm = Build.IdleRpm * Heat.Idle;   // higher on the choke while it's cold
	const double ClutchRpm = IdleRpm + 900.0;
	// The lever: pulled in over CLUTCH_PULL, let out over CLUTCH_LET_OUT, biting as it comes out.
	Clutch = MoveToward(Clutch, ClutchIn ? 1.0 : 0.0, Delta / (ClutchIn ? CLUTCH_PULL : CLUTCH_LET_OUT));
	const double Drive = 1.0 - Clutch;   // the share of the engine's pull that reaches the box
	const bool Engaged = WheelRpm >= ClutchRpm && !InNeutral && Clutch <= 0.0;
	const bool Shifting = ShiftTimer > 0.0;
	ShiftTimer -= Delta;
	if (Starting > 0.0)
	{
		// The starter cranking it over; it fires when it's done.
		Starting -= Delta;
		Rpm = std::max(Rpm, IdleRpm * 0.3);
		if (Starting <= 0.0)
		{
			Starting = 0.0;
			EngineOn = true;
			Rpm = std::max(Rpm, IdleRpm);
		}
	}

	ClutchKick = 0.0;
	if (InNeutral || Clutch > 0.0)
	{
		if (EngineOn)
		{
			// Nothing but the engine's own flywheel to spin: it revs freely, quick to rise on the
			// throttle and slower to fall back to idle, and bounces off the limiter.
			const double Free = Lerp(IdleRpm, Build.Redline * 1.01, std::pow(std::max(ThrottleEff, 0.0), 0.8));
			Rpm = Lerp(Rpm, Free, 1.0 - std::exp(-(Free > Rpm ? 6.0 : 2.5) * Delta));
			if (Rpm >= Build.Redline) Rpm -= Build.Redline * 0.04;
			if (!InNeutral && Drive > 0.0)
			{
				// Letting the lever out: as it bites the revs are pulled round to the back wheel's
				// (or launch revs, pulling away), so they meet it by the time it's all the way out.
				const double Launch = Lerp(IdleRpm, Build.PeakTorqueRpm * 0.75, ThrottleEff);
				const double Meet = WheelRpm >= ClutchRpm ? WheelRpm : std::max(Launch, WheelRpm);
				const double Was = Rpm;
				Rpm = Lerp(Rpm, std::max(Meet, IdleRpm), 1.0 - std::exp(-CLUTCH_BITE * Drive * Delta));
				// [wheelies, Nov 30] The flywheel's spin, given up as the revs are pulled down (a clutch-up).
				const double Spun = std::max(Was - Rpm, 0.0) * TAU / 60.0 / std::max(Delta, 1e-4);
				ClutchKick = std::min(FLYWHEEL_PER_NM * Build.PeakTorque * Spun, 3.0 * Build.PeakTorque);
			}
		}
	}
	else if (Shifting && EngineOn)
	{
		// The clutch is in: the revs fall (or blip up) to the new gear's speed instead of jumping.
		const double F = Clamp(1.0 - ShiftTimer / std::max(Build.ShiftTime, 0.01), 0.0, 1.0);
		Rpm = Lerp(ShiftFromRpm, std::max(WheelRpm, IdleRpm), F * F);
	}
	else if (Engaged)
	{
		Rpm = WheelRpm;
	}
	else if (EngineOn)
	{
		// Slipping clutch: the engine holds launch revs while the wheel catches up. Lighting up a
		// burnout the rider lets it rev on into the power, the clutch slipping, to break the tyre loose.
		const double Launch = Lerp(IdleRpm, Burnout > 0.0 ? Build.Redline * 0.8 : Build.PeakTorqueRpm * 0.75, ThrottleEff);
		Rpm = Lerp(Rpm, std::max(Launch, WheelRpm), 1.0 - std::exp(-10.0 * Delta));
	}

	// The rider's wrist: with realism at 0.5 and up the throttle is rolled on and off smoothly.
	const double Smooth = Clamp(Assist * 2.0, 0.0, 1.0);
	const double Rate = Lerp(1000.0, Throttle > ThrottleEff ? 5.0 : 8.0, Smooth);
	ThrottleEff = MoveToward(ThrottleEff, Throttle, Rate * Delta);
	ShiftLoad = ThrottleEff > ShiftLoad + 0.35 ? ThrottleEff : Lerp(ShiftLoad, ThrottleEff, 1.0 - std::exp(-1.5 * Delta));
	const double VGround = std::max(std::fabs(Speed), 1.0);
	const double SpinRatio = (Rear.Omega * Rear.REff - VGround) / VGround;
	double TcTarget = 1.0;
	const double AidStrength = Build.TractionControl ? Build.TractionStrength : 0.0;
	double Tc = std::max(std::min(1.0, Assist), AidStrength);
	// [wheelies, Nov 19] Weight back for a wheelie, even at full sim, the rider works the throttle against
	// the back tyre spinning up (a snapped-open trigger otherwise just spins a tall adventure bike's
	// dual-sport tyre and the front never comes up): their own feel, as at Riding realism 0.5.
	if (BodyShift < -0.15 && Rear.Contact) Tc = std::max(Tc, Clamp((-BodyShift - 0.15) / 0.35, 0.0, 1.0) * 0.6);
	double TcFrom = 0.12, TcGain = 4.0;
	if (Build.TractionControl) TcFrom = Lerp(0.1, 0.06, Clamp(AidStrength, 0.0, 1.0));
	else
	{
		TcFrom = Build.TyreRear.KappaPeak * RIDER_SPIN_FROM;
		TcGain = RIDER_SPIN_FEEL / Build.TyreRear.KappaPeak;
	}
	if (Build.LeanTraction > 0.0)
	{
		// Lean-angle traction control: the further over the bike is, the less spin it allows before it
		// cuts the power, as a slide at full lean is the one that throws you off (bike_build.gd
		// lean_slip_allowance).
		const double Firm = Clamp(Build.LeanTraction, 0.0, 1.0);
		const double T = Clamp(std::fabs(LeanAngle) / LEAN_TC_FULL, 0.0, 1.0);
		const double LeanFrom = Lerp(Lerp(0.14, 0.09, Firm), Lerp(0.06, 0.02, Firm), T);
		if (LeanFrom < TcFrom)
		{
			TcFrom = LeanFrom;
			TcGain = std::max(TcGain, 4.0);
		}
		Tc = std::max(Tc, Build.LeanTraction);
	}
	if (Tc > 0.05 && SpinRatio > TcFrom && Rear.Contact && Burnout <= 0.0)
		TcTarget = Clamp(1.0 - (SpinRatio - TcFrom) * TcGain * Tc, 0.15, 1.0);
	if (!Wheels[0].Contact && Rear.Contact && PitchAngle > DegToRad(1.5))
	{
		const double Over = PitchAngle - WheelieTarget();
		const double Rising = AngularVelocity.Dot(Basis.X);
		const double Ahead = Over + std::max(Rising, 0.0) * 0.45;
		if (Ahead > 0.0) TcTarget = std::min(TcTarget, Clamp(1.0 - Ahead * 8.0 * Steadiness(), 0.0, 1.0));
	}
	const double PitchOverRoad = PitchAngle - RoadPitch;
	if (Build.AntiWheelie > 0.0 && PitchOverRoad > DegToRad(2.0))
	{
		// The ECU's anti-wheelie trims the power to keep the front wheel skimming the road (a gentle
		// level lets it come up further), by the bike's pitch against the road, not the horizon:
		// climbing a steep hill isn't a wheelie.
		const double Cap = DegToRad(Lerp(20.0, 4.0, std::min(Build.AntiWheelie, 1.0)));
		TcTarget = std::min(TcTarget, Clamp(1.0 - (PitchOverRoad - Cap) * 12.0, 0.05, 1.0));
	}
	Traction = Lerp(Traction, TcTarget, 1.0 - std::exp(-25.0 * Delta));
	// [ride modes] A soft mode gives less for the first of the twistgrip (a sharp one more), and a low one less of the power.
	const double Wrist = Build.ThrottleSoft != 0.0 ? std::pow(ThrottleEff, 1.0 + Build.ThrottleSoft) : ThrottleEff;
	double EngineNm = Build.EngineTorque(Rpm) * Wrist * Build.PowerMode * Traction * Heat.Power;   // a cold engine is a little down, an overheating one more so
	if (Rpm >= Build.Redline) EngineNm = 0.0;   // rev limiter
	double Made = std::max(EngineNm, 0.0);
	if (Engaged) EngineNm -= (1.0 - ThrottleEff) * Build.PeakTorque * 0.25 * Build.EngineBrake * Clamp(Rpm / Build.Redline, 0.0, 1.0);
	if (Shifting)
	{
		EngineNm = 0.0;
		Made = 0.0;
	}
	if (InNeutral)
	{
		// Nothing to drive: the back wheel just rolls.
		Made *= FREE_REV_LOAD;
		EngineNm = 0.0;
	}
	else if (Clutch > 0.0)
	{
		// The clutch in, or biting as it comes out: only its share of the pull gets through.
		Made *= Lerp(FREE_REV_LOAD, 1.0, Drive);
		EngineNm *= Drive;
		EngineNm += ClutchKick * Traction;
	}
	if (!EngineOn)
	{
		// Engine off: the bike just rolls. The revs fall away to nothing (or turn with the wheel).
		EngineNm = 0.0;
		Made = 0.0;
		if (Starting <= 0.0) Rpm = Engaged ? WheelRpm : MoveToward(Rpm, 0.0, 3000.0 * Delta);
	}
	if (EngineOn && Starting <= 0.0 && !AutoShift && Gear >= STALL_GEAR && Clutch <= 0.0 && !Shifting && Rear.Contact && WheelRpm < IdleRpm * STALL_SHARE)
	{
		// Too tall a gear for the road speed with the clutch out: it stalls (see STALL_GEAR).
		EngineOn = false;
		++Stalls;
		EngineNm = 0.0;
		Made = 0.0;
		Rpm = std::max(WheelRpm, 0.0);
	}
	EngineKw = Made * Rpm * TAU / 60.0 / 1000.0;
	Overrun = EngineOn && Engaged && !Shifting && ThrottleEff < 0.02 && Rpm > IdleRpm * 1.3;
	// Lighting a burnout the rider dumps the clutch on high revs: the flywheel's spin kicks the back
	// tyre loose, where the engine's steady pull alone barely beats its grip.
	if (Burnout > 0.0 && Rear.Omega * Build.RearRadius - Speed < 6.0) EngineNm *= 2.0;
	Rear.DriveTorque = EngineNm * Ratio * Build.DrivetrainEfficiency;
	Rpm = Clamp(Rpm, EngineOn ? IdleRpm * 0.9 : 0.0, Build.Redline * 1.02);

	SinceShift += Delta;
	if (AutoShift && InNeutral)
	{
		// The automatic box drops into a gear that suits the road speed as soon as the rider opens
		// the throttle (first from a standstill); it never picks neutral by itself.
		if (EngineOn && Throttle > 0.05) Select(GearForSpeed());
	}
	else if (AutoShift && !Shifting && SinceShift > 0.6)
	{
		const double RoadRpm = std::fabs(Speed) / Build.RearRadius * Ratio * 60.0 / TAU;
		// Flat out near the top speed the back tyre creeps a little (the drive needs it), so the revs sit
		// a shade over the road's: the box goes by the engine's revs then (not while it's spinning up).
		const double UpRpm = SpinRatio < 0.05 ? std::max(RoadRpm, Rpm) : RoadRpm;
		const double UpAt = AutoUpRpm(ShiftLoad);
		const double FloorRpm = AutoFloorRpm(ShiftLoad);
		if (Gear < Build.GearCount() && UpRpm > UpAt && RoadRpm * Build.OverallRatio(Gear + 1) / Ratio > FloorRpm * 1.1)
			Select(Gear + 1);
		else if (Gear > 1)
		{
			const double LowerRpm = RoadRpm * Build.OverallRatio(Gear - 1) / Ratio;
			if (RoadRpm < FloorRpm && LowerRpm < std::min(Build.Redline * 0.8, UpAt)) Select(Gear - 1);
		}
	}
}

double BikeSim::AutoUpRpm(double Load) const
{
	const double Easy = std::max(Build.PeakTorqueRpm * 0.55, Build.IdleRpm * 3.5);
	return Lerp(Easy, Build.Redline * 0.9, std::pow(Clamp(Load, 0.0, 1.0), 1.5));
}

double BikeSim::AutoFloorRpm(double Load) const
{
	const double Lug = std::max(Build.PeakTorqueRpm * 0.4, Build.IdleRpm * 2.0);
	return Lerp(Lug, Build.PeakTorqueRpm * 0.7, std::pow(Clamp(Load, 0.0, 1.0), 2.0));
}

void BikeSim::Select(int NewGear)
{
	if (NewGear == Gear) return;
	ShiftFromRpm = Rpm;
	Gear = NewGear;
	// Into a gear the clutch is in for a moment while the revs meet it; into neutral the drive lets go.
	ShiftTimer = NewGear != NEUTRAL ? Build.ShiftTime : 0.0;
	SinceShift = 0.0;
}

bool BikeSim::ShiftUp()
{
	if (Gear == 1 && std::fabs(Speed) < NEUTRAL_FIND_SPEED) Select(NEUTRAL);
	else if (Gear == NEUTRAL) Select(std::min(2, Build.GearCount()));
	else if (Gear < Build.GearCount()) Select(Gear + 1);
	else return false;
	return true;
}

bool BikeSim::ShiftDown()
{
	if (Gear == 2 && std::fabs(Speed) < NEUTRAL_FIND_SPEED) Select(NEUTRAL);
	else if (Gear == NEUTRAL) Select(1);
	else if (Gear > 1) Select(Gear - 1);
	else return false;
	return true;
}

std::string BikeSim::StartEngine(double Struggle, double CrankFor)
{
	if (EngineOn || Starting > 0.0) return "";
	if (IsCrashed) return "Pick the bike up first.";
	if (FuelLitres <= 0.0) return "Out of petrol.";
	Starting = (CrankFor > 0.0 ? CrankFor : START_TIME) + (Struggle >= STRUGGLE_FROM ? STRUGGLE_CRANK * Clamp(Struggle, 0.0, 1.0) : 0.0);
	return "";
}

void BikeSim::StopEngine()
{
	Starting = 0.0;
	EngineOn = false;
}

int BikeSim::GearForSpeed() const
{
	for (int Gi = 1; Gi <= Build.GearCount(); ++Gi)
		if (std::fabs(Speed) / Build.RearRadius * Build.OverallRatio(Gi) * 60.0 / TAU < Build.Redline * 0.8) return Gi;
	return Build.GearCount();
}

double BikeSim::WheelieTarget() const
{
	// Without asking for one (weight right back), the rider keeps the front down: a big twin lifts it
	// at full throttle in first, and a rider who isn't after a wheelie rolls off. Asked for, the
	// wheel comes up to a balance point a little higher the further back the weight is.
	// Asked for, nothing holds it up: the rider keeps it there with the throttle and their weight.
	// Only near the loop-over point does the rider's instinct (and more so with more assist) roll
	// off and cover the rear brake.
	// [wheelies, beenster Nov 19: "a little hard to pull ... even with assists turned off"] Only weight
	// right back (-0.6 or more) let it up before: a pad's stick pulled part way back while leaning, or the
	// weight key let go a moment early, held the front down as if sat in the middle. Now the further back,
	// the higher it's let come: from a little back (-0.15, a few degrees up) to right back (the full
	// balance point). Sat in the middle still keeps it down (beenster's earlier rule, sim_test).
	double T = 0.0;
	const double Back = Clamp((-BodyShift - 0.15) / 0.4, 0.0, 1.0);
	if (Back > 0.0) T = Lerp(DegToRad(14.0), Lerp(DegToRad(78.0), DegToRad(46.0), Clamp(Assist, 0.0, 1.0)), Back * Back);
	if (Build.AntiWheelie > 0.0) T = std::min(T, DegToRad(Lerp(20.0, 4.0, std::min(Build.AntiWheelie, 1.0))));
	return T;
}

void BikeSim::WheelForces(Wheel& W, double Delta)
{
	const M3& B = Basis;
	const V3 Up = B.Y;
	const bool IsFront = W.IsFront;
	const TyreParams& Tp = IsFront ? Build.TyreFront : Build.TyreRear;
	const double Radius = W.Radius;
	const double RollK = Build.Rolling;
	const double Crown = std::min(Tp.Crown, Radius * 0.6);
	const double Travel = W.Travel;
	const double QWas = W.Compression;
	// Where the axle would sit fully extended, and the way it moves as the suspension squashes.
	V3 Axle0, Path;
	if (IsFront)
	{
		const M3 Turn = M3::AxisAngle(SteerAxis, -Steer);
		Axle0 = W.Axle + Turn * OffsetArm - OffsetArm;
		Path = Turn * Build.ForkPath;
	}
	else
	{
		Path = Build.RearPathAt(QWas);
		Axle0 = Build.RearAxleAt(QWas) - Path * QWas;
	}
	const V3 Mount = BodyToWorld(Axle0 + Path * Travel);
	const double RayLen = Travel + Radius + Crown * 2.0;
	const RayHit Hit = Ray ? Ray(Mount, Mount - Up * RayLen) : RayHit();
	const double InertiaW = W.Inertia;

	V3 Heading = -B.Z;
	V3 AxleDir = B.X;
	if (IsFront)
	{
		const V3 Axis = B * SteerAxis;
		Heading = Heading.Rotated(Axis, -Steer);
		AxleDir = AxleDir.Rotated(Axis, -Steer);
	}
	double RawComp = -1.0;
	V3 N = UP;
	double CosCam = 1.0;
	int HitSurf = SURF_GRASS;
	const V3 PathW = B * Path;
	double Slide = 1.0;
	if (Hit.Hit)
	{
		N = Hit.Normal;
		HitSurf = Hit.Surface;
		const double SinCam = Clamp(AxleDir.Dot(N), -0.95, 0.95);
		CosCam = std::sqrt(1.0 - SinCam * SinCam);
		Slide = std::max(PathW.Dot(N), 0.2);
		const double HMount = (Mount - Hit.Position).Dot(N);
		const double Extended = (HMount - Crown - (Radius - Crown) * CosCam) / Slide;
		RawComp = Travel - Extended + Hit.Lift / Slide;
		for (const CattleGrid& Gr : Grids)
		{
			const V3 D = Hit.Position - Gr.Centre;
			const double U = D.x * Gr.Along.x + D.z * Gr.Along.z;
			const double Across = std::fabs(D.x * Gr.Along.z - D.z * Gr.Along.x);
			if (std::fabs(U) > Gr.HalfLength || Across > Gr.HalfWidth || std::fabs(D.y) > 1.0) continue;
			// Up on the bar tops, dipping a little between them: the dip fades out with speed, where
			// the sim's tick couldn't follow it (the sound carries the buzz then).
			const double Dip = 0.003 * (0.5 - 0.5 * std::cos(TAU * U / Gr.Pitch)) * Clamp(1.0 - std::fabs(Speed) / 6.0, 0.0, 1.0);
			// The tyre wraps round the edge (taking about half the step in its carcass) and rolls up
			// onto the first bar over the length it takes to climb it.
			const double Climb = std::sqrt(2.0 * Radius * Gr.Proud);
			const double Rise = SmoothStep(0.0, Climb, Gr.HalfLength - std::fabs(U));
			RawComp += (Gr.Proud * 0.5 * Rise - Dip) / Slide;
			HitSurf = SURF_GRID;
			break;
		}
	}

	if (RawComp < 0.0)
	{
		W.Contact = false;
		W.Load = 0.0;
		W.Compression = MoveToward(W.Compression, 0.0, Delta * 2.0);
		W.Centre = Axle0 + Path * W.Compression;
		double OmegaAir = W.Omega + W.DriveTorque * Delta / InertiaW;
		const double Spun = OmegaAir;
		OmegaAir = MoveToward(OmegaAir, 0.0, W.BrakeTorque * Delta / InertiaW);
		W.BrakeUsed = std::fabs(Spun - OmegaAir) * InertiaW / Delta;
		W.Omega = OmegaAir * 0.999;
		W.Spin = std::fmod(W.Spin + W.Omega * Delta, TAU);
		W.Slip = W.GripUsed = W.Kappa = W.Alpha = W.Sy = W.FSide = W.FSusp = W.PSlip = W.PRoll = 0.0;
		W.Eased = W.Bottomed = false;
		W.Force = W.FLat = V3();
		return;
	}

	// The spring is preloaded: until the road pushes harder than that only the tyre squashes.
	const double Rate = W.Spring;
	const double PreGap = Rate * W.Preload / TYRE_RATE;
	const double Comp = Clamp(RawComp - PreGap, 0.0, Travel);
	const bool WasTouching = W.Contact;
	const double Closing = -(LinearVelocity + AngularVelocity.Cross(Mount - Position)).Dot(N) / Slide;
	const double CompVel = WasTouching ? (Comp - QWas) / Delta : Closing;
	const double RawVel = WasTouching ? (RawComp - W.Raw) / Delta : Closing;
	W.Raw = RawComp;
	W.Compression = Comp;
	W.Centre = Axle0 + Path * Comp;
	double DampForce;
	if (CompVel > 0.0)
	{
		const double Knee = W.Knee;
		DampForce = W.Bump * (CompVel < Knee ? CompVel : Knee + (CompVel - Knee) * 0.45);
	}
	else DampForce = W.Rebound * CompVel;
	double FSusp;
	if (RawComp <= PreGap) FSusp = TYRE_RATE * RawComp;
	else FSusp = BikeSpec::SpringForce(Rate, Comp, Travel, W.Prog, W.Preload) + DampForce;
	W.Bottomed = RawComp - PreGap > Travel;
	if (W.Bottomed)
	{
		const double Over = RawComp - PreGap - Travel;
		FSusp += Over * 160000.0 + RawVel * (RawVel > 0.0 ? 9000.0 : 14000.0);
	}
	FSusp = std::max(FSusp, 0.0);
	W.FSusp = FSusp;
	W.Contact = true;
	W.Surf = HitSurf;

	// Where the crown touches: down the wheel's plane to the crown's centre, then onto the road.
	V3 Down = -N - AxleDir * (-N).Dot(AxleDir);
	Down = Down.Length() > 0.01 ? Down.Normalized() : -Up;
	const V3 Centre = BodyToWorld(Axle0 + Path * Comp);
	V3 Contact = Centre + Down * (Radius - Crown) - N * Crown;
	Contact -= N * (Contact - Hit.Position).Dot(N);
	const double REff = (Radius - Crown) + Crown * CosCam;
	W.REff = REff;
	W.ContactPos = Contact;
	W.HasContact = true;
	W.Normal = N;
	const V3 Arm = Contact - Position;

	V3 LongDir = N.Cross(AxleDir);
	LongDir = LongDir.Length() > 0.1 ? LongDir.Normalized() : (Heading - N * Heading.Dot(N)).Normalized();
	const V3 LatDir = N.Cross(LongDir);

	// The tyre's load: the suspension pushes only along its own travel.
	double Push = FSusp;
	if (!IsFront)
	{
		const double Dt = W.DriveTorque;
		const V3 Pull = B * Build.ChainPullAt(Axle0 + Path * Comp, Dt >= 0.0);
		Push -= std::fabs(Dt) / Build.SprocketRRear * Pull.Dot(PathW);
	}
	double Along = N.Dot(PathW) + Clamp(W.Rx, -1.6, 1.6) * LongDir.Dot(PathW) + Clamp(W.Ry, -1.6, 1.6) * LatDir.Dot(PathW);
	if (W.BrakeTorque > 0.0 && std::fabs(W.Omega) > 0.5)
	{
		const double React = std::max(-Clamp(W.Rx, -1.6, 1.6), 0.0) * REff * Sign(W.Omega);
		if (!IsFront) Along += React / Build.SwingLength;
		else if (Build.ForkLink > 0.0) Along -= React / Build.ForkLink;
	}
	const double Fz = Clamp(Push / std::max(Along, 0.5), 0.0, Build.TotalMass * G * 6.0);
	W.Load = Fz;
	ApplyForce(N * Fz, Arm);
	V3 VContact = LinearVelocity + AngularVelocity.Cross(Arm);
	if (IsFront) VContact += (B * SteerAxis * -SteerVel).Cross(Contact - BodyToWorld(SteerPivot));
	const double VLong = VContact.Dot(LongDir);
	const double VLat = VContact.Dot(LatDir);
	const double VAbs = std::fabs(VLong);
	const double MuSurf = Build.TyreGrip(IsFront, HitSurf) * Heat.TyreGrip(IsFront ? 0 : 1, HitSurf);   // a cold tyre (or a cooked one) grips less
	const double Mu = TyreModel::MuAt(MuSurf, Fz, Build.TotalMass * G * 0.5, Tp);
	const double FPeak = Mu * Fz;
	const double Bc = TyreModel::StiffnessAtZero(Tp);
	const double Kp = Tp.KappaPeak;
	const double Ap = Tp.AlphaPeak;
	W.Mu = Mu;

	// Lateral: slip angle and camber thrust as one normalised slip, built over the relaxation length.
	const double Alpha = std::atan2(VLat, std::max(VAbs, LAT_SLIP_SPEED));
	const double CamLeft = std::asin(Clamp(-Down.Dot(LatDir), -1.0, 1.0));
	W.Camber = -CamLeft;
	W.Alpha = Alpha;
	const double RollingIn = Clamp((VAbs - 1.0) / 3.0, 0.0, 1.0);
	const double TanA = std::tan(Clamp(Alpha, -TyreModel::MAX_SLIP_ANGLE, TyreModel::MAX_SLIP_ANGLE));
	const double SyNow = -TanA / std::tan(Ap) + Tp.Camber * CamLeft / (std::max(Mu, 0.1) * Bc) * RollingIn;
	double Sy = SyNow;
	if (WasTouching)
	{
		const double Keep = std::exp(-std::max(VAbs, RELAX_SPEED) * Delta / Tp.Relax);
		Sy = SyNow + (W.Sy - SyNow) * Keep;
	}
	W.Sy = Sy;
	const double SySlip = -TanA / std::tan(Ap);
	W.SlipShare = std::fabs(SyNow) > 1e-4 ? Clamp(SySlip / SyNow, 0.0, 1.0) : 1.0;

	// Longitudinal: the new spin solved implicitly against the tyre's own curve.
	const double Vden = std::max(VAbs, LONG_SLIP_SPEED);
	double Omega = W.Omega + W.DriveTorque * Delta / InertiaW;
	const double OmegaDriven = Omega;
	Omega = MoveToward(Omega, 0.0, W.BrakeTorque * Delta / InertiaW);
	double OmegaNew = SolveSpin(Omega, VLong, Vden, REff, Kp, Sy, FPeak, InertiaW / Delta, Tp);
	bool Eased = false;
	const double Care = BrakeCare(IsFront);
	if (Care > 0.0 && VLong > 1.0 && W.BrakeTorque > 0.0)
	{
		// The rider (or ABS) eases the brake before it goes past the grip left with the cornering.
		const double Left = std::max(std::sqrt(std::max(1.0 - Sy * Sy, 0.0)), 0.25);
		const double Allowed = Left * (IsFront ? BRAKE_KEEP_FRONT : BRAKE_KEEP_REAR) + CARELESS_SLIP * (1.0 - Care) / Care;
		if ((OmegaNew * REff - VLong) / Vden / Kp < -Allowed)
		{
			OmegaNew = std::max((VLong - Allowed * Kp * Vden) / REff, 0.0);
			Eased = true;
		}
	}
	W.Eased = Eased;
	const double Sx = (OmegaNew * REff - VLong) / Vden / Kp;
	double Gx, Gy;
	TyreModel::Combined(Sx, Sy, Tp, Gx, Gy);
	double Fx = FPeak * Gx;
	double Fy = FPeak * Gy;
	W.BrakeUsed = W.BrakeTorque > 0.0
		? Clamp(Sign(OmegaDriven) * (InertiaW / Delta * (OmegaDriven - OmegaNew) - REff * Fx), 0.0, W.BrakeTorque) : 0.0;
	W.Kappa = Sx * Kp;
	const double Rho = std::sqrt(Sx * Sx + Sy * Sy);
	W.GripUsed = Rho <= 1.0 ? std::sqrt(Gx * Gx + Gy * Gy) : Rho;
	const double SlipRatio = Clamp(Rho - 1.0, 0.0, 1.0);
	// At a crawl the tyre can't push harder sideways than it takes to stop the sideways creep.
	const double FyCap = std::fabs(VLat) * Build.TotalMass * 0.5 / Delta;
	Fy = Clamp(Fy, -FyCap, FyCap);
	W.PSlip = std::fabs(Fx * (OmegaNew * REff - VLong)) + std::fabs(Fy * VLat);
	W.PRoll = RollK * Fz * VAbs;
	Fx -= Sign(VLong) * RollK * Fz;
	W.Slip = SlipRatio;
	W.Rx = Fx / std::max(Fz, 1.0);
	W.Ry = Lerp(W.Ry, Fy / std::max(Fz, 1.0), 1.0 - std::exp(-Delta / 0.15));
	W.Omega = OmegaNew;
	W.Spin = std::fmod(W.Spin + OmegaNew * Delta, TAU);
	const V3 F = LongDir * Fx + LatDir * Fy;
	W.FSide = F.Dot(B.X);
	const M3 ToBike = B.Transposed();
	W.Force = ToBike * (F + N * Fz);
	W.FLat = ToBike * (LatDir * Fy);
	W.LongDir = ToBike * LongDir;
	W.ContactLocal = WorldToBody(Contact);
	W.NormalLocal = ToBike * N;
	ApplyForce(F, Arm);
}

double BikeSim::SolveSpin(double Omega0, double VLong, double Vden, double R, double Kp, double Sy, double FPeak,
	double IDt, const TyreParams& Tp)
{
	// Where the wheel's spin change balances the tyre's grip: I (w - w0) / dt = -r Fx(w), solved
	// by regula falsi (Illinois) between w0 and rolling speed, where the answer always lies.
	auto Fx = [&](double W) {
		double Gx, Gy;
		TyreModel::Combined((W * R - VLong) / Vden / Kp, Sy, Tp, Gx, Gy);
		return Gx;
	};
	const double Roll = VLong / R;
	double A = Omega0, B = Roll;
	double Fa = R * FPeak * Fx(A);
	if (std::fabs(Fa) < 1e-6 || std::fabs(A - B) < 1e-5) return A;
	double Fb = IDt * (B - Omega0);
	int Side = 0;
	for (int i = 0; i < 10; ++i)
	{
		const double C = (A * Fb - B * Fa) / (Fb - Fa);
		const double Fc = IDt * (C - Omega0) + R * FPeak * Fx(C);
		if (std::fabs(Fc) < 0.5 || std::fabs(B - A) < 1e-4) return C;
		if ((Fc > 0.0) == (Fb > 0.0))
		{
			B = C;
			Fb = Fc;
			if (Side == -1) Fa *= 0.5;
			Side = -1;
		}
		else
		{
			A = C;
			Fa = Fc;
			if (Side == 1) Fb *= 0.5;
			Side = 1;
		}
	}
	return (A * Fb - B * Fa) / (Fb - Fa);
}

double BikeSim::BrakeCare(bool IsFront) const
{
	if (IsFront ? Build.AbsFront : Build.AbsRear) return 1.0;
	if (IsFront) return Clamp(Assist * 2.0, 0.0, 1.0);
	return 0.0;
}

void BikeSim::ApplyAero()
{
	const V3 Air = LinearVelocity - Wind;
	ApplyCentralForce(Air * (-0.5 * AIR_DENSITY * Build.CdA * Air.Length()));
	// The crosswind's extra push on the side of bike and rider (none in still air, so a calm day
	// rides exactly as before): across the bike, the wind's own part of the air on its side.
	WindForce = V3();
	if (Wind.Dot(Wind) < 1e-6) return;
	V3 Side = Basis.X;
	Side.y = 0.0;
	if (Side.Dot(Side) < 1e-6) return;
	Side = Side.Normalized();
	const double Across = Wind.Dot(Side);
	WindForce = Side * (0.5 * AIR_DENSITY * Build.CdA * (SIDE_AREA - 1.0) * Across * std::fabs(Across));
	ApplyCentralForce(WindForce);
}

void BikeSim::UpdateFeet(double Delta)
{
	// Burnouts and paddling (bike.gd _update_feet). Front brake and throttle at a standstill spin the
	// back tyre up in a cloud of smoke; holding the front brake at a standstill with the throttle
	// shut lets the rider walk the bike backwards with their feet, steering with the bars.
	const bool Still = std::fabs(Speed) < 0.4;
	const bool OnGround = Wheels[0].Contact && Wheels[1].Contact;
	// ([168 robot, build 167] "when my riders foot is down the bike shouldnt move": the front brake held at a
	// stop, as anyone does on a hill, walked it backwards. Now the rider also pulls the stick back for it.)
	if (Paddling)
	{
		if (FrontBrake < 0.3 || Throttle > 0.1 || !OnGround || BodyShift > -0.3) Paddling = false;
	}
	else if (Still && OnGround && FrontBrake > 0.5 && Throttle < 0.05 && BodyShift < -0.5)
	{
		StoppedBrake += Delta;
		if (StoppedBrake >= PADDLE_HOLD) Paddling = true;
	}
	else StoppedBrake = 0.0;
	if (Paddling) StoppedBrake = 0.0;
	const bool Lit = EngineOn && Gear != NEUTRAL && Clutch < 0.5 && OnGround && FrontBrake > 0.5 && Throttle > 0.35
		&& std::fabs(Speed) < BURNOUT_SPEED && PitchAngle - RoadPitch < DegToRad(8.0);
	const double SpinV = Wheels[1].Omega * Build.RearRadius - Speed;
	const double Target = Lit ? Clamp(SpinV / 12.0, 0.0, 1.0) * Throttle : 0.0;
	Burnout = MoveToward(Burnout, Target, Delta * 3.0);
	if (Lit && Burnout <= 0.0) BurnoutAt = Position;   // where the rider's feet are planted
	if (Lit && Burnout < 0.05) Burnout = 0.05;   // it has to start somewhere
}

void BikeSim::ApplyDonut(double Delta)
{
	// Circle burnouts: lit up, the rider pivots the bike round the braked front wheel and the
	// spinning back tyre slides round in a circle of smoke; lean input swings it round.
	if (Burnout <= 0.0)
	{
		DonutTurn = 0.0;
		return;
	}
	BurnoutTime += Burnout * Delta;
	const M3& B = Basis;
	const double YawRate = AngularVelocity.Dot(B.Y);
	DonutTurn += YawRate * Delta;
	if (!(Wheels[0].Contact && Wheels[1].Contact)) return;
	const double Want = -LeanInput * DONUT_RATE * Clamp(Burnout * 1.5, 0.0, 1.0);
	const double Wb = Build.Wheelbase;
	const double IFront = Build.Inertia.y + Build.TotalMass * Wb * Wb * 0.25;
	const double Grip = Build.TyreGrip(false, Wheels[1].Surf) * Wheels[1].Load;
	const double Push = Clamp((Want - YawRate) * IFront * 8.0 / Wb, -Grip, Grip);
	ApplyForce(B.X * Push, Wheels[1].ContactPos - Position);
}

void BikeSim::ApplyFeet()
{
	{
		const V3 Fwd = -Basis.Z;
		V3 Flat(Fwd.x, 0.0, Fwd.z);
		if (Flat.Length() > 0.01 && (Burnout > 0.0 || Paddling))
		{
			Flat = Flat.Normalized();
			const double V = LinearVelocity.Dot(Flat);
			// The front brake and the rider's legs hold it on the spot while the back tyre spins; or
			// they walk it backwards at a walking pace.
			// (Both feet planted and braced where it lit up: Godot's damping alone, 6/s, let the drive
			// walk the bike forward at 1-1.5 m/s on the locked front without the back ever breaking
			// loose. Braced against the locked front, they hold up to about 1 g.)
			double Off = (Position - BurnoutAt).Dot(Flat);
			// ([beenster, build 160] "the bikes can do a burnout backward": lit while still rolling on, the
			// spring hauled it back to where it lit, at over 1 m/s. Now the spot moves up with it while it's
			// still rolling on, and the feet only ever stop it going forward: never push it back.)
			if (Burnout > 0.0 && Off > 0.0 && V > 0.3)
			{
				BurnoutAt = BurnoutAt + Flat * Off;
				Off = 0.0;
			}
			if (Burnout > 0.0)
			{
				double Hold = Clamp(-(Off * 200.0 + V * 40.0) * Build.TotalMass, -G * Build.TotalMass, G * Build.TotalMass);
				if (Hold < 0.0 && V < 0.0) Hold = 0.0;
				ApplyCentralForce(Flat * Hold);
			}
			else ApplyCentralForce(Flat * ((-PADDLE_SPEED - V) * Build.TotalMass * 2.5));
		}
	}
	{
		// Stopped with the feet down (FEET_HOLD_SPEED): they hold it on the spot, firm enough for a steep hill,
		// until the rider pulls away (throttle open in gear, the clutch out) or walks it back or lights it up.
		const V3 Fwd = -Basis.Z;
		V3 Flat(Fwd.x, 0.0, Fwd.z);
		const bool Down = Wheels[0].Contact && Wheels[1].Contact && !IsCrashed && !Paddling && Burnout <= 0.0 && Flat.Length() > 0.01;
		const bool Driving = Throttle >= 0.05 && Gear != NEUTRAL && !ClutchIn && EngineOn;
		if (!Down || Driving || std::fabs(Speed) > FEET_LET_GO) FeetHeld = false;
		else if (!FeetHeld && (std::fabs(Speed) < FEET_HOLD_SPEED ||
			(std::fabs(Speed) < FEET_CATCH_SPEED && (Speed < 0.0 || FrontBrake > 0.05 || RearBrake > 0.05))))
		{
			FeetHeld = true;
			FeetAt = Position;
		}
		if (FeetHeld)
		{
			Flat = Flat.Normalized();
			const double V = LinearVelocity.Dot(Flat);
			// Still coming to a stop, the feet just slow it (never pull it back to where they first touched).
			if (std::fabs(V) > 0.05) FeetAt = Position;
			const double Off = (Position - FeetAt).Dot(Flat);
			const double Most = 0.6 * G * Build.TotalMass;
			ApplyCentralForce(Flat * Clamp(-(Off * 400.0 + V * 80.0) * Build.TotalMass, -Most, Most));
		}
	}
	if (!(Wheels[0].Contact || Wheels[1].Contact)) return;
	// ([beenster, build 168: "can you make it a bit easier to do a skid turn?"] The back wheel locked
	// (ABS off) and the bike leaned or steered: the back slides round, but past 25 mph a full lean went
	// on over onto its side within a second (SimTest --skidturn: lean 78, down). The rider holds it up
	// past 30 deg while it's sliding, a knee and a boot out as a flat-tracker does, so the back comes
	// round and the bike stays up.)
	{
		const Wheel& Rw = Wheels[1];
		const double Locked = Rw.Contact ? Clamp((-Rw.Kappa - 0.4) / 0.3, 0.0, 1.0) * Clamp((std::fabs(Speed) - 1.5) / 2.0, 0.0, 1.0) : 0.0;
		const double Over = std::fabs(LeanAngle) - SKID_LEAN_HOLD;
		if (Locked > 0.0 && Over > 0.0)
		{
			const V3 Ahead = -Basis.Z;
			V3 Flat(Ahead.x, 0.0, Ahead.z);
			if (Flat.Length() > 0.01)
			{
				Flat = Flat.Normalized();
				const double K = Build.TotalMass * G * Build.ComHeight * 3.0;
				const double C = 2.0 * std::sqrt(K * 60.0);
				const double Outward = LeanRate * Sign(LeanAngle) > 0.0 ? LeanRate : 0.0;   // (only against it going further)
				ApplyTorque(Flat * (-(K * Over * Sign(LeanAngle) + C * Outward) * Locked));
			}
		}
	}
	// Below walking pace the rider's feet hold the bike up: a stiff, damped roll spring that fades
	// out by 2.5 m/s, where steering balances it again.
	const double Fade = Clamp(1.0 - std::fabs(Speed) / 2.5, 0.0, 1.0);
	if (Fade <= 0.0) return;
	const V3 Fwd = -Basis.Z;
	V3 FwdFlat(Fwd.x, 0.0, Fwd.z);
	if (FwdFlat.Length() < 0.01) return;
	FwdFlat = FwdFlat.Normalized();
	const double K = Build.TotalMass * G * Build.ComHeight * 3.0;
	const double C = 2.0 * std::sqrt(K * 60.0);
	ApplyTorque(FwdFlat * (-(K * LeanAngle + C * LeanRate) * Fade));
}

void BikeSim::ApplyRiderBalance(double Delta)
{
	const M3& B = Basis;
	const V3 Fwd = -B.Z;
	const V3 FwdFlat = V3(Fwd.x, 0.0, Fwd.z).Normalized();
	const bool AnyContact = Wheels[0].Contact || Wheels[1].Contact;
	const double Mass = Build.TotalMass;
	const double Strength = Clamp((Assist - BALANCE_FROM) / (1.0 - BALANCE_FROM), 0.0, 1.0);
	double FeetDown = 1.0 - Clamp(std::fabs(Speed) - 2.0, 0.0, 1.0);
	const double Err = TargetLean() - LeanAngle;
	double RHelp = Clamp(Err * BALANCE_RATE_GAIN, -BALANCE_RATE_MAX, BALANCE_RATE_MAX);
	const double Stop = std::sqrt(2.0 * BALANCE_CATCH * std::fabs(Err));
	RHelp = Clamp(RHelp, -Stop, Stop);
	const double Used = std::max(Wheels[0].GripUsed, Wheels[1].GripUsed);
	double Tau = 4.0 * (RHelp - LeanRate) * Mass * Strength * Clamp((1.05 - Used) / 0.25, 0.0, 1.0);
	FeetDown *= Clamp((DegToRad(55.0) - std::fabs(LeanAngle)) / DegToRad(15.0), 0.0, 1.0);
	Tau = Lerp(Tau, (22.0 * Err - 4.0 * LeanRate) * Mass, FeetDown);
	// The rider's body sways on their hips and soaks up a quick rocking of the bike (a weave).
	RateSlow = Lerp(RateSlow, LeanRate, 1.0 - std::exp(-Delta / 0.5));
	if (AnyContact && !IsCrashed) Tau -= BODY_SWAY * Mass * (LeanRate - RateSlow);
	RateQuick = Lerp(RateQuick, LeanRate, 1.0 - std::exp(-Delta / STAB_SETTLE));
	if (Build.Stability > 0.0 && AnyContact && !IsCrashed)
	{
		// Stability control calms a tank-slapper or a twitchy slide, as firmly as it's set: a quick
		// rocking of the bike, and the bike yawing faster or slower than its lean turns it. It leaves
		// alone the rider rolling the bike into a turn and the turn itself.
		Tau -= (LeanRate - RateQuick) * Mass * 3.0 * Build.Stability;
		const double Turning = -G * std::tan(Clamp(LeanAngle, -1.0, 1.0)) / std::max(std::fabs(Speed), 3.0);
		ApplyTorque(UP * (-(AngularVelocity.y - Turning) * Mass * 0.8 * Build.Stability));
	}
	if (!AnyContact) Tau *= 0.4;
	ApplyTorque(FwdFlat * Tau);
	// Pitch control by shifting body weight, mostly useful in the air. On the road, weight right back is the
	// rider hauling on the bars as they open it up, enough to bring the front of a tall, long bike like the
	// adventure up on a handful (beenster, build 155: "Turned all assist off on a 800cc bike and it couldn't
	// wheelie"); weight forward is as it was.
	const V3 Right = B.X;
	// [wheelies, Nov 19] Past 0.15 back, the haul builds to all of it from half back (a stick pulled most of
	// the way, not hard against its stop), and a little stronger (was 150 at -1, so 90 at -0.6).
	// ([r158 climb] Within 0.15 of the middle it's exactly as before, 150 N m x the shift: a stick resting a
	// touch back, or a robot's shift that isn't quite 0, can't lift the front any more than it used to.)
	double PitchTau = -BodyShift * (AnyContact ? (BodyShift < 0.0 ? 150.0 : 60.0) : 220.0);
	if (AnyContact && BodyShift < -0.15)
	{
		// [wheelies, Nov 30] See PITCH_LIFT: sized to the bike, and faded once the front's up.
		const double Ask = Clamp((-BodyShift - 0.15) / 0.35, 0.0, 1.0);
		const double Size = Build.TotalMass * Build.Wheelbase / PITCH_LIFT_REF;
		const double Fade = Clamp(1.0 - (PitchAngle - RoadPitch - PITCH_LIFT_FROM) / PITCH_LIFT_FADE, 0.0, 1.0);
		const double Open = Clamp((ThrottleEff - 0.3) / 0.4, 0.0, 1.0) * Clamp(1.0 - (std::fabs(LeanAngle) - DegToRad(10.0)) / DegToRad(10.0), 0.0, 1.0);
		PitchTau = std::max(PitchTau, std::max(PITCH_HAUL, PITCH_LIFT * Size * Size * Open) * Fade * Ask);
	}
	const double PitchRate = AngularVelocity.Dot(Right);
	if (!AnyContact)
	{
		const double Revs = EngineOn ? Throttle - 0.33 : -0.2;
		PitchTau += (Revs - RearBrake * 0.6) * AIR_REV_PITCH * Build.Inertia.x;
	}
	else if (Wheels[0].Contact != Wheels[1].Contact)
		PitchTau -= PitchRate * Build.Inertia.x * Lerp(0.2, 0.8, Assist);   // a little steadying; the rest is the rider's
	ApplyTorque(Right * PitchTau);
	if (!AnyContact) ApplyTorque(-B.Y * AngularVelocity.Dot(B.Y) * Mass * 0.6);
}

void BikeSim::CheckCrash()
{
	if (std::fabs(LeanAngle) > CRASH_LEAN || std::fabs(PitchAngle) > CRASH_PITCH || Basis.Y.y < -0.2)
	{
		IsCrashed = true;
		CrashTimer = 0.0;
		GhostLeft = 0.0;   // came off by itself: the ghost's over, the next respawn starts another
	}
}
} // namespace TorqueSim
