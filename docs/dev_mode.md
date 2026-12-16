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

## Not supported yet

- **Lovely patches.** The lovely patches of a local mod do not apply. If a local mod replaces an installed mod, the lovely patches of the installed mod still apply.
- **Data folders.** A local mod uses `plugins_data/<mod ID>`. A local mod that replaces an installed mod uses the data of the installed mod. A `./plugins_data` entry in `thunderstore.toml` is not used.
- **Startup data scans.** Packages, maps, movies, banks, and SJSON files load only from `plugins_data`, as before.
- **Overlay.** There is no DEV MODE menu or `[local]` tag yet. Use the log.
