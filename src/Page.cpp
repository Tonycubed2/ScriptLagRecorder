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

	void __stdcall Render()
	{
		Recorder::PageShown();
		const auto status = Recorder::GetStatus();
		switch (status) {
		case Recorder::Status::kOpenPapyrus:
			im::TextColored(kRed, "%s", "Open Papyrus is loaded. It replaces the script engine, so nothing can be recorded.");
			return;
		case Recorder::Status::kFailed:
			im::TextColored(kRed, "%s", "The recorder could not start. See ScriptLagRecorder.log.");
			return;
		default:
			break;
		}

		bool on = status == Recorder::Status::kRecording;
		if (im::Checkbox("Record while I play", &on)) Recorder::SetOn(on);
		im::SameLine();
		if (on) im::TextColored(kGreen, "%s", "Recording");
		else im::TextColored(kYellow, "%s", "Off");

		double     minutes = 0.0, longPct = 0.0;
		const auto rows = Recorder::LiveRows(minutes, longPct);
		const auto line = std::format("{:.1f} minutes of play recorded. A long line of waiting scripts for {:.0f}% of it.", minutes, longPct);
		im::TextUnformatted(line.c_str());

		const bool working = Recorder::Working();
		im::BeginDisabled(working);
		if (im::Button(working ? "Working..." : "Make a report")) Recorder::AskReport();
		im::EndDisabled();
		im::SameLine();
		if (im::Button("Start over")) Recorder::AskRestart();
		im::SetItemTooltip("%s", "Forgets what was counted so far, for a clean test.");
		im::SameLine();
		if (im::Button("Open the report folder")) {
			ShellExecuteW(nullptr, L"open", Recorder::Folder().c_str(), nullptr, nullptr, SW_SHOWNORMAL);
		}

		std::string path;
		const auto  report = Recorder::LastReport(path);
		if (!report.empty()) {
			im::SameLine();
			if (im::Button("Copy the report")) im::SetClipboardText(report.c_str());
		}
		im::Separator();

		if (im::CollapsingHeader("Heaviest scripts now", im::ImGuiTreeNodeFlags_DefaultOpen)) {
			if (rows.empty()) {
				im::TextUnformatted("Nothing yet. Play for a few minutes.");
			} else if (im::BeginTable("heavy", 6, im::ImGuiTableFlags_RowBg | im::ImGuiTableFlags_Borders | im::ImGuiTableFlags_Resizable)) {
				im::TableSetupColumn("Script", im::ImGuiTableColumnFlags_WidthStretch, 3.0f);
				im::TableSetupColumn("Mod", im::ImGuiTableColumnFlags_WidthStretch, 2.4f);
				im::TableSetupColumn("Waiting", im::ImGuiTableColumnFlags_WidthStretch, 0.8f);
				im::TableSetupColumn("Runs a minute", im::ImGuiTableColumnFlags_WidthStretch, 1.0f);
				im::TableSetupColumn("Longest", im::ImGuiTableColumnFlags_WidthStretch, 0.8f);
				im::TableSetupColumn("Why", im::ImGuiTableColumnFlags_WidthStretch, 2.4f);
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
					cell(std::format("{:.1f} s", row.worstSecs));
					cell(row.cause);
				}
				im::EndTable();
			}
		}

		if (!report.empty() && im::CollapsingHeader("The report", im::ImGuiTreeNodeFlags_DefaultOpen)) {
			im::PushTextWrapPos(0.0f);
			im::TextColored(kGreen, "Saved: %s", path.c_str());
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
		SKSEMenuFramework::SetSection("Script Lag Recorder");
		SKSEMenuFramework::AddSectionItem("Script load", Render);
		logger::info("Page added to the F1 menu");
	}
}
