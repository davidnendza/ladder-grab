# Ladder Grab

Walk forward into a ladder and your character grabs it. You no longer have to point at a rung and press interact.

An SWML mod (Stormworks Mod Loader) for Stormworks.

## Install

Easiest: install Ladder Grab from the **Community** tab of the SWML launcher, then start the game through SWML.

Or download `ladder_grab-<version>.zip` from the [releases](https://github.com/davidnendza/ladder-grab/releases).
In the SWML window click **Add Mods...** and pick the zip, then start the game through SWML. The Ladder Grab line
in the SWML window should read "OK - walk forward into a ladder to grab it".

Your PC only. Tested in single player and as a player on a dedicated server (0.2.0). In multiplayer the game sends its
own normal grab request, so nobody else needs the mod.

## How it works

- Hold forward and walk into a ladder: vehicle ladders and the map's ladders both work.
- It presses the game's own interact for you, so the game does all its usual checks. Carrying someone or holding an
  item (a rope, say) doesn't stop it, same as a normal grab.
- After you come off a ladder (at the top, by jumping or letting go), it won't grab again until you let go of
  forward, so reaching the top doesn't pull you straight back on.
- Nothing happens while chat is open, so typing a W in chat doesn't grab the ladder you're looking at.
- It only grabs a vehicle ladder from its climbing side. The game shows a ladder's prompt through walls, so from
  inside a hull with a ladder on the outside it would otherwise pull you through the hull.

## Settings

Change these in the SWML launcher's settings panel (it checks the values for you), or in `settings.default.ini`, section `[ladder]`:

- `forward`: your forward key, default `w`.
- `cooldown_ms`: the gap between grab attempts, 100 to 5000, default 500.

## Game updates

Made on Stormworks v1.15.33, the 2026-12-16 update (build PE `0x6b21ad68`). Since version 0.2.0 it finds the game
addresses it needs at run time, so it keeps working after a game update unless the code it relies on changed. (Before
0.2.0: v1.15.32 needs version 0.1.8; v1.15.28 and v1.15.29 need version 0.1.6; older builds need version 0.1.3.) At
start it checks the game code it relies on and switches itself off ("Off: ..." in the SWML window) if any of it has
changed or can't be found. It never runs on code it doesn't recognise.

## Changelog

- 0.2.1: the mod no longer asks Windows for the game's module handle (GetModuleHandle) when it starts its address
  search; it uses the SWML SDK's game_base() instead, which SWML's publishing checks require. Its log now
  prints the vtable addresses it finds as they are, instead of as offsets from the game exe. Nothing else changed.
- 0.2.0: game addresses are now found at run time, so the mod keeps working after a game update unless the code it
  relies on changed.
- 0.2.0: works as a player in multiplayer. Older versions did nothing there: a joined player's game reads input
  through a second event pump that the mod didn't hook.

## Building from source

- `src/ladder.cpp`: the mod (C++, built against the [SWML](https://github.com/kiVts/swml) SDK 4.9.1 or later).
- `build.bat`: set `SWML_SDK_DIR` to the SDK folder and `VCVARS` to your `vcvars64.bat`; needs CMake and Ninja.
- `tools/package.py`: builds the release zip in `dist/` (`--install` also installs it locally).

## Something wrong?

Its log is `ladder_grab.log` in `%LOCALAPPDATA%\swml\logs\mods`, or use **Open logs** in the SWML window.

## Licence

MIT. See [LICENSE](LICENSE).
