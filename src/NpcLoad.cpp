// (11) NPCs loading in: see NpcLoad.h.

#include "NpcLoad.h"

#include "DllTime.h"

#include <Windows.h>
#include <filesystem>
#include <map>

namespace
{
	enum StepId : std::uint8_t { kClone, kLoad3D, kSteps };
	constexpr const char*   kStepNames[kSteps] = { "ShouldBackgroundClone", "Load3D" };
	constexpr std::size_t   kSlots[kSteps] = { 0x6D, 0x6A };  // Character vtable, the same slots SPID hooks
	// The game's own functions, AE Address Library IDs (1.6.1170: SkyrimSE.exe+0x2E5740 and +0x65E9E0), and the bytes
	// they start with. Only these bytes are copied out for the jump, and only when they are exactly these.
	constexpr std::uint64_t kGameIds[kSteps] = { 19733, 37177 };
	constexpr std::uint8_t  kCloneStart[] = { 0x48, 0x8B, 0x51, 0x60, 0x45, 0x33, 0xC0 };  // mov rdx,[rcx+60h]; xor r8d,r8d
	constexpr std::uint8_t  kLoadStart[] = { 0x48, 0x89, 0x5C, 0x24, 0x08 };              // mov [rsp+8],rbx
	constexpr std::uint8_t  kLoadNext[] = { 0x57, 0x48, 0x83, 0xEC, 0x40 };               // push rdi; sub rsp,40h (checked, not copied)

	using CloneFn = bool (*)(RE::Character*);
	using LoadFn = RE::NiAVObject* (*)(RE::Character*, bool);

	CloneFn        g_clone = nullptr, g_cloneGame = nullptr;
	LoadFn         g_load = nullptr, g_loadGame = nullptr;
	std::uintptr_t g_slotBefore[kSteps]{}, g_ours[kSteps]{};
	std::string    g_hookedBy[kSteps];
	bool           g_gameTimed[kSteps]{};
	bool           g_installed = false;

	thread_local int    t_depth[kSteps]{};
	thread_local double t_gameMs[kSteps]{};

	constexpr std::size_t kNameLen = 40;

	struct Event
	{
		std::uint32_t frame = 0, ref = 0;
		float         hookMs = 0, gameMs = 0;
		std::int16_t  keywords = 0, perks = 0, spells = 0;
		std::uint8_t  step = 0, hour = 0, minute = 0, second = 0;
		bool          main = false, loading = false;
		char          name[kNameLen]{};
	};

	struct Sum
	{
		std::uint64_t calls = 0, mainCalls = 0;
		double        hookMain = 0, hookOther = 0, gameMain = 0, gameOther = 0, worst = 0;
		char          worstName[kNameLen]{};
	};

	constexpr std::size_t kRing = 8192;
	SRWLOCK               g_lock = SRWLOCK_INIT;  // guards what follows; held only to copy a few bytes, never to allocate
	Event                 g_ring[kRing];
	std::uint64_t         g_next = 0;
	Sum                   g_sums[kSteps];
	std::uint64_t         g_npcs = 0;
	int                   g_keywords = 0, g_perks = 0, g_spells = 0;

	double Ms()
	{
		static const double per = [] {
			LARGE_INTEGER f;
			QueryPerformanceFrequency(&f);
			return static_cast<double>(f.QuadPart) / 1000.0;
		}();
		LARGE_INTEGER t;
		QueryPerformanceCounter(&t);
		return static_cast<double>(t.QuadPart) / per;
	}

	struct Counts
	{
		std::int32_t keywords = 0, perks = 0, spells = 0;
	};

	// plain reads of the base form's counts; no C++ objects here (structured exception handling)
	void ReadCounts(RE::TESNPC* a_npc, Counts& a_out)
	{
		__try {
			a_out.keywords = static_cast<std::int32_t>(a_npc->numKeywords);
			a_out.perks = static_cast<std::int32_t>(a_npc->perkCount);
			a_out.spells = a_npc->actorEffects ? static_cast<std::int32_t>(a_npc->actorEffects->numSpells) : 0;
		} __except (EXCEPTION_EXECUTE_HANDLER) {
			a_out = {};
		}
	}

	void CopyName(RE::TESNPC* a_npc, char* a_out)
	{
		__try {
			const char* name = a_npc ? a_npc->GetName() : nullptr;
			std::size_t n = 0;
			for (const char* p = name ? name : ""; *p && n < kNameLen - 1; ++p) a_out[n++] = *p;
			a_out[n] = 0;
		} __except (EXCEPTION_EXECUTE_HANDLER) {
			a_out[0] = 0;
		}
	}

