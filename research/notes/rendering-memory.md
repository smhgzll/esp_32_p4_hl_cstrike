# Rendering, memory and precedents: source-level findings

Scope: Xash3D FWGS `ref/soft` on ESP32-P4 rev 3.2 (Waveshare LCD-7B, 1024x600, 32 MB PSRAM). No hardware was
attached, so nothing in this file is a measurement of ours. Labels used:

- **[S]** verified in source (file:line given)
- **[C]** verified by compiling/assembling with esp-14.2.0_20260121
- **[A]** a number published by a repository's author, not reproduced
- **[E]** our estimate or inference
- **[N]** not verified

Path roots: `BASE` = research/repos/esp32p4-xash3d (HEAD 049133d, 2026-12-14); `UP` = xash3d-fwgs at the pin
11ed246c (use `git show 11ed246c:<path>`; the client sources are under engine/client/{parse,dll_int,sound});
`IDF` = ~/esp/esp-idf-v5.5.6. `ref.py` = BASE/half-life/compile_ref_soft.py.

---------------------------------------------------------------------------------------------------
## 1. The base port (esp32p4-xash3d)

### 1.1 How it changes the engine [S]
It does not fork Xash. Python/CMake does exact string replacement ("adapt") on the pinned tree and fails if an
anchor is missing. Moving the pin therefore breaks anchors loudly. The renderer is compiled separately (`ref.py:2077 main`)
with `-march=rv32imafc_zicsr_zifencei -mabi=ilp32f -msmall-data-limit=0 -DXASH_LOW_MEMORY=2 -O3 -fno-math-errno
-fsingle-precision-constant`, and its symbols are renamed `xash_ref_*`. There is **no PIE** in `-march` and no PIE code in
the renderer. The engine itself is also built with `XASH_LOW_MEMORY=2` (BASE/half-life/app/main/CMakeLists.txt:1162).

### 1.2 Already optimised: do not redo [S]
| Function in ref.py | Effect |
|---|---|
| `compact_textures` :19, `compact_texture_resampling` :258 | 2048 textures with heap names; studio skins capped at 128 (view models 256); 1 mip instead of 4 for studio/sky/no-mip; sky 256 to 128, streamed; indexed skins resampled without RGBA expansion. Pixels are still 16-bit. |
| `compact_blending` :319 | alphamap 1.5 MB (UP ref/soft/r_local.h:108) replaced by packed channel tables of about 15 KB; two-LUT RGB565 conversion on both cores; min height 128 to 120; `SURFCACHE_SIZE_AT_320X240` 768 KB to 224 KB |
| `move_renderer_scratch` :428 | edge/surface/span arrays off the stack (into PSRAM .bss) |
| `compact_lighting` :481 | colormap 512 KB (r_local.h:97) to about 35 KB of split tables; "fused" red/blue table is on by default (`LAKESHARK_XASH_FUSE_LIGHT_RB`, app/CMakeLists.txt:34) |
| `grow_surface_cache` :583 | grows to 2 MiB in game only if free PSRAM >= growth + 4 MiB and largest block >= 2 MiB + 256 KB (video_esp32.c:383); shrinks at map unload |
| `optimize_vertex_and_clip` :637, `single_precision_rounding` :875, `float_sincos` :934 | removes soft-double maths, float frustum tests, studio projection cache |
| `fast_skybox` :941, `occlude_studio_models` :1029, `clip_brush_faces` :1101 | sky, hidden-model and brush-face rejection |
| `defer_studio_attributes` :1158, `studio_light_table` :1356, `parallel_studio_vertices` :1385 | light/UV only for surviving triangles; bone transform and normal lighting split over two cores |
| `cache_entity_lighting` :1513 | 256 light probes, bmodel bounds reject |
| `wide_span_steps` :1830, `centred_dither` :1854 | perspective divide every 16 pixels rather than 8 |
| `parallel_world_spans` :1933 | opaque world colour+z spans queued (128 jobs), run on both cores when >= 8 jobs |
| `fast_screen_fade` :2009 | fade |
| `move_hot_code_to_iram` :2059 | D_DrawSpans16Job, D_DrawZSpansJob, D_DrawZSpans, R_PolysetFillSpans8, R_StudioDrawPoints. **Option LAKESHARK_XASH_RENDER_IRAM is OFF by default** (app/CMakeLists.txt:35) |

