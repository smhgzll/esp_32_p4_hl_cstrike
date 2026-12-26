/* Options > Board on the LCD-7B: the settings of input_lcd7b.c, and the PC that provides Steam tickets. */
#include "Framework.h"
#include "PicButton.h"
#include "Slider.h"
#include "SpinControl.h"
#include "Field.h"
#include "StringArrayModel.h"

class CMenuBoard : public CMenuFramework
{
public:
	CMenuBoard() : CMenuFramework( "CMenuBoard" ) { }

private:
	void _Init() override;
	void _VidInit() override;
	void SaveAndPopMenu() override;
	void Cancel();
	void Preview();

	CMenuSlider brightness, volume, playerLight;
	CMenuSpinControl touch, keyboard, overlay, teamColors;
	CMenuField broker;
	float oldBrightness, oldVolume;
};

static const char *const layouts[] = { "us", "tr" };

void CMenuBoard::_VidInit()
{
	brightness.SetCurrentValue( oldBrightness = EngFuncs::GetCvarFloat( "p4_brightness" ));
	volume.SetCurrentValue( oldVolume = EngFuncs::GetCvarFloat( "p4_volume" ));
	touch.SetCurrentValue( bound( 0, EngFuncs::GetCvarFloat( "p4_touch" ), 2 ));
	keyboard.SetCurrentValue( !stricmp( EngFuncs::GetCvarString( "p4_keyboard" ), layouts[1] ) ? 1.0f : 0.0f );
	overlay.SetCurrentValue( bound( 0, EngFuncs::GetCvarFloat( "p4_stats" ), 2 ));
	playerLight.SetCurrentValue( EngFuncs::GetCvarFloat( "p4_playerlight" ));
	teamColors.SetCurrentValue( EngFuncs::GetCvarFloat( "p4_teamcolors" ) != 0.0f );
	broker.SetBuffer( EngFuncs::GetCvarString( "cl_steam_broker_addr" ));
}

void CMenuBoard::Preview()
{
	EngFuncs::CvarSetValue( "p4_brightness", brightness.GetCurrentValue( ));
	EngFuncs::CvarSetValue( "p4_volume", volume.GetCurrentValue( ));
}

void CMenuBoard::Cancel()
{
	EngFuncs::CvarSetValue( "p4_brightness", oldBrightness );
	EngFuncs::CvarSetValue( "p4_volume", oldVolume );
	Hide();
}

void CMenuBoard::SaveAndPopMenu()
{
	Preview();
	EngFuncs::CvarSetValue( "p4_touch", touch.GetCurrentValue( ));
	EngFuncs::CvarSetString( "p4_keyboard", layouts[(int)keyboard.GetCurrentValue()] );
	EngFuncs::CvarSetValue( "p4_stats", overlay.GetCurrentValue( ));
	EngFuncs::CvarSetValue( "p4_playerlight", playerLight.GetCurrentValue( ));
	EngFuncs::CvarSetValue( "p4_teamcolors", teamColors.GetCurrentValue( ));
	EngFuncs::CvarSetString( "cl_steam_broker_addr", broker.GetBuffer( ));
	CMenuFramework::SaveAndPopMenu();
}

void CMenuBoard::_Init()
{
	static const char *touchNames[] = { L( "Off" ), L( "On" ), L( "Automatic" ) };
	static const char *layoutNames[] = { L( "English (US)" ), L( "Turkish Q" ) };
	static const char *overlayNames[] = { L( "Off" ), L( "Frame rate" ), L( "Everything" ) };
	static const char *colorNames[] = { L( "Off" ), L( "Orange, blue" ) };
	static CStringArrayModel colorModel( colorNames, V_ARRAYSIZE( colorNames ));
	static CStringArrayModel touchModel( touchNames, V_ARRAYSIZE( touchNames ));
	static CStringArrayModel layoutModel( layoutNames, V_ARRAYSIZE( layoutNames ));
	static CStringArrayModel overlayModel( overlayNames, V_ARRAYSIZE( overlayNames ));

	AddButton( L( "Done" ), nullptr, PC_DONE, VoidCb( &CMenuBoard::SaveAndPopMenu ));
	AddButton( L( "GameUI_Cancel" ), nullptr, PC_CANCEL, VoidCb( &CMenuBoard::Cancel ));

	brightness.szName = L( "Backlight" );
	brightness.Setup( 5, 100, 5 );
	brightness.onChanged = VoidCb( &CMenuBoard::Preview );
	volume.szName = L( "Speaker" );
	volume.Setup( 0, 100, 5 );
	volume.onChanged = VoidCb( &CMenuBoard::Preview );
	touch.szName = L( "Touch controls" );
	touch.Setup( &touchModel );
	keyboard.szName = L( "Keyboard" );
	keyboard.Setup( &layoutModel );
	overlay.szName = L( "Performance" );
	overlay.Setup( &overlayModel );
	playerLight.szName = L( "Light on players" );
	playerLight.Setup( 0, 100, 5 );
	teamColors.szName = L( "Team colors" );
	teamColors.Setup( &colorModel );
	broker.szName = L( "Steam broker (PC address)" );
	broker.bAllowColorstrings = false;
	broker.iMaxLength = 63;

	CMenuEditable *const items[] = { &brightness, &volume, &touch, &keyboard, &playerLight, &teamColors, &overlay };
	for( int i = 0; i < (int)V_ARRAYSIZE( items ); i++ )
	{
		// two columns, the name above its control
		items[i]->SetRect( 400 + i % 2 * 300, 130 + i / 2 * 110, 260, 32 );
		AddItem( *items[i] );
	}
	broker.SetRect( 400, 130 + 4 * 110, 560, 32 );
	AddItem( broker );
}

ADD_MENU( menu_board, CMenuBoard, UI_Board_Menu );
