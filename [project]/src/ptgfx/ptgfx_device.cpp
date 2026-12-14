// ptgfx_device.cpp - Direct3D 6 emulation: IDirect3D3, viewport, and the
// IDirect3DDevice3 that draws the game's pre-transformed vertices with OpenGL.
// See ptgfx.h for the overall design.

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "ptgfx_internal.h"
#ifdef PT_WEB
#include <emscripten.h>
#endif

#define PT_MAX_STAGES	8
#define PT_MAX_RS		256
#define PT_MAX_TSS		32
#define PT_ALPHAOP_TEXORDIFFUSE	100		// shader: alpha from texture if it has alpha, else from the vertex

//////////////////////////////////////////////////////////////////////////////
// Shaders: screen-space vertices + D3D6 texture stage combiner
//////////////////////////////////////////////////////////////////////////////
static const char *s_VS =
	"in vec4 aPos;\n"						// x, y (pixels), z (0..1), rhw
	"in vec4 aDiffuse;\n"
	"in vec4 aSpecular;\n"
	"in vec2 aTex0; in vec2 aTex1; in vec2 aTex2; in vec2 aTex3;\n"
	"in vec2 aTex4; in vec2 aTex5; in vec2 aTex6; in vec2 aTex7;\n"
	"uniform vec2 uScreen;\n"				// the target's game size (pixels the vertices are in)
	"uniform vec2 uHalfPix;\n"				// half a GPU pixel in game pixels: 0.5 unscaled (widescreen.md)
	"uniform int uSRecv;\n"					// shadow receiver (ptgfx_shadow.cpp)
	// the far shadow map (widescreen.md): its coordinates are the near map's scaled (x, y by
	// uSFarK.x, depth by uSFarK.y) and moved (uSFarO: the two maps' centres differ)
	"uniform vec2 uSFarK; uniform vec3 uSFarO;\n"
	PTSHADOW_GLSL
	// weather fog banks (ptgfx_weather.cpp): the vertex's place relative to the camera
	"uniform int uWxVol; uniform mat3 uWxRot; uniform vec4 uWxProj;\n"
	"out vec4 vDiffuse; out vec4 vSpecular; out float vEyeW; out vec3 vShadow; out vec3 vShadow2; out float v2D;\n"
	"out vec3 vWxRel;\n"
	"out vec2 vTex0; out vec2 vTex1; out vec2 vTex2; out vec2 vTex3;\n"
	"out vec2 vTex4; out vec2 vTex5; out vec2 vTex6; out vec2 vTex7;\n"
	"void main() {\n"
	"	vec3 sp = uSRecv!=0 ? ptSunPos( aPos ) : vec3( -3.0 );\n"
	"	vShadow = sp*0.5 + 0.5;\n"
	"	vShadow2 = uSRecv!=0 ? vec3( sp.xy*uSFarK.x + uSFarO.xy, sp.z*uSFarK.y + uSFarO.z )*0.5 + 0.5 : vec3( -1.0 );\n"
	"	float w = aPos.w > 0.0 ? 1.0/aPos.w : 1.0;\n"
	"	vWxRel = uWxVol!=0 ? uWxRot*vec3( (aPos.x/uWxProj.z - 1.0)*w/uWxProj.x, (1.0 - aPos.y/uWxProj.w)*w/uWxProj.y, w ) : vec3( 0.0 );\n"
	// D3D pixel centres are at integer coordinates, OpenGL's at .5 (of a GPU pixel)
	"	float x = (aPos.x+uHalfPix.x)/uScreen.x*2.0-1.0;\n"
	"	float y = (aPos.y+uHalfPix.y)/uScreen.y*2.0-1.0;\n"		// render targets are top-down
	// D3D never clips pre-transformed vertices by depth; keep z inside OpenGL's range
	"	float z = clamp( aPos.z, 0.0, 1.0 ) * 0.9999;\n"
	"	gl_Position = vec4( x*w, y*w, (z*2.0-1.0)*w, w );\n"
	// flat 2D (z 0, rhw 1: the HUD, menus, icons) - widescreen.md's sharp sampling
	"	v2D = ( aPos.z==0.0 && aPos.w==1.0 ) ? 1.0 : 0.0;\n"
	"	vDiffuse = aDiffuse.bgra; vSpecular = aSpecular.bgra; vEyeW = w;\n"
	"	vTex0 = aTex0; vTex1 = aTex1; vTex2 = aTex2; vTex3 = aTex3;\n"
	"	vTex4 = aTex4; vTex5 = aTex5; vTex6 = aTex6; vTex7 = aTex7;\n"
	"}\n";

