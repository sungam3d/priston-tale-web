// SOD points ledger: see SodScore.h and sod.md (site root).

#define _WIN32_WINNT    0x0601
#define _WIN32_WINDOWS  0x040a

#include <windows.h>
#include <stdio.h>
#include <stdarg.h>
#include <string.h>
#include <stdlib.h>
#include <time.h>
#include <vector>
#include <string>
#include <map>
#include <algorithm>

#include "..\\resource.h"
#include "..\\smwsock.h"
#include "..\\smlib3d\\smd3d.h"
#include "..\\character.h"
#include "..\\fileread.h"
#include "..\\playmain.h"
#include "..\\field.h"
#include "..\\sinbaram\\sinlinkheader.h"
#include "..\\language.h"
#include "onserver.h"
#include "..\\ClanInGame.h"
#include "SodScore.h"

extern int	rsHardCoreEventMode;
extern DWORD	dwServ_GameTimeHour;
int		rsSodSecondsToGameHour( int Hour );		// OnSever.cpp

#define	SOD_DIR			"DataServer\\Sod"
#define	SOD_LOG_DIR		"LogDebug"
#define	SOD_LOG_FILE	"LogDebug\\Sod.log"

static const char *SodArenaName[2] = { "Bellatra" , "Ardor" };
static const char *SodArenaTown[2] = { "Navisko" , "Ricarten" };
static const char *SodDayName[7] = { "Sun" , "Mon" , "Tue" , "Wed" , "Thu" , "Fri" , "Sat" };

struct SOD_PSTAT {			// a character's points (all-time or this season)
	int			Runs;
	long long	Points;
	int			Best;
	int			Kills;
	long long	Prize;
	int			Wins;		// runs where they had the top score
	int			ClanID;		// their clan at their last run
	DWORD		dwLast;		// time of their last run
};

struct SOD_CSTAT {			// a clan's points (all-time or this season)
	int			Runs;
	long long	Points;
	int			Best;		// best run (sum of the members' scores in one run)
};

struct SOD_RUNROW {
	std::string	Name;
	int		ClanID , Level , Score , Kills , Round , KO , Prize , Tax;
};

struct SOD_LEDGER {
	int			Loaded;
	std::map<std::string,SOD_PSTAT>	Players;		// all time
	std::map<int,SOD_CSTAT>			Clans;			// all time
	int			SeasonNo;
	DWORD		dwSeasonStart;
	time_t		NextClose;
	std::map<std::string,SOD_PSTAT>	SPlayers;		// this season
	std::map<int,SOD_CSTAT>			SClans;			// this season
	long long	SeasonTax;		// tax paid to the owner this season
	long long	Pot;			// tax withheld while there was no owner: the next owner gets it
	int			Owner[3];		// 1st (owns the arena), 2nd, 3rd clan of the last closed season
	DWORD		dwOwnerSince;
	DWORD		dwRunCode;
	std::vector<SOD_RUNROW>	Run;
	int			EntryWasOpen;
	DWORD		dwLastTick;
};

static SOD_LEDGER	Ledger[2];

//---------------------------- small helpers ----------------------------

// case-insensitive "starts with" (no _strnicmp in the web build)
static int SodPrefixI( const char *s , const char *p , int n )
{
	for ( int i=0; i<n; i++ ) {
		int a = (unsigned char)s[i] , b = (unsigned char)p[i];
		if ( a>='A' && a<='Z' ) a += 32;
		if ( b>='A' && b<='Z' ) b += 32;
		if ( a!=b ) return a-b;
		if ( !a ) return 0;
	}
	return 0;
}

void SodLedger_Log( const char *fmt , ... )
{
	char szBuff[1024];
	va_list args;
	va_start( args , fmt );
	vsnprintf( szBuff , sizeof(szBuff)-1 , fmt , args );
	va_end( args );
	szBuff[sizeof(szBuff)-1] = 0;

	CreateDirectory( SOD_LOG_DIR , NULL );
	FILE *fp = fopen( SOD_LOG_FILE , "ab" );
	if ( !fp ) return;
	SYSTEMTIME st;
	GetLocalTime( &st );
	fprintf( fp , "%04d-%02d-%02d %02d:%02d:%02d  %s\r\n" , st.wYear , st.wMonth , st.wDay , st.wHour , st.wMinute , st.wSecond , szBuff );
	fclose( fp );
}

static void SodPath( char *lpPath , int Arena , const char *szFile )
{
	wsprintf( lpPath , "%s\\%s\\%s" , SOD_DIR , SodArenaName[Arena] , szFile );
}

static void SodMakeDirs( int Arena )
{
	char szPath[MAX_PATH];
	CreateDirectory( SOD_DIR , NULL );
	wsprintf( szPath , "%s\\%s" , SOD_DIR , SodArenaName[Arena] );
	CreateDirectory( szPath , NULL );
}

// 1234567 -> "1,234,567"
static const char *SodNum( long long n , char *lpBuff )
{
	char t[32];
	int neg = n<0;
	if ( neg ) n = -n;
	sprintf( t , "%lld" , n );
	int len = lstrlen( t ) , o = 0;
	if ( neg ) lpBuff[o++] = '-';
	for ( int i=0; i<len; i++ ) {
		lpBuff[o++] = t[i];
		if ( (len-i-1)>0 && ((len-i-1)%3)==0 ) lpBuff[o++] = ',';
	}
	lpBuff[o] = 0;
	return lpBuff;
}

static void SodClanName( int ClanID , char *szName )
{
	szName[0] = 0;
	if ( !ClanID || !rsClan_Info( ClanID , szName , NULL , NULL , NULL , NULL , NULL ) ) szName[0] = 0;
}

