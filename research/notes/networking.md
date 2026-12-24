# Networking, protocol, discovery and Steam authentication

Date of this research: 2026-12-24.

| Name used here | Meaning |
|---|---|
| PIN | xash3d-fwgs commit 11ed246c885d710ca1682370c66ee6594ac2d25a (used by the port) |
| HEAD | xash3d-fwgs 519608b7 (2026-12-23), 188 commits after PIN |
| PORT | esp32p4-xash3d 049133d0; overlay = `half-life/app/main/CMakeLists.txt` |
| UI-PIN / UI-HEAD | mainui_cpp 8981066a (submodule at PIN) / a247761a (submodule at HEAD) |

Line numbers are PIN unless "HEAD" is written. Paths without a prefix are in xash3d-fwgs.
Labels: **[S]** verified in source, **[C]** measured by compiling with riscv32-esp-elf-gcc 14.2 (-O2, ESP-IDF 5.5 headers),
**[L]** verified live on 2026-12-24, **[N]** not verified. Nothing here was run on the board.

---

## 0. Decisive facts

1. The engine has a complete client for Xash protocol 49 and a usable client for GoldSrc protocol 48. The port compiles nearly all of it, but starts the engine with `-noip` and has no Wi-Fi code. [S]
2. The first real UDP send would overflow the 73,728-byte main task stack: `NET_SendLong` alone reserves 64,176 bytes. [C]
3. `XASH_LOW_MEMORY=2` keeps only 4 frames of history and 32 packet entities per frame. The header itself says "not for use in multiplayer" / "breaks protocol in legacy mode". It must be replaced by a custom limit set. [S]
4. The overlay compiles bzip2 out of `net_chan.c`. A GoldSrc server that sends a "BZ2" fragment causes `Host_Error`. [S]
5. Default upstream ticket mode is a RevEmu2013 emulator ticket. The port already removed the generator, but what is left sends a zero-length ticket, which ReHLDS rejects. [S]
6. Without a ticket: Xash 49 servers, and own LAN GoldSrc servers in `sv_lan 1`. With the broker: `sv_lan 0` GoldSrc servers in principle; VAC-secured ones are not verified.
7. The Valve UDP master `hl1master.steampowered.com` no longer resolves. Xash now uses a static HTTP list. [L]

---

## 1. Engine network layer

### 1.1 Start-up and cvars [S]

- `NET_Init` net_ws.c:1972 (HEAD 1977), `NET_Config` :1851 (1856), `NET_OpenIP` :1707 (1712), `NET_IPSocket` :1588 (1593), `NET_Shutdown` :2060 (2065).
- Command line: `-noip -noip6 -ip -ip6 -port -port6 -clientport -clientport6 -clockwindow -tos -loopback`.
- Cvars: `ip`, `ip_hostport`, `hostport` (27015), `ip_clientport`, `clientport`, `net_address`, the `ip6*` equivalents, `fakelag`, `fakeloss`, `net_resolve_debug`, `clockwindow`.
- Sockets open lazily in `NET_Config(true, ..)`. Each family opens a client AND a server socket: 2 sockets for IPv4, 4 with IPv6.
- PORT `host_main.c:282` passes `"-noip", "-noip6"`. Remove `-noip`; keep `-noip6`.

### 1.2 Sockets [S]

- `NET_MakeSocketNonBlocking` :154. `fcntl` only for Linux/PS4, otherwise `ioctl(FIONBIO)`; ESP-IDF supports this through its VFS wrapper.
- `NET_QueuePacket` :1340 (1345) polls `recvfrom` from the frame loop. No `select` for UDP. At 10-20 FPS all packets of a frame wait in the lwIP mailbox.
- Broadcast = `SO_BROADCAST` + `INADDR_BROADCAST`; IPv6 uses multicast ff02::1. IPv6 is optional at run time (`-noip6`) but its types must exist at compile time (they do in IDF).
- `NET_GetLong` :1226 (1231): split packets. GoldSrc 9-byte header, up to 5 parts; Xash 10-byte header. `NET_SendLong` :1451 (1456).
- `NET_HEADER_COMPRESSEDPACKET` (-3) is defined but not handled.
- HEAD changes in this file are small: protocol names (`COM_IsGoldSrcProtocol`) and IPv6 loopback as reserved address (33673e7e).

### 1.3 DNS [S]

