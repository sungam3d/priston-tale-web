// ptgfx_internal.h - classes shared by ptgfx_surface.cpp and ptgfx_device.cpp.
#pragma once

#include "ptgfx.h"
#include "ptgfx_stubs.h"
#include "ptgl.h"
#include "../ptplatform/ptperf.h"		// PTPERF_* (nothing outside the browser build; the Windows build needs the names)

//////////////////////////////////////////////////////////////////////////////
// DirectDraw pixel format (any 16/24/32-bit RGB(A) layout) <-> RGBA8
//////////////////////////////////////////////////////////////////////////////
struct PtFormat {
	DWORD	bpp;				// bits per pixel (16, 24, 32)
	DWORD	mask[4];			// R, G, B, A
	int		shift[4];
	int		bits[4];

	void Set( const DDPIXELFORMAT &pf );
	void SetRGB( DWORD bpp, DWORD r, DWORD g, DWORD b, DWORD a );
	void ToDDPF( DDPIXELFORMAT *pf ) const;

	DWORD	BytesPerPixel() const { return (bpp+7)/8; }
	DWORD	Read( const BYTE *p ) const;
	void	Write( BYTE *p, DWORD raw ) const;
	DWORD	ToRGBA( DWORD raw ) const;		// returns R | G<<8 | B<<16 | A<<24 (GL_RGBA bytes)
	DWORD	FromRGBA( DWORD rgba ) const;
};

// Display format used for the primary/back buffer and for offscreen surfaces
// created without a pixel format (the game assumes 16-bit 565 by default).
extern PtFormat	g_PtDisplayFormat;

// Image quality "Standard" (PtGfx_SetColor16): the game's pixels stay 32-bit and each
// texture is cut down to the original 16-bit colour (R5G6B5, or A4R4G4B4 with alpha) when
// it is uploaded. Changing it bumps g_PtColorGen, so every texture is uploaded again.
extern BOOL		g_PtColor16;
extern DWORD	g_PtColorGen;

class PtSurface;
class PtDevice;
class PtDirectDraw;

//////////////////////////////////////////////////////////////////////////////
// IDirect3DTexture2: a view of a surface (shares its reference count)
//////////////////////////////////////////////////////////////////////////////
class PtTexture : public PtStub_IDirect3DTexture2 {
public:
	PtSurface	*m_pSurface;
	STDMETHODIMP_(HRESULT) QueryInterface( REFIID riid, LPVOID FAR * ppvObj ) override;
	STDMETHODIMP_(ULONG) AddRef() override;
	STDMETHODIMP_(ULONG) Release() override;
	STDMETHODIMP_(HRESULT) GetHandle( LPDIRECT3DDEVICE2, LPD3DTEXTUREHANDLE lpHandle ) override { if ( lpHandle ) *lpHandle = (D3DTEXTUREHANDLE)(size_t)this; return D3D_OK; }
	STDMETHODIMP_(HRESULT) Load( LPDIRECT3DTEXTURE2 ) override { return D3D_OK; }
};

//////////////////////////////////////////////////////////////////////////////
// IDirectDrawSurface4
//////////////////////////////////////////////////////////////////////////////
enum PtSurfaceKind { PTSURF_PLAIN, PTSURF_PRIMARY, PTSURF_BACK, PTSURF_ZBUFFER };

class PtSurface : public PtStub_IDirectDrawSurface4 {
public:
	PtSurface();
	virtual ~PtSurface();

	DDSURFACEDESC2	m_Desc;
	PtFormat		m_Format;
	PtSurfaceKind	m_Kind;
	BYTE			*m_pPixels;				// CPU copy, m_Pitch bytes per row
	LONG			m_Pitch;
	PtSurface		*m_pAttached;			// next mip level / flip-chain back buffer (owned)
	PtTexture		m_Texture;

	DWORD			m_dwLockFlags;			// flags of the current Lock (DDLOCK_READONLY: Unlock changes nothing)
	BOOL			m_bHasSrcKey;
	DDCOLORKEY		m_SrcKey;

