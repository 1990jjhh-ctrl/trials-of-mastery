#include "SkillTraining.h"

#include "AvApplier.h"
#include "HookSites.h"
#include "Service.h"
#include "TestHooks.h"

#include "tom/stats/core/config/tables.h"
#include "tom/stats/core/skill_level_ups.h"
#include "tom/stats/core/stats_service.h"

#include <array>
#include <cstddef>
#include <expected>
#include <format>
#include <optional>
#include <utility>

namespace tom::stats
{
namespace
{
// What one level trained, copied out of withService().
struct LevelTrained
{
	std::int32_t                               level = 0;
	std::vector<StatXp>                        split;
	std::expected<std::vector<AvDelta>, Error> deltas;
};

struct SkillTrained
{
	ActorId                   player = 0;
	std::vector<LevelTrained> levels;
};

std::string splitText(const std::vector<StatXp>& split)
{
	std::string text;
	for (const auto& [stat, xp] : split) {
		text += std::format("{}{} {:+} XP", text.empty() ? "" : ", ", stat.name, xp);
	}
	return text;
}

std::string levelsText(const std::vector<std::int32_t>& levels)
{
	if (levels.size() == 1) {
		return std::format("level {}", levels.front());
	}
	return std::format("levels {} to {}", levels.front(), levels.back());
}

// The game's 18 skills, as many as the core lists (default_tables_test.cpp).
static_assert(std::to_underlying(RE::ActorValue::kEnchanting) - std::to_underlying(RE::ActorValue::kOneHanded) + 1 == 18);

class SkillIncreases final : public RE::BSTEventSink<RE::SkillIncrease::Event>
{
public:
	RE::BSEventNotifyControl ProcessEvent(const RE::SkillIncrease::Event* event,
		RE::BSTEventSource<RE::SkillIncrease::Event>*) override
	{
		if (event == nullptr || event->player == nullptr) {
			return RE::BSEventNotifyControl::kContinue;
		}
		const auto thread = REX::W32::GetCurrentThreadId();
		const auto skill = vanillaSkillKey(event->actorValue);
		if (!skill) {
			SKSE::log::warn("Skill increase of actor value {} on thread {}: not a vanilla skill; trains nothing",
				std::to_underlying(event->actorValue), thread);
			return RE::BSEventNotifyControl::kContinue;
		}
		const float base = event->player->AsActorValueOwner()->GetBaseActorValue(event->actorValue);
		const auto  level = skillLevel(base);
		if (!level) {
			SKSE::log::warn("Skill increase of {} on thread {}: base value {} is no level; trains nothing", *skill,
				thread, base);
			return RE::BSEventNotifyControl::kContinue;
		}
		SKSE::log::info("Skill increase of {} to level {} on thread {}", *skill, *level, thread);
		trainSkillLevels("skill increase", *skill, { *level });
		return RE::BSEventNotifyControl::kContinue;
	}
};

SkillIncreases g_skillIncreases;
}

std::optional<std::string> vanillaSkillKey(RE::ActorValue skill)
{
	const auto names = vanillaSkills();
	const auto index = std::to_underlying(skill) - std::to_underlying(RE::ActorValue::kOneHanded);
	if (index < 0 || static_cast<std::size_t>(index) >= names.size()) {
		return std::nullopt;
	}
	return std::string{ names[static_cast<std::size_t>(index)] };
}

void trainSkillLevels(std::string_view cause, const std::string& skill, const std::vector<std::int32_t>& levels)
{
	if (levels.empty()) {
		return;
	}
	const auto thread = REX::W32::GetCurrentThreadId();
	const auto trained = withService([&](StatsService& service) {
		SkillTrained result{ .player = service.player(), .levels = {} };
		for (const auto level : levels) {
			result.levels.push_back(LevelTrained{ .level = level,
				.split = service.skillLevelUpSplit(skill, level),
				.deltas = service.trainSkillLevelUp(skill, level) });
		}
		return result;
	});
	if (!trained) {
		SKSE::log::warn("{}: {} {} on thread {} trains nothing: there is no stats service", cause, skill,
			levelsText(levels), thread);
		return;
	}
	bool                 gained = false;
	std::vector<AvDelta> deltas;
	for (const auto& [level, split, result] : trained->levels) {
		if (!result) {
			SKSE::log::error("{}: {} level {} on thread {} trains nothing: {}", cause, skill, level, thread,
				result.error().message);
			continue;
		}
		if (split.empty()) {
			SKSE::log::info("{}: {} level {} on thread {}: no mapping in the skills table, no stat XP", cause, skill,
				level, thread);
			continue;
		}
		SKSE::log::info("{}: {} level {} on thread {}: {}, {} AvDeltas", cause, skill, level, thread,
			splitText(split), result->size());
		gained = true;
		deltas.insert(deltas.end(), result->begin(), result->end());
	}
	if (!deltas.empty()) {
		applyAvDeltas(cause, AvDeltasByActor{ { trained->player, std::move(deltas) } });
	}
	if (gained) {
		testLogPlayer(cause);
	}
}

void registerSkillIncreaseSink(const AddressLookup& ids)
{
	const auto  known = ids.requireWithSink(std::array{ library_ids::kSkillIncreaseGetEventSource });
	auto* const source = known ? RE::SkillIncrease::GetEventSource() : nullptr;
	if (source == nullptr) {
		SKSE::log::error("Skill training: {}; vanilla skills train no stats this session",
			known ? "the game has no source of SkillIncrease events" : known.error());
		return;
	}
	source->AddEventSink(&g_skillIncreases);
	SKSE::log::info("Registered for the vanilla skills' SkillIncrease::Event");
}
}
