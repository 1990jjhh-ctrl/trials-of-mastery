#pragma once

#include <optional>
#include <string>
#include <string_view>

namespace tom::stats
{
class AddressLookup;

// Learning speed and skill XP modifiers (ST-12, ST-17; Stats plan, G6, S3
// result): the XP the player earns by using a skill is multiplied after the
// game's perks, on top of them. Only the player's skills gain XP, so the
// player's learning bonus counts. A whole level granted at once (a skill
// book, a trainer, incpcs) keeps the XP the game gives. The vanilla skills'
// hooks are here, the Custom Skills Framework skills' one in CsfSkills.h;
// each installs or fails on its own.
//
// Threads: the hooks run on the thread that computes the skill XP and take
// the factor at once through withService() (Service.h). The first use on
// each thread is logged with the thread; the later ones are not.

// Which skills' XP a hook multiplies.
enum class SkillXpPath
{
	Vanilla,
	Csf,
};

// One XP award, for multiplySkillUseXp() and the test hooks (TestHooks.h).
// The views need to live only as long as the call that takes the award.
struct SkillXpAward
{
	SkillXpPath                     path = SkillXpPath::Vanilla;
	std::string_view                skill;          // its name in the log
	std::optional<std::string_view> key;            // its key in the skills table
	float                           before = 0.0F;  // the XP before the game's perks
	float                           after = 0.0F;   // the XP after them
};

// The XP to add for the use of a skill: the XP after the game's perks times
// the player's factor for the skill (skill_xp.h). Without a stats service,
// while the player has no stats, and when the factor or the result is not
// finite, it is exactly the XP after the perks.
[[nodiscard]] float multiplySkillUseXp(const SkillXpAward& award);

[[nodiscard]] std::string_view pathText(SkillXpPath path);

// Hooks the vanilla skills' XP: the Mod Skill Use perk entry call in the
// skill XP routine, and the call of that routine for a use, which marks it as
// one. Both sites are found and checked before either is patched; otherwise
// the game stays unpatched, which is only logged (D9). So it does without a
// stats service. If only the first call can be written, its replacement only
// calls the game's function. Call once, at kDataLoaded, after the service is
// built.
void installSkillXpHooks(const AddressLookup& ids);
}
