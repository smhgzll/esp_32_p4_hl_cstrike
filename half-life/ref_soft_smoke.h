/* Clouds of smoke for the software renderer, included by r_sprite.c.

A smoke grenade is twenty see-through pictures as large as a room. Drawn one after the other, each mixes every pixel of the
view again. Here the pictures are put together first, on a grid with one node for 4x4 pixels: how much of the view is left
(clear) and how much grey comes on top. Then the cloud is mixed with the view once, with values between the nodes.

A node knows two depths, the nearest and the farthest around it, and has a cloud for each: at the edge of a player in the
smoke every pixel takes the one of its own depth. So the cloud hides what it hid before. */

enum { SMOKE_STEP = 4, SMOKE_PUFFS = 64, SMOKE_BANDS = 8, SMOKE_NODES = 1024 / SMOKE_STEP + 2, SMOKE_WHOLE = 1 << 15 };

typedef struct
{
	const pixel_t *pixels; // their alpha is in the upper three bits, the color is the same everywhere
	short      width, height;
	int        left, top, right, bottom; // on the picture, can be far outside
	int        depth;
	int        alpha; // of one of the seven steps of a texel, 0 to 4680 of SMOKE_WHOLE
	int        grey;  // of SMOKE_WHOLE
} puff_t;

typedef struct
{
	short clear[2], grey[2]; // behind which nothing is nearer, and behind which something is
	short depth[2];          // farthest and nearest
} smoke_node_t;

typedef struct
{
	puff_t   puffs[SMOKE_PUFFS];
	int      count;
	int      left, top, right, bottom; // of the view
	unsigned drawn;                    // the pieces before this one draw it
	short    *depth;
	pixel_t  *picture;
	int      depth_width, picture_width;
} cloud_t;

static cloud_t clouds[2], *cloud = clouds;

static void R_SmokeNodes( const cloud_t *c, smoke_node_t *nodes, int first, int last, int y )
{
	const int   low = Q_min( y, c->bottom - 1 );
	const short *middle = c->depth + low * c->depth_width;
	const short *above = c->depth + Q_max( low - SMOKE_STEP / 2, c->top ) * c->depth_width;
	const short *below = c->depth + Q_min( low + SMOKE_STEP / 2, c->bottom - 1 ) * c->depth_width;

	for( int i = first; i <= last; i++ )
	{
		const int   x = Q_min( i * SMOKE_STEP, c->right - 1 );
		const int   before = Q_max( x - SMOKE_STEP / 2, c->left ), behind = Q_min( x + SMOKE_STEP / 2, c->right - 1 );
		const short around[4] = { above[before], above[behind], below[before], below[behind] };
		short       far = middle[x], near = middle[x];

		for( int k = 0; k < 4; k++ )
		{
			far = Q_min( far, around[k] );
			near = Q_max( near, around[k] );
		}
		nodes[i].depth[0] = far;
		nodes[i].depth[1] = near - far > far >> 4 ? near : far; // else it is one surface
		nodes[i].clear[0] = nodes[i].clear[1] = SMOKE_WHOLE - 1;
		nodes[i].grey[0] = nodes[i].grey[1] = 0;
	}

	for( const puff_t *puff = c->puffs; puff < c->puffs + c->count; puff++ )
	{
		if( y < puff->top || y >= puff->bottom )
			continue;

		const pixel_t *row = puff->pixels + ( y - puff->top ) * puff->height / ( puff->bottom - puff->top ) * puff->width;
		const int  step = ( puff->width << 16 ) / ( puff->right - puff->left );
		const int  from = Q_max( first, puff->left > 0 ? ( puff->left + SMOKE_STEP - 1 ) / SMOKE_STEP : 0 );
		const int  to = Q_min( last, ( puff->right - 1 ) / SMOKE_STEP );
		int        s = step * ( from * SMOKE_STEP - puff->left );

		for( int i = from; i <= to; i++, s += step * SMOKE_STEP )
		{
			const int alpha = ( row[s >> 16] >> 13 ) * puff->alpha; // of SMOKE_WHOLE

			if( !alpha || puff->depth < nodes[i].depth[0] )
				continue;
			nodes[i].clear[0] -= nodes[i].clear[0] * alpha >> 15;
			nodes[i].grey[0] += ( puff->grey - nodes[i].grey[0] ) * alpha >> 15;
			if( puff->depth < nodes[i].depth[1] || nodes[i].depth[0] == nodes[i].depth[1] )
				continue;
			nodes[i].clear[1] -= nodes[i].clear[1] * alpha >> 15;
			nodes[i].grey[1] += ( puff->grey - nodes[i].grey[1] ) * alpha >> 15;
		}
	}

	for( int i = first; i <= last; i++ )
		if( nodes[i].depth[0] == nodes[i].depth[1] )
		{
			nodes[i].clear[1] = nodes[i].clear[0];
			nodes[i].grey[1] = nodes[i].grey[0];
		}
}