static const char *s_FS =
	"in vec4 vDiffuse; in vec4 vSpecular; in float vEyeW; in vec3 vShadow; in vec3 vShadow2; in float v2D;\n"
	// widescreen.md: per stage 0 = plain sampling, 1 = sharp-bilinear (the game asked for
	// point filtering), 2 = sharp-bilinear only for flat 2D drawn ~1:1 in game pixels
	"uniform int uSharp[8]; uniform vec2 uScaleXY;\n"
	// widescreen.md round 5: a flat 2D quad's texture range for stage 0 (minU, minV, maxU, maxV;
	// z<=x: unknown). Filtering stays half a texel inside it.
	"uniform vec4 uUVBox;\n"
	"uniform highp sampler2DShadow uShadowMap2; uniform int uSFarOn;\n"		// the far shadow map (widescreen.md)
	"uniform highp sampler2DShadow uShadowMap; uniform int uSRecv; uniform float uShadowDark; uniform float uShadowSoft; uniform int uShadowDbg;\n"
	"in vec2 vTex0; in vec2 vTex1; in vec2 vTex2; in vec2 vTex3;\n"
	"in vec2 vTex4; in vec2 vTex5; in vec2 vTex6; in vec2 vTex7;\n"
	"uniform sampler2D uTex0; uniform sampler2D uTex1; uniform sampler2D uTex2; uniform sampler2D uTex3;\n"
	"uniform sampler2D uTex4; uniform sampler2D uTex5; uniform sampler2D uTex6; uniform sampler2D uTex7;\n"
	"uniform int uCOp[8]; uniform int uCA1[8]; uniform int uCA2[8];\n"
	"uniform int uAOp[8]; uniform int uAA1[8]; uniform int uAA2[8];\n"
	"uniform int uTCI[8]; uniform int uHasTex[8]; uniform int uKeyed[8]; uniform int uTexAlpha[8];\n"
	"uniform vec4 uTFactor;\n"
	"uniform int uSpecular; uniform int uColorKey;\n"
	"uniform int uAlphaFunc; uniform float uAlphaRef;\n"
	"uniform int uFogMode; uniform vec4 uFogColor; uniform vec2 uFogRange;\n"
	"uniform int uWxMode; uniform vec3 uWxTint; uniform vec4 uWxFog;\n"		// weather (ptgfx_weather.cpp)
	// fog banks and ground fog (PtWeatherState): density, height, coverage, 1/tile size
	"uniform int uWxVol; uniform vec4 uWxBank; uniform vec4 uWxGround; uniform vec4 uWxBankUV; uniform vec4 uWxGroundUV;\n"
	"uniform vec4 uWxGCol; uniform vec4 uWxHt; uniform sampler2D uWxNoise; uniform sampler2D uWxHeight;\n"
	"uniform vec4 uWxStill; uniform vec2 uWxStillUV;\n"		// still ground fog: as uWxGround, and its noise coordinates
	"uniform vec4 uWxSnow; uniform vec2 uWxSnowUV;\n"		// lying snow: x amount (0: not this draw); its drifts' noise coordinates
	"in vec3 vWxRel;\n"
	"out vec4 oColor;\n"
	"vec2 coord( int i ) {\n"
	"	if ( i==0 ) return vTex0; if ( i==1 ) return vTex1; if ( i==2 ) return vTex2; if ( i==3 ) return vTex3;\n"
	"	if ( i==4 ) return vTex4; if ( i==5 ) return vTex5; if ( i==6 ) return vTex6; return vTex7;\n"
	"}\n"
	// fpsfix.md: every sample in this shader has explicit derivatives (textureGrad, taken at
	// the top of main). texture() inside a branch or loop needs implicit ones, and the
	// Direct3D compiler behind ANGLE (Chrome/Firefox on Windows) then can't branch around it:
	// it runs the samples of every branch for every pixel - all 8 stages' textures, all 18
	// shadow taps, even with shadows off. (?oldshader: the old way, to compare - PT_SAMPLE /
	// PT_SHADOW are defined in PtDevice::Init.)
	"vec4 tex( int s, vec2 c ) {\n"
	"	if ( s==0 ) return texture( uTex0, c ); if ( s==1 ) return texture( uTex1, c );\n"
	"	if ( s==2 ) return texture( uTex2, c ); if ( s==3 ) return texture( uTex3, c );\n"
	"	if ( s==4 ) return texture( uTex4, c ); if ( s==5 ) return texture( uTex5, c );\n"
	"	if ( s==6 ) return texture( uTex6, c ); return texture( uTex7, c );\n"
	"}\n"
	"vec4 texG( int s, vec2 c, vec2 dx, vec2 dy ) {\n"
	"	if ( s==0 ) return textureGrad( uTex0, c, dx, dy ); if ( s==1 ) return textureGrad( uTex1, c, dx, dy );\n"
	"	if ( s==2 ) return textureGrad( uTex2, c, dx, dy ); if ( s==3 ) return textureGrad( uTex3, c, dx, dy );\n"
	"	if ( s==4 ) return textureGrad( uTex4, c, dx, dy ); if ( s==5 ) return textureGrad( uTex5, c, dx, dy );\n"
	"	if ( s==6 ) return textureGrad( uTex6, c, dx, dy ); return textureGrad( uTex7, c, dx, dy );\n"
	"}\n"
	"vec2 texSize( int s ) {\n"
	"	if ( s==0 ) return vec2( textureSize( uTex0, 0 ) ); if ( s==1 ) return vec2( textureSize( uTex1, 0 ) );\n"
	"	if ( s==2 ) return vec2( textureSize( uTex2, 0 ) ); if ( s==3 ) return vec2( textureSize( uTex3, 0 ) );\n"
	"	if ( s==4 ) return vec2( textureSize( uTex4, 0 ) ); if ( s==5 ) return vec2( textureSize( uTex5, 0 ) );\n"
	"	if ( s==6 ) return vec2( textureSize( uTex6, 0 ) ); return vec2( textureSize( uTex7, 0 ) );\n"
	"}\n"
	PTGL_SHARP_GLSL
	// D3DTA_*: DIFFUSE 0, CURRENT 1, TEXTURE 2, TFACTOR 3, SPECULAR 4; COMPLEMENT 0x10, ALPHAREPLICATE 0x20
	"vec4 arg( int a, vec4 cur, vec4 t ) {\n"
	"	int sel = a - (a/8)*8;\n"
	"	vec4 v = sel==0 ? vDiffuse : sel==1 ? cur : sel==2 ? t : sel==3 ? uTFactor : vSpecular;\n"
	"	if ( (a/32)%2==1 ) v = vec4( v.a );\n"
	"	if ( (a/16)%2==1 ) v = vec4( 1.0 ) - v;\n"
	"	return v;\n"
	"}\n"
	// D3DTOP_*
	// depth allowance for the map's own surface (the shadow map's 0..1 spans 8000 world
	// units). Small: the map's polygon offset already keeps surfaces off themselves, and
	// ground nearer a caster than this stays lit (0.0008 = 6 units left a gap at the feet)
	"const float shadowBias = 0.0001;\n"
	"vec4 op( int o, vec4 a1, vec4 a2, vec4 cur, vec4 t ) {\n"
	"	if ( o==2 ) return a1;\n"
	"	if ( o==3 ) return a2;\n"
	"	if ( o==4 ) return a1*a2;\n"
	"	if ( o==5 ) return clamp( a1*a2*2.0, 0.0, 1.0 );\n"
	"	if ( o==6 ) return clamp( a1*a2*4.0, 0.0, 1.0 );\n"
	"	if ( o==7 ) return clamp( a1+a2, 0.0, 1.0 );\n"
	"	if ( o==8 ) return clamp( a1+a2-0.5, 0.0, 1.0 );\n"
	"	if ( o==9 ) return clamp( (a1+a2-0.5)*2.0, 0.0, 1.0 );\n"
	"	if ( o==10 ) return clamp( a1-a2, 0.0, 1.0 );\n"
	"	if ( o==11 ) return clamp( a1+a2-a1*a2, 0.0, 1.0 );\n"
	"	if ( o==12 ) return mix( a2, a1, vDiffuse.a );\n"
	"	if ( o==13 ) return mix( a2, a1, t.a );\n"
	"	if ( o==14 ) return mix( a2, a1, uTFactor.a );\n"
	"	if ( o==15 ) return clamp( a1 + a2*(1.0-t.a), 0.0, 1.0 );\n"
	"	if ( o==16 ) return mix( a2, a1, cur.a );\n"
	"	return a1*a2;\n"
	"}\n"
	"bool alphaPass( float a ) {\n"			// D3DCMP_*
	"	float v = floor( a*255.0+0.5 );\n"
	"	if ( uAlphaFunc==1 ) return false;\n"
	"	if ( uAlphaFunc==2 ) return v< uAlphaRef;\n"
	"	if ( uAlphaFunc==3 ) return v==uAlphaRef;\n"
	"	if ( uAlphaFunc==4 ) return v<=uAlphaRef;\n"
	"	if ( uAlphaFunc==5 ) return v> uAlphaRef;\n"
	"	if ( uAlphaFunc==6 ) return v!=uAlphaRef;\n"
	"	if ( uAlphaFunc==7 ) return v>=uAlphaRef;\n"
	"	return true;\n"
	"}\n"
	// light reaching this pixel: 1 lit .. 1-uShadowDark in a character's shadow;
	// 3x3 filtered taps (each a 2x2 hardware comparison) for soft edges (spread
	// wider for the moon: uShadowSoft), fading out towards the edge of the shadowed square
	// one map's light (1 lit .. 0 shadowed) and how far inside its square s is (fade 0 at
	// the edge .. 1 inside); 1 and 0 outside it
	"float mapLit( highp sampler2DShadow m, vec3 s, out float fade ) {\n"
	"	fade = 0.0;\n"
	"	if ( s.x<=0.0 || s.x>=1.0 || s.y<=0.0 || s.y>=1.0 || s.z>=1.0 ) return 1.0;\n"
	"	vec2 t = 1.5*uShadowSoft/vec2( textureSize( m, 0 ) );\n"
	"	float lit = 0.0;\n"
	"	for ( int i=-1; i<=1; i++ ) for ( int j=-1; j<=1; j++ )\n"
	"		lit += PT_SHADOW( m, vec3( s.xy + vec2( float(i), float(j) )*t, s.z - shadowBias ) );\n"
	"	vec2 e = min( s.xy, 1.0 - s.xy );\n"
	"	fade = clamp( min( e.x, e.y )*12.0, 0.0, 1.0 );\n"
	"	return lit/9.0;\n"
	"}\n"
	// widescreen.md: the near map where it covers, blending into the far map (draw-distance
	// square) towards its edge; the far map fades out only at the draw distance
	"float sunLight() {\n"
	"	if ( uShadowDark<=0.002 ) return 1.0;\n"
	"	float fn, ff;\n"
	"	float lit = mapLit( uShadowMap, vShadow, fn );\n"
	"	float amount = fn;\n"
	"	if ( uSFarOn!=0 && fn<1.0 ) {\n"
	"		float lf = mapLit( uShadowMap2, vShadow2, ff );\n"
	"		lit = mix( lf, lit, fn );\n"
	"		amount = mix( ff, 1.0, fn );\n"
	"	}\n"
	"	return 1.0 - ( 1.0 - lit )*uShadowDark*amount;\n"
	"}\n"
	// Weather fog between the camera and a pixel at r (relative to the camera, dist away):
	// returns the fog colour times its optical depth, and the optical depth. Three parts:
	// an even haze (uWxFog.a per unit); banks of fog rolling over the land (noise drifting
	// with the wind, a soft top that stands taller where they are thick; sampled at 4
	// points along the ray, the ground under each taken between the ground under the
	// camera and under the pixel); and ground fog, a layer up to uWxGround.y deep lying
	// in big patches, sampled along the ray where it runs low (below). Ground heights come from the grid around the player
	// (weather.cpp), which reaches about 2000 units: beyond that only the haze and banks.
	// Every sample is textureLod (fpsfix.md: no implicit derivatives in branches).
	"float wxGroundY( vec2 q ) { return textureLod( uWxHeight, q*uWxHt.w + uWxGroundUV.zw, 0.0 ).r + uWxHt.x; }\n"
	// The ground under a pixel that lies on a surface at height y: of the 4 grid points
	// round it, the heights (r: the fog's ground, walls taken down; g: the surface itself)
	// that are near y, weighted as a bilinear lookup would. A bridge pixel takes the bridge
	// (its fog ground is the water), one at a wall's foot the street, not the roof; where
	// none is near (up a wall), the fog ground gE as before.
	"float wxSurfY( vec2 q, float y, float gE ) {\n"
	"	vec2 t = ( q*uWxHt.w + uWxGroundUV.zw )*" PTFOG_GRID_TEXT ".0 - 0.5;\n"
	"	vec2 f = fract( t ), b = ( floor( t ) + 0.5 )/" PTFOG_GRID_TEXT ".0;\n"
	"	float sw = 0.0, sh = 0.0;\n"
	"	for ( int i=0; i<4; i++ ) {\n"
	"		vec2 o = vec2( mod( float(i), 2.0 ), floor( float(i)*0.5 ) );\n"
	"		vec2 h = textureLod( uWxHeight, b + o/" PTFOG_GRID_TEXT ".0, 0.0 ).rg + uWxHt.x;\n"
	"		vec2 bl = mix( 1.0 - f, f, o );\n"
	"		vec2 w = bl.x*bl.y*( 1.0 - smoothstep( vec2( 15.0 ), vec2( 40.0 ), abs( h - y ) ) );\n"
	"		sw += w.x + w.y; sh += dot( w, h );\n"
	"	}\n"
	"	return mix( gE, sh/max( sw, 1e-6 ), clamp( sw*20.0, 0.0, 1.0 ) );\n"
	"}\n"
	"vec4 wxFog( vec3 r, float dist ) {\n"
	"	float tau = dist*uWxFog.a;\n"
	"	vec3 col = uWxFog.rgb*tau;\n"
	"	float inGrid = 1.0 - smoothstep( 1400.0, 1850.0, length( r.xz - uWxHt.yz ) );\n"
	"	float gE = wxGroundY( r.xz ), gS = wxSurfY( r.xz, r.y, gE );\n"
	"	float gP = mix( uWxGCol.a, gS, inGrid );\n"
	"	if ( uWxBank.x>0.0 ) {\n"
	"		float sum = 0.0;\n"
	"		for ( int i=0; i<4; i++ ) {\n"
	"			float t = ( float(i) + 0.5 )*0.25;\n"
	"			vec3 q = r*t;\n"
	"			float a = q.y - mix( uWxGCol.a, gP, t );\n"				// height above the ground
	"			vec2 p = q.xz*uWxBank.w;\n"
	// two layers drifting different ways; higher up the bank is shifted (it rolls over itself)
	"			float n = textureLod( uWxNoise, p + uWxBankUV.xy + a*0.00025, 0.0 ).r*0.62\n"
	"			        + textureLod( uWxNoise, p*2.0 + uWxBankUV.zw, 0.0 ).g*0.38;\n"
	"			float c = smoothstep( uWxBank.z, uWxBank.z + 0.2, n );\n"
	"			float top = uWxBank.y*( 0.35 + c );\n"
	"			sum += c*( 1.0 - smoothstep( top*0.3, top, a ) );\n"
	"		}\n"
	"		float tb = sum*0.25*dist*uWxBank.x;\n"
	"		tau += tb; col += uWxFog.rgb*tb;\n"
	"	}\n"
	// Ground fog: sampled at 5 points along the last part of the ray, the part that is
	// below the layer's top (ground taken flat at the pixel's to find it), each with its
	// own ground under it - so patches stand up from the ground with sides, and hide
	// what is low down behind them, not only what lies inside them.
	"	if ( uWxGround.x>0.0 && inGrid>0.0 ) {\n"
	"		float top = uWxGround.y*1.5;\n"									// the deepest patches' soft top
	"		float aP = r.y - gP;\n"
	"		vec3 dir = r/dist;\n"
	"		float s = max( -dir.y, 0.0 );\n"								// how steeply the ray comes down
	"		float L = min( max( top - aP, 0.0 )/max( s, 0.002 ), min( dist, 600.0 ) );\n"
	"		if ( L>0.5 ) {\n"
	"			float sum = 0.0;\n"
	"			for ( int i=0; i<5; i++ ) {\n"
	"				vec3 q = r - dir*( L*( float(i) + 0.5 )*0.2 );\n"
	"				float a = q.y - mix( gP, wxGroundY( q.xz ) + gS - gE, inGrid );\n"		// height above the ground there (the pixel's surface carried along: a bridge)
	"				float n = textureLod( uWxNoise, q.xz*uWxGround.w + uWxGroundUV.xy, 0.0 ).b;\n"
	"				float c = smoothstep( uWxGround.z, uWxGround.z + 0.3, n );\n"
	"				float D = uWxGround.y*c;\n"								// thicker patches stand deeper
	// a flat layer D deep with a soft top; far below the grid's ground: under a bridge
	// or a roof the grid stands on
	"				sum += c*( 1.0 - smoothstep( D*0.5, D + uWxGround.y*0.5, a ) )*smoothstep( -40.0, -15.0, a );\n"
	"			}\n"
	// it settles low: thinning out on ground well above the ground under the camera (roofs)
	"			float low = 1.0 - smoothstep( 70.0, 180.0, gP - uWxGCol.a );\n"
	"			float tg = uWxGround.x*sum*L*0.2*inGrid*low;\n"
	"			tau += tg; col += uWxGCol.rgb*tg;\n"
	"		}\n"
	"	}\n"
	// Still ground fog (the snow weathers): small broken patches fixed to the ground,
	// worked out at the pixel only - how much of the layer the ray crosses there, the
	// ground flat around it - so it lies flat like a white cover over the land.
	"	if ( uWxStill.x>0.0 && inGrid>0.0 ) {\n"
	"		float aP = r.y - gP;\n"
	"		vec2 p = r.xz*uWxStill.w + uWxStillUV;\n"
	"		float n = textureLod( uWxNoise, p, 0.0 ).b*0.7 + textureLod( uWxNoise, p*2.0 + vec2( 0.37, 0.71 ), 0.0 ).a*0.3;\n"
	"		float c = smoothstep( uWxStill.z, uWxStill.z + 0.18, n );\n"
	"		float D = uWxStill.y*c, F = uWxStill.y*0.3;\n"				// flat layer D deep, soft top F
	"		float v = aP<D ? D - max( aP, 0.0 ) + F : F*exp( -( aP - D )/F );\n"	// layer depth above the pixel
	"		float s = max( -r.y/dist, 0.0 );\n"
	// looking straight down the ray crosses little of the layer: keep it as thick as seen
	// at a slant (1/s >= 2.7), so it stays a white cover from above too
	"		float path = min( v*max( 1.0/max( s, 0.002 ), 2.7 ), min( dist, 500.0 ) );\n"
	"		float low = 1.0 - smoothstep( 70.0, 180.0, gP - uWxGCol.a );\n"
	"		float ts = uWxStill.x*c*path*inGrid*low*smoothstep( -40.0, -15.0, aP );\n"
	"		tau += ts; col += min( uWxGCol.rgb*1.25 + 0.06, vec3( 1.0 ) )*ts;\n"		// whiter than the fog: snow lying

	"	}\n"
	"	return vec4( col, tau );\n"
	"}\n"
	"void main() {\n"
	// screen derivatives of every coordinate set, outside all branches (widescreen.md)
	"	vec2 gx[8]; vec2 gy[8];\n"
	"	gx[0] = dFdx( vTex0 ); gy[0] = dFdy( vTex0 ); gx[1] = dFdx( vTex1 ); gy[1] = dFdy( vTex1 );\n"
	"	gx[2] = dFdx( vTex2 ); gy[2] = dFdy( vTex2 ); gx[3] = dFdx( vTex3 ); gy[3] = dFdy( vTex3 );\n"
	"	gx[4] = dFdx( vTex4 ); gy[4] = dFdy( vTex4 ); gx[5] = dFdx( vTex5 ); gy[5] = dFdy( vTex5 );\n"
	"	gx[6] = dFdx( vTex6 ); gy[6] = dFdy( vTex6 ); gx[7] = dFdx( vTex7 ); gy[7] = dFdy( vTex7 );\n"
	"	vec3 wdx = dFdx( vWxRel ), wdy = dFdy( vWxRel );\n"		// the face's slope, for the lying snow
	"	vec4 cur = vDiffuse, t0 = vec4( 1.0 );\n"
	"	for ( int i=0; i<8; i++ ) {\n"
	"		if ( uCOp[i]<=1 ) break;\n"				// D3DTOP_DISABLE ends the cascade
	"		vec4 t = vec4( 1.0 );\n"
	"		if ( uHasTex[i]!=0 ) {\n"
	"			int ci = uTCI[i];\n"
	"			vec2 c = coord( ci );\n"
	"			if ( uSharp[i]!=0 ) {\n"
	"				vec2 dx = gx[ci], dy = gy[ci], sz = texSize( i );\n"
	"				vec2 tpp = ( abs( dx ) + abs( dy ) )*sz*uScaleXY;\n"	// texels per game pixel
	"				bool one = v2D>0.5 && all( lessThan( abs( tpp - 1.0 ), vec2( 0.2 ) ) );\n"
	"				vec2 uv = ( uSharp[i]==1 || one ) ? ptSharpUV( c, sz, dx, dy ) : c;\n"
	// flat 2D showing the texture's 0..1 range (a HUD/login image, often one tile of a bigger
	// picture): keep filtering half a texel inside it, so the edge pixels never blend with the
	// other side of the texture (wrap) - that drew thin lines between the tiles when scaled
	// The same for a flat 2D quad whose texture range overshoots the texture by up to one
	// texel: the game's dsDrawTexImage maps "tRight+1" (a 16-pixel piece drawn with 0..16
	// gives u 0..17/16), so the last scaled pixels fell outside 0..1 and wrapped round to the
	// opposite edge - a bright line where the NPC text box's pieces meet.
	"				bool boxed = i==0 && uUVBox.z>uUVBox.x && uUVBox.w>uUVBox.y &&\n"
	"					all( greaterThanEqual( uUVBox.xy*sz, vec2( -1.01 ) ) ) && all( lessThanEqual( uUVBox.zw*sz, sz + 1.01 ) );\n"
	"				if ( v2D>0.5 && ( boxed || ( all( greaterThanEqual( c, vec2( -0.001 ) ) ) && all( lessThanEqual( c, vec2( 1.001 ) ) ) ) ) ) {\n"
	"					vec2 lo = 0.5/sz, hi = 1.0 - 0.5/sz;\n"
	// round 5: also inside the quad's own part of the texture - a box piece cut from a bigger
	// image, or an image padded to a power of two, blended with the texels next to it (the
	// thin lines between the tiles of the text boxes and windows)
	"					if ( i==0 && uUVBox.z>uUVBox.x ) { lo = max( lo, uUVBox.xy + 0.5/sz ); hi = max( lo, min( hi, uUVBox.zw - 0.5/sz ) ); }\n"
	"					uv = clamp( uv, lo, hi );\n"
	"				}\n"
	"				t = texG( i, uv, dx, dy );\n"
	"			}\n"
	"			else t = PT_SAMPLE( i, c, gx[ci], gy[ci] );\n"
	"			if ( uColorKey!=0 && uKeyed[i]!=0 && t.a<0.5 ) discard;\n"
	"		}\n"
	"		if ( i==0 ) t0 = t;\n"
	"		vec3 rgb = op( uCOp[i], arg( uCA1[i], cur, t ), arg( uCA2[i], cur, t ), cur, t ).rgb;\n"
	"		float al = uAOp[i]<=1 ? cur.a :\n"
	// 100: DirectX 5 TEXTUREMAPBLEND MODULATE - texture alpha times vertex alpha (vertex alpha
	//      alone for a texture without alpha). The login fade draws an opaque 4444 box with
	//      vertex alpha = fade level, so the vertex alpha must count.
	"			uAOp[i]==100 ? ( uTexAlpha[i]!=0 ? t.a*vDiffuse.a : vDiffuse.a ) :\n"
	"			op( uAOp[i], arg( uAA1[i], cur, t ), arg( uAA2[i], cur, t ), cur, t ).a;\n"
	"		cur = vec4( rgb, al );\n"
	"	}\n"
	"	if ( uSpecular!=0 ) cur.rgb = clamp( cur.rgb + vSpecular.rgb, 0.0, 1.0 );\n"
	"	if ( !alphaPass( cur.a ) ) discard;\n"
	// Lying snow (the snow weathers, the map's own draws): it settles on faces that look
	// up - floors, steps, the tops of walls and fences, roofs up to a steep slope - and
	// slides off walls. Drifts (big noise) make it deeper in some places and thin in
	// others, where the ground shows through at a crisp, uneven edge with a damp rim.
	// Lit like the surface under it: the light falling on the face is the pixel's colour
	// over its texture's (day, night, lamps, the map's baked shade), its colour the
	// vertex light's (warm under a lamp). A few glints in daylight.
	"	float snow = 0.0;\n"
	"	if ( uWxVol!=0 && uWxSnow.x>0.0 ) {\n"
	"		vec3 nr = cross( wdx, wdy );\n"
	"		float nl = length( nr );\n"
	"		nr = nl>1e-10 ? nr/nl : vec3( 0.0 );\n"
	"		if ( dot( nr, vWxRel )>0.0 ) nr = -nr;\n"					// the side facing the camera
	"		float dist = length( vWxRel );\n"
	"		vec2 pw = vWxRel.xz/" PTSNOW_TILE_TEXT " + uWxSnowUV;\n"		// fixed to the world
	"		float big = textureLod( uWxNoise, pw, 0.0 ).r;\n"				// drifts, ~900 units
	"		float mid = textureLod( uWxNoise, pw*4.0, 0.0 ).b;\n"			// patches, ~110 units
	"		float near = 1.0 - smoothstep( 450.0, 1300.0, dist );\n"		// fine grain only near (no shimmer far off)
	"		float fine = mix( 0.5, textureLod( uWxNoise, pw*32.0, 0.0 ).a, near );\n"	// grain, ~7 units
	"		float lie = nr.y + ( big - 0.5 )*0.3 + ( mid - 0.5 )*0.24 + ( fine - 0.5 )*0.16 + ( uWxSnow.x - 1.0 )*0.6;\n"
	"		float a = smoothstep( 0.40, 0.56, lie );\n"
	"		a *= smoothstep( 0.55, 0.9, cur.a );\n"						// see-through faces (water) take none
	"		snow = a*mix( 0.8, 1.0, smoothstep( 0.5, 0.8, lie ) );\n"		// thinner near its edge
	"		float rim = a*( 1.0 - a )*4.0;\n"
	"		cur.rgb *= 1.0 - 0.16*rim;\n"									// damp where it is melting at the edge
	"		const vec3 lum = vec3( 0.3, 0.59, 0.11 );\n"
	"		float L = clamp( ( dot( cur.rgb, lum ) + 0.03 )/( dot( t0.rgb, lum ) + 0.03 ), 0.0, 1.3 );\n"
	"		vec3 hue = clamp( vDiffuse.rgb/max( dot( vDiffuse.rgb, lum ), 0.04 ), 0.0, 1.6 );\n"
	"		vec3 sc = vec3( 0.90, 0.93, 0.97 )*( 0.84 + 0.16*clamp( nr.y, 0.0, 1.0 ) )*( 0.95 + 0.1*fine );\n"
	"		sc *= 0.91 + 0.12*mid*( 0.6 + 0.4*big );\n"					// soft swells across the drifts

	"		sc *= L*mix( vec3( 1.0 ), hue, 0.55 );\n"
	// glints: a few tiny flakes catch the light, changing as the view moves
	"		uvec2 gc = uvec2( ivec2( floor( pw*4096.0 ) ) + 65536 );\n"
	"		uvec3 gd = uvec3( ivec3( floor( normalize( vWxRel )*24.0 ) ) + 64 );\n"
	"		uint h = gc.x*1597334677u + gc.y*3812015801u + gd.x*2654435761u + gd.y*2246822519u + gd.z*3266489917u;\n"
	"		h ^= h>>15; h *= 2246822519u; h ^= h>>13;\n"
	"		float g = float( h & 0xFFFFu )/65535.0;\n"
	"		sc += step( 0.9965, g )*0.45*near*smoothstep( 0.6, 1.0, L )*snow;\n"
	"		cur.rgb = mix( cur.rgb, min( sc, vec3( 1.0 ) ), snow );\n"
	"	}\n"
	"	if ( uSRecv!=0 ) {\n"
	"		if ( uShadowDbg!=0 ) {\n"			// test view 2: blue = inside the shadow map, red = in shadow
	"			vec3 s = vShadow;\n"
	"			bool inside = s.x>0.0 && s.x<1.0 && s.y>0.0 && s.y<1.0 && s.z<1.0;\n"
	"			float lit = inside ? textureGrad( uShadowMap, vec3( s.xy, s.z - shadowBias ), vec2( 0.0 ), vec2( 0.0 ) ) : 1.0;\n"
	"			cur.rgb = mix( cur.rgb, inside ? vec3( 1.0-lit, 0.0, lit ) : vec3( 0.0, 1.0, 0.0 ), 0.5 );\n"
	"		}\n"
	"		else {\n"
	"			float sl = sunLight();\n"
	"			cur.rgb *= sl;\n"
	"			cur.rgb *= mix( vec3( 1.0 ), vec3( 0.86, 0.93, 1.1 ), clamp( snow*( 1.0 - sl )*2.5, 0.0, 1.0 ) );\n"	// snow in shade turns blue
	"		}\n"
	"	}\n"
	"	if ( uFogMode==1 ) cur.rgb = mix( uFogColor.rgb, cur.rgb, vSpecular.a );\n"						// vertex fog
	"	else if ( uFogMode==2 ) {\n"																		// table fog (eye distance)
	"		float f = clamp( (uFogRange.y - vEyeW) / max( uFogRange.y - uFogRange.x, 0.0001 ), 0.0, 1.0 );\n"
	"		cur.rgb = mix( uFogColor.rgb, cur.rgb, f );\n"
	"	}\n"
	// weather: the world under the sky's colour, fogged with distance; glows (added
	// colour) only fade into the fog
	"	if ( uWxMode!=0 ) {\n"
	"		float f = 1.0 - exp( -vEyeW*uWxFog.a );\n"
	"		vec3 fc = uWxFog.rgb;\n"
	"		if ( uWxVol!=0 ) {\n"
	"			vec4 g = wxFog( vWxRel, max( length( vWxRel ), 1.0 ) );\n"
	"			f = 1.0 - exp( -g.a );\n"
	"			if ( g.a>1e-5 ) fc = g.rgb/g.a;\n"
	"		}\n"
	"		if ( uWxMode==2 ) cur.rgb *= 1.0 - f;\n"
	"		else cur.rgb = mix( cur.rgb*uWxTint, fc, f );\n"
	"	}\n"
	"	oColor = cur;\n"
	"}\n";

