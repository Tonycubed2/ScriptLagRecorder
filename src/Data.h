#pragma once
// What the recorder has counted, shared between Main.cpp (counts), Report.cpp (text) and Page.cpp (F1 menu).

#include <filesystem>
#include <map>
#include <set>

#include "DllTime.h"
#include "Lang.h"
#include "NpcLoad.h"

inline constexpr int kVersion = 12;
inline constexpr const char* kName = "Script and DLL Lag Recorder";

enum Kind : std::uint32_t { kStart, kTurn, kLocked, kOther, kSleep, kKinds };
enum Phase : std::uint32_t { kPlay, kLoad, kPhases };  // kLoad: a loading screen and the 45 seconds after it

constexpr std::size_t kMaxSelves = 300;

struct Total
{
	std::uint64_t              runs = 0;
	std::uint64_t              turns = 0;
	std::array<double, kKinds> ms{};
	double                     worstMs = 0.0;
	std::uint64_t              slowRuns = 0;
	double                     busySecs = 0.0;  // time in which at least one copy of it was always waiting
	std::set<std::string>      selves;          // the scripts it ran on, when it is inherited from another script

	void Add(const Total& a_other)
	{
		runs += a_other.runs;
		turns += a_other.turns;
		for (std::size_t i = 0; i < kKinds; ++i) ms[i] += a_other.ms[i];
		worstMs = (std::max)(worstMs, a_other.worstMs);
		slowRuns += a_other.slowRuns;
		busySecs += a_other.busySecs;
		selves.insert(a_other.selves.begin(), a_other.selves.end());
	}
};

using Totals = std::unordered_map<std::string, Total>;

struct Slow
{
	std::string time, script;
	double      ms = 0.0;
	Phase       phase = kPlay;
};

struct Snapshot
{
	std::array<Totals, kPhases> totals;
	std::array<double, kPhases> secs{};       // time recorded
	std::array<double, kPhases> longLine{};   // of that, time with more than 40 scripts waiting
	std::array<double, kPhases> waiting{};    // scripts waiting, added up over time (divide by secs for the average)
	std::array<std::uint32_t, kPhases> most{};
	std::vector<Slow>           slowest;      // the longest waits, longest first
	std::string                 started;
};

struct DllRow
{
	std::string dll, mod;
	double      own = 0.0, calls = 0.0, ms = 0.0, waiting = 0.0, through = 0.0;  // share of the looks in percent; ms of every frame
	double      other = 0.0;  // (10) CPU on the game's other threads, in percent of one CPU core
	std::uint64_t stutters = 0;
	bool          game = false;  // SkyrimSE.exe itself
};

struct Row
{
	std::string script, mod, cause;
	double      share = 0.0, perMinute = 0.0, worstSecs = 0.0;
};

inline double Held(const std::array<double, kKinds>& a_ms) { return a_ms[kStart] + a_ms[kTurn] + a_ms[kLocked] + a_ms[kOther]; }

namespace Report
{
	std::string         Text(const Snapshot& a_data, const DllTime::Data& a_dlls, const NpcLoad::Data& a_npcs, const std::string& a_now, const std::string& a_gameVersion, bool a_scripts);
	// (11) the stutters' frame numbers and lengths, to match NPC loads to them
	std::vector<std::pair<std::uint32_t, double>> Stutters(const DllTime::Data& a_dlls);
	// (11) "SPID" for po3_SpellPerkItemDistributor.dll, else the DLL's name; "the mods' hooks" when none
	std::string HookName(const NpcLoad::Data& a_npcs);
	std::vector<DllRow> DllRows(const DllTime::Data& a_dlls, std::size_t a_count);
	std::vector<Row> Rows(const Snapshot& a_data, std::size_t a_count);
}

namespace ModNames
{
	// the mod a script comes from; reads the disk the first time, so never call it from the game's own threads
	std::string Of(const std::string& a_script);
	std::string OfDll(void* a_module, const std::string& a_name);
}

namespace Recorder
{
	enum class Status { kRecording, kOff, kOpenPapyrus, kFailed };

	Status                GetStatus();
	void                  SetOn(bool a_on);
	void                  SetDllsOn(bool a_on);
	void                  SetLanguage(const std::string& a_code);  // (5) switches and saves it in the INI
	void                  AskReport();
	void                  AskRestart();
	bool                  Working();  // a report is being made
	std::string           LastReport(std::string& a_path);
	std::vector<Row>      LiveRows(double& a_playMinutes, double& a_longLinePct);
	std::vector<DllRow>   LiveDlls(DllTime::Data& a_sums);
	NpcLoad::Data         LiveNpcs();  // (11)
	void                  PageShown();
	std::filesystem::path Folder();
}

namespace Page
{
	void Register();
}
