#pragma once
// Stands in for PCH.h so ModNames.cpp and Lang.cpp build without the game.
#include <algorithm>
#include <array>
#include <atomic>
#include <cctype>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <format>
#include <fstream>
#include <map>
#include <mutex>
#include <set>
#include <string>
#include <unordered_map>
#include <vector>
#include <Windows.h>
namespace logger
{
	template <class... A> void info(A&&...) {}
	template <class... A> void warn(A&&...) {}
	template <class... A> void error(A&&...) {}
}
