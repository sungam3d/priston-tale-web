
#include "smd3d.h"
#include "smFile32.h"
#include <math.h>
#include <vector>
#include <map>
#include <algorithm>
#ifdef PT_GFX_GL
#include <stdlib.h>
#include "../ptgfx/ptgfx.h"			// real-time shadows: the map mesh casts (smStage_ShadowMesh)
#endif


// The faces near a point (MakeAreaFaceList). Was 1000, unchecked: the newer, denser maps
// (fields 77-83) put more than that in a 2x2 cell area, the list ran past its end and the
// server crashed in CheckNextMove (2026-12-02). Now bigger, and filling stops at the end.
#define SMSFACE_MAX		16384

// Laxe Lore stages (fields 84-93, loaded from Field\LL\...). Their caves and dungeons have roofs:
// the engine took the highest surface under a point as the floor, so a spawn landed on the roof
// (on top of the cave, or black in the dungeons). On these stages a face that faces down (a
// ceiling or a roof seen from inside; VectNormal y > 0 is downward here) is never a floor; it
// still blocks as a wall. Their faces' winding is reliable (converted from Gamebryo meshes);
// the original maps' invisible collision meshes are not, so they keep the old rule. A table,
// not a member: smSTAGE3D's size is fixed by the .smd file layout.
#define LL_STAGE_MAX		64
#define LL_CEILING_NY		4096			// about 7 degrees past vertical
static smSTAGE3D *s_LLStages[ LL_STAGE_MAX ];

static void SetLLStage( smSTAGE3D *st, int on )
{
	int cnt, freeSlot = -1;
	for( cnt=0; cnt<LL_STAGE_MAX; cnt++ ) {
		if ( s_LLStages[cnt]==st ) {
			if ( !on ) s_LLStages[cnt] = 0;
			return;
		}
		if ( !s_LLStages[cnt] && freeSlot<0 ) freeSlot = cnt;
	}
	if ( on && freeSlot>=0 ) s_LLStages[freeSlot] = st;
}

static int IsLLStage( const smSTAGE3D *st )
{
	for( int cnt=0; cnt<LL_STAGE_MAX; cnt++ )
		if ( s_LLStages[cnt]==st ) return TRUE;
	return FALSE;
}

static int IsLLStageFile( const char *szFile )
{
	char low[256];
	int cnt;
	for( cnt=0; szFile[cnt] && cnt<255; cnt++ ) low[cnt] = (char)tolower( (unsigned char)szFile[cnt] );
	low[cnt] = 0;
	return strstr( low, "\\ll\\" )!=NULL || strncmp( low, "ll\\", 3 )==0;
}

// in the height functions: noCeil = IsLLStage( this )
#define IS_CEILING( face )	( noCeil && (face)->VectNormal[1]>LL_CEILING_NY )

// MakeMapTable picks the visible map cells by casting the view's corner rays onto a ground
// plane CameraY below the camera. The original maps have their ground near height 0, so
// DrawStage uses the camera's height less 1500. The Laxe dungeons' floors are at 3200-3500:
// the plane was far below the real floor, the bottom rays met it far ahead, and the cells
// between the bottom of the screen and the player were never drawn. On the Laxe maps the
// plane is measured from the player's floor instead: the client sets smStageFloorRefY
// (world units) each frame, CLIP_OUT when there is no player.
int smStageFloorRefY = CLIP_OUT;

static int StageCameraHeight( const smSTAGE3D *st, int y )
{
	int h = y>>FLOATNS;
	if ( smStageFloorRefY!=CLIP_OUT && IsLLStage( st ) ) h -= smStageFloorRefY;
	h -= 1500;
	if ( h<400 ) h = 400;
	return h;
}

// The Laxe Lore maps lay carpets and brick paths flat on the dungeon floor at exactly the
// floor's height (Laxe Dungeon 1: bg03 and 7 on lay_047). Nothing decided which of two equal
// depths wins: the floor showed through in patches that changed as the camera moved. At load,
// flat faces of two materials that overlap at the same height are found; the material with the
// smaller total area (the carpet, not the floor it lies on) is lifted a quarter unit, a material
// lying on a lifted one half a unit, and so on. Vertices shared with faces at another level are
// copied. A quarter unit is ~8x the depth buffer's step at 3000 units (near 20, far 4000, 24 bits);
// a whole unit a level poked brick paths up through ramps that rise gently off the floor.
#define LL_DECAL_LIFT		(fONE/4)		// a quarter world unit a level
#define LL_DECAL_FLAT		(fONE/2)		// a face is flat within half a unit; so is "same height"
#define LL_DECAL_CELL		8				// 256-unit cells (world units >> 8)
#define LL_DECAL_MINHITS	4

struct llFlatEnt { unsigned long long Key; int Face; };
static bool llFlatLess( const llFlatEnt &a, const llFlatEnt &b ) { return a.Key<b.Key; }
static inline int llMin( int a, int b ) { return a<b ? a : b; }
static inline int llMax( int a, int b ) { return a>b ? a : b; }

static int LiftLLDecals( smSTAGE3D *st )
{
	if ( !st->Vertex || !st->Face || st->nFace<=0 || !st->smMaterialGroup ) return 0;
	int nm = (int)st->smMaterialGroup->MaterialCount;
	if ( nm<=1 || nm>2048 ) return 0;
	smMATERIAL *mats = st->smMaterialGroup->smMaterial;
	int nf = st->nFace, nv = st->nVertex;

	std::vector<double> area( nm, 0.0 );
	std::vector<llFlatEnt> ents;
	std::vector<int> fy( nf, 0 ), bx0( nf, 0 ), bx1( nf, 0 ), bz0( nf, 0 ), bz1( nf, 0 );
	for ( int f=0; f<nf; f++ ) {
		smSTAGE_FACE &face = st->Face[f];
		int m = (int)face.Vertex[3];
		if ( m<0 || m>=nm ) continue;
		if ( face.Vertex[0]>=(DWORD)nv || face.Vertex[1]>=(DWORD)nv || face.Vertex[2]>=(DWORD)nv ) continue;
		smSTAGE_VERTEX *v0 = &st->Vertex[face.Vertex[0]], *v1 = &st->Vertex[face.Vertex[1]], *v2 = &st->Vertex[face.Vertex[2]];
		double ax = (double)( v1->x-v0->x )/fONE, az = (double)( v1->z-v0->z )/fONE;
		double cx = (double)( v2->x-v0->x )/fONE, cz = (double)( v2->z-v0->z )/fONE;
		area[m] += fabs( ax*cz-az*cx )*0.5;
		if ( !mats[m].TextureCounter && !mats[m].AnimTexCounter ) continue;		// collision only
		int ylo = llMin( v0->y, llMin( v1->y, v2->y ) ), yhi = llMax( v0->y, llMax( v1->y, v2->y ) );
		if ( yhi-ylo>LL_DECAL_FLAT ) continue;
		fy[f] = ylo;
		bx0[f] = llMin( v0->x, llMin( v1->x, v2->x ) ); bx1[f] = llMax( v0->x, llMax( v1->x, v2->x ) );
		bz0[f] = llMin( v0->z, llMin( v1->z, v2->z ) ); bz1[f] = llMax( v0->z, llMax( v1->z, v2->z ) );
		if ( bx1[f]-bx0[f]<fONE || bz1[f]-bz0[f]<fONE ) continue;			// a sliver
		unsigned int yq = (unsigned int)( ( ylo>>7 )+0x40000000 );			// half-unit steps
		int cx0 = ( bx0[f]>>FLOATNS )>>LL_DECAL_CELL, cx1 = ( bx1[f]>>FLOATNS )>>LL_DECAL_CELL;
		int cz0 = ( bz0[f]>>FLOATNS )>>LL_DECAL_CELL, cz1 = ( bz1[f]>>FLOATNS )>>LL_DECAL_CELL;
		if ( ( cx1-cx0+1 )*( cz1-cz0+1 )>4096 ) continue;
		for ( int ccz=cz0; ccz<=cz1; ccz++ )
			for ( int ccx=cx0; ccx<=cx1; ccx++ ) {
				llFlatEnt e;
				e.Key = ( (unsigned long long)( ccz & 0xFFFF )<<48 ) | ( (unsigned long long)( ccx & 0xFFFF )<<32 ) | yq;
				e.Face = f;
				ents.push_back( e );
			}
	}
	if ( ents.empty() ) return 0;
	std::sort( ents.begin(), ents.end(), llFlatLess );

	// overlapping pairs of different materials at the same height, counted per material pair
	std::vector<int> hits( (size_t)nm*nm, 0 );
	size_t n = ents.size();
	for ( size_t i=0; i<n; ) {
		size_t j = i;
		while ( j<n && ents[j].Key==ents[i].Key ) j++;
		// this run, and the next one if it is the same cell one half-unit step higher
		size_t k1 = j;
		if ( j<n && ( ents[j].Key>>32 )==( ents[i].Key>>32 ) && ( ents[j].Key & 0xFFFFFFFFull )==( ents[i].Key & 0xFFFFFFFFull )+1 )
			while ( k1<n && ents[k1].Key==ents[j].Key ) k1++;
		for ( size_t a=i; a<j; a++ ) {
			int fa = ents[a].Face, ma = (int)st->Face[fa].Vertex[3];
			for ( size_t b=a+1; b<k1; b++ ) {
				int fb = ents[b].Face, mb = (int)st->Face[fb].Vertex[3];
				if ( ma==mb ) continue;
				if ( abs( fy[fa]-fy[fb] )>LL_DECAL_FLAT ) continue;
				int ox = llMin( bx1[fa], bx1[fb] )-llMax( bx0[fa], bx0[fb] );
				int oz = llMin( bz1[fa], bz1[fb] )-llMax( bz0[fa], bz0[fb] );
				if ( ox<fONE || oz<fONE ) continue;
				if ( area[ma]<area[mb] ) hits[(size_t)ma*nm+mb]++;
				else hits[(size_t)mb*nm+ma]++;
			}
		}
		i = j;
	}

	// levels, biggest material first: one more than the highest material it lies on
	std::vector<int> order( nm ), level( nm, 0 );
	for ( int m=0; m<nm; m++ ) order[m] = m;
	for ( int a=1; a<nm; a++ ) {				// insertion sort by area, descending
		int m = order[a], b = a-1;
		while ( b>=0 && area[order[b]]<area[m] ) { order[b+1] = order[b]; b--; }
		order[b+1] = m;
	}
	int lifted = 0;
	for ( int a=0; a<nm; a++ ) {
		int m = order[a];
		for ( int b=0; b<nm; b++ )
			if ( hits[(size_t)m*nm+b]>=LL_DECAL_MINHITS && level[b]+1>level[m] ) level[m] = level[b]+1;
		if ( level[m]>4 ) level[m] = 4;
		if ( level[m] ) lifted++;
	}
	if ( !lifted ) return 0;

	// vertices go up with their faces' level; one used at two levels is copied
	std::vector<int> vlev( nv, -1 );
	for ( int f=0; f<nf; f++ ) {
		smSTAGE_FACE &face = st->Face[f];
		int m = (int)face.Vertex[3];
		if ( m<0 || m>=nm ) continue;
		for ( int c=0; c<3; c++ )
			if ( face.Vertex[c]<(DWORD)nv && vlev[face.Vertex[c]]<0 ) vlev[face.Vertex[c]] = level[m];
	}
	std::vector<int> srcV, srcLev;				// per copy: the vertex copied, its level
	std::map<long long,int> copies;				// vertex*8+level -> new index
	for ( int f=0; f<nf; f++ ) {
		smSTAGE_FACE &face = st->Face[f];
		int m = (int)face.Vertex[3];
		if ( m<0 || m>=nm ) continue;
		for ( int c=0; c<3; c++ ) {
			DWORD v = face.Vertex[c];
			if ( v>=(DWORD)nv || vlev[v]==level[m] ) continue;
			long long key = (long long)v*8+level[m];
			std::map<long long,int>::iterator it = copies.find( key );
			int idx;
			if ( it!=copies.end() ) idx = it->second;
			else {
				idx = nv+(int)srcV.size();
				srcV.push_back( (int)v ); srcLev.push_back( level[m] );
				copies[key] = idx;
			}
			face.Vertex[c] = (DWORD)idx;
		}
	}
	if ( !srcV.empty() ) {
		smSTAGE_VERTEX *nvx = new smSTAGE_VERTEX[ nv+srcV.size() ];
		memcpy( nvx, st->Vertex, sizeof( smSTAGE_VERTEX )*nv );
		for ( size_t q=0; q<srcV.size(); q++ ) {
			nvx[nv+q] = st->Vertex[srcV[q]];
			nvx[nv+q].y += srcLev[q]*LL_DECAL_LIFT;
		}
		delete st->Vertex;
		st->Vertex = nvx;
		st->nVertex = nv+(int)srcV.size();
	}
	for ( int v=0; v<nv; v++ )
		if ( vlev[v]>0 ) st->Vertex[v].y += vlev[v]*LL_DECAL_LIFT;
	return lifted;
}

//임시 페이스 목록 저장 장소
smSTAGE_FACE *smFaceList[ SMSFACE_MAX ];
int	smFaceListCnt;

//걸어 다닐수 있는 최대 고저차
int Stage_StepHeight = 10*fONE;

int smStage_WaterChk;							//물 첵크용 플랙


smSTAGE_FACE *CheckFace=0;


//평면과 1점의 위치의 값을 구함 ( 평면 방정식 )
int smGetPlaneProduct( POINT3D *p1 , POINT3D *p2 , POINT3D *p3 , POINT3D *p )
{
	int ux , uy , uz;
	int vx , vy , vz;
	int nx , ny , nz;
	int result;

	//벡터 계산
	ux = (p2->x - p1->x)>>6 ;
	uy = (p2->y - p1->y)>>6 ;
	uz = (p2->z - p1->z)>>6 ;

	vx = (p3->x - p1->x)>>6 ;
	vy = (p3->y - p1->y)>>6 ;
	vz = (p3->z - p1->z)>>6 ;

	//노말 계산
	nx = (uy*vz - uz*vy)>>2 ;
	ny = (uz*vx - ux*vz)>>2 ;
	nz = (ux*vy - uy*vx)>>2 ;

	//평면 방정식에 대입
	result = ( nx*((p->x-p1->x)>>6) + ny*((p->y-p1->y)>>6) + nz*((p->z-p1->z)>>6) );

	return result;
};


