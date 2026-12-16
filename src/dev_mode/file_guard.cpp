#include "dev_mode/file_guard.hpp"

#include "dev_mode/local_mods.hpp"

#include <file_manager/file_manager.hpp>
#include <lua/lua_manager.hpp>

#include <atomic>
#include <cstring>
#include <memory>
#include <mutex>
#include <set>

namespace big::dev_mode
{
	namespace fs = std::filesystem;

	// ---- Pure helpers ----

	static void lower_ascii(std::string& s)
	{
		for (auto& c : s)
		{
			if (c >= 'A' && c <= 'Z')
			{
				c = static_cast<char>(c - 'A' + 'a');
			}
		}
	}

	// Absolute and lexically normal, with '/' separators. Empty if the text is not a valid path.
	// fs::absolute uses GetFullPathNameW, which works on the text only.
	static std::string normal_generic(const std::string& utf8_path)
	{
		if (utf8_path.empty())
		{
			return {};
		}

		try
		{
			fs::path p = path_from_u8(utf8_path);
			if (!p.is_absolute())
			{
				std::error_code ec;
				auto abs = fs::absolute(p, ec);
				if (ec)
				{
					return {};
				}
				p = std::move(abs);
			}
			const auto g = p.lexically_normal().generic_u8string();
			std::string s(reinterpret_cast<const char*>(g.c_str()), g.size());
			while (s.size() > 1 && s.back() == '/' && !(s.size() == 3 && s[1] == ':'))
			{
				s.pop_back();
			}
			return s;
		}
		catch (...)
		{
			// Not valid UTF-8, or another conversion error: leave the path alone.
			return {};
		}
	}

	std::string path_key(const std::string& utf8_path)
	{
		auto s = normal_generic(utf8_path);
		lower_ascii(s);
		return s;
	}

	// Length of the prefix if key is the folder or a path below it, else npos.
	static size_t match_prefix(const std::string& key, const std::string& folder_key)
	{
		if (folder_key.empty() || key.size() < folder_key.size() || key.compare(0, folder_key.size(), folder_key) != 0)
		{
			return std::string::npos;
		}
		if (key.size() == folder_key.size())
		{
			return folder_key.size();
		}
		if (key[folder_key.size()] == '/' || folder_key.back() == '/')
		{
			return folder_key.size();
		}
		return std::string::npos;
	}

	std::optional<std::string> redirect_with(const std::vector<path_redirect>& redirects, const std::string& utf8_path, size_t* matched_index)
	{
		if (redirects.empty())
		{
			return std::nullopt;
		}

		const auto generic = normal_generic(utf8_path);
		if (generic.empty())
		{
			return std::nullopt;
		}
		auto key = generic;
		lower_ascii(key);

		for (size_t i = 0; i < redirects.size(); i++)
		{
			const auto from_key = path_key(u8(redirects[i].from));
			const auto len      = match_prefix(key, from_key);
			if (len == std::string::npos)
			{
				continue;
			}

			// Lowercase ASCII keeps the byte length, so the remainder starts at the same place.
			std::string rest = generic.substr(len);
			while (!rest.empty() && rest.front() == '/')
			{
				rest.erase(0, 1);
			}

			auto result = redirects[i].to;
			if (!rest.empty())
			{
				result /= path_from_u8(rest);
			}
			result.make_preferred();

			if (matched_index)
			{
				*matched_index = i;
			}
			return u8(result);
		}
		return std::nullopt;
	}

	const project_folder* project_with(const std::vector<project_folder>& projects, const std::string& utf8_path)
	{
		if (projects.empty())
		{
			return nullptr;
		}

		const auto key = path_key(utf8_path);
		if (key.empty())
		{
			return nullptr;
		}

		const project_folder* best = nullptr;
		size_t best_len            = 0;
		for (const auto& project : projects)
		{
			const auto root_key = path_key(u8(project.root));
			const auto len      = match_prefix(key, root_key);
			if (len != std::string::npos && len > best_len)
			{
				best     = &project;
				best_len = len;
			}
		}
		return best;
	}

	// ---- Session ----

	// Written one time in init_file_guards(), before the Lua state starts; read only after that.
	static std::vector<path_redirect> g_redirects;
	static std::vector<project_folder> g_projects;
	static std::vector<project_folder> g_script_dirs;
	static std::unique_ptr<std::atomic<bool>[]> g_redirect_logged;

