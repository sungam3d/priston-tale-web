// ptperf.h - frame timing and renderer counters for the page's performance overlay
// (web\perf.js, notes in fpsfix.md). Browser build only: elsewhere PTPERF_* compile to nothing.
//
// The game fills g_PtPerf during a frame; PtPerf_FrameMark (once per frame, from
// PtPlat_PumpEvents) hands the finished frame to the page (Module.ptPerfFrame) and clears the
// per-frame slots. The page shows them; it never calls into the game.
//
// KEEP IN STEP with the NAMES list in web\perf.js (same order): the page checks the count.
#pragma once

enum PtPerfSlot {
	// ---- per frame, cleared at each frame mark: times in ms ----
	PTP_FRAME,			// the whole frame, frame mark to frame mark
	PTP_YIELD,			// the browser's turn at the frame mark (emscripten_sleep(0) in PtPlat_PumpEvents)
	PTP_SWAP,			// the browser's turn inside SDL_GL_SwapWindow (the SDL port yields there too)
	PTP_INPUT,			// SDL input + queued Win32 messages (socket events) after the yield
	PTP_LOGIC,			// PlayD3D's game ticks (70 a second), less any waits inside
	PTP_RENDER,			// PlayD3D after the ticks: draws the frame (includes present, text, shadows), less waits
	PTP_NET,			// PlayRecvMessageQue
	PTP_LIMIT,			// PlayD3D's frame cap: sleeping until the next tick is due
	PTP_SLEEP,			// other Sleep() calls on the main thread
	PTP_FILEWAIT,		// waiting for a game file to download (ptwin_fs)
	PTP_OTHERWAIT,		// waiting on locks, sockets, WaitMessage, PtWin_Yield
	PTP_PRESENT,		// PtGfx_Present, less the swap (part of render)
	PTP_TEXT,			// text: rasterizing glyphs + the text layer upload (part of render)
	PTP_SHADOW,			// building the shadow maps (part of render)
	PTP_UPLOAD,			// textures: converting + uploading the game's surfaces (GetGLTexture)
	PTP_READBACK,		// glReadPixels (the CPU waits for the GPU to finish)
	// ---- per frame counts ----
	PTP_TICKS,			// game ticks run this frame
	PTP_DRAWS,			// glDrawArrays calls (3D, 2D quads, shadows, weather)
	PTP_VERTS,
	PTP_TRIS,
	PTP_BLITS,			// DirectDraw Blt/BltFast the game did
	PTP_FILLS,			// colour fills / clears of the game's surfaces
	PTP_TEXTCALLS,		// TextOut / DrawText calls
	PTP_TEXUP,			// texture uploads (glTexImage2D/glTexSubImage2D with pixels)
	PTP_TEXUPKB,
	PTP_BUFKB,			// vertex data sent (glBufferData)
	PTP_READS,			// read-backs
	PTP_READKB,
	PTP_RTSW,			// render target switches (device SetRenderTarget)
	PTP_FBOBIND,		// glBindFramebuffer
	PTP_PROG,			// glUseProgram
	PTP_TEXBIND,		// glBindTexture
	PTP_CLEARS,			// glClear
	PTP_GLSKIP,			// GL calls the state cache dropped (ptgfx_stats.h)
	PTP_NFRAME,
	// ---- state, kept between frames ----
	PTP_TEXMB = PTP_NFRAME,	// texture memory allocated (estimate: width x height x 4 per level)
	PTP_TEXCOUNT,
	PTP_RBMB,			// renderbuffer memory (depth buffers)
	PTP_GAMEW, PTP_GAMEH,	// game size (widescreen.md)
	PTP_GPUW, PTP_GPUH,		// GPU size of the back buffer
	PTP_SHADOWMAP,		// near shadow map size (0 = off this frame)
	PTP_FARMAP,			// far shadow map size (0 = none)
	PTP_VIEWCELLS,		// draw distance setting (map cells; 0 = the game's own)
	PTP_GAMEMODE,		// 1 = opening/login, 2 = in the world
	PTP_HEAPMB,			// wasm memory size
	PTP_HEAPTOPMB,		// wasm memory in use (top of the heap)
	PTP_COUNT
};

#ifdef PT_WEB
#ifdef __cplusplus
extern "C" {
#endif
extern double g_PtPerf[PTP_COUNT];
extern int g_PtPerfPresents;					// frames shown (PtGL_SwapBuffers); a frame mark with none adds on to the next
double	PtPerf_Now( void );						// ms (performance.now)
void	PtPerf_FrameMark( void );				// once per frame
void	PtPerf_Sleep( int ms, int slot );		// emscripten_sleep, its time added to slot
// GPU timing (Module.ptPerfGpu): 0 = the frame's GL work starts (after the frame mark's yield),
// 1 = it ends (before the swap's yield). Kept inside one browser task, so the timer query sees
// the frame's commands back to back and not the GPU idling while the page yields.
void	PtPerf_GpuMark( int bEnd );
#ifdef __cplusplus
}

// time spent waiting (not working) so far this frame: taken off the timed sections
static inline double PtPerf_Waits()
{
	return g_PtPerf[PTP_SWAP] + g_PtPerf[PTP_LIMIT] + g_PtPerf[PTP_SLEEP] + g_PtPerf[PTP_FILEWAIT] + g_PtPerf[PTP_OTHERWAIT];
}
// Adds the time until the end of the scope to a slot, less waits inside it. Nested timers on
// the same slot count once (the outer one).
struct PtPerfTimer {
	int slot; double t0, w0;
	static int &Depth( int s ) { static int d[PTP_NFRAME]; return d[s]; }
	PtPerfTimer( int s ) : slot( s ), t0( 0 ), w0( 0 ) { if ( Depth( s )++==0 ) { t0 = PtPerf_Now(); w0 = PtPerf_Waits(); } }
	~PtPerfTimer() { if ( --Depth( slot )==0 ) g_PtPerf[slot] += ( PtPerf_Now()-t0 ) - ( PtPerf_Waits()-w0 ); }
};
#define PTPERF_CAT2(a,b)	a##b
#define PTPERF_CAT(a,b)		PTPERF_CAT2(a,b)
#define PTPERF_TIME(slot)	PtPerfTimer PTPERF_CAT( ptPerfTimer_, __LINE__ )( slot )
#endif
#define PTPERF_ADD(slot,v)	( g_PtPerf[slot] += (v) )
#define PTPERF_SET(slot,v)	( g_PtPerf[slot] = (v) )

#else
#define PTPERF_TIME(slot)
#define PTPERF_ADD(slot,v)	((void)0)
#define PTPERF_SET(slot,v)	((void)0)
#endif
