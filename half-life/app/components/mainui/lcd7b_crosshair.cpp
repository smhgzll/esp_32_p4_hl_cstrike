/* Options > Crosshair for Counter-Strike: the settings of the client's two crosshairs (cl_dll/ammo.cpp), with a
   preview in the size that the game has on the panel. */
#include "Framework.h"
#include "PicButton.h"
#include "CheckBox.h"
#include "Slider.h"
#include "SpinControl.h"
#include "StringArrayModel.h"

extern "C" int xash_game_picture_height( void );

enum { STYLE_ORIGINAL, STYLE_CROSS, STYLE_CROSS_DOT, STYLE_T, STYLE_T_DOT, STYLE_DOT };

static const struct { const char *name; int r, g, b; } colors[] =
{
	{ "Green", 50, 250, 50 }, { "Yellow", 250, 250, 50 }, { "Light blue", 50, 250, 250 }, { "Blue", 60, 110, 250 },
	{ "Red", 250, 50, 50 }, { "Orange", 250, 150, 30 }, { "Pink", 250, 70, 250 }, { "White", 250, 250, 250 },
};

class CMenuCrosshair : public CMenuFramework
{
public:
	CMenuCrosshair() : CMenuFramework( "CMenuCrosshair" ) { }

private:
	void _Init() override;
	void _VidInit() override;
	void SaveAndPopMenu() override;
	void StyleChanged();

	class CPreview : public CMenuBaseItem
	{
	public:
		void Draw() override;
	private:
		void Crosshair( int height );
		void Part( int x0, int y0, int x1, int y1 );
		int middle;	// of the wall
		int pixel;	// pixels of the menu for one of the game
	} preview;

	CMenuSpinControl style, color;
	CMenuSlider length, thickness, gap;
	CMenuCheckBox outline, dynamic;
	bool colorKnown;	// false: a colour from the console, which stays unless another is chosen
};

static CMenuCrosshair *page;

/* Coordinates in pixels of the game, from the middle of the crosshair. */
void CMenuCrosshair::CPreview::Part( int x0, int y0, int x1, int y1 )
{
	if( x0 >= x1 || y0 >= y1 )
		return;

	const int x = middle, y = m_scPos.y + m_scSize.h / 2;
	const auto &c = colors[(int)page->color.GetCurrentValue()];

	if( page->style.GetCurrentValue() != STYLE_ORIGINAL && page->outline.bChecked )
		UI_FillRect( x + ( x0 - 1 ) * pixel, y + ( y0 - 1 ) * pixel, ( x1 - x0 + 2 ) * pixel, ( y1 - y0 + 2 ) * pixel, 0xFF000000 );
	UI_FillRect( x + x0 * pixel, y + y0 * pixel, ( x1 - x0 ) * pixel, ( y1 - y0 ) * pixel, PackRGB( c.r, c.g, c.b ));
}

void CMenuCrosshair::CPreview::Draw()
{
	const int height = xash_game_picture_height(), half = m_scSize.w / 2;

	pixel = Q_max( 1, (int)rint( (float)ScreenHeight / height ));

	// a dark and a bright wall
	UI_FillRect( m_scPos.x, m_scPos.y, half, m_scSize.h, 0xFF2C2A28 );
	UI_FillRect( m_scPos.x + half, m_scPos.y, m_scSize.w - half, m_scSize.h, 0xFFB4A078 );
	UI_DrawRectangleExt( m_scPos.x, m_scPos.y, m_scSize.w, m_scSize.h, uiInputFgColor, 1 );
	middle = m_scPos.x + half / 2;
	Crosshair( height );
	middle += half;
	Crosshair( height );
}

