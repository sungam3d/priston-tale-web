// In-game clans: no clan website, no ASP/ASPX, no SQL. See ClanInGame.h and clan.md (site root).
//
// Client: the clan menu's worker thread (WebDB, auth.cpp) calls ClanWeb_Request() with the URL it
// used to fetch from the clan site. The game's main thread sends it to the game server
// (smTRANSCODE_CLAN_WEBREQ) - only the main thread may send, the packet counter is not thread safe -
// and the worker waits for the reply (smTRANSCODE_CLAN_WEBREPLY, in parts).
//
// Server: rsClanWeb_Request() answers with the same text the old ASP pages wrote (the copy in
// [old]\clan.pristonworld.com\[old]\ServerMain), from DataServer\Clan\clans.txt. Clan marks are
// DataServer\Clan\Mark\<mark number>.bmp (32x32 24-bit). Ranks: owners (up to *CLAN_MAX_OWNERS, the
// founder first), vice leaders (up to *CLAN_MAX_VICES) and members (*CLAN_MAX_MEMBERS, 0 = no limit).
//
// Clan mark number (the character's ClassClan): 1 VV CCCCCC - "1" for this server, VV the mark
// version (changes with each new mark so every client fetches it again), CCCCCC the clan's id.
// GetClanCode() drops VV, so the clan code stays the same when the mark changes.

#define _WIN32_WINNT    0x0601
#define _WIN32_WINDOWS  0x040a

#include <windows.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <time.h>
#include <ctype.h>
#include <vector>
#include <string>

#include "resource.h"
#include "smwsock.h"
#include "smlib3d\\smd3d.h"
#include "character.h"
#include "fileread.h"
#include "playmain.h"
#include "field.h"
#include "sinbaram\\sinlinkheader.h"
#include "language.h"
#include "SrcServer\\onserver.h"
#include "ClanInGame.h"
#include "SrcServer\\SodScore.h"

#ifdef PT_WEB
#include <emscripten.h>
#endif

// The error codes ISAOCHECK expects (TJBOY\isaocheck\isaocheck.h)
#define CLANWEB_OK				1001	// ISAO_ERR_WINSOCK_NOERR
#define CLANWEB_ERR_CONNECT		1004	// ISAO_ERR_TCP_CONNECT
#define CLANWEB_ERR_TIMEOUT		1006	// ISAO_ERR_SSL_TIMEOUT

extern rsSERVER_CONFIG	rsServerConfig;

//=====================================================================================
//  Client
//=====================================================================================

extern smWINSOCK	*smWsockServer;
extern smWINSOCK	*smWsockDataServer;
extern HWND			hwnd;

int g_ClanMakeLevel = 40;		// replaced by the server's *CLAN_MAKE_LEVEL (CLevel= in its reply)
int g_ClanInGame = FALSE;		// set in auth.cpp when the server names its clan server "ingame"
int g_ClanMinCount = 6;			// the server's *CLAN_MIN_COUNT (0: no rule) - CMinCnt= in its replies
int g_ClanRemoveDays = 10;		// the server's *CLAN_REMOVE_DAYS - CRemoveDays=

// The clan's vice leaders, from the member list (CVices=a,b,c): the leader menu's Sub Chief list
// releases a vice leader and appoints anyone else.
static char ClanVices[512] = "";
void ClanWeb_ParseVices( const char *lpReply )
{
	const char *p = lpReply ? strstr( lpReply , "CVices=" ) : NULL;
	ClanVices[0] = 0;
	if ( !p ) return;
	p += 7;
	int n = 0;
	while ( *p && *p!='\r' && *p!='\n' && n<(int)sizeof(ClanVices)-2 ) ClanVices[n++] = *p++;
	ClanVices[n] = 0;
}

int ClanWeb_IsVice( const char *szName )
{
	int len = lstrlen( szName );
	if ( !len ) return FALSE;
	for ( const char *p = ClanVices; *p; ) {
		const char *e = strchr( p , ',' );
		int l = e ? (int)( e-p ) : lstrlen( p );
		if ( l==len && _strnicmp( p , szName , len )==0 ) return TRUE;
		if ( !e ) break;
		p = e+1;
	}
	return FALSE;
}

void ClanWeb_ParseRules( const char *lpReply )
{
	const char *p;
	int Min = g_ClanMinCount, Days = g_ClanRemoveDays;
	if ( !lpReply ) return;
	if ( ( p = strstr( lpReply , "CMinCnt=" ) )!=NULL ) Min = atoi( p+8 );
	if ( ( p = strstr( lpReply , "CRemoveDays=" ) )!=NULL ) Days = atoi( p+12 );
	if ( Min<0 ) Min = 0;
	if ( Days<1 ) Days = 1;
	if ( Min!=g_ClanMinCount || Days!=g_ClanRemoveDays ) {
		g_ClanMinCount = Min;
		g_ClanRemoveDays = Days;
		if ( g_ClanInGame ) ClanWeb_SetTexts();
	}
}

static CRITICAL_SECTION	csClanWeb;		// guards the request below
static CRITICAL_SECTION	csClanWebCall;	// one request at a time
static CRITICAL_SECTION	csClans;		// server: the clan list
static volatile int		ClanWebInit = 0;
static volatile int		ReqState = 0;	// 0 idle, 1 waiting for the main thread, 2 sent, 3 reply complete
static int				ReqID = 0;
static char				ReqUrl[CLAN_WEB_DATA_MAX];
static char				*ReplyBuf = NULL;
static int				ReplyMax = 0;
static int				ReplyGot = 0;
static int				ReplyTotal = -1;

// the locks are made before main() runs, so no thread can race to make them
static struct CLANWEB_INIT_ONCE {
	CLANWEB_INIT_ONCE() {
		InitializeCriticalSection( &csClanWeb );
		InitializeCriticalSection( &csClanWebCall );
		InitializeCriticalSection( &csClans );
		ClanWebInit = 2;
	}
} ClanWebInitOnce;

static void ClanWeb_Init()
{
}

static smWINSOCK *ClanWeb_Sock()
{
	if ( smWsockServer ) return smWsockServer;
	return smWsockDataServer;
}

int ClanWeb_Request( const char *szUrl , char *lpReply , int MaxReply , int *lpReplyLen )
{
	int cnt, Result;

	ClanWeb_Init();
	if ( lpReplyLen ) *lpReplyLen = 0;
	if ( lpReply && MaxReply>0 ) lpReply[0] = 0;
	if ( !ClanWeb_Sock() ) return CLANWEB_ERR_CONNECT;

	// Only the part after the host: "/ServerMain/isClanMember.asp?userid=..."
	const char *lpPath = strstr( szUrl , "://" );
	lpPath = lpPath ? strchr( lpPath+3 , '/' ) : szUrl;
	if ( !lpPath ) lpPath = "/";
	while ( *lpPath==' ' ) lpPath++;

	EnterCriticalSection( &csClanWebCall );

	EnterCriticalSection( &csClanWeb );
	ReqID++;
	lstrcpyn( ReqUrl , lpPath , sizeof(ReqUrl) );
	// strip what the old raw-socket requests added ("GET ...\r\n\r\n")
	for ( cnt=0; ReqUrl[cnt]; cnt++ ) if ( ReqUrl[cnt]=='\r' || ReqUrl[cnt]=='\n' ) { ReqUrl[cnt] = 0; break; }
	ReplyBuf = lpReply;
	ReplyMax = MaxReply;
	ReplyGot = 0;
	ReplyTotal = -1;
	ReqState = 1;
	LeaveCriticalSection( &csClanWeb );

	if ( hwnd ) PostMessage( hwnd , SWM_CLANWEB , 0 , 0 );

	Result = CLANWEB_ERR_TIMEOUT;
	for ( cnt=0; cnt<1500; cnt++ ) {			// 15 s
		if ( ReqState==3 ) { Result = CLANWEB_OK; break; }
		if ( cnt && (cnt%100)==0 && ReqState==1 && hwnd ) PostMessage( hwnd , SWM_CLANWEB , 0 , 0 );
		Sleep( 10 );
	}

	EnterCriticalSection( &csClanWeb );
	if ( Result==CLANWEB_OK ) {
		if ( lpReplyLen ) *lpReplyLen = ReplyGot;
		if ( lpReply && ReplyGot<MaxReply ) lpReply[ReplyGot] = 0;
	}
	else {
		// the page log (F12 console): a clan menu error after this line is a timeout, not a refusal
		printf( "[clan] no answer from the server in 15 s (state %d): %s\n" , ReqState , ReqUrl );
	}
	ReplyBuf = NULL;
	ReplyMax = 0;
	ReqState = 0;
	LeaveCriticalSection( &csClanWeb );

	LeaveCriticalSection( &csClanWebCall );
	return Result;
}

// Clan mark chosen in the browser: bytes waiting to be sent (main thread only)
static BYTE		MarkBuff[CLAN_MARK_FILE_SIZE+2];
static int		MarkLen = 0;

void ClanWeb_Pump()
{
	smWINSOCK *lpsmSock;
	TRANS_CLAN_WEB	TransClanWeb;

	if ( ClanWebInit!=2 ) return;

#ifdef PT_WEB
	// a clan mark made by the page (ClanWeb_PickMark): copy it out of JavaScript
	if ( !MarkLen ) {
		int len = EM_ASM_INT( {
			var b = Module['ptClanMark'];
			if ( !b ) return 0;
			delete Module['ptClanMark'];
			if ( b.length>$1 ) return 0;
			HEAPU8.set( b , $0 );
			return b.length;
		}, MarkBuff, (int)sizeof(MarkBuff) );
		if ( len==CLAN_MARK_FILE_SIZE ) MarkLen = len;
	}
#endif
#ifdef PT_WEB
	// the clan window (web\clan.js) left a request in Module.ptClanUiReq: "list", "rank ..." (ASCII)
	{
		static char UiReq[512];
		static int UiReqID = 0;
		int len = EM_ASM_INT( {
			var s = Module['ptClanUiReq'];
			if ( !s ) return 0;
			delete Module['ptClanUiReq'];
			s = String( s );
			var n = Math.min( s.length, $1 - 1 );
			for ( var i = 0; i < n; i++ ) HEAPU8[$0 + i] = s.charCodeAt( i ) & 0x7F;
			return n;
		}, UiReq, (int)sizeof(UiReq) );
		lpsmSock = len>0 ? ClanWeb_Sock() : NULL;
		if ( lpsmSock ) {
			ZeroMemory( &TransClanWeb , 24 );
			TransClanWeb.code = smTRANSCODE_CLAN_UIREQ;
			TransClanWeb.ReqID = ++UiReqID;
			memcpy( TransClanWeb.Data , UiReq , len );
			TransClanWeb.Data[len] = 0;
			TransClanWeb.Len = len+1;
			TransClanWeb.size = ( 24 + TransClanWeb.Len + 3 )&~3;
			lpsmSock->Send2( (char *)&TransClanWeb , TransClanWeb.size , TRUE );
		}
	}
#endif

	if ( MarkLen ) {
		lpsmSock = ClanWeb_Sock();
		if ( lpsmSock ) {
			TRANS_CLAN_MARK TransClanMark;
			ZeroMemory( &TransClanMark , sizeof(TransClanMark) );
			TransClanMark.code = smTRANSCODE_CLAN_MARKUP;
			TransClanMark.Len = MarkLen;
			memcpy( TransClanMark.Data , MarkBuff , MarkLen );
			TransClanMark.size = (int)( sizeof(TRANS_CLAN_MARK)-sizeof(TransClanMark.Data) ) + MarkLen;
			lpsmSock->Send2( (char *)&TransClanMark , TransClanMark.size , TRUE );
		}
		MarkLen = 0;
	}

	if ( ReqState!=1 ) return;

	EnterCriticalSection( &csClanWeb );
	if ( ReqState==1 ) {
		lpsmSock = ClanWeb_Sock();
		if ( lpsmSock ) {
			ZeroMemory( &TransClanWeb , 24 );
			TransClanWeb.code = smTRANSCODE_CLAN_WEBREQ;
			TransClanWeb.ReqID = ReqID;
			TransClanWeb.Len = lstrlen( ReqUrl )+1;
			memcpy( TransClanWeb.Data , ReqUrl , TransClanWeb.Len );
			TransClanWeb.size = 24 + TransClanWeb.Len;
			TransClanWeb.size = (TransClanWeb.size+3)&~3;
			lpsmSock->Send2( (char *)&TransClanWeb , TransClanWeb.size , TRUE );
			ReqState = 2;
		}
	}
	LeaveCriticalSection( &csClanWeb );
}

int ClanWeb_RecvReply( TRANS_CLAN_WEB *lpPacket )
{
	if ( ClanWebInit!=2 ) return FALSE;

	EnterCriticalSection( &csClanWeb );
	if ( ReqState==2 && lpPacket->ReqID==ReqID ) {
		int len = lpPacket->Len;
		int ofs = lpPacket->Offset;
		if ( len<0 ) len = 0;
		if ( len>CLAN_WEB_DATA_MAX ) len = CLAN_WEB_DATA_MAX;
		ReplyTotal = lpPacket->Total;
		if ( ReplyBuf && ofs>=0 && ofs<ReplyMax ) {
			if ( ofs+len>ReplyMax ) len = ReplyMax-ofs;
			memcpy( ReplyBuf+ofs , lpPacket->Data , len );
		}
		ReplyGot += lpPacket->Len;
		if ( ReplyGot>=ReplyTotal ) {
			if ( ReplyGot>ReplyMax ) ReplyGot = ReplyMax;
			ReqState = 3;
		}
	}
	LeaveCriticalSection( &csClanWeb );
	return TRUE;
}

