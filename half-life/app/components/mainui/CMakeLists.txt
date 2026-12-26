if("$ENV{LAKESHARK_XASH_MAINUI}" STREQUAL "OFF")
    idf_component_register()
    return()
endif()
set(menu "$ENV{LAKESHARK_XASH}/3rdparty/mainui")
if(NOT EXISTS "${menu}/miniutl/utlbuffer.cpp")
    message(FATAL_ERROR "Initialize the Xash checkout with git submodule update --init --recursive 3rdparty/mainui")
endif()
file(GLOB sources "${menu}/*.cpp" "${menu}/miniutl/*.cpp"
    "${menu}/font/*.cpp" "${menu}/controls/*.cpp" "${menu}/model/*.cpp"
    "${menu}/menus/*.cpp" "${menu}/menus/dynamic/*.cpp")
if(NOT CMAKE_SCRIPT_MODE_FILE)
    macro(menu_adapt path before after)
        set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${menu}/${path}")
        get_filename_component(name "${path}" NAME)
        set(output "${CMAKE_CURRENT_BINARY_DIR}/${name}")
        if(output IN_LIST sources)
            file(READ "${output}" original)
        else()
            file(READ "${menu}/${path}" original)
        endif()
        string(REPLACE "${before}" "${after}" adapted "${original}")
        if(adapted STREQUAL original)
            message(FATAL_ERROR "Cannot adapt pinned MainUI source ${path}")
        endif()
        if("${path}" STREQUAL "controls/BackgroundBitmap.cpp")
            string(REPLACE "if( FBitSet( gMenu.m_gameinfo.flags, GFL_HD_BACKGROUND ))"
                "if( !uiStatic.lowmemory && FBitSet( gMenu.m_gameinfo.flags, GFL_HD_BACKGROUND ))" adapted "${adapted}")
        endif()
        file(WRITE "${output}" "${adapted}")
        list(REMOVE_ITEM sources "${menu}/${path}" "${output}")
        list(APPEND sources "${output}")
    endmacro()
    menu_adapt("menus/Multiplayer.cpp" "AddButton( L( \"LAN game\" )"
        "AddButton( \"Practice Deathmatch\", \"Start a local deathmatch practice game\", static_cast<EDefaultBtns>( -1 ), CEventCallback( 0, \"ls_deathmatch\" ), QMF_NOTIFY );\n\tAddButton( L( \"LAN game\" )")
    menu_adapt("font/BaseFontBackend.cpp" "GetCharABCWidths( ch.ch, ch.a, ch.b, ch.c );"
        "int a, b, c; GetCharABCWidths( ch.ch, a, b, c ); ch.a = a; ch.b = b; ch.c = c;")
    menu_adapt("controls/BackgroundBitmap.cpp" "if( uiStatic.lowmemory )\n\t\treturn;"
        "if( uiStatic.lowmemory )\n\t{\n\t\ts_bGameHasSteamBackground = LoadSteamBackground( true );\n\t\tUpdatePreference();\n\t\treturn;\n\t}")
    menu_adapt("BaseMenu.cpp" "uiStatic.background->Draw();"
        "if( !EngFuncs::ClientInGame() ) EngFuncs::FillRGBA( 0, 0, ScreenWidth, ScreenHeight, 0, 0, 0, 255 );\n\tuiStatic.background->Draw();")
    # The separate blur layers can consume several MiB. Keep the retail logo on the handheld.
    menu_adapt("controls/AnimatedBanner.cpp" "logoBlip[0].Load( ART_BLIP1 );"
        "if( uiStatic.lowmemory ) return true;\n\tlogoBlip[0].Load( ART_BLIP1 );")
    menu_adapt("controls/AnimatedBanner.cpp" "Point logoPt( m_fLogoImageX, m_nLogoImageY );"
        "Point logoPt( uiStatic.lowmemory ? (ScreenWidth - trueLogoSz.w * scale) / 2 : m_fLogoImageX, m_nLogoImageY );")
    menu_adapt("controls/AnimatedBanner.cpp" "EngFuncs::PIC_DrawTrans( logoPt, logoSz );\n\n\tfor"
        "EngFuncs::PIC_DrawTrans( logoPt, logoSz );\n\tif( uiStatic.lowmemory ) return;\n\n\tfor")
    menu_adapt("controls/PicButton.cpp" "if( szStatusText && FBitSet( iFlags, QMF_NOTIFY )"
        "if( ScreenWidth >= 640 && szStatusText && FBitSet( iFlags, QMF_NOTIFY )")
    # The console font draws at native pixel height even when the menu scales down.
    menu_adapt("controls/Table.cpp" "iStrokeWidth = uiStatic.outlineWidth;"
        "iStrokeWidth = uiStatic.outlineWidth;\n\tif( ScreenWidth < 640 ) { int glyphHeight = 0; EngFuncs::ConsoleStringLen( \"Mg\", NULL, &glyphHeight ); m_scChSize = Q_max( m_scChSize, glyphHeight ); }")
    menu_adapt("BaseMenu.cpp" "\tmodulate = color;\n\n\tif( justify & QM_TOP )"
        "\tmodulate = color;\n\n\tif( ScreenWidth < 640 ) { int glyphHeight = 0; EngFuncs::ConsoleStringLen( \"Mg\", NULL, &glyphHeight ); if( h >= glyphHeight * 2 ) charH = Q_max( charH, glyphHeight ); }\n\n\tif( justify & QM_TOP )")
    menu_adapt("controls/Table.cpp" "int selColor = PackRGB( 80, 56, 24 );"
        "if( ScreenWidth < 640 ) UI_FillRect( m_scPos, m_scSize, uiColorBlack );\n\tint selColor = PackRGB( 80, 56, 24 );")
    menu_adapt("menus/LoadGame.cpp" "void OnDeleteEntry( int line ) override;"
        "void OnActivateEntry( int line ) override;\n\tvoid OnDeleteEntry( int line ) override;")
    menu_adapt("menus/LoadGame.cpp" "void CMenuSavesListModel::OnDeleteEntry( int line )"
        "void CMenuSavesListModel::OnActivateEntry( int line )\n{\n\tif( IsValidIndex( line ) && !parent->IsSaveMode() ) parent->LoadGame();\n}\n\nvoid CMenuSavesListModel::OnDeleteEntry( int line )")
    # compile_ref_soft.py keeps every fourth pixel of these tiles, the layout means their size in the file.
    menu_adapt("controls/BackgroundBitmap.cpp" "\t\timg.size.w = EngFuncs::PIC_Width( img.hImage );\n\t\timg.size.h = EngFuncs::PIC_Height( img.hImage );\n\n\t\ts_SteamBackground"
        "\t\timg.size.w = EngFuncs::PIC_Width( img.hImage ) * 4;\n\t\timg.size.h = EngFuncs::PIC_Height( img.hImage ) * 4;\n\n\t\ts_SteamBackground")
    if("$ENV{LAKESHARK_XASH_LCD7B}" STREQUAL "ON")
        menu_adapt("menus/Configuration.cpp" "class CMenuOptions: public CMenuFramework"
            "void UI_WiFi_Menu( void );\nvoid UI_Board_Menu( void );\nvoid UI_Crosshair_Menu( void );\n\nclass CMenuOptions: public CMenuFramework")
        menu_adapt("menus/Configuration.cpp" "AddButton( L( \"Update\" ), L( \"Check for updates\" ),\n\t\tPC_UPDATE, msgBox.MakeOpenEvent(), QMF_NOTIFY );"
            "if( !stricmp( gMenu.m_gameinfo.gamefolder, \"cstrike\" ))\n\t\tAddButton( L( \"Crosshair\" ), L( \"Shape, color and size of the crosshair\" ),\n\t\t\tstatic_cast<EDefaultBtns>( -1 ), UI_Crosshair_Menu, QMF_NOTIFY );\n\tAddButton( L( \"Wi-Fi\" ), L( \"Join a wireless network\" ),\n\t\tstatic_cast<EDefaultBtns>( -1 ), UI_WiFi_Menu, QMF_NOTIFY );\n\tAddButton( L( \"Board\" ), L( \"Backlight, speaker, keyboard and players\" ),\n\t\tstatic_cast<EDefaultBtns>( -1 ), UI_Board_Menu, QMF_NOTIFY );")
        # The two games by name; there is no browser for the web site.
        menu_adapt("menus/CustomGame.cpp" "\tgo2url = AddButton( L( \"Visit web site\" ), nullptr, PC_VISIT_WEB_SITE, MenuCb( &CMenuCustomGame::Go2Site ) );\n\tAddButton( L( \"Done\" ), nullptr, PC_DONE, VoidCb( &CMenuCustomGame::Hide ) );"
            "\tAddButton( L( \"Done\" ), nullptr, PC_DONE, VoidCb( &CMenuCustomGame::Hide ) );\n\tgo2url = AddButton( L( \"Visit web site\" ), nullptr, PC_VISIT_WEB_SITE, MenuCb( &CMenuCustomGame::Go2Site ) );\n\tgo2url->Hide();")
        menu_adapt("menus/CustomGame.cpp" "L( \"GameUI_Type\" ), 0.20f );" "L( \"GameUI_Type\" ), 0.0f );")
        menu_adapt("menus/CustomGame.cpp" "L( \"Name\" ), 0.50f );" "L( \"Name\" ), 1.0f );")
        menu_adapt("menus/CustomGame.cpp" "L( \"Ver\" ),  0.15f );" "L( \"Ver\" ), 0.0f );")
        menu_adapt("menus/CustomGame.cpp" "L( \"Size\" ), 0.15f );" "L( \"Size\" ), 0.0f );")
        # One renderer and one panel: only the size is left to choose. The items stay, their callbacks need the page.
        menu_adapt("menus/VideoModes.cpp" "\tAddItem( vsync );\n"
            "\tAddItem( vsync );\n\trenderers.Hide();\n\twindowMode.Hide();\n\tvsync.Hide();\n")
        # The software renderer has no buffer objects and detail textures. The HUD follows the picture size by
        # itself (CL_GetScreenInfo). The rows left over move up into the gap.
        menu_adapt("menus/VideoOptions.cpp" "\tAddItem( hudscale );\n"
            "\tAddItem( hudscale );\n\thudscale.Hide();\n\tvbo.Hide();\n\tdetailtex.Hide();\n\tswwater.SetCoord( 72, 460 );\n\toverbright.SetCoord( 72, 510 );\n\tfiltering.SetCoord( 72, 560 );\n")
        menu_adapt("menus/VideoOptions.cpp" "\thudscale.WriteCvar();\n" "")
        # The menu's picture is 512 x 300 at least (video_esp32.c). Its letters are still wider than the pages expect.
        menu_adapt("controls/CheckBox.cpp" "( uiStatic.buttons_draw_size.w + 40 )" "( uiStatic.buttons_draw_size.w + 105 )")
        menu_adapt("controls/Slider.cpp" "eTextAlignment, textflags | ETF_FORCECOL );" "eTextAlignment, textflags | ETF_FORCECOL | ETF_NOSIZELIMIT );")
        # With 3, 3 and 2 bits for the product of two colours, this grey became a dark blue.
        menu_adapt("BaseMenu.cpp" "uiColorHelp        = 0xFFA0A0A0;" "uiColorHelp        = 0xFFE0E0E0;")
        # The board has no gyroscope, and the firmware no voice chat.
        menu_adapt("menus/Touch.cpp" "\t\tmenu_touch->AddButton( L( \"Gyroscope\" ), L( \"Built-in device gyroscope options\" ), PC_GYRO,\n\t\t\tUI_MobileGyro_Menu, QMF_NOTIFY, 'g' );\n" "")
        menu_adapt("menus/Gamepad.cpp" "\tAddButton( L( \"Gyroscope\" ), nullptr, PC_GYRO, UI_GamePadGyro_Menu, QMF_NOTIFY, 'g' );\n" "")
        menu_adapt("menus/PlayerSetup.cpp" "\tAddItem( voiceEnable );\n"
            "\tAddItem( voiceEnable );\n\tvoiceEnable.Hide();\n\ttransmitVolume.Hide();\n\treceiveVolume.Hide();\n\tnoProprietaryCodecNotice.Hide();\n")
        menu_adapt("menus/AdvancedControls.cpp" "Causes the screen to 'spring' back to looking straight ahead when you move forward"
            "Look straight ahead again when you move forward")
        menu_adapt("menus/AdvancedControls.cpp" "In combination with your mouse look modifier, causes left-right movements to strafe instead of turn"
            "With mouse look, move left or right instead of turning")
        menu_adapt("menus/Audio.cpp" "\tAddItem( vibration );\n" "\tAddItem( vibration );\n\tvibrationEnable.Hide();\n\tvibration.Hide();\n")
        menu_adapt("menus/Gamepad.cpp" "axisBind_label.SetCoord( 360, 230 );" "axisBind_label.SetCoord( 360, 200 );")
        menu_adapt("menus/PlayerSetup.cpp" "SetRect( 460, " "SetRect( 560, ")
        menu_adapt("menus/PlayerSetup.cpp" "name.SetRect( 360, 270," "name.SetRect( 510, 270,")
        menu_adapt("menus/PlayerSetup.cpp" "SetRect( 700, " "SetRect( 850, ")
        menu_adapt("menus/PlayerSetup.cpp" "SetCoord( 700, " "SetCoord( 850, ")
        # A dialog that closes with Enter leaves its field without an event: the keyboard on the screen would stay,
        # and a page is not laid out again while text is typed (on phones the system keyboard resizes the window).
        menu_adapt("controls/BaseWindow.cpp" "\tEnableTransition( ANIM_CLOSING );"
            "\tif( uiStatic.textInput ) UI_EnableTextInput( false );\n\tEnableTransition( ANIM_CLOSING );")
        menu_adapt("BaseMenu.cpp" "\tif( uiStatic.textInput )\n\t{\n\t\tuiStatic.menu.InputMethodResized();\n\n\t\treturn 0;\n\t}\n" "")
        # The server list with 256 columns of pixels: short names, fewer filters, room for the numbers.
        menu_adapt("menus/ServerBrowser.cpp" "\tm_bFullRefresh = true;\n\n\tif( m_bLanOnly )\n\t{\n\t\tgameList.SetRect( 360, 230, -20, 465 );"
"\tm_bFullRefresh = true;

\tconst bool small = ScreenWidth < 400;
\tjoinGame->szName = small ? L( \"Join\" ) : L( \"Join game\" );
\tcreateGame->szName = small ? L( \"Create\" ) : L( \"GameUI_GameMenu_CreateServer\" );
\tviewGameInfo->szName = small ? L( \"Info\" ) : L( \"View game info\" );
\taddServer->szName = small ? L( \"Add\" ) : L( \"Add server\" );
\tgameList.SetHeaderText( COLUMN_PLAYERS, small ? \"#\" : L( \"Players\" ));
\tgameList.SetColumnWidth( COLUMN_FAVORITE, small ? 0.0f : 32.0f, true );
\tgameList.SetColumnWidth( COLUMN_PLAYERS, small ? 175.0f : 100.0f, true );
\tgameList.SetColumnWidth( COLUMN_PING, small ? 150.0f : 120.0f, true );
\t// The menu's usual picture is 512x300. A width of -10 takes no room in the row below.
\tconst bool medium = !small && ScreenWidth < 640;
\tconst int filterHeight = small ? 58 : medium ? 42 : 30;
\tfilterPing.SetSize( small || medium ? -10 : 70, filterHeight );
\tfilterEmpty.SetSize( small ? 250 : medium ? 165 : 120, filterHeight );
\tfilterFull.SetSize( small ? -10 : medium ? 155 : 120, filterHeight );
\tfilterMap.SetSize( 200, filterHeight );
\tfilterProtocol.SetSize( small ? 280 : medium ? 170 : 130, filterHeight );
\tfilterPing.SetVisibility( !small && !medium );
\tfilterFull.SetVisibility( !small );

\tif( m_bLanOnly )
\t{
\t\tgameList.SetRect( 360, 230, -20, small ? 435 : medium ? 452 : 465 );")
        menu_adapt("menus/ServerBrowser.cpp" "filterEmpty.AddItem( L( \"any\" ), 0 );" "filterEmpty.AddItem( \"empty?\", 0 );")
        menu_adapt("menus/ServerBrowser.cpp" "filterFull.AddItem( L( \"any\" ), 0 );" "filterFull.AddItem( \"full?\", 0 );")
        menu_adapt("menus/ServerBrowser.cpp" "snprintf( pingstr, sizeof( pingstr ), \"%.f ms\", ping * 1000 );"
            "snprintf( pingstr, sizeof( pingstr ), ScreenWidth < 400 ? \"%.f\" : \"%.f ms\", ping * 1000 );")
        menu_adapt("menus/ServerBrowser.cpp" "bound( 100, tableWidth - fixedWidth, 200 );" "bound( 100, tableWidth - fixedWidth, small ? 400 : 200 );")
        menu_adapt("menus/ServerBrowser.cpp" "tabSwitch.iFgTextColor = uiInputFgColor - 0x00151515; // bit darker" "tabSwitch.iFgTextColor = uiColorWhite;")
        # One line of text instead of four, the usual kind of server, and the cursor in the address.
        menu_adapt("menus/ServerBrowser.cpp" "L( \"Enter server Internet address\\\\n(e.g., 209.255.10.255:27015)\" )" "L( \"Address and port\" )")
        menu_adapt("menus/ServerBrowser.cpp" "serverProtocol.SetCurrentValue( 0.0f );" "serverProtocol.SetCurrentValue( 1.0f );")
        menu_adapt("menus/ServerBrowser.cpp" "\taddServerBox.Show();" "\taddServerBox.Show();\n\taddServerBox.SetCursorToItem( addressField );")
        # A server added by hand would be forgotten when the page is left.
        menu_adapt("menus/ServerBrowser.cpp" "favlist_entry_t entry( addressField.GetBuffer(), proto, false );" "favlist_entry_t entry( addressField.GetBuffer(), proto );")
        menu_adapt("menus/ServerBrowser.cpp" "server_t serv( adr, fakeInfoString, false, true );\n\tserv.UpdateData();\n\tserv.SetPing( MAX_PING );\n\tm_InternetServers[2]"
            "server_t serv( adr, fakeInfoString, true, true );\n\tserv.UpdateData();\n\tserv.SetPing( MAX_PING );\n\tm_InternetServers[2]")
        menu_adapt("menus/ServerBrowser.cpp" "gameListModel.AddServerToList( adr, fakeInfoString, false, true );\n\t}\n\n\tentry.QueryServer"
            "gameListModel.AddServerToList( adr, fakeInfoString, true, true );\n\t}\n\n\tentry.QueryServer")
        menu_adapt("menus/ServerBrowser.cpp" "\tentry.QueryServer();\n\tUI_MenuResetPing_f();" "\tentry.QueryServer();\n\tUI_MenuResetPing_f();\n\tSaveLists();")
        menu_adapt("menus/ServerBrowser.cpp" "\t\t\t\tfavoritesList.FastRemove( i );\n\t\t\t\tbreak;\n\t\t\t}\n\t\t}\n\t}\n"
            "\t\t\t\tfavoritesList.FastRemove( i );\n\t\t\t\tbreak;\n\t\t\t}\n\t\t}\n\t}\n\tSaveLists();\n")
        menu_adapt("controls/Table.cpp" "flFixedSumm) * columns[i].flWidth / flDynamicSumm;" "flFixedSumm) * columns[i].flWidth / flDynamicSumm;\n\n\t\tif( sz.w <= 0 ) continue; // hidden")
        menu_adapt("menus/ServerBrowser.cpp" "menu_internetgames->askPassword.Show();"
            "menu_internetgames->askPassword.Show();\n\t\t\tmenu_internetgames->askPassword.SetCursorToItem( menu_internetgames->password );")
        # 40 is meant for a screen of 768 lines, here it can be a quarter of the picture.
        menu_adapt("controls/Field.cpp" "ScreenHeight - m_scSize.h - 40 )" "ScreenHeight - m_scSize.h - 40 * uiStatic.scaleY )")
        list(APPEND sources "${CMAKE_CURRENT_LIST_DIR}/lcd7b_wifi.cpp" "${CMAKE_CURRENT_LIST_DIR}/lcd7b_board.cpp"
            "${CMAKE_CURRENT_LIST_DIR}/lcd7b_crosshair.cpp")
    endif()
endif()
if("$ENV{LAKESHARK_XASH_LCD7B}" STREQUAL "ON")
    set(menu_requires wifi_link)
endif()
idf_component_register(SRCS ${sources}
    PRIV_REQUIRES ${menu_requires}
    PRIV_INCLUDE_DIRS "${menu}" "${menu}/miniutl" "${menu}/font"
        "${menu}/controls" "${menu}/menus" "${menu}/model"
        "${menu}/sdk_includes/public" "${menu}/sdk_includes/common"
        "${menu}/sdk_includes/engine" "${menu}/sdk_includes/pm_shared"
    LDFRAGMENTS "memory.lf" WHOLE_ARCHIVE)
if(LAKESHARK_ENTITY_HISTORY STREQUAL "32")
    # The menu fills in the engine's player model on the player setup page. It needs the engine's shorter cl_entity_t
    # (main/CMakeLists.txt): with its own it overwrote 1.8 KB behind the model, the next frame crashed.
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${menu}/sdk_includes/common/cl_entity.h")
    file(READ "${menu}/sdk_includes/common/cl_entity.h" original)
    string(REPLACE "position_history_t\tph[HISTORY_MAX];" "position_history_t\t*ph;" adapted "${original}")
    if(adapted STREQUAL original)
        message(FATAL_ERROR "Cannot adapt pinned MainUI source sdk_includes/common/cl_entity.h")
    endif()
    file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/entity_abi/cl_entity.h"
        "${adapted}\nstatic_assert( sizeof( struct cl_entity_s ) == 1212, \"not the engine's cl_entity_t\" );\n")
    target_include_directories(${COMPONENT_LIB} BEFORE PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/entity_abi")
endif()
target_compile_definitions(${COMPONENT_LIB} PRIVATE "STDINT_H=<cstdint>"
    MAINUI_FORCE_CONSOLE_BITMAP_FONT=1
    gpGlobals=mainui_globals GetMenuAPI=mainui_GetMenuAPI GetExtAPI=mainui_GetExtAPI)
file(READ "${menu}/sdk_includes/public/build.h" build_header)
string(REPLACE "#if defined _WIN32" "#if defined ESP_PLATFORM\n#define XASH_ESP32 1\n#elif defined _WIN32" build_header "${build_header}")
file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/mainui_build.h" "${build_header}")
file(READ "${menu}/miniutl/fmtstr.h" fmt_header)
string(REPLACE "explicit CNumStr( int32_t n32 )"
    "explicit CNumStr( int n ) { SetInt32( n ); }\n\texplicit CNumStr( unsigned int n ) { SetUint32( n ); }\n\texplicit CNumStr( int32_t n32 )" fmt_header "${fmt_header}")
file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/mainui_fmtstr.h" "${fmt_header}")
file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/mainui_port.h" "#include \"mainui_build.h\"\n#include \"mainui_fmtstr.h\"\n")
target_compile_options(${COMPONENT_LIB} PRIVATE "-include" "${CMAKE_CURRENT_BINARY_DIR}/mainui_port.h"
    -Wno-error=reorder -Wno-error=class-memaccess -Wno-error=format)
