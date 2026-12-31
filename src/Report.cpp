// Turns the counts into words: which scripts hold things up, which mod they are from, why, and what fixes that.

#include "Data.h"

namespace
{
	struct Item
	{
		std::string  name;   // Script.Function
		const Total* total;
		double       held;   // ms
	};

	std::string Lower(std::string a_text)
	{
		for (auto& c : a_text) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
		return a_text;
	}

	std::string ScriptOf(const std::string& a_name) { return a_name.substr(0, a_name.find('.')); }
	std::string FunctionOf(const std::string& a_name)
	{
		const auto dot = a_name.find('.');
		return dot == std::string::npos ? std::string{} : Lower(a_name.substr(dot + 1));
	}

	std::vector<Item> Sorted(const Totals& a_totals, double& a_sum)
	{
		std::vector<Item> out;
		a_sum = 0.0;
		for (const auto& [name, total] : a_totals) {
			const double held = Held(total.ms);
			a_sum += held;
			out.push_back({ name, &total, held });
		}
		std::ranges::sort(out, [](const Item& a, const Item& b) { return a.held > b.held; });
		return out;
	}

	std::string ModFor(const Item& a_item)
	{
		return a_item.name.starts_with('(') ? "-" : ModNames::Of(ScriptOf(a_item.name));
	}

	std::vector<std::pair<std::string, double>> PerMod(const std::vector<Item>& a_items)
	{
		std::map<std::string, double> mods;
		for (const auto& item : a_items) mods[ModFor(item)] += item.held;
		std::vector<std::pair<std::string, double>> list(mods.begin(), mods.end());
		std::ranges::sort(list, [](const auto& a, const auto& b) { return a.second > b.second; });
		return list;
	}

	struct Cause
	{
		std::string brief, why, fix;
	};

	Cause CauseOf(const Item& a_item, double a_secs)
	{
		const Total& t = *a_item.total;
		const auto   fn = FunctionOf(a_item.name);
		const double runs = static_cast<double>((std::max)(std::uint64_t{ 1 }, t.runs));
		const double perMin = a_secs > 0 ? static_cast<double>(t.runs) * 60.0 / a_secs : 0.0;
		const double asks = static_cast<double>(t.turns) / runs;
		const double held = (std::max)(a_item.held, 0.001);
		const double locked = t.ms[kLocked] / held;

		if (a_item.name.starts_with('(')) {
			return { tr("never got to start"), tr("These scripts were thrown away before they could begin."), tr("Make the heavy scripts above lighter; this follows by itself.") };
		}
		if (fn == "onconfigmanagerready") {
			return { tr("mod menus signing in again and again"),
				tf("Every mod menu ({} of them here) answers SkyUI's call at the same moment and they stand in line for each other.", (std::max)(std::size_t{ 1 }, t.selves.size())),
				tr("Fewer mod menus, or a patched SKI_ConfigManager that calls less often than every 30 seconds.") };
		}
		if (locked > 0.5) {
			if (fn == "onhit" || fn == "onmagiceffectapply") {
				return { tr("hits queue up behind each other"),
					tr("Each new hit waits until the script is done with the one before. In a fight they come in faster than it can work."),
					tr("While one hit is being worked on, count or drop the others instead of letting them queue (a busy flag at the top).") };
			}
			return { tr("waits for another script"),
				tr("It mostly stands in line for a script that is busy, often another copy of itself."),
				tr("Look at the heavy scripts of the same mod first. In this script: do less while other scripts wait for it.") };
		}
		if ((fn == "onupdate" || fn == "onupdategametime") && perMin >= 30) {
			return { tr("checks over and over"),
				tf("It wakes up {:.0f} times a minute, all the time, and asks the game about {:.0f} things each time.", perMin, (std::max)(1.0, asks)),
				tr("A longer time between checks, and no checks at all while the feature is not in use.") };
		}
		if (perMin >= 300) {
			return { tr("runs far too often"),
				tf("It runs {:.0f} times a minute. Each run is short, but every one takes a place in the line.", perMin),
				tr("Leave at the very top when there is nothing to do, before asking the game anything.") };
		}
		if (asks >= 25) {
			return { tr("asks the game too much per run"),
				tf("One run waits about {:.0f} times for the game, roughly a frame each time.", asks),
				tr("Ask for each thing once and keep the answer; do long loops in small pieces.") };
		}
		if (t.ms[kStart] / held > 0.5) {
			return { tr("waits to begin"), tr("It is started while the line is already long."), tr("Not the cause by itself: the scripts above it in this list are.") };
		}
		return { tr("ordinary waiting"), tr("It waits its turn like every script; there is simply a lot of it."), tr("Nothing stands out. Run it less often if you can.") };
	}