//////////////////////////////////////////////////////////////////////////////
// IDirect3DViewport3
//////////////////////////////////////////////////////////////////////////////
class PtViewport : public PtStub_IDirect3DViewport3 {
public:
	D3DVIEWPORT2	m_VP;
	PtViewport() { ZeroMemory( &m_VP, sizeof(m_VP) ); }
	STDMETHODIMP_(HRESULT) SetViewport2( LPD3DVIEWPORT2 lpVP ) override { if ( lpVP ) m_VP = *lpVP; return D3D_OK; }
	STDMETHODIMP_(HRESULT) GetViewport2( LPD3DVIEWPORT2 lpVP ) override { if ( lpVP ) *lpVP = m_VP; return D3D_OK; }

	// Clears the current render target (colour and/or depth) in each rectangle.
	STDMETHODIMP_(HRESULT) Clear2( DWORD count, LPD3DRECT lpRects, DWORD flags, D3DCOLOR color, D3DVALUE z, DWORD ) override
	{
		PtSurface *rt = g_PtGL.pRenderTarget;
		if ( !rt ) return D3D_OK;
		GLbitfield mask = 0;
		if ( flags & D3DCLEAR_TARGET ) {
			mask |= GL_COLOR_BUFFER_BIT;
			glColorMask( 1, 1, 1, 1 );
			glClearColor( ((color>>16)&0xFF)/255.0f, ((color>>8)&0xFF)/255.0f, (color&0xFF)/255.0f, 1.0f );
		}
		if ( flags & D3DCLEAR_ZBUFFER ) {
			mask |= GL_DEPTH_BUFFER_BIT;
			glDepthMask( GL_TRUE );
			glClearDepth( z );
		}
		if ( !mask ) return D3D_OK;
		glEnable( GL_SCISSOR_TEST );
		for ( DWORD i=0; i<( lpRects ? count : 1 ); i++ ) {
			RECT r = { 0, 0, rt->Width(), rt->Height() };
			if ( lpRects ) { r.left = lpRects[i].x1; r.top = lpRects[i].y1; r.right = lpRects[i].x2; r.bottom = lpRects[i].y2; }
			PtGfx_Scissor( r.left, r.top, r.right-r.left, r.bottom-r.top );		// render targets are top-down (game-size pixels)
			glClear( mask );
		}
		glDisable( GL_SCISSOR_TEST );
		if ( mask & GL_COLOR_BUFFER_BIT ) { rt->m_bGPUNewer = TRUE; g_PtStats.Fills++; }
		if ( g_PtTrace ) { fprintf( g_PtTrace, "CLEAR2 flags %X color %08X z %.3f rects %d\n", flags, color, z, count ); PtGfx_TracePixels( "clear" ); }
		PtGfx_InvalidateDeviceState();
		return D3D_OK;
	}
	STDMETHODIMP_(HRESULT) Clear( DWORD count, LPD3DRECT lpRects, DWORD flags ) override
	{
		return Clear2( count, lpRects, flags & (D3DCLEAR_TARGET|D3DCLEAR_ZBUFFER), 0, 1.0f, 0 );
	}
};