void CMenuCrosshair::CPreview::Crosshair( int height )
{
	const int shown = (int)page->style.GetCurrentValue();

	if( shown == STYLE_ORIGINAL )
	{
		// as CHudAmmo::DrawCrosshair for a rifle, with the size "auto"
		const int width = height * 5 / 3, base = width > 640 ? 800 : 400;
		const int distance = width * 4 / base, line = width * 5 / base;

		Part( -distance - line + 1, 0, -distance + 1, 1 );
		Part( distance, 0, distance + line, 1 );
		Part( 0, -distance - line + 1, 1, -distance + 1 );
		Part( 0, distance, 1, distance + line );
		return;
	}

	const float scale = height / 480.0f;
	const int thick = Q_max( 1, (int)rint( page->thickness.GetCurrentValue() * scale ));
	const int line = shown == STYLE_DOT ? 0 : (int)rint( page->length.GetCurrentValue() * scale );
	const int hole = (int)rint(( 4 + page->gap.GetCurrentValue( )) * scale );
	const int start = -( thick / 2 ), end = start + thick, from = start - hole, to = end + hole;

	if( shown == STYLE_CROSS_DOT || shown == STYLE_T_DOT || shown == STYLE_DOT )
		Part( start, start, end, end );
	if( shown != STYLE_T && shown != STYLE_T_DOT )
		Part( start, from - line, end, from );
	Part( start, to, end, to + line );
	Part( from - line, start, from, end );
	Part( to, start, to + line, end );
}

void CMenuCrosshair::StyleChanged()
{
	const int shown = (int)style.GetCurrentValue();

	length.SetVisibility( shown != STYLE_ORIGINAL && shown != STYLE_DOT );
	gap.SetVisibility( shown != STYLE_ORIGINAL && shown != STYLE_DOT );
	thickness.SetVisibility( shown != STYLE_ORIGINAL );
	outline.SetVisibility( shown != STYLE_ORIGINAL );
}

void CMenuCrosshair::_VidInit()
{
	const bool own = EngFuncs::GetCvarFloat( "xhair_enable" ) != 0.0f;
	const bool dot = EngFuncs::GetCvarFloat( "xhair_dot" ) != 0.0f, t = EngFuncs::GetCvarFloat( "xhair_t" ) != 0.0f;
	const float size = EngFuncs::GetCvarFloat( "xhair_size" ), thick = EngFuncs::GetCvarFloat( "xhair_thick" );
	int r = 0, g = 0, b = 0, known = -1;

	style.SetCurrentValue( !own ? STYLE_ORIGINAL : dot && size < 1 ? STYLE_DOT : t ? ( dot ? STYLE_T_DOT : STYLE_T ) :
		dot ? STYLE_CROSS_DOT : STYLE_CROSS );
	// The client's own first values, 4 and 0, are two pixels on a small picture.
	length.SetCurrentValue( size < 1 || ( !own && size == 4 ) ? 10 : size );
	thickness.SetCurrentValue( thick < 1 ? 2 : thick );
	gap.SetCurrentValue( EngFuncs::GetCvarFloat( "xhair_gap" ));
	outline.bChecked = EngFuncs::GetCvarFloat( "xhair_pad" ) != 0.0f;
	dynamic.bChecked = own ? EngFuncs::GetCvarFloat( "xhair_dynamic_scale" ) != 0.0f : EngFuncs::GetCvarFloat( "cl_dynamiccrosshair" ) != 0.0f;

	sscanf( EngFuncs::GetCvarString( own ? "xhair_color" : "cl_crosshair_color" ), "%d %d %d", &r, &g, &b );
	for( int i = 0; i < (int)V_ARRAYSIZE( colors ); i++ )
		if( colors[i].r == r && colors[i].g == g && colors[i].b == b )
			known = i;
	colorKnown = known >= 0;
	color.SetCurrentValue( Q_max( 0, known ));
	StyleChanged();
}