//평면과 1점의 위치의 값을 구함 ( 평면 방정식 )
int smGetThroughPlane( POINT3D *p1 , POINT3D *p2 , POINT3D *p3 , POINT3D *sp , POINT3D *ep , POINT3D *cp )
{
	int ux , uy , uz;
	int vx , vy , vz;


	int nx , ny , nz;
	int denominator , t;
	int lx,ly,lz;

	//벡터 계산
	ux = (p2->x - p1->x) ;
	uy = (p2->y - p1->y) ;
	uz = (p2->z - p1->z) ;

	vx = (p3->x - p1->x) ;
	vy = (p3->y - p1->y) ;
	vz = (p3->z - p1->z) ;

	//노말 계산

	nx = (uy*vz - uz*vy)>>3;
	ny = (uz*vx - ux*vz)>>3;
	nz = (ux*vy - uy*vx)>>3;

	lx = ep->x - sp->x;
	ly = ep->y - sp->y;
	lz = ep->z - sp->z;

	denominator = ( nx * lx + ny * ly + nz * lz )>>3;


	if ( denominator!=0 ) {

		t = (( ( -nx * sp->x + nx * p1->x ) +
			  ( -ny * sp->y + ny * p1->y ) +
			  ( -nz * sp->z + nz * p1->z ) )<<3)/ denominator;

//		if ( t>=0 && t<=fONE ) {
		if ( t>=0 && t<=8 ) {
			cp->x = sp->x + ((lx * t)>>3);
			cp->y = sp->y + ((ly * t)>>3);
			cp->z = sp->z + ((lz * t)>>3);

			return TRUE;
		}
	}

	return FALSE;
};

/*
BOOL CollisionLineVSPolygon( LPD3DVECTOR lpCollisionPoint, LPD3DVECTOR
lpLineBegin, LPD3DVECTOR lpLineEnd, LPD3DVECTOR lpPolygonVtx1, LPD3DVECTOR
lpPolygonVtx2, LPD3DVECTOR lpPolygonVtx3 )
{
        // 1) get Polygon normal vector(CrossProduct)
        D3DVECTOR PolygonNormal, u, v;
        u.x = lpPolygonVtx2->x - lpPolygonVtx1->x;
        u.y = lpPolygonVtx2->y - lpPolygonVtx1->y;
        u.z = lpPolygonVtx2->z - lpPolygonVtx1->z;
 
        v.x = lpPolygonVtx3->x - lpPolygonVtx1->x;
        v.y = lpPolygonVtx3->y - lpPolygonVtx1->y;
        v.z = lpPolygonVtx3->z - lpPolygonVtx1->z;
 
        PolygonNormal.x = u.y*v.z - u.z*v.y;
        PolygonNormal.y = u.z*v.x - u.x*v.z;
        PolygonNormal.z = u.x*v.y - u.y*v.x;
 
        // 2) get t of Line equation( 0 <= t <= 1 )
        D3DVALUE denominator =  ((PolygonNormal.x * ( lpLineEnd->x - lpLineBegin->x) ) +
				 (PolygonNormal.y * ( lpLineEnd->y - lpLineBegin->y) ) +
 				 (PolygonNormal.z * ( lpLineEnd->z - lpLineBegin->z) ) );
 
        D3DVALUE t;

        if( denominator != 0 )
        {
                t = (( -PolygonNormal.x * lpLineBegin->x + PolygonNormal.x * lpPolygonVtx1->x) +
                     ( -PolygonNormal.y * lpLineBegin->y + PolygonNormal.y * lpPolygonVtx1->y) +
                     ( -PolygonNormal.z * lpLineBegin->z + PolygonNormal.z * lpPolygonVtx1->z) ) / denominator;
 
                if( ( t >= 0.0f ) && ( t <= 1.0f ) )
                {
                        lpCollisionPoint->x = lpLineBegin.x + (lpLineEnd->x - lpLineBegin->x) * t;
                        lpCollisionPoint->y = lpLineBegin.y + (lpLineEnd->y - lpLineBegin->y) * t;
                        lpCollisionPoint->z = lpLineBegin.z + (lpLineEnd->z - lpLineBegin->z) * t;
                        return TRUE;
                }
                else
                        return FALSE;
        }
        else
                return FALSE;
}
*/


int smGetTriangleImact( POINT3D *p1 , POINT3D *p2 , POINT3D *p3 , POINT3D *sp , POINT3D *ep )
{
	
	int vx,vy,vz;
	POINT3D cp1, cp2, cp3;
	int c1,c2;

	c1 = smGetPlaneProduct( p1 , p2 , p3 , sp );
	c2 = smGetPlaneProduct( p1 , p2 , p3 , ep );

	if ( (c1<=0 && c2<=0) || ( c1>0  && c2>0 ) ) 
		return FALSE;

	vx = (ep->x - sp->x)<<4;
	vy = (ep->y - sp->y)<<4;
	vz = (ep->z - sp->z)<<4;

	cp1.x = p1->x + vx;
	cp1.y = p1->y + vy;
	cp1.z = p1->z + vz;

	cp2.x = p2->x + vx;
	cp2.y = p2->y + vy;
	cp2.z = p2->z + vz;

	cp3.x = p3->x + vx;
	cp3.y = p3->y + vy;
	cp3.z = p3->z + vz;

	c1 = smGetPlaneProduct( p1 , p2 , &cp1 , sp  );
	if ( c1>=0 )  return FALSE;

	c1 = smGetPlaneProduct( p2 , p3 , &cp2 , sp  );
	if ( c1>=0 )  return FALSE;

	c1 = smGetPlaneProduct( p3 , p1 , &cp3 , sp  );
	if ( c1>=0 )  return FALSE;

	return TRUE;
};









int smGetTriangleOnArea( smSTAGE_VERTEX *sp1 , smSTAGE_VERTEX *sp2 , smSTAGE_VERTEX *sp3 , POINT3D *sp )
{
	
//	int vx,vy,vz;
	POINT3D cp1, cp2, cp3;
	int c1;//,c2;
	POINT3D p1,p2,p3;

	p1.x = sp1->x;
	p1.y = sp1->y;
	p1.z = sp1->z;
	p2.x = sp2->x;
	p2.y = sp2->y;
	p2.z = sp2->z;
	p3.x = sp3->x;
	p3.y = sp3->y;
	p3.z = sp3->z;

	cp1.x = p1.x;
	cp1.y = p1.y - 32*fONE;
	cp1.z = p1.z;

	cp2.x = p2.x;
	cp2.y = p2.y - 32*fONE;
	cp2.z = p2.z;

	cp3.x = p3.x;
	cp3.y = p3.y - 32*fONE;
	cp3.z = p3.z;

	c1 = smGetPlaneProduct( &p1 , &p2 , &cp1 , sp  );
	if ( c1>=0 )  return FALSE;

	c1 = smGetPlaneProduct( &p2 , &p3 , &cp2 , sp  );
	if ( c1>=0 )  return FALSE;

	c1 = smGetPlaneProduct( &p3 , &p1 , &cp3 , sp  );
	if ( c1>=0 )  return FALSE;

	return TRUE;
};




//평면과 1점의 위치의 값을 구함 ( 평면 방정식 )
int smSTAGE3D::GetPlaneProduct( smSTAGE_FACE *face , POINT3D *p )
{
	int result;
	smSTAGE_VERTEX *vp;

	vp = &Vertex[ face->Vertex[0] ];

	//평면 방정식에 대입
	result = (	(face->VectNormal[0]>>4) * ((p->x - vp->x)>>4) + 
				(face->VectNormal[1]>>4) * ((p->y - vp->y)>>4) + 
				(face->VectNormal[2]>>4) * ((p->z - vp->z)>>4) );

	return result;
};

//평면과 1점의 위치의 값을 구함 ( 평면 방정식 )
int smSTAGE3D::GetThroughPlane( smSTAGE_FACE *face , POINT3D *sp , POINT3D *ep )
{
//	int result;

	POINT3D p1,p2,p3,cp,ssp,eep;
	smSTAGE_VERTEX *vp;

	vp = &Vertex[ face->Vertex[0] ];
	p1.x = vp->x>>5;
	p1.y = vp->y>>5;
	p1.z = vp->z>>5;

	vp = &Vertex[ face->Vertex[1] ];
	p2.x = vp->x>>5;
	p2.y = vp->y>>5;
	p2.z = vp->z>>5;

	vp = &Vertex[ face->Vertex[2] ];
	p3.x = vp->x>>5;
	p3.y = vp->y>>5;
	p3.z = vp->z>>5;

	ssp.x = sp->x>>5;
	ssp.y = sp->y>>5;
	ssp.z = sp->z>>5;

	eep.x = ep->x>>5;
	eep.y = ep->y>>5;
	eep.z = ep->z>>5;

	return smGetThroughPlane( &p1,&p2,&p3,&ssp,&eep,&cp );
};

//smGetThroughPlane


smSTAGE_FACE *DebugFace = 0;
WORD		DebugFaceMat = 0;

//각 라인이 페이스를 관통하는지 검사한다 ( 모든 선분이 관통하지 않을 경우 TRUE 그외의 경우 FALSE )
int smSTAGE3D::GetTriangleImact( smSTAGE_FACE *face, smLINE3D *pLines , int LineCnt )
{
	
	int vx,vy,vz;
	POINT3D p1,p2,p3;
	POINT3D cp;
	POINT3D *sp,*ep;
	int c1,c2;
	smSTAGE_VERTEX *vp;
	int cnt;
	int flag , TrueCnt;


	//페이스의 좌표3개를 포인터로 만듬
	vp = &Vertex[ face->Vertex[0] ];
	p1.x = vp->x;	p1.y = vp->y;	p1.z = vp->z;
	vp = &Vertex[ face->Vertex[1] ];
	p2.x = vp->x;	p2.y = vp->y;	p2.z = vp->z;
	vp = &Vertex[ face->Vertex[2] ];
	p3.x = vp->x;	p3.y = vp->y;	p3.z = vp->z;


	TrueCnt = 0;

	for( cnt=0;cnt<LineCnt;cnt++ ) {
		sp = &pLines[cnt].sp;
		ep = &pLines[cnt].ep;

		flag = TRUE;

		if ( ((sp->y<p1.y && sp->y<p2.y && sp->y<p3.y) ||
			 (sp->y>p1.y && sp->y>p2.y && sp->y>p3.y) ) &&
			 ((ep->y<p1.y && ep->y<p2.y && ep->y<p3.y) ||
			 (ep->y>p1.y && ep->y>p2.y && ep->y>p3.y) ) )
			 flag = FALSE;

		if ( flag ) {
			//평면을 관통하는지 확인
			c1 = GetPlaneProduct( face , sp );
			c2 = GetPlaneProduct( face , ep );
			if ( (c1<=0 && c2<=0) || ( c1>0  && c2>0 ) ) flag = FALSE;	
		
//		if ( GetThroughPlane( face , sp , ep )==FALSE ) 
//			flag = FALSE;

			//######################################################################################
			//작 성 자 : 오 영 석
			//if( flag == TRUE ) 
			//{
			//	vx = (ep->x - sp->x)<<8;
			//	vy = (ep->y - sp->y)<<8;
			//	vz = (ep->z - sp->z)<<8;
			//}

			//삼각형과 연장선 좌표 평면 제작
			if ( c1<=0 ) {
				vx = (ep->x - sp->x)<<8;
				vy = (ep->y - sp->y)<<8;
				vz = (ep->z - sp->z)<<8;
			}
			else {
				vx = (sp->x - ep->x)<<8;
				vy = (ep->y - ep->y)<<8;
				vz = (ep->z - ep->z)<<8;
			}
			//######################################################################################

			// 통과하는 선이 삼각형 영역 안에 있는지 조사
			// 3개의 가상의 평면을 만들어 평면위치를 확인하는 방법
			if ( flag==TRUE ) {
				cp.x = p1.x + vx;
				cp.y = p1.y + vy;
				cp.z = p1.z + vz;

				c1 = smGetPlaneProduct( &p1 , &p2 , &cp , sp  );

				//######################################################################################
				//작 성 자 : 오 영 석
				//if( c2 >= 0 && c1 >= 0 )
				//	flag = FALSE;
				//else if( c2 < 0 && c1 < 0 )
				//	flag = FALSE;

				if ( c1>0 )  flag=FALSE;
				//######################################################################################
			}

			if (flag==TRUE) {
				cp.x = p2.x + vx;
				cp.y = p2.y + vy;
				cp.z = p2.z + vz;
				c1 = smGetPlaneProduct( &p2 , &p3 , &cp , sp  );
				
				//######################################################################################
				//작 성 자 : 오 영 석
				//if( c2 >= 0 && c1 >= 0 )
				//	flag = FALSE;
				//else if( c2 < 0 && c1 < 0 )
				//	flag = FALSE;

				if ( c1>0 )  flag=FALSE;
				//######################################################################################
			}

			if (flag==TRUE) {
				cp.x = p3.x + vx;
				cp.y = p3.y + vy;
				cp.z = p3.z + vz;
				c1 = smGetPlaneProduct( &p3 , &p1 , &cp , sp  );

				//######################################################################################
				//작 성 자 : 오 영 석
				//if( c2 >= 0 && c1 >= 0 )
				//	flag = FALSE;
				//else if( c2 < 0 && c1 < 0 )
				//	flag = FALSE;

				if ( c1>0 )  flag=FALSE;
				//######################################################################################
			}

			if ( flag==TRUE ) {
				return TRUE;
			}
		}
	}

	return FALSE;
}

