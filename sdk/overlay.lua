---@meta
-- Editor annotations (LuaLS / EmmyLua) for the globals DLTBRuntimeBridge-Overlay adds to Crane scripts.
-- Nothing here runs; put this file where your editor's Lua language server can see it.

---------------------------------------------------------------- ext

---The raw binding. `overlay`, `game` and `store` are built on it.
---@class ext
ext = {}

---Is DLTBRuntimeBridge-Overlay loaded and bound?
---@return boolean
function ext.available() end

---Runs one operation of the extension.
---@param operation string
---@param ... any nil, booleans, numbers, strings and tables of those
---@return boolean ok
---@return any result_or_message
function ext.call(operation, ...) end

---Calls `fn` every `seconds` (0 = every game update) while a session is playable. Released with the script.
---@param seconds number
---@param fn fun()
---@return integer? timer
---@return string? why
function ext.every(seconds, fn) end

---Calls `fn` once, `seconds` from now.
---@param seconds number
---@param fn fun()
---@return integer? timer
---@return string? why
function ext.after(seconds, fn) end

---@param timer integer
---@return boolean cancelled
function ext.cancel(timer) end

---Seconds since the extension started; the clock timers use.
---@return number
function ext.time() end

---------------------------------------------------------------- overlay

---@alias dltbx.Color string|number[] "#RRGGBB", "#RRGGBBAA", {r, g, b[, a]} with 0..1 components, or a name from the game's palette such as "menu_white"
---@alias dltbx.Anchor "map"|"map_screen"|"map_ui"|"inventory"|"stash"|"collectables"|"hud"|string

---@class dltbx.ItemProps
---@field x? number position, or for a world item an offset from the projected point (layout units)
---@field y? number
---@field pos? number[] {x, y}
---@field w? number width; 0 for an image means its natural size
---@field h? number
---@field size? number[] {w, h}
---@field world? number[] {x, y, z} world position in metres; makes the item follow the world (or the map)
---@field space? "local"|"normalized"|"screen"|"world" what x and y mean: host layout units, 0..1 of the host, screen pixels
---@field visible? boolean
---@field opacity? number 0..1
---@field rotation? number degrees (images)
---@field scale? number
---@field image? string name of a game image, e.g. "white" (a solid block, tint it with color)
---@field icon? string same as image
---@field text? string
---@field label? string same as text
---@field tag? string yours; not drawn
---@field font? string game font family, e.g. "Rajdhani", "DIN Pro"
---@field style? string e.g. "Bold", "Medium", "Cond Bold"
---@field font_size? number
---@field label_dx? number marker label offset
---@field label_dy? number
---@field uppercase? boolean
---@field shadow? boolean
---@field outline? boolean|number text outline, or its size
---@field color? dltbx.Color image tint, or text colour for a text item
---@field text_color? dltbx.Color a marker's label colour
---@field outline_color? dltbx.Color
---@field align? "left"|"center"|"right" which side of the item sits on its position
---@field valign? "top"|"middle"|"bottom"

---@class dltbx.Layer
---@field id integer
---@field anchor string
local Layer = {}

---@param kind "marker"|"text"|"image"|"rect"
---@param props? dltbx.ItemProps
---@return integer? item
---@return string? why
function Layer:add(kind, props) end
---An icon centred on its position with a label under it.
---@param props dltbx.ItemProps
---@return integer? item
---@return string? why
function Layer:marker(props) end
---@param props dltbx.ItemProps
---@return integer? item
---@return string? why
function Layer:text(props) end
---@param props dltbx.ItemProps
---@return integer? item
---@return string? why
function Layer:image(props) end
---@param props dltbx.ItemProps
---@return integer? item
---@return string? why
function Layer:rect(props) end
---Adds many items in one call; all are added or none.
---@param kind "marker"|"text"|"image"|"rect"
---@param list dltbx.ItemProps[]
---@return integer[]? items
---@return string? why
function Layer:add_many(kind, list) end
---@param item integer
---@param props dltbx.ItemProps
---@return boolean ok
---@return string? why
function Layer:set(item, props) end
---@param item integer
---@return table? props
function Layer:get(item) end
---@param item integer
---@return boolean ok
function Layer:remove(item) end
---@return boolean ok
function Layer:clear() end
---@return integer? count
function Layer:count() end
---@param options {order?: integer, visible?: boolean, opacity?: number}
---@return boolean ok
function Layer:configure(options) end
---@return boolean ok
function Layer:show() end
---@return boolean ok
function Layer:hide() end
---@return boolean ok
function Layer:destroy() end

