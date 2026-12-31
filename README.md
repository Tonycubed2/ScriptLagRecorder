# Script and DLL Lag Recorder

Finds which of your mods slow Skyrim down, and says why in plain English.

- **Script lag** (things happen late): which scripts are held up, which mod they are from, why, and what usually fixes that.
- **DLL time** (longer frames): which SKSE plugin the game's main thread is busy in, and what was busy during stutters.
- **NPCs loading in** (11): the time SPID and other mods hooked into NPC loading take for every NPC, apart from the game's own model loading, matched to stutters.
- Records while you play. It changes nothing in your save or in the script engine.

F1 menu (SKSE Menu Framework) > Script and DLL Lag Recorder > Lag:

- the heaviest scripts and DLLs right now
- **Make a report**: a full report in plain words, shown on the page and saved as a text file
- **Start over**: forget the counts, for a clean test
- Record script lag / Record DLL time: on or off

Files: `Documents\My Games\Skyrim Special Edition\SKSE\ScriptLagRecorder` (the newest 20 recordings are kept).

Needs SKSE and Address Library. SKSE Menu Framework is needed for the page; without it a report is still saved every minute.
With Open Papyrus installed only DLL time is recorded, because Open Papyrus replaces the script engine.

## How DLL time works

About 10 times a second the main thread is stopped just long enough to copy its registers and stack, then runs on. The calls
are worked out from the copy. While a frame hangs the looks come faster, to see what caused the stutter. The numbers are
estimates and get better the longer you play. Other threads and the graphics card are not measured.

## How NPC loading is timed (version 11)

The two Character vtable slots SPID hooks (ShouldBackgroundClone 0x6D, Load3D 0x6A) are wrapped at "data loaded", after every
mod has put its hooks there, so the whole chain is timed for each NPC. On AE the game's own function is timed by itself too (a
jump at its start, only when its first bytes are the known ones), so the hooks' time is the chain minus the game's part.

## Good to know

The reasons and fixes come from fixed rules based on the numbers. The scripts themselves are not read.
Mod names are the mod's folder in Mod Organizer 2. With Vortex or a manual install, files loose in Data show as "Data folder".
SkyUI's own scripts always count as SkyUI. When another mod brings its own copy of them (MCM Recorder does), the name is "SkyUI mod menus (files from that mod)".
The percentages are shares of script waiting, not CPU or FPS.

## Build

Visual Studio 2022, CommonLibSSE-NG in `C:\dllmaker\CommonLibSSE-NG`, preset `vs2022-windows`. `test/` checks the thread sampling.

## Translations

- Russian (lang/ru.txt): subirs (Sergei_iz)
