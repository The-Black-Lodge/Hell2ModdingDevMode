#pragma once

// Dev mode: data folders of local mods (docs/dev_mode.md, "Data folders").
//
// Decision for each local mod, one time at boot, in scan order:
// 1. The project has a ./plugins_data entry: use that folder.
// 2. No installed mod has the same mod ID: use the default plugins_data/<guid>.
// 3. The local mod replaces an installed mod: use <mod root>/dev_data/<guid>.
//    - If it exists, use it as it is. It is never refreshed or overwritten.
//    - Else copy plugins_data/<guid> into it (through a staging folder).
//    - If there is no installed data folder, make an empty one.
//    - If that fails, use the default path and log a warning.

#include "dev_mode/local_mods.hpp"

#include <filesystem>
#include <string>
#include <vector>

namespace big::dev_mode
{
	struct dev_data_result
	{
		bool ok = false;
		std::string error;
		std::string note; // what was done: "exists", "copied ...", "made empty ..."
	};

	// Make sure <dev_data_root>/<guid> exists. Copy `source` into it if it does not.
	// The copy goes into <dev_data_root>/.copying-<guid> first and is renamed when complete.
	// Never deletes anything; a failed copy leaves the staging folder for the author to remove.
	// Skips links inside the source.
	dev_data_result ensure_dev_data_folder(const std::filesystem::path& source, const std::filesystem::path& dev_data_root, const std::string& guid);

	// Choose the data folder of one local mod and log the decision. Returns empty for the default.
	std::filesystem::path choose_data_folder(const local_mod& mod, const std::filesystem::path& plugins_folder, const std::filesystem::path& plugins_data_folder, const std::filesystem::path& dev_data_root);

	// Warn about folders under dev_data that no local mod of this session uses. Deletes nothing.
	void warn_stale_dev_data(const std::filesystem::path& dev_data_root, const std::vector<local_mod>& local_mods);

	// The SJSON overlay startup scan, in dev mode: the installed scan without the skipped
	// folders (skip_installed_data_folder), then each local data folder.
	void scan_sjson_overlays(const std::filesystem::path& plugins_data_folder);
} // namespace big::dev_mode