---@class overlay
overlay = {}

---A layer of items drawn on one of the game's screens. It exists exactly while that screen does.
---@param anchor dltbx.Anchor|{anchor: dltbx.Anchor, order?: integer, visible?: boolean, opacity?: number}
---@param options? {order?: integer, visible?: boolean, opacity?: number}
---@return dltbx.Layer? layer
---@return string? why
function overlay.layer(anchor, options) end
---@return boolean
function overlay.available() end
---@return table? info
function overlay.info() end
---Every anchor with whether its screen is open and being drawn on.
---@return table[]? anchors
function overlay.anchors() end
---Names an element of the game's GUI so layers can attach to it.
---@param name string
---@param element string a path of element Ids, e.g. "MenuStash" or "MenuInventory/list"
---@param projection? "none"|"camera"|"map"|"map_screen"
---@param effect? string a game GUI effect to draw the anchor's images with, e.g. "mapicon" (needed inside the 3D map)
---@param text_effect? string the same for its text; defaults to effect
---@return boolean ok
---@return string? why
function overlay.define_anchor(name, element, projection, effect, text_effect) end
---Where a world position lands through an anchor's projection, or nil.
---@param anchor string
---@param position number[] {x, y, z}
---@return {x: number, y: number}?
function overlay.project(anchor, position) end

---------------------------------------------------------------- game

---@alias dltbx.Object integer a handle to a reflected game object, good until the end of the current update

---@class game
game = {}

---@return table? info
function game.info() end
---The game object a screen is showing (its data context), while it is open.
---@param element string e.g. "MenuStash", "Menu3dMap", "MenuInventory"
---@return dltbx.Object?
---@return string? why
function game.context(element) end
---The root of the game's GUI data.
---@return dltbx.Object?
function game.root() end
---@param object dltbx.Object
---@return string? class_name
function game.class(object) end
---@param object dltbx.Object
---@param class_name string
---@return boolean?
function game.is_a(object, class_name) end
---The reflected fields of an object's class: {name, type, offset, size}.
---@param object dltbx.Object
---@return table[]?
function game.fields(object) end
---Reads one field by name. Plain values come back as values, vectors as {x=, y=, z=} tables, an object as a handle, a list of objects as a list of handles.
---@param object dltbx.Object
---@param field string
---@return any value
---@return string? why
function game.read(object, field) end
---@param object dltbx.Object
---@param fields string[]
---@return table<string, any>?
function game.read_many(object, fields) end
---For a field holding a list of objects: the named fields of every one, in one call. Each row also has _handle and _class.
---@param object dltbx.Object
---@param list_field string
---@param fields string[]
---@return table[]? rows
---@return string? why
function game.rows(object, list_field, fields) end

---The stash's contents, while the stash screen is open: {name, count, id, type, color, raw}.
---@param fields? string[]
---@return table[]? items
---@return string? why
function game.stash(fields) end
---@param fields? string[]
---@return table[]? items
---@return string? why
function game.stash_player_items(fields) end
---The player's inventory, through the Bridge: {name, count, category, flags}.
---@return table[]? items
---@return string? why
function game.inventory() end