// The clan window's data from the server (JSON, cp949) - put back together and handed to the page
int ClanWeb_RecvUi( TRANS_CLAN_WEB *lpPacket )
{
	static char UiBuf[65536];
	static int UiGot = 0, UiTotal = 0, UiID = -1;
	int len = lpPacket->Len, ofs = lpPacket->Offset;

	if ( ofs==0 || lpPacket->ReqID!=UiID ) { UiGot = 0; UiID = lpPacket->ReqID; }
	UiTotal = lpPacket->Total;
	if ( UiTotal<0 || UiTotal>(int)sizeof(UiBuf) ) return FALSE;
	if ( len<0 ) len = 0;
	if ( len>CLAN_WEB_DATA_MAX ) len = CLAN_WEB_DATA_MAX;
	if ( ofs<0 || ofs+len>UiTotal ) return FALSE;
	memcpy( UiBuf+ofs , lpPacket->Data , len );
	UiGot += len;
	if ( UiGot<UiTotal ) return TRUE;
	UiGot = 0;
#ifdef PT_WEB
	EM_ASM( {
		var b = HEAPU8.slice( $0, $0 + $1 );
		if ( Module['ptClanUi'] ) Module['ptClanUi']( b );
		else Module['ptClanUiPending'] = b;		/* clan.js not loaded yet */
	}, UiBuf, UiTotal );
#endif
	return TRUE;
}

// Clan menu "Clan mark" button (owners): pick a picture (bmp / jpg / png / gif / webp). The page
// scales it to 32x32 (whole picture, centred on black), makes the 24-bit BMP the clan mark needs
// and leaves it in Module.ptClanMark; ClanWeb_Pump() sends it. The server checks the sender may.
int ClanWeb_PickMark()
{
	ClanWeb_Init();
#ifdef PT_WEB
	EM_ASM( {
		/* web\clan.js has the same picker (and its window shows the result): use that one */
		if ( Module['ptClanPickMark'] ) { Module['ptClanPickMark'](); return; }
		var input = document.createElement( 'input' );
		input.type = 'file';
		input.accept = 'image/png,image/jpeg,image/bmp,image/gif,image/webp,.bmp,.png,.jpg,.jpeg,.gif,.webp';
		input.style.display = 'none';
		document.body.appendChild( input );
		input.addEventListener( 'change', function() {
			var f = input.files && input.files[0];
			document.body.removeChild( input );
			if ( !f ) return;
			if ( f.size > 20*1024*1024 ) { alert( 'That picture is too big (20 MB at most).' ); return; }
			var url = URL.createObjectURL( f );
			var img = new Image();
			img.onload = function() {
				var S = 32;
				var c = document.createElement( 'canvas' );
				c.width = S; c.height = S;
				var g = c.getContext( '2d' );
				g.fillStyle = '#000';
				g.fillRect( 0, 0, S, S );
				g.imageSmoothingEnabled = true;
				g.imageSmoothingQuality = 'high';
				var w = img.naturalWidth || img.width, h = img.naturalHeight || img.height;
				var k = Math.min( S/w, S/h );
				var dw = Math.max( 1, Math.round( w*k ) ), dh = Math.max( 1, Math.round( h*k ) );
				/* big pictures shrink in halves first: one 2D-canvas step from (say) 1024 to 32 looks grainy */
				var src = img, sw = w, sh = h;
				while ( sw/2 >= dw*2 && sh/2 >= dh*2 ) {
					var t = document.createElement( 'canvas' );
					t.width = Math.round( sw/2 ); t.height = Math.round( sh/2 );
					var tg = t.getContext( '2d' );
					tg.imageSmoothingEnabled = true; tg.imageSmoothingQuality = 'high';
					tg.drawImage( src, 0, 0, sw, sh, 0, 0, t.width, t.height );
					src = t; sw = t.width; sh = t.height;
				}
				g.drawImage( src, 0, 0, sw, sh, Math.floor( (S-dw)/2 ), Math.floor( (S-dh)/2 ), dw, dh );
				URL.revokeObjectURL( url );
				var px = g.getImageData( 0, 0, S, S ).data;
				var size = 54 + S*S*3;
				var b = new Uint8Array( size );
				var dv = new DataView( b.buffer );
				b[0] = 66; b[1] = 77;					/* 'BM' */
				dv.setUint32( 2, size, true );
				dv.setUint32( 10, 54, true );
				dv.setUint32( 14, 40, true );
				dv.setInt32( 18, S, true );
				dv.setInt32( 22, S, true );				/* bottom-up rows */
				dv.setUint16( 26, 1, true );
				dv.setUint16( 28, 24, true );
				dv.setUint32( 34, S*S*3, true );
				dv.setInt32( 38, 2835, true );
				dv.setInt32( 42, 2835, true );
				var o = 54;
				for ( var y = S-1; y >= 0; y-- ) {
					for ( var x = 0; x < S; x++ ) {
						var i = ( y*S + x )*4, a = px[i+3]/255;
						b[o++] = Math.round( px[i+2]*a );	/* B */
						b[o++] = Math.round( px[i+1]*a );	/* G */
						b[o++] = Math.round( px[i]*a );		/* R */
					}
				}
				Module['ptClanMark'] = b;
			};
			img.onerror = function() { URL.revokeObjectURL( url ); alert( 'That file could not be read as a picture. Use a BMP, JPG or PNG.' ); };
			img.src = url;
		} );
		input.click();
	} );
	return TRUE;
#else
	return FALSE;		// Windows client: not available (the browser game is the one players use)
#endif
}


//=====================================================================================
//  Server
//=====================================================================================

#define	CLAN_RANK_MEMBER	0
#define	CLAN_RANK_VICE		1
#define	CLAN_RANK_OWNER		2

#define	CLAN_DIR			"DataServer\\Clan"
#define	CLAN_MARK_DIR		"DataServer\\Clan\\Mark"
#define	CLAN_FILE			"DataServer\\Clan\\clans.txt"
#define	CLAN_FILE_TMP		"DataServer\\Clan\\clans.tmp"
#define	CLAN_FILE_BAK		"DataServer\\Clan\\clans.bak"
#define	CLAN_LIST_MAX		99			// names in a member list: the client keeps 100 (CLANWON_MAX)

struct CLAN_MEMBER {
	char	szName[32];
	char	szID[32];
	int		Rank;
	int		JobCode;
	int		Level;
	DWORD	dwJoinTime;
};

struct CLAN_DATA {
	int		ClanID;				// 1 - 999999
	int		MarkVer;			// 0 - 99
	char	szName[32];
	char	szNote[128];
	char	szFounder[32];
	DWORD	dwRegiTime;
	int		ClanMoney;
	int		Point;
	DWORD	dwBelowSince;		// when it went under *CLAN_MIN_COUNT members (0: it has enough)
	std::vector<CLAN_MEMBER>	Members;
};

static std::vector<CLAN_DATA *>	Clans;
static int		NextClanID = 1;
static int		ClansLoaded = FALSE;

rsPLAYINFO *FindUserFromName( char *szName );
static void ClanDelete( CLAN_DATA *c );

static DWORD ClanMarkNum( CLAN_DATA *c )
{
	return 100000000 + (DWORD)(c->MarkVer%100)*1000000 + (DWORD)c->ClanID;
}

static int ClanCountRank( CLAN_DATA *c , int Rank )
{
	int n = 0;
	for ( size_t i=0; i<c->Members.size(); i++ ) if ( c->Members[i].Rank==Rank ) n++;
	return n;
}

static CLAN_DATA *FindClanByName( const char *szName )
{
	if ( !szName || !szName[0] ) return NULL;
	for ( size_t i=0; i<Clans.size(); i++ )
		if ( lstrcmpi( Clans[i]->szName , szName )==0 ) return Clans[i];
	return NULL;
}

static CLAN_DATA *FindClanByNum( DWORD dwNum )
{
	int id = (int)( dwNum%1000000 );
	for ( size_t i=0; i<Clans.size(); i++ )
		if ( Clans[i]->ClanID==id ) return Clans[i];
	return NULL;
}

static CLAN_MEMBER *FindMember( const char *szName , CLAN_DATA **lppClan )
{
	if ( lppClan ) *lppClan = NULL;
	if ( !szName || !szName[0] ) return NULL;
	for ( size_t i=0; i<Clans.size(); i++ ) {
		for ( size_t m=0; m<Clans[i]->Members.size(); m++ ) {
			if ( lstrcmpi( Clans[i]->Members[m].szName , szName )==0 ) {
				if ( lppClan ) *lppClan = Clans[i];
				return &Clans[i]->Members[m];
			}
		}
	}
	return NULL;
}

static int IsFounder( CLAN_DATA *c , CLAN_MEMBER *m )
{
	return m && m->Rank==CLAN_RANK_OWNER && lstrcmpi( c->szFounder , m->szName )==0;
}

// the founder left the owners (only by the founder's own choice): the next owner becomes founder
static void ClanFixFounder( CLAN_DATA *c )
{
	for ( size_t i=0; i<c->Members.size(); i++ )
		if ( c->Members[i].Rank==CLAN_RANK_OWNER && lstrcmpi( c->Members[i].szName , c->szFounder )==0 ) return;
	for ( size_t i=0; i<c->Members.size(); i++ )
		if ( c->Members[i].Rank==CLAN_RANK_OWNER ) { lstrcpy( c->szFounder , c->Members[i].szName ); return; }
	c->szFounder[0] = 0;
}

static void CopyField( char *lpDest , const char *lpSrc , int Max )
{
	lstrcpyn( lpDest , lpSrc ? lpSrc : "" , Max );
	for ( char *p=lpDest; *p; p++ ) if ( *p=='\t' || *p=='\r' || *p=='\n' ) *p = ' ';
}

// The clan making box sends the Korean placeholder "설명없음." ("no description") as the note:
// shown as garbage in the English game. Such a note becomes the clan's name.
static void ClanFixNote( char *szNote , const char *szName )
{
	if ( !szNote[0] || strcmp( szNote , "\xBC\xB3\xB8\xED\xBE\xF8\xC0\xBD\x2E" )==0 ||
		strcmp( szNote , "\xBC\xB3\xB8\xED\xBE\xF8\xC0\xBD" )==0 )
		lstrcpyn( szNote , szName , 128 );
}

//---------------------------- keeping a clan: *CLAN_MIN_COUNT / *CLAN_REMOVE_DAYS ----------------------------

static int ClanMinRuleOn()
{
	return rsServerConfig.ClanMinCount>1 && rsServerConfig.ClanRemoveDays>0;
}

// Starts the countdown when a clan is under the minimum, clears it when it has enough again.
// Returns TRUE when it changed.
static int ClanUpdateMinState( CLAN_DATA *c , DWORD dwNow )
{
	if ( ClanMinRuleOn() && (int)c->Members.size()<rsServerConfig.ClanMinCount ) {
		if ( !c->dwBelowSince ) { c->dwBelowSince = dwNow; return TRUE; }
		return FALSE;
	}
	if ( c->dwBelowSince ) { c->dwBelowSince = 0; return TRUE; }
	return FALSE;
}

// seconds left before the clan is removed (only while it is under the minimum)
static int ClanSecondsLeft( CLAN_DATA *c , DWORD dwNow )
{
	if ( !c->dwBelowSince ) return 0x7FFFFFFF;
	int Left = rsServerConfig.ClanRemoveDays*86400 - (int)( dwNow-c->dwBelowSince );
	return Left>0 ? Left : 0;
}

//---------------------------- file ----------------------------

static void ClanSaveAll()
{
	FILE *fp;
	DWORD dwNow = (DWORD)time( NULL );

	for ( size_t i=0; i<Clans.size(); i++ ) ClanUpdateMinState( Clans[i] , dwNow );

	CreateDirectory( CLAN_DIR , NULL );
	fp = fopen( CLAN_FILE_TMP , "wb" );
	if ( !fp ) return;

	fprintf( fp , "// In-game clans (ClanInGame.cpp, clan.md). server.exe rewrites this file: edit it only while the server is stopped.\r\n" );
	fprintf( fp , "// MEMBER rank: 2 owner, 1 vice leader, 0 member\r\n" );
	fprintf( fp , "NEXTID\t%d\r\n" , NextClanID );
	for ( size_t i=0; i<Clans.size(); i++ ) {
		CLAN_DATA *c = Clans[i];
		fprintf( fp , "CLAN\t%d\t%d\t%u\t%d\t%d\t%s\r\n" , c->ClanID , c->MarkVer , (unsigned)c->dwRegiTime , c->ClanMoney , c->Point , c->szName );
		fprintf( fp , "NOTE\t%s\r\n" , c->szNote );
		fprintf( fp , "FOUNDER\t%s\r\n" , c->szFounder );
		if ( c->dwBelowSince ) fprintf( fp , "BELOW\t%u\r\n" , (unsigned)c->dwBelowSince );	// under *CLAN_MIN_COUNT since
		for ( size_t m=0; m<c->Members.size(); m++ ) {
			CLAN_MEMBER *lpM = &c->Members[m];
			fprintf( fp , "MEMBER\t%d\t%d\t%d\t%u\t%s\t%s\r\n" , lpM->Rank , lpM->JobCode , lpM->Level , (unsigned)lpM->dwJoinTime , lpM->szID , lpM->szName );
		}
		fprintf( fp , "END\r\n" );
	}
	fclose( fp );

	// clans.txt -> clans.bak, clans.tmp -> clans.txt
	remove( CLAN_FILE_BAK );
	rename( CLAN_FILE , CLAN_FILE_BAK );
	rename( CLAN_FILE_TMP , CLAN_FILE );
}