- `getaddrinfo` (:278) runs in a pthread created with NULL attributes (:319, :487), one lookup at a time: `NET_StringToAdrNB`.
- The blocking `NET_StringToAdr` (:941) is still used in `CL_SendConnectPacket` (cl_main.c:1247), `CL_QueryServer_f` (:1890), the broker address and, at PIN only, in the server-list parser (masterlist.c:228). HEAD 6889d585 makes the list parser non-blocking.
- IDF default pthread stack is 3,072 bytes (`CONFIG_PTHREAD_TASK_STACK_SIZE_DEFAULT`). Raise it. A sufficient value is [N].
- Names that start with a digit are treated as numeric addresses and fail.

### 1.4 Netchan and compression [S]

| Function | PIN | HEAD |
|---|---|---|
| `Netchan_CreateFragments_` | net_chan.c:644 | 643 |
| `Netchan_FindBufferById` | 748 | 747 |
| `Netchan_CopyNormalFragments` | 1116 | 1119 |
| `Netchan_CopyFileFragments` | 1199 | 1202 |
| `Netchan_TransmitBits` | 1499 | 1517 |
| `Netchan_Process` | 1819 | 1837 |

- Xash 49 uses LZSS and an optional 64-bit cookie. GoldSrc uses munge + BZ2 (`CL_SetupNetchanForProtocol` cl_main.c:1698, HEAD 1736).
- PIN allocates `NET_MAX_FRAGMENT` (32 KB here) for EVERY incoming fragment (:772). A 1 MB file in 1 KB fragments would need about 32 MB. HEAD 88812dae allocates the real size. Must be taken over.
- PIN decompresses BZ2 to 64 KB and copies it to the message buffer (:1156). With `MAX_INIT_MSG 0x8000` that buffer is 32,816 bytes, so a large signon overflows it. HEAD f6759b07 bounds the copy.

### 1.5 Stack use, XASH_LOW_MEMORY=2 [C]

`CONFIG_ESP_MAIN_TASK_STACK_SIZE=73728` (PORT `sdkconfig.defaults:4`); `Host_Main` runs in that task.

| Function | Stack bytes |
|---|---|
| `HTTP_FileProcessStream` (net_http_xash.c:980) | 66,640 |
| `Netchan_CreateFragments_` | 65,616 |
| `Netchan_CopyNormalFragments` | 65,584 |
| `NET_SendLong` (reserved on every send) | 64,176 |
| `Netchan_TransmitBits` | 32,992 |
| `Netchan_Process` | 32,944 |
| `NET_QueuePacket` | 32,864 |
| `CL_ProcessFile` (cl_main.c:3210) | 32,864 |
| `CL_HandleTestPacket` (cl_main.c:2513) | 32,848 |
| `Netchan_OutOfBandPrint` | 8,304 |

- Out-of-band send ("getchallenge", "info 49"): 8,304 + 96 + 64,176 = 72,576 bytes. That leaves 1,152 bytes for `app_main`, the whole host frame and lwIP: overflow is practically certain.
- Normal send: `Netchan_TransmitBits` + `NET_SendLong` = about 97 KB: certain overflow.
- `CL_BatchResourceRequest` (cl_parse.c:394) and `CL_SendResourceList` (:681) also hold a `byte[MAX_INIT_MSG]` on the stack; read in source, not measured.
- Nobody has seen this yet, because with `-noip` all traffic takes the loopback path before `NET_SendLong`.
- Fix: static or heap buffers in PSRAM (the engine network code runs in one task; check each one for re-entry).
- Values come from my compiler flags; the port's own flags can change them a little.

### 1.6 HTTP [S]

- `engine/common/http/net_http_xash.c`: `HTTP_Run` :1254 (HEAD 1282), `HTTP_GetToMemory` :1335 (1363), `HTTP_AddDownload` :1289 (1317), `HTTP_AddCustomServer` :1557 (1585).
- Non-blocking TCP state machine, redirects, gzip through miniz, 64 KB buffer per connection, up to 5 connections, 45 s timeout, 4 MB limit for memory replies.
- HTTPS only with `XASH_MBEDTLS` and a `cacert.pem` (net_http_tls.c:20,30). The port builds without it: `http://` only. The server list is available over plain http.

### 1.7 What ESP-IDF / lwIP must supply