static inline pixel_t R_MixSmoke( pixel_t color, int clear, int grey, int dither )
{
	const unsigned part = ( clear + dither ) >> 10; // of 32

	grey = Q_min( grey, SMOKE_WHOLE - (int)( part << 10 ));

	const unsigned rb = (( color & 0xF81F ) * part + (( grey * 1023u >> 15 ) << 11 | grey * 1023u >> 15 )) >> 5 & 0xF81F;
	const unsigned g = (( color & 0x07E0 ) * part + (( grey * 2047u >> 15 ) << 5 )) >> 5 & 0x07E0;

	return rb | g;
}

static void R_DrawSmokeBand( void *context, int begin, int end )
{
	static smoke_node_t rows[SMOKE_BANDS][2][SMOKE_NODES]; // two bands with one number are never drawn at the same time
	static const short  dithers[4][4] = {{ 0, 512, 128, 640 }, { 768, 256, 896, 384 }, { 192, 704, 64, 576 }, { 960, 448, 832, 320 }};
	const cloud_t       *c = context;
	const int           first = c->left / SMOKE_STEP, last = ( c->right + SMOKE_STEP - 1 ) / SMOKE_STEP;
	const int           top = c->top / SMOKE_STEP, lines = ( c->bottom + SMOKE_STEP - 1 ) / SMOKE_STEP - top;

	for( int band = begin; band < end; band++ )
	{
		const int    from = top + lines * band / SMOKE_BANDS, to = top + lines * ( band + 1 ) / SMOKE_BANDS;
		smoke_node_t *upper = rows[band][0], *lower = rows[band][1];

		if( from >= to )
			continue;
		R_SmokeNodes( c, upper, first, last, from * SMOKE_STEP );
		for( int line = from; line < to; line++ )
		{
			R_SmokeNodes( c, lower, first, last, ( line + 1 ) * SMOKE_STEP );
			for( int i = first; i < last; i++ )
			{
				const smoke_node_t *a = upper + i, *b = lower + i;

				if(( a[0].clear[0] & a[1].clear[0] & b[0].clear[0] & b[1].clear[0] ) == SMOKE_WHOLE - 1 )
					continue; // no smoke here

				const int     far = Q_min( Q_min( a[0].depth[0], a[1].depth[0] ), Q_min( b[0].depth[0], b[1].depth[0] ));
				const int     near = Q_max( Q_max( a[0].depth[1], a[1].depth[1] ), Q_max( b[0].depth[1], b[1].depth[1] ));
				const int     between = near - far > far >> 4 ? ( near + far ) >> 1 : SHRT_MAX; // else it is one surface
				const int     x0 = Q_max( i * SMOKE_STEP, c->left ), x1 = Q_min(( i + 1 ) * SMOKE_STEP, c->right );
				const int     y1 = Q_min(( line + 1 ) * SMOKE_STEP, c->bottom );

				for( int y = Q_max( line * SMOKE_STEP, c->top ); y < y1; y++ )
				{
					const int   down = y - line * SMOKE_STEP;
					const short *depth = c->depth + y * c->depth_width;
					pixel_t     *picture = c->picture + y * c->picture_width;
					int         clear[2], grey[2], clear_step[2], grey_step[2];

					for( int k = 0; k < ( between == SHRT_MAX ? 1 : 2 ); k++ )
					{
						const int right_clear = a[1].clear[k] + ( b[1].clear[k] - a[1].clear[k] ) * down / SMOKE_STEP;
						const int right_grey = a[1].grey[k] + ( b[1].grey[k] - a[1].grey[k] ) * down / SMOKE_STEP;

						clear[k] = a[0].clear[k] + ( b[0].clear[k] - a[0].clear[k] ) * down / SMOKE_STEP;
						grey[k] = a[0].grey[k] + ( b[0].grey[k] - a[0].grey[k] ) * down / SMOKE_STEP;
						clear_step[k] = ( right_clear - clear[k] ) / SMOKE_STEP;
						grey_step[k] = ( right_grey - grey[k] ) / SMOKE_STEP;
						clear[k] += clear_step[k] * ( x0 - i * SMOKE_STEP );
						grey[k] += grey_step[k] * ( x0 - i * SMOKE_STEP );
					}
					for( int x = x0; x < x1; x++ )
					{
						const int k = depth[x] > between;

						picture[x] = R_MixSmoke( picture[x], clear[k], grey[k], dithers[y & 3][x & 3] );
						clear[0] += clear_step[0];
						grey[0] += grey_step[0];
						if( between != SHRT_MAX )
							clear[1] += clear_step[1], grey[1] += grey_step[1];
					}
				}
			}

			smoke_node_t *const swap = upper;
			upper = lower;
			lower = swap;
		}
	}
}

void R_FinishTriangles( void );

