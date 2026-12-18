// Checks StackSampler: right call chain, busy/waiting, no freeze while the watched thread requests memory all the time.
#include "../src/StackSampler.h"
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <malloc.h>
#include <string>
#include <thread>
#include <vector>
std::atomic<int> g_mode{ 0 }; std::atomic<bool> g_stop{ false }; std::atomic<std::uint64_t> g_work{ 0 }; volatile double g_sink = 0; 
#define NI __declspec(noinline)
NI void Busy() { double x = 1; for (int i = 0; i < 20000; ++i) x = std::sqrt(x + i); g_sink = g_sink + x; }
NI void Frame(int n) { auto* p = static_cast<volatile char*>(_alloca(64 + (n % 7) * 48)); p[0] = 1; Busy(); g_sink = g_sink + p[0]; }  // uses a frame register
NI int __cdecl Cmp(const void* a, const void* b) { if (g_mode == 1) Frame(*static_cast<const int*>(a)); return *static_cast<const int*>(a) - *static_cast<const int*>(b); }
NI void Sorter() { int v[8] = { 5, 3, 7, 1, 8, 2, 6, 4 }; std::qsort(v, 8, sizeof(int), Cmp); g_sink = g_sink + v[0]; }
NI void Sleeper() { Sleep(1); g_sink = g_sink + 1; }
NI void Heap() { std::vector<std::string> v; for (int i = 0; i < 200; ++i) v.emplace_back(100 + i, 'x'); g_sink = g_sink + static_cast<double>(v.size()); }
NI void Loop() { while (!g_stop) { switch (g_mode) { case 1: Sorter(); break; case 2: Sleeper(); break; default: Heap(); } ++g_work; } }
bool In(std::uint64_t a, void* f) { DWORD64 b = 0; auto* e = RtlLookupFunctionEntry(a, &b, nullptr); DWORD64 c = 0; auto* g = RtlLookupFunctionEntry(reinterpret_cast<DWORD64>(f), &c, nullptr); return e && e == g; }
int main()
{
	std::atomic<std::uintptr_t> top{ 0 }; std::atomic<DWORD> id{ 0 };
	std::thread w([&] { ULONG_PTR lo, hi; GetCurrentThreadStackLimits(&lo, &hi); top = hi; id = GetCurrentThreadId(); Loop(); });
	while (!id) Sleep(1);
	if (!StackSampler::Attach(id, top)) { puts("attach failed"); return 1; }
	int bad = 0;
	StackSampler::Shot s;
	for (int mode : { 1, 2, 0 }) {
		g_mode = mode; Sleep(50);
		const int n = mode == 0 ? 50000 : 2000; int ok = 0, reached = 0, waiting = 0, sorter = 0; double us = 0, mx = 0; const auto before = g_work.load();
		for (int i = 0; i < n; ++i) {
			if (mode) Sleep(i % 10 == 0 ? 1 : 0);
			if (!StackSampler::Take(s)) continue;
			++ok; us += s.stoppedUs; mx = (std::max)(mx, s.stoppedUs); waiting += s.waiting;
			bool loop = false, srt = false; for (std::size_t k = 0; k < s.count; ++k) { loop |= In(s.frames[k], reinterpret_cast<void*>(&Loop)); srt |= In(s.frames[k], reinterpret_cast<void*>(&Sorter)); }
			reached += loop; sorter += srt;
		}
		printf("TEST mode %d: %d of %d read, full chain %.2f%%, sorter %.1f%%, waiting %.1f%%, stopped avg %.1f us max %.0f us, work went on: %llu\n", mode, ok, n, 100.0 * reached / (std::max)(ok, 1), 100.0 * sorter / (std::max)(ok, 1), 100.0 * waiting / (std::max)(ok, 1), us / (std::max)(ok, 1), mx, g_work - before);
		if (ok < n * 0.99 || reached < ok * 0.98 || g_work == before || (mode == 1 && sorter < ok * 0.95) || (mode == 2 && waiting < ok * 0.9)) ++bad;
	}
	g_stop = true; w.join();
	puts(bad ? "TEST FAILED" : "TEST PASSED"); return bad;
}
