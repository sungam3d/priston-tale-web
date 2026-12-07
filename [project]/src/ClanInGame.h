// In-game clans: no clan website, no ASP/ASPX, no SQL (clan.md at the site root).
//
// The clan menu (TJBOY\clanmenu) still asks its questions as the old clan site's URLs
// (ISAOCHECK in TJBOY\isaocheck\isaocheck.cpp). Those requests now go to the game server as
// smTRANSCODE_CLAN_WEBREQ packets, and server.exe answers them from its own clan files
// (DataServer\Clan\) with the same reply text the old pages gave. Settings: server.ini *CLAN_...
#ifndef __CLANINGAME_H__
#define __CLANINGAME_H__

#define	SWM_CLANWEB		(WM_USER+91)		// to the game window: a clan request is waiting to be sent

// The clan window (web\clan.js, an overlay on the page): requests and the server's JSON answers,
// both as TRANS_CLAN_WEB (smPacket.h). Here and not in smPacket.h so few files depend on them.
#define	smTRANSCODE_CLAN_UIREQ		0x50320C23		// client -> server: "list", "rank <hex name> <0-2>", "kick <hex name>", "leave", "disband"
#define	smTRANSCODE_CLAN_UIREPLY	0x50320C24		// server -> client: the clan as JSON (cp949), in parts; ReqID 0 = opened by "/clan"

class rsPLAYINFO;
struct TRANS_CLAN_WEB;
struct TRANS_CLAN_MARK;

// ---- client (game) ----
// Blocking: called by the clan menu's worker thread (WebDB in auth.cpp). The main thread sends it.
int		ClanWeb_Request( const char *szUrl , char *lpReply , int MaxReply , int *lpReplyLen );
void	ClanWeb_Pump();											// main thread: send a waiting request / clan mark
int		ClanWeb_RecvReply( TRANS_CLAN_WEB *lpPacket );			// main thread: a part of the reply
int		ClanWeb_PickMark();										// clan menu: choose a picture for the clan mark
int		ClanWeb_RecvUi( TRANS_CLAN_WEB *lpPacket );				// main thread: a part of a clan window answer
extern	int g_ClanMakeLevel;									// level to make a clan (from the server)
extern	int g_ClanInGame;										// the server's clan server is "ingame" (auth.cpp)
void	ClanWeb_SetTexts();										// clan menu texts for in-game clans (tjclan.cpp)

// ---- server ----
int		rsClanWeb_Request( rsPLAYINFO *lpPlayInfo , TRANS_CLAN_WEB *lpPacket );
int		rsClanWeb_RecvMark( rsPLAYINFO *lpPlayInfo , TRANS_CLAN_MARK *lpPacket );
int		rsClanWeb_Command( rsPLAYINFO *lpPlayInfo , char *szChatCommand );	// "/clan ..." chat commands
void	rsClanWeb_Tick();										// server timer: removes clans under *CLAN_MIN_COUNT too long
int		rsClanWeb_UiRequest( rsPLAYINFO *lpPlayInfo , TRANS_CLAN_WEB *lpPacket );	// the clan window

// ---- server: for SOD (SrcServer\SodScore.cpp). Clans by ClanID, 0 = none ----
int		rsClan_OfChar( const char *szChaName , int *lpRank );		// lpRank: 2 owner, 1 vice, 0 member
int		rsClan_Info( int ClanID , char *szName , char *szNote , char *szFounder , DWORD *lpMarkNum , int *lpMoney , DWORD *lpRegiTime );
int		rsClan_AddMoney( int ClanID , int Amount );					// new balance, -1: no clan / not enough
int		rsClan_AddPoint( int ClanID , int Points );					// clans.txt Point: all-time SOD points
void	rsClan_Refresh( int ClanID );								// online members read their clan again
void	rsClan_Tell( int ClanID , const char *szMsg );				// whisper to every online member

// ---- client: the keep-a-clan rule the server sent (CMinCnt= / CRemoveDays=) ----
extern	int g_ClanMinCount;										// 0: no rule
extern	int g_ClanRemoveDays;
void	ClanWeb_ParseRules( const char *lpReply );				// reads them from a clan reply, updates the texts
void	ClanWeb_ParseVices( const char *lpReply );				// CVices= in the member list
int		ClanWeb_IsVice( const char *szName );					// is that member a vice leader

#endif
