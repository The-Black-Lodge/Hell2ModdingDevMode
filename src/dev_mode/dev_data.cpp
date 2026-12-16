#include "dev_mode/dev_data.hpp"

#include "sjson_overlay.hpp"

namespace big::dev_mode
{
	namespace fs = std::filesystem;

	struct tree_size
	{
		uint64_t files = 0;
		uint64_t bytes = 0;
	};

	// Real files below `dir`, without links. Returns false and sets `error` if a folder cannot be read.
	static bool measure(const fs::path& dir, tree_size& size, std::string& error)
	{
		std::error_code ec;
		fs::directory_iterator it(dir, ec);
		if (ec)
		{
			error = "cannot read " + u8(dir) + ": " + ec.message();
			return false;
		}

		for (const fs::directory_iterator end{}; it != end;)
		{
			const auto path = it->path();
			if (!is_link(path))
			{
				if (it->is_directory(ec))
				{
					if (!measure(path, size, error))
					{
						return false;
					}
				}
				else if (it->is_regular_file(ec))
				{
					size.files++;
					size.bytes += it->file_size(ec);
				}
			}

			it.increment(ec);
			if (ec)
			{
				error = "cannot read " + u8(dir) + ": " + ec.message();
				return false;
			}
		}
		return true;
	}

	// Copy real files and folders from `from` into the existing folder `to`. Skips links.
	static bool copy_tree(const fs::path& from, const fs::path& to, std::string& error)
	{
		std::error_code ec;
		fs::directory_iterator it(from, ec);
		if (ec)
		{
			error = "cannot read " + u8(from) + ": " + ec.message();
			return false;
		}

		for (const fs::directory_iterator end{}; it != end;)
		{
			const auto path   = it->path();
			const auto target = to / path.filename();
			if (!is_link(path))
			{
				if (it->is_directory(ec))
				{
					if (!fs::create_directory(target, ec) || ec)
					{
						error = "cannot make the folder " + u8(target) + (ec ? ": " + ec.message() : ": it already exists");
						return false;
					}
					if (!copy_tree(path, target, error))
					{
						return false;
					}
				}
				else if (it->is_regular_file(ec))
				{
					// copy_options::none: fail if the target exists. Uses CopyFileW on Windows.
					if (!fs::copy_file(path, target, fs::copy_options::none, ec) || ec)
					{
						error = "cannot copy " + u8(path) + " to " + u8(target) + (ec ? ": " + ec.message() : "");
						return false;
					}
				}
			}

			it.increment(ec);
			if (ec)
			{
				error = "cannot read " + u8(from) + ": " + ec.message();
				return false;
			}
		}
		return true;
	}

	static std::string size_text(uint64_t bytes)
	{
		if (bytes >= 1024ull * 1024 * 1024)
		{
			return std::format("{:.1f} GB", bytes / (1024.0 * 1024 * 1024));
		}
		if (bytes >= 1024ull * 1024)
		{
			return std::format("{:.1f} MB", bytes / (1024.0 * 1024));
		}
		return std::format("{} KB", (bytes + 1023) / 1024);
	}

	static bool path_exists(const fs::path& path)
	{
		std::error_code ec;
		return fs::exists(fs::symlink_status(path, ec)) || is_link(path);
	}