	// Project roots (compare keys) with a logged write warning. A Lua state reload keeps it.
	static std::mutex g_write_mutex;
	static std::set<std::string> g_warned_projects;

	void init_file_guards()
	{
		g_redirects.clear();
		g_projects.clear();
		g_script_dirs.clear();
		if (!enabled())
		{
			return;
		}

		const auto plugins_data_folder = g_file_manager.get_project_folder("plugins_data").get_path();
		for (const auto& mod : session_local_mods())
		{
			g_projects.push_back({mod.root, mod.guid});
			g_script_dirs.push_back({mod.scripts_dir, mod.guid});

			if (!mod.data_folder.empty())
			{
				g_redirects.push_back({plugins_data_folder / path_from_u8(mod.guid), mod.data_folder, mod.guid});
			}
		}

		g_redirect_logged = std::make_unique<std::atomic<bool>[]>(g_redirects.size());
		for (const auto& r : g_redirects)
		{
			LOG(INFO) << "Dev mode: paths in " << u8(r.from) << " go to " << u8(r.to) << " (the data folder of the local mod " << r.guid << ").";
		}
	}

	std::string redirect_data_path(const std::string& utf8_path)
	{
		size_t index = 0;
		if (auto redirected = redirect_with(g_redirects, utf8_path, &index))
		{
			if (!g_redirect_logged[index].exchange(true))
			{
				LOG(INFO) << "Dev mode: first redirected path of the local mod " << g_redirects[index].guid << ": " << utf8_path << " -> " << *redirected;
			}
			return *redirected;
		}
		return utf8_path;
	}

	std::string local_mod_guid_for_source(const char* source)
	{
		if (!source || source[0] != '@' || g_script_dirs.empty())
		{
			return {};
		}
		const auto dir = project_with(g_script_dirs, std::string(source + 1));
		return dir ? dir->guid : std::string{};
	}

	void check_project_write(const char* operation, const std::string& utf8_path)
	{
		const auto project = project_with(g_projects, utf8_path);
		if (!project)
		{
			return;
		}

		bool first = false;
		{
			std::scoped_lock l(g_write_mutex);
			first = g_warned_projects.insert(path_key(u8(project->root))).second;
		}

		if (first)
		{
			LOG(WARNING) << "Dev mode: " << operation << " writes into the project folder of the local mod " << project->guid << ": " << utf8_path
			             << ". The write is permitted. Later writes into this project folder go to the debug log.";
		}
		else
		{
			LOG(DEBUG) << "Dev mode: " << operation << " writes into the project folder of the local mod " << project->guid << ": " << utf8_path;
		}
	}

	// ---- Lua wrappers ----
	//
	// Each wrapped function f becomes the C closure guard_call, with upvalues
	// (operation name, argument spec, trampoline). The trampoline is the Lua function
	//     function(...) local _ = _ENV; return f(...) end
	// A sol binding with sol::this_environment (config_file:new, path.add_file_watcher) reads the
	// _ENV of the function at stack level 1. In Lua 5.2 a call from Lua to a C function keeps the
	// Lua frame, also for a tail call. So level 1 of guard_call is the caller of the mod, and
	// level 1 of f is the trampoline. guard_call copies the _ENV of its caller into the
	// trampoline, so f sees the same environment as without the wrapper.
	//
	// The argument spec has one letter for each argument position:
	//   '-' leave it, 'r' redirect, 'w' redirect and write check,
	//   'o' io.open (redirect; write check if the mode has w, a or +),
	//   't' toml.encodeToFile target (a path, or a table with the key "file").

	static int find_upvalue(lua_State* L, int func_index, const char* name)
	{
		for (int i = 1;; i++)
		{
			const char* n = lua_getupvalue(L, func_index, i);
			if (!n)
			{
				return 0;
			}
			lua_pop(L, 1);
			if (std::strcmp(n, name) == 0)
			{
				return i;
			}
		}
	}

