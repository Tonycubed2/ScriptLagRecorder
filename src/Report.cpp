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
			return { "never got to start", "These scripts were thrown away before they could begin.", "Make the heavy scripts above lighter; this follows by itself." };
		}
		if (fn == "onconfigmanagerready") {
			return { "mod menus signing in again and again",
				std::format("Every mod menu ({} of them here) answers SkyUI's call at the same moment and they stand in line for each other.", (std::max)(std::size_t{ 1 }, t.selves.size())),
				"Fewer mod menus, or a patched SKI_ConfigManager that calls less often than every 30 seconds." };
		}
		if (locked > 0.5) {
			if (fn == "onhit" || fn == "onmagiceffectapply") {
				return { "hits queue up behind each other",
					"Each new hit waits until the script is done with the one before. In a fight they come in faster than it can work.",
					"While one hit is being worked on, count or drop the others instead of letting them queue (a busy flag at the top)." };
			}
			return { "waits for another script",
				"It mostly stands in line for a script that is busy, often another copy of itself.",
				"Look at the heavy scripts of the same mod first. In this script: do less while other scripts wait for it." };
		}
		if ((fn == "onupdate" || fn == "onupdategametime") && perMin >= 30) {
			return { "checks over and over",
				std::format("It wakes up {:.0f} times a minute, all the time, and asks the game about {:.0f} things each time.", perMin, (std::max)(1.0, asks)),
				"A longer time between checks, and no checks at all while the feature is not in use." };
		}
		if (perMin >= 300) {
			return { "runs far too often",
				std::format("It runs {:.0f} times a minute. Each run is short, but every one takes a place in the line.", perMin),
				"Leave at the very top when there is nothing to do, before asking the game anything." };
		}
		if (asks >= 25) {
			return { "asks the game too much per run",
				std::format("One run waits about {:.0f} times for the game, roughly a frame each time.", asks),
				"Ask for each thing once and keep the answer; do long loops in small pieces." };
		}
		if (t.ms[kStart] / held > 0.5) {
			return { "waits to begin", "It is started while the line is already long.", "Not the cause by itself: the scripts above it in this list are." };
		}
		return { "ordinary waiting", "It waits its turn like every script; there is simply a lot of it.", "Nothing stands out. Run it less often if you can." };
	}

	std::string Minutes(double a_secs) { return a_secs < 90 ? std::format("{:.0f} seconds", a_secs) : std::format("{:.1f} minutes", a_secs / 60); }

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
			if (!u.own && !u.calls && !u.stutters) continue;
			DllRow row;
			row.dll = u.dll;
			row.mod = u.mod;
			row.own = 100.0 * static_cast<double>(u.own) / all;
			row.calls = 100.0 * static_cast<double>(u.calls) / all;
			row.ms = a_dlls.frameMs * row.own / 100.0;
			row.waiting = 100.0 * static_cast<double>(u.waiting) / all;
			row.through = 100.0 * static_cast<double>(u.through) / all;
			row.stutters = u.stutters;
			out.push_back(std::move(row));
		}
		return out;
	}

	std::string DllText(const DllTime::Data& a_dlls)
	{
		std::string out = "5. DLL TIME ON THE GAME'S MAIN THREAD\n";
		if (!DllTime::Running()) {
			return out + "Not recorded: the main thread was not found. See ScriptLagRecorder.log.\n\n";
		}
		if (a_dlls.looks < 600) {
			return out + std::format("Not enough yet: {} looks so far, 600 needed (about a minute of play).\n\n", a_dlls.looks);
		}
		const double all = static_cast<double>(a_dlls.looks);
		out += std::format("{} looks in {} of play. A normal frame took {:.1f} ms ({:.0f} a second).\n\n", a_dlls.looks, Minutes(a_dlls.secs), a_dlls.frameMs,
			a_dlls.frameMs > 0 ? 1000.0 / a_dlls.frameMs : 0.0);
		out += "  work  ms a frame  Windows/driver for it  waiting  through it  stutters  DLL  [mod]\n";
		std::size_t rest = 0;
		for (const auto& row : DllRows(a_dlls, 1000)) {
			if (row.own < 0.1 && row.calls < 0.1 && row.stutters == 0) {
				++rest;
				continue;
			}
			out += std::format("{:5.1f}%  {:10.2f}  {:20.1f}%  {:6.1f}%  {:9.1f}%  {:8}  {}  [{}]\n", row.own, row.ms, row.calls, row.waiting, row.through, row.stutters, row.dll, row.mod);
		}
		if (rest) out += std::format("Other DLLs, under 0.1% each: {}\n", rest);
		out += "\n";
		for (const auto& u : a_dlls.uses) {
			const double waiting = 100.0 * static_cast<double>(u.waiting) / all;
			if (!u.game && waiting >= 5.0) {
				out += "   " + Wrap(std::format("{} ({}) had the game wait {:.0f}% of the time. For a frame limiter, an upscaler or an ENB that is normal: it is waiting for the next frame or the graphics card.", u.dll, u.mod, waiting), "   ");
			}
		}
		out += std::format("\nSTUTTERS (a frame of 50 ms or more, and 3 times longer than normal): {}", a_dlls.stutters);
		if (a_dlls.secs > 0) out += std::format(", {:.1f} a minute", static_cast<double>(a_dlls.stutters) * 60.0 / a_dlls.secs);
		out += "\n";
		for (std::size_t i = 0; i < a_dlls.hitches.size() && i < 15; ++i) {
			const auto& h = a_dlls.hitches[i];
			out += std::format("{}  {:6.0f} ms  {} {:.0f}%{}  [{}]{}\n", h.time, h.ms, h.dll, h.share, h.waiting ? ", waiting (disk, another thread or the graphics card)" : "", h.mod, h.menu ? "  (in a menu)" : "");
		}
		if (a_dlls.frozen) out += std::format("Left out, 5 seconds or longer: {}\n", a_dlls.frozen);
		return out + "\n";
	}

	std::string Text(const Snapshot& a_data, const DllTime::Data& a_dlls, const std::string& a_now, const std::string& a_gameVersion, bool a_scripts)
	{
		double       playSum = 0.0, loadSum = 0.0;
		const auto   play = Sorted(a_data.totals[kPlay], playSum);
		const auto   load = Sorted(a_data.totals[kLoad], loadSum);
		const double secs = a_data.secs[kPlay];
		std::string  out;

		out += std::format("SCRIPT AND DLL LAG REPORT\nMade {} by {} {}, game {}. Recording since {}.\n", a_now, kName, kVersion, a_gameVersion, a_data.started);
		out += std::format("Recorded: {} of play, {} of loading (loading screens and the 45 seconds after each).\n\n", Minutes(secs), Minutes(a_data.secs[kLoad]));

		out += "1. THE SHORT ANSWER\n";
		if (!a_scripts) {
			out += "Scripts: not recorded, because Open Papyrus replaces the script engine.\n";
		} else if (secs < 120) {
			out += "Scripts: not enough play yet. Play 10 minutes or more, with a fight and a town, then make the report again.\n";
		} else {
			const double longPct = 100.0 * a_data.longLine[kPlay] / secs;
			const double average = a_data.waiting[kPlay] / secs;
			const char*  verdict = longPct < 3 ? "Scripts keep up well." : longPct < 12 ? "Scripts fall behind now and then." : "Scripts fall behind a lot. Expect late or missed events.";
			out += std::format("{}\nOn average {:.0f} scripts were waiting. More than 40 were waiting for {:.0f}% of the play time (most at once: {}).\n", verdict, average, longPct, a_data.most[kPlay]);
			std::string top;
			const auto perMod = PerMod(play);
			for (std::size_t i = 0; i < perMod.size() && i < 3 && playSum > 0; ++i) {
				const double share = 100.0 * perMod[i].second / playSum;
				if (share >= 5.0) top += std::format("{}{} ({:.0f}%)", top.empty() ? "" : ", ", perMod[i].first, share);
			}
			if (!top.empty()) out += "Biggest: " + top + ".\n";
			out += "(3% and 12% are this mod's own rough marks, not official limits.)\n";
		}
		if (a_dlls.looks >= 600) {
			std::string top;
			int         n = 0;
			for (const auto& row : DllRows(a_dlls, 1000)) {
				if (row.mod == "the game itself" || row.own < 1.0 || n == 3) continue;
				++n;
				top += std::format("{}{} ({:.1f}%, {:.1f} ms of every frame)", top.empty() ? "" : ", ", row.dll, row.own, row.ms);
			}
			out += top.empty() ? "DLLs: no mod's DLL used 1% or more of the main thread's time.\n" : "DLLs using the most time: " + top + ".\n";
		}
		out += "\n";

		if (playSum > 0) {
			out += "2. WAITING PER MOD, DURING PLAY\n";
			const auto list = PerMod(play);
			double rest = 0.0;
			for (std::size_t i = 0; i < list.size(); ++i) {
				const double share = 100.0 * list[i].second / playSum;
				if (i < 15 && share >= 0.5) out += std::format("{:5.1f}%  {}\n", share, list[i].first);
				else rest += share;
			}
			out += std::format("{:5.1f}%  all other mods together\n\n", rest);

			out += "3. PROBLEM SCRIPTS, DURING PLAY\n";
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
				out += std::format("   Mod:    {}\n", ModFor(item));
				if (!t.selves.empty()) {
					std::string some;
					int         n = 0;
					for (const auto& self : t.selves) {
						if (n++ == 6) break;
						some += (some.empty() ? "" : ", ") + self;
					}
					out += "   Used by: " + Wrap(std::format("{}{} script{}: {}{}", t.selves.size() >= kMaxSelves ? "at least " : "", t.selves.size(), t.selves.size() == 1 ? "" : "s", some, t.selves.size() > 6 ? ", ..." : ""), "           ");
				}
				out += std::format("   Share:  {:.1f}% of all waiting; something of it was always waiting for {:.0f}% of the play time\n", share, 100.0 * t.busySecs / secs);
				out += std::format("   Runs:   {} ({:.1f} a minute), longest {:.1f} s, {} over 1 second\n", t.runs, static_cast<double>(t.runs) * 60.0 / secs, t.worstMs / 1000, t.slowRuns);
				const double held = (std::max)(item.held, 0.001);
				out += std::format("   Waited: {:.0f}% for the game to answer, {:.0f}% behind another script, {:.0f}% to begin\n", 100 * t.ms[kTurn] / held, 100 * t.ms[kLocked] / held, 100 * t.ms[kStart] / held);
				out += "   Why:    " + Wrap(cause.why, "           ");
				out += "   Fix:    " + Wrap(cause.fix, "           ");
			}
			out += "\n";
		}

		out += "4. LONGEST SINGLE WAITS\n";
		if (a_data.slowest.empty()) out += "None over 1 second.\n";
		for (std::size_t i = 0; i < a_data.slowest.size() && i < 15; ++i) {
			const auto& s = a_data.slowest[i];
			out += std::format("{}  {:5.1f} s  {}{}\n", s.time, s.ms / 1000, s.script, s.phase == kLoad ? "  (loading)" : "");
		}

		out += "\n" + DllText(a_dlls);

		if (loadSum > 0) {
			out += "6. AROUND LOADING SCREENS (a long line here is normal)\n";
			for (std::size_t i = 0; i < load.size() && i < 8; ++i) {
				out += std::format("{:5.1f}%  {}  [{}]\n", 100.0 * load[i].held / loadSum, load[i].name, ModFor(load[i]));
			}
		}

		out += "\nHOW TO READ THIS\n"
		       "SCRIPTS: late scripts make things happen late. They do not lower the frame rate.\n"
		       "Waiting is time a script was held up, not computer time. Several scripts wait at once, so the shares matter, not the seconds.\n"
		       "Pauses a script asks for itself (Utility.Wait) are not counted. The fixes are general advice from the numbers; the scripts themselves were not read.\n"
		       "Send a mod's part of this report to its author. Scripts marked Skyrim are often called by a mod.\n"
		       "DLLS: time spent here makes every frame longer. The numbers are estimates from about 10 looks a second; small ones can be off.\n"
		       "Work: the DLL's own code was running. Windows/driver for it: Windows or the graphics driver was busy for it; for an overlay or ENB that hooks\n"
		       "the frame's Present, that is mostly the driver handing over the game's own frame, not the overlay's cost. Through it: it was somewhere in the call chain, which includes the game's own work it hooked or called.\n"
		       "Only the main thread is looked at. Work on other threads and on the graphics card (textures, ENB effects) is not in here.\n";
		return out;
	}
}