// split a line at tabs: up to Max fields, the last one keeps the rest of the line
static int SplitTabs( char *lpLine , char **lpFields , int Max )
{
	int n = 0;
	char *p = lpLine;
	while ( n<Max ) {
		lpFields[n++] = p;
		if ( n==Max ) break;
		char *t = strchr( p , '\t' );
		if ( !t ) break;
		*t = 0;
		p = t+1;
	}
	return n;
}

static void ClanLoad()
{
	FILE *fp;
	char szLine[512];
	char *f[8];
	CLAN_DATA *c = NULL;

	if ( ClansLoaded ) return;
	ClansLoaded = TRUE;

	CreateDirectory( CLAN_DIR , NULL );
	CreateDirectory( CLAN_MARK_DIR , NULL );

	fp = fopen( CLAN_FILE , "rb" );
	if ( !fp ) fp = fopen( CLAN_FILE_BAK , "rb" );		// the server stopped between the two renames
	if ( !fp ) return;

	while ( fgets( szLine , sizeof(szLine) , fp ) ) {
		int len = lstrlen( szLine );
		while ( len>0 && ( szLine[len-1]=='\r' || szLine[len-1]=='\n' ) ) szLine[--len] = 0;
		if ( !szLine[0] || ( szLine[0]=='/' && szLine[1]=='/' ) ) continue;

		if ( strncmp( szLine , "NEXTID\t" , 7 )==0 ) {
			NextClanID = atoi( szLine+7 );
		}
		else if ( strncmp( szLine , "CLAN\t" , 5 )==0 ) {
			if ( SplitTabs( szLine+5 , f , 6 )<6 ) { c = NULL; continue; }
			c = new CLAN_DATA;
			c->ClanID = atoi( f[0] );
			c->MarkVer = atoi( f[1] )%100;
			c->dwRegiTime = (DWORD)strtoul( f[2] , NULL , 10 );
			c->ClanMoney = atoi( f[3] );
			c->Point = atoi( f[4] );
			CopyField( c->szName , f[5] , sizeof(c->szName) );
			c->szNote[0] = 0;
			c->szFounder[0] = 0;
			c->dwBelowSince = 0;
			if ( c->ClanID<=0 || c->ClanID>999999 || FindClanByName( c->szName ) ) { delete c; c = NULL; continue; }
			Clans.push_back( c );
			if ( c->ClanID>=NextClanID ) NextClanID = c->ClanID+1;
		}
		else if ( c && strncmp( szLine , "NOTE\t" , 5 )==0 ) {
			CopyField( c->szNote , szLine+5 , sizeof(c->szNote) );
		}
		else if ( c && strncmp( szLine , "FOUNDER\t" , 8 )==0 ) {
			CopyField( c->szFounder , szLine+8 , sizeof(c->szFounder) );
		}
		else if ( c && strncmp( szLine , "BELOW\t" , 6 )==0 ) {
			c->dwBelowSince = (DWORD)strtoul( szLine+6 , NULL , 10 );
		}
		else if ( c && strncmp( szLine , "MEMBER\t" , 7 )==0 ) {
			if ( SplitTabs( szLine+7 , f , 6 )<6 ) continue;
			CLAN_MEMBER m;
			ZeroMemory( &m , sizeof(m) );
			m.Rank = atoi( f[0] );
			if ( m.Rank<CLAN_RANK_MEMBER || m.Rank>CLAN_RANK_OWNER ) m.Rank = CLAN_RANK_MEMBER;
			m.JobCode = atoi( f[1] );
			m.Level = atoi( f[2] );
			m.dwJoinTime = (DWORD)strtoul( f[3] , NULL , 10 );
			CopyField( m.szID , f[4] , sizeof(m.szID) );
			CopyField( m.szName , f[5] , sizeof(m.szName) );
			if ( m.szName[0] && !FindMember( m.szName , NULL ) ) c->Members.push_back( m );
		}
		else if ( strcmp( szLine , "END" )==0 ) {
			if ( c ) { ClanFixFounder( c ); ClanFixNote( c->szNote , c->szName ); }
			c = NULL;
		}
	}
	fclose( fp );
	if ( NextClanID<1 ) NextClanID = 1;
}

//---------------------------- clan marks ----------------------------

static void ClanMarkPath( char *lpPath , DWORD dwNum )
{
	wsprintf( lpPath , "%s\\%u.bmp" , CLAN_MARK_DIR , dwNum );
}

static int ReadMarkFile( DWORD dwNum , BYTE *lpBuff , int Max )
{
	char szPath[MAX_PATH];
	ClanMarkPath( szPath , dwNum );
	FILE *fp = fopen( szPath , "rb" );
	if ( !fp ) return 0;
	int len = (int)fread( lpBuff , 1 , Max , fp );
	fclose( fp );
	return len;
}

static int WriteMarkFile( DWORD dwNum , const BYTE *lpData , int len )
{
	char szPath[MAX_PATH];
	CreateDirectory( CLAN_DIR , NULL );
	CreateDirectory( CLAN_MARK_DIR , NULL );
	ClanMarkPath( szPath , dwNum );
	FILE *fp = fopen( szPath , "wb" );
	if ( !fp ) return FALSE;
	fwrite( lpData , 1 , len , fp );
	fclose( fp );
	return TRUE;
}

static void DeleteMarkFile( DWORD dwNum )
{
	char szPath[MAX_PATH];
	ClanMarkPath( szPath , dwNum );
	remove( szPath );
}

static void PutLE( BYTE *p , DWORD v , int n ) { for ( int i=0; i<n; i++ ) p[i] = (BYTE)( v>>(i*8) ); }
static DWORD GetLE( const BYTE *p , int n ) { DWORD v = 0; for ( int i=n-1; i>=0; i-- ) v = (v<<8)|p[i]; return v; }

static void MakeBmpHeader( BYTE *b )
{
	ZeroMemory( b , 54 );
	b[0] = 'B'; b[1] = 'M';
	PutLE( b+2 , CLAN_MARK_FILE_SIZE , 4 );
	PutLE( b+10 , 54 , 4 );
	PutLE( b+14 , 40 , 4 );
	PutLE( b+18 , 32 , 4 );
	PutLE( b+22 , 32 , 4 );
	PutLE( b+26 , 1 , 2 );
	PutLE( b+28 , 24 , 2 );
	PutLE( b+34 , 32*32*3 , 4 );
	PutLE( b+38 , 2835 , 4 );
	PutLE( b+42 , 2835 , 4 );
}

// a new clan's mark until an owner uploads one: a shield in a colour taken from the clan's name
static void MakeDefaultMark( CLAN_DATA *c , BYTE *b )
{
	DWORD h = 2166136261u;
	for ( const char *p=c->szName; *p; p++ ) h = ( h^(BYTE)*p )*16777619u;
	int r = 60+(h&0x7F), g = 60+((h>>8)&0x7F), bl = 60+((h>>16)&0x7F);

	MakeBmpHeader( b );
	for ( int y=0; y<32; y++ ) {						// y counts from the top
		BYTE *row = b+54+(31-y)*96;
		for ( int x=0; x<32; x++ ) {
			int dx = x<16 ? 15-x : x-16;				// distance from the centre line
			int edge = y<20 ? 14 : 14-((y-20)*14)/11;	// shield: straight sides, pointed bottom
			int R=0, G=0, B=0;
			if ( y>=2 && y<=30 && dx<=edge ) {
				int border = ( y<=3 || dx>=edge-1 );
				int stripe = ( dx<=2 );
				if ( border ) { R = 230; G = 200; B = 90; }
				else if ( stripe ) { R = r/2; G = g/2; B = bl/2; }
				else { R = r; G = g; B = bl; }
			}
			row[x*3+0] = (BYTE)B; row[x*3+1] = (BYTE)G; row[x*3+2] = (BYTE)R;
		}
	}
}

static int CheckMarkBmp( const BYTE *b , int len )
{
	if ( len!=CLAN_MARK_FILE_SIZE ) return FALSE;
	if ( b[0]!='B' || b[1]!='M' ) return FALSE;
	if ( GetLE( b+10 , 4 )!=54 || GetLE( b+14 , 4 )!=40 ) return FALSE;
	if ( GetLE( b+18 , 4 )!=32 || GetLE( b+22 , 4 )!=32 ) return FALSE;
	if ( GetLE( b+26 , 2 )!=1 || GetLE( b+28 , 2 )!=24 || GetLE( b+30 , 4 )!=0 ) return FALSE;
	return TRUE;
}

//---------------------------- talking to players ----------------------------

static void ClanWhisper( rsPLAYINFO *lpPlayInfo , const char *szMsg )
{
	TRANS_CHATMESSAGE	TransChatMessage;
	if ( !lpPlayInfo || !lpPlayInfo->lpsmSock ) return;
	ZeroMemory( &TransChatMessage , sizeof(TransChatMessage) );
	lstrcpyn( TransChatMessage.szMessage , szMsg , 200 );
	TransChatMessage.code = smTRANSCODE_WHISPERMESSAGE;
	TransChatMessage.size = 32+lstrlen(TransChatMessage.szMessage);
	TransChatMessage.dwIP = 0;
	TransChatMessage.dwObjectSerial = 0;
	lpPlayInfo->lpsmSock->Send( (char *)&TransChatMessage , TransChatMessage.size , TRUE );
}

static void ClanWhisperName( const char *szName , const char *szMsg )
{
	rsPLAYINFO *lpPlayInfo = FindUserFromName( (char *)szName );
	if ( lpPlayInfo ) ClanWhisper( lpPlayInfo , szMsg );
}

// online members (and anyone just removed) read their clan again: the client asks isClanMember
static void ClanRefreshPlayer( const char *szName )
{
	smTRANS_COMMAND	smTransCommand;
	rsPLAYINFO *lpPlayInfo = FindUserFromName( (char *)szName );
	if ( !lpPlayInfo || !lpPlayInfo->lpsmSock ) return;
	ZeroMemory( &smTransCommand , sizeof(smTransCommand) );
	smTransCommand.code = smTRANSCODE_CLAN_UPDATE;
	smTransCommand.size = sizeof(smTRANS_COMMAND);
	smTransCommand.WParam = lpPlayInfo->dwObjectSerial;
	lpPlayInfo->lpsmSock->Send2( (char *)&smTransCommand , smTransCommand.size , TRUE );
}

static void ClanRefreshAll( CLAN_DATA *c )
{
	for ( size_t i=0; i<c->Members.size(); i++ ) ClanRefreshPlayer( c->Members[i].szName );
}

static void ClanTellAll( CLAN_DATA *c , const char *szMsg )
{
	for ( size_t i=0; i<c->Members.size(); i++ ) ClanWhisperName( c->Members[i].szName , szMsg );
}

//---------------------------- requests ----------------------------

struct CLAN_ARGS {
	int		Count;
	char	szKey[24][16];
	char	szVal[24][64];
};

// '&' starts the next argument only when "name=" follows it: clan names may contain '&'
// (they can't contain '=' or spaces, ClanNameOk), so "clName=Tom&Jerry&expl=..." is one name.
static char *NextArg( char *p )
{
	for ( char *amp = strchr( p , '&' ); amp; amp = strchr( amp+1 , '&' ) ) {
		char *k = amp+1;
		while ( ( *k>='A' && *k<='Z' ) || ( *k>='a' && *k<='z' ) || ( *k>='0' && *k<='9' ) || *k=='_' ) k++;
		if ( k>amp+1 && *k=='=' ) return amp;
	}
	return NULL;
}

static void ParseArgs( char *lpQuery , CLAN_ARGS *lpArgs )
{
	lpArgs->Count = 0;
	char *p = lpQuery;
	while ( p && *p && lpArgs->Count<24 ) {
		char *amp = NextArg( p );
		if ( amp ) *amp = 0;
		char *eq = strchr( p , '=' );
		if ( eq ) {
			*eq = 0;
			lstrcpyn( lpArgs->szKey[lpArgs->Count] , p , 16 );
			lstrcpyn( lpArgs->szVal[lpArgs->Count] , eq+1 , 64 );
			// trim spaces like the old pages (Trim(Request(...)))
			char *v = lpArgs->szVal[lpArgs->Count];
			int len = lstrlen( v );
			while ( len>0 && v[len-1]==' ' ) v[--len] = 0;
			while ( *v==' ' ) memmove( v , v+1 , lstrlen(v) );
			lpArgs->Count++;
		}
		p = amp ? amp+1 : NULL;
	}
}