static void SodWhisper( rsPLAYINFO *lpPlayInfo , const char *szMsg , int Color=0 )
{
	TRANS_CHATMESSAGE	TransChatMessage;
	if ( !lpPlayInfo || !lpPlayInfo->lpsmSock ) return;
	ZeroMemory( &TransChatMessage , sizeof(TransChatMessage) );
	lstrcpyn( TransChatMessage.szMessage , szMsg , 200 );
	TransChatMessage.code = smTRANSCODE_WHISPERMESSAGE;
	TransChatMessage.size = 32+lstrlen(TransChatMessage.szMessage);
	TransChatMessage.dwIP = Color;
	TransChatMessage.dwObjectSerial = 0;
	lpPlayInfo->lpsmSock->Send( (char *)&TransChatMessage , TransChatMessage.size , TRUE );
}

// to everyone online, in the notice colour
static void SodBroadcast( const char *szMsg )
{
	SodLedger_Log( "notice: %s" , szMsg );
	if ( !rsServerConfig.SodAnnounce ) return;
	for ( int cnt=0; cnt<CONNECTMAX; cnt++ ) {
		if ( rsPlayInfo[cnt].lpsmSock && rsPlayInfo[cnt].dwObjectSerial )
			SodWhisper( &rsPlayInfo[cnt] , szMsg , 3 );
	}
}

static int SodClanExists( int ClanID )
{
	return ClanID>0 && rsClan_Info( ClanID , NULL , NULL , NULL , NULL , NULL , NULL );
}

//---------------------------- seasons ----------------------------

static int SodSeasonsOn()
{
	return rsServerConfig.SodSeasonDay>=0 && rsServerConfig.SodSeasonDay<=6;
}

// the next *SOD_SEASON_END after From
static time_t SodNextClose( time_t From )
{
	struct tm t = *localtime( &From );
	t.tm_min = 0;
	t.tm_sec = 0;
	t.tm_hour = rsServerConfig.SodSeasonHour;
	t.tm_mday += ( rsServerConfig.SodSeasonDay-t.tm_wday+7 )%7;
	t.tm_isdst = -1;
	time_t c = mktime( &t );
	if ( c<=From ) {
		t.tm_mday += 7;
		t.tm_isdst = -1;
		c = mktime( &t );
	}
	return c;
}

//---------------------------- files ----------------------------

static void SodPutStat( FILE *fp , const char *szTag , const std::string &Name , const SOD_PSTAT &s )
{
	fprintf( fp , "%s\t%d\t%lld\t%d\t%d\t%lld\t%d\t%d\t%u\t%s\r\n" , szTag , s.Runs , s.Points , s.Best , s.Kills , s.Prize ,
		s.Wins , s.ClanID , (unsigned)s.dwLast , Name.c_str() );
}

static int SodGetStat( char *lpLine , std::string &Name , SOD_PSTAT &s )
{
	char *f[9];
	int n = 0;
	char *p = lpLine;
	while ( n<9 ) {
		f[n++] = p;
		if ( n==9 ) break;
		char *t = strchr( p , '\t' );
		if ( !t ) return FALSE;
		*t = 0;
		p = t+1;
	}
	if ( n<9 || !f[8][0] ) return FALSE;
	ZeroMemory( &s , sizeof(s) );
	s.Runs = atoi( f[0] );
	s.Points = strtoll( f[1] , NULL , 10 );
	s.Best = atoi( f[2] );
	s.Kills = atoi( f[3] );
	s.Prize = strtoll( f[4] , NULL , 10 );
	s.Wins = atoi( f[5] );
	s.ClanID = atoi( f[6] );
	s.dwLast = (DWORD)strtoul( f[7] , NULL , 10 );
	Name = f[8];
	return TRUE;
}

static FILE *SodOpenTmp( int Arena , const char *szFile )
{
	char szPath[MAX_PATH];
	SodMakeDirs( Arena );
	SodPath( szPath , Arena , szFile );
	lstrcat( szPath , ".tmp" );
	return fopen( szPath , "wb" );
}

// x.txt -> x.bak, x.txt.tmp -> x.txt
static void SodCommit( int Arena , const char *szFile )
{
	char szPath[MAX_PATH] , szTmp[MAX_PATH] , szBak[MAX_PATH];
	SodPath( szPath , Arena , szFile );
	lstrcpy( szTmp , szPath );
	lstrcat( szTmp , ".tmp" );
	lstrcpy( szBak , szPath );
	char *dot = strrchr( szBak , '.' );
	if ( dot ) *dot = 0;
	lstrcat( szBak , ".bak" );
	remove( szBak );
	rename( szPath , szBak );
	rename( szTmp , szPath );
}

static void SodSaveTotals( int Arena )
{
	SOD_LEDGER *L = &Ledger[Arena];
	FILE *fp = SodOpenTmp( Arena , "totals.txt" );
	if ( !fp ) return;
	fprintf( fp , "// %s all-time SOD totals (SodScore.cpp). server.exe rewrites this file: edit it only while the server is stopped.\r\n" , SodArenaName[Arena] );
	fprintf( fp , "// P runs points best kills prize wins clanid lastrun name / C clanid runs points bestrun\r\n" );
	for ( std::map<std::string,SOD_PSTAT>::iterator i=L->Players.begin(); i!=L->Players.end(); ++i )
		SodPutStat( fp , "P" , i->first , i->second );
	for ( std::map<int,SOD_CSTAT>::iterator i=L->Clans.begin(); i!=L->Clans.end(); ++i )
		fprintf( fp , "C\t%d\t%d\t%lld\t%d\r\n" , i->first , i->second.Runs , i->second.Points , i->second.Best );
	fclose( fp );
	SodCommit( Arena , "totals.txt" );
}