//////////////////////////////////////////////////////////////////////////////
// Device description reported to the game (a hardware device)
//////////////////////////////////////////////////////////////////////////////
static void FillDeviceDesc( D3DDEVICEDESC *d )
{
	ZeroMemory( d, sizeof(D3DDEVICEDESC) );
	d->dwSize = sizeof(D3DDEVICEDESC);
	d->dwFlags = D3DDD_COLORMODEL | D3DDD_DEVCAPS | D3DDD_TRICAPS | D3DDD_DEVICERENDERBITDEPTH | D3DDD_DEVICEZBUFFERBITDEPTH;
	d->dcmColorModel = D3DCOLOR_RGB;
	d->dwDevCaps = D3DDEVCAPS_FLOATTLVERTEX | D3DDEVCAPS_DRAWPRIMTLVERTEX |
		D3DDEVCAPS_TEXTUREVIDEOMEMORY | D3DDEVCAPS_TLVERTEXSYSTEMMEMORY;
	D3DPRIMCAPS &t = d->dpcTriCaps;
	t.dwSize = sizeof(D3DPRIMCAPS);
	t.dwMiscCaps = D3DPMISCCAPS_CULLNONE | D3DPMISCCAPS_CULLCW | D3DPMISCCAPS_CULLCCW | D3DPMISCCAPS_MASKZ;
	t.dwRasterCaps = D3DPRASTERCAPS_DITHER | D3DPRASTERCAPS_ZTEST | D3DPRASTERCAPS_FOGVERTEX | D3DPRASTERCAPS_FOGTABLE | D3DPRASTERCAPS_WFOG;
	t.dwZCmpCaps = t.dwAlphaCmpCaps = 0xFF;
	t.dwSrcBlendCaps = t.dwDestBlendCaps = 0x1FFF;
	t.dwShadeCaps = D3DPSHADECAPS_COLORGOURAUDRGB | D3DPSHADECAPS_SPECULARGOURAUDRGB | D3DPSHADECAPS_ALPHAGOURAUDBLEND | D3DPSHADECAPS_FOGGOURAUD;
	t.dwTextureCaps = D3DPTEXTURECAPS_PERSPECTIVE | D3DPTEXTURECAPS_ALPHA | D3DPTEXTURECAPS_TRANSPARENCY;
	t.dwTextureFilterCaps = D3DPTFILTERCAPS_NEAREST | D3DPTFILTERCAPS_LINEAR | D3DPTFILTERCAPS_MIPNEAREST |
		D3DPTFILTERCAPS_MIPLINEAR | D3DPTFILTERCAPS_LINEARMIPNEAREST | D3DPTFILTERCAPS_LINEARMIPLINEAR |
		D3DPTFILTERCAPS_MINFPOINT | D3DPTFILTERCAPS_MINFLINEAR | D3DPTFILTERCAPS_MAGFPOINT | D3DPTFILTERCAPS_MAGFLINEAR |
		D3DPTFILTERCAPS_MIPFPOINT | D3DPTFILTERCAPS_MIPFLINEAR;
	t.dwTextureBlendCaps = 0xFF;
	t.dwTextureAddressCaps = D3DPTADDRESSCAPS_WRAP | D3DPTADDRESSCAPS_MIRROR | D3DPTADDRESSCAPS_CLAMP | D3DPTADDRESSCAPS_INDEPENDENTUV;
	d->dpcLineCaps = t;
	d->dwDeviceRenderBitDepth = DDBD_16 | DDBD_32;
	d->dwDeviceZBufferBitDepth = DDBD_16 | DDBD_24 | DDBD_32;
	d->dwMinTextureWidth = d->dwMinTextureHeight = 1;
	d->dwMaxTextureWidth = d->dwMaxTextureHeight = 4096;
	d->dwMaxTextureRepeat = 8192;
	d->dwMaxTextureAspectRatio = 4096;
	d->dwMaxAnisotropy = 1;
	d->dwTextureOpCaps = 0xFFFFFF;
	d->wMaxTextureBlendStages = PT_MAX_STAGES;
	d->wMaxSimultaneousTextures = PT_MAX_STAGES;
	d->dwFVFCaps = PT_MAX_STAGES;
	d->dwMaxBufferSize = 0;
	d->dwMaxVertexCount = 65535;
}

//////////////////////////////////////////////////////////////////////////////
// IDirect3DDevice3
//////////////////////////////////////////////////////////////////////////////
class PtDevice : public PtStub_IDirect3DDevice3 {
public:
	DWORD		m_RS[PT_MAX_RS];
	DWORD		m_TSS[PT_MAX_STAGES][PT_MAX_TSS];
	PtSurface	*m_pTex[PT_MAX_STAGES];
	PtViewport	*m_pViewport;
	BOOL		m_bStateDirty;

	GLuint		m_Prog;
	GLint		u_Screen, u_COp, u_CA1, u_CA2, u_AOp, u_AA1, u_AA2, u_TCI, u_HasTex, u_Keyed, u_TexAlpha;
	GLint		u_TFactor, u_Specular, u_ColorKey, u_AlphaFunc, u_AlphaRef, u_FogMode, u_FogColor, u_FogRange;
	GLint		u_SRecv, u_SRot, u_SProj, u_SEye, u_SLightR, u_SLightU, u_SLightD, u_ShadowDark, u_ShadowSoft;		// shadows
	GLint		u_WxMode, u_WxTint, u_WxFog;		// weather
	GLint		u_WxVol, u_WxRot, u_WxProj, u_WxBank, u_WxGround, u_WxBankUV, u_WxGroundUV, u_WxGCol, u_WxHt;	// fog banks
	GLint		u_WxStill, u_WxStillUV, u_WxSnow, u_WxSnowUV;
	GLint		u_HalfPix, u_Sharp, u_ScaleXY;		// render scale (widescreen.md)
	GLint		u_UVBox;							// a 2D quad's texture range (widescreen.md round 5)
	GLint		u_SFarK, u_SFarO, u_SFarOn;			// far shadow map (widescreen.md)

	// fpsfix.md: the last value sent for each of the device program's uniforms; one that would
	// not change is not sent (only this device sets them)
	enum { UC_Screen, UC_HalfPix, UC_ScaleXY, UC_COp, UC_CA1, UC_CA2, UC_AOp, UC_AA1, UC_AA2, UC_TCI, UC_HasTex,
		UC_Keyed, UC_TexAlpha, UC_Sharp, UC_TFactor, UC_Specular, UC_ColorKey, UC_AlphaFunc, UC_AlphaRef, UC_FogMode,
		UC_FogColor, UC_FogRange, UC_WxMode, UC_WxTint, UC_WxFog, UC_SRecv, UC_SRot, UC_SProj, UC_SEye, UC_SLightR,
		UC_SLightU, UC_SLightD, UC_ShadowDark, UC_ShadowSoft, UC_SFarOn, UC_SFarK, UC_SFarO, UC_UVBox,
		UC_WxVol, UC_WxRot, UC_WxProj, UC_WxBank, UC_WxGround, UC_WxBankUV, UC_WxGroundUV, UC_WxGCol, UC_WxHt, UC_WxStill, UC_WxStillUV, UC_WxSnow, UC_WxSnowUV, UC_COUNT };
	struct UCache { int n; BYTE d[48]; };
	UCache		m_UC[UC_COUNT];
	BOOL UCChanged( int slot, const void *p, int bytes )
	{
		UCache &u = m_UC[slot];
		if ( u.n==bytes && !memcmp( u.d, p, bytes ) ) return FALSE;
		memcpy( u.d, p, bytes ); u.n = bytes;
		return TRUE;
	}
	void U1i( int slot, GLint loc, int v ) { if ( UCChanged( slot, &v, 4 ) ) glUniform1i( loc, v ); }
	void U1f( int slot, GLint loc, float v ) { if ( UCChanged( slot, &v, 4 ) ) glUniform1f( loc, v ); }
	void U2f( int slot, GLint loc, float a, float b ) { float v[2] = { a, b }; if ( UCChanged( slot, v, 8 ) ) glUniform2f( loc, a, b ); }
	void U3f( int slot, GLint loc, float a, float b, float c ) { float v[3] = { a, b, c }; if ( UCChanged( slot, v, 12 ) ) glUniform3f( loc, a, b, c ); }
	void U4f( int slot, GLint loc, float a, float b, float c, float d ) { float v[4] = { a, b, c, d }; if ( UCChanged( slot, v, 16 ) ) glUniform4f( loc, a, b, c, d ); }
	void U1iv8( int slot, GLint loc, const GLint *v ) { if ( UCChanged( slot, v, 32 ) ) glUniform1iv( loc, 8, v ); }
	void UMat3( int slot, GLint loc, const float *m ) { if ( UCChanged( slot, m, 36 ) ) glUniformMatrix3fv( loc, 1, GL_FALSE, m ); }

	// fpsfix.md: the device's own vertex array and a ring of vertex data - each draw's vertices
	// go after the last one's in one big buffer (no new buffer per draw), and the attribute
	// layout is set only when the vertex format changes
	GLuint		m_VAO, m_VBO;
	DWORD		m_RingCap, m_RingOfs, m_Layout;

	PtDevice()
	{
		memset( m_UC, 0, sizeof(m_UC) );
		m_VAO = m_VBO = 0; m_RingCap = m_RingOfs = 0; m_Layout = 0xFFFFFFFF;
		ZeroMemory( m_RS, sizeof(m_RS) );
		ZeroMemory( m_TSS, sizeof(m_TSS) );
		ZeroMemory( m_pTex, sizeof(m_pTex) );
		m_pViewport = 0;
		m_bStateDirty = TRUE;
		m_Prog = 0;

		// Direct3D 6 defaults
		m_RS[D3DRENDERSTATE_ZENABLE] = TRUE;
		m_RS[D3DRENDERSTATE_ZWRITEENABLE] = TRUE;
		m_RS[D3DRENDERSTATE_ZFUNC] = D3DCMP_LESSEQUAL;
		m_RS[D3DRENDERSTATE_CULLMODE] = D3DCULL_CCW;
		m_RS[D3DRENDERSTATE_SRCBLEND] = D3DBLEND_ONE;
		m_RS[D3DRENDERSTATE_DESTBLEND] = D3DBLEND_ZERO;
		m_RS[D3DRENDERSTATE_ALPHAFUNC] = D3DCMP_ALWAYS;
		m_RS[D3DRENDERSTATE_SPECULARENABLE] = TRUE;
		m_RS[D3DRENDERSTATE_TEXTUREFACTOR] = 0xFFFFFFFF;
		m_RS[D3DRENDERSTATE_FOGTABLEMODE] = D3DFOG_NONE;
		for ( int s=0; s<PT_MAX_STAGES; s++ ) {
			m_TSS[s][D3DTSS_COLOROP]   = s==0 ? D3DTOP_MODULATE : D3DTOP_DISABLE;
			m_TSS[s][D3DTSS_COLORARG1] = D3DTA_TEXTURE;
			m_TSS[s][D3DTSS_COLORARG2] = D3DTA_CURRENT;
			m_TSS[s][D3DTSS_ALPHAOP]   = s==0 ? D3DTOP_SELECTARG1 : D3DTOP_DISABLE;
			m_TSS[s][D3DTSS_ALPHAARG1] = D3DTA_TEXTURE;
			m_TSS[s][D3DTSS_ALPHAARG2] = D3DTA_CURRENT;
			m_TSS[s][D3DTSS_TEXCOORDINDEX] = s;
			m_TSS[s][D3DTSS_ADDRESSU] = m_TSS[s][D3DTSS_ADDRESSV] = D3DTADDRESS_WRAP;
			m_TSS[s][D3DTSS_MAGFILTER] = D3DTFG_POINT;
			m_TSS[s][D3DTSS_MINFILTER] = D3DTFN_POINT;
			m_TSS[s][D3DTSS_MIPFILTER] = D3DTFP_NONE;
		}
	}

	virtual ~PtDevice()
	{
		if ( g_PtGL.pDevice==this ) g_PtGL.pDevice = 0;
		for ( int s=0; s<PT_MAX_STAGES; s++ ) if ( m_pTex[s] ) m_pTex[s]->Release();
		if ( m_pViewport ) m_pViewport->Release();
	}