	// OpenGL side
	GLuint			m_GLTex;
	BOOL			m_bDirty;				// CPU copy changed: re-upload before use
	BOOL			m_bGPUNewer;			// rendered into on the GPU: CPU copy is stale
	DWORD			m_ColorGen;				// g_PtColorGen of the last upload (Standard/Max image quality)
	BOOL			NeedsUpload() const;	// CPU copy changed, or the image quality since the last upload
	GLuint			m_FBO;					// when used as a render target
	GLuint			m_DepthRB;
	// Render scale (widescreen.md): the size of the GPU-side colour/depth storage. Equal to
	// Width()/Height() for every surface except the screen's back buffer, whose GPU copy can
	// be larger than the size the game thinks it has (Module.ptRenderSize on the web). All
	// game coordinates stay in Width()/Height() units; only the GL side multiplies.
	int				m_PhysW, m_PhysH;

	// GetDC support
	HDC				m_hDC;
	HBITMAP			m_hDIB;
	HGDIOBJ			m_hOldBmp;
	DWORD			*m_pDIBBits;			// 32-bit BGRA top-down

	int		Width() const	{ return (int)m_Desc.dwWidth; }
	int		Height() const	{ return (int)m_Desc.dwHeight; }
	int		PhysW() const	{ return m_PhysW>0 ? m_PhysW : Width(); }
	int		PhysH() const	{ return m_PhysH>0 ? m_PhysH : Height(); }
	float	ScaleX() const	{ return (float)PhysW()/Width(); }
	float	ScaleY() const	{ return (float)PhysH()/Height(); }
	BOOL	IsScaled() const { return PhysW()!=Width() || PhysH()!=Height(); }
	BOOL	IsTextureCap() const { return (m_Desc.ddsCaps.dwCaps & DDSCAPS_TEXTURE)!=0; }

	BOOL	Create( DDSURFACEDESC2 *lpDesc, PtSurfaceKind kind );
	GLuint	GetGLTexture();						// uploads if dirty
	BOOL	MakeRenderTarget();					// FBO for SetRenderTarget
	void	ReadBackFromGPU();					// GPU -> CPU copy
	DWORD	PixelRGBA( int x, int y ) const;
	BOOL	IsKeyed( DWORD raw ) const { return m_bHasSrcKey && raw>=m_SrcKey.dwColorSpaceLowValue && raw<=m_SrcKey.dwColorSpaceHighValue; }

	// IUnknown
	STDMETHODIMP_(HRESULT) QueryInterface( REFIID riid, LPVOID FAR * ppvObj ) override;
	// IDirectDrawSurface4
	STDMETHODIMP_(HRESULT) AddAttachedSurface( LPDIRECTDRAWSURFACE4 ) override;
	STDMETHODIMP_(HRESULT) DeleteAttachedSurface( DWORD, LPDIRECTDRAWSURFACE4 ) override;
	STDMETHODIMP_(HRESULT) GetAttachedSurface( LPDDSCAPS2, LPDIRECTDRAWSURFACE4 FAR * ) override;
	STDMETHODIMP_(HRESULT) Blt( LPRECT, LPDIRECTDRAWSURFACE4, LPRECT, DWORD, LPDDBLTFX ) override;
	STDMETHODIMP_(HRESULT) BltFast( DWORD, DWORD, LPDIRECTDRAWSURFACE4, LPRECT, DWORD ) override;
	STDMETHODIMP_(HRESULT) Flip( LPDIRECTDRAWSURFACE4, DWORD ) override;
	STDMETHODIMP_(HRESULT) GetBltStatus( DWORD ) override { return DD_OK; }
	STDMETHODIMP_(HRESULT) GetFlipStatus( DWORD ) override { return DD_OK; }
	STDMETHODIMP_(HRESULT) GetCaps( LPDDSCAPS2 ) override;
	STDMETHODIMP_(HRESULT) GetColorKey( DWORD, LPDDCOLORKEY ) override;
	STDMETHODIMP_(HRESULT) SetColorKey( DWORD, LPDDCOLORKEY ) override;
	STDMETHODIMP_(HRESULT) GetDC( HDC FAR * ) override;
	STDMETHODIMP_(HRESULT) ReleaseDC( HDC ) override;
	STDMETHODIMP_(HRESULT) GetPixelFormat( LPDDPIXELFORMAT ) override;
	STDMETHODIMP_(HRESULT) GetSurfaceDesc( LPDDSURFACEDESC2 ) override;
	STDMETHODIMP_(HRESULT) IsLost() override { return DD_OK; }
	STDMETHODIMP_(HRESULT) Restore() override { return DD_OK; }
	STDMETHODIMP_(HRESULT) Lock( LPRECT, LPDDSURFACEDESC2, DWORD, HANDLE ) override;
	STDMETHODIMP_(HRESULT) Unlock( LPRECT ) override;
	STDMETHODIMP_(HRESULT) SetClipper( LPDIRECTDRAWCLIPPER ) override { return DD_OK; }
	STDMETHODIMP_(HRESULT) PageLock( DWORD ) override { return DD_OK; }
	STDMETHODIMP_(HRESULT) PageUnlock( DWORD ) override { return DD_OK; }
};

