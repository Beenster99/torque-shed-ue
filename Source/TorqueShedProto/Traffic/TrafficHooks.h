// [AI traffic] Where the bikers (stage 6) and vehicles (stage 5) plug into the traffic without either needing the other's
// files to compile: each registers from a static object in its own .cpp, e.g.
//   static const bool GHooked = (TorqueTraffic::Hooks::OnStream().push_back([](TorqueTraffic::Stream& S) { ... }), true);
// The lists are function-local statics, so the order the files load in doesn't matter.
#pragma once

#include <functional>
#include <vector>

class UWorld;
namespace TorqueSim { struct ContactCapsule; }

namespace TorqueTraffic
{
class Stream;

namespace Hooks
{
// Called once when a ride's stream is made (host and client): set a brain (Stream::SetBrain), and so on.
inline std::vector<std::function<void(Stream&)>>& OnStream()
{
	static std::vector<std::function<void(Stream&)>> List;
	return List;
}
// Called whenever ATorqueTraffic is kept for a ride (every 0.2 s while riding in the real world): find or make an actor.
inline std::vector<std::function<void(UWorld*)>>& OnKeep()
{
	static std::vector<std::function<void(UWorld*)>> List;
	return List;
}
// Called from ATorqueTraffic::Capsules: add moving capsules near (X, Y, Z) (the bike sim's frame: m, y up).
using CapsuleHook = std::function<void(const UWorld*, double X, double Y, double Z, std::vector<TorqueSim::ContactCapsule>& Out)>;
inline std::vector<CapsuleHook>& OnCapsules()
{
	static std::vector<CapsuleHook> List;
	return List;
}
} // namespace Hooks
} // namespace TorqueTraffic
