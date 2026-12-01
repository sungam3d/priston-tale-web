// ptgfx_stats.h - every GL call ptgfx makes goes through here (browser build). Included at the
// end of ptgfx_internal.h. Two jobs (fpsfix.md):
//
// 1. A state cache: a call that would set GL state to what it already is (enable/disable,
//    depth, blend, cull, colour mask, scissor, viewport, program, texture and buffer bindings,
//    texture filters/wraps) is dropped. In a browser every GL call is checked by WebGL and sent
//    to the GPU process; the game re-applied all of its state before nearly every one of its
//    ~5000 draws a frame, and the GPU process could not keep up (the page got its next display
//    refresh late: 35-58 Hz on a 175 Hz monitor). Correct only because ALL of ptgfx's GL calls
//    pass through these wrappers - a direct call to a state function elsewhere must not happen.
//    Deleting an object forgets it (ids are reused).
// 2. Counters for the performance overlay (ptperf.h, web\perf.js): calls actually sent.
//
// The wrappers are function-like macros: "(glTexImage2D)( ... )" (name in brackets) calls the
// real function, as the wrappers themselves do.
#pragma once
#ifdef PT_WEB
#include "../ptplatform/ptperf.h"

#define PTGLC_UNKNOWN	0xFFFFFFFFu

struct PtGLCache {
	signed char	Cap[5];				// GL_DEPTH_TEST, CULL_FACE, BLEND, SCISSOR_TEST, POLYGON_OFFSET_FILL (-1 unknown)
	GLenum		DepthFunc, CullFace, FrontFace, BlendS, BlendD;
	int			DepthMask, ColorMask;
	BOOL		bScissor, bViewport;
	GLint		Scissor[4], Viewport[4];
	GLuint		Prog, VAO, ArrayBuf, DrawFB, ReadFB;
	int			Unit;
	GLuint		Tex[32];				// GL_TEXTURE_2D bound on each unit
};
extern PtGLCache g_PtGLC;
void PtGLCache_Reset();				// everything unknown (ptgfx_surface.cpp; also the starting state)

static inline int PtGLCapIndex( GLenum cap )
{
	switch ( cap ) {
	case GL_DEPTH_TEST: return 0; case GL_CULL_FACE: return 1; case GL_BLEND: return 2;
	case GL_SCISSOR_TEST: return 3; case GL_POLYGON_OFFSET_FILL: return 4;
	}
	return -1;
}
#define PTGLC_SKIP()	( g_PtPerf[PTP_GLSKIP]++, (void)0 )

