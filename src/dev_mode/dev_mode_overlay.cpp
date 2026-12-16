#include "dev_mode/dev_mode_overlay.hpp"

#include "dev_mode/local_mods.hpp"

#include <file_manager/file_manager.hpp>
#include <lua/lua_manager.hpp>
#include <rom/rom.hpp>

#include <shellapi.h>

namespace big::dev_mode
{
	static constexpr ImVec4 amber{1.0f, 0.75f, 0.0f, 1.0f};
	static constexpr ImVec4 red{1.0f, 0.0f, 0.0f, 1.0f};

	static void text_if_set(const char* fmt, const std::string& str)
	{
		if (str.size())
		{
			ImGui::Text(fmt, str.c_str());
		}
	}

	static void open_folder(const std::filesystem::path& folder)
	{
		// No shell command string: the path goes to ShellExecuteW as one argument.
		ShellExecuteW(nullptr, L"open", folder.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
	}

	static void draw_local_mod_info(const local_mod& mod)
	{
		ImGui::Separator();
		ImGui::TextColored(amber, "Source: local project");
		text_if_set("Project folder: %s", u8(mod.root));
		text_if_set("Scripts folder: %s", u8(mod.scripts_dir));

		if (mod.data_folder.empty())
		{
			text_if_set("Data folder: %s (default)", u8(g_file_manager.get_project_folder("plugins_data").get_path() / mod.guid));
		}
		else
		{
			text_if_set("Data folder: %s", u8(mod.data_folder));
		}

		for (const auto& dir : mod.lovely_dirs)
		{
			text_if_set("Lovely folder: %s", u8(dir));
		}

		text_if_set("Replaces installed version %s", replaced_version(mod.guid));
	}

	void draw_mods_menu()
	{
		auto* manager = g_lua_manager;
		if (!manager)
		{
			return;
		}

		std::scoped_lock guard(manager->m_module_lock);

		for (const auto& module : manager->m_modules)
		{
			const auto& guid      = module->guid();
			const auto* local     = find_local_mod(guid);
			const bool has_errors = module->m_error_count > 0;

			// The red error color wins over amber.
			const bool push_color = has_errors || local;
			if (push_color)
			{
				ImGui::PushStyleColor(ImGuiCol_Text, has_errors ? red : amber);
			}

			// "##guid" keeps the ImGui ID the same whatever the label shows.
			const auto label = local ? guid + " [local]##" + guid : guid;

			if (ImGui::BeginMenu(label.c_str()))
			{
				if (push_color)
				{
					ImGui::PopStyleColor();
				}

				if (has_errors)
				{
					ImGui::Text("Error Count: %d (Hover for more details)", static_cast<int>(module->m_error_count));
					if (ImGui::IsItemHovered())
					{
						ImGui::SetTooltip("The mod produced %d errors. It may not work correctly. If it still works as "
						                  "expected, feel free to ignore this warning.",
						                  static_cast<int>(module->m_error_count));
					}
				}

				if (ImGui::BeginMenu("Mod Info"))
				{
					const auto& manifest = module->manifest();
					text_if_set("Version: %s", manifest.version_number);
					text_if_set("Website URL: %s", manifest.website_url);
					text_if_set("Description: %s", manifest.description);

					if (!manifest.dependencies.empty())
					{
						int i = 0;
						for (const auto& dependency : manifest.dependencies)
						{
							text_if_set(std::format("Dependency[{}]: %s", i++).c_str(), dependency);
						}
					}

					if (local)
					{
						draw_local_mod_info(*local);
					}

					ImGui::EndMenu();
				}

				if (ImGui::Button("Open Mod Folder"))
				{
					if (local)
					{
						open_folder(module->path().parent_path());
					}
					else
					{
						// Same as rom, for installed mods.
						const std::wstring command = L"explorer " + module->path().parent_path().wstring();
						_wsystem(command.c_str());
					}
				}

				if (local)
				{
					ImGui::SameLine();
					if (ImGui::Button("Open Project Folder"))
					{
						open_folder(local->root);
					}
				}

				for (const auto& element : module->m_data.m_menu_bar_callbacks)
				{
					element->draw();
				}

				ImGui::EndMenu();
			}
			else if (push_color)
			{
				ImGui::PopStyleColor();
			}
		}
	}

	void draw_dev_mode_menu()
	{
		const auto& local_mods = session_local_mods();
		if (!enabled() && local_mods.empty())
		{
			return;
		}

		// Collect what the menu shows before the ImGui calls.
		struct line
		{
			std::string guid;
			std::string replaces;
		};

		std::vector<line> lines;
		if (auto* manager = g_lua_manager)
		{
			std::scoped_lock guard(manager->m_module_lock);
			for (const auto& module : manager->m_modules)
			{
				if (find_local_mod(module->guid()))
				{
					lines.push_back({module->guid(), replaced_version(module->guid())});
				}
			}
		}

		const auto current = status_snapshot();

		// Right end of the bar.
		const char* title       = "DEV MODE";
		const auto& style       = ImGui::GetStyle();
		const float title_width = ImGui::CalcTextSize(title).x + style.FramePadding.x * 2.0f;
		ImGui::SameLine(ImGui::GetWindowWidth() - title_width - style.WindowPadding.x);

		ImGui::PushStyleColor(ImGuiCol_Text, amber);
		const bool open = ImGui::BeginMenu(title);
		ImGui::PopStyleColor();

		if (ImGui::IsItemHovered())
		{
			ImGui::SetTooltip("Dev mode is on. Local mods load from your project folders.");
		}

		if (!open)
		{
			return;
		}

		if (lines.empty())
		{
			ImGui::TextUnformatted("No local mods");
		}
		else if (lines.size() == 1)
		{
			ImGui::TextUnformatted("1 local mod");
		}
		else
		{
			ImGui::Text("%d local mods", static_cast<int>(lines.size()));
		}

		for (const auto& l : lines)
		{
			if (l.replaces.empty())
			{
				ImGui::Text("  %s", l.guid.c_str());
			}
			else
			{
				ImGui::Text("  %s (replaces %s)", l.guid.c_str(), l.replaces.c_str());
			}
		}

		ImGui::Separator();

		if (current.last_reload_time.empty())
		{
			ImGui::TextUnformatted("Last reload: none");
		}
		else
		{
			ImGui::Text("Last reload: %s %s", current.last_reload_guid.c_str(), current.last_reload_time.c_str());
		}

		if (current.last_rebuild_time.empty())
		{
			ImGui::TextUnformatted("Last patch rebuild: none");
		}
		else
		{
			ImGui::Text("Last patch rebuild: %s", current.last_rebuild_time.c_str());
		}

		if (current.watch_problems.empty())
		{
			ImGui::TextUnformatted("Watch problem: none");
		}
		else
		{
			for (const auto& [guid, problem] : current.watch_problems) // std::map: sorted by mod ID
			{
				ImGui::TextColored(red, "Watch problem: %s: %s", guid.c_str(), problem.c_str());
			}
		}

		if (enabled_setting_now() != enabled())
		{
			ImGui::TextColored(amber, "Restart the game to apply the change to Enabled.");
		}

		ImGui::Separator();
		ImGui::TextDisabled("Settings: [Developer] in config/%s-%s-General.cfg", rom::g_project_name.c_str(), rom::g_project_name.c_str());

		ImGui::EndMenu();
	}
} // namespace big::dev_mode
