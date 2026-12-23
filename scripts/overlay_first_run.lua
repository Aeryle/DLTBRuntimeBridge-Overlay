-- SPDX-License-Identifier: MIT
-- @name DLTBRuntimeBridge-Overlay first run
-- @description Draws test marks on the HUD, the map and the stash, and logs what the extension can see. Needs DLTBRuntimeBridge-Overlay.
-- @param map_anchor string default="map" label="Map anchor (map or map_screen)"
-- first_run.lua
-- A check of DLTBRuntimeBridge-Overlay in the running game. Run it once before writing anything on top of it.
--
-- What you should see:
--   on the HUD, left side: one line of white text, "DLTBRuntimeBridge-Overlay <version>", with a counter that ticks
--   on the map:            a small magenta square on the top right corner of every icon the game draws,
--                          staying there while you pan, zoom and tilt; and a cyan square with "YOU" under it
--                          on your own position
--   in the stash:          a line of text in the top left corner saying how many kinds of item it holds
--
-- What it tells you, and what to send along if something is off: everything below is also written to
-- DLTBRuntimeBridge.log (Crane logs through the Bridge: the lines marked DLTBRuntimeCrane), each time it changes.

if not (ext and ext.available()) then
  bridge.log("first_run: DLTBRuntimeBridge-Overlay is not loaded (is DLTBRuntimeBridge-Overlay.asi next to the Bridge?)")
  return
end

-- "map" draws inside the game's icon layer; "map_screen" draws over the map screen with a fitted projection.
-- If the squares are missing or misplaced with one, try the other.
local MAP_ANCHOR = (params and params.map_anchor) or "map"

local function say(text) bridge.log("first_run: " .. text) end

local info = overlay.info() or {}
say(string.format("version %s, overlay %s%s, gui %s, reflection %s, bridge %s, missing exports %s", tostring(info.version),
                  tostring(info.overlay), info.overlay_reason and (" (" .. tostring(info.overlay_reason) .. ")") or "", tostring(info.gui),
                  tostring(info.reflection), tostring(info.bridge), tostring(info.missing_exports)))

local hud = overlay.layer("hud")
local map = overlay.layer(MAP_ANCHOR)
local stash = overlay.layer("stash")
if not (hud and map and stash) then say("no overlay layers: " .. tostring(info.overlay_reason)) return end

local banner = hud:text{ space = "normalized", x = 0.015, y = 0.28, text = "DLTBRuntimeBridge-Overlay", font_size = 16, color = "#ffffff" }
local stash_line = stash:text{ space = "normalized", x = 0.02, y = 0.03, text = "", font_size = 16, color = "#ffffff" }
-- the game draws its icons over anything of ours at the same spot, so the test squares sit on a corner
-- of each icon (an icon is 40 units wide) rather than under its middle
local BADGE = { image = "white", x = 17, y = -17, w = 8, h = 8, align = "center", valign = "middle", color = "#ff00ff" }
local me, me_label
local function mark_player()
  me = map:image{ world = { 0, 0, 0 }, image = "white", w = 10, h = 10, align = "center", valign = "middle", color = "#00e5ff", visible = false }
  me_label = map:text{ world = { 0, 0, 0 }, text = "YOU", y = 9, font_size = 14, align = "center", valign = "top", color = "#00e5ff", visible = false }
end
mark_player()

local last = {}
local function changed(key, text)
  if last[key] ~= text then last[key] = text say(text) end
end

local ticks, squares = 0, 0
local draws = {}
ext.every(1.0, function()
  ticks = ticks + 1
  hud:set(banner, { text = string.format("DLTBRuntimeBridge-Overlay %s   %d", tostring(info.version), ticks) })

  -- which screens are open, and whether the game is drawing our layers on them
  local parts = {}
  for _, anchor in ipairs(overlay.anchors() or {}) do
    if anchor.open then
      local before = draws[anchor.name]
      draws[anchor.name] = anchor.draw_calls
      local state = "found, but the component did not attach"
      if anchor.drawing then state = (before and anchor.draw_calls > before) and "being drawn" or "attached, waiting for a draw call" end
      if anchor.effect ~= "" then state = state .. ", effect " .. anchor.effect .. "/" .. anchor.text_effect end
      parts[#parts + 1] = anchor.name .. " (" .. state .. ")"
    else
      draws[anchor.name] = nil
    end
  end
  changed("anchors", "screens: " .. (#parts > 0 and table.concat(parts, ", ") or "none open"))

  -- the map: one square per game icon, placed by world position, so it must land on the icon
  local state = game.map.state()
  if state then
    changed("map", string.format("map open=%s ready=%s fitted=%s icons=%d error=%.2f screen_ready=%s screen_error=%.2f icon_scale=%.3f",
                                 tostring(state.open), tostring(state.ready), tostring(state.fitted), state.icons or 0, state.error or 0,
                                 tostring(state.screen_ready), state.screen_error or 0, state.icon_scale_x or 0))
  end
  local icons = state and state.open and game.map.icons() or nil
  if icons and #icons ~= squares then
    map:clear()
    mark_player()
    local list = {}
    for _, icon in ipairs(icons) do
      if icon.world and #list < 400 then
        list[#list + 1] = { world = icon.world, image = BADGE.image, x = BADGE.x, y = BADGE.y, w = BADGE.w, h = BADGE.h,
                            align = BADGE.align, valign = BADGE.valign, color = BADGE.color }
      end
    end
    local made, why = map:add_many("image", list)
    squares = #icons
    changed("squares", string.format("map icons: %d read, %d square(s) placed%s", #icons, made and #made or 0, made and "" or (" (" .. tostring(why) .. ")")))
    if icons[1] then
      changed("icon", string.format("first icon: %s at world %.1f, %.1f, %.1f", tostring(icons[1].m_FullTypeName), icons[1].world and icons[1].world.x or 0,
                                    icons[1].world and icons[1].world.y or 0, icons[1].world and icons[1].world.z or 0))
    end
  end
  local where = game.world.position()
  if where then
    map:set(me, { world = { where.x, where.y, where.z }, visible = true })
    map:set(me_label, { world = { where.x, where.y, where.z }, visible = true })
  end

  -- the stash, while it is open
  local items, why = game.stash()
  if items then
    stash:set(stash_line, { text = #items .. " kinds of item in the stash" })
    changed("stash", string.format("stash: %d row(s)%s", #items, items[1] and (", first: " .. tostring(items[1].name) .. " x" .. tostring(items[1].count)) or ""))
  elseif why then
    changed("stash", "stash: " .. tostring(why))
  end

  -- the world around the player
  if not last.world then
    local boxes, matched = game.world.find("Container", 60, 32)
    if boxes and boxes[1] then
      changed("world", string.format("world: %s container(s) within 60 m; the nearest has m_State = %s", tostring(matched),
                                     tostring(game.world.read(boxes[1].handle, "m_State", "int"))))
    elseif not boxes then
      changed("world_error", "world.find: " .. tostring(matched))
    end
  end
end)