	// Copy the _ENV of the function at stack level 1 (the caller of guard_call) into the
	// trampoline. If the caller has no _ENV (a C function, or a Lua function without globals),
	// the trampoline gets nil, the same result as a direct call.
	static void forward_caller_env(lua_State* L, int trampoline_index)
	{
		const int top        = lua_gettop(L);
		trampoline_index     = lua_absindex(L, trampoline_index);
		const int env_index  = find_upvalue(L, trampoline_index, "_ENV");
		if (env_index == 0)
		{
			return;
		}

		bool pushed = false;
		lua_Debug caller_ar{};
		if (lua_getstack(L, 1, &caller_ar) && lua_getinfo(L, "f", &caller_ar))
		{
			const int caller           = lua_gettop(L);
			const int caller_env_index = lua_iscfunction(L, caller) ? 0 : find_upvalue(L, caller, "_ENV");
			if (caller_env_index != 0)
			{
				lua_getupvalue(L, caller, caller_env_index);
				pushed = true;
			}
		}
		if (!pushed)
		{
			lua_pushnil(L);
		}
		lua_setupvalue(L, trampoline_index, env_index);
		lua_settop(L, top);
	}

	static bool has_write_mode(const char* mode)
	{
		return mode && (std::strchr(mode, 'w') || std::strchr(mode, 'a') || std::strchr(mode, '+'));
	}

	// Redirect the string at index i in place. Returns the path after the redirect.
	static std::string redirect_arg(lua_State* L, int i)
	{
		size_t len       = 0;
		const char* text = lua_tolstring(L, i, &len);
		const std::string original(text, len);
		auto redirected = redirect_data_path(original);
		if (redirected != original)
		{
			lua_pushlstring(L, redirected.data(), redirected.size());
			lua_replace(L, i);
		}
		return redirected;
	}

	// Change the path arguments 1..n in place. Leaves the stack size as it was.
	static void prep_args(lua_State* L, int n)
	{
		const char* op      = lua_tostring(L, lua_upvalueindex(1));
		const char* spec    = lua_tostring(L, lua_upvalueindex(2));
		const size_t spec_n = spec ? std::strlen(spec) : 0;

		for (int i = 1; i <= n && static_cast<size_t>(i) <= spec_n; i++)
		{
			const char c = spec[i - 1];
			if (c == '-')
			{
				continue;
			}

			if (c == 't' && lua_type(L, i) == LUA_TTABLE)
			{
				lua_getfield(L, i, "file");
				if (lua_type(L, -1) != LUA_TSTRING)
				{
					lua_pop(L, 1);
					continue;
				}
				size_t len       = 0;
				const char* text = lua_tolstring(L, -1, &len);
				const std::string original(text, len);
				lua_pop(L, 1);

				const auto redirected = redirect_data_path(original);
				check_project_write(op, redirected);
				if (redirected != original)
				{
					// A shallow copy, so the table of the mod does not change.
					lua_newtable(L);
					const int copy = lua_gettop(L);
					lua_pushnil(L);
					while (lua_next(L, i) != 0)
					{
						lua_pushvalue(L, -2);
						lua_insert(L, -2);
						lua_settable(L, copy);
					}
					lua_pushlstring(L, redirected.data(), redirected.size());
					lua_setfield(L, copy, "file");
					lua_replace(L, i);
				}
				continue;
			}

			if (lua_type(L, i) != LUA_TSTRING)
			{
				continue;
			}

			const auto target = redirect_arg(L, i);
			if (c == 'w' || c == 't')
			{
				check_project_write(op, target);
			}
			else if (c == 'o')
			{
				const char* mode = (n >= i + 1 && lua_type(L, i + 1) == LUA_TSTRING) ? lua_tostring(L, i + 1) : "r";
				if (has_write_mode(mode))
				{
					check_project_write(op, target);
				}
			}
		}
	}

	static int guard_call(lua_State* L)
	{
		// No C++ object with a destructor may live across lua_call: a Lua error leaves with longjmp.
		const int n = lua_gettop(L);
		prep_args(L, n);
		forward_caller_env(L, lua_upvalueindex(3));
		lua_pushvalue(L, lua_upvalueindex(3));
		lua_insert(L, 1);
		lua_call(L, n, LUA_MULTRET);
		return lua_gettop(L);
	}

	static constexpr const char* trampoline_chunk =
	    "local f = ...\n"
	    "return function(...) local _ = _ENV; return f(...) end\n";