| Need | State |
|---|---|
| socket, bind, sendto, recvfrom, ioctl(FIONBIO), getsockname, SO_BROADCAST, SO_REUSEADDR, IPV6_V6ONLY | present in IDF 5.5 [S]; net files compile cleanly [C] |
| getaddrinfo + pthread + mutex | present; raise the pthread stack |
| non-blocking TCP connect, select, getsockopt(SO_ERROR) | present; used by HTTP and the broker client |
| `gethostname` | port stub returns "lakeshark" (`platform_esp32.c:197`); acceptable |
| `CONFIG_LWIP_UDP_RECVMBOX_SIZE` | default 6 (range 6-64) -> 32 or 64 |
| `CONFIG_LWIP_MAX_SOCKETS` | default 10 -> 16 |
| `CONFIG_LWIP_IP4_REASSEMBLY` | default n -> y (large UDP datagrams) |
| Wi-Fi: esp_netif, event loop, esp_wifi_remote + esp_hosted for the C6 | not in the port at all [S]; behaviour on the board [N] |

Only one source patch is needed for lwIP itself, and the port has it: `WSAsize_t` -> `socklen_t` in `platform/posix/net.h` (overlay :38).

### 1.8 Upstream fixes after PIN that a network client needs [S]

The port will parse data from untrusted servers, so these are required, not optional.

| Commit | Change |
|---|---|
| 88812dae | allocate incoming fragments by real size |
| cdcb29aa | reject overlapping fragments, negative bit positions |
| f6759b07 | bound BZ2 output |
| fd230fdb, c5699f50 | ignore files the client did not ask for (`CL_IsFileRequested`) |
| 6435ec2f | check baseline count/index, cap entities per frame |
| 3b7d3dd3 | no delta from before the start of the entity buffer |
| 5cba0caa | bound sound index |
| 5d4dc81e | bound voice decode |
| 857d5f37 | more commands blocked for server stufftext |
| d3c50195, 9878a998 | file name sanitising; customisations limited to decals |
| b9cf8ebf | answer A2S_INFO challenge in the browser |
| 6889d585 | non-blocking server-list resolver |
| 33673e7e, ad216f43, 4dfb5264, 5de2a373, e7d859ef | smaller fixes |
| cef200d8 | GoldSrc WON protocols 45/46 (renames `PROTO_GOLDSRC` to `PROTO_GOLDSRC_STEAM`); not needed, but makes later merges easier |

Moving the pin to HEAD is cleaner than 15+ backports, but every `adapt()` text match in the overlay must then be checked. That cost is [N].

---

## 2. GoldSrc protocol 48

### 2.1 Where it is [S]

| Part | PIN | HEAD |
|---|---|---|
| `CL_SendGetChallenge` | cl_main.c:1371 | 1391 |
| `CL_Challenge` (detects "A00000000") | 2685 | 2867 |
| `CL_SendConnectPacket` | 1247 | 1267 |
| `CL_SendGoldSrcConnectPacket` | 1206 | 1209 |
| `CL_WriteSteamTicket` | 1180 | 1183 |
| `CL_ClientConnect` | 2576 | 2758 |
| `CL_StringToProtocol` / `CL_Connect_f` | 1486 / 1511 | 1512 / 1549 |
| `CL_ParseGoldSrcServerMessage` | parse/cl_parse_gs.c:548 | 559 |
| `CL_ParsePacketEntitiesGS`, `CL_DeltaEntityGS`, `CL_FlushEntityPacketGS` | cl_parse_gs.c:286, 200, 157 | 294, 200, 157 |
| `CL_ParseSoundPacketGS`, `CL_ParseSpawnStaticSound` | cl_parse_gs.c:452, 510 | 463, 521 |
| `Delta_ReadGSFields` / `Delta_WriteGSFields` / `Delta_ParseTableField_GS` | net_encode.c:1531 / 1537 / 2091 | 1512 / 1518 / 2040 |
| munge | engine/common/munge.c | same |

Shared parsers (`CL_ParseServerData`, `CL_ParseResourceList`, `CL_SendConsistencyInfo`, voice, cvar query) branch on `proto` in `parse/cl_parse.c`.

### 2.2 How the user selects it [S]

- `connect <host[:port]> [49|current|gs|goldsrc]`. HEAD adds `48`, `46|won`, `45|won45`.
- Plain `connect <host>` also works: the client always sends "getchallenge steam" and switches to GoldSrc when the reply is "A00000000".
- The server browser passes the protocol: `connect "<ip>" "gs"` (UI-PIN ServerBrowser.cpp:762).

### 2.3 Implemented / missing [S]