//T이동할 위치를 T자 라인으로 찾는다
static int smMakeTLine( POINT3D *Posi , POINT3D *Angle , int dist , int ObjWidth , int ObjHeight, smLINE3D *Lines , POINT3D *ep )
{
	int width;

	int dist2 = dist+fONE*12;
	int PosiMinY = fONE*12;
	int PosiMaxY = ObjHeight-(ObjHeight>>2);

	width = ObjWidth>>2;

	GetMoveLocation( 0, 0, dist, Angle->x, Angle->y, Angle->z );
	ep->x = Posi->x+GeoResult_X;
	ep->y = Posi->y+GeoResult_Y;
	ep->z = Posi->z+GeoResult_Z;

	GetMoveLocation( 0, PosiMinY, 0, Angle->x, Angle->y, Angle->z );
	Lines[0].sp.x=Posi->x+GeoResult_X; 
	Lines[0].sp.y=Posi->y+GeoResult_Y; 
	Lines[0].sp.z=Posi->z+GeoResult_Z; 
	
	GetMoveLocation( 0, PosiMinY, dist2, Angle->x, Angle->y, Angle->z );
	Lines[0].ep.x=Posi->x+GeoResult_X; 
	Lines[0].ep.y=Posi->y+GeoResult_Y; 
	Lines[0].ep.z=Posi->z+GeoResult_Z;

	GetMoveLocation( 0, PosiMaxY, 0, Angle->x, Angle->y, Angle->z );
	Lines[1].sp.x=Posi->x+GeoResult_X; 
	Lines[1].sp.y=Posi->y+GeoResult_Y; 
	Lines[1].sp.z=Posi->z+GeoResult_Z; 
	
	GetMoveLocation( 0, PosiMaxY, dist2, Angle->x, Angle->y, Angle->z );
	Lines[1].ep.x=Posi->x+GeoResult_X; 
	Lines[1].ep.y=Posi->y+GeoResult_Y; 
	Lines[1].ep.z=Posi->z+GeoResult_Z;

	GetMoveLocation( -width, PosiMinY, dist2, Angle->x, Angle->y, Angle->z );
	Lines[2].sp.x=Posi->x+GeoResult_X; 
	Lines[2].sp.y=Posi->y+GeoResult_Y; 
	Lines[2].sp.z=Posi->z+GeoResult_Z; 
	
	GetMoveLocation(  width, PosiMinY, dist2, Angle->x, Angle->y, Angle->z );
	Lines[2].ep.x=Posi->x+GeoResult_X; 
	Lines[2].ep.y=Posi->y+GeoResult_Y; 
	Lines[2].ep.z=Posi->z+GeoResult_Z;

	GetMoveLocation( -width, PosiMaxY, dist2, Angle->x, Angle->y, Angle->z );
	Lines[3].sp.x=Posi->x+GeoResult_X; 
	Lines[3].sp.y=Posi->y+GeoResult_Y; 
	Lines[3].sp.z=Posi->z+GeoResult_Z; 
	
	GetMoveLocation(  width, PosiMaxY, dist2, Angle->x, Angle->y, Angle->z );
	Lines[3].ep.x=Posi->x+GeoResult_X; 
	Lines[3].ep.y=Posi->y+GeoResult_Y; 
	Lines[3].ep.z=Posi->z+GeoResult_Z;

	return 4;
}





//X이동할 위치를 X 라인으로 찾는다
static int smMakeXLine( POINT3D *Posi , POINT3D *Angle , int dist , int ObjWidth , int ObjHeight, smLINE3D *Lines , POINT3D *ep )
{
	int width;

	int dist2 = dist+fONE*12;
	int PosiMinY = fONE*15;
	int PosiMaxY = ObjHeight-(ObjHeight>>2);
	int left,right,top,bottom;

	width = ObjWidth>>2;

	GetMoveLocation( 0, 0, dist, Angle->x, Angle->y, Angle->z );
	ep->x = Posi->x+GeoResult_X;
	ep->y = Posi->y+GeoResult_Y;
	ep->z = Posi->z+GeoResult_Z;

	left = -width;
	right = width;
	top  = -width;
	bottom = width;

	GetMoveLocation( 0, PosiMinY, 0, Angle->x, Angle->y, Angle->z );
	Lines[0].sp.x=Posi->x+GeoResult_X; 
	Lines[0].sp.y=Posi->y+GeoResult_Y; 
	Lines[0].sp.z=Posi->z+GeoResult_Z; 
	
	GetMoveLocation( 0, PosiMinY, dist2, Angle->x, Angle->y, Angle->z );
	Lines[0].ep.x=Posi->x+GeoResult_X; 
	Lines[0].ep.y=Posi->y+GeoResult_Y; 
	Lines[0].ep.z=Posi->z+GeoResult_Z;

	GetMoveLocation( 0, PosiMaxY, 0, Angle->x, Angle->y, Angle->z );
	Lines[1].sp.x=Posi->x+GeoResult_X; 
	Lines[1].sp.y=Posi->y+GeoResult_Y; 
	Lines[1].sp.z=Posi->z+GeoResult_Z; 
	
	GetMoveLocation( 0, PosiMaxY, dist2, Angle->x, Angle->y, Angle->z );
	Lines[1].ep.x=Posi->x+GeoResult_X; 
	Lines[1].ep.y=Posi->y+GeoResult_Y; 
	Lines[1].ep.z=Posi->z+GeoResult_Z;




	GetMoveLocation( -width, PosiMinY, -width, Angle->x, Angle->y, Angle->z );
	Lines[2].sp.x=ep->x+GeoResult_X; 
	Lines[2].sp.y=ep->y+GeoResult_Y; 
	Lines[2].sp.z=ep->z+GeoResult_Z; 
	
	GetMoveLocation(  width, PosiMinY, width, Angle->x, Angle->y, Angle->z );
	Lines[2].ep.x=ep->x+GeoResult_X; 
	Lines[2].ep.y=ep->y+GeoResult_Y; 
	Lines[2].ep.z=ep->z+GeoResult_Z;

	GetMoveLocation( -width, PosiMaxY, width, Angle->x, Angle->y, Angle->z );
	Lines[3].sp.x=ep->x+GeoResult_X; 
	Lines[3].sp.y=ep->y+GeoResult_Y; 
	Lines[3].sp.z=ep->z+GeoResult_Z; 
	
	GetMoveLocation(  width, PosiMaxY, -width, Angle->x, Angle->y, Angle->z );
	Lines[3].ep.x=ep->x+GeoResult_X; 
	Lines[3].ep.y=ep->y+GeoResult_Y; 
	Lines[3].ep.z=ep->z+GeoResult_Z;




	return 6;
}

class smCHAR;
//다른 캐릭터와의 위치 겹치는지 확인
extern smCHAR *CheckOtherPlayPosi( int x, int y, int z );

//이동할 방향과 위치를 검사하여 좌표를 돌려준다
int smSTAGE3D::CheckNextMove( POINT3D *Posi, POINT3D *Angle , POINT3D *MovePosi, int dist , int ObjWidth , int ObjHeight , int CheckOverLap )
{
	int he,height;
//	int num, fnum;

	int cnt;
	smSTAGE_FACE *face;
//	int CalcSum;
	POINT3D ep;

	POINT3D zAngle[3];

	smLINE3D Lines[8];
	//int left,right,top,bottom;

	if ( !Head ) return NULL;

	CheckFace = 0;
	smStage_WaterChk = CLIP_OUT;

	height	= CLIP_OUT;

	zAngle[0].x = Angle->x;
	zAngle[0].y = Angle->y;
	zAngle[0].z = Angle->z;

	zAngle[1].x = Angle->x;
	zAngle[1].y = (Angle->y- 768) & ANGCLIP;
	zAngle[1].z = Angle->z;

	zAngle[2].x = Angle->x;
	zAngle[2].y = (Angle->y+ 768) & ANGCLIP;
	zAngle[2].z = Angle->z;

	int hy;
	int heFace;

	int acnt;
	int cnt2;
	int Sucess = 0;
	int Oly = Posi->y;
	int	WaterHeight;
	int	whe;

	hy = (ObjHeight+fONE*16384);
	int noCeil = IsLLStage( this );

	acnt = MakeAreaFaceList( Posi->x-fONE*64*1 , Posi->z-fONE*64*1 , fONE*64*2 , fONE*64*2 , Posi->y+hy , Posi->y-hy );

	if ( !acnt ) return NULL;

	int ccnt;
	int LineCnt;

	WaterHeight = CLIP_OUT;

	for( ccnt=0;ccnt<3;ccnt++ ) {
	
	  LineCnt = smMakeTLine( Posi , &zAngle[ccnt] , dist , ObjWidth , ObjHeight, Lines , &ep );
//	  LineCnt = smMakeXLine( Posi , &zAngle[ccnt] , dist , ObjWidth , ObjHeight, Lines , &ep );

 	  for( cnt=0;cnt<acnt;cnt++ ) {

		face = smFaceList[cnt];

		if ( smMaterial[ face->Vertex[3] ].MeshState & SMMAT_STAT_CHECK_FACE ) {
				he = IS_CEILING( face ) ? CLIP_OUT : GetPolyHeight( face , ep.x, ep.z );
				if ( he!=CLIP_OUT ) {
					hy = he-ep.y;
					if ( hy< Stage_StepHeight ) {//10*fONE ) {
						if ( height<he ) {
							height = he; 
							heFace = cnt;
						}
					}

					CheckFace = face;
				}
		}
		else {
			//if (smMaterial[ face->Vertex[3] ].Transparency!=0.1) {
			// //기존에 원본. if (smMaterial[ face->Vertex[3] ].Transparency>0.1) {
			//######################################################################################
			//작 성 자 : 오 영 석
			if( smMaterial[face->Vertex[3]].Transparency > 0.1 || smMaterial[face->Vertex[3]].MeshState & sMATS_SCRIPT_ORG_WATER )
			//######################################################################################
			{
				//물 높이 계산
				he = GetPolyHeight( face , ep.x, ep.z );
				if ( WaterHeight<he ) WaterHeight = he;
			}
		}
	  }

	  if ( height!=CLIP_OUT ) {	
		  smStage_WaterChk = WaterHeight;
		  whe = (height+(ObjHeight>>1))+10*fONE;
		  if ( WaterHeight!=CLIP_OUT && WaterHeight>whe &&
			  WaterHeight<whe+5*fONE ) {
			  //물속에 잠김
			  //return FALSE;
			  cnt2 = 0;
		  }
		  else {
			  for( cnt2=0;cnt2<acnt;cnt2++ ) {
				if ( smMaterial[ smFaceList[cnt2]->Vertex[3] ].MeshState & SMMAT_STAT_CHECK_FACE ) {
					if ( GetTriangleImact( smFaceList[cnt2], Lines ,LineCnt )==TRUE ) {
						cnt2=-1;
						break;
					}
				}
			}
		  }

		if ( cnt2>0 ) {
			if ( CheckOverLap ) {
				if ( ccnt>0 && CheckOtherPlayPosi( ep.x , height, ep.z )==NULL ) {
					MovePosi->x = ep.x;
					MovePosi->z = ep.z;
					MovePosi->y = height;
					Sucess = TRUE;
					return ccnt+1;
				}
			}
			else {
				MovePosi->x = ep.x;
				MovePosi->z = ep.z;
				MovePosi->y = height;
				Sucess = TRUE;
				return ccnt+1;
			}
		}
	  }

	  if ( ccnt==0 ) dist>>=1;
	}

	CheckFace = 0;

	return NULL;
}










//현재 위치에서의 바닥 높이를 구한다
int smSTAGE3D::GetFloorHeight( int x, int y, int z , int ObjHeight )
{
	int he,height;

	int cnt;
	smSTAGE_FACE *face;

	int hy;
	int acnt;

	hy = (ObjHeight+fONE*16384);
	int noCeil = IsLLStage( this );

	acnt = MakeAreaFaceList( x-fONE*64*1 , z-fONE*64*1 , fONE*64*2 , fONE*64*2 , y+hy , y-hy );

	if ( !acnt ) return CLIP_OUT;

	height = CLIP_OUT;

 	  for( cnt=0;cnt<acnt;cnt++ ) {

		face = smFaceList[cnt];

		if ( smMaterial[ face->Vertex[3] ].MeshState & SMMAT_STAT_CHECK_FACE && !IS_CEILING( face ) ) {

				he = GetPolyHeight( face , x, z );
				if ( he!=CLIP_OUT ) {
					hy = he-y;
					if ( hy<10*fONE ) {
						if ( height<he ) {
							height = he; 
						}
					}
				}
		}
	  }

	return height;
}

//현재 위치에서의 바닥 높이를 구한다
int smSTAGE3D::GetFloorHeight2( int x, int y, int z , int ObjHeight )
{
	int he,height;

	int cnt;
	smSTAGE_FACE *face;

	int hy;
	int acnt;

	hy = (ObjHeight+fONE*16384);

	acnt = MakeAreaFaceList( x-fONE*64*1 , z-fONE*64*1 , fONE*64*2 , fONE*64*2 , y+hy , y-hy );

	if ( !acnt ) return CLIP_OUT;

	height = CLIP_OUT;

 	  for( cnt=0;cnt<acnt;cnt++ ) {

		face = smFaceList[cnt];

		if ( smMaterial[ face->Vertex[3] ].MeshState & SMMAT_STAT_CHECK_FACE ) {

				he = GetPolyHeight( face , x, z );
				if ( he!=CLIP_OUT ) {
					hy = he-y;
					if ( hy>10*fONE ) {
						if ( height>he ) {
							height = he; 
						}
					}
				}
		}
	  }

	return height;
}


//현재 높이에 겹치는 폴리곤이 있는 지 확인후 있으면 전체 높이를 구한다
int smSTAGE3D::GetEmptyHeight( int x, int y, int z , int ObjHeight )
{
	int he,height;

	int cnt;
	smSTAGE_FACE *face;

	int hy;
	int acnt;
	int fchk;

	fchk = 0;

	hy = (ObjHeight+fONE*16384);
	int noCeil = IsLLStage( this );

	acnt = MakeAreaFaceList( x-fONE*64*1 , z-fONE*64*1 , fONE*64*2 , fONE*64*2 , y+hy , y-hy );

	if ( !acnt ) return CLIP_OUT;

	height = CLIP_OUT;

 	  for( cnt=0;cnt<acnt;cnt++ ) {

		face = smFaceList[cnt];

		if ( smMaterial[ face->Vertex[3] ].MeshState & SMMAT_STAT_CHECK_FACE && !IS_CEILING( face ) ) {

				he = GetPolyHeight( face , x, z );
				if ( he!=CLIP_OUT ) {
					if ( height<he ) {
						height = he; 
					}
					if ( he<y+ObjHeight && he>y ) 
						fchk++;
				}
		}
	  }

	  if ( fchk==0 ) return NULL;

	return height;
}

