#pragma once

// Dev mode: data path redirect (spec section 8, "Path redirect") and the project write
// warning (spec section 9).
//
// Redirect: a local mod with its own data folder gets one entry, from plugins_data/<guid>
// to that folder. A path that a mod gives to a file function goes through the list, so
// rom.paths.plugins_data() .. "/<guid>" and _PLUGIN.plugins_data_mod_folder_path give the
// same folder. rom.paths.plugins_data() itself still gives the shared folder.
//
// Write warning: a write into a project folder is permitted. The first write into each
// project folder in a game session logs a warning; later writes go to the debug log.
//
// Both are lexical: they make the path absolute, remove "." and ".." parts as text, and
// compare without case for ASCII letters, with '/' and '\' the same. They never read the disk,
// so a path through a link is not matched. This is a known limit.

#include <filesystem>
#include <optional>
#include <string>
#include <vector>

struct lua_State;

namespace big::dev_mode
{
	struct path_redirect
	{
		std::filesystem::path from;
		std::filesystem::path to;
		std::string guid;
	};

	struct project_folder
	{
		std::filesystem::path root;
		std::string guid;
	};

	// ---- Pure helpers (no game state; safe to call from tests) ----

	// The compare key of a path: absolute, lexically normal, '/' separators, ASCII lowercase,
	// no trailing '/'. Empty if the text is not a valid path.
	std::string path_key(const std::string& utf8_path);

	// The redirected path, or nothing if no entry matches. A match is the folder itself or
	// a path below it: <from>2 and <from>/../Other do not match.
	std::optional<std::string> redirect_with(const std::vector<path_redirect>& redirects, const std::string& utf8_path, size_t* matched_index = nullptr);

	// The project that holds the path (the longest match), or nullptr.
	const project_folder* project_with(const std::vector<project_folder>& projects, const std::string& utf8_path);

	// ---- Session ----

	// Build the redirect list and the project list from the session local mods.
	// Call one time, after the data folders are chosen and before the Lua state starts.
	void init_file_guards();

	// The path after the redirect (the same text if no entry matches).
	std::string redirect_data_path(const std::string& utf8_path);

	// Log the write warning if utf8_path (after the redirect) is in a project folder.
	void check_project_write(const char* operation, const std::string& utf8_path);

	// The mod ID of the local mod whose scripts folder holds the Lua chunk source
	// ("@<path>"), or an empty string. Lexical, the same as the redirect.
	std::string local_mod_guid_for_source(const char* source);

	// Wrap the Lua file functions (io, os, loadfile, dofile, and the rom path functions) so
	// that their path arguments go through the redirect and the write check. Call after all
	// rom tables are bound. Does nothing when dev mode has no redirects and no projects.
	void install_lua_file_guards(lua_State* L, int rom_table_index);
} // namespace big::dev_mode
