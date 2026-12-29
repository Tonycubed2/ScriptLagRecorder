// Script and DLL Lag Recorder 6 (DLL time is in DllTime.cpp)
// 11: NPCs loading in (NpcLoad.cpp): the time of the two steps of loading an NPC that SPID and other distributor mods hook
//     (Character::ShouldBackgroundClone and Load3D), measured for every NPC, hooks apart from the game's own work, main
//     thread apart from the loader threads, matched to the stutters. Stutters also name the mod DLL found most often in
//     the call chain, since a hook that calls into the game shows the game as the innermost code.
// 10: the game's other threads too: exact CPU time per thread, charged to the DLL whose code runs there ("Other threads",
//     in percent of one CPU core). Before, a DLL working only on its own threads (an upscaler build) never showed up.
// 6: the DLL CSV file has the "Windows/driver for it" count too (windows_driver_looks); version 4 and 5 left it out.
// 5: translations. Every text the player sees can come from a language file, Data\SKSE\Plugins\ScriptLagRecorder\lang\<code>.txt
//    (same en/tr format as ReSaver Plus), chosen in the F1 menu or with Language= in the INI. See Lang.h.
// 4: "Work" is only a DLL's own code now. Time Windows or the graphics driver spends for it is a separate column
//    ("Windows/driver for it"). Before, a DLL hooking the frame's Present (RivaTuner's RTSSHooks64.dll, ENB) was charged
//    with the driver drawing the game's frame, which made RivaTuner look like it took ~18% of the frame.
// Records which Papyrus scripts are held up, and why. It only reads; it changes nothing in the script engine.
//
// How: the script engine sends a StatsEvent once at the end of each of its updates, after it has let go of its locks and
// before the frame's script slices run. This plugin listens to that event, so it looks at the stacks while no script runs.
// The list of stacks is read under the engine's own lock, because other threads can add stacks at any time.
//
// For every running script (stack) each update is counted as one of:
//   start  - created, has not begun yet
//   turn   - ready or waiting for a game call to be served (about one call per frame in the normal engine)
//   locked - waiting for another script to let go of an object
//   other  - out of script memory or told to retry
//   sleep  - a latent call such as Utility.Wait. That is on purpose and is not lag
//
// Files: Documents\My Games\Skyrim Special Edition\SKSE\ScriptLagRecorder

#include "Data.h"

#include <Windows.h>

SKSEPluginInfo(
	.Version = REL::Version{ kVersion, 0, 0, 0 },
	.Name = "ScriptLagRecorder"sv,
	.Author = "tonycubed2"sv,
	.StructCompatibility = SKSE::StructCompatibility::Independent,
	.RuntimeCompatibility = SKSE::VersionIndependence::AddressLibrary)

namespace
{
	using Clock = std::chrono::steady_clock;
	using VM = RE::BSScript::Internal::VirtualMachine;
	using State = RE::BSScript::Stack::State;

	constexpr std::size_t   kNameLen = 128;
	constexpr std::size_t   kManyStacks = 2000;   // above this only every 30th update is read in detail
	constexpr std::uint32_t kMaxDepth = 256;
	constexpr double        kSlowMs = 1000.0;
	constexpr double        kLongLine = 40.0;     // scripts waiting at once
	constexpr auto          kAfterLoad = std::chrono::seconds(45);

	struct Raw
	{
		const void*   ptr;
		std::uint32_t id;
		std::uint32_t state;
		bool          ok;
		bool          started;
		char          root[kNameLen];  // the function the stack began with (the event)
		char          top[kNameLen];   // the function it is in now
		char          self[kNameLen];  // the script of the object it runs on (differs from root when inherited)
	};

	struct Track
	{
		const void*                 ptr = nullptr;
		std::string                 root;
		std::string                 self;
		Phase                       phase = kPlay;
		std::array<double, kKinds>  ms{};
		std::uint32_t               turns = 0;
		std::uint64_t               seen = 0;
	};

