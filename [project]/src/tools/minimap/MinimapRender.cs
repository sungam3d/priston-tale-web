// MinimapRender - draws a field's minimap from its stage file: a top-down orthographic render
// of the .smd stage with its textures and baked vertex colours, covering StageMapRect the way
// the client draws the minimap (playsub.cpp DrawFieldMap: image top = the rect's largest z).
//
//   MinimapRender.exe <data root> <stage .smd> <out .jpg> [size=1024] [roof=0|1] [quality=88]
//
// roof=1 (indoor maps: caves, dungeons with a ceiling): at each pixel the lowest face pointing
// down hides everything above it, so the floor shows instead of the roof.
// Build and run for every field: tools\minimap\render_all.ps1 (minimap.md).
using System;
using System.Collections.Generic;
using System.Drawing;
using System.Drawing.Imaging;
using System.IO;
using System.Linq;
using System.Runtime.InteropServices;
using System.Text;

class Tex
{
	public int W, H;
	public uint[][] Mip;		// ARGB, level 0 = full size
	public int[] MW, MH;
	public bool HasAlpha;
}

class Mat
{
	public bool Visible;
	public int Blend;
	public bool TwoSide;
	public float Transparency;
	public bool Floor;						// SMMAT_STAT_CHECK_FACE: walkable
	public Tex Tex;
	public string Name;
}

static class MinimapRender
{
	static string DataRoot;
	static Dictionary<string, Tex> s_Tex = new Dictionary<string, Tex>( StringComparer.OrdinalIgnoreCase );
	static int s_Missing;

	const int HEADER_SIZE = 556;			// smDFILE_HEADER
	const int CLASS_SIZE = 262260;			// smSTAGE3D, 32-bit layout
	const int MATGROUP_SIZE = 88;			// smMATERIAL_GROUP, 32-bit layout
	const int MATERIAL_SIZE = 320;			// smMATERIAL, 32-bit layout
	const int CEILING_NY = 4096;			// VectNormal[1] above this: the face points down

	static int I32( byte[] b, int o ) { return BitConverter.ToInt32( b, o ); }
	static uint U32( byte[] b, int o ) { return BitConverter.ToUInt32( b, o ); }
	static short I16( byte[] b, int o ) { return BitConverter.ToInt16( b, o ); }
	static float F32( byte[] b, int o ) { return BitConverter.ToSingle( b, o ); }

	static string CStr( byte[] b, ref int p, int end )
	{
		int s = p;
		while ( p<end && b[p]!=0 ) p++;
		string r = Encoding.GetEncoding( 949 ).GetString( b, s, p-s );
		p++;
		return r;
	}

	// ---------------------------------------------------------------- textures

	static uint[] FromBitmap( Bitmap bm )
	{
		var r = new Rectangle( 0, 0, bm.Width, bm.Height );
		var d = bm.LockBits( r, ImageLockMode.ReadOnly, PixelFormat.Format32bppArgb );
		var px = new uint[ bm.Width*bm.Height ];
		var row = new int[ bm.Width ];
		for ( int y=0; y<bm.Height; y++ ) {
			Marshal.Copy( d.Scan0 + y*d.Stride, row, 0, bm.Width );
			Buffer.BlockCopy( row, 0, px, y*bm.Width*4, bm.Width*4 );
		}
		bm.UnlockBits( d );
		return px;
	}

	static uint[] DecodeTga( byte[] b, out int w, out int h )
	{
		w = h = 0;
		if ( b.Length<18 ) return null;
		if ( b[0]=='G' && b[1]=='8' ) {			// header hidden: the marker replaces id length and colour map type
			for ( int i=0; i<18; i++ ) b[i] = (byte)( b[i]-i*i );
			b[0] = 0; b[1] = 0;
		}
		int idLen = b[0], cmType = b[1], type = b[2];
		int cmLen = BitConverter.ToUInt16( b, 5 ), cmBits = b[7];
		w = BitConverter.ToUInt16( b, 12 ); h = BitConverter.ToUInt16( b, 14 );
		int bpp = b[16], desc = b[17];
		if ( w<=0 || h<=0 || w>8192 || h>8192 ) return null;
		int p = 18+idLen;
		uint[] pal = null;
		if ( cmType==1 ) {
			pal = new uint[ cmLen ];
			int cb = (cmBits+7)/8;
			for ( int i=0; i<cmLen; i++, p+=cb )
				pal[i] = cb>=3 ? (uint)( (cb==4 ? b[p+3] : 255)<<24 | b[p+2]<<16 | b[p+1]<<8 | b[p] ) : 0xFF000000;
		}
		int bytes = (bpp+7)/8;
		var px = new uint[ w*h ];
		bool rle = type>=9;
		int n = 0, total = w*h;
		Func<int, uint> read = q => {
			if ( pal!=null ) { int k = bytes==2 ? BitConverter.ToUInt16( b, q ) : b[q]; return k<pal.Length ? pal[k] : 0xFF000000; }
			if ( bytes==1 ) return (uint)( 0xFF000000 | b[q]<<16 | b[q]<<8 | b[q] );
			if ( bytes==2 ) { int v = BitConverter.ToUInt16( b, q ); return (uint)( 0xFF000000 | ((v>>10)&31)*255/31<<16 | ((v>>5)&31)*255/31<<8 | (v&31)*255/31 ); }
			return (uint)( (bytes==4 ? b[q+3] : 255)<<24 | b[q+2]<<16 | b[q+1]<<8 | b[q] );
		};
		try {
			while ( n<total ) {
				if ( rle ) {
					int c = b[p++];
					int cnt = (c&0x7F)+1;
					if ( (c&0x80)!=0 ) { uint v = read( p ); p += bytes; for ( int i=0; i<cnt && n<total; i++ ) px[n++] = v; }
					else for ( int i=0; i<cnt && n<total; i++ ) { px[n++] = read( p ); p += bytes; }
				}
				else { px[n++] = read( p ); p += bytes; }
			}
		}
		catch ( IndexOutOfRangeException ) { }
		catch ( ArgumentException ) { }
		if ( (desc&0x20)==0 ) {				// bottom-up
			var t = new uint[ w ];
			for ( int y=0; y<h/2; y++ ) {
				Array.Copy( px, y*w, t, 0, w );
				Array.Copy( px, (h-1-y)*w, px, y*w, w );
				Array.Copy( t, 0, px, (h-1-y)*w, w );
			}
		}
		return px;
	}

