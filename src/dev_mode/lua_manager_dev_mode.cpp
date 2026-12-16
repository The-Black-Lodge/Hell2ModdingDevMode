#include "dev_mode/lua_manager_dev_mode.hpp"

#include "dev_mode/local_mods.hpp"

namespace big
{
	// Copy of rom's lua_manager::load_all_modules<T>() at ReturnOfModdingBase
	// 693360501a (src/lua/lua_manager.hpp:202-332). Changes are marked "Dev mode:".
	template<>
	void lua_manager::load_all_modules<lua_module_ext>()
	{
		using T = lua_module_ext;

		load_fallback_module<T>();

		// Map for lexicographical ordering.
		std::map<std::string, module_info> module_guid_to_module_info{};

		// Get all the modules from the folder.
		for (const auto& entry : std::filesystem::recursive_directory_iterator(m_plugins_folder.get_path(), std::filesystem::directory_options::skip_permission_denied | std::filesystem::directory_options::follow_directory_symlink))
		{
			if (entry.path().filename() == "main.lua")
			{
				const auto module_info = get_module_info(entry.path());
				if (module_info)
				{
					const auto& guid = module_info.value().m_guid;

					if (module_guid_to_module_info.contains(guid))
					{
						if (module_info.value().m_manifest.version > module_guid_to_module_info[guid].m_manifest.version)
						{
							LOG(INFO) << "Found a more recent version of " << guid << " (" << module_info.value().m_manifest.version << " > "
							          << module_guid_to_module_info[guid].m_manifest.version << "): Using that instead.";

							module_guid_to_module_info[guid] = module_info.value();
						}
					}
					else
					{
						module_guid_to_module_info.insert({guid, module_info.value()});
					}
				}
			}
		}

		// Dev mode: add the local mods before the dependency sort, so they go
		// through the sort and the missing dependency check like installed mods.
		dev_mode::load_local_mods(module_guid_to_module_info, m_plugins_folder.get_path());

		// Get all the guids to prepare for sorting depending on their dependencies.
		std::vector<std::string> module_guids;
		for (const auto& [guid, info] : module_guid_to_module_info)
		{
			module_guids.push_back(guid);
		}

		// Sort depending on module dependencies.
		const auto sorted_modules = topological_sort(module_guids,
		                                             [&](const std::string& guid)
		                                             {
			                                             if (module_guid_to_module_info.contains(guid))
			                                             {
				                                             std::vector<std::string> all_deps;
				                                             all_deps.insert(all_deps.end(),
				                                                             module_guid_to_module_info[guid].m_manifest.dependencies_no_version_number.begin(),
				                                                             module_guid_to_module_info[guid].m_manifest.dependencies_no_version_number.end());
				                                             all_deps.insert(all_deps.end(),
				                                                             module_guid_to_module_info[guid].m_manifest.rom_soft_deps_no_version_number.begin(),
				                                                             module_guid_to_module_info[guid].m_manifest.rom_soft_deps_no_version_number.end());
				                                             return all_deps;
			                                             }
			                                             return std::vector<std::string>();
		                                             });

		ankerl::unordered_dense::set<std::string> missing_modules;
		for (const auto& guid : sorted_modules)
		{
			const auto mod_loader_name = rom::g_project_name + "-" + rom::g_project_name;

			bool not_missing_dependency = true;
			for (const auto& dependency : module_guid_to_module_info[guid].m_manifest.dependencies_no_version_number)
			{
				// The mod loader is not a lua module,
				// but might be put as a dependency in the mod manifest,
				// don't mark the mod as unloadable because of that.
				if (dependency.contains(mod_loader_name))
				{
					continue;
				}

				if (missing_modules.contains(dependency))
				{
					LOG(WARNING) << "Can't load " << guid << " because it's missing " << dependency;
					not_missing_dependency = false;
					missing_modules.insert(guid);
				}
			}

			if (not_missing_dependency)
			{
				const auto& module_info = module_guid_to_module_info[guid];
				const auto load_result  = load_module<T>(module_info, false);
				if (load_result == load_module_result::FILE_MISSING)
				{
					// Don't log the fact that the mod loader failed to load, it's normal (see comment above)
					if (!guid.contains(mod_loader_name))
					{
						LOG(WARNING) << guid << " (file path: " << reinterpret_cast<const char*>(module_info.m_path.u8string().c_str())
						             << " does not exist in the filesystem. Not loading it.";
					}

					missing_modules.insert(guid);
				}
			}
		}

		{
			std::scoped_lock guard(m_module_lock);

			for (const auto& module : m_modules)
			{
				m_modules_loading_order.push_back(module->guid());
			}

			for (const auto& module : m_modules)
			{
				for (const auto& cb : module->m_data.m_on_all_mods_loaded_callbacks)
				{
					cb();
				}
			}

			m_is_all_mods_loaded = true;
		}

		// Dev mode: watch the local mods and queue a reload on a .lua change.
		// The game thread runs the queue in process_file_watcher_queue().
		// Lock order: m_to_reload_lock, then m_module_lock, the same as process_file_watcher_queue().
		dev_mode::start_watcher(
		    [](const std::string& guid)
		    {
			    auto* manager = g_lua_manager;
			    if (!manager)
			    {
				    return;
			    }

			    std::scoped_lock reload_guard(manager->m_to_reload_lock);
			    std::scoped_lock module_guard(manager->m_module_lock);

			    if (manager->m_to_reload_duplicate_checker.contains(guid))
			    {
				    return;
			    }

			    for (const auto& mod : manager->m_modules)
			    {
				    if (mod->guid() == guid)
				    {
					    manager->m_to_reload_queue.push(mod.get());
					    manager->m_to_reload_duplicate_checker.insert(guid);
					    manager->m_hot_reloading_generation_count++;
					    return;
				    }
			    }
		    });
	}
} // namespace big
