// Minimal stand-in for FPP's log.h so the light classes build without FPP.
#pragma once
#include <cstdio>
#define VB_PLUGIN 0
#define LogInfo(level, ...) ((void)(level), std::fprintf(stderr, __VA_ARGS__))
#define LogDebug(level, ...) ((void)0)
#define LogWarn(level, ...) ((void)0)
#define LogErr(level, ...) ((void)0)