	struct Interval
	{
		std::uint32_t                           samples = 0, over = 0, maxStacks = 0, maxQueued = 0, maxWaiting = 0;
		std::uint64_t                           stacks = 0, queued = 0;
		double                                  ms = 0.0;
		std::array<std::uint64_t, kKinds>       kinds{};
		std::unordered_map<std::string, double> held;
	};

	std::mutex                               g_lock;  // guards g_data, g_inside, g_timeline, g_slow
	Snapshot                                 g_data;
	std::atomic<bool>                        g_on{ true }, g_loading{ false }, g_wantReport{ false }, g_wantRestart{ false }, g_working{ false }, g_inGame{ false };
	std::atomic<std::int64_t>                g_loadEnded{ 0 };  // Clock ticks; 0: no loading screen yet
	std::atomic<Recorder::Status>            g_status{ Recorder::Status::kFailed };
	std::unordered_map<std::string, double>  g_inside;
	std::string                              g_timeline, g_slow;

	// used only by the event handler (never by two threads at once, see the try_lock there)
	std::mutex                               g_sampleLock;
	std::unordered_map<std::uint32_t, Track> g_tracks;
	std::vector<Raw>                         g_raw;
	std::uint64_t                            g_tick = 0;
	Clock::time_point                        g_last{};
	Clock::time_point                        g_intervalStart{};
	Interval                                 g_interval;
	std::atomic<std::uint64_t>               g_samples{ 0 }, g_readErrors{ 0 };

	void PutName(char* a_out, const RE::BSScript::IFunction* a_func)
	{
		const char* type = a_func->GetObjectTypeName().c_str();
		const char* name = a_func->GetName().c_str();
		std::size_t n = 0;
		for (const char* p = type ? type : "?"; *p && n < kNameLen - 2; ++p) a_out[n++] = *p;
		a_out[n++] = '.';
		for (const char* p = name ? name : "?"; *p && n < kNameLen - 1; ++p) a_out[n++] = *p;
		a_out[n] = 0;
	}

	// The type of the object a frame runs on. The variable is read as plain memory: its own accessor would take and drop
	// a reference, which must not happen from here. Layout: type word at 0 (an even pointer for objects), object at 8.
	void PutSelf(char* a_out, const RE::BSScript::StackFrame* a_frame)
	{
		const auto* words = reinterpret_cast<const std::uintptr_t*>(&a_frame->self);
		if (words[0] <= 15 || (words[0] & 1) != 0 || words[1] == 0) return;
		const auto* type = reinterpret_cast<const RE::BSScript::Object*>(words[1])->type.get();
		const char* name = type ? type->GetName() : nullptr;
		std::size_t n = 0;
		for (const char* p = name ? name : ""; *p && n < kNameLen - 1; ++p) a_out[n++] = *p;
		a_out[n] = 0;
	}

	// No C++ objects with destructors in here: structured exception handling needs that
	void ReadStack(const RE::BSScript::Stack* a_stack, bool a_names, Raw& a_out)
	{
		__try {
			a_out.state = a_stack->state.underlying();
			const RE::BSScript::StackFrame* top = a_stack->top;
			a_out.started = top != nullptr;
			if (top && a_names) {
				if (const auto* f = top->owningFunction.get()) PutName(a_out.top, f);
				const RE::BSScript::StackFrame* bottom = top;
				for (std::uint32_t i = 0; i < kMaxDepth && bottom->previousFrame; ++i) bottom = bottom->previousFrame;
				if (const auto* f = bottom->owningFunction.get()) PutName(a_out.root, f);
				PutSelf(a_out.self, bottom);
			}
			a_out.ok = true;
		} __except (EXCEPTION_EXECUTE_HANDLER) {
			a_out.ok = false;
		}
	}

	Kind KindOf(const Raw& a_raw)
	{
		switch (static_cast<State>(a_raw.state)) {
		case State::kWaitingOnLatentFunction:
			return kSleep;
		case State::kWaitingOnOtherStackForCall:
		case State::kWaitingOnOtherStackForReturn:
		case State::kWaitingOnOtherStackForReturnNoPop:
			return kLocked;
		case State::kRunning:
			return a_raw.started ? kTurn : kStart;
		default:
			return kOther;
		}
	}

