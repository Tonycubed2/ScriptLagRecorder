// Which mod a script file belongs to.
// Mod Organizer 2 shows the game one merged Data folder. Windows still knows where a file really is once it is mapped
// into memory, so the real folder (the mod's own folder) is asked for that way. Vortex and manual installs put the file
// in Data itself: then only "Data folder" or the archive's name can be given.

#include "Data.h"
#include "SkyUi.h"

#include <Psapi.h>
#include <Windows.h>

namespace
{
	std::mutex                                                g_lock;
	std::unordered_map<std::string, std::string>              g_names;
	std::unordered_map<std::string, std::vector<std::string>> g_archives;  // script -> archives that hold it
	std::unordered_map<std::string, std::string>              g_archiveMod;
	bool                                                      g_indexed = false;

	std::string Lower(std::string a_text)
	{
		for (auto& c : a_text) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
		return a_text;
	}

	std::string Utf8(const std::wstring& a_text)
	{
		if (a_text.empty()) return {};
		const int   n = WideCharToMultiByte(CP_UTF8, 0, a_text.data(), static_cast<int>(a_text.size()), nullptr, 0, nullptr, nullptr);
		std::string out(static_cast<std::size_t>(n), '\0');
		WideCharToMultiByte(CP_UTF8, 0, a_text.data(), static_cast<int>(a_text.size()), out.data(), n, nullptr, nullptr);
		return out;
	}

	std::wstring RealPath(const std::filesystem::path& a_path)
	{
		std::wstring out;
		const HANDLE file = CreateFileW(a_path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, 0, nullptr);
		if (file == INVALID_HANDLE_VALUE) return out;
		if (const HANDLE map = CreateFileMappingW(file, nullptr, PAGE_READONLY, 0, 0, nullptr)) {
			if (void* view = MapViewOfFile(map, FILE_MAP_READ, 0, 0, 1)) {
				wchar_t     buf[2048]{};
				const DWORD n = K32GetMappedFileNameW(GetCurrentProcess(), view, buf, 2047);
				out.assign(buf, n);
				UnmapViewOfFile(view);
			}
			CloseHandle(map);
		}
		CloseHandle(file);
		return out;
	}

	// ...\<mod folder>\<a_levels more>: the mod folder's name; empty when that is the game's Data folder
	std::string FolderAbove(const std::wstring& a_real, int a_levels)
	{
		std::filesystem::path p(a_real);
		for (int i = 0; i < a_levels; ++i) p = p.parent_path();
		const std::string name = Utf8(p.filename().wstring());
		return Lower(name) == "data" ? std::string{} : name;
	}

	void ReadArchive(const std::filesystem::path& a_path)
	{
		std::ifstream in(a_path, std::ios::binary);
		std::array<std::uint32_t, 9> h{};
		if (!in.read(reinterpret_cast<char*>(h.data()), 36) || h[0] != 0x00415342 || (h[1] != 104 && h[1] != 105)) return;
		const std::uint64_t folders = h[4], files = h[5], folderNames = h[6], fileNames = h[7];
		if (!(h[3] & 2) || fileNames > 64u * 1024 * 1024) return;  // no file names inside
		const std::uint64_t at = h[2] + folders * (h[1] == 105 ? 24 : 16) + folderNames + folders + files * 16;
		std::string         names(static_cast<std::size_t>(fileNames), '\0');
		if (!in.seekg(static_cast<std::streamoff>(at)) || !in.read(names.data(), static_cast<std::streamsize>(names.size()))) return;
		const std::string archive = Utf8(a_path.filename().wstring());
		for (std::size_t i = 0; i < names.size();) {
			const std::size_t e = (std::min)(names.find('\0', i), names.size());
			if (e - i > 4 && Lower(names.substr(e - 4, 4)) == ".pex") g_archives[Lower(names.substr(i, e - 4 - i))].push_back(archive);
			i = e + 1;
		}
	}

	void Index()
	{
		g_indexed = true;
		std::error_code ec;
		for (const auto& entry : std::filesystem::directory_iterator("Data", ec)) {
			if (Lower(entry.path().extension().string()) != ".bsa") continue;
			try {
				ReadArchive(entry.path());
			} catch (const std::exception& e) {
				logger::warn("archive not read: {}", e.what());
			}
		}
		logger::info("{} scripts found inside archives", g_archives.size());
	}

	bool BaseArchive(const std::string& a_lower) { return a_lower.starts_with("skyrim - ") || a_lower.starts_with("_resourcepack"); }

