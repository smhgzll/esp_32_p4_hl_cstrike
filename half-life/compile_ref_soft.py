"""Compile Xash3D's software renderer and shared renderer code for ESP32-P4."""

from argparse import ArgumentParser
from pathlib import Path
import re
import subprocess
import sys


def adapt(source, destination, anchors):
    text = source.read_text(encoding="utf-8")
    for before, after in anchors.items():
        if text.count(before) != 1:
            raise ValueError(f"Unexpected software renderer source: {before}")
        text = text.replace(before, after)
    destination.write_text(text, encoding="utf-8")
    return destination


def compact_textures(source, destination):
    return adapt(source, destination, {
        "#define TEXTURES_HASH_SIZE ( MAX_TEXTURES >> 2 )": """#define TEXTURES_HASH_SIZE ( MAX_TEXTURES >> 2 )
#define TEXTURE_NAME_CAPACITY 256
#define STOCK_SKY_SIDE 256
#define SOFT_SKY_SIDE ( STOCK_SKY_SIDE / 2 )

byte *GL_ResampleIndexedTexture( const byte *source, const byte *palette,
	int inWidth, int inHeight, int outWidth, int outHeight );

static qboolean GL_IsStudioTexture( const char *name )
{
	if( !name ) return false;
	const size_t length = strlen( name );
	return length > 4 && !strcmp( name + length - 4, ".mdl" );
}""",
        "GL_TextureForName( const char *name )": "GL_TextureForName( const char *name, qboolean skybox )",
        "if( !Q_stricmp( tex->name, name ))\n\t\t\treturn tex;": """if( !Q_stricmp( tex->name, name ))
		{
			if( !skybox ) tex->skyboxOnly = false;
			return tex;
		}""",
        "if(( tex = GL_TextureForName( name )))\n\t\treturn( tex - r_images );\n\n\tif( FBitSet":
            "if(( tex = GL_TextureForName( name, flags == ( TF_CLAMP | TF_SKY ) )))\n\t\treturn( tex - r_images );\n\n\tif( FBitSet",
        "if(( tex = GL_TextureForName( name )) && !update )": "if(( tex = GL_TextureForName( name, false )) && !update )",
        "if(( tex = GL_TextureForName( name )))\n\t\treturn( tex - r_images );\n\n\treturn 0;":
            "if(( tex = GL_TextureForName( name, false )))\n\t\treturn( tex - r_images );\n\n\treturn 0;",
        "tex->flags = flags;": "tex->flags = flags;\n\ttex->skyboxOnly = flags == ( TF_CLAMP | TF_SKY );",
        "int maxTextureSize = 1024;": """int maxTextureSize = 1024;
	// TF_SKY includes flags shared by fonts and other 2D textures.
	if( FBitSet( tex->flags, TF_SKYSIDE ))
		maxTextureSize = SOFT_SKY_SIDE;
	else if( tex->name && !strncmp( tex->name, "resource/background/", 20 ))
		// Steam's layout uses original tile dimensions; the handheld only samples a fraction of them.
		maxTextureSize = Q_max( 1, Q_max( width, height ) / 4 );
	else if( GL_IsStudioTexture( tex->name ))
		maxTextureSize = !strncmp( tex->name, "#models/v_", 10 ) ? 256 : 128;""",
        "int mipCount = 4;": """// Studio meshes use normalized UVs and sample mip zero.
	int mipCount = GL_IsStudioTexture( tex->name ) || FBitSet( tex->flags, TF_NOMIPMAP | TF_SKYSIDE ) ? 1 : 4;""",
        "static qboolean GL_UploadTexture( image_t *tex, rgbdata_t *pic )": """static inline pixel_t GL_PackSoftwarePixel( unsigned int red, unsigned int green, unsigned int blue )
{
	const unsigned int r = red * BIT( 5 ) / 256;
	const unsigned int g = green * BIT( 6 ) / 256;
	const unsigned int b = blue * BIT( 5 ) / 256;
	const unsigned int major = (( r >> 2 ) << 5 ) | (( g >> 3 ) << 2 ) | ( b >> 3 );
	const unsigned int minor = MOVE_BIT( r, 1, 5 ) | MOVE_BIT( r, 0, 2 ) |
		MOVE_BIT( g, 2, 7 ) | MOVE_BIT( g, 1, 4 ) | MOVE_BIT( g, 0, 1 ) |
		MOVE_BIT( b, 2, 6 ) | MOVE_BIT( b, 1, 3 ) | MOVE_BIT( b, 0, 0 );
	return ( major << 8 ) | minor;
}

static qboolean GL_UploadTextureWithPalette( image_t *tex, rgbdata_t *pic, const byte *palette )""",
        """	for( int i = 0; i < 4; i++ )
		if( tex->pixels[i] )
			Mem_Free( tex->pixels[i] );
	if( tex->alpha_pixels )
		Mem_Free( tex->alpha_pixels );""": '\tGL_ReleaseUploadedPixels( tex );',
        'static inline pixel_t GL_PackSoftwarePixel': """static void GL_ReleaseUploadedPixels( image_t *tex )
{
	for( int i = 0; i < 4; i++ )
	{
		if( tex->pixels[i] ) Mem_Free( tex->pixels[i] );
		tex->pixels[i] = NULL;
	}
	if( tex->alpha_pixels ) Mem_Free( tex->alpha_pixels );
	tex->alpha_pixels = NULL;
	tex->size = tex->numMips = 0;
}

static inline pixel_t GL_PackSoftwarePixel""",
        '\t// mips will be auto-generated if desired': """	// The source image and resampler own the input for this upload.
	const qboolean boundPixels = tex->pixels[0] && r_affinetridesc.pskin == tex->pixels[0];
	const qboolean boundAlpha = tex->alpha_pixels && r_affinetridesc.pskin == tex->alpha_pixels;
	GL_ReleaseUploadedPixels( tex );

	// mips will be auto-generated if desired""",
        """		tex->numMips++;
	}
""": """		tex->numMips++;
	}
	if( boundPixels || boundAlpha )
	{
		r_affinetridesc.pskin = boundAlpha && tex->alpha_pixels ? tex->alpha_pixels : tex->pixels[0];
		r_affinetridesc.skinwidth = tex->width;
		r_affinetridesc.skinheight = tex->height;
	}
""",
        "\t\tdata = GL_ResampleTexture( buf, pic->width, pic->height, tex->width, tex->height, normalMap );": """	{
		if( palette )
		{
			data = GL_ResampleIndexedTexture( buf, palette, pic->width, pic->height, tex->width, tex->height );
			palette = NULL; // The resampler returns averaged RGBA pixels.
		}
		else data = GL_ResampleTexture( buf, pic->width, pic->height, tex->width, tex->height, normalMap );
	}""",
        """			unsigned int r, g, b, major, minor;
			// seems to look better
			r = data[i * 4 + 0] * BIT( 5 ) / 256;
			g = data[i * 4 + 1] * BIT( 6 ) / 256;
			b = data[i * 4 + 2] * BIT( 5 ) / 256;

			// 565 to 332
			major = ((( r >> 2 ) & MASK( 3 )) << 5 ) | (((( g >> 3 ) & MASK( 3 )) << 2 )) | ((( b >> 3 ) & MASK( 2 )));

			// save minor GBRGBRGB
			minor = MOVE_BIT( r, 1, 5 ) | MOVE_BIT( r, 0, 2 ) | MOVE_BIT( g, 2, 7 ) | MOVE_BIT( g, 1, 4 ) | MOVE_BIT( g, 0, 1 ) | MOVE_BIT( b, 2, 6 ) | MOVE_BIT( b, 1, 3 ) | MOVE_BIT( b, 0, 0 );

			tex->pixels[j][i] = major << 8 | ( minor & 0xFF );""": """			const byte *rgba = palette ? palette + 4 * data[i] : data + i * 4;
			tex->pixels[j][i] = GL_PackSoftwarePixel( rgba[0], rgba[1], rgba[2] );""",
        "data[i * 4 + 3] * 8 / 256": "rgba[3] * 8 / 256",
        "data[i * 4 + 3] < 128": "rgba[3] < 128",
        "\n/*\n===============\nGL_ProcessImage": """
static qboolean GL_UploadTexture( image_t *tex, rgbdata_t *pic )
{
	return GL_UploadTextureWithPalette( tex, pic, NULL );
}

/*
===============
GL_ProcessImage""",
        "\n/*\n================\nGL_LoadTexture\n": """
static int GL_LoadStockSkyTexture( const char *name, texFlags_t flags )
{
	// Uncompressed BGR24, no palette or ID, 256 x 256 pixels, bottom origin.
	static const byte stockHeader[] = { 0, 0, 2, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 0, 1, 24, 0 };
	const size_t length = strlen( name );
	if( length <= 12 || Q_strnicmp( name, "gfx/env/", 8 ) || Q_stricmp( name + length - 4, ".tga" ))
		return 0;

	file_t *file = gEngfuncs.fsapi->Open( name, "rb", false );
	if( !file ) return 0;

	byte header[sizeof( stockHeader )];
	if( gEngfuncs.fsapi->Read( file, header, sizeof( header )) != sizeof( header ) ||
		memcmp( header, stockHeader, sizeof( header )))
	{
		gEngfuncs.fsapi->Close( file );
		return 0;
	}

	pixel_t *pixels = Mem_Malloc( r_temppool, SOFT_SKY_SIDE * SOFT_SKY_SIDE * sizeof( *pixels ));
	uint reflectivity[3] = { 0, 0, 0 };
	for( int y = SOFT_SKY_SIDE - 1; y >= 0; y-- )
	{
		byte rows[2][STOCK_SKY_SIDE * 3];
		if( gEngfuncs.fsapi->Read( file, rows, sizeof( rows )) != sizeof( rows ))
		{
			gEngfuncs.fsapi->Close( file );
			Mem_Free( pixels );
			return 0;
		}

		// Quarter- and three-quarter-pixel sampling selects the four pixels of
		// each 2 x 2 block. The source rows arrive in bottom-to-top order.
		for( int x = 0; x < SOFT_SKY_SIDE; x++ )
		{
			const byte *a = rows[0] + x * 6;
			const byte *b = rows[1] + x * 6;
			const uint red = a[2] + a[5] + b[2] + b[5];
			const uint green = a[1] + a[4] + b[1] + b[4];
			const uint blue = a[0] + a[3] + b[0] + b[3];
			reflectivity[0] += red;
			reflectivity[1] += green;
			reflectivity[2] += blue;
			pixels[y * SOFT_SKY_SIDE + x] = GL_PackSoftwarePixel( red >> 2, green >> 2, blue >> 2 );
		}
	}
	gEngfuncs.fsapi->Close( file );
	gEngfuncs.Image_ClearForceFlags();

	image_t *tex = GL_AllocTexture( name, flags );
	GL_SetTextureDimensions( tex, STOCK_SKY_SIDE, STOCK_SKY_SIDE, 1 );
	VectorDivide( reflectivity, STOCK_SKY_SIDE * STOCK_SKY_SIDE, tex->fogParams );
	tex->numMips = 1;
	tex->size = GL_CalcTextureSize( tex->width, tex->height, tex->depth );
	tex->pixels[0] = pixels;
	return tex - r_images;
}

/*
================
GL_LoadTexture
""",
        "\tif( FBitSet( flags, TF_NOFLIP_TGA ))": """	if( !buf && !size && flags == ( TF_CLAMP | TF_SKY ))
	{
		const int skyTexture = GL_LoadStockSkyTexture( name, flags );
		if( skyTexture ) return skyTexture;
	}

	if( FBitSet( flags, TF_NOFLIP_TGA ))""",
        "\tif( FBitSet( flags, TF_KEEP_SOURCE ) && !FBitSet( flags, TF_EXPAND_SOURCE ))": """	// Embedded studio buffers have a 32-bit palette supplied by the image loader.
	const qboolean indexedStudio = name[0] == '#' && buf && size && GL_IsStudioTexture( name ) &&
		!FBitSet( flags, TF_KEEP_SOURCE | TF_EXPAND_SOURCE );
	if( indexedStudio || ( FBitSet( flags, TF_KEEP_SOURCE ) && !FBitSet( flags, TF_EXPAND_SOURCE )))""",
        """	GL_ProcessImage( tex, pic );

	if( !GL_UploadTexture( tex, pic ))""": """	GL_ProcessImage( tex, pic );

	const byte *palette = indexedStudio && pic->type == PF_INDEXED_32 ? pic->palette : NULL;
	if( !GL_UploadTextureWithPalette( tex, pic, palette ))""",
        "if( len >= sizeof( r_images->name ))": "if( len >= TEXTURE_NAME_CAPACITY )",
        "\t\tif( !tex->name[0] )\n\t\t\tbreak;": "\t\tif( !tex->name )\n\t\t\tbreak;",
        "\tQ_strncpy( tex->name, name, sizeof( tex->name ));": """	const size_t nameSize = strlen( name ) + 1;
	tex->name = Mem_Malloc( r_temppool, nameSize );
	memcpy( tex->name, name, nameSize );""",
        """	// already freed?
	if( !tex->pixels[0] )
		return;

	// debug
	if( !tex->name[0] )
	{
		gEngfuncs.Con_Printf( S_ERROR "%s: trying to free unnamed texture\\n", __func__ );
		return;
	}""": """	// A named texture can be registered before it has any pixel data.
	if( !tex->name )
		return;""",
        "\n\tmemset( tex, 0, sizeof( *tex ));": "\n\tMem_Free( tex->name );\n\tmemset( tex, 0, sizeof( *tex ));",
        """		memset( tex, 0, sizeof( image_t ));
		gEngfuncs.FS_FreeImage( pic ); // release source texture""": """		GL_DeleteTexture( tex );
		gEngfuncs.FS_FreeImage( pic ); // release source texture""",
        """		memset( tex, 0, sizeof( image_t ));
		return 0;""": """		GL_DeleteTexture( tex );
		return 0;""",
        "\tif( texnum <= 0 )\n\t\treturn;\n\n\tGL_DeleteTexture":
            "\tif( texnum == 0 || texnum >= MAX_TEXTURES )\n\t\treturn;\n\n\tGL_DeleteTexture",
        "\timage_t *image = &r_images[texnum];\n\n\t// select mode": """	image_t *image = &r_images[texnum];
	if( !image->name ) return;

	// select mode""",
        "\t\tif( !image->pixels )\n\t\t\tcontinue;": "\t\tif( !image->name )\n\t\t\tcontinue;",
        """	Q_strncpy( r_images->name, "*unused*", sizeof( r_images->name ));
	r_images->hashValue = COM_HashKey( r_images->name, TEXTURES_HASH_SIZE );
	r_images->nextHash = r_imagesHashTable[r_images->hashValue];
	r_imagesHashTable[r_images->hashValue] = r_images;
	r_numImages = 1;""": """	GL_AllocTexture( "*unused*", 0 );""",
    })


def compact_texture_resampling(source, destination):
    signature = ("byte *GL_ResampleTexture( const byte *source, int inWidth, int inHeight, "
                 "int outWidth, int outHeight, qboolean isNormalMap )")
    return adapt(source, destination, {
        signature: """static byte *GL_ResampleTextureWithPalette( const byte *source, int inWidth,
	int inHeight, int outWidth, int outHeight, qboolean isNormalMap, const byte *palette )""",
        "uint\t\tp1[0x1000], p2[0x1000];": "static uint\tp1[0x1000], p2[0x1000];",
        "const uint fracStep = inWidth * 0x10000 / outWidth;": """const uint fracStep = inWidth * 0x10000 / outWidth;
	const uint stride = palette ? 1 : 4;""",
        "p1[i] = 4 * (frac >> 16);": "p1[i] = stride * (frac >> 16);",
        "p2[i] = 4 * (frac >> 16);": "p2[i] = stride * (frac >> 16);",
        """	else
	{
		for( int y = 0; y < outHeight; y++, out += outWidth )
		{
			uint *inRow1 = in + inWidth * (int)(((float)y + 0.25f) * inHeight / outHeight);
			uint *inRow2 = in + inWidth * (int)(((float)y + 0.75f) * inHeight / outHeight);

			for( int x = 0; x < outWidth; x++ )
			{
				byte *pix1 = (byte *)inRow1 + p1[x];
				byte *pix2 = (byte *)inRow1 + p2[x];
				byte *pix3 = (byte *)inRow2 + p1[x];
				byte *pix4 = (byte *)inRow2 + p2[x];""": """	else
	{
		for( int y = 0; y < outHeight; y++, out += outWidth )
		{
			const byte *inRow1 = source + stride * inWidth * (int)(((float)y + 0.25f) * inHeight / outHeight);
			const byte *inRow2 = source + stride * inWidth * (int)(((float)y + 0.75f) * inHeight / outHeight);

			for( int x = 0; x < outWidth; x++ )
			{
				const byte *pix1 = inRow1 + p1[x];
				const byte *pix2 = inRow1 + p2[x];
				const byte *pix3 = inRow2 + p1[x];
				const byte *pix4 = inRow2 + p2[x];
				if( palette )
				{
					pix1 = palette + 4 * *pix1;
					pix2 = palette + 4 * *pix2;
					pix3 = palette + 4 * *pix3;
					pix4 = palette + 4 * *pix4;
				}""",
        "\n\treturn scaledImage;\n}\n": """
	return scaledImage;
}

""" + signature + """
{
	return GL_ResampleTextureWithPalette( source, inWidth, inHeight, outWidth, outHeight, isNormalMap, NULL );
}

byte *GL_ResampleIndexedTexture( const byte *source, const byte *palette,
	int inWidth, int inHeight, int outWidth, int outHeight )
{
	return GL_ResampleTextureWithPalette( source, inWidth, inHeight, outWidth, outHeight, false, palette );
}
""",
    })


def compact_blending(source_dir, output):
    header = adapt(source_dir / "r_local.h", output / "r_local.h", {
        "// #define SEPARATE_BLIT": "#define SEPARATE_BLIT",
        # two buffers of these are as large as one was
        "\tint            u, v, count;\n\tstruct espan_s *pnext;":
            "\tunsigned       u : 11, count : 11, v : 10;\n\tstruct espan_s *pnext;",
        "\timage_t            *image;\n\tbyte               data[4];":
            "\timage_t            *image;\n\tunsigned           drawn; // the pieces before this one read the texels\n"
            "\tbyte               data[4];",
        "extern short        *d_pzbuffer;":
            "extern short        *d_pzbuffer;\nextern short        *d_pzspare; // for the next view, or NULL",
        "#define MAX_TEXTURES    1024": "#define MAX_TEXTURES    2048",
        "byte           numMips;": "byte           skyboxOnly;\n\tbyte           numMips;",
        "char           name[256];": "char           *name;",
        "extern viddef_t vid;": "extern viddef_t vid;\n#include \"profile_esp32.h\"",
        """extern unsigned short r_leafkeys[MAX_MAP_LEAFS];
#else
extern int            r_leafkeys[MAX_MAP_LEAFS];
#endif""": """typedef unsigned short leafkey_t;
#else
typedef int leafkey_t;
#endif
extern leafkey_t *r_leafkeys;
void R_ForgetLeafKeys( const model_t *mod );""",
        "void R_SetupFinalVert( finalvert_t *fv, float x, float y, float z, int light, int s, int t );":
            """void R_SetupFinalVert( finalvert_t *fv, float x, float y, float z, int light, int s, int t );
void R_BeginStudioProjection( void );
void R_EmitStudioVertex( const float *xyz, unsigned int index );""",
        "pixel_t      alphamap[3 * 1024 * 256];":
            "uint32_t     alpha_background[3][1024], alpha_foreground[3][256];",
        "#define SURFCACHE_SIZE_AT_320X240 1024 * 768":
            "#define SURFCACHE_SIZE_AT_320X240 (224 * 1024)",
        next(line for line in (source_dir / "r_local.h").read_text().splitlines()
             if line.startswith("#define BLEND_ALPHA_LOW")): """
static inline pixel_t R_AlphaBlendLow( unsigned int alpha, pixel_t src, pixel_t dst )
{
	const uint32_t sum = vid.alpha_foreground[alpha][src >> 8]
		+ vid.alpha_background[alpha][dst >> 6];
	const unsigned int r = sum >> 16, g = ( sum >> 8 ) & 255, b = sum & 255;
	const unsigned int major = ( ( r >> 2 ) << 5 ) | ( ( g >> 3 ) << 2 ) | ( b >> 3 );
	return ( major << 8 ) | ( ( g & 4 ) << 5 ) | ( ( b & 4 ) << 4 ) | ( dst & 63 );
}
#define BLEND_ALPHA_LOW( alpha, src, dst ) R_AlphaBlendLow( alpha, src, dst )""",
    })
    blit = source_dir / "r_glblit.c"
    text = blit.read_text(encoding="utf-8")
    start = text.index("\n\tfor( unsigned int i = 0; i < 1024; i++ )")
    end = text.index("\n}\n\nstatic qboolean R_AllocScreen", start)
    scanout_start = text.index("void R_BlitScreen( void )")
    scanout_end = text.index("qboolean GAME_EXPORT VID_ScreenShot", scanout_start)
    adapt(blit, output / blit.name, {
        "if( gpGlobals->height < 128 )\n\t\tgpGlobals->height = 128;":
            "if( gpGlobals->height < 120 )\n\t\tgpGlobals->height = 120;",
        text[start:end]: """
	// Pack each channel into its own byte. The two weighted terms never carry
	// into the neighboring channel, and retain the original division rounding.
	for( unsigned int i = 0; i < 1024; ++i )
	{
		const unsigned int color = ( i << 6 ) | 56;
		const unsigned int r = (( color >> 13 ) << 2 ) | (( color >> 4 ) & 2 );
		const unsigned int g = (( color >> 7 ) & 56 ) | (( color >> 5 ) & 4 ) | (( color >> 3 ) & 2 );
		const unsigned int b = (( color >> 5 ) & 24 ) | (( color >> 4 ) & 4 ) | (( color >> 2 ) & 2 );
		for( unsigned int k = 0; k < 3; ++k )
		{
			const unsigned int w = 5 - k;
			vid.alpha_background[k][i] = ( r * w / 7 << 16 ) | ( g * w / 7 << 8 ) | ( b * w / 7 );
		}
	}
	for( unsigned int i = 0; i < 256; ++i )
	{
		const unsigned int r = (( i >> 5 ) << 2 ) | 4;
		const unsigned int g = (( i >> 2 ) & 7 ) * 8 | 3;
		const unsigned int b = ( i & 3 ) * 8 | 3;
		for( unsigned int k = 0; k < 3; ++k )
		{
			const unsigned int w = k + 2;
			vid.alpha_foreground[k][i] = ( r * w / 7 << 16 ) | ( g * w / 7 << 8 ) | ( b * w / 7 );
		}
	}""", text[scanout_start:scanout_end]: """static inline pixel_t R_Output565( pixel_t pixel )
{
	return vid.screen_major[pixel >> 8] | vid.screen_minor[pixel & 255];
}

static void R_ConvertScreen( pixel_t *buffer )
{
	// Same per-pixel R_Output565 mapping; the host splits the rows across both cores.
	xash_convert_screen( buffer, swblit.stride, vid.buffer, vid.rowbytes, vid.width, vid.height,
		vid.screen_major, vid.screen_minor );
}

void R_BlitScreen( void )
{
	pixel_t *buffer = swblit.pLockBuffer();
	if( !buffer || gpGlobals->width != vid.width || gpGlobals->height != vid.height )
	{
		R_AllocScreen();
		return;
	}

	// The Waveshare PPA rotates and scales the landscape RGB565 frame.
	XASH_PROFILE( PROFILE_BLIT, R_ConvertScreen( buffer ) );
	swblit.pUnlockBuffer();
}

static uint32_t Get8888PixelAt( int u, int start )
{
	const pixel_t color = R_Output565( vid.buffer[start + u] );
	const uint32_t red = (((color >> 11) & 31) * 527 + 23) >> 6;
	const uint32_t green = (((color >> 5) & 63) * 259 + 33) >> 6;
	const uint32_t blue = ((color & 31) * 527 + 23) >> 6;
	return 0xff000000 | (red << 16) | (green << 8) | blue;
}

"""})
    return header


def move_renderer_scratch(source_dir, output):
    main = source_dir / "r_main.c"
    text = main.read_text(encoding="utf-8")
    start = text.index("\tedge_t ledges[NUMSTACKEDGES")
    end = text.index("\n\n", start)
    declarations = text[start:end]
    if text.count(declarations) != 2:
        raise ValueError("Expected edge scratch in both brush and world passes")
    text = text.replace(declarations + "\n\n", "")
    scratch = "\n".join(f"static {line.lstrip()}" if line.lstrip().startswith(("edge_t", "surf_t"))
                        else line for line in declarations.splitlines())
    text = text.replace("extern qboolean alphaspans;",
                        "extern qboolean alphaspans;\n\n"
                        "// The software renderer serializes world and brush passes.\n"
                        + scratch)
    text = text.replace("\tR_EdgeDrawing();", "\tXASH_PROFILE( PROFILE_WORLD, R_EdgeDrawing() );")
    text = text.replace("\tR_DrawEntitiesOnList();",
                        "\tXASH_PROFILE( PROFILE_ENTITIES, R_DrawEntitiesOnList() );")
    first = text.index("void R_DrawBrushModel( cl_entity_t *pent )")
    last = text.index("static void R_EdgeDrawing( void )", first)
    brush = text[first:last]
    previous = brush
    begin = "\tR_BeginEdgeFrame();\n\n\tvec3_t oldorigin = Vec3( tr.modelorg );\n\tinsubmodel = true;\n\n"
    brush = brush.replace(begin, "")
    brush = brush.replace("\talphaspans = true;", begin + "\talphaspans = true;")
    brush = brush.replace("\tR_ScanEdges();", "\tif( edge_p != r_edges || sw_drawflat.value ) R_ScanEdges();")
    if previous == brush or brush.count(begin) != 1:
        raise ValueError("Unexpected standalone brush pass")
    text = text[:first] + brush + text[last:]
    (output / main.name).write_text(text, encoding="utf-8")
    adapt(source_dir / "r_polyse.c", output / "r_polyse.c", {
        "spanpackage_t spans[DPS_MAXSPANS];": "static spanpackage_t spans[DPS_MAXSPANS];",
    })
    adapt(source_dir / "r_edge.c", output / "r_edge.c", {
        "void R_ScanEdges( void )": "extern qboolean alphaspans;\n\nvoid R_ScanEdges( void )",
        "byte basespans[MAXSPANS * sizeof( espan_t ) + CACHE_SIZE];":
            "static byte basespans[2][MAXSPANS * sizeof( espan_t ) + CACHE_SIZE];\n"
            "\tstatic int  turn;\n\tstatic unsigned drawn[2]; // the pieces before these use the spans and the depth of a turn",
        "int bottom = RI.vrectbottom - 1;\n\n\tfor( iv = 0; iv < bottom; iv++ )": """
	// The rows above a small view (the spectator's inset) still have the edges of the view drawn before it:
	// R_BeginEdgeFrame clears only the rows of this view.
	int top = RI.vrect.y, bottom = RI.vrectbottom - 1;
	if( alphaspans && !sw_drawflat.value )
	{
		// Each emitted edge is inserted on its first row and removed on its
		// last row. No background pixels are drawn by the translucent pass.
		while( top <= bottom && !newedges[top] ) ++top;
		if( top > bottom ) return;
		while( bottom > top && !removeedges[bottom] ) --bottom;
	}

	for( iv = top; iv < bottom; iv++ )""",
        # Nothing was drawn where the view shows no part of the map (around the overview map, a spectator outside
        # the walls), so old pictures stayed there.
        "\t\t\telse if( s->flags & SURF_DRAWSKY )\n\t\t\t\tD_BackgroundSurf( s );": """\t\t\telse if( s == &surfaces[1] )
			{
				d_zistepu = d_zistepv = 0;
				d_ziorigin = -0.9;
				D_FlatFillSurface( s, 0 );
				D_DrawZSpans( s->spans );
			}
			else if( s->flags & SURF_DRAWSKY )
				D_BackgroundSurf( s );""",
    })