	BOOL Init()
	{
		const char *attribs[] = { "aPos", "aDiffuse", "aSpecular", "aTex0", "aTex1", "aTex2", "aTex3", "aTex4", "aTex5", "aTex6", "aTex7" };
		// fpsfix.md: sampling with explicit derivatives; ?oldshader in the page address = the
		// old texture() calls, to compare GPU times
		BOOL bOld = FALSE;
#ifdef PT_WEB
		bOld = EM_ASM_INT({ return /[?&]oldshader/.test(location.search) ? 1 : 0; });
#endif
		static char *s_FSFull = NULL;
		const char *defs = bOld ?
			"#define PT_SAMPLE(i,c,dx,dy) tex(i,c)\n#define PT_SHADOW(m,p) texture(m,p)\n" :
			"#define PT_SAMPLE(i,c,dx,dy) texG(i,c,dx,dy)\n#define PT_SHADOW(m,p) textureGrad(m,p,vec2(0.0),vec2(0.0))\n";
		free( s_FSFull );
		s_FSFull = (char *)malloc( strlen( defs ) + strlen( s_FS ) + 1 );
		strcpy( s_FSFull, defs ); strcat( s_FSFull, s_FS );
		if ( bOld ) PtGL_Log( "device shader: old sampling (?oldshader)" );
		m_Prog = PtGfx_CompileProgram( s_VS, s_FSFull, attribs, 11 );
		if ( !m_Prog ) return FALSE;
		glUseProgram( m_Prog );
		for ( int s=0; s<PT_MAX_STAGES; s++ ) {
			char name[16];
			sprintf( name, "uTex%d", s );
			glUniform1i( glGetUniformLocation( m_Prog, name ), s );
		}
		u_Screen = glGetUniformLocation( m_Prog, "uScreen" );
		u_COp = glGetUniformLocation( m_Prog, "uCOp" );
		u_CA1 = glGetUniformLocation( m_Prog, "uCA1" );
		u_CA2 = glGetUniformLocation( m_Prog, "uCA2" );
		u_AOp = glGetUniformLocation( m_Prog, "uAOp" );
		u_AA1 = glGetUniformLocation( m_Prog, "uAA1" );
		u_AA2 = glGetUniformLocation( m_Prog, "uAA2" );
		u_TCI = glGetUniformLocation( m_Prog, "uTCI" );
		u_HasTex = glGetUniformLocation( m_Prog, "uHasTex" );
		u_Keyed = glGetUniformLocation( m_Prog, "uKeyed" );
		u_TexAlpha = glGetUniformLocation( m_Prog, "uTexAlpha" );
		u_TFactor = glGetUniformLocation( m_Prog, "uTFactor" );
		u_UVBox = glGetUniformLocation( m_Prog, "uUVBox" );
		u_Specular = glGetUniformLocation( m_Prog, "uSpecular" );
		u_ColorKey = glGetUniformLocation( m_Prog, "uColorKey" );
		u_AlphaFunc = glGetUniformLocation( m_Prog, "uAlphaFunc" );
		u_AlphaRef = glGetUniformLocation( m_Prog, "uAlphaRef" );
		u_FogMode = glGetUniformLocation( m_Prog, "uFogMode" );
		u_FogColor = glGetUniformLocation( m_Prog, "uFogColor" );
		u_FogRange = glGetUniformLocation( m_Prog, "uFogRange" );
		u_WxMode = glGetUniformLocation( m_Prog, "uWxMode" );
		u_WxTint = glGetUniformLocation( m_Prog, "uWxTint" );
		u_WxFog = glGetUniformLocation( m_Prog, "uWxFog" );
		u_WxVol = glGetUniformLocation( m_Prog, "uWxVol" );
		u_WxRot = glGetUniformLocation( m_Prog, "uWxRot" );
		u_WxProj = glGetUniformLocation( m_Prog, "uWxProj" );
		u_WxBank = glGetUniformLocation( m_Prog, "uWxBank" );
		u_WxGround = glGetUniformLocation( m_Prog, "uWxGround" );
		u_WxBankUV = glGetUniformLocation( m_Prog, "uWxBankUV" );
		u_WxGroundUV = glGetUniformLocation( m_Prog, "uWxGroundUV" );
		u_WxGCol = glGetUniformLocation( m_Prog, "uWxGCol" );
		u_WxHt = glGetUniformLocation( m_Prog, "uWxHt" );
		u_WxStill = glGetUniformLocation( m_Prog, "uWxStill" );
		u_WxStillUV = glGetUniformLocation( m_Prog, "uWxStillUV" );
		u_WxSnow = glGetUniformLocation( m_Prog, "uWxSnow" );
		u_WxSnowUV = glGetUniformLocation( m_Prog, "uWxSnowUV" );
		glUniform1i( glGetUniformLocation( m_Prog, "uWxNoise" ), PTFOG_NOISE_UNIT );
		glUniform1i( glGetUniformLocation( m_Prog, "uWxHeight" ), PTFOG_HEIGHT_UNIT );
		glUniform1i( u_WxVol, 0 );
		u_HalfPix = glGetUniformLocation( m_Prog, "uHalfPix" );
		u_Sharp = glGetUniformLocation( m_Prog, "uSharp" );
		u_ScaleXY = glGetUniformLocation( m_Prog, "uScaleXY" );

		// shadows (ptgfx_shadow.cpp): the shadow map stays bound to its own texture unit
		u_SRecv = glGetUniformLocation( m_Prog, "uSRecv" );
		u_SRot = glGetUniformLocation( m_Prog, "uSRot" );
		u_SProj = glGetUniformLocation( m_Prog, "uSProj" );
		u_SEye = glGetUniformLocation( m_Prog, "uSEye" );
		u_SLightR = glGetUniformLocation( m_Prog, "uSLightR" );
		u_SLightU = glGetUniformLocation( m_Prog, "uSLightU" );
		u_SLightD = glGetUniformLocation( m_Prog, "uSLightD" );
		glUniform1i( glGetUniformLocation( m_Prog, "uShadowMap" ), PTSHADOW_TEX_UNIT );
		glUniform1i( glGetUniformLocation( m_Prog, "uShadowMap2" ), PTSHADOW_FAR_TEX_UNIT );
		u_SFarK = glGetUniformLocation( m_Prog, "uSFarK" );
		u_SFarO = glGetUniformLocation( m_Prog, "uSFarO" );
		u_SFarOn = glGetUniformLocation( m_Prog, "uSFarOn" );
		glUniform1i( u_SFarOn, 0 );
		u_ShadowDark = glGetUniformLocation( m_Prog, "uShadowDark" );
		glUniform1f( u_ShadowDark, 0.45f );
		u_ShadowSoft = glGetUniformLocation( m_Prog, "uShadowSoft" );
		glUniform1f( u_ShadowSoft, 1.0f );
		glUniform1i( u_SRecv, 0 );
		BOOL bShadowsOk = PtShadow_Init();
		glUseProgram( m_Prog );
		glUniform1i( glGetUniformLocation( m_Prog, "uShadowDbg" ), g_PtShadow.bTestAllowed==2 ? 1 : 0 );
		// no shadow map (or no far map): the samplers still need a depth texture with
		// comparison on their units
		for ( int unit=0; unit<2; unit++ ) {
			if ( unit==0 ? bShadowsOk : g_PtShadow.FarDepthTex!=0 ) continue;
			GLuint t;
			glGenTextures( 1, &t );
			glActiveTexture( GL_TEXTURE0 + ( unit==0 ? PTSHADOW_TEX_UNIT : PTSHADOW_FAR_TEX_UNIT ) );
			glBindTexture( GL_TEXTURE_2D, t );
			glTexImage2D( GL_TEXTURE_2D, 0, GL_DEPTH_COMPONENT24, 1, 1, 0, GL_DEPTH_COMPONENT, GL_UNSIGNED_INT, NULL );
			glTexParameteri( GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST );
			glTexParameteri( GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST );
			glTexParameteri( GL_TEXTURE_2D, GL_TEXTURE_COMPARE_MODE, GL_COMPARE_REF_TO_TEXTURE );
			glActiveTexture( GL_TEXTURE0 );
		}
		// the init calls above set some uniforms directly: send everything once
		memset( m_UC, 0, sizeof(m_UC) );
		glGenVertexArrays( 1, &m_VAO );
		glGenBuffers( 1, &m_VBO );
		glBindVertexArray( m_VAO );
		glBindBuffer( GL_ARRAY_BUFFER, m_VBO );
		m_RingCap = 4<<20;
		glBufferData( GL_ARRAY_BUFFER, m_RingCap, NULL, GL_STREAM_DRAW );
		m_RingOfs = 0;
		m_Layout = 0xFFFFFFFF;
		return TRUE;
	}

	// shadow receiving for this draw: on while the map is drawn and the shadow map is ready
	void ApplyShadow( BOOL bScreenVerts )
	{
		PtShadowState &S = g_PtShadow;
		BOOL on = S.Role==PTSHADOW_RECEIVER && S.bMapReady && S.bCamera && bScreenVerts;
		U1i( UC_SRecv, u_SRecv, on ? 1 : 0 );
		if ( !on ) return;
		UMat3( UC_SRot, u_SRot, S.Rot );
		U4f( UC_SProj, u_SProj, S.Proj[0], S.Proj[1], S.Proj[2], S.Proj[3] );
		U3f( UC_SEye, u_SEye, S.Eye[0], S.Eye[1], S.Eye[2] );
		U3f( UC_SLightR, u_SLightR, S.LightR[0], S.LightR[1], S.LightR[2] );
		U3f( UC_SLightU, u_SLightU, S.LightU[0], S.LightU[1], S.LightU[2] );
		U3f( UC_SLightD, u_SLightD, S.LightD[0], S.LightD[1], S.LightD[2] );
		U1f( UC_ShadowDark, u_ShadowDark, S.Dark );
		U1f( UC_ShadowSoft, u_ShadowSoft, S.Soft );
		// widescreen.md: the far map's coordinates from the near map's (see the vertex shader)
		U1i( UC_SFarOn, u_SFarOn, S.FarSize ? 1 : 0 );
		if ( S.FarSize ) {
			float kxy = 1000.0f/S.FarHalf, kz = 4000.0f/S.FarDepth;		// PTSHADOW_HALF_SIZE / _DEPTH (ptgfx_shadow.cpp)
			double dc[3] = { S.Centre[0]-S.FarCentre[0], S.Centre[1]-S.FarCentre[1], S.Centre[2]-S.FarCentre[2] };
			// far axes = near axes rescaled: R, U by 1/FarHalf (SunR/SunU), D by 1/FarDepth
			float ox = (float)( ( dc[0]*S.SunR[0] + dc[1]*S.SunR[1] + dc[2]*S.SunR[2] )/S.FarHalf );
			float oy = (float)( ( dc[0]*S.SunU[0] + dc[1]*S.SunU[1] + dc[2]*S.SunU[2] )/S.FarHalf );
			float oz = (float)( ( dc[0]*S.LightD[0] + dc[1]*S.LightD[1] + dc[2]*S.LightD[2] )*4000.0f/S.FarDepth );
			U2f( UC_SFarK, u_SFarK, kxy, kz );
			U3f( UC_SFarO, u_SFarO, ox, oy, oz );
		}
	}

	// weather fog banks and ground fog for this draw (ptgfx_weather.cpp): the world's
	// screen vertices while they are on, with the camera the vertices were made with
	void ApplyFogVolume( BOOL bScreenVerts )
	{
		const PtWeatherState &W = g_PtWeather;
		BOOL on = W.bWorld && W.bVolume && W.bCam && bScreenVerts;
		U1i( UC_WxVol, u_WxVol, on ? 1 : 0 );
		if ( !on ) return;
		UMat3( UC_WxRot, u_WxRot, W.Rot );
		U4f( UC_WxProj, u_WxProj, W.Proj[0], W.Proj[1], W.Proj[2], W.Proj[3] );
		U4f( UC_WxBank, u_WxBank, W.Bank[0], W.Bank[1], W.Bank[2], W.Bank[3] );
		U4f( UC_WxGround, u_WxGround, W.Ground[0], W.Ground[1], W.Ground[2], W.Ground[3] );
		U4f( UC_WxBankUV, u_WxBankUV, W.BankUV[0], W.BankUV[1], W.BankUV[2], W.BankUV[3] );
		U4f( UC_WxGroundUV, u_WxGroundUV, W.GroundUV[0], W.GroundUV[1], W.GroundUV[2], W.GroundUV[3] );
		U4f( UC_WxGCol, u_WxGCol, W.GroundCol[0], W.GroundCol[1], W.GroundCol[2], W.GroundCol[3] );
		U4f( UC_WxHt, u_WxHt, W.Ht[0], W.Ht[1], W.Ht[2], W.Ht[3] );
		U4f( UC_WxStill, u_WxStill, W.Still[0], W.Still[1], W.Still[2], W.Still[3] );
		U2f( UC_WxStillUV, u_WxStillUV, W.StillUV[0], W.StillUV[1] );
		// lying snow: the map's own draws, not glows (added colour)
		BOOL glow = m_RS[D3DRENDERSTATE_ALPHABLENDENABLE] && m_RS[D3DRENDERSTATE_DESTBLEND]==D3DBLEND_ONE;
		U4f( UC_WxSnow, u_WxSnow, W.bMap && !glow ? W.Lying : 0.0f, 0.0f, 0.0f, 0.0f );
		U2f( UC_WxSnowUV, u_WxSnowUV, W.SnowUV[0], W.SnowUV[1] );
	}