	std::int16_t Clip(std::int32_t a_value) { return static_cast<std::int16_t>((std::clamp)(a_value, -30000, 30000)); }

	void Record(StepId a_step, RE::Character* a_actor, RE::TESNPC* a_npc, double a_totalMs, double a_gameMs, const Counts& a_before)
	{
		Event e;
		e.step = a_step;
		e.ref = a_actor->GetFormID();
		const double hook = (std::max)(0.0, a_totalMs - a_gameMs);
		e.hookMs = static_cast<float>(hook);
		e.gameMs = static_cast<float>(a_gameMs);
		const auto* main = RE::Main::GetSingleton();
		e.main = main && main->threadID == GetCurrentThreadId();
		e.loading = !DllTime::Playing();
		if (auto* state = RE::BSGraphics::State::GetSingleton()) e.frame = *const_cast<volatile std::uint32_t*>(&state->GetFrameCount());
		SYSTEMTIME t{};
		GetLocalTime(&t);
		e.hour = static_cast<std::uint8_t>(t.wHour);
		e.minute = static_cast<std::uint8_t>(t.wMinute);
		e.second = static_cast<std::uint8_t>(t.wSecond);
		if (a_npc) {
			CopyName(a_npc, e.name);
			if (a_step == kClone) {
				Counts after;
				ReadCounts(a_npc, after);
				e.keywords = Clip(after.keywords - a_before.keywords);
				e.perks = Clip(after.perks - a_before.perks);
				e.spells = Clip(after.spells - a_before.spells);
			}
		}

		AcquireSRWLockExclusive(&g_lock);
		g_ring[g_next++ % kRing] = e;
		auto& s = g_sums[a_step];
		++s.calls;
		if (e.main) {
			++s.mainCalls;
			s.hookMain += hook;
			s.gameMain += a_gameMs;
		} else {
			s.hookOther += hook;
			s.gameOther += a_gameMs;
		}
		if (hook > s.worst) {
			s.worst = hook;
			std::memcpy(s.worstName, e.name, kNameLen);
		}
		if (a_step == kClone) {
			++g_npcs;
			g_keywords += (std::max)(0, static_cast<int>(e.keywords));
			g_perks += (std::max)(0, static_cast<int>(e.perks));
			g_spells += (std::max)(0, static_cast<int>(e.spells));
		}
		ReleaseSRWLockExclusive(&g_lock);
	}

	// ---- step 1: ShouldBackgroundClone. SPID distributes here (DistributeManager.cpp, OutfitManager.cpp) ----
	bool CloneGame(RE::Character* a_actor)
	{
		if (t_depth[kClone] == 0) return g_cloneGame(a_actor);
		const double t0 = Ms();
		const bool   result = g_cloneGame(a_actor);
		t_gameMs[kClone] += Ms() - t0;
		return result;
	}

	bool CloneThunk(RE::Character* a_actor)
	{
		if (!a_actor) return g_clone(a_actor);
		auto*  npc = a_actor->GetActorBase();
		Counts before;
		if (npc) ReadCounts(npc, before);
		const double saved = t_gameMs[kClone];
		t_gameMs[kClone] = 0;
		++t_depth[kClone];
		const double t0 = Ms();
		const bool   result = g_clone(a_actor);
		const double took = Ms() - t0;
		--t_depth[kClone];
		const double game = t_gameMs[kClone];
		t_gameMs[kClone] = saved;
		Record(kClone, a_actor, a_actor->GetActorBase(), took, game, before);
		return result;
	}

	// ---- step 2: Load3D. SPID puts on distributed outfits here, before the game loads the models ----
	RE::NiAVObject* LoadGame(RE::Character* a_actor, bool a_background)
	{
		if (t_depth[kLoad3D] == 0) return g_loadGame(a_actor, a_background);
		const double t0 = Ms();
		auto*        result = g_loadGame(a_actor, a_background);
		t_gameMs[kLoad3D] += Ms() - t0;
		return result;
	}

