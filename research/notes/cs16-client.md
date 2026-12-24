# Counter-Strike 1.6 client (cs16-client) on the ESP32-P4

Date: 2026-12-24. No board and no game data were used.

Marks: **[S]** verified in source, **[C]** verified by compiling or measuring RV32 objects, **[E]** verified by running the RV32 module in user-mode emulation with a stub engine, **[N]** not verified.

Sources read:

| Short name | Repository and commit |
|---|---|
| CS | cs16-client 95d69f0 (Velaron and FWGS remotes are identical) |
| PIN | xash3d-fwgs 11ed246c, the commit pinned by the port |
| P4 | esp32p4-xash3d checkout in research/repos |
| MENU | FWGS mainui_cpp 6d1691e, the submodule of CS |
| RGD | ReGameDLL_CS 29594522, the submodule of CS |

## 0. Decisive facts

1. The CS client builds for the ESP32-P4 with a patch of 8 files and 54 added lines. The patch is `cs16-client-esp32.patch` in this directory. [C]
2. Module size: text 358,528, data 18,752, bss 231,780, total 609,060 bytes in PSRAM. The file is 510,916 bytes. The Half-Life client built the same way is 752,049 bytes, and the 1,156,413-byte Half-Life server module is not needed when joining a remote CS server. [C]
3. All 73 imports exist in the toolchain libraries, and all relocation types are handled by Espressif's elf_loader. [C]
4. The current CS HEAD works against engine PIN. Every structure the client uses has the same layout after one change: the port turns `cl_entity_t.ph` into a pointer, and the client must do the same. [C]
5. The real RV32 module was loaded and run in qemu user mode against a stub engine: init, message hooks, movement, predicted AK-47 fire, five HUD frames, shutdown. [E] This proves loading and linkage, not rendering, real data, networking or speed.
6. The main blockers are in the engine configuration, not in the CS client: `XASH_LOW_MEMORY=2`, networking off, and the hard-coded `valve` game directory. See section 9.

## 1. Contents and history

### 1.1 Repository [S]

- Both remotes have the same HEAD and the same branches: `main`, `cs_menus_prototype` (2020), `new-mod-api` (2025, 3 commits ahead), `utf8` (already merged). One tag, `continuous`. 1065 commits since 2015-10-25.
- README links and submodule URLs were moved to FWGS in October-November 2026. Use FWGS as the upstream.
- The tree holds the client library (`cl_dll`), shared weapon code (`dlls/wpn_shared`), movement (`pm_shared`), and data (`3rdparty/cs16client-extras`). It has no server of its own; the server is a submodule.

### 1.2 Submodules [S]

| Path | Commit | Purpose | Client-only build | Licence |
|---|---|---|---|---|
| 3rdparty/mainui_cpp | 6d1691e | Menu library with CS menus | **Needed**, for its nested `miniutl` and headers | GPL-2.0-or-later headers |
| 3rdparty/mainui_cpp/miniutl | 261460a | Valve containers | **Needed** | BSD-3-Clause |
| 3rdparty/miniutl | 261460a | Same library | Not used by the client target | BSD-3-Clause |
| 3rdparty/ReGameDLL_CS | 29594522 | Server library | Not needed | MIT (see 7) |
| 3rdparty/yapb | 9cb17cce | Server-side bots | Not needed | Unlicense (`UNLICENSE` in the repository) |

Sizes: mainui_cpp 1.9 MB, miniutl 460 KB, ReGameDLL_CS 42 MB with git data. `cs16client-extras` is in the tree, not a submodule, 24 MB.

## 2. Build system

### 2.1 Options and sources [S]

- Options: `BUILD_CLIENT`, `BUILD_MAINUI`, `BUILD_SERVER`, `ENABLE_YY_THUNKS`, all on by default. `GAME_DIR` is `cstrike`.
- **Trap:** the top-level CMakeLists runs `scripts/yapb_graph_dl.py` at configure time, even for a client-only build. It downloads bot graphs from the network. The patch adds `BUILD_EXTRAS`; set it OFF.
- No C++ standard is set. The compiler default (gnu++17) works. [C]
- `cl_dll/CMakeLists.txt` collects sources with globs. The patched ESP32 target compiles 138 files. [C]

