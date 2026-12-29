#pragma once
// Which DLL the game's main thread is busy in. About 10 looks a second while you play, more while a frame hangs.

#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace DllTime
{
	struct Use
	{
		std::string   dll, mod;
		bool          game = false;   // SkyrimSE.exe itself
		std::uint64_t own = 0;        // looks in which its own code was running
		std::uint64_t calls = 0;      // (4) looks in which Windows or the graphics driver was busy on its behalf
		std::uint64_t waiting = 0;    // looks in which it had the thread wait (sleep, lock, disk, graphics card)
		std::uint64_t through = 0;    // looks in which it was anywhere in the call chain
		std::uint64_t stutters = 0;   // stutters in which it was the busiest
		double        stutterMs = 0;  // time in stutters, shared out by the looks taken
		double        otherMs = 0;    // (10) CPU time on the game's other threads while its code ran there
	};

	struct Hitch
	{
		std::string time, dll, mod;
		double      ms = 0;
		double      share = 0;        // of the looks in this stutter
		bool        waiting = false;
		bool        menu = false;     // a menu that pauses the game was open
		std::uint32_t frame = 0;      // (11) the game's frame number of the stutter (to match NPC loads to it)
		std::string chain;            // (11) the mod DLL most often anywhere in the call chain during it (not the game)
		double      chainShare = 0;   // (11) of the looks in this stutter
	};

	struct Data
	{
		std::vector<Use>   uses;      // most own work first
		std::vector<Hitch> hitches;   // longest first
		std::uint64_t      looks = 0;
		double             secs = 0, frameMs = 0, stoppedUs = 0, stoppedMaxUs = 0;
		std::uint64_t      stutters = 0, frozen = 0;
		double             otherSecs = 0;  // (10) play time the other threads were watched
		double             otherMs = 0;    // (10) CPU time of all other threads in that time, DLL or not
	};

	bool Start();      // call it on the game's main thread
	bool Running();
	bool IsOn();
	void SetOn(bool a_on);
	void SetPlaying(bool a_playing);  // false: main menu, loading screen
	bool Playing();                   // (11)
	void Restart();
	Data Get();        // finds mod names: never on a game thread
}