	static uint[] DecodeFile( string path, out int w, out int h )
	{
		w = h = 0;
		if ( !File.Exists( path ) ) return null;
		byte[] b = File.ReadAllBytes( path );
		string ext = Path.GetExtension( path ).ToLowerInvariant();
		try {
			if ( ext==".tga" ) return DecodeTga( b, out w, out h );
			if ( b.Length>14 && b[0]=='A' && b[1]=='8' ) {	// header hidden; the marker replaces "BM"
				for ( int i=0; i<14; i++ ) b[i] = (byte)( b[i]-i*i );
				b[0] = (byte)'B'; b[1] = (byte)'M';
			}
			if ( b.Length>2 && b[0]=='C' && b[1]=='8' ) { b[0] = (byte)'B'; b[1] = (byte)'M'; }
			using ( var ms = new MemoryStream( b ) )
			using ( var bm = new Bitmap( ms ) ) {
				w = bm.Width; h = bm.Height;
				return FromBitmap( bm );
			}
		}
		catch ( Exception ) { return null; }
	}

	static uint[] DecodeAny( string name, out int w, out int h )
	{
		w = h = 0;
		if ( name.IndexOfAny( Path.GetInvalidPathChars() )>=0 ) {
			Console.Error.WriteLine( "  bad texture name: "+BitConverter.ToString( System.Text.Encoding.Default.GetBytes( name ) ) );
			return null;
		}
		string p = Path.Combine( DataRoot, name );
		var px = DecodeFile( p, out w, out h );
		if ( px!=null ) return px;
		foreach ( var e in new[] { ".bmp", ".tga", ".jpg" } ) {
			px = DecodeFile( Path.ChangeExtension( p, e ), out w, out h );
			if ( px!=null ) return px;
		}
		return null;
	}

	static Tex LoadTex( string name, string nameA )
	{
		string key = name+"|"+nameA;
		Tex t;
		if ( s_Tex.TryGetValue( key, out t ) ) return t;
		int w, h;
		var px = DecodeAny( name, out w, out h );
		if ( px==null ) { s_Missing++; Console.Error.WriteLine( "  missing texture: "+name ); s_Tex[key] = null; return null; }
		bool alpha = false;
		if ( !string.IsNullOrEmpty( nameA ) ) {
			int aw, ah;
			var ap = DecodeAny( nameA, out aw, out ah );
			if ( ap!=null && aw==w && ah==h ) {
				for ( int i=0; i<px.Length; i++ ) px[i] = ( px[i]&0xFFFFFF ) | ( ( ap[i]>>16 )&0xFF )<<24;
				alpha = true;
			}
		}
		if ( !alpha )
			foreach ( var c in px ) if ( (c>>24)<250 ) { alpha = true; break; }
		t = new Tex { W = w, H = h, HasAlpha = alpha };
		var mips = new List<uint[]> { px }; var mw = new List<int> { w }; var mh = new List<int> { h };
		while ( w>1 || h>1 ) {
			int nw = Math.Max( 1, w/2 ), nh = Math.Max( 1, h/2 );
			var src = mips[ mips.Count-1 ];
			var dst = new uint[ nw*nh ];
			for ( int y=0; y<nh; y++ )
				for ( int x=0; x<nw; x++ ) {
					int x0 = Math.Min( w-1, x*2 ), x1 = Math.Min( w-1, x*2+1 ), y0 = Math.Min( h-1, y*2 ), y1 = Math.Min( h-1, y*2+1 );
					uint a = src[y0*w+x0], b2 = src[y0*w+x1], c = src[y1*w+x0], d = src[y1*w+x1];
					uint r = 0;
					for ( int s=0; s<32; s+=8 ) r |= (uint)( ( ((a>>s)&255)+((b2>>s)&255)+((c>>s)&255)+((d>>s)&255)+2 )/4 )<<s;
					dst[y*nw+x] = r;
				}
			mips.Add( dst ); mw.Add( nw ); mh.Add( nh );
			w = nw; h = nh;
		}
		t.Mip = mips.ToArray(); t.MW = mw.ToArray(); t.MH = mh.ToArray();
		s_Tex[key] = t;
		return t;
	}

	static uint Sample( Tex t, int lev, float u, float v )
	{
		if ( lev>=t.Mip.Length ) lev = t.Mip.Length-1;
		int w = t.MW[lev], h = t.MH[lev];
		uint[] m = t.Mip[lev];
		float fx = u*w-0.5f, fy = v*h-0.5f;
		int x0 = (int)Math.Floor( fx ), y0 = (int)Math.Floor( fy );
		float ax = fx-x0, ay = fy-y0;
		int x1 = x0+1, y1 = y0+1;
		x0 = ((x0%w)+w)%w; x1 = ((x1%w)+w)%w; y0 = ((y0%h)+h)%h; y1 = ((y1%h)+h)%h;
		uint c00 = m[y0*w+x0], c10 = m[y0*w+x1], c01 = m[y1*w+x0], c11 = m[y1*w+x1];
		uint r = 0;
		for ( int s=0; s<32; s+=8 ) {
			float a = ((c00>>s)&255)*(1-ax)+((c10>>s)&255)*ax;
			float b = ((c01>>s)&255)*(1-ax)+((c11>>s)&255)*ax;
			r |= (uint)( a*(1-ay)+b*ay+0.5f )<<s;
		}
		return r;
	}