def compact_lighting(source_dir, output, fuse_light_rb=False):
    header = output / "r_local.h"
    adapt(header, header, {
        "pixel_t      colormap[32 * 8192];               // 8192 * light levels":
            "uint16_t     light_components[8192];\n"
            "\tpixel_t      light_r[32][32], light_g[32][64], light_b[32][32];",
        "#include \"profile_esp32.h\"": """#include "profile_esp32.h"

static inline pixel_t R_LightPixel( pixel_t source, int light )
{
	const unsigned int level = ( (unsigned int)light >> 8 ) & 31;
	const unsigned int components = vid.light_components[source >> 3];
	return vid.light_r[level][components & 31]
		| vid.light_g[level][( components >> 5 ) & 63]
		| vid.light_b[level][components >> 11] | ( source & 7 );
}""",
    })
    blit = output / "r_glblit.c"
    text = blit.read_text(encoding="utf-8")
    start = text.index("\tfor( unsigned int i = 0; i < 8192; i++ )")
    end = text.index("\t// Pack each channel into its own byte.", start)
    adapt(blit, blit, {text[start:end]: """	// The original shade table applies independent scales to each channel.
	for( unsigned int i = 0; i < 8192; ++i )
	{
		const unsigned int major = i >> 5, minor = ( i & 31 ) << 3;
		const unsigned int r = ( ( major >> 5 ) << 2 ) | MOVE_BIT( minor, 5, 1 );
		const unsigned int g = ( ( ( major >> 2 ) & 7 ) << 3 )
			| MOVE_BIT( minor, 7, 2 ) | MOVE_BIT( minor, 4, 1 );
		const unsigned int b = ( ( major & 3 ) << 3 )
			| MOVE_BIT( minor, 6, 2 ) | MOVE_BIT( minor, 3, 1 );
		vid.light_components[i] = r | ( g << 5 ) | ( b << 11 );
	}
	for( unsigned int level = 0; level < 32; ++level )
	{
		for( unsigned int value = 0; value < 32; ++value )
		{
			const unsigned int shade = value * level >> 5;
			vid.light_r[level][value] = ( ( shade >> 2 ) << 13 )
				| MOVE_BIT( shade, 1, 5 ) | MOVE_BIT( shade, 0, 2 );
			vid.light_b[level][value] = ( ( shade >> 3 ) << 8 )
				| MOVE_BIT( shade, 2, 6 ) | MOVE_BIT( shade, 1, 3 ) | ( shade & 1 );
		}
		for( unsigned int value = 0; value < 64; ++value )
		{
			const unsigned int shade = value * level >> 5;
			vid.light_g[level][value] = ( ( shade >> 3 ) << 10 )
				| MOVE_BIT( shade, 2, 7 ) | MOVE_BIT( shade, 1, 4 ) | MOVE_BIT( shade, 0, 1 );
		}
	}

"""})
    if fuse_light_rb:
        adapt(header, header, {
            "pixel_t      light_r[32][32], light_g[32][64], light_b[32][32];":
                "pixel_t      light_rb[32][256], light_g[32][32];",
            """	return vid.light_r[level][components & 31]
		| vid.light_g[level][( components >> 5 ) & 63]
		| vid.light_b[level][components >> 11] | ( source & 7 );""": """	return vid.light_rb[level][components & 255]
		| vid.light_g[level][components >> 8] | ( source & 7 );""",
        })
        text = blit.read_text(encoding="utf-8")
        start = text.index("\t\tvid.light_components[i] = r | ( g << 5 ) | ( b << 11 );")
        end = text.index("\t// Pack each channel into its own byte.", start)
        adapt(blit, blit, {text[start:end]: """		// The source's low three bits are carried through separately. Each
		// decoded channel above is even, so store its index divided by two.
		vid.light_components[i] = ( r >> 1 ) | ( ( b >> 1 ) << 4 ) | ( ( g >> 1 ) << 8 );
	}
	for( unsigned int level = 0; level < 32; ++level )
	{
		for( unsigned int r = 0; r < 16; ++r )
		{
			const unsigned int shade_r = ( 2 * r * level ) >> 5;
			const unsigned int packed_r = ( ( shade_r >> 2 ) << 13 )
				| MOVE_BIT( shade_r, 1, 5 ) | MOVE_BIT( shade_r, 0, 2 );
			for( unsigned int b = 0; b < 16; ++b )
			{
				const unsigned int shade_b = ( 2 * b * level ) >> 5;
				const unsigned int packed_b = ( ( shade_b >> 3 ) << 8 )
					| MOVE_BIT( shade_b, 2, 6 ) | MOVE_BIT( shade_b, 1, 3 ) | ( shade_b & 1 );
				vid.light_rb[level][r | ( b << 4 )] = packed_r | packed_b;
			}
		}
		for( unsigned int g = 0; g < 32; ++g )
		{
			const unsigned int shade = ( 2 * g * level ) >> 5;
			vid.light_g[level][g] = ( ( shade >> 3 ) << 10 )
				| MOVE_BIT( shade, 2, 7 ) | MOVE_BIT( shade, 1, 4 ) | MOVE_BIT( shade, 0, 1 );
		}
	}

"""})
    poly = output / "r_polyse.c"
    adapt(poly, poly, {
        "vid.colormap[( src >> 3 ) | (( llight & 0x1F00 ) << 5 )] | ( src & 7 )":
            "R_LightPixel( src, llight )",
    })
    adapt(source_dir / "r_surf.c", output / "r_surf.c", {
        "vid.colormap[( pix >> 3 ) | (( light & 0x1f00 ) << 5 )] | ( pix & 7 )":
            "R_LightPixel( pix, light )",
        # A decal can lie completely above the surface: the unsigned height wrapped around and the loop ran out of
        # the texture (a crash after some minutes of deathmatch).
        "\t\t\theight += y;\n\t\t\ty = 0;": "\t\t\tif( h + y <= 0 )\n\t\t\t\tcontinue;\n\t\t\theight += y;\n\t\t\ty = 0;",
        "\t\tqboolean     transparent;\n": "\t\tqboolean     transparent = false;\n",
    })


def resizable_screen(output):
    """Let the host change the size between two frames (set_mode in video_esp32.c)."""
    blit = output / "r_glblit.c"
    adapt(blit, blit, {
        "\tR_InitCaches();\n\n\tif( swblit.rotate )": "\tif( swblit.rotate )",
        "\tif( d_pzbuffer )\n\t\tfree( d_pzbuffer );\n": "\tR_ReleaseScreen();\n\tR_InitCaches();\n",
        "\tif( vid.buffer )\n\t\tfree( vid.buffer );\n": "",
        "sizeof( pixel_t ), 0 );\n\n\treturn true;": """sizeof( pixel_t ), 0 );
	if( !d_pzbuffer || !vid.buffer )
		gEngfuncs.Host_Error( "Not enough memory for a picture of %d x %d\\n", vid.width, vid.height );
	R_AllocSpareDepth();

	return true;""",
        "\tif( !buffer || gpGlobals->width != vid.width || gpGlobals->height != vid.height )\n\t{": """\tif( !buffer || gpGlobals->width != vid.width || gpGlobals->height != vid.height )
	{
		// changed during this frame, R_BeginFrame starts the next one with the new size
		if( buffer ) return;""",
        "static qboolean R_AllocScreen( void )\n{": """void R_ReleaseSurfaceCache( void );
void R_FinishTriangles( void );

// With a second depth buffer the walls of the next view are found while the models of the last one are still drawn.
// Only where memory is left; given back when something else needs it (platform_esp32.c).
void R_AllocSpareDepth( void )
{
	if( !d_pzspare && vid.buffer )
		d_pzspare = xash_spare_buffer( vid.width * vid.height * 2 + 64 );
}

qboolean R_DropSpareDepth( void )
{
	if( !d_pzspare )
		return false;
	xash_work_needed();
	free( d_pzspare );
	d_pzspare = NULL;
	return true;
}

// The next frame allocates them again, in the size of that time.
void R_ReleaseScreen( void )
{
	R_FinishTriangles();
	xash_picture_needed();
	R_DropSpareDepth();
	free( d_pzbuffer );
	free( vid.buffer );
	d_pzbuffer = NULL;
	vid.buffer = NULL;
	R_ReleaseSurfaceCache();
}

void R_CheckScreenSize( void )
{
	if( !vid.buffer || gpGlobals->width != vid.width || gpGlobals->height != vid.height )
		R_AllocScreen();
}

static qboolean R_AllocScreen( void )
{""",
    })
    adapt(blit, blit, {
        "void R_CheckScreenSize( void )\n{": """// The menu is drawn on a larger picture than the game (video_esp32.c). It starts as the game's picture, enlarged.
static struct
{
	pixel_t *buffer;	// the game's, NULL: not in use
	int width, height, rowbytes;
	uint stride;
} game_picture;

typedef struct
{
	pixel_t *to;
	const pixel_t *from;
	int to_stride, from_stride, to_height, from_height, x, y, width;
	uint step;
} scaled_picture_t;

static void R_ScaleRows( void *context, int first, int end )
{
	const scaled_picture_t *p = context;
	int last = -1;

	for( int v = first; v < end; v++ )
	{
		const int row = ( p->y + v ) * p->from_height / p->to_height;
		pixel_t *to = p->to + ( p->y + v ) * p->to_stride + p->x;

		if( row == last )
		{
			memcpy( to, to - p->to_stride, p->width * sizeof( *to ));
			continue;
		}
		last = row;

		const pixel_t *from = p->from + row * p->from_stride;
		uint at = p->x * p->step;
		for( int u = 0; u < p->width; u++, at += p->step )
			to[u] = from[at >> 16];
	}
}

// The part of the target at x, y with this size.
static void R_ScalePicture( const vrect_t *part, pixel_t *to, int to_width, int to_height, int to_stride,
	const pixel_t *from, int from_width, int from_height, int from_stride )
{
	scaled_picture_t p = { to, from, to_stride, from_stride, to_height, from_height, part->x, part->y, part->width,
		( from_width << 16 ) / to_width };

	xash_parallel_for( R_ScaleRows, &p, part->height, 16 );
}

void R_ContinueLargePicture( unsigned short *pixels, int width, int height );

void R_LargePicture( unsigned short *pixels, int width, int height )
{
	const vrect_t all = { .width = width, .height = height };

	R_ScalePicture( &all, pixels, width, height, width, vid.buffer, vid.width, vid.height, vid.rowbytes );
	R_ContinueLargePicture( pixels, width, height );
}

void R_ContinueLargePicture( unsigned short *pixels, int width, int height )
{
	game_picture.buffer = vid.buffer;
	game_picture.width = vid.width;
	game_picture.height = vid.height;
	game_picture.rowbytes = vid.rowbytes;
	game_picture.stride = swblit.stride;
	vid.buffer = pixels;
	vid.width = vid.rowbytes = swblit.stride = width;
	vid.height = height;
}

void R_GamePicture( void )
{
	if( !game_picture.buffer )
		return;
	vid.buffer = game_picture.buffer;
	vid.width = game_picture.width;
	vid.height = game_picture.height;
	vid.rowbytes = game_picture.rowbytes;
	swblit.stride = game_picture.stride;
	game_picture.buffer = NULL;
}

// A 3D view in the menu: the depth buffer has the size of the game's picture. part: in pixels of the target.
void R_CopyPicturePart( unsigned short *to, int to_width, int to_height, const unsigned short *from, int from_width,
	int from_height, int x, int y, int width, int height )
{
	const vrect_t part = { .x = x, .y = y, .width = width, .height = height };

	R_ScalePicture( &part, to, to_width, to_height, to_width, from, from_width, from_height, from_width );
}

unsigned short *R_PictureBuffer( void )
{
	return vid.buffer;
}

void R_CheckScreenSize( void )
{""",
    })
    main = output / "r_main.c"
    adapt(main, main, {
        "void GAME_EXPORT R_NewMap( void )\n{\n": "void R_AllocSpareDepth( void );\n\n"
            "void GAME_EXPORT R_NewMap( void )\n{\n\tR_AllocSpareDepth();\n",
        "void GAME_EXPORT R_BeginFrame( qboolean clearScene )\n{": """void R_CheckScreenSize( void );

void GAME_EXPORT R_BeginFrame( qboolean clearScene )
{
	R_CheckScreenSize();""",
    })
    surface = output / "r_surf.c"
    adapt(surface, surface, {
        """		size = SURFCACHE_SIZE_AT_320X240 * 2;

		pix = vid.width * vid.height * 2;
		if( pix > 64000 )
			size += ( pix - 64000 ) * 3;
""": "\t\tsize = xash_surface_cache_size( vid.width, vid.height );\n",
        "\tint size;\n\tint pix;\n": "\tint size;\n",
        "static void R_ResizeSurfaceCache( int size )\n{": """void R_ReleaseSurfaceCache( void )
{
	if( !sc_base )
		return;
	D_FlushCaches();
	xash_work_needed(); // the spans read it
	Mem_Free( sc_base );
	sc_base = sc_rover = NULL;
}

static void R_ResizeSurfaceCache( int size )
{
	xash_work_needed();""",
        "void D_FlushCaches( void )\n{\n": "void D_FlushCaches( void )\n{\n\tif( !sc_base )\n\t\treturn;\n",
        "\tls_base_surface_cache = size;\n": "\tls_base_surface_cache = size;\n\tls_checked_surface_cache = false;\n",
    })


def textures_on_demand(output):
    """The host may drop a map's texture (model_cache_esp32.c). Ask for it before its pixels are read."""
    header = output / "r_local.h"
    adapt(header, header, {
        "image_t *R_GetTexture( unsigned int texnum );": """image_t *R_GetTexture( unsigned int texnum );
image_t *R_UseTexture( unsigned int texnum ); // for its pixels
void xash_texture_use( unsigned int texnum );
void R_DropTexture( int texnum );""",
    })
    text = header.read_text(encoding="utf-8")
    pixels, = re.findall(r"\tpixel_t +\*alpha_pixels;[^\n]*\n", text)
    adapt(header, header, {pixels: pixels + "\tpixel_t        *palette;    // set when pixels are bytes: their colours\n"})
    image = output / "r_image.c"
    adapt(image, image, {
        "static void GL_ReleaseUploadedPixels( image_t *tex )\n{\n": """void R_FinishTriangles( void );
void R_ForgetSmallPictures( const image_t *tex );

static void GL_ReleaseUploadedPixels( image_t *tex )
{
	R_FinishTriangles(); // they may use it
	xash_work_needed();
	R_ForgetSmallPictures( tex );
	if( tex->palette )
	{
		Mem_Free( tex->palette ); // the pixels follow it
		tex->palette = NULL;
		memset( tex->pixels, 0, sizeof( tex->pixels ));
	}
""",
        "static qboolean GL_UploadTexture( image_t *tex, rgbdata_t *pic )\n{": """/* Room for the four levels of a miptex as they are in the file. Returns where to read them. */
byte *R_IndexedTexture( int texnum, int width, int height, const byte *rgb, qboolean masked )
{
	image_t *tex = &r_images[texnum];

	GL_ReleaseUploadedPixels( tex );
	GL_SetTextureDimensions( tex, width, height, 1 );
	if( tex->width != width || tex->height != height )
		return NULL;

	tex->size = 256 * sizeof( pixel_t ) + width * height / 64 * 85;
	tex->numMips = 4;
	tex->palette = Mem_Malloc( r_temppool, tex->size );

	for( int i = 0; i < 256; i++ )
		tex->palette[i] = GL_PackSoftwarePixel( rgb[i * 3], rgb[i * 3 + 1], rgb[i * 3 + 2] );
	if( masked )
	{
		SetBits( tex->flags, TF_HAS_ALPHA );
		tex->palette[255] = sw_noalphabrushes.value ? 0 : TRANSPARENT_COLOR;
	}

	byte *first = (byte *)( tex->palette + 256 ), *data = first;
	for( int i = 0; i < 4; i++ )
	{
		tex->pixels[i] = (pixel_t *)data;
		data += ( width >> i ) * ( height >> i );
	}
	return first;
}

static qboolean GL_UploadTexture( image_t *tex, rgbdata_t *pic )
{""",
        "static inline pixel_t GL_PackSoftwarePixel": """void R_DropTexture( int texnum )
{
	GL_ReleaseUploadedPixels( &r_images[texnum] );
}

image_t *R_UseTexture( unsigned int texnum )
{
	xash_texture_use( texnum );
	return R_GetTexture( texnum );
}

static inline pixel_t GL_PackSoftwarePixel""",
        "\timage = &r_images[texnum];\n\n\tif( vid.rendermode == kRenderNormal )":
            "\timage = R_UseTexture( texnum );\n\n\tif( vid.rendermode == kRenderNormal )",
    })
    edge = output / "r_edge.c"
    adapt(edge, edge, {
        "\tmiplevel = 0;\n\tcacheblock = R_GetTexture( pface": "\tmiplevel = 0;\n\tcacheblock = R_UseTexture( pface",
        # Brush models always took the largest texture, even far away. The plants of de_airstrip then need 7.5 MB of
        # surface cache in one view, and with 2 MB every surface was built again in every frame: 2.5 FPS.
        "\t\tmiplevel = 1;\n\telse\n\t\tmiplevel = 0;\n":
            "\t\tmiplevel = 1;\n\telse\n\t\tmiplevel = D_MipLevelForScale( s->nearzi * scale_for_mip );\n"
            "\twhile( 1 << miplevel > gEngfuncs.Mod_SampleSizeForFace( pface ))\n\t\tmiplevel--;\n",
        "SURF_DRAWTURB )\n\t{\n\t\tcacheblock = R_GetTexture( pface":
            "SURF_DRAWTURB )\n\t{\n\t\tcacheblock = R_UseTexture( pface",
    })
    surface = output / "r_surf.c"
    adapt(surface, surface, {
        "\tif( surface->dlightframe == tr.framecount )\n\t{\n\t\t// invalidate dlight cache":
            "\tR_UseTexture( r_drawsurf.image - R_GetTexture( 0 ));\n\n"
            "\tif( surface->dlightframe == tr.framecount )\n\t{\n\t\t// invalidate dlight cache",
        # Some maps stretch a texture over surfaces larger than the whole cache for this resolution.
        '\t\tgEngfuncs.Host_Error( "%s: %i > cache size of %i", __func__, size, sc_size );':
            "\t\tR_ResizeSurfaceCache(( size + size / 2 + 8191 ) & ~8191 );",
    })
    indexed_blocks(surface)


def indexed_blocks(surface):
    """Build surfaces from 8-bit textures: a second set of the block functions, reading through the palette."""
    text = surface.read_text(encoding="utf-8")
    copies = []
    for name in ("World", "Generic", "mip0", "mip1", "mip2", "mip3"):
        start = text.index(f"void R_DrawSurfaceBlock8_{name}( void )\n{{")
        body = text[start:text.index("\n}\n", start) + 3].replace("void R_DrawSurfaceBlock8_", "static void R_DrawIndexedBlock_")
        for before, after in {
            "\tpixel_t pix, *psource, *prowdest;\n": """	pixel_t pix, *prowdest;
	const pixel_t *const palette = r_drawsurf.image->palette;
	const byte *psource = (const byte *)r_source + ( pbasesource - r_source );
	const byte *const sourcemax = (const byte *)r_source + ( r_sourcemax - r_source );
""",
            "\tpsource = pbasesource;\n": "",
            "pix = psource[b];": "pix = palette[psource[b]];",
            "psource >= r_sourcemax": "psource >= sourcemax",
        }.items():
            if body.count(before) != 1:
                raise ValueError(f"Unexpected surface block function: {before}")
            body = body.replace(before, after)
        # Stock textures keep their holes in every mip level.
        if "pix == TRANSPARENT_COLOR" not in body:
            body, count = re.subn(r"BLEND_LM\( pix, light \);;?\n", """BLEND_LM( pix, light );
				if( pix == TRANSPARENT_COLOR )
					prowdest[b] = TRANSPARENT_COLOR;
""", body)
            if count != 1:
                raise ValueError("Unexpected surface block function: blending")
        copies.append(body)
    start = text.index("/*\n================\nR_InitCaches")
    surface.write_text(text[:start] + "\n".join(copies) + "\n" + text[start:], encoding="utf-8")
    names = "World", "Generic", "mip0", "mip1", "mip2", "mip3"
    adapt(surface, surface, {
        "static void     (*surfmiptable[4])( void ) = {":
            "".join(f"static void R_DrawIndexedBlock_{name}( void );\n" for name in names) +
            "\nstatic void     (*const indexedmiptable[4])( void ) = {\n" +
            ",\n".join(f"\tR_DrawIndexedBlock_{name}" for name in names[2:]) +
            "\n};\n\nstatic void     (*surfmiptable[4])( void ) = {",
        "\t\tpblockdrawer = surfmiptable[r_drawsurf.surfmip];\n\telse\n\t\tpblockdrawer = R_DrawSurfaceBlock8_Generic;":
            "\t\tpblockdrawer = ( mt->palette ? indexedmiptable : surfmiptable )[r_drawsurf.surfmip];\n\telse\n"
            "\t\tpblockdrawer = mt->palette ? R_DrawIndexedBlock_Generic : R_DrawSurfaceBlock8_Generic;",
        "\t\t\tR_DrawSurfaceBlock8_World();":
            "\t\t\tif( mt->palette ) R_DrawIndexedBlock_World();\n\t\t\telse R_DrawSurfaceBlock8_World();",
    })


def grow_surface_cache(output):
    header = output / "r_local.h"
    adapt(header, header, {
        "void R_InitCaches( void );": """void R_InitCaches( void );
void R_LakeSharkSurfaceCacheFrame( void );
void R_LakeSharkSurfaceCacheUnloaded( void );""",
    })
    surface = output / "r_surf.c"
    adapt(surface, surface, {
        "void R_InitCaches( void )\n{": """static int ls_base_surface_cache;
static qboolean ls_checked_surface_cache;
static void R_ResizeSurfaceCache( int size );

void R_InitCaches( void )
{""",
        "\tgEngfuncs.Con_Printf( \"%s surface cache\\n\", Q_memprint( size ));\n\n\tsc_size = size;": """\tls_base_surface_cache = size;
	R_ResizeSurfaceCache( size );
}

void R_LakeSharkSurfaceCacheFrame( void )
{
	const int small_cache = Q_max( ls_base_surface_cache, 1024 * 1024 );
	const qboolean shrink = xash_surface_cache_must_shrink();

	if( !sc_base )
		return;
	// Memory ran short during this map: 1 MB of textures saves more than it costs here.
	if( ls_checked_surface_cache )
	{
		if( shrink && sc_size > small_cache )
			R_ResizeSurfaceCache( small_cache );
		return;
	}
	ls_checked_surface_cache = true;
	for( int target = 2 * 1024 * 1024; target >= 1024 * 1024; target /= 2 )
	{
		if( sw_surfcacheoverride.value || sc_size >= target || !xash_surface_cache_can_grow( sc_size, target ))
			continue;
		R_ResizeSurfaceCache( target );
		break;
	}
}

void R_LakeSharkSurfaceCacheUnloaded( void )
{
	ls_checked_surface_cache = false;
	if( sc_base && sc_size > ls_base_surface_cache )
		R_ResizeSurfaceCache( ls_base_surface_cache );
}

static void R_ResizeSurfaceCache( int size )
{
	gEngfuncs.Con_Printf( "%s surface cache\\n", Q_memprint( size ));""",
        "\tsc_base = (surfcache_t *)Mem_Calloc( r_temppool, size );":
            "\tsc_size = size;\n\tsc_base = (surfcache_t *)Mem_Calloc( r_temppool, size );",
    })
    main = output / "r_main.c"
    adapt(main, main, {
        "\tR_RenderScene();": """\tif( FBitSet( RI.rvp.flags, RF_DRAW_WORLD ))
		R_LakeSharkSurfaceCacheFrame();
	R_RenderScene();""",
    })
    context = output / "r_context.c"
    adapt(context, context, {
        "\ttr.map_unload = true;": "\ttr.map_unload = true;\n\tR_LakeSharkSurfaceCacheUnloaded();",
    })