//////////////////////////////////////////////////////////////////////////////
// Shared OpenGL state
//////////////////////////////////////////////////////////////////////////////
struct PtGLState {
	HWND		hWnd;
	BOOL		bContext;
	PtSurface	*pPrimary;
	PtSurface	*pBack;				// game resolution render target
	PtSurface	*pRenderTarget;		// current D3D render target
	PtSurface	*pBound;			// surface whose FBO is bound right now (PtGfx_BindRenderTarget)
	PtDevice	*pDevice;

	// 2D program: textured screen-space quad (blits, text overlay)
	GLuint		Prog2D;
	GLint		u2D_Screen, u2D_Tex, u2D_Keyed, u2D_Opaque, u2D_Sharp, u2D_Box;
	GLuint		VAO, VBO;

	// text overlay for GetDC on the back buffer
	HDC			hOverlayDC;
	HBITMAP		hOverlayDIB;
	HGDIOBJ		hOverlayOld;
	DWORD		*pOverlayBits;		// BGRA top-down, back buffer size
	GLuint		OverlayTex;
	int			OverlayW, OverlayH;

	// Hi-res text layer (widescreen.md): when the back buffer is scaled up, text the game
	// draws on the back buffer's DC is rasterized here at the GPU resolution (same layout,
	// glyphs from a font scaled by HiSX/HiSY) instead of into the game-size overlay, so it
	// stays sharp. Same pixel convention as the overlay (PT_OVERLAY_KEY = empty). Drawn
	// after the overlay in ReleaseDC.
	DWORD		*pHiText;
	int			HiW, HiH;
	float		HiSX, HiSY;
	GLuint		HiTex;
	RECT		HiDirty;			// changed since the last ReleaseDC (empty = nothing)
};
extern PtGLState g_PtGL;

// per-frame counters for diagnostics (logged to ptgfx.log by PtGfx_Present)
struct PtStats { int Draws, Verts, Blits, Fills, Overlays, Uploads, RTSwitches; };
extern PtStats g_PtStats;

// One-frame trace (ptgfx_trace.txt): every draw/clear/blit of frame 300 with its
// states and the colour at a few screen points afterwards.
extern FILE *g_PtTrace;
void PtGfx_TracePixels( const char *szWhat );

BOOL	PtGfx_InitGL( HWND hWnd );
GLuint	PtGfx_CompileProgram( const char *szVS, const char *szFS, const char **attribs, int nAttribs );
void	PtGfx_BindRenderTarget( PtSurface *pSurface );
// dst is in the bound target's game-size pixels; bPhysDst: in its GPU-size pixels instead
void	PtGfx_Draw2DQuad( GLuint tex, int texW, int texH, const RECT &src, const RECT &dst, BOOL bKeyed, BOOL bOpaque, BOOL bBlend = FALSE, BOOL bPhysDst = FALSE );
// glScissor in game-size pixels of the bound target (scaled to its GPU size)
void	PtGfx_Scissor( int x, int y, int w, int h );
// the GPU size of the screen's back buffer for a game size lw x lh (web: Module.ptRenderSize)
void	PtGfx_GetRenderSize( int lw, int lh, int *pw, int *ph );
void	PtText_Install();					// ptgfx_text.cpp: own text rasterizer in place of GDI text

// Text overlay pixel (BGRA) meaning "nothing drawn here". Our text rasterizer
// stores antialiased coverage in the alpha byte; GDI leaves it 0.
#define PT_OVERLAY_KEY	0x00FF00FF
void	PtGfx_Present( const RECT *lpSrc );
void	PtGfx_InvalidateDeviceState();		// device must re-apply its GL state
void	PtGfx_ScissorToViewport();			// clip to the game's current viewport