	std::string Stamp(const char* a_format)
	{
		SYSTEMTIME t{};
		GetLocalTime(&t);
		char buf[64]{};
		std::snprintf(buf, sizeof(buf), a_format, t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond);
		return buf;
	}

	Phase PhaseNow(Clock::time_point a_now)
	{
		if (g_loading) return kLoad;
		const auto ended = g_loadEnded.load();
		return ended != 0 && a_now - Clock::time_point(Clock::duration(ended)) < kAfterLoad ? kLoad : kPlay;
	}

	bool SameScript(const std::string& a_root, const std::string& a_self)
	{
		return a_root.size() > a_self.size() && a_root[a_self.size()] == '.' && _strnicmp(a_root.c_str(), a_self.c_str(), a_self.size()) == 0;
	}

	// a stack is gone: add it to the totals (g_lock held)
	void Finish(const Track& a_track)
	{
		const std::string name = a_track.root.empty() ? "(never started)" : a_track.root;
		auto&             total = g_data.totals[a_track.phase][name];
		++total.runs;
		total.turns += a_track.turns;
		for (std::size_t i = 0; i < kKinds; ++i) total.ms[i] += a_track.ms[i];
		if (!a_track.self.empty() && total.selves.size() < kMaxSelves && !SameScript(name, a_track.self)) total.selves.insert(a_track.self);
		const double held = Held(a_track.ms);
		total.worstMs = (std::max)(total.worstMs, held);
		if (held >= kSlowMs) {
			++total.slowRuns;
			g_slow += std::format("{},{},{:.0f},{:.0f},{:.0f},{:.0f},{:.0f},{:.0f},{}\n", Stamp("%04d-%02d-%02d %02d:%02d:%02d"), name, held,
				a_track.ms[kStart], a_track.ms[kTurn], a_track.ms[kLocked], a_track.ms[kOther], a_track.ms[kSleep], a_track.turns);
			auto& list = g_data.slowest;
			if (list.size() < 40 || held > list.back().ms) {
				const auto at = std::ranges::upper_bound(list, held, std::greater<>{}, &Slow::ms);
				list.insert(at, Slow{ Stamp("%04d-%02d-%02d %02d:%02d:%02d").substr(11), name, held, a_track.phase });
				if (list.size() > 40) list.pop_back();
			}
		}
	}

	void CloseInterval(Clock::time_point a_now)
	{
		const double secs = std::chrono::duration<double>(a_now - g_intervalStart).count();
		const auto   n = static_cast<double>((std::max)(1u, g_interval.samples));

		std::vector<std::pair<std::string, double>> held(g_interval.held.begin(), g_interval.held.end());
		std::ranges::sort(held, [](const auto& a, const auto& b) { return a.second > b.second; });
		std::string top;
		for (std::size_t i = 0; i < held.size() && i < 5; ++i) top += std::format("{}{}={:.0f}ms", i ? " | " : "", held[i].first, held[i].second);

		const auto line = std::format("{},{:.1f},{},{:.1f},{},{:.1f},{},{:.1f},{:.1f},{:.1f},{:.1f},{:.1f},{:.0f},\"{}\"\n",
			Stamp("%04d-%02d-%02d %02d:%02d:%02d"), secs, g_interval.samples, g_interval.stacks / n, g_interval.maxStacks, g_interval.queued / n,
			g_interval.maxQueued, g_interval.kinds[kStart] / n, g_interval.kinds[kTurn] / n, g_interval.kinds[kLocked] / n, g_interval.kinds[kOther] / n,
			g_interval.kinds[kSleep] / n, 100.0 * g_interval.over / n, top);
		{
			std::scoped_lock l(g_lock);
			g_timeline += line;
			const auto   phase = PhaseNow(a_now);
			const double line40 = (g_interval.kinds[kStart] + g_interval.kinds[kTurn] + g_interval.kinds[kLocked] + g_interval.kinds[kOther]) / n;
			const double real = (std::min)(secs, g_interval.ms / 1000.0);
			g_data.secs[phase] += real;
			g_data.waiting[phase] += line40 * real;
			if (line40 > kLongLine) g_data.longLine[phase] += real;
			g_data.most[phase] = (std::max)(g_data.most[phase], g_interval.maxWaiting);
			for (const auto& [name, ms] : g_interval.held) {
				if (ms >= g_interval.ms * 0.9) g_data.totals[phase][name].busySecs += real;
			}
		}
		g_interval = {};
		g_intervalStart = a_now;
	}

