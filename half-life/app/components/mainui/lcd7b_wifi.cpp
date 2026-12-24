/* Options > Wi-Fi on the LCD-7B: networks in range, joining one, leaving it. */
#include "Framework.h"
#include "PicButton.h"
#include "Action.h"
#include "Table.h"
#include "Field.h"
#include "YesNoMessageBox.h"
extern "C" {
#include "wifi_link.h"
}

class CMenuWiFi;

class CMenuNetworksModel : public CMenuBaseModel
{
public:
	CMenuNetworksModel( CMenuWiFi *page ) : page( page ), count( 0 ), scanning( false ) { }

	void Update() override
	{
		const int found = wifi_link_scan_results( list, V_ARRAYSIZE( list ));
		scanning = found < 0;
		if( !scanning )
			count = found;
	}
	int GetColumns() const override { return 3; }
	int GetRows() const override { return count; }
	const char *GetCellText( int line, int column ) override
	{
		if( column == 0 )
			return list[line].ssid;
		if( column == 1 )
			return list[line].secured ? "" : L( "open" );
		// -50 dBm and better is as good as it gets, -90 is the end
		snprintf( signal, sizeof( signal ), "%d%%", bound( 0, ( list[line].rssi + 90 ) * 100 / 40, 100 ));
		return signal;
	}
	unsigned int GetAlignmentForColumn( int column ) const override { return column == 2 ? QM_RIGHT : QM_LEFT; }
	void OnActivateEntry( int line ) override;

	wifi_link_network list[24];
	CMenuWiFi *page;
	int count;
	bool scanning;
	char signal[8];
};

class CMenuWiFi : public CMenuFramework
{
public:
	CMenuWiFi() : CMenuFramework( "CMenuWiFi" ), model( this ), nextCheck( 0 ) { }

	void Show() override
	{
		CMenuFramework::Show();
		Scan();
	}
	void Draw() override;
	void Connect();

private:
	void _Init() override;
	void Scan() { wifi_link_scan(); nextCheck = 0; }
	void Forget() { wifi_link_leave( true ); nextCheck = 0; }
	void Join();

	CMenuAction status;
	CMenuTable networks;
	CMenuNetworksModel model;
	CMenuYesNoMessageBox askPassword;
	CMenuField password;
	int nextCheck; // uiStatic.realTime
	char statusText[160], prompt[96], chosen[33];
};

void CMenuNetworksModel::OnActivateEntry( int line )
{
	page->Connect();
}

void CMenuWiFi::Connect()
{
	const int line = networks.GetCurrentIndex();
	if( line < 0 || line >= model.GetRows( ))
		return;

	// the list is sorted anew by every scan, so remember the name
	Q_strncpy( chosen, model.list[line].ssid, sizeof( chosen ));
	password.Clear();
	if( !model.list[line].secured )
	{
		Join();
		return;
	}
	snprintf( prompt, sizeof( prompt ), L( "Password for %s" ), chosen );
	askPassword.SetMessage( prompt );
	askPassword.Show();
	askPassword.SetCursorToItem( password ); // type at once, Enter joins
}

void CMenuWiFi::Join()
{
	wifi_link_join( chosen, password.GetBuffer(), true );
	password.Clear();
	nextCheck = 0;
}

void CMenuWiFi::Draw()
{
	if( uiStatic.realTime >= nextCheck )
	{
		nextCheck = uiStatic.realTime + 500;

		wifi_link_status now;
		wifi_link_get( &now );
		model.Update();

		if( now.state == WIFI_LINK_CONNECTED )
			snprintf( statusText, sizeof( statusText ), "%s: %s", now.ssid, now.address );
		else if( now.state == WIFI_LINK_NO_CHIP )
			snprintf( statusText, sizeof( statusText ), "%s", L( "The Wi-Fi chip does not answer" ));
		else if( now.ssid[0] ) // 15, 202, 204: the handshake failed, nearly always the password
			snprintf( statusText, sizeof( statusText ), "%s: %s", now.ssid,
				now.reason == 15 || now.reason == 202 || now.reason == 204 ? L( "wrong password?" ) :
				now.reason == 201 ? L( "not in range" ) : wifi_link_state_name( now.state ));
		else
			snprintf( statusText, sizeof( statusText ), "%s", model.scanning ? L( "Searching for networks..." ) : L( "Not connected" ));
	}
	CMenuFramework::Draw();
}

void CMenuWiFi::_Init()
{
	AddButton( L( "Connect" ), nullptr, static_cast<EDefaultBtns>( -1 ), VoidCb( &CMenuWiFi::Connect ));
	AddButton( L( "Search" ), nullptr, static_cast<EDefaultBtns>( -1 ), VoidCb( &CMenuWiFi::Scan ));
	AddButton( L( "Forget" ), nullptr, static_cast<EDefaultBtns>( -1 ), VoidCb( &CMenuWiFi::Forget ));
	AddButton( L( "Done" ), nullptr, PC_DONE, VoidCb( &CMenuWiFi::Hide ));

	status.iFlags = QMF_INACTIVE | QMF_DROPSHADOW;
	status.colorBase = uiColorHelp;
	status.szName = statusText;
	status.SetRect( 72, 120, 900, 60 );
	AddItem( status );

	networks.SetRect( 360, 230, -20, 465 );
	networks.SetupColumn( 0, L( "Network" ), 0.6f );
	networks.SetupColumn( 1, "", 0.2f );
	networks.SetupColumn( 2, L( "Signal" ), 0.2f );
	networks.SetModel( &model );
	AddItem( networks );

	password.bAllowColorstrings = false;
	password.iMaxLength = 63;
	password.SetRect( 60, 150, 520, 32 );
	askPassword.onPositive = VoidCb( &CMenuWiFi::Join );
	askPassword.Link( this );
	askPassword.Init();
	askPassword.AddItem( password );
}

ADD_MENU( menu_wifi, CMenuWiFi, UI_WiFi_Menu );