//////////////////////////////////////////////////////////////////////////////
// Real-time shadows (ptgfx_shadow.cpp)
//////////////////////////////////////////////////////////////////////////////
#define PTSHADOW_MAP_SIZE	2048		// default; the page's shadow quality picks 1024..8192 (MapSize)
#define PTSHADOW_TEX_UNIT	8			// texture unit of the shadow map (stages use 0-7)
#define PTSHADOW_FAR_TEX_UNIT	9		// the far shadow map (widescreen.md: shadows out to the draw distance)

#define PTSHADOW_VERT_FLOATS	6		// kept per caster vertex: x, y, z, rhw, u, v

// Caster triangles of one draw camera; Tex = cut-out texture (alpha-tested), or 0.
struct PtShadowBatch { int First, Count; GLuint Tex; float Rot[9], Proj[4]; };

// Caster triangles kept from one frame's drawing.
struct PtShadowList {
	float	*pVerts;
	int		nVerts, nMaxVerts;
	PtShadowBatch *pBatches;
	int		nBatches, nMaxBatches;
	double	Cam[3];					// camera position when they were drawn (world units)
};

// A map mesh uploaded for casting (PtGfx_ShadowSetMesh).
#define PTSHADOW_MESH_SLOTS	2
struct PtShadowMesh {
	const void	*Key;
	int		KeyN;
	double	Origin[3];
	GLuint	VBO;
	PtShadowMeshBatch *pBatches;
	int		nBatches;
};

struct PtShadowState {
	BOOL	bAllowed;				// setting (browser: Module.ptShadows)
	BOOL	bSkipCapture;			// map mesh being drawn: it casts from PtShadowMesh
	PtShadowMesh Mesh[PTSHADOW_MESH_SLOTS];
	GLuint	MeshProg;
	GLint	um_Offset, um_R, um_U, um_D, um_AlphaTest;
	double	SunR[3], SunU[3];		// shadow map x, y axes (world units), for snapping the centre to map pixels
	BOOL	bTestAllowed;			// test view in the intro (browser: ?shadowtest)
	BOOL	bFrame;					// shadows drawn this frame
	int		Role;					// PTSHADOW_*
	BOOL	bMapReady;				// shadow map built for this frame
	BOOL	bCamera;				// Rot/Proj set for the current draws
	float	Rot[9];					// camera -> world rotation (GLSL mat3, column-major)
	float	Proj[4];				// w, h, centre x, centre y
	double	Centre[3];				// shadow centre (the player), world units
	float	Eye[3];					// camera position relative to the shadow centre
	float	Dark;					// how much a shadow darkens (0..1; browser: Module.ptShadowDark, times Strength)
	float	Strength, Soft;			// the light's (PtGfx_ShadowLight)
	float	LightDir[3];			// the direction the light travels
	float	LightR[3], LightU[3], LightD[3];	// sun axes, scaled to the shadow map's [-1,1] box
	GLuint	Prog, VAO, VBO, FBO, DepthTex;
	int		MapSize, MaxMapSize;	// shadow map size now (browser: Module.ptShadowQuality) and the GPU's limit
	GLint	u_Rot, u_Proj, u_Eye, u_R, u_U, u_D, u_AlphaTest;
	// The far shadow map (widescreen.md): the same casters drawn into a second, coarser map
	// whose square reaches the draw distance; the near map (sharp, +-1000) wins where it
	// covers, the far one carries shadows on to the edge of what is drawn.
	GLuint	FarDepthTex, FarFBO;
	int		FarSize;				// 0 = no far map
	float	FarHalf;				// half size of its square, world units (from the draw distance)
	float	FarDepth;				// its depth range (+-), world units along the light
	double	FarCentre[3];			// its centre, snapped to its own pixels
	PtShadowList Chars;				// characters of this frame
	PtShadowList World[2];			// the map: [WorldCur] being drawn now, the other from the frame before
	int		WorldCur;
	int		DbgCam, DbgCamBad, DbgDraws, DbgSkipped;	// counters for the test log
};
extern PtShadowState g_PtShadow;
BOOL	PtShadow_Init();									// GL objects (device Init)
// a caster draw (triangle list): uvOfs = byte offset of the texture coordinates
// in a vertex (-1: none), tex = cut-out texture or 0
void	PtShadow_Capture( const BYTE *v, DWORD count, int stride, int uvOfs, GLuint tex );