	// ---------------------------------------------------------------- stage

	static int nV, nF;
	static int[] VX, VY, VZ;
	static short[] VC;						// 4 per vertex (sDef_Color)
	static int[] FV;						// 4 per face (a, b, c, material)
	static int[] FTL;						// texlink index, -1 none
	static short[] FNY;
	static float[] TU, TVv;					// 3 per texlink
	static Mat[] Mats;
	static int[] MatLift;					// height added to a material's faces (decals, see DecalLevels)

	// The game's LiftLLDecals (smStage3d.cpp), same rule: flat faces of two materials overlapping
	// at the same height; the one with the smaller total area goes up a unit a level.
	static void DecalLevels()
	{
		int nm = Mats.Length;
		var area = new double[nm];
		var ents = new List<KeyValuePair<ulong,int>>();
		var fy = new int[nF]; var bx0 = new int[nF]; var bx1 = new int[nF]; var bz0 = new int[nF]; var bz1 = new int[nF];
		for ( int f=0; f<nF; f++ ) {
			int m = FV[f*4+3];
			if ( m<0 || m>=nm ) continue;
			int a0 = FV[f*4], a1 = FV[f*4+1], a2 = FV[f*4+2];
			if ( a0<0 || a1<0 || a2<0 || a0>=nV || a1>=nV || a2>=nV ) continue;
			double ax = ( VX[a1]-VX[a0] )/256.0, az = ( VZ[a1]-VZ[a0] )/256.0, cx = ( VX[a2]-VX[a0] )/256.0, cz = ( VZ[a2]-VZ[a0] )/256.0;
			area[m] += Math.Abs( ax*cz-az*cx )*0.5;
			if ( Mats[m]==null || Mats[m].Tex==null ) continue;
			int ylo = Math.Min( VY[a0], Math.Min( VY[a1], VY[a2] ) ), yhi = Math.Max( VY[a0], Math.Max( VY[a1], VY[a2] ) );
			if ( yhi-ylo>128 ) continue;
			fy[f] = ylo;
			bx0[f] = Math.Min( VX[a0], Math.Min( VX[a1], VX[a2] ) ); bx1[f] = Math.Max( VX[a0], Math.Max( VX[a1], VX[a2] ) );
			bz0[f] = Math.Min( VZ[a0], Math.Min( VZ[a1], VZ[a2] ) ); bz1[f] = Math.Max( VZ[a0], Math.Max( VZ[a1], VZ[a2] ) );
			if ( bx1[f]-bx0[f]<256 || bz1[f]-bz0[f]<256 ) continue;
			uint yq = (uint)( ( ylo>>7 )+0x40000000 );
			int cx0 = ( bx0[f]>>8 )>>8, cx1 = ( bx1[f]>>8 )>>8, cz0 = ( bz0[f]>>8 )>>8, cz1 = ( bz1[f]>>8 )>>8;
			if ( ( cx1-cx0+1 )*( cz1-cz0+1 )>4096 ) continue;
			for ( int ccz=cz0; ccz<=cz1; ccz++ )
				for ( int ccx=cx0; ccx<=cx1; ccx++ )
					ents.Add( new KeyValuePair<ulong,int>( ( (ulong)( ccz & 0xFFFF )<<48 ) | ( (ulong)( ccx & 0xFFFF )<<32 ) | yq, f ) );
		}
		ents.Sort( ( p, q ) => p.Key.CompareTo( q.Key ) );
		var hits = new int[nm*nm];
		int n = ents.Count;
		for ( int i=0; i<n; ) {
			int j = i;
			while ( j<n && ents[j].Key==ents[i].Key ) j++;
			int k1 = j;
			if ( j<n && ( ents[j].Key>>32 )==( ents[i].Key>>32 ) && ( ents[j].Key & 0xFFFFFFFF )==( ents[i].Key & 0xFFFFFFFF )+1 )
				while ( k1<n && ents[k1].Key==ents[j].Key ) k1++;
			for ( int x=i; x<j; x++ ) {
				int fa = ents[x].Value, ma = FV[fa*4+3];
				for ( int y=x+1; y<k1; y++ ) {
					int fb = ents[y].Value, mb = FV[fb*4+3];
					if ( ma==mb || Math.Abs( fy[fa]-fy[fb] )>128 ) continue;
					int ox = Math.Min( bx1[fa], bx1[fb] )-Math.Max( bx0[fa], bx0[fb] );
					int oz = Math.Min( bz1[fa], bz1[fb] )-Math.Max( bz0[fa], bz0[fb] );
					if ( ox<256 || oz<256 ) continue;
					if ( area[ma]<area[mb] ) hits[ma*nm+mb]++; else hits[mb*nm+ma]++;
				}
			}
			i = j;
		}
		var order = new int[nm];
		for ( int m=0; m<nm; m++ ) order[m] = m;
		// stable, by area descending (the game's insertion sort keeps ties in index order)
		order = order.OrderByDescending( m => area[m] ).ToArray();
		var level = new int[nm];
		foreach ( int m in order ) {
			for ( int b=0; b<nm; b++ )
				if ( hits[m*nm+b]>=4 && level[b]+1>level[m] ) level[m] = level[b]+1;
			if ( level[m]>4 ) level[m] = 4;
			MatLift[m] = level[m]*64;			// the game's LL_DECAL_LIFT: a quarter unit a level
			if ( level[m]>0 && Environment.GetEnvironmentVariable( "MINIMAP_STATS" )=="1" )
				Console.WriteLine( "decal mat {0} level {1} {2}", m, level[m], Mats[m]!=null ? Mats[m].Name : "-" );
		}
	}
	static int RectL, RectT, RectR, RectB;