def optimize_vertex_and_clip(source_dir, output):
    tri = source_dir / "r_triapi.c"
    text = tri.read_text(encoding="utf-8")
    start = text.index("void GAME_EXPORT TriTexCoord2f( float u, float v )")
    end = text.index("\n\n/*", start)
    adapt(tri, output / tri.name, {text[start:end]: """static inline short R_ScaleModelUV( float coord, int dimension )
{
	if( coord >= 0 && coord <= 1 )
	{
		coord = bound( 0.01f, coord, 0.99f );
		const float product = coord * dimension;
		const int texel = (int)product;
		// Correct a rounded-up integer to match the original double calculation.
		return texel - ( (float)texel == product && __builtin_fmaf( coord, dimension, -product ) < 0 );
	}
	coord = fmodf( coord, 10 );
	if( !( coord < 1000 && coord > -1000 ))
		return dimension * (double)0.01f;
	// Scrolling beam and sprite coordinates land here every vertex, and the
	// double wrap below is soft-float. Wrap in float (within 2^-24 of the double
	// value) and keep the answer only when it is clear of a texel edge or the
	// clamp edges by far more than that error; otherwise take the exact path.
	float wf = coord;
	while( wf < 0 ) wf += 1;
	while( wf > 1 ) wf -= 1;
	if( wf > 0.0101f && wf < 0.9899f )
	{
		const float pf = wf * dimension;
		const float frac = pf - (int)pf;
		if( frac > 0.001f && frac < 0.999f )
			return (short)(int)pf;
	}
	else if( wf < 0.0099f || wf > 0.9901f )
	{
		static int clamp_dimension = -1;
		static short clamp_low, clamp_high;
		if( dimension != clamp_dimension )
		{
			clamp_dimension = dimension;
			// The renderer builds with -fsingle-precision-constant: bound()
			// below multiplies by the float constants widened to double.
			clamp_low = dimension * (double)0.01f;
			clamp_high = dimension * (double)0.99f;
		}
		return wf < 0.5f ? clamp_low : clamp_high;
	}
	double wrapped = coord;
	while( wrapped < 0 ) wrapped += 1;
	while( wrapped > 1 ) wrapped -= 1;
	return dimension * bound( 0.01, wrapped, 0.99 );
}

void GAME_EXPORT TriTexCoord2f( float u, float v )
{
	s = R_ScaleModelUV( u, r_affinetridesc.skinwidth );
	t = R_ScaleModelUV( v, r_affinetridesc.skinheight );
}"""})

    projected = output / tri.name
    text = projected.read_text(encoding="utf-8")
    start = text.index("void GAME_EXPORT TriVertex3f( float x, float y, float z )")
    end = text.index("\n\n/*", start)
    vertex = text[start:end].replace(
        "void GAME_EXPORT TriVertex3f( float x, float y, float z )",
        "static void R_SubmitTriVertex( float x, float y, float z, const finalvert_t *projected )",
    )
    vertex, placed = re.subn(r"\bsetup\( (&triv\[\w+\]), x, y, z, light << 8, s, t \);",
                             r"if( projected )\n\t\t\tR_PlaceTriVertex( \1, projected );\n"
                             r"\t\telse\n\t\t\tsetup( \1, x, y, z, light << 8, s, t );", vertex)
    if placed != 3:
        raise ValueError("Unexpected TriVertex3f")
    adapt(projected, projected, {text[start:end]: """static inline void R_PlaceTriVertex( finalvert_t *vertex, const finalvert_t *projected )
{
	*vertex = *projected;
	vertex->l = light << 8;
	vertex->s = s << 16;
	vertex->t = t << 16;
}

""" + vertex + """

void GAME_EXPORT TriVertex3f( float x, float y, float z )
{
	R_SubmitTriVertex( x, y, z, NULL );
}

enum { STUDIO_PROJECTION_SLOTS = 1024 };
static struct
{
	unsigned int epoch, index;
	finalvert_t vertex;
} studio_projection[STUDIO_PROJECTION_SLOTS];
static unsigned int studio_projection_epoch;

void R_BeginStudioProjection( void )
{
	if( ++studio_projection_epoch == 0 )
	{
		memset( studio_projection, 0, sizeof( studio_projection ) );
		studio_projection_epoch = 1;
	}
}

// Each worker owns its indices. Never wrap into another worker's slot.
void R_PreprojectStudioVertex( const float *xyz, unsigned int index )
{
	if( index >= STUDIO_PROJECTION_SLOTS )
		return;
	R_SetupFinalVert( &studio_projection[index].vertex, xyz[0], xyz[1], xyz[2], 0, 0, 0 );
	studio_projection[index].index = index;
	studio_projection[index].epoch = studio_projection_epoch;
}

void R_EmitStudioVertex( const float *xyz, unsigned int index )
{
	if( vid.is2d )
	{
		TriVertex3f( xyz[0], xyz[1], xyz[2] );
		return;
	}
	const unsigned int slot = index & ( STUDIO_PROJECTION_SLOTS - 1 );
	if( studio_projection[slot].index != index ||
		studio_projection[slot].epoch != studio_projection_epoch )
	{
		R_SetupFinalVert( &studio_projection[slot].vertex, xyz[0], xyz[1], xyz[2], 0, 0, 0 );
		studio_projection[slot].index = index;
		studio_projection[slot].epoch = studio_projection_epoch;
	}
	R_SubmitTriVertex( 0, 0, 0, &studio_projection[slot].vertex );
}"""})

    studio = source_dir / "r_studio.c"
    adapt(studio, output / studio.name, {
        # Undeclared in upstream 22b0fb39.
        "studiohdr_t *ptexturehdr, int index )\n{\n\tmstudiotexture_t *ptexture = NULL;\n":
            "studiohdr_t *ptexturehdr, int index )\n{\n\tmstudiotexture_t *ptexture = NULL;\n\tint numtextures;\n",
        "void R_StudioDrawPoints( void )\n{":
            "void R_StudioDrawPoints( void )\n{\n\tR_BeginStudioProjection();",
        # loader.mdl has 1038 corners, garg.mdl 1198 normals
        "\t#define MAXSTUDIOVERTS 1024": "\t#define MAXSTUDIOVERTS 1280",
        "TriTexCoord2f( ptricmds[2] * s, ptricmds[3] * t );\n\t\t\tTriVertex3fv( g_studio.verts[ptricmds[0]] );":
            "TriTexCoord2f( ptricmds[2] * s, ptricmds[3] * t );\n\t\t\tR_EmitStudioVertex( g_studio.verts[ptricmds[0]], ptricmds[0] );",
    })

    bsp = source_dir / "r_bsp.c"
    adapt(bsp, output / bsp.name, {
        """#if XASH_LOW_MEMORY
unsigned short r_leafkeys[MAX_MAP_LEAFS];
#else
int r_leafkeys[MAX_MAP_LEAFS];
#endif""": """leafkey_t *r_leafkeys;
static const model_t *leafkey_world;

void R_ForgetLeafKeys( const model_t *mod )
{
	if( leafkey_world == mod )
	{
		// The engine releases the owning model pool after this callback.
		leafkey_world = NULL;
		r_leafkeys = NULL;
	}
}

static void R_SetupLeafKeys( model_t *world )
{
	if( leafkey_world == world ) return;

	// numleafs on a published world is the visibility count. Brush leaves
	// outside that count can still be reached through the BSP's child links.
	size_t count = 1;
	for( int i = 0; i < world->numnodes; ++i )
	{
		for( int side = 0; side < 2; ++side )
		{
			mnode_t *child = node_child( &world->nodes[i], side, world );
			if( child->contents >= 0 ) continue;
			size_t index = (mleaf_t *)child - world->leafs;
			if( index >= MAX_MAP_LEAFS )
			{
				gEngfuncs.Host_Error( "BSP leaf index exceeds renderer limit" );
				return;
			}
			if( count <= index ) count = index + 1;
		}
	}
	r_leafkeys = Mem_Calloc( world->mempool, count * sizeof( *r_leafkeys ));
	leafkey_world = world;
}""",
        "RI.currentmodel = WORLDMODEL;": "RI.currentmodel = WORLDMODEL;\n\tR_SetupLeafKeys( RI.currentmodel );",
        "double d, dot;": "float dot;",
        """d = DotProduct( rejectpt, qfrustum.view_clipplanes[i].normal );
			d -= qfrustum.view_clipplanes[i].dist;

			if( d <= 0 )""":
            """if( DotProduct( rejectpt, qfrustum.view_clipplanes[i].normal ) <= qfrustum.view_clipplanes[i].dist )""",
        """d = DotProduct( acceptpt, qfrustum.view_clipplanes[i].normal );
			d -= qfrustum.view_clipplanes[i].dist;

			if( d >= 0 )""":
            """if( DotProduct( acceptpt, qfrustum.view_clipplanes[i].normal ) >= qfrustum.view_clipplanes[i].dist )""",
    })
    context = source_dir / "r_context.c"
    adapt(context, output / context.name, {
        "static void Mod_BrushUnloadTextures( model_t *mod )": """static void R_ReleaseSkyFaces( void )
{
	for( int i = 0; i < SKYBOX_MAX_SIDES; ++i )
	{
		int handle = tr.skyboxTextures[i];
		tr.skyboxTextures[i] = 0;
		if( handle <= 0 || handle >= MAX_TEXTURES || handle == tr.defaultTexture )
			continue;
		// The same handle may appear on multiple faces.
		for( int j = i + 1; j < SKYBOX_MAX_SIDES; ++j )
			if( tr.skyboxTextures[j] == handle ) tr.skyboxTextures[j] = 0;
		if( R_GetTexture( handle )->skyboxOnly )
			GL_FreeTexture( handle );
	}
}

static void Mod_BrushUnloadTextures( model_t *mod )""",
        "gEngfuncs.Con_Printf( \"Unloading world\\n\" );": """if( FBitSet( mod->flags, MODEL_WORLD ))
	{
		R_ReleaseSkyFaces();
		gEngfuncs.Con_Printf( "Unloading world\\n" );
	}""",
        """	// TODO: R_UnloadSkybox();
	if( !skyboxTextures )
	{
		memset( tr.skyboxTextures, 0, sizeof( tr.skyboxTextures ));""": """	if( !skyboxTextures )
	{
		R_ReleaseSkyFaces();""",
        "Mod_UnloadTextures( mod );": "R_ForgetLeafKeys( mod );\n\t\tMod_UnloadTextures( mod );",
        "// Mod_StudioUnloadTextures( mod->cache.data );": "Mod_StudioUnloadTextures( mod->cache.data );",
        "return R_GetTexture( texnum )->name;": """static const char emptyName[2] = { 0 };
	const char *name = R_GetTexture( texnum )->name;
	return name ? name : emptyName;""",
    })


def single_precision_rounding(source_dir, output):
    # The P4 FPU is single precision. floor/ceil of a float expression promote
    # to soft-float double; floorf/ceilf return the same integers.
    adapt(source_dir / "r_rast.c", output / "r_rast.c", {
        "ceilv0 = (int) ceil( v0 );": "ceilv0 = (int) ceilf( v0 );",
        "r_ceilv1 = (int) ceil( r_v1 );": "r_ceilv1 = (int) ceilf( r_v1 );",
    })
    # Per vertex and local light: hardware fsqrt.s instead of soft sqrt + divide.
    studio = output / "r_studio.c"
    adapt(studio, studio, {
        "( r2 * sqrt( r2 ))": "( r2 * sqrtf( r2 ))",
    })


SINCOS_DOUBLE = "\t*sine = sin( radians );\n\t*cosine = cos( radians );"
SINCOS_FLOAT = "\t*sine = sinf( radians );\n\t*cosine = cosf( radians );"


# Vector lengths and normals took sqrt of a float in double (soft-float). For a
# float argument, sqrtf equals (float)sqrt exactly; the length macros become float.
FLOAT_SQRT = {
    "#define VectorLength(a) ( sqrt( DotProduct( a, a )))":
        "#define VectorLength(a) ( sqrtf( DotProduct( a, a )))",
    "#define VectorDistance(a, b) (sqrt( VectorDistance2( a, b )))":
        "#define VectorDistance(a, b) (sqrtf( VectorDistance2( a, b )))",
    "#define VectorNormalize( v ) { float ilength = (float)sqrt(DotProduct((v), (v)));":
        "#define VectorNormalize( v ) { float ilength = sqrtf(DotProduct((v), (v)));",
    "#define VectorNormalize2( v, dest ) {float ilength = (float)sqrt(DotProduct((v),(v)));":
        "#define VectorNormalize2( v, dest ) {float ilength = sqrtf(DotProduct((v),(v)));",
}


def float_sincos(root, output):
    # SinCos takes and returns floats but called double sin/cos, which are
    # soft-float on the P4. The output directory is first on the include path.
    adapt(root / "public/xash3d_mathlib.h", output / "xash3d_mathlib.h",
          {SINCOS_DOUBLE: SINCOS_FLOAT, **FLOAT_SQRT})


def finish_before_screenshot(output):
    adapt(output / "r_glblit.c", output / "r_glblit.c", {
        "\tuint flags = IMAGE_FLIP_Y;\n\tint  width = 0, height = 0;\n":
            "\tuint flags = IMAGE_FLIP_Y;\n\tint  width = 0, height = 0;\n\n\txash_work_needed();\n",
    })


def keep_view_for_sky(output):
    adapt(output / "r_main.c", output / "r_main.c", {
        "\ttr.framecount++;\n\n\tif( tr.map_unload )":
            "\ttr.framecount++;\n\n\textern unsigned sky_drawn; // the view changes now\n"
            "\txash_wait_pieces( sky_drawn );\n\n\tif( tr.map_unload )",
    })


def forget_decals(source_dir, output):
    """A map that is joined again stays in memory, and its surfaces kept pointing into the emptied pool.

    New decals then ended up in the lists of two surfaces, a list could close to a ring, and drawing it never ended.
    The shapes of the old decals were not freed either.
    """
    adapt(source_dir / "r_decals.c", output / "r_decals.c", {
        "\tmemset( gDecalPool, 0, sizeof( gDecalPool ));":
            """\tfor( int i = 0; i < MAX_RENDER_DECALS; i++ )
\t{
\t\tif( gDecalPool[i].polys )
\t\t\tMem_Free( gDecalPool[i].polys );
\t}
\tmemset( gDecalPool, 0, sizeof( gDecalPool ));""",
    })
    adapt(output / "r_main.c", output / "r_main.c", {
        "\tR_ClearDecals(); // clear all level decals":
            """\tR_ClearDecals(); // clear all level decals
\tfor( int i = 0; i < world->numsurfaces; i++ )
\t\tworld->surfaces[i].pdecals = NULL; // in case the level hasn't been reloaded""",
    })


def fast_skybox(output):
    # The skybox is sampled per pixel. Face selection used fabs() on floats,
    # which promotes to soft-float double on the P4 three times per pixel, and
    # every pixel looked its face texture up by handle. Use fabsf (identical
    # results: the float-to-double conversion is exact), inline the same
    # projection and divides, and fetch the six faces once per surface.
    edge = output / "r_edge.c"
    adapt(edge, edge, {
        "static void D_SkyboxFillSurface( surf_t *surf )\n{\n": """static inline int D_SkyboxAxisFast( const float *dir )
{
	const float av0 = fabsf( dir[0] ), av1 = fabsf( dir[1] ), av2 = fabsf( dir[2] );

	if( av0 > av1 && av0 > av2 )
		return ( dir[0] < 0 ) ? 1 : 0;
	else if( av1 > av2 && av1 > av0 )
		return ( dir[1] < 0 ) ? 3 : 2;
	return ( dir[2] < 0 ) ? 5 : 4;
}

static inline pixel_t D_SkyboxSampleFast( const float *dir, const image_t *const faces[SKYBOX_MAX_SIDES] )
{
	const int axis = D_SkyboxAxisFast( dir );
	int j = vec_to_st[axis][2];
	const float dv = ( j > 0 ) ? dir[j - 1] : -dir[-j - 1];

	if( dv == 0.0f )
		return 0;

	j = vec_to_st[axis][0];
	float s = ( j < 0 ) ? -dir[-j - 1] / dv : dir[j - 1] / dv;
	j = vec_to_st[axis][1];
	float t = ( j < 0 ) ? -dir[-j - 1] / dv : dir[j - 1] / dv;

	s = ( s + 1.0f ) * 0.5f;
	t = 1.0f - ( t + 1.0f ) * 0.5f;
	s = bound( 0.0f, s, 1.0f );
	t = bound( 0.0f, t, 1.0f );

	const image_t *tex = faces[axis];
	const int tx = Q_min((int)( s * tex->width ), tex->width - 1 );
	const int ty = Q_min((int)( t * tex->height ), tex->height - 1 );
	return tex->pixels[0][ty * tex->width + tx];
}

static void D_SkyboxFillSurface( surf_t *surf )
{
	// Skies like Xen's "black" are one colour on every face: fill those spans
	// flat. The check rescans the faces only when the skybox changes.
	static int known_ids[SKYBOX_MAX_SIDES];
	static int flat_color = -1;
	const image_t *faces[SKYBOX_MAX_SIDES];
	qboolean same = true;
	for( int i = 0; i < SKYBOX_MAX_SIDES; i++ )
	{
		const int id = tr.skyboxTextures[r_skyTexOrder[i]];
		faces[i] = R_GetTexture( id );
		if( id != known_ids[i] )
			same = false;
	}
	if( !same )
	{
		flat_color = faces[0]->pixels[0] ? faces[0]->pixels[0][0] : -1;
		for( int i = 0; i < SKYBOX_MAX_SIDES; i++ )
		{
			known_ids[i] = tr.skyboxTextures[r_skyTexOrder[i]];
			const pixel_t *p = faces[i]->pixels[0];
			const int n = faces[i]->width * faces[i]->height;
			for( int k = 0; flat_color >= 0 && k < n; k++ )
				if( !p || p[k] != flat_color )
					flat_color = -1;
		}
	}
	if( flat_color >= 0 )
	{
		for( espan_t *span = surf->spans; span; span = span->pnext )
		{
			pixel_t *pdest = d_viewbuffer + r_screenwidth * span->v + span->u;
			for( int u = 0; u < span->count; u++ )
				pdest[u] = (pixel_t)flat_color;
		}
		return;
	}

""",
    })
    text = edge.read_text(encoding="utf-8")
    begin = text.index("\tfor( espan_t *span = surf->spans; span; span = span->pnext )\n", text.index("\t\t\t\tpdest[u] = (pixel_t)flat_color;"))
    end = text.index("\n}\n", begin)
    text = text[:begin] + """	if( memcmp( sky_faces, faces, sizeof( sky_faces )))
	{
		xash_view_needed();
		memcpy( sky_faces, faces, sizeof( sky_faces ));
	}

	// R_RenderScene has waited for the sky of the last view.
	if( sky_frame != tr.framecount )
		sky_frame = tr.framecount, sky_count = 0;

	int first = -1; // of the spans that are not in a piece yet

	for( espan_t *span = surf->spans; span; span = span->pnext )
	{
		if( first >= 0 && ( sky_count - first == 8 || sky_count == ARRAYSIZE( sky_spans )))
		{
			xash_later_view( D_SkyboxFillSpans, d_viewbuffer, first, sky_count, xash_free );
			first = -1;
		}
		if( sky_count == ARRAYSIZE( sky_spans ))
			xash_view_needed(), sky_count = 0;
		if( first < 0 )
			first = sky_count;
		sky_spans[sky_count++] = span;
	}
	if( first >= 0 )
		xash_later_view( D_SkyboxFillSpans, d_viewbuffer, first, sky_count, xash_free );
	sky_drawn = xash_next_piece();""" + text[end:]
    text = text.replace("static void D_SkyboxFillSurface( surf_t *surf )\n", """static const image_t *sky_faces[SKYBOX_MAX_SIDES];
static const espan_t *sky_spans[1024];
static int           sky_count;
static int           sky_frame;
unsigned             sky_drawn; // the pieces before this one still use the present view

// Where a ray meets the cube: the face, and the texel in 16.16. -1 for a ray along the face.
static inline int D_SkyboxTexel( const float *dir, int *s, int *t )
{
	const int axis = D_SkyboxAxisFast( dir );
	int       j = vec_to_st[axis][2];
	const float dv = ( j > 0 ) ? dir[j - 1] : -dir[-j - 1];

	if( dv == 0.0f )
		return -1;

	const float   scale = 0.5f / dv;
	const image_t *tex = sky_faces[axis];

	j = vec_to_st[axis][0];
	const float fs = 0.5f + ( ( j < 0 ) ? -dir[-j - 1] : dir[j - 1] ) * scale;
	j = vec_to_st[axis][1];
	const float ft = 0.5f - ( ( j < 0 ) ? -dir[-j - 1] : dir[j - 1] ) * scale;

	const int ts = bound( 0.0f, fs, 1.0f ) * ( tex->width << 16 ), tt = bound( 0.0f, ft, 1.0f ) * ( tex->height << 16 );

	*s = Q_min( ts, ( tex->width << 16 ) - 1 );
	*t = Q_min( tt, ( tex->height << 16 ) - 1 );
	return axis;
}

static void D_SkyboxFillSpans( void *context, int begin, int end )
{
	(void)context;
	for( ; begin < end; begin++ )
	{
		const espan_t *span = sky_spans[begin];
		pixel_t       *pdest = d_viewbuffer + r_screenwidth * span->v + span->u;
		int           count = span->count;
		vec3_t        dir, dstep;

		// sample at pixel centers, not corners
		const float dy = ( ycenter - ( span->v + 0.5f )) * yscaleinv;
		const float dx = (( span->u + 0.5f ) - xcenter ) * xscaleinv;

		VectorCopy( RI.base_vpn, dir );
		VectorMA( dir, dx, RI.base_vright, dir );
		VectorMA( dir, dy, RI.base_vup, dir );
		VectorScale( RI.base_vright, xscaleinv, dstep );

		// Divide for every eighth pixel and go straight between them, less than half a texel off.
		int s, t, axis = D_SkyboxTexel( dir, &s, &t );

		while( count > 0 )
		{
			vec3_t    next;
			int       nexts, nextt;
			const int run = Q_min( count, 8 );

			VectorMA( dir, 8.0f, dstep, next );
			const int nextaxis = D_SkyboxTexel( next, &nexts, &nextt );

			if( axis >= 0 && axis == nextaxis )
			{
				const image_t *tex = sky_faces[axis];
				const pixel_t *pixels = tex->pixels[0];
				const int     width = tex->width, sstep = ( nexts - s ) / 8, tstep = ( nextt - t ) / 8;

				for( int i = 0; i < run; i++, s += sstep, t += tstep )
					pdest[i] = pixels[( t >> 16 ) * width + ( s >> 16 )];
			}
			else for( int i = 0; i < run; i++ ) // over an edge of the cube
			{
				pdest[i] = D_SkyboxSampleFast( dir, sky_faces );
				VectorAdd( dir, dstep, dir );
			}
			VectorCopy( next, dir );
			s = nexts, t = nextt, axis = nextaxis;
			pdest += run;
			count -= run;
		}
	}
}

static void D_SkyboxFillSurface( surf_t *surf )
""", 1)
    edge.write_text(text, encoding="utf-8")


def occlude_studio_models(output):
    # A model wholly behind world geometry already drawn into the depth buffer
    # costs bones, lighting and triangles for no pixels. Project its world box
    # with the alias view transform and skip it only when every depth sample
    # under the widened rectangle is nearer than the box's nearest corner pulled
    # 10% closer. The view model, non-opaque models and boxes crossing the
    # camera plane are always drawn. r_studio_occlusion: 0 off, 1 count only, 2 cull.
    studio = output / "r_studio.c"
    # The software renderer has no view test for models either (R_CullModel is
    # defined as 0): everything in the visible set was animated and lit, also
    # behind the viewer.
    # A player's box ends at the body: a rifle reaches 25 units further, and it
    # may be all that shows of somebody behind a corner.
    adapt(studio, studio, {
        "\tif( !bbox && R_CullModel( e, studio_mins, studio_maxs ))\n": """\tif( !bbox && e->player )
	{
		const vec3_t weapon = { 28.0f, 28.0f, 12.0f };

		VectorSubtract( studio_mins, weapon, studio_mins );
		VectorAdd( studio_maxs, weapon, studio_maxs );
	}

	if( !bbox && R_StudioOutside( studio_mins, studio_maxs ))
""",
        "static qboolean R_StudioComputeBBox( vec3_t bbox[8] )\n": """// Defined by the port (video_esp32.c) so diagnostics can read and set them.
extern int r_studio_occlusion;
extern unsigned xash_studio_tested, xash_studio_hidden;

// All corners beyond the same side of the picture, with a few pixels to spare, or behind the viewer.
static qboolean R_StudioOutside( const vec3_t mins, const vec3_t maxs )
{
	if( RI.currententity == tr.viewent || !FBitSet( RI.rvp.flags, RF_DRAW_WORLD ))
		return false;
	unsigned outside = 31;
	for( int i = 0; i < 8 && outside; i++ )
	{
		const vec3_t local =
		{
			(( i & 1 ) ? mins[0] : maxs[0] ) - RI.rvp.vieworigin[0],
			(( i & 2 ) ? mins[1] : maxs[1] ) - RI.rvp.vieworigin[1],
			(( i & 4 ) ? mins[2] : maxs[2] ) - RI.rvp.vieworigin[2],
		};
		const float z = DotProduct( local, RI.vforward );
		const float x = DotProduct( local, RI.vright ) * aliasxscale, y = -DotProduct( local, RI.vup ) * aliasyscale;
		unsigned side = 0;
		if( x + ( aliasxcenter + 4.0f ) * z < 0.0f ) side |= 1;
		if( x + ( aliasxcenter - vid.width - 4.0f ) * z > 0.0f ) side |= 2;
		if( y + ( aliasycenter + 4.0f ) * z < 0.0f ) side |= 4;
		if( y + ( aliasycenter - vid.height - 4.0f ) * z > 0.0f ) side |= 8;
		if( z < 0.0f ) side |= 16;
		outside &= side;
	}
	return outside != 0;
}

// Points are right, up and forward of the eye.
qboolean R_PointsHidden( const vec3_t *points, int count )
{
	if( !d_pzbuffer )
		return false;
	float umin = 1e9f, umax = -1e9f, vmin = 1e9f, vmax = -1e9f, znear = 1e9f;
	for( int i = 0; i < count; i++ )
	{
		const float z = points[i][2];
		if( z < 8.0f )
			return false;
		const float u = points[i][0] * aliasxscale / z + aliasxcenter, v = aliasycenter - points[i][1] * aliasyscale / z;
		if( u < umin ) umin = u;
		if( u > umax ) umax = u;
		if( v < vmin ) vmin = v;
		if( v > vmax ) vmax = v;
		if( z < znear ) znear = z;
	}
	int x0 = (int)umin - 2, x1 = (int)umax + 2, y0 = (int)vmin - 2, y1 = (int)vmax + 2;
	if( x0 < 0 ) x0 = 0;
	if( y0 < 0 ) y0 = 0;
	if( x1 > (int)d_zwidth - 1 ) x1 = (int)d_zwidth - 1;
	if( y1 > vid.height - 1 ) y1 = vid.height - 1;
	if( x0 > x1 || y0 > y1 )
		return false;
	const int nearest = (int)( (float)0x8000 / ( znear * 0.9f ));
	for( int y = y0; y <= y1; y++ )
	{
		const short *row = d_pzbuffer + y * d_zwidth;
		for( int x = x0; x <= x1; x++ )
			if( row[x] <= nearest )
				return false;
	}
	return true;
}

qboolean R_BoxHidden( const vec3_t mins, const vec3_t maxs )
{
	vec3_t points[8];
	for( int i = 0; i < 8; i++ )
	{
		const vec3_t local =
		{
			(( i & 1 ) ? mins[0] : maxs[0] ) - RI.rvp.vieworigin[0],
			(( i & 2 ) ? mins[1] : maxs[1] ) - RI.rvp.vieworigin[1],
			(( i & 4 ) ? mins[2] : maxs[2] ) - RI.rvp.vieworigin[2],
		};
		TransformVector( local, points[i] );
	}
	return R_PointsHidden( (const vec3_t *)points, 8 );
}

static qboolean R_StudioOccluded( const vec3_t mins, const vec3_t maxs )
{
	const cl_entity_t *e = RI.currententity;
	return e != tr.viewent && ( e->curstate.rendermode == kRenderNormal || e->curstate.rendermode == kRenderTransAlpha ) &&
		R_BoxHidden( mins, maxs );
}

static qboolean R_StudioComputeBBox( vec3_t bbox[8] )
""",
        "\t\treturn false;  // model culled\n": """\t\treturn false;  // model culled
	if( !bbox && r_studio_occlusion )
	{
		xash_studio_tested++;
		if( R_StudioOccluded( studio_mins, studio_maxs ))
		{
			xash_studio_hidden++;
			if( r_studio_occlusion == 2 )
				return false;
		}
	}
""",
    })


def solid_plants(output):
    # Maps mark trees and bushes "with holes" (de_airstrip: 67 models). Drawn like glass they took one
    # core and one colour per triangle, and left no depth. Without fading that mode only asks for the
    # holes, and the way players are drawn has them too.
    studio = output / "r_studio.c"
    adapt(studio, studio, {
        "static void GL_StudioSetRenderMode( int rendermode )\n{\n": """static void GL_StudioSetRenderMode( int rendermode )
{
	if( rendermode == kRenderTransAlpha && tr.blend >= 1.0f )
		rendermode = kRenderNormal;
""",
    })


def occlude_brush_models(output):
    # The same for windows, fences and plants. de_airstrip has 125 plants with holes, and each of
    # them is clipped to the map and scanned on its own, also when it stands behind a building.
    # The box is a bound of the faces as they are drawn: a rotated one is tested in its turned box.
    main = output / "r_main.c"
    adapt(main, main, {
        "\tif( !topnode )\n\t\treturn;         // no part in a visible leaf\n\n\tR_BeginEdgeFrame();\n":
            """\tif( !topnode )
		return;         // no part in a visible leaf

	if( r_studio_occlusion )
	{
		xash_brush_tested++;
		if( R_BoxHidden( minmaxs, minmaxs + 3 ))
		{
			xash_brush_hidden++;
			if( r_studio_occlusion == 2 )
				return;
		}
	}

	R_BeginEdgeFrame();
""",
        "void R_DrawBrushModel( cl_entity_t *pent )\n{\n": """extern int r_studio_occlusion;
extern unsigned xash_brush_tested, xash_brush_hidden;
extern qboolean R_BoxHidden( const vec3_t mins, const vec3_t maxs );

void R_DrawBrushModel( cl_entity_t *pent )
{
""",
    })


def skip_hidden_faces(output):
    # An entity in view still has faces behind walls. Clipping one to the map, scanning its edges and
    # walking its pixels costs the same as for a face in view. Only the passes after the world may ask:
    # before that the depth buffer holds the picture before this one.
    bsp = output / "r_bsp.c"
    adapt(bsp, bsp, {
        "static qboolean R_BrushFaceOutside( const bedge_t *edges, int count )":
            """extern int r_studio_occlusion;
extern qboolean alphaspans;
extern qboolean R_PointsHidden( const vec3_t *points, int count );

static qboolean R_BrushFaceHidden( const bedge_t *edges, int count )
{
	vec3_t points[16];
	if( !alphaspans || count > 16 || r_studio_occlusion != 2 )
		return false;
	for( int i = 0; i < count; i++ )
	{
		vec3_t local;
		VectorSubtract( edges[i].v[0]->position, tr.modelorg, local );
		TransformVector( local, points[i] );
	}
	return R_PointsHidden( (const vec3_t *)points, count );
}

static qboolean R_BrushFaceOutside( const bedge_t *edges, int count )""",
        "if( !R_BrushFaceOutside( pbedge, j ))": "if( !R_BrushFaceOutside( pbedge, j ) && !R_BrushFaceHidden( pbedge, j ))",
    })