static void SodSaveSeason( int Arena )
{
	SOD_LEDGER *L = &Ledger[Arena];
	FILE *fp = SodOpenTmp( Arena , "season.txt" );
	if ( !fp ) return;
	fprintf( fp , "// %s SOD season (SodScore.cpp). server.exe rewrites this file: edit it only while the server is stopped.\r\n" , SodArenaName[Arena] );
	fprintf( fp , "// OWNER: the clan ids of the last season's 1st (owns the arena, gets the tax), 2nd, 3rd\r\n" );
	fprintf( fp , "SEASON\t%d\t%u\r\n" , L->SeasonNo , (unsigned)L->dwSeasonStart );
	fprintf( fp , "OWNER\t%d\t%d\t%d\t%u\r\n" , L->Owner[0] , L->Owner[1] , L->Owner[2] , (unsigned)L->dwOwnerSince );
	fprintf( fp , "TAX\t%lld\t%lld\r\n" , L->SeasonTax , L->Pot );
	for ( std::map<std::string,SOD_PSTAT>::iterator i=L->SPlayers.begin(); i!=L->SPlayers.end(); ++i )
		SodPutStat( fp , "P" , i->first , i->second );
	for ( std::map<int,SOD_CSTAT>::iterator i=L->SClans.begin(); i!=L->SClans.end(); ++i )
		fprintf( fp , "C\t%d\t%d\t%lld\t%d\r\n" , i->first , i->second.Runs , i->second.Points , i->second.Best );
	fclose( fp );
	SodCommit( Arena , "season.txt" );
}

static FILE *SodOpenRead( int Arena , const char *szFile )
{
	char szPath[MAX_PATH];
	SodPath( szPath , Arena , szFile );
	FILE *fp = fopen( szPath , "rb" );
	if ( !fp ) {
		char *dot = strrchr( szPath , '.' );
		if ( dot ) *dot = 0;
		lstrcat( szPath , ".bak" );			// the server stopped between the two renames
		fp = fopen( szPath , "rb" );
	}
	return fp;
}

static void SodTrim( char *szLine )
{
	int len = lstrlen( szLine );
	while ( len>0 && ( szLine[len-1]=='\r' || szLine[len-1]=='\n' ) ) szLine[--len] = 0;
}

static void SodLoadFile( int Arena , const char *szFile , int Season )
{
	SOD_LEDGER *L = &Ledger[Arena];
	char szLine[512];
	FILE *fp = SodOpenRead( Arena , szFile );
	if ( !fp ) return;
	while ( fgets( szLine , sizeof(szLine) , fp ) ) {
		SodTrim( szLine );
		if ( !szLine[0] || ( szLine[0]=='/' && szLine[1]=='/' ) ) continue;
		if ( strncmp( szLine , "P\t" , 2 )==0 ) {
			std::string Name;
			SOD_PSTAT s;
			if ( SodGetStat( szLine+2 , Name , s ) ) ( Season ? L->SPlayers : L->Players )[Name] = s;
		}
		else if ( strncmp( szLine , "C\t" , 2 )==0 ) {
			int id = 0 , runs = 0 , best = 0;
			long long pts = 0;
			if ( sscanf( szLine+2 , "%d\t%d\t%lld\t%d" , &id , &runs , &pts , &best )>=3 && id>0 ) {
				SOD_CSTAT c;
				c.Runs = runs;
				c.Points = pts;
				c.Best = best;
				( Season ? L->SClans : L->Clans )[id] = c;
			}
		}
		else if ( Season && strncmp( szLine , "SEASON\t" , 7 )==0 ) {
			unsigned start = 0;
			sscanf( szLine+7 , "%d\t%u" , &L->SeasonNo , &start );
			L->dwSeasonStart = start;
		}
		else if ( Season && strncmp( szLine , "OWNER\t" , 6 )==0 ) {
			unsigned since = 0;
			sscanf( szLine+6 , "%d\t%d\t%d\t%u" , &L->Owner[0] , &L->Owner[1] , &L->Owner[2] , &since );
			L->dwOwnerSince = since;
		}
		else if ( Season && strncmp( szLine , "TAX\t" , 4 )==0 ) {
			sscanf( szLine+4 , "%lld\t%lld" , &L->SeasonTax , &L->Pot );
		}
	}
	fclose( fp );
}

static void SodAppend( int Arena , const char *szFile , const char *fmt , ... )
{
	char szBuff[1024] , szPath[MAX_PATH];
	va_list args;
	va_start( args , fmt );
	vsnprintf( szBuff , sizeof(szBuff)-1 , fmt , args );
	va_end( args );
	szBuff[sizeof(szBuff)-1] = 0;

	SodMakeDirs( Arena );
	SodPath( szPath , Arena , szFile );
	FILE *fp = fopen( szPath , "ab" );
	if ( !fp ) return;
	SYSTEMTIME st;
	GetLocalTime( &st );
	fprintf( fp , "%04d-%02d-%02d %02d:%02d:%02d\t%s\r\n" , st.wYear , st.wMonth , st.wDay , st.wHour , st.wMinute , st.wSecond , szBuff );
	fclose( fp );
}

