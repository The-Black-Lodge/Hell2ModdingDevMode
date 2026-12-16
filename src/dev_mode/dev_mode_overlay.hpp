#pragma once

// Dev mode overlay: the DEV MODE menu and the dev mode version of the Mods menu.
// Both draw on the game thread, inside the main menu bar (see gui/gui.cpp).

namespace big::dev_mode
{
	// Contents of the Mods menu. A copy of rom's lua_manager::draw_menu_bar_callbacks()
	// (ReturnOfModdingBase 693360501a, src/lua/lua_manager.cpp:473) with a [local] tag,
	// the amber color, local project details in Mod Info, and an Open Project Folder button.
	// When the rom pin moves, compare this copy with rom's function.
	void draw_mods_menu();

	// The DEV MODE menu at the right end of the main menu bar.
	// Draws nothing when dev mode is off and no local mod is loaded.
	void draw_dev_mode_menu();
} // namespace big::dev_mode