Other generators:
- `compile_bsp_loader.py --stream` (:209 `stream_model`, :227 `stream_brush`): reads one BSP lump at a time and adopts the
  lighting lump instead of copying it. **Option LAKESHARK_XASH_PACK_BSP is OFF by default** (app/CMakeLists.txt:33). BSP30 only.
- `compile_sound_pool.py`: sfx table in 64-entry pages. WAVs load on first play and are evicted (`xash_trim_pcm_cache`); 22 kHz mix.
- `compile_tent_pool.py --lazy`: temp entities in 16-slot chunks. One TEMPENTITY is 3068 B [C], so 500 would cost 1.46 MiB.
- `compile_client_edicts.py`: `cl_entity_t` in pages of 16, on demand.
- `compile_world_trace.py`: 128-entry world-trace cache in sv_world.c. Server only, no value for client-only play.
- CMake extras: `mextrasurf_t` 324 to 124 B (main/CMakeLists.txt:260-279); malloc wrapper that reclaims caches; `DEFAULT_MAX_EDICTS=900` (:1166).

Correction to a likely misreading: entity position history defaults to **64**, not 32 (app/CMakeLists.txt:38). The 19,392-byte
page (1212 B per entity) quoted in compile_client_edicts.py:13 applies only with `LAKESHARK_ENTITY_HISTORY=32`, which makes `ph` a lazy
pointer and changes the client interface version to 0x4c21 (main/CMakeLists.txt:281-284). At the default an entity is **3000 B** [C].

### 1.3 Frame pipeline [S]
```
core 0 (game task)                                   core 1
 input, network, server, client, prediction           audio
 BSP walk, R_EmitEdge, R_ScanEdges
 surface cache build (R_DrawSurface)
 opaque world spans  <---- xash_parallel_for ---->    xash_par worker (prio 5, video_esp32.c:249-296)
 studio vertices     <---- xash_parallel_for ---->
 studio triangles, sprites, alpha, sky, 2D
 vid.buffer -> RGB565 <--- 8-row chunks ---------->   (video_esp32.c:338-380)
 game_display_present: wait presenter_idle <=120 ms   present task (prio 5, common/display.c:264-272)
 swap draw_pixels[2], continue next frame              wait previous refresh, blocking PPA scale+rotate 90,
                                                       esp_lcd_panel_draw_bitmap flip, wait refresh
```
Buffers: `vid.buffer` and `d_pzbuffer` are plain `malloc` (UP ref/soft/r_glblit.c:575,579), so PSRAM. `draw_pixels[2]` RGB565 PSRAM
(display.c:125). Two DSI scanout buffers. Placement of colour/z in internal RAM exists **only in diagnostics builds**
(`xash_profile_alloc_buffer`, video_esp32.c:115-131). DSI DMA gets raised AXI priority (display.c:115).

What does not fit our board: the panel is a 480x800 portrait ST7701 rotated 90 degrees (display.c:221). CMake accepts only 400x240, 320x192, 200x120
(app/CMakeLists.txt:44-49), which are exact for 800x480, not 1024x600. The LCD-7B needs rotation 0 and new offsets/scales (section 5).

Published figure [A]: opening tram, 200x120, **headless, no audio or input**, P4 rev 3.2 at 400 MHz: 38.3 FPS (200 MHz PSRAM), 39.7 FPS (250 MHz),
median of three 120-frame runs (BASE/README.md:117, tools/benchmark_half_life.py). This includes the local game server.

### 1.4 Still slow by design [S for structure, E for weight]
1. One-core stages: BSP walk, edge emit/scan, surface-cache fill, studio triangle fill, alpha/sprite/particle/2D.
2. A surface-cache miss drains the parallel span queue first (ref.py:2004), so new surfaces serialise both cores.
3. Every dynamic light or animated light style rebuilds the surface (UP ref/soft/r_surf.c:1053 `D_CacheSurface`, style check about :1085-1095).
   Muzzle flashes and explosions in multiplayer hit this path.