	static GLenum BlendFactor( DWORD b, BOOL bSrc )
	{
		switch ( b ) {
		case D3DBLEND_ZERO:				return GL_ZERO;
		case D3DBLEND_ONE:				return GL_ONE;
		case D3DBLEND_SRCCOLOR:			return GL_SRC_COLOR;
		case D3DBLEND_INVSRCCOLOR:		return GL_ONE_MINUS_SRC_COLOR;
		case D3DBLEND_SRCALPHA:			return GL_SRC_ALPHA;
		case D3DBLEND_INVSRCALPHA:		return GL_ONE_MINUS_SRC_ALPHA;
		case D3DBLEND_DESTALPHA:		return GL_ONE;			// back buffer has no alpha (16-bit era): treat as 1
		case D3DBLEND_INVDESTALPHA:		return GL_ZERO;
		case D3DBLEND_DESTCOLOR:		return GL_DST_COLOR;
		case D3DBLEND_INVDESTCOLOR:		return GL_ONE_MINUS_DST_COLOR;
		case D3DBLEND_SRCALPHASAT:		return GL_SRC_ALPHA_SATURATE;
		case D3DBLEND_BOTHSRCALPHA:		return bSrc ? GL_SRC_ALPHA : GL_ONE_MINUS_SRC_ALPHA;
		case D3DBLEND_BOTHINVSRCALPHA:	return bSrc ? GL_ONE_MINUS_SRC_ALPHA : GL_SRC_ALPHA;
		}
		return bSrc ? GL_ONE : GL_ZERO;
	}

	static GLenum WrapMode( DWORD a )
	{
		if ( a==D3DTADDRESS_CLAMP ) return GL_CLAMP_TO_EDGE;
		if ( a==D3DTADDRESS_MIRROR ) return GL_MIRRORED_REPEAT;
		return GL_REPEAT;
	}

	void ApplyState()
	{
		PtSurface *rt = g_PtGL.pRenderTarget;
		if ( !rt ) return;

		glUseProgram( m_Prog );
		U2f( UC_Screen, u_Screen, (float)rt->Width(), (float)rt->Height() );
		// widescreen.md: vertices stay in game pixels; the target may be bigger on the GPU
		BOOL bScaled = rt->IsScaled();
		U2f( UC_HalfPix, u_HalfPix, 0.5f/rt->ScaleX(), 0.5f/rt->ScaleY() );
		U2f( UC_ScaleXY, u_ScaleXY, rt->ScaleX(), rt->ScaleY() );

		// depth
		if ( m_RS[D3DRENDERSTATE_ZENABLE] ) {
			glEnable( GL_DEPTH_TEST );
			DWORD f = m_RS[D3DRENDERSTATE_ZFUNC];
			glDepthFunc( (f>=1 && f<=8) ? GL_NEVER + (f-1) : GL_LEQUAL );
		}
		else glDisable( GL_DEPTH_TEST );
		glDepthMask( m_RS[D3DRENDERSTATE_ZWRITEENABLE] ? GL_TRUE : GL_FALSE );

		// culling: our render targets keep D3D's top-down screen orientation, so
		// a triangle D3D calls clockwise is counter-clockwise for OpenGL.
		{
			extern int g_PtGfxCullInvert;		// a mirrored model (PtGfx_SetCullInvert): the other side
			DWORD cull = m_RS[D3DRENDERSTATE_CULLMODE];
			if ( g_PtGfxCullInvert ) cull = cull==D3DCULL_CW ? D3DCULL_CCW : cull==D3DCULL_CCW ? D3DCULL_CW : cull;
			switch ( cull ) {
			case D3DCULL_CW:	glEnable( GL_CULL_FACE ); glFrontFace( GL_CCW ); glCullFace( GL_FRONT ); break;
			case D3DCULL_CCW:	glEnable( GL_CULL_FACE ); glFrontFace( GL_CCW ); glCullFace( GL_BACK ); break;
			default:			glDisable( GL_CULL_FACE ); break;
			}
		}

		// blending
		if ( m_RS[D3DRENDERSTATE_ALPHABLENDENABLE] ) {
			glEnable( GL_BLEND );
			glBlendFunc( BlendFactor( m_RS[D3DRENDERSTATE_SRCBLEND], TRUE ), BlendFactor( m_RS[D3DRENDERSTATE_DESTBLEND], FALSE ) );
		}
		else glDisable( GL_BLEND );
		glColorMask( 1, 1, 1, 0 );			// keep render target alpha at 1 (no destination alpha)

		// viewport clip
		if ( m_pViewport && m_pViewport->m_VP.dwWidth ) {
			glEnable( GL_SCISSOR_TEST );
			PtGfx_Scissor( m_pViewport->m_VP.dwX, m_pViewport->m_VP.dwY, m_pViewport->m_VP.dwWidth, m_pViewport->m_VP.dwHeight );
		}
		else glDisable( GL_SCISSOR_TEST );

		// texture stages
		GLint cop[8], ca1[8], ca2[8], aop[8], aa1[8], aa2[8], tci[8], hasTex[8], keyed[8], texAlpha[8], sharp[8];
		// fpsfix.md: only the stages the shader runs (it stops at the first disabled one); the
		// rest get fixed values and keep whatever texture they had, so nothing is sent for them
		int nStages = 0;
		while ( nStages<PT_MAX_STAGES && m_TSS[nStages][D3DTSS_COLOROP]>D3DTOP_DISABLE ) nStages++;
		for ( int s=nStages; s<PT_MAX_STAGES; s++ ) {
			cop[s] = D3DTOP_DISABLE; ca1[s] = ca2[s] = aop[s] = aa1[s] = aa2[s] = tci[s] = 0;
			hasTex[s] = keyed[s] = texAlpha[s] = sharp[s] = 0;
		}
		for ( int s=0; s<nStages; s++ ) {
			cop[s] = m_TSS[s][D3DTSS_COLOROP];   ca1[s] = m_TSS[s][D3DTSS_COLORARG1]; ca2[s] = m_TSS[s][D3DTSS_COLORARG2];
			aop[s] = m_TSS[s][D3DTSS_ALPHAOP];   aa1[s] = m_TSS[s][D3DTSS_ALPHAARG1]; aa2[s] = m_TSS[s][D3DTSS_ALPHAARG2];
			tci[s] = m_TSS[s][D3DTSS_TEXCOORDINDEX] & 0xFFFF;
			PtSurface *t = m_pTex[s];
			hasTex[s] = t!=0;
			keyed[s] = t && t->m_bHasSrcKey;
			texAlpha[s] = t && ( t->m_Format.mask[3] || t->m_bHasSrcKey );
			sharp[s] = 0;
			if ( !t ) continue;						// not sampled (uHasTex 0)
			GLuint glt = t->GetGLTexture();			// (may upload, which binds on the active unit)
			glActiveTexture( GL_TEXTURE0 + s );
			glBindTexture( GL_TEXTURE_2D, glt );
			BOOL bLinear = m_TSS[s][D3DTSS_MAGFILTER]==D3DTFG_LINEAR;
			// widescreen.md: drawn bigger than the game size - point filtering becomes
			// sharp-bilinear (needs GL_LINEAR), and 1:1 flat 2D with linear filtering too
			if ( bScaled ) { sharp[s] = bLinear ? 2 : 1; bLinear = TRUE; }
			BOOL bMinLinear = m_TSS[s][D3DTSS_MINFILTER]==D3DTFN_LINEAR;
			BOOL bMips = t->m_pAttached && m_TSS[s][D3DTSS_MIPFILTER]!=D3DTFP_NONE;
			GLenum minf = bMips ? ( bMinLinear ? GL_LINEAR_MIPMAP_LINEAR : GL_NEAREST_MIPMAP_NEAREST ) : ( bMinLinear ? GL_LINEAR : GL_NEAREST );
			glTexParameteri( GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, bLinear ? GL_LINEAR : GL_NEAREST );
			glTexParameteri( GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, minf );
			glTexParameteri( GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, WrapMode( m_TSS[s][D3DTSS_ADDRESSU] ) );
			glTexParameteri( GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, WrapMode( m_TSS[s][D3DTSS_ADDRESSV] ) );
		}
		glActiveTexture( GL_TEXTURE0 );
		U1iv8( UC_COp, u_COp, cop ); U1iv8( UC_CA1, u_CA1, ca1 ); U1iv8( UC_CA2, u_CA2, ca2 );
		U1iv8( UC_AOp, u_AOp, aop ); U1iv8( UC_AA1, u_AA1, aa1 ); U1iv8( UC_AA2, u_AA2, aa2 );
		U1iv8( UC_TCI, u_TCI, tci ); U1iv8( UC_HasTex, u_HasTex, hasTex ); U1iv8( UC_Keyed, u_Keyed, keyed ); U1iv8( UC_TexAlpha, u_TexAlpha, texAlpha );
		U1iv8( UC_Sharp, u_Sharp, sharp );

		DWORD tf = m_RS[D3DRENDERSTATE_TEXTUREFACTOR];
		U4f( UC_TFactor, u_TFactor, ((tf>>16)&0xFF)/255.0f, ((tf>>8)&0xFF)/255.0f, (tf&0xFF)/255.0f, (tf>>24)/255.0f );
		U1i( UC_Specular, u_Specular, m_RS[D3DRENDERSTATE_SPECULARENABLE] ? 1 : 0 );
		U1i( UC_ColorKey, u_ColorKey, m_RS[D3DRENDERSTATE_COLORKEYENABLE] ? 1 : 0 );
		U1i( UC_AlphaFunc, u_AlphaFunc, m_RS[D3DRENDERSTATE_ALPHATESTENABLE] ? (int)m_RS[D3DRENDERSTATE_ALPHAFUNC] : D3DCMP_ALWAYS );
		U1f( UC_AlphaRef, u_AlphaRef, (float)(m_RS[D3DRENDERSTATE_ALPHAREF] & 0xFF) );

		int fogMode = 0;
		if ( m_RS[D3DRENDERSTATE_FOGENABLE] )
			fogMode = m_RS[D3DRENDERSTATE_FOGTABLEMODE]!=D3DFOG_NONE ? 2 : 1;
		U1i( UC_FogMode, u_FogMode, fogMode );
		if ( fogMode ) {
			DWORD fc = m_RS[D3DRENDERSTATE_FOGCOLOR];
			U4f( UC_FogColor, u_FogColor, ((fc>>16)&0xFF)/255.0f, ((fc>>8)&0xFF)/255.0f, (fc&0xFF)/255.0f, 1.0f );
			float fs = *(float *)&m_RS[D3DRENDERSTATE_FOGTABLESTART], fe = *(float *)&m_RS[D3DRENDERSTATE_FOGTABLEEND];
			U2f( UC_FogRange, u_FogRange, fs, fe );
		}

		const PtWeatherState &W = g_PtWeather;
		int wx = 0;
		if ( W.bWorld && ( W.bLook || W.bVolume ) ) wx = ( m_RS[D3DRENDERSTATE_ALPHABLENDENABLE] && m_RS[D3DRENDERSTATE_DESTBLEND]==D3DBLEND_ONE ) ? 2 : 1;
		U1i( UC_WxMode, u_WxMode, wx );
		if ( wx ) {
			U3f( UC_WxTint, u_WxTint, W.Tint[0], W.Tint[1], W.Tint[2] );
			U4f( UC_WxFog, u_WxFog, W.Fog[0], W.Fog[1], W.Fog[2], W.Density );
		}

		m_bStateDirty = FALSE;
	}

	// IUnknown
	STDMETHODIMP_(HRESULT) QueryInterface( REFIID riid, LPVOID FAR * ppvObj ) override
	{
		if ( !ppvObj ) return E_POINTER;
		if ( riid==IID_IDirect3DDevice3 || riid==IID_IUnknown ) { *ppvObj = this; AddRef(); return D3D_OK; }
		*ppvObj = 0;
		return E_NOINTERFACE;
	}

	STDMETHODIMP_(HRESULT) GetCaps( LPD3DDEVICEDESC lpHW, LPD3DDEVICEDESC lpHEL ) override
	{
		if ( lpHW ) FillDeviceDesc( lpHW );
		if ( lpHEL ) { FillDeviceDesc( lpHEL ); lpHEL->dcmColorModel = 0; }
		return D3D_OK;
	}