	static bool LoadStage( string path )
	{
		byte[] b = File.ReadAllBytes( path );
		int z0 = Array.IndexOf<byte>( b, 0, 0, 24 );
		string hdr = Encoding.ASCII.GetString( b, 0, z0<0 ? 24 : z0 );
		if ( !hdr.StartsWith( "SMD Stage data" ) ) { Console.Error.WriteLine( "not a stage file: "+hdr ); return false; }
		bool v72 = hdr.EndsWith( "0.72" );
		int matCount = I32( b, 28 );
		nV = I32( b, 0x40260 ); nF = I32( b, 0x40264 ); int nTL = I32( b, 0x40268 );
		uint oldTL = U32( b, 0x4024C );
		RectL = I32( b, 0x40290 ); RectT = I32( b, 0x40294 ); RectR = I32( b, 0x40298 ); RectB = I32( b, 0x4029C );

		int p = HEADER_SIZE+CLASS_SIZE;
		Mats = new Mat[ Math.Max( matCount, 1 ) ];
		if ( matCount>0 ) {
			p += MATGROUP_SIZE;
			for ( int i=0; i<matCount; i++ ) {
				int q = p;
				uint inUse = U32( b, q ), texCnt = U32( b, q+4 ), animCnt = U32( b, q+76*4 );
				var m = new Mat {
					Blend = I32( b, q+29*4 ), TwoSide = U32( b, q+31*4 )!=0, Transparency = F32( b, q+36*4 ),
				};
				int useState = I32( b, q+41*4 );
				m.Floor = inUse!=0 && ( I32( b, q+42*4 ) & 1 )!=0;
				p += MATERIAL_SIZE;
				string tn = null, ta = null;
				if ( inUse!=0 ) {
					int len = I32( b, p ); p += 4;
					int e = p+len, s = p;
					if ( texCnt>8 ) texCnt = 8;
					if ( animCnt>32 ) animCnt = 32;
					for ( int t=0; t<texCnt+animCnt; t++ ) {
						string n1 = CStr( b, ref s, e ), n2 = CStr( b, ref s, e );
						if ( tn==null && n1.Length>0 ) { tn = n1; ta = n2; }
					}
					p = e;
				}
				m.Visible = inUse!=0 && tn!=null && ( useState & 0x0400 )==0 &&
					m.Blend!=3 && m.Blend!=4 && m.Blend!=5 && m.Blend!=6;		// shadow, lamp, add, invshadow
				m.Name = tn;
				if ( m.Visible ) { m.Tex = LoadTex( tn, ta ); if ( m.Tex==null ) m.Visible = false; }
				Mats[i] = m;
			}
		}
		else Mats[0] = new Mat();

		VX = new int[nV]; VY = new int[nV]; VZ = new int[nV]; VC = new short[nV*4];
		for ( int i=0; i<nV; i++, p+=28 ) {
			VX[i] = I32( b, p+8 ); VY[i] = I32( b, p+12 ); VZ[i] = I32( b, p+16 );
			for ( int k=0; k<4; k++ ) VC[i*4+k] = I16( b, p+20+k*2 );
		}
		FV = new int[nF*4]; FTL = new int[nF]; FNY = new short[nF];
		var ftlRaw = new uint[nF];
		for ( int i=0; i<nF; i++ ) {
			if ( v72 ) {
				for ( int k=0; k<4; k++ ) FV[i*4+k] = BitConverter.ToUInt16( b, p+8+k*2 );
				ftlRaw[i] = U32( b, p+16 ); FNY[i] = I16( b, p+22 ); p += 28;
			}
			else {
				for ( int k=0; k<4; k++ ) FV[i*4+k] = I32( b, p+8+k*4 );
				ftlRaw[i] = U32( b, p+24 ); FNY[i] = I16( b, p+30 ); p += 36;
			}
		}
		TU = new float[nTL*3]; TVv = new float[nTL*3];
		for ( int i=0; i<nTL; i++, p+=32 )
			for ( int k=0; k<3; k++ ) { TU[i*3+k] = F32( b, p+k*4 ); TVv[i*3+k] = F32( b, p+12+k*4 ); }
		for ( int i=0; i<nF; i++ ) {
			FTL[i] = -1;
			if ( ftlRaw[i]!=0 ) {
				long k = ( (long)ftlRaw[i]-oldTL )/32;
				if ( k>=0 && k<nTL ) FTL[i] = (int)k;
			}
		}
		return true;
	}

	// ---------------------------------------------------------------- raster

	static int R;							// render size (output * supersample)
	static float[] Depth, Roof;
	static uint[] Color;

	delegate void PixelFn( int idx, float h, float b0, float b1, float b2 );

	static void Raster( float[] sx, float[] sy, float[] hz, PixelFn fn )
	{
		float minx = Math.Min( sx[0], Math.Min( sx[1], sx[2] ) ), maxx = Math.Max( sx[0], Math.Max( sx[1], sx[2] ) );
		float miny = Math.Min( sy[0], Math.Min( sy[1], sy[2] ) ), maxy = Math.Max( sy[0], Math.Max( sy[1], sy[2] ) );
		int x0 = Math.Max( 0, (int)Math.Ceiling( minx-0.5f ) ), x1 = Math.Min( R-1, (int)Math.Floor( maxx-0.5f ) );
		int y0 = Math.Max( 0, (int)Math.Ceiling( miny-0.5f ) ), y1 = Math.Min( R-1, (int)Math.Floor( maxy-0.5f ) );
		if ( x0>x1 || y0>y1 ) return;
		float area = (sx[1]-sx[0])*(sy[2]-sy[0]) - (sx[2]-sx[0])*(sy[1]-sy[0]);
		if ( Math.Abs( area )<1e-6f ) return;
		float inv = 1/area;
		for ( int y=y0; y<=y1; y++ ) {
			float py = y+0.5f;
			for ( int x=x0; x<=x1; x++ ) {
				float px = x+0.5f;
				float w0 = ( (sx[1]-px)*(sy[2]-py) - (sx[2]-px)*(sy[1]-py) )*inv;
				float w1 = ( (sx[2]-px)*(sy[0]-py) - (sx[0]-px)*(sy[2]-py) )*inv;
				float w2 = 1-w0-w1;
				if ( w0<-1e-5f || w1<-1e-5f || w2<-1e-5f ) continue;
				fn( y*R+x, w0*hz[0]+w1*hz[1]+w2*hz[2], w0, w1, w2 );
			}
		}
	}

