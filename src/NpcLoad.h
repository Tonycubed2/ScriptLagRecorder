#pragma once
// (11) NPCs loading in: the time spent in the two steps of loading an NPC that distributor mods hook.
//
// SPID (Spell Perk Item Distributor) hands out its spells, perks, keywords, items and outfits inside the game's
// Character::ShouldBackgroundClone (vtable 0x6D), the first step when an NPC's 3D is about to load, and puts on its
// distributed outfits inside Character::Load3D (vtable 0x6A). Both run on the main thread, or on one of the game's loader
// threads when the NPC is loaded in the background (QueuedCharacter task). A stack look can miss this: the work is short
// and the innermost code is mostly the game's own (adding items, loading the armour models), so it was charged to
// SkyrimSE.exe.
//
// How: the two vtable slots are wrapped after every mod has put its hooks there (at "data loaded"), so the time of the
// whole chain of hooks plus the game's own function is measured for every NPC. On AE the game's own function is timed by
// itself too (a jump at its start, only when its first bytes are the known ones), so the hooks' share is
// the chain minus the game's part. Nothing is changed: every call goes on to the same functions as before.

#include <cstdint>
#include <string>
#include <vector>

namespace NpcLoad
{
	struct Step
	{
		std::string   name;           // "ShouldBackgroundClone"
		std::string   hookedBy;       // the DLL whose code was in the slot (outermost hook), empty: no mod hooks it
		std::string   hookedAfter;    // a DLL that hooked the slot after this mod (its time is not counted)
		bool          gameTimed = false;  // the game's own part is timed apart
		std::uint64_t calls = 0, mainCalls = 0;
		double        hookMsMain = 0, hookMsOther = 0;  // mods' hooks
		double        gameMsMain = 0, gameMsOther = 0;  // the game's own function
		double        worstMs = 0;     // one NPC, hooks only
		std::string   worstNpc;
	};

	struct Frame
	{
		std::uint32_t            frame = 0;
		std::string              time;
		std::uint32_t            npcs = 0;
		double                   hookMain = 0, gameMain = 0, hookOther = 0, gameOther = 0;
		int                      keywords = 0, perks = 0, spells = 0;  // added to the NPCs' base forms by the hooks
		bool                     loading = false;                      // during a loading screen
		double                   stutterMs = 0;                        // a recorded stutter on this frame
		std::vector<std::string> names;
	};

	struct Data
	{
		bool               installed = false;
		std::vector<Step>  steps;
		std::vector<Frame> frames;      // most main-thread time first
		std::uint64_t      npcs = 0;    // NPC loads seen (first step)
		std::uint64_t      kept = 0;    // of those, still in memory for the frame list
		int                keywords = 0, perks = 0, spells = 0;
		double             hookMain = 0, hookOther = 0, gameMain = 0, gameOther = 0;
	};

	void Install();        // at "data loaded", after the other mods' hooks
	void Restart();
	Data Get(const std::vector<std::pair<std::uint32_t, double>>& a_stutters);  // frame, ms; never on a game thread
}
