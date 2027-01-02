# Car Profile Recorder

A standalone Lua mod that records every active racer in the current Quick Race, Ghost Race or network race.

- **F5** starts a fresh take, clears the previous take held by this recorder API, and immediately captures every car's current pose as frame zero.
- **F6** stops the current take and saves one `.dat` file per participant.
- A small HUD shows recording state, elapsed duration, participant count and total sampled frames.

The files are written to `Saves/Mods` beside the game, using the original `CarProfiles` / `GhostRecords` `.dat` container. File names contain the recording start timestamp (captured on F5), track name, driver's name and car model, for example:

`Saves/Mods/take_2027-01-02_13-45-22_Beach_1_Player_Car1.dat`

Spaces in names become underscores and characters forbidden in file names are replaced. If two racers would produce the same name, a numeric suffix (`_02`, `_03`, ...) keeps their recordings separate. Each save result entry includes the file path, driver name, track name, car model, racer slot, frame count and duration. To use a take as an AI or player CarProfile, copy it into the target mod's CarProfiles folder and rename it to the path referenced by the track's `aiLayouts.ini` (`PlayerPath`, `AI<n>Path`, and optional `_2.dat` / `_3.dat`).

For reusable CarProfiles, press F5 before GO (during the countdown) so frame zero contains the actual starting position and orientation. The recorder can also be started later, but then frame zero is the cars' positions at the moment recording begins.

The recorder does not decide which keyboard keys a mod should use and does not alter game HUD; it demonstrates how a Lua script can use `rc.recording` and draw its own status display. The API keeps a take until the next `racersSetup` (the start of another race), so save it on the results screen before starting a new race.
