#pragma once
#include <cstdint>
#include <cstdio>
#include <ctime>
inline uint32_t g_millis = 0;
inline uint32_t millis() { return g_millis; }
