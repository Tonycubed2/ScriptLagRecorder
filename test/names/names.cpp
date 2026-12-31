// Prints the mod name of each script given; run with the test case as the current folder (its Data folder stands for the game's).
#include "../../src/Data.h"
#include <Windows.h>
int main(int argc, char** argv)
{
	SetConsoleOutputCP(CP_UTF8);
	int bad = 0;
	for (int i = 1; i < argc; ++i) {
		const std::string arg = argv[i];
		if (arg.starts_with("lang=")) {
			const bool ok = Lang::Set(arg.substr(5));
			printf("  language %s: %s, %s\n", arg.c_str() + 5, ok ? "ok" : "MISSING", Lang::LoadNote().c_str());
			continue;
		}
		const auto        e = arg.find('=');
		const std::string got = ModNames::Of(arg.substr(0, e)), want = arg.substr(e + 1);
		const bool        ok = want == "?" || got == want;
		bad += !ok;
		printf("  %s  %-28s %s\n", ok ? "ok  " : "FAIL", arg.substr(0, e).c_str(), got.c_str());
	}
	return bad;
}