	std::string Minutes(double a_secs) { return a_secs < 90 ? tf("{:.0f} seconds", a_secs) : tf("{:.1f} minutes", a_secs / 60); }

	std::string Wrap(const std::string& a_text, const std::string& a_indent, std::size_t a_width = 100)
	{
		std::string out, line;
		std::size_t i = 0;
		while (i < a_text.size()) {
			const auto e = (std::min)(a_text.find(' ', i), a_text.size());
			const auto word = a_text.substr(i, e - i);
			if (!line.empty() && line.size() + 1 + word.size() + a_indent.size() > a_width) {
				out += (out.empty() ? "" : a_indent) + line + "\n";
				line.clear();
			}
			line += (line.empty() ? "" : " ") + word;
			i = e + 1;
		}
		return out + (out.empty() ? "" : a_indent) + line + "\n";
	}
}

namespace Report
{
	std::vector<Row> Rows(const Snapshot& a_data, std::size_t a_count)
	{
		double           sum = 0.0;
		const auto       items = Sorted(a_data.totals[kPlay], sum);
		std::vector<Row> out;
		for (std::size_t i = 0; i < items.size() && i < a_count && sum > 0; ++i) {
			const auto& item = items[i];
			Row         row;
			row.script = item.name;
			row.mod = ModFor(item);
			row.cause = CauseOf(item, a_data.secs[kPlay]).brief;
			row.share = 100.0 * item.held / sum;
			row.perMinute = a_data.secs[kPlay] > 0 ? static_cast<double>(item.total->runs) * 60.0 / a_data.secs[kPlay] : 0.0;
			row.worstSecs = item.total->worstMs / 1000.0;
			out.push_back(std::move(row));
		}
		return out;
	}

	std::vector<DllRow> DllRows(const DllTime::Data& a_dlls, std::size_t a_count)
	{
		std::vector<DllRow> out;
		if (!a_dlls.looks) return out;
		const double all = static_cast<double>(a_dlls.looks);
		for (const auto& u : a_dlls.uses) {
			if (out.size() >= a_count) break;
			if (!u.own && !u.calls && !u.stutters && u.otherMs <= 0) continue;
			DllRow row;
			row.dll = u.dll;
			row.mod = u.mod;
			row.game = u.game;
			row.own = 100.0 * static_cast<double>(u.own) / all;
			row.calls = 100.0 * static_cast<double>(u.calls) / all;
			row.ms = a_dlls.frameMs * row.own / 100.0;
			row.waiting = 100.0 * static_cast<double>(u.waiting) / all;
			row.through = 100.0 * static_cast<double>(u.through) / all;
			row.stutters = u.stutters;
			row.other = a_dlls.otherSecs > 0 ? u.otherMs / (a_dlls.otherSecs * 10.0) : 0.0;  // ms a second / 1000 ms * 100%
			out.push_back(std::move(row));
		}
		return out;
	}