| Directory | Files compiled |
|---|---|
| cl_dll | ammo, ammohistory, ammo_secondary, battery, buy_preset, buy_preset_debug, buy_presets, buy_preset_weapon_info, cdll_int, com_weapons, death, demo, draw_util, entity, environment, ev_common, events, flashlight, GameStudioModelRenderer, geiger, health, hud, hud_msg, hud_redraw, hud_spectator, hud_update, hud_vgui2print, in_camera, input, interpolation, menu, message, nightvision, saytext, ScenarioStatus, SniperScope, statusbar, status_icons, StudioModelRenderer, studio_util, text_message, train, tri, unicode_strtools, util, vgui_parser, view, z_weather |
| cl_dll/hud | money, MOTD, nvg, radar, radio, scenario, scoreboard, sniperscope, spectator_gui, timer |
| cl_dll/events | ev_cs16 and 30 `event_*.cpp` files (all in the directory) |
| cl_dll/cs_wpn | cs_weapons |
| cl_dll/input | input_xash3d |
| cl_dll/particleman | CBaseParticle, CFrustum, CMiniMem, IParticleMan_Active |
| dlls/wpn_shared | all 29 `wpn_*.cpp` files |
| pm_shared | pm_debug, pm_math, pm_shared |
| game_shared | voice_banmgr, voice_gamemgr, voice_status, voice_status_hud |
| mainui_cpp/miniutl | bitstring, generichash, strtools, utlmemory, utlstring (utlbuffer removed by the patch) |
| other | common/interface.cpp, public/utflib.cpp |

Defines: `CLIENT_WEAPONS`, `CLIENT_DLL`, `STDINT_H=<cstdint>`, `LINUX`, `_LINUX`; flag `-fms-extensions`.

### 2.2 Language and library use [S]

- Exceptions and RTTI: not used by its own code. Building without both works. [C]
- STL: `std::vector`, `find_if`, `swap` in particleman and environment; `std::nothrow` in hud.cpp.
- Threads and std::filesystem: none.
- dlopen: only in `common/interface.cpp`. The patch replaces it with stubs because the firmware owns module loading.
- fopen: `com_weapons.cpp` and `game_shared/voice_banmgr.cpp`, which uses the relative path `cstrike/voice_ban.dt`. Behaviour of that path on the board: [N].
- VGUI, FreeVGUI, SDL, raw OpenGL: none in this target. `input_sdl.cpp` is excluded.

### 2.3 Engine interfaces it uses [S]

- Render API: `GL_Bind`, `GL_CreateTexture` (hud/radar.cpp), `GL_FreeTexture`, `GL_LoadTexture`, `GL_SelectTexture`, `RenderGetParm` for texture size, `R_ClearAllDecals`, `Host_Error`. The software renderer in PIN provides all of them (`R_FillRenderAPI`, ref/soft/r_context.c:405). `GL_SelectTexture` does nothing there.
- Mobile API: `pfnDrawScaledCharacter`, `pfnGetNativeObject`, `pfnSys_Warn`, `pfnVibrate`, touch functions.
- Studio renderer: the client supplies its own bone setup through `HUD_GetStudioModelInterface` (GameStudioModelRenderer.cpp).
- Triangle API: only `TRI_QUADS` and `TRI_TRIANGLES`. ref/soft turns quads into a triangle fan, so one Begin/End pair can only draw one quad. `DrawUtils::Draw2DQuad` and `CBaseParticle` draw one quad per pair, which is correct. The spectator overview was not checked quad by quad. [N]
- ref/soft gaps: `TriFog`, `TriFogParams`, `TriCullFace` and `TriGetMatrix` are empty. Map fog will not show. `TriTexCoord2f` uses doubles and clamps to 0.01-0.99.

### 2.4 Can it run on engine PIN? Yes [S] [C]

