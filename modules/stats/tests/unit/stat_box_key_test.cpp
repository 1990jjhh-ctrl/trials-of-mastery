// The key and the gamepad button that open the stat box (ST-24).
#include "tom/stats/core/stat_box_key.h"

#include "tom/stats/core/config/settings.h"

#include <catch2/catch_test_macros.hpp>

using tom::stats::KeyContext;
using tom::stats::opensStatBox;
using tom::stats::Settings;
using tom::stats::StatBoxKeys;

namespace
{
constexpr StatBoxKeys kKeys{ .key = Settings{}.statBoxKey, .gamepadButton = Settings{}.statBoxGamepadButton };
constexpr KeyContext  kSkillsMenu{ .skillsMenuOpen = true };
}

TEST_CASE("the key and the gamepad button open the stat box in the skills menu", "[stat_box_key]")
{
	CHECK(opensStatBox(37, kKeys, kSkillsMenu));   // K
	CHECK(opensStatBox(278, kKeys, kSkillsMenu));  // X
}

TEST_CASE("other keys do not open the stat box", "[stat_box_key]")
{
	CHECK_FALSE(opensStatBox(36, kKeys, kSkillsMenu));
	CHECK_FALSE(opensStatBox(277, kKeys, kSkillsMenu));  // B
	CHECK_FALSE(opensStatBox(279, kKeys, kSkillsMenu));  // Y, "Legendary" in that menu
	CHECK_FALSE(opensStatBox(0, kKeys, kSkillsMenu));
}

TEST_CASE("the keys of the INI replace the defaults", "[stat_box_key]")
{
	constexpr StatBoxKeys keys{ .key = 48, .gamepadButton = 276 };

	CHECK(opensStatBox(48, keys, kSkillsMenu));
	CHECK(opensStatBox(276, keys, kSkillsMenu));
	CHECK_FALSE(opensStatBox(37, keys, kSkillsMenu));
	CHECK_FALSE(opensStatBox(278, keys, kSkillsMenu));
}

TEST_CASE("the keys do nothing outside the skills menu, while typing or while a message box waits", "[stat_box_key]")
{
	CHECK_FALSE(opensStatBox(37, kKeys, KeyContext{}));
	CHECK_FALSE(opensStatBox(278, kKeys, KeyContext{}));
	CHECK_FALSE(opensStatBox(37, kKeys, KeyContext{ .skillsMenuOpen = true, .typing = true }));
	CHECK_FALSE(opensStatBox(37, kKeys, KeyContext{ .skillsMenuOpen = true, .messageBoxWaiting = true }));
}
