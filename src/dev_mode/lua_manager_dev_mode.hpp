#pragma once

// Dev mode seam into ReturnOfModdingBase, without a patch to it.
//
// lua_manager::load_all_modules<T> is a member function template that is defined
// in rom's header. Hell2Modding instantiates it only with T = lua_module_ext.
// This explicit specialization replaces that instantiation with a copy of rom's
// body plus the dev mode steps. As a member of lua_manager, it can use the
// private members that the dev mode watcher needs (the reload queue).
//
// The declaration must be visible before the first use of
// init<lua_module_ext>() in every translation unit (see hades2/hades_lua.hpp).
//
// When the rom pin in cmake_scripts/rom.cmake moves, compare the body in
// lua_manager_dev_mode.cpp with rom's load_all_modules<T>.

#include "lua_extensions/lua_module_ext.hpp"

#include <lua/lua_manager.hpp>

namespace big
{
	template<>
	void lua_manager::load_all_modules<lua_module_ext>();
} // namespace big