	dev_data_result ensure_dev_data_folder(const fs::path& source, const fs::path& dev_data_root, const std::string& guid)
	{
		const auto destination = dev_data_root / path_from_u8(guid);
		const auto staging     = dev_data_root / path_from_u8(".copying-" + guid);

		if (path_exists(destination))
		{
			if (is_real_dir(destination))
			{
				return {.ok = true, .note = "the dev data folder exists; it is used as it is"};
			}
			return {.error = "the dev data path " + u8(destination) + " is a file or a link"};
		}

		std::error_code ec;
		if (path_exists(dev_data_root))
		{
			if (!is_real_dir(dev_data_root))
			{
				return {.error = "the dev data root " + u8(dev_data_root) + " is a file or a link"};
			}
		}
		else if (!fs::create_directories(dev_data_root, ec) || ec)
		{
			return {.error = "cannot make the dev data root " + u8(dev_data_root) + (ec ? ": " + ec.message() : "")};
		}

		if (path_exists(staging))
		{
			return {.error = "the staging folder " + u8(staging)
			               + " is left from an earlier copy that did not complete. Remove it, then start the game again"};
		}

		if (!is_real_dir(source))
		{
			// No installed data (missing, a file, or a link): make an empty folder, so the paths are the same on each start.
			if (!fs::create_directory(destination, ec) || ec)
			{
				return {.error = "cannot make " + u8(destination) + (ec ? ": " + ec.message() : "")};
			}
			return {.ok = true, .note = "the installed mod has no data folder; made an empty dev data folder"};
		}

		tree_size size;
		std::string error;
		if (!measure(source, size, error))
		{
			return {.error = error};
		}

		LOG(INFO) << "Dev mode: copying the data of the installed mod " << guid << " (" << size.files << " files, "
		          << size_text(size.bytes) << ") from " << u8(source) << " to " << u8(destination);
		const auto start = std::chrono::steady_clock::now();

		if (!fs::create_directory(staging, ec) || ec)
		{
			return {.error = "cannot make the staging folder " + u8(staging) + (ec ? ": " + ec.message() : "")};
		}

		if (!copy_tree(source, staging, error))
		{
			return {.error = error + ". The staging folder " + u8(staging) + " is left; remove it, then start the game again"};
		}

		fs::rename(staging, destination, ec);
		if (ec)
		{
			return {.error = "cannot rename " + u8(staging) + " to " + u8(destination) + ": " + ec.message()};
		}

		const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start).count();
		return {.ok = true, .note = std::format("copied {} files ({}) in {} ms", size.files, size_text(size.bytes), ms)};
	}

	fs::path choose_data_folder(const local_mod& mod, const fs::path& plugins_folder, const fs::path& plugins_data_folder, const fs::path& dev_data_root)
	{
		if (!mod.data_dir.empty())
		{
			if (!is_real_dir(mod.data_dir))
			{
				LOG(WARNING) << "Dev mode: the ./plugins_data source " << u8(mod.data_dir) << " of the local mod " << mod.guid
				             << " is not a folder (or it is a link). The mod does not find its data there.";
			}
			LOG(INFO) << "Dev mode: data folder of the local mod " << mod.guid << ": " << u8(mod.data_dir)
			          << " (the ./plugins_data entry of the project). Files that the mod writes there go into the project folder.";
			return mod.data_dir;
		}

		if (!installed_mod_folder(plugins_folder, mod.guid))
		{
			LOG(INFO) << "Dev mode: data folder of the local mod " << mod.guid << ": " << u8(plugins_data_folder / path_from_u8(mod.guid))
			          << " (default)";
			return {};
		}

		const auto result = ensure_dev_data_folder(plugins_data_folder / path_from_u8(mod.guid), dev_data_root, mod.guid);
		if (!result.ok)
		{
			LOG(WARNING) << "Dev mode: cannot use a dev data folder for the local mod " << mod.guid << ": " << result.error
			             << ". The mod uses plugins_data/" << mod.guid << ", so it reads and writes the data of the installed mod.";
			return {};
		}

		const auto folder = dev_data_root / path_from_u8(mod.guid);
		LOG(INFO) << "Dev mode: data folder of the local mod " << mod.guid << ": " << u8(folder) << " (" << result.note
		          << "). Delete this folder to start again from the installed data.";
		return folder;
	}

	void warn_stale_dev_data(const fs::path& dev_data_root, const std::vector<local_mod>& local_mods)
	{
		if (!is_real_dir(dev_data_root))
		{
			return;
		}

		std::error_code ec;
		for (fs::directory_iterator it(dev_data_root, ec), end; !ec && it != end; it.increment(ec))
		{
			const auto path = it->path();
			const auto name = u8(path.filename());
			if (name.starts_with(".") || !is_real_dir(path))
			{
				continue;
			}

			const bool used = std::ranges::any_of(local_mods,
			                                      [&](const local_mod& mod)
			                                      {
				                                      return iequals_ascii(mod.guid, name);
			                                      });
			if (!used)
			{
				LOG(WARNING) << "Dev mode: the dev data folder " << u8(path)
				             << " belongs to no local mod of this session. The loader does not delete it.";
			}
		}
	}

	void scan_sjson_overlays(const fs::path& plugins_data_folder)
	{
		std::error_code ec;
		for (fs::directory_iterator it(plugins_data_folder, fs::directory_options::skip_permission_denied | fs::directory_options::follow_directory_symlink, ec), end;
		     !ec && it != end;
		     it.increment(ec))
		{
			if (!it->is_directory(ec) || skip_installed_data_folder(it->path()))
			{
				continue;
			}

			const auto sjson_dir = it->path() / sjson_overlay::SJSON_DATA_DIR_NAME;
			if (fs::is_directory(sjson_dir, ec))
			{
				sjson_overlay::scan_content_directory(sjson_dir);
			}
		}

		for (const auto& folder : local_data_folders())
		{
			const auto sjson_dir = folder / sjson_overlay::SJSON_DATA_DIR_NAME;
			if (is_real_dir(sjson_dir))
			{
				LOG(INFO) << "Dev mode: scanning the SJSON overlay folder " << u8(sjson_dir);
				sjson_overlay::scan_content_directory(sjson_dir);
			}
		}
	}
} // namespace big::dev_mode
