// The page in the F1 menu (SKSE Menu Framework).

#include "Data.h"

#include <Windows.h>
#include <shellapi.h>

#include "SKSEMenuFramework.h"

namespace
{
	namespace im = ImGuiMCP;

	const im::ImVec4 kGreen{ 0.55f, 0.9f, 0.55f, 1.0f };
	const im::ImVec4 kRed{ 1.0f, 0.55f, 0.45f, 1.0f };
	const im::ImVec4 kYellow{ 1.0f, 0.85f, 0.35f, 1.0f };

	// a translated label with a fixed ImGui id, so switching the language keeps what is open
	std::string Id(const char* a_en, const char* a_id) { return std::string(tr(a_en)) + "###" + a_id; }

	void LanguageBox()
	{
		static std::vector<Lang::Language> list;
		static int                         shownFor = -1;
		if (shownFor < 0 || im::IsWindowAppearing()) {
			list = Lang::Available();
			shownFor = 1;
		}
		std::string current = Lang::Current();
		const char* name = current.c_str();
		for (const auto& l : list) if (l.code == current) name = l.name.c_str();
		im::SetNextItemWidth(220.0f);
		if (im::BeginCombo(Id("Language", "lang").c_str(), name)) {
			for (const auto& l : list) {
				if (im::Selectable(l.name.c_str(), l.code == current)) Recorder::SetLanguage(l.code);
			}
			im::EndCombo();
		}
		if (current != "en") {
			im::SameLine();
			im::TextDisabled("%s", Lang::LoadNote().c_str());
		}
	}