//바닥 폴리곤 면에 y==height 와 일치하는지 확인
int smSTAGE3D::CheckFloorFaceHeight( int x, int y, int z , int hSize )
{
	int cnt;
	smSTAGE_FACE *face;

	int	height = 1000000;
	int acnt;
	int he;
	int hy = fONE*16384;
	int noCeil = IsLLStage( this );

	acnt = MakeAreaFaceList( x-fONE*64*1 , z-fONE*64*1 , fONE*64*2 , fONE*64*2 , y+hy , y-hy );

	if ( !acnt ) return CLIP_OUT;

	for( cnt=0;cnt<acnt;cnt++ ) {
		face = smFaceList[cnt];
		if ( smMaterial[ face->Vertex[3] ].MeshState & SMMAT_STAT_CHECK_FACE && !IS_CEILING( face ) ) {
			he = abs(GetPolyHeight( face , x, z )-y);
			if ( he<height ) height = he;
			if ( he<=hSize ) return 0;
		}
	}

    if ( height==1000000 ) height = CLIP_OUT;

	return height;
}



//지정된 방향의 거리를 잇는 선분에 폴리건이 충돌하는지 확인 
int smSTAGE3D::CheckVecImpact( POINT3D *Posi, POINT3D *Angle , int dist )
{

	smLINE3D sLine[1];

	if ( !Head ) return 0;

	int hy;
	int acnt;
	int cnt2;

	hy = (fONE*64);

	acnt = MakeAreaFaceList( Posi->x-fONE*64*1 , Posi->z-fONE*64*1 , fONE*64*2 , fONE*64*2 , Posi->y+hy , Posi->y-hy );

	if ( !acnt ) return TRUE;

	memcpy( &sLine[0].sp , Posi  , sizeof( POINT3D ) );
	GetMoveLocation( 0, 0, dist, Angle->x, Angle->y, Angle->z );

	sLine[0].ep.x = Posi->x+GeoResult_X;
	sLine[0].ep.y = Posi->y+GeoResult_Y;
	sLine[0].ep.z = Posi->z+GeoResult_Z;

	for( cnt2=0;cnt2<acnt;cnt2++ ) {
		if ( smMaterial[ smFaceList[cnt2]->Vertex[3] ].MeshState & SMMAT_STAT_CHECK_FACE ) {
			if ( GetTriangleImact( smFaceList[cnt2], sLine ,1 )==TRUE ) {
		
				Posi->x = sLine[0].ep.x;
				Posi->y = sLine[0].ep.y;
				Posi->z = sLine[0].ep.z;

				return FALSE;
			}
		}
	}

	Posi->x = sLine[0].ep.x;
	Posi->y = sLine[0].ep.y;
	Posi->z = sLine[0].ep.z;

	return TRUE;
}

//지정된 방향의 거리를 잇는 선분에 폴리건이 충돌하는지 확인 
int smSTAGE3D::CheckVecImpact2( int sx,int sy,int sz, int ex,int ey,int ez )
{
	smLINE3D sLine[1];

	if ( !Head ) return 0;

	int hy;
	int acnt;
	int cnt2;

	hy = (fONE*128);

	acnt = MakeAreaFaceList( sx-fONE*64*1 , sz-fONE*64*1 , fONE*64*2 , fONE*64*2 , sy+hy , sy-hy );

	if ( !acnt ) return TRUE;

	sLine[0].sp.x = sx;
	sLine[0].sp.y = sy;
	sLine[0].sp.z = sz;

	sLine[0].ep.x = ex;
	sLine[0].ep.y = ey;
	sLine[0].ep.z = ez;

	for( cnt2=0;cnt2<acnt;cnt2++ ) {
		if ( smMaterial[ smFaceList[cnt2]->Vertex[3] ].MeshState & SMMAT_STAT_CHECK_FACE ) {
			if ( GetTriangleImact( smFaceList[cnt2], sLine ,1 )==TRUE ) {
				return FALSE;
			}
		}
	}

	return TRUE;
}

smSTAGE3D::smSTAGE3D()
{
	// 라이트 벡터
	VectLight.x = fONE;
	VectLight.y = -fONE;
	VectLight.z = fONE/2;

	Bright		= DEFAULT_BRIGHT;
	Contrast	= DEFAULT_CONTRAST;

	Head = FALSE;

	smLight = 0;
	nLight = 0;
	MemMode = 0;


}

smSTAGE3D::~smSTAGE3D()
{
	Close();
}

smSTAGE3D::smSTAGE3D( int nv , int nf )
{
	// 라이트 벡터
	VectLight.x = fONE;
	VectLight.y = -fONE;
	VectLight.z = fONE/2;

	Bright		= DEFAULT_BRIGHT;
	Contrast	= DEFAULT_CONTRAST;

	Head = FALSE;

	smLight = 0;
	nLight = 0;
	MemMode = 0;


	Init( nv, nf );
}


//######################################################################################
//작 성 자 : 오 영 석
void smSTAGE3D::Init(void)
{
	nLight   = 0;
	nTexLink = 0;
	nFace    = 0;
	nVertex  = 0;

	::ZeroMemory( StageArea, sizeof(StageArea) );

	AreaList		= NULL;
	Vertex			= NULL;
	Face			= NULL;
	TexLink			= NULL;
	smLight			= NULL;
	smMaterialGroup = NULL;
	StageObject     = NULL;
	smMaterial      = NULL;
	lpwAreaBuff     = NULL;
}
//######################################################################################


int smSTAGE3D::Init( int nv , int nf )
{
	Vertex	=		new smSTAGE_VERTEX[ nv ]; 
	Face	=		new smSTAGE_FACE[ nf ];
	TexLink =		new smTEXLINK[ nf * 4 ];
	StageObject	=	new smSTAGE_OBJECT;

	nVertex		= 0;
	nFace		= 0;
	nTexLink	= 0;

	nVertColor	= 0;

	SumCount = 0;
	CalcSumCount = 0;

	smMaterialGroup	= 0;
	lpwAreaBuff	= 0;

	StageMapRect.top = 0;
	StageMapRect.bottom = 0;
	StageMapRect.left = 0;
	StageMapRect.right = 0;

	clearStageArea();

	return TRUE;
}

int smSTAGE3D::Close()
{
	Head = 0;
	SetLLStage( this, FALSE );
/*
	int cnt,cnt2;
	int num;
	for( cnt2=MAP_SIZE-1;cnt2>=0;cnt2--) {
		for( cnt=MAP_SIZE-1;cnt>=0;cnt-- ) {
			num = (int)StageArea[ cnt ][ cnt2 ];
			if ( num>0 ) {
				delete StageArea[cnt][cnt2];
			}
		}
	}
*/

/*
MemMode
	smLIGHT3D			*smLight;			//조명 설정
	int	nLight;								//조명 수
*/

	if ( nLight ) delete smLight;

	if ( lpwAreaBuff ) delete lpwAreaBuff;

	if ( nTexLink ) delete	TexLink;
	if ( nFace )	delete	Face;
	if ( nVertex )	delete	Vertex;

	if ( StageObject ) delete StageObject;
	if ( smMaterialGroup ) delete smMaterialGroup;


	return TRUE;
}

//버텍스 좌표 추가
int smSTAGE3D::AddVertex ( int x, int y, int z )
{
	Vertex[nVertex].sum = 0;
	Vertex[nVertex].x = x;
	Vertex[nVertex].y = y;
	Vertex[nVertex].z = z;

	Vertex[nVertex].sDef_Color[ SMC_R ] = 255;
	Vertex[nVertex].sDef_Color[ SMC_G ] = 255;
	Vertex[nVertex].sDef_Color[ SMC_B ] = 255;
	Vertex[nVertex].sDef_Color[ SMC_A ] = 255;

	if ( nVertex==0 ) {
		//맨처음 값으로 초기화
		StageMapRect.top = z;
		StageMapRect.bottom = z;
		StageMapRect.left = x;
		StageMapRect.right = x;
	}
	else {
		//존재 하는 구역크기 설정
		if ( StageMapRect.top>z )		StageMapRect.top = z;
		if ( StageMapRect.bottom<z )	StageMapRect.bottom = z;
		if ( StageMapRect.left>x )		StageMapRect.left = x;
		if ( StageMapRect.right<x )		StageMapRect.right = x;
	}

	nVertex++;

	return (nVertex-1);
}

//페이스 추가
int smSTAGE3D::AddFace ( int a, int b, int c , int matrial )
{
	Face[nFace].sum = 0;
	Face[nFace].Vertex[0] = a;
	Face[nFace].Vertex[1] = b;
	Face[nFace].Vertex[2] = c;
	Face[nFace].Vertex[3] = matrial;

	Face[nFace].lpTexLink = 0;	// 텍스쳐 연결 좌표 

	nFace++;
/*
//디버깅용
	int x,z,sx,sz;

	x = abs( Vertex[a].x - Vertex[b].x );
	if ( x>64*30*fONE ) {
		x = x;
	}
	x = abs( Vertex[b].x - Vertex[c].x );
	if ( x>64*30*fONE ) {
		x = x;
	}
	x = abs( Vertex[c].x - Vertex[a].x );
	if ( x>64*30*fONE ) {
		x = x;
	}

	x = abs( Vertex[a].z - Vertex[b].z );
	if ( x>64*30*fONE ) {
		x = x;
	}
	x = abs( Vertex[b].z - Vertex[c].z );
	if ( x>64*30*fONE ) {
		x = x;
	}
	x = abs( Vertex[c].z - Vertex[a].z );
	if ( x>64*30*fONE ) {
		x = x;
	}

*/
	return nFace-1;
}

//페이스에 메트리얼 입력
int smSTAGE3D::SetFaceMaterial( int FaceNum , int MatNum  )
{
	Face[ FaceNum ].Vertex[3] = MatNum;

	return TRUE;
}


//버텍스에 색 설정
int smSTAGE3D::SetVertexColor ( DWORD NumVertex , BYTE r , BYTE g, BYTE b , BYTE a  )
{

	Vertex[ NumVertex ].sDef_Color[ SMC_R ] = r;
	Vertex[ NumVertex ].sDef_Color[ SMC_G ] = g;
	Vertex[ NumVertex ].sDef_Color[ SMC_B ] = b;
	Vertex[ NumVertex ].sDef_Color[ SMC_A ] = a;

	return TRUE;
}


//텍스쳐 좌표연결을 추가한다 
int smSTAGE3D::AddTexLink( int FaceNum , DWORD *hTex , 
						  smFTPOINT *t1 , smFTPOINT *t2 , smFTPOINT *t3 )
{
	int cnt;
	smTEXLINK	*tl;

	//좌표설정
	TexLink[ nTexLink ].u[0] = t1->u;
	TexLink[ nTexLink ].v[0] = t1->v;
	TexLink[ nTexLink ].u[1] = t2->u;
	TexLink[ nTexLink ].v[1] = t2->v;
	TexLink[ nTexLink ].u[2] = t3->u;
	TexLink[ nTexLink ].v[2] = t3->v;
	TexLink[ nTexLink ].hTexture = hTex;
	TexLink[ nTexLink ].NextTex = 0;

	//지정된 페이스와 연결시킨다
	if ( !Face[FaceNum].lpTexLink ) {
		//최초의 텍스쳐좌표일 경우
		Face[FaceNum].lpTexLink = &TexLink[ nTexLink ];
	}
	else {
		//이미 연결되있는 좌표가 있는경우
		tl = Face[FaceNum].lpTexLink;

		for( cnt=0;cnt<8;cnt++ ) {
			if ( !tl->NextTex ) {
				//마지막으로 연결된 좌표를 찾아 연결
				tl->NextTex = &TexLink[ nTexLink ];
				break;
			}
			else {
				//다음 좌표로 넘김
				tl = tl->NextTex;
			}

		}
	}

	nTexLink++;

	return nTexLink-1;
}

//노말 값을 구하여 버텍스에 쉐이딩 명암을 추가한다
//######################################################################################
//작 성 자 : 오 영 석
int smSTAGE3D::SetVertexShade( int isSetLight )
//######################################################################################
{
	int cnt;
	int cnt2;
	POINT3D	p[3];
	POINT3D pn;
	POINT3D *normal;
	POINT3D pLight;
	int	*NormalCnt;
	int gShade;
	int r,g,b;

	memcpy( &pLight , &VectLight , sizeof( POINT3D ) );

	normal = new POINT3D[nVertex];
	NormalCnt = new int [nVertex];

	// Normal값 초기화
	for( cnt=0; cnt<nVertex ;cnt++) {
		normal[cnt].x = 0;
		normal[cnt].y = 0;
		normal[cnt].z = 0;
		NormalCnt[cnt] = 0;
	}

	// Normal좌표 구함
	for( cnt=0; cnt<nFace; cnt++ ) {
		for(cnt2=0;cnt2<3;cnt2++) {
			p[cnt2].x = Vertex[ Face[cnt].Vertex[cnt2] ].x>>FLOATNS;
			p[cnt2].y = Vertex[ Face[cnt].Vertex[cnt2] ].y>>FLOATNS;
			p[cnt2].z = Vertex[ Face[cnt].Vertex[cnt2] ].z>>FLOATNS;
		}

		SetNormal( &p[0], &p[1], &p[2] , &pn );

		//Face 노말벡터 설정
		Face[cnt].VectNormal[0] = (short)pn.x;
		Face[cnt].VectNormal[1] = (short)pn.y;
		Face[cnt].VectNormal[2] = (short)pn.z;

		for(cnt2=0;cnt2<3;cnt2++) {
			normal[ Face[cnt].Vertex[cnt2] ].x += pn.x;
			normal[ Face[cnt].Vertex[cnt2] ].y += pn.y;
			normal[ Face[cnt].Vertex[cnt2] ].z += pn.z;
			NormalCnt[ Face[cnt].Vertex[cnt2] ] ++;
		}
	}


	// gShade 노말 구한뒤 RGBA로 버텍스에 저장
	for( cnt=0; cnt<nVertex; cnt++ ) {
		if ( NormalCnt[ cnt ]>0 ) {
			normal[ cnt ].x /= NormalCnt[cnt];
			normal[ cnt ].y /= NormalCnt[cnt];
			normal[ cnt ].z /= NormalCnt[cnt];
		}
		pn.x = normal[ cnt ].x;
		pn.y = normal[ cnt ].y;
		pn.z = normal[ cnt ].z;

		//######################################################################################
		//작 성 자 : 오 영 석
		if( isSetLight )
		{
			gShade = ((pn.x * pLight.x) + (pn.y * pLight.y) + (pn.z * pLight.z)) >> FLOATNS;
			gShade /= Contrast;										//CONTRAST
			gShade += Bright;										//BRIGHT

			r = Vertex[ cnt ].sDef_Color[ SMC_R ];
			g = Vertex[ cnt ].sDef_Color[ SMC_G ];
			b = Vertex[ cnt ].sDef_Color[ SMC_B ];

			r = ( r*gShade )>>8;		// %1비율 x 0 ~ 2 까지 
			g = ( g*gShade )>>8;
			b = ( b*gShade )>>8;

			Vertex[ cnt ].sDef_Color[SMC_R] = r;
			Vertex[ cnt ].sDef_Color[SMC_G] = g;
			Vertex[ cnt ].sDef_Color[SMC_B] = b;
			Vertex[ cnt ].sDef_Color[SMC_A] = 255;		//Alpha
		}
		//######################################################################################
	}

	float transp;

	for( cnt=0;cnt<nFace;cnt++) {

		transp = smMaterial[ Face[cnt].Vertex[3] ].Transparency;

		if ( transp>0 ) {
			for( cnt2=0;cnt2<3;cnt2++ ) {
				Vertex[ Face[cnt].Vertex[cnt2] ].sDef_Color[ SMC_A ] = 255-((BYTE)(transp * 255)); 
			}
		}
	}


	delete NormalCnt;
	delete normal;

	return TRUE;
}