def depth_while_scanning(output):
    """The depth of the walls goes into its buffer row by row and from left to right, as the scan finds the spans.

    Surface by surface nearly every row of a surface was a new line of the cache, and later again for its neighbour.
    """
    edge = output / "r_edge.c"
    text = edge.read_text(encoding="utf-8")
    text, emitted = re.subn(r"\n(\t+)(surf2?)->spans = span;\n", r"\n\1\2->spans = span;\n\1R_SpanDepth( \2, span );\n", text)
    text, drawn = re.subn(r"\n\t+D_DrawZSpans\( s->spans \);", "", text)
    anchor = "static void R_CleanupSpan( void )"
    if emitted != 4 or drawn != 4 or text.count(anchor) != 1:
        raise ValueError(f"Unexpected edge scan: {emitted} spans, {drawn} depths")
    text = text.replace(anchor, """static inline void R_SpanDepth( const surf_t *surf, const espan_t *span )
{
	if( alphaspans )
		return;

	const qboolean away = surf == &surfaces[1] || surf->flags & SURF_DRAWSKY;
	short          *dest = d_pzbuffer + d_zwidth * span->v + span->u;
	int            count = span->count;
	const int      step = away ? 0 : (int)( surf->d_zistepu * 0x8000 * 0x10000 );
	const float    zi = away ? -0.9f : surf->d_ziorigin + (float)span->v * surf->d_zistepv + (float)span->u * surf->d_zistepu;
	int            izi = (int)( zi * 0x8000 * 0x10000 );

	if((uintptr_t)dest & 2 )
	{
		*dest++ = izi >> 16;
		izi += step;
		count--;
	}
	for( ; count > 1; count -= 2, dest += 2 )
	{
		const unsigned first = (unsigned)izi >> 16;

		izi += step;
		*(unsigned *)dest = first | ( izi & 0xFFFF0000 );
		izi += step;
	}
	if( count > 0 )
		*dest = izi >> 16;
}

""" + anchor)
    text = text.replace("static inline void R_SpanDepth(", "extern qboolean alphaspans;\n\nstatic inline void R_SpanDepth(", 1)
    edge.write_text(text, encoding="utf-8")


def share_hole_spans(output):
    edge = output / "r_edge.c"
    adapt(edge, edge, {
        "static void D_AlphaSurf( surf_t *s )":
            "extern void D_QueueHoleSpans( espan_t *, int, int );\n\nstatic void D_AlphaSurf( surf_t *s )",
        "\t\tTurbulentZ8( s->spans, alpha );": "\t\txash_picture_needed();\n\t\tTurbulentZ8( s->spans, alpha );",
        """		if( RI.currententity->curstate.rendermode == kRenderTransAlpha )
			D_AlphaSpans16( s->spans );
		else if( RI.currententity->curstate.rendermode == kRenderTransAdd )
			D_AddSpans16( s->spans );
		else
			D_BlendSpans16( s->spans, alpha );
""": "\t\tD_QueueHoleSpans( s->spans, RI.currententity->curstate.rendermode, alpha );\n",
    })
    # Most of these pixels are behind something: look at the depth before the picture of the face.
    scan = output / "r_scan.c"
    adapt(scan, scan, {
        """					btemp = *( pbase + ( s >> 16 ) + ( t >> 16 ) * cachewidth );
					if( btemp != TRANSPARENT_COLOR )
					{
						if( *pz <= ( izi >> 16 ))
						{
							*pdest = btemp;
							*pz = izi >> 16;
						}
					}
""": """					if( *pz <= ( izi >> 16 ))
					{
						btemp = *( pbase + ( s >> 16 ) + ( t >> 16 ) * cachewidth );
						if( btemp != TRANSPARENT_COLOR )
						{
							*pdest = btemp;
							*pz = izi >> 16;
						}
					}
""",
    })


def clip_brush_faces(output):
    # A large moving brush (the tram) straddles several leaves. Reject a
    # whole face before splitting it into those leaves, using the very same
    # model-space planes as R_RenderBmodelFace. Leave a margin for roundoff.
    # Projecting edge endpoints is a hot path. Keep the subtracted vector
    # in registers across the three dot products from r_misc.c.
    rast = output / "r_rast.c"
    adapt(rast, rast, {
        "static void R_EmitEdge( mvertex_t *pv0, mvertex_t *pv1 )":
            """static inline void R_EdgeTransform( const vec3_t in, vec3_t out )
{
	out[0] = DotProduct( in, RI.vright );
	out[1] = DotProduct( in, RI.vup );
	out[2] = DotProduct( in, RI.vforward );
}

static void R_EmitEdge( mvertex_t *pv0, mvertex_t *pv1 )""",
        "\n\t\tTransformVector( local, transformed );": "\n\t\tR_EdgeTransform( local, transformed );",
        "\n\tTransformVector( local, transformed );": "\n\tR_EdgeTransform( local, transformed );",
    })
    bsp = output / "r_bsp.c"
    adapt(bsp, bsp, {
        "static void R_RecursiveClipBPoly( model_t *mod, bedge_t *pedges, mnode_t *pnode, msurface_t *psurf )":
            """static qboolean R_BrushFaceOutside( const bedge_t *edges, int count )
{
	for( unsigned mask = r_clipflags & 15; mask; mask &= mask - 1 )
	{
		const clipplane_t *plane = &qfrustum.view_clipplanes[__builtin_ctz( mask )];
		int j = 0;
		// Every vertex is the start of an edge in the closed winding.
		while( j < count && DotProduct( edges[j].v[0]->position, plane->normal ) < plane->dist - 0.125f )
			++j;
		if( j == count )
			return true;
	}
	return false;
}

static void R_RecursiveClipBPoly( model_t *mod, bedge_t *pedges, mnode_t *pnode, msurface_t *psurf )""",
        "R_RecursiveClipBPoly( pmodel, pbedge, topnode, psurf );":
            """if( !R_BrushFaceOutside( pbedge, j ))
			R_RecursiveClipBPoly( pmodel, pbedge, topnode, psurf );""",
        "// clip edges to BSP plane":
            """// Adjacent edges of the input winding share a vertex. After a split
	// the list may be reversed or disconnected, so check identity first.
	mvertex_t *previous = NULL;
	float previous_dist = 0;
	// clip edges to BSP plane""",
        "lastdist = DotProduct( plastvert->position, tplane.normal )":
            "lastdist = plastvert == previous ? previous_dist : DotProduct( plastvert->position, tplane.normal )",
        "dist = DotProduct( pvert->position, tplane.normal ) - tplane.dist;":
            """dist = DotProduct( pvert->position, tplane.normal ) - tplane.dist;
		previous = pvert;
		previous_dist = dist;""",
    })


def defer_studio_attributes(output):
    # A studio vertex's colour and texture coordinate were computed for every
    # strip vertex, although most triangles are then rejected as back faces or
    # off screen. In normal render mode they set no TriAPI state the rasterizer
    # reads, so evaluate them when a triangle first needs them, with the same
    # functions, and leave the last vertex's state current after each mesh.
    header = output / "r_local.h"
    adapt(header, header, {
        "void R_EmitStudioVertex( const float *xyz, unsigned int index );":
            """void R_EmitStudioVertex( const float *xyz, unsigned int index );
extern qboolean r_mirrored; // the model drawn now is a mirror image: its front has the other winding
void R_BeginStudioDeferredMesh( void ( *resolve )( const short *cmd ));
void R_DrawDeferredRun( const vec3_t *verts, const short *cmd, int count );""",
    })
    tri = output / "r_triapi.c"
    # The software renderer never got pglFrontFace( GL_CW ): of a weapon that is mirrored for the right hand it drew
    # the inside. FAMAS and Galil, which have no inside faces near the eye, were hardly there.
    adapt(tri, tri, {
        "static void R_SubmitTriVertex( float x, float y, float z, const finalvert_t *projected )\n{":
            """qboolean r_mirrored;

static void R_RenderMirrored( finalvert_t *fv1, finalvert_t *fv2, finalvert_t *fv3 )
{
	R_RenderTriangle( fv1, fv3, fv2 );
}

static void R_SubmitTriVertex( float x, float y, float z, const finalvert_t *projected )
{""",
        "\t\trender = R_RenderTriangle2D;\n\t}": """\t\trender = R_RenderTriangle2D;
	}
	else if( r_mirrored )
		render = R_RenderMirrored;""",
        "\tR_SubmitTriVertex( 0, 0, 0, &studio_projection[slot].vertex );\n}":
            """\tR_SubmitTriVertex( 0, 0, 0, &studio_projection[slot].vertex );
}

static void ( *studio_resolve )( const short *cmd );
static const finalvert_t *triv_pos[3];
static const short *triv_cmd[3]; // command of a vertex whose l, s, t are not set yet

void R_BeginStudioDeferredMesh( void ( *resolve )( const short *cmd ))
{
	studio_resolve = resolve;
	triv_cmd[0] = triv_cmd[1] = triv_cmd[2] = NULL;
}

static void R_ResolveStudioVertex( int slot )
{
	const short *cmd = triv_cmd[slot];
	if( !cmd )
		return;
	triv_cmd[slot] = NULL;
	if( triv_pos[slot] != &triv[slot] )
	{
		triv[slot] = *triv_pos[slot];
		triv_pos[slot] = &triv[slot];
	}
	studio_resolve( cmd );
	triv[slot].l = light << 8;
	triv[slot].s = s << 16;
	triv[slot].t = t << 16;
}

static void R_RenderStudioTriangle( int a, int b, int c )
{
	if( r_mirrored )
	{
		const int keep = b;
		b = c;
		c = keep;
	}
	const finalvert_t *fa = triv_pos[a], *fb = triv_pos[b], *fc = triv_pos[c];

	if( fa->flags & fb->flags & fc->flags )
		return; // R_RenderTriangle draws nothing
	if( !( fa->flags | fb->flags | fc->flags ))
	{
		// The tests R_DrawTriangle makes before it reads any attribute.
		const int dv0_ab = fa->u - fb->u, dv1_ab = fa->v - fb->v;
		if( !( dv0_ab | dv1_ab ))
			return;
		const int dv0_ac = fa->u - fc->u, dv1_ac = fa->v - fc->v;
		if( !( dv0_ac | dv1_ac ))
			return;
		if( dv0_ac * dv1_ab - dv0_ab * dv1_ac >= 0 )
			return;
	}
	R_ResolveStudioVertex( a );
	R_ResolveStudioVertex( b );
	R_ResolveStudioVertex( c );
	R_RenderTriangle( &triv[a], &triv[b], &triv[c] );
}

static inline __attribute__((always_inline)) void R_EmitStudioVertexDeferred( const float *xyz, unsigned int index, const short *cmd )
{
	// Keep each projection live until the strip or fan releases it.
	const int dst = mode == TRI_TRIANGLE_STRIP ? n : vertcount;
	if( index < STUDIO_PROJECTION_SLOTS )
	{
		if( studio_projection[index].epoch != studio_projection_epoch ||
			studio_projection[index].index != index )
			R_PreprojectStudioVertex( xyz, index );
		triv_pos[dst] = &studio_projection[index].vertex;
	}
	else
	{
		R_SetupFinalVert( &triv[dst], xyz[0], xyz[1], xyz[2], 0, 0, 0 );
		triv_pos[dst] = &triv[dst];
	}
	triv_cmd[dst] = cmd;
	++vertcount;
	if( mode == TRI_TRIANGLE_STRIP )
	{
		if( ++n == 3 ) n = 0;
		if( vertcount >= 3 )
		{
			if( vertcount & 1 )
				R_RenderStudioTriangle( 0, 1, 2 );
			else
				R_RenderStudioTriangle( 2, 1, 0 );
		}
	}
	else if( vertcount == 3 )
	{
		R_RenderStudioTriangle( 0, 1, 2 );
		if( mode == TRI_TRIANGLE_FAN )
		{
			triv_pos[1] = triv_pos[2];
			if( triv_pos[1] == &triv[2] )
			{
				triv[1] = triv[2];
				triv_pos[1] = &triv[1];
			}
			triv_cmd[1] = triv_cmd[2];
			vertcount = 2;
		}
		else vertcount = 0;
	}
}

// Consume a whole fan or strip here. Keep the ring and the projection cache
// in the same translation unit, without a cross-file call for every vertex.
void R_DrawDeferredRun( const vec3_t *verts, const short *cmd, int count )
{
	for( ; count > 0; --count, cmd += 4 )
		R_EmitStudioVertexDeferred( verts[cmd[0]], cmd[0], cmd );
}""",
    })
    studio = output / "r_studio.c"
    text = studio.read_text(encoding="utf-8")
    start = text.index("static void R_StudioDrawNormalMesh( short *ptricmds, vec3_t *pstudionorms, float s, float t )")
    end = text.index("\n}\n", start) + 3
    light_strength = "R_LightStrength( pvertbone[i], pstudioverts[i], g_studio.lightpos[i] );"
    if text.count(light_strength) != 2:
        raise ValueError("Unexpected studio light strength calls")
    adapt(studio, studio, {
        text[start:end]: """static vec3_t *studio_mesh_norms;
static float studio_mesh_s, studio_mesh_t;

static void R_StudioResolveVertex( const short *ptricmds )
{
	R_StudioSetColorBegin( (short *)ptricmds, studio_mesh_norms );
	TriTexCoord2f( ptricmds[2] * studio_mesh_s, ptricmds[3] * studio_mesh_t );
}

static void R_StudioDrawNormalMesh( short *ptricmds, vec3_t *pstudionorms, float s, float t )
{
	const qboolean deferred = !vid.is2d && vid.rendermode == kRenderNormal;
	const short *last = NULL;
	int   i;

	if( deferred )
	{
		studio_mesh_norms = pstudionorms;
		studio_mesh_s = s;
		studio_mesh_t = t;
		R_BeginStudioDeferredMesh( R_StudioResolveVertex );
	}

	while(( i = *( ptricmds++ )))
	{
		if( i < 0 )
		{
			TriBegin( TRI_TRIANGLE_FAN );
			i = -i;
		}
		else
			TriBegin( TRI_TRIANGLE_STRIP );

		if( deferred )
		{
			R_DrawDeferredRun( g_studio.verts, ptricmds, i );
			ptricmds += 4 * i;
			last = ptricmds - 4;
			TriEnd();
			continue;
		}
		for( ; i > 0; i--, ptricmds += 4 )
		{
			R_StudioSetColorBegin( ptricmds, pstudionorms );

			TriTexCoord2f( ptricmds[2] * s, ptricmds[3] * t );
			R_EmitStudioVertex( g_studio.verts[ptricmds[0]], ptricmds[0] );
		}

		TriEnd();
	}

	// The eager loop left the last vertex's colour and texture coordinate set.
	if( last )
		R_StudioResolveVertex( last );
}
""",
    })
    # With no local lights R_LightStrength only stamps the bone's light age,
    # and a stale age just makes a later call recompute the bone positions.
    text = studio.read_text(encoding="utf-8")
    studio.write_text(text.replace(light_strength, "if( g_studio.numlocallights )\n\t\t\t\t" + light_strength),
                      encoding="utf-8")


def studio_light_table(output):
    # Every studio normal ended in LightToTexGamma( illum * 4 ) / 1023.0f: a
    # float divide per normal on a value that only depends on an index 0..1023.
    # Build those 1024 results once per frame; the per-normal result is identical.
    studio = output / "r_studio.c"
    adapt(studio, studio, {
        "static void R_StudioLighting( float *lv, int bone, int flags, vec3_t normal )\n{\n":
            """static float studio_light_table[1024];
static int studio_light_frame = -1;

static void R_StudioLightTable( void )
{
	for( uint i = 0; i < 1024; i++ )
		studio_light_table[i] = LightToTexGamma( i ) / 1023.0f;
	studio_light_frame = tr.realframecount;
}

static void R_StudioLighting( float *lv, int bone, int flags, vec3_t normal )
{
""",
        "\t*lv = LightToTexGamma( illum * 4 ) / 1023.0f;\n":
            """	if( unlikely( studio_light_frame != tr.realframecount ))
		R_StudioLightTable();
	const uint index = illum * 4;	// as LightToTexGamma's argument conversion
	*lv = index < 1024 ? studio_light_table[index] : 0.0f;
""",
    })


def parallel_studio_vertices(output):
    # Core 1 is idle most of a frame. Split the per-vertex bone transform and the
    # per-normal lighting of large submodels across both cores (the port's
    # xash_parallel_for). Each item writes only its own output slot. Paths with
    # per-bone lazy caches (local dynamic lights, chrome) and bone-weighted
    # models stay serial. Same functions, same inputs: identical results.
    studio = output / "r_studio.c"
    adapt(studio, studio, {
        "static void R_StudioSetColorBegin( short *ptricmds, vec3_t *pstudionorms )\n{":
            """// Lighting depends on the normal's original mesh flags, even
// when texture sorting changes draw order. Save them in normal order.
static int pending_light[MAXSTUDIOVERTS];
static const byte *normal_bones;

static void R_StudioSetColorBegin( short *ptricmds, vec3_t *pstudionorms )
{
	const int index = ptricmds[1];
	if( pending_light[index] != -1 )
	{
		float value;
		R_StudioLighting( &value, normal_bones[index], pending_light[index], pstudionorms[index] );
		VectorScale( g_studio.lightcolor, value, g_studio.lightvalues[index] );
		pending_light[index] = -1;
	}""",
        "\tpvertbone = ((byte *)m_pStudioHeader + m_pSubModel->vertinfoindex );": """	pvertbone = ((byte *)m_pStudioHeader + m_pSubModel->vertinfoindex );
	{
		// The client or the engine mirrors a weapon in its bones; ask them, the client changes its mind for knives.
		vec3_t             cross;
		const matrix3x4    *bone = &g_studio.bonestransform[m_pSubModel->numverts ? pvertbone[0] : 0];
		CrossProduct(( *bone )[0], ( *bone )[1], cross );
		r_mirrored = DotProduct( cross, ( *bone )[2] ) < 0.0f;
	}""",
        "\t\ttr.blend = oldblend;\n\t}\n}": "\t\ttr.blend = oldblend;\n\t}\n\tr_mirrored = false;\n}",
        "\t// fill in sortedmesh info": """	// Clear the eager meshes too, including chrome and weighted models.
		if( j == 0 ) normal_bones = pnormbone;
		memset( pending_light + k, -1, pmesh[j].numnorms * sizeof( pending_light[0] ));

		// fill in sortedmesh info""",
        "static void R_StudioDrawPoints( void )\n{\n": """// Port (video_esp32.c): fn over [0, count) on both cores, chunk items at a time.
extern void xash_parallel_for( void (*fn)( void *, int, int ), void *context, int count, int chunk );

static struct
{
	byte   *vertbone;
	vec3_t *verts;
	byte   *normbone;
	vec3_t *norms;
	int    flags;
	int    first;
	qboolean preproject;
} studio_par;

extern void R_PreprojectStudioVertex( const float *xyz, unsigned int index );

static void R_StudioTransformRange( void *context, int begin, int end )
{
	(void)context;
	for( int i = begin; i < end; i++ )
	{
		Matrix3x4_VectorTransform( g_studio.bonestransform[studio_par.vertbone[i]], studio_par.verts[i], g_studio.verts[i] );
		if( studio_par.preproject )
			R_PreprojectStudioVertex( g_studio.verts[i], i );
	}
}

static void R_StudioLightRange( void *context, int begin, int end )
{
	(void)context;
	for( int i = begin; i < end; i++ )
	{
		float lv;
		R_StudioLighting( &lv, studio_par.normbone[i], studio_par.flags, studio_par.norms[i] );
		VectorScale( g_studio.lightcolor, lv, g_studio.lightvalues[studio_par.first + i] );
	}
}

static void R_StudioDrawPoints( void )
{
""",
        """		for( i = 0; i < m_pSubModel->numverts; i++ )
		{
			Matrix3x4_VectorTransform( g_studio.bonestransform[pvertbone[i]], pstudioverts[i], g_studio.verts[i] );
			if( g_studio.numlocallights )
				R_LightStrength( pvertbone[i], pstudioverts[i], g_studio.lightpos[i] );
		}
""": """		if( !g_studio.numlocallights )
		{
			studio_par.vertbone = pvertbone;
			studio_par.verts = pstudioverts;
			studio_par.preproject = !vid.is2d && RI.currententity->curstate.renderfx != kRenderFxGlowShell;
			xash_parallel_beside( R_StudioTransformRange, NULL, m_pSubModel->numverts, 64 );
		}
		else for( i = 0; i < m_pSubModel->numverts; i++ )
		{
			Matrix3x4_VectorTransform( g_studio.bonestransform[pvertbone[i]], pstudioverts[i], g_studio.verts[i] );
			if( g_studio.numlocallights )
				R_LightStrength( pvertbone[i], pstudioverts[i], g_studio.lightpos[i] );
		}
""",
        """		else
		{
			for( i = 0; i < pmesh[j].numnorms; i++, k++, pstudionorms++, pnormbone++ )
			{
				if( FBitSet( m_pStudioHeader->flags, STUDIO_HAS_BONEWEIGHTS ))""": """		else if( !vid.is2d && vid.rendermode == kRenderNormal &&
			!FBitSet( g_nFaceFlags, STUDIO_NF_CHROME | STUDIO_NF_UV_COORDS ) &&
			!FBitSet( m_pStudioHeader->flags, STUDIO_HAS_BONEWEIGHTS ))
		{
			// Light a normal on first use by a surviving triangle.
			for( i = 0; i < pmesh[j].numnorms; ++i )
				pending_light[k + i] = g_nFaceFlags;
			k += pmesh[j].numnorms;
			pstudionorms += pmesh[j].numnorms;
			pnormbone += pmesh[j].numnorms;
		}
		else if( pmesh[j].numnorms > 64 && !FBitSet( g_nFaceFlags, STUDIO_NF_CHROME )
			&& !FBitSet( m_pStudioHeader->flags, STUDIO_HAS_BONEWEIGHTS ))
		{
			// R_StudioLighting rebuilds its gamma table lazily: do it before the split.
			if( studio_light_frame != tr.realframecount )
				R_StudioLightTable();
			studio_par.normbone = pnormbone;
			studio_par.norms = pstudionorms;
			studio_par.flags = g_nFaceFlags;
			studio_par.first = k;
			xash_parallel_beside( R_StudioLightRange, NULL, pmesh[j].numnorms, 32 );
			k += pmesh[j].numnorms;
			pstudionorms += pmesh[j].numnorms;
			pnormbone += pmesh[j].numnorms;
		}
		else
		{
			for( i = 0; i < pmesh[j].numnorms; i++, k++, pstudionorms++, pnormbone++ )
			{
				if( FBitSet( m_pStudioHeader->flags, STUDIO_HAS_BONEWEIGHTS ))""",
    })


def cache_entity_lighting(source_dir, output):
    # R_EntityDynamicLight runs for every visible studio model every frame: a sky
    # probe (an engine trace plus a surface trace) and up to six light probes,
    # each of which walks the world BSP and then every brush model in the
    # snapshot. The world never moves, so a model that has not moved repeats the
    # same world probes; only lightstyle scales differ between frames.
    adapt(source_dir / "ref_light.c", output / "ref_light.c", {
        "static float\tg_trace_fraction;\n": """static float\tg_trace_fraction;
static const msurface_t\t*g_trace_surf;\t// surface of the last lightmap hit
static const lightsample_t\t*g_trace_lm;\t// its luxel, NULL when it has no samples
static int\tg_trace_lmsize;\t\t// luxels per lightstyle map

// World probes repeat each frame for a model that has not moved. The world BSP,
// surfaces and lightmaps are fixed for a map, so a probe lands on the same luxel;
// store the luxel and weight it with the current lightstyles. R_NewMap clears.
#define LIGHT_PROBES\t\t256
#define LIGHT_PROBE_SURFACE\t1
#define LIGHT_PROBE_POINT\t2

typedef struct
{
\tconst model_t\t*model;
\tconst msurface_t\t*surf;
\tconst lightsample_t\t*lm;
\tvec3_t\t\tstart, end;
\tvec3_t\t\tlightspot;
\tfloat\t\tfraction;
\tint\t\tlmsize;
\tbyte\t\tkind;
\tbyte\t\thit;
} light_probe_t;

static light_probe_t r_light_probes[LIGHT_PROBES];

void R_ClearLightProbes( void )
{
\tmemset( r_light_probes, 0, sizeof( r_light_probes ));
}

static light_probe_t *R_LightProbe( int kind, const model_t *model, const vec3_t start, const vec3_t end, qboolean *found )
{
\tunsigned int hash = 2166136261u ^ (unsigned int)kind;

\tfor( int i = 0; i < 3; i++ )
\t{
\t\tunsigned int bits;

\t\tmemcpy( &bits, &start[i], sizeof( bits ));
\t\thash = ( hash ^ bits ) * 16777619u;
\t\tmemcpy( &bits, &end[i], sizeof( bits ));
\t\thash = ( hash ^ bits ) * 16777619u;
\t}

\tlight_probe_t *probe = &r_light_probes[( hash ^ ( hash >> 16 )) & ( LIGHT_PROBES - 1 )];
\t*found = probe->model == model && probe->kind == kind
\t\t&& VectorCompare( probe->start, start ) && VectorCompare( probe->end, end );
\treturn probe;
}

static void R_StoreLightProbe( light_probe_t *probe, int kind, const model_t *model, const vec3_t start, const vec3_t end )
{
\tmemset( probe, 0, sizeof( *probe ));
\tprobe->model = model;
\tprobe->kind = kind;
\tVectorCopy( start, probe->start );
\tVectorCopy( end, probe->end );
}

// Physent 0 is the world. Cache only while it has no offset or rotation.
static const physent_t *R_StaticWorldPhysent( void )
{
\tconst physent_t *pe = gEngfuncs.EV_GetPhysent( 0 );

\tif( !pe || !pe->model || pe->model != gp_cl->models[1] )
\t\treturn NULL;
\tif( !VectorIsNull( pe->origin ) || !VectorIsNull( pe->angles ))
\t\treturn NULL;
\treturn pe;
}
""",
        "\t\tcv->r = cv->g = cv->b = cv->a = 0;\n\n\t\tif( !surf->samples )\n\t\t\treturn true;":
            "\t\tcv->r = cv->g = cv->b = cv->a = 0;\n\n\t\tg_trace_surf = surf;\n\t\tg_trace_lm = NULL;\n"
            "\t\tif( !surf->samples )\n\t\t\treturn true;",
        "\t\tint size = smax * tmax;\n":
            "\t\tint size = smax * tmax;\n\t\tg_trace_lm = lm;\n\t\tg_trace_lmsize = size;\n",
        "static colorVec R_LightVecInternal( const vec3_t start, const vec3_t end, vec3_t lspot, vec3_t lvec )\n{":
            """// A light probe hits a brush model only on one of its faces. A face's lightmap
// rectangle can overhang the face by one luxel (16 texels), so widen the model
// bounds by enough for texture scales up to 8.
#define LIGHT_BMODEL_MARGIN 128.0f

static qboolean R_SegmentNearBModel( const model_t *model, const vec3_t offset, qboolean rotated, const vec3_t start, const vec3_t end )
{
\tvec3_t mins, maxs;

\tif( rotated )
\t{
\t\tfloat radius = 0.0f;

\t\tfor( int k = 0; k < 3; k++ )
\t\t\tradius = Q_max( radius, Q_max( fabsf( model->mins[k] ), fabsf( model->maxs[k] )));
\t\tradius *= 1.7321f;
\t\tfor( int k = 0; k < 3; k++ )
\t\t{
\t\t\tmins[k] = offset[k] - radius;
\t\t\tmaxs[k] = offset[k] + radius;
\t\t}
\t}
\telse
\t{
\t\tVectorAdd( offset, model->mins, mins );
\t\tVectorAdd( offset, model->maxs, maxs );
\t}

\tfor( int k = 0; k < 3; k++ )
\t{
\t\tif( Q_min( start[k], end[k] ) > maxs[k] + LIGHT_BMODEL_MARGIN )
\t\t\treturn false;
\t\tif( Q_max( start[k], end[k] ) < mins[k] - LIGHT_BMODEL_MARGIN )
\t\t\treturn false;
\t}
\treturn true;
}

static qboolean R_WorldLightPoint( const physent_t *pe, mnode_t *pnodes, colorVec *cv, const vec3_t start, const vec3_t end )
{
\tqboolean found;
\tlight_probe_t *probe;

\tif( pe != R_StaticWorldPhysent( ))
\t\treturn R_RecursiveLightPoint( pe->model, pnodes, 0.0f, 1.0f, cv, start, end );

\tprobe = R_LightProbe( LIGHT_PROBE_POINT, pe->model, start, end, &found );
\tif( found )
\t{
\t\tcv->r = cv->g = cv->b = cv->a = 0;
\t\tif( !probe->hit )
\t\t\treturn false;

\t\tVectorCopy( probe->lightspot, g_trace_lightspot );
\t\tg_trace_fraction = probe->fraction;
\t\tif( probe->lm )
\t\t{
\t\t\tconst lightsample_t *lm = probe->lm;

\t\t\tfor( int map = 0; map < MAXLIGHTMAPS && probe->surf->styles[map] != 255; map++ )
\t\t\t{
\t\t\t\tuint scale = g_lightstylevalue[probe->surf->styles[map]];

\t\t\t\tcv->r += LIGHTSAMPLE_R( lm ) * scale;
\t\t\t\tcv->g += LIGHTSAMPLE_G( lm ) * scale;
\t\t\t\tcv->b += LIGHTSAMPLE_B( lm ) * scale;
\t\t\t\tlm += probe->lmsize;
\t\t\t}
\t\t}
\t\treturn true;
\t}

\tg_trace_surf = NULL;
\tg_trace_lm = NULL;

\tqboolean hit = R_RecursiveLightPoint( pe->model, pnodes, 0.0f, 1.0f, cv, start, end );

\t// A deluxemap also steers the light vector. Leave those probes uncached.
\tif( hit && !g_trace_surf )
\t\treturn hit;
#if XASH_LOW_MEMORY < 3
\tif( hit && g_trace_surf->info->deluxemap )
\t\treturn hit;
#endif

\tR_StoreLightProbe( probe, LIGHT_PROBE_POINT, pe->model, start, end );
\tprobe->hit = hit;
\tif( hit )
\t{
\t\tVectorCopy( g_trace_lightspot, probe->lightspot );
\t\tprobe->fraction = g_trace_fraction;
\t\tprobe->surf = g_trace_surf;
\t\tprobe->lm = g_trace_lm;
\t\tprobe->lmsize = g_trace_lmsize;
\t}
\treturn hit;
}

static msurface_t *R_TraceSkySurface( vec3_t start, vec3_t end )
{
\tconst physent_t *pe = R_StaticWorldPhysent();
\tqboolean found;
\tlight_probe_t *probe;

\tif( !pe )
\t\treturn gEngfuncs.EV_TraceSurface( 0, start, end );

\tprobe = R_LightProbe( LIGHT_PROBE_SURFACE, pe->model, start, end, &found );
\tif( found )
\t\treturn (msurface_t *)probe->surf;

\tmsurface_t *surf = gEngfuncs.EV_TraceSurface( 0, start, end );
\tR_StoreLightProbe( probe, LIGHT_PROBE_SURFACE, pe->model, start, end );
\tprobe->surf = surf;
\treturn surf;
}

static colorVec R_LightVecInternal( const vec3_t start, const vec3_t end, vec3_t lspot, vec3_t lvec )
{""",
        "\t\tVectorAdd( offset, pe->origin, offset );\n\t\tVectorSubtract( start, offset, start_l );\n"
        "\t\tVectorSubtract( end, offset, end_l );\n":
            "\t\tVectorAdd( offset, pe->origin, offset );\n"
            "\t\tif( i != 0 && !R_SegmentNearBModel( pe->model, offset, !VectorIsNull( pe->angles ), start, end ))\n"
            "\t\t\tcontinue; // the probe cannot reach this brush model\n"
            "\t\tVectorSubtract( start, offset, start_l );\n\t\tVectorSubtract( end, offset, end_l );\n",
        "\t\tif( !R_RecursiveLightPoint( pe->model, pnodes, 0.0f, 1.0f, &cv, start_l, end_l ))\n":
            "\t\tif( !( i == 0 ? R_WorldLightPoint( pe, pnodes, &cv, start_l, end_l )\n"
            "\t\t\t: R_RecursiveLightPoint( pe->model, pnodes, 0.0f, 1.0f, &cv, start_l, end_l )))\n",
        # With PM_WORLD_ONLY the trace can only report the world (ent 0 or -1), so it
        # always fell through to the world surface probe and its result was unused.
        """\t\tpmtrace_t trace = gEngfuncs.CL_TraceLine( vecSrc, vecEnd, PM_WORLD_ONLY );
\t\tmsurface_t *psurf;
\t\tif( trace.ent > 0 )
\t\t\tpsurf = gEngfuncs.EV_TraceSurface( trace.ent, vecSrc, vecEnd );
\t\telse
\t\t\tpsurf = gEngfuncs.EV_TraceSurface( 0, vecSrc, vecEnd );
""": "\t\tmsurface_t *psurf = R_TraceSkySurface( vecSrc, vecEnd );\n",
    })
    main = output / "r_main.c"
    adapt(main, main, {
        "void GAME_EXPORT R_NewMap( void )\n{":
            "void R_ClearLightProbes( void );\n\nvoid GAME_EXPORT R_NewMap( void )\n{\n\tR_ClearLightProbes();",
    })


