#pragma once

// The game-independent part of the learning speed and skill XP modifiers
// (ST-12, ST-17; Stats plan, G6): the factor on the XP of a skill use, and
// telling that XP apart from a whole level granted at once.

#include "tom/stats/core/stats_service.h"

#include <optional>
#include <string_view>
#include <utility>

namespace tom::stats
{

// The factor on the XP of a skill use. Both parts are kept for the log.
struct SkillUseFactor
{
	double learningBonus = 0.0;  // StatsService::learningBonus() of the player
	double modifiers = 1.0;      // StatsService::skillXpFactor() of the skill

	// (1 + learningBonus) * modifiers. Never negative for values of the
	// service: the bonus is at least -1 (ST-12), each modifier too (ST-17).
	[[nodiscard]] double value() const { return (1.0 + learningBonus) * modifiers; }
};

// The factor on the XP the player earns by using the skill, which is its key
// in the skills table. A skill without a key (§7.8 of docs/stats/PRD.md) can
// have no modifiers, so only the learning bonus counts, which is for every
// skill (ST-12). Nullopt while the player has no stats.
[[nodiscard]] std::optional<SkillUseFactor> skillUseFactor(const StatsService& service,
	std::optional<std::string_view>                                            skill);

// xp times factor. Nullopt when the factor or the result is not finite or
// does not fit the float the game holds; the caller then leaves the XP as the
// game computed it.
[[nodiscard]] std::optional<float> scaledSkillXp(float xp, double factor);

// Marks the skill use whose XP the game is about to compute on this thread.
// The XP of a use and that of a whole level granted at once go through the
// same code; only the use's caller is marked.
//
// The XP is computed once per call, before the game levels the skill up and
// tells other code about it. So take() clears the mark: a whole level that
// such code grants inside the use's call is not taken for the use. A scope
// puts the mark of the call around it back when it ends, however it ends and
// whether its mark was taken or not.
//
// Not thread-safe: keep one per thread.
template <class Skill>
class SkillUseMark
{
public:
	// Marks the call of one use, or with nullopt, one that is no use.
	class Scope
	{
	public:
		Scope(SkillUseMark& mark, std::optional<Skill> use) :
			mark_(mark), outer_(std::exchange(mark.use_, use)) {}
		Scope(const Scope&) = delete;
		Scope& operator=(const Scope&) = delete;
		~Scope() { mark_.use_ = outer_; }

	private:
		SkillUseMark&        mark_;
		std::optional<Skill> outer_;
	};

	// The skill of the marked use, whose mark ends here; nullopt without one.
	[[nodiscard]] std::optional<Skill> take() { return std::exchange(use_, std::nullopt); }

private:
	std::optional<Skill> use_;
};

}
