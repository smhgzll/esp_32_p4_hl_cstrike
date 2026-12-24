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
    menu_adapt("controls/Table.cpp" "int selColor = PackRGB( 80, 56, 24 );"
        "if( ScreenWidth < 640 ) UI_FillRect( m_scPos, m_scSize, uiColorBlack );\n\tint selColor = PackRGB( 80, 56, 24 );")
    menu_adapt("menus/LoadGame.cpp" "void OnDeleteEntry( int line ) override;"
        "void OnActivateEntry( int line ) override;\n\tvoid OnDeleteEntry( int line ) override;")
    menu_adapt("menus/LoadGame.cpp" "void CMenuSavesListModel::OnDeleteEntry( int line )"
        "void CMenuSavesListModel::OnActivateEntry( int line )\n{\n\tif( IsValidIndex( line ) && !parent->IsSaveMode() ) parent->LoadGame();\n}\n\nvoid CMenuSavesListModel::OnDeleteEntry( int line )")
    if("$ENV{LAKESHARK_XASH_LCD7B}" STREQUAL "ON")
        menu_adapt("menus/Configuration.cpp" "class CMenuOptions: public CMenuFramework"
            "void UI_WiFi_Menu( void );\nvoid UI_Board_Menu( void );\n\nclass CMenuOptions: public CMenuFramework")
        menu_adapt("menus/Configuration.cpp" "AddButton( L( \"Update\" ), L( \"Check for updates\" ),\n\t\tPC_UPDATE, msgBox.MakeOpenEvent(), QMF_NOTIFY );"
            "AddButton( L( \"Wi-Fi\" ), L( \"Join a wireless network\" ),\n\t\tstatic_cast<EDefaultBtns>( -1 ), UI_WiFi_Menu, QMF_NOTIFY );\n\tAddButton( L( \"Board\" ), L( \"Backlight, speaker, touch and keyboard\" ),\n\t\tstatic_cast<EDefaultBtns>( -1 ), UI_Board_Menu, QMF_NOTIFY );")
        # One renderer and one panel: only the size is left to choose. The items stay, their callbacks need the page.
        menu_adapt("menus/VideoModes.cpp" "\tAddItem( vsync );\n"
            "\tAddItem( vsync );\n\trenderers.Hide();\n\twindowMode.Hide();\n\tvsync.Hide();\n")
        # The software renderer has no buffer objects and detail textures. The HUD follows the picture size by
        # itself (CL_GetScreenInfo). The rows left over move up into the gap.
        menu_adapt("menus/VideoOptions.cpp" "\tAddItem( hudscale );\n"
            "\tAddItem( hudscale );\n\thudscale.Hide();\n\tvbo.Hide();\n\tdetailtex.Hide();\n\tswwater.SetCoord( 72, 460 );\n\toverbright.SetCoord( 72, 510 );\n\tfiltering.SetCoord( 72, 560 );\n")
        menu_adapt("menus/VideoOptions.cpp" "\thudscale.WriteCvar();\n" "")
        # A dialog that closes with Enter leaves its field without an event: the keyboard on the screen would stay,
        # and a page is not laid out again while text is typed (on phones the system keyboard resizes the window).
        menu_adapt("controls/BaseWindow.cpp" "\tEnableTransition( ANIM_CLOSING );"
            "\tif( uiStatic.textInput ) UI_EnableTextInput( false );\n\tEnableTransition( ANIM_CLOSING );")
        menu_adapt("BaseMenu.cpp" "\tif( uiStatic.textInput )\n\t{\n\t\tuiStatic.menu.InputMethodResized();\n\n\t\treturn 0;\n\t}\n" "")
        menu_adapt("menus/ServerBrowser.cpp" "menu_internetgames->askPassword.Show();"
            "menu_internetgames->askPassword.Show();\n\t\t\tmenu_internetgames->askPassword.SetCursorToItem( menu_internetgames->password );")
        # 40 is meant for a screen of 768 lines, here it can be a quarter of the picture.
        menu_adapt("controls/Field.cpp" "ScreenHeight - m_scSize.h - 40 )" "ScreenHeight - m_scSize.h - 40 * uiStatic.scaleY )")
        list(APPEND sources "${CMAKE_CURRENT_LIST_DIR}/lcd7b_wifi.cpp" "${CMAKE_CURRENT_LIST_DIR}/lcd7b_board.cpp")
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