void CMenuCrosshair::SaveAndPopMenu()
{
	const int shown = (int)style.GetCurrentValue();
	const float open = dynamic.bChecked ? 1.0f : 0.0f;

	EngFuncs::CvarSetValue( "xhair_enable", shown != STYLE_ORIGINAL );
	EngFuncs::CvarSetValue( "cl_dynamiccrosshair", open );
	EngFuncs::CvarSetValue( "xhair_dynamic_move", open );
	EngFuncs::CvarSetValue( "xhair_dynamic_scale", open );
	if( shown != STYLE_ORIGINAL )
	{
		EngFuncs::CvarSetValue( "xhair_dot", shown == STYLE_CROSS_DOT || shown == STYLE_T_DOT || shown == STYLE_DOT );
		EngFuncs::CvarSetValue( "xhair_t", shown == STYLE_T || shown == STYLE_T_DOT );
		EngFuncs::CvarSetValue( "xhair_size", shown == STYLE_DOT ? 0 : length.GetCurrentValue( ));
		EngFuncs::CvarSetValue( "xhair_thick", thickness.GetCurrentValue( ));
		EngFuncs::CvarSetValue( "xhair_gap", gap.GetCurrentValue( ));
		EngFuncs::CvarSetValue( "xhair_pad", outline.bChecked );
	}
	if( colorKnown )
	{
		const auto &c = colors[(int)color.GetCurrentValue()];
		char text[32];

		snprintf( text, sizeof( text ), "%d %d %d", c.r, c.g, c.b );
		EngFuncs::CvarSetString( "cl_crosshair_color", text );
		snprintf( text, sizeof( text ), "%d %d %d 255", c.r, c.g, c.b );
		EngFuncs::CvarSetString( "xhair_color", text );
	}
	CMenuFramework::SaveAndPopMenu();
}

void CMenuCrosshair::_Init()
{
	static const char *styleNames[] = { L( "Original" ), L( "Cross" ), L( "Cross, dot" ), L( "T" ), L( "T, dot" ), L( "Dot" ) };
	static const char *colorNames[V_ARRAYSIZE( colors )];
	static CStringArrayModel styleModel( styleNames, V_ARRAYSIZE( styleNames ));
	static CStringArrayModel colorModel( colorNames, V_ARRAYSIZE( colorNames ));

	page = this;
	for( int i = 0; i < (int)V_ARRAYSIZE( colors ); i++ )
		colorNames[i] = L( colors[i].name );

	AddButton( L( "Done" ), nullptr, PC_DONE, VoidCb( &CMenuCrosshair::SaveAndPopMenu ));
	AddButton( L( "GameUI_Cancel" ), nullptr, PC_CANCEL, VoidCb( &CMenuCrosshair::Hide ));

	style.szName = L( "Style" );
	style.Setup( &styleModel );
	style.onChanged = VoidCb( &CMenuCrosshair::StyleChanged );
	color.szName = L( "Color" );
	color.Setup( &colorModel );
	SET_EVENT_MULTI( color.onChanged, { page->colorKnown = true; } );
	length.szName = L( "Length" );
	length.Setup( 1, 40, 1 );
	thickness.szName = L( "Thickness" );
	thickness.Setup( 1, 12, 1 );
	gap.szName = L( "Gap" );
	gap.Setup( -4, 20, 1 );
	outline.szName = L( "Black outline" );
	dynamic.szName = L( "Opens when you move and shoot" );

	preview.iFlags = QMF_INACTIVE;
	preview.SetRect( 690, 130, 270, 270 );

	CMenuEditable *const items[] = { &style, &color, &thickness, &length, &gap };
	for( int i = 0; i < (int)V_ARRAYSIZE( items ); i++ )
	{
		// the name stands above its control
		items[i]->SetRect( 400, 130 + i * 96, 250, 32 );
		AddItem( *items[i] );
	}
	outline.SetCoord( 400, 590 );
	dynamic.SetCoord( 400, 650 );
	AddItem( outline );
	AddItem( dynamic );
	AddItem( preview );
}

ADD_MENU( menu_crosshair, CMenuCrosshair, UI_Crosshair_Menu );