	void Sample(const RE::BSScript::StatsEvent& a_event, VM* a_vm)
	{
		const auto now = Clock::now();
		++g_tick;
		if (g_last == Clock::time_point{}) {
			g_last = g_intervalStart = now;
		}
		if (a_event.runningStacksCount > kManyStacks && g_tick % 30 != 0) return;

		// time since the last reading; a loading screen or a pause counts as a quarter second at most
		const double dt = (std::min)(std::chrono::duration<double, std::milli>(now - g_last).count(), 250.0);
		g_last = now;

		g_raw.clear();
		{
			RE::BSSpinLockGuard guard(a_vm->runningStacksLock);
			const std::size_t   count = a_vm->allRunningStacks.size();
			if (count > kManyStacks) {
				// a flood (the main menu start-up for example): the counts are enough
				g_interval.maxStacks = (std::max)(g_interval.maxStacks, static_cast<std::uint32_t>(count));
			} else {
				g_raw.reserve(count);
				for (const auto& [id, stack] : a_vm->allRunningStacks) {
					if (!stack) continue;
					Raw& raw = g_raw.emplace_back();
					raw = {};
					raw.ptr = stack.get();
					raw.id = id;
					// names are read for a new stack, until it has one, and every 8th update (where it is now)
					const auto it = g_tracks.find(id);
					const bool known = it != g_tracks.end() && it->second.ptr == raw.ptr && !it->second.root.empty();
					ReadStack(stack.get(), !known || (g_tick + id) % 8 == 0, raw);
				}
			}
		}

		++g_interval.samples;
		g_interval.ms += dt;
		g_interval.stacks += a_event.runningStacksCount;
		g_interval.maxStacks = (std::max)(g_interval.maxStacks, a_event.runningStacksCount);
		g_interval.queued += a_event.functionMsgCount;
		g_interval.maxQueued = (std::max)(g_interval.maxQueued, a_event.functionMsgCount);
		g_interval.over += a_vm->overstressed ? 1 : 0;

		{
			std::scoped_lock l(g_lock);
			const Phase   phase = PhaseNow(now);
			std::uint32_t waitingNow = 0;
			for (const auto& raw : g_raw) {
				if (!raw.ok) {
					++g_readErrors;
					continue;
				}
				Track& track = g_tracks[raw.id];
				if (track.ptr && track.ptr != raw.ptr) {  // the number was reused by a new stack
					Finish(track);
					track = {};
				}
				const Kind kind = KindOf(raw);
				const bool fresh = track.ptr == nullptr;
				track.ptr = raw.ptr;
				track.seen = g_tick;
				if (track.root.empty() && raw.root[0]) track.root = raw.root;
				if (track.self.empty() && raw.self[0]) track.self = raw.self;
				if (fresh) track.phase = phase;

				track.ms[kind] += dt;
				++g_interval.kinds[kind];
				if (kind != kSleep) ++waitingNow;
				if (kind == kTurn) ++track.turns;
				if (kind != kSleep) {
					g_interval.held[track.root.empty() ? "(not started)" : track.root] += dt;
					if (raw.top[0] && (g_tick + raw.id) % 8 == 0) g_inside[raw.top] += dt * 8.0;
				}
			}
			g_interval.maxWaiting = (std::max)(g_interval.maxWaiting, waitingNow);
			if (!g_raw.empty() || a_event.runningStacksCount == 0) {
				std::erase_if(g_tracks, [](const auto& a_entry) {
					if (a_entry.second.seen == g_tick) return false;
					Finish(a_entry.second);
					return true;
				});
			}
		}
		++g_samples;
		if (now - g_intervalStart >= std::chrono::seconds(2)) CloseInterval(now);
	}