	std::string DllText(const DllTime::Data& a_dlls)
	{
		std::string out = tr("5. DLL TIME: THE GAME'S MAIN THREAD AND ITS OTHER THREADS\n");
		if (!DllTime::Running()) {
			return out + tr("Not recorded: the main thread was not found. See ScriptLagRecorder.log.\n\n");
		}
		if (a_dlls.looks < 600) {
			return out + tf("Not enough yet: {} looks so far, 600 needed (about a minute of play).\n\n", a_dlls.looks);
		}
		const double all = static_cast<double>(a_dlls.looks);
		out += tf("{} looks in {} of play. A normal frame took {:.1f} ms ({:.0f} a second).\n\n", a_dlls.looks, Minutes(a_dlls.secs), a_dlls.frameMs,
			a_dlls.frameMs > 0 ? 1000.0 / a_dlls.frameMs : 0.0);
		if (a_dlls.otherSecs > 0) {
			out += tf("Other threads: {:.0f}% of one CPU core in all, during {} of play.\n\n", a_dlls.otherMs / (a_dlls.otherSecs * 10.0), Minutes(a_dlls.otherSecs));
		}
		out += tr("  work  ms a frame  Windows/driver for it  waiting  through it  stutters  other threads  DLL  [mod]\n");
		std::size_t rest = 0;
		for (const auto& row : DllRows(a_dlls, 1000)) {
			if (row.own < 0.1 && row.calls < 0.1 && row.stutters == 0 && row.other < 0.1) {
				++rest;
				continue;
			}
			out += std::format("{:5.1f}%  {:10.2f}  {:20.1f}%  {:6.1f}%  {:9.1f}%  {:8}  {:12.1f}%  {}  [{}]\n", row.own, row.ms, row.calls, row.waiting, row.through, row.stutters, row.other, row.dll, row.mod);
		}
		if (rest) out += tf("Other DLLs, under 0.1% each: {}\n", rest);
		out += "\n";
		for (const auto& u : a_dlls.uses) {
			const double waiting = 100.0 * static_cast<double>(u.waiting) / all;
			if (!u.game && waiting >= 5.0) {
				out += "   " + Wrap(tf("{} ({}) had the game wait {:.0f}% of the time. For a frame limiter, an upscaler or an ENB that is normal: it is waiting for the next frame or the graphics card.", u.dll, u.mod, waiting), "   ");
			}
		}
		out += tf("\nSTUTTERS (a frame of 50 ms or more, and 3 times longer than normal): {}", a_dlls.stutters);
		if (a_dlls.secs > 0) out += tf(", {:.1f} a minute", static_cast<double>(a_dlls.stutters) * 60.0 / a_dlls.secs);
		out += "\n";
		for (std::size_t i = 0; i < a_dlls.hitches.size() && i < 15; ++i) {
			const auto& h = a_dlls.hitches[i];
			out += tf("{}  {:6.0f} ms  {} {:.0f}%{}  [{}]{}", h.time, h.ms, h.dll, h.share, h.waiting ? tr(", waiting (disk, another thread or the graphics card)") : "", h.mod, h.menu ? tr("  (in a menu)") : "");
			// (11) a mod whose hook called into the game: the game is the innermost code, the mod is in the chain
			if (!h.chain.empty() && h.chain != h.dll) out += tf("  (in the call chain: {} {:.0f}%)", h.chain, h.chainShare);
			out += "\n";
		}
		if (a_dlls.frozen) out += tf("Left out, 5 seconds or longer: {}\n", a_dlls.frozen);
		return out + "\n";
	}

	std::vector<std::pair<std::uint32_t, double>> Stutters(const DllTime::Data& a_dlls)
	{
		std::vector<std::pair<std::uint32_t, double>> out;
		for (const auto& h : a_dlls.hitches) out.emplace_back(h.frame, h.ms);
		return out;
	}

	std::string HookName(const NpcLoad::Data& a_npcs)
	{
		std::string out;
		for (const auto& s : a_npcs.steps) {
			if (s.hookedBy.empty()) continue;
			const std::string name = Lower(s.hookedBy).starts_with("po3_spellperkitemdistributor") ? std::string("SPID") : s.hookedBy;
			if (out.find(name) == std::string::npos) out += (out.empty() ? "" : " + ") + name;
		}
		return out.empty() ? std::string(tr("the mods' hooks")) : out;
	}