	// a mask grown by r pixels (square), with running counts along rows then columns
	static byte[] Dilate( byte[] m, int r )
	{
		var t = new byte[R*R]; var o = new byte[R*R];
		for ( int y=0; y<R; y++ ) {
			int cnt = 0;
			for ( int x=-r; x<R; x++ ) {
				if ( x+r<R && m[y*R+x+r]!=0 ) cnt++;
				if ( x-r-1>=0 && m[y*R+x-r-1]!=0 ) cnt--;
				if ( x>=0 ) t[y*R+x] = (byte)( cnt>0 ? 1 : 0 );
			}
		}
		for ( int x=0; x<R; x++ ) {
			int cnt = 0;
			for ( int y=-r; y<R; y++ ) {
				if ( y+r<R && t[(y+r)*R+x]!=0 ) cnt++;
				if ( y-r-1>=0 && t[(y-r-1)*R+x]!=0 ) cnt--;
				if ( y>=0 ) o[y*R+x] = (byte)( cnt>0 ? 1 : 0 );
			}
		}
		return o;
	}

	static int Main( string[] a )
	{
		if ( a.Length==3 && a[0]=="-view" ) {			// -view <game .tga/.bmp> <out .png>: for comparing with the old minimaps
			int w, h;
			var px = DecodeFile( a[1], out w, out h );
			if ( px==null ) return 1;
			using ( var bm = new Bitmap( w, h, PixelFormat.Format32bppArgb ) ) {
				var d = bm.LockBits( new Rectangle( 0, 0, w, h ), ImageLockMode.WriteOnly, PixelFormat.Format32bppArgb );
				for ( int y=0; y<h; y++ ) Marshal.Copy( Array.ConvertAll( px, c => (int)c ), y*w, d.Scan0+y*d.Stride, w );
				bm.UnlockBits( d );
				bm.Save( a[2], ImageFormat.Png );
			}
			Console.WriteLine( "{0}x{1}", w, h );
			return 0;
		}
		if ( a.Length==3 && a[0]=="-dump" ) {			// -dump <data root> <stage .smd>: materials (walkable, height, decal level)
			DataRoot = a[1];
			if ( !LoadStage( a[2] ) ) return 1;
			MatLift = new int[Mats.Length];
			DecalLevels();
			int nm = Mats.Length;
			var cnt = new int[nm]; var ar = new double[nm]; var ylo = new int[nm]; var yhi = new int[nm]; var flat = new int[nm];
			for ( int m=0; m<nm; m++ ) { ylo[m] = int.MaxValue; yhi[m] = int.MinValue; }
			for ( int f=0; f<nF; f++ ) {
				int m = FV[f*4+3], a0 = FV[f*4], a1 = FV[f*4+1], a2 = FV[f*4+2];
				if ( m<0 || m>=nm || a0>=nV || a1>=nV || a2>=nV ) continue;
				cnt[m]++;
				ar[m] += Math.Abs( ( VX[a1]-VX[a0] )/256.0*( VZ[a2]-VZ[a0] )/256.0-( VZ[a1]-VZ[a0] )/256.0*( VX[a2]-VX[a0] )/256.0 )*0.5;
				int lo = Math.Min( VY[a0], Math.Min( VY[a1], VY[a2] ) ), hi = Math.Max( VY[a0], Math.Max( VY[a1], VY[a2] ) );
				if ( hi-lo<=128 ) flat[m]++;
				ylo[m] = Math.Min( ylo[m], lo ); yhi[m] = Math.Max( yhi[m], hi );
			}
			for ( int m=0; m<nm; m++ )
				if ( cnt[m]>0 )
					Console.WriteLine( "{0,4} {1,-28} floor {2} vis {3} faces {4,6} flat {5,6} area {6,9:F0} y {7,7:F1}..{8,7:F1} lift {9}", m,
						Mats[m]!=null && Mats[m].Name!=null ? Path.GetFileName( Mats[m].Name ) : "-", Mats[m]!=null && Mats[m].Floor ? 1 : 0,
						Mats[m]!=null && Mats[m].Visible ? 1 : 0, cnt[m], flat[m], ar[m], ylo[m]/256.0, yhi[m]/256.0, MatLift[m]/64 );
			return 0;
		}
		if ( a.Length<3 ) { Console.Error.WriteLine( "MinimapRender <data root> <stage .smd> <out .jpg> [size] [roof 0|1] [quality] [skip tex,tex...]" ); return 2; }
		DataRoot = a[0];
		int size = a.Length>3 ? int.Parse( a[3] ) : 1024;
		bool roofMode = a.Length>4 && a[4]=="1";
		long quality = a.Length>5 ? long.Parse( a[5] ) : 88;
		// texture file names whose materials are left out (cloud seas, a lava plane: the old
		// minimaps leave them out too)
		var skip = new HashSet<string>( StringComparer.OrdinalIgnoreCase );
		if ( a.Length>6 ) foreach ( var s in a[6].Split( ',' ) ) if ( s.Trim().Length>0 ) skip.Add( s.Trim() );
		const int SS = 2;

		if ( !LoadStage( a[1] ) ) return 1;
		foreach ( var m in Mats )
			if ( m!=null && m.Name!=null && skip.Contains( Path.GetFileName( m.Name ) ) ) m.Visible = false;
		MatLift = new int[Mats.Length];
		if ( a[1].IndexOf( "\\LL\\", StringComparison.OrdinalIgnoreCase )>=0 ) DecalLevels();
		float rw = RectR-RectL, rh = RectB-RectT;
		if ( rw<=0 || rh<=0 ) { Console.Error.WriteLine( "empty StageMapRect" ); return 1; }
		R = size*SS;
		Depth = new float[R*R]; Color = new uint[R*R];
		for ( int i=0; i<Depth.Length; i++ ) Depth[i] = float.NegativeInfinity;
		Roof = null;

		var sx = new float[3]; var sy = new float[3]; var hz = new float[3];
		Func<int, bool> project = f => {
			for ( int k=0; k<3; k++ ) {
				int v = FV[f*4+k];
				if ( v<0 || v>=nV ) return false;
				sx[k] = ( VX[v]-RectL )/rw*R;
				sy[k] = ( RectB-VZ[v] )/rh*R;
				int fm = FV[f*4+3];
				hz[k] = VY[v]+( fm>=0 && fm<MatLift.Length ? MatLift[fm] : 0 );
			}
			return true;
		};

		// Scenery far below the lowest walkable ground (Ricarten's cloud sea) is not part of the
		// map: the old minimaps leave it out (transparent). Water stays: shores go down into it.
		float floorMin = float.PositiveInfinity;
		for ( int f=0; f<nF; f++ ) {
			int mi = FV[f*4+3];
			if ( mi<0 || mi>=Mats.Length || Mats[mi]==null || !Mats[mi].Floor ) continue;
			for ( int k=0; k<3; k++ ) { int v = FV[f*4+k]; if ( v>=0 && v<nV && VY[v]<floorMin ) floorMin = VY[v]; }
		}
		float belowCut = floorMin-200*256;
		bool stats = Environment.GetEnvironmentVariable( "MINIMAP_STATS" )=="1";
		if ( stats ) {
			var lo = new float[Mats.Length]; var hi = new float[Mats.Length]; var cnt = new int[Mats.Length]; var dn = new int[Mats.Length];
			for ( int i=0; i<Mats.Length; i++ ) { lo[i] = float.PositiveInfinity; hi[i] = float.NegativeInfinity; }
			for ( int f=0; f<nF; f++ ) {
				int mi = FV[f*4+3];
				if ( mi<0 || mi>=Mats.Length ) continue;
				cnt[mi]++; if ( FNY[f]>0 ) dn[mi]++;
				for ( int k=0; k<3; k++ ) { int v = FV[f*4+k]; if ( v>=0 && v<nV ) { lo[mi] = Math.Min( lo[mi], VY[v] ); hi[mi] = Math.Max( hi[mi], VY[v] ); } }
			}
			Console.WriteLine( "floorMin {0}", floorMin/256 );
			for ( int i=0; i<Mats.Length; i++ )
				if ( cnt[i]>0 && Mats[i]!=null )
					Console.WriteLine( "mat {0,4} down {9,6} faces {1,6} y {2,7:F0}..{3,7:F0} floor {4} vis {5} blend {6} tr {7:F2} {8}", i, cnt[i], lo[i]/256, hi[i]/256,
						Mats[i].Floor ? 1 : 0, Mats[i].Visible ? 1 : 0, Mats[i].Blend, Mats[i].Transparency, ( Mats[i].Tex!=null ? Mats[i].Tex.W+"x"+Mats[i].Tex.H : "-" )+" "+Mats[i].Name, dn[i] );
		}

		if ( roofMode ) {
			Roof = new float[R*R];
			for ( int i=0; i<Roof.Length; i++ ) Roof[i] = float.PositiveInfinity;
			// The lowest flat face under each pixel is the floor; a flat face more than a character's
			// height above it is the ceiling, whichever way it is wound (the game draws both sides:
			// Laxe Dungeon 1's hall ceiling faces up). A face only a little above the floor is the
			// underside of a slab (the brick and carpet floors), not a ceiling.
			var upLow = new float[R*R];
			for ( int i=0; i<upLow.Length; i++ ) upLow[i] = float.PositiveInfinity;
			for ( int f=0; f<nF; f++ ) {
				if ( Math.Abs( FNY[f] )<=CEILING_NY ) continue;
				int mi = FV[f*4+3];
				if ( mi<0 || mi>=Mats.Length || Mats[mi]==null || !Mats[mi].Visible ) continue;
				if ( !project( f ) ) continue;
				Raster( sx, sy, hz, ( idx, h, b0, b1, b2 ) => { if ( h<upLow[idx] ) upLow[idx] = h; } );
			}
			const float headRoom = 120*256;		// about a character's height
			for ( int f=0; f<nF; f++ ) {
				if ( Math.Abs( FNY[f] )<=CEILING_NY ) continue;
				int mi = FV[f*4+3];
				if ( mi<0 || mi>=Mats.Length || Mats[mi]==null ) continue;
				if ( !project( f ) ) continue;
				Raster( sx, sy, hz, ( idx, h, b0, b1, b2 ) => { if ( h<Roof[idx] && h-upLow[idx]>headRoom ) Roof[idx] = h; } );
			}
		}

		// A translucent material spread over most of the map is a backdrop (Ricarten's cloud sea:
		// 1530 small faces), not a pool or a canal: it is only drawn over solid ground.
		var backdrop = new bool[Mats.Length];
		{
			var bx0 = new float[Mats.Length]; var bx1 = new float[Mats.Length]; var by0 = new float[Mats.Length]; var by1 = new float[Mats.Length];
			for ( int i=0; i<Mats.Length; i++ ) { bx0[i] = by0[i] = float.PositiveInfinity; bx1[i] = by1[i] = float.NegativeInfinity; }
			for ( int f=0; f<nF; f++ ) {
				int mi = FV[f*4+3];
				if ( mi<0 || mi>=Mats.Length || !project( f ) ) continue;
				for ( int k=0; k<3; k++ ) {
					bx0[mi] = Math.Min( bx0[mi], sx[k] ); bx1[mi] = Math.Max( bx1[mi], sx[k] );
					by0[mi] = Math.Min( by0[mi], sy[k] ); by1[mi] = Math.Max( by1[mi], sy[k] );
				}
			}
			for ( int i=0; i<Mats.Length; i++ ) backdrop[i] = bx1[i]-bx0[i]>R*0.6f && by1[i]-by0[i]>R*0.6f;
			if ( stats )
				for ( int i=0; i<Mats.Length; i++ )
					if ( backdrop[i] && Mats[i]!=null ) Console.WriteLine( "backdrop mat {0} {1}", i, Mats[i].Name );
		}

		// two passes: opaque (and alpha-tested) faces, then translucent ones over them
		var walk = new byte[R*R];			// walkable ground drawn here
		var matAt = new int[R*R];			// material drawn on top (for MINIMAP_PROBE)
		byte[] nearWalk = null;
		for ( int pass=0; pass<2; pass++ ) {
			if ( pass==1 ) nearWalk = Dilate( walk, Math.Max( 4, R/48 ) );
			for ( int f=0; f<nF; f++ ) {
				int mi = FV[f*4+3];
				if ( mi<0 || mi>=Mats.Length ) continue;
				Mat m = Mats[mi];
				if ( m==null || !m.Visible ) continue;
				bool translucent = m.Transparency>0.05f;
				if ( ( pass==1 )!=translucent ) continue;
				if ( FNY[f]>0 && !m.TwoSide ) continue;			// faces away from a camera looking down
				if ( !project( f ) ) continue;
				if ( Math.Max( hz[0], Math.Max( hz[1], hz[2] ) )<belowCut ) continue;
				int tl = FTL[f];
				Tex t = m.Tex;
				float[] u = new float[3], v = new float[3];
				if ( tl>=0 ) for ( int k=0; k<3; k++ ) { u[k] = TU[tl*3+k]; v[k] = TVv[tl*3+k]; }
				// mip level from texels per pixel over the whole face
				float sa = Math.Abs( (sx[1]-sx[0])*(sy[2]-sy[0]) - (sx[2]-sx[0])*(sy[1]-sy[0]) );
				float ta = Math.Abs( (u[1]-u[0])*(v[2]-v[0]) - (u[2]-u[0])*(v[1]-v[0]) )*t.W*t.H;
				int lev = 0;
				if ( sa>1e-6f && ta>0 ) {
					double l = 0.5*Math.Log( ta/sa, 2 );
					lev = l>0 ? (int)l : 0;
				}
				int[] vi = { FV[f*4], FV[f*4+1], FV[f*4+2] };
				float alphaMul = translucent ? Math.Max( 0.15f, 1-m.Transparency ) : 1;
				bool bigFace = backdrop[mi];
				bool test = t.HasAlpha;
				Raster( sx, sy, hz, ( idx, h, b0, b1, b2 ) => {
					if ( h<=Depth[idx] ) return;
					// translucent surfaces over nothing only near walkable ground: a fountain or a
					// canal without a bed stays, Ricarten's cloud sea round the island does not
					// (the old minimaps leave it out)
					if ( translucent && float.IsNegativeInfinity( Depth[idx] ) && ( bigFace || nearWalk[idx]==0 ) ) return;
					if ( Roof!=null && h>=Roof[idx]-64 ) return;
					float uu = b0*u[0]+b1*u[1]+b2*u[2], vv = b0*v[0]+b1*v[1]+b2*v[2];
					uint c = Sample( t, lev, uu, vv );
					int ta8 = (int)( c>>24 );
					if ( !translucent && test && ta8<128 ) return;
					float[] col = new float[3];
					for ( int k=0; k<3; k++ ) {
						float lc = b0*VC[vi[0]*4+k]+b1*VC[vi[1]*4+k]+b2*VC[vi[2]*4+k];
						float d = Math.Max( 0, Math.Min( 255, lc ) )/255f, sp = Math.Max( 0, Math.Min( 255, lc-256 ) );
						int sh = 16-8*k;
						col[k] = Math.Min( 255, ( (c>>sh)&255 )*d+sp );
					}
					uint outc;
					if ( translucent ) {
						float al = alphaMul*( test ? ta8/255f : 1 );
						uint o = Color[idx];
						outc = 0xFF000000;
						for ( int k=0; k<3; k++ ) {
							int sh = 16-8*k;
							outc |= (uint)( ((o>>sh)&255)*(1-al)+col[k]*al+0.5f )<<sh;
						}
						Color[idx] = outc;					// water over the bed: keep the bed's depth
						return;
					}
					outc = 0xFF000000 | (uint)col[0]<<16 | (uint)col[1]<<8 | (uint)col[2];
					Color[idx] = outc;
					Depth[idx] = h;
					walk[idx] = (byte)( m.Floor ? 1 : 0 );
					matAt[idx] = mi;
				} );
			}
		}

		// down-sample to the output size
		var outPx = new int[ size*size*3 ];
		var cover = new byte[ size*size ];			// share of drawn samples: the alpha mask
		var hist = new int[256];
		int lit = 0;
		for ( int y=0; y<size; y++ )
			for ( int x=0; x<size; x++ ) {
				int r = 0, g = 0, bl = 0, n = 0;
				for ( int j=0; j<SS; j++ )
					for ( int i=0; i<SS; i++ ) {
						uint c = Color[(y*SS+j)*R+x*SS+i];
						if ( (c>>24)==0 ) continue;		// nothing drawn here
						r += (int)( (c>>16)&255 ); g += (int)( (c>>8)&255 ); bl += (int)( c&255 ); n++;
					}
				cover[y*size+x] = (byte)( n*255/(SS*SS) );
				if ( n>0 ) { r /= n; g /= n; bl /= n; }	// edge pixels not darkened by the empty part
				int o = (y*size+x)*3;
				outPx[o] = r; outPx[o+1] = g; outPx[o+2] = bl;
				int lum = ( r*3+g*6+bl )/10;
				if ( lum>8 ) { hist[lum]++; lit++; }
			}
		// dark maps (dungeons, caves: their baked light is dim) brightened, up to 1.8x, so the
		// 95th percentile of the drawn area reaches about 205
		float gain = 1;
		if ( lit>0 ) {
			int acc = 0, p95 = 255;
			for ( int i=0; i<256; i++ ) { acc += hist[i]; if ( acc>=lit*0.95 ) { p95 = i; break; } }
			if ( p95>0 ) gain = Math.Max( 1, Math.Min( 1.8f, 205f/p95 ) );
		}
		Directory.CreateDirectory( Path.GetDirectoryName( Path.GetFullPath( a[2] ) ) );
		if ( a[2].EndsWith( ".tga", StringComparison.OrdinalIgnoreCase ) ) {
			// plain 32-bit uncompressed TGA, bottom-up, alpha = share of the pixel drawn (the game's
			// loader reads this as is; the web build showed the JPG + mask version white)
			var tga = new byte[ 18+size*size*4 ];
			tga[2] = 2; tga[12] = (byte)size; tga[13] = (byte)( size>>8 ); tga[14] = (byte)size; tga[15] = (byte)( size>>8 );
			tga[16] = 32; tga[17] = 8;
			int p = 18;
			for ( int y=size-1; y>=0; y-- )
				for ( int x=0; x<size; x++ ) {
					int o = (y*size+x)*3;
					tga[p++] = (byte)Math.Min( 255, outPx[o+2]*gain ); tga[p++] = (byte)Math.Min( 255, outPx[o+1]*gain );
					tga[p++] = (byte)Math.Min( 255, outPx[o]*gain ); tga[p++] = cover[y*size+x];
				}
			File.WriteAllBytes( a[2], tga );
		}
		else using ( var bm = new Bitmap( size, size, PixelFormat.Format24bppRgb ) ) {
			var d = bm.LockBits( new Rectangle( 0, 0, size, size ), ImageLockMode.WriteOnly, PixelFormat.Format24bppRgb );
			var row = new byte[ d.Stride ];
			for ( int y=0; y<size; y++ ) {
				for ( int x=0; x<size; x++ ) {
					int o = (y*size+x)*3;
					row[x*3] = (byte)Math.Min( 255, outPx[o+2]*gain ); row[x*3+1] = (byte)Math.Min( 255, outPx[o+1]*gain ); row[x*3+2] = (byte)Math.Min( 255, outPx[o]*gain );
				}
				Marshal.Copy( row, 0, d.Scan0+y*d.Stride, d.Stride );
			}
			bm.UnlockBits( d );
			ImageCodecInfo jpg = null;
			foreach ( var c in ImageCodecInfo.GetImageEncoders() ) if ( c.MimeType=="image/jpeg" ) jpg = c;
			var ep = new EncoderParameters( 1 );
			ep.Param[0] = new EncoderParameter( System.Drawing.Imaging.Encoder.Quality, quality );
			bm.Save( a[2], jpg, ep );
			// alpha mask, <out>_a.jpg: white where the map is drawn (the client uses it as the alpha
			// map, so the next field's minimap shows beside this one, as with the old .tga alpha)
			d = bm.LockBits( new Rectangle( 0, 0, size, size ), ImageLockMode.WriteOnly, PixelFormat.Format24bppRgb );
			for ( int y=0; y<size; y++ ) {
				for ( int x=0; x<size; x++ ) {
					byte cv = cover[y*size+x];
					row[x*3] = cv; row[x*3+1] = cv; row[x*3+2] = cv;
				}
				Marshal.Copy( row, 0, d.Scan0+y*d.Stride, d.Stride );
			}
			bm.UnlockBits( d );
			string maskPath = Path.Combine( Path.GetDirectoryName( Path.GetFullPath( a[2] ) ), Path.GetFileNameWithoutExtension( a[2] )+"_a.jpg" );
			bm.Save( maskPath, jpg, ep );
		}
		// MINIMAP_PROBE=<texture file>: at the centre of a few of its faces, what was drawn there
		string probe = Environment.GetEnvironmentVariable( "MINIMAP_PROBE" );
		if ( !string.IsNullOrEmpty( probe ) ) {
			int shown = 0;
			for ( int f=0; f<nF && shown<12; f++ ) {
				int mi = FV[f*4+3];
				if ( mi<0 || mi>=Mats.Length || Mats[mi]==null || Mats[mi].Name==null ) continue;
				if ( !Path.GetFileName( Mats[mi].Name ).Equals( probe, StringComparison.OrdinalIgnoreCase ) ) continue;
				if ( !project( f ) || f%7!=0 ) continue;
				int px = (int)( ( sx[0]+sx[1]+sx[2] )/3 ), py = (int)( ( sy[0]+sy[1]+sy[2] )/3 );
				if ( px<0 || py<0 || px>=R || py>=R ) continue;
				int idx = py*R+px; shown++;
				int top = matAt[idx];
				Console.WriteLine( "probe face {0} ny {1} at {2},{3} h {4:F0} | drawn mat {5} {6} h {7:F0} | roof {8:F0} upLow {9:F0}", f, FNY[f], px/SS, py/SS,
					( hz[0]+hz[1]+hz[2] )/3/256, top, Mats[top]!=null ? Path.GetFileName( Mats[top].Name ) : "-", Depth[idx]/256,
					Roof!=null ? Roof[idx]/256 : float.NaN, float.NaN );
			}
		}
		Console.WriteLine( "{0}: {1} faces, {2} materials, {3} missing textures -> {4}", Path.GetFileName( a[1] ), nF, Mats.Length, s_Missing, a[2] );
		return 0;
	}
}