def profile_renderer(output):
    main = output / "r_main.c"
    adapt(main, main, {
        "\tR_RenderScene();": """\tif( xash_profile_surface_cache_changed() )
		R_InitCaches();
	R_RenderScene();""",
        "\tR_DrawBEntitiesOnList();": """#ifdef LAKESHARK_XASH_DIAGNOSTICS
	if( !xash_bench_world_only )
#endif
		R_DrawBEntitiesOnList();""",
        "\tXASH_PROFILE( PROFILE_ENTITIES, R_DrawEntitiesOnList() );": """#ifdef LAKESHARK_XASH_DIAGNOSTICS
	if( !xash_bench_world_only )
#endif
		XASH_PROFILE( PROFILE_ENTITIES, R_DrawEntitiesOnList() );""",
        "\tR_MarkLeaves();": """#ifdef LAKESHARK_XASH_DIAGNOSTICS
	if( xash_bench_want_view && FBitSet( RI.rvp.flags, RF_DRAW_WORLD ))
		xash_bench_log_view( RI.rvp.vieworigin, RI.rvp.viewangles,
		                    RI.rvp.fov_x, RI.rvp.fov_y, RI.rvp.viewport );
#endif""",
        "\tXASH_PROFILE( PROFILE_WORLD, R_EdgeDrawing() );":
            "\tXASH_PROFILE( PROFILE_WORLD, { R_MarkLeaves(); R_EdgeDrawing(); } );",
    })
    depth = output / "r_glblit.c"
    adapt(depth, depth, {
        "d_pzbuffer = malloc( vid.width * vid.height * 2 + 64 );":
            "d_pzbuffer = xash_profile_alloc_buffer( vid.width * vid.height * 2 + 64, 1 );",
        "vid.buffer = malloc( vid.width * vid.height * sizeof( pixel_t ));":
            "vid.buffer = xash_profile_alloc_buffer( vid.width * vid.height * sizeof( pixel_t ), 0 );",
    })
    surface = output / "r_surf.c"
    adapt(surface, surface, {
        "// round up to page size\n\tsize =":
            "size = xash_profile_surface_cache_size( size );\n\n\t// round up to page size\n\tsize =",
        "&& cache->lightadj[3] == r_drawsurf.lightadj[3] )\n\t\treturn cache;":
            "&& cache->lightadj[3] == r_drawsurf.lightadj[3] )\n\t{\n"
            "\t\t++xash_surface_cache_hits;\n\t\treturn cache;\n\t}\n\t++xash_surface_cache_rebuilds;",
    })
    studio = output / "r_studio.c"
    text = studio.read_text(encoding="utf-8")
    calls = (
        ("R_StudioSetupBones( RI.currententity )", "BONES", 2),
        ("R_StudioMergeBones( RI.currententity, RI.currentmodel )", "BONES", 1),
        ("R_StudioMergeBones( RI.currententity, pweaponmodel )", "BONES", 1),
        ("R_EntityDynamicLight( RI.currententity, &lighting, FBitSet( RI.rvp.flags, RF_DRAW_WORLD ), "
         "g_studio.time, g_studio.lightspot, g_studio.lightvec )", "LIGHT", 2),
        ("R_StudioEntityLight( &lighting )", "LIGHT", 2),
        ("R_StudioSetupLighting( &lighting )", "LIGHT", 3),
        ("R_StudioRenderModel( )", "DRAW", 2),
        ("R_StudioRenderModel()", "DRAW", 1),
    )
    for call, phase, count in calls:
        if text.count(call + ";") != count:
            raise ValueError(f"Unexpected Studio call sites for {call}")
        text = text.replace(call + ";", f"XASH_PROFILE( PROFILE_STUDIO_{phase}, {call} );")
    studio.write_text(text, encoding="utf-8")
    api = "qboolean R_StudioFillAPI( engine_studio_api_t *api, r_studio_interface_t *pDefaultDraw )"
    adapt(studio, studio, {
        api: """static void R_ProfileStudioDrawPoints( void )
{
	XASH_PROFILE( PROFILE_STUDIO_DRAW, R_StudioDrawPoints() );
}

static void R_ProfileStudioEntityLight( alight_t *lighting )
{
	XASH_PROFILE( PROFILE_STUDIO_LIGHT, R_StudioEntityLight( lighting ) );
}

static void R_ProfileStudioSetupLighting( alight_t *lighting )
{
	XASH_PROFILE( PROFILE_STUDIO_LIGHT, R_StudioSetupLighting( lighting ) );
}

""" + api,
        "api->StudioDrawPoints        = R_StudioDrawPoints;":
            "api->StudioDrawPoints        = R_ProfileStudioDrawPoints;",
        "api->StudioEntityLight       = R_StudioEntityLight;":
            "api->StudioEntityLight       = R_ProfileStudioEntityLight;",
        "api->StudioSetupLighting     = R_StudioSetupLighting;":
            "api->StudioSetupLighting     = R_ProfileStudioSetupLighting;",
        "pStudioDraw->StudioDrawPlayer( flags, R_StudioGetPlayerState( e->index - 1 ));":
            "XASH_PROFILE( PROFILE_STUDIO_CLIENT, pStudioDraw->StudioDrawPlayer( flags, R_StudioGetPlayerState( e->index - 1 )) );",
        "pStudioDraw->StudioDrawModel( flags );":
            "XASH_PROFILE( PROFILE_STUDIO_CLIENT, pStudioDraw->StudioDrawModel( flags ) );",
        "R_EntityDynamicLight( ent, plight, FBitSet( RI.rvp.flags, RF_DRAW_WORLD ), "
        "g_studio.time, g_studio.lightspot, g_studio.lightvec );":
            "XASH_PROFILE( PROFILE_STUDIO_LIGHT, R_EntityDynamicLight( ent, plight, "
            "FBitSet( RI.rvp.flags, RF_DRAW_WORLD ), g_studio.time, g_studio.lightspot, g_studio.lightvec ) );",
    })


def wide_span_steps(source, output):
    # World spans paid one float divide, two conversions and four clamps per 8
    # pixels, about as much as the 8 pixels themselves. Step 16 pixels per divide
    # as Quake's own fast span drawer did; the perspective error stays sub-texel
    # at this resolution. Only D_DrawSpans16 changes (the blend/alpha variants
    # in the same file share these lines).
    text = (source / "r_scan.c").read_text(encoding="utf-8")
    start = text.index("void D_DrawSpans16( espan_t *pspan )")
    end = text.index("void D_AlphaSpans16( espan_t *pspan )")
    body = text[start:end]
    for before, after in {
        "sdivz8stepu = d_sdivzstepu * 8;": "sdivz8stepu = d_sdivzstepu * 16;",
        "tdivz8stepu = d_tdivzstepu * 8;": "tdivz8stepu = d_tdivzstepu * 16;",
        "zi8stepu = d_zistepu * 8;": "zi8stepu = d_zistepu * 16;",
        "if( count >= 8 )\n\t\t\t\tspancount = 8;": "if( count >= 16 )\n\t\t\t\tspancount = 16;",
        "sstep = ( snext - s ) >> 3;": "sstep = ( snext - s ) >> 4;",
        "tstep = ( tnext - t ) >> 3;": "tstep = ( tnext - t ) >> 4;",
    }.items():
        if body.count(before) != 1:
            raise ValueError(f"Unexpected software renderer source: {before}")
        body = body.replace(before, after)
    (output / "r_scan.c").write_text(text[:start] + body + text[end:], encoding="utf-8")


def centred_dither(output):
    # sw_texfilt's 2x2 kernel offset samples by 0..0.75 texel and then took a
    # whole texel off (folding texels 0 and 1), so dithered textures sat half a
    # texel off and their first row and column doubled; it also dithered
    # distant surfaces, where it only adds sparkle. Use offsets centred on the
    # sample (-3/8..+3/8 texel), clamp to the surface, and dither only while a
    # texel covers more than a pixel. D_DrawSpans16 (opaque world) only.
    scan = output / "r_scan.c"
    text = scan.read_text(encoding="utf-8")
    start = text.index("void D_DrawSpans16( espan_t *pspan )")
    end = text.index("void D_AlphaSpans16( espan_t *pspan )")
    body = text[start:end]
    old = """			else
			{
				do
				{
					int idiths = s;
					int iditht = t;

					int X = ( pspan->u + spancount ) & 1;
					int Y = ( pspan->v ) & 1;

					// Using the kernel
					idiths += kernel[X][Y][0];
					iditht += kernel[X][Y][1];

					idiths = idiths >> 16;
					idiths = idiths ? idiths - 1 : idiths;


					iditht = iditht >> 16;
					iditht = iditht ? iditht - 1 : iditht;


					*pdest++ = *( pbase + idiths + iditht * cachewidth );
					s += sstep;
					t += tstep;
				}
				while( --spancount > 0 );
			}
"""
    new = """			else if( sstep >= 0x10000 || sstep <= -0x10000 || tstep >= 0x10000 || tstep <= -0x10000 )
			{
				// Texels smaller than pixels: dithering would only sparkle.
				do
				{
					*pdest++ = *( pbase + ( s >> 16 ) + ( t >> 16 ) * cachewidth );
					s += sstep;
					t += tstep;
				}
				while( --spancount > 0 );
			}
			else
			{
				// The same 2x2 pattern, centred: offsets average zero.
				static const int centred[2][2][2] = {
					{ { -8192, -24576 }, { 24576, 8192 } },
					{ { 8192, 24576 }, { -24576, -8192 } },
				};
				const int Y = pspan->v & 1, X = ( pspan->u + spancount ) & 1;
				const int *one = centred[X][Y], *two = centred[X ^ 1][Y]; // in turns
				const int reachs = Y ? 24576 : 8192, reacht = Y ? 8192 : 24576;
				const int lasts = s + sstep * ( spancount - 1 ), lastt = t + tstep * ( spancount - 1 );
				int       s1 = s + one[0], t1 = t + one[1], s2 = s + sstep + two[0], t2 = t + tstep + two[1];
				int       pairs = spancount >> 1;

				s = lasts + sstep, t = lastt + tstep;
				if( Q_min( s - sstep * spancount, lasts ) >= reachs && Q_max( s - sstep * spancount, lasts ) <= bbextents - reachs &&
					Q_min( t - tstep * spancount, lastt ) >= reacht && Q_max( t - tstep * spancount, lastt ) <= bbextentt - reacht )
				{
					for( ; pairs > 0; pairs-- )
					{
						const pixel_t first = pbase[( s1 >> 16 ) + ( t1 >> 16 ) * cachewidth];
						const pixel_t second = pbase[( s2 >> 16 ) + ( t2 >> 16 ) * cachewidth];

						pdest[0] = first;
						pdest[1] = second;
						pdest += 2;
						s1 += 2 * sstep, t1 += 2 * tstep, s2 += 2 * sstep, t2 += 2 * tstep;
					}
					if( spancount & 1 )
						*pdest++ = pbase[( s1 >> 16 ) + ( t1 >> 16 ) * cachewidth];
				}
				else // near the edge of the surface
				{
#define INSIDE( v, most ) (( v ) < 0 ? 0 : ( v ) > ( most ) ? ( most ) : ( v ))
					for( ; pairs > 0; pairs-- )
					{
						*pdest++ = pbase[( INSIDE( s1, bbextents ) >> 16 ) + ( INSIDE( t1, bbextentt ) >> 16 ) * cachewidth];
						*pdest++ = pbase[( INSIDE( s2, bbextents ) >> 16 ) + ( INSIDE( t2, bbextentt ) >> 16 ) * cachewidth];
						s1 += 2 * sstep, t1 += 2 * tstep, s2 += 2 * sstep, t2 += 2 * tstep;
					}
					if( spancount & 1 )
						*pdest++ = pbase[( INSIDE( s1, bbextents ) >> 16 ) + ( INSIDE( t1, bbextentt ) >> 16 ) * cachewidth];
#undef INSIDE
				}
			}
"""
    if body.count(old) != 1:
        raise ValueError("Unexpected D_DrawSpans16 dither loop")
    scan.write_text(text[:start] + body.replace(old, new) + text[end:], encoding="utf-8")



def parallel_world_spans(output):
    # Freeze opaque span gradients and drain the queue before cache writes. Core 1 fills in the colors while this
    # core writes the depth and goes on to the models, which it leaves out where the depth hides them.
    scan = output / "r_scan.c"
    text = scan.read_text(encoding="utf-8")
    bodies = {}
    for name in ("D_DrawSpans16", "D_AlphaSpans16", "D_AddSpans16", "D_BlendSpans16"):
        start = text.index("void " + name + "( espan_t *pspan")
        begin = text.index("\n{", start) + 2
        end = text.index("\n}", begin)
        bodies[name] = text[begin:end]
    fields = {
        "float": "d_sdivzstepu d_tdivzstepu d_zistepu d_sdivzstepv d_tdivzstepv d_zistepv "
                 "d_sdivzorigin d_tdivzorigin d_ziorigin",
        "int": "sadjust tadjust bbextents bbextentt cachewidth rendermode alpha",
        "pixel_t *": "cacheblock",
        "espan_t *": "pspan",
    }
    members = [(kind, field) for kind, names in fields.items() for field in names.split()]
    decl = "".join(f"\t{kind} {field};\n" for kind, field in members)
    init = ", ".join(f".{field} = {field}" for _, field in members) + ", .depthbuffer = d_pzbuffer"
    # the next view may have turned to the other depth buffer by then
    members.append(("short *", "depthbuffer"))
    decl += "\tshort *depthbuffer;\n"
    bodies = {name: body.replace("d_pzbuffer", "depthbuffer") for name, body in bodies.items()}
    # Keep the original rounding and dither in both raster loops.
    packet = "\ntypedef struct {\n" + decl + "} span_job_t;\n"
    for name, body in bodies.items():
        packet += f"\nstatic void {name}Job( const span_job_t *job )\n{{\n"
        packet += "".join(f"\t{kind} {field} = job->{field};\n"
                          for kind, field in members if field in body)
        packet += body + "\n}\n"
    packet += """
static span_job_t span_jobs[512]; // a ring
static unsigned   span_pieces[ARRAYSIZE( span_jobs )], span_count;

static void D_DrawSpanJobs( void *context, int begin, int end )
{
	const span_job_t *job = &span_jobs[begin];

	if( job->rendermode == kRenderNormal )
		D_DrawSpans16Job( job );
	else if( job->rendermode == kRenderTransAlpha )
		D_AlphaSpans16Job( job );
	else if( job->rendermode == kRenderTransAdd )
		D_AddSpans16Job( job );
	else
		D_BlendSpans16Job( job );
}

static void D_QueueSpans( espan_t *pspan, int rendermode, int alpha, unsigned after )
{
	const int i = span_count++ % ARRAYSIZE( span_jobs );

	xash_wait_pieces( span_pieces[i] ); // the last user of this place
	span_jobs[i] = (span_job_t){ """ + init + """ };
	xash_later_view( D_DrawSpanJobs, NULL, i, i + 1, after );
	span_pieces[i] = xash_next_piece();
}

void D_QueueSolidSpans( espan_t *pspan )
{
	D_QueueSpans( pspan, kRenderNormal, 0, xash_free );
}

// Faces of plants, fences and glass one after the other, but the rows of a large one on both cores: they never overlap.
void D_QueueHoleSpans( espan_t *spans, int rendermode, int alpha )
{
	const unsigned drawn = xash_next_piece();
	int            pixels = 0, part = 0, count = 1;

	if( rendermode == kRenderNormal )
		rendermode = kRenderTransTexture; // as all others
	for( const espan_t *span = spans; span; span = span->pnext )
		pixels += span->count;
	const int share = Q_max( pixels / 8, 400 );

	if( pixels >= 1200 )
	{
		for( espan_t *span = spans, *next; span; span = next )
		{
			next = span->pnext;
			part += span->count;
			if( part > share && next && count < 8 )
			{
				span->pnext = NULL; // the list is not used again after this face
				D_QueueSpans( spans, rendermode, alpha, drawn );
				spans = next;
				part = 0;
				count++;
			}
		}
	}
	D_QueueSpans( spans, rendermode, alpha, drawn );
}
"""
    scan.write_text(text + packet, encoding="utf-8")
    edge = output / "r_edge.c"
    adapt(edge, edge, {
        # these draw at once, where nothing else does: only the last picture must be on its way to the screen
        "\t\tD_FlatFillSurface( s, (int)sw_clearcolor.value & 0xFFFF );":
            "\t{\n\t\txash_last_picture_needed();\n\t\tD_FlatFillSurface( s, (int)sw_clearcolor.value & 0xFFFF );\n\t}",
        "\t\tD_DrawflatSurfaces();\n": "\t{\n\t\txash_picture_needed();\n\t\tD_DrawflatSurfaces();\n\t}\n",
        "\t\t\t\tD_TurbulentSurf( s );": "\t\t\t{\n\t\t\t\txash_last_picture_needed();\n\t\t\t\tD_TurbulentSurf( s );\n\t\t\t}",
        "\t\t\t\tD_FlatFillSurface( s, 0 );": "\t\t\t\txash_last_picture_needed();\n\t\t\t\tD_FlatFillSurface( s, 0 );",
        "static void D_SolidSurf( surf_t *s )":
            "extern void D_QueueSolidSpans( espan_t * );\n\nstatic void D_SolidSurf( surf_t *s )",
        "\tD_DrawSpans16( s->spans );\n\n\tD_DrawZSpans( s->spans );":
            "\tD_QueueSolidSpans( s->spans );\n\tpcurrentcache->drawn = xash_next_piece();",
        "alpha );\n\t}\n\n\tVectorCopy( world_transformed_modelorg,":
            "alpha );\n\t\tpcurrentcache->drawn = xash_next_piece();\n\t}\n\n\tVectorCopy( world_transformed_modelorg,",
        "((uintptr_t)( basespans + CACHE_SIZE - 1 )": "((uintptr_t)( basespans[turn] + CACHE_SIZE - 1 )",
        "\tespan_t *basespan_p = (espan_t *)": """	if( !alphaspans )
	{
		// The last view is complete, but maybe not drawn yet: this one takes the other spans and the other depth.
		R_FinishTriangles();
		drawn[turn] = xash_view_end;
		if( d_pzspare )
		{
			short *last = d_pzbuffer;

			d_pzbuffer = d_pzspare;
			d_pzspare = last;
			turn ^= 1;
		}
		xash_wait_pieces( drawn[turn] );
	}

	espan_t *basespan_p = (espan_t *)""",
        "extern qboolean alphaspans;\n\nvoid R_ScanEdges( void )":
            "extern qboolean alphaspans;\nvoid R_FinishTriangles( void );\n\nvoid R_ScanEdges( void )",
        # the spans of the last picture or of the last part of this one are drawn before their memory is used again
        "max_span_p = &basespan_p[MAXSPANS - RI.vrect.width];\n\n\tspan_p = basespan_p;":
            """max_span_p = &basespan_p[MAXSPANS - RI.vrect.width];

	// see-through parts of the map go on behind the spans of the walls
	static espan_t *free_span;

	if( !alphaspans || !free_span || free_span > &basespan_p[MAXSPANS * 3 / 4] )
	{
		if( alphaspans )
			xash_view_needed();
		free_span = basespan_p;
	}
	span_p = free_span;""",
        "\t\t\tD_DrawSurfaces();\n": "\t\t\tD_DrawSurfaces();\n\t\t\txash_view_needed();\n",
        "// draw whatever's left in the span list\n\tD_DrawSurfaces();": "// draw whatever's left in the span list\n\tD_DrawSurfaces();\n\tfree_span = span_p;",
    })
    surf = output / "r_surf.c"
    adapt(surf, surf, {
        "\tif( surface->dlightframe == tr.framecount )\n\t{\n\t\t// invalidate dlight cache":
            "\tif( cache )\n\t\txash_wait_pieces( cache->drawn ); // the spans read it\n\n"
            "\tif( surface->dlightframe == tr.framecount )\n\t{\n\t\t// invalidate dlight cache",
        # memory of the cache is used again only when the spans that read it are drawn
        "\tnew = sc_rover;\n": "\tnew = sc_rover;\n\txash_wait_pieces( new->drawn );\n",
        "\t\tnew->size += sc_rover->size;\n":
            "\t\txash_wait_pieces( sc_rover->drawn );\n\t\tnew->size += sc_rover->size;\n",
        "\t\tsc_rover->owner = NULL;\n\t\tnew->next = sc_rover;":
            "\t\tsc_rover->owner = NULL;\n\t\tsc_rover->drawn = new->drawn;\n\t\tnew->next = sc_rover;",
        "\tsc_rover = sc_base;\n\tsc_base->next = NULL;":
            "\txash_work_needed();\n\tsc_rover = sc_base;\n\tsc_base->next = NULL;",
    })
    adapt(output / "r_main.c", output / "r_main.c", {
        "short        *d_pzbuffer;": "short        *d_pzbuffer, *d_pzspare;",
    })


