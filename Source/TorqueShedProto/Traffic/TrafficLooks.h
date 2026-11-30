// [AI traffic, stage 5] How the stage 5 vehicles are drawn (plain C++, so SimTest checks the poses): their models,
// wheels and liveries from Data/RideUK/Traffic/traffic.json (Tools/traffic/build.py, the vehicles thread's), and each
// vehicle's pose on its rail: a rigid one with both its axles on the road, an articulated one (an artic's unit and
// trailer, a tractor and its trailer) bending at its kingpin or hitch with the trailer's wheels following the road.
//
// The json's frame: metres, x forward, y to the vehicle's left, z up, each model's origin mid-length on its centre line
// at the ground; a wheel centred on its hub, its outer face +y (one with y < 0 is turned half round about z).
// Unreal's import of it: (100x, -100y, 100z). The cars stay the Fab cars (ATorqueRideWorld::PropModel).
#pragma once

#include "TrafficCore.h"

#include <string>
#include <vector>

namespace TorqueTraffic
{
struct LookWheel
{
	double X = 0.0, Y = 0.0, Z = 0.0;   // its hub, in its part's frame
	int Wheel = 0;                      // into Looks::Wheels
	bool Steer = false;
};
struct LookPart
{
	std::string Mesh;                   // SM_Traffic_<id>
	double MinX = -2.0, MaxX = 2.0;     // its box along x
	double HalfWidth = 1.0, Height = 2.0;
	double Joint = NaN;                 // where it hitches: an artic unit's kingpin or a tractor's hitch (- behind its origin),
	                                    // a trailer's kingpin or drawbar eye (+ ahead of its origin); NaN none
	std::vector<LookWheel> Wheels;
};
struct LookWheelDef
{
	std::string Mesh;                   // SM_TrafficWheel_<id>
	double R = 0.5;
};
struct Livery
{
	float A[3] = {0.8f, 0.8f, 0.8f}, B[3] = {0.1f, 0.1f, 0.1f};
	int Operator = -1;                  // its row in the names atlas, -1 none
	double Weight = 1.0;
};
struct KindLook
{
	std::vector<std::vector<int>> Variants;   // each a list of parts (into Looks::Parts), the first the one that pulls
	std::vector<Livery> Liveries;
	double WeightSum = 0.0;
};

class Looks
{
public:
	std::string ContentPath;            // /Game/RideUK/Traffic
	std::vector<LookPart> Parts;
	std::vector<LookWheelDef> Wheels;
	KindLook Kinds[size_t(EKind::Count)];
	int Destinations = 0;               // the buses' destination blinds

	bool Load(const std::string& JsonText, std::string& Why);
	bool Has(EKind K) const { return !Kinds[size_t(K)].Variants.empty(); }
	// Which of its kind's models and liveries a vehicle is (from its id: the same on every machine).
	const std::vector<int>* VariantOf(EKind K, uint32_t Id) const;
	const Livery* LiveryOf(EKind K, uint32_t Id) const;
	// Per-instance data 6: its operator's name, and a bus's destination (operator row + destination / 10), -1 none.
	float NameCode(EKind K, uint32_t Id) const;
	// Its length as drawn, front to back (a joined one straight), and how far its middle is ahead of the first part's
	// origin (so the stream's middle S puts it where it is).
	double LengthOf(const std::vector<int>& Variant, double* MidX = nullptr) const;

	struct PartPose
	{
		int Part = 0;
		double X = 0.0, Y = 0.0, Z = 0.0;   // its origin (ride frame)
		double Yaw = 0.0;                   // heading (cos, sin) in (x, z)
	};
	struct WheelPose
	{
		int Part = 0;                       // its index in Pose::Parts
		int Wheel = 0;
		double X = 0.0, Y = 0.0, Z = 0.0;   // in the part's frame (as the json)
		double Steer = 0.0;                 // radians, + to the right
		double Spin = 0.0;                  // radians rolled
		bool Flip = false;                  // turned half round about z (a right-hand wheel)
	};
	struct Pose
	{
		std::vector<PartPose> Parts;
		std::vector<WheelPose> Wheels;
	};
	// Where vehicle V's parts and wheels are (its view View, Rolled metres its wheels have turned through). False if it
	// has no model here or no rail.
	bool PoseOf(const Stream& S, const Vehicle& V, const VehicleView& View, double Rolled, Pose& Out) const;
};
} // namespace TorqueTraffic