	// the mods whose archives hold this script, "A / B"; a_onlySkyUI: SkyUI's own archive is the only one
	std::string ArchiveMods(const std::string& a_lower, bool& a_base, bool& a_onlySkyUI)
	{
		a_base = a_onlySkyUI = false;
		if (!g_indexed) Index();
		const auto it = g_archives.find(a_lower);
		if (it == g_archives.end()) return {};
		std::string out;
		bool        others = false;
		for (const auto& archive : it->second) {
			const auto low = Lower(archive);
			if (BaseArchive(low)) {
				a_base = true;
				continue;
			}
			(low == SkyUi::kArchive ? a_onlySkyUI : others) = true;
			auto& mod = g_archiveMod[low];
			if (mod.empty()) {
				const auto folder = FolderAbove(RealPath(std::filesystem::path("Data") / archive), 1);
				mod = folder.empty() ? archive : folder;
			}
			if (out.find(mod) == std::string::npos) out += (out.empty() ? "" : " / ") + mod;
		}
		if (others) a_onlySkyUI = false;
		return out;
	}

	std::string SkyUiLabel(const std::string& a_lower, const std::string& a_from)
	{
		return SkyUi::IsMenu(a_lower) ? tf("SkyUI mod menus (files from {})", a_from) : tf("SkyUI (files from {})", a_from);
	}

	std::string Find(const std::string& a_lower)
	{
		const std::filesystem::path loose = std::filesystem::path("Data") / "Scripts" / (a_lower + ".pex");
		const bool                  skyUi = SkyUi::Owns(a_lower);
		if (const auto real = RealPath(loose); !real.empty()) {
			const auto mod = FolderAbove(real, 2);
			if (!mod.empty()) {
				// (12) SkyUI's own script: SkyUI's name when its own folder supplies it, else SkyUI "files from" the other mod
				if (!skyUi || mod == FolderAbove(RealPath(std::filesystem::path("Data") / SkyUi::kArchive), 1)) return mod;
				return SkyUiLabel(a_lower, mod);
			}
		}
		std::error_code ec;
		const bool      inData = std::filesystem::exists(loose, ec);
		if (skyUi && inData) return SkyUiLabel(a_lower, tr("Data folder"));  // a loose file wins over SkyUI's archive
		bool       base = false, onlySkyUi = false;
		const auto out = ArchiveMods(a_lower, base, onlySkyUi);
		if (!out.empty()) return skyUi && !onlySkyUi ? SkyUiLabel(a_lower, out) : out;
		if (!base) return inData ? tr("Data folder (loose file)") : tr("not found");
		return inData ? tr("Skyrim (a loose copy in the Data folder)") : tr("Skyrim (base game)");
	}
}

namespace ModNames
{
	std::string OfDll(void* a_module, const std::string& a_name)
	{
		const std::string key = "*" + Lower(a_name);
		std::scoped_lock  l(g_lock);
		if (const auto it = g_names.find(key); it != g_names.end()) return it->second;
		std::string name = tr("not found");
		try {
			wchar_t     buf[2048]{};
			const DWORD n = K32GetMappedFileNameW(GetCurrentProcess(), a_module, buf, 2047);
			// ...\<mod folder>\SKSE\Plugins\x.dll
			const std::filesystem::path path(std::wstring(buf, n));
			const auto                  parent = Lower(Utf8(path.parent_path().filename().wstring()));
			const auto                  above = Lower(Utf8(path.parent_path().parent_path().filename().wstring()));
			if (parent == "plugins" && above == "skse") {
				const auto mod = FolderAbove(path.wstring(), 3);
				name = mod.empty() ? tr("Data folder") : mod;
			} else {
				std::string up;
				for (auto p = path; p.has_parent_path() && p != p.parent_path(); p = p.parent_path()) {
					if (Lower(Utf8(p.filename().wstring())) == "skse") {
						up = FolderAbove(p.wstring(), 1);
						if (up.empty()) up = tr("Data folder");
						break;
					}
				}
				name = !up.empty() ? up : n ? tf("in the folder {}", Utf8(path.parent_path().filename().wstring())) : std::string(tr("not found"));
			}
		} catch (const std::exception& e) {
			logger::warn("mod of {} not found: {}", a_name, e.what());
		}
		return g_names[key] = name;
	}
}

namespace ModNames
{
	std::string Of(const std::string& a_script)
	{
		const std::string low = Lower(a_script);
		std::scoped_lock  l(g_lock);
		if (const auto it = g_names.find(low); it != g_names.end()) return it->second;
		std::string name;
		try {
			name = Find(low);
		} catch (const std::exception& e) {
			logger::warn("mod of {} not found: {}", low, e.what());
			name = tr("not found");
		}
		return g_names[low] = name;
	}
}