static const char *Arg( CLAN_ARGS *lpArgs , const char *szKey )
{
	for ( int i=0; i<lpArgs->Count; i++ )
		if ( lstrcmpi( lpArgs->szKey[i] , szKey )==0 ) return lpArgs->szVal[i];
	return "";
}

struct CLAN_REPLY {
	char	*Buff;
	int		Len;
	int		Max;
};

static void Put( CLAN_REPLY *r , const char *fmt , ... )
{
	char szBuff[1024];
	va_list args;
	va_start( args , fmt );
	vsnprintf( szBuff , sizeof(szBuff)-1 , fmt , args );
	va_end( args );
	szBuff[sizeof(szBuff)-1] = 0;
	int len = lstrlen( szBuff );
	if ( r->Len+len>=r->Max ) len = r->Max-r->Len-1;
	if ( len<=0 ) return;
	memcpy( r->Buff+r->Len , szBuff , len );
	r->Len += len;
	r->Buff[r->Len] = 0;
}

static void FormatDay( char *lpBuff , DWORD dwTime )
{
	time_t t = (time_t)dwTime;
	struct tm *lpTm = localtime( &t );
	if ( lpTm ) wsprintf( lpBuff , "%d-%02d-%02d" , lpTm->tm_year+1900 , lpTm->tm_mon+1 , lpTm->tm_mday );
	else lstrcpy( lpBuff , "2026-01-01" );
}

// CNFlag: the clan's SOD crowns from the last closed season (SodScore.cpp): its place 1-3 in
// Bellatra in bits 0-3, in Ardor in bits 4-7. The client draws the crown next to members' names.
static int ClanRankOrder( CLAN_DATA *c )
{
	return SodLedger_ClanFlag( c->ClanID );
}

// The character a request is about must be this player's: the one in the world, or (at character
// select, where the client checks a character before deleting it) one of this account's.
static int ClanOwnsChar( rsPLAYINFO *lpPlayInfo , const char *szChaName )
{
	CLAN_MEMBER *m;
	if ( !szChaName[0] ) return FALSE;
	if ( lpPlayInfo->smCharInfo.szName[0] )
		return lstrcmpi( lpPlayInfo->smCharInfo.szName , szChaName )==0;
	m = FindMember( szChaName , NULL );
	if ( !m ) return TRUE;					// not in a clan: nothing to protect
	return lpPlayInfo->szID[0] && lstrcmpi( m->szID , lpPlayInfo->szID )==0;
}

// Who is doing a request. The clan menu often sends another name than its own: members and vice
// leaders read the member list with the leader's name (ReadClan( ..., cldata.ClanZang_Name ) -
// refused, that was error 45), and the leader menu passes the leader's name for invites. So in the
// world it is always the player's own character; at character select (deleting a character) it is
// the named character, if it is one of this account's. NULL: nobody allowed.
static const char *ClanActor( rsPLAYINFO *lpPlayInfo , const char *szChaName )
{
	if ( lpPlayInfo->smCharInfo.szName[0] ) return lpPlayInfo->smCharInfo.szName;
	return ( szChaName[0] && ClanOwnsChar( lpPlayInfo , szChaName ) ) ? szChaName : NULL;
}

static void Page_isClanMember( rsPLAYINFO *lpPlayInfo , CLAN_ARGS *a , CLAN_REPLY *r )
{
	const char *chname = ClanActor( lpPlayInfo , Arg( a , "chname" ) );
	CLAN_DATA *c;
	CLAN_MEMBER *m;
	char szRegi[32];

	if ( !chname ) { Put( r , "Code=100\r" ); return; }
	m = FindMember( chname , &c );
	if ( !m ) {
		// not in a clan: what making one costs (the client's g_ClanMakeMoney / g_ClanMakeLevel)
		Put( r , "Code=0\rCMoney=%d\rCNFlag=0\rCLevel=%d\r" , rsServerConfig.ClanMakeMoney , rsServerConfig.ClanMakeLevel );
		Put( r , "CMinCnt=%d\rCRemoveDays=%d\r" , ClanMinRuleOn() ? rsServerConfig.ClanMinCount : 0 , rsServerConfig.ClanRemoveDays );
		return;
	}

	// Owners all get the leader's menu: the client takes CZang as the leader, so every owner
	// sees their own name there. Vice leaders see their own name as the sub-chief.
	int Code = m->Rank==CLAN_RANK_OWNER ? 2 : ( m->Rank==CLAN_RANK_VICE ? 5 : 1 );
	const char *lpZang = m->Rank==CLAN_RANK_OWNER ? m->szName : c->szFounder;
	const char *lpSub = "";
	if ( m->Rank==CLAN_RANK_VICE ) lpSub = m->szName;
	else {
		for ( size_t i=0; i<c->Members.size(); i++ )
			if ( c->Members[i].Rank==CLAN_RANK_VICE ) { lpSub = c->Members[i].szName; break; }
	}
	FormatDay( szRegi , c->dwRegiTime );

	Put( r , "Code=%d\rCName=%s\rCNote=%s\rCZang=%s\r" , Code , c->szName , c->szNote , lpZang );
	if ( lpSub[0] ) Put( r , "CSubChip=%s\r" , lpSub );
	// Under *CLAN_MIN_COUNT members: CStats=0 (the client's "not officially registered yet", which
	// shows the days left at the clan NPC and greys out Hand over / Appoint sub-chief). The client
	// counts 10 days from CSec (days left = 10 - CSec/86400; on the last day hours and minutes are
	// 864000 - CSec), so CSec is set to give the real time left whatever *CLAN_REMOVE_DAYS is.
	DWORD dwNow = (DWORD)time( NULL );
	ClanUpdateMinState( c , dwNow );
	int Stats = c->dwBelowSince ? 0 : 1;
	int Sec = Stats ? 60 : 864000 - ClanSecondsLeft( c , dwNow );
	Put( r , "CStats=%d\rCMCnt=%d\rCIMG=%u\rCSec=%d\rCRegiD=%s\rCLimitD=%s\rCDelActive=1\r" ,
		Stats , (int)c->Members.size() , ClanMarkNum( c ) , Sec , szRegi , "2099-12-31" );
	Put( r , "CMinCnt=%d\rCRemoveDays=%d\r" , ClanMinRuleOn() ? rsServerConfig.ClanMinCount : 0 , rsServerConfig.ClanRemoveDays );
	Put( r , "CPFlag=0\rCKFlag=0\rCMoney=%d\rCNFlag=%d\r" , c->ClanMoney , ClanRankOrder( c ) );
}

static void Page_isCheckClanJang( rsPLAYINFO *lpPlayInfo , CLAN_ARGS *a , CLAN_REPLY *r )
{
	// "does this account already lead a clan": only the founder counts, so an owner's other
	// characters may still make their own clan
	for ( size_t i=0; i<Clans.size() && lpPlayInfo->szID[0]; i++ ) {
		CLAN_MEMBER *m = FindMember( Clans[i]->szFounder , NULL );
		if ( m && lstrcmpi( m->szID , lpPlayInfo->szID )==0 ) {
			Put( r , "Code=1\r" );
			return;
		}
	}
	Put( r , "Code=0\r" );
}

// A clan name: 2-19 bytes (the client keeps 20 with the end mark). Any symbol (there is no SQL),
// Korean too; only what the reply format can't carry is refused: spaces and control characters
// (the client reads each "Key=value" up to a space) and '=' (the key/value mark).
static int ClanNameOk( const char *szName )
{
	int len = lstrlen( szName );
	if ( len<2 || len>19 ) return FALSE;
	for ( const BYTE *p=(const BYTE *)szName; *p; p++ ) {
		if ( *p<=' ' || *p==0x7F || *p=='=' ) return FALSE;
	}
	return TRUE;
}

static void Page_isCheckClanName( rsPLAYINFO *lpPlayInfo , CLAN_ARGS *a , CLAN_REPLY *r )
{
	const char *clname = Arg( a , "ClName" );
	if ( !clname[0] ) { Put( r , "Code=100\r" ); return; }
	if ( !ClanNameOk( clname ) )
		ClanWhisper( lpPlayInfo , "> Clan names are 2-19 characters. Any symbol is fine except spaces and =." );
	// a name that cannot be used is answered like a name that is taken
	Put( r , ( FindClanByName( clname ) || !ClanNameOk( clname ) ) ? "Code=1\r" : "Code=0\r" );
}

static void Page_isCheckClanNum( rsPLAYINFO *lpPlayInfo , CLAN_ARGS *a , CLAN_REPLY *r )
{
	const char *num = Arg( a , "num" );
	CLAN_DATA *c = num[0] ? FindClanByNum( (DWORD)strtoul( num , NULL , 10 ) ) : NULL;
	if ( !num[0] ) { Put( r , "Code=100\r" ); return; }
	if ( !c ) { Put( r , "Code=0\r" ); return; }
	Put( r , "Code=1\rCName=%s\rCNote=%s\r" , c->szName , c->szNote );
}

static void Page_clanInsert( rsPLAYINFO *lpPlayInfo , CLAN_ARGS *a , CLAN_REPLY *r )
{
	const char *chname = Arg( a , "chname" );
	const char *clname = Arg( a , "clName" );
	const char *expl = Arg( a , "expl" );
	char szMsg[256];

	// only the character in the world, at the clan NPC
	if ( !chname[0] || !clname[0] || !lpPlayInfo->smCharInfo.szName[0] ||
		lstrcmpi( lpPlayInfo->smCharInfo.szName , chname )!=0 ) { Put( r , "Code=100\r" ); return; }

	if ( FindMember( chname , NULL ) ) { Put( r , "Code=2\rCMoney=0\r" ); return; }			// already in a clan
	if ( FindClanByName( clname ) || !ClanNameOk( clname ) ) {
		if ( !ClanNameOk( clname ) )
			ClanWhisper( lpPlayInfo , "> Clan names are 2-19 characters. Any symbol is fine except spaces and =." );
		Put( r , "Code=3\rCMoney=0\r" );
		return;
	}
	if ( lpPlayInfo->smCharInfo.Level<rsServerConfig.ClanMakeLevel ) {
		wsprintf( szMsg , "> You need level %d to make a clan." , rsServerConfig.ClanMakeLevel );
		ClanWhisper( lpPlayInfo , szMsg );
		Put( r , "Code=100\r" );
		return;
	}
	if ( NextClanID>999999 ) { Put( r , "Code=100\r" ); return; }

	CLAN_DATA *c = new CLAN_DATA;
	c->ClanID = NextClanID++;
	c->MarkVer = 0;
	CopyField( c->szName , clname , sizeof(c->szName) );
	CopyField( c->szNote , expl , sizeof(c->szNote) );
	for ( char *p=c->szNote; *p; p++ ) if ( *p=='&' || *p=='=' ) *p = ' ';
	ClanFixNote( c->szNote , c->szName );
	lstrcpy( c->szFounder , lpPlayInfo->smCharInfo.szName );
	c->dwRegiTime = (DWORD)time( NULL );
	c->ClanMoney = 0;
	c->Point = 0;
	c->dwBelowSince = 0;			// ClanSaveAll starts the *CLAN_MIN_COUNT countdown if it applies

	CLAN_MEMBER m;
	ZeroMemory( &m , sizeof(m) );
	lstrcpy( m.szName , lpPlayInfo->smCharInfo.szName );
	lstrcpyn( m.szID , lpPlayInfo->szID , sizeof(m.szID) );
	m.Rank = CLAN_RANK_OWNER;
	m.JobCode = (int)lpPlayInfo->smCharInfo.JOB_CODE;
	m.Level = lpPlayInfo->smCharInfo.Level;
	m.dwJoinTime = c->dwRegiTime;
	c->Members.push_back( m );
	Clans.push_back( c );

	BYTE Mark[CLAN_MARK_FILE_SIZE];
	MakeDefaultMark( c , Mark );
	WriteMarkFile( ClanMarkNum( c ) , Mark , CLAN_MARK_FILE_SIZE );
	ClanSaveAll();

	// the client takes the gold itself (g_ClanMakeMoney, from CMoney= in isClanMember's answer)
	Put( r , "Code=1\rCMoney=%d\r" , rsServerConfig.ClanMakeMoney );

	wsprintf( szMsg , "> Clan [%s] is made. Upload a clan mark at the clan NPC (Clan mark button)." , c->szName );
	ClanWhisper( lpPlayInfo , szMsg );
	if ( c->dwBelowSince ) {
		wsprintf( szMsg , "> A clan needs %d members to stay. You have %d days to recruit them, or it is disbanded." ,
			rsServerConfig.ClanMinCount , rsServerConfig.ClanRemoveDays );
		ClanWhisper( lpPlayInfo , szMsg );
	}
}