- `HUD_GetRenderInterface` (cdll_int.cpp:418) calls `Host_Error` if the build number in cvar `host_ver` is below 4190 (`MIN_XASH_VERSION`, cl_dll/include/cl_dll.h:35). The port reports commit date 2026-11-17, which gives 4248. The true date of PIN gives 4239. Both pass.
- `MOBILITY_API_VERSION` is 2 on both sides. PIN already has the fields that CS commit "mobility: sync mobile_engfuncs_t with engine" added.
- `CL_RENDER_INTERFACE_VERSION` is 37 on both sides.

### 2.5 ABI comparison [C]

Both sides were compiled for RV32 and compared from debug information. Engine side with the port's `XASH_LOW_MEMORY=2` and `LAKESHARK_ENTITY_HISTORY=32`.

| Structure | Engine | Client | Result |
|---|---|---|---|
| cl_entity_t | 1212 | 1212 | Same, **only with the patch** |
| cl_enginefunc_t / render_api_t / mobile_engfuncs_t | 540 / 264 / 56 | same | Same |
| entity_state_t / clientdata_t / weapon_data_t / usercmd_t | 340 / 476 / 88 / 52 | same | Same |
| physent_t / pmtrace_t / ref_params_t | 224 / 68 / 232 | same | Same |
| engine_studio_api_t / model_t / TEMPENTITY / BEAM | 184 / 392 / 1280 / 124 | same | Same |
| local_state_t | 6448 | 3632 | Last array is 64 entries in the engine and 32 in the client. Harmless |
| playermove_t, movevars_t, efx_api_t, event_api_t, player_info_t | larger | smaller | Engine has extra fields at the end. Harmless |
| msurface_t, texture_t, mnode_t, mleaf_t | - | - | Different, but the client does not use them |

ABI risks by name:

1. `cl_entity_t.ph`. The port replaces the inline history array with a pointer and changes `CLDLL_INTERFACE_VERSION` to 0x4c21. An unpatched client refuses to start. Forcing the version without the layout would corrupt memory.
2. `cldll_func_t` slots 41 and 42 mean different things: CS has `HUD_GetPlayerTeam` and NULL, Xash has `pfnGetRenderInterface` and `pfnClipMoveToEntity`. This is harmless through the `F` export, because the engine copies known fields by name (cl_securedstub.c:406). It would break if the table were exported through `GetClientAPI`.
3. If the firmware changes `LAKESHARK_ENTITY_HISTORY`, the client must be rebuilt with the same value. The patch handles 32 only.
4. Raising the engine's multiplayer limits (networking.md, section 2.6), including `MAX_QPATH` 64, does not change any structure shared with this client as far as the source shows. Re-run the comparison after the change. [N]

## 3. Exports and the P4 loader

### 3.1 What the client exports [S] [E]

- `F` (cdll_int.cpp:531) fills 42 functions.
- By symbol name: `HUD_GetRenderInterface`, `HUD_MobilityInterface`, `IN_Client*Event` functions, `CreateInterface`.
- Engine `CL_LoadProgs` (engine/client/dll_int/cl_game.c:4020) tries `GetClientAPI` first, then `F`. The CS path is the second one.
- P4's `hlsdk/client_entry.cpp` works **unchanged**: constructor and destructor handling, the `lakeshark_client_probe` entry, atexit wrapping. The probe returned 3 hulls as expected. [E]

### 3.2 A CS variant of link_hlsdk.py [S]

`link_hlsdk.py` fixes the server name `hl` and requires `libvcs_info.a` and `libvgui.a`. The CS variant must:

- build only the client target
- drop `libvcs_info.a` and `libvgui.a`
- add `-Wl,--gc-sections`
- keep the import table step (`write_imports`) and rebuild the firmware with the new `module_imports.inc`. Three symbols are missing from the current firmware image: `rintf`, `operator new(size_t, nothrow)` and `__throw_bad_array_new_length`. They exist in the toolchain. [C]

### 3.3 Loader and host changes [S]

