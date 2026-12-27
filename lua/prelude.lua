-- SPDX-License-Identifier: MIT
-- DLTBRuntimeBridge-Overlay script library.
-- The script host runs this once in each Lua state it creates, after it has
-- bound to the extension. It defines three globals over ext.call:
--   overlay   drawing in the game's own GUI, attached to its screens
--   game      reading game objects, the GUI tree, the map, the world
--   store     small persistent key/value files
-- Every function returns nil (or false) and a message on failure rather than
-- raising, so a script decides what a closed screen or a busy frame means.

local ext = ext
local call = ext.call
local setmetatable, type, pairs, ipairs = setmetatable, type, pairs, ipairs

-- a query: the value, or nil and why
local function q(op, ...)
  local ok, value = call(op, ...)
  if ok then return value end
  return nil, value
end

-- an action: true, or false and why
local function act(op, ...)
  local ok, value = call(op, ...)
  if ok then return true end
  return false, value
end

---------------------------------------------------------------- overlay

overlay = {}

local Layer = {}
Layer.__index = Layer

-- overlay.layer("map")  or  overlay.layer("map", { order = 10, opacity = 0.8 })
function overlay.layer(anchor, options)
  local o = {}
  if type(anchor) == "table" then
    o = anchor
  else
    if options then for k, v in pairs(options) do o[k] = v end end
    o.anchor = anchor
  end
  local id, why = q("overlay.layer", o)
  if not id then return nil, why end
  return setmetatable({ id = id, anchor = o.anchor }, Layer)
end

function overlay.available()
  local info = q("ext.info")
  return info ~= nil and info.overlay == true
end

function overlay.info() return q("ext.info") end
function overlay.anchors() return q("overlay.anchors") end
-- effect / text_effect: the game GUI effects the anchor's images and text are drawn with (nil = none;
-- text_effect defaults to effect). The built-in "map" anchor uses the game's own, "mapicon" and "mapicon2".
function overlay.define_anchor(name, element, projection, effect, text_effect)
  return act("overlay.define_anchor", name, element, projection, effect, text_effect)
end
function overlay.project(anchor, position) return q("overlay.project", anchor, position) end

function Layer:add(kind, props) return q("overlay.add", self.id, kind, props or {}) end
function Layer:marker(props) return q("overlay.add", self.id, "marker", props or {}) end
function Layer:text(props) return q("overlay.add", self.id, "text", props or {}) end
function Layer:image(props) return q("overlay.add", self.id, "image", props or {}) end
function Layer:rect(props) return q("overlay.add", self.id, "rect", props or {}) end
-- many items in one call: all are added, or none
function Layer:add_many(kind, list) return q("overlay.add_many", self.id, kind, list) end
function Layer:set(item, props) return act("overlay.set", self.id, item, props) end
function Layer:get(item) return q("overlay.get", self.id, item) end
function Layer:remove(item) return act("overlay.remove", self.id, item) end
function Layer:clear() return act("overlay.clear", self.id) end
function Layer:count() return q("overlay.count", self.id) end
function Layer:configure(options) return act("overlay.layer_set", self.id, options) end
function Layer:show() return act("overlay.layer_set", self.id, { visible = true }) end
function Layer:hide() return act("overlay.layer_set", self.id, { visible = false }) end
function Layer:destroy() return act("overlay.layer_destroy", self.id) end

---------------------------------------------------------------- game

game = {}

function game.info() return q("ext.info") end

-- Reflected objects. A handle is a number that is good until the end of the
-- current update; fetch the object again next time instead of keeping it.
function game.context(element) return q("game.context", element) end
function game.root() return q("game.root") end
function game.class(object) return q("game.class", object) end
function game.is_a(object, class_name) return q("game.is_a", object, class_name) end
function game.fields(object) return q("game.fields", object) end
function game.read(object, field) return q("game.read", object, field) end
function game.read_many(object, fields) return q("game.read_many", object, fields) end
function game.rows(object, list_field, fields) return q("game.rows", object, list_field, fields) end

-- The GUI tree.
game.gui = {}
function game.gui.lists() return q("gui.lists") end
function game.gui.find(element) return q("gui.find", element) end
function game.gui.dump(element, depth) return q("gui.dump", element, depth) end
-- the game objects behind an element's children (rows of a generated list)
function game.gui.contexts(element, fields, limit) return q("gui.contexts", element, fields, limit) end

