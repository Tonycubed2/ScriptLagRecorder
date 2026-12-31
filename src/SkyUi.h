#pragma once
// (12) SkyUI's own scripts, and what to call them when another mod supplies the file.
// Some mods bring their own copies of SkyUI's scripts (MCM Recorder: SKI_ConfigManager and SKI_ConfigBase). Every mod
// menu in the game runs on those, so naming only the mod that supplied the file blames it for SkyUI's work.

#include <algorithm>
#include <array>
#include <string_view>

namespace SkyUi
{
	// every script in SkyUI_SE.bsa (6.12), lower case; the first six are the mod menus (MCM), the rest widgets and favorites
	inline constexpr std::array<std::string_view, 12> kScripts{ "ski_configbase", "ski_configmanager", "ski_configmenu", "ski_playerloadgamealias",
		"ski_qf_configmanagerinstance", "ski_questbase", "ski_activeeffectswidget", "ski_favoritesmanager", "ski_main", "ski_settingsmanager",
		"ski_widgetbase", "ski_widgetmanager" };
	inline constexpr std::string_view kArchive = "skyui_se.bsa";

	constexpr bool Owns(std::string_view a_lower) { return std::ranges::find(kScripts, a_lower) != kScripts.end(); }
	constexpr bool IsMenu(std::string_view a_lower) { return std::ranges::find(kScripts.begin(), kScripts.begin() + 6, a_lower) != kScripts.begin() + 6; }
}