void SodLedger_Init()
{
	for ( int a=0; a<2; a++ ) {
		SOD_LEDGER *L = &Ledger[a];
		if ( L->Loaded ) continue;
		L->Loaded = TRUE;
		L->SeasonNo = 1;
		L->dwSeasonStart = 0;
		L->SeasonTax = 0;
		L->Pot = 0;
		L->Owner[0] = L->Owner[1] = L->Owner[2] = 0;
		L->dwOwnerSince = 0;
		L->dwRunCode = 0;
		L->EntryWasOpen = 0;
		L->dwLastTick = 0;
		SodLoadFile( a , "totals.txt" , FALSE );
		SodLoadFile( a , "season.txt" , TRUE );
		if ( !L->dwSeasonStart ) {
			L->dwSeasonStart = (DWORD)time( NULL );
			SodSaveSeason( a );
		}
		L->NextClose = SodSeasonsOn() ? SodNextClose( (time_t)L->dwSeasonStart ) : 0;
		char szClose[64] = "never (*SOD_SEASON_END is off)";
		if ( L->NextClose ) {
			struct tm *t = localtime( &L->NextClose );
			if ( t ) wsprintf( szClose , "%04d-%02d-%02d %02d:00" , t->tm_year+1900 , t->tm_mon+1 , t->tm_mday , t->tm_hour );
		}
		SodLedger_Log( "%s: season %d, %d characters and %d clans on record, owner clan %d, season ends %s" ,
			SodArenaName[a] , L->SeasonNo , (int)L->Players.size() , (int)L->Clans.size() , L->Owner[0] , szClose );
	}
}

//---------------------------- for the clan code ----------------------------

int SodLedger_OwnerClan( int Arena , int Place )
{
	if ( Arena<0 || Arena>1 || Place<0 || Place>2 ) return 0;
	int id = Ledger[Arena].Owner[Place];
	return SodClanExists( id ) ? id : 0;
}

int SodLedger_ClanFlag( int ClanID )
{
	int Flag = 0;
	if ( ClanID<=0 ) return 0;
	for ( int a=0; a<2; a++ ) {
		if ( a==1 && !rsServerConfig.SodRookie ) continue;
		for ( int k=0; k<3; k++ ) {
			if ( Ledger[a].Owner[k]==ClanID ) { Flag |= (k+1)<<(4*a); break; }
		}
	}
	return Flag;
}

int SodLedger_TaxRate( int Arena )
{
	if ( Arena<0 || Arena>1 ) return 0;
	return rsSodArena[Arena].Tax;
}

int SodLedger_SeasonTax( int Arena )
{
	if ( Arena<0 || Arena>1 ) return 0;
	long long t = Ledger[Arena].SeasonTax;
	return t>2000000000 ? 2000000000 : (int)t;
}

struct SOD_CRANK { int ClanID; long long Points; };
static bool SodCRankLess( const SOD_CRANK &a , const SOD_CRANK &b ) { return a.Points>b.Points; }

static void SodRankClans( std::map<int,SOD_CSTAT> &m , std::vector<SOD_CRANK> &v )
{
	v.clear();
	for ( std::map<int,SOD_CSTAT>::iterator i=m.begin(); i!=m.end(); ++i ) {
		if ( i->second.Points<=0 || !SodClanExists( i->first ) ) continue;
		SOD_CRANK r;
		r.ClanID = i->first;
		r.Points = i->second.Points;
		v.push_back( r );
	}
	std::stable_sort( v.begin() , v.end() , SodCRankLess );
}

int SodLedger_SeasonClans( int Arena , int *lpClanID , int *lpPoints , int Max )
{
	std::vector<SOD_CRANK> v;
	if ( Arena<0 || Arena>1 ) return 0;
	SodRankClans( Ledger[Arena].SClans , v );
	int n = 0;
	for ( size_t i=0; i<v.size() && n<Max; i++ , n++ ) {
		lpClanID[n] = v[i].ClanID;
		lpPoints[n] = v[i].Points>2000000000 ? 2000000000 : (int)v[i].Points;
	}
	return n;
}

struct SOD_PRANK { std::string Name; SOD_PSTAT s; };
static bool SodPRankLess( const SOD_PRANK &a , const SOD_PRANK &b ) { return a.s.Points>b.s.Points; }
static bool SodPBestLess( const SOD_PRANK &a , const SOD_PRANK &b ) { return a.s.Best>b.s.Best; }

static void SodRankPlayers( std::map<std::string,SOD_PSTAT> &m , std::vector<SOD_PRANK> &v , int ByBest )
{
	v.clear();
	for ( std::map<std::string,SOD_PSTAT>::iterator i=m.begin(); i!=m.end(); ++i ) {
		if ( ( ByBest ? i->second.Best : i->second.Points )<=0 ) continue;
		SOD_PRANK r;
		r.Name = i->first;
		r.s = i->second;
		v.push_back( r );
	}
	std::stable_sort( v.begin() , v.end() , ByBest ? SodPBestLess : SodPRankLess );
}

//---------------------------- the season close ----------------------------

