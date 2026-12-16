#include "dev_mode/lovely.hpp"

#include "dev_mode/local_mods.hpp"

#include <file_manager/file_manager.hpp>

#include <atomic>

namespace big::dev_mode
{
	namespace fs = std::filesystem;

	static std::atomic<bool> g_rebuild_requested{false};

	std::vector<std::string> replaced_installed_folder_names(const fs::path& plugins_folder, const std::vector<std::string>& local_guids)
	{
		std::vector<std::string> names;
		std::error_code ec;
		for (fs::directory_iterator it(plugins_folder, ec), end; !ec && it != end; it.increment(ec))
		{
			if (!it->is_directory(ec))
			{
				continue;
			}

			const auto name = u8(it->path().filename());
			for (const auto& guid : local_guids)
			{
				if (iequals_ascii(name, guid))
				{
					names.push_back(name);
					break;
				}
			}
		}
		return names;
	}

	void init_lovely_table()
	{
		const auto plugins_folder = g_file_manager.get_project_folder("plugins").get_path();

		// lovely-lib deletes <parent of the main folder>/lovely_dump. Only give it a main
		// folder whose parent is the mod root.
		std::error_code ec;
		if (!fs::equivalent(plugins_folder.parent_path(), g_file_manager.get_base_dir(), ec) || ec)
		{
			LOG(ERROR) << "Dev mode: the parent of the plugins folder " << u8(plugins_folder) << " is not the mod root "
			           << u8(g_file_manager.get_base_dir()) << ". The loader does not start lovely-lib.";
			return;
		}

		std::vector<std::string> skip_names;
		std::vector<std::string> local_dirs;

		if (enabled())
		{
			std::vector<std::string> guids;
			for (const auto& mod : session_local_mods())
			{
				guids.push_back(mod.guid);

				for (const auto& dir : mod.lovely_dirs)
				{
					if (!is_real_dir(dir))
					{
						LOG(WARNING) << "Dev mode: the lovely folder " << u8(dir) << " of the local mod " << mod.guid
						             << " is not a folder (or it is a link). lovely-lib does not read it.";
						continue;
					}
					local_dirs.push_back(u8(dir));
				}
			}

			skip_names = replaced_installed_folder_names(plugins_folder, guids);
		}

		// Keep the strings alive during the call.
		std::vector<const char*> local_ptrs;
		for (const auto& d : local_dirs)
		{
			local_ptrs.push_back(d.c_str());
		}
		std::vector<const char*> skip_ptrs;
		for (const auto& s : skip_names)
		{
			skip_ptrs.push_back(s.c_str());
		}

		const auto plugins_text = u8(plugins_folder);
		const auto result       = lovely_init_with_local_mods(plugins_text.c_str(),
                                                        local_ptrs.empty() ? nullptr : local_ptrs.data(),
                                                        local_ptrs.size(),
                                                        skip_ptrs.empty() ? nullptr : skip_ptrs.data(),
                                                        skip_ptrs.size());

		LOG(INFO) << "lovely_init returned " << result << " (" << local_dirs.size() << " local mod lovely folders, "
		          << skip_names.size() << " replaced installed mods skipped)";
	}

	void request_lovely_rebuild()
	{
		g_rebuild_requested = true;
	}

	void rebuild_lovely_if_requested()
	{
		if (!g_rebuild_requested.exchange(false))
		{
			return;
		}

		// The session scan result: the include paths are not searched again.
		init_lovely_table();
		record_rebuild();
		LOG(INFO) << "Dev mode: rebuilt the lovely patch table. Game scripts that load from now on get the new patches; "
		             "scripts that are already loaded keep the old ones until they load again (for example, when you load a save).";
	}
} // namespace big::dev_mode
