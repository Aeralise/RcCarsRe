-- A minimal 3D menu: an example mod for the RcCarsRe Lua scripting (docs/modding/LUA_SCRIPTING.en.md 6e), API 1.27,
-- Preview, off by default (RcCarsRe.ini [Modern] Menu3d=1 by hand). The game's Beach_1 level behind the menus, the player's car on a turntable, a camera
-- for the main menu and the Quick race, and a page menu of two pages. RcCarsRe.exe (API 1.25) has no rc.menu3d:
-- there the script does nothing and the menu stays the game's own. The full example is the extension mod's
-- scripts/lib/menu3d.lua.
if not rc.menu3d then return end

local CAR = {-9.0, -0.12, -55.3}            -- by Beach_1's start line

local function scene()
  rc.menu3d{
    level = "Beach_1",
    sky = {color = 0x5a82b4},
    car = {pos = CAR, yaw = 200, spin = 25, hidePreview = true},
    lights = {{pos = {CAR[1] + 0.8, 0.6, CAR[3] + 0.6}, color = 0xffb060, intensity = 2.0, range = 3.0}},
    cameras = {
      main = {pos = {-7.6, 0.55, -53.6}, target = {-9.6, 0.25, -55.6}, fov = 50},
      race = {pos = {-10.4, 0.45, -53.9}, target = {-8.6, 0.1, -55.6}, fov = 45},
      quickrace = {pos = {-10.6, 0.45, -56.2}, target = {-9.0, 0.05, -55.2}, fov = 40, via = {-10.5, 1.4, -53.0}},
    },
    ui = {background = 0, frame = 0},
    menu = {pages = {
      main = {items = {
        {text = "Race", page = "race"},
        {text = {en = "Options", hu = "Beállítások"}, action = "options"},
        {text = {en = "Exit", hu = "Kilépés"}, action = "exit"},
      }},
      race = {title = "Race", items = {
        {text = "Quick race", action = "quickrace"},
        {text = "Garage", action = "garage"},
        {text = "Say hello", fn = function() rc.log("hello from the menu") end},
        {text = "Back", action = "back"},
      }},
    }},
  }
end

scene()
function onReload() scene() end                -- (hot reload with the state kept: the scene again)
