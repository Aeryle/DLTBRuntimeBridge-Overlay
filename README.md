# DLTBRuntimeBridge-Overlay

An overlay renderer and a game-reading API for Lua mods, for _Dying Light: The Beast_.

It is a companion module to DLTBRuntimeBridge, not a change to it: a second `.asi` that sits next to the Bridge,
registers with it as an ordinary client, and gives scripts three things the Bridge does not have:

- **`overlay`**: text, images and markers drawn by the game's own GUI (its fonts, its image atlases, its
  palette), attached to the game's own screens. A layer attached to the map is part of the map: it pans, zooms
  and tilts with it, and exists exactly while the map is open. The same goes for the inventory, the stash, the
  HUD, or any other element you name.
- **`game`**: reading game objects by class and field name through the engine's own reflection: what a screen
  is showing (the stash's contents while the stash is open), the map's own icons, the GUI tree, and through the
  Bridge the world objects around the player (containers, collectables, spawners) and their state.
- **`store`**: small persistent key/value files, so a script can remember things between sessions.

Scripts are DLTBRuntimeCrane scripts. They need the Crane from
[Aeryle/DLTBRuntime-Crane](https://github.com/Aeryle/DLTBRuntime-Crane), a fork with the binding for this module (an
`ext` table and timers); the original Crane cannot see it.

Up to version 0.1.0 this module was called DLTBRuntimeBridgeExt.

## Installing

**With CraneLoader** (the one from the [fork](https://github.com/Aeryle/DLTBRuntime-Crane)): press **Add Overlay**. It
installs the newest release that fits your Bridge and your game, with its scripts. The same button updates it later.

**With the Bridge**: DLTBRuntimeBridge Restored publishes each release twice, and the archive with `Overlay` in its name
contains this module.

**By hand**: copy the `ph_ft` folder of the release archive into the game folder. Delete `DLTBRuntimeBridgeExt.asi` if
you have it from before the rename; both would load.

Then tick a script in CraneLoader, or list it in `DLTBRuntimeCrane.manifest.json`:

    { "version": 1, "scripts": [ { "file": "overlay_first_run.lua", "enabled": true } ] }

### Which version fits

Every release has an `overlay.json` that names each function the module calls in `DLTBRuntimeBridge.asi` and in the
game's DLLs. A release fits a Bridge and a game build when all of them are there. CraneLoader checks the files in your
game folder against it before it installs, picks an older release if the newest does not fit, and turns the module off
if none does. DLTBRuntimeBridge Restored makes the same check before it puts a version into its archive. The module
itself is the last check: it stays off when the Bridge refuses it or a function is missing.

## First run

Enable `scripts/overlay_first_run.lua`, load a save, and look at three things:

1. **The HUD.** A line of white text on the left, `DLTBRuntimeBridge-Overlay 0.3.0` and a counter that goes up once a
   second. That is the renderer, the fonts and the timers.
2. **The map.** A small magenta square on the top right corner of every icon the game draws, and a cyan one
   with "YOU" under it on your position, all staying put on the map while you pan, zoom and tilt. That is the
   map anchor, the map effects and the world-to-map mapping. If the squares are missing, offset or do not
   follow, set the script's `map_anchor` parameter to `map_screen` and look again.
3. **The stash.** A line in the top left corner saying how many kinds of item it holds. That is reading game
   objects.

The script writes what it finds to `DLTBRuntimeBridge.log` (Crane logs through the Bridge; look for the
`DLTBRuntimeCrane` lines), a line each time something changes
(`first_run: screens: map (being drawn)`, `first_run: map open=true ready=true fitted=true icons=212 error=0.03 …`).
That log, `DLTBRuntimeBridge-Overlay.log`, and a screenshot of the map are what is needed to fix whatever is off.
If an element name is wrong for a screen (inventory, stash, collectables and HUD names are the least certain),
`game.gui.dump()` or the INI's `dump_key` writes the live GUI tree to `DLTBRuntimeBridge-Overlay.gui.txt`, which
has the right one.

## A first script

```lua
if not (ext and ext.available()) then return end

-- a marker on the map, at a world position, that stays on that spot of the map
local map = overlay.layer("map")
map:marker{ world = { 250, 0, 150 }, image = "white", size = { 10, 10 }, color = "#ff9800", text = "Stash here" }

-- A line of text on the HUD
local hud = overlay.layer("hud")
local line = hud:text{ space = "normalized", x = 0.02, y = 0.30, text = "hello", font_size = 16 }

-- Something that changes: timers run while a session is playable
local seen = store.open("my_mod")
ext.every(1.0, function()
  local boxes = game.world.find("Container", 60) or {}
  hud:set(line, { text = #boxes .. " containers nearby" })
  seen:set("last_count", #boxes)
end)
```

Everything a script creates (layers, timers) is released when Crane reloads or disables it. Stores stay on disk.

Functions return `nil` (or `false`) and a message when they cannot do what was asked; they do not raise. A closed
screen is not an error: `game.context("MenuStash")` is simply `nil` until the stash is open.

## overlay

```lua
local layer = overlay.layer(anchor [, { order = 0, opacity = 1, visible = true }])
```

An **anchor** is a place in the game's GUI. A layer is drawn there, by the game, whenever that place is on screen.

| anchor                               | element                                                                              | what world positions mean                               |
| ------------------------------------ | ------------------------------------------------------------------------------------ | ------------------------------------------------------- |
| `map`                                | the map's icon layer (`Menu3dMapLayer/locations`), drawn with the game's map effects | a spot on the map itself                                |
| `map_screen`                         | the map screen (`Menu3dMap`)                                                         | the same spot, computed per frame from the game's icons |
| `map_ui`                             | the map screen                                                                       | none: for legends and panels that stay put              |
| `inventory`, `stash`, `collectables` | `MenuInventory`, `MenuStash`, `MenuCollectables`                                     | none                                                    |
| `hud`                                | `hud_screen`                                                                         | through the game camera: a marker in the world          |

`overlay.define_anchor(name, element_path [, projection [, effect [, text_effect]]])` adds your own, as does
`[anchors]` in the INI. An anchor name nobody defined is taken as an element path. `overlay.anchors()` lists them
all with `open` and `drawing`.

`effect` and `text_effect` name game GUI effects (`data0/gui/materials/effects`) to draw the anchor's images and
text with. Most screens need none. An element that the game renders somewhere other than straight to the screen,
as it does the map, needs the effect the game uses there, or drawings land beside what they should be on.

Items:

```lua
local id = layer:marker{ ... }      -- an icon centred on its position, with a label under it
local id = layer:text{ ... }
local id = layer:image{ ... }
local id = layer:rect{ ... }        -- An image that defaults to the solid "white"
local ids = layer:add_many("marker", { {...}, {...} })   -- one call, all or none
layer:set(id, { ... })   layer:get(id)   layer:remove(id)   layer:clear()   layer:count()
layer:show()   layer:hide()   layer:configure{ order = 5, opacity = 0.8 }   layer:destroy()
```

| property                               |                                                                                                                  |
| -------------------------------------- | ---------------------------------------------------------------------------------------------------------------- |
| `world = {x, y, z}`                    | a world position in metres; the item follows it. `x`, `y` then offset it                                         |
| `x`, `y`, `pos = {x, y}`               | position, in `space` units                                                                                       |
| `space`                                | `"local"` (the host element's layout units, the default), `"normalized"` (0..1 of the host), `"screen"` (pixels) |
| `w`, `h`, `size = {w, h}`              | size; an image with none takes its natural size                                                                  |
| `image` (or `icon`)                    | the name of a game image; `"white"` is a solid block to tint                                                     |
| `text` (or `label`)                    | up to 127 bytes                                                                                                  |
| `color`, `text_color`, `outline_color` | `"#RRGGBB"`, `"#RRGGBBAA"`, `{r, g, b[, a]}` in 0..1, or a palette name such as `"menu_white"`                   |
| `font`, `style`, `font_size`           | a game font (`"Rajdhani"`, `"DIN Pro"`), a style (`"Bold"`, `"Medium"`, `"Cond Bold"`), a size                   |
| `outline`, `shadow`, `uppercase`       | text effects; `outline` may be a size                                                                            |
| `align`, `valign`                      | which edge sits on the position: `left/center/right`, `top/middle/bottom`                                        |
| `opacity`, `scale`, `rotation`         | 0..1, a factor, degrees                                                                                          |
| `visible`, `tag`                       | `tag` is yours and is not drawn                                                                                  |
| `label_dx`, `label_dy`                 | where a marker's label sits relative to its icon                                                                 |

A property the renderer does not know is an error naming it, and an item whose properties are refused is not
added or changed at all.

Image, font and palette names are the game's, and only some are known so far (those above come from the game's
own widgets). A wrong image name draws nothing and is logged once.

## game

```lua
local stash = game.stash()            -- { {name=, count=, id=, type=, color=}, ... } while the stash is open
local items = game.inventory()        -- the player's inventory, through the Bridge
local boxes = game.world.find("Container", 100)        -- { {handle=, x=, y=, z=, distance=}, ... }
local state = game.world.read(boxes[1].handle, "m_State", "int")
local zone  = game.world.zone()       -- { tier=, progress= } of the zone the player is in
local scan  = game.world.scan({ "Container", "ItemSpawner" }, 120, { "m_State", "m_Taken" })   -- see below
local block = game.world.progress()   -- Restored Land: squares cleared and left, kills left in this square
local alive = game.world.enemies(60)  -- Restored Land: { {type=, kind=, here=, x=, y=, z=, distance=}, ... }
local icons = game.map.icons()        -- the game's own map icons while the map is open, each with .world
```

`game.world.scan(classes, radius, fields, limit)` is the one to use for anything done regularly. It searches once for all
the classes, derived ones included, and brings the fields along: `{ objects = { {class=, match=, x=, y=, z=, distance=,
<fields>}, ... }, matched=, seen=, id= }`, nearest first. What did not fit the limit is there for
`game.world.scan_more(id, skip, limit)`, without another search. `find` goes through the Bridge, which answers for one
class at a time, checks every object with system calls and has 64 handles to give out: four of those in one update are
a visible stutter.

`game.world.progress()` returns `{ region=, squares=, cleared=, visited=, squares_left=, level=, reclaimed=, kills=,
square = { id=, state=, most=, killed=, alive=, kills_left= } }`. Restored Land is cut into squares of 15 m; one is cleared
when enough of the infected it had are dead, and a zone is reclaimed when enough squares are. `kills` counts up with each
kill near the player. `game.world.enemies(radius)` lists the living infected that count, with `kind` one of `normal`,
`special`, `volatile`, `chimera`, `human`, `unknown`, or `unseen` for one the game counts in this square but has not put
into the world. Both work only on game builds they recognise (see "How it works").

The general tools under those:

```lua
local screen = game.context("MenuStash")            -- the object a screen shows; nil while closed
game.class(screen)                                  -- "MenuStashControllerPH"
game.fields(screen)                                 -- every reflected field: name, type, offset, size
game.read(screen, "m_StashItemsList")               -- a value, a {x=,y=,z=} vector, an object, or a list of objects
game.rows(category, "m_Items", { "m_ItemName", "m_ItemCount" })   -- a whole list in one call
game.gui.contexts("Menu3dMapLayer/locations", { "m_WorldPos", "m_FullTypeName" })   -- the objects behind a list's rows
game.gui.find("MenuInventory")    game.gui.lists()    game.gui.dump()     -- what is on screen
```

An object comes back as a **handle**: a number good until the end of the current update. Fetch the object again
in the next one rather than keeping the handle; a stale handle is refused, never followed.

Finding out what there is to read is the inspector's job: `game.gui.dump()` (or the `dump_key` of the INI)
writes the live GUI tree to `DLTBRuntimeBridge-Overlay.gui.txt`, with every element's Id, class, size and the class of
the object it shows; `game.fields(object)` then lists that object's fields.

Useful names, from the game's own data (build 26402545):

| what                       | where                                                                                                                                                                             |
| -------------------------- | --------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- |
| stash contents             | `MenuStashControllerPH.m_StashItemsList` → `m_Categories` → `m_Items` → `GuiInventoryItemData` (`m_ItemName`, `m_ItemCount`, `m_ItemID`, `m_ItemType`); `game.stash()` walks this |
| map icons                  | `Gui3dMapLocationData`: `m_FullTypeName`, `m_LocationType`, `m_Icon`, `m_Visible`, `m_WorldPos` (in the map's rotated frame; `game.map.icons()` adds `world`, the real position)  |
| map areas, with threat     | `Menu3dMapControllerFT.m_AttributeAreas` → `m_Name`, `m_RegionName`, `m_ZoneThreatLevel`, `m_ZoneThreatLevelProgress` (0 very high … 4 reclaimed)                                 |
| collectable sets           | `GuiCollectableGroupData`: `m_Name`, `m_Collected`, `m_Total`                                                                                                                     |
| a container in the world   | class `Container` / `ComplexContainer`: `m_State` (1 opened, 2 closed, 5 taken, 7 locked), `m_LootType`, `m_LootTier`                                                             |
| a collectable in the world | class `CollectableObject`: `m_IsCollected`                                                                                                                                        |
| an item spawner            | class `ItemSpawner`: `m_Taken`                                                                                                                                                    |

Two limits worth knowing before designing a tracker around this:

- **The world is only what is loaded.** `game.world.scan` and `find` see objects the game has streamed in around the
  player. Nothing readable lists every container on the map, so a tracker learns the map as you walk it. (The
  game's own record of what you have looted is a set of object ids in the session, with no positions, at an
  unreflected offset. This module does not read it.)
- **A screen's data exists while the screen is open.** The stash list is built when you open the stash.

## store

```lua
local db = store.open("my_mod")              -- <module dir>\DLTBRuntimeBridge-Overlay\my_mod.store
db:set("key", true)    db:get("key", default)    db:delete("key")    db:set_many{ a = 1, b = "two" }
db:keys("prefix/")     db:count()    db:clear()    db:flush()
local page = db:items("prefix/", 500, offset)    -- { items = { key = value }, count = n, more = bool }
```

Values are booleans, integers, numbers and strings. Changes are written a few seconds after the last one, and
when the script is released; the file is replaced atomically, and is plain text.

Crane stops a callback after 100,000 Lua instructions. Reading a large store or adding thousands of markers in one
go will hit that; `items` and `add_many` do the bulk in one call each, and `ext.after(0, next_page)` spreads the
rest over updates.

## Timers

`ext.every(seconds, fn)`, `ext.after(seconds, fn)`, `ext.cancel(id)`, `ext.time()`. `every(0, fn)` runs each game
update. Timers run on the game's update phase, as the script that made them, only while a session is playable.
A repeating timer that fails three times in a row is stopped and logged. While the game is paused nothing runs,
and nothing needs to: the overlay is retained, so what a script has put on the map stays drawn.

## How it works

**The renderer** asks the game's GUI library for an immediate-mode component (`gui::IIMComponent`, the class
the game's own HUD widgets derive from), attaches it to an existing element, and answers that component's
`Draw` call. No graphics API is hooked and no game code is patched: the component is created through the
engine's exported factory, and the one object that is ours gets a private copy of its class's virtual table with
the `Draw` entry pointing at the module. The slot `Draw` occupies is read off the engine's own call site at
start-up; if an update moves it the module follows, and if the call site is not recognised the overlay declines
to start rather than guess.

**Reading** goes through the engine's reflection (`CRTTI`), by class and field name, with the engine's exported
lookup functions, with no offset of ours inside a game object.

**Zone progress is the exception.** The game publishes nothing about its squares and kills, so `src/x_zone.c`, and only
that file, reads private structures of `gamedll_ph_x64_rwdi.dll` at known offsets. Each offset is spelled out by a piece of
the game's own code, 18 in all, and every piece has to be found exactly once in the loaded DLL. If a game update
changes one, `game.world.progress` and `game.world.enemies` say so and stay off, and the rest of the module is unaffected.
It writes nothing. `game.info().zone_progress` tells whether it is on.

**Everything else is bound by name.** The module uses 101 functions the engine exports. A missing one switches off the
part that needs it and is named in the log. `python tools/build.py --harness "<game>\ph_ft\work\bin\x64"`
checks a game build in a second, without starting the game.

**Threads.** GUI access happens under the engine's own GUI update lock, on the game's update phase (scheduled
through the Bridge). While that phase is idle (a paused game) a background tick keeps overlays attached; it runs
no script. Faults inside the engine are caught and reported.

### How the map overlay works

The map you see is a 3D sheet of paper. The game draws its map layer (a 1920 by 1080 GUI layer: icons, zone
shading, printed names) into an off-screen texture, and then wraps that texture onto the sheet with the scene
camera. Inside the layer an icon sits at a fixed position that is a plain function of its world position (the
level's map extents and rotation).

So the `map` anchor attaches _inside that layer_ and draws at those positions, and it draws with the same GUI
effects the game uses there: `mapicon` for images (the game's icons) and `mapicon2` for text (the names printed
on the map). The effect is what sends a drawing into the map texture. That part matters: an immediate-mode
drawing does not inherit the effect of the element it sits in, and without it lands flat on the screen, moved
only by the layer's rough pan and zoom, near the right spot but not on it. With it, a marker is part of the
map: panning, zooming and tilting are the game's doing, with no camera maths of ours and no lag.

The mapping from world to layer is not taken on trust: while the map is open the module reads the game's own
icons (each exposes its world and layer position by name), fits the mapping they imply, and logs how well it
fits (`error 0.00` on the shipped map). Markers are scaled the way the game scales its own icons, so they keep
their size as the map zooms. The game draws its icons after ours, so a marker exactly under an icon is hidden
by it; offset it (`x`, `y`) or make it larger if it should show.

`map_screen` is a different route, kept as a fallback: it attaches to the map screen instead and places items
flat on the screen with a projection fitted, every frame, to where the game says its own icons are. It can
trail the map by a frame while panning, and the sheet is not perfectly flat, so it is the less exact of the two.

`game.map.state()` reports both (`ready`, `fitted`, `error`, `screen_ready`, `screen_error`), and
`game.map.configure{ extents = {...}, rotation = ..., icon_scale = ... }` or `[map]` in the INI overrides the
level values and the two effect names. The defaults are the shipped map's (`dlc_frontier`, the same for
Restored Land).

## Building and testing

    python tools/build.py                      build/DLTBRuntimeBridge-Overlay.asi  (Visual Studio's C++ tools; Windows or WSL)
    python tools/build.py --test-only          native tests of the pure modules (gcc or clang)
    python tools/build.py --harness <bin dir>  bindings, slots and zone data against a real game build, offline
    python tools/build_crane.py                build/DLTBRuntimeCrane.asi, from the fork, for the next line
    python tools/build.py --sim <bin dir>      both modules against a mock Bridge and a Lua test, offline
    python tools/build.py --sim <bin dir> --script <file>   the same, then a script of your own in the mock world
    python tools/make_release.py               dist/: the archive, overlay.json, SHA256SUMS.txt

`<bin dir>` is `<game>\ph_ft\work\bin\x64`. The harness and the simulation map the engine DLLs as images
only: no game code is initialised and nothing is written to the game folder.

    include/DLTBOverlayAPI.h   the contract between the module and a script host (values in, values out)
    src/                       the module; x_bindings.def lists every engine export it uses, x_version.h is the version
    lua/prelude.lua            the Lua library (overlay, game, store), embedded in the module
    scripts/                   scripts a release installs
    sdk/overlay.lua            editor annotations for the Lua API
    tests/                     native tests, the offline harness, the simulation

To release: raise the version in `src/x_version.h`, commit, and push the tag `v<version>`. The `release` workflow builds
the module and publishes it. Then, in DLTBRuntimeBridge Restored, `uv run tools/overlay.py pin v<version>`.

`include/DLTBOverlayAPI.h` has a copy in the Crane fork, at `asi/include/`. Change both together.

## Licences

MIT, see `LICENSE`. `third_party/DLTBRuntimeBridgeAPI3.h` is the Bridge's client header, MIT, from the Crane repository.

DLTBRuntimeCrane is GPL-3.0-only, by GhoulMonkey, and is not part of this repository or its releases.