- `platform_esp32.c`: `COM_LoadLibrary` only knows `valve/cl_dlls/lakeshark-client.so` and the Half-Life server. Add the CS client name.
- `host_main.c:323` starts `Host_Main(..., "valve", ...)`. CS needs `-game cstrike` with `valve` as the base directory.
- `host_main.c:282` passes `-noip -noip6`, and :286 passes `-dll` and `+maxplayers` for a local game. Networking must be on for CS, and the local server arguments dropped.
- Two client modules do not need to be in memory together. Whether both fit in flash as embedded files, or should load from SD: [N].

### 3.4 Menus [S] [C]

- `mainui_cpp` 6d1691e contains `menus/client/BuyMenu.cpp`, `JoinGame.cpp` (team), `JoinClass.cpp` and `ClientWindow.cpp`. The engine's own menu commit 8981066 does not.
- The client finds the menu with `pfnGetNativeObject("MenuFactory")` (cdll_int.cpp:50-61). The port's menu is linked into the firmware and does not answer this. Result today: a warning, `g_pMenu` stays null, and the game continues. All uses of `g_pMenu` check for null.
- To get the CS menus: move the port's menu component to 6d1691e, add `menus/client/*.cpp` and an interface source, and return its `CreateInterface` from the port's `COM_GetProcAddress`. The menu API header `menu_int.h` is identical to PIN's.
- Trial build of 6d1691e with the port's menu flags: 89 objects, text 369,188, data 3,130, bss 242,270. `BuyMenu.cpp` alone has 189,304 bytes of bss: static menu objects of about 16 KB each. Allocating them on demand would save most of it. The trial needed two fixes: the `GetCharABCWidths` change that the port already applies, and the `interface.cpp` stubs from the patch. Not linked, not run. The port's other text replacements were not tried on this version. [C]
- Keyboard fallback without the menus: `_vgui_menus 0`. RGD reads this userinfo key (regamedll/dlls/player.cpp:9411) and then sends plain text `ShowMenu` menus, which number keys answer with `menuselect N`. Also set `_extended_menus 0`; the default 1 opens touch menus. Whether the original Valve server library treats the key the same way: [N].
- Second fallback: the touch menus in `touch/*.cfg` from the extras. They suit the 7-inch touchscreen but need the engine's touch code and its textures.

## 4. Client-side prediction

### 4.1 What runs on the client [S]

- Movement: `pm_shared/pm_shared.cpp`, called through `HUD_PlayerMove` for each predicted command.
- Weapons: `HUD_PostRunCmd` (cs_wpn/cs_weapons.cpp:1470) calls `HUD_WeaponsPostThink` (:1008). It runs the shared code of 29 weapon files from `dlls/wpn_shared`.

### 4.2 Match with the server [S]

The mapping in the client was compared with `GetWeaponData` (RGD client.cpp:4947) and `UpdateClientData` (:5020). They agree.

| Network field | Meaning |
|---|---|
| weapon_data.m_fInZoom | shots fired |
| weapon_data.m_fAimedDamage | time of last shot |
| weapon_data.fuser2 / fuser3 | grenade start / release of throw |
| weapon_data.iuser1 | knife swing |
| clientdata.m_iId | active weapon |
| clientdata.vuser4.x / y | primary ammo type / count |
| ammo_shells / nails / cells / rockets | buckshot / 9mm / 5.56 / 5.56 box |
| clientdata.vuser2 | 7.62, .45, .50AE |
| clientdata.vuser3 | .338, 5.7mm, .357 SIG |
| clientdata.iuser3 | can shoot, freeze time flag, in bomb zone, has shield |

- **delta.lst:** every field in RGD's `dist/delta.lst` is known to PIN's tables (engine/common/net_encode.c). The unmodified CS file is still needed from the user's game data, because `Delta_InitFields` stops with `Sys_Error` if it is missing. Not compared with Valve's own file. [N]
- The client hooks 81 user messages. [E] An unknown message from a modified server is an engine matter, not checked here.

### 4.3 Double precision [C]

The FPU handles single precision only; each double operation is a library call.