	RE::NiAVObject* LoadThunk(RE::Character* a_actor, bool a_background)
	{
		if (!a_actor) return g_load(a_actor, a_background);
		const double saved = t_gameMs[kLoad3D];
		t_gameMs[kLoad3D] = 0;
		++t_depth[kLoad3D];
		const double t0 = Ms();
		auto*        result = g_load(a_actor, a_background);
		const double took = Ms() - t0;
		--t_depth[kLoad3D];
		const double game = t_gameMs[kLoad3D];
		t_gameMs[kLoad3D] = saved;
		Record(kLoad3D, a_actor, a_actor->GetActorBase(), took, game, {});
		return result;
	}

	std::string ModuleOf(std::uintptr_t a_address)
	{
		HMODULE module = nullptr;
		if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, reinterpret_cast<LPCWSTR>(a_address), &module)) {
			return "(code made while the game runs)";
		}
		if (module == GetModuleHandleW(nullptr)) return {};
		wchar_t path[MAX_PATH]{};
		GetModuleFileNameW(module, path, MAX_PATH);
		return std::filesystem::path(path).filename().string();
	}

	// a jump at the start of the game's own function, so its part can be timed apart. a_copy bytes are run from a copy,
	// then the copy jumps back behind them.
	std::uintptr_t TimeGamePart(StepId a_step, const std::uint8_t* a_start, std::size_t a_copy, const std::uint8_t* a_next, std::size_t a_nextLen, std::uintptr_t a_thunk)
	{
		if (!REL::Module::IsAE()) return 0;
		const auto  address = REL::ID(kGameIds[a_step]).address();
		const auto* bytes = reinterpret_cast<const std::uint8_t*>(address);
		if (std::memcmp(bytes, a_start, a_copy) != 0 || (a_next && std::memcmp(bytes + a_copy, a_next, a_nextLen) != 0)) {
			logger::warn("NPC loading: the game's {} does not start as expected (another mod changed it?): its part is not timed apart", kStepNames[a_step]);
			return 0;
		}
		auto& trampoline = SKSE::GetTrampoline();
		auto* stub = static_cast<std::uint8_t*>(trampoline.allocate(a_copy + 14));
		std::memcpy(stub, bytes, a_copy);
		stub[a_copy] = 0xFF;  // jmp [rip+0]
		stub[a_copy + 1] = 0x25;
		std::memset(stub + a_copy + 2, 0, 4);
		const std::uintptr_t back = address + a_copy;
		std::memcpy(stub + a_copy + 6, &back, 8);
		trampoline.write_branch<5>(address, a_thunk);
		return reinterpret_cast<std::uintptr_t>(stub);
	}
}

namespace NpcLoad
{
	void Install()
	{
		if (g_installed) return;
		REL::Relocation<std::uintptr_t> vtable{ RE::VTABLE_Character[0] };
		const auto*                     slots = reinterpret_cast<const std::uintptr_t*>(vtable.address());
		for (std::size_t i = 0; i < kSteps; ++i) {
			g_slotBefore[i] = slots[kSlots[i]];
			g_hookedBy[i] = ModuleOf(g_slotBefore[i]);
		}
		// the game's own part first, while nothing can call it
		if (const auto stub = TimeGamePart(kClone, kCloneStart, sizeof(kCloneStart), nullptr, 0, reinterpret_cast<std::uintptr_t>(&CloneGame))) {
			g_cloneGame = reinterpret_cast<CloneFn>(stub);
			g_gameTimed[kClone] = true;
		}
		if (const auto stub = TimeGamePart(kLoad3D, kLoadStart, sizeof(kLoadStart), kLoadNext, sizeof(kLoadNext), reinterpret_cast<std::uintptr_t>(&LoadGame))) {
			g_loadGame = reinterpret_cast<LoadFn>(stub);
			g_gameTimed[kLoad3D] = true;
		}
		g_clone = reinterpret_cast<CloneFn>(vtable.write_vfunc(kSlots[kClone], &CloneThunk));
		g_load = reinterpret_cast<LoadFn>(vtable.write_vfunc(kSlots[kLoad3D], &LoadThunk));
		g_ours[kClone] = reinterpret_cast<std::uintptr_t>(&CloneThunk);
		g_ours[kLoad3D] = reinterpret_cast<std::uintptr_t>(&LoadThunk);
		g_installed = true;
		for (std::size_t i = 0; i < kSteps; ++i) {
			logger::info("NPC loading: Character::{} watched; hooked by {}; the game's own part {}", kStepNames[i], g_hookedBy[i].empty() ? "no mod" : g_hookedBy[i],
				g_gameTimed[i] ? "timed apart" : "not timed apart");
		}
	}

