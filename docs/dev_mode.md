# Dev mode

Dev mode loads mods directly from your project folders. You do not install the mod, make a `manifest.json` file, or make links. The loader finds each project by its `thunderstore.toml` file.

Dev mode is off by default. When it is off, the loader works as before.

## Turn it on

Open `config/Hell2Modding-Hell2Modding-General.cfg` in your mod manager profile (for r2modman: `profiles/<profile>/ReturnOfModding/config`). Start the game one time with this build if the `[Developer]` section is not there yet. Then set (no quotes around the values):

```ini
[Developer]
Enabled = true
IncludePaths = ~/repos/MyMod;D:/mods
ExcludePaths = ~/repos/old-mods
```

- `IncludePaths`: the folders to search. The search includes all subfolders. Separate the paths with `;`. Each path must be absolute or start with `~` (your user folder).
- `ExcludePaths`: the folders that the search skips, with their subfolders.

Changes start when the game starts again.

## What the loader reads from a project

A project is a folder with a `thunderstore.toml` file. The loader does not search the subfolders of a project.

| Field | Use |
|---|---|
| `package.namespace`, `package.name` | The mod ID: `namespace-name`. Required. |
| `package.versionNumber`, `package.description`, `package.websiteUrl` | Shown in the Mods menu. |
| `[package.dependencies]` | Load order and the missing dependency check, the same as for installed mods. |
| `[[build.copy]]` with target `./plugins` | The scripts folder. It must contain `main.lua`. If there is no such entry, the loader uses the first `./` entry. |

If a project cannot load, the log has a line `Local mod not loaded (<path>): <cause>`.

## Behavior

- A local mod replaces an installed mod with the same mod ID, whatever the versions. The installed mod does not load.
- When you save a `.lua` file in the scripts folder of a local mod, the mod reloads.
- The loader only reads your project folders. It does not write into them.
- The scan and the watcher skip links (symbolic links and junctions).

Search the log (`LogOutput.log`) for `Dev mode:` to see what loaded.

## Data folders

The loader chooses the data folder of each local mod one time, when the game starts:

1. The project has a `[[build.copy]]` entry with target `./plugins_data`: the mod uses that source folder in your project. Files that the mod writes into its data folder go into your project.
2. No installed mod has the same mod ID: the mod uses `plugins_data/<mod ID>`, the same as an installed mod.
3. The local mod replaces an installed mod: the mod uses `ReturnOfModding/dev_data/<mod ID>`. At the first start, the loader copies the data of the installed mod into it. After that, the loader never changes it, so your local mod keeps its own state and the installed data stays as it was. To start again from the installed data, delete the `dev_data/<mod ID>` folder.

`_PLUGIN.plugins_data_mod_folder_path` and `_PLUGIN.sjson_data_path` give the chosen folder. A path that a mod builds from `rom.paths.plugins_data()` and its mod ID goes to the same folder: the loader changes each path in `plugins_data/<mod ID>` that a mod gives to a file function. `rom.paths.plugins_data()` itself still gives the shared folder. The startup scans (packages, maps, movies, voice banks, SJSON files) read it too. After you add or rename one of these files, start the game again.

The log line `Dev mode: data folder of the local mod ...` tells which folder each mod uses.

## Lovely patches

The loader finds the lovely patches of a local mod in these places:

- `lovely.toml` or a `lovely/` folder in the scripts folder.
- The source folder of a `[[build.copy]]` entry with target `./lovely`. The source folder must have the name `lovely`.

The patches of local mods apply after the patches of installed mods with the same priority. If a local mod replaces an installed mod, the patches of the installed mod do not apply.

When you save a lovely file of a local mod (`lovely.toml`, `.lovelyignore`, or a `.toml` file in a `lovely/` folder), the loader rebuilds the patch table. Game scripts that load after the rebuild get the new patches. A script that is already loaded keeps the old patches until it loads again, for example when you load a save. The DEV MODE menu shows the time of the last rebuild.

Each rebuild clears the `ReturnOfModding/lovely_dump` folder, so the dump shows the patches of the current patch table. `lovely.log` tells which patch files loaded and which installed mod folders were skipped.

## Write warning

A mod can write into a project folder, for example when its data folder is a folder in your project. The loader permits the write. The first write into each project folder in a game session logs the warning `Dev mode: <function> writes into the project folder of the local mod ...`. Later writes into the same project folder go to the debug log.

## File functions

The data path redirect and the write warning apply to these functions:

| Function | Redirect | Write check |
|---|---|---|
| `io.open` | yes | if the mode has `w`, `a`, or `+` |
| `io.lines`, `io.input`, `loadfile`, `dofile` | yes | no |
| `io.output` | yes | yes |
| `os.remove`, `os.rename` | yes | yes |
| `rom.path.exists`, `get_files`, `get_directories`, `add_file_watcher` | yes | no |
| `rom.path.create_directory` | yes | yes |
| `rom.path.copy_file` | yes | the target |
| `rom.toml.decodeFromFile` | yes | no |
| `rom.toml.encodeToFile` | yes | yes |
| `rom.gpk.decompress_file`, `decompress_folder` | yes | the output folder |
| `rom.config.config_file:new` | yes | yes |

The redirect and the check use the path text only. They do not read the disk, so a path through a link is not changed or checked. `require` and the functions that only change path text (`rom.path.combine`, `get_parent`, `filename`, `stem`) are not changed.