def fast_screen_fade(source, output):
    # Alpha 1..3 keeps the screen's low six bits, 4..6 keeps the source's.
    anchor = "\tR_DrawStretchPicImplementation( x + vid.offset2d[0]"
    drawing = (source / "r_draw.c").read_text(encoding="utf-8")
    start = drawing.index("#pragma omp", drawing.index("void Draw_Fill( int x, int y, int w, int h )"))
    fill_loop = drawing[start:drawing.index("\n}\n", start) + 2]
    adapt(source / "r_draw.c", output / "r_draw.c", {
        # A smaller HUD skips source pixels, and with them the thin lines of digits and letters.
        "static void R_DrawStretchPicImplementation(": """// The renderer's color is RRRGGGBB GBRGBRGB, the panel's is 565.
static inline unsigned R_Color565( pixel_t p )
{
	return vid.screen_major[p >> 8] | vid.screen_minor[p & 255];
}

static inline pixel_t R_PackColor( unsigned r, unsigned g, unsigned b )
{
	static byte low[256]; // GBRGBRGB for the low bits rrgggbbb

	if( !low[255] )
	{
		for( int i = 0; i < 256; i++ )
			low[i] = MOVE_BIT( i, 5, 7 ) | MOVE_BIT( i, 2, 6 ) | MOVE_BIT( i, 7, 5 ) | MOVE_BIT( i, 4, 4 ) |
				MOVE_BIT( i, 1, 3 ) | MOVE_BIT( i, 6, 2 ) | MOVE_BIT( i, 3, 1 ) | MOVE_BIT( i, 0, 0 );
	}
	return ( r >> 2 ) << 13 | ( g >> 3 ) << 10 | ( b >> 3 ) << 8 | low[( r & 3 ) << 6 | ( g & 7 ) << 3 | ( b & 7 )];
}

// The source pixels that share one on the screen: halfway between their average, which loses thin bright lines,
// and the brightest, which fills outlined digits.
static pixel_t R_MergePixels( const pixel_t *source, int columns, int rows, int width, qboolean transparent )
{
	const int count = columns * rows;
	int sum[4] = { 0 }, most[4] = { 0 };

	for( ; rows > 0; rows--, source += width )
	{
		for( int i = 0; i < columns; i++ )
		{
			const pixel_t p = transparent ? source[i] << 3 : source[i];
			if( !p ) continue; // most of a digit or letter: black adds nothing
			const unsigned color = R_Color565( p );
			const int      part[4] = { color >> 11, color >> 5 & 63, color & 31, transparent ? source[i] >> 13 : 7 };

			if( !part[3] ) continue;
			for( int c = 0; c < 4; c++ )
			{
				sum[c] += part[c];
				most[c] = Q_max( most[c], part[c] );
			}
		}
	}

	if( !most[3] ) return 0;
	for( int c = 0; c < 4; c++ )
		sum[c] = ( sum[c] + most[c] * count ) / ( 2 * count );

	const unsigned p = R_PackColor( sum[0], sum[1], sum[2] );
	return transparent ? sum[3] << 13 | p >> 3 : p;
}

// The HUD draws the same small pictures in every frame: keep them in the size of the screen.
#define SMALL_PICTURES 256 // a power of two
#define SMALL_PIXELS   ( 32 * 1024 )

static struct
{
	const pixel_t *source; // the whole picture, NULL: free
	short         s1, t1, s2, t2, w, h;
	int           first;
} small_pictures[SMALL_PICTURES];
static pixel_t small_pixels[SMALL_PIXELS];
static int     small_count, small_used;

static void R_ForgetAllSmallPictures( void )
{
	xash_work_needed(); // they may still be on their way to the screen
	memset( small_pictures, 0, sizeof( small_pictures ));
	small_count = small_used = 0;
}

// The pixels of this texture are about to be released.
void R_ForgetSmallPictures( const image_t *tex )
{
	if( !small_count )
		return;
	for( int i = 0; i < SMALL_PICTURES; i++ )
	{
		const pixel_t *source = small_pictures[i].source;

		if( source && ( source == tex->pixels[0] || source == tex->alpha_pixels ))
		{
			R_ForgetAllSmallPictures(); // textures seldom leave during play
			return;
		}
	}
}

static const pixel_t *R_SmallPicture( const pixel_t *source, int width, int s1, int t1, int s2, int t2, int w, int h,
	qboolean transparent )
{
	unsigned i = ((uintptr_t)source >> 5 ) * 31 + s1 * 7 + t1 * 131 + w * 17 + h;

	if( small_count > SMALL_PICTURES * 3 / 4 || small_used + w * h > SMALL_PIXELS )
		R_ForgetAllSmallPictures();
	for( i %= SMALL_PICTURES; small_pictures[i].source; i = ( i + 1 ) % SMALL_PICTURES )
	{
		if( small_pictures[i].source == source && small_pictures[i].s1 == s1 && small_pictures[i].t1 == t1 &&
			small_pictures[i].s2 == s2 && small_pictures[i].t2 == t2 && small_pictures[i].w == w && small_pictures[i].h == h )
			return small_pixels + small_pictures[i].first;
	}

	pixel_t    *dest = small_pixels + small_used;
	const uint fstep = (( s2 - s1 ) << 16 ) / w;

	small_pictures[i].source = source;
	small_pictures[i].s1 = s1, small_pictures[i].t1 = t1, small_pictures[i].s2 = s2, small_pictures[i].t2 = t2;
	small_pictures[i].w = w, small_pictures[i].h = h;
	small_pictures[i].first = small_used;
	small_count++;
	small_used += w * h;
	for( int v = 0; v < h; v++ )
	{
		const int sv = v * ( t2 - t1 ) / h + t1;
		const int rows = (( v + 1 ) * ( t2 - t1 ) - 1 ) / h + t1 - sv + 1;
		uint      f = 0;

		for( int u = 0; u < w; u++, f += fstep )
			*dest++ = R_MergePixels( source + sv * width + s1 + ( f >> 16 ), (( f + fstep - 1 ) >> 16 ) - ( f >> 16 ) + 1,
				rows, width, transparent );
	}
	return dest - w * h;
}

// With all bits. vid.addmap and vid.modmap have eight for a color, which turns the HUD's dim orange into red.
static inline pixel_t R_AddColor( pixel_t screen, unsigned r, unsigned g, unsigned b )
{
	const unsigned color = R_Color565( screen );

	r += color >> 11, g += color >> 5 & 63, b += color & 31;
	return R_PackColor( Q_min( r, 31 ), Q_min( g, 63 ), Q_min( b, 31 ));
}

// The parts of a color side by side with room for a carry above each: green << 21 | red << 11 | blue.
static uint32_t wide_high[256], wide_low[256];
static pixel_t  packed_red[32], packed_green[64], packed_blue[32];

static void R_PrepareAdding( void )
{
	if( packed_blue[31] )
		return;
	for( int i = 0; i < 256; i++ )
	{
		const unsigned high = R_Color565( i << 8 ), low = R_Color565( i );

		wide_high[i] = ( high | high << 16 ) & 0x07e0f81f;
		wide_low[i] = ( low | low << 16 ) & 0x07e0f81f;
	}
	for( int i = 0; i < 64; i++ )
	{
		packed_green[i] = R_PackColor( 0, i, 0 );
		if( i < 32 )
			packed_red[i] = R_PackColor( i, 0, 0 ), packed_blue[i] = R_PackColor( 0, 0, i );
	}
}

// Most of the HUD: added to the picture, so black needs no work.
static void R_AddRow( pixel_t *dest, const pixel_t *source, int w, uint fstep, qboolean transparent, pixel_t tint,
	unsigned alpha )
{
	const unsigned color = R_Color565( tint );
	const unsigned red = ( color >> 11 ) + 1, green = ( color >> 5 & 63 ) + 1, blue = ( color & 31 ) + 1;
	const pixel_t  *end = dest + w;
	unsigned       added = 0, last = 0;
	uint           f = 0;

	for( ; dest < end; dest++, f += fstep )
	{
		const pixel_t src = source[f >> 16];

		if( src != last ) // the radar is mostly one color
		{
			const pixel_t  shown = !transparent ? src : alpha & src >> 13 ? src << 3 : 0;
			const unsigned c = R_Color565( shown );

			added = (( c >> 5 & 63 ) * green >> 6 ) << 21 | (( c >> 11 ) * red >> 5 ) << 11 | ( c & 31 ) * blue >> 5;
			last = src;
		}
		if( !added )
			continue;

		unsigned       sum = ( wide_high[*dest >> 8] | wide_low[*dest & 255] ) + added;
		const unsigned over = sum & 0x08010020;

		if( over )
			sum |= over - (( over & 0x00010020 ) >> 5 ) - (( over & 0x08000000 ) >> 6 );
		*dest = packed_green[sum >> 21 & 63] | packed_red[sum >> 11 & 31] | packed_blue[sum & 31];
	}
}

typedef struct
{
	pixel_t       *dest;
	const pixel_t *source;
	int           w, h, stride, skip, t1, t2, rowbytes;
	uint          fstep;
	qboolean      transparent;
	pixel_t       color;
	int           alpha;
	qboolean      modulate;
	unsigned      end; // the first piece after it
} picture_t;

// Core 1 draws them, in their order, while the game goes on to the next ones.
static picture_t drawn_pictures[256]; // a ring
static unsigned  picture_count;

static void R_AddRows( void *context, int first, int end )
{
	const picture_t *p = context;

	for( int v = first; v < end; v++ )
		R_AddRow( p->dest + v * p->rowbytes, p->source + (( p->skip + v ) * ( p->t2 - p->t1 ) / p->h + p->t1 ) * p->stride,
			p->w, p->fstep, p->transparent, p->color, p->alpha );
}

static void R_BlendRows( void *context, int first, int end )
{
	const picture_t *p = context;

	for( int v = first; v < end; v++ )
	{
		pixel_t       *dest = p->dest + v * p->rowbytes;
		const pixel_t *source = p->source + (( p->skip + v ) * ( p->t2 - p->t1 ) / p->h + p->t1 ) * p->stride;
		uint          f = 0;

		for( int u = 0; u < p->w; u++, f += p->fstep )
		{
			pixel_t src = source[f >> 16];
			int     alpha = p->alpha;

			if( p->transparent )
			{
				alpha &= src >> 13;
				src = src << 3;
			}
			if( !alpha )
				continue;
			if( p->color != COLOR_WHITE )
				src = BLEND_COLOR( src, p->color );
			if( p->modulate )
			{
				dest[u] = BLEND_COLOR( dest[u], p->color );
			}
			else if( alpha < 7 )
				dest[u] = BLEND_ALPHA( alpha, src, dest[u] );
			else
				dest[u] = src;
		}
	}
}

void R_FinishTriangles( void );
extern void xash_parallel_for( void (*fn)( void *, int, int ), void *context, int count, int chunk );

static void R_DrawStretchPicImplementation(""",
        "#pragma omp parallel for schedule(static)\n\tfor( int v = 0; v < height; v++ )\n\t{\n\t\tint     alpha1 = vid.alpha;\n": """\
	if( !vid.alpha )
		return;

	const qboolean add = vid.rendermode == kRenderTransAdd;
	uint           fstep = (( s2 - s1 ) << 16 ) / w;
	int            stride = pic->width;

	// Not the radar: that would take 10 ms and has nothing to lose.
	if( add && w * h <= 1024 && !skip && height == h && ( t2 - t1 > h || fstep > 0x10000 ))
	{
		buffer = (pixel_t *)R_SmallPicture( buffer, pic->width, s1, t1, s2, t2, w, h, transparent );
		s1 = t1 = 0, t2 = h, stride = w, fstep = 0x10000;
	}
	R_PrepareAdding();

	picture_t      *p = &drawn_pictures[picture_count++ % ARRAYSIZE( drawn_pictures )];
	const unsigned drawn = xash_next_piece();
	const int      rows = Q_max( 2048 / w, 8 );

	xash_wait_pieces( p->end ); // of the picture that was here

	*p = (picture_t){ vid.buffer + y * vid.rowbytes + x, buffer + s1, w, h, stride, skip, t1, t2, vid.rowbytes,
		fstep, transparent, vid.color, vid.alpha, vid.rendermode == kRenderScreenFadeModulate, 0 };
	for( int v = 0; v < height; v += rows )
		xash_later( add ? R_AddRows : R_BlendRows, p, v, Q_min( v + rows, height ), drawn );
	p->end = xash_next_piece();
#if 0 // R_BlendRows
	for( int v = 0; v < height; v++ )
	{
		int     alpha1 = vid.alpha;
""",
        "void Draw_Fill( int x, int y, int w, int h )\n{\n": """typedef struct
{
	pixel_t *dest;
	int w;
	pixel_t src;
	int alpha;
	const pixel_t *blended; // by the upper half of the pixel below
	qboolean add;
} fill_t;

static void R_FillRows( void *context, int first, int end )
{
	const fill_t *p = context;

	for( int v = first; v < end; v++ )
	{
		pixel_t *dest = p->dest + v * vid.rowbytes;

		if( p->add )
			for( int u = 0; u < p->w; u++ )
				dest[u] = R_AddColor( dest[u], R_Color565( p->src ) >> 11, R_Color565( p->src ) >> 5 & 63, R_Color565( p->src ) & 31 );
		else if( p->blended )
			for( int u = 0; u < p->w; u++ )
				dest[u] = p->blended[dest[u] >> 8];
		else if( p->alpha < 7 )
			for( int u = 0; u < p->w; u++ )
				dest[u] = BLEND_ALPHA( p->alpha, p->src, dest[u] );
		else
			for( int u = 0; u < p->w; u++ )
				dest[u] = p->src;
	}
}

void Draw_Fill( int x, int y, int w, int h )
{
""",
        fill_loop: """	if( !alpha )
		return;
	R_FinishTriangles();

	fill_t fill = { vid.buffer + y * vid.rowbytes + x, w, src, alpha, NULL, vid.rendermode == kRenderTransAdd };

	if( !fill.add && w * height >= 4096 )
	{
		// large ones, such as the shade behind the menu, in pieces
		static struct { pixel_t blended[256]; unsigned end; } tables[4];
		static unsigned count;
		const int       i = count++ % ARRAYSIZE( tables );

		xash_wait_pieces( tables[i].end );
		if( alpha > 3 && alpha < 7 )
		{
			for( int k = 0; k < 256; k++ )
				tables[i].blended[k] = BLEND_ALPHA( alpha, src, k << 8 );
			fill.blended = tables[i].blended;
		}

		const unsigned drawn = xash_next_piece();

		for( int v = 0; v < height; v += 16 )
			xash_later_with( R_FillRows, &fill, sizeof( fill ), v, Q_min( v + 16, height ), drawn );
		tables[i].end = xash_next_piece();
		return;
	}
	// small ones, such as the lines of the crosshair, in their turn
	xash_later_with( R_FillRows, &fill, sizeof( fill ), 0, height, xash_next_piece() );
}""",
        anchor: """	R_FinishTriangles();
	if( texnum == tr.whiteTexture && !pic->alpha_pixels && pic->pixels[0] &&
		vid.rendermode == kRenderTransTexture && x + vid.offset2d[0] == 0 &&
		y + vid.offset2d[1] == 0 && w == vid.width && h == vid.height &&
		s1 == 0 && t1 == 0 && s2 == 1 && t2 == 1 && width > 0 && height > 0 )
	{
		const int alpha = vid.alpha;
		if( !alpha ) return;
		pixel_t src = pic->pixels[0][0];
		// Confirm the texture is still uniform if a mod replaced it.
		for( int i = 1; i < width * height; ++i )
			if( pic->pixels[0][i] != src ) goto generic;
		xash_picture_needed();
		if( vid.color != COLOR_WHITE )
			src = vid.modmap[( src & 0xff00 ) | ( vid.color >> 8 )] << 8 |
				( src & vid.color & 0xff ) | (( src & 0xff ) >> 3 );
		if( alpha == 7 )
		{
			for( int v = 0; v < vid.height; ++v )
				for( int u = 0; u < vid.width; ++u )
					vid.buffer[v * vid.rowbytes + u] = src;
			return;
		}

		static pixel_t lut[1024];
		const unsigned shift = alpha > 3 ? 8 : 6;
		const unsigned mask = alpha > 3 ? 0 : 63;
		for( unsigned i = 0; i < ( 65536U >> shift ); ++i )
		{
			const pixel_t screen = i << shift;
			lut[i] = BLEND_ALPHA( alpha, src, screen );
		}
		for( int v = 0; v < vid.height; ++v )
		{
			pixel_t *dst = vid.buffer + v * vid.rowbytes;
			for( int u = 0; u < vid.width; ++u )
			{
				const pixel_t screen = dst[u];
				dst[u] = lut[screen >> shift] | ( screen & mask );
			}
		}
		return;
	}
generic:
""" + anchor,
        "\tvid.color = COLOR_WHITE;\n\tvid.is2d = enable;\n": "\tR_FinishTriangles();\n\tvid.color = COLOR_WHITE;\n\tvid.is2d = enable;\n",
    })
    # what R_BlendRows replaces
    text = (output / "r_draw.c").read_text(encoding="utf-8")
    begin = text.index("#if 0 // R_BlendRows\n")
    (output / "r_draw.c").write_text(text[:begin] + text[text.index("\n}\n", begin) + 1:], encoding="utf-8")


def subpixel_triangles(source, output, header):
    # Quake's rasterizer puts every corner of a model on a whole pixel. In a picture of 256x150 that bends gun
    # barrels and makes models crawl. Keep 1/16 pixel, and draw a pixel when its centre is inside the triangle.
    adapt(header, header, {
        "\tint   u, v, s, t;\n\tint   l;\n": "\tint   u, v, s, t;\n\tshort su, sv; // u and v in 1/16 pixel, inside the view\n\tint   l;\n",
    })
    adapt(source / "r_trialias.c", output / "r_trialias.c", {
        "\tfv->u = ( x * aliasxscale * zi ) + aliasxcenter;\n\tfv->v = ( y * aliasyscale * zi ) + aliasycenter;\n": """\
	const float u = ( x * aliasxscale * zi ) + aliasxcenter;
	const float v = ( y * aliasyscale * zi ) + aliasycenter;

	fv->u = u;
	fv->v = v;
	fv->su = bound( RI.aliasvrect.x, u, RI.aliasvrectright ) * 16.0f;
	fv->sv = bound( RI.aliasvrect.y, v, RI.aliasvrectbottom ) * 16.0f;
""",
    })
    adapt(source / "r_aclip.c", output / "r_aclip.c", {
        "\t\t\tout[k].flags = 0;\n": "\t\t\tout[k].flags = 0;\n\t\t\tout[k].su = bound( RI.aliasvrect.x, out[k].u, RI.aliasvrectright ) * 16;\n"
            "\t\t\tout[k].sv = bound( RI.aliasvrect.y, out[k].v, RI.aliasvrectbottom ) * 16;\n",
    })
    triapi = output / "r_triapi.c"
    adapt(triapi, triapi, {
        "\tfv->v = (int)floorf( y + 0.5f );\n": "\tfv->v = (int)floorf( y + 0.5f );\n"
            "\tfv->su = bound( 0, fv->u, vid.width ) * 16;\n\tfv->sv = bound( 0, fv->v, vid.height ) * 16;\n",
        "const int dv0_ab = fa->u - fb->u, dv1_ab = fa->v - fb->v;": "const int dv0_ab = fa->su - fb->su, dv1_ab = fa->sv - fb->sv;",
        "const int dv0_ac = fa->u - fc->u, dv1_ac = fa->v - fc->v;": "const int dv0_ac = fa->su - fc->su, dv1_ac = fa->sv - fc->sv;",
    })
    poly = output / "r_polyse.c"
    text = poly.read_text(encoding="utf-8")

    def cut(begin, end, replacement):
        nonlocal text
        first = text.index(begin)
        last = text.index(end, first)
        if text.count(begin) != 1:
            raise ValueError(f"Unexpected triangle rasterizer: {begin}")
        text = text[:first] + replacement + text[last:]

    cut("typedef struct\n{\n\tint isflattop;", "aliastriangleparms_t aliastriangleparms;", "")
    cut("static int r_p0[6]", "static int a_sstepxfrac", "")
    cut("static int r_sstepx, r_tstepx", "static int d_aspancount", "static int r_zistepx;\n")
    cut("static spanpackage_t *d_pedgespanpackage;", "static pixel_t *skinend;",
        "static int    ubasestep, errorterm, erroradjustup, erroradjustdown;\n\n")
    cut("static void R_PolysetStub(", "static inline qboolean R_DrawCheckBounds(", """\
// One value over the triangle: at its first corner, and its steps per pixel.
typedef struct
{
	float start, stepx, stepy;
	int   least, most;
} gradient_t;

static void R_SetupGradient( gradient_t *g, int a, int b, int c, const float edge[4] )
{
	const float ab = b - a, ac = c - a;

	g->start = a;
	g->stepx = ab * edge[3] - ac * edge[1];
	g->stepy = ac * edge[0] - ab * edge[2];
	g->least = Q_min( a, Q_min( b, c ));
	g->most = Q_max( a, Q_max( b, c ));
}

// Rounding must not leave the range of the corners: the next texel or shade can be another texture or color.
static inline int R_GradientAt( const gradient_t *g, float x, float y )
{
	const int value = g->start + g->stepx * x + g->stepy * y;

	return bound( g->least, value, g->most );
}

// Triangles wait here until core 1 draws them, or both cores, each its own rows of the picture.
#define MAX_TRIANGLES 256
#undef MAX_SKINS
#define MAX_SKINS     128
#define BANDS         3 // a triangle across two is prepared twice

typedef struct
{
	short su, sv;
	int   s, t, l, zi;
} corner_t;

enum { SOLID, BLENDED, TEXTURE_BLENDED, ADDED, TEXTURE_ADDED, GLOW, IN_ORDER }; // how a triangle meets the picture

typedef struct
{
	const pixel_t *pixels;
	int           width, height;
	byte          kind, alpha;
	pixel_t       color;
} skin_t;

typedef struct
{
	struct { corner_t corner[3]; int skin; } triangles[MAX_TRIANGLES];
	struct { short first, end; } rows[MAX_TRIANGLES];
	skin_t   skins[MAX_SKINS];
	int      count, skin_count, work;
	int      row_work[MAXHEIGHT / 8 + 1]; // in pixels, by the middle row of a triangle
	int      band_rows[BANDS + 1];
	unsigned drawn; // the pieces before this one draw them
	short    *depth;
} batch_t;

static batch_t batches[4], *batch = batches; // one fills while the others are drawn

static inline void R_FillSpan( pixel_t *dest, short *z, int count, const skin_t *skin, int s, int t, int light, int zi,
	int sstep, int tstep, int lstep, int zistep )
{
	const pixel_t *pixels = skin->pixels;
	const int     width = skin->width;
	const int64_t lasts = s + (int64_t)sstep * ( count - 1 ), lastt = t + (int64_t)tstep * ( count - 1 );
	const int64_t limits = (int64_t)width << 16, limitt = (int64_t)skin->height << 16;
	// Steps cut to whole numbers can leave the picture before the span ends.
	const unsigned texels = s >= 0 && t >= 0 && lasts >= 0 && lastt >= 0 && s < limits && t < limitt &&
		lasts < limits && lastt < limitt ? 0 : width * skin->height;

	do
	{
		if(( zi >> 16 ) >= *z )
		{
			const int texel = ( t >> 16 ) * width + ( s >> 16 );

			if( !texels || (unsigned)texel < texels )
			{
				const pixel_t src = pixels[texel];

				if( src != TRANSPARENT_COLOR )
				{
					*dest = R_LightPixel( src, light );
					*z = zi >> 16;
				}
			}
		}
		dest++, z++;
		s += sstep, t += tstep;
		light += lstep, zi += zistep;
	}
	while( --count );
}

// The same for what is not solid. The depth stays as it is.
static inline __attribute__((always_inline)) void R_BlendSpanAs( int kind, pixel_t *dest, const short *z, int count,
	const skin_t *skin, int s, int t, int zi, int sstep, int tstep, int zistep )
{
	const pixel_t  *pixels = skin->pixels;
	const int      width = skin->width;
	const unsigned texels = width * skin->height;

	for( ; count > 0; count--, dest++, z++, s += sstep, t += tstep, zi += zistep )
	{
		if( kind != GLOW && ( zi >> 16 ) < *z )
			continue;

		const unsigned texel = ( t >> 16 ) * width + ( s >> 16 );

		if( texel >= texels )
			continue;

		pixel_t src = pixels[texel];
		int     alpha = kind == BLENDED ? skin->alpha : 7;

		if( kind == TEXTURE_BLENDED || kind == TEXTURE_ADDED ) // alpha is in the top bits
		{
			alpha = kind == TEXTURE_BLENDED ? src >> 13 & skin->alpha : src >> 13;
			if( !alpha )
				continue;
			src = src << 3;
		}
		else if( kind != BLENDED && src == TRANSPARENT_COLOR )
			continue;

		src = BLEND_COLOR( src, skin->color );
		if( kind == ADDED || kind == TEXTURE_ADDED || kind == GLOW )
		{
			*dest = BLEND_ADD( src, *dest );
		}
		else if( alpha == 7 )
			*dest = src;
		else
		{
			*dest = BLEND_ALPHA( alpha, src, *dest );
		}
	}
}

static void R_BlendSpan( pixel_t *dest, const short *z, int count, const skin_t *skin, int s, int t, int zi,
	int sstep, int tstep, int zistep )
{
#define AS( kind ) case kind: R_BlendSpanAs( kind, dest, z, count, skin, s, t, zi, sstep, tstep, zistep ); break;
	switch( skin->kind )
	{
	AS( BLENDED ) AS( TEXTURE_BLENDED ) AS( ADDED ) AS( TEXTURE_ADDED ) AS( GLOW )
	}
#undef AS
}

// The rows of a triangle from `from` to `to`: drawn, or written to `span` for one of the span functions.
static inline __attribute__((always_inline)) spanpackage_t *R_WalkTriangle( const corner_t *a, const corner_t *b,
	const corner_t *c, const skin_t *skin, short *depth, int from, int to, spanpackage_t *span )
{
	const int abx = b->su - a->su, aby = b->sv - a->sv, acx = c->su - a->su, acy = c->sv - a->sv;

	// top to bottom
	const corner_t *top = a, *middle = b, *bottom = c;
	const corner_t *swap;

	if( middle->sv < top->sv ) swap = top, top = middle, middle = swap;
	if( bottom->sv < top->sv ) swap = top, top = bottom, bottom = swap;
	if( bottom->sv < middle->sv ) swap = middle, middle = bottom, bottom = swap;

	const int first = ( top->sv + 15 ) >> 4, turn = ( middle->sv + 15 ) >> 4;
	const int left = ( Q_min( a->su, Q_min( b->su, c->su )) + 15 ) >> 4;
	const int right = ( Q_max( a->su, Q_max( b->su, c->su )) + 15 ) >> 4;

	const float scale = 16.0f / ( abx * acy - acx * aby );
	const float edge[4] = { abx * scale, aby * scale, acx * scale, acy * scale };
	gradient_t  s, t, light, zi;

	R_SetupGradient( &s, a->s, b->s, c->s, edge );
	R_SetupGradient( &t, a->t, b->t, c->t, edge );
	R_SetupGradient( &light, a->l, b->l, c->l, edge );
	R_SetupGradient( &zi, a->zi, b->zi, c->zi, edge );

	const int sstep = s.stepx, tstep = t.stepx, lstep = light.stepx, zistep = zi.stepx;

	if( span )
	{
		r_lstepx = lstep;
		r_zistepx = zistep;
		a_sstepxfrac = sstep & 0xFFFF;
		a_tstepxfrac = tstep & 0xFFFF;
		a_ststepxwhole = skin->width * ( tstep >> 16 ) + ( sstep >> 16 );
		skinend = (pixel_t *)skin->pixels + skin->width * skin->height;
	}

	from = Q_max( from, first );
	to = Q_min( to, ( bottom->sv + 15 ) >> 4 );

	// Edges in 16.16, always from their upper end: triangles that share one agree on every pixel.
	const float slope = (float)( bottom->su - top->su ) / ( bottom->sv - top->sv );
	const int   longstep = slope * 65536.0f;
	const int   side = ( middle->su - top->su ) * ( bottom->sv - top->sv ) - ( bottom->su - top->su ) * ( middle->sv - top->sv );
	int         longx = (int)(( top->su + slope * (( first << 4 ) - top->sv )) * 4096.0f ) + longstep * ( from - first );
	int         shortx = 0, shortstep = 0;

	for( int y = from; y < to; y++ )
	{
		if( y == from || y == turn )
		{
			const corner_t *upper = y < turn ? top : middle, *lower = y < turn ? middle : bottom;
			const float    lean = (float)( lower->su - upper->su ) / ( lower->sv - upper->sv );
			const int      start = y < turn ? first : turn;

			shortstep = lean * 65536.0f;
			shortx = (int)(( upper->su + lean * (( start << 4 ) - upper->sv )) * 4096.0f ) + shortstep * ( y - start );
		}

		const int x0 = Q_max( left, (( side > 0 ? longx : shortx ) + 0xFFFF ) >> 16 );
		const int x1 = Q_min( right, (( side > 0 ? shortx : longx ) + 0xFFFF ) >> 16 );

		longx += longstep;
		shortx += shortstep;
		if( x0 >= x1 )
			continue;

		const float dx = x0 - a->su * ( 1.0f / 16.0f ), dy = y - a->sv * ( 1.0f / 16.0f );
		const int   sat = R_GradientAt( &s, dx, dy ), tat = R_GradientAt( &t, dx, dy );
		const int   lat = R_GradientAt( &light, dx, dy ), ziat = R_GradientAt( &zi, dx, dy );
		pixel_t     *dest = (pixel_t *)d_viewbuffer + y * r_screenwidth + x0;
		short       *z = depth + y * d_zwidth + x0;

		if( !span && skin->kind != SOLID )
		{
			R_BlendSpan( dest, z, x1 - x0, skin, sat, tat, ziat, sstep, tstep, zistep );
			continue;
		}
		if( !span )
		{
			R_FillSpan( dest, z, x1 - x0, skin, sat, tat, lat, ziat, sstep, tstep, lstep, zistep );
			continue;
		}
		span->pdest = dest;
		span->pz = z;
		span->count = x0 - x1;
		span->ptex = (pixel_t *)skin->pixels + ( sat >> 16 ) + ( tat >> 16 ) * skin->width;
		span->sfrac = sat & 0xFFFF;
		span->tfrac = tat & 0xFFFF;
		span->light = lat;
		span->zi = ziat;
		span++;
	}
	return span;
}

static void R_DrawBands( void *context, int begin, int end )
{
	const batch_t *b = context;

	for( int band = begin; band < end; band++ )
	{
		const int from = b->band_rows[band], to = b->band_rows[band + 1];

		for( int i = 0; i < b->count; i++ )
		{
			const corner_t *corner = b->triangles[i].corner;

			if( b->rows[i].first < to && b->rows[i].end > from )
				R_WalkTriangle( corner, corner + 1, corner + 2, &b->skins[b->triangles[i].skin], b->depth, from, to, NULL );
		}
	}
}

// Hands over the triangles so far. What reads or writes the picture itself or changes a texture then has to wait for
// them with xash_work_needed or xash_picture_needed.
void R_FinishTriangles( void )
{
	if( !batch->count )
		return;

	int bands = 1;

	batch->band_rows[0] = 0;
	if( batch->work >= 1500 )
	{
		int work = 0;

		for( int row = 0; row < MAXHEIGHT / 8 && bands < BANDS; row++ )
		{
			work += batch->row_work[row];
			if( work >= batch->work * bands / BANDS )
				batch->band_rows[bands++] = ( row + 1 ) * 8;
		}
	}
	batch->band_rows[bands] = MAXHEIGHT;
	batch->depth = d_pzbuffer;

	const unsigned drawn = xash_next_piece();

	for( int band = 0; band < bands; band++ )
		xash_later_view( R_DrawBands, batch, band, band + 1, drawn );
	batch->drawn = xash_next_piece();

	batch = batch == batches + ARRAYSIZE( batches ) - 1 ? batches : batch + 1;
	xash_wait_pieces( batch->drawn );
	batch->count = batch->skin_count = batch->work = 0;
	memset( batch->row_work, 0, sizeof( batch->row_work ));
}

static int R_TriangleKind( void )
{
	if( d_pdrawspans == R_PolysetFillSpans8 )
		return SOLID;
	if( d_pdrawspans == R_PolysetDrawSpansTextureBlended )
		return TEXTURE_BLENDED;
	if( d_pdrawspans == R_PolysetDrawSpansBlended )
		return BLENDED;
	if( d_pdrawspans == R_PolysetDrawSpansTextureAdditive )
		return TEXTURE_ADDED;
	if( d_pdrawspans == R_PolysetDrawSpansAdditive )
		return ADDED;
	if( d_pdrawspans == R_PolysetDrawSpansGlow )
		return GLOW;
	return IN_ORDER;
}

static inline corner_t R_Corner( const finalvert_t *v )
{
	return (corner_t){ v->su, v->sv, v->s, v->t, v->l, v->zi };
}

/*
================
R_DrawTriangle
================
*/
void R_DrawTriangle( void )
{
	const finalvert_t *a = aliastriangleparms.a, *b = aliastriangleparms.b, *c = aliastriangleparms.c;
	const int         area = ( b->su - a->su ) * ( c->sv - a->sv ) - ( c->su - a->su ) * ( b->sv - a->sv );

	if( area <= 0 )
		return;

	const int first = ( Q_min( a->sv, Q_min( b->sv, c->sv )) + 15 ) >> 4;
	const int end = ( Q_max( a->sv, Q_max( b->sv, c->sv )) + 15 ) >> 4;
	const int left = ( Q_min( a->su, Q_min( b->su, c->su )) + 15 ) >> 4;
	const int right = ( Q_max( a->su, Q_max( b->su, c->su )) + 15 ) >> 4;

	if( first >= end || left >= right )
		return; // between the pixel centres

	const int    kind = R_TriangleKind();
	// in 2D also the color's alpha, as R_DrawStretchPic does it
	const int    alpha = kind == BLENDED || ( kind == TEXTURE_BLENDED && vid.is2d ) ? vid.alpha : 7;
	const skin_t skin = { r_affinetridesc.pskin, r_affinetridesc.skinwidth, r_affinetridesc.skinheight, kind,
		alpha, kind == SOLID ? 0 : vid.color };

	if( kind == BLENDED && !skin.alpha )
		return;
	if( kind == IN_ORDER ) // on this core, on top of what is there
	{
		static spanpackage_t spans[DPS_MAXSPANS];
		const corner_t       corner[3] = { R_Corner( a ), R_Corner( b ), R_Corner( c ) };

		R_FinishTriangles();
		xash_picture_needed();
		spanpackage_t *span = R_WalkTriangle( corner, corner + 1, corner + 2, &skin, d_pzbuffer, first, end, spans );

		if( span == spans )
			return;
		span->count = -999999; // mark end of the spanpackages

		// The span functions can follow a right edge; these spans have their full width in count.
		d_aspancount = d_countextrastep = ubasestep = erroradjustup = erroradjustdown = 0;
		errorterm = -1;
		( *d_pdrawspans )( spans );
		return;
	}

	const skin_t *last = &batch->skins[batch->skin_count - 1];

	if( !batch->skin_count || last->pixels != skin.pixels || last->width != skin.width || last->height != skin.height ||
		last->kind != skin.kind || last->alpha != skin.alpha || last->color != skin.color )
	{
		if( batch->skin_count == MAX_SKINS )
			R_FinishTriangles();
		batch->skins[batch->skin_count++] = skin;
	}

	const int i = batch->count++, work = area / 512 + 40; // the setup takes as long as 40 pixels

	batch->triangles[i].corner[0] = R_Corner( a );
	batch->triangles[i].corner[1] = R_Corner( b );
	batch->triangles[i].corner[2] = R_Corner( c );
	batch->triangles[i].skin = batch->skin_count - 1;
	batch->rows[i].first = first;
	batch->rows[i].end = end;
	batch->row_work[( first + end ) >> 4] += work;
	batch->work += work;
	if( batch->count == MAX_TRIANGLES )
		R_FinishTriangles();
}

""")
    poly.write_text(text, encoding="utf-8")
    finish = "\textern void R_FinishTriangles( void );\n\tR_FinishTriangles();\n"
    main = output / "r_main.c"
    adapt(main, main, {
        "\tR_SetUpWorldTransform();\n\tif( !FBitSet( RI.rvp.flags, RF_ONLY_CLIENTDRAW ))\n\t\tR_DrawViewModel();\n":
            "\tR_SetUpWorldTransform();\n\tif( !FBitSet( RI.rvp.flags, RF_ONLY_CLIENTDRAW ))\n\t\tR_DrawViewModel();\n" + finish,
        "void R_DrawBrushModel( cl_entity_t *pent )\n{\n": "void R_DrawBrushModel( cl_entity_t *pent )\n{\n" + finish,
    })


