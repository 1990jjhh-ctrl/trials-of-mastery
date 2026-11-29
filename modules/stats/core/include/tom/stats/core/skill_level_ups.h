#pragma once

// The game-independent part of turning skill level-ups into stat XP (ST-14,
// ST-16; Stats plan, G4): the whole level of a skill value the game holds, and
// which levels a Custom Skills Framework (CSF) skill reached during the calls
// of its Advance that are open on one thread.

#include <algorithm>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace tom::stats
{

// The whole level of a skill value the game holds as a float, rounded down.
// Nullopt for NaN, infinities and values outside the range of int32.
[[nodiscard]] std::optional<std::int32_t> skillLevel(double value);

// Each level after `before` up to `now`, in ascending order: the levels a
// skill reached when it went from `before` to `now`. ST-14 trains each of
// them once, with the level as the stat XP. Empty when `now` is not above
// `before`.
[[nodiscard]] std::vector<std::int32_t> levelsAfter(std::int32_t before, std::int32_t now);

// The calls of CSF's Skill::Advance that are open on one thread, innermost
// last, each with the level its skill had when it began (Stats plan, G4).
// CSF sends one SkillIncreaseEvent per Advance call however many levels it
// crossed, and the event names only the skill, so the levels it reached come
// from here.
//
// For each skill with an open call, the class keeps the level up to which
// that skill's levels are counted, the same for every open call of it. So a
// level is counted once, also when a call of the skill begins inside another
// one, such as from a receiver of the outer call's event.
//
// Source is what the caller needs to read the skill's level again, e.g. a
// pointer to CSF's Skill object; the class only stores it. Not thread-safe:
// keep one per thread.
template <class Source>
class SkillAdvanceCalls
{
public:
	struct Call
	{
		std::string  skill;
		Source       source;
		std::int32_t counted = 0;
	};

	// Opens a call of the skill at its level now. Returns the levels an open
	// call of the same skill reached since they were last counted; none for
	// the first open call of the skill.
	[[nodiscard]] std::vector<std::int32_t> begin(std::string skill, Source source, std::int32_t level)
	{
		auto               levels = reach(skill, level);
		const Call*        open = innermost(skill);
		const std::int32_t counted = open != nullptr ? open->counted : level;
		calls_.push_back(Call{ .skill = std::move(skill), .source = std::move(source), .counted = counted });
		return levels;
	}

	// Closes the innermost call. Does nothing when no call is open.
	void end()
	{
		if (!calls_.empty()) {
			calls_.pop_back();
		}
	}

	// The innermost open call of the skill, or nullptr when there is none.
	[[nodiscard]] const Call* innermost(std::string_view skill) const
	{
		const auto found = std::ranges::find(calls_.rbegin(), calls_.rend(), skill, &Call::skill);
		return found != calls_.rend() ? &*found : nullptr;
	}

	// The levels the skill reached at `level` since its levels were last
	// counted, which are counted from now on. Empty when no call of the skill
	// is open, or when `level` is not above the counted level.
	[[nodiscard]] std::vector<std::int32_t> reach(std::string_view skill, std::int32_t level)
	{
		const Call* open = innermost(skill);
		if (open == nullptr) {
			return {};
		}
		auto levels = levelsAfter(open->counted, level);
		for (auto& call : calls_) {
			if (call.skill == skill) {
				call.counted = (std::max)(call.counted, level);
			}
		}
		return levels;
	}

	[[nodiscard]] bool empty() const { return calls_.empty(); }

private:
	std::vector<Call> calls_;
};

}
