-- Copy zz_pagetest to Mods and enable it. Open "Route" from Main menu or Championship.
-- This is a UI exercise, not a simulator. All changes to the route stay in this script.
if not rc.registerPage then return end

local title = {en = "Route", hu = "Útvonal", ru = "Маршрут", pl = "Trasa"}
local sample = {en = "100% ready %s %n", hu = "Árvíztűrő 100% %s %n",
                ru = "Готово 100% %s %n", pl = "Żółć 100% %s %n"}
local cars = {"Overkill", "Buggy", "Warhammer"}
local selected, hits, car, count = 1, 3, 1, 100
local changes, selections = 0, 0

local function rows()
  local data = {}
  for i = 1, count do
    data[i] = {cells = {"Step " .. i, cars[car], tostring(hits), tostring(100 - i * hits)},
               color = i * hits > 100 and 0xff6060 or 0xffffff}
  end
  return data
end

local function summary()
  local c = rc.career()
  local profile = c and (c.name .. "   $" .. c.cash .. "   Points " .. c.points) or "No profile"
  rc.updatePage("route", "summary", {text = profile .. "   Row " .. selected})
end

local function refresh(row)
  if row then selected = row end
  rc.updatePage("route", "steps", {rows = rows(), selected = row})
  rc.updatePage("route", "add", {disabled = count == 100})
  rc.updatePage("route", "remove", {disabled = count == 1})
  summary()
end

local function ask()
  rc.messageBox{text = sample, yes = "Yes", no = "No", onAnswer = function(yes)
    rc.log("Answer " .. tostring(yes))
    if yes then rc.messageBox{text = "Accepted 100%"} end
  end}
end

rc.registerPage{
  id = "detail", title = title,
  items = {{type = "text", id = "line", text = sample}, {type = "text", id = "row", text = ""}},
  buttons = {{id = "ask", text = "Question"}, {id = "close", text = "Close"}},
  onPress = function(id)
    if id == "ask" then ask() else rc.closePage() end
  end,
  onBack = function() rc.log("Back to route") end,
}

rc.registerPage{
  id = "route", title = title,
  items = {
    {type = "text", id = "summary", text = ""},
    {type = "list", id = "steps", selected = selected, rows = rows(),
     columns = {{text = title, width = 0.25}, {text = "Car", width = 0.35},
                {text = "Hits", width = 0.15, align = "right"},
                {text = "Cash", width = 0.25, align = "right"}}},
    {type = "choice", id = "car", text = "Car", values = cars, value = car},
    {type = "slider", id = "hits", text = "Hits", min = 0, max = 25, step = 1, value = hits},
    {type = "text", id = "sample", text = sample},
  },
  buttons = {{id = "detail", text = "Details"}, {id = "ask", text = "Question"},
             {id = "first", text = "First"}, {id = "last", text = "Last"},
             {id = "remove", text = "Remove"}, {id = "add", text = "Add", disabled = true},
             {id = "reset", text = "Reset"}, {id = "close", text = "Close"}},
  onPress = function(id)
    if id == "steps" or id == "detail" then
      rc.updatePage("detail", "row", {text = "Step " .. selected .. "   " .. cars[car] .. "   Hits " .. hits})
      rc.openPage("detail")
    elseif id == "ask" then ask()
    elseif id == "first" then refresh(1)
    elseif id == "last" then refresh(count)
    elseif id == "remove" then
      count = count - 1
      refresh(math.min(count, selected))
    elseif id == "add" then
      count = count + 1
      refresh(count)
    elseif id == "reset" then
      count, car, hits = 100, 1, 3
      rc.updatePage("route", "car", {value = car})
      rc.updatePage("route", "hits", {value = hits})
      refresh(1)
    elseif id == "close" then rc.closePage() end
  end,
  onChange = function(id, value)
    if id == "car" then car = value else hits = value end
    changes = changes + 1
    rc.log("Change " .. changes .. " " .. id .. "=" .. value)
    refresh()  -- replace every row without moving the selection or the scrollbar
  end,
  onSelect = function(id, row)
    selected, selections = row, selections + 1
    rc.log("Selection " .. selections .. " row=" .. row)
    summary()
  end,
}

function onCareer() summary() end
local function open()
  summary()
  rc.openPage("route")
end
rc.registerMenu{id = "route", name = title, onSelect = open}
rc.registerMenu{id = "route", name = title, screen = "championship", onSelect = open}