| Build | Soft-double call sites |
|---|---|
| Plain build | 1557 |
| With `-fsingle-precision-constant` (in the patch) | 275 |
| Half-Life client built by the port, for comparison | 224 |

- Before the flag, the worst place was `QuaternionMatrix` in studio_util.cpp: 87 calls per bone, per model, per frame.
- Remaining: entity.cpp 121 (mostly `HUD_TempEntUpdate`, whose arguments are double), StudioModelRenderer 41, view 27, hud_spectator 23, GameStudioModelRenderer 22. The rest are 6 or fewer per file.
- Risk: the flag changes constants in predicted code. The server computes with its own precision, so small prediction differences are possible. The size of the effect: [N].
- These are call sites, not measured time.

## 5. Compile experiment

### 5.1 Commands that work

Replace CS16, P4 and OUT. This sequence was repeated from a clean checkout plus the patch and gave the same size. [C]

```sh
export PATH=~/.espressif/tools/riscv32-esp-elf/esp-14.2.0_20260121/riscv32-esp-elf/bin:$PATH
CS16=/path/to/cs16-client          # at 95d69f0
P4=/path/to/esp32p4-xash3d
OUT=/path/to/build

cd "$CS16"
git submodule update --init 3rdparty/mainui_cpp
git -C 3rdparty/mainui_cpp submodule update --init miniutl
git apply /mnt/Games/Projects/esp_32_p4_hl/research/notes/cs16-client-esp32.patch

cmake -S "$CS16" -B "$OUT" -G Ninja -Wno-dev \
  -DCMAKE_TOOLCHAIN_FILE="$P4/half-life/esp32p4-toolchain.cmake" \
  -DCMAKE_BUILD_TYPE=MinSizeRel -DCMAKE_POSITION_INDEPENDENT_CODE=ON \
  -DLAKESHARK_ENTITY_HISTORY=32 \
  -DBUILD_SERVER=OFF -DBUILD_MAINUI=OFF -DBUILD_EXTRAS=OFF
ninja -C "$OUT" -j4 client

riscv32-esp-elf-g++ -march=rv32imafc_zicsr_zifencei -mabi=ilp32f -Os -fPIC \
  -shared -nostdlib -Wl,--gc-sections -Wl,--no-relax -Wl,-Bsymbolic \
  -o "$OUT/client.so" \
  -Wl,--whole-archive "$OUT/cl_dll/client_esp32_riscv32f.a" -Wl,--no-whole-archive \
  -Wl,-e,lakeshark_client_probe -Wl,--wrap=atexit \
  "$P4/hlsdk/client_entry.cpp" -Wl,-Map="$OUT/client.map"
```

Import table, using the port's own function:

```sh
python3 -B -c 'import sys; from pathlib import Path; sys.path.insert(0, sys.argv[1]); import link_hlsdk as l; l.write_imports("riscv32-esp-elf-nm", [Path(sys.argv[2])], Path(sys.argv[3]))' \
  "$P4/half-life" "$OUT/client.so" "$OUT/module_imports.inc"
```

The table must also contain the imports of any other module the firmware loads.

### 5.2 Error classes and smallest fixes [C]

| Error | Cause | Fix |
|---|---|---|
| Unknown platform at configure | `LibraryNaming.cmake` and `build.h` do not know the chip | Add `XASH_ESP32` |
| `set_target_postfix` unknown | `cl_dll` configured alone | Configure the top level |
| dlopen, dlsym, dlclose, dlerror, RTLD_NOW, getcwd undeclared | newlib has no dlfcn | Stubs in common/interface.cpp and .h |
| strcasestr undeclared (hud/MOTD.cpp:149) | hidden by newlib | `-D_GNU_SOURCE` |
| `CNumStr(int)` ambiguous (miniutl/utlbuffer.h:609) | `int32_t` is `long` on this target | Leave out utlbuffer.cpp. bitstring.cpp must stay |
| Three imports only used by dead code | bitstring.cpp refers to CUtlBuffer | Hidden visibility and `--gc-sections` |

`-Wl,--no-undefined` is also skipped for this target. Only warnings remain.

### 5.3 Size by step [C]

