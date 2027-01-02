-- Reverse is an ordinary lap race with the physical checkpoint order reversed.
-- The mode keeps the game's normal AI layouts, but every CarProfiles path is read
-- from this mod's private CarProfiles/Reverse folder.
function onLoad()
  rc.registerMode{
    id = "reverse",
    name = {en = "Reverse", hu = "Fordított", ru = "Реверс", pl = "Rewers"},
    description = {
      en = "Race the track in the opposite direction.",
      hu = "Verseny a pályán az ellenkező irányban.",
      ru = "Гонка по трассе в обратном направлении.",
      pl = "Wyścig po trasie w przeciwnym kierunku."
    },
    minCars = 1,
    maxCars = 6,
    checkpoints = true,
    laps = true,
    ai = "race",
    checkpointOrder = "reverse",
    carProfiles = "CarProfiles/Reverse"
  }
end