static void SodCloseSeason( int Arena )
{
	SOD_LEDGER *L = &Ledger[Arena];
	std::vector<SOD_CRANK> v;
	std::vector<SOD_PRANK> p;
	char szMsg[256] , szName[3][32] , szPts[3][32] , szTop[32] , szTopPts[32];
	int OldOwner[3] = { L->Owner[0] , L->Owner[1] , L->Owner[2] };

	SodRankClans( L->SClans , v );
	SodRankPlayers( L->SPlayers , p , FALSE );

	for ( int k=0; k<3; k++ ) {
		L->Owner[k] = k<(int)v.size() ? v[k].ClanID : 0;
		szName[k][0] = 0;
		szPts[k][0] = 0;
		if ( L->Owner[k] ) {
			SodClanName( L->Owner[k] , szName[k] );
			SodNum( v[k].Points , szPts[k] );
		}
	}
	L->dwOwnerSince = (DWORD)time( NULL );
	szTop[0] = 0;
	szTopPts[0] = 0;
	if ( !p.empty() ) {
		lstrcpyn( szTop , p[0].Name.c_str() , 32 );
		SodNum( p[0].s.Points , szTopPts );
	}

	// one line in history.txt
	SodAppend( Arena , "history.txt" , "season %d\t1st %d %s (%s)\t2nd %d %s (%s)\t3rd %d %s (%s)\tbest player %s (%s)\ttax paid %lld" ,
		L->SeasonNo , L->Owner[0] , szName[0] , szPts[0] , L->Owner[1] , szName[1] , szPts[1] , L->Owner[2] , szName[2] , szPts[2] ,
		szTop , szTopPts , L->SeasonTax );

	// the new owner gets what was withheld while the arena had no owner
	if ( L->Owner[0] && L->Pot>0 ) {
		int pot = L->Pot>2000000000 ? 2000000000 : (int)L->Pot;
		if ( rsClan_AddMoney( L->Owner[0] , pot )>=0 ) {
			char szPot[32];
			SodLedger_Log( "%s: clan %d (%s) gets the %d gold of tax withheld while there was no owner" , SodArenaName[Arena] , L->Owner[0] , szName[0] , pot );
			wsprintf( szMsg , "> SOD: your clan now owns %s and gets the %s gold of tax collected while it had no owner." ,
				SodArenaName[Arena] , SodNum( pot , szPot ) );
			rsClan_Tell( L->Owner[0] , szMsg );
			L->Pot = 0;
		}
	}

	if ( L->Owner[0] )
		wsprintf( szMsg , "SOD> %s season %d is over: clan %s owns %s for a week (%s points). 2nd %s, 3rd %s." ,
			SodArenaName[Arena] , L->SeasonNo , szName[0] , SodArenaName[Arena] , szPts[0] ,
			szName[1][0] ? szName[1] : "-" , szName[2][0] ? szName[2] : "-" );
	else
		wsprintf( szMsg , "SOD> %s season %d is over: no clan scored, %s has no owner this week." ,
			SodArenaName[Arena] , L->SeasonNo , SodArenaName[Arena] );
	SodBroadcast( szMsg );

	// the new season
	L->SeasonNo++;
	L->dwSeasonStart = (DWORD)time( NULL );
	L->NextClose = SodSeasonsOn() ? SodNextClose( (time_t)L->dwSeasonStart ) : 0;
	L->SPlayers.clear();
	L->SClans.clear();
	L->SeasonTax = 0;
	SodSaveSeason( Arena );

	// crowns change: the old and new top three read their clan again
	for ( int k=0; k<3; k++ ) {
		if ( OldOwner[k] ) rsClan_Refresh( OldOwner[k] );
		if ( L->Owner[k] && L->Owner[k]!=OldOwner[0] && L->Owner[k]!=OldOwner[1] && L->Owner[k]!=OldOwner[2] )
			rsClan_Refresh( L->Owner[k] );
	}
}

void SodLedger_Tick( int Arena , int EntryOpen )
{
	char szMsg[256];
	if ( Arena<0 || Arena>1 ) return;
	SodLedger_Init();
	SOD_LEDGER *L = &Ledger[Arena];

	if ( EntryOpen && !L->EntryWasOpen ) {
		if ( rsServerConfig.SodLevelMax[Arena] )
			wsprintf( szMsg , "SOD> %s in %s is open: talk to a team guide now (levels %d-%d)." ,
				SodArenaName[Arena] , SodArenaTown[Arena] , rsServerConfig.SodLevel[Arena] , rsServerConfig.SodLevelMax[Arena] );
		else
			wsprintf( szMsg , "SOD> %s in %s is open: talk to a team guide now (level %d and up)." ,
				SodArenaName[Arena] , SodArenaTown[Arena] , rsServerConfig.SodLevel[Arena] );
		SodBroadcast( szMsg );
	}
	L->EntryWasOpen = EntryOpen;

	DWORD dwNow = GetCurrentTime();
	if ( L->dwLastTick && dwNow-L->dwLastTick<30000 ) return;
	L->dwLastTick = dwNow;

	if ( L->NextClose && time( NULL )>=L->NextClose ) SodCloseSeason( Arena );
}

//---------------------------- runs ----------------------------

static void SodAddStat( SOD_PSTAT &s , int Score , int Kills , int Prize , int Counts , int ClanID )
{
	s.Runs++;
	s.Kills += Kills;
	s.Prize += Prize;
	s.ClanID = ClanID;
	s.dwLast = (DWORD)time( NULL );
	if ( Counts ) {
		s.Points += Score;
		if ( Score>s.Best ) s.Best = Score;
	}
}

void SodLedger_PlayerResult( int Arena , DWORD dwRunCode , rsPLAYINFO *lpPlayInfo , int Score , int Kills ,
	int Round , int KnockedOut , int Prize , int Tax )
{
	if ( Arena<0 || Arena>1 || !lpPlayInfo || !lpPlayInfo->smCharInfo.szName[0] ) return;
	SodLedger_Init();
	SOD_LEDGER *L = &Ledger[Arena];

	if ( L->dwRunCode!=dwRunCode ) {
		L->Run.clear();
		L->dwRunCode = dwRunCode;
	}
	std::string Name = lpPlayInfo->smCharInfo.szName;
	for ( size_t i=0; i<L->Run.size(); i++ ) if ( L->Run[i].Name==Name ) return;		// already counted in this run

	if ( Score<0 ) Score = 0;
	SOD_RUNROW r;
	r.Name = Name;
	r.ClanID = rsClan_OfChar( Name.c_str() , NULL );
	r.Level = lpPlayInfo->smCharInfo.Level;
	r.Score = Score;
	r.Kills = Kills;
	r.Round = Round;
	r.KO = KnockedOut;
	r.Prize = Prize;
	r.Tax = Tax>0 ? Tax : 0;
	L->Run.push_back( r );

	// the withheld tax: to the owner clan's money, or kept for the next owner
	int Owner = SodLedger_OwnerClan( Arena , 0 );
	const char *szTaxTo = "none";
	if ( r.Tax>0 ) {
		if ( Owner && rsClan_AddMoney( Owner , r.Tax )>=0 ) { L->SeasonTax += r.Tax; szTaxTo = "owner"; }
		else { L->Pot += r.Tax; szTaxTo = "pot"; }
	}

	int Counts = KnockedOut>=0;		// died / left: the run counts, the points don't
	SodAddStat( L->Players[Name] , Score , Kills , Prize , Counts , r.ClanID );
	SodAddStat( L->SPlayers[Name] , Score , Kills , Prize , Counts , r.ClanID );

	SodAppend( Arena , "runs.log" , "run %08X\t%s\t%s\tlv %d\tteam %d\tclan %d\tscore %d\tkills %d\tround %d\tprize %d\ttax %d (%s)\tfee %d" ,
		dwRunCode , Name.c_str() , KnockedOut==0 ? "finished" : ( KnockedOut<0 ? "out" : "knocked out" ) ,
		r.Level , lpPlayInfo->sEventParam[0]+1 , r.ClanID , Score , Kills , Round , Prize , r.Tax , szTaxTo , lpPlayInfo->SodFee );

	// the player hears how this run stands in their records
	if ( Counts ) {
		char szMsg[256] , szA[32] , szB[32];
		SOD_PSTAT &s = L->SPlayers[Name];
		wsprintf( szMsg , "> SOD %s: %s points this run. This season: %s points in %d runs (best %s)." ,
			SodArenaName[Arena] , SodNum( Score , szA ) , SodNum( s.Points , szB ) , s.Runs , SodNum( s.Best , szA ) );
		SodWhisper( lpPlayInfo , szMsg );
	}
}