//모든 버텍스에 조명값을 추가 한다
int smSTAGE3D::AddVertexLightRound( POINT3D *LightPos , int r, int g, int b, int Range )
{
	int cnt;
	int ddist;
	int dist;
	int dr,dg,db;
	int lx,ly,lz;
	int dRange;
	int x,y,z;
	int eLight;

	dRange = ((Range/256)*72) >>FLOATNS;
	dRange *= dRange;

	lx = LightPos->x;
	ly = LightPos->y;
	lz = LightPos->z;
/*
	r/=8;
	g/=8;
	b/=8;
*/
	for( cnt=0; cnt<nVertex; cnt++ ) {
		x = (lx - Vertex[ cnt ].x)>>FLOATNS;
		y = (ly - Vertex[ cnt ].y)>>FLOATNS;
		z = (lz - Vertex[ cnt ].z)>>FLOATNS;
/*
		if ( abs(x)>Range || abs(y)>Range || abs(z)>Range ) 
			ddist = dRange;
		else
			ddist = x*x+y*y+z*z;
*/
		ddist = x*x+y*y+z*z;

		if ( ddist<dRange ) {
			//조명 범위 안에 있음

			dist = (int)sqrt( ddist );
			eLight = (Range>>FLOATNS)-dist;
			//eLight = dRange-ddist;
			eLight = fONE - ((eLight<<FLOATNS)/dRange);

			dr = (r * eLight)>>FLOATNS;
			dg = (g * eLight)>>FLOATNS;
			db = (b * eLight)>>FLOATNS;

			Vertex[cnt].sDef_Color[SMC_R] += dr;
			Vertex[cnt].sDef_Color[SMC_G] += dg;
			Vertex[cnt].sDef_Color[SMC_B] += db;


			if ( Vertex[cnt].sDef_Color[SMC_R]>360 ) Vertex[cnt].sDef_Color[SMC_R] = 360;
			if ( Vertex[cnt].sDef_Color[SMC_G]>360 ) Vertex[cnt].sDef_Color[SMC_G] = 360;
			if ( Vertex[cnt].sDef_Color[SMC_B]>360 ) Vertex[cnt].sDef_Color[SMC_B] = 360;

/*
			Vertex[cnt].sDef_Color[0] += db;
			Vertex[cnt].sDef_Color[1] += dg;
			Vertex[cnt].sDef_Color[2] += dr;
*/
			/*
			if ( Vertex[cnt].sDef_Color[0]>420 ) Vertex[cnt].sDef_Color[0]=420;
			if ( Vertex[cnt].sDef_Color[1]>420 ) Vertex[cnt].sDef_Color[1]=420;
			if ( Vertex[cnt].sDef_Color[2]>420 ) Vertex[cnt].sDef_Color[2]=420;
			*/
		}
	}

	return TRUE;
}
//동적 조명 초기화 ( 설정 갯수 )
int	smSTAGE3D::InitDynLight( int nl )
{
	nLight = 0;
	smLight = new smLIGHT3D[ nl ];

	return TRUE;
}

//모든 버텍스에 조명값을 추가 한다
int smSTAGE3D::AddDynLight( int type , POINT3D *LightPos , int r, int g, int b, int Range )
{

	smLight[nLight].type = type;
	smLight[nLight].x = LightPos->x;
	smLight[nLight].y = LightPos->y;
	smLight[nLight].z = LightPos->z;
	smLight[nLight].r = r;
	smLight[nLight].g = g;
	smLight[nLight].b = b;
	smLight[nLight].Range = Range;


	nLight++;

	return TRUE;
}


//######################################################################################
//작 성 자 : 오 영 석
int smSTAGE3D::CheckFaceIceFoot( POINT3D *Pos, POINT3D *Angle, int CheckHeight )
{
	int num  = CheckHeight + (fONE*16384);
	int acnt = MakeAreaFaceList( Pos->x - (fONE*64*1), Pos->z - (fONE*64*1),
		                         fONE*64*2, fONE*64*2, Pos->y+num, Pos->y-num );
	if( ! acnt )
		return 0;

	smSTAGE_FACE *face;
	int			  faceNum = 0, faceheight = CLIP_OUT;
	for( int cnt=0; cnt < acnt; cnt++ )
	{
		face = smFaceList[ cnt ];
		num  = smMaterial[ face->Vertex[3] ].MeshState;

		if( (num & SMMAT_STAT_CHECK_FACE) && (num & sMATS_SCRIPT_CHECK_ICE) )
		{
			num = GetPolyHeight( face, Pos->x, Pos->z );
			if( num != CLIP_OUT )
			{
				if( (num - Pos->y) < 10 * fONE )
				{
					if( faceheight < num )
					{
						faceheight = num;
						faceNum    = cnt;
					}
				}
			}
		}
	}

	if( faceNum == 0 )
		return 0;

	face = smFaceList[ faceNum ];
	Angle->x = GetRadian2D( 0, -1024, face->VectNormal[2], face->VectNormal[1] );
	Angle->z = GetRadian2D( 0, -1024, face->VectNormal[0], face->VectNormal[1] );
	Pos->y   = faceheight + (1*fONE);
	return 1;
}
//######################################################################################


/*
MemMode
	smLIGHT3D			*smLight;			//조명 설정
	int	nLight;								//조명 수

struct smLIGHT3D {
	int type;
	int x,y,z;
	int Range;
	BYTE r,g,b;

};


*/


/*
// 버텍스
struct smSTAGE_VERTEX {
	DWORD			sum;				// 최근 연산 번호 
	smRENDVERTEX	*lpRendVertex;		// 렌더링을 위한 버텍스 포인터

	// 소스 버텍스
	int				x,y,z;				// 월드 좌표
	//BYTE			bDef_Color[4];		// 기본 색상 (RGBA)(Color )
	//BYTE			bDef_Specular[4];	// 기본 색상 (RGBA)(Specular )

	short			sDef_Color[4];		// 기본 색상 ( RGBA )

};	// 현재 크기 28 바이트
*/

//임시 페이스 목록을 작성한다
int smSTAGE3D::MakeAreaFaceList( int x,int z, int width, int height , int top , int bottom )
{
	int cnt;
	smSTAGE_FACE *face;
	int CalcSum;
	int wx,wz;
	int lx,lz;
	int num,fnum;

	int cntX , cntZ;
	int sx,sz;
	int y1,y2,y3;

	smFaceListCnt = 0;

	CalcSumCount++;
	CalcSum = CalcSumCount;

	sx = (x>>(FLOATNS+6))&0xFF;
	sz = (z>>(FLOATNS+6))&0xFF;

	wx = sx+(width>>(FLOATNS+6));
	wz = sz+(height>>(FLOATNS+6));

	//######################################################################################
	//작 성 자 : 오 영 석
	//for( cntX=sx; cntX <= wx; cntX++ )
	//{
	//	for( cntZ=sz; cntZ <= wz; cntZ++ )
	for( cntX=sx; cntX < wx; cntX++ )
	{
		for( cntZ=sz; cntZ < wz; cntZ++ )
		{
		//######################################################################################
			lx=cntX&0xFF;
			lz=cntZ&0xFF;

			if ( StageArea[lx][lz] ) {							//영역 
				num = StageArea[lx][lz][0];						//영역에 포함된 페이스 수

				for( cnt=1;cnt<num+1;cnt++ ) {
					fnum = StageArea[lx][lz][cnt];
					face = &Face[ fnum ];
					if ( face->CalcSum!=CalcSum ) {
						face->CalcSum = CalcSum;
						y1 = Vertex[face->Vertex[0]].y;
						y2 = Vertex[face->Vertex[1]].y;
						y3 = Vertex[face->Vertex[2]].y;
						if ( (y1<top && y1>bottom) || (y2<top && y2>bottom) || (y3<top && y3>bottom) ) {
							if ( smFaceListCnt>=SMSFACE_MAX ) return smFaceListCnt;
							smFaceList[ smFaceListCnt ++] = face;
						}
					}
				}
			}
		}
	}

	CalcSumCount++;

	return smFaceListCnt;
}


//페이스에 해당하는 높이를 구한다
int smSTAGE3D::GetPolyHeight( smSTAGE_FACE *face , int x, int z )
{

	smSTAGE_VERTEX		*p[3];
	smSTAGE_VERTEX		*ptop, *pmid , *pbot;

	int cnt;

	int lx , tx , bx;
	int ly , ty , by;
	int   lz , tz , bz;

	int   x1 , x2;
	int   y1 , y2;
	int	  ye,xe;
	int	  yl;

	p[0] = &Vertex[ face->Vertex[0] ];
	p[1] = &Vertex[ face->Vertex[1] ];
	p[2] = &Vertex[ face->Vertex[2] ];

	ptop = p[0];
	pbot = p[1];
	pmid = p[2];
	
	//최상위 포인트
	for(cnt=0;cnt<3;cnt++) {
		if ( p[cnt]->z<ptop->z ) ptop = p[cnt];
	}

	if ( ptop==pbot ) pbot = pmid;

	//최하위 포인트
	for(cnt=0;cnt<3;cnt++) {
		if ( p[cnt]->z>pbot->z && ptop!=p[cnt] ) pbot = p[cnt];
	}

	//중간 포인트
	for(cnt=0;cnt<3;cnt++) {
		if ( ptop!=p[cnt] && pbot!=p[cnt] ) {
			pmid = p[cnt];
			break;
		}
	}

	if ( z<ptop->z || z>pbot->z ) 
		return CLIP_OUT;

	lz = pbot->z - ptop->z;
	tz = pmid->z - ptop->z;
	bz = pbot->z - pmid->z;

	if ( lz!=0 ) lx = ((pbot->x - ptop->x)<<FLOATNS) / lz ;
	else lx = 0;
	if ( tz!=0 ) tx = ((pmid->x - ptop->x)<<FLOATNS) / tz ;
	else tx = 0;
	if ( bz!=0 ) bx = ((pbot->x - pmid->x)<<FLOATNS) / bz ;
	else bx = 0;

	x1 = (( lx * ( z - ptop->z ) )>>FLOATNS) + ptop->x;

	if( z<pmid->z ) { 
		x2 = (( tx * ( z - ptop->z ) )>>FLOATNS) + ptop->x;
	}
	else {
		x2 = (( bx * ( z - pmid->z ) )>>FLOATNS) + pmid->x;
	}


	if ( lz!=0 ) ly = ((pbot->y - ptop->y)<<FLOATNS) / lz ;
	else ly = 0;
	if ( tz!=0 ) ty = ((pmid->y - ptop->y)<<FLOATNS) / tz ;
	else ty = 0;
	if ( bz!=0 ) by = ((pbot->y - pmid->y)<<FLOATNS) / bz ;
	else by = 0;

	y1 = (( ly * ( z - ptop->z ) ) >>FLOATNS) + ptop->y;

	if( z<pmid->z ) { 
		y2 = (( ty * ( z - ptop->z ) )>>FLOATNS) + ptop->y;
	}
	else {
		y2 = (( by * ( z - pmid->z ) )>>FLOATNS) + pmid->y;
	}

	if ( x1>x2 )  { 
		cnt=x1; x1=x2; x2=cnt;  
		cnt=y1; y1=y2; y2=cnt;  
	}

	if ( x<x1 || x>x2 ) 
		return CLIP_OUT;


	xe = x2-x1;
	ye = y2-y1;

	if ( xe!=0 ) yl = (ye<<FLOATNS) / xe;
	else yl = y1;

	return (( yl * (x - x1 ))>>FLOATNS)+y1;
}

//영역에 해당하는 페이스를 검사하여 높이를 구한다
int smSTAGE3D::GetAreaHeight( int ax, int az , int x, int z )
{
	int he,height;
	int num, fnum;

	int cnt;
	smSTAGE_FACE *face;
	int CalcSum;
	int lx,lz;

	lx = ax&0xFF;
	lz = az&0xFF;

	CalcSum = CalcSumCount;
	height	= -200*fONE;
	int noCeil = IsLLStage( this );

	if ( StageArea[lx][lz] ) {							//영역
		num = StageArea[lx][lz][0];						//영역에 포함된 페이스 수
		for( cnt=1;cnt<num+1;cnt++ ) {
			fnum = StageArea[lx][lz][cnt];
			face = &Face[ fnum ];

			if ( face->CalcSum!=CalcSum && smMaterial[ face->Vertex[3] ].MeshState & SMMAT_STAT_CHECK_FACE && !IS_CEILING( face ) ) {
				face->CalcSum = CalcSum;
				he = GetPolyHeight( face , x, z );
				if ( he!=CLIP_OUT && he>height ) height = he;
			}
		}
	}

	return height;
}