4. An additional full-screen pixel-format pass per frame that joins both cores.
5. Colour, z, surface cache, edge/span scratch are all in PSRAM behind one 256 KB L2.
6. The presenter is serial: refresh wait, PPA, refresh wait. See 5.3 for the resulting frame cap.
7. **[E] Arithmetic on the author's figure**: 26.1 ms per 24,000-pixel frame is about 435 core-0 cycles per pixel. A span inner loop costs tens of
   cycles, so the frame is dominated by per-frame work and memory stalls, not by the pixel loops. Consequence: SIMD in pixel loops brings little at
   200x120, and raising the resolution should cost less than proportionally. Profile (`--profile`, `xash_pc_profile`) before writing SIMD.

---------------------------------------------------------------------------------------------------
## 2. Quake ports [S]

| | esp32-quake (Espressif, fe81f28) | ESP32_QUAKE2 (alexkid77, fcbd56f) |
|---|---|---|
| Board | P4-Function-EV, 1024x600 | same board, early silicon (rev < 3 config) |
| Renderer | Quake 1 software, 8 bpp, 512x300 | Quake 2 ref_soft, 8 bpp, 320x240 |
| Cores | game core 0; draw (palette+PPA), audio, USB core 1 (main.c:73, display.c:224) | game core 0; draw/audio/USB core 1 |
| PPA | 2.0 x 2.0, exact (display.c:108-112) | asks 3.2 x 2.5; hardware truncates to 3.1875, so 1020 px wide |
| Memory | XIP from PSRAM on; L2 256 KB | 8-bit framebuffer in internal RAM (port_esp32.c:102); XIP from PSRAM off; 7 MB hunk |
| SIMD | none | only memcpy/memset (components/p4_memcpy) |
| FPS | README says 20-25 [A] | none in the repository |
| Licence | main/ Apache-2.0, engine GPLv2 | id code GPLv2-or-later; `mem_cpy_p4.hpp` has **no licence** |

Neither port has a SIMD rasteriser or renders spans on two cores. The base port is already ahead of both on parallelism.

PIE present: `mem_cpy::cpy_mem` (mem_cpy_p4.hpp:156-250: ESP.LD.128.USAR.IP, ESP.VLD.128.IP, ESP.LP.SETUP, ESP.SRC.Q.LD.IP, ESP.SRC.Q.QUP,
ESP.VST.128.IP, ESP.VST.L.64.IP) and `p4_memset`. Uses are texture/model/2D copies and clears, not rasterisation.

Reuse for Xash `ref/soft`:
| Routine | Fit |
|---|---|
| Q2 `D_DrawZSpans`, 8 shorts per iteration, IRAM (r_scan.c:580) | Direct: z is 16-bit in both. Xash writes 2 per iteration (UP r_scan.c:1309-1356). |
| Q2 `D_DrawSpans16`, 16x unrolled (r_scan.c:387) | Structure only. Texel is `pixel_t` 16-bit; no byte packing. The base already has 16-pixel subdivision. |
| Q2 IRAM on `R_ScanEdges` (r_edge.c:572) and surface blocks (r_surf.c:426-429) | Idea is direct; the base does not cover these two. |
| Q2 surface block 32-bit packed stores | 2 pixels per word instead of 4. The colormap lookup does not map to Xash's `BLEND_LM`/split light tables. |
| Q2 polyset | No gain over the base. |
| `cpy_mem` | Do not copy (no licence). Write our own; it is about 40 lines. |
| e3d in BASE/components/e3d (MIT): `light_batch`, `fill32`, `copy_block` | Usable MIT PIE examples, but see the encoding problem in 4.2. |

GPLv2-or-later code can go into the GPLv3 engine. The Half-Life SDK licence (free distribution only) still governs the game modules.

---------------------------------------------------------------------------------------------------
## 3. Memory precedents

### 3.1 XASH_LOW_MEMORY is the main trap for multiplayer [S]
UP engine/common/netchan.h:75-101, protocol.h:178-215, common.h:122-131, client.h:96, common/xash3d_types.h:72-81.