// Every minute (rsClanWeb_Tick): clans under *CLAN_MIN_COUNT members for *CLAN_REMOVE_DAYS are removed.
static void ClanRemoveExpired()
{
	DWORD dwNow = (DWORD)time( NULL );
	int Changed = 0;
	char szMsg[256];

	for ( size_t i=0; i<Clans.size(); i++ ) Changed |= ClanUpdateMinState( Clans[i] , dwNow );

	for ( size_t i=0; i<Clans.size(); ) {
		CLAN_DATA *c = Clans[i];
		if ( !c->dwBelowSince || ClanSecondsLeft( c , dwNow )>0 ) { i++; continue; }

		std::vector<CLAN_MEMBER> Old = c->Members;
		wsprintf( szMsg , "> Clan [%s] has been disbanded: it had fewer than %d members for %d days." ,
			c->szName , rsServerConfig.ClanMinCount , rsServerConfig.ClanRemoveDays );

		// a line in DataServer\Clan\removed.log for each removed clan
		FILE *fp = fopen( CLAN_DIR "\\removed.log" , "ab" );
		if ( fp ) {
			char szDay[32];
			FormatDay( szDay , dwNow );
			fprintf( fp , "%s clan [%s] id %d removed: %d members (minimum %d) since %u, founder %s\r\n" , szDay , c->szName ,
				c->ClanID , (int)c->Members.size() , rsServerConfig.ClanMinCount , (unsigned)c->dwBelowSince , c->szFounder );
			fclose( fp );
		}

		ClanDelete( c );			// takes it out of Clans: i now points at the next one
		Changed = 1;
		for ( size_t m=0; m<Old.size(); m++ ) {
			ClanWhisperName( Old[m].szName , szMsg );
			ClanRefreshPlayer( Old[m].szName );
		}
	}
	if ( Changed ) ClanSaveAll();
}

// server.exe's timer (OnSever.cpp WM_TIMER): looks at the clans once a minute
void rsClanWeb_Tick()
{
	static DWORD dwLast = 0;
	DWORD dwNow = GetCurrentTime();
	if ( !rsServerConfig.ClanInGame ) return;
	if ( dwLast && dwNow-dwLast<60000 ) return;
	dwLast = dwNow;
	ClanLoad();
	EnterCriticalSection( &csClans );
	ClanRemoveExpired();
	LeaveCriticalSection( &csClans );
}

static void Page_clanInsertClanWon( rsPLAYINFO *lpPlayInfo , CLAN_ARGS *a , CLAN_REPLY *r )
{
	const char *chname = ClanActor( lpPlayInfo , Arg( a , "chname" ) );		// the owner / vice leader inviting
	const char *clname = Arg( a , "clName" );
	const char *clwon = Arg( a , "clwon" );
	CLAN_DATA *c, *c2;
	CLAN_MEMBER *lpLeader;
	char szMsg[256];

	if ( !chname || !clname[0] || !clwon[0] ) { Put( r , "Code=100\r" ); return; }
	lpLeader = FindMember( chname , &c );
	if ( !lpLeader || lstrcmpi( c->szName , clname )!=0 || lpLeader->Rank==CLAN_RANK_MEMBER ) { Put( r , "Code=0\r" ); return; }
	if ( FindMember( clwon , &c2 ) ) { Put( r , "Code=0\r" ); return; }		// already in a clan

	// the new member must be in the world (they have just said yes to the invitation)
	rsPLAYINFO *lpTarget = FindUserFromName( (char *)clwon );
	if ( !lpTarget ) { Put( r , "Code=0\r" ); return; }

	if ( rsServerConfig.ClanMaxMembers>0 && (int)c->Members.size()>=rsServerConfig.ClanMaxMembers ) {
		wsprintf( szMsg , "> Clan [%s] is full (%d members)." , c->szName , rsServerConfig.ClanMaxMembers );
		ClanWhisper( lpPlayInfo , szMsg );
		Put( r , "Code=4\r" );
		return;
	}

	CLAN_MEMBER m;
	ZeroMemory( &m , sizeof(m) );
	lstrcpyn( m.szName , lpTarget->smCharInfo.szName , sizeof(m.szName) );
	lstrcpyn( m.szID , lpTarget->szID , sizeof(m.szID) );
	m.Rank = CLAN_RANK_MEMBER;
	m.JobCode = (int)lpTarget->smCharInfo.JOB_CODE;
	m.Level = lpTarget->smCharInfo.Level;
	m.dwJoinTime = (DWORD)time( NULL );
	c->Members.push_back( m );
	ClanSaveAll();

	Put( r , "Code=1\r" );
}

static void Page_GetAllMyClanMember( rsPLAYINFO *lpPlayInfo , CLAN_ARGS *a , CLAN_REPLY *r )
{
	// Members and vice leaders ask with the leader's name (cldata.ClanZang_Name): the list is
	// given to anyone in the same clan as the name asked about.
	const char *lpAsked = Arg( a , "chname" );
	const char *chname = ClanActor( lpPlayInfo , lpAsked );
	CLAN_DATA *c, *c2;
	CLAN_MEMBER *m;
	int n = 0, pass;

	if ( !chname ) { Put( r , "Code=100\r" ); return; }
	m = FindMember( chname , &c );
	if ( !m ) { Put( r , "Code=0\r" ); return; }
	if ( lpAsked[0] && lstrcmpi( lpAsked , chname )!=0 && ( !FindMember( lpAsked , &c2 ) || c2!=c ) ) { Put( r , "Code=0\r" ); return; }

	Put( r , "Code=1\rCClanName=%s\rCClanZang=%s\r" , c->szName , m->Rank==CLAN_RANK_OWNER ? m->szName : c->szFounder );
	// the vice leaders, for the leader menu's Sub Chief list (which one to release, ClanWeb_IsVice).
	// Before the CMem= lines: the client reads every line after the first CMem= as a name.
	Put( r , "CVices=" );
	for ( size_t i=0, k=0; i<c->Members.size(); i++ ) {
		if ( c->Members[i].Rank!=CLAN_RANK_VICE ) continue;
		Put( r , k++ ? ",%s" : "%s" , c->Members[i].szName );
	}
	Put( r , "\r" );
	// owners, then vice leaders, then members. The client keeps 100 names and copies the reply into
	// 2048 bytes (ParsigClanWon), so the list stops before either is reached.
	for ( pass=CLAN_RANK_OWNER; pass>=CLAN_RANK_MEMBER; pass-- ) {
		for ( size_t i=0; i<c->Members.size() && n<CLAN_LIST_MAX; i++ ) {
			if ( c->Members[i].Rank!=pass ) continue;
			if ( r->Len+6+lstrlen( c->Members[i].szName )+1>=2000 ) break;
			Put( r , "CMem=%s\r" , c->Members[i].szName );
			n++;
		}
	}
}

static void ClanDelete( CLAN_DATA *c )
{
	for ( size_t i=0; i<Clans.size(); i++ ) {
		if ( Clans[i]==c ) { Clans.erase( Clans.begin()+i ); break; }
	}
	DeleteMarkFile( ClanMarkNum( c ) );
	delete c;
}

static void ClanRemoveMember( CLAN_DATA *c , const char *szName )
{
	for ( size_t i=0; i<c->Members.size(); i++ ) {
		if ( lstrcmpi( c->Members[i].szName , szName )==0 ) { c->Members.erase( c->Members.begin()+i ); break; }
	}
	ClanFixFounder( c );
}

static void Page_clanRemove( rsPLAYINFO *lpPlayInfo , CLAN_ARGS *a , CLAN_REPLY *r )
{
	const char *chname = ClanActor( lpPlayInfo , Arg( a , "chname" ) );
	const char *clname = Arg( a , "clName" );
	CLAN_DATA *c;
	CLAN_MEMBER *m;
	char szMsg[256];

	if ( !chname || !clname[0] ) { Put( r , "Code=100\r" ); return; }
	m = FindMember( chname , &c );
	if ( !m || lstrcmpi( c->szName , clname )!=0 || m->Rank!=CLAN_RANK_OWNER ) { Put( r , "Code=0\r" ); return; }

	if ( !IsFounder( c , m ) ) {
		// Another owner (also: deleting an owner's character). Only the founder disbands the
		// clan: this owner just leaves it.
		ClanRemoveMember( c , chname );
		ClanSaveAll();
		wsprintf( szMsg , "> %s has left clan [%s]." , chname , c->szName );
		ClanTellAll( c , szMsg );
		ClanRefreshAll( c );
		Put( r , "Code=1\r" );
		return;
	}

	std::vector<CLAN_MEMBER> Old = c->Members;
	wsprintf( szMsg , "> Clan [%s] has been disbanded." , c->szName );
	ClanDelete( c );
	ClanSaveAll();
	for ( size_t i=0; i<Old.size(); i++ ) {
		if ( lstrcmpi( Old[i].szName , chname )==0 ) continue;
		ClanWhisperName( Old[i].szName , szMsg );
		ClanRefreshPlayer( Old[i].szName );
	}
	Put( r , "Code=1\r" );
}

static void Page_clanWonRelease( rsPLAYINFO *lpPlayInfo , CLAN_ARGS *a , CLAN_REPLY *r )
{
	const char *chname = ClanActor( lpPlayInfo , Arg( a , "chname" ) );
	const char *clname = Arg( a , "clName" );
	CLAN_DATA *c, *c2;
	CLAN_MEMBER *lpMe, *lpTarget;
	int Removed = 0, Refused = 0;
	char szMsg[256];
	std::vector<std::string> Gone;

	if ( !chname || !clname[0] ) { Put( r , "Code=100\r" ); return; }
	lpMe = FindMember( chname , &c );
	if ( !lpMe || lstrcmpi( c->szName , clname )!=0 || lpMe->Rank==CLAN_RANK_MEMBER ) { Put( r , "Code=0\r" ); return; }
	int MeFounder = IsFounder( c , lpMe );
	int MeRank = lpMe->Rank;

	// clwon1=...&clwon2=... : everyone the leader ticked
	for ( int i=0; i<a->Count; i++ ) {
		if ( _strnicmp( a->szKey[i] , "clwon" , 5 )!=0 || !a->szVal[i][0] ) continue;
		lpTarget = FindMember( a->szVal[i] , &c2 );
		if ( !lpTarget || c2!=c ) continue;
		if ( lstrcmpi( lpTarget->szName , chname )==0 ) { Refused++; continue; }
		// owners remove vice leaders and members, vice leaders only members, the founder anyone
		if ( IsFounder( c , lpTarget ) ||
			( lpTarget->Rank==CLAN_RANK_OWNER && !MeFounder ) ||
			( lpTarget->Rank==CLAN_RANK_VICE && MeRank!=CLAN_RANK_OWNER ) ) { Refused++; continue; }
		Gone.push_back( lpTarget->szName );
		ClanRemoveMember( c , lpTarget->szName );
		Removed++;
	}
	if ( Removed ) ClanSaveAll();
	for ( size_t i=0; i<Gone.size(); i++ ) {
		wsprintf( szMsg , "> You have been removed from clan [%s]." , c->szName );
		ClanWhisperName( Gone[i].c_str() , szMsg );
		ClanRefreshPlayer( Gone[i].c_str() );
	}
	if ( Refused ) ClanWhisper( lpPlayInfo , "> Some were not removed: only the founder removes owners, and only owners remove vice leaders." );
	if ( Removed ) ClanRefreshAll( c );
	Put( r , Removed ? "Code=1\r" : ( Refused ? "Code=4\r" : "Code=0\r" ) );
}

static void Page_clanWonSelfLeave( rsPLAYINFO *lpPlayInfo , CLAN_ARGS *a , CLAN_REPLY *r )
{
	const char *chname = ClanActor( lpPlayInfo , Arg( a , "chname" ) );		// the one leaving
	const char *clname = Arg( a , "clName" );
	CLAN_DATA *c;
	CLAN_MEMBER *m;
	char szMsg[256];

	if ( !chname || !clname[0] ) { Put( r , "Code=100\r" ); return; }
	m = FindMember( chname , &c );
	if ( !m || lstrcmpi( c->szName , clname )!=0 ) { Put( r , "Code=0\r" ); return; }
	if ( IsFounder( c , m ) ) { Put( r , "Code=4\r" ); return; }		// the founder disbands instead

	ClanRemoveMember( c , chname );
	ClanSaveAll();
	wsprintf( szMsg , "> %s has left clan [%s]." , chname , c->szName );
	ClanTellAll( c , szMsg );
	ClanRefreshAll( c );
	Put( r , "Code=1\r" );
}

// who may change ranks: an owner of the same clan (only the founder changes another owner)
static CLAN_MEMBER *ClanRankRequester( rsPLAYINFO *lpPlayInfo , CLAN_DATA **lppClan )
{
	CLAN_MEMBER *m;
	if ( !lpPlayInfo->smCharInfo.szName[0] ) return NULL;
	m = FindMember( lpPlayInfo->smCharInfo.szName , lppClan );
	if ( !m || m->Rank!=CLAN_RANK_OWNER ) return NULL;
	return m;
}

