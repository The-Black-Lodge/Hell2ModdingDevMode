#pragma once

// Dev mode: lovely patches of local mods.
//
// lovely-lib is built with cmake_scripts/patches/lovely-lib-dev-mode.patch, which adds
// lovely_init_with_local_mods(). The main folder is always the installed plugins folder:
// a project path never goes to lovely-lib as its main folder, because lovely-lib deletes
// <parent of main folder>/lovely_dump.

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

extern "C"
{
	int32_t lovely_init_with_local_mods(const char* plugins_directory_path_ptr, const char* const* local_dirs, size_t local_dirs_len, const char* const* skip_names, size_t skip_names_len);
}

namespace big::dev_mode
{
	// Build (or rebuild) the lovely patch table. With dev mode off, the lists are empty
	// and the result is the same as the old lovely_init(plugins).
	void init_lovely_table();

	// Called on the watcher thread when a lovely file of a local mod changes. Never touches the table.
	void request_lovely_rebuild();

	// Called on the game thread each frame, before the reload queue. Rebuilds if requested.
	void rebuild_lovely_if_requested();

	// The folder names under plugins/ that match a local mod ID (ASCII case-insensitive).
	// Returns an empty list if the plugins folder cannot be read.
	std::vector<std::string> replaced_installed_folder_names(const std::filesystem::path& plugins_folder, const std::vector<std::string>& local_guids);
} // namespace big::dev_mode