| Step | text | data | bss | total |
|---|---|---|---|---|
| First link | 590,361 | 21,900 | 289,028 | 901,289 |
| No exceptions, RTTI or unwind tables | 505,852 | 20,744 | 289,028 | 815,624 |
| Hidden visibility, section garbage collection | 375,970 | 18,756 | 288,996 | 683,722 |
| `ph` pointer, single-precision constants | **358,528** | **18,752** | **231,780** | **609,060** |

"text" includes read-only data and relocation tables: about 301 KB of code and 25 KB of read-only data.

Relocations: 3580 RELATIVE, 72 JUMP_SLOT, 1 R_RISCV_32.

### 5.4 Static memory and heap

- Largest bss items [C]: `g_VoiceStatusHud` 38,852; `gHUD` 25,144; `ev` 21,632; `pm_grgszTextureName` 17,408; `g_StudioRenderer` 16,712; `gWR` 11,180; `g_PlayerExtraInfo` 7,800. Two studio bone arrays of about 17.9 KB each are worth trying in internal SRAM. The gain: [N].
- `g_VoiceStatusHud` holds 32 whole `cl_entity_t`. It could be removed if voice stays stubbed.
- Heap [E]: 13.9 KB with stub assets. Real use will be higher (sprite lists, text files, vgui strings).
- Module memory does not include CS maps, player models, weapon models and sounds, which will dominate.

### 5.5 Emulation run [E]

The harness loaded `client.so` with the same relocation types as elf_loader and called it through a stub engine under `qemu-riscv32-static`. Passed: 12 constructors, `F`, `Initialize`, render and mobility interfaces, `HUD_Init` (81 messages, 118 commands, 31 events, 127 cvars), `HUD_VidInit` twice, ten `HUD_PlayerMove` calls, nine message types, `HUD_PostRunCmd` with an AK-47 (clip 30 to 29), five HUD frames, `HUD_Shutdown`.

## 6. Files opened by the client

All must come from the user's own game copy unless marked "extras". Names are from source [S]; opening at start was seen in emulation for most of them [E]. "Client start" covers `HUD_Init` and `HUD_VidInit`; the second also runs again on later video or map initialisation.

| When | Files | If missing |
|---|---|---|
| Engine start | `delta.lst`, `titles.txt` | `delta.lst`: fatal. `titles.txt`: menus and messages lack text |
| Client start | `sprites/hud.txt` and the sprites it lists | **Fatal** if `number_0` is not found (hud.cpp:549) |
| Client start | `sprites/scope_arc.tga`, `_nw`, `_ne`, `_sw` | **Fatal** (hud/sniperscope.cpp:62-65) |
| Client start | `resource/valve_english.txt`, `resource/cstrike_english.txt` | Warning, raw text keys |
| Client start | `sprites/iplayer*.spr`, `ic4`, `ibackpack`, `ihostage`, `camera`, `tile`, `laserbeam`, `640_pain`, `voiceicon`, `gas_puff_01` | That element is absent |
| Client start | `gfx/vgui/timer.tga`, `640_checked.tga`, `1920_arrow*.tga` | That element is absent |
| Client start | `scripts/voicemodel.txt`, `sound/materials.txt` | Default voice icon height; default footstep sounds |
| Connect | `overviews/<map>.txt` and image, `sprites/weapon_*.txt`, `events/*.sc` (31), weather sprites | Overview or weapon icons absent |
| Buying | `autobuy.txt`, `rebuy.txt` | Command does nothing |

- The HUD always uses the 640-pixel entries of `hud.txt` (`m_iRes = 640`, hud.cpp:474). On the port's small render size these sprites are too large. The port passes scaling arguments for Half-Life; CS readability at that size: [N].
- The server also decides which files must exist and match by checksum. See networking.md, section 6.
- **Extras shipped by CS** (24 MB): bot radio sounds (16 MB, heard only on servers with these bots), four maps (5.2 MB), touch menus and textures (0.8 MB), `gfx` (2.9 MB), `touch.cfg`, `userconfig.d`. None is needed to start a keyboard-only client. Only `touch/`, `touch.cfg` and `touch_default/` matter if touch menus are used. No separate licence file for the extras was found.