static inline void PtPerf_glEnable( GLenum cap )
{
	int i = PtGLCapIndex( cap );
	if ( i>=0 ) { if ( g_PtGLC.Cap[i]==1 ) { PTGLC_SKIP(); return; } g_PtGLC.Cap[i] = 1; }
	(glEnable)( cap );
}
static inline void PtPerf_glDisable( GLenum cap )
{
	int i = PtGLCapIndex( cap );
	if ( i>=0 ) { if ( g_PtGLC.Cap[i]==0 ) { PTGLC_SKIP(); return; } g_PtGLC.Cap[i] = 0; }
	(glDisable)( cap );
}
static inline void PtPerf_glDepthFunc( GLenum f ) { if ( g_PtGLC.DepthFunc==f ) { PTGLC_SKIP(); return; } g_PtGLC.DepthFunc = f; (glDepthFunc)( f ); }
static inline void PtPerf_glDepthMask( GLboolean m ) { if ( g_PtGLC.DepthMask==(int)m ) { PTGLC_SKIP(); return; } g_PtGLC.DepthMask = m; (glDepthMask)( m ); }
static inline void PtPerf_glCullFace( GLenum m ) { if ( g_PtGLC.CullFace==m ) { PTGLC_SKIP(); return; } g_PtGLC.CullFace = m; (glCullFace)( m ); }
static inline void PtPerf_glFrontFace( GLenum m ) { if ( g_PtGLC.FrontFace==m ) { PTGLC_SKIP(); return; } g_PtGLC.FrontFace = m; (glFrontFace)( m ); }
static inline void PtPerf_glBlendFunc( GLenum s, GLenum d )
{
	if ( g_PtGLC.BlendS==s && g_PtGLC.BlendD==d ) { PTGLC_SKIP(); return; }
	g_PtGLC.BlendS = s; g_PtGLC.BlendD = d;
	(glBlendFunc)( s, d );
}
static inline void PtPerf_glColorMask( GLboolean r, GLboolean g, GLboolean b, GLboolean a )
{
	int m = (r?1:0) | (g?2:0) | (b?4:0) | (a?8:0);
	if ( g_PtGLC.ColorMask==m ) { PTGLC_SKIP(); return; }
	g_PtGLC.ColorMask = m;
	(glColorMask)( r, g, b, a );
}
static inline void PtPerf_glScissor( GLint x, GLint y, GLsizei w, GLsizei h )
{
	GLint *s = g_PtGLC.Scissor;
	if ( g_PtGLC.bScissor && s[0]==x && s[1]==y && s[2]==w && s[3]==h ) { PTGLC_SKIP(); return; }
	s[0] = x; s[1] = y; s[2] = w; s[3] = h; g_PtGLC.bScissor = TRUE;
	(glScissor)( x, y, w, h );
}
static inline void PtPerf_glViewport( GLint x, GLint y, GLsizei w, GLsizei h )
{
	GLint *v = g_PtGLC.Viewport;
	if ( g_PtGLC.bViewport && v[0]==x && v[1]==y && v[2]==w && v[3]==h ) { PTGLC_SKIP(); return; }
	v[0] = x; v[1] = y; v[2] = w; v[3] = h; g_PtGLC.bViewport = TRUE;
	(glViewport)( x, y, w, h );
}
static inline void PtPerf_glUseProgram( GLuint prog )
{
	if ( g_PtGLC.Prog==prog ) { PTGLC_SKIP(); return; }
	g_PtGLC.Prog = prog;
	g_PtPerf[PTP_PROG]++;
	(glUseProgram)( prog );
}
static inline void PtPerf_glBindVertexArray( GLuint vao ) { if ( g_PtGLC.VAO==vao ) { PTGLC_SKIP(); return; } g_PtGLC.VAO = vao; (glBindVertexArray)( vao ); }
static inline void PtPerf_glBindBuffer( GLenum target, GLuint buf )
{
	if ( target==GL_ARRAY_BUFFER ) { if ( g_PtGLC.ArrayBuf==buf ) { PTGLC_SKIP(); return; } g_PtGLC.ArrayBuf = buf; }
	(glBindBuffer)( target, buf );
}
static inline void PtPerf_glBindFramebuffer( GLenum target, GLuint fb )
{
	if ( target==GL_FRAMEBUFFER ) {
		if ( g_PtGLC.DrawFB==fb && g_PtGLC.ReadFB==fb ) { PTGLC_SKIP(); return; }
		g_PtGLC.DrawFB = g_PtGLC.ReadFB = fb;
	}
	else if ( target==GL_DRAW_FRAMEBUFFER ) { if ( g_PtGLC.DrawFB==fb ) { PTGLC_SKIP(); return; } g_PtGLC.DrawFB = fb; }
	else if ( target==GL_READ_FRAMEBUFFER ) { if ( g_PtGLC.ReadFB==fb ) { PTGLC_SKIP(); return; } g_PtGLC.ReadFB = fb; }
	g_PtPerf[PTP_FBOBIND]++;
	(glBindFramebuffer)( target, fb );
}
static inline void PtPerf_glActiveTexture( GLenum unit )
{
	int u = (int)( unit - GL_TEXTURE0 ) & 31;
	if ( g_PtGLC.Unit==u ) { PTGLC_SKIP(); return; }
	g_PtGLC.Unit = u;
	(glActiveTexture)( unit );
}
static inline void PtPerf_glBindTexture( GLenum target, GLuint tex )
{
	if ( target==GL_TEXTURE_2D && g_PtGLC.Unit>=0 ) {		// unit unknown: nothing to compare with
		if ( g_PtGLC.Tex[g_PtGLC.Unit]==tex ) { PTGLC_SKIP(); return; }
		g_PtGLC.Tex[g_PtGLC.Unit] = tex;
	}
	g_PtPerf[PTP_TEXBIND]++;
	(glBindTexture)( target, tex );
}

static inline void PtPerf_glDrawArrays( GLenum mode, GLint first, GLsizei count )
{
	g_PtPerf[PTP_DRAWS]++;
	g_PtPerf[PTP_VERTS] += count;
	if ( mode==GL_TRIANGLES ) g_PtPerf[PTP_TRIS] += count/3;
	else if ( ( mode==GL_TRIANGLE_STRIP || mode==GL_TRIANGLE_FAN ) && count>2 ) g_PtPerf[PTP_TRIS] += count-2;
	(glDrawArrays)( mode, first, count );
}
static inline void PtPerf_glBufferData( GLenum target, GLsizeiptr size, const void *data, GLenum usage )
{
	if ( data ) g_PtPerf[PTP_BUFKB] += size/1024.0;
	(glBufferData)( target, size, data, usage );
}
static inline void PtPerf_glBufferSubData( GLenum target, GLintptr ofs, GLsizeiptr size, const void *data )
{
	g_PtPerf[PTP_BUFKB] += size/1024.0;
	(glBufferSubData)( target, ofs, size, data );
}
static inline void PtPerf_glTexSubImage2D( GLenum target, GLint level, GLint x, GLint y, GLsizei w, GLsizei h, GLenum format, GLenum type, const void *pixels )
{
	g_PtPerf[PTP_TEXUP]++;
	g_PtPerf[PTP_TEXUPKB] += (double)w*h*4/1024.0;
	(glTexSubImage2D)( target, level, x, y, w, h, format, type, pixels );
}
static inline void PtPerf_glReadPixels( GLint x, GLint y, GLsizei w, GLsizei h, GLenum format, GLenum type, void *pixels )
{
	double t = PtPerf_Now();
	(glReadPixels)( x, y, w, h, format, type, pixels );
	g_PtPerf[PTP_READBACK] += PtPerf_Now() - t;
	g_PtPerf[PTP_READS]++;
	g_PtPerf[PTP_READKB] += (double)w*h*4/1024.0;
}
static inline void PtPerf_glClear( GLbitfield mask ) { g_PtPerf[PTP_CLEARS]++; (glClear)( mask ); }