//영역에 해당하는 페이스를 검사하여 높이를 구한다 ( 반투명 값도 유효 처리 )
int smSTAGE3D::GetAreaHeight2( int ax, int az , int x, int z )
{
	int he,height;
	int num, fnum;

	int cnt;
	smSTAGE_FACE *face;
	int CalcSum;
	int lx,lz;

	lx = ax&0xFF;
	lz = az&0xFF;

	CalcSum = CalcSumCount;
	height	= -200*fONE;
	int noCeil = IsLLStage( this );

	if ( StageArea[lx][lz] ) {							//영역
		num = StageArea[lx][lz][0];						//영역에 포함된 페이스 수
		for( cnt=1;cnt<num+1;cnt++ ) {
			fnum = StageArea[lx][lz][cnt];
			face = &Face[ fnum ];

			//if ( face->CalcSum!=CalcSum &&
			//	( smMaterial[ face->Vertex[3] ].MeshState & SMMAT_STAT_CHECK_FACE || smMaterial[ face->Vertex[3] ].Transparency!=0 ) ) {
			if ( face->CalcSum!=CalcSum && !( noCeil && face->VectNormal[1]>LL_CEILING_NY ) ) {
				face->CalcSum = CalcSum;
				he = GetPolyHeight( face , x, z );
				if ( he!=CLIP_OUT && he>height ) height = he;
			}
		}
	}

	return height;
}

//페이스에 해당하는 높이를 구한다
int smSTAGE3D::GetHeight( int x, int z )
{
	int lx,lz;
	int height = 0;

	if ( !Head ) return 0;

	lx = x >> (6+FLOATNS);
	lz = z >> (6+FLOATNS);

	height = GetAreaHeight( lx,lz , x, z );

	CalcSumCount ++;

	return height;
}

//페이스에 해당하는 높이를 구한다
int smSTAGE3D::GetHeight2( int x, int z )
{
	int lx,lz;
	int height = 0;

	if ( !Head ) return 0;

	lx = x >> (6+FLOATNS);
	lz = z >> (6+FLOATNS);

	height = GetAreaHeight2( lx,lz , x, z );

	CalcSumCount ++;

	return height;
}

// The ground under the camera, which the camera is kept above. GetHeight takes the highest
// surface, so under an arch, a bridge or in a cave the camera jumped onto the roof. Here the
// lowest roof (a face pointing down) above refY - the player's height - hides everything on
// top of it: the camera keeps to the floor under the arch, and still rises over a hill (no
// roof between it and the player). On every map. The original maps' invisible collision
// meshes are not wound consistently, so there a face of either side counts as ground; on the
// Laxe maps a ceiling never does.
int smSTAGE3D::GetCameraHeight( int x, int z, int refY )
{
	if ( !Head ) return 0;
	int noCeil = IsLLStage( this );

	int lx = ( x >> (6+FLOATNS) ) & 0xFF;
	int lz = ( z >> (6+FLOATNS) ) & 0xFF;
	int height = -200*fONE;
	int roof = 0x7FFFFFFF;
	int cnt, he, num;
	smSTAGE_FACE *face;

	if ( !StageArea[lx][lz] ) return height;
	num = StageArea[lx][lz][0];

	for( cnt=1; cnt<num+1; cnt++ ) {
		face = &Face[ StageArea[lx][lz][cnt] ];
		if ( face->VectNormal[1]>LL_CEILING_NY ) {
			he = GetPolyHeight( face, x, z );
			if ( he!=CLIP_OUT && he>refY && he<roof ) roof = he;
		}
	}
	for( cnt=1; cnt<num+1; cnt++ ) {
		face = &Face[ StageArea[lx][lz][cnt] ];
		if ( !IS_CEILING( face ) && smMaterial[ face->Vertex[3] ].MeshState & SMMAT_STAT_CHECK_FACE ) {
			he = GetPolyHeight( face, x, z );
			if ( he!=CLIP_OUT && he<roof && he>height ) height = he;
		}
	}
	return height;
}





//이동할 위치의 장애물을 검사한다
int smSTAGE3D::CheckSolid( int sx, int sy, int sz , int dx, int dy, int dz )
{

	int num, fnum;

	int cnt;
	smSTAGE_FACE *face;
	int CalcSum;
	int lx,lz;

	POINT3D p1,p2,p3,sp,dp;

	sp.x=sx; sp.y=sy; sp.z=sz;
	dp.x=dx; dp.y=dy; dp.z=dz;


	CalcSum = CalcSumCount;

	lx = dx >> (6+FLOATNS);
	lz = dz >> (6+FLOATNS);
	lx &= 0xFF;
	lz &= 0xFF;

	if ( StageArea[lx][lz] ) {							//영역 
		num = StageArea[lx][lz][0];						//영역에 포함된 페이스 수
		for( cnt=1;cnt<num+1;cnt++ ) {
			fnum = StageArea[lx][lz][cnt];
			face = &Face[ fnum ];

			if ( face->CalcSum!=CalcSum && smMaterial[ face->Vertex[3] ].MeshState & SMMAT_STAT_CHECK_FACE ) {
				face->CalcSum = CalcSum;

				p1.x = Vertex[ face->Vertex[0] ].x;
				p1.y = Vertex[ face->Vertex[0] ].y;
				p1.z = Vertex[ face->Vertex[0] ].z;
				p2.x = Vertex[ face->Vertex[1] ].x;
				p2.y = Vertex[ face->Vertex[1] ].y;
				p2.z = Vertex[ face->Vertex[1] ].z;
				p3.x = Vertex[ face->Vertex[2] ].x;
				p3.y = Vertex[ face->Vertex[2] ].y;
				p3.z = Vertex[ face->Vertex[2] ].z;

				if ( smGetTriangleImact( &p1,&p2,&p3,&sp,&dp )==TRUE ) {
					CalcSumCount ++;
					return TRUE;
				}
			}
		}
	}

	lx = sx >> (6+FLOATNS);
	lz = sz >> (6+FLOATNS);
	lx &= 0xFF;
	lz &= 0xFF;

	if ( StageArea[lx][lz] ) {							//영역 
		num = StageArea[lx][lz][0];						//영역에 포함된 페이스 수
		for( cnt=1;cnt<num+1;cnt++ ) {
			fnum = StageArea[lx][lz][cnt];
			face = &Face[ fnum ];

			if ( face->CalcSum!=CalcSum && smMaterial[ face->Vertex[3] ].MeshState & SMMAT_STAT_CHECK_FACE ) {
				face->CalcSum = CalcSum;

				p1.x = Vertex[ face->Vertex[0] ].x;
				p1.y = Vertex[ face->Vertex[0] ].y;
				p1.z = Vertex[ face->Vertex[0] ].z;
				p2.x = Vertex[ face->Vertex[1] ].x;
				p2.y = Vertex[ face->Vertex[1] ].y;
				p2.z = Vertex[ face->Vertex[1] ].z;
				p3.x = Vertex[ face->Vertex[2] ].x;
				p3.y = Vertex[ face->Vertex[2] ].y;
				p3.z = Vertex[ face->Vertex[2] ].z;

				if ( smGetTriangleImact( &p1,&p2,&p3,&sp,&dp )==TRUE ) {
					CalcSumCount ++;
					return TRUE;
				}
			}
		}
	}


	CalcSumCount ++;

	return FALSE;
}





// StageArea를 0 으로 초기화
void smSTAGE3D::clearStageArea()
{
	int x,y;

	for(y=0;y<MAP_SIZE;y++) {
		for(x=0;x<MAP_SIZE;x++) {
			StageArea[x][y] = 0;
		}
	}

}


// 삼각페이스가 위치한 구역(64x64) 을 구하여 AreaList 에 설정 
int smSTAGE3D::getPolyAreas( POINT3D *ip1 , POINT3D *ip2, POINT3D *ip3 )
{

	POINT3D		p1, p2 , p3;
	POINT3D		*p[3];

	int cnt;

	int left , right , top , bottom;
	int cntX,cntY;

	memcpy( &p1, ip1 , sizeof( POINT3D ) );
	memcpy( &p2, ip2 , sizeof( POINT3D ) );
	memcpy( &p3, ip3 , sizeof( POINT3D ) );

	p[0] = &p1;
	p[1] = &p2;
	p[2] = &p3;


	left = p[0]->x; right = p[0]->x;
	top  = p[0]->z; bottom = p[0]->z;

	for( cnt=1; cnt<3; cnt++ ) {
		if ( p[cnt]->x < left )		left = p[cnt]->x;
		if ( p[cnt]->x > right )	right = p[cnt]->x;
		if ( p[cnt]->z < top )		top = p[cnt]->z;
		if ( p[cnt]->z > bottom )	bottom = p[cnt]->z;
	}

	left >>=6; right >>=6; 
	top >>=6; bottom>>=6;
	right++; bottom++;
	AreaListCnt = 0;

	for( cntX=left; cntX<right; cntX++ ) {
		for( cntY=top; cntY<bottom; cntY++ ) {
			AreaList[ AreaListCnt ].x = cntX & 0xFF ;		//
			AreaList[ AreaListCnt ].y = cntY & 0xFF ;		//
			AreaListCnt ++;
		}
	}


	return TRUE;

}

//각 폴리곤이 위치한 영역 정보를 만들어 저장한다
int smSTAGE3D::SetupPolyAreas()
{
	POINT3D p[3];
	int cnt,cnt2;
	int num;

	// 구역 배열 영역의 모든 값을 0 으로 초기화
	clearStageArea();


	AreaList = new POINT [ 4096 ];
	// 모든 Face를 검사하여 차지하는 공간 구역을 확인하여 구역 배열 영역에 할당될 공간을 구한다
	for( cnt=0;cnt<nFace;cnt++ ) {
		for(cnt2=0;cnt2<3;cnt2++) {
			p[cnt2].x = Vertex[ Face[cnt].Vertex[cnt2] ].x>>FLOATNS;
			p[cnt2].y = Vertex[ Face[cnt].Vertex[cnt2] ].y>>FLOATNS;
			p[cnt2].z = Vertex[ Face[cnt].Vertex[cnt2] ].z>>FLOATNS;
		}

		getPolyAreas( &p[0] , &p[1], &p[2] );

		//일단 StageArea에 저장될 페이스 수를 저장
		if ( AreaListCnt>0 ) {
			for( cnt2=0;cnt2<AreaListCnt;cnt2++ ) {
				StageArea[ AreaList[cnt2].x ][ AreaList[cnt2].y]++;
			}
		}
	}
	delete AreaList;

//	lpwAreaBuff	= 0;
	int wbCnt;

	wbCnt = 0;

	// 구역 영역에 필요한 공간 확보
	for( cnt2=0;cnt2<MAP_SIZE;cnt2++) {
		for( cnt=0;cnt<MAP_SIZE;cnt++ ) {
			num = (int)StageArea[ cnt ][ cnt2 ];		//계산된 페이스 수판큼 버퍼를 잡음
			if ( num>0 ) {
				wbCnt += num+1;
			}
		}
	}

	wAreaSize = wbCnt;
	lpwAreaBuff = new smAREA_INDEX[ wbCnt ];

	wbCnt = 0;

	// 구역 영역에 필요한 공간 확보
	for( cnt2=0;cnt2<MAP_SIZE;cnt2++) {
		for( cnt=0;cnt<MAP_SIZE;cnt++ ) {
			num = (int)StageArea[ cnt ][ cnt2 ];		//계산된 페이스 수판큼 버퍼를 잡음
			if ( num>0 ) {
				StageArea[cnt][cnt2] = &lpwAreaBuff[wbCnt];
				StageArea[cnt][cnt2][0] = 0;
				wbCnt += num+1;
			}
		}
	}


/*
	// 구역 영역에 필요한 공간 확보
	for( cnt2=0;cnt2<MAP_SIZE;cnt2++) {
		for( cnt=0;cnt<MAP_SIZE;cnt++ ) {
			num = (int)StageArea[ cnt ][ cnt2 ];		//계산된 페이스 수판큼 버퍼를 잡음
			if ( num>0 ) {
				num/=sizeof( WORD );
				StageArea[cnt][cnt2] = new smAREA_INDEX[ num+1 ];
				if ( StageArea[cnt][cnt2] )
					StageArea[cnt][cnt2][0] = 0;					// 배열의[0]은 포함하는 폴리곤 갯수
				else
					StageArea[cnt][cnt2] = 0;					// 배열의[0]은 포함하는 폴리곤 갯수
			}
		}
	}
*/
	AreaList = new POINT [ 4096 ];

	// 다시 Face를 검사하고 확보된 영역에 값을 설정
	for( cnt=0;cnt<nFace;cnt++ ) {
		for(cnt2=0;cnt2<3;cnt2++) {
			p[cnt2].x = Vertex[ Face[cnt].Vertex[cnt2] ].x>>FLOATNS;
			p[cnt2].y = Vertex[ Face[cnt].Vertex[cnt2] ].y>>FLOATNS;
			p[cnt2].z = Vertex[ Face[cnt].Vertex[cnt2] ].z>>FLOATNS;
		}

		getPolyAreas( &p[0] , &p[1], &p[2] );

		if ( AreaListCnt>0 ) {
			for( cnt2=0;cnt2<AreaListCnt;cnt2++ ) {
				StageArea[ AreaList[cnt2].x ][ AreaList[cnt2].y ][0]++;
				num = StageArea[ AreaList[cnt2].x ][ AreaList[cnt2].y ][0];
				StageArea[ AreaList[cnt2].x ][ AreaList[cnt2].y ][ num ] = cnt;
			}
		}
	}
	delete AreaList;

	return TRUE;

}

// The area grid is 256 cells of 64 units and wraps every 16384 world units, so on a
// map longer than that (Ancient Weapon) a cell near the camera also lists faces from
// the far end of the map. Those faces, drawn from that far away, blacked out the screen.
// A face whose corners are all over half the grid away on one axis is such a copy:
// no draw distance reaches it (the longest is 110 cells, 7040 units).
#define STAGE_WRAP_HALF		(8192*fONE)

static BOOL IsWrappedFace( smSTAGE_VERTEX *Vertex, smSTAGE_FACE *face, int cx, int cz )
{
	int farX = 0, farZ = 0;
	for( int i=0; i<3; i++ ) {
		smSTAGE_VERTEX *sv = &Vertex[ face->Vertex[i] ];
		if ( abs( sv->x-cx )>STAGE_WRAP_HALF ) farX++;
		if ( abs( sv->z-cz )>STAGE_WRAP_HALF ) farZ++;
	}
	return farX==3 || farZ==3;
}