void SodLedger_RunEnd( int Arena , DWORD dwRunCode , int TotalUser )
{
	if ( Arena<0 || Arena>1 ) return;
	SodLedger_Init();
	SOD_LEDGER *L = &Ledger[Arena];
	if ( L->dwRunCode!=dwRunCode || L->Run.empty() ) {
		SodAppend( Arena , "runs.log" , "run %08X\tEND\t%d entered, nobody finished" , dwRunCode , TotalUser );
		return;
	}

	// the clans' points of this run: their members' scores (who were paid: finished or knocked out)
	std::map<int,int> ClanRun;
	int Best = -1;
	for ( size_t i=0; i<L->Run.size(); i++ ) {
		SOD_RUNROW &r = L->Run[i];
		if ( r.KO<0 ) continue;
		if ( r.ClanID ) ClanRun[r.ClanID] += r.Score;
		if ( Best<0 || r.Score>L->Run[Best].Score ) Best = (int)i;
	}
	int TopClan = 0 , TopClanPts = 0;
	for ( std::map<int,int>::iterator i=ClanRun.begin(); i!=ClanRun.end(); ++i ) {
		SOD_CSTAT &a = L->Clans[i->first];
		SOD_CSTAT &s = L->SClans[i->first];
		a.Runs++; a.Points += i->second; if ( i->second>a.Best ) a.Best = i->second;
		s.Runs++; s.Points += i->second; if ( i->second>s.Best ) s.Best = i->second;
		rsClan_AddPoint( i->first , i->second );
		if ( i->second>TopClanPts ) { TopClan = i->first; TopClanPts = i->second; }
	}
	if ( Best>=0 && L->Run[Best].Score>0 ) {
		L->Players[L->Run[Best].Name].Wins++;
		L->SPlayers[L->Run[Best].Name].Wins++;
	}

	SodAppend( Arena , "runs.log" , "run %08X\tEND\t%d entered, %d on record, best %s %d, best clan %d %d" , dwRunCode , TotalUser ,
		(int)L->Run.size() , Best>=0 ? L->Run[Best].Name.c_str() : "-" , Best>=0 ? L->Run[Best].Score : 0 , TopClan , TopClanPts );
	SodSaveTotals( Arena );
	SodSaveSeason( Arena );

	if ( Best>=0 && L->Run[Best].Score>0 ) {
		char szMsg[256] , szA[32] , szB[32] , szClan[32] , szTop[32];
		SodClanName( L->Run[Best].ClanID , szClan );
		SodClanName( TopClan , szTop );
		if ( TopClan )
			wsprintf( szMsg , "SOD> %s run over: top score %s%s%s%s %s. Best clan this run: %s (%s)." , SodArenaName[Arena] ,
				L->Run[Best].Name.c_str() , szClan[0] ? " [" : "" , szClan , szClan[0] ? "]" : "" , SodNum( L->Run[Best].Score , szA ) ,
				szTop , SodNum( TopClanPts , szB ) );
		else
			wsprintf( szMsg , "SOD> %s run over: top score %s%s%s%s %s." , SodArenaName[Arena] ,
				L->Run[Best].Name.c_str() , szClan[0] ? " [" : "" , szClan , szClan[0] ? "]" : "" , SodNum( L->Run[Best].Score , szA ) );
		SodBroadcast( szMsg );
	}
	L->Run.clear();
}

//---------------------------- Karina: the owner clan's money ----------------------------

