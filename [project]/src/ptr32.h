// ptr32.h - 4-byte pointer handles for the 64-bit server (see PTR32 in compat.h and x64.md).
//
// Structs that are sent to the browser client (a 32-bit build) or written to save files must keep the
// layout they have in the 32-bit build, where a pointer is 4 bytes. On x64 such a member holds a
// handle instead: an index into one table of pointers, filled the first time a pointer is stored.
// Handle 0 is NULL. Unknown handles (garbage from a client) read as NULL.
//
// The pointers kept this way point into long-lived pools (monster infos, stage areas, player slots),
// so the table stays small. Storing a short-lived pointer in a PTR32 member would grow it.
#pragma once

#include <stdint.h>

namespace Ptr32Table {
	uint32_t	Put( const void *p );			// handle for p (0 for NULL); thread safe
	void *		Get( uint32_t h );				// pointer for a handle; NULL if unknown; lock free
	uint32_t	Count();						// handles given out so far (for the server's status)
}

template <class T>
struct ptr32 {
	uint32_t	h;

	ptr32() = default;							// trivial, so memset/memcpy/ZeroMemory work as before
	ptr32( T *p ) : h( Ptr32Table::Put( p ) ) {}
	ptr32 &operator=( T *p ) { h = Ptr32Table::Put( p ); return *this; }

	operator T *() const { return (T *)Ptr32Table::Get( h ); }
	T *operator->() const { return (T *)Ptr32Table::Get( h ); }
	T *get() const { return (T *)Ptr32Table::Get( h ); }
};

template <>
struct ptr32<void> {
	uint32_t	h;

	ptr32() = default;
	ptr32( const void *p ) : h( Ptr32Table::Put( p ) ) {}
	ptr32 &operator=( const void *p ) { h = Ptr32Table::Put( p ); return *this; }

	operator void *() const { return Ptr32Table::Get( h ); }
	template <class U> explicit operator U *() const { return (U *)Ptr32Table::Get( h ); }	// (STG_AREA *)lpStgArea
	void *get() const { return Ptr32Table::Get( h ); }
};

static_assert( sizeof(ptr32<int>) == 4, "ptr32 must be 4 bytes" );

// Strings passed through the 32-bit LParam/SParam/LxParam fields of a smTRANS_COMMAND to the hack log
// (RecordHackLogFile): copied into a static ring inside server.exe's image, which is loaded below 4 GB,
// so the 32-bit value is the exact address. The log is written straight away, so 256 slots are plenty.
uint32_t	PtStr32( const char *s );
// A 32-bit param that may hold such an address, widened for wsprintf (%s or %d both read it correctly).
#define HLP(x)	((uintptr_t)(uint32_t)(x))
