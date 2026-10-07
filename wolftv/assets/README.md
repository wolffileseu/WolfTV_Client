# WolfTV assets

Everything in this folder (except this README) is packed into
`legacy/wolftv_assets.pk3` by `cmake/WolfTVAssets.cmake`. Paths here are the
paths inside the pk3. `wolftv/version.txt` is generated at configure time and
added automatically.

## Rule

Override images and shaders only. Never ship `.menu` files, `.cfg` files,
cgame/ui binaries or anything else that changes mod behaviour.

## Planned: logo override

`scripts/wolftv.shader` will redefine `ui/assets/etl_logo_huge` (main menu)
and `ui/assets/etl_logo` (in-game menu) to point at WolfTV images under
`wolftv/ui/`. Shader files are concatenated in reverse alphabetical order and
the first definition wins, so `wolftv.shader` takes precedence over
`legacy_ui_assets.shader` without touching any `.menu` file. Keep the
original aspect ratios (1:1 and 2:1).

Only active in the main menu and on non-pure servers: on `sv_pure 1` servers
the pk3 is not on the server's list and is ignored.