// What is drawn next lies over the smoke collected so far.
void R_FinishSmoke( void )
{
	if( !cloud->count )
		return;

	R_FinishTriangles();
	cloud->depth = d_pzbuffer;
	cloud->depth_width = d_zwidth;
	cloud->picture = d_viewbuffer;
	cloud->picture_width = r_screenwidth;

	const unsigned after = xash_next_piece();

	for( int band = 0; band < SMOKE_BANDS; band++ )
		xash_later_view( R_DrawSmokeBand, cloud, band, band + 1, after );
	cloud->drawn = xash_next_piece();

	cloud = cloud == clouds ? clouds + 1 : clouds;
	xash_wait_pieces( cloud->drawn );
	cloud->count = 0;
}

// The last picture that was looked at. GL_ReleaseUploadedPixels forgets it.
const pixel_t *smoke_checked;
static float  smoke_grey; // negative: no smoke

static void R_CheckSmoke( const image_t *image )
{
	int least = 15, most = 0;

	smoke_checked = image->alpha_pixels;
	smoke_grey = -1.0f;
	for( int i = 0; i < image->width * image->height; i++ )
	{
		const int texel = image->alpha_pixels[i], red = texel >> 9 & 15, green = texel >> 5 & 15, blue = texel & 15;

		if( !( texel >> 13 ))
			continue;
		least = Q_min( least, Q_min( red, Q_min( green, blue )));
		most = Q_max( most, Q_max( red, Q_max( green, blue )));
	}
	if( most - least <= 1 && most > 0 )
		smoke_grey = ( least + most ) / 30.0f;
}

// Takes a sprite if it is a large puff of grey smoke that faces the view. Then it is not drawn by itself.
static qboolean R_AddSmoke( const mspriteframe_t *frame, const vec3_t org, float scale, const color24 *tint, qboolean added )
{
	const int least = Q_min( Q_min( tint->r, tint->g ), tint->b ), most = Q_max( Q_max( tint->r, tint->g ), tint->b );

	if( most - least > 24 || vid.is2d || vid.width > ( SMOKE_NODES - 2 ) * SMOKE_STEP )
		return false;

	const image_t *image = R_UseTexture( frame->gl_texturenum );

	if( image->palette || !image->alpha_pixels )
		return false;
	if( smoke_checked != image->alpha_pixels )
		R_CheckSmoke( image );
	if( smoke_grey < 0 )
		return false;

	vec3_t      point;
	finalvert_t corner[2];

	VectorMA( org, frame->up * scale, RI.vup, point );
	VectorMA( point, frame->left * scale, RI.vright, point );
	R_SetupFinalVert( &corner[0], point[0], point[1], point[2], 0, 0, 0 );
	VectorMA( org, frame->down * scale, RI.vup, point );
	VectorMA( point, frame->right * scale, RI.vright, point );
	R_SetupFinalVert( &corner[1], point[0], point[1], point[2], 0, 0, 0 );

	if(( corner[0].flags | corner[1].flags ) & ALIAS_Z_CLIP )
		return true; // behind the eye
	// Small ones cost little. But a small one between large ones must not end the cloud.
	const int width = corner[1].u - corner[0].u, height = corner[1].v - corner[0].v;

	if( Q_min( width, height ) < ( cloud->count ? 2 : SMOKE_STEP * 4 ))
		return false;
	if( corner[0].flags & corner[1].flags )
		return true; // outside the view

	if( cloud->count == SMOKE_PUFFS )
		R_FinishSmoke();
	if( !cloud->count )
	{
		cloud->left = RI.aliasvrectright;
		cloud->top = RI.aliasvrectbottom;
		cloud->right = RI.aliasvrect.x;
		cloud->bottom = RI.aliasvrect.y;
	}

	const float grey = ( least + most ) * ( 0.5f / 256.0f ) * smoke_grey;
	puff_t      *puff = &cloud->puffs[cloud->count++];

	puff->pixels = image->alpha_pixels;
	puff->width = image->width;
	puff->height = image->height;
	puff->left = corner[0].u;
	puff->top = corner[0].v;
	puff->right = corner[1].u;
	puff->bottom = corner[1].v;
	puff->depth = corner[0].zi >> 16;
	puff->alpha = 4680 * tr.blend * ( added ? grey : 1.0f );
	puff->grey = ( added ? 0.996f : grey ) * SMOKE_WHOLE;
	cloud->left = Q_min( cloud->left, Q_max( puff->left, RI.aliasvrect.x ));
	cloud->top = Q_min( cloud->top, Q_max( puff->top, RI.aliasvrect.y ));
	cloud->right = Q_max( cloud->right, Q_min( puff->right, RI.aliasvrectright ));
	cloud->bottom = Q_max( cloud->bottom, Q_min( puff->bottom, RI.aliasvrectbottom ));
	return true;
}