	class Sink : public RE::BSTEventSink<RE::BSScript::StatsEvent>
	{
	public:
		RE::BSEventNotifyControl ProcessEvent(const RE::BSScript::StatsEvent* a_event, RE::BSTEventSource<RE::BSScript::StatsEvent>*) override
		{
			std::unique_lock l(g_sampleLock, std::try_to_lock);
			if (l && a_event && g_on) {
				if (auto* vm = VM::GetSingleton()) Sample(*a_event, vm);
			}
			return RE::BSEventNotifyControl::kContinue;
		}
	};

	class LoadSink : public RE::BSTEventSink<RE::MenuOpenCloseEvent>
	{
	public:
		RE::BSEventNotifyControl ProcessEvent(const RE::MenuOpenCloseEvent* a_event, RE::BSTEventSource<RE::MenuOpenCloseEvent>*) override
		{
			if (a_event && a_event->menuName == RE::LoadingMenu::MENU_NAME) {
				g_loading = a_event->opening;
				if (a_event->opening) g_inGame = true;  // the first loading screen is the save or a new game
				DllTime::SetPlaying(!a_event->opening && g_inGame);
				g_loadEnded = Clock::now().time_since_epoch().count();
			} else if (a_event && a_event->opening && a_event->menuName == RE::MainMenu::MENU_NAME) {
				g_inGame = false;
				DllTime::SetPlaying(false);
			}
			return RE::BSEventNotifyControl::kContinue;
		}
	};

	std::string Csv(const std::unordered_map<std::string, Total>& a_totals)
	{
		std::vector<std::pair<std::string, Total>> rows(a_totals.begin(), a_totals.end());
		std::ranges::sort(rows, [](const auto& a, const auto& b) { return Held(a.second.ms) > Held(b.second.ms); });
		std::string out = "script,runs,held_s,wait_start_s,wait_turn_s,locked_s,other_s,sleep_s,turns,worst_run_ms,runs_over_1s\n";
		for (const auto& [name, t] : rows) {
			out += std::format("{},{},{:.2f},{:.2f},{:.2f},{:.2f},{:.2f},{:.2f},{},{:.0f},{}\n", name, t.runs, Held(t.ms) / 1000, t.ms[kStart] / 1000,
				t.ms[kTurn] / 1000, t.ms[kLocked] / 1000, t.ms[kOther] / 1000, t.ms[kSleep] / 1000, t.turns, t.worstMs, t.slowRuns);
		}
		return out;
	}

	std::filesystem::path g_folder;
	std::string           g_session, g_game;

	// for the page (g_pageLock)
	std::mutex                g_pageLock;
	std::vector<Row>          g_rows;
	std::vector<DllRow>       g_dllRows;
	DllTime::Data             g_dllSums;
	NpcLoad::Data             g_npcs;  // (11)
	double                    g_rowMinutes = 0.0, g_rowLong = 0.0;
	std::string               g_report, g_reportPath;
	std::atomic<std::int64_t> g_pageSeen{ 0 };

	std::filesystem::path IniPath() { return std::filesystem::path("Data") / "SKSE" / "Plugins" / "ScriptLagRecorder.ini"; }

	void LoadIni()
	{
		std::ifstream in(IniPath());
		for (std::string line; std::getline(in, line);) {
			if (line.starts_with("Record=")) g_on = line.substr(7, 1) != "0";
			if (line.starts_with("DllTime=")) DllTime::SetOn(line.substr(8, 1) != "0");
			if (line.starts_with("Language=")) {
				auto code = line.substr(9);
				while (!code.empty() && (code.back() == '\r' || code.back() == ' ')) code.pop_back();
				Lang::Set(code);
			}
		}
	}

	void SaveIni()
	{
		std::ofstream out(IniPath(), std::ios::trunc);
		out << "; Script and DLL Lag Recorder. 1: record while playing, 0: off (also in the F1 menu)\nRecord=" << (g_on ? 1 : 0) << "\nDllTime=" << (DllTime::IsOn() ? 1 : 0)
		    << "\n; Language: en, or the name of a file in Data\\SKSE\\Plugins\\ScriptLagRecorder\\lang without .txt (ru for ru.txt). Also in the F1 menu.\nLanguage="
		    << Lang::Current() << "\n";
	}