def indexed_skins(output):
    """Keep the skins of models as they are in the file: bytes with a palette.

    That is half the memory, and one table has the palette in all 32 lights, so a pixel costs one byte and one look into
    that table instead of a colour, its components and three tables. A skin that is made smaller gets the nearest colours
    of its own palette, which differ from the average less than the 16 bits of a pixel do.
    """
    header = output / "r_local.h"
    adapt(header, header, {
        "\tpixel_t        *palette;    // set when pixels are bytes: their colours\n":
            "\tpixel_t        *palette;    // set when pixels are bytes: their colours\n"
            "\tpixel_t        *lit;        // a skin's palette in each light, if there was memory for it\n",
        "\tvoid        *pskin;\n": "\tvoid        *pskin;\n\tconst pixel_t *palette;    // set when the skin is bytes\n"
            "\timage_t     *image;\n",
        "void R_DropTexture( int texnum );": "void R_DropTexture( int texnum );\nconst pixel_t *R_LitSkin( image_t *tex );\n"
            "qboolean R_DropLitSkins( void );",
    })
    image = output / "r_image.c"
    adapt(image, image, {
        "\tr_affinetridesc.skinwidth = image->width;\n\tr_affinetridesc.skinheight = image->height;\n":
            "\tR_SetSkin( image, image->alpha_pixels && r_affinetridesc.pskin == image->alpha_pixels );\n",
        "/*\n=================\nGL_Bind\n=================\n*/\n": """static void R_SetSkin( image_t *image, qboolean alpha )
{
	r_affinetridesc.image = image;
	r_affinetridesc.pskin = alpha ? image->alpha_pixels : image->pixels[0];
	r_affinetridesc.palette = NULL;
	if( image->palette )
	{
		r_affinetridesc.pskin = image->pixels[0];
		r_affinetridesc.palette = alpha ? image->alpha_pixels : image->palette;
	}
	r_affinetridesc.skinwidth = image->width;
	r_affinetridesc.skinheight = image->height;
}

/*
=================
GL_Bind
=================
*/
""",
        "\t\ttex->palette = NULL;\n": "\t\ttex->palette = tex->alpha_pixels = NULL;\n",
        "\tif( tex->palette )\n\t{\n\t\tMem_Free( tex->palette );": "\tfree( tex->lit );\n\ttex->lit = NULL;\n"
            "\tif( tex->palette )\n\t{\n\t\tMem_Free( tex->palette );",
        "static qboolean GL_UploadTextureWithPalette( image_t *tex, rgbdata_t *pic, const byte *palette )\n{\n": """\
static byte R_NearestColor( const byte *palette, const byte *color, int except )
{
	int least = INT_MAX, nearest = 0;

	for( int i = 0; i < 256; i++, palette += 4 )
	{
		const int r = palette[0] - color[0], g = palette[1] - color[1], b = palette[2] - color[2];
		const int away = r * r + g * g + b * b;

		if( away < least && i != except )
			least = away, nearest = i;
	}
	return nearest;
}

// data: bytes, or averaged RGBA pixels
static void R_UploadSkin( image_t *tex, const rgbdata_t *pic, const byte *palette, const byte *data, qboolean averaged )
{
	const int      count = tex->width * tex->height;
	const qboolean alpha = FBitSet( tex->flags, TF_HAS_ALPHA ) != 0;
	const int      colors = alpha ? 512 : 256;
	int            hole = -1;

	tex->size = colors * sizeof( pixel_t ) + count;
	tex->numMips = 1;
	tex->palette = Mem_Malloc( r_temppool, tex->size );

	byte *pixels = (byte *)( tex->palette + colors );

	tex->pixels[0] = (pixel_t *)pixels;
	for( int i = 0; i < 256; i++ )
	{
		const byte *rgba = palette + i * 4;

		tex->palette[i] = GL_PackSoftwarePixel( rgba[0], rgba[1], rgba[2] );
		if( !alpha )
			continue;
		tex->palette[256 + i] = tex->palette[i] >> 3 | ( rgba[3] * 8 / 256 ) << 13;
		if( rgba[3] >= 128 )
			continue;
		hole = i;
		if( !sw_noalphabrushes.value && FBitSet( pic->flags, IMAGE_ONEBIT_ALPHA ))
			tex->palette[i] = TRANSPARENT_COLOR;
	}
	if( alpha )
		tex->alpha_pixels = tex->palette + 256;
	if( !averaged )
	{
		memcpy( pixels, data, count );
		return;
	}

	// Most colors come again and again.
	static struct { word key; byte nearest, known; } found[4096];

	memset( found, 0, sizeof( found ));
	for( int i = 0; i < count; i++, data += 4 )
	{
		if( hole >= 0 && data[3] < 128 )
		{
			pixels[i] = hole;
			continue;
		}

		const word     key = ( data[0] >> 3 ) << 11 | ( data[1] >> 2 ) << 5 | data[2] >> 3;
		const unsigned k = ( key * 40503u >> 4 ) % ARRAYSIZE( found );

		if( !found[k].known || found[k].key != key )
		{
			found[k].key = key;
			found[k].known = true;
			found[k].nearest = R_NearestColor( palette, data, hole );
		}
		pixels[i] = found[k].nearest;
	}
}

// 32 rows of 256 colors, one for each light, or NULL without memory.
const pixel_t *R_LitSkin( image_t *tex )
{
	static int failed;

	if( tex->lit || !tex->palette || failed == tr.framecount )
		return tex->lit;
	tex->lit = xash_spare_buffer( 32 * 256 * sizeof( pixel_t ));
	if( !tex->lit )
	{
		failed = tr.framecount; // ask again in the next view
		return NULL;
	}
	for( int i = 0; i < 32 * 256; i++ )
	{
		const pixel_t color = tex->palette[i & 255];

		tex->lit[i] = color == TRANSPARENT_COLOR ? color : R_LightPixel( color, i );
		if( tex->lit[i] == TRANSPARENT_COLOR && color != TRANSPARENT_COLOR )
			tex->lit[i] ^= 1;
	}
	return tex->lit;
}

qboolean R_DropLitSkins( void )
{
	qboolean any = false;

	R_FinishTriangles();
	xash_work_needed();
	for( uint i = 0; i < r_numImages; i++ )
	{
		any |= r_images[i].lit != NULL;
		free( r_images[i].lit );
		r_images[i].lit = NULL;
	}
	return any;
}

static qboolean GL_UploadTextureWithPalette( image_t *tex, rgbdata_t *pic, const byte *palette )
{
	const byte *const colors = palette;
""",
        "\tconst qboolean boundAlpha = tex->alpha_pixels && r_affinetridesc.pskin == tex->alpha_pixels;\n":
            "\tconst qboolean boundAlpha = tex->alpha_pixels && ( r_affinetridesc.pskin == tex->alpha_pixels ||\n"
            "\t\tr_affinetridesc.palette == tex->alpha_pixels );\n",
        """		r_affinetridesc.pskin = boundAlpha && tex->alpha_pixels ? tex->alpha_pixels : tex->pixels[0];
		r_affinetridesc.skinwidth = tex->width;
		r_affinetridesc.skinheight = tex->height;
""": "\t\tR_SetSkin( tex, boundAlpha && tex->alpha_pixels );\n",
        "\t// mips will be auto-generated if desired\n\tfor( uint j = 0; j < mipCount; j++ )":
            "\tif( colors )\n\t\tR_UploadSkin( tex, pic, colors, data, !palette );\n"
            "\t// mips will be auto-generated if desired\n\telse for( uint j = 0; j < mipCount; j++ )",
    })
    draw = output / "r_draw.c"
    adapt(draw, draw, {
        "if( !pic->pixels[0] || s1 >= s2 || t1 >= t2 )": "if( !pic->pixels[0] || pic->palette || s1 >= s2 || t1 >= t2 )",
    })
    blit = output / "r_glblit.c"
    adapt(blit, blit, {
        "qboolean R_DropSpareDepth( void )\n{\n\tif( !d_pzspare )\n\t\treturn false;\n":
            "qboolean R_DropSpareDepth( void )\n{\n\tconst qboolean any = R_DropLitSkins();\n\n"
            "\tif( !d_pzspare )\n\t\treturn any;\n",
    })
    poly = output / "r_polyse.c"
    adapt(poly, poly, {
        "\tconst pixel_t *pixels;\n\tint           width, height;\n\tbyte          kind, alpha;\n":
            "\tconst void    *pixels;           // bytes if there is a palette\n\tconst pixel_t *palette, *lit;    // lit: in each light\n"
            "\tint           width, height;\n\tbyte          kind, alpha;\n",
        "\tdo\n\t{\n\t\tif(( zi >> 16 ) >= *z )\n\t\t{\n\t\t\tconst int texel = ( t >> 16 ) * width + ( s >> 16 );\n": """\
	if( skin->lit )
	{
		const byte    *bytes = skin->pixels;
		const pixel_t *lit = skin->lit;

		do
		{
			if(( zi >> 16 ) >= *z )
			{
				const int texel = ( t >> 16 ) * width + ( s >> 16 );

				if( !texels || (unsigned)texel < texels )
				{
					const pixel_t color = lit[( light & 0x1F00 ) | bytes[texel]];

					if( color != TRANSPARENT_COLOR )
					{
						*dest = color;
						*z = zi >> 16;
					}
				}
			}
			dest++, z++;
			s += sstep, t += tstep;
			light += lstep, zi += zistep;
		}
		while( --count );
		return;
	}

	do
	{
		if(( zi >> 16 ) >= *z )
		{
			const int texel = ( t >> 16 ) * width + ( s >> 16 );
""",
        "\t\t\t\tconst pixel_t src = pixels[texel];\n":
            "\t\t\t\tconst pixel_t src = skin->palette ? skin->palette[((const byte *)pixels )[texel]] : pixels[texel];\n",
        "\t\tpixel_t src = pixels[texel];\n":
            "\t\tpixel_t src = skin->palette ? skin->palette[((const byte *)pixels )[texel]] : pixels[texel];\n",
        "\tconst skin_t skin = { r_affinetridesc.pskin, r_affinetridesc.skinwidth,":
            "\tconst skin_t skin = { r_affinetridesc.pskin, r_affinetridesc.palette,\n"
            "\t\tkind == SOLID && r_affinetridesc.palette ? R_LitSkin( r_affinetridesc.image ) : NULL, r_affinetridesc.skinwidth,",
        "if( !batch->skin_count || last->pixels != skin.pixels ||":
            "if( !batch->skin_count || last->pixels != skin.pixels || last->palette != skin.palette || last->lit != skin.lit ||",
        "\t\tconst corner_t       corner[3] = { R_Corner( a ), R_Corner( b ), R_Corner( c ) };\n":
            "\t\tconst corner_t       corner[3] = { R_Corner( a ), R_Corner( b ), R_Corner( c ) };\n\n"
            "\t\tif( skin.palette )\n\t\t\treturn; // these functions do not know bytes\n",
    })


def cut(text, start, end):
    """The part of text from start up to, not with, end."""
    begin = text.index(start)
    return text[begin:text.index(end, begin + len(start))]


def panel_colors(output):
    """Draw in the panel's RGB565 instead of RRRGGGBB GBRGBRGB with a conversion for each pixel.

    What is solid keeps its color to the bit. Blends worked on the upper eight bits; now on all.
    """
    path = output / "r_local.h"
    text = path.read_text(encoding="utf-8")
    adapt(path, path, {
        "\tuint16_t     light_components[8192];\n": "",
        cut(text, "#ifdef SEPARATE_BLIT\n\tpixel_t      screen_minor", "\tpixel_t      color;\n"): "",
        cut(text, "\tconst unsigned int components =", "}\n"): """\treturn vid.light_rb[level][source >> 12 | ( source << 3 & 0xf0 )] | vid.light_g[level][source >> 6 & 31] |
		( source & 0x0821 );
""",
        cut(text, "static inline pixel_t R_AlphaBlendLow(", "#define LM_SAMPLE_SIZE_AUTO"): """// The parts of a color side by side with room above each: green << 21 | red << 11 | blue.
#define WIDE_COLOR 0x07e0f81fu
static inline uint32_t R_WideColor( pixel_t color )
{
	return ( color | (uint32_t)color << 16 ) & WIDE_COLOR;
}

static inline pixel_t R_NarrowColor( uint32_t wide )
{
	wide &= WIDE_COLOR;
	return wide | wide >> 16;
}

// added: a wide color. Each part stops at its largest value.
static inline pixel_t R_AddWide( pixel_t screen, uint32_t added )
{
	uint32_t       sum = R_WideColor( screen ) + added;
	const uint32_t over = sum & 0x08010020;

	if( over )
		sum |= over - (( over & 0x00010020 ) >> 5 ) - (( over & 0x08000000 ) >> 6 );
	return R_NarrowColor( sum );
}

static inline pixel_t R_TintColor( pixel_t source, pixel_t color )
{
	return (( source >> 11 ) * (( color >> 11 ) + 1u ) >> 5 ) << 11 |
		(( source >> 5 & 63 ) * (( color >> 5 & 63 ) + 1u ) >> 6 ) << 5 | ( source & 31 ) * (( color & 31 ) + 1u ) >> 5;
}

// alpha: 0 to 7. In 32nds, rounded.
#define ALPHA_WEIGHT( alpha ) ((( alpha ) * 32 + 3 ) / 7 )
static inline pixel_t R_MixColors( unsigned weight, pixel_t source, pixel_t screen )
{
	return R_NarrowColor(( R_WideColor( source ) * weight + R_WideColor( screen ) * ( 32 - weight ) + 0x02008010 ) >> 5 );
}

// A texel with alpha: three bits of it, then red, green and blue without their lowest bits.
static inline pixel_t R_AlphaTexel( pixel_t color, unsigned alpha )
{
	return alpha << 13 | ( color >> 12 ) << 9 | ( color >> 6 & 31 ) << 4 | ( color >> 1 & 15 );
}

static inline pixel_t R_AlphaTexelColor( pixel_t texel )
{
	return ( texel & 0x1e00 ) << 3 | ( texel & 0x01f0 ) << 2 | ( texel & 15 ) << 1;
}

#define BLEND_ALPHA( alpha, src, dst ) R_MixColors( ALPHA_WEIGHT( alpha ), src, dst )
#define BLEND_ADD( src, screen )       R_AddWide( screen, R_WideColor( src ))
#define BLEND_COLOR( src, color )      R_TintColor( src, color )

""",
        "#define TRANSPARENT_COLOR 0x0349       // 0xFF": "#define TRANSPARENT_COLOR 0x001f       // pure blue",
    })

    path = output / "r_glblit.c"
    text = path.read_text(encoding="utf-8")
    maps = cut(text, "static void R_BuildScreenMap( void )\n{", "\n}\n") + "\n}\n"
    adapt(path, path, {
        "\tR_BuildScreenMap();\n": "",
        maps: "",
        cut(text, "#define FOR_EACH_COLOR( x )", "static void R_BuildBlendMaps( void )"): "",
        cut(text, "\tunsigned int r1, g1, b1;\n", "\tfor( unsigned int level = 0; level < 32; ++level )"): "",
        """			const unsigned int packed_r = ( ( shade_r >> 2 ) << 13 )
				| MOVE_BIT( shade_r, 1, 5 ) | MOVE_BIT( shade_r, 0, 2 );
""": "",
        cut(text, "\t\t\t\tconst unsigned int packed_b =", "\t\t\t}\n"):
            "\t\t\t\tvid.light_rb[level][r | ( b << 4 )] = shade_r << 11 | shade_b;\n",
        cut(text, "\t\t\tvid.light_g[level][g] =", "\t\t}\n"): "\t\t\tvid.light_g[level][g] = shade << 5;\n",
        cut(text, "\n\t// Pack each channel into its own byte.", "}\n\n"): "",
        cut(text, "static inline pixel_t R_Output565(", "static void R_ConvertScreen("): "",
        "\t// Same per-pixel R_Output565 mapping; the host splits the rows across both cores.\n":
            "\t// The colors are the panel's already.\n",
        "\t\tvid.screen_major, vid.screen_minor );\n": "\t\tNULL, NULL );\n",
        "R_Output565( vid.buffer[start + u] )": "vid.buffer[start + u]",
    })

    path = output / "r_image.c"
    text = path.read_text(encoding="utf-8")
    adapt(path, path, {
        cut(text, "\tconst unsigned int major = (( r >> 2 ) << 5 )", "}\n"): "\treturn r << 11 | g << 5 | b;\n",
        "tex->palette[i] >> 3 | ( rgba[3] * 8 / 256 ) << 13": "R_AlphaTexel( tex->palette[i], rgba[3] * 8 / 256 )",
        "\t\t\t\tunsigned int alpha = ( rgba[3] * 8 / 256 ) << ( 16 - 3 );\n": "",
        "( tex->pixels[j][i] >> 3 ) | alpha": "R_AlphaTexel( tex->pixels[j][i], rgba[3] * 8 / 256 )",
    })

    path = output / "r_triapi.c"
    text = path.read_text(encoding="utf-8")
    adapt(path, path, {
        cut(text, "\n\tunsigned int major = ((( r >> 2 )", "}\n"): "\tvid.color = r << 11 | g << 5 | b;\n",
    })

    path = output / "r_surf.c"
    adapt(path, path, {"\t\t\t\t\t\tsrc = src << 3;\n": "\t\t\t\t\t\tsrc = R_AlphaTexelColor( src );\n"})

    path = output / "r_polyse.c"
    adapt(path, path, {
        "\t\t\tsrc = src << 3;\n": "\t\t\tsrc = R_AlphaTexelColor( src );\n",
        "\t\t\t\t\t\ttemp = temp << 3;\n\t\t\t\t\t}\n": "\t\t\t\t\t\ttemp = R_AlphaTexelColor( temp );\n\t\t\t\t\t}\n",
        "\t\t\t\t\ttemp = temp << 3;\n\t\t\t\t\ttemp = BLEND_COLOR(": "\t\t\t\t\ttemp = R_AlphaTexelColor( temp );\n\t\t\t\t\ttemp = BLEND_COLOR(",
        # the compiler can't know that the picture does not hold them
        "\tconst unsigned texels = width * skin->height;\n\n\tfor( ; count > 0;":
            "\tconst unsigned texels = width * skin->height;\n\tconst pixel_t  tint = skin->color;\n\tconst int      whole = skin->alpha;\n\n\tfor( ; count > 0;",
        "kind == BLENDED ? skin->alpha : 7": "kind == BLENDED ? whole : 7",
        "src >> 13 & skin->alpha : src >> 13": "src >> 13 & whole : src >> 13",
        "\t\tsrc = BLEND_COLOR( src, skin->color );\n": "\t\tif( tint != COLOR_WHITE )\n\t\t\tsrc = BLEND_COLOR( src, tint );\n",
    })

    path = output / "r_draw.c"
    text = path.read_text(encoding="utf-8")
    add_row = cut(text, "\t\t\tconst pixel_t  shown = !transparent ? src :", "\t}\n}\n")
    adapt(path, path, {
        cut(text, "// The renderer's color is RRRGGGBB GBRGBRGB", "// The source pixels that share one on the screen"): "",
        "transparent ? source[i] << 3 : source[i]": "transparent ? R_AlphaTexelColor( source[i] ) : source[i]",
        """			const unsigned color = R_Color565( p );
			const int      part[4] = { color >> 11, color >> 5 & 63, color & 31, transparent""":
        "\t\t\tconst int part[4] = { p >> 11, p >> 5 & 63, p & 31, transparent",
        "\tconst unsigned p = R_PackColor( sum[0], sum[1], sum[2] );\n\treturn transparent ? sum[3] << 13 | p >> 3 : p;\n":
            "\tconst pixel_t p = sum[0] << 11 | sum[1] << 5 | sum[2];\n\treturn transparent ? R_AlphaTexel( p, sum[3] ) : p;\n",
        cut(text, "// With all bits. vid.addmap and vid.modmap have eight", "// Most of the HUD: added to the picture"): "",
        "\tconst unsigned color = R_Color565( tint );\n\tconst unsigned red": "\tconst unsigned color = tint;\n\tconst unsigned red",
        add_row: """			const unsigned c = !transparent ? src : alpha & src >> 13 ? R_AlphaTexelColor( src ) : 0;

			added = (( c >> 5 & 63 ) * green >> 6 ) << 21 | (( c >> 11 ) * red >> 5 ) << 11 | ( c & 31 ) * blue >> 5;
			last = src;
		}
		if( added )
			*dest = R_AddWide( *dest, added );
""",
        "\t\t\t\tsrc = src << 3;\n": "\t\t\t\tsrc = R_AlphaTexelColor( src );\n",
        "\tR_PrepareAdding();\n": "",
        cut(text, "\t\t\tsrc = vid.modmap[", "\t\tif( alpha == 7 )"): "\t\t\tsrc = BLEND_COLOR( src, vid.color );\n",
        cut(text, "\t\tstatic pixel_t lut[1024];\n", "\t\treturn;\n\t}\ngeneric:"): """		const unsigned weight = ALPHA_WEIGHT( alpha );
		const uint32_t added = R_WideColor( src ) * weight + 0x02008010;
		pixel_t        *dst = vid.buffer;

		for( pixel_t *const end = dst + vid.height * vid.rowbytes; dst < end; dst++ )
			*dst = R_NarrowColor(( R_WideColor( *dst ) * ( 32 - weight ) + added ) >> 5 );
""",
        "\tconst pixel_t *blended; // by the upper half of the pixel below\n": "",
        cut(text, "\t\tif( p->add )\n", "\t\telse if( p->alpha < 7 )"): """		if( p->add )
			for( int u = 0; u < p->w; u++ )
				dest[u] = R_AddWide( dest[u], added );
""",
        "\t\t\t\tdest[u] = BLEND_ALPHA( p->alpha, p->src, dest[u] );\n":
            "\t\t\t\tdest[u] = R_NarrowColor(( R_WideColor( dest[u] ) * ( 32 - weight ) + mixed ) >> 5 );\n",
        "\tconst fill_t *p = context;\n": """	const fill_t   *p = context;
	const unsigned weight = ALPHA_WEIGHT( p->alpha );
	const uint32_t added = R_WideColor( p->src ), mixed = added * weight + 0x02008010;
""",
        "w, src, alpha, NULL, vid.rendermode == kRenderTransAdd }": "w, src, alpha, vid.rendermode == kRenderTransAdd }",
        cut(text, "\t\tstatic struct { pixel_t blended[256];", "\t\tconst unsigned drawn = xash_next_piece();"): "",
        "\t\ttables[i].end = xash_next_piece();\n": "",
    })


