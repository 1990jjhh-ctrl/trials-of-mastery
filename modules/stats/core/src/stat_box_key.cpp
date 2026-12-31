#include "tom/stats/core/stat_box_key.h"

namespace tom::stats
{

bool opensStatBox(std::uint32_t keyCode, const StatBoxKeys& keys, const KeyContext& context)
{
	if (!context.skillsMenuOpen || context.typing || context.messageBoxWaiting) {
		return false;
	}
	return keyCode == keys.key || keyCode == keys.gamepadButton;
}

}
