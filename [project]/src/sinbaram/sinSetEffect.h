// Set item effects ("set effect.odt", Desktop, 2026-12-03): wearing the pieces of one gear family
// together gives extra stats. Each family has parts (weapon + armour, gauntlets + boots + armlet,
// and so on); a part is active when every piece it asks for is worn. Implemented in sinInvenTory.cpp:
// SetItemToChar adds the bonuses, the item tooltip (sinItem.cpp) lists them.
#pragma once

// Pieces a part can ask for.
#define SETPIECE_WEAPON		0x01
#define SETPIECE_ARMOR		0x02
#define SETPIECE_GLOVES		0x04
#define SETPIECE_BOOTS		0x08
#define SETPIECE_ARMLET		0x10
#define SETPIECE_AMULET		0x20
#define SETPIECE_RING		0x40	// a part with this asks for Rings rings

struct sSETPART {
	int			Family;				// index into the family table: pieces must come from that family
	const char	*Name;				// shown in the tooltip, e.g. "[Force of Ancients]"
	int			Pieces;				// SETPIECE_* needed (all of them), or 0 with AnyCount
	int			Rings;				// rings needed when Pieces has SETPIECE_RING
	int			AnyCount;			// >0: any this many different items of the family
	int			HP;
	float		Absorb;
	float		Block;
	float		Speed;
	float		Regen;				// life, mana and stamina regeneration each
};

extern sSETPART	sinSetParts[];
extern int		sinSetPartCount;
extern int		sinSetPartActive[];	// set by SetItemToChar

// Parts the item with this code belongs to (indices into sinSetParts); returns how many.
int sinSetEffect_PartsOfItem( DWORD dwCode, int *pParts, int MaxParts );