	STDMETHODIMP_(HRESULT) EnumTextureFormats( LPD3DENUMPIXELFORMATSCALLBACK lpCallback, LPVOID lpArg ) override
	{
		static const DWORD fmts[][5] = {
			{ 16, 0xF800, 0x07E0, 0x001F, 0 },					// R5G6B5
			{ 16, 0x7C00, 0x03E0, 0x001F, 0 },					// X1R5G5B5
			{ 16, 0x7C00, 0x03E0, 0x001F, 0x8000 },				// A1R5G5B5
			{ 16, 0x0F00, 0x00F0, 0x000F, 0xF000 },				// A4R4G4B4
			{ 32, 0xFF0000, 0xFF00, 0xFF, 0 },					// X8R8G8B8
			{ 32, 0xFF0000, 0xFF00, 0xFF, 0xFF000000 },			// A8R8G8B8
		};
		for ( int i=0; i<6; i++ ) {
			PtFormat f;
			f.SetRGB( fmts[i][0], fmts[i][1], fmts[i][2], fmts[i][3], fmts[i][4] );
			DDPIXELFORMAT pf;
			f.ToDDPF( &pf );
			if ( lpCallback( &pf, lpArg )==D3DENUMRET_CANCEL ) break;
		}
		return D3D_OK;
	}

	STDMETHODIMP_(HRESULT) BeginScene() override { return D3D_OK; }
	STDMETHODIMP_(HRESULT) EndScene() override { return D3D_OK; }

	STDMETHODIMP_(HRESULT) AddViewport( LPDIRECT3DVIEWPORT3 ) override { return D3D_OK; }
	STDMETHODIMP_(HRESULT) DeleteViewport( LPDIRECT3DVIEWPORT3 lpVP ) override
	{
		if ( lpVP==m_pViewport && m_pViewport ) { m_pViewport->Release(); m_pViewport = 0; }
		return D3D_OK;
	}
	STDMETHODIMP_(HRESULT) SetCurrentViewport( LPDIRECT3DVIEWPORT3 lpVP ) override
	{
		if ( lpVP ) lpVP->AddRef();
		if ( m_pViewport ) m_pViewport->Release();
		m_pViewport = (PtViewport *)lpVP;
		m_bStateDirty = TRUE;
		return D3D_OK;
	}

	STDMETHODIMP_(HRESULT) SetRenderTarget( LPDIRECTDRAWSURFACE4 lpSurf, DWORD ) override
	{
		PtSurface *s = (PtSurface *)lpSurf;
		if ( !s || !s->MakeRenderTarget() ) return DDERR_INVALIDPARAMS;
		g_PtGL.pRenderTarget = s;
		PtGfx_BindRenderTarget( s );
		g_PtStats.RTSwitches++;
		m_bStateDirty = TRUE;
		return D3D_OK;
	}
	STDMETHODIMP_(HRESULT) GetRenderTarget( LPDIRECTDRAWSURFACE4 *lplpSurf ) override
	{
		if ( !lplpSurf ) return DDERR_INVALIDPARAMS;
		*lplpSurf = g_PtGL.pRenderTarget;
		if ( g_PtGL.pRenderTarget ) g_PtGL.pRenderTarget->AddRef();
		return D3D_OK;
	}

	STDMETHODIMP_(HRESULT) GetRenderState( D3DRENDERSTATETYPE rs, LPDWORD lpValue ) override
	{
		if ( !lpValue || (DWORD)rs>=PT_MAX_RS ) return DDERR_INVALIDPARAMS;
		*lpValue = m_RS[rs];
		return D3D_OK;
	}

	STDMETHODIMP_(HRESULT) SetRenderState( D3DRENDERSTATETYPE rs, DWORD value ) override
	{
		if ( (DWORD)rs>=PT_MAX_RS ) return D3D_OK;
		// fpsfix.md: the game sets the same states again around nearly every draw; an unchanged
		// value changes nothing (except the DirectX 5 states below, which write stage 0)
		if ( m_RS[rs]==value && rs!=D3DRENDERSTATE_TEXTUREHANDLE && rs!=D3DRENDERSTATE_TEXTUREMAG && rs!=D3DRENDERSTATE_TEXTUREMIN &&
			rs!=D3DRENDERSTATE_TEXTUREADDRESS && rs!=D3DRENDERSTATE_TEXTUREMAPBLEND ) return D3D_OK;
		m_RS[rs] = value;
		m_bStateDirty = TRUE;

		// DirectX 5 style states mapped onto texture stage 0
		switch ( rs ) {
		case D3DRENDERSTATE_TEXTUREHANDLE:
			SetTexture( 0, value ? (LPDIRECT3DTEXTURE2)(size_t)value : NULL );
			break;
		case D3DRENDERSTATE_TEXTUREMAG:
			m_TSS[0][D3DTSS_MAGFILTER] = (value==D3DFILTER_NEAREST) ? D3DTFG_POINT : D3DTFG_LINEAR;
			break;
		case D3DRENDERSTATE_TEXTUREMIN:
			m_TSS[0][D3DTSS_MINFILTER] = (value==D3DFILTER_NEAREST || value==D3DFILTER_MIPNEAREST) ? D3DTFN_POINT : D3DTFN_LINEAR;
			break;
		case D3DRENDERSTATE_TEXTUREADDRESS:
			m_TSS[0][D3DTSS_ADDRESSU] = m_TSS[0][D3DTSS_ADDRESSV] = value;
			break;
		case D3DRENDERSTATE_TEXTUREMAPBLEND:
			m_TSS[0][D3DTSS_COLORARG1] = m_TSS[0][D3DTSS_ALPHAARG1] = D3DTA_TEXTURE;
			m_TSS[0][D3DTSS_COLORARG2] = m_TSS[0][D3DTSS_ALPHAARG2] = D3DTA_DIFFUSE;
			switch ( value ) {
			case D3DTBLEND_DECAL: case D3DTBLEND_COPY:
				m_TSS[0][D3DTSS_COLOROP] = D3DTOP_SELECTARG1; m_TSS[0][D3DTSS_ALPHAOP] = D3DTOP_SELECTARG1; break;
			case D3DTBLEND_MODULATE:
				m_TSS[0][D3DTSS_COLOROP] = D3DTOP_MODULATE;   m_TSS[0][D3DTSS_ALPHAOP] = PT_ALPHAOP_TEXORDIFFUSE; break;
			case D3DTBLEND_MODULATEALPHA:
				m_TSS[0][D3DTSS_COLOROP] = D3DTOP_MODULATE;   m_TSS[0][D3DTSS_ALPHAOP] = D3DTOP_MODULATE; break;
			case D3DTBLEND_DECALALPHA:
				m_TSS[0][D3DTSS_COLOROP] = D3DTOP_BLENDTEXTUREALPHA; m_TSS[0][D3DTSS_ALPHAOP] = D3DTOP_SELECTARG2; break;
			case D3DTBLEND_ADD:
				m_TSS[0][D3DTSS_COLOROP] = D3DTOP_ADD;        m_TSS[0][D3DTSS_ALPHAOP] = D3DTOP_SELECTARG2; break;
			}
			break;
		}
		return D3D_OK;
	}

	STDMETHODIMP_(HRESULT) GetTextureStageState( DWORD stage, D3DTEXTURESTAGESTATETYPE type, LPDWORD lpValue ) override
	{
		if ( !lpValue || stage>=PT_MAX_STAGES || (DWORD)type>=PT_MAX_TSS ) return DDERR_INVALIDPARAMS;
		*lpValue = m_TSS[stage][type];
		return D3D_OK;
	}

	STDMETHODIMP_(HRESULT) SetTextureStageState( DWORD stage, D3DTEXTURESTAGESTATETYPE type, DWORD value ) override
	{
		if ( stage>=PT_MAX_STAGES || (DWORD)type>=PT_MAX_TSS ) return D3D_OK;
		if ( m_TSS[stage][type]==value && type!=D3DTSS_ADDRESS ) return D3D_OK;		// fpsfix.md
		m_TSS[stage][type] = value;
		if ( type==D3DTSS_ADDRESS ) m_TSS[stage][D3DTSS_ADDRESSU] = m_TSS[stage][D3DTSS_ADDRESSV] = value;
		m_bStateDirty = TRUE;
		return D3D_OK;
	}

	STDMETHODIMP_(HRESULT) GetTexture( DWORD stage, LPDIRECT3DTEXTURE2 *lplpTex ) override
	{
		if ( !lplpTex || stage>=PT_MAX_STAGES ) return DDERR_INVALIDPARAMS;
		*lplpTex = m_pTex[stage] ? &m_pTex[stage]->m_Texture : NULL;
		if ( *lplpTex ) (*lplpTex)->AddRef();
		return D3D_OK;
	}

	STDMETHODIMP_(HRESULT) SetTexture( DWORD stage, LPDIRECT3DTEXTURE2 lpTex ) override
	{
		if ( stage>=PT_MAX_STAGES ) return D3D_OK;
		PtSurface *s = lpTex ? ((PtTexture *)lpTex)->m_pSurface : NULL;
		if ( s==m_pTex[stage] ) return D3D_OK;					// fpsfix.md
		if ( s ) s->AddRef();
		if ( m_pTex[stage] ) m_pTex[stage]->Release();
		m_pTex[stage] = s;
		m_bStateDirty = TRUE;
		return D3D_OK;
	}

	STDMETHODIMP_(HRESULT) SetTransform( D3DTRANSFORMSTATETYPE, LPD3DMATRIX ) override { return D3D_OK; }

	void TraceDraw( GLenum mode, DWORD fvf, BYTE *v, DWORD count, int stride, int diffuseOfs, int nTex )
	{
		float minX = 1e9f, minY = 1e9f, maxX = -1e9f, maxY = -1e9f, minZ = 1e9f, maxZ = -1e9f, minW = 1e9f, maxW = -1e9f;
		for ( DWORD i=0; i<count; i++ ) {
			float *p = (float *)(v + i*stride);
			if ( p[0]<minX ) minX = p[0]; if ( p[0]>maxX ) maxX = p[0];
			if ( p[1]<minY ) minY = p[1]; if ( p[1]>maxY ) maxY = p[1];
			if ( p[2]<minZ ) minZ = p[2]; if ( p[2]>maxZ ) maxZ = p[2];
			if ( p[3]<minW ) minW = p[3]; if ( p[3]>maxW ) maxW = p[3];
		}
		DWORD c0 = diffuseOfs>=0 ? *(DWORD *)(v + diffuseOfs) : 0xFFFFFFFF;
		PtSurface *t = m_pTex[0];
		fprintf( g_PtTrace, "DRAW mode %d n %d fvf %X tex %d | xy %.0f,%.0f-%.0f,%.0f z %.3f..%.3f rhw %.4f..%.4f c0 %08X | tex0 %s %dx%d bpp %d a %X key %d | "
			"cop %d/%X/%X aop %d/%X/%X st1 %d | zen %d zf %d zw %d blend %d %d/%d atest %d %d/%d ckey %d fog %d/%d cull %d\n",
			mode, count, fvf, nTex, minX, minY, maxX, maxY, minZ, maxZ, minW, maxW, c0,
			t ? "yes" : "no", t ? t->Width() : 0, t ? t->Height() : 0, t ? t->m_Format.bpp : 0, t ? t->m_Format.mask[3] : 0, t ? t->m_bHasSrcKey : 0,
			m_TSS[0][D3DTSS_COLOROP], m_TSS[0][D3DTSS_COLORARG1], m_TSS[0][D3DTSS_COLORARG2],
			m_TSS[0][D3DTSS_ALPHAOP], m_TSS[0][D3DTSS_ALPHAARG1], m_TSS[0][D3DTSS_ALPHAARG2], m_TSS[1][D3DTSS_COLOROP],
			m_RS[D3DRENDERSTATE_ZENABLE], m_RS[D3DRENDERSTATE_ZFUNC], m_RS[D3DRENDERSTATE_ZWRITEENABLE],
			m_RS[D3DRENDERSTATE_ALPHABLENDENABLE], m_RS[D3DRENDERSTATE_SRCBLEND], m_RS[D3DRENDERSTATE_DESTBLEND],
			m_RS[D3DRENDERSTATE_ALPHATESTENABLE], m_RS[D3DRENDERSTATE_ALPHAFUNC], m_RS[D3DRENDERSTATE_ALPHAREF],
			m_RS[D3DRENDERSTATE_COLORKEYENABLE], m_RS[D3DRENDERSTATE_FOGENABLE], m_RS[D3DRENDERSTATE_FOGTABLEMODE], m_RS[D3DRENDERSTATE_CULLMODE] );
		PtGfx_TracePixels( "draw" );
	}

