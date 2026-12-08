// ptr32.cpp - the pointer table behind ptr32<T> handles (64-bit server only; see ptr32.h).
#ifdef _WIN64

#include <windows.h>
#include <unordered_map>
#include <mutex>
#include "ptr32.h"

namespace {

const uint32_t	PAGE_BITS	= 16;
const uint32_t	PAGE_SIZE	= 1u << PAGE_BITS;
const uint32_t	PAGE_MAX	= 1u << 12;					// 268 million handles at most

void * volatile	*Pages[ PAGE_MAX ];						// pages never move once made, so Get needs no lock
volatile LONG	HandleCount = 1;						// handle 0 is NULL
std::unordered_map<const void *, uint32_t>	*Lookup;
std::mutex		Lock;

}

uint32_t Ptr32Table::Put( const void *p )
{
	if ( !p ) return 0;

	std::lock_guard<std::mutex> guard( Lock );
	if ( !Lookup ) Lookup = new std::unordered_map<const void *, uint32_t>( 4096 );

	auto it = Lookup->find( p );
	if ( it != Lookup->end() ) return it->second;

	uint32_t h = (uint32_t)HandleCount;
	uint32_t page = h >> PAGE_BITS;
	if ( page >= PAGE_MAX ) return 0;					// table full: store NULL rather than a wrong pointer
	if ( !Pages[page] ) {
		void **mem = (void **)VirtualAlloc( 0, sizeof(void *) * PAGE_SIZE, MEM_COMMIT|MEM_RESERVE, PAGE_READWRITE );
		if ( !mem ) return 0;
		Pages[page] = (void * volatile *)mem;
	}
	Pages[page][ h & (PAGE_SIZE-1) ] = (void *)p;
	(*Lookup)[p] = h;
	MemoryBarrier();
	HandleCount = h + 1;
	return h;
}

void *Ptr32Table::Get( uint32_t h )
{
	if ( !h || h >= (uint32_t)HandleCount ) return 0;
	return Pages[ h >> PAGE_BITS ][ h & (PAGE_SIZE-1) ];
}

uint32_t Ptr32Table::Count()
{
	return (uint32_t)HandleCount - 1;
}

static char			Str32Ring[256][256];			// in the image (.bss): below 4 GB
static volatile LONG	Str32Next;

uint32_t PtStr32( const char *s )
{
	if ( !s ) return 0;
	char *slot = Str32Ring[ (InterlockedIncrement( &Str32Next ) & 255) ];
	lstrcpynA( slot, s, 256 );
	uintptr_t a = (uintptr_t)slot;
	if ( a >> 32 ) return 0;						// never: the image is linked at 0x400000
	return (uint32_t)a;
}

#endif