Implemented: challenge, connect, munge, BZ2, split packets, delta tables, entities, events, sounds, movevars, temp entities, user messages, resource list, consistency, file download over netchan, logo upload, Opus voice, cvar queries, HLTV messages.

Gaps found in source:
- delta `offset` baseline selection has a FIXME (cl_parse_gs.c:236, `CL_DeltaEntityGS`);
- fallback directory TODO (`CL_ParseExtraInfo` :24);
- `svc_goldsrc_timescale` is read and ignored (:676);
- PIN has no reply to an A2S_INFO challenge from browser queries;
- an entity index >= `clgame.maxEntities` is a `Host_Error` (:212); the port's `DEFAULT_MAX_EDICTS=900` (overlay :1166) can be too low for a server with more edicts.

Upstream documentation (`Documentation/goldsrc-protocol-support.md`) warns that some servers treat Xash clients as "fake clients" and kick or ban them.

Client identity that upstream sends:
- the name gets the prefix "[Xash3D]" (`cl_advertise_engine_in_name`, default 1). Keep it: it is honest.
- a server query for `sv_version` is answered with a fixed GoldSrc string "1.1.2.2/Stdio,48,10211" (cl_parse.c:2095). Project decision needed: this claims to be another engine. Recommendation: answer truthfully or with "Bad CVAR request".

### 2.4 Port overlay changes that matter

| Overlay | Effect on network play | Action |
|---|---|---|
| net_chan.c :232, `#if !XASH_DEDICATED` -> `&& !LAKESHARK_XASH_CLIENT` | removes bzip2 and `Netchan_UpdateProgress`; "BZ2" data -> `Host_Error` (:672, 847, 993, 1169, 1328) | link bzip2, undo |
| cl_main.c :234-236, generator call -> `return;` | no emulator ticket (good), but ticket length is 0 | see section 3 |
| `XASH_LOW_MEMORY=2` :1162 | see 2.5 | own limit set |
| cl_frame.c/cl_game.c :257-391 (history 32, entity ring x2) | compatible; ring logic was changed at :391, re-check with new limits | review |
| cl_parse.c :453-474 | useful fixes; "resource exists" shortcut only for a local client | keep |
| sv_init.c: `xash_release_retail_menu()`, edict free, sound trim | only runs for a LOCAL server start. On a remote connect the menu stays in PSRAM | call it from `CL_ParseServerData` |
| voice_stub.c | `Voice_Init` returns false, incoming voice is parsed and dropped | keep first |

### 2.5 Limits reduced by XASH_LOW_MEMORY=2 [S]

| Limit | Normal | LM=2 | File | Breaks remote servers? |
|---|---|---|---|---|
| MULTIPLAYER_BACKUP | 64 | 4 | netchan.h:89 | YES. Prediction and command history only 4 deep |
| CL_UPDATE_BACKUP | 64 in MP | 4 (fixed) | client.h:96, cl_game.c:1007, cl_parse.c:25 | YES. `CL_ValidateDeltaPacket` (cl_frame.c:683) accepts deltas at most 2 packets old, so about 100 ms at `cl_updaterate 20`; otherwise constant full updates |
| NUM_PACKET_ENTITIES | 256 | 32 | netchan.h:91 | YES on busy maps (ring 128, or 256 with the port option) |
| MAX_VISIBLE_PACKET | 2048 | 128 | protocol.h:190 | YES. GoldSrc allows 256 per frame; PIN writes past `flags[]` above 128 = memory corruption |
| MAX_CUSTOM_BASELINES | 64 | 8 | netchan.h:92 | YES. PIN reads up to 63 into 8 slots = overflow; HEAD errors out |
| MAX_INIT_MSG | 0x30000 | 0x8000 | net_ws.h:40 | YES if the signon is over 32 KB. GoldSrc allows 64 KB |
| MAX_QPATH | 64 | 32 | common/xash3d_types.h:76 | YES. Cuts long model/sound/event names and `cls.servername` (client.h:570) |
| MAX_CUSTOM | 1024 | 32 | protocol.h:195 | YES. Extra files above 32 are lost, late ones -> `Host_Error` |
| MAX_EVENTS | 1024 | 128 | protocol.h:192 | Possible; GoldSrc allows 256 |
| MAX_MODELS / MAX_SOUNDS | 4096 / 2048 | 512 / 512 | protocol.h:193 | GoldSrc: equal to its limit. Xash 49 servers can exceed it |
| MAX_RESOURCES | about 8192 | 1024 | protocol.h:199 | only the client's upload list; fine |
| NET_MAX_FRAGMENT | 65535 | 32768 | netchan.h:93 | fine for remote play (fragments are about 1 KB) |
| MAX_DECALS | 512 | 256 | common.h:129 | decal index is clamped: wrong image, no crash |
| MAX_STATIC_ENTITIES | 3096 | 32 | common.h:130 | extra static entities skipped with a message |
| DLIGHTS/ELIGHTS/RENDER_DECALS, NET_TIMINGS, console size | - | - | protocol.h:196, cl_netgraph.c:24, console.c:47 | visual/UI only |