game.gui = {}
---@return table[]? display_lists
function game.gui.lists() end
---@param element string
---@return table? element {id, class, display_list, visible, w, h, x, y, children, components, context, context_class}
function game.gui.find(element) end
---Writes the GUI tree (or one element's subtree) to DLTBRuntimeBridge-Overlay.gui.txt next to the module.
---@param element? string
---@param depth? integer
---@return {path: string, nodes: integer}?
---@return string? why
function game.gui.dump(element, depth) end
---The game objects behind an element's children (the rows of a generated list), with the named fields of each.
---@param element string
---@param fields string[]
---@param limit? integer
---@return table[]? rows
function game.gui.contexts(element, fields, limit) end

game.map = {}
---@return table? state {open, ready, fitted, icons, error, rotation, extents, icon_scale_x, icon_scale_y, ...}
function game.map.state() end
---@param options {extents?: number[], rotation?: number, icon_scale?: number}
---@return boolean ok
---@return string? why
function game.map.configure(options) end
---The game's own map icons, while the map is open. Each row has the fields asked for and `world`, the
---{x=, y=, z=} position it stands for (m_WorldPos itself is in the map's rotated frame).
---@param fields? string[]
---@param limit? integer
---@return table[]? icons
function game.map.icons(fields, limit) end

game.world = {}
---Objects of a class near the player: {handle, x, y, z, distance}. Only what the game has streamed in.
---@param class_name string e.g. "Container", "CollectableObject"
---@param radius? number metres (100)
---@param limit? integer
---@return table[]? objects
---@return integer|string? matched_or_why
function game.world.find(class_name, radius, limit) end
---@param handle integer from game.world.find
---@param field string
---@param kind? "bool"|"int"|"float"
---@return any value
---@return string? why
function game.world.read(handle, field, kind) end
---@param handle integer
---@return string? class_name
function game.world.class(handle) end
---@param handle integer
---@return string[]? components
function game.world.components(handle) end
---@return {x: number, y: number, z: number}?
function game.world.position() end
---@return {tier: integer, progress: number, generation: integer}?
function game.world.zone() end

---@class dltbx.Scan
---@field objects table[] {class, match, x, y, z, distance, <the fields asked for>}, nearest first
---@field matched integer how many there were in all
---@field seen integer how many objects of any class the search went through
---@field id integer for scan_more
---Objects of several classes (derived classes included) near the player, with fields, in one engine search.
---Much cheaper than find and read. Only what the game has streamed in. No handles.
---@param classes string|string[] at most 16
---@param radius? number metres, up to 5000 (100)
---@param fields? string[] at most 16; a field an object does not have is left out
---@param limit? integer at most 2048 (512); the rest is there for scan_more
---@return dltbx.Scan? scan
---@return string? why
function game.world.scan(classes, radius, fields, limit) end
---More of the last scan's objects, without searching again. Fails once another scan was made.
---@param id integer
---@param skip integer
---@param limit? integer at most 2048 (512)
---@return table[]? objects
---@return string? why
function game.world.scan_more(id, skip, limit) end

---@class dltbx.Square
---@field id integer
---@field state "new"|"cleared"|"active"
---@field most integer the most infected it has had alive at once
---@field killed integer
---@field alive integer
---@field kills_left integer until the game counts it as cleared
---@class dltbx.Progress
---@field region string the game's name, "Region_Old_Town"
---@field kills integer counts up with each kill near you; compare with the last value
---@field squares integer
---@field cleared integer
---@field visited integer
---@field level? integer 0 very high, 1 high, 2 moderate, 3 low, 4 reclaimed
---@field reclaimed? boolean
---@field squares_left? integer squares to clear until the zone is reclaimed
---@field square? dltbx.Square the 15 m square you stand in; absent where there is nothing to clear
---Restored Land: how far the zone you are in is cleared. Reads private game data, only on game builds it recognises.
---@return dltbx.Progress? progress nil without a reason outside every zone
---@return string? why
function game.world.progress() end
---The living infected near you that count towards clearing.
---@param radius? number metres, up to 500 (60)
---@return {type: string, kind: "normal"|"special"|"volatile"|"chimera"|"human"|"unknown"|"unseen", here: boolean, x: number, y: number, z: number, distance: number}[]? enemies `here`: counts for the square you stand in; "unseen": counted, but not in the world yet
---@return string? why
function game.world.enemies(radius) end

---------------------------------------------------------------- store

---@class dltbx.Store
---@field name string
local Store = {}
---@param key string
---@param default? any
---@return boolean|number|string|nil
function Store:get(key, default) end
---@param key string
---@param value boolean|number|string|nil nil deletes
---@return boolean ok
---@return string? why
function Store:set(key, value) end
---@param values table<string, boolean|number|string>
---@return boolean ok
function Store:set_many(values) end
---@param key string
---@return boolean ok
function Store:delete(key) end
---@param prefix? string
---@param limit? integer
---@return string[]? keys
function Store:keys(prefix, limit) end
---A page of entries. Page through with offset while `more` is true.
---@param prefix? string
---@param limit? integer at most 5000 (1000)
---@param offset? integer
---@return {items: table<string, boolean|number|string>, count: integer, more: boolean}?
function Store:items(prefix, limit, offset) end
---@return integer? count
function Store:count() end
---@return boolean ok
function Store:clear() end
---Writes the file now. Otherwise changes are written a few seconds after the last one, and when the script is released.
---@return boolean ok
function Store:flush() end

---@class store
store = {}
---A named file of keys and values that outlives the session. Names: letters, digits, _ and -.
---@param name string
---@return dltbx.Store? store
---@return string? why
function store.open(name) end