	// Wrap table[field]. raw: set with rawset, for sol usertype tables.
	static void wrap_field(lua_State* L, int table_index, const char* table_name, const char* field, const char* spec, bool raw = false)
	{
		const int top = lua_gettop(L);
		table_index   = lua_absindex(L, table_index);
		const std::string op = std::string(table_name) + "." + field;

		lua_getfield(L, table_index, field);
		if (!lua_isfunction(L, -1))
		{
			LOG(WARNING) << "Dev mode: " << op << " is not a function. Its paths do not go through the redirect or the write check.";
			lua_settop(L, top);
			return;
		}
		const int original = lua_gettop(L);

		if (luaL_loadstring(L, trampoline_chunk) != LUA_OK)
		{
			LOG(ERROR) << "Dev mode: cannot make the wrapper for " << op << ": " << lua_tostring(L, -1);
			lua_settop(L, top);
			return;
		}
		lua_pushvalue(L, original);
		if (lua_pcall(L, 1, 1, 0) != LUA_OK)
		{
			LOG(ERROR) << "Dev mode: cannot make the wrapper for " << op << ": " << lua_tostring(L, -1);
			lua_settop(L, top);
			return;
		}
		// stack: original, trampoline
		lua_pushstring(L, op.c_str());
		lua_insert(L, -2);
		lua_pushstring(L, spec);
		lua_insert(L, -2);
		lua_pushcclosure(L, guard_call, 3);

		if (raw)
		{
			lua_pushstring(L, field);
			lua_insert(L, -2);
			lua_rawset(L, table_index);
		}
		else
		{
			lua_setfield(L, table_index, field);
		}
		lua_settop(L, top);
	}

	// Push t[name] if it is a table and return true; else push nothing.
	static bool push_subtable(lua_State* L, int table_index, const char* name)
	{
		lua_getfield(L, table_index, name);
		if (lua_istable(L, -1))
		{
			return true;
		}
		lua_pop(L, 1);
		return false;
	}

	void install_lua_file_guards(lua_State* L, int rom_table_index)
	{
		if (g_redirects.empty() && g_projects.empty())
		{
			return;
		}

		const int top   = lua_gettop(L);
		rom_table_index = lua_absindex(L, rom_table_index);

		lua_getglobal(L, "io");
		if (lua_istable(L, -1))
		{
			wrap_field(L, -1, "io", "open", "o");
			wrap_field(L, -1, "io", "lines", "r");
			wrap_field(L, -1, "io", "input", "r");
			wrap_field(L, -1, "io", "output", "w");
		}
		lua_settop(L, top);

		lua_getglobal(L, "os");
		if (lua_istable(L, -1))
		{
			wrap_field(L, -1, "os", "remove", "w");
			wrap_field(L, -1, "os", "rename", "ww");
		}
		lua_settop(L, top);

		lua_pushglobaltable(L);
		wrap_field(L, -1, "_G", "loadfile", "r");
		wrap_field(L, -1, "_G", "dofile", "r");
		lua_settop(L, top);

		if (push_subtable(L, rom_table_index, "path"))
		{
			wrap_field(L, -1, "rom.path", "get_directories", "r");
			wrap_field(L, -1, "rom.path", "get_files", "r");
			wrap_field(L, -1, "rom.path", "exists", "r");
			wrap_field(L, -1, "rom.path", "add_file_watcher", "r");
			wrap_field(L, -1, "rom.path", "create_directory", "w");
			wrap_field(L, -1, "rom.path", "copy_file", "rw");
		}
		lua_settop(L, top);

		if (push_subtable(L, rom_table_index, "toml"))
		{
			wrap_field(L, -1, "rom.toml", "decodeFromFile", "r");
			wrap_field(L, -1, "rom.toml", "encodeToFile", "-t");
		}
		lua_settop(L, top);

		if (push_subtable(L, rom_table_index, "gpk"))
		{
			wrap_field(L, -1, "rom.gpk", "decompress_file", "rw");
			wrap_field(L, -1, "rom.gpk", "decompress_folder", "rw");
		}
		lua_settop(L, top);

		if (push_subtable(L, rom_table_index, "config") && push_subtable(L, -1, "config_file"))
		{
			// config_file:new(path, save_on_init): argument 1 is the usertype table.
			wrap_field(L, -1, "rom.config.config_file", "new", "-w", true);
		}
		lua_settop(L, top);

		LOG(INFO) << "Dev mode: file functions of this Lua state go through " << g_redirects.size() << " data path redirect(s) and the project write check.";
	}
} // namespace big::dev_mode
