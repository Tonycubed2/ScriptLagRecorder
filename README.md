# Script Lag Recorder

Finds the scripts that slow Skyrim's script engine down, names the mod each one is from and says why.

- Records while you play. It only reads; it changes nothing in the script engine or your save.
- F1 menu (SKSE Menu Framework) > Script Lag Recorder > Script load:
  - the heaviest scripts right now, with their mod and the reason
  - **Make a report**: a full report in plain words, shown on the page and saved as a text file
  - **Start over**: forget the counts, for a clean test
  - Record while I play: on/off
- Files: `Documents\My Games\Skyrim Special Edition\SKSE\ScriptLagRecorder` (the newest 20 recordings are kept)

Needs SKSE and Address Library. SKSE Menu Framework is needed for the page; without it a report is still saved every minute.
It does not record when Open Papyrus is installed, because that replaces the script engine.

The reasons and fixes are worked out from the numbers. The scripts themselves are not read.
Mod names are the mod's folder in Mod Organizer 2. With Vortex or a manual install, scripts loose in Data show as "Data folder".

Build: Visual Studio 2022, CommonLibSSE-NG in `C:\dllmaker\CommonLibSSE-NG`, preset `vs2022-windows`.