| | 0 | 1 | 2 (base today) |
|---|---|---|---|
| MULTIPLAYER_BACKUP | 64 | 64 | **4** ("breaks protocol in legacy mode, new protocol status unknown", netchan.h:88) |
| NUM_PACKET_ENTITIES | 256 | 64 | 32 |
| MAX_QPATH | 64 | 48 | **32** |
| MAX_MODELS / MAX_SOUNDS | 4096 / 2048 | 1024 / 2048 | 512 / 512 |
| MAX_RESOURCES | 8192 | 1024 | 1024 |
| MAX_CUSTOM / MAX_EVENTS | 1024 / 1024 | 512 / 128 | 32 / 128 |
| `sizeof(client_t)` [C] | 3,483,720 | **2,194,920** | 642,216 |
| `sizeof(netchan_t)` [C] | 394,912 | 67,232 | 67,232 |
| packet entity ring in multiplayer (cl_game.c:1007-1011, 340 B each [C]) | 5.3 MiB | **1.33 MiB** | small |

**Level 2 must not be used for the multiplayer client.** Its saving is what must be paid back: about 1.5 MiB for client_t and 1.3 MiB for the ring.
Use level 1 as the start, with an own profile: MULTIPLAYER_BACKUP 64, NUM_PACKET_ENTITIES 64, MAX_QPATH 64, MAX_MODELS 1024
(MAX_GOLDSRC_MODEL_BITS is 10, protocol.h:309), MAX_SOUNDS 1024, MAX_RESOURCES above 1024 (GoldSrc's list limit is 1280 from memory [N]).
The base's `LAKESHARK_XASH_EXTENDED_PACKET_HISTORY` doubles the ring; at level 1 that means 2.66 MiB, so turn it off there.

GoldSrc mode sizes entities as `GI->max_edicts + (maxclients-1)*15` (UP engine/client/parse/cl_parse.c:841): 900 + 465 = 1365 for 32 slots.
Unpaged at 3000 B that is 3.9 MiB, so the base's paging must stay. A server that sends an entity number above the limit is an error (cl_parse_gs.c:212).

### 3.2 Dreamcast fork (HEAD 4f3d5905, 16 MB, hardware renderer) [S]
| Commit | Measure | For us |
|---|---|---|
| 1028ffa9 | LRU eviction of studio model CPU data, dynamic model table | **Yes**, best idea here: many player/weapon models in CS |
| 9cd3b5b6 | packed `msurface_t` + piecewise BSP load | Loader exists in the base. Packing changes an ABI that client DLLs see: later |
| 44df6b87, e467c962, 0b841128 | drop unused extrasurf/alias/entity fields | Base has the extrasurf part |
| 08e34c49 | one shared `playermove_t` for client and server | Yes if a listen server is kept: 325,072 B each [C] |
| 488e2098 | zone header file/line only in debug | Small, easy |
| f52cc5af | remove unused image/sound loaders | Small (code size) |
| 305950fd | soft reboot on fragmentation | Fallback only |
| de1eb692 (raised by 2ef2fad9, dbb7b674) | MAX_CLIENTS 1, 256 sounds, 16 packet entities | **No**, single-player only |
| 242f4a29, a5d2088f | strip consistency checks and HTTP download | **No**, needed online |
| 5096b27d, f8d11ce5, VQ textures | use of video/sound RAM and PVR formats | Not applicable |

### 3.3 PSP port [S]
github.com/Crow-bar/xash3d-fwgs, branch `psp`, HEAD cae351f (2022-12-20), hardware `ref_gu` renderer. Useful limits: MULTIPLAYER_BACKUP 16,
NUM_PACKET_ENTITIES 32, MAX_CUSTOM_BASELINES 8 (engine/common/netchan.h:90-100); MAX_CHANNELS 128 + 20 dynamic (engine/client/sound.h:204);
MAX_STATIC_ENTITIES 256, MAX_DECALS 256 (common.h:141). bcf838c stores lightmaps at 1 byte per sample; da68591 MAXSTUDIOVERTS 1024; 122a110 keeps 8-bit
paletted textures; dc22f5c 2048 sentences. It shows a reduced backup of 16 was shipped, not that it works against GoldSrc servers [N].

### 3.4 Two savings specific to ref/soft [S for the fact, E for the gain]
- **Lightmaps can be 1 byte per sample.** `R_BuildLightMap` only uses `r+g+b` (UP ref/soft/r_surf.c:204). Storing luminance saves 2/3 of the lighting lump.
  Entity lighting still reads colour (ref/common/ref_light.c:300) and would become grey unless a coarse colour grid is kept.
- **World textures are 16-bit with 4 mips** although the source is 8-bit paletted. Palette storage saves half, at the cost of one more lookup when a surface
  is built (not per screen pixel, because spans read the surface cache). Turbulent/sky/alpha paths read textures directly and need their own handling.

---------------------------------------------------------------------------------------------------
## 4. PIE SIMD

### 4.1 Verified by compiling [C]
`-march=help` lists xesploop 1.0, xesppie 1.0, xespv 2.2. No C intrinsics were found; use inline or .S assembly.

| -march suffix | Vector esp.* | esp.lp.* | Silicon |
|---|---|---|---|
| none | rejected | rejected | |
| `_xesppie` | yes | yes | rev < 3 |
| `_xespv` | yes | rejected | |
| `_xesploop_xespv` | yes | yes | **rev >= 3 (ours)** |

The mapping to silicon is IDF components/soc/project_include.cmake:38-47 [S]. Predefined macros: `__riscv_xespv` 2002000, `__riscv_xesploop`, `__riscv_xesppie`.

**The two variants encode the vector instructions differently.** Same source, different words: `esp.vld.128.ip q0,a0,16` is 0x0201223b (xesppie) and 0x0311009f (xespv);
the same is true of every vector instruction sampled (load, store, zip, add, mul, and/or, compare, max, movx). Only `esp.lp.setup` is identical.
A PIE object built for v1.x is therefore wrong on v3.2.

Mnemonics are `esp.vzip.8`/`esp.vunzip.8` (not `esp.zip.8`). A z-span kernel and a 16-bit shift/mask conversion kernel assemble in both variants; they were
not executed. Test sources: scratchpad/render/pie/{t1,t2,t3,k1}.S.

### 4.2 Consequences for the base [S]
BASE/components/e3d/CMakeLists.txt:14-19 forces `_xesppie`, and its asm is guarded with `#if defined(__riscv_xesppie)`. On v3.2 this needs `_xesploop_xespv` and a changed guard.
In the game only e3d's text drawing is used, so this is a trap for reuse and for native_bench, not a crash of the current game path as far as was read. `ref.py` must add the suffix
to its own `-march`; IDF's flags do not reach it.

### 4.3 Context switches and interrupts [S]
- Lazy save: first use traps and saves the previous owner's registers (IDF components/riscv/vectors.S:232-257, FreeRTOS portasm.S). Using PIE in an ISR aborts.
- **IDF v5.5.6 has a bug**: `pie_save_regs`/`pie_restore_regs` (portasm.S about :261-326) skip q3 and swap SAR with FFT_BIT_WIDTH on restore. Fixed on release/v5.5 in
  51d5738ad7 (2026-10-28), also in v6.0. It matters only when two tasks **on one core** use PIE. Cherry-pick it, or keep one PIE task per core. Any linked library that uses PIE
  (esp-dsp, codecs) counts as a second user.
- e3d notes that PIE integer operands must be x8-x15; a hardware loop body needs a minimum length (comment citing the TRM in mem_cpy_p4.hpp) [N].

---------------------------------------------------------------------------------------------------
## 5. PPA scaling (IDF v5.5.6)

### 5.1 Facts [S]
- Scale = 8-bit integer + 4-bit fraction, **truncated to 1/16**; valid 1/16 <= s < 256 (ppa_srm.c:232-238, ppa_reg.h:774-794). Bilinear, no nearest-neighbour choice (ppa.rst:99).
- RGB565 in and out. Fractions are forced even only for YUV output (ppa_srm.c:307-315), so 1/16 steps hold for RGB565.
- Output buffer address and size must be cache-line aligned (128 B here). Input has no alignment rule. Output block must fit the picture (:249-253).
- Macro block 16x16 on old silicon, 32x32 on rev >= 3 (hal/ppa_ll.h:497-503). DIG-734 workaround is automatic (:160-182) and is not triggered by the sizes below [E].
- The driver invalidates whole output rows before the transfer. Letterbox bars drawn by the CPU must be written back first, and need drawing once per scanout buffer.
- Not usable with flash encryption when buffers are in PSRAM.

### 5.2 Exact factors for 1024x600
| Internal | Fill request | Hardware result | Aspect-true choice | Picture | Bars |
|---|---|---|---|---|---|
| 200x120 | 5.12 x 5.0 | 5.0625 x 5.0 = 1012x600 | 5.0 x 5.0 | 1000x600 | 12 px left and right |
| 256x144 | 4.0 x 4.1667 | 4.0 x 4.125 = 1024x594 | 4.0 x 4.0 | 1024x576 | 12 px top and bottom |
| 320x192 | 3.2 x 3.125 | 3.1875 x 3.125 = 1020x600 | 3.125 x 3.125 | 1000x600 | 12 px left and right |
| 400x240 | 2.56 x 2.5 | 2.5 x 2.5 = 1000x600 | 2.5 x 2.5 | 1000x600 | 12 px left and right |
| 512x300 | 2.0 x 2.0 | 1024x600 | 2.0 x 2.0 | 1024x600 | none |
| **256x150** (extra) | 4.0 x 4.0 | 1024x600 | 4.0 x 4.0 | 1024x600 | none |

256x150 and 512x300 are the only useful full-panel exact sizes. A 256-pixel row is 512 bytes, a multiple of the 128-byte cache line.
Width 256 needs the HUD-scale special cases in host_main.c (written for 200 and 320) to be extended.

### 5.3 PPA time [E]
IDF's own performance test requires more than 35 Mpixel/s on rev >= 3 and 21 Mpixel/s on older silicon (test_apps/main/ppa_performance.h: 1080p ARGB8888, scale 1). This is a test floor,
not a typical value. If time follows output pixels, 1024x600 takes at most about 18.6 ms ((614,400 + 37,000) / 35 M). A serial presenter that then waits for refresh would be capped at
about 30 FPS on a 60 Hz panel. RGB565 moves half the bytes, so it may be faster. A third scanout buffer (+1.17 MiB) or starting the PPA before the refresh wait removes the cap. **Measure this first.**

---------------------------------------------------------------------------------------------------
## 6. Budgets (all ESTIMATES except the byte sizes marked [C]/[S])

### 6.1 Memory, client-only multiplayer, 32 slots, 256x150, level-1 limits
| Item | Basis | MiB |
|---|---|---|
| Code + read-only data, XIP from PSRAM | author's "about 4 MiB" [A] | 4.0 |
| Two scanout buffers | 2 x 1,228,800 B [S] | 2.34 |
| colour, z, two draw buffers | 4 x 76,800 B [S] | 0.29 |
| Surface cache | 2 MiB target [S]; 0.44 MiB is the floor | 2.0 |
| Renderer tables, edges, spans, image table | from struct sizes [C] | 0.6 |
| `client_t` level 1 | 2,194,920 B [C] | 2.09 |
| clgame + cls + playermove | 259,880 + 101,128 + 325,072 B [C] | 0.65 |
| Packet entity ring | 64 x 64 x 340 B [C] | 1.33 |
| Entities, about 400 touched | 3000 B each [C]; count assumed | 1.14 |
| Model table | 1024 x 392 B [C] | 0.39 |
| Particles, beams, 64 temp entities | 56, 124, 3068 B each [C] | 0.42 |
| **Fixed part** | | **15.3** |
| World geometry, vis, clip, lighting | assumed, about 5,000 faces | 2.5-4 |
| World textures, 16-bit + mips | 128x128 = 43.7 KB each; 70-115 of them assumed | 3-5 |
| Studio geometry and animation | assumed; raw textures already cut (mod_studio.c:1110) | 3-5 |
| Studio skins, 16-bit | assumed | 1.5-2.5 |
| Sprites, HUD, fonts | assumed | 0.5-1 |
| Sounds with eviction | assumed | 1-2 |
| Client DLL, menu, files, console heap | assumed | 1 |
| Network, USB, SD, audio buffers in PSRAM | assumed | 0.3 |
| **Total** | | **about 28 to 36** |

It fits only at the low end, before fragmentation. The high end is about 4 MiB over. Cuts in order: surface cache 1 MiB (-1), 1-byte lightmaps, 8-bit world textures (-1.5 to -2.5),
entity history 32 with lazy `ph` (3000 to 1212 B, about -0.7 at 400 entities), LRU studio cache, smaller skin cap for player models. Raw voice channels cost 131 KB per speaker when used
(16384 stereo 32-bit samples, sound/s_main.c:1214): cap them.
**No map, model or sound files were available here; the assumed rows must be replaced with numbers from the user's own game files.**

Internal L2MEM: 768 KB - 256 KB cache = 512 KB, less IDF, Wi-Fi host driver, 72 KB main stack, IRAM code. Two 76,800 B buffers (150 KB) are plausible at 256x150, impossible at 512x300 (307,200 B each).

### 6.2 CPU, scaled from the author's 26.1 ms at 200x120 (assumes half the time is per pixel; assumption, not data)
| Size | Pixels vs 200x120 | Frame | FPS |
|---|---|---|---|
| 200x120 | 1.0 | 26 ms | 38 |
| 256x150 | 1.6 | 34 ms | 29 |
| 320x192 | 2.56 | 46 ms | 21 |
| 400x240 | 4.0 | 65 ms | 15 |
| 512x300 | 6.4 | 97 ms | 10 |

Not included: display DMA load (1024x600x2x60 = 73.7 MB/s), PPA traffic, audio, Wi-Fi, and 10-32 player models. Client-only play removes the local server.
The first four usually make it slower, the last makes it faster. Treat 256x150 at 20-30 FPS as a target to test, not a forecast.

---------------------------------------------------------------------------------------------------
## 7. Ranked next optimisations (effects are ESTIMATES)
| # | Work | Expected effect | Risk |
|---|---|---|---|
| 1 | Correct target: rev >= 3, 400 MHz, 250 MHz PSRAM, XIP from PSRAM, rotation 0, 256x150 x4 | Required; clean full-screen picture | Low |
| 2 | Own multiplayer memory profile replacing level 2 (3.1) | Required for GoldSrc protocol; costs about 3 MiB | Low-medium |
| 3 | Profile first, with display, audio and Wi-Fi on; measure PPA time | Decides 5-10 | Low |
| 4 | z buffer, then colour buffer, in internal RAM in normal builds | Large on z/studio/alpha; code exists in diagnostics | Low; needs 77-154 KB |
| 5 | Turn on PACK_BSP; LRU studio cache; entity history 32 | Lower load peak; several MiB on CS maps | Low-medium |
| 6 | Turn on RENDER_IRAM; add R_ScanEdges and surface blocks | Moderate, mostly fewer PSRAM fetch stalls | Low; IRAM limited |
| 7 | Presenter: third scanout or overlapped PPA; do pixel conversion on core 1 while core 0 starts the next frame | Removes possible 30 FPS cap and one join | Medium; one frame latency |
| 8 | Fill missing surfaces on both cores before the span pass | Good for turning, dynamic lights, firefights | Medium |
| 9 | 8-bit world textures, 1-byte lightmaps | 2-4 MiB | Medium |
| 10 | Studio triangles split by screen band over two cores | Good with many players | Medium-high |
| 11 | PIE for z spans, clears, copies, format conversion | Small at 256x150, larger at 512x300 | Medium; 4.1 and 4.3 apply |
| 12 | Native RGB565 rendering, no conversion pass | Small-moderate | High: touches all blending |

---------------------------------------------------------------------------------------------------
## 8. Not verified
- Any speed on real hardware, and all rows marked assumed in section 6.
- LCD-7B refresh rate and timings; free internal RAM once Wi-Fi, USB and audio run.
- PPA rate for RGB565 upscaling; whether time follows input or output pixels.
- Whether 16 or 32 backups work against real GoldSrc servers.
- Execution of the assembled PIE kernels.
- Real cstrike limits (edict count in liblist.gam, number of resources on public servers).
- Quality cost of grey entity lighting or 8-bit textures.
