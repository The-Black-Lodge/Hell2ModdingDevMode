#include "dev_mode/local_mods.hpp"

#include "dev_mode/dev_data.hpp"
#include "dev_mode/file_guard.hpp"
#include "dev_mode/lovely.hpp"

#include <config/config.hpp>
#include <file_manager/file_manager.hpp>
#include <lua/lua_manager.hpp>
#include <threads/util.hpp>
#include <toml.hpp>

#include <ShlObj.h>
#include <atomic>
#include <cwctype>

namespace big::dev_mode
{
	namespace fs = std::filesystem;

	// ---------------------------------------------------------------------
	// Pure helpers
	// ---------------------------------------------------------------------

	std::string u8(const fs::path& path)
	{
		const auto s = path.u8string();
		return std::string(reinterpret_cast<const char*>(s.c_str()), s.size());
	}

	fs::path path_from_u8(const std::string& text)
	{
		return fs::path(std::u8string(reinterpret_cast<const char8_t*>(text.data()), text.size()));
	}

	static std::string trim(const std::string& s)
	{
		const auto first = s.find_first_not_of(" \t\r\n");
		if (first == std::string::npos)
		{
			return {};
		}
		const auto last = s.find_last_not_of(" \t\r\n");
		return s.substr(first, last - first + 1);
	}

	std::vector<std::string> split_path_list(const std::string& value)
	{
		std::vector<std::string> parts;
		size_t start = 0;
		while (start <= value.size())
		{
			auto end = value.find(';', start);
			if (end == std::string::npos)
			{
				end = value.size();
			}

			auto part = trim(value.substr(start, end - start));
			if (!part.empty())
			{
				parts.push_back(std::move(part));
			}

			start = end + 1;
		}
		return parts;
	}

	fs::path expand_home(const std::string& value, const fs::path& home)
	{
		if (value == "~")
		{
			return home;
		}
		if (value.size() >= 2 && value[0] == '~' && (value[1] == '/' || value[1] == '\\'))
		{
			return home / path_from_u8(value.substr(2));
		}
		return path_from_u8(value);
	}

	std::vector<fs::path> parse_path_list(const std::string& value, const fs::path& home, std::vector<std::string>* skipped)
	{
		std::vector<fs::path> result;
		for (const auto& part : split_path_list(value))
		{
			auto path = expand_home(part, home);
			if (!path.is_absolute())
			{
				if (skipped)
				{
					skipped->push_back(part);
				}
				continue;
			}
			result.push_back(path.lexically_normal());
		}
		return result;
	}

	// Lower case, '/' separators, no trailing separator.
	static std::wstring comparable(const fs::path& path)
	{
		auto text = path.lexically_normal().generic_wstring();
		for (auto& c : text)
		{
			c = static_cast<wchar_t>(std::towlower(c));
		}
		while (text.size() > 1 && text.back() == L'/')
		{
			text.pop_back();
		}
		return text;
	}

	static bool is_same_or_below(const std::wstring& path, const std::wstring& base)
	{
		if (path == base)
		{
			return true;
		}
		if (path.size() <= base.size() || !path.starts_with(base))
		{
			return false;
		}
		return base.back() == L'/' || path[base.size()] == L'/';
	}

	bool is_excluded(const fs::path& path, const std::vector<fs::path>& excludes)
	{
		const auto p = comparable(path);
		for (const auto& exclude : excludes)
		{
			if (is_same_or_below(p, comparable(exclude)))
			{
				return true;
			}
		}
		return false;
	}

	std::string normalized_target(std::string target)
	{
		while (target.size() > 1 && (target.back() == '/' || target.back() == '\\'))
		{
			target.pop_back();
		}
		return target;
	}