	void Restart()
	{
		AcquireSRWLockExclusive(&g_lock);
		g_next = 0;
		for (auto& s : g_sums) s = {};
		g_npcs = 0;
		g_keywords = g_perks = g_spells = 0;
		ReleaseSRWLockExclusive(&g_lock);
	}

	Data Get(const std::vector<std::pair<std::uint32_t, double>>& a_stutters)
	{
		Data out;
		out.installed = g_installed;
		if (!g_installed) return out;

		std::vector<Event> events;
		Sum                sums[kSteps];
		{
			std::vector<Event> copy;
			copy.reserve(kRing);
			AcquireSRWLockShared(&g_lock);
			const std::uint64_t count = (std::min)(g_next, static_cast<std::uint64_t>(kRing));
			for (std::uint64_t i = g_next - count; i < g_next; ++i) copy.push_back(g_ring[i % kRing]);
			for (std::size_t i = 0; i < kSteps; ++i) sums[i] = g_sums[i];
			out.npcs = g_npcs;
			out.keywords = g_keywords;
			out.perks = g_perks;
			out.spells = g_spells;
			ReleaseSRWLockShared(&g_lock);
			events = std::move(copy);
		}

		const auto* slots = reinterpret_cast<const std::uintptr_t*>(REL::Relocation<std::uintptr_t>{ RE::VTABLE_Character[0] }.address());
		for (std::size_t i = 0; i < kSteps; ++i) {
			Step s;
			s.name = kStepNames[i];
			s.hookedBy = g_hookedBy[i];
			if (slots[kSlots[i]] != g_ours[i]) s.hookedAfter = ModuleOf(slots[kSlots[i]]);
			s.gameTimed = g_gameTimed[i];
			s.calls = sums[i].calls;
			s.mainCalls = sums[i].mainCalls;
			s.hookMsMain = sums[i].hookMain;
			s.hookMsOther = sums[i].hookOther;
			s.gameMsMain = sums[i].gameMain;
			s.gameMsOther = sums[i].gameOther;
			s.worstMs = sums[i].worst;
			s.worstNpc = sums[i].worstName;
			out.hookMain += s.hookMsMain;
			out.hookOther += s.hookMsOther;
			out.gameMain += s.gameMsMain;
			out.gameOther += s.gameMsOther;
			out.steps.push_back(std::move(s));
		}

		std::map<std::uint32_t, double> stutters(a_stutters.begin(), a_stutters.end());
		std::map<std::uint32_t, Frame>                      frames;
		std::map<std::uint32_t, std::vector<std::uint32_t>> refs;
		for (const auto& e : events) {
			if (e.step == kClone) ++out.kept;
			auto& f = frames[e.frame];
			if (f.time.empty()) {
				f.frame = e.frame;
				f.time = std::format("{:02}:{:02}:{:02}", e.hour, e.minute, e.second);
			}
			auto& seen = refs[e.frame];
			if (std::ranges::find(seen, e.ref) == seen.end()) {
				seen.push_back(e.ref);
				++f.npcs;
				const std::string name = e.name[0] ? e.name : std::format("{:08X}", e.ref);
				if (f.names.size() < 6 && std::ranges::find(f.names, name) == f.names.end()) f.names.push_back(name);
			}
			(e.main ? f.hookMain : f.hookOther) += e.hookMs;
			(e.main ? f.gameMain : f.gameOther) += e.gameMs;
			f.keywords += (std::max)(0, static_cast<int>(e.keywords));
			f.perks += (std::max)(0, static_cast<int>(e.perks));
			f.spells += (std::max)(0, static_cast<int>(e.spells));
			f.loading = f.loading || e.loading;
		}
		for (auto& [frame, f] : frames) {
			if (const auto it = stutters.find(frame); it != stutters.end()) f.stutterMs = it->second;
			out.frames.push_back(std::move(f));
		}
		// stutters first (longest first), then the frames with the most hook time and main-thread time
		std::ranges::sort(out.frames, [](const Frame& a, const Frame& b) {
			if ((a.stutterMs > 0) != (b.stutterMs > 0)) return a.stutterMs > 0;
			if (a.stutterMs != b.stutterMs) return a.stutterMs > b.stutterMs;
			return a.hookMain + a.hookOther + a.gameMain > b.hookMain + b.hookOther + b.gameMain;
		});
		if (out.frames.size() > 25) out.frames.resize(25);
		return out;
	}
}