// smTRANSCODE_CLANMONEY with SParam 0 (SOD). WParam 0 asks the balance, >0 takes that much.
// Answer: WParam the balance left, LParam the gold paid (the client's sinRecvClanMoney).
int SodLedger_ClanCash( rsPLAYINFO *lpPlayInfo , smTRANS_COMMAND *lpTransCommand )
{
	int Rank = -1;
	int Cash = lpTransCommand->WParam;
	int ClanID = rsClan_OfChar( lpPlayInfo->smCharInfo.szName , &Rank );
	int Money = 0;

	if ( ClanID ) rsClan_Info( ClanID , NULL , NULL , NULL , NULL , &Money , NULL );
	if ( Rank!=2 ) Money = 0;				// only clan owners (leaders) handle the clan's money

	lpTransCommand->LParam = 0;
	if ( Cash>0 && Rank==2 && Money>=Cash ) {
		int Left = rsClan_AddMoney( ClanID , -Cash );
		if ( Left>=0 ) {
			lpPlayInfo->AddServerMoney( Cash , WHERE_CLAN_MONEY );
			Money = Left;
			lpTransCommand->LParam = Cash;
			SodLedger_Log( "clan money: %s took %d gold from clan %d, %d left" , lpPlayInfo->smCharInfo.szName , Cash , ClanID , Left );
		}
	}
	else if ( Cash>0 ) {
		SodLedger_Log( "clan money: %s asked for %d gold from clan %d (rank %d, balance %d): refused" ,
			lpPlayInfo->smCharInfo.szName , Cash , ClanID , Rank , Money );
	}
	lpTransCommand->WParam = Money;
	if ( lpPlayInfo->lpsmSock )
		lpPlayInfo->lpsmSock->Send2( (char *)lpTransCommand , sizeof(smTRANS_COMMAND) , TRUE );
	return TRUE;
}

//---------------------------- /sod chat commands ----------------------------

static void SodTimeLeft( long Sec , char *lpBuff )
{
	if ( Sec<0 ) Sec = 0;
	if ( Sec>=86400 ) wsprintf( lpBuff , "%dd %dh" , (int)(Sec/86400) , (int)((Sec%86400)/3600) );
	else if ( Sec>=3600 ) wsprintf( lpBuff , "%dh %dm" , (int)(Sec/3600) , (int)((Sec%3600)/60) );
	else wsprintf( lpBuff , "%d:%02d" , (int)(Sec/60) , (int)(Sec%60) );
}

static void SodTellArena( rsPLAYINFO *lpPlayInfo , int Arena )
{
	SOD_LEDGER *L = &Ledger[Arena];
	char szMsg[256] , szLv[32] , szOwner[32] , szClose[64] , szLeft[32] , szEntry[64];

	if ( rsServerConfig.SodLevelMax[Arena] ) wsprintf( szLv , "lv %d-%d" , rsServerConfig.SodLevel[Arena] , rsServerConfig.SodLevelMax[Arena] );
	else wsprintf( szLv , "lv %d+" , rsServerConfig.SodLevel[Arena] );

	int Owner = SodLedger_OwnerClan( Arena , 0 );
	SodClanName( Owner , szOwner );

	szClose[0] = 0;
	if ( L->NextClose ) {
		struct tm *t = localtime( &L->NextClose );
		SodTimeLeft( (long)( L->NextClose-time( NULL ) ) , szLeft );
		if ( t ) wsprintf( szClose , ", season %d ends %s %02d:00 (in %s)" , L->SeasonNo , SodDayName[t->tm_wday%7] , t->tm_hour , szLeft );
	}

	if ( !rsServerConfig.Event_HardCore || !rsHardCoreEventMode ) lstrcpy( szEntry , "closed at this hour" );
	else {
		int h = rsServerConfig.SodEntryHour[Arena];
		if ( rsSodArena[Arena].Count==0 && ( (int)dwServ_GameTimeHour==h || (int)dwServ_GameTimeHour==h+1 ) )
			lstrcpy( szEntry , "entry open now" );
		else {
			SodTimeLeft( rsSodSecondsToGameHour( h ) , szLeft );
			wsprintf( szEntry , "next entry in %s" , szLeft );
		}
	}

	if ( Owner )
		wsprintf( szMsg , "> %s (%s, %s): owned by [%s], tax %d%%%s. %s." , SodArenaName[Arena] , SodArenaTown[Arena] , szLv ,
			szOwner , rsSodArena[Arena].Tax , szClose , szEntry );
	else
		wsprintf( szMsg , "> %s (%s, %s): no owner yet, tax %d%%%s. %s." , SodArenaName[Arena] , SodArenaTown[Arena] , szLv ,
			rsSodArena[Arena].Tax , szClose , szEntry );
	SodWhisper( lpPlayInfo , szMsg );
}

// adds an item to a chat line, sending the line first when it would get too long
static void SodAddItem( rsPLAYINFO *lpPlayInfo , char *szMsg , const char *szItem )
{
	if ( lstrlen( szMsg )+lstrlen( szItem )>180 ) {
		SodWhisper( lpPlayInfo , szMsg );
		lstrcpy( szMsg , ">  " );
	}
	lstrcat( szMsg , szItem );
}

static void SodTellTop( rsPLAYINFO *lpPlayInfo , int Arena )
{
	SOD_LEDGER *L = &Ledger[Arena];
	std::vector<SOD_PRANK> v;
	char szMsg[256] , szA[32] , szItem[96];

	SodRankPlayers( L->SPlayers , v , FALSE );
	wsprintf( szMsg , "> %s season %d, players:" , SodArenaName[Arena] , L->SeasonNo );
	if ( v.empty() ) lstrcat( szMsg , " nobody yet." );
	for ( size_t i=0; i<v.size() && i<5; i++ ) {
		wsprintf( szItem , " %d. %s %s" , (int)i+1 , v[i].Name.c_str() , SodNum( v[i].s.Points , szA ) );
		SodAddItem( lpPlayInfo , szMsg , szItem );
	}
	SodWhisper( lpPlayInfo , szMsg );

	SodRankPlayers( L->Players , v , TRUE );
	wsprintf( szMsg , "> %s best runs ever:" , SodArenaName[Arena] );
	if ( v.empty() ) lstrcat( szMsg , " none yet." );
	for ( size_t i=0; i<v.size() && i<5; i++ ) {
		wsprintf( szItem , " %d. %s %s" , (int)i+1 , v[i].Name.c_str() , SodNum( v[i].s.Best , szA ) );
		SodAddItem( lpPlayInfo , szMsg , szItem );
	}
	SodWhisper( lpPlayInfo , szMsg );
}

