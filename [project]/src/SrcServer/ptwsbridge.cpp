// ptwsbridge.cpp - WebSocket listener built into server.exe (replaces the ASP.NET ws.ashx bridge).
//
// Browsers cannot open TCP connections, so the web client talks WebSocket. IIS (URL Rewrite + ARR)
// forwards wss://<site>/ws.ashx to ws://127.0.0.1:<game port + 10>/ws.ashx, which this file serves.
// Each WebSocket gets its own TCP connection to this server's game port on 127.0.0.1, and the bytes
// are passed both ways (binary messages carry the raw TCP stream), so the game code is unchanged and
// sees the connection exactly as it did through ws.ashx.
//
// The listener binds 127.0.0.1 only: it is never reachable from outside, IIS is the only way in.
// It runs on its own threads with blocking sockets, apart from the game's WSAAsyncSelect sockets.

#if defined(_WIN32) && !defined(__EMSCRIPTEN__)

#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <ctype.h>

#pragma comment(lib, "ws2_32.lib")

#define WSB_MAX_HEADER		8192
#define WSB_MAX_FRAME		(16*1024*1024)
#define WSB_BUF				65536

static int s_GamePort;
static int s_WsPort;
static volatile LONG s_Clients;

static void WsbLog( const char *fmt, ... )
{
	char line[512];
	SYSTEMTIME t;
	GetLocalTime( &t );
	int n = _snprintf( line, sizeof(line) - 2, "%04d-%02d-%02d %02d:%02d:%02d ", t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond );
	va_list a;
	va_start( a, fmt );
	_vsnprintf( line + n, sizeof(line) - 2 - n, fmt, a );
	va_end( a );
	line[sizeof(line) - 3] = 0;
	strcat( line, "\r\n" );
	FILE *f = fopen( "ws_bridge.log", "ab" );
	if ( f ) { fputs( line, f ); fclose( f ); }
}

// ---- SHA-1 + base64, for Sec-WebSocket-Accept ----

static unsigned Rol( unsigned v, int n ) { return ( v << n ) | ( v >> ( 32 - n ) ); }

static void Sha1( const unsigned char *data, size_t len, unsigned char out[20] )
{
	unsigned h[5] = { 0x67452301, 0xEFCDAB89, 0x98BADCFE, 0x10325476, 0xC3D2E1F0 };
	size_t total = ( ( len + 8 ) / 64 + 1 ) * 64;
	unsigned char *m = (unsigned char *)calloc( total, 1 );
	if ( !m ) { memset( out, 0, 20 ); return; }
	memcpy( m, data, len );
	m[len] = 0x80;
	unsigned long long bits = (unsigned long long)len * 8;
	for ( int i = 0; i < 8; i++ ) m[total - 1 - i] = (unsigned char)( bits >> ( 8 * i ) );
	for ( size_t off = 0; off < total; off += 64 ) {
		unsigned w[80];
		for ( int i = 0; i < 16; i++ )
			w[i] = ( m[off + 4*i] << 24 ) | ( m[off + 4*i + 1] << 16 ) | ( m[off + 4*i + 2] << 8 ) | m[off + 4*i + 3];
		for ( int i = 16; i < 80; i++ ) w[i] = Rol( w[i-3] ^ w[i-8] ^ w[i-14] ^ w[i-16], 1 );
		unsigned a = h[0], b = h[1], c = h[2], d = h[3], e = h[4];
		for ( int i = 0; i < 80; i++ ) {
			unsigned f, k;
			if ( i < 20 )      { f = ( b & c ) | ( ~b & d );            k = 0x5A827999; }
			else if ( i < 40 ) { f = b ^ c ^ d;                         k = 0x6ED9EBA1; }
			else if ( i < 60 ) { f = ( b & c ) | ( b & d ) | ( c & d ); k = 0x8F1BBCDC; }
			else               { f = b ^ c ^ d;                         k = 0xCA62C1D6; }
			unsigned t = Rol( a, 5 ) + f + e + k + w[i];
			e = d; d = c; c = Rol( b, 30 ); b = a; a = t;
		}
		h[0] += a; h[1] += b; h[2] += c; h[3] += d; h[4] += e;
	}
	free( m );
	for ( int i = 0; i < 5; i++ ) {
		out[4*i] = (unsigned char)( h[i] >> 24 ); out[4*i + 1] = (unsigned char)( h[i] >> 16 );
		out[4*i + 2] = (unsigned char)( h[i] >> 8 ); out[4*i + 3] = (unsigned char)h[i];
	}
}