	// (11) NPCs loading in
	std::string NpcText(const NpcLoad::Data& a_npcs, const DllTime::Data& a_dlls)
	{
		std::string out = tr("7. NPCS LOADING IN (SPID AND OTHER MODS HOOKED THERE)\n");
		if (!a_npcs.installed) return out + tr("Not watched. See ScriptLagRecorder.log.\n\n");
		bool apart = true;
		for (const auto& s : a_npcs.steps) {
			out += tf("Character::{}: {}\n", s.name, s.hookedBy.empty() ? std::string(tr("no mod hooks it")) : tf("hooked by {}", s.hookedBy));
			if (!s.hookedAfter.empty()) out += "   " + Wrap(tf("{} hooked it after this mod started watching; its own time is not in these numbers.", s.hookedAfter), "   ");
			apart = apart && s.gameTimed;
		}
		if (a_npcs.npcs == 0) return out + tr("No NPC has loaded in yet.\n\n");
		const auto by = HookName(a_npcs);
		out += tf("{} NPCs loaded in. Time in {}: {:.0f} ms on the main thread, {:.0f} ms on the game's loader threads.\n", a_npcs.npcs, by, a_npcs.hookMain, a_npcs.hookOther);
		out += tf("The game's own work in the same steps (loading body, armour and weapon models): {:.0f} ms on the main thread, {:.0f} ms on loader threads.\n",
			a_npcs.gameMain, a_npcs.gameOther);
		if (!apart) out += tr("(On this game version the game's own part is not timed apart: the hook time includes it.)\n");
		out += tf("Added by the hooks to the NPCs' base forms: {} keywords, {} perks, {} spells.\n", a_npcs.keywords, a_npcs.perks, a_npcs.spells);
		for (const auto& s : a_npcs.steps) {
			out += tf("  {}: {} calls, {} on the main thread. Hooks {:.1f} ms main / {:.1f} ms loader threads; game {:.1f} ms main / {:.1f} ms loader. Longest in the hooks: {:.1f} ms ({})\n",
				s.name, s.calls, s.mainCalls, s.hookMsMain, s.hookMsOther, s.gameMsMain, s.gameMsOther, s.worstMs, s.worstNpc.empty() ? "-" : s.worstNpc);
		}
		std::size_t withNpcs = 0;
		for (const auto& f : a_npcs.frames) withNpcs += f.stutterMs > 0 ? 1 : 0;
		out += tf("Stutters with NPCs loading in that frame: {} of the {} longest stutters listed in part 5.\n", withNpcs, a_dlls.hitches.size());
		if (a_npcs.frames.empty()) return out + "\n";
		out += tr("\nFRAMES WITH NPCS LOADING IN (stutters first, then the most time)\n");
		for (const auto& f : a_npcs.frames) {
			std::string names;
			for (const auto& n : f.names) names += (names.empty() ? "" : ", ") + n;
			if (f.npcs > f.names.size()) names += ", ...";
			out += tf("{}  {}: {:.1f} ms on frame {} while loading {} NPCs ({})", f.time, by, f.hookMain + f.hookOther, f.frame, f.npcs, names);
			if (f.stutterMs > 0) out += tf("  STUTTER {:.0f} ms", f.stutterMs);
			if (f.loading) out += tr("  (loading screen)");
			out += "\n";
			out += tf("          hooks {:.1f} ms main thread + {:.1f} ms loader threads; game's own loading {:.1f} ms main + {:.1f} ms loader; added {} keywords, {} perks, {} spells\n",
				f.hookMain, f.hookOther, f.gameMain, f.gameOther, f.keywords, f.perks, f.spells);
		}
		return out + "\n";
	}

