#pragma once

#include "acconf.h"

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
// The Win32 API macro conflicts with agi::Exception::GetMessage().
#undef GetMessage
#endif