// Weather (ptgfx_weather.cpp). The device shader gives the world's draws (bWorld)
// the weather's look: multiplied by Tint, fogged towards Fog by eye distance.
struct PtWeatherState {
	BOOL	bWorld;					// the world is being drawn
	BOOL	bLook;					// Tint / Fog differ from clear weather
	float	Tint[3], Fog[3], Density;
	GLuint	Prog, SplashProg, SkyProg, VAO, VBO;
	BOOL	bInitTried;
	// Fog banks and ground fog (PtGfx_WeatherVolume): the device shader rebuilds each
	// pixel's place relative to the camera (Rot, Proj: the draw camera, PtGfx_ShadowCamera)
	BOOL	bVolume;
	BOOL	bCam;
	float	Rot[9], Proj[4];
	float	Bank[4], Ground[4];		// as PtFogVolume, tile size turned into 1 / size
	float	BankUV[4], GroundUV[4];	// noise / height grid texture coordinates of the camera
	float	GroundCol[4];			// rgb, ground height under the camera relative to the camera
	float	Ht[4];					// height grid: base relative to the camera, grid centre x, z relative to the camera, 1 / grid size
	float	Still[4], StillUV[2];	// still ground fog: as Ground; its noise coordinates of the camera
	BOOL	bMap;					// the map itself is being drawn (PtGfx_WeatherMap)
	float	Lying, SnowUV[2];		// snow lying on the map; its drifts' noise coordinates of the camera (PTSNOW_TILE)
	GLuint	NoiseTex, HeightTex;
};
#define PTFOG_NOISE_UNIT	10		// texture units of the fog's noise and the height grid (stages 0-7, shadows 8-9)
#define PTFOG_HEIGHT_UNIT	11
extern PtWeatherState g_PtWeather;

// GLSL shared by the device and caster shaders: screen vertex (x, y pixels, z, rhw)
// -> world position relative to the shadow centre -> sun space [-1,1].
#define PTSHADOW_GLSL \
	"uniform mat3 uSRot; uniform vec4 uSProj; uniform vec3 uSEye;\n" \
	"uniform vec3 uSLightR; uniform vec3 uSLightU; uniform vec3 uSLightD;\n" \
	"vec3 ptSunPos( vec4 p ) {\n" \
	"	float cz = p.w > 0.0 ? 1.0/p.w : 1.0;\n" \
	"	vec3 cam = vec3( (p.x/uSProj.z - 1.0)*cz/uSProj.x, (1.0 - p.y/uSProj.w)*cz/uSProj.y, cz );\n" \
	"	vec3 w = uSRot*cam + uSEye;\n" \
	"	return vec3( dot( w, uSLightR ), dot( w, uSLightU ), dot( w, uSLightD ) );\n" \
	"}\n"

// widescreen.md: "sharp bilinear" sampling for game pixel art drawn bigger than 1:1 (the
// scaled back buffer). Each texel stays a crisp block when scaled by a non-whole factor,
// with only a one-screen-pixel blend at block edges (the texture needs GL_LINEAR). Plain
// nearest makes some blocks a pixel wider than others; plain bilinear blurs. dx/dy: the
// screen derivatives of uv (taken outside any branch by the caller), for textureGrad.
#define PTGL_SHARP_GLSL \
	"vec2 ptSharpUV( vec2 uv, vec2 size, vec2 dx, vec2 dy ) {\n" \
	"	vec2 p = uv*size;\n" \
	"	vec2 b = floor( p + 0.5 );\n" \
	"	vec2 fw = max( ( abs( dx ) + abs( dy ) )*size, vec2( 1.0e-5 ) );\n" \
	"	return ( b + clamp( ( p - b )/fw, -0.5, 0.5 ) )/size;\n" \
	"}\n"

// GLSL header: desktop GL 3.3 now, "#version 300 es" for the browser build.
#ifdef PT_WEB
#define PTGL_GLSL_HEADER "#version 300 es\nprecision highp float;\nprecision highp int;\n"
#else
#define PTGL_GLSL_HEADER "#version 330 core\n"
#endif

// fpsfix.md: GL calls counted for the page's performance overlay (browser build)
#include "ptgfx_stats.h"