static void SodTellClans( rsPLAYINFO *lpPlayInfo , int Arena )
{
	SOD_LEDGER *L = &Ledger[Arena];
	std::vector<SOD_CRANK> v;
	char szMsg[256] , szA[32] , szName[32] , szItem[96];

	SodRankClans( L->SClans , v );
	wsprintf( szMsg , "> %s season %d, clans:" , SodArenaName[Arena] , L->SeasonNo );
	if ( v.empty() ) lstrcat( szMsg , " none yet - the clan with the most points at the end of the week owns the arena." );
	for ( size_t i=0; i<v.size() && i<5; i++ ) {
		SodClanName( v[i].ClanID , szName );
		wsprintf( szItem , " %d. %s %s" , (int)i+1 , szName , SodNum( v[i].Points , szA ) );
		SodAddItem( lpPlayInfo , szMsg , szItem );
	}
	SodWhisper( lpPlayInfo , szMsg );

	szMsg[0] = 0;
	lstrcpy( szMsg , "> Last season:" );
	for ( int k=0; k<3; k++ ) {
		int id = SodLedger_OwnerClan( Arena , k );
		if ( !id ) continue;
		SodClanName( id , szName );
		wsprintf( szItem , " %s %s" , k==0 ? "owner" : ( k==1 ? "2nd" : "3rd" ) , szName );
		SodAddItem( lpPlayInfo , szMsg , szItem );
	}
	if ( lstrlen( szMsg )>15 ) {
		wsprintf( szItem , ". Tax paid to the owner this season: %s." , SodNum( L->SeasonTax , szA ) );
		SodAddItem( lpPlayInfo , szMsg , szItem );
		SodWhisper( lpPlayInfo , szMsg );
	}
}

static void SodTellMe( rsPLAYINFO *lpPlayInfo , int Arena )
{
	SOD_LEDGER *L = &Ledger[Arena];
	char szMsg[256] , szA[32] , szB[32] , szC[32];
	std::string Name = lpPlayInfo->smCharInfo.szName;

	std::map<std::string,SOD_PSTAT>::iterator s = L->SPlayers.find( Name );
	if ( s!=L->SPlayers.end() ) {
		std::vector<SOD_PRANK> v;
		int place = 0;
		SodRankPlayers( L->SPlayers , v , FALSE );
		for ( size_t i=0; i<v.size(); i++ ) if ( v[i].Name==Name ) { place = (int)i+1; break; }
		wsprintf( szMsg , "> You in %s this season: %s points (#%d of %d), %d runs, best %s, %d kills, %d top scores." ,
			SodArenaName[Arena] , SodNum( s->second.Points , szA ) , place , (int)v.size() , s->second.Runs ,
			SodNum( s->second.Best , szB ) , s->second.Kills , s->second.Wins );
	}
	else
		wsprintf( szMsg , "> You have no %s runs this season." , SodArenaName[Arena] );
	SodWhisper( lpPlayInfo , szMsg );

	std::map<std::string,SOD_PSTAT>::iterator a = L->Players.find( Name );
	if ( a!=L->Players.end() ) {
		wsprintf( szMsg , "> All time in %s: %s points, %d runs, best %s, %s gold won." , SodArenaName[Arena] ,
			SodNum( a->second.Points , szA ) , a->second.Runs , SodNum( a->second.Best , szB ) , SodNum( a->second.Prize , szC ) );
		SodWhisper( lpPlayInfo , szMsg );
	}
}

int SodLedger_ChatCommand( rsPLAYINFO *lpPlayInfo , char *szChatCommand )
{
	char szCmd[32] = "" , szArg[32] = "";
	if ( !szChatCommand || SodPrefixI( szChatCommand , "/sod" , 4 )!=0 ) return FALSE;
	if ( szChatCommand[4] && szChatCommand[4]!=' ' ) return FALSE;		// "/sod_view" etc. are the GM's
	if ( !rsServerConfig.Event_HardCore ) {
		SodWhisper( lpPlayInfo , "> SOD is off on this server." );
		return TRUE;
	}
	SodLedger_Init();
	sscanf( szChatCommand+4 , "%31s %31s" , szCmd , szArg );

	// the arena: named, else the one for the player's level
	int Arena = ( rsServerConfig.SodRookie && lpPlayInfo->smCharInfo.Level<rsServerConfig.SodLevel[0] ) ? 1 : 0;
	const char *szWhich = szArg[0] ? szArg : szCmd;
	if ( SodPrefixI( szWhich , "ard" , 3 )==0 || SodPrefixI( szWhich , "ric" , 3 )==0 || SodPrefixI( szWhich , "rook" , 4 )==0 ) Arena = 1;
	if ( SodPrefixI( szWhich , "bel" , 3 )==0 || SodPrefixI( szWhich , "nav" , 3 )==0 ) Arena = 0;
	if ( Arena==1 && !rsServerConfig.SodRookie ) Arena = 0;

	if ( lstrcmpi( szCmd , "top" )==0 ) SodTellTop( lpPlayInfo , Arena );
	else if ( lstrcmpi( szCmd , "clans" )==0 || lstrcmpi( szCmd , "clan" )==0 ) SodTellClans( lpPlayInfo , Arena );
	else if ( lstrcmpi( szCmd , "me" )==0 ) SodTellMe( lpPlayInfo , Arena );
	else {
		SodTellArena( lpPlayInfo , 0 );
		if ( rsServerConfig.SodRookie ) SodTellArena( lpPlayInfo , 1 );
		SodTellMe( lpPlayInfo , Arena );
		SodWhisper( lpPlayInfo , "> /sod top, /sod clans, /sod me (add bellatra or ardor for the other arena)" );
	}
	return TRUE;
}
