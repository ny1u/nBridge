#pragma once

// Central Windows include for nBridge. Windows.h defines min/max/small, which
// collide with JUCE and the C++ standard library when it is included between
// JUCE module headers. NOMINMAX prevents the function-like macros, and the
// remaining compatibility macros are removed immediately.
#ifndef NOMINMAX
 #define NOMINMAX
#endif

#ifndef WIN32_LEAN_AND_MEAN
 #define WIN32_LEAN_AND_MEAN
#endif

#include <windows.h>

#ifdef small
 #undef small
#endif

#ifdef min
 #undef min
#endif

#ifdef max
 #undef max
#endif

#ifdef interface
 #undef interface
#endif