def exchange_pictures(output):
    """Hand the drawn picture to the display instead of a copy, and draw the next one on the display's free frame.

    Core 1 may still draw the last picture while the game begins the next, so each piece knows its own.
    """
    path = output / "r_edge.c"
    adapt(path, path, {
        "\t(void)context;\n\tfor( ; begin < end; begin++ )\n\t{\n\t\tconst espan_t *span = sky_spans[begin];\n":
            "\tfor( ; begin < end; begin++ )\n\t{\n\t\tconst espan_t *span = sky_spans[begin];\n",
        "pixel_t       *pdest = d_viewbuffer + r_screenwidth * span->v + span->u;\n\t\tint           count":
            "pixel_t       *pdest = (pixel_t *)context + r_screenwidth * span->v + span->u;\n\t\tint           count",
        "\t\tdrawn[turn] = xash_view_end;\n": "\t\tdrawn[turn] = xash_view_end;\n\t\tr_view_covers = RI.vrect.width == vid.width && RI.vrect.height == vid.height;\n",
    })

    path = output / "r_scan.c"
    text = path.read_text(encoding="utf-8")
    for name in ("D_DrawSpans16Job", "D_AlphaSpans16Job", "D_AddSpans16Job", "D_BlendSpans16Job"):
        body = cut(text, f"static void {name}( const span_job_t *job )\n", "\n}\n")
        if body.count("pdest = ( d_viewbuffer\n") != 1:
            raise ValueError(f"Unexpected software renderer source: {name}")
        text = text.replace(body, body.replace("pdest = ( d_viewbuffer\n", "pdest = ( job->viewbuffer\n"))
    path.write_text(text, encoding="utf-8")
    adapt(path, path, {
        "\tshort *depthbuffer;\n": "\tshort *depthbuffer;\n\tpixel_t *viewbuffer;\n",
        ".depthbuffer = d_pzbuffer }": ".depthbuffer = d_pzbuffer, .viewbuffer = d_viewbuffer }",
    })

    path = output / "r_polyse.c"
    adapt(path, path, {
        "\tshort    *depth;\n": "\tshort    *depth;\n\tpixel_t  *picture;\n",
        "\tbatch->depth = d_pzbuffer;\n": "\tbatch->depth = d_pzbuffer;\n\tbatch->picture = d_viewbuffer;\n",
        "const skin_t *skin, short *depth, int from": "const skin_t *skin, short *depth, pixel_t *picture, int from",
        "(pixel_t *)d_viewbuffer + y * r_screenwidth + x0": "picture + y * r_screenwidth + x0",
        "skin], b->depth, from": "skin], b->depth, b->picture, from",
        "&skin, d_pzbuffer, first": "&skin, d_pzbuffer, d_viewbuffer, first",
    })

    path = output / "r_glblit.c"
    adapt(path, path, {
        "static void R_ConvertScreen( pixel_t *buffer )\n{\n": """static void R_ConvertScreen( pixel_t *buffer )
{
	if( r_view_covers && !game_picture.buffer ) // nothing of the next picture is left as it is
	{
		pixel_t *next = xash_exchange_picture( vid.buffer, vid.width, vid.height );

		r_view_covers = false;
		if( next )
		{
			vid.buffer = next;
			return;
		}
	}
""",
    })
    path = output / "r_main.c"
    adapt(path, path, {"pixel_t      *d_viewbuffer;\n": "pixel_t      *d_viewbuffer;\nqboolean     r_view_covers; // the 3D view of this frame covers the picture\n"})
    path = output / "r_local.h"
    adapt(path, path, {"extern pixel_t      *d_viewbuffer;\n": "extern pixel_t      *d_viewbuffer;\nextern qboolean     r_view_covers;\n"})


def walls_in_parts(output):
    """Keep the second core busy while the edges of the walls are scanned.

    A view with more spans than the list held made the game wait for everything drawn so far. The list has twice the room,
    and when the second core has nothing left, the walls found so far go to it before the scan is over.
    """
    path = output / "r_local.h"
    adapt(path, path, {"#define MAXSPANS         6000": "#define MAXSPANS         12000"})
    path = output / "r_scan.c"
    adapt(path, path, {"static span_job_t span_jobs[512]; // a ring": "static span_job_t span_jobs[1024]; // a ring"})
    path = output / "r_edge.c"
    adapt(path, path, {
        "\tspan_p = free_span;\n": "\tspan_p = free_span;\n\n\tespan_t *sent = span_p; // the walls before this one have been queued\n",
        "\t\t\tspan_p = basespan_p;\n\t\t}\n": """			span_p = sent = basespan_p;
		}
		else if( !alphaspans && span_p - sent >= WALL_PART && !sw_drawflat.value && xash_line_short( ))
		{
			D_DrawSurfaces();
			for( surf_t *s = &surfaces[1]; s < surface_p; s++ )
				s->spans = NULL;
			sent = span_p;
		}
""",
        "void R_ScanEdges( void )\n{\n": "#ifndef WALL_PART\n#define WALL_PART ( RI.vrect.height * 4 ) // spans; a wall in two parts is prepared twice\n#endif\nvoid R_ScanEdges( void )\n{\n",
    })


def smaller_skins(output):
    """Give every skin a copy of half and of a quarter the size, for models that are far away.

    A triangle with four texels or more for a pixel reads the smaller copy. It skips the same texels as before, but they lie
    side by side: a line of the PSRAM is read once for many pixels, not once for each. A third more memory for skins.
    """
    path = output / "r_local.h"
    adapt(path, path, {
        "const pixel_t *R_LitSkin( image_t *tex );\n": "const pixel_t *R_LitSkin( image_t *tex );\n"
            "#define R_SKIN_LEVELS( width, height ) ((( width ) | ( height )) & 3 ? 1 : 3 )\n",
    })
    path = output / "r_image.c"
    adapt(path, path, {
        "\ttex->size = colors * sizeof( pixel_t ) + count;\n":
            "\tconst int      levels = R_SKIN_LEVELS( tex->width, tex->height );\n\n"
            "\ttex->size = colors * sizeof( pixel_t ) + count + ( levels > 1 ? count / 4 + count / 16 : 0 );\n",
        "\tif( !averaged )\n\t{\n\t\tmemcpy( pixels, data, count );\n\t\treturn;\n\t}\n":
            "\tif( !averaged )\n\t{\n\t\tmemcpy( pixels, data, count );\n\t\tR_SmallerSkins( pixels, tex->width, tex->height );\n\t\treturn;\n\t}\n",
        "\t\tpixels[i] = found[k].nearest;\n\t}\n": "\t\tpixels[i] = found[k].nearest;\n\t}\n\tR_SmallerSkins( pixels, tex->width, tex->height );\n",
        "// data: bytes, or averaged RGBA pixels\n": """// Behind the skin: every second texel of every second row, and the same of that.
static void R_SmallerSkins( byte *from, int width, int height )
{
	for( int level = 1; level < R_SKIN_LEVELS( width, height ); level++ )
	{
		const int wide = width >> ( level - 1 ), high = height >> ( level - 1 );
		byte      *to = from + wide * high;

		for( int y = 0; y < high; y += 2 )
			for( int x = 0; x < wide; x += 2 )
				*to++ = from[y * wide + x];
		from += wide * high;
	}
}

// data: bytes, or averaged RGBA pixels
""",
    })
    path = output / "r_polyse.c"
    adapt(path, path, {
        "\tconst skin_t skin = { r_affinetridesc.pskin, r_affinetridesc.palette,\n": "\tskin_t       skin = { r_affinetridesc.pskin, r_affinetridesc.palette,\n",
        "\tconst skin_t *last = &batch->skins[batch->skin_count - 1];\n\n\tif( !batch->skin_count || ": """	int level = 0;

	if( skin.palette && R_SKIN_LEVELS( skin.width, skin.height ) > 1 )
	{
		// texels of the triangle for each of its pixels
		const float texels = fabsf((float)( b->s - a->s ) * ( c->t - a->t ) - (float)( c->s - a->s ) * ( b->t - a->t )) * ( 1.0f / 65536.0f / 65536.0f );
		const float pixels = area * ( 1.0f / 256.0f );

		if( texels >= pixels * 4.0f )
		{
			const int count = skin.width * skin.height;

			level = texels >= pixels * 16.0f ? 2 : 1;
			skin.pixels = (const byte *)skin.pixels + count + ( level > 1 ? count / 4 : 0 );
			skin.width >>= level;
			skin.height >>= level;
		}
	}

	static int   used[3]; // the last skin of each level: neighbours can differ in it
	const skin_t *last = &batch->skins[used[level]];

	if( used[level] >= batch->skin_count || """,
        "\t\tbatch->skins[batch->skin_count++] = skin;\n\t}\n": "\t\tused[level] = batch->skin_count;\n\t\tbatch->skins[batch->skin_count++] = skin;\n\t}\n",
        "\tbatch->triangles[i].skin = batch->skin_count - 1;\n": """	batch->triangles[i].skin = used[level];
	if( level )
	{
		for( int k = 0; k < 3; k++ )
			batch->triangles[i].corner[k].s >>= level, batch->triangles[i].corner[k].t >>= level;
	}
""",
    })


def clearer_light(output):
    """Light the world and its models as the OpenGL renderer does without gl_overbright, and make players easier to see.

    The software renderer left out the factor 2^(1/lightgamma), so everything was a quarter darker, and it looked up the
    gamma of a light at three times its value, which bent only the darkest third.
    """
    path = output / "r_local.h"
    adapt(path, path, {
        "const pixel_t *R_LitSkin( image_t *tex );\n": "const pixel_t *R_LitSkin( image_t *tex );\n"
            "#define LIGHT_SCALE 338 // of 256: 2^(1/2.5), GL_BuildLightmaps' lightscale\n",
    })
    path = output / "r_surf.c"
    adapt(path, path, {
        """		if( blocklights[i] < 65280 )
			t = LightToTexGamma( blocklights[i] >> 6 ) << 6;
		else
			t = (int)blocklights[i];
""": """		// the sum of three colors, 256 times
		t = Q_min( Q_min( blocklights[i], 255 * 3 * 256 ) * LIGHT_SCALE >> 8, 255 * 3 * 256 );
		t = LightToTexGamma( t / 192 ) * 192;
""",
    })
    path = output / "r_studio.c"
    adapt(path, path, {
        "\t\tstudio_light_table[i] = LightToTexGamma( i ) / 1023.0f;":
            "\t\tstudio_light_table[i] = LightToTexGamma( Q_min( i * LIGHT_SCALE >> 8, 1023 )) / 1023.0f;",
        "static void pfnStudioDynamicLight( cl_entity_t *ent, alight_t *plight )\n{\n": """// A player in the shadow is a black shape on a picture this small. Give all of them at least so much light, more of it from
// the front than from the back, and the weapon in the hand half of that.
static void R_LightPlayer( const cl_entity_t *ent, alight_t *plight )
{
	int least = xash_player_light * 255 / 100;

	if( ent == tr.viewent )
		least /= 2;
	else if( !ent->player )
		return;
	if( !least )
		return;

	const int total = Q_max( plight->ambientlight + plight->shadelight, least );

	plight->ambientlight = Q_max( plight->ambientlight, Q_min( total * 2 / 5, least ));
	plight->shadelight = total - plight->ambientlight;
}

static void pfnStudioDynamicLight( cl_entity_t *ent, alight_t *plight )
{
""",
        "g_studio.lightspot, g_studio.lightvec ) );\n}": "g_studio.lightspot, g_studio.lightvec ) );\n\tif( ent && plight )\n\t\tR_LightPlayer( ent, plight );\n}",
    })
    path = output / "r_image.c"
    adapt(path, path, {
        "// 32 rows of 256 colors, one for each light, or NULL without memory.\n": """// The team that wears a skin of Counter-Strike: 1 terrorists, 2 counter-terrorists, 0 for all other pictures.
static int R_SkinTeam( const char *name )
{
	static const char *const models[] = { "terror/", "leet/", "arctic/", "guerilla/", "militia/",
		"urban/", "gsg9/", "sas/", "gign/", "spetsnaz/", "vip/" };

	if( Q_strnicmp( name, "#models/player/", 15 ))
		return 0;
	for( uint i = 0; i < ARRAYSIZE( models ); i++ )
	{
		if( !Q_strnicmp( name + 15, models[i], Q_strlen( models[i] )))
			return i < 5 ? 1 : 2;
	}
	return 0;
}

// A part of the team's color, brighter where the skin is brighter.
static pixel_t R_TeamColor( pixel_t color, int team )
{
	static const byte teams[2][3] = {{ 31, 26, 8 }, { 9, 30, 31 }}; // orange and blue, in 5, 6 and 5 bits
	const int r = color >> 11, g = color >> 5 & 63, b = color & 31;
	const int bright = 10 + ( r * 2 + g * 2 + b ) / 7; // of 41

	return ( r * 5 + teams[team - 1][0] * bright * 3 / 41 ) / 8 << 11 |
		( g * 5 + teams[team - 1][1] * bright * 3 / 41 ) / 8 << 5 | ( b * 5 + teams[team - 1][2] * bright * 3 / 41 ) / 8;
}

// 32 rows of 256 colors, one for each light, or NULL without memory.
""",
        "\tstatic int failed;\n\n\tif( tex->lit": """	static int failed, tinted;

	if( tinted != xash_team_colors )
	{
		tinted = xash_team_colors;
		R_DropLitSkins();
	}
	if( tex->lit""",
        "\tfor( int i = 0; i < 32 * 256; i++ )\n\t{\n\t\tconst pixel_t color = tex->palette[i & 255];\n": """	const int team = tinted ? R_SkinTeam( tex->name ) : 0;

	for( int i = 0; i < 32 * 256; i++ )
	{
		pixel_t color = tex->palette[i & 255];

		if( team && color != TRANSPARENT_COLOR )
			color = R_TeamColor( color, team );
""",
    })


def white_quads_as_fills(output):
    """The triangles of 2D pictures have a brightness, no color: the client's own crosshair and the dots of the radar,
    quads of the white texture, came out gray. They are filled rectangles, which have a color and cost less."""
    path = output / "r_image.c"
    adapt(path, path, {
        "\timage = R_UseTexture( texnum );\n\n\tif( vid.rendermode == kRenderNormal )\n":
            "\timage = R_UseTexture( texnum );\n\tr_white_bound = texnum == tr.whiteTexture;\n\n\tif( vid.rendermode == kRenderNormal )\n",
        "void GAME_EXPORT GL_Bind( int tmu, unsigned int texnum )\n":
            "qboolean r_white_bound;\n\nvoid GAME_EXPORT GL_Bind( int tmu, unsigned int texnum )\n",
    })
    path = output / "r_triapi.c"
    adapt(path, path, {
        "void GAME_EXPORT TriBegin( int mode1 )\n{\n": """extern qboolean r_white_bound;	// GL_Bind
static struct { qboolean active; int count; float x0, y0, x1, y1; } white_quad;

void GAME_EXPORT TriBegin( int mode1 )
{
""",
        "static void R_SubmitTriVertex( float x, float y, float z, const finalvert_t *projected )\n{\n":
            """static void R_WhiteQuadVertex( float x, float y )
{
	if( !white_quad.count )
		white_quad.x0 = white_quad.x1 = x, white_quad.y0 = white_quad.y1 = y;
	white_quad.x0 = Q_min( white_quad.x0, x ), white_quad.x1 = Q_max( white_quad.x1, x );
	white_quad.y0 = Q_min( white_quad.y0, y ), white_quad.y1 = Q_max( white_quad.y1, y );
	if( ++white_quad.count < 4 )
		return;
	white_quad.count = 0;
	if( white_quad.x0 < white_quad.x1 && white_quad.y0 < white_quad.y1 )
	{
		const int left = Q_rint( white_quad.x0 ), top = Q_rint( white_quad.y0 );
		const int right = Q_rint( white_quad.x1 ), bottom = Q_rint( white_quad.y1 );

		Draw_Fill( left, top, Q_max( 1, right - left ), Q_max( 1, bottom - top ));
	}
}

static void R_SubmitTriVertex( float x, float y, float z, const finalvert_t *projected )
{
""",
        "\t\ty += vid.offset2d[1];\n": """		y += vid.offset2d[1];
		if( white_quad.active )
		{
			R_WhiteQuadVertex( x, y );
			return;
		}
""",
        "\t// a quad and a convex polygon are fans, a strip of quads is a strip of triangles\n":
            "\twhite_quad.active = vid.is2d && mode1 == TRI_QUADS && r_white_bound;\n\twhite_quad.count = 0;\n"
            "\t// a quad and a convex polygon are fans, a strip of quads is a strip of triangles\n",
    })


def smoke_at_once(source_dir, output):
    """Mix a cloud of smoke with the view once, not once for each of its twenty pictures (ref_soft_smoke.h)."""
    smoke = Path(__file__).with_name("ref_soft_smoke.h")
    (output / smoke.name).write_text(smoke.read_text(encoding="utf-8"), encoding="utf-8")
    adapt(source_dir / "r_sprite.c", output / "r_sprite.c", {
        "\nvoid R_DrawSpriteModel( cl_entity_t *e )\n{": '\n#include <limits.h>\n#include "ref_soft_smoke.h"\n\nvoid R_DrawSpriteModel( cl_entity_t *e )\n{',
        "\t// draw the single non-lerped frame\n": """	const int mode = e->curstate.rendermode;

	if( type == SPR_FWD_PARALLEL && psprite->texFormat == SPR_INDEXALPHA &&
		( mode == kRenderTransAlpha || mode == kRenderTransTexture || mode == kRenderTransAdd ))
	{
		const color24 grey = { color[0] * 255.0f, color[1] * 255.0f, color[2] * 255.0f };

		if( R_AddSmoke( frame, origin, scale, &grey, mode == kRenderTransAdd ))
			return;
	}
	R_FinishSmoke();

	// draw the single non-lerped frame
""",
    })
    path = output / "r_main.c"
    text = path.read_text(encoding="utf-8")
    start = text.index("\t// then draw translucent entities\n")
    end = text.index("\t\tgEngfuncs.pfnDrawTransparentTriangles();", start)
    part = text[start:end]
    for old, new in (("\t\tcase mod_brush:\n", "\t\tcase mod_brush:\n\t\t\tR_FinishSmoke();\n"),
                     ("\t\tcase mod_studio:\n", "\t\tcase mod_studio:\n\t\t\tR_FinishSmoke();\n"),
                     ("\tif( FBitSet( RI.rvp.flags, RF_DRAW_WORLD ))\n", "\tR_FinishSmoke();\n\tif( FBitSet( RI.rvp.flags, RF_DRAW_WORLD ))\n")):
        if part.count(old) != 1:
            raise ValueError(f"Unexpected order of see-through entities: {old!r}")
        part = part.replace(old, new)
    path.write_text(text[:start] + "\textern void R_FinishSmoke( void );\n" + part + text[end:], encoding="utf-8")
    path = output / "r_image.c"
    adapt(path, path, {
        "\tR_FinishTriangles(); // they may use it\n": "\textern void R_FinishSmoke( void );\n\textern const pixel_t *smoke_checked;\n\n\tR_FinishSmoke();\n\tsmoke_checked = NULL;\n\tR_FinishTriangles(); // they may use it\n",
    })


def move_hot_code_to_iram(source, output):
    signatures = {
        "r_scan.c": (
            "static void D_DrawSpans16Job( const span_job_t *job )",
            "void D_DrawZSpans( espan_t *pspan )",
        ),
        "r_polyse.c": ("void R_PolysetFillSpans8( spanpackage_t *pspanpackage )",),
        "r_studio.c": ("static void R_StudioDrawPoints( void )",),
    }
    for filename, functions in signatures.items():
        dest = output / filename
        adapt(dest, dest, {  # wide_span_steps already wrote r_scan.c
            f"{function}\n{{": f'__attribute__((section(".iram1.lakeshark_render"))) {function}\n{{'
            for function in functions
        })


def main():
    cli = ArgumentParser(description=__doc__)
    cli.add_argument("xash", type=Path)
    cli.add_argument("output", type=Path)
    cli.add_argument("--cc", default="riscv32-esp-elf-gcc")
    cli.add_argument("--ar", default="riscv32-esp-elf-ar")
    cli.add_argument("--nm", default="riscv32-esp-elf-nm")
    cli.add_argument("--objcopy", default="riscv32-esp-elf-objcopy")
    cli.add_argument("--private", action="store_true",
                     help="Isolate renderer symbols when linking into the engine")
    cli.add_argument("--compact", action="store_true",
                     help="Use the P4 texture budget for studio models")
    cli.add_argument("--fuse-light-rb", action="store_true",
                     help="Fuse red and blue lookups in compact software shading")
    cli.add_argument("--profile", action="store_true", help="Time major renderer passes on the P4")
    cli.add_argument("--hot-iram", action="store_true", help="Place hot raster routines in internal instruction RAM")
    cli.add_argument("--engine-headers", type=Path, help="Headers defining the engine's client layout")
    cli.add_argument("--low-memory", type=int, default=2, help="XASH_LOW_MEMORY of the engine build")
    cli.add_argument("--paged-edicts", action="store_true", help="Use the host's paged client entity storage")
    args = cli.parse_args()
    if args.paged_edicts and not args.compact:
        cli.error("--paged-edicts requires --compact")
    root = args.xash.resolve()
    output = args.output.resolve()
    output.mkdir(parents=True, exist_ok=True)

    suffix = root / "3rdparty/library_suffix/include"
    header = (suffix / "build.h").read_text(encoding="utf-8")
    anchor = "#if defined _WIN32\n\t#define XASH_WIN32 1"
    if header.count(anchor) != 1:
        raise ValueError("Unexpected library-suffix platform detection")
    header = header.replace(anchor, "#if defined LAKESHARK_ESP32\n\t#define XASH_ESP32 1\n#elif defined _WIN32\n\t#define XASH_WIN32 1")
    (output / "build.h").write_text(header, encoding="utf-8")

    include = [output, suffix, *(root / path for path in (
        "ref/soft", "ref/common", "engine", "engine/common", "engine/common/imagelib",
        "filesystem", "common", "public", "pm_shared",
    ))]
    if args.engine_headers:
        include.insert(1, args.engine_headers.resolve())
    flags = [
        "-march=rv32imafc_zicsr_zifencei", "-mabi=ilp32f", "-msmall-data-limit=0",
        "-DLAKESHARK_ESP32=1", f"-DXASH_LOW_MEMORY={args.low_memory}", "-DREF_DLL=1",
        *("-I" + str(path) for path in include),
    ]
    if args.compact:
        flags += ["-O3", "-fno-math-errno", "-fsingle-precision-constant"]
        flags += ["-I" + str(Path(__file__).resolve().parent / "app/main")]
        if args.profile:
            flags.append("-DLAKESHARK_XASH_DIAGNOSTICS=1")
    else:
        flags.append("-Os")
    objects = []
    if args.compact:
        compact_header = compact_blending(root / "ref/soft", output)
        if args.paged_edicts:
            subprocess.run([
                sys.executable, str(Path(__file__).with_name("compile_client_edicts.py")),
                str(compact_header), str(compact_header),
            ], check=True)
        move_renderer_scratch(root / "ref/soft", output)
        compact_lighting(root / "ref/soft", output, args.fuse_light_rb)
        optimize_vertex_and_clip(root / "ref/soft", output)
        single_precision_rounding(root / "ref/soft", output)
        clip_brush_faces(output)
        skip_hidden_faces(output)
        defer_studio_attributes(output)
        subpixel_triangles(root / "ref/soft", output, compact_header)
        occlude_studio_models(output)
        solid_plants(output)
        occlude_brush_models(output)
        studio_light_table(output)
        parallel_studio_vertices(output)
        forget_decals(root / "ref/soft", output)
        fast_skybox(output)
        keep_view_for_sky(output)
        finish_before_screenshot(output)
        wide_span_steps(root / "ref/soft", output)
        centred_dither(output)
        share_hole_spans(output)
        parallel_world_spans(output)
        depth_while_scanning(output)
        fast_screen_fade(root / "ref/soft", output)
        float_sincos(root, output)
        grow_surface_cache(output)
        cache_entity_lighting(root / "ref/common", output)
        if args.profile:
            profile_renderer(output)
        if args.hot_iram:
            move_hot_code_to_iram(root / "ref/soft", output)
        compact_textures(root / "ref/soft/r_image.c", output / "r_image.c")
        if args.low_memory >= 3:
            textures_on_demand(output)
            resizable_screen(output)
            indexed_skins(output)
            panel_colors(output)
            exchange_pictures(output)
            walls_in_parts(output)
            smaller_skins(output)
            clearer_light(output)
            white_quads_as_fills(output)
            smoke_at_once(root / "ref/soft", output)
        compact_resample = compact_texture_resampling(root / "ref/common/ref_image.c", output / "ref_image.c")
    for directory in (root / "ref/soft", root / "ref/common"):
        sources = sorted(directory.glob("*.c"))
        if not sources:
            raise ValueError(f"No Xash renderer sources in {directory}")
        for source in sources:
            obj = output / (source.stem + ".o")
            overrides = []
            if args.compact and directory.name == "soft":
                overrides = ["-include", str(compact_header)]
                if source.name in {
                    "r_main.c", "r_glblit.c", "r_image.c", "r_edge.c", "r_polyse.c",
                    "r_bsp.c", "r_context.c", "r_triapi.c", "r_studio.c", "r_surf.c", "r_rast.c",
                    "r_scan.c", "r_draw.c", "r_aclip.c", "r_trialias.c", "r_decals.c",
                } or ( source.name == "r_sprite.c" and args.low_memory >= 3 ):
                    source = output / source.name
            elif args.compact and source.name == "ref_image.c":
                source = compact_resample
            elif args.compact and source.name == "ref_light.c":
                source = output / source.name
            subprocess.run([args.cc, *flags, *overrides, "-c", str(source), "-o", str(obj)], check=True)
            objects.append(str(obj))
    archive = output / "libref_soft_rv32.a"
    subprocess.run([args.ar, "rcs", str(archive), *objects], check=True)
    print(f"Compiled {len(objects)} Xash3D software-renderer objects to {archive}")
    if args.private:
        symbols = subprocess.check_output([
            args.nm, "-g", "--defined-only", "--format=posix", str(archive)
        ], text=True)
        definitions = {
            fields[0]
            for line in symbols.splitlines()
            if len(fields := line.split()) >= 3 and len(fields[1]) == 1
        }
        definitions.discard("GetRefAPI")
        mapping = output / "renderer-symbols.txt"
        mapping.write_text(
            "".join(f"{symbol} xash_ref_{symbol}\n" for symbol in sorted(definitions)),
            encoding="ascii",
        )
        subprocess.run([
            args.objcopy, "--redefine-syms", str(mapping),
            "--redefine-sym", "Q_stricmp=strcasecmp",
            "--redefine-sym", "Q_strnicmp=strncasecmp",
            str(archive), str(output / "libref_soft_private.a"),
        ], check=True)


if __name__ == "__main__":
    main()
