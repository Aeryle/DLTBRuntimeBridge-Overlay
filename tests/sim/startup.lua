-- The simulation's script: exercises the Lua library against the real modules, with no game.
local checks, failed = 0, 0
local function check(condition, what)
  checks = checks + 1
  if not condition then
    failed = failed + 1
    bridge.log("SIM CHECK FAILED: " .. tostring(what))
  end
end

check(type(ext) == "table" and ext.available(), "ext available")
check(type(overlay) == "table" and type(game) == "table" and type(store) == "table", "library globals")
local info = game.info()
check(info and info.version ~= nil, "info")
check(info and info.layers == 0, "nothing left over from a previous load: " .. tostring(info and info.layers))
bridge.log("info: overlay=" .. tostring(info and info.overlay) .. " gui=" .. tostring(info and info.gui) ..
  " reflection=" .. tostring(info and info.reflection) .. " missing=" .. tostring(info and info.missing_exports))
check(info and info.overlay == true and info.reflection == true and info.missing_exports == 0, "engine bound")

-- overlay scene
local layer, why = overlay.layer("map", { order = 5, opacity = 0.9 })
check(layer ~= nil, "layer: " .. tostring(why))
local id = layer:marker{ world = { 100, 0, -200 }, image = "white", text = "Loot", color = "#ff8800", size = { 24, 24 } }
check(type(id) == "number", "marker")
local got = layer:get(id)
check(got and got.kind == "marker" and got.text == "Loot", "get")
check(layer:set(id, { text = "Done", visible = false }), "set")
got = layer:get(id)
check(got and got.text == "Done" and got.visible == false, "set applied")
local bad, err = layer:marker{ nonsense = 1 }
check(bad == nil and type(err) == "string", "unknown key rejected: " .. tostring(err))
check(layer:count() == 1, "a failed add leaves nothing behind")
local many = {}
for i = 1, 500 do many[i] = { world = { i, 0, i * 2 }, image = "white", w = 8, h = 8 } end
local ids = layer:add_many("marker", many)
check(type(ids) == "table" and #ids == 500, "add_many")
check(layer:count() == 501, "count")
check(layer:remove(id), "remove")
check(layer:count() == 500, "count after remove")
local empty = layer:add_many("marker", {})
check(type(empty) == "table" and #empty == 0, "add_many of nothing")
local hud = overlay.layer("hud")
check(hud and hud:text{ x = 20, y = 20, text = "tracker", font_size = 18 }, "hud text")
local anchors = overlay.anchors()
check(type(anchors) == "table" and #anchors >= 7, "anchors")
check(overlay.define_anchor("mine", "MenuStash/list", "none"), "define anchor")
check(overlay.define_anchor("bad", "x", "sideways") == false, "bad projection refused")
check(overlay.project("map", { 0, 0, 0 }) == nil, "no projection without a map")
info = game.info()
check(info.layers == 2 and info.items == 501, "scene totals: " .. tostring(info.layers) .. " / " .. tostring(info.items))

-- game reading with no game: clean answers, no faults
check(game.context("MenuStash") == nil, "no context without a game")
local stash, stash_why = game.stash()
check(stash == nil and stash_why ~= nil, "stash closed: " .. tostring(stash_why))
local state = game.map.state()
check(type(state) == "table" and state.ready == false and state.rotation == -90, "map state")
check(game.map.configure{ rotation = -90, extents = { -1100, -1200, 1600, 1500 } }, "map configure")
check(game.map.configure{ extents = { 5, 5, 1, 1 } } == false, "bad extents refused")
local objects, matched = game.world.find("Container", 50)
check(type(objects) == "table" and #objects == 3 and matched == 3 and objects[1].handle == 1001 and objects[1].x == 120.5, "world find")
local two, more = game.world.find("Container", 50, 2)
check(type(two) == "table" and #two == 2 and more == 3, "world find, more than asked for")
check(game.world.read(1002, "m_State", "int") == 5, "world read")
local missing, missing_why = game.world.read(1002, "m_Nope", "int")
check(missing == nil and missing_why ~= nil, "world read of a missing field: " .. tostring(missing_why))
check(game.map.icons() == nil, "map icons while the map is closed")
check(overlay.define_anchor("sim_fx", "Nowhere/at_all", "none", "mapicon", "mapicon2"), "define an anchor with effects")
do
  local map_anchor, fx_anchor
  for _, a in ipairs(overlay.anchors() or {}) do
    if a.name == "map" then map_anchor = a elseif a.name == "sim_fx" then fx_anchor = a end
  end
  check(map_anchor and map_anchor.effect == "mapicon" and map_anchor.text_effect == "mapicon2", "the map anchor draws with the game's map effects")
  check(fx_anchor and fx_anchor.effect == "mapicon" and fx_anchor.text_effect == "mapicon2", "anchor effects are kept")
  local long_ok = overlay.define_anchor("sim_fx2", "Nowhere", "none", string.rep("x", 60))
  check(long_ok == false, "an effect name that is too long is refused")
end
local zone = game.world.zone()
check(zone and zone.tier == 2 and zone.generation == 1, "zone")
-- the direct search and the zone data, with the game's DLLs mapped but no level: a reason, and no fault
local scan, scan_why = game.world.scan({ "Container", "ItemSpawner" }, 100, { "m_State" })
check(scan == nil and scan_why == "world.scan: no level is loaded", "scan without a level: " .. tostring(scan_why))
scan, scan_why = game.world.scan({}, 100)
check(scan == nil and scan_why ~= nil, "scan of no class refused: " .. tostring(scan_why))
scan, scan_why = game.world.scan("Container", -1)
check(scan == nil and scan_why ~= nil, "scan radius refused: " .. tostring(scan_why))
check(game.world.scan_more(99, 0) == nil, "no scan to continue")
check(info.world_search == true and info.zone_progress == true, "world search and zone progress on: " .. tostring(info.zone_progress_reason))
local progress, progress_why = game.world.progress()
check(progress == nil and progress_why == "world.progress: no session is being played", "progress without a session: " .. tostring(progress_why))
local enemies, enemies_why = game.world.enemies(50)
check(enemies == nil and enemies_why == "world.enemies: no session is being played", "enemies without a session: " .. tostring(enemies_why))
local where = game.world.position()
check(where and where.x == 1 and where.z == 3, "position")
check(game.inventory() == nil, "inventory needs the Bridge's inventory table")
check(game.gui.find("MenuStash") == nil, "gui find without a game")

-- store
local s = store.open("sim_test")
check(s ~= nil, "store open")
s:clear()
check(s:set("loot/12_0_34", true) and s:set("n", 42) and s:set("f", 1.5) and s:set("name", "tab\there"), "store set")
check(s:get("loot/12_0_34") == true, "store get bool: " .. tostring(s:get("loot/12_0_34")))
check(s:get("n") == 42 and math.type(s:get("n")) == "integer", "store get int: " .. tostring(s:get("n")))
check(s:get("f") == 1.5, "store get number: " .. tostring(s:get("f")))
check(s:get("name") == "tab\there", "store get string: " .. tostring(s:get("name")))
check(s:get("missing", "dflt") == "dflt", "default")
check(s:set_many{ a = 1, b = "two" } and s:count() == 6, "set_many")
local keys = s:keys("loot/")
check(type(keys) == "table" and #keys == 1 and keys[1] == "loot/12_0_34", "keys by prefix")
local page = s:items("", 4, 0)
check(page and page.count == 4 and page.more == true, "items page 1")
local page2 = s:items("", 4, 4)
check(page2 and page2.count == 2 and page2.more == false, "items page 2")
local loot = s:items("loot/")
check(loot and loot.count == 1 and loot.items["loot/12_0_34"] == true, "items by prefix")
check(s:delete("n") and s:get("n") == nil, "delete")
check(s:flush(), "flush")
check(store.open("bad name!") == nil, "bad store name refused")

-- timers
local ticks = 0
local every = ext.every(0, function() ticks = ticks + 1 end)
ext.after(0.2, function()
  check(ticks > 2, "timer ticked " .. ticks)
  check(ext.cancel(every), "cancel")
  check(layer:count() == 500, "layer alive in a timer")
  bridge.log((failed == 0 and "SIM-RESULT PASS " or "SIM-RESULT FAIL ") .. checks .. " checks, " .. failed .. " failed")
end)
bridge.log("SIM loaded: " .. checks .. " checks so far, " .. failed .. " failed")