	Snapshot Copy()
	{
		std::scoped_lock l(g_lock);
		return g_data;
	}

	std::string MakeReport(const std::filesystem::path& a_file)
	{
		const auto dlls = DllTime::Get();
		const auto text = Report::Text(Copy(), dlls, NpcLoad::Get(Report::Stutters(dlls)), Stamp("%04d-%02d-%02d %02d:%02d:%02d"), g_game, g_status != Recorder::Status::kOpenPapyrus);
		std::ofstream(a_file, std::ios::trunc) << text;
		return text;
	}

	// keeps the newest 20 recordings: the files are small, but nobody empties this folder
	void DropOld()
	{
		std::set<std::string> sessions;
		std::error_code       ec;
		for (const auto& e : std::filesystem::directory_iterator(g_folder, ec)) {
			const auto name = e.path().filename().string();
			if (name.size() > 16 && name[8] == '_' && name[15] == '_' && name.find_first_not_of("0123456789_") >= 16) sessions.insert(name.substr(0, 15));
		}
		while (sessions.size() > 20) {
			for (const char* what : { "_scripts.csv", "_inside.csv", "_timeline.csv", "_slow.csv", "_dlls.csv", "_npcload.csv", "_report.txt" }) {
				std::filesystem::remove(g_folder / (*sessions.begin() + what), ec);
			}
			sessions.erase(sessions.begin());
		}
	}

	void SaveTables()
	{
		const auto path = [&](const char* a_what) { return g_folder / (g_session + "_" + a_what + ".csv"); };
		static bool begun = false;
		if (!begun) {
			begun = true;
			DropOld();
			std::ofstream(path("timeline")) << "time,seconds,updates,stacks_avg,stacks_max,queued_avg,queued_max,wait_start_avg,wait_turn_avg,locked_avg,other_avg,"
			                                   "sleep_avg,overstressed_pct,most_held\n";
			std::ofstream(path("slow")) << "time,script,held_ms,wait_start_ms,wait_turn_ms,locked_ms,other_ms,sleep_ms,turns\n";
		}
		Totals                                  totals;
		std::unordered_map<std::string, double> inside;
		std::string                             timeline, slow;
		{
			std::scoped_lock l(g_lock);
			for (const auto& phase : g_data.totals) {
				for (const auto& [name, total] : phase) totals[name].Add(total);
			}
			inside = g_inside;
			timeline.swap(g_timeline);
			slow.swap(g_slow);
		}
		std::ofstream(path("scripts"), std::ios::trunc) << Csv(totals);
		std::vector<std::pair<std::string, double>> rows(inside.begin(), inside.end());
		std::ranges::sort(rows, [](const auto& a, const auto& b) { return a.second > b.second; });
		std::string text = "function_it_was_in,held_s\n";
		for (const auto& [name, ms] : rows) text += std::format("{},{:.2f}\n", name, ms / 1000);
		std::ofstream(path("inside"), std::ios::trunc) << text;
		std::ofstream(path("timeline"), std::ios::app) << timeline;
		std::ofstream(path("slow"), std::ios::app) << slow;
		const auto dlls = DllTime::Get();
		text = "dll,mod,work_looks,windows_driver_looks,waiting_looks,through_looks,stutters,stutter_ms,other_threads_ms\n";  // (6) windows_driver_looks, (10) other_threads_ms
		for (const auto& u : dlls.uses) text += std::format("{},\"{}\",{},{},{},{},{},{:.0f},{:.0f}\n", u.dll, u.mod, u.own, u.calls, u.waiting, u.through, u.stutters, u.stutterMs, u.otherMs);
		std::ofstream(path("dlls"), std::ios::trunc) << text;
		// (11) the frames with NPCs loading in
		const auto npcs = NpcLoad::Get(Report::Stutters(dlls));
		text = "time,frame,stutter_ms,npcs,hook_main_ms,hook_loader_ms,game_main_ms,game_loader_ms,keywords,perks,spells,loading_screen,names\n";
		for (const auto& f : npcs.frames) {
			std::string names;
			for (const auto& n : f.names) names += (names.empty() ? "" : " | ") + n;
			std::erase(names, '"');
			text += std::format("{},{},{:.0f},{},{:.2f},{:.2f},{:.2f},{:.2f},{},{},{},{},\"{}\"\n", f.time, f.frame, f.stutterMs, f.npcs, f.hookMain, f.hookOther, f.gameMain,
				f.gameOther, f.keywords, f.perks, f.spells, f.loading ? 1 : 0, names);
		}
		std::ofstream(path("npcload"), std::ios::trunc) << text;
	}