	bool is_link(const fs::path& path)
	{
		const auto attributes = GetFileAttributesW(path.c_str());
		if (attributes == INVALID_FILE_ATTRIBUTES)
		{
			return false;
		}
		return (attributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0;
	}

	bool is_real_dir(const fs::path& path)
	{
		std::error_code ec;
		return fs::is_directory(path, ec) && !is_link(path);
	}

	bool is_real_file(const fs::path& path)
	{
		std::error_code ec;
		return fs::is_regular_file(path, ec) && !is_link(path);
	}

	bool iequals_ascii(std::string_view a, std::string_view b)
	{
		if (a.size() != b.size())
		{
			return false;
		}
		for (size_t i = 0; i < a.size(); i++)
		{
			auto ca = a[i];
			auto cb = b[i];
			if (ca >= 'A' && ca <= 'Z')
			{
				ca = static_cast<char>(ca - 'A' + 'a');
			}
			if (cb >= 'A' && cb <= 'Z')
			{
				cb = static_cast<char>(cb - 'A' + 'a');
			}
			if (ca != cb)
			{
				return false;
			}
		}
		return true;
	}

	// The folder that a [[build.copy]] source names, relative to the project root.
	static fs::path source_dir(const fs::path& root, const std::string& source)
	{
		return (root / path_from_u8(source)).lexically_normal();
	}

	static std::optional<fs::path> find_scripts_dir(const fs::path& root, const std::vector<copy_entry>& entries)
	{
		for (const auto& entry : entries)
		{
			if (normalized_target(entry.target) == "./plugins")
			{
				return source_dir(root, entry.source);
			}
		}

		std::optional<fs::path> first_root_target;
		for (const auto& entry : entries)
		{
			if (normalized_target(entry.target) == "./" || normalized_target(entry.target) == ".")
			{
				const auto dir = source_dir(root, entry.source);
				if (is_real_file(dir / "main.lua"))
				{
					return dir;
				}
				if (!first_root_target)
				{
					first_root_target = dir;
				}
			}
		}

		return first_root_target;
	}

	static fs::path find_data_dir(const fs::path& root, const std::vector<copy_entry>& entries)
	{
		for (const auto& entry : entries)
		{
			if (normalized_target(entry.target) == "./plugins_data")
			{
				return source_dir(root, entry.source);
			}
		}
		return {};
	}

	static std::vector<fs::path> find_lovely_dirs(const fs::path& root, const fs::path& scripts_dir, const std::vector<copy_entry>& entries)
	{
		std::vector<fs::path> dirs;
		auto add = [&dirs](const fs::path& dir)
		{
			if (std::ranges::find(dirs, dir) == dirs.end())
			{
				dirs.push_back(dir);
			}
		};

		if (is_real_dir(scripts_dir / "lovely") || is_real_file(scripts_dir / "lovely.toml"))
		{
			add(scripts_dir);
		}

		for (const auto& entry : entries)
		{
			if (normalized_target(entry.target) != "./lovely")
			{
				continue;
			}

			const auto dir = source_dir(root, entry.source);
			if (!is_real_dir(dir))
			{
				continue;
			}

			if (dir.filename() != "lovely")
			{
				LOG(WARNING) << "Dev mode: the ./lovely source " << u8(dir) << " of the project " << u8(root)
				             << " is not named 'lovely'. lovely-lib only reads folders named 'lovely', so the loader does not use it.";
				continue;
			}

			add(dir.parent_path());
		}

		return dirs;
	}

	parse_result parse_project(const fs::path& root)
	{
		const auto toml_path = root / "thunderstore.toml";

		std::string content;
		{
			std::ifstream file(toml_path, std::ios::binary);
			if (!file)
			{
				return {.error = "cannot open thunderstore.toml"};
			}
			std::ostringstream ss;
			ss << file.rdbuf();
			content = ss.str();
		}

		toml::table table;
		try
		{
			table = toml::parse(content, u8(toml_path));
		}
		catch (const std::exception& e)
		{
			return {.error = std::string("thunderstore.toml cannot be parsed: ") + e.what()};
		}

		const auto package = table["package"].as_table();
		if (!package)
		{
			return {.error = "thunderstore.toml has no [package] table"};
		}

		const auto name_space = trim((*package)["namespace"].value_or(std::string{}));
		const auto name       = trim((*package)["name"].value_or(std::string{}));
		if (name_space.empty() || name.empty())
		{
			return {.error = "package.namespace or package.name is missing or empty"};
		}

		local_mod mod;
		mod.root = root;
		mod.guid = name_space + "-" + name;

		if (const auto copies = table["build"]["copy"].as_array())
		{
			for (const auto& element : *copies)
			{
				if (const auto copy = element.as_table())
				{
					mod.copy_entries.push_back({
					    .source = (*copy)["source"].value_or(std::string{}),
					    .target = (*copy)["target"].value_or(std::string{}),
					});
				}
			}
		}

		const auto scripts_dir = find_scripts_dir(root, mod.copy_entries);
		if (!scripts_dir)
		{
			return {.error = "no [[build.copy]] entry with target ./plugins or ./ gives a scripts folder"};
		}
		mod.scripts_dir = *scripts_dir;

		if (is_link(mod.scripts_dir))
		{
			return {.error = "the scripts folder " + u8(mod.scripts_dir) + " is a link"};
		}

		const auto main_lua = mod.scripts_dir / "main.lua";
		if (!is_real_file(main_lua))
		{
			return {.error = "the scripts folder " + u8(mod.scripts_dir) + " has no main.lua"};
		}

		mod.data_dir    = find_data_dir(root, mod.copy_entries);
		mod.lovely_dirs = find_lovely_dirs(root, mod.scripts_dir, mod.copy_entries);

		auto& manifest          = mod.info.m_manifest;
		manifest.name           = name;
		manifest.version_number = trim((*package)["versionNumber"].value_or(std::string{}));
		manifest.website_url    = (*package)["websiteUrl"].value_or(std::string{});
		manifest.description    = (*package)["description"].value_or(std::string{});
		try
		{
			manifest.version = semver::version::parse(manifest.version_number);
		}
		catch (...)
		{
			LOG(WARNING) << "Dev mode: the project " << u8(root) << " has a bad versionNumber '" << manifest.version_number
			             << "'. The mod still loads.";
		}

		if (const auto dependencies = (*package)["dependencies"].as_table())
		{
			for (const auto& [key, value] : *dependencies)
			{
				const std::string dependency(key.str());
				const auto version = trim(value.value_or(std::string{}));
				manifest.dependencies.push_back(version.empty() ? dependency : dependency + "-" + version);
				manifest.dependencies_no_version_number.push_back(dependency);
			}
		}

		mod.info.m_path              = main_lua;
		mod.info.m_folder_path       = mod.scripts_dir;
		mod.info.m_guid              = mod.guid;
		mod.info.m_guid_with_version = mod.guid + "-" + manifest.version_number;

		return {.mod = std::move(mod)};
	}

	static void skip_project(const fs::path& root, const std::string& cause)
	{
		LOG(WARNING) << "Local mod not loaded (" << u8(root) << "): " << cause;
	}

	static void walk(const fs::path& dir, const std::vector<fs::path>& excludes, std::vector<local_mod>& found)
	{
		if (is_real_file(dir / "thunderstore.toml"))
		{
			auto result = parse_project(dir);
			if (!result.mod)
			{
				skip_project(dir, result.error);
				return;
			}

			const auto duplicate = std::ranges::find_if(found,
			                                            [&](const local_mod& m)
			                                            {
				                                            return m.guid == result.mod->guid;
			                                            });
			if (duplicate != found.end())
			{
				skip_project(dir, "the project " + u8(duplicate->root) + " has the same mod ID " + result.mod->guid + " and was found first");
				return;
			}

			found.push_back(std::move(*result.mod));
			return; // A thunderstore.toml in a subfolder of a project is not a second mod.
		}

		std::vector<fs::path> subdirs;
		std::error_code ec;
		fs::directory_iterator it(dir, ec);
		if (ec)
		{
			LOG(WARNING) << "Dev mode: cannot read the folder " << u8(dir) << ": " << ec.message();
			return;
		}

		for (const fs::directory_iterator end{}; it != end;)
		{
			const auto path = it->path();
			if (is_real_dir(path) && !is_excluded(path, excludes))
			{
				subdirs.push_back(path);
			}

			it.increment(ec);
			if (ec)
			{
				LOG(WARNING) << "Dev mode: cannot read the folder " << u8(dir) << ": " << ec.message();
				break;
			}
		}

		std::ranges::sort(subdirs,
		                  [](const fs::path& a, const fs::path& b)
		                  {
			                  return comparable(a.filename()) < comparable(b.filename());
		                  });

		for (const auto& subdir : subdirs)
		{
			walk(subdir, excludes, found);
		}
	}

	std::vector<local_mod> scan(const std::vector<fs::path>& includes, const std::vector<fs::path>& excludes)
	{
		std::vector<local_mod> found;

		for (const auto& include : includes)
		{
			if (is_excluded(include, excludes))
			{
				LOG(INFO) << "Dev mode: the include path " << u8(include) << " is in an exclude path. The loader skips it.";
				continue;
			}

			if (!is_real_dir(include))
			{
				LOG(WARNING) << "Dev mode: the include path " << u8(include) << " is not a folder (or it is a link). The loader skips it.";
				continue;
			}

			walk(include, excludes, found);
		}

		std::ranges::sort(found,
		                  [](const local_mod& a, const local_mod& b)
		                  {
			                  return a.guid < b.guid;
		                  });

		return found;
	}

	std::vector<replaced_mod> merge_local_mods_into_module_map(std::map<std::string, module_info>& module_map, const std::vector<local_mod>& local_mods)
	{
		std::vector<replaced_mod> replaced;
		for (const auto& mod : local_mods)
		{
			const auto existing = module_map.find(mod.guid);
			if (existing != module_map.end())
			{
				replaced.push_back({.guid = mod.guid, .installed_version = existing->second.m_manifest.version_number});
				existing->second = mod.info;
			}
			else
			{
				module_map.emplace(mod.guid, mod.info);
			}
		}
		return replaced;
	}

	// ---------------------------------------------------------------------
	// Session state
	// ---------------------------------------------------------------------

	static bool g_enabled = false;
	static std::vector<local_mod> g_session_local_mods;
	static toml_v2::config_file::config_entry<bool>* g_enabled_entry = nullptr;

	// Leaf lock: never take another lock while holding it.
	static std::mutex g_status_mutex;
	static status g_status;
	static std::map<std::string, std::string> g_replaced_versions;

	static std::string local_time_text()
	{
		const auto now = std::chrono::system_clock::to_time_t(std::chrono::system_clock::now());
		std::tm tm{};
		localtime_s(&tm, &now);
		char buffer[16]{};
		std::strftime(buffer, sizeof(buffer), "%H:%M:%S", &tm);
		return buffer;
	}

	static void record_reload(const std::string& guid)
	{
		const auto time = local_time_text();
		std::scoped_lock lock(g_status_mutex);
		g_status.last_reload_guid = guid;
		g_status.last_reload_time = time;
	}

	void record_rebuild()
	{
		const auto time = local_time_text();
		std::scoped_lock lock(g_status_mutex);
		g_status.last_rebuild_time = time;
	}

	// An empty text removes the problem.
	static void record_problem(const std::string& guid, const std::string& text)
	{
		std::scoped_lock lock(g_status_mutex);
		if (text.empty())
		{
			g_status.watch_problems.erase(guid);
		}
		else
		{
			g_status.watch_problems[guid] = text;
		}
	}

	status status_snapshot()
	{
		std::scoped_lock lock(g_status_mutex);
		return g_status;
	}

	const local_mod* find_local_mod(const std::string& guid)
	{
		for (const auto& mod : g_session_local_mods)
		{
			if (mod.guid == guid)
			{
				return &mod;
			}
		}
		return nullptr;
	}

	std::string replaced_version(const std::string& guid)
	{
		std::scoped_lock lock(g_status_mutex);
		const auto it = g_replaced_versions.find(guid);
		return it != g_replaced_versions.end() ? it->second : std::string{};
	}

	bool enabled_setting_now()
	{
		return g_enabled_entry ? g_enabled_entry->get_value() : g_enabled;
	}

	static fs::path home_folder()
	{
		if (const auto profile = _wgetenv(L"USERPROFILE"); profile && *profile)
		{
			return fs::path(profile);
		}

		PWSTR known = nullptr;
		fs::path result;
		if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_Profile, 0, nullptr, &known)))
		{
			result = known;
		}
		CoTaskMemFree(known);
		return result;
	}

	void init()
	{
		const auto enabled_entry = config::general->bind("Developer",
		                                                 "Enabled",
		                                                 false,
		                                                 "Set to true to load mods in development from your own folders.\n"
		                                                 "The loader searches the folders in IncludePaths for mod projects.\n"
		                                                 "A change to this setting starts when the game starts again.");

		const auto include_entry = config::general->bind("Developer",
		                                                 "IncludePaths",
		                                                 "",
		                                                 "The folders to search for mod projects. A mod project is a folder with a thunderstore.toml file.\n"
		                                                 "The search includes all subfolders. Separate the paths with ';'.\n"
		                                                 "Each path must be absolute or start with ~ (your home folder). The loader skips other paths.\n"
		                                                 "Example: ~/repos;D:/mods");

		const auto exclude_entry = config::general->bind("Developer",
		                                                 "ExcludePaths",
		                                                 "",
		                                                 "The folders that the search skips, with their subfolders.\n"
		                                                 "Use the same format as IncludePaths.\n"
		                                                 "Example: ~/repos/old-mods");

		g_enabled_entry = enabled_entry;
		g_enabled       = enabled_entry->get_value();
		if (!g_enabled)
		{
			return;
		}

		const auto home = home_folder();

		std::vector<std::string> skipped;
		const auto includes = parse_path_list(include_entry->get_value(), home, &skipped);
		const auto excludes = parse_path_list(exclude_entry->get_value(), home, &skipped);
		for (const auto& path : skipped)
		{
			LOG(WARNING) << "Dev mode: the path '" << path << "' is not absolute and does not start with ~. The loader skips it.";
		}

		LOG(INFO) << "Dev mode: on. Searching " << includes.size() << " include path(s) for mod projects.";
		if (includes.empty())
		{
			LOG(WARNING) << "Dev mode: IncludePaths in the [Developer] section of the general config is empty. No local mods load.";
		}

		g_session_local_mods = scan(includes, excludes);
		LOG(INFO) << "Dev mode: found " << g_session_local_mods.size() << " local mod(s).";

		// Data folders: decide one time, before the plugins_data scans and before the Lua state starts.
		// A Lua state reload uses the same result.
		const auto plugins_folder      = g_file_manager.get_project_folder("plugins").get_path();
		const auto plugins_data_folder = g_file_manager.get_project_folder("plugins_data").get_path();
		const auto dev_data_root       = g_file_manager.get_base_dir() / "dev_data";
		for (auto& mod : g_session_local_mods)
		{
			mod.data_folder = choose_data_folder(mod, plugins_folder, plugins_data_folder, dev_data_root);
		}
		warn_stale_dev_data(dev_data_root, g_session_local_mods);

		init_file_guards();
	}

	bool enabled()
	{
		return g_enabled;
	}

	const std::vector<local_mod>& session_local_mods()
	{
		return g_session_local_mods;
	}

	fs::path data_folder_for(const std::string& guid)
	{
		const auto mod = find_local_mod(guid);
		return mod ? mod->data_folder : fs::path{};
	}

	std::vector<fs::path> local_data_folders()
	{
		std::vector<fs::path> folders;
		for (const auto& mod : g_session_local_mods)
		{
			if (!mod.data_folder.empty())
			{
				folders.push_back(mod.data_folder);
			}
		}
		return folders;
	}

	bool skip_installed_data_folder(const fs::path& folder)
	{
		const auto name = u8(folder.filename());
		return std::ranges::any_of(g_session_local_mods,
		                           [&](const local_mod& mod)
		                           {
			                           return !mod.data_folder.empty() && iequals_ascii(mod.guid, name);
		                           });
	}

	// The installed mod folder directly under plugins/ for a mod ID (ASCII case-insensitive).
	std::optional<fs::path> installed_mod_folder(const fs::path& plugins_folder, const std::string& guid)
	{
		std::error_code ec;
		for (fs::directory_iterator it(plugins_folder, ec), end; !ec && it != end; it.increment(ec))
		{
			if (it->is_directory(ec) && iequals_ascii(u8(it->path().filename()), guid))
			{
				return it->path();
			}
		}
		return {};
	}

	void load_local_mods(std::map<std::string, module_info>& module_map, const fs::path& /*plugins_folder*/)
	{
		if (!g_enabled)
		{
			return;
		}

		const auto replaced = merge_local_mods_into_module_map(module_map, g_session_local_mods);
		{
			std::scoped_lock lock(g_status_mutex);
			for (const auto& r : replaced)
			{
				g_replaced_versions[r.guid] = r.installed_version;
			}
		}

		for (const auto& r : replaced)
		{
			LOG(WARNING) << "Dev mode: the local mod replaces the installed mod " << r.guid << " (installed version "
			             << r.installed_version << "). The installed mod does not load, and lovely-lib skips its patches.";
		}

		for (const auto& mod : g_session_local_mods)
		{
			LOG(INFO) << "Dev mode: loading the local mod " << mod.info.m_guid_with_version << " from " << u8(mod.root);
		}
	}

	// ---------------------------------------------------------------------
	// Watcher
	// ---------------------------------------------------------------------

	enum class file_kind
	{
		lua,
		lovely,
	};

	struct watched_file
	{
		fs::file_time_type time;
		file_kind kind;

		bool operator==(const watched_file&) const = default;
	};

	using snapshot_t = std::map<fs::path, watched_file>;

	static bool is_lua_file(const fs::path& path)
	{
		return iequals_ascii(u8(path.extension()), ".lua");
	}

	// lovely.toml, .lovelyignore, or *.toml in a folder named lovely.
	static bool is_lovely_file(const fs::path& path)
	{
		const auto name = u8(path.filename());
		if (iequals_ascii(name, "lovely.toml") || iequals_ascii(name, ".lovelyignore"))
		{
			return true;
		}
		return iequals_ascii(u8(path.extension()), ".toml") && iequals_ascii(u8(path.parent_path().filename()), "lovely");
	}

	static std::optional<std::string> add_file(const fs::directory_entry& entry, snapshot_t& out)
	{
		const auto& path = entry.path();
		std::optional<file_kind> kind;
		if (is_lua_file(path))
		{
			kind = file_kind::lua;
		}
		else if (is_lovely_file(path))
		{
			kind = file_kind::lovely;
		}
		if (!kind)
		{
			return {};
		}

		std::error_code ec;
		const auto time = entry.last_write_time(ec);
		if (ec)
		{
			return "cannot read " + u8(path) + ": " + ec.message();
		}
		out[path] = {time, *kind};
		return {};
	}

	// All real .lua and lovely files below `dir`, with their last write time. Skips links.
	// Returns an error text if a folder cannot be read. If `required` is false, a missing
	// folder (or a link) counts as empty, not as a problem.
	static std::optional<std::string> take_snapshot(const fs::path& dir, snapshot_t& out, bool required = true)
	{
		if (!is_real_dir(dir))
		{
			if (!required)
			{
				return {};
			}
			return "the folder " + u8(dir) + " is missing, is a link, or cannot be read";
		}

		std::error_code ec;
		fs::directory_iterator it(dir, ec);
		if (ec)
		{
			return "cannot read " + u8(dir) + ": " + ec.message();
		}

		for (const fs::directory_iterator end{}; it != end;)
		{
			const auto path = it->path();
			if (!is_link(path))
			{
				if (it->is_directory(ec))
				{
					if (auto error = take_snapshot(path, out))
					{
						return error;
					}
				}
				else if (it->is_regular_file(ec))
				{
					if (auto error = add_file(*it, out))
					{
						return error;
					}
				}
			}

			it.increment(ec);
			if (ec)
			{
				return "cannot read " + u8(dir) + ": " + ec.message();
			}
		}

		return {};
	}

	struct watch_target
	{
		std::string guid;
		fs::path scripts_dir;
		std::vector<fs::path> lovely_extra_files; // lovely.toml and .lovelyignore of lovely folders outside the scripts folder
		std::vector<fs::path> lovely_extra_dirs;  // lovely/ folders outside the scripts folder
		snapshot_t last_good;
		bool has_problem = false;
	};

	static std::optional<std::string> snapshot_target(const watch_target& target, snapshot_t& out)
	{
		if (auto error = take_snapshot(target.scripts_dir, out))
		{
			return error;
		}

		for (const auto& dir : target.lovely_extra_dirs)
		{
			if (auto error = take_snapshot(dir, out, false))
			{
				return error;
			}
		}

		for (const auto& file : target.lovely_extra_files)
		{
			if (is_real_file(file))
			{
				std::error_code ec;
				const fs::directory_entry entry(file, ec);
				if (!ec)
				{
					if (auto error = add_file(entry, out))
					{
						return error;
					}
				}
			}
		}

		return {};
	}

	// Which kinds of files are new, removed, or have a new write time.
	static std::pair<bool, bool> changed_kinds(const snapshot_t& before, const snapshot_t& after)
	{
		bool lua = false, lovely = false;
		auto mark = [&](file_kind kind)
		{
			(kind == file_kind::lua ? lua : lovely) = true;
		};

		for (const auto& [path, file] : after)
		{
			const auto it = before.find(path);
			if (it == before.end() || it->second != file)
			{
				mark(file.kind);
			}
		}
		for (const auto& [path, file] : before)
		{
			if (!after.contains(path))
			{
				mark(file.kind);
			}
		}
		return {lua, lovely};
	}

	static std::atomic<uint64_t> g_watcher_generation{0};

	void start_watcher(on_lua_change_t on_lua_change)
	{
		const auto generation = ++g_watcher_generation;

		if (!g_enabled || g_session_local_mods.empty())
		{
			return;
		}

		std::vector<watch_target> targets;
		for (const auto& mod : g_session_local_mods)
		{
			watch_target target{.guid = mod.guid, .scripts_dir = mod.scripts_dir};

			// Lovely folders in the scripts folder are already in the scripts walk.
			const auto scripts = comparable(mod.scripts_dir);
			for (const auto& dir : mod.lovely_dirs)
			{
				if (!is_same_or_below(comparable(dir), scripts))
				{
					target.lovely_extra_dirs.push_back(dir / "lovely");
					target.lovely_extra_files.push_back(dir / "lovely.toml");
					target.lovely_extra_files.push_back(dir / ".lovelyignore");
				}
			}

			if (auto error = snapshot_target(target, target.last_good))
			{
				LOG(WARNING) << "Dev mode: watch problem for the local mod " << target.guid << ": " << *error;
				target.has_problem = true;
				record_problem(target.guid, *error);
			}
			else
			{
				record_problem(target.guid, "");
			}
			targets.push_back(std::move(target));
		}

		LOG(INFO) << "Dev mode: watching " << targets.size() << " local mod(s) for .lua and lovely changes.";

		std::thread(
		    [generation, targets = std::move(targets), on_lua_change = std::move(on_lua_change)]() mutable
		    {
			    big::threads::g_rom_thread_ids.insert(GetCurrentThreadId());

			    while (g_lua_manager && generation == g_watcher_generation)
			    {
				    using namespace std::chrono_literals;
				    std::this_thread::sleep_for(500ms);

				    if (!g_lua_manager || generation != g_watcher_generation)
				    {
					    break;
				    }

				    for (auto& target : targets)
				    {
					    snapshot_t now;
					    if (auto error = snapshot_target(target, now))
					    {
						    // Keep the last good snapshot, so no change is lost when the folder comes back.
						    if (!target.has_problem)
						    {
							    LOG(WARNING) << "Dev mode: watch problem for the local mod " << target.guid << ": " << *error;
							    target.has_problem = true;
							    record_problem(target.guid, *error);
						    }
						    continue;
					    }

					    if (target.has_problem)
					    {
						    LOG(INFO) << "Dev mode: the folders of the local mod " << target.guid << " can be read again.";
						    target.has_problem = false;
						    record_problem(target.guid, "");
					    }

					    const auto [lua_changed, lovely_changed] = changed_kinds(target.last_good, now);
					    target.last_good                         = std::move(now);

					    if (lovely_changed)
					    {
						    // The game thread rebuilds the table; the watcher never touches it.
						    LOG(INFO) << "Dev mode: the lovely patch files of the local mod " << target.guid
						              << " changed; asking for a patch table rebuild.";
						    request_lovely_rebuild();
					    }

					    if (lua_changed)
					    {
						    LOG(INFO) << "Dev mode: the .lua files of the local mod " << target.guid << " changed; reloading it.";
						    record_reload(target.guid);
						    on_lua_change(target.guid);
					    }
				    }
			    }
		    })
		    .detach();
	}
} // namespace big::dev_mode