`XASH_LOW_MEMORY=1` is not enough: it still has 8 baselines, 0x8000 init message, 128 events and MAX_QPATH 48.

### 2.6 Proposed limit set and its cost [C]

MULTIPLAYER_BACKUP 32 with `CL_UPDATE_BACKUP` = 32 in multiplayer, NUM_PACKET_ENTITIES 64, MAX_VISIBLE_PACKET 256, MAX_CUSTOM_BASELINES 64, MAX_EVENTS 256, MAX_MODELS 1024, MAX_SOUNDS 1024, MAX_CUSTOM 1024, MAX_RESOURCES 2048, MAX_INIT_MSG 0x10000, NET_MAX_FRAGMENT 65535, MAX_QPATH 64.

| Item | LM=2 | Proposed |
|---|---|---|
| client_t | 642,216 | 1,613,384 |
| client_static_t | 100,600 | 167,192 |
| clgame_static_t | 251,688 | 268,584 |
| net_ws.c static data | 296,232 | 591,424 |
| packet entity ring (BACKUP x NUM x 340) | 43,520 (87,040 with port option) | 696,320 |

Sum of the difference: about 2.0 MB of PSRAM. Not included: other tables that depend on MAX_QPATH or MAX_MODELS outside these structures, and `sv_client_t` (91,296 -> 156,832 per local client).
About 590 KB of net_ws.c data is loopback/split buffers; loopback is only needed for a local server, so it can be allocated on demand.
MAX_INIT_MSG 0x10000 also doubles the stack buffers (`Netchan_TransmitBits` 65,760, `Netchan_Process` 65,712, `NET_QueuePacket` 65,632), so the stack fix must come first.
With backup 32 at 20-30 updates/s the delta window is about 1 s or more; backup 16 still gives about 0.5 s and saves about 0.7 MB.

---

## 3. Steam authentication

Rule of the project: no authentication bypass, no VAC bypass, no emulator tickets.

### 3.1 Upstream default (must stay disabled) [S]

- Cvar `cl_ticket_generator`, default `"revemu2013"` (cl_main.c:100, same at HEAD). It generates a RevEmu2013 emulator ticket with `3rdparty/MultiEmulator`.
- `"null"` sends 512 zero bytes (:1188). `"steam"` uses the broker (:1285).
- **Fallback hazard:** if the broker is not connected, `SteamBroker_InitiateGameConnection` returns false and the code continues to the generator path (:1285-1297; HEAD :1305-1317). "steam" alone is therefore not a safe setting.
- Port today: generator include and call removed (overlay :234-236). Default path sends 0 bytes.

Required policy: never compile MultiEmulator; default `"steam"`; if the broker fails, stop with a clear message and send no connect packet; allow the blank blob only for a private-LAN address and only after a user choice.

### 3.2 Steam API Broker [S]

- Engine side: `engine/client/cl_steam.c` (`SteamBroker_Frame` :485, `_InitiateGameConnection` :445, `_ProcessFrame` :213), cvar `cl_steam_broker_addr` default `127.0.0.1:27420` (:48). Non-blocking TCP, IPv4 only. Documentation: `Documentation/extensions/steam-broker.md`.
- Program: https://github.com/FWGS/steam-broker, Rust, v0.3.0, last commit b716b381 (2026-06-08). **It has no licence file**, so we must not redistribute it; users get it themselves. It links Valve's proprietary `libsteam_api.so`.
- Protocol: "SBRK" + u16 length + text payload: `sb_gamedir`, `sb_connect <ip:port> <server_steamid> <secure> <challenge>`, `sb_disconnect`, `sb_terminate`. Reply: challenge, SteamID, ticket (max 2,048 bytes).
- It calls the real `ISteamUser::InitiateGameConnection` with the app id of the game directory (valve 70, cstrike 10). This is a genuine ticket from the user's own account, not an emulator.
- PC needs: Linux (this program), Steam client running and logged in, account that owns the app. Valve's SteamAPI_Init documentation states the same conditions: running client, same OS user, licence for the app id.
- Listens on 127.0.0.1 by default; for the board, start it with the PC's LAN address as argument. The TCP link has no encryption and no login: limit it with a firewall to the board's address.
- Robustness: a second `sb_connect` without `sb_disconnect` ends in "session not active" (broker.rs:294) and a restart. Send `sb_disconnect` before each retry.
- HEAD adds a check before using the ticket (`broker_wait` and protocol = Steam).
- Third party: Deoroot/Steam-Broker-Xash3D-MSR (Windows, C++, no licence; README only, source not checked).

