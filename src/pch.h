#pragma once

#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0A00
#endif

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX // GDI+ takes min/max from <algorithm>; suppress the Windows macros

#include <Windows.h>
#include <Unknwn.h>

// GDI+ needs min/max; pull them in before gdiplus.h.
#include <algorithm>
using std::max;
using std::min;
#include <gdiplus.h>

#include <string>
#include <vector>
#include <memory>