// 렌더링을 위한 연산과 정렬
int smSTAGE3D::RenderGeom()
{
	int cnt;
	int x1,x2;
	int t;
	int h,w;

	int num;
	int fnum;

	smSTAGE_FACE *face;
	int clipW,clipH;
	smRENDFACE *rendface;

	int k=0;


	if ( smMaterialGroup ) 
		smRender.SetMaterialGroup( smMaterialGroup );

	//렌더링용 임시 버퍼 초기화 ( 버텍스 포인터 알려줌 )
	smRender.InitStageMesh ( Vertex , SumCount );

	// Cells nearest the camera first, in square rings around the camera's cell. The render
	// buffers have a limit; on the dense Laxe Lore maps with a long draw distance it is
	// reached, and the faces left out must be the far ones. Row by row from the top, the
	// ground at the player's feet was left out (Wind Forest Village: the ground cut out and
	// the screen behind it smeared); row by row outward from the camera, a whole row 40 cells
	// long went in before the rows beside the camera (Laxe dungeons: floor near the camera
	// missing).
	int camH = CameraZ >> ShiftMAPCELL_DIV;
	int camW = CameraX >> ShiftMAPCELL_DIV;
	int ringMax = 0;
	for( h=MapPosiTop; h<MapPosiBot; h++ ) {
		x1 = MapPosiLeft[ h&0xFF ];
		x2 = MapPosiRight[ h&0xFF ];
		if ( x1>x2 ) { t=x1; x1=x2; x2=t; }
		if ( x1>=x2 ) continue;
		int d = abs( h-camH );
		if ( abs( x1-camW )>d ) d = abs( x1-camW );
		if ( abs( x2-1-camW )>d ) d = abs( x2-1-camW );
		if ( d>ringMax ) ringMax = d;
	}

	for( int ring=0; ring<=ringMax; ring++ ) {
		for( h=camH-ring; h<=camH+ring; h++ ) {
			if ( h<MapPosiTop || h>=MapPosiBot ) continue;

			x1 = MapPosiLeft[ h&0xFF ];
			x2 = MapPosiRight[ h&0xFF ];
			if ( x1>x2 ) { 	t=x1; x1=x2 ; x2=t; }  // x1<->x2 바꿈
			if ( x1>=x2 ) continue;
			clipH = h&0xFF;

			// the ring's top and bottom rows are whole; the rows between only have its two ends
			int edgeRow = ( h==camH-ring || h==camH+ring );
			int step = ( edgeRow || ring==0 ) ? 1 : 2*ring;

			for( w=camW-ring; w<=camW+ring; w+=step ) {
				if ( w<x1 || w>=x2 ) continue;

				clipW = w&0xFF;
				if ( StageArea[clipW][clipH] ) {					//렌더링 될 영역
					num = StageArea[clipW][clipH][0];				//영역에 포함된 페이스 수

					for( cnt=1;cnt<num+1;cnt++ ) {
						fnum = StageArea[clipW][clipH][cnt];
						face = &Face[ fnum ];
						if ( face->sum != SumCount && !IsWrappedFace( Vertex, face, CameraX<<FLOATNS, CameraZ<<FLOATNS ) ) {
							rendface = smRender.AddStageFace( face );			// 렌더링 페이스로 추가
						}
						k++;
					}
				}
			}
		}
	}

	smRender.ClipRendFace();				// 전체 렌더링 페이스를 클리핑
	smRender.GeomVertex2D();				// 버텍스를 2D좌표로 변환  

	return TRUE;

}

#define STAGE_RECT_LIMIT		(30*64*fONE)
#define STAGE_RECT_LIMIT2		(240*64*fONE)

int smSTAGE3D::DrawStage(int x , int y, int z, int angX, int angY, int angZ , smEMATRIX *eRotMatrix )
{

	if ( !Head ) return 0;

	SumCount++;

	//그릴수 있는 지역을 벗어난 경우 출력 하지 않음
	if ( z<(StageMapRect.top-STAGE_RECT_LIMIT) ) return FALSE;
	if ( z>(StageMapRect.bottom+STAGE_RECT_LIMIT) ) return FALSE;
	if ( x<(StageMapRect.left-STAGE_RECT_LIMIT) ) return FALSE;
	if ( x>(StageMapRect.right+STAGE_RECT_LIMIT) ) return FALSE;


	CameraX = x>>FLOATNS;
	CameraY = y>>FLOATNS;
	CameraZ = z>>FLOATNS;

	CameraY = StageCameraHeight( this, y );

	CameraAngX = GetRadian( angX );
	CameraAngY = GetRadian( angY );
	CameraAngZ = GetRadian( angZ );

	//######################################################################################
	//작 성 자 : 오 영 석
	if( CameraAngX > ANGLE_90 )
		CameraAngX = ANGLE_360-CameraAngX;
	//######################################################################################

	SetViewLength();
	SetViewRadian();

	if ( MakeMapTable() ) {

		if ( eRotMatrix ) 
			smRender.SetCameraPosi( x, y, z, eRotMatrix );
		else
			smRender.SetCameraPosi( x, y, z, angX, angY, angZ );

		CameraAngX = GetRadian( angX );
		CameraAngY = GetRadian( angY );
		CameraAngZ = GetRadian( angZ );

/*
		int cnt,dx,dy,dz,dist;

		for(cnt=0;cnt<nLight;cnt++) {

			dx = (x-smLight[cnt].x)>>FLOATNS;
			dy = (y-smLight[cnt].y)>>FLOATNS;
			dz = (z-smLight[cnt].z)>>FLOATNS;
			dist = dx*dx+dy*dy+dz*dz;

			if ( dist<0x300000 ) {
				smRender.AddDynamicLight( smLight[cnt].x,smLight[cnt].y,smLight[cnt].z,
					smLight[cnt].r,smLight[cnt].g,smLight[cnt].b, 0 , smLight[cnt].Range );

			}
		}
*/

		RenderGeom();
		// smRender D3D렌더링
#ifdef PT_GFX_GL
		PtGfx_ShadowSkipCapture( TRUE );				// the mesh casts from smStage_ShadowMesh
#endif
		smRender.RenderD3D();
#ifdef PT_GFX_GL
		PtGfx_ShadowSkipCapture( FALSE );
#endif

		StageObject->Draw( x, y, z, angX, angY, angZ );
	}
	return FALSE;
}



int smSTAGE3D::DrawStage2(int x , int y, int z, int angX, int angY, int angZ , smEMATRIX *eRotMatrix )
{

	if ( !Head ) return 0;

	SumCount++;

	//그릴수 있는 지역을 벗어난 경우 출력 하지 않음
	if ( z<(StageMapRect.top-STAGE_RECT_LIMIT) ) return FALSE;
	if ( z>(StageMapRect.bottom+STAGE_RECT_LIMIT) ) return FALSE;
	if ( x<(StageMapRect.left-STAGE_RECT_LIMIT) ) return FALSE;
	if ( x>(StageMapRect.right+STAGE_RECT_LIMIT) ) return FALSE;

	// Only on a map shorter than STAGE_RECT_LIMIT2 (240 cells) on that axis: on a longer one
	// (Ancient Weapon, 20678 long in z) these lines cut through the map itself and the
	// whole map stopped drawing past them.
	if ( StageMapRect.bottom-StageMapRect.top<STAGE_RECT_LIMIT2 ) {
		if ( z<(StageMapRect.bottom-STAGE_RECT_LIMIT2) )
			return FALSE;
		if ( z>(StageMapRect.top+STAGE_RECT_LIMIT2) )
			return FALSE;
	}
	if ( StageMapRect.right-StageMapRect.left<STAGE_RECT_LIMIT2 ) {
		if ( x<(StageMapRect.right-STAGE_RECT_LIMIT2) )
			return FALSE;
		if ( x>(StageMapRect.left+STAGE_RECT_LIMIT2) )
			return FALSE;
	}



	CameraX = x>>FLOATNS;
	CameraY = y>>FLOATNS;
	CameraZ = z>>FLOATNS;

	CameraY = StageCameraHeight( this, y );

	CameraAngX = GetRadian( angX );
	CameraAngY = GetRadian( angY );
	CameraAngZ = GetRadian( angZ );

	//######################################################################################
	//작 성 자 : 오 영 석
	if( CameraAngX > ANGLE_90 )
		CameraAngX = ANGLE_360-CameraAngX;
	//######################################################################################

	SetViewLength();
	SetViewRadian();

	if ( MakeMapTable() ) {

		if ( eRotMatrix ) 
			smRender.SetCameraPosi( x, y, z, eRotMatrix );
		else
			smRender.SetCameraPosi( x, y, z, angX, angY, angZ );

		CameraAngX = GetRadian( angX );
		CameraAngY = GetRadian( angY );
		CameraAngZ = GetRadian( angZ );


		RenderGeom();
		// smRender D3D렌더링
#ifdef PT_GFX_GL
		PtGfx_ShadowSkipCapture( TRUE );				// the mesh casts from smStage_ShadowMesh
#endif
		smRender.RenderD3D();
#ifdef PT_GFX_GL
		PtGfx_ShadowSkipCapture( FALSE );
#endif

		return TRUE;
	}
	return FALSE;
}



//######################################################################################
//작 성 자 : 오 영 석
int smSTAGE3D::DrawOpeningStage(int x, int y, int z, int angX, int angY, int angZ, int FrameStep )
{
	if ( !Head ) return 0;

	SumCount++;

	//그릴수 있는 지역을 벗어난 경우 출력 하지 않음
	if ( z<(StageMapRect.top-STAGE_RECT_LIMIT) ) return FALSE;
	if ( z>(StageMapRect.bottom+STAGE_RECT_LIMIT) ) return FALSE;
	if ( x<(StageMapRect.left-STAGE_RECT_LIMIT) ) return FALSE;
	if ( x>(StageMapRect.right+STAGE_RECT_LIMIT) ) return FALSE;


	CameraX = x>>FLOATNS;
	CameraY = y>>FLOATNS;
	CameraZ = z>>FLOATNS;

	CameraY = StageCameraHeight( this, y );

	CameraAngX = GetRadian( angX );
	CameraAngY = GetRadian( angY );
	CameraAngZ = GetRadian( angZ );

	if( CameraAngX > ANGLE_90 )
		CameraAngX = ANGLE_360-CameraAngX;

	SetViewLength();
	SetViewRadian();

	if ( MakeMapTable() ) {

		smRender.SetCameraPosi( x, y, z, angX, angY, angZ );

		CameraAngX = GetRadian( angX );
		CameraAngY = GetRadian( angY );
		CameraAngZ = GetRadian( angZ );

		RenderGeom();
		// smRender D3D렌더링
#ifdef PT_GFX_GL
		PtGfx_ShadowSkipCapture( TRUE );				// the mesh casts from smStage_ShadowMesh
#endif
		smRender.RenderD3D();
#ifdef PT_GFX_GL
		PtGfx_ShadowSkipCapture( FALSE );
#endif

		StageObject->DrawOpening( x, y, z, angX, angY, angZ, FrameStep );
	}

	return FALSE;
}
//######################################################################################

#ifdef PT_GFX_GL
// Real-time shadows: this map's mesh in world units, uploaded once for the shadow
// map (ptgfx_shadow.cpp), so the map casts from where the player is rather than
// from what the camera sees. Only what the engine draws as solid (depth written:
// Transparency <= 0.2, not a glow/shadow blend) or cut-out; sorted into square
// tiles and materials so a frame draws only the tiles near the player.
#define SHADOWMESH_TILE		1024			// tile size, world units

struct smShadowFaceKey { DWORD Key; int Face; };
static int CompareShadowFaceKey( const void *a, const void *b )
{
	DWORD ka = ((const smShadowFaceKey *)a)->Key, kb = ((const smShadowFaceKey *)b)->Key;
	return ka<kb ? -1 : ka>kb ? 1 : 0;
}

int smStage_ShadowMesh( smSTAGE3D *st, int slot )
{
	if ( !st || !st->Head || !st->Vertex || !st->Face || st->nFace<=0 ) {
		if ( !PtGfx_ShadowHasMesh( slot, NULL, 0 ) ) PtGfx_ShadowSetMesh( slot, NULL, 0, NULL, NULL, 0, NULL, 0 );
		return FALSE;
	}
	if ( PtGfx_ShadowHasMesh( slot, st->Face, st->nFace ) ) return TRUE;

	smMATERIAL *mats = st->smMaterialGroup ? st->smMaterialGroup->smMaterial : st->smMaterial;
	int nMats = st->smMaterialGroup ? (int)st->smMaterialGroup->MaterialCount : 0x10000;

	// map extent (world units) and tile grid
	double minX = 1e30, minZ = 1e30, maxX = -1e30, maxZ = -1e30, minY = 1e30, maxY = -1e30;
	for ( int i=0; i<st->nVertex; i++ ) {
		double x = (double)st->Vertex[i].x/fONE, y = (double)st->Vertex[i].y/fONE, z = (double)st->Vertex[i].z/fONE;
		if ( x<minX ) minX = x; if ( x>maxX ) maxX = x;
		if ( y<minY ) minY = y; if ( y>maxY ) maxY = y;
		if ( z<minZ ) minZ = z; if ( z>maxZ ) maxZ = z;
	}
	double origin[3] = { (minX+maxX)/2, (minY+maxY)/2, (minZ+maxZ)/2 };
	int tilesX = (int)((maxX-minX)/SHADOWMESH_TILE)+1, tilesZ = (int)((maxZ-minZ)/SHADOWMESH_TILE)+1;
	if ( tilesX>255 ) tilesX = 255;
	if ( tilesZ>255 ) tilesZ = 255;

	// faces that cast, keyed by tile then material
	smShadowFaceKey *keys = (smShadowFaceKey *)malloc( sizeof(smShadowFaceKey)*st->nFace );
	if ( !keys ) return FALSE;
	int nKeys = 0;
	for ( int f=0; f<st->nFace; f++ ) {
		smSTAGE_FACE &face = st->Face[f];
		int m = face.Vertex[3];
		if ( !mats || m>=nMats ) continue;
		smMATERIAL &mat = mats[m];
		if ( !mat.TextureCounter && !mat.AnimTexCounter ) continue;			// never drawn (collision only)
		if ( mat.Transparency>0.2f ) continue;								// see-through: no depth written
		if ( mat.BlendType!=SMMAT_BLEND_NONE && mat.BlendType!=SMMAT_BLEND_ALPHA ) continue;	// glows, shadows
		if ( face.Vertex[0]>=st->nVertex || face.Vertex[1]>=st->nVertex || face.Vertex[2]>=st->nVertex ) continue;
		smSTAGE_VERTEX &v0 = st->Vertex[face.Vertex[0]], &v1 = st->Vertex[face.Vertex[1]], &v2 = st->Vertex[face.Vertex[2]];
		double cx = (double)(v0.x+v1.x+v2.x)/(3*fONE), cz = (double)(v0.z+v1.z+v2.z)/(3*fONE);
		int tx = (int)((cx-minX)/SHADOWMESH_TILE), tz = (int)((cz-minZ)/SHADOWMESH_TILE);
		if ( tx<0 ) tx = 0; if ( tx>=tilesX ) tx = tilesX-1;
		if ( tz<0 ) tz = 0; if ( tz>=tilesZ ) tz = tilesZ-1;
		keys[nKeys].Key = ((DWORD)(tz*tilesX+tx)<<16) | (DWORD)(m & 0xFFFF);
		keys[nKeys].Face = f;
		nKeys++;
	}
	qsort( keys, nKeys, sizeof(smShadowFaceKey), CompareShadowFaceKey );

	float *verts = (float *)malloc( sizeof(float)*5*3*(nKeys ? nKeys : 1) );
	PtShadowMeshBatch *batches = (PtShadowMeshBatch *)malloc( sizeof(PtShadowMeshBatch)*(nKeys ? nKeys : 1) );
	if ( !verts || !batches ) { free( keys ); free( verts ); free( batches ); return FALSE; }
	int nVerts = 0, nBatches = 0;
	for ( int k=0; k<nKeys; k++ ) {
		smSTAGE_FACE &face = st->Face[keys[k].Face];
		if ( !nBatches || keys[k].Key!=keys[k-1].Key ) {
			smMATERIAL &mat = mats[face.Vertex[3]];
			smTEXTUREHANDLE *th = mat.TextureCounter ? mat.smTexture[0] : mat.smAnimTexture[0];
			PtShadowMeshBatch &b = batches[nBatches++];
			b.First = nVerts;
			b.Count = 0;
			b.ppTex = th ? &th->lpD3DTexture : NULL;
			b.MinX = b.MinZ = 1e30f;
			b.MaxX = b.MaxZ = -1e30f;
		}
		PtShadowMeshBatch &b = batches[nBatches-1];
		for ( int c=0; c<3; c++ ) {
			smSTAGE_VERTEX &v = st->Vertex[face.Vertex[c]];
			float *o = verts + nVerts*5;
			o[0] = (float)((double)v.x/fONE - origin[0]);
			o[1] = (float)((double)v.y/fONE - origin[1]);
			o[2] = (float)((double)v.z/fONE - origin[2]);
			o[3] = face.lpTexLink ? face.lpTexLink->u[c] : 0;
			o[4] = face.lpTexLink ? face.lpTexLink->v[c] : 0;
			if ( o[0]<b.MinX ) b.MinX = o[0]; if ( o[0]>b.MaxX ) b.MaxX = o[0];
			if ( o[2]<b.MinZ ) b.MinZ = o[2]; if ( o[2]>b.MaxZ ) b.MaxZ = o[2];
			nVerts++;
		}
		b.Count += 3;
	}
	PtGfx_ShadowSetMesh( slot, st->Face, st->nFace, origin, verts, nVerts, batches, nBatches );
	free( keys );
	free( verts );
	free( batches );
	return TRUE;
}
#endif