	std::string Text(const Snapshot& a_data, const DllTime::Data& a_dlls, const NpcLoad::Data& a_npcs, const std::string& a_now, const std::string& a_gameVersion, bool a_scripts)
	{
		double       playSum = 0.0, loadSum = 0.0;
		const auto   play = Sorted(a_data.totals[kPlay], playSum);
		const auto   load = Sorted(a_data.totals[kLoad], loadSum);
		const double secs = a_data.secs[kPlay];
		std::string  out;

		out += tf("SCRIPT AND DLL LAG REPORT\nMade {} by {} {}, game {}. Recording since {}.\n", a_now, kName, kVersion, a_gameVersion, a_data.started);
		if (a_scripts) {
			out += tf("Recorded: {} of play, {} of loading (loading screens and the 45 seconds after each).\n\n", Minutes(secs), Minutes(a_data.secs[kLoad]));
		} else {
			// (7) with Open Papyrus the script recording does not run, so its play time stays 0: the time is the DLL recording's
			out += tf("Recorded: {} of play (the DLL recording; with Open Papyrus the script recording does not run).\n\n", Minutes(a_dlls.secs));
		}

		// (12) people read the shares as CPU use
		const bool        keepUp = secs >= 120 && a_data.longLine[kPlay] < 0.03 * secs;
		const std::string shareNote = std::string(tr("These are shares of script waiting, not CPU or FPS.")) + "\n" +
		                              (keepUp ? std::string(tr("Scripts keep up, so these shares do not matter.")) + "\n" : std::string{});

		out += tr("1. THE SHORT ANSWER\n");
		if (!a_scripts) {
			out += tr("Scripts: not recorded, because Open Papyrus replaces the script engine.\n");
		} else if (secs < 120) {
			out += tr("Scripts: not enough play yet. Play 10 minutes or more, with a fight and a town, then make the report again.\n");
		} else {
			const double longPct = 100.0 * a_data.longLine[kPlay] / secs;
			const double average = a_data.waiting[kPlay] / secs;
			const char*  verdict = longPct < 3 ? tr("Scripts keep up well.") : longPct < 12 ? tr("Scripts fall behind now and then.") : tr("Scripts fall behind a lot. Expect late or missed events.");
			out += tf("{}\nOn average {:.0f} scripts were waiting. More than 40 were waiting for {:.0f}% of the play time (most at once: {}).\n", verdict, average, longPct, a_data.most[kPlay]);
			std::string top;
			const auto perMod = PerMod(play);
			for (std::size_t i = 0; i < perMod.size() && i < 3 && playSum > 0; ++i) {
				const double share = 100.0 * perMod[i].second / playSum;
				if (share >= 5.0) top += std::format("{}{} ({:.0f}%)", top.empty() ? "" : ", ", perMod[i].first, share);
			}
			if (!top.empty()) out += tf("Biggest: {}.\n", top) + shareNote;
			out += tr("(3% and 12% are this mod's own rough marks, not official limits.)\n");
		}
		if (a_dlls.looks >= 600) {
			std::string top;
			int         n = 0;
			for (const auto& row : DllRows(a_dlls, 1000)) {
				if (row.game || row.own < 1.0 || n == 3) continue;
				++n;
				top += tf("{}{} ({:.1f}%, {:.1f} ms of every frame)", top.empty() ? "" : ", ", row.dll, row.own, row.ms);
			}
			out += top.empty() ? std::string(tr("DLLs: no mod's DLL used 1% or more of the main thread's time.\n")) : tf("DLLs using the most time: {}.\n", top);
		}
		out += "\n";

		if (playSum > 0) {
			out += tr("2. WAITING PER MOD, DURING PLAY\n") + shareNote;
			const auto list = PerMod(play);
			double rest = 0.0;
			for (std::size_t i = 0; i < list.size(); ++i) {
				const double share = 100.0 * list[i].second / playSum;
				if (i < 15 && share >= 0.5) out += std::format("{:5.1f}%  {}\n", share, list[i].first);
				else rest += share;
			}
			out += tf("{:5.1f}%  all other mods together\n\n", rest);

			out += tr("3. PROBLEM SCRIPTS, DURING PLAY\n");
			int number = 0;
			for (const auto& item : play) {
				const double share = 100.0 * item.held / playSum;
				const Total& t = *item.total;
				if (number >= 15 || (share < 1.0 && t.worstMs < 3000)) {
					if (number >= 15 || share < 0.2) break;
					continue;
				}
				++number;
				const auto cause = CauseOf(item, secs);
				out += std::format("\n{}. {}\n", number, item.name);
				out += tf("   Mod:    {}\n", ModFor(item));
				if (!t.selves.empty()) {
					std::string some;
					int         n = 0;
					for (const auto& self : t.selves) {
						if (n++ == 6) break;
						some += (some.empty() ? "" : ", ") + self;
					}
					{
						const char* more = t.selves.size() > 6 ? ", ..." : "";
						const auto  used = t.selves.size() == 1 ? tf("1 script: {}{}", some, more) :
						                   t.selves.size() >= kMaxSelves ? tf("at least {} scripts: {}{}", t.selves.size(), some, more) :
						                                                   tf("{} scripts: {}{}", t.selves.size(), some, more);
						out += tr("   Used by: ") + Wrap(used, "           ");
					}
				}
				out += tf("   Share:  {:.1f}% of all waiting; something of it was always waiting for {:.0f}% of the play time\n", share, 100.0 * t.busySecs / secs);
				out += tf("   Runs:   {} ({:.1f} a minute), longest {:.1f} s, {} over 1 second\n", t.runs, static_cast<double>(t.runs) * 60.0 / secs, t.worstMs / 1000, t.slowRuns);
				const double held = (std::max)(item.held, 0.001);
				out += tf("   Waited: {:.0f}% for the game to answer, {:.0f}% behind another script, {:.0f}% to begin\n", 100 * t.ms[kTurn] / held, 100 * t.ms[kLocked] / held, 100 * t.ms[kStart] / held);
				out += tr("   Why:    ") + Wrap(cause.why, "           ");
				out += tr("   Fix:    ") + Wrap(cause.fix, "           ");
			}
			out += "\n";
		}

		out += tr("4. LONGEST SINGLE WAITS\n");
		if (a_data.slowest.empty()) out += tr("None over 1 second.\n");
		for (std::size_t i = 0; i < a_data.slowest.size() && i < 15; ++i) {
			const auto& s = a_data.slowest[i];
			out += std::format("{}  {:5.1f} s  {}{}\n", s.time, s.ms / 1000, s.script, s.phase == kLoad ? tr("  (loading)") : "");
		}

		out += "\n" + DllText(a_dlls);

		if (loadSum > 0) {
			out += tr("6. AROUND LOADING SCREENS (a long line here is normal)\n");
			for (std::size_t i = 0; i < load.size() && i < 8; ++i) {
				out += std::format("{:5.1f}%  {}  [{}]\n", 100.0 * load[i].held / loadSum, load[i].name, ModFor(load[i]));
			}
		}
		out += (loadSum > 0 ? "\n" : "") + NpcText(a_npcs, a_dlls);

		out += tr("\nHOW TO READ THIS\n"
		       "SCRIPTS: late scripts make things happen late. They do not lower the frame rate.\n"
		       "Waiting is time a script was held up, not computer time. Several scripts wait at once, so the shares matter, not the seconds.\n"
		       "Pauses a script asks for itself (Utility.Wait) are not counted. The fixes are general advice from the numbers; the scripts themselves were not read.\n"
		       "Send a mod's part of this report to its author. Scripts marked Skyrim are often called by a mod.\n"
		       "DLLS: time spent here makes every frame longer. The numbers are estimates from about 10 looks a second; small ones can be off.\n"
		       "Work: the DLL's own code was running. Windows/driver for it: Windows or the graphics driver was busy for it; for an overlay or ENB that hooks\n"
		       "the frame's Present, that is mostly the driver handing over the game's own frame, not the overlay's cost. Through it: it was somewhere in the call chain, which includes the game's own work it hooked or called.\n"
		       "Other threads: CPU time the DLL's code used on the game's other threads (its own worker threads, an upscaler's or a physics mod's threads),\n"
		       "in percent of one CPU core; 100% is one core busy all the time. That work does not hold up the frame directly, but it takes CPU from the game.\n"
		       "Work on the graphics card (textures, ENB effects, upscaling itself) is not in here.\n"
		       "NPCS LOADING IN: every NPC that loads goes through two steps of the game that distributor mods hook (SPID hands out\n"
		       "its spells, perks, keywords, items and outfits there). The time of each step is measured exactly for every NPC: the mods'\n"
		       "hooks apart from the game's own work. Main thread time makes that frame longer. Loader-thread time runs beside the game;\n"
		       "it makes the frame longer only when the game has to wait for that NPC. In part 5 such work can show as SkyrimSE.exe,\n"
		       "because the innermost code is the game's own (adding the items, loading the models); the call chain names the mod.\n");
		return out;
	}
}
