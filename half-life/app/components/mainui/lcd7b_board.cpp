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

	CMenuSlider brightness, volume;
	CMenuSpinControl touch, keyboard, overlay;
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
	EngFuncs::CvarSetString( "cl_steam_broker_addr", broker.GetBuffer( ));
	CMenuFramework::SaveAndPopMenu();
}

void CMenuBoard::_Init()
{
	static const char *touchNames[] = { L( "Off" ), L( "On" ), L( "Automatic" ) };
	static const char *layoutNames[] = { L( "English (US)" ), L( "Turkish Q" ) };
	static const char *overlayNames[] = { L( "Off" ), L( "Frame rate" ), L( "Everything" ) };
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
	broker.szName = L( "Steam broker (PC address)" );
	broker.bAllowColorstrings = false;
	broker.iMaxLength = 63;

	CMenuEditable *const items[] = { &brightness, &volume, &touch, &keyboard, &overlay, &broker };
	for( int i = 0; i < (int)V_ARRAYSIZE( items ); i++ )
	{
		// the name stands above its control
		items[i]->SetRect( 400, 130 + i * 106, i < 2 ? 340 : 560, 32 );
		AddItem( *items[i] );
	}
}

ADD_MENU( menu_board, CMenuBoard, UI_Board_Menu );
