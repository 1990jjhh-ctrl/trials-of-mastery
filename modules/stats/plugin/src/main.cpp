// SKSE entry point of the Stats plugin.

#include "AddressLibrary.h"
#include "BreathDuration.h"
#include "CritChance.h"
#include "DamageRedirection.h"
#include "FallDamage.h"
#include "HookSites.h"
#include "Messaging.h"
#include "Serialization.h"
#include "TestHooks.h"

#include <exception>
#include <string_view>

namespace
{
// Holds a jump for each replaced 5-byte call of the game, two of the level-up
// hook and two of the skill XP hooks, and what the damage redirection, the crit
// chance, the breath duration and the fall damage take, whichever are
// installed. Without it, those hooks find no room and stay off (HookSites.h).
void createGameTrampoline()
{
	const auto code = REL::Module::get().segment(REL::Segment::textx);
	const auto memory = tom::stats::createTrampoline(SKSE::GetTrampoline(), "SkyrimSE.exe", code.address() + code.size(),
		4 * tom::stats::kNearCallJumpSize + tom::stats::kDamageRedirectionTrampolineSize +
			tom::stats::kCritChanceTrampolineSize + tom::stats::kBreathDurationTrampolineSize +
			tom::stats::kFallDamageTrampolineSize + tom::stats::testTrampolineSize());
	if (!memory) {
		SKSE::log::error("{}; the hooks in the game's code will not be installed", memory.error());
		return;
	}
	SKSE::log::info("Trampoline near SkyrimSE.exe at {:#x}, {:#x} bytes", *memory, SKSE::GetTrampoline().capacity());
}

// Leaves the whole module off: without the SKSE messages it builds no service
// and installs no hook. The co-save callbacks need no address, and without a
// service they keep the save's stats (kept_record.h).
void turnOff(std::string_view what, std::string_view reason)
{
	tom::stats::registerSerialization();
	SKSE::log::critical("{}: {}. The whole module is off this session; the stats in a save are kept unread", what,
		reason);
}

// Whether SKSE keeps the plugin loaded.
bool load(const SKSE::LoadInterface& skse)
{
	SKSE::log::info("{} {} loading on Skyrim {}", SKSE::GetPluginName(),
		SKSE::GetPluginVersion().string("."), skse.RuntimeVersion().string("."));
	tom::stats::testLogBuild();
	if (const auto library = tom::stats::checkGameAddressLibrary(); !library) {
		turnOff("The Address Library cannot be used", library.error());
		return true;
	}
	if (const auto characters = tom::stats::checkCharacterLookup(); !characters) {
		turnOff("Characters or their actor values cannot be looked up", characters.error());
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
}

SKSEPluginLoad(const SKSE::LoadInterface* a_skse)
{
	// Opens Documents/My Games/Skyrim Special Edition/SKSE/<plugin name>.log.
	SKSE::Init(a_skse);
	// Nothing may escape into SKSE. load() registers for the messages last, so
	// an exception, such as when memory runs out, leaves nothing half on.
	try {
		return load(*a_skse);
	} catch (const std::exception& error) {
		turnOff("The plugin could not be set up", error.what());
		return true;
	}
}