// Set a member's rank. Returns 1 done, 0 not allowed / not a member, 3 that rank is full.
static int ClanSetRank( rsPLAYINFO *lpPlayInfo , const char *szTarget , int NewRank , char *lpMsg )
{
	CLAN_DATA *c, *c2;
	CLAN_MEMBER *lpMe, *lpTarget;
	static const char *szRankName[3] = { "a member" , "a vice leader" , "an owner" };

	lpMsg[0] = 0;
	lpMe = ClanRankRequester( lpPlayInfo , &c );
	if ( !lpMe ) { lstrcpy( lpMsg , "> Only clan owners can change ranks." ); return 0; }
	lpTarget = FindMember( szTarget , &c2 );
	if ( !lpTarget || c2!=c ) { wsprintf( lpMsg , "> %s is not in clan [%s]." , szTarget , c->szName ); return 0; }
	if ( lpTarget->Rank==NewRank ) { wsprintf( lpMsg , "> %s is already %s." , lpTarget->szName , szRankName[NewRank] ); return 1; }
	if ( IsFounder( c , lpTarget ) ) { lstrcpy( lpMsg , "> The founder's rank cannot be changed." ); return 0; }
	if ( lpTarget->Rank==CLAN_RANK_OWNER && !IsFounder( c , lpMe ) ) { lstrcpy( lpMsg , "> Only the founder can change another owner's rank." ); return 0; }
	if ( NewRank==CLAN_RANK_OWNER && ClanCountRank( c , CLAN_RANK_OWNER )>=rsServerConfig.ClanMaxOwners ) {
		wsprintf( lpMsg , "> Clan [%s] already has %d owners." , c->szName , rsServerConfig.ClanMaxOwners );
		return 3;
	}
	if ( NewRank==CLAN_RANK_VICE && ClanCountRank( c , CLAN_RANK_VICE )>=rsServerConfig.ClanMaxVices ) {
		wsprintf( lpMsg , "> Clan [%s] already has %d vice leaders." , c->szName , rsServerConfig.ClanMaxVices );
		return 3;
	}
	lpTarget->Rank = NewRank;
	ClanSaveAll();
	wsprintf( lpMsg , "> %s is now %s of clan [%s]." , lpTarget->szName , szRankName[NewRank] , c->szName );
	ClanTellAll( c , lpMsg );
	ClanRefreshAll( c );
	lpMsg[0] = 0;		// everyone was told already
	return 1;
}

// "Appoint sub-chief" in the leader menu: one more vice leader (up to *CLAN_MAX_VICES)
static void Page_ClanSubChipUpdate( rsPLAYINFO *lpPlayInfo , CLAN_ARGS *a , CLAN_REPLY *r )
{
	char szMsg[256];
	int ret = ClanSetRank( lpPlayInfo , Arg( a , "chname" ) , CLAN_RANK_VICE , szMsg );
	if ( szMsg[0] ) ClanWhisper( lpPlayInfo , szMsg );
	Put( r , "Code=%d\r" , ret );
}

// "Release sub-chief": that vice leader goes back to member
static void Page_ClanSubChipRelease( rsPLAYINFO *lpPlayInfo , CLAN_ARGS *a , CLAN_REPLY *r )
{
	char szMsg[256];
	CLAN_DATA *c;
	CLAN_MEMBER *m = FindMember( Arg( a , "chname" ) , &c );
	if ( m && m->Rank!=CLAN_RANK_VICE ) { Put( r , "Code=2\r" ); return; }
	int ret = ClanSetRank( lpPlayInfo , Arg( a , "chname" ) , CLAN_RANK_MEMBER , szMsg );
	if ( szMsg[0] ) ClanWhisper( lpPlayInfo , szMsg );
	Put( r , "Code=%d\r" , ret ? 1 : 0 );
}

// "Hand over" in the leader menu: that member becomes another owner (up to *CLAN_MAX_OWNERS).
// The one handing over stays an owner and pays nothing.
static void Page_clanChipChange( rsPLAYINFO *lpPlayInfo , CLAN_ARGS *a , CLAN_REPLY *r )
{
	char szMsg[256];
	CLAN_DATA *c;
	CLAN_MEMBER *m = FindMember( Arg( a , "chname" ) , &c );
	if ( !m ) { Put( r , "Code=2\r" ); return; }
	int ret = ClanSetRank( lpPlayInfo , Arg( a , "chname" ) , CLAN_RANK_OWNER , szMsg );
	if ( szMsg[0] ) ClanWhisper( lpPlayInfo , szMsg );
	Put( r , "Code=%d\r" , ret==1 ? 1 : 5 );
}

static void Page_isFlag( rsPLAYINFO *lpPlayInfo , CLAN_ARGS *a , CLAN_REPLY *r )
{
	// the old pages only said whether the character is in a clan
	const char *chname = Arg( a , "chname" );
	if ( !chname[0] ) chname = Arg( a , "chName" );
	Put( r , FindMember( chname , NULL ) ? "Code=1\r" : "Code=0\r" );
}

static void Page_sod2info( rsPLAYINFO *lpPlayInfo , CLAN_ARGS *a , CLAN_REPLY *r )
{
	const char *chname = Arg( a , "chname" );
	int index = atoi( Arg( a , "index" ) );
	char szDay[32];

	// the arena of the Karina this player talked to (Svr_Damge.cpp sets SodKarinaArena)
	int Arena = ( lpPlayInfo->SodKarinaArena==1 && rsServerConfig.SodRookie ) ? 1 : 0;
	int OwnerID = SodLedger_OwnerClan( Arena , 0 );
	CLAN_DATA *lpTop = OwnerID ? FindClanByNum( (DWORD)OwnerID ) : NULL;

	if ( index==1 ) {
		// the arena page: the owner clan (last season's best), and what this character is to it
		CLAN_DATA *c;
		CLAN_MEMBER *m = FindMember( chname , &c );
		int Tax = SodLedger_TaxRate( Arena );
		if ( !lpTop ) {
			// no owner yet. A clan leader with clan money left (from an earlier ownership) may still take it.
			if ( m && m->Rank==CLAN_RANK_OWNER && c->ClanMoney>0 )
				Put( r , "Code=4|CClanMoney=%d|CTax=%d|CName=%s|CNote=%s|CZang=%s|CIMG=%u|" , c->ClanMoney , Tax ,
					"(no owner yet)" , "The clan with the most points at the end of the week owns the arena." , "-" , ClanMarkNum( c ) );
			else
				Put( r , "Code=0|CClanMoney=0|CTax=%d|CName=%s|CNote=%s|CZang=%s|CIMG=0|" , Tax ,
					"(no owner yet)" , "The clan with the most points at the end of the week owns the arena." , "-" );
			return;
		}
		int Code = 0;
		if ( m && c==lpTop ) Code = m->Rank==CLAN_RANK_OWNER ? 1 : ( m->Rank==CLAN_RANK_VICE ? 2 : 3 );
		else if ( m ) Code = m->Rank==CLAN_RANK_OWNER ? ( c->ClanMoney>0 ? 4 : 5 ) : ( m->Rank==CLAN_RANK_VICE ? 5 : 6 );
		Put( r , "Code=%d|CClanMoney=%d|CTax=%d|CName=%s|CNote=%s|CZang=%s|CIMG=%u|" , Code ,
			Code==1 ? lpTop->ClanMoney : ( Code==4 ? c->ClanMoney : 0 ) , Tax , lpTop->szName , lpTop->szNote , lpTop->szFounder , ClanMarkNum( lpTop ) );
		// TotalEMoney: the tax paid to the owner this season; TotalMoney: the clan's money now
		if ( Code>=1 && Code<=3 ) Put( r , "TotalEMoney=%d|TotalMoney=%d|" , SodLedger_SeasonTax( Arena ) , lpTop->ClanMoney );
		return;
	}
	if ( index==3 ) {
		// this season's ten best clans in this arena
		int Id[10] , Pts[10];
		int n = SodLedger_SeasonClans( Arena , Id , Pts , 10 );
		int Shown = 0;
		for ( int i=0; i<n; i++ ) {
			CLAN_DATA *c = FindClanByNum( (DWORD)Id[i] );
			if ( !c ) continue;
			if ( !Shown ) Put( r , "Code=1\r" );
			FormatDay( szDay , c->dwRegiTime );
			Put( r , "CIMG=%u\rCName=%s\rCPoint=%d\rCRegistDay=%s\r" , ClanMarkNum( c ) , c->szName , Pts[i] , szDay );
			Shown++;
		}
		if ( !Shown ) Put( r , "Code=0" );
		return;
	}
	Put( r , "Code=104" );
}

// LogDebug\Clan.log: every clan request and its answer, so a clan menu error number can be traced
// to what was asked and answered (clan.md has the table of error numbers). Rolls over at 5 MB.
static void ClanLogRequest( rsPLAYINFO *lpPlayInfo , const char *szPage , const char *szQuery , const char *lpReply , int ReplyLen , int Binary )
{
	char szLine[1200];
	SYSTEMTIME st;
	int n;

	FILE *fp = fopen( "LogDebug\\Clan.log" , "ab" );
	if ( !fp ) return;
	fseek( fp , 0 , SEEK_END );
	if ( ftell( fp )>5*1024*1024 ) {
		fclose( fp );
		remove( "LogDebug\\Clan.old.log" );
		rename( "LogDebug\\Clan.log" , "LogDebug\\Clan.old.log" );
		fp = fopen( "LogDebug\\Clan.log" , "ab" );
		if ( !fp ) return;
	}
	GetLocalTime( &st );
	n = snprintf( szLine , sizeof(szLine)-1 , "%02d:%02d:%02d %s/%s %s?%s -> " , st.wHour , st.wMinute , st.wSecond ,
		lpPlayInfo->szID , lpPlayInfo->smCharInfo.szName[0] ? lpPlayInfo->smCharInfo.szName : "-" , szPage , szQuery ? szQuery : "" );
	if ( n<0 ) n = sizeof(szLine)-1;
	if ( Binary ) n += snprintf( szLine+n , sizeof(szLine)-1-n , "%d bytes" , ReplyLen );
	else {
		for ( int i=0; i<ReplyLen && n<(int)sizeof(szLine)-4; i++ )
			szLine[n++] = ( lpReply[i]=='\r' || lpReply[i]=='\n' ) ? '|' : lpReply[i];
	}
	szLine[n++] = '\r'; szLine[n++] = '\n';
	fwrite( szLine , 1 , n , fp );
	fclose( fp );
}

// Send a reply to the client in parts
static void ClanSendReply( rsPLAYINFO *lpPlayInfo , int ReqID , const char *lpData , int Total , DWORD dwCode = smTRANSCODE_CLAN_WEBREPLY )
{
	TRANS_CLAN_WEB	TransClanWeb;
	int ofs = 0;

	if ( !lpPlayInfo->lpsmSock ) return;
	do {
		int len = Total-ofs;
		if ( len>CLAN_WEB_DATA_MAX ) len = CLAN_WEB_DATA_MAX;
		ZeroMemory( &TransClanWeb , 24 );
		TransClanWeb.code = dwCode;
		TransClanWeb.ReqID = ReqID;
		TransClanWeb.Total = Total;
		TransClanWeb.Offset = ofs;
		TransClanWeb.Len = len;
		if ( len>0 ) memcpy( TransClanWeb.Data , lpData+ofs , len );
		TransClanWeb.size = ( 24+len+3 )&~3;
		lpPlayInfo->lpsmSock->Send2( (char *)&TransClanWeb , TransClanWeb.size , TRUE );
		ofs += len;
	} while ( ofs<Total );
}