## 7. Licences: facts and open questions

No legal advice.

### Facts [S]

- `LICENSE` in CS has two parts: GPL version 2 or later with a special exception to link with "the Half-Life Game Engine" and "Modified Game Libraries developed by Valve", and the Half-Life 1 SDK License, which allows distribution "but only for free".
- File headers differ:

| Area | GPL-2-or-later with exception | Valve header | GPL-3-or-later | No header |
|---|---|---|---|---|
| cl_dll (top level) | 3 | 42 | 0 | 17 |
| cl_dll/hud, events | 38 | 3 | 0 | 0 |
| particleman, cs_wpn, input | 0 | 10 | 0 | 4 |
| dlls/wpn_shared | 0 | 29 | 0 | 0 |
| pm_shared | 7 | 0 | 0 | 3 |
| common, engine, public | 0 | 50 | 9 | 7 |

- "Valve header" files say either "restricted to non-commercial enhancements to products from Valve LLC" or only "Copyright Valve LLC, All rights reserved".
- PIN is GPL-3.0-or-later. No linking exception was found in the PIN files searched. The port states GPL-3.0 for its own code, the SDK License for its HLSDK parts, and "Distribute such builds only free of charge".
- miniutl is BSD-3-Clause, MENU is GPL-2.0-or-later. RGD is MIT since July 2025; `LICENSE-TRANSITION.md` lists the agreeing contributors.

### Open questions

1. The Valve terms forbid commercial use, and the GPL forbids added restrictions. The CS exception names Valve's engine, not Xash3D. Whether a combined binary with a GPL-3 engine may be distributed is not settled by the texts.
2. The port embeds the client module in the firmware image. A separate file on the SD card would be a looser combination. Whether that changes the answer is a legal question.
3. Origin of the shared weapon code: its headers are Valve's, but Valve's public SDK does not include CS weapons. This matters for publishing. The history was not traced. [N]

Personal use on one's own board does not involve distribution. Before publishing any binary, ask the CS and Xash authors. Publishing a patch plus build instructions, as the port does for HLSDK, avoids shipping their code.

## 8. Local CS server and bots (short note)

- RGD is C++ with an MIT licence and has a CMake option `XASH_COMPAT`. It contains the CS game rules and the bot code. [S]
- It was not compiled for RV32. As a scale only: the Half-Life server module is 1.16 MB. RGD would add its own code, the server state in the engine, entities, and bot navigation data to a 32 MB budget. [N]
- Recommendation: leave it out. Run the CS server on a PC.

## 9. Work needed, in order

1. Fix the engine limits. PIN itself says of the `XASH_LOW_MEMORY=2` protocol "not for use in multiplayer" (engine/common/protocol.h:178). One CS example: `MAX_QPATH` 32 cuts `models/player/guerilla/guerilla.mdl` (35 characters). Limits and costs are in networking.md, section 2.
2. Enable networking (networking.md) and prove it with Half-Life Deathmatch first.
3. Add a CS build script (3.2) and rebuild the firmware import table.
4. Add the module name, the `cstrike` game directory and start arguments (3.3).
5. Use text menus first (`_vgui_menus 0`, `_extended_menus 0`), then add the CS menus (3.4).
6. Test with real CS data: memory with `de_dust2` and a full set of player models, HUD size, frame time.

## 10. Not verified

- Anything on real hardware: load time, frame rate, prediction time, memory left.
- Any real CS asset, map or server connection.
- Correct pixels: scope, radar, smoke, night vision and spectator overview in ref/soft.
- The effect of single-precision constants on prediction errors.
- Text menus against Valve's own server library.
- The CS menu library beyond compiling its files.
- Voice playback (the port stubs voice).

## 11. Side finding

`hlsdk/freevgui-esp32.patch` in P4 has CRLF line endings, so `git apply` fails on Linux. Workaround: `sed 's/\r$//' freevgui-esp32.patch | git apply -`. [C]
