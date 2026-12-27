#pragma once
// Looks at what one thread is doing, from another thread.
// The watched thread is only stopped while its registers and stack are copied (no memory requests, no locks, no files in
// that time). Working out the calls happens on the copy, after the thread runs again. Same method as The Watcher.

#include <Windows.h>
#include <cstddef>
#include <cstdint>

namespace StackSampler
{
	constexpr std::size_t kMaxFrames = 96;

	struct Shot
	{
		std::uint64_t frames[kMaxFrames];  // innermost first
		std::size_t   count = 0;
		bool          waiting = false;     // the thread was inside Windows: waiting, sleeping, reading a file
		double        stoppedUs = 0.0;     // how long the thread was stopped
	};

	bool Attach(DWORD a_threadId, std::uintptr_t a_stackTop);  // a_stackTop: the thread's highest stack address
	bool Take(Shot& a_out);                                    // only from one thread at a time
	// (10) the same look at any other thread of the game; same rules, same single sampling thread
	bool TakeFrom(HANDLE a_thread, std::uintptr_t a_stackTop, Shot& a_out);
}