int rsClanWeb_Request( rsPLAYINFO *lpPlayInfo , TRANS_CLAN_WEB *lpPacket )
{
	char szUrl[CLAN_WEB_DATA_MAX+1];
	char szPage[64];
	static char ReplyBuff[16384];
	CLAN_REPLY Reply;
	CLAN_ARGS Args;
	int len;

	if ( !rsServerConfig.ClanInGame || !lpPlayInfo || !lpPlayInfo->lpsmSock ) return FALSE;
	ClanLoad();

	len = lpPacket->Len;
	if ( len<0 ) len = 0;
	if ( len>CLAN_WEB_DATA_MAX ) len = CLAN_WEB_DATA_MAX;
	if ( len>lpPacket->size-24 ) len = lpPacket->size-24;
	if ( len<0 ) len = 0;
	memcpy( szUrl , lpPacket->Data , len );
	szUrl[len] = 0;

	// page = the last part of the path, without ".asp"/".aspx"/".bmp"; query after '?'
	char *lpQuery = strchr( szUrl , '?' );
	if ( lpQuery ) *lpQuery++ = 0;
	char *lpName = strrchr( szUrl , '/' );
	lpName = lpName ? lpName+1 : szUrl;
	lstrcpyn( szPage , lpName , sizeof(szPage) );
	char *lpDot = strrchr( szPage , '.' );
	char szExt[16] = "";
	if ( lpDot ) { lstrcpyn( szExt , lpDot+1 , sizeof(szExt) ); *lpDot = 0; }
	static char szQueryLog[CLAN_WEB_DATA_MAX+1];		// for LogDebug\Clan.log (ParseArgs cuts the query up)
	lstrcpyn( szQueryLog , lpQuery ? lpQuery : "" , sizeof(szQueryLog) );
	ParseArgs( lpQuery , &Args );

	EnterCriticalSection( &csClans );

	// a clan mark: the 24-bit BMP itself
	if ( lstrcmpi( szExt , "bmp" )==0 ) {
		BYTE Mark[CLAN_MARK_FILE_SIZE+16];
		DWORD dwNum = (DWORD)strtoul( szPage , NULL , 10 );
		int MarkLen = 0;
		CLAN_DATA *c = FindClanByNum( dwNum );
		if ( c ) {
			MarkLen = ReadMarkFile( ClanMarkNum( c ) , Mark , sizeof(Mark) );
			if ( MarkLen<=0 ) {		// lost: give it the default again
				MakeDefaultMark( c , Mark );
				MarkLen = CLAN_MARK_FILE_SIZE;
				WriteMarkFile( ClanMarkNum( c ) , Mark , MarkLen );
			}
		}
		LeaveCriticalSection( &csClans );
		ClanLogRequest( lpPlayInfo , szPage , "(mark)" , NULL , MarkLen , TRUE );
		ClanSendReply( lpPlayInfo , lpPacket->ReqID , (char *)Mark , MarkLen );
		return TRUE;
	}

	Reply.Buff = ReplyBuff;
	Reply.Len = 0;
	Reply.Max = sizeof(ReplyBuff);
	ReplyBuff[0] = 0;

	if		( lstrcmpi( szPage , "isClanMember" )==0 )			Page_isClanMember( lpPlayInfo , &Args , &Reply );
	else if ( lstrcmpi( szPage , "isCheckClanJang" )==0 )		Page_isCheckClanJang( lpPlayInfo , &Args , &Reply );
	else if ( lstrcmpi( szPage , "isCheckClanName" )==0 )		Page_isCheckClanName( lpPlayInfo , &Args , &Reply );
	else if ( lstrcmpi( szPage , "isCheckClanNum" )==0 )		Page_isCheckClanNum( lpPlayInfo , &Args , &Reply );
	else if ( lstrcmpi( szPage , "isCheckClanwon" )==0 )		Put( &Reply , "Code=1\r" );
	else if ( lstrcmpi( szPage , "clanInsert" )==0 )			Page_clanInsert( lpPlayInfo , &Args , &Reply );
	else if ( lstrcmpi( szPage , "clanInsertClanWon" )==0 )		Page_clanInsertClanWon( lpPlayInfo , &Args , &Reply );
	else if ( lstrcmpi( szPage , "GetAllMyClanMember" )==0 )	Page_GetAllMyClanMember( lpPlayInfo , &Args , &Reply );
	else if ( lstrcmpi( szPage , "clanRemove" )==0 )			Page_clanRemove( lpPlayInfo , &Args , &Reply );
	else if ( lstrcmpi( szPage , "clanWonRelease" )==0 )		Page_clanWonRelease( lpPlayInfo , &Args , &Reply );
	else if ( lstrcmpi( szPage , "clanWonSelfLeave" )==0 )		Page_clanWonSelfLeave( lpPlayInfo , &Args , &Reply );
	else if ( lstrcmpi( szPage , "ClanSubChipUpdate" )==0 )		Page_ClanSubChipUpdate( lpPlayInfo , &Args , &Reply );
	else if ( lstrcmpi( szPage , "ClanSubChipRelease" )==0 )	Page_ClanSubChipRelease( lpPlayInfo , &Args , &Reply );
	else if ( lstrcmpi( szPage , "clanChipChange" )==0 )		Page_clanChipChange( lpPlayInfo , &Args , &Reply );
	else if ( lstrcmpi( szPage , "isKflag" )==0 || lstrcmpi( szPage , "isPFlag" )==0 ) Page_isFlag( lpPlayInfo , &Args , &Reply );
	else if ( lstrcmpi( szPage , "sod2info" )==0 )				Page_sod2info( lpPlayInfo , &Args , &Reply );
	else														Put( &Reply , "Code=0\r" );		// notices, login checks: nothing

	LeaveCriticalSection( &csClans );

	ClanLogRequest( lpPlayInfo , szPage , szQueryLog , ReplyBuff , Reply.Len , FALSE );
	ClanSendReply( lpPlayInfo , lpPacket->ReqID , ReplyBuff , Reply.Len );
	return TRUE;
}

// A new clan mark from an owner (or a vice leader with *CLAN_MARK_VICE): the page made the
// 32x32 24-bit BMP. The mark number's version goes up, so every client fetches the new picture.
int rsClanWeb_RecvMark( rsPLAYINFO *lpPlayInfo , TRANS_CLAN_MARK *lpPacket )
{
	CLAN_DATA *c;
	CLAN_MEMBER *m;
	char szMsg[256];

	if ( !rsServerConfig.ClanInGame || !lpPlayInfo || !lpPlayInfo->smCharInfo.szName[0] ) return FALSE;
	ClanLoad();

	if ( lpPacket->size<(int)( sizeof(TRANS_CLAN_MARK)-sizeof(lpPacket->Data) )+CLAN_MARK_FILE_SIZE ||
		!CheckMarkBmp( (BYTE *)lpPacket->Data , lpPacket->Len ) ) {
		ClanWhisper( lpPlayInfo , "> That clan mark could not be used." );
		return FALSE;
	}

	EnterCriticalSection( &csClans );
	m = FindMember( lpPlayInfo->smCharInfo.szName , &c );
	if ( !m || ( m->Rank!=CLAN_RANK_OWNER && !( m->Rank==CLAN_RANK_VICE && rsServerConfig.ClanMarkVice ) ) ) {
		LeaveCriticalSection( &csClans );
		ClanWhisper( lpPlayInfo , rsServerConfig.ClanMarkVice ? "> Only clan owners and vice leaders can change the clan mark." :
			"> Only clan owners can change the clan mark." );
		return FALSE;
	}
	DWORD dwOld = ClanMarkNum( c );
	c->MarkVer = ( c->MarkVer+1 )%100;
	if ( !WriteMarkFile( ClanMarkNum( c ) , (BYTE *)lpPacket->Data , CLAN_MARK_FILE_SIZE ) ) {
		c->MarkVer = ( c->MarkVer+99 )%100;
		LeaveCriticalSection( &csClans );
		ClanWhisper( lpPlayInfo , "> The clan mark could not be saved on the server." );
		return FALSE;
	}
	DeleteMarkFile( dwOld );
	ClanSaveAll();
	wsprintf( szMsg , "> %s changed the clan mark of [%s]." , lpPlayInfo->smCharInfo.szName , c->szName );
	ClanTellAll( c , szMsg );
	ClanRefreshAll( c );
	LeaveCriticalSection( &csClans );
	return TRUE;
}

//---------------------------- the clan window (web\clan.js) ----------------------------
// The page asks with smTRANSCODE_CLAN_UIREQ ("list", "rank <hex name> <rank>", "kick <hex name>",
// "leave", "disband") and gets the whole clan back as JSON (cp949 text; the page decodes it as
// euc-kr). Names go back and forth as hex of their bytes, so the page never has to write cp949.
// The actions use the same Page_* functions and rank rules as the clan menu.

static void PutRaw( CLAN_REPLY *r , const char *p , int n )
{
	if ( r->Len+n>=r->Max ) n = r->Max-r->Len-1;
	if ( n<=0 ) return;
	memcpy( r->Buff+r->Len , p , n );
	r->Len += n;
	r->Buff[r->Len] = 0;
}

static void PutJsonStr( CLAN_REPLY *r , const char *s )
{
	char c[2];
	PutRaw( r , "\"" , 1 );
	for ( const BYTE *p=(const BYTE *)( s ? s : "" ); *p; p++ ) {
		if ( *p=='"' || *p=='\\' ) { c[0] = '\\'; c[1] = (char)*p; PutRaw( r , c , 2 ); }
		else if ( *p<0x20 ) PutRaw( r , " " , 1 );
		else PutRaw( r , (const char *)p , 1 );
	}
	PutRaw( r , "\"" , 1 );
}

static void PutHex( CLAN_REPLY *r , const char *s )
{
	static const char hx[] = "0123456789abcdef";
	char c[2];
	for ( const BYTE *p=(const BYTE *)s; *p; p++ ) { c[0] = hx[*p>>4]; c[1] = hx[*p&15]; PutRaw( r , c , 2 ); }
}