static void Base64( const unsigned char *in, int len, char *out )
{
	static const char t[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
	int o = 0;
	for ( int i = 0; i < len; i += 3 ) {
		unsigned v = in[i] << 16;
		if ( i + 1 < len ) v |= in[i + 1] << 8;
		if ( i + 2 < len ) v |= in[i + 2];
		out[o++] = t[( v >> 18 ) & 63];
		out[o++] = t[( v >> 12 ) & 63];
		out[o++] = i + 1 < len ? t[( v >> 6 ) & 63] : '=';
		out[o++] = i + 2 < len ? t[v & 63] : '=';
	}
	out[o] = 0;
}

// ---- helpers ----

static bool SendAll( SOCKET s, const char *p, int n )
{
	while ( n > 0 ) {
		int r = send( s, p, n, 0 );
		if ( r <= 0 ) return false;
		p += r; n -= r;
	}
	return true;
}

// value of header `name` (lower case, with ':') in the request, trimmed; false if missing
static bool GetHeader( const char *req, const char *name, char *out, int outSize )
{
	size_t nl = strlen( name );
	const char *p = req;
	while ( ( p = strstr( p, "\n" ) ) != NULL ) {
		p++;
		if ( _strnicmp( p, name, nl ) == 0 ) {
			p += nl;
			while ( *p == ' ' || *p == '\t' ) p++;
			int i = 0;
			while ( *p && *p != '\r' && *p != '\n' && i < outSize - 1 ) out[i++] = *p++;
			while ( i > 0 && ( out[i-1] == ' ' || out[i-1] == '\t' ) ) i--;
			out[i] = 0;
			return true;
		}
	}
	return false;
}

static bool ContainsNoCase( const char *hay, const char *needle )
{
	size_t n = strlen( needle );
	for ( ; *hay; hay++ ) if ( _strnicmp( hay, needle, n ) == 0 ) return true;
	return false;
}

static bool SendFrame( SOCKET s, int opcode, const char *data, int len )
{
	unsigned char h[10];
	int hl;
	h[0] = (unsigned char)( 0x80 | opcode );
	if ( len < 126 ) { h[1] = (unsigned char)len; hl = 2; }
	else if ( len < 65536 ) { h[1] = 126; h[2] = (unsigned char)( len >> 8 ); h[3] = (unsigned char)len; hl = 4; }
	else {
		h[1] = 127;
		for ( int i = 0; i < 8; i++ ) h[2 + i] = (unsigned char)( (unsigned long long)len >> ( 8 * ( 7 - i ) ) );
		hl = 10;
	}
	if ( len < 4096 ) {			// one send for small frames (most game packets)
		char tmp[4096 + 10];
		memcpy( tmp, h, hl );
		if ( len ) memcpy( tmp + hl, data, len );
		return SendAll( s, tmp, hl + len );
	}
	return SendAll( s, (const char *)h, hl ) && SendAll( s, data, len );
}

static void SendClose( SOCKET s, int code )
{
	char b[2] = { (char)( code >> 8 ), (char)code };
	SendFrame( s, 0x8, b, 2 );
}

static void HttpError( SOCKET s, const char *status, const char *text )
{
	char r[512];
	_snprintf( r, sizeof(r) - 1, "HTTP/1.1 %s\r\nContent-Type: text/plain\r\nContent-Length: %d\r\nConnection: close\r\n\r\n%s",
		status, (int)strlen( text ), text );
	r[sizeof(r) - 1] = 0;
	SendAll( s, r, (int)strlen( r ) );
}

// ---- one browser connection ----

static DWORD WINAPI ClientThread( LPVOID param )
{
	SOCKET ws = (SOCKET)(UINT_PTR)param;
	SOCKET tcp = INVALID_SOCKET;
	char *in = (char *)malloc( WSB_BUF + WSB_MAX_HEADER );		// bytes from the browser not yet handled
	char *buf = (char *)malloc( WSB_BUF );
	int inCap = WSB_BUF + WSB_MAX_HEADER;
	int inLen = 0;
	InterlockedIncrement( &s_Clients );

	if ( !in || !buf ) goto done;

	{
		BOOL one = TRUE;
		setsockopt( ws, IPPROTO_TCP, TCP_NODELAY, (const char *)&one, sizeof(one) );
		DWORD tmo = 10000;
		setsockopt( ws, SOL_SOCKET, SO_RCVTIMEO, (const char *)&tmo, sizeof(tmo) );

		// HTTP upgrade request
		char *end = NULL;
		while ( !end ) {
			if ( inLen >= WSB_MAX_HEADER ) { HttpError( ws, "431 Request Header Fields Too Large", "Too large." ); goto done; }
			int r = recv( ws, in + inLen, WSB_MAX_HEADER - inLen, 0 );
			if ( r <= 0 ) goto done;
			inLen += r;
			in[inLen] = 0;
			end = strstr( in, "\r\n\r\n" );
		}
		int headerLen = (int)( end + 4 - in );
		char saved = in[headerLen];
		in[headerLen] = 0;

		char key[128], upgrade[64];
		if ( !GetHeader( in, "upgrade:", upgrade, sizeof(upgrade) ) || !ContainsNoCase( upgrade, "websocket" )
			|| !GetHeader( in, "sec-websocket-key:", key, sizeof(key) ) || !key[0] ) {
			HttpError( ws, "400 Bad Request", "Priston Tale game server bridge: WebSocket connections only." );
			goto done;
		}
		in[headerLen] = saved;
		inLen -= headerLen;
		memmove( in, in + headerLen, inLen );

		tmo = 0;		// no timeout from here: players can idle
		setsockopt( ws, SOL_SOCKET, SO_RCVTIMEO, (const char *)&tmo, sizeof(tmo) );

		char cat[256];
		_snprintf( cat, sizeof(cat) - 1, "%s258EAFA5-E914-47DA-95CA-C5AB0DC85B11", key );
		cat[sizeof(cat) - 1] = 0;
		unsigned char dig[20];
		char acc[40];
		Sha1( (const unsigned char *)cat, strlen( cat ), dig );
		Base64( dig, 20, acc );
		char resp[256];
		_snprintf( resp, sizeof(resp) - 1,
			"HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\nConnection: Upgrade\r\nSec-WebSocket-Accept: %s\r\n\r\n", acc );
		resp[sizeof(resp) - 1] = 0;
		if ( !SendAll( ws, resp, (int)strlen( resp ) ) ) goto done;

		// the game server, on this computer
		tcp = socket( AF_INET, SOCK_STREAM, IPPROTO_TCP );
		sockaddr_in sa;
		memset( &sa, 0, sizeof(sa) );
		sa.sin_family = AF_INET;
		sa.sin_port = htons( (u_short)s_GamePort );
		sa.sin_addr.s_addr = htonl( INADDR_LOOPBACK );
		if ( tcp == INVALID_SOCKET || connect( tcp, (sockaddr *)&sa, sizeof(sa) ) != 0 ) {
			SendClose( ws, 1011 );
			goto done;
		}
		setsockopt( tcp, IPPROTO_TCP, TCP_NODELAY, (const char *)&one, sizeof(one) );
	}

	for ( ;; ) {
		// handle every complete frame already received
		for ( ;; ) {
			if ( inLen < 2 ) break;
			unsigned char *p = (unsigned char *)in;
			int opcode = p[0] & 0x0F;
			bool masked = ( p[1] & 0x80 ) != 0;
			unsigned long long plen = p[1] & 0x7F;
			int hl = 2;
			if ( plen == 126 ) {
				if ( inLen < 4 ) break;
				plen = ( p[2] << 8 ) | p[3]; hl = 4;
			} else if ( plen == 127 ) {
				if ( inLen < 10 ) break;
				plen = 0;
				for ( int i = 0; i < 8; i++ ) plen = ( plen << 8 ) | p[2 + i];
				hl = 10;
			}
			if ( plen > WSB_MAX_FRAME ) { SendClose( ws, 1009 ); goto done; }
			int maskAt = hl;
			if ( masked ) hl += 4;
			unsigned long long need = hl + plen;
			if ( (unsigned long long)inLen < need ) {
				if ( need + 1 > (unsigned long long)inCap ) {		// a frame bigger than the buffer: grow it
					char *big = (char *)realloc( in, (size_t)need + 1 );
					if ( !big ) goto done;
					in = big;
					inCap = (int)need + 1;
				}
				break;
			}
			char *data = in + hl;
			int n = (int)plen;
			if ( masked ) {
				unsigned char *mk = p + maskAt;
				for ( int i = 0; i < n; i++ ) data[i] ^= mk[i & 3];
			}
			if ( opcode == 0x0 || opcode == 0x1 || opcode == 0x2 ) {
				if ( n && !SendAll( tcp, data, n ) ) { SendClose( ws, 1011 ); goto done; }
			} else if ( opcode == 0x8 ) {
				SendClose( ws, 1000 );
				goto done;
			} else if ( opcode == 0x9 ) {
				if ( !SendFrame( ws, 0xA, data, n ) ) goto done;
			}
			inLen -= (int)need;
			memmove( in, in + need, inLen );
		}

		fd_set rd;
		FD_ZERO( &rd );
		FD_SET( ws, &rd );
		FD_SET( tcp, &rd );
		timeval tv = { 60, 0 };
		int sel = select( 0, &rd, NULL, NULL, &tv );
		if ( sel < 0 ) goto done;
		if ( sel == 0 ) continue;

		if ( FD_ISSET( tcp, &rd ) ) {
			int r = recv( tcp, buf, WSB_BUF, 0 );
			if ( r <= 0 ) { SendClose( ws, 1000 ); goto done; }
			if ( !SendFrame( ws, 0x2, buf, r ) ) goto done;
		}
		if ( FD_ISSET( ws, &rd ) ) {
			int room = inCap - 1 - inLen;
			if ( room <= 0 ) goto done;
			int r = recv( ws, in + inLen, room, 0 );
			if ( r <= 0 ) goto done;
			inLen += r;
		}
	}

done:
	if ( tcp != INVALID_SOCKET ) { shutdown( tcp, SD_BOTH ); closesocket( tcp ); }
	shutdown( ws, SD_BOTH );
	closesocket( ws );
	free( in );
	free( buf );
	InterlockedDecrement( &s_Clients );
	return 0;
}

static DWORD WINAPI AcceptThread( LPVOID param )
{
	SOCKET ls = (SOCKET)(UINT_PTR)param;
	for ( ;; ) {
		SOCKET c = accept( ls, NULL, NULL );
		if ( c == INVALID_SOCKET ) { Sleep( 100 ); continue; }
		HANDLE h = CreateThread( NULL, 128 * 1024, ClientThread, (LPVOID)(UINT_PTR)c, STACK_SIZE_PARAM_IS_A_RESERVATION, NULL );
		if ( h ) CloseHandle( h );
		else closesocket( c );
	}
	return 0;
}

// Starts the listener on 127.0.0.1:(gamePort + 10). Call once, after the game port listens.
void PtWsBridge_Start( int gamePort )
{
	if ( s_WsPort ) return;
	WSADATA wd;
	WSAStartup( MAKEWORD( 2, 2 ), &wd );
	s_GamePort = gamePort;
	int wsPort = gamePort + 10;

	SOCKET ls = socket( AF_INET, SOCK_STREAM, IPPROTO_TCP );
	if ( ls == INVALID_SOCKET ) { WsbLog( "socket() failed: %d", WSAGetLastError() ); return; }
	BOOL excl = TRUE;		// no other program may share the port
	setsockopt( ls, SOL_SOCKET, SO_EXCLUSIVEADDRUSE, (const char *)&excl, sizeof(excl) );
	sockaddr_in sa;
	memset( &sa, 0, sizeof(sa) );
	sa.sin_family = AF_INET;
	sa.sin_port = htons( (u_short)wsPort );
	sa.sin_addr.s_addr = htonl( INADDR_LOOPBACK );
	if ( bind( ls, (sockaddr *)&sa, sizeof(sa) ) != 0 || listen( ls, 64 ) != 0 ) {
		WsbLog( "cannot listen on 127.0.0.1:%d (error %d) - web players cannot connect", wsPort, WSAGetLastError() );
		closesocket( ls );
		return;
	}
	HANDLE h = CreateThread( NULL, 0, AcceptThread, (LPVOID)(UINT_PTR)ls, 0, NULL );
	if ( !h ) { WsbLog( "CreateThread failed" ); closesocket( ls ); return; }
	CloseHandle( h );
	s_WsPort = wsPort;
	WsbLog( "WebSocket listener on 127.0.0.1:%d -> game port %d", wsPort, gamePort );
}

#endif
