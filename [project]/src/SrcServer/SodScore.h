// SOD points ledger (sod.md at the site root).
//
// Every SOD run's results go to disk: DataServer\Sod\<Bellatra|Ardor>\runs.log (one line per player
// and run), totals.txt (all-time totals per character and per clan), season.txt (this week's season:
// points per character and clan, the owner clans, the tax they collected) and history.txt (one line
// per closed season). A season closes each week at *SOD_SEASON_END (server.ini, like Bless Castle):
// the clan with the most points that week owns the arena for the next week, gets the tax withheld
// from every prize there, and its members wear the crown (2nd and 3rd clans too, smaller crowns).
// Notes for the admin: LogDebug\Sod.log.
#ifndef __SODSCORE_H__
#define __SODSCORE_H__

class rsPLAYINFO;
struct smTRANS_COMMAND;

void	SodLedger_Init();											// rsInitHardCoreEvent: loads the files
void	SodLedger_Log( const char *fmt , ... );						// LogDebug\Sod.log
void	SodLedger_Tick( int Arena , int EntryOpen );				// the arena's timer: announcements, season close

// KnockedOut: 0 finished the run, N knocked out after round N (paid), -1 died / left (no prize)
void	SodLedger_PlayerResult( int Arena , DWORD dwRunCode , rsPLAYINFO *lpPlayInfo , int Score , int Kills ,
			int Round , int KnockedOut , int Prize , int Tax );
void	SodLedger_RunEnd( int Arena , DWORD dwRunCode , int TotalUser );

int		SodLedger_ChatCommand( rsPLAYINFO *lpPlayInfo , char *szChatCommand );	// "/sod ..." (TRUE: handled)
int		SodLedger_ClanCash( rsPLAYINFO *lpPlayInfo , smTRANS_COMMAND *lpTransCommand );	// Karina: the clan's tax money

// for the clan code (ClanInGame.cpp)
int		SodLedger_ClanFlag( int ClanID );							// CNFlag: Bellatra place 1-3 | Ardor place 1-3 <<4
int		SodLedger_OwnerClan( int Arena , int Place );				// ClanID of the owner (Place 0) / 2nd / 3rd, 0 none
int		SodLedger_TaxRate( int Arena );								// percent
int		SodLedger_SeasonTax( int Arena );							// tax collected for the owner this season
int		SodLedger_SeasonClans( int Arena , int *lpClanID , int *lpPoints , int Max );	// this season's clans, best first

#endif