	void Restart()
	{
		std::scoped_lock l(g_lock);
		g_data = {};
		g_data.started = Stamp("%04d-%02d-%02d %02d:%02d:%02d");
		g_inside.clear();
		DllTime::Restart();
		NpcLoad::Restart();
	}

	// everything slow (files, words, finding mods) happens on this thread, never on the game's
	void Work()
	{
		std::uint64_t     savedSamples = 0, savedLooks = 0;
		Clock::time_point tables = Clock::now(), report = tables, rows{};
		while (true) {
			std::this_thread::sleep_for(std::chrono::milliseconds(200));
			const auto now = Clock::now();
			try {
				if (g_wantRestart.exchange(false)) {
					Restart();
					rows = {};
				}
				if (g_wantReport.exchange(false)) {
					const auto file = g_folder / ("Report " + Stamp("%04d-%02d-%02d %02d-%02d-%02d") + ".txt");
					auto       text = MakeReport(file);
					{
						std::scoped_lock l(g_pageLock);
						g_report = std::move(text);
						g_reportPath = file.string();
					}
					g_working = false;
					logger::info("Report written");
				}
				const auto seen = Clock::time_point(Clock::duration(g_pageSeen.load()));
				if (now - seen < std::chrono::seconds(1) && now - rows > std::chrono::seconds(2)) {
					rows = now;
					const auto data = Copy();
					auto       list = Report::Rows(data, 12);
					auto       sums = DllTime::Get();
					auto       dlls = Report::DllRows(sums, 12);
					auto       npcs = NpcLoad::Get(Report::Stutters(sums));
					std::scoped_lock l(g_pageLock);
					g_npcs = std::move(npcs);
					g_rows = std::move(list);
					g_dllRows = std::move(dlls);
					g_dllSums = std::move(sums);
					g_rowMinutes = data.secs[kPlay] / 60;
					g_rowLong = data.secs[kPlay] > 0 ? 100 * data.longLine[kPlay] / data.secs[kPlay] : 0.0;
				}
				if (now - tables > std::chrono::seconds(10) && (g_samples != savedSamples || DllTime::Get().looks != savedLooks)) {
					savedLooks = DllTime::Get().looks;
					tables = now;
					savedSamples = g_samples;
					SaveTables();
					if (now - report > std::chrono::seconds(60)) {
						report = now;
						MakeReport(g_folder / (g_session + "_report.txt"));
						const auto dlls = DllTime::Get();
						logger::info("{} readings, {} unreadable stacks; {} DLL looks, main thread stopped {:.1f} us on average, {:.0f} us at most", g_samples.load(),
							g_readErrors.load(), dlls.looks, dlls.stoppedUs, dlls.stoppedMaxUs);
					}
				}
			} catch (const std::exception& e) {
				g_working = false;
				logger::error("{}", e.what());
			}
		}
	}

	// DLL time has to be started by the game's main thread, because that is the thread it will look at. The "data loaded"
	// message can come from another thread (it did on 1.6.1170), so this is tried from the game's task list and again when a
	// save is loaded or a new game begins.
	void StartDllTime(const char* a_from)
	{
		static std::atomic<bool> done{ false };
		const auto*              main = RE::Main::GetSingleton();
		if (g_folder.empty() || !main) return;
		if (main->threadID != GetCurrentThreadId()) {
			logger::info("DLL time: not the main thread ({}), trying again later", a_from);
			return;
		}
		if (done.exchange(true)) return;
		if (DllTime::Start()) logger::info("DLL time started on the main thread {} ({})", GetCurrentThreadId(), a_from);
		else logger::error("The main thread could not be opened: DLL time is not recorded");
	}