The PC only issues the ticket. The game still runs on the board and talks to the server directly.

### 3.3 Which servers need a ticket (ReHLDS commit 8305936, rehlds/engine/sv_main.cpp about 2455-2490) [S]

- Zero-length ticket: rejected with "STEAM certificate length error!", also with `sv_lan 1`. **So the port's current behaviour is rejected by every ReHLDS server.**
- `sv_lan 0`: the ticket must pass Steam; otherwise "STEAM validation rejected".
- `sv_lan 1`: a failed Steam check is accepted, but the client must be in the same private network.
- Steam can also deny later (no licence, not logged on, ...).
- Valve's own HLDS binary is closed source; the same behaviour is assumed [N].

### 3.4 What we can legitimately join

| Server | No ticket | Broker |
|---|---|---|
| Xash3D 49 (LAN or Internet) | yes, there is no Steam check | not used |
| Own HLDS/ReHLDS on the LAN, `sv_lan 1` | expected yes, with the blank blob (no false identity) [N live] | yes |
| Internet GoldSrc, `sv_lan 0`, not VAC-secured | no | expected yes [N] |
| Internet GoldSrc, VAC-secured | no | not verified. The board runs no VAC module; the server or Steam may refuse or remove it. No workaround will be made |
| Servers that accept emulator tickets (DProto/ReUnion) without Steam | not used by this project | join only with a genuine ticket |

---

## 4. Server discovery

### 4.1 LAN [S]

- `localservers` -> `CL_LocalServers_f` cl_main.c:1845 (HEAD 1890): broadcast "info 49" to ports 27015-27024, plus IPv6 multicast.
- This finds only Xash 49 servers, at PIN and HEAD. GoldSrc LAN servers need an extra A2S_INFO broadcast ("TSource Engine Query"); this is a small addition for us.

### 4.2 Internet, Xash [S]

- `engine/common/masterlist.c`. The only built-in source is `http://xash.su/server-list` (`NET_InitMasters` :758/:772; HEAD :767/:781).
- Request: `GET <base>/v1/servers/<gamedir>` (`NET_MasterStaticQuery` :302). Reply is text: `ip <addr>` = protocol 49, `gs <addr>` = protocol 48. The engine then queries each address itself. Format: `Documentation/protocol/http-server-list.md`; list repository: FWGS/server-list (AGPL-3.0).
- UDP masters still work if configured (`xashcomm.lst`: `master`, `master6`, `mastergs`, `masterstatic`), but the source calls them deprecated and builds in none.
- UDP query (`NET_BuildMasterServerScanRequest` :58): "1\xFF0.0.0.0:0\0" + infostring `gamedir`, and for 49 also `clver nat commit branch os arch buildnum key`.

### 4.3 Valve

- `hl1master.steampowered.com` and `hl2master.steampowered.com` have no address [L]. No UDP master query could be sent.
- Replacement: Steam Web API `IGameServersService/GetServerList/v1` with `key`, `filter` (for example `\appid\10`), `limit`. Without a key: HTTP 403 [L]. Valve's page for this interface does not document the method; steamapi.xpaw.me lists it as undocumented with `key` required. Support for GoldSrc results with a key: [N].
- Consequence: optional feature with the user's own key, stored on the SD card, never shipped in the firmware. It needs HTTPS (mbedTLS), or a small helper on the PC.

### 4.4 Live results, 2026-12-24 about 13:03-13:10 UTC [L]