static void PutBase64( CLAN_REPLY *r , const BYTE *d , int n )
{
	static const char b64[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
	char o[4];
	for ( int i=0; i<n; i+=3 ) {
		DWORD v = ( (DWORD)d[i]<<16 ) | ( i+1<n ? (DWORD)d[i+1]<<8 : 0 ) | ( i+2<n ? d[i+2] : 0 );
		o[0] = b64[(v>>18)&63]; o[1] = b64[(v>>12)&63];
		o[2] = i+1<n ? b64[(v>>6)&63] : '=';
		o[3] = i+2<n ? b64[v&63] : '=';
		PutRaw( r , o , 4 );
	}
}

static int HexToStr( const char *szHex , char *lpOut , int Max )
{
	int n = 0;
	for ( const char *p=szHex; p[0] && p[1] && n<Max-1; p+=2 ) {
		int hi = isxdigit( (BYTE)p[0] ) ? ( isdigit( (BYTE)p[0] ) ? p[0]-'0' : ( tolower( p[0] )-'a'+10 ) ) : -1;
		int lo = isxdigit( (BYTE)p[1] ) ? ( isdigit( (BYTE)p[1] ) ? p[1]-'0' : ( tolower( p[1] )-'a'+10 ) ) : -1;
		if ( hi<0 || lo<0 ) break;
		lpOut[n++] = (char)( hi*16+lo );
	}
	lpOut[n] = 0;
	return n;
}

static void ClanUiBuild( rsPLAYINFO *lpPlayInfo , CLAN_REPLY *r , const char *szMsg , int Open )
{
	CLAN_DATA *c = NULL;
	CLAN_MEMBER *me = lpPlayInfo->smCharInfo.szName[0] ? FindMember( lpPlayInfo->smCharInfo.szName , &c ) : NULL;
	char szDay[32];

	Put( r , "{\"open\":%d,\"msg\":" , Open );
	PutJsonStr( r , szMsg );
	Put( r , ",\"rules\":{\"makeLevel\":%d,\"makeMoney\":%d,\"min\":%d,\"days\":%d,\"maxOwners\":%d,\"maxVices\":%d,\"maxMembers\":%d,\"markVice\":%d}" ,
		rsServerConfig.ClanMakeLevel , rsServerConfig.ClanMakeMoney , ClanMinRuleOn() ? rsServerConfig.ClanMinCount : 0 ,
		rsServerConfig.ClanRemoveDays , rsServerConfig.ClanMaxOwners , rsServerConfig.ClanMaxVices , rsServerConfig.ClanMaxMembers ,
		rsServerConfig.ClanMarkVice ? 1 : 0 );
	if ( !me ) { Put( r , ",\"clan\":null}" ); return; }

	DWORD dwNow = (DWORD)time( NULL );
	ClanUpdateMinState( c , dwNow );
	FormatDay( szDay , c->dwRegiTime );

	Put( r , ",\"me\":{\"name\":" );
	PutJsonStr( r , me->szName );
	Put( r , ",\"rank\":%d,\"founder\":%d}" , me->Rank , IsFounder( c , me ) ? 1 : 0 );

	Put( r , ",\"clan\":{\"name\":" );
	PutJsonStr( r , c->szName );
	Put( r , ",\"note\":" );
	PutJsonStr( r , c->szNote );
	Put( r , ",\"founder\":" );
	PutJsonStr( r , c->szFounder );
	Put( r , ",\"regi\":\"%s\",\"count\":%d,\"owners\":%d,\"vices\":%d,\"left\":%d,\"mark\":%u,\"markB64\":\"" , szDay ,
		(int)c->Members.size() , ClanCountRank( c , CLAN_RANK_OWNER ) , ClanCountRank( c , CLAN_RANK_VICE ) ,
		c->dwBelowSince ? ClanSecondsLeft( c , dwNow ) : -1 , ClanMarkNum( c ) );
	{
		BYTE Mark[CLAN_MARK_FILE_SIZE+16];
		int MarkLen = ReadMarkFile( ClanMarkNum( c ) , Mark , sizeof(Mark) );
		if ( MarkLen>0 ) PutBase64( r , Mark , MarkLen );
	}
	Put( r , "\"}" );

	// everyone: owners, vice leaders, members; online ones with their level and class now
	Put( r , ",\"members\":[" );
	int First = 1;
	for ( int Rank=CLAN_RANK_OWNER; Rank>=CLAN_RANK_MEMBER; Rank-- ) {
		for ( size_t i=0; i<c->Members.size(); i++ ) {
			CLAN_MEMBER *m = &c->Members[i];
			if ( m->Rank!=Rank ) continue;
			rsPLAYINFO *lpOn = FindUserFromName( m->szName );
			if ( lpOn ) { m->Level = lpOn->smCharInfo.Level; m->JobCode = (int)lpOn->smCharInfo.JOB_CODE; }
			Put( r , First ? "{\"n\":" : ",{\"n\":" );
			First = 0;
			PutJsonStr( r , m->szName );
			Put( r , ",\"h\":\"" );
			PutHex( r , m->szName );
			Put( r , "\",\"r\":%d,\"lv\":%d,\"j\":%d,\"on\":%d,\"f\":%d}" , m->Rank , m->Level , m->JobCode , lpOn ? 1 : 0 , IsFounder( c , m ) ? 1 : 0 );
		}
	}
	Put( r , "]}" );
}

static void ClanUiSend( rsPLAYINFO *lpPlayInfo , int ReqID , const char *szMsg , int Open )
{
	static char UiBuff[65536];
	CLAN_REPLY Reply;
	Reply.Buff = UiBuff;
	Reply.Len = 0;
	Reply.Max = sizeof(UiBuff);
	UiBuff[0] = 0;
	ClanUiBuild( lpPlayInfo , &Reply , szMsg , Open );
	ClanSendReply( lpPlayInfo , ReqID , UiBuff , Reply.Len , smTRANSCODE_CLAN_UIREPLY );
}

// a CLAN_ARGS for calling a Page_* function the way the clan menu would
static void ClanUiArgs( CLAN_ARGS *a , const char *szCha , const char *szClan , const char *szKey3 , const char *szVal3 )
{
	a->Count = 0;
	lstrcpy( a->szKey[a->Count] , "chname" ); lstrcpyn( a->szVal[a->Count] , szCha , 64 ); a->Count++;
	lstrcpy( a->szKey[a->Count] , "clName" ); lstrcpyn( a->szVal[a->Count] , szClan , 64 ); a->Count++;
	if ( szKey3 ) { lstrcpyn( a->szKey[a->Count] , szKey3 , 16 ); lstrcpyn( a->szVal[a->Count] , szVal3 , 64 ); a->Count++; }
}

int rsClanWeb_UiRequest( rsPLAYINFO *lpPlayInfo , TRANS_CLAN_WEB *lpPacket )
{
	char szCmd[512], szVerb[16], szArg1[200], szArg2[16], szName[64], szMsg[256];
	char szTmp[2048];
	CLAN_REPLY Tmp;
	CLAN_ARGS Args;
	CLAN_DATA *c;
	CLAN_MEMBER *me;
	static const char *szRankName[3] = { "a member" , "a vice leader" , "an owner" };

	if ( !rsServerConfig.ClanInGame || !lpPlayInfo || !lpPlayInfo->lpsmSock || !lpPlayInfo->smCharInfo.szName[0] ) return FALSE;
	ClanLoad();

	int len = lpPacket->Len;
	if ( len<0 ) len = 0;
	if ( len>(int)sizeof(szCmd)-1 ) len = sizeof(szCmd)-1;
	if ( len>lpPacket->size-24 ) len = lpPacket->size-24;
	if ( len<0 ) len = 0;
	memcpy( szCmd , lpPacket->Data , len );
	szCmd[len] = 0;
	szVerb[0] = szArg1[0] = szArg2[0] = szName[0] = szMsg[0] = 0;
	sscanf( szCmd , "%15s %199s %15s" , szVerb , szArg1 , szArg2 );
	HexToStr( szArg1 , szName , sizeof(szName) );

	Tmp.Buff = szTmp; Tmp.Len = 0; Tmp.Max = sizeof(szTmp); szTmp[0] = 0;

	EnterCriticalSection( &csClans );
	me = FindMember( lpPlayInfo->smCharInfo.szName , &c );

	if ( lstrcmpi( szVerb , "list" )==0 || !szVerb[0] ) {
		// just the clan as it is
	}
	else if ( !me ) {
		lstrcpy( szMsg , "You are not in a clan." );
	}
	else if ( lstrcmpi( szVerb , "rank" )==0 && szName[0] ) {
		int Rank = atoi( szArg2 );
		if ( Rank<CLAN_RANK_MEMBER || Rank>CLAN_RANK_OWNER ) Rank = CLAN_RANK_MEMBER;
		if ( ClanSetRank( lpPlayInfo , szName , Rank , szMsg )==1 && !szMsg[0] )
			wsprintf( szMsg , "%s is now %s." , szName , szRankName[Rank] );
	}
	else if ( lstrcmpi( szVerb , "kick" )==0 && szName[0] ) {
		ClanUiArgs( &Args , lpPlayInfo->smCharInfo.szName , c->szName , "clwon1" , szName );
		Page_clanWonRelease( lpPlayInfo , &Args , &Tmp );
		if ( strncmp( szTmp , "Code=1" , 6 )==0 ) wsprintf( szMsg , "%s has been removed from the clan." , szName );
		else wsprintf( szMsg , "%s was not removed: only the founder removes owners, and only owners remove vice leaders." , szName );
	}
	else if ( lstrcmpi( szVerb , "leave" )==0 ) {
		char szClan[32];
		lstrcpy( szClan , c->szName );
		ClanUiArgs( &Args , lpPlayInfo->smCharInfo.szName , szClan , NULL , NULL );
		Page_clanWonSelfLeave( lpPlayInfo , &Args , &Tmp );
		if ( strncmp( szTmp , "Code=1" , 6 )==0 ) wsprintf( szMsg , "You have left clan [%s]." , szClan );
		else if ( strncmp( szTmp , "Code=4" , 6 )==0 ) lstrcpy( szMsg , "The founder can't leave the clan: disband it instead." );
		else lstrcpy( szMsg , "You could not leave the clan." );
	}
	else if ( lstrcmpi( szVerb , "disband" )==0 ) {
		char szClan[32];
		int Founder = IsFounder( c , me );
		lstrcpy( szClan , c->szName );
		ClanUiArgs( &Args , lpPlayInfo->smCharInfo.szName , szClan , NULL , NULL );
		Page_clanRemove( lpPlayInfo , &Args , &Tmp );
		if ( strncmp( szTmp , "Code=1" , 6 )==0 )
			wsprintf( szMsg , Founder ? "Clan [%s] has been disbanded." : "You have left clan [%s] (only its founder can disband it)." , szClan );
		else lstrcpy( szMsg , "Only the clan's owners can do that." );
	}

	ClanLogRequest( lpPlayInfo , "clanwindow" , szCmd , szMsg , lstrlen( szMsg ) , FALSE );
	ClanUiSend( lpPlayInfo , lpPacket->ReqID , szMsg , 0 );
	LeaveCriticalSection( &csClans );
	return TRUE;
}

// Chat: /clan (opens the clan window), /clan owner|vice|member <name>, /clan list, /clan help
int rsClanWeb_Command( rsPLAYINFO *lpPlayInfo , char *szChatCommand )
{
	char szCmd[64], szName[64], szMsg[256];
	CLAN_DATA *c;
	CLAN_MEMBER *m;

	if ( _strnicmp( szChatCommand , "/clan" , 5 )!=0 || ( szChatCommand[5]!=' ' && szChatCommand[5]!=0 ) ) return FALSE;
	if ( !rsServerConfig.ClanInGame ) return FALSE;
	ClanLoad();

	szCmd[0] = 0; szName[0] = 0;
	sscanf( szChatCommand+5 , "%63s %63s" , szCmd , szName );

	EnterCriticalSection( &csClans );

	if ( lstrcmpi( szCmd , "owner" )==0 || lstrcmpi( szCmd , "vice" )==0 || lstrcmpi( szCmd , "member" )==0 ) {
		if ( !szName[0] ) ClanWhisper( lpPlayInfo , "> Use: /clan owner Name, /clan vice Name or /clan member Name" );
		else {
			int Rank = lstrcmpi( szCmd , "owner" )==0 ? CLAN_RANK_OWNER : ( lstrcmpi( szCmd , "vice" )==0 ? CLAN_RANK_VICE : CLAN_RANK_MEMBER );
			ClanSetRank( lpPlayInfo , szName , Rank , szMsg );
			if ( szMsg[0] ) ClanWhisper( lpPlayInfo , szMsg );
		}
	}
	else if ( lstrcmpi( szCmd , "list" )==0 ) {
		m = FindMember( lpPlayInfo->smCharInfo.szName , &c );
		if ( !m ) ClanWhisper( lpPlayInfo , "> You are not in a clan." );
		else {
			static const char *szRank[3] = { "Members" , "Vice leaders" , "Owners" };
			wsprintf( szMsg , "> Clan [%s]: %d in all, founder %s" , c->szName , (int)c->Members.size() , c->szFounder );
			ClanWhisper( lpPlayInfo , szMsg );
			for ( int Rank=CLAN_RANK_OWNER; Rank>=CLAN_RANK_VICE; Rank-- ) {
				wsprintf( szMsg , "> %s:" , szRank[Rank] );
				for ( size_t i=0; i<c->Members.size(); i++ ) {
					if ( c->Members[i].Rank!=Rank ) continue;
					if ( lstrlen( szMsg )+lstrlen( c->Members[i].szName )>180 ) { ClanWhisper( lpPlayInfo , szMsg ); lstrcpy( szMsg , ">  " ); }
					lstrcat( szMsg , " " );
					lstrcat( szMsg , c->Members[i].szName );
				}
				ClanWhisper( lpPlayInfo , szMsg );
			}
		}
	}
	else if ( !szCmd[0] ) {
		// "/clan" on its own: open the clan window on the page (web\clan.js)
		ClanUiSend( lpPlayInfo , 0 , "" , TRUE );
	}
	else {
		wsprintf( szMsg , "> Clan owners: /clan owner Name (up to %d owners), /clan vice Name (up to %d vice leaders), /clan member Name." ,
			rsServerConfig.ClanMaxOwners , rsServerConfig.ClanMaxVices );
		ClanWhisper( lpPlayInfo , szMsg );
		ClanWhisper( lpPlayInfo , "> Everyone: /clan or Alt+C opens the clan window (all members, ranks, clan mark). /clan list lists the members in chat." );
	}

	LeaveCriticalSection( &csClans );
	return TRUE;
}

//---------------------------- for SOD (SrcServer\SodScore.cpp) ----------------------------
// Clans are named by their ClanID (1 - 999999). 0 = no clan.

int rsClan_OfChar( const char *szChaName , int *lpRank )
{
	CLAN_DATA *c;
	CLAN_MEMBER *m;
	int id = 0;
	ClanLoad();
	EnterCriticalSection( &csClans );
	m = FindMember( szChaName , &c );
	if ( m ) { id = c->ClanID; if ( lpRank ) *lpRank = m->Rank; }
	else if ( lpRank ) *lpRank = -1;
	LeaveCriticalSection( &csClans );
	return id;
}

int rsClan_Info( int ClanID , char *szName , char *szNote , char *szFounder , DWORD *lpMarkNum , int *lpMoney , DWORD *lpRegiTime )
{
	ClanLoad();
	EnterCriticalSection( &csClans );
	CLAN_DATA *c = ClanID>0 ? FindClanByNum( (DWORD)ClanID ) : NULL;
	if ( c ) {
		if ( szName ) lstrcpyn( szName , c->szName , 32 );
		if ( szNote ) lstrcpyn( szNote , c->szNote , 128 );
		if ( szFounder ) lstrcpyn( szFounder , c->szFounder , 32 );
		if ( lpMarkNum ) *lpMarkNum = ClanMarkNum( c );
		if ( lpMoney ) *lpMoney = c->ClanMoney;
		if ( lpRegiTime ) *lpRegiTime = c->dwRegiTime;
	}
	LeaveCriticalSection( &csClans );
	return c ? TRUE : FALSE;
}

// adds (or with a negative Amount takes) clan money; returns the new balance, or -1 when there is
// no such clan or not enough money
int rsClan_AddMoney( int ClanID , int Amount )
{
	int ret = -1;
	ClanLoad();
	EnterCriticalSection( &csClans );
	CLAN_DATA *c = ClanID>0 ? FindClanByNum( (DWORD)ClanID ) : NULL;
	if ( c ) {
		__int64 n = (__int64)c->ClanMoney+Amount;
		if ( n>=0 ) {
			if ( n>2000000000 ) n = 2000000000;
			c->ClanMoney = (int)n;
			ret = c->ClanMoney;
			ClanSaveAll();
		}
	}
	LeaveCriticalSection( &csClans );
	return ret;
}

// the clan's all-time SOD points (clans.txt's Point)
int rsClan_AddPoint( int ClanID , int Points )
{
	int ret = -1;
	ClanLoad();
	EnterCriticalSection( &csClans );
	CLAN_DATA *c = ClanID>0 ? FindClanByNum( (DWORD)ClanID ) : NULL;
	if ( c ) {
		__int64 n = (__int64)c->Point+Points;
		if ( n<0 ) n = 0;
		if ( n>2000000000 ) n = 2000000000;
		c->Point = (int)n;
		ret = c->Point;
		ClanSaveAll();
	}
	LeaveCriticalSection( &csClans );
	return ret;
}

// online members read their clan again (their SOD crown changes)
void rsClan_Refresh( int ClanID )
{
	ClanLoad();
	EnterCriticalSection( &csClans );
	CLAN_DATA *c = ClanID>0 ? FindClanByNum( (DWORD)ClanID ) : NULL;
	if ( c ) ClanRefreshAll( c );
	LeaveCriticalSection( &csClans );
}

void rsClan_Tell( int ClanID , const char *szMsg )
{
	ClanLoad();
	EnterCriticalSection( &csClans );
	CLAN_DATA *c = ClanID>0 ? FindClanByNum( (DWORD)ClanID ) : NULL;
	if ( c ) ClanTellAll( c , szMsg );
	LeaveCriticalSection( &csClans );
}