	void Start()
	{
		Page::Register();
		auto* vm = VM::GetSingleton();
		auto  dir = logger::log_directory();
		if (!vm || !dir) {
			logger::error("No script engine or no log folder: nothing is recorded");
			return;
		}
		g_folder = *dir / "ScriptLagRecorder";
		std::error_code ec;
		std::filesystem::create_directories(g_folder, ec);
		g_session = Stamp("%04d%02d%02d_%02d%02d%02d");
		g_game = REL::Module::get().version().string(".");
		LoadIni();
		Restart();
		static Sink     sink;
		static LoadSink loadSink;
		if (auto* ui = RE::UI::GetSingleton()) ui->AddEventSink<RE::MenuOpenCloseEvent>(&loadSink);
		if (GetModuleHandleW(L"OpenPapyrus.dll")) {
			// its script workers run all the time, so there is no moment when the stacks are still
			g_status = Recorder::Status::kOpenPapyrus;
			logger::warn("Open Papyrus is loaded: scripts are not recorded, DLL time is");
		} else {
			vm->RegisterForStatsEvent(&sink);
			g_status = Recorder::Status::kRecording;
		}
		std::thread(Work).detach();
		logger::info("Scripts {}, DLL time {}; files go to {}", g_on ? "on" : "off", DllTime::IsOn() ? "on" : "off", g_folder.string());
	}
}

namespace Recorder
{
	Status GetStatus()
	{
		const auto status = g_status.load();
		return status == Status::kRecording && !g_on ? Status::kOff : status;
	}

	void SetOn(bool a_on)
	{
		g_on = a_on;
		SaveIni();
	}

	void SetDllsOn(bool a_on)
	{
		DllTime::SetOn(a_on);
		SaveIni();
	}

	void SetLanguage(const std::string& a_code)
	{
		Lang::Set(a_code);
		SaveIni();
	}

	std::vector<DllRow> LiveDlls(DllTime::Data& a_sums)
	{
		std::scoped_lock l(g_pageLock);
		a_sums = g_dllSums;
		return g_dllRows;
	}

	NpcLoad::Data LiveNpcs()
	{
		std::scoped_lock l(g_pageLock);
		return g_npcs;
	}

	void AskReport()
	{
		g_working = true;
		g_wantReport = true;
	}

	void AskRestart() { g_wantRestart = true; }
	bool Working() { return g_working; }

	std::string LastReport(std::string& a_path)
	{
		std::scoped_lock l(g_pageLock);
		a_path = g_reportPath;
		return g_report;
	}

	std::vector<Row> LiveRows(double& a_playMinutes, double& a_longLinePct)
	{
		std::scoped_lock l(g_pageLock);
		a_playMinutes = g_rowMinutes;
		a_longLinePct = g_rowLong;
		return g_rows;
	}

	void                  PageShown() { g_pageSeen = Clock::now().time_since_epoch().count(); }
	std::filesystem::path Folder() { return g_folder; }
}

SKSEPluginLoad(const SKSE::LoadInterface* a_skse)
{
	// (11) a small trampoline for the jumps that time the game's own NPC loading apart (NpcLoad.cpp)
	SKSE::InitInfo info{};
	info.trampoline = true;
	info.trampolineSize = 128;
	SKSE::Init(a_skse, info);
	logger::info("{} {} loading; game runtime {}", kName, kVersion, REL::Module::get().version().string());
	SKSE::GetMessagingInterface()->RegisterListener([](SKSE::MessagingInterface::Message* a_msg) {
		switch (a_msg->type) {
		case SKSE::MessagingInterface::kDataLoaded:
			// (11) after every mod has hooked at "post load" (SPID does), before any NPC loads in
			NpcLoad::Install();
			Start();
			SKSE::GetTaskInterface()->AddTask([] { StartDllTime("task"); });
			break;
		case SKSE::MessagingInterface::kPostLoadGame:
		case SKSE::MessagingInterface::kNewGame:
			StartDllTime("game loaded");
			break;
		default:
			break;
		}
	});
	return true;
}