// Ver 0.80 = Ver 0.72 with DWORD face vertex indices (smSTAGE_FACE, 36 bytes a face), for maps
// with more than 65535 vertices. Both are read; SaveFile writes 0.80.
static char *szSMDFileHeader = "SMD Stage data Ver 0.80";
static char *szSMDFileHeader72 = "SMD Stage data Ver 0.72";

//데이타를 파일로 저장
int	smSTAGE3D::SaveFile( char *szFile )
{
#ifdef _WIN64
	return FALSE;	// .smd files hold the 32-bit layout; the 64-bit server only reads them (x64.md)
#endif

	HANDLE	hFile;
	DWORD	dwAcess;
	int		cnt,cnt2,slen;
	int		pFile;
//	int		size;

	smDFILE_HEADER	FileHeader;

	lstrcpy( FileHeader.szHeader , szSMDFileHeader );

	Head = FALSE;

	//헤더 제작
	if ( smMaterialGroup )
		FileHeader.MatCounter = smMaterialGroup->MaterialCount;
	else
		FileHeader.MatCounter = 0;


	//파일 포인터
	pFile  = sizeof( smDFILE_HEADER );// + sizeof( smPAT3D );

	FileHeader.MatFilePoint = pFile;

	//메트리얼 데이타 저장 크기
	if ( smMaterialGroup ) 
		pFile+= smMaterialGroup->GetSaveSize();

	FileHeader.First_ObjInfoPoint = pFile;

	//파일로 저장
	hFile = CreateFile( szFile , GENERIC_WRITE , FILE_SHARE_READ|FILE_SHARE_WRITE, NULL, OPEN_ALWAYS , FILE_ATTRIBUTE_NORMAL , NULL );
	if ( hFile == INVALID_HANDLE_VALUE ) return FALSE;

	//헤더 저장
	WriteFile( hFile , &FileHeader , sizeof( smDFILE_HEADER ) , &dwAcess , NULL );

	//현재 클래스의 데이타 저장
	WriteFile( hFile , &Head	, sizeof( smSTAGE3D )				, &dwAcess , NULL );

	//메트리얼 데이타 저장
	if ( smMaterialGroup ) smMaterialGroup->SaveFile( hFile );

	// 각 메시 데이타를 저장
	WriteFile( hFile , Vertex	, sizeof( smSTAGE_VERTEX )* nVertex	, &dwAcess , NULL );
	WriteFile( hFile , Face		, sizeof( smSTAGE_FACE )* nFace		, &dwAcess , NULL );
	WriteFile( hFile , TexLink	, sizeof( smTEXLINK )	* nTexLink	, &dwAcess , NULL );
	if ( nLight>0 ) 
		WriteFile( hFile , smLight	, sizeof( smLIGHT3D )	* nLight	, &dwAcess , NULL );

	// 구역 영역의 데이타를 저장
	for( cnt2=0;cnt2<MAP_SIZE;cnt2++) {
		for( cnt=0;cnt<MAP_SIZE;cnt++ ) {
			if (StageArea[ cnt ][ cnt2 ]) {
				slen = (StageArea[cnt][cnt2][0]+1) ;
				WriteFile( hFile , &slen , sizeof(int) , &dwAcess , NULL );
				WriteFile( hFile , StageArea[cnt][cnt2]	, slen * sizeof( smAREA_INDEX ), &dwAcess , NULL );
			}
		}
	}

	//핸들 닫구 종료
	CloseHandle( hFile );

	return TRUE;
}

//파일에서 데이타를 로드
int	smSTAGE3D::LoadFile( char *szFile )
{
	HANDLE	hFile;
	DWORD	dwAcess;
	int		cnt,cnt2;
	int		size;
	int		slen;
	int		wbCnt;
	smTEXLINK	*lpOldTexLink;
	int		SubTexLink;

	smDFILE_HEADER	FileHeader;

	hFile = CreateFile( szFile , GENERIC_READ , FILE_SHARE_READ|FILE_SHARE_WRITE, NULL, OPEN_EXISTING , FILE_ATTRIBUTE_NORMAL , NULL );
	// No file (not in the browser's data list either): stop here. Reading on went on with
	// whatever the header buffer held from before - an earlier map's header, then garbage
	// counts and pointers (the Christmas Ricarten on a test site without it: under the
	// ground, then a crash adding the town's props).
	if ( hFile==INVALID_HANDLE_VALUE ) return FALSE;

	//헤더의 내용을 읽어옴
	ZeroMemory( &FileHeader , sizeof( smDFILE_HEADER ) );
	size=ReadFile( hFile , &FileHeader , sizeof( smDFILE_HEADER ) , &dwAcess , NULL );
	if ( !size || dwAcess!=sizeof( smDFILE_HEADER ) ) {
		CloseHandle( hFile );
		return FALSE;
	}

	//헤더가 틀림 ( 버전이 틀리거나.. )
	int isV72 = ( lstrcmp( FileHeader.szHeader , szSMDFileHeader72 )==0 );
	if ( !isV72 && lstrcmp( FileHeader.szHeader , szSMDFileHeader )!=0 ) {
		//핸들 닫구 종료
		CloseHandle( hFile );
		return FALSE;
	}
	SetLLStage( this, IsLLStageFile( szFile ) );		// ceilings are not floors there

	//클래스의 내용을 읽음
#ifdef _WIN64
	{
		// The file holds the 32-bit layout of the class (x64.md, smFile32.h)
		unsigned char *b = new unsigned char[ FILE32_SIZE_smSTAGE3D ];
		ZeroMemory( b, FILE32_SIZE_smSTAGE3D );
		ReadFile( hFile , b , FILE32_SIZE_smSTAGE3D , &dwAcess , NULL );
		Conv32_smSTAGE3D( &Head, b );
		delete [] b;
	}
#else
	ReadFile( hFile , &Head			, sizeof( smSTAGE3D )				, &dwAcess , NULL );
#endif
	lpOldTexLink = TexLink;

	//메트리얼 읽어옴
	if ( FileHeader.MatCounter ) {
		smMaterialGroup = new smMATERIAL_GROUP;
		smMaterialGroup->LoadFile( hFile );
		smMaterial = smMaterialGroup->smMaterial;
	}

	//새로운 메모리 블럭 할당
	Vertex	= new smSTAGE_VERTEX[ nVertex ];
#ifdef _WIN64
	READ_FILE32( hFile , Vertex , nVertex , smSTAGE_VERTEX );
#else
	ReadFile( hFile , Vertex	, sizeof( smSTAGE_VERTEX ) * nVertex	, &dwAcess , NULL );
#endif

	Face	= new smSTAGE_FACE[ nFace ];
	if ( isV72 ) {
		// Old 28-byte faces with WORD vertex indices: read them in chunks and widen.
		smSTAGE_FACE_V72 *old = new smSTAGE_FACE_V72[ 4096 ];
		for( cnt=0; cnt<nFace; cnt+=4096 ) {
			int n = nFace-cnt;
			if ( n>4096 ) n = 4096;
			ReadFile( hFile , old , sizeof( smSTAGE_FACE_V72 ) * n , &dwAcess , NULL );
			for( cnt2=0; cnt2<n; cnt2++ ) {
				smSTAGE_FACE *f = &Face[cnt+cnt2];
				f->sum = old[cnt2].sum;
				f->CalcSum = old[cnt2].CalcSum;
				f->Vertex[0] = old[cnt2].Vertex[0];
				f->Vertex[1] = old[cnt2].Vertex[1];
				f->Vertex[2] = old[cnt2].Vertex[2];
				f->Vertex[3] = old[cnt2].Vertex[3];
				f->lpTexLink = (smTEXLINK *)(size_t)old[cnt2].lpTexLink;
				f->VectNormal[0] = old[cnt2].VectNormal[0];
				f->VectNormal[1] = old[cnt2].VectNormal[1];
				f->VectNormal[2] = old[cnt2].VectNormal[2];
				f->VectNormal[3] = old[cnt2].VectNormal[3];
			}
		}
		delete [] old;
	}
	else
#ifdef _WIN64
		READ_FILE32( hFile , Face , nFace , smSTAGE_FACE );
#else
		ReadFile( hFile , Face		, sizeof( smSTAGE_FACE ) * nFace		, &dwAcess , NULL );
#endif

	TexLink = new smTEXLINK[ nTexLink ];
#ifdef _WIN64
	READ_FILE32( hFile , TexLink , nTexLink , smTEXLINK );
#else
	ReadFile( hFile , TexLink	, sizeof( smTEXLINK ) * nTexLink		, &dwAcess , NULL );
#endif

	if ( nLight>0 ) {
		smLight = new smLIGHT3D[nLight];
		ReadFile( hFile , smLight	, sizeof( smLIGHT3D ) * nLight		, &dwAcess , NULL );
	}


	//텍스쳐 좌표가 어드레스 포인터로 되 있으므로 새로 보정함
	SubTexLink = TexLink-lpOldTexLink;

	for( cnt=0;cnt<nTexLink;cnt++) {
		if ( TexLink[cnt].NextTex ) {
			SubTexLink = FILE32_TEXLINK_INDEX( TexLink[cnt].NextTex, lpOldTexLink );
			TexLink[cnt].NextTex = TexLink + SubTexLink;
		}
	}
	for( cnt=0;cnt<nFace;cnt++) {
		if ( Face[cnt].lpTexLink ) {
			SubTexLink = FILE32_TEXLINK_INDEX( Face[cnt].lpTexLink, lpOldTexLink );
			Face[cnt].lpTexLink = TexLink + SubTexLink;
		}
	}

	StageObject	=	new smSTAGE_OBJECT;

	lpwAreaBuff = new smAREA_INDEX[ wAreaSize ];
	wbCnt = 0;

	// 구역 영역의 데이타를 읽음
	for( cnt2=0;cnt2<MAP_SIZE;cnt2++) {
		for( cnt=0;cnt<MAP_SIZE;cnt++ ) {
			if (StageArea[ cnt ][ cnt2 ]) {
				ReadFile( hFile , &slen	, sizeof(int) , &dwAcess , NULL );
				if ( slen<0 || wbCnt+slen>wAreaSize ) {
					//파일 내용이 버퍼보다 크다: 힙을 망가뜨리지 않도록 중단 (로그 기록)
					FILE *fp = fopen( "bad_stage_files.txt", "at" );
					if ( fp ) {
						fprintf( fp, "%s : area data %d+%d > %d (cell %d,%d, file pos %d, verts %d faces %d texlinks %d lights %d mats %d)\n",
							szFile, wbCnt, slen, wAreaSize, cnt, cnt2, (int)SetFilePointer( hFile, 0, NULL, FILE_CURRENT ),
							nVertex, nFace, nTexLink, nLight, smMaterialGroup ? (int)smMaterialGroup->MaterialCount : -1 );
						fclose( fp );
					}
					ZeroMemory( StageArea, sizeof(StageArea) );
					CloseHandle( hFile );
					return FALSE;
				}
				StageArea[cnt][cnt2] = &lpwAreaBuff[ wbCnt ];
				ReadFile( hFile , StageArea[cnt][cnt2]	, slen*sizeof(smAREA_INDEX) , &dwAcess , NULL );
				wbCnt += slen;
			}
		}
	}

	//핸들 닫구 종료
	CloseHandle( hFile );

	if ( IsLLStage( this ) ) LiftLLDecals( this );		// carpets just above the floor they lie on

	CalcSumCount++;

	return TRUE;
}