| Check | Result |
|---|---|
| DNS hl1master, hl2master | no address (hl1master NXDOMAIN through DNS-over-HTTPS) |
| DNS ms.xash.su, mentality.rip | no address: old Xash UDP masters are gone |
| http://xash.su/server-list/v1/servers/valve | HTTP 200, 288 bytes, 5 `ip` + 4 `gs` |
| http://xash.su/server-list/v1/servers/cstrike | HTTP 200, 1,108 bytes, 9 `ip` + 35 `gs`, generated 12:41:46 UTC |
| A2S_INFO to one listed `gs` server | reply in 213 ms, 143 bytes, protocol 48, cstrike, 7/25 players, VAC flag 1, 1.1.2.7/Stdio, no challenge |
| "info 49" to one listed `ip` server | reply in 70 ms, 142 bytes, protocol 49, map crossfire, maxcl 32, gamedir valve |
| GetServerList without key | HTTP 403 |

---

## 5. A2S and the server browser

### 5.1 Engine [S]

- A2S_INFO reply: `CL_ParseGoldSrcStatusMessage` cl_main.c:2134 (HEAD 2333), format 'I' and old 'm'. Xash reply: `CL_ParseStatusMessage` :2063 (2108). Both go to the menu.
- A2S_PLAYER / A2S_RULES: `CL_NetRequestSend` :2261 (2461), `CL_NetRequestPlayers` :2371 (2553), `CL_NetRequestRules` :2404 (2586), with challenge (`CL_NetRequestChallenge` :2325 / 2501).
- NetAPI for menu and client.dll: `NetAPI_SendRequest` dll_int/cl_game.c:3377 (3370): PING, RULES, PLAYERS, DETAILS, up to 64 requests (`common/com_model.h:583`). SERVERLIST is not supported.
- A2S_INFO challenge for browser queries only at HEAD (`CL_ServerQueryTrack` :2262). At PIN, servers that ask for a challenge never appear in the list.

### 5.2 mainui at 8981066a [S] (`3rdparty/mainui/menus/`)

| Feature | Where | Notes |
|---|---|---|
| Internet list | ServerBrowser.cpp:943-997 | runs `internetservers <filter>` |
| LAN list | :384, :951, :461 | same menu with `m_bLanOnly`; runs `localservers` |
| Tabs | :1211-1214 | Direct, NAT (hidden, deprecated), Favorites, History |
| GoldSrc | :1264, :1358-1373 | not a tab: a protocol filter (Xash3D 49 / GoldSrc 48 / All) and a selector in "Add server" |
| Favourites | :773-808, file `favorite_servers.lst` :1464, :1512 | a server added by address is stored with `favorited=false` (:1102) and is NOT saved (:884) until marked as favourite |
| History | :733-760, `history_servers.lst` | about 20 entries |
| Password | :712-722, dialog :1226-1255 | sets cvar `password` |
| Filters | :1284-1380 | ping, empty, full, map, protocol |
| Direct address | :1063-1125 | host name allowed (blocking DNS) |
| Server details | ServerInfo.cpp:358-364 | ping, players, rules through NetAPI |
| Progress/download | ConnectionProgress.cpp | progress bar, `http_skip`, disconnect |
| Network presets | ConnectionWarning.cpp:80-92 | sets `cl_cmdrate`, `cl_updaterate`, `rate` |

- Only servers with the same gamedir are shown (:1524), so CS servers need the game started as `cstrike`.
- UI-HEAD measures latency with NetAPI pings (035bf89) and fixes the layout on small screens.
- The port builds all `menus/*.cpp` (`components/mainui/CMakeLists.txt`), so the browser is already in the firmware. It cannot work today because of `-noip`.
- Missing in the menu for us: Wi-Fi setup, broker address and state, "blank ticket on LAN" switch.

---

## 6. What a client must handle to stay connected [S]

HEAD lines in cl_parse.c: `CL_ParseServerData` 791, `CL_BatchResourceRequest` 394, `CL_StartResourceDownloading` 521, `CL_SendConsistencyInfo` 1550, `CL_RegisterResources` 1705, `CL_ParseConsistencyInfo` 1790, `CL_ParseResourceList` 1870, `CL_ParseVoiceData` 1924, `CL_ParseCvarValue` 2129.