	STDMETHODIMP_(HRESULT) DrawPrimitive( D3DPRIMITIVETYPE type, DWORD fvf, LPVOID lpVerts, DWORD count, DWORD ) override
	{
		if ( !lpVerts || !count || !g_PtGL.pRenderTarget ) return D3D_OK;

		GLenum mode;
		switch ( type ) {
		case D3DPT_POINTLIST:		mode = GL_POINTS; break;
		case D3DPT_LINELIST:		mode = GL_LINES; break;
		case D3DPT_LINESTRIP:		mode = GL_LINE_STRIP; break;
		case D3DPT_TRIANGLESTRIP:	mode = GL_TRIANGLE_STRIP; break;
		case D3DPT_TRIANGLEFAN:		mode = GL_TRIANGLE_FAN; break;
		default:					mode = GL_TRIANGLES; break;
		}

		// vertex layout from the flexible vertex format
		int posSize = 0, offset = 0;
		if ( (fvf & D3DFVF_POSITION_MASK)==D3DFVF_XYZRHW ) posSize = 4;
		else if ( (fvf & D3DFVF_POSITION_MASK)==D3DFVF_XYZ ) posSize = 3;
		else return D3D_OK;					// untransformed formats are not used by the game
		offset = posSize*4;
		if ( fvf & D3DFVF_NORMAL ) offset += 12;
		if ( fvf & D3DFVF_RESERVED1 ) offset += 4;
		int diffuseOfs = -1, specularOfs = -1;
		if ( fvf & D3DFVF_DIFFUSE ) { diffuseOfs = offset; offset += 4; }
		if ( fvf & D3DFVF_SPECULAR ) { specularOfs = offset; offset += 4; }
		int nTex = (fvf & D3DFVF_TEXCOUNT_MASK) >> D3DFVF_TEXCOUNT_SHIFT;
		if ( nTex>PT_MAX_STAGES ) nTex = PT_MAX_STAGES;
		int texOfs = offset;
		int stride = offset + nTex*8;

		// a bound texture whose pixels changed since (Lock/Unlock) needs its upload (ApplyState):
		// the game setting the same texture again no longer marks the state dirty (fpsfix.md)
		if ( !m_bStateDirty )
			for ( int s=0; s<PT_MAX_STAGES; s++ )
				if ( m_pTex[s] && m_pTex[s]->NeedsUpload() ) { m_bStateDirty = TRUE; break; }
		if ( m_bStateDirty ) ApplyState();

		// shadows: keep caster triangles (characters while casting, the map while it
		// receives - for the next frame). Solid models write depth (the engine leaves
		// alpha blending on for them too); glows and other effects do not, or add
		// their colour (DESTBLEND ONE). Textures with alpha / colour key (leaves,
		// fences) are cut out in the shadow map too.
		if ( g_PtShadow.Role==PTSHADOW_CASTER || g_PtShadow.Role==PTSHADOW_RECEIVER ) {
			g_PtShadow.DbgDraws++;
			if ( g_PtShadow.bCamera && mode==GL_TRIANGLES && posSize==4 && m_RS[D3DRENDERSTATE_ZWRITEENABLE] &&
				!( m_RS[D3DRENDERSTATE_ALPHABLENDENABLE] && m_RS[D3DRENDERSTATE_DESTBLEND]==D3DBLEND_ONE ) ) {
				int tci = m_TSS[0][D3DTSS_TEXCOORDINDEX] & 0xFFFF;
				int uvOfs = tci<nTex ? texOfs + tci*8 : -1;
				PtSurface *t = m_pTex[0];
				GLuint cut = ( uvOfs>=0 && t && ( t->m_Format.mask[3] || t->m_bHasSrcKey ) ) ? t->GetGLTexture() : 0;
				PtShadow_Capture( (const BYTE *)lpVerts, count, stride, uvOfs, cut );
			}
			else g_PtShadow.DbgSkipped++;
		}
		ApplyShadow( posSize==4 );
		ApplyFogVolume( posSize==4 );

		// fpsfix.md: vertices go into the ring after the last draw's (start on a whole vertex, so
		// the draw can begin there); a full ring starts over in fresh storage (the GPU may still
		// be reading the old). A new buffer per draw was the most expensive call in the browser.
		glBindVertexArray( m_VAO );
		glBindBuffer( GL_ARRAY_BUFFER, m_VBO );
		DWORD bytes = (DWORD)stride*count;
		if ( bytes>m_RingCap/2 ) {
			while ( bytes>m_RingCap/2 ) m_RingCap *= 2;
			glBufferData( GL_ARRAY_BUFFER, m_RingCap, NULL, GL_STREAM_DRAW );
			m_RingOfs = 0;
		}
		DWORD ofs = ( m_RingOfs + stride - 1 )/stride*stride;
		if ( ofs + bytes > m_RingCap ) {
			glBufferData( GL_ARRAY_BUFFER, m_RingCap, NULL, GL_STREAM_DRAW );
			ofs = 0;
		}
		glBufferSubData( GL_ARRAY_BUFFER, ofs, bytes, lpVerts );
		m_RingOfs = ofs + bytes;

		// attribute layout: only when the vertex format changes (the device's own vertex array
		// keeps it; the constant values of unused attributes are set by nobody else)
		DWORD layout = ( fvf & 0xFFFF ) | ( (DWORD)stride<<16 );
		if ( layout!=m_Layout ) {
			m_Layout = layout;
			glEnableVertexAttribArray( 0 );
			glVertexAttribPointer( 0, posSize, GL_FLOAT, GL_FALSE, stride, (void *)0 );
			if ( posSize==3 ) glVertexAttrib4f( 0, 0, 0, 0, 1 );
			if ( diffuseOfs>=0 ) { glEnableVertexAttribArray( 1 ); glVertexAttribPointer( 1, 4, GL_UNSIGNED_BYTE, GL_TRUE, stride, (void *)(size_t)diffuseOfs ); }
			else { glDisableVertexAttribArray( 1 ); glVertexAttrib4f( 1, 1, 1, 1, 1 ); }
			if ( specularOfs>=0 ) { glEnableVertexAttribArray( 2 ); glVertexAttribPointer( 2, 4, GL_UNSIGNED_BYTE, GL_TRUE, stride, (void *)(size_t)specularOfs ); }
			else { glDisableVertexAttribArray( 2 ); glVertexAttrib4f( 2, 0, 0, 0, 1 ); }
			for ( int t=0; t<PT_MAX_STAGES; t++ ) {
				if ( t<nTex ) { glEnableVertexAttribArray( 3+t ); glVertexAttribPointer( 3+t, 2, GL_FLOAT, GL_FALSE, stride, (void *)(size_t)(texOfs + t*8) ); }
				else { glDisableVertexAttribArray( 3+t ); glVertexAttrib4f( 3+t, 0, 0, 0, 1 ); }
			}
		}

		// widescreen.md round 5: one flat 2D quad (z 0, rhw 1: a window piece, an icon) - its
		// texture range, so the scaled (sharp-bilinear) sampling stays inside its own part of the
		// texture. Anything else: no box (the shader then only keeps inside the whole texture).
		{
			float box[4] = { 0, 0, 0, 0 };
			int tci0 = m_TSS[0][D3DTSS_TEXCOORDINDEX] & 0xFFFF;
			if ( posSize==4 && count<=6 && tci0<nTex && m_pTex[0] ) {
				float u0 = 1e9f, v0 = 1e9f, u1 = -1e9f, v1 = -1e9f;
				BOOL bFlat = TRUE;
				for ( DWORD k=0; k<count; k++ ) {
					const float *p = (const float *)( (const BYTE *)lpVerts + k*stride );
					if ( p[2]!=0.0f || p[3]!=1.0f ) { bFlat = FALSE; break; }
					const float *uv = (const float *)( (const BYTE *)lpVerts + k*stride + texOfs + tci0*8 );
					if ( uv[0]<u0 ) u0 = uv[0];
					if ( uv[0]>u1 ) u1 = uv[0];
					if ( uv[1]<v0 ) v0 = uv[1];
					if ( uv[1]>v1 ) v1 = uv[1];
				}
				if ( bFlat && u1>u0 && v1>v0 ) { box[0] = u0; box[1] = v0; box[2] = u1; box[3] = v1; }
			}
			U4f( UC_UVBox, u_UVBox, box[0], box[1], box[2], box[3] );
		}

		glDrawArrays( mode, ofs/stride, count );
		g_PtStats.Draws++;
		g_PtStats.Verts += count;
		if ( g_PtTrace ) TraceDraw( mode, fvf, (BYTE *)lpVerts, count, stride, diffuseOfs, nTex );
		g_PtGL.pRenderTarget->m_bGPUNewer = TRUE;
		return D3D_OK;
	}
};

// Clips to the game's current viewport, as its own draws are (weather draws).
void PtGfx_ScissorToViewport()
{
	PtDevice *d = g_PtGL.pDevice;
	if ( d && d->m_pViewport && d->m_pViewport->m_VP.dwWidth ) {
		const D3DVIEWPORT2 &vp = d->m_pViewport->m_VP;
		glEnable( GL_SCISSOR_TEST );
		PtGfx_Scissor( vp.dwX, vp.dwY, vp.dwWidth, vp.dwHeight );
	}
	else glDisable( GL_SCISSOR_TEST );
}

void PtGfx_InvalidateDeviceState()
{
	if ( g_PtGL.pDevice ) g_PtGL.pDevice->m_bStateDirty = TRUE;
}

// A model drawn mirrored (a negative scale: the Martial Artist's left vambrace) has its
// triangles' winding reversed: culling the usual side would show its inside. While on,
// clockwise and counter-clockwise culling swap.
int g_PtGfxCullInvert = 0;
void PtGfx_SetCullInvert( BOOL bOn )
{
	if ( g_PtGfxCullInvert==( bOn ? 1 : 0 ) ) return;
	g_PtGfxCullInvert = bOn ? 1 : 0;
	PtGfx_InvalidateDeviceState();
}

//////////////////////////////////////////////////////////////////////////////
// IDirect3D3
//////////////////////////////////////////////////////////////////////////////
class PtD3D : public PtStub_IDirect3D3 {
public:
	STDMETHODIMP_(HRESULT) QueryInterface( REFIID riid, LPVOID FAR * ppvObj ) override
	{
		if ( !ppvObj ) return E_POINTER;
		if ( riid==IID_IDirect3D3 || riid==IID_IUnknown ) { *ppvObj = this; AddRef(); return D3D_OK; }
		*ppvObj = 0;
		return E_NOINTERFACE;
	}

	STDMETHODIMP_(HRESULT) EnumDevices( LPD3DENUMDEVICESCALLBACK lpCallback, LPVOID lpArg ) override
	{
		D3DDEVICEDESC hw, hel;
		FillDeviceDesc( &hw );
		FillDeviceDesc( &hel );
		hel.dcmColorModel = 0;
		GUID guid = IID_IDirect3DHALDevice;
		char szDesc[] = "ptgfx OpenGL", szName[] = "ptgfx HAL";
		lpCallback( &guid, szDesc, szName, &hw, &hel, lpArg );
		return D3D_OK;
	}

	STDMETHODIMP_(HRESULT) CreateDevice( REFCLSID, LPDIRECTDRAWSURFACE4 lpTarget, LPDIRECT3DDEVICE3 *lplpDevice, LPUNKNOWN ) override
	{
		if ( !lplpDevice ) return DDERR_INVALIDPARAMS;
		*lplpDevice = 0;
		if ( !g_PtGL.bContext ) { PtGL_Log( "CreateDevice before SetCooperativeLevel (no OpenGL context)" ); return DDERR_GENERIC; }
		PtSurface *pTarget = (PtSurface *)lpTarget;
		if ( pTarget && pTarget->MakeRenderTarget() ) {
			g_PtGL.pRenderTarget = pTarget;
			if ( !g_PtGL.pBack ) g_PtGL.pBack = pTarget;
			PtGfx_BindRenderTarget( pTarget );
		}
		PtDevice *pDev = new PtDevice;
		if ( !pDev->Init() ) { pDev->Release(); return DDERR_GENERIC; }
		g_PtGL.pDevice = pDev;
		*lplpDevice = pDev;
		return D3D_OK;
	}

	STDMETHODIMP_(HRESULT) CreateViewport( LPDIRECT3DVIEWPORT3 *lplpVP, LPUNKNOWN ) override
	{
		if ( !lplpVP ) return DDERR_INVALIDPARAMS;
		*lplpVP = new PtViewport;
		return D3D_OK;
	}

	STDMETHODIMP_(HRESULT) EnumZBufferFormats( REFCLSID, LPD3DENUMPIXELFORMATSCALLBACK lpCallback, LPVOID lpArg ) override
	{
		static const DWORD depths[] = { 24, 16 };
		for ( int i=0; i<2; i++ ) {
			DDPIXELFORMAT pf;
			ZeroMemory( &pf, sizeof(pf) );
			pf.dwSize = sizeof(pf);
			pf.dwFlags = DDPF_ZBUFFER;
			pf.dwZBufferBitDepth = depths[i];
			pf.dwZBitMask = depths[i]==24 ? 0xFFFFFF : 0xFFFF;
			if ( lpCallback( &pf, lpArg )==D3DENUMRET_CANCEL ) break;
		}
		return D3D_OK;
	}
};

IDirect3D3 *PtGfx_CreateD3D()
{
	return new PtD3D;
}
