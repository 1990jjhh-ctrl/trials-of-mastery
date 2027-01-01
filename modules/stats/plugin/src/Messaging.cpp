#include "Messaging.h"

#include "ActorLifecycle.h"
#include "AvApplier.h"
#include "BreathDuration.h"
#include "CritChance.h"
#include "CsfSkills.h"
#include "DamageRedirection.h"
#include "FallDamage.h"
#include "GameConfig.h"
#include "HookSites.h"
#include "LevelUpHook.h"
#include "LevelUps.h"
#include "SkillTraining.h"
#include "SkillXp.h"
#include "StatBox.h"
#include "TestHooks.h"

#include <cstdint>
#include <exception>
#include <string_view>

namespace tom::stats
{
namespace
{
using Messaging = SKSE::MessagingInterface;

std::string_view messageName(std::uint32_t type)
{
	switch (type) {
	case Messaging::kPostLoad:
		return "kPostLoad";
	case Messaging::kPostPostLoad:
		return "kPostPostLoad";
	case Messaging::kPreLoadGame:
		return "kPreLoadGame";
	case Messaging::kPostLoadGame:
		return "kPostLoadGame";
	case Messaging::kSaveGame:
		return "kSaveGame";
	case Messaging::kDeleteGame:
		return "kDeleteGame";
	case Messaging::kInputLoaded:
		return "kInputLoaded";
	case Messaging::kNewGame:
		return "kNewGame";
	case Messaging::kDataLoaded:
		return "kDataLoaded";
	default:
		return "unknown";
	}
}

// Installs one feature's hooks or sinks. Nothing may escape into the game,
// which would end it, such as a file name that CSF's configs folder holds and
// that has no UTF-8 form. A set of hooks interrupted so stays off (HookSites.h).
void install(std::string_view feature, void (*installer)(const AddressLookup&), const AddressLookup& ids)
{
	try {
		installer(ids);
	} catch (const std::exception& error) {
		SKSE::log::error("{}: the install failed: {}; what is not installed yet is off this session", feature,
			error.what());
	}
}

void onDataLoaded()
{
	const AddressLookup ids;
	install("AvDelta log", prepareAvDeltaLog, ids);
	loadConfigurationAndService(ids);
	install("Race changes", registerRaceChangeSinks, ids);
	install("Level-up diagnostics", registerLevelUpDiagnostics, ids);
	install("Stat box", installStatBox, ids);
	install("Level-up hook", installLevelUpHandling, ids);
	install("Skill training", registerSkillIncreaseSink, ids);
	install("Skill XP", installSkillXpHooks, ids);
	install("CSF", installCsfSkillHooks, ids);
	install("Damage redirection", installDamageRedirection, ids);
	install("Physical crits", installPhysicalCrits, ids);
	install("Spell crits", installSpellCrits, ids);
	install("Breath duration", installBreathDuration, ids);
	install("Fall damage", installFallDamage, ids);
	testRegisterCsfCommands();
	testRegisterStatMenu();
}

void handle(const Messaging::Message& message)
{
	SKSE::log::info("SKSE message {} ({})", messageName(message.type), message.type);
	switch (message.type) {
	case Messaging::kPostLoad:
		registerCsfListener();
		return;
	case Messaging::kDataLoaded:
		onDataLoaded();
		return;
	case Messaging::kNewGame:
		onNewGame();
		return;
	case Messaging::kPostLoadGame:
		// SKSE passes whether the load succeeded as the data pointer itself.
		if (message.data == nullptr) {
			SKSE::log::warn("The load failed; the actors are not renewed");
			return;
		}
		onPostLoadGame();
		return;
	default:
		return;
	}
}

// Nothing may escape into the game, which would end it, such as when memory
// runs out. If building the AddressLookup fails at kDataLoaded, there is no
// stats service and no hook this session.
void onMessage(Messaging::Message* message)
{
	try {
		handle(*message);
	} catch (const std::exception& error) {
		SKSE::log::error("SKSE message {} failed: {}; the rest of what it starts is skipped", messageName(message->type),
			error.what());
	}
}
}

bool registerMessageListener()
{
	return SKSE::GetMessagingInterface()->RegisterListener(onMessage);
}
}
