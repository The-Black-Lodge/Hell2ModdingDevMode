#pragma once

// Dev mode: load mods from the project folders of the mod author.
//
// The loader finds each project by its thunderstore.toml file and loads it
// in place, without an install step. A local mod replaces an installed mod
// with the same mod ID.
//
// Rules (see docs/dev_mode.md):
// - The loader only reads project folders. It never writes into them.
// - The scan and the watcher skip links (all reparse points on Windows).
// - A bad project never stops the game start: log the path and the cause, then skip it.
// - Nothing about local mods is stored. With dev mode off, only installed mods load.

#include <lua/module_info.hpp>

#include <filesystem>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace big::dev_mode
{
	struct copy_entry
	{
		std::string source;
		std::string target;
	};

	struct local_mod
	{
		std::filesystem::path root;        // the folder with thunderstore.toml
		std::filesystem::path scripts_dir; // the folder with main.lua
		std::filesystem::path data_dir;    // empty if there is no ./plugins_data entry
		std::string guid;                  // namespace-name
		std::vector<copy_entry> copy_entries;
		std::vector<std::filesystem::path> lovely_dirs; // folders that hold lovely.toml or lovely/
		module_info info;                               // in-memory manifest, shaped like an installed mod

		// The data folder that this session uses (see dev_data.hpp). Empty means the default plugins_data/<guid>.
		std::filesystem::path data_folder;
	};

	// Result of reading one project folder: a mod, or the cause why it is skipped.
	struct parse_result
	{
		std::optional<local_mod> mod;
		std::string error;
	};

	// ---- Pure helpers (no game state; safe to call from tests) ----

	// Split on ';', trim spaces, drop empty parts, keep the order.
	std::vector<std::string> split_path_list(const std::string& value);

	// Expand a leading "~" or "~/" (or "~\") to home. Other '~' are normal characters.
	std::filesystem::path expand_home(const std::string& value, const std::filesystem::path& home);

	// Parse a path list setting. Paths that are not absolute after expansion are
	// skipped, and their text goes into `skipped`.
	std::vector<std::filesystem::path> parse_path_list(const std::string& value, const std::filesystem::path& home, std::vector<std::string>* skipped = nullptr);

	// True if `path` is one of `excludes`, or is below one of them.
	// Compares as text: case-insensitive, '/' and '\' are the same. Never reads the disk.
	bool is_excluded(const std::filesystem::path& path, const std::vector<std::filesystem::path>& excludes);

	// Remove trailing '/' and '\' from a [[build.copy]] target.
	std::string normalized_target(std::string target);

	// Read <root>/thunderstore.toml and the folders it names.
	parse_result parse_project(const std::filesystem::path& root);

	// Walk the include paths and return the projects, sorted by mod ID.
	// Each skipped project or path writes one warning to the log.
	std::vector<local_mod> scan(const std::vector<std::filesystem::path>& includes, const std::vector<std::filesystem::path>& excludes);

	struct replaced_mod
	{
		std::string guid;
		std::string installed_version;
	};

	// Put the local mods into the installed module map. A local mod replaces an
	// installed mod with the same mod ID; the local mod always wins, whatever the versions.
	std::vector<replaced_mod> merge_local_mods_into_module_map(std::map<std::string, module_info>& module_map, const std::vector<local_mod>& local_mods);

	// True if the path is a reparse point (symbolic link, junction, ...).
	// False if the path does not exist.
	bool is_link(const std::filesystem::path& path);

	// A folder (or file) that exists and is not a link.
	bool is_real_dir(const std::filesystem::path& path);
	bool is_real_file(const std::filesystem::path& path);

	// The installed mod folder directly under plugins/ for a mod ID (ASCII case-insensitive), if any.
	std::optional<std::filesystem::path> installed_mod_folder(const std::filesystem::path& plugins_folder, const std::string& guid);

	bool iequals_ascii(std::string_view a, std::string_view b);

	// UTF-8 text of a path, for the log, and back.
	std::string u8(const std::filesystem::path& path);
	std::filesystem::path path_from_u8(const std::string& text);

	// ---- Session state ----

	// Bind the [Developer] settings and, if dev mode is on, run the scan one time.
	// Call after big::config::init_general().
	void init();

	bool enabled();

	// The scan result of this game session. Empty when dev mode is off.
	const std::vector<local_mod>& session_local_mods();

	// Called from the module load: merge the session local mods into the map and log each one.
	void load_local_mods(std::map<std::string, module_info>& module_map, const std::filesystem::path& plugins_folder);

	// The session local mod with this mod ID, or nullptr.
	const local_mod* find_local_mod(const std::string& guid);

	// The data folder of a local mod for this session, or empty for the default plugins_data/<guid>.
	// Also empty for installed mods.
	std::filesystem::path data_folder_for(const std::string& guid);

	// The non-default data folders of the local mods, in scan order. The startup scans read them.
	std::vector<std::filesystem::path> local_data_folders();

	// True for plugins_data/<name> when a local mod with that mod ID has its own data folder.
	// The startup scans skip it, so the data of the installed copy does not load.
	bool skip_installed_data_folder(const std::filesystem::path& folder);

	// The installed version that the local mod replaces, or empty.
	std::string replaced_version(const std::string& guid);

	// The current value of the Enabled setting. It can differ from enabled(),
	// which is the value at game start, if the user changes it while the game runs.
	bool enabled_setting_now();

	// For the overlay. The watcher thread writes it; the game thread reads a copy.
	struct status
	{
		std::string last_reload_guid;
		std::string last_reload_time; // HH:MM:SS local time, empty if none
		std::string last_rebuild_time; // lovely patch table rebuild, HH:MM:SS, empty if none
		std::map<std::string, std::string> watch_problems; // mod ID -> problem text
	};

	status status_snapshot();

	// Called on the game thread after a lovely patch table rebuild.
	void record_rebuild();

	// Called on the watcher thread with the mod ID of a local mod whose .lua files changed.
	using on_lua_change_t = std::function<void(const std::string& guid)>;

	// Start the watcher thread for the session local mods. Each call starts a new
	// generation; older watcher threads stop. Does nothing more when dev mode is off.
	void start_watcher(on_lua_change_t on_lua_change);
} // namespace big::dev_mode
