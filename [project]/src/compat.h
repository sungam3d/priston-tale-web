// compat.h - force-included into every source file (see /FI in PristonTale.vcxproj).
// Shims that let 2002-era Visual C++ 7 code build with Visual Studio 2022
// without changing how it behaves.
#pragma once

#include <stdlib.h>

// 64-bit server (x64.md): the 32-bit build uses _USE_32BIT_TIME_T, which the x64 CRT refuses.
// Save files and server data keep 32-bit times, so time_t stays 32 bits here too. The CRT headers
// that declare structs with times come first, so their own (64-bit) layouts are not touched.
#if defined(_WIN64) && defined(__cplusplus)
#include <time.h>
#include <sys/types.h>
#include <sys/stat.h>
#include <sys/timeb.h>
#include <sys/utime.h>
#include <ctime>
#define time_t				__time32_t
#define time(t)				_time32(t)
#define localtime(t)		_localtime32(t)
#define gmtime(t)			_gmtime32(t)
#define mktime(t)			_mktime32(t)
#define ctime(t)			_ctime32(t)
#define localtime_s(a,b)	_localtime32_s(a,b)
#define gmtime_s(a,b)		_gmtime32_s(a,b)
#endif

// PTR32(T): a pointer member inside a struct that goes over the network (to the 32-bit browser client)
// or into a save file. On 32-bit builds it is a plain T*. On the 64-bit server it is a 4-byte handle
// (ptr32.h), so the struct keeps its 32-bit layout byte for byte.
#if defined(_WIN64) && defined(__cplusplus)
#include "ptr32.h"
#include <type_traits>
#define PTR32(T)	ptr32<T>
#define PTR32P(PT)	ptr32< std::remove_pointer<PT>::type >		// for pointer typedefs (LPDIRECTDRAWSURFACE4)
#define PT_STR32(s)	PtStr32( s )		// a string for a 32-bit log param (ptr32.h)
#define PT_TO32(p)		( Ptr32Table::Put( p ) )				// a long-lived pointer kept in a 32-bit field
#define PT_FROM32(T,v)	( (T)Ptr32Table::Get( (uint32_t)(v) ) )	// ... and back
#else
#define PT_TO32(p)		((DWORD)(p))
#define PT_FROM32(T,v)	((T)(v))
#define PTR32(T)	T *
#define PTR32P(PT)	PT
#define PT_STR32(s)	((DWORD)(s))
#define HLP(x)		(x)
#endif

#ifdef __cplusplus
// VC7 picked abs(int) for unsigned arguments like abs(dwTimeA - dwTimeB).
// Modern compilers call that ambiguous; keep the old behaviour.
inline int  abs(unsigned int x)  { return ::abs((int)x); }
inline long abs(unsigned long x) { return ::labs((long)x); }
#endif

// Font creation goes through PT_CreateFont. The OpenGL renderer (PT_GFX_GL)
// draws GDI text through a transparent overlay and needs non-antialiased fonts
// (antialiased edges would blend with the overlay's key colour).
struct HFONT__;
struct HFONT__ * __stdcall PtGfx_CreateFontA( int, int, int, int, int, unsigned long, unsigned long, unsigned long,
	unsigned long, unsigned long, unsigned long, unsigned long, unsigned long, const char * );
#ifdef PT_GFX_GL
#define PT_CreateFont	PtGfx_CreateFontA
#else
#define PT_CreateFont	CreateFontA
#endif

// Sound: the GL build plays DirectSound buffers through SDL2 (ptsound\ptsound.cpp).
// Defined before <dsound.h>, so its declaration is renamed too.
#ifdef PT_GFX_GL
#define DirectSoundCreate	PtSound_DirectSoundCreate
#endif
