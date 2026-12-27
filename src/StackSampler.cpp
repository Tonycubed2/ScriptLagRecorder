#include "StackSampler.h"

#include <algorithm>
#include <cstring>

namespace
{
	constexpr std::size_t kCopyBytes = 256 * 1024;

	HANDLE                            g_thread = nullptr;
	std::uintptr_t                    g_top = 0;
	alignas(16) std::uint8_t          g_copy[kCopyBytes];

	bool SafeCopy(void* a_dst, const void* a_src, std::size_t a_len)
	{
		__try {
			std::memcpy(a_dst, a_src, a_len);
			return true;
		} __except (EXCEPTION_EXECUTE_HANDLER) {
			return false;
		}
	}

	// the thread stopped just after a "syscall" instruction: it is inside Windows
	bool InWindows(DWORD64 a_rip)
	{
		__try {
			const auto* p = reinterpret_cast<const std::uint8_t*>(a_rip);
			return p[-2] == 0x0F && p[-1] == 0x05;
		} __except (EXCEPTION_EXECUTE_HANDLER) {
			return false;
		}
	}

	inline void Rebase(DWORD64& a_reg, std::uintptr_t a_lo, std::uintptr_t a_hi, std::uintptr_t a_newLo)
	{
		if (a_reg >= a_lo && a_reg < a_hi) a_reg = a_reg - a_lo + a_newLo;
	}

	std::size_t Unwind(const CONTEXT* a_start, std::size_t a_len, std::uint64_t* a_out, std::size_t a_max)
	{
		CONTEXT              ctx = *a_start;
		const std::uintptr_t lo = a_start->Rsp, hi = lo + a_len;
		const std::uintptr_t copyLo = reinterpret_cast<std::uintptr_t>(g_copy), copyHi = copyLo + a_len;
		volatile std::size_t n = 0;
		__try {
			while (n < a_max && ctx.Rip != 0) {
				a_out[n] = ctx.Rip;
				n = n + 1;
				Rebase(ctx.Rsp, lo, hi, copyLo);
				Rebase(ctx.Rbp, lo, hi, copyLo);
				Rebase(ctx.Rbx, lo, hi, copyLo);
				Rebase(ctx.Rsi, lo, hi, copyLo);
				Rebase(ctx.Rdi, lo, hi, copyLo);
				Rebase(ctx.R12, lo, hi, copyLo);
				Rebase(ctx.R13, lo, hi, copyLo);
				Rebase(ctx.R14, lo, hi, copyLo);
				Rebase(ctx.R15, lo, hi, copyLo);
				if (ctx.Rsp < copyLo || ctx.Rsp + 8 > copyHi) break;

				DWORD64    imageBase = 0;
				const auto fn = RtlLookupFunctionEntry(ctx.Rip, &imageBase, nullptr);
				if (fn) {
					PVOID   handlerData = nullptr;
					DWORD64 establisher = 0;
					RtlVirtualUnwind(UNW_FLAG_NHANDLER, imageBase, ctx.Rip, fn, &ctx, &handlerData, &establisher, nullptr);
				} else {
					// a small function, or code a mod made while the game runs (a hook)
					ctx.Rip = *reinterpret_cast<const DWORD64*>(ctx.Rsp);
					ctx.Rsp += 8;
				}
			}
		} __except (EXCEPTION_EXECUTE_HANDLER) {
		}
		return n;
	}
}

namespace StackSampler
{
	bool Attach(DWORD a_threadId, std::uintptr_t a_stackTop)
	{
		g_thread = OpenThread(THREAD_SUSPEND_RESUME | THREAD_GET_CONTEXT | THREAD_QUERY_INFORMATION, FALSE, a_threadId);
		g_top = a_stackTop;
		std::memset(g_copy, 0, sizeof(g_copy));  // touch the memory now, not while the thread is stopped
		return g_thread != nullptr;
	}

	bool Take(Shot& a_out) { return TakeFrom(g_thread, g_top, a_out); }

	bool TakeFrom(HANDLE a_thread, std::uintptr_t a_top, Shot& a_out)
	{
		a_out.count = 0;
		a_out.waiting = false;
		if (!a_thread || !a_top) return false;

		static const double perUs = [] {
			LARGE_INTEGER f;
			QueryPerformanceFrequency(&f);
			return static_cast<double>(f.QuadPart) / 1e6;
		}();
		alignas(16) CONTEXT ctx;
		ctx.ContextFlags = CONTEXT_FULL;
		std::size_t   len = 0;
		bool          got = false;
		LARGE_INTEGER t0, t1;

		QueryPerformanceCounter(&t0);
		if (SuspendThread(a_thread) == static_cast<DWORD>(-1)) return false;
		// ---- the thread is stopped: copy and nothing else ----
		if (GetThreadContext(a_thread, &ctx) && ctx.Rsp < a_top) {
			len = (std::min)(kCopyBytes, static_cast<std::size_t>(a_top - ctx.Rsp));
			got = SafeCopy(g_copy, reinterpret_cast<const void*>(ctx.Rsp), len);
		}
		ResumeThread(a_thread);
		// ---- it runs again ----
		QueryPerformanceCounter(&t1);
		a_out.stoppedUs = static_cast<double>(t1.QuadPart - t0.QuadPart) / perUs;
		if (!got) return false;
		a_out.waiting = InWindows(ctx.Rip);
		a_out.count = Unwind(&ctx, len, a_out.frames, kMaxFrames);
		return a_out.count > 0;
	}
}