	void __stdcall Render()
	{
		Recorder::PageShown();
		LanguageBox();
		const auto status = Recorder::GetStatus();
		switch (status) {
		case Recorder::Status::kOpenPapyrus:
			im::TextColored(kRed, "%s", tr("Open Papyrus is loaded. It replaces the script engine, so only DLL time is recorded."));
			break;
		case Recorder::Status::kFailed:
			im::TextColored(kRed, "%s", tr("The recorder could not start. See ScriptLagRecorder.log."));
			return;
		default:
			break;
		}

		if (status != Recorder::Status::kOpenPapyrus) {
			bool on = status == Recorder::Status::kRecording;
			if (im::Checkbox(Id("Record script lag", "rec").c_str(), &on)) Recorder::SetOn(on);
			im::SameLine();
		}
		if (DllTime::Running()) {
			bool dlls = DllTime::IsOn();
			if (im::Checkbox(Id("Record DLL time", "dll").c_str(), &dlls)) Recorder::SetDllsOn(dlls);
			im::SetItemTooltip("%s", tr("Looks about 10 times a second at which DLL the game is busy in."));
		} else {
			im::TextColored(kYellow, "%s", tr("DLL time could not be started"));
		}

		double     minutes = 0.0, longPct = 0.0;
		const auto rows = Recorder::LiveRows(minutes, longPct);
		const auto line = tf("{:.1f} minutes of play recorded. A long line of waiting scripts for {:.0f}% of it.", minutes, longPct);
		im::TextUnformatted(line.c_str());
		DllTime::Data sums;
		const auto    dlls = Recorder::LiveDlls(sums);
		const auto    frame = tf("{} looks at the DLLs. A normal frame takes {:.1f} ms. {} stutters.", sums.looks, sums.frameMs, sums.stutters);
		im::TextUnformatted(frame.c_str());

		const bool working = Recorder::Working();
		im::BeginDisabled(working);
		if (im::Button((working ? Id("Working...", "report") : Id("Make a report", "report")).c_str())) Recorder::AskReport();
		im::EndDisabled();
		im::SameLine();
		if (im::Button(Id("Start over", "restart").c_str())) Recorder::AskRestart();
		im::SetItemTooltip("%s", tr("Forgets what was counted so far, for a clean test."));
		im::SameLine();
		if (im::Button(Id("Open the report folder", "folder").c_str())) {
			ShellExecuteW(nullptr, L"open", Recorder::Folder().c_str(), nullptr, nullptr, SW_SHOWNORMAL);
		}

		std::string path;
		const auto  report = Recorder::LastReport(path);
		if (!report.empty()) {
			im::SameLine();
			if (im::Button(Id("Copy the report", "copy").c_str())) im::SetClipboardText(report.c_str());
		}
		im::Separator();

		if (im::CollapsingHeader(Id("Heaviest scripts now", "heavy").c_str(), im::ImGuiTreeNodeFlags_DefaultOpen)) {
			if (rows.empty()) {
				im::TextUnformatted(tr("Nothing yet. Play for a few minutes."));
			} else {
				im::TextUnformatted(tr("These are shares of script waiting, not CPU or FPS."));
				if (minutes >= 2.0 && longPct < 3.0) im::TextUnformatted(tr("Scripts keep up, so these shares do not matter."));
			}
			if (!rows.empty() && im::BeginTable("heavy", 6, im::ImGuiTableFlags_RowBg | im::ImGuiTableFlags_Borders | im::ImGuiTableFlags_Resizable)) {
				im::TableSetupColumn(tr("Script"), im::ImGuiTableColumnFlags_WidthStretch, 3.0f);
				im::TableSetupColumn(tr("Mod"), im::ImGuiTableColumnFlags_WidthStretch, 2.4f);
				im::TableSetupColumn(tr("Waiting"), im::ImGuiTableColumnFlags_WidthStretch, 0.8f);
				im::TableSetupColumn(tr("Runs a minute"), im::ImGuiTableColumnFlags_WidthStretch, 1.0f);
				im::TableSetupColumn(tr("Longest"), im::ImGuiTableColumnFlags_WidthStretch, 0.8f);
				im::TableSetupColumn(tr("Why"), im::ImGuiTableColumnFlags_WidthStretch, 2.4f);
				im::TableHeadersRow();
				for (const auto& row : rows) {
					const auto cell = [](const std::string& a_text) {
						im::TableNextColumn();
						im::PushTextWrapPos(0.0f);
						im::TextUnformatted(a_text.c_str());
						im::PopTextWrapPos();
					};
					im::TableNextRow();
					cell(row.script);
					cell(row.mod);
					cell(std::format("{:.0f}%", row.share));
					cell(std::format("{:.0f}", row.perMinute));
					cell(tf("{:.1f} s", row.worstSecs));
					cell(row.cause);
				}
				im::EndTable();
			}
		}

		if (im::CollapsingHeader(Id("DLLs using the most time", "dlls").c_str(), im::ImGuiTreeNodeFlags_DefaultOpen)) {
			if (dlls.empty()) {
				im::TextUnformatted(tr("Nothing yet. Play for a few minutes."));
			} else if (im::BeginTable("dlls", 7, im::ImGuiTableFlags_RowBg | im::ImGuiTableFlags_Borders | im::ImGuiTableFlags_Resizable)) {
				im::TableSetupColumn(tr("DLL"), im::ImGuiTableColumnFlags_WidthStretch, 2.2f);
				im::TableSetupColumn(tr("Mod"), im::ImGuiTableColumnFlags_WidthStretch, 2.8f);
				im::TableSetupColumn(tr("Work"), im::ImGuiTableColumnFlags_WidthStretch, 0.8f);
				im::TableSetupColumn(tr("Of every frame"), im::ImGuiTableColumnFlags_WidthStretch, 1.0f);
				im::TableSetupColumn(tr("Windows/driver for it"), im::ImGuiTableColumnFlags_WidthStretch, 1.1f);
				im::TableSetupColumn(tr("Busiest in stutters"), im::ImGuiTableColumnFlags_WidthStretch, 1.1f);
				im::TableSetupColumn(tr("Other threads"), im::ImGuiTableColumnFlags_WidthStretch, 1.0f);
				im::TableHeadersRow();
				for (const auto& row : dlls) {
					const auto cell = [](const std::string& a_text) {
						im::TableNextColumn();
						im::PushTextWrapPos(0.0f);
						im::TextUnformatted(a_text.c_str());
						im::PopTextWrapPos();
					};
					im::TableNextRow();
					cell(row.dll);
					cell(row.mod);
					cell(std::format("{:.1f}%", row.own));
					cell(tf("{:.2f} ms", row.ms));
					cell(std::format("{:.1f}%", row.calls));
					cell(std::format("{}", row.stutters));
					cell(std::format("{:.1f}%", row.other));
				}
				im::EndTable();
			}
		}

		// (11) NPCs loading in: SPID and the other mods hooked into it
		if (im::CollapsingHeader(Id("NPCs loading in (SPID and other hooks)", "npcs").c_str(), im::ImGuiTreeNodeFlags_DefaultOpen)) {
			const auto npcs = Recorder::LiveNpcs();
			if (!npcs.installed) {
				im::TextColored(kYellow, "%s", tr("Not watched. See ScriptLagRecorder.log."));
			} else {
				for (const auto& s : npcs.steps) {
					const auto text = tf("Character::{}: {}", s.name, s.hookedBy.empty() ? std::string(tr("no mod hooks it")) : tf("hooked by {}", s.hookedBy));
					im::TextUnformatted(text.c_str());
				}
				if (npcs.npcs == 0) {
					im::TextUnformatted(tr("No NPC has loaded in yet."));
				} else {
					const auto by = Report::HookName(npcs);
					const auto line = tf("{} NPCs loaded in. Time in {}: {:.0f} ms on the main thread, {:.0f} ms on the game's loader threads.", npcs.npcs, by, npcs.hookMain, npcs.hookOther);
					im::PushTextWrapPos(0.0f);
					im::TextUnformatted(line.c_str());
					const auto game = tf("The game's own work in the same steps (loading body, armour and weapon models): {:.0f} ms on the main thread, {:.0f} ms on loader threads.", npcs.gameMain, npcs.gameOther);
					im::TextUnformatted(game.c_str());
					im::PopTextWrapPos();
					if (!npcs.frames.empty() && im::BeginTable("npcs", 7, im::ImGuiTableFlags_RowBg | im::ImGuiTableFlags_Borders | im::ImGuiTableFlags_Resizable)) {
						im::TableSetupColumn(tr("Time"), im::ImGuiTableColumnFlags_WidthStretch, 0.8f);
						im::TableSetupColumn(tr("Stutter"), im::ImGuiTableColumnFlags_WidthStretch, 0.8f);
						im::TableSetupColumn(tr("NPCs"), im::ImGuiTableColumnFlags_WidthStretch, 0.5f);
						im::TableSetupColumn(tr("Hooks, main thread"), im::ImGuiTableColumnFlags_WidthStretch, 1.0f);
						im::TableSetupColumn(tr("Hooks, loader threads"), im::ImGuiTableColumnFlags_WidthStretch, 1.0f);
						im::TableSetupColumn(tr("Game's loading, main thread"), im::ImGuiTableColumnFlags_WidthStretch, 1.1f);
						im::TableSetupColumn(tr("Which NPCs"), im::ImGuiTableColumnFlags_WidthStretch, 3.0f);
						im::TableHeadersRow();
						for (const auto& f : npcs.frames) {
							std::string names;
							for (const auto& n : f.names) names += (names.empty() ? "" : ", ") + n;
							if (f.npcs > f.names.size()) names += ", ...";
							im::TableNextRow();
							const auto cell = [](const std::string& a_text, bool a_red = false) {
								im::TableNextColumn();
								im::PushTextWrapPos(0.0f);
								if (a_red) im::TextColored(kRed, "%s", a_text.c_str());
								else im::TextUnformatted(a_text.c_str());
								im::PopTextWrapPos();
							};
							cell(f.time);
							cell(f.stutterMs > 0 ? tf("{:.0f} ms", f.stutterMs) : std::string(f.loading ? tr("loading screen") : "-"), f.stutterMs > 0);
							cell(std::format("{}", f.npcs));
							cell(tf("{:.1f} ms", f.hookMain), f.hookMain >= 5.0);
							cell(tf("{:.1f} ms", f.hookOther));
							cell(tf("{:.1f} ms", f.gameMain), f.gameMain >= 10.0);
							cell(names);
						}
						im::EndTable();
					}
				}
			}
		}

		if (!report.empty() && im::CollapsingHeader(Id("The report", "report").c_str(), im::ImGuiTreeNodeFlags_DefaultOpen)) {
			im::PushTextWrapPos(0.0f);
			im::TextColored(kGreen, "%s", tf("Saved: {}", path).c_str());
			im::TextUnformatted(report.c_str());
			im::PopTextWrapPos();
		}
	}
}

namespace Page
{
	void Register()
	{
		if (!GetModuleHandleW(L"SKSEMenuFramework.dll")) {
			logger::warn("SKSE Menu Framework is not loaded: no F1 page. A report is still written when a recording is saved.");
			return;
		}
		SKSEMenuFramework::SetSection(kName);
		SKSEMenuFramework::AddSectionItem("Lag", Render);
		logger::info("Page added to the F1 menu");
	}
}