// out of line (ptgfx_surface.cpp): per-object bookkeeping
void PtPerf_glTexParameteri( GLenum target, GLenum pname, GLint value );		// cached per texture
void PtPerf_glTexImage2D( GLenum target, GLint level, GLint ifmt, GLsizei w, GLsizei h, GLint border, GLenum format, GLenum type, const void *pixels );
void PtPerf_glDeleteTextures( GLsizei n, const GLuint *tex );
void PtPerf_glDeleteBuffers( GLsizei n, const GLuint *buf );
void PtPerf_glDeleteVertexArrays( GLsizei n, const GLuint *vao );
void PtPerf_glDeleteFramebuffers( GLsizei n, const GLuint *fb );
void PtPerf_glDeleteProgram( GLuint prog );
void PtPerf_glBindRenderbuffer( GLenum target, GLuint rb );
void PtPerf_glRenderbufferStorage( GLenum target, GLenum ifmt, GLsizei w, GLsizei h );
void PtPerf_glDeleteRenderbuffers( GLsizei n, const GLuint *rb );

#define glEnable(...)				PtPerf_glEnable( __VA_ARGS__ )
#define glDisable(...)				PtPerf_glDisable( __VA_ARGS__ )
#define glDepthFunc(...)			PtPerf_glDepthFunc( __VA_ARGS__ )
#define glDepthMask(...)			PtPerf_glDepthMask( __VA_ARGS__ )
#define glCullFace(...)				PtPerf_glCullFace( __VA_ARGS__ )
#define glFrontFace(...)			PtPerf_glFrontFace( __VA_ARGS__ )
#define glBlendFunc(...)			PtPerf_glBlendFunc( __VA_ARGS__ )
#define glColorMask(...)			PtPerf_glColorMask( __VA_ARGS__ )
#define glScissor(...)				PtPerf_glScissor( __VA_ARGS__ )
#define glViewport(...)				PtPerf_glViewport( __VA_ARGS__ )
#define glUseProgram(...)			PtPerf_glUseProgram( __VA_ARGS__ )
#define glBindVertexArray(...)		PtPerf_glBindVertexArray( __VA_ARGS__ )
#define glBindBuffer(...)			PtPerf_glBindBuffer( __VA_ARGS__ )
#define glBindFramebuffer(...)		PtPerf_glBindFramebuffer( __VA_ARGS__ )
#define glActiveTexture(...)		PtPerf_glActiveTexture( __VA_ARGS__ )
#define glBindTexture(...)			PtPerf_glBindTexture( __VA_ARGS__ )
#define glDrawArrays(...)			PtPerf_glDrawArrays( __VA_ARGS__ )
#define glBufferData(...)			PtPerf_glBufferData( __VA_ARGS__ )
#define glBufferSubData(...)		PtPerf_glBufferSubData( __VA_ARGS__ )
#define glTexSubImage2D(...)		PtPerf_glTexSubImage2D( __VA_ARGS__ )
#define glReadPixels(...)			PtPerf_glReadPixels( __VA_ARGS__ )
#define glClear(...)				PtPerf_glClear( __VA_ARGS__ )
#define glTexParameteri(...)		PtPerf_glTexParameteri( __VA_ARGS__ )
#define glTexImage2D(...)			PtPerf_glTexImage2D( __VA_ARGS__ )
#define glDeleteTextures(...)		PtPerf_glDeleteTextures( __VA_ARGS__ )
#define glDeleteBuffers(...)		PtPerf_glDeleteBuffers( __VA_ARGS__ )
#define glDeleteVertexArrays(...)	PtPerf_glDeleteVertexArrays( __VA_ARGS__ )
#define glDeleteFramebuffers(...)	PtPerf_glDeleteFramebuffers( __VA_ARGS__ )
#define glDeleteProgram(...)		PtPerf_glDeleteProgram( __VA_ARGS__ )
#define glBindRenderbuffer(...)		PtPerf_glBindRenderbuffer( __VA_ARGS__ )
#define glRenderbufferStorage(...)	PtPerf_glRenderbufferStorage( __VA_ARGS__ )
#define glDeleteRenderbuffers(...)	PtPerf_glDeleteRenderbuffers( __VA_ARGS__ )

#endif