-- The map screen.
game.map = {}
function game.map.state() return q("map.state") end
function game.map.configure(options) return act("map.configure", options) end
-- The game's own map icons, while the map is open. Each row has the fields asked for (by default m_WorldPos,
-- m_FullTypeName, m_LocationType, m_Icon, m_Visible, m_VisibleByZoom) and `world`, the {x=, y=, z=} it stands
-- for: m_WorldPos itself is in the map's own rotated frame.
function game.map.icons(fields, limit) return q("map.icons", fields, limit) end

-- The world, through the Bridge: objects near the player by class name.
game.world = {}
function game.world.find(class_name, radius, limit)
  local found, why = q("world.find", class_name, radius, limit)
  if not found then return nil, why end
  return found.objects, found.matched
end
function game.world.read(handle, field, kind) return q("world.read", handle, field, kind) end
function game.world.class(handle) return q("world.class", handle) end
function game.world.components(handle) return q("world.components", handle) end
function game.world.position() return q("world.position") end
function game.world.zone() return q("world.zone") end

-- The world, asked directly: several classes in one search, with fields, nearest first. Returns { objects = {...}, matched = n,
-- seen = n, id = n }, each object { class =, match = the name asked for, x =, y =, z =, distance =, <field> = value }.
-- Far cheaper than find + read per object. scan_more hands out the rest of the same answer, until the next scan.
function game.world.scan(classes, radius, fields, limit)
  return q("world.scan", type(classes) == "table" and classes or { classes }, radius, fields, limit)
end
function game.world.scan_more(id, skip, limit) return q("world.scan_more", id, skip, limit) end
-- Restored Land: the zone's cleared squares and what the square you stand in still needs. nil outside every zone,
-- nil and why when it cannot be read.
function game.world.progress() return q("world.progress") end
-- Restored Land: the living infected around you that count towards clearing.
function game.world.enemies(radius) return q("world.enemies", radius) end

function game.inventory() return q("inventory.list") end

-- Item lists of a screen that shows them (stash, inventory), while it is open.
-- The game groups items by category; this flattens the groups.
local ITEM_FIELDS = { "m_ItemName", "m_ItemCount", "m_ItemID", "m_ItemType", "m_ItemColor" }
local function item_list(element, field, fields)
  local context, why = q("game.context", element)
  if not context then return nil, why or (element .. " is not open") end
  local list, why2 = q("game.read", context, field)
  if not list then return nil, why2 or ("no " .. field) end
  local categories, why3 = q("game.read", list, "m_Categories")
  if type(categories) ~= "table" then return nil, why3 or "no categories" end
  local out, n = {}, 0
  for _, category in ipairs(categories) do
    local rows = q("game.rows", category, "m_Items", fields or ITEM_FIELDS)
    if rows then
      for _, row in ipairs(rows) do
        n = n + 1
        out[n] = { name = row.m_ItemName, count = row.m_ItemCount, id = row.m_ItemID, type = row.m_ItemType, color = row.m_ItemColor, raw = row }
      end
    end
  end
  return out
end

-- the stash's contents, while the stash screen is open
function game.stash(fields) return item_list("MenuStash", "m_StashItemsList", fields) end
-- what the stash screen lists as the player's own items
function game.stash_player_items(fields) return item_list("MenuStash", "m_PlayerItemsList", fields) end

---------------------------------------------------------------- store

store = {}

local Store = {}
Store.__index = Store

-- store.open("my_tracker"): a file of keys and values that outlives the session
function store.open(name)
  local count, why = q("store.count", name)
  if not count then return nil, why end
  return setmetatable({ name = name }, Store)
end

function Store:get(key, default)
  local value = q("store.get", self.name, key)
  if value == nil then return default end
  return value
end
function Store:set(key, value) return act("store.set", self.name, key, value) end
function Store:set_many(values) return act("store.set_many", self.name, values) end
function Store:delete(key) return act("store.set", self.name, key, nil) end
function Store:keys(prefix, limit) return q("store.keys", self.name, prefix, limit) end
-- a page of entries: { items = { key = value, ... }, count = n, more = bool }
function Store:items(prefix, limit, offset) return q("store.items", self.name, prefix, limit, offset) end
function Store:count() return q("store.count", self.name) end
function Store:clear() return act("store.clear", self.name) end
function Store:flush() return act("store.flush", self.name) end
