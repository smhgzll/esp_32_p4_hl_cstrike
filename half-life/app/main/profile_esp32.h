#pragma once

#include <stdint.h>

int xash_surface_cache_can_grow(int current, int target);
int xash_surface_cache_must_shrink(void);  // platform_esp32.c; models or textures in use were dropped since the last call
// Runs fn over [0, count) on both cores, `chunk` items at a time (game task only).
typedef void (*xash_range_fn)(void *context, int begin, int end);
void xash_parallel_for(xash_range_fn fn, void *context, int count, int chunk);
// The same for work that neither reads nor writes the picture: on this core alone while core 1 has pieces to do.
void xash_parallel_beside(xash_range_fn fn, void *context, int count, int chunk);
// A piece of work for core 1, while the game task goes on. It starts when all pieces before `after` are done:
// xash_joined for one that needs nothing, xash_next_piece() for one that draws over all the others.
void xash_later(xash_range_fn fn, void *context, int begin, int end, unsigned after);
unsigned xash_next_piece(void);
void xash_wait_pieces(unsigned before);  // helps until all pieces before this one are done
int xash_line_short(void);               // core 1 has nothing to do, or soon
extern int xash_pending;                 // game task only, as all of these
extern int xash_serial;                  // for comparison: pieces are done at once
extern int xash_player_light;            // percent of full light that a player has at least
extern int xash_team_colors;             // players wear their team's color
extern unsigned xash_joined;             // changes when all pieces are done: what they used is free again
void xash_finish_pieces(void);
// The same with a copy of up to PIECE_DATA bytes that the piece gets as its context.
enum { PIECE_DATA = 32 };
void xash_later_with(xash_range_fn fn, const void *data, int size, int begin, int end, unsigned after);
// One that draws the view: it uses the depth, the spans and the surface cache.
extern unsigned xash_view_end;           // the pieces of the view are the ones before this
void xash_view_needed(void);             // waits for them, but not for the HUD and the conversion after them
static inline void xash_later_view(xash_range_fn fn, void *context, int begin, int end, unsigned after)
{
    xash_later(fn, context, begin, end, after);
    xash_view_end = xash_next_piece();
}
static inline void xash_work_needed(void) { if (xash_pending) xash_finish_pieces(); }
// dst[x] = major[src[x] >> 8] | minor[src[x] & 255] for each row; strides in pixels.
void xash_convert_screen(uint16_t *dst, int dst_stride, const uint16_t *src, int src_stride,
                         int width, int height, const uint16_t *major, const uint16_t *minor);
// The conversion of a game's frame goes on beside the next one. Before `src` is written again:
extern int xash_converting;  // game task only
extern unsigned xash_shown;  // the first piece after the conversion
extern unsigned xash_free;   // what draws the next picture starts after the pieces before this one
// Gives the drawn picture to the display without a copy. Returns the next one to draw on, or NULL: convert it then.
uint16_t *xash_exchange_picture(uint16_t *drawn, int width, int height);
void xash_finish_conversion(void);
static inline void xash_last_picture_needed(void) { if (xash_converting && xash_free == xash_shown) xash_finish_conversion(); }
static inline void xash_picture_needed(void)
{
    if (xash_converting) xash_finish_conversion();
    xash_work_needed();
}

#ifdef LAKESHARK_XASH_DIAGNOSTICS
#include <stddef.h>
#include <stdint.h>

enum xash_phase {
    PROFILE_SERVER, PROFILE_VIEW, PROFILE_AUDIO, PROFILE_MIX, PROFILE_DISPLAY,
    PROFILE_WORLD, PROFILE_ENTITIES, PROFILE_BLIT,
    PROFILE_SERVER_READ, PROFILE_SERVER_SIMULATION, PROFILE_SERVER_SEND,
    PROFILE_STUDIO_BONES, PROFILE_STUDIO_LIGHT, PROFILE_STUDIO_DRAW, PROFILE_STUDIO_CLIENT,
    PROFILE_PREDICT, PROFILE_RECEIVE, PROFILE_CLIENT_DLL, PROFILE_MUSIC,
    PROFILE_PHASES,
};
// Predicted commands and client player-move calls since the last report.
extern unsigned xash_predicted_commands, xash_client_player_moves;
// Player-move trace work: skipped brush entities, brush hull and hitbox hull traces.
extern unsigned xash_pm_skipped, xash_pm_brush, xash_pm_hitbox;

int64_t xash_profile_now(void);
void xash_profile_sample(enum xash_phase phase, int64_t elapsed);
// Microseconds spent in a phase of active games since the start.
uint64_t xash_profile_total(enum xash_phase phase);
void xash_profile_memory(unsigned char mode);
void *xash_spare_buffer(size_t size);     // NULL if it would leave too little memory
void *xash_profile_alloc_buffer(size_t size, int depth);
int xash_profile_surface_cache_size(int size);
int xash_surface_cache_size(int width, int height);  // LCD-7B
void xash_profile_request_surface_cache(unsigned char size_mib);
int xash_profile_surface_cache_changed(void);
extern unsigned xash_surface_cache_hits, xash_surface_cache_rebuilds;
extern int xash_bench_world_only, xash_bench_want_view;
void xash_bench_log_view(const float eye[3], const float angles[3],
                         float fov_x, float fov_y, const int viewport[4]);
void xash_benchmark_start(unsigned frames);

#define XASH_PROFILE(phase, call) do {                         \
    int64_t profile_start = xash_profile_now();                 \
    call;                                                      \
    xash_profile_sample(phase, xash_profile_now() - profile_start); \
} while (0)
#else
#define XASH_PROFILE(phase, call) do { call; } while (0)
#endif