- **Resource list:** `CL_ParseResourceList` cl_parse.c:1829 -> consistency info :1749 -> `CL_StartResourceDownloading` :523 -> `CL_BatchResourceRequest` :394 -> `CL_PrecacheResources` cl_main.c:3455 -> `CL_RegisterResources` cl_parse.c:1669 -> "spawn". A missing file marked fatal disconnects.
- **Map check:** a different map CRC disconnects in `CL_ParseServerData` :771.
- **Consistency:** `CL_SendConsistencyInfo` :1514 sends the MD5 of files or the model bounds. The SD card needs the original, unmodified files. A missing model with "specify bounds" is a `Host_Error`. Converted or reduced assets must live beside the originals; the reply must always describe the file really in use, never a pretended value.
- **Cost:** MD5/CRC of files from SD during connect can be slow. Time on the board and the server timeout: [N].
- **Fast download:** `svc_resourcelocation` -> `CL_ParseResLocation` -> `HTTP_AddCustomServer`. Files go to `<gamedir>_downloads`. `https://` URLs fail without mbedTLS; the engine then falls back to netchan download ("dlfile"), which needs commit 88812dae.
- **Cvars:** `cl_allowdownload`, `cl_allowupload`, `cl_download_ingame` (cl_main.c:36-38).
- **Voice:** `svc_voiceinit` :1863 and `svc_voicedata` :1877 must be parsed (they are); playing is optional. The stub is fine. Real voice needs Opus and Opus Custom.
- **Custom decals:** other players' logos arrive as `svc_customization` (:599) and "!MD5" files. The server can ask for our list (`svc_resourcerequest` :710); an empty list is a valid answer. Recommendation: `cl_allowupload 0` first.
- **Cvar queries:** `CL_ParseCvarValue` :2082 must answer; see 2.3 for `sv_version`.
- **Game code:** CS needs its own client module (cs16-client); the port embeds only the Half-Life client. Not part of this note.

---

## 7. Change list, in order

1. **Stack:** move the large buffers of 1.5 to static/PSRAM memory. Without this the first packet crashes.
2. **Wi-Fi:** bring up the C6 (esp_hosted / esp_wifi_remote), esp_netif, DHCP and credentials before `Host_Main`; turn Wi-Fi power save off for play. sdkconfig: UDP mailbox 32-64, 16 sockets, IPv4 reassembly, larger pthread stack.
3. **Engine arguments:** remove `-noip` (host_main.c:282), keep `-noip6`.
4. **Upstream:** move the pin to HEAD, or take the commits of 1.8.
5. **Limits:** own limit set (2.6) instead of plain `XASH_LOW_MEMORY=2`; allocate loopback buffers only for a local server; raise the edict limit for remote play.
6. **Remote connect path:** release the menu, old edicts and sound cache on `CL_ParseServerData` too, not only in `sv_init.c`.
7. **Test 1:** protocol 49 against an own Xash server on the LAN by direct `connect`.
8. **bzip2:** add the library, undo the `net_chan.c` overlay change.
9. **Ticket policy:** no MultiEmulator, default "steam", no fallback, blank blob only for private-LAN servers after a user choice; `sb_disconnect` before retry.
10. **Test 2:** own ReHLDS with `sv_lan 1`, then the broker against an own `sv_lan 0` server, before any public server.
11. **Server browser:** HTTP list, A2S challenge fix, GoldSrc LAN broadcast, save manually added servers, Wi-Fi/broker settings page.
12. **Downloads:** fastdl over http to SD, then optional mbedTLS; optional Steam Web API list with the user's own key.
13. **Voice** last.

---

## 8. Not verified

- Anything on the board: Wi-Fi throughput and latency through the C6, frame rate with networking, stack use with the port's exact compiler flags, free PSRAM after +2.0 MB.
- A real join to any server (no connect packets were sent; only one A2S_INFO and one "info 49" query).
- The broker at run time, and whether VAC-secured or anti-cheat servers accept this client even with a genuine ticket.
- Valve HLDS (closed source); conclusions about `sv_lan` come from ReHLDS.
- GetServerList content with a valid key.
- How well the port's overlay applies to HEAD.

## 9. Sources

- Local checkouts in `/mnt/Games/Projects/esp_32_p4_hl/research/repos/`; ESP-IDF v5.5.6 source (Kconfig defaults).
- https://github.com/FWGS/steam-broker, https://github.com/FWGS/MultiEmulator, https://github.com/FWGS/server-list, https://github.com/FWGS/mainui_cpp, ReHLDS (sv_main.cpp, sv_steam3.cpp)
- https://partner.steamgames.com/doc/api/steam_api, https://partner.steamgames.com/doc/webapi/IGameServersService, https://steamapi.xpaw.me/IGameServersService
