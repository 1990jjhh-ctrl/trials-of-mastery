// SKSE entry point of the Stats plugin.

#include "AddressLibrary.h"
#include "HookSites.h"
#include "Messaging.h"
#include "Serialization.h"
#include "TestHooks.h"

namespace
{
// Holds a jump for each replaced 5-byte call of the game: two of the level-up
// hook and two of the skill XP hooks, whichever are installed. Without it,
// those hooks find no room and stay off (HookSites.h).
void createGameTrampoline()
{
	const auto code = REL::Module::get().segment(REL::Segment::textx);
	const auto memory = tom::stats::createTrampoline(SKSE::GetTrampoline(), "SkyrimSE.exe", code.address() + code.size(),
		4 * tom::stats::kNearCallJumpSize);
	if (!memory) {
		SKSE::log::error("{}; the hooks in the game's code will not be installed", memory.error());
		return;
	}
	SKSE::log::info("Trampoline near SkyrimSE.exe at {:#x}, {:#x} bytes", *memory, SKSE::GetTrampoline().capacity());
}
}

SKSEPluginLoad(const SKSE::LoadInterface* a_skse)
{
	// Opens Documents/My Games/Skyrim Special Edition/SKSE/<plugin name>.log.
	SKSE::Init(a_skse);
	SKSE::log::info("{} {} loading on Skyrim {}", SKSE::GetPluginName(),
		SKSE::GetPluginVersion().string("."), a_skse->RuntimeVersion().string("."));
	tom::stats::testLogBuild();
	// Without the messages, the module does nothing: it builds no service and
	// installs no hook. The co-save callbacks need no address, and without a
	// service they keep the save's stats (kept_record.h).
	if (const auto library = tom::stats::checkGameAddressLibrary(); !library) {
		SKSE::log::critical(
			"The Address Library cannot be used: {}. The whole module is off this session; the stats in a save are "
			"kept unread",
			library.error());
		tom::stats::registerSerialization();
		return true;
	}
	createGameTrampoline();

	if (!tom::stats::registerMessageListener()) {
		SKSE::log::critical("Could not register the SKSE message listener");
		return false;
	}
	tom::stats::registerSerialization();
	return true;
}
