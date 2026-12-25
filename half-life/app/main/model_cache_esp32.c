/* Studio models, sprites and the textures of the map on demand.

   A server lists every weapon, player and effect it might ever use: Counter-Strike's 130 models and 750 sprite
   frames take about 60 MB when they are all loaded, on a board with 32. So a map load only reads each file's
   header. Geometry, skins, sprite frames and single animation sequences are read when they are first used and
   dropped again, least recently used first, when an allocation does not fit.

   Animations are most of a player model (2 of 2.4 MB). Each sequence becomes a file of its own to the code that
   draws: seqdesc.seqgroup > 0 is the engine's old mechanism for animations in separate files, which the game
   modules ask the engine to load through Cache_Check and LoadCacheFile.

   The textures of a map are loaded with it, but the renderer only reads them to compose a lit surface for its
   surface cache. They can be dropped too, and come back from the WAD or BSP file. */
#include "common.h"
#include "client.h"
#include "mod_local.h"
#include "platform.h"
#include "sprite.h"
#include "studio.h"
#include "wadfile.h"
#include "imagelib/imagelib.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "xash_esp32.h"
#include <stdlib.h>

/* Never dropped: what a draw call may hold pointers to (player, gait, weapon, shield, the blended sequences). */
enum { KEEP_LAST = 12, IDLE_FRAMES = 150 };
enum { ROOM_FOR_MODELS = 5 * 1024 * 1024 };
enum { MAX_TEXTURES = 2048 };  // of the renderer, see compile_ref_soft.py

typedef struct {
    uint32_t used, frame;      // order of the last use, and the host frame it happened in
    uint16_t width, height;    // sprites: the first frame
    bool lazy, skins;          // the file can be read again; skins are loaded
    bool overview;             // a map picture, cut into sprite frames
} slot;

typedef struct sequence_s {
    struct sequence_s *next, **link;
    cache_user_t *user;
    uint32_t used, frame;
    int64_t data[];
} sequence;

/* Where a model's sequences are: behind its cache_user_t array in the same allocation. */
typedef struct { uint32_t offset, size, group; } source;

/* A texture of the map: where it is in the BSP file's texture lump, or in a WAD file when size is 0. */
typedef struct {
    uint32_t used, frame, offset, size;
    enum { NOT_CACHED, PRESENT, DROPPED } state;
    bool water;
} picture;

static slot slots[MAX_MODELS + MAX_CLIENT_SPRITES];
static picture pictures[MAX_TEXTURES];
static bool textures_ready;  // of this map
static bool read_ahead;      // still to do for this map
static sequence *sequences;
static uint32_t uses = 1;  // 0 in an item: not used yet
static unsigned loaded, reloads;

static slot *slot_of(const model_t *mod)
{
    int count;
    const model_t *known = Mod_CacheModels(&count);
    if (mod >= known && mod < known + MAX_MODELS) return &slots[mod - known];
    if (mod >= clgame.sprites && mod < clgame.sprites + MAX_CLIENT_SPRITES) return &slots[MAX_MODELS + (mod - clgame.sprites)];
    return NULL;
}

static model_t *model_at(int index)
{
    int count;
    model_t *known = Mod_CacheModels(&count);
    if (index >= MAX_MODELS) return &clgame.sprites[index - MAX_MODELS];
    return index < count ? &known[index] : NULL;
}

/* A failed engine allocation ends in Sys_Error. Find out first: the caller goes back to the menu instead. */
static void *room(poolhandle_t pool, size_t size)
{
    void *probe = xash_engine_malloc(size + 256);
    if (!probe) return NULL;
    free(probe);
    return Mem_Malloc(pool, size);
}

/* ---- Dropping */

static void link_sequence(sequence *seq)
{
    seq->next = sequences;
    seq->link = &sequences;
    if (sequences) sequences->link = &seq->next;
    sequences = seq;
}

static void drop_sequence(sequence *seq)
{
    seq->user->data = NULL;
    *seq->link = seq->next;
    if (seq->next) seq->next->link = seq->link;
    Mem_Free(seq);
    --loaded;
}

static void drop_model(model_t *mod, slot *at)
{
    if (mod->type == mod_studio) {
        const cache_user_t *first = (const cache_user_t *)mod->submodels;
        const studiohdr_t *header = mod->cache.data;
        for (sequence *seq = sequences, *next; first && seq; seq = next) {
            next = seq->next;
            if (seq->user >= first && seq->user <= first + header->numseq) drop_sequence(seq);
        }
        CL_FreeModelRemaps(mod);
        if (at->skins) ref.dllFuncs.Mod_ProcessRenderData(mod, false, NULL, 0);
        mod->submodels = NULL;
        mod->textures = NULL;
        mod->numtextures = 0;
    } else {
        Mod_SpriteUnloadTextures(mod->cache.data);
    }
    mod->cache.data = NULL;
    Mem_EmptyPool(mod->mempool);
    at->skins = false;
    --loaded;
}

void xash_ref_R_DropTexture(int texnum);  // compile_ref_soft.py

static void drop_picture(int texnum)
{
    xash_ref_R_DropTexture(texnum);
    pictures[texnum].state = DROPPED;
    --loaded;
}

bool xash_model_cache_drop(bool idle_only)
{
    int oldest = -1, oldest_picture = -1;
    uint32_t age = 0;
    sequence *oldest_sequence = NULL;
    if (loaded <= KEEP_LAST) return false;
    for (int i = 0; i < (int)ARRAYSIZE(slots); ++i) {
        const model_t *mod = slots[i].lazy ? model_at(i) : NULL;
        if (!mod || !mod->cache.data || uses - slots[i].used < age) continue;
        age = uses - slots[i].used;
        oldest = i;
    }
    for (sequence *seq = sequences; seq; seq = seq->next) {
        if (uses - seq->used < age) continue;
        age = uses - seq->used;
        oldest_sequence = seq;
    }
    for (int i = 0; i < MAX_TEXTURES; ++i) {
        if (pictures[i].state != PRESENT || uses - pictures[i].used < age) continue;
        age = uses - pictures[i].used;
        oldest_picture = i;
    }
    if (oldest_picture < 0 && !oldest_sequence && oldest < 0) return false;
    const uint32_t frame = oldest_picture >= 0 ? pictures[oldest_picture].frame :
                           oldest_sequence ? oldest_sequence->frame : slots[oldest].frame;
    if (idle_only && host.framecount - frame < IDLE_FRAMES) return false;
    if (oldest_picture >= 0) drop_picture(oldest_picture);
    else if (oldest_sequence) drop_sequence(oldest_sequence);
    else drop_model(model_at(oldest), &slots[oldest]);
    return true;
}

/* Other code allocates too (sockets, the game module), and has no way to ask for room. */
void xash_model_cache_keep_free(size_t bytes)
{
    while (heap_caps_get_free_size(MALLOC_CAP_SPIRAM) < bytes && xash_model_cache_drop(false)) {}
}

void xash_model_cache_stats(unsigned *items, unsigned *loads)
{
    *items = loaded;
    *loads = reloads;
}

void Mod_CacheForget(model_t *mod)
{
    slot *at = slot_of(mod);
    if (!at) return;
    if (at == slots) {  // the map: the renderer frees its textures
        for (int i = 0; i < MAX_TEXTURES; ++i) loaded -= pictures[i].state == PRESENT;
        memset(pictures, 0, sizeof(pictures));
        textures_ready = false;
    }
    if (at->lazy && mod->cache.data) drop_model(mod, at);
    memset(at, 0, sizeof(*at));
}

void Mod_CacheEmpty(void)
{
    for (int i = 0; i < (int)ARRAYSIZE(slots); ++i) {
        model_t *mod = slots[i].lazy ? model_at(i) : NULL;
        if (mod && mod->cache.data) drop_model(mod, &slots[i]);
    }
}

/* ---- Reading */

static void find_bounds(model_t *mod, slot *at);

static file_t *open_file(const char *name, size_t *size)
{
    file_t *file = FS_Open(name, "rb", false);
    if (file && size) *size = FS_FileLength(file);
    return file;
}

static bool read_at(file_t *file, uint32_t offset, void *out, size_t size)
{
    return FS_Seek(file, offset, SEEK_SET) == 0 && FS_Read(file, out, size) == (fs_offset_t)size;
}

static bool inside(int64_t offset, int64_t count, size_t each, size_t size)
{
    return offset >= 0 && count >= 0 && offset + count * (int64_t)each <= (int64_t)size;
}

static bool valid_header(const studiohdr_t *h, size_t size)
{
    return h->ident == IDSTUDIOHEADER && h->version == STUDIO_VERSION && h->length >= (int)sizeof(*h) &&
           (size_t)h->length <= size && inside(h->seqindex, h->numseq, sizeof(mstudioseqdesc_t), h->length) &&
           inside(h->bodypartindex, h->numbodyparts, sizeof(mstudiobodyparts_t), h->length) &&
           inside(h->textureindex, h->numtextures, sizeof(mstudiotexture_t), h->length) &&
           inside(h->boneindex, h->numbones, sizeof(mstudiobone_t), h->length);
}

static bool register_studio(model_t *mod, file_t *file, const studiohdr_t *h, size_t size)
{
    if (!valid_header(h, size)) return false;
    const vec_t *mins = h->bbmin, *maxs = h->bbmax;
    if (VectorIsNull(mins)) mins = h->min, maxs = h->max;
    int variations = 1;
    for (int i = 0; i < h->numbodyparts; ++i) {
        mstudiobodyparts_t part;
        if (!read_at(file, h->bodypartindex + i * sizeof(part), &part, sizeof(part))) return false;
        variations *= part.nummodels;
    }
    mod->type = mod_studio;
    VectorCopy(mins, mod->mins);
    VectorCopy(maxs, mod->maxs);
    mod->numframes = variations;
    mod->radius = RadiusFromBounds(mod->mins, mod->maxs);
    mod->flags = h->flags;
    return true;
}

/* A whole file in one block, for the caller to free with Mem_Free. NULL: not without dropping something. */
byte *Mod_CacheWholeFile(const char *name, size_t *size)
{
    enum { SPARE = 512 * 1024 };
    file_t *file = open_file(name, size);
    if (!file) return NULL;
    byte *data = NULL;
    if (*size && heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM) > *size + SPARE)
        data = Mem_Malloc(host.mempool, *size);
    if (data && !read_at(file, 0, data, *size)) {
        Mem_Free(data);
        data = NULL;
    }
    FS_Close(file);
    return data;
}

static uint32_t checksum(file_t *file)
{
    enum { CHUNK = 16384 };
    byte *chunk = Mem_Malloc(host.mempool, CHUNK);
    uint32_t crc;
    CRC32_Init(&crc);
    FS_Seek(file, 0, SEEK_SET);
    for (fs_offset_t n; (n = FS_Read(file, chunk, CHUNK)) > 0;) CRC32_ProcessBuffer(&crc, chunk, n);
    Mem_Free(chunk);
    return CRC32_Final(crc);
}

static bool register_sprite(model_t *mod, slot *at, const byte *head, size_t bytes)
{
    const dsprite_hl_t *h = (const dsprite_hl_t *)head;
    if (bytes < sizeof(*h) + 2 || h->version != SPRITE_VERSION_HL || h->numframes < 1) return false;
    const short colors = *(const short *)(h + 1);
    const byte *frame = head + sizeof(*h) + 2 + colors * 3;
    dspriteframe_t first;
    int kind;
    if (colors < 0 || colors > 256 || frame + sizeof(kind) + sizeof(first) > head + bytes) return false;
    memcpy(&kind, frame, sizeof(kind));
    memcpy(&first, frame + sizeof(kind), sizeof(first));
    if (kind == FRAME_SINGLE) at->width = first.width, at->height = first.height;
    mod->type = mod_sprite;
    mod->numframes = h->numframes;
    mod->maxs[0] = mod->maxs[1] = h->bounds[0] * 0.5f;
    mod->mins[0] = mod->mins[1] = -mod->maxs[0];
    mod->maxs[2] = h->bounds[1] * 0.5f;
    mod->mins[2] = -mod->maxs[2];
    return true;
}

/* The map picture of spectators: 1024x768 pixels, 3 MB while the normal loader works on it. */
typedef struct __attribute__((packed)) {
    char id[2];
    uint32_t file_size, reserved, pixels, header_size;
    int32_t width, height;
    uint16_t planes, bits;
    uint32_t compression, image_size, x_pixels, y_pixels, colors, important;
} bitmap;
enum { MAP_COLUMNS = 4, MAP_ROWS = 3, MAP_TILE = 128 };

static bool valid_overview(const bitmap *h, size_t size)
{
    return h->bits == 8 && h->compression == 0 && h->width >= MAP_COLUMNS && h->width <= 4096 &&
           abs(h->height) >= MAP_ROWS && abs(h->height) <= 4096 && h->colors <= 256 &&
           inside(h->pixels, abs(h->height), (h->width + 3) & ~3, size);
}

static bool register_overview(model_t *mod, const bitmap *h, size_t size)
{
    if (!valid_overview(h, size)) return false;
    mod->type = mod_sprite;
    mod->numframes = MAP_COLUMNS * MAP_ROWS;  // the game modules derive the rows and columns from this
    VectorSet(mod->maxs, MAP_TILE / 2, MAP_TILE / 2, MAP_TILE / 2);
    VectorNegate(mod->maxs, mod->mins);
    return true;
}

/* False: not a file for this cache, or a damaged one; the normal loader decides. */
qboolean Mod_CacheRegister(model_t *mod, const char *name, uint32_t *crc)
{
    slot *at = slot_of(mod);
    if (!at || Host_IsDedicated()) return false;
    if (at->lazy) return true;
    _Alignas(8) byte head[1024];
    size_t size;
    file_t *file = open_file(name, &size);
    if (!file) return false;
    const fs_offset_t bytes = FS_Read(file, head, sizeof(head));
    bool known = false;
    memset(at, 0, sizeof(*at));
    if (bytes >= (fs_offset_t)sizeof(studiohdr_t) && *(const int *)head == IDSTUDIOHEADER)
        known = register_studio(mod, file, (const studiohdr_t *)head, size);
    else if (bytes >= 4 && *(const int *)head == IDSPRITEHEADER)
        known = register_sprite(mod, at, head, bytes);
    else if (bytes >= (fs_offset_t)sizeof(bitmap) && !memcmp(head, "BM", 2))
        known = at->overview = register_overview(mod, (const bitmap *)head, size);
    if (known && crc) *crc = checksum(file);
    FS_Close(file);
    if (!known) return false;
    char pool[MAX_QPATH + 8];
    Q_snprintf(pool, sizeof(pool), "^2%s^7", mod->name);
    mod->mempool = Mem_AllocPool(pool);
    at->lazy = true;
    if (mod->type == mod_studio && VectorIsNull(mod->mins)) find_bounds(mod, at);
    return true;
}

/* ---- Studio geometry */

#define TABLES(h) (h)->boneindex, (h)->bonecontrollerindex, (h)->hitboxindex, (h)->seqindex, (h)->seqgroupindex, \
    (h)->textureindex, (h)->skinindex, (h)->bodypartindex, (h)->attachmentindex, (h)->transitionindex

static int by_offset(const void *a, const void *b)
{
    const uint32_t x = *(const uint32_t *)a, y = *(const uint32_t *)b;
    return x < y ? -1 : x > y;
}

/* An animation ends where the next one in the same file starts, or a table of the main file. */
static bool measure_sequences(const studiohdr_t *h, const mstudioseqdesc_t *desc, source *from)
{
    const uint32_t tables[] = {TABLES(h), h->texturedataindex, h->length};
    uint32_t *starts = room(host.mempool, (h->numseq + ARRAYSIZE(tables)) * sizeof(*starts));
    if (!starts) return false;
    for (int i = 0; i < h->numseq; ++i) from[i] = (source){desc[i].animindex, 0, Q_max(desc[i].seqgroup, 0)};
    for (int group = 0; group < MAXSTUDIOGROUPS; ++group) {
        int n = 0;
        for (int i = 0; i < h->numseq; ++i) if (from[i].group == (uint32_t)group) starts[n++] = from[i].offset;
        if (!n) continue;
        if (group == 0) for (size_t i = 0; i < ARRAYSIZE(tables); ++i) starts[n++] = tables[i];
        qsort(starts, n, sizeof(*starts), by_offset);
        for (int i = 0; i < h->numseq; ++i) {
            if (from[i].group != (uint32_t)group) continue;
            for (int j = 0; j < n && !from[i].size; ++j)
                if (starts[j] > from[i].offset) from[i].size = starts[j] - from[i].offset;
        }
    }
    Mem_Free(starts);
    return true;
}

/* Offsets of everything behind the animations, which are cut out of the loaded copy. */
typedef struct { int32_t begin, end; bool bad; } gap;
static void shift(gap *cut, int32_t *offset)
{
    if (*offset >= cut->end) *offset -= cut->end - cut->begin;
    else if (*offset >= cut->begin) cut->bad = true;
}

static void close_gap(studiohdr_t *h, gap *cut)
{
    byte *base = (byte *)h;
    int32_t *const tables[] = {
        &h->boneindex, &h->bonecontrollerindex, &h->hitboxindex, &h->seqindex, &h->seqgroupindex, &h->textureindex,
        &h->texturedataindex, &h->skinindex, &h->bodypartindex, &h->attachmentindex, &h->transitionindex,
    };
    for (size_t i = 0; i < ARRAYSIZE(tables); ++i) shift(cut, tables[i]);
    if (cut->bad) return;
    mstudioseqdesc_t *desc = (mstudioseqdesc_t *)(base + h->seqindex);
    for (int i = 0; i < h->numseq; ++i) {
        if (desc[i].numevents > 0) shift(cut, &desc[i].eventindex);
    }
    mstudiobodyparts_t *part = (mstudiobodyparts_t *)(base + h->bodypartindex);
    for (int i = 0; i < h->numbodyparts && !cut->bad; ++i) {
        shift(cut, &part[i].modelindex);
        if (cut->bad || !inside(part[i].modelindex, part[i].nummodels, sizeof(mstudiomodel_t), h->length)) { cut->bad = true; return; }
        mstudiomodel_t *model = (mstudiomodel_t *)(base + part[i].modelindex);
        for (int j = 0; j < part[i].nummodels; ++j, ++model) {
            int32_t *const parts[] = {&model->meshindex, &model->vertinfoindex, &model->vertindex, &model->norminfoindex, &model->normindex};
            for (size_t k = 0; k < ARRAYSIZE(parts); ++k) if (*parts[k]) shift(cut, parts[k]);
            if (cut->bad || !inside(model->meshindex, model->nummesh, sizeof(mstudiomesh_t), h->length)) { cut->bad = true; return; }
            mstudiomesh_t *mesh = (mstudiomesh_t *)(base + model->meshindex);
            for (int k = 0; k < model->nummesh; ++k) shift(cut, &mesh[k].triindex);
        }
    }
}

/* The animations of the main file, when nothing else lies between them. */
static gap find_gap(const studiohdr_t *h, const source *from, uint32_t end)
{
    const int32_t tables[] = {TABLES(h)};
    gap cut = {end, end, false};
    int32_t last = 0;
    for (int i = 0; i < h->numseq; ++i) {
        if (from[i].group) continue;
        cut.begin = Q_min(cut.begin, (int32_t)from[i].offset);
        last = Q_max(last, (int32_t)from[i].offset);
    }
    for (size_t i = 0; i < ARRAYSIZE(tables); ++i)
        if (tables[i] > last && tables[i] < cut.end) cut.end = tables[i];
    if (last >= cut.end || cut.begin < (int32_t)sizeof(*h)) cut.begin = cut.end;
    return cut;
}

typedef struct { file_t *file, *skins; studiohdr_t head, skin_head; bool own_skins, memory; } opened;

/* Everything up to the pixels, without the animations. `extra` bytes for the tables of a separate skin file. */
static studiohdr_t *read_geometry(model_t *mod, opened *from, gap cut, uint32_t end, size_t extra)
{
    const size_t kept = end - (cut.end - cut.begin);
    studiohdr_t *h = room(mod->mempool, kept + extra + 8);
    if (!h) { from->memory = true; return NULL; }
    if (read_at(from->file, 0, h, cut.begin) &&
        (end == (uint32_t)cut.end || read_at(from->file, cut.end, (byte *)h + cut.begin, end - cut.end))) {
        h->length = kept;
        close_gap(h, &cut);
        if (!cut.bad) return h;
    }
    Mem_Free(h);
    return NULL;
}

static bool read_studio(model_t *mod, opened *from)
{
    studiohdr_t *head = &from->head, *skins = &from->skin_head;
    size_t size, skin_size;
    if (!(from->file = open_file(mod->name, &size)) || !read_at(from->file, 0, head, sizeof(*head)) || !valid_header(head, size))
        return false;
    from->own_skins = true;
    if (head->numtextures == 0 && (from->skins = open_file(Mod_StudioTexName(mod->name), &skin_size)) &&
        read_at(from->skins, 0, skins, sizeof(*skins)) && valid_header(skins, skin_size) &&
        inside(skins->skinindex, (int64_t)skins->numskinfamilies * skins->numskinref, sizeof(short), skin_size))
        from->own_skins = false;

    const int count = head->numseq;
    cache_user_t *user = room(mod->mempool, (count + 1) * sizeof(*user) + count * sizeof(source));
    mstudioseqdesc_t *desc = user ? room(host.mempool, count * sizeof(*desc) + 1) : NULL;
    if (!desc) { from->memory = true; return false; }
    memset(user, 0, (count + 1) * sizeof(*user));
    source *sources = (source *)(user + count + 1);
    const bool measured = read_at(from->file, head->seqindex, desc, count * sizeof(*desc)) && measure_sequences(head, desc, sources);
    Mem_Free(desc);
    if (!measured) return false;

    const uint32_t end = head->numtextures > 0 && head->texturedataindex > 0 && head->texturedataindex < head->length ?
        head->texturedataindex : head->length;
    const size_t table = from->own_skins ? 0 : skins->numtextures * sizeof(mstudiotexture_t);
    const size_t refs = from->own_skins ? 0 : skins->numskinfamilies * skins->numskinref * sizeof(short);
    studiohdr_t *h = read_geometry(mod, from, find_gap(head, sources, end), end, table + refs);
    // A file in another order than studiomdl writes: keep all of it.
    if (!h && !from->memory) h = read_geometry(mod, from, (gap){end, end, false}, end, table + refs);
    if (!h) return false;
    if (!from->own_skins) {
        const uint32_t at = (h->length + 3) & ~3;
        h->textureindex = at;
        h->skinindex = at + table;
        h->numtextures = skins->numtextures;
        h->numskinref = skins->numskinref;
        h->numskinfamilies = skins->numskinfamilies;
        h->length = at + table + refs;
        if (!read_at(from->skins, skins->textureindex, (byte *)h + h->textureindex, table) ||
            !read_at(from->skins, skins->skinindex, (byte *)h + h->skinindex, refs)) return false;
    }
    // Texture numbers until the skins are loaded: none.
    mstudiotexture_t *skin = (mstudiotexture_t *)((byte *)h + h->textureindex);
    for (int i = 0; i < h->numtextures; ++i) skin[i].index = 0;
    mstudioseqdesc_t *seq = (mstudioseqdesc_t *)((byte *)h + h->seqindex);
    for (int i = 0; i < count; ++i) seq[i].seqgroup = i + 1, seq[i].animindex = 0;
    mod->submodels = (dmodel_t *)user;
    mod->cache.data = h;
    return true;
}

static bool load_studio(model_t *mod, bool *memory)
{
    opened from = {0};
    const bool good = read_studio(mod, &from);
    if (from.file) FS_Close(from.file);
    if (from.skins) FS_Close(from.skins);
    if (!good) Mem_EmptyPool(mod->mempool);
    *memory = from.memory;
    return good;
}

/* One skin at a time goes to the renderer, as a model that has only that one. */
static void load_skins(model_t *mod, slot *at)
{
    typedef struct { studiohdr_t head; mstudiotexture_t skin; byte pixels[]; } single;
    studiohdr_t *h = mod->cache.data, head;
    size_t size;
    at->skins = true;
    if (h->numtextures < 1) return;
    file_t *file = open_file(mod->name, &size);
    if (file && read_at(file, 0, &head, sizeof(head)) && head.numtextures == 0) {
        FS_Close(file);
        file = open_file(Mod_StudioTexName(mod->name), &size);
        if (file && !read_at(file, 0, &head, sizeof(head))) head.numtextures = 0;
    }
    if (!file || head.numtextures != h->numtextures) {
        if (file) FS_Close(file);
        return;
    }
    mstudiotexture_t *skin = (mstudiotexture_t *)((byte *)h + h->textureindex);
    for (int i = 0; i < h->numtextures; ++i) {
        mstudiotexture_t stored;
        if (!read_at(file, head.textureindex + i * sizeof(stored), &stored, sizeof(stored)) || stored.width < 1 ||
            stored.height < 1 || !inside(stored.index, 1, (size_t)stored.width * stored.height + 768, size)) continue;
        const size_t bytes = stored.width * stored.height + 768;
        single *one = room(host.mempool, sizeof(*one) + bytes);
        if (!one) break;  // drawn without the remaining skins
        one->head = *h;
        one->head.numtextures = 1;
        one->head.textureindex = offsetof(single, skin);
        one->head.length = sizeof(*one) + bytes;
        one->skin = stored;
        one->skin.index = offsetof(single, pixels);
        if (read_at(file, stored.index, one->pixels, bytes)) {
            ref.dllFuncs.Mod_StudioLoadTextures(mod, one);
            skin[i].index = one->skin.index;
            skin[i].flags = one->skin.flags;
        }
        Mem_Free(one);
    }
    FS_Close(file);
}

/* ---- Sprites */

/* Every pixel the panel can show at a time: 512x384 in twelve tiles, picked from the file line by line. */
static bool load_overview(model_t *mod, bool *memory)
{
    enum { LINE = MAP_COLUMNS * MAP_TILE };
    size_t size;
    bitmap h;
    byte colors[256][4] = {0};
    file_t *file = open_file(mod->name, &size);
    if (!file) return false;
    bool good = read_at(file, 0, &h, sizeof(h)) && valid_overview(&h, size) &&
                read_at(file, 14 + h.header_size, colors, (h.colors ? h.colors : 256) * 4);
    byte *index = good ? room(host.mempool, LINE * MAP_TILE + h.width) : NULL, *line = index + LINE * MAP_TILE;
    byte *tile = index ? room(host.mempool, MAP_TILE * MAP_TILE * 4) : NULL;
    *memory = good && !tile;
    good = tile != NULL;
    for (int i = 0; i < 256; ++i) {  // blue, green, red; pure green is outside the map
        const bool outside = colors[i][0] == 0 && colors[i][1] == 255 && colors[i][2] == 0;
        const byte blue = colors[i][0];
        colors[i][0] = colors[i][2];
        colors[i][2] = blue;
        colors[i][3] = 255;
        if (outside) memset(colors[i], 0, 4);
    }
    msprite_t *sprite = good ? Mem_Calloc(mod->mempool, sizeof(*sprite) + mod->numframes * sizeof(sprite->frames[0])) : NULL;
    mspriteframe_t *frames = good ? Mem_Calloc(mod->mempool, mod->numframes * sizeof(*frames)) : NULL;
    const int rows = MAP_ROWS * MAP_TILE, height = abs(h.height), stride = (h.width + 3) & ~3;
    for (int y = 0; good && y < rows; ++y) {
        const int from = y * height / rows;
        good = read_at(file, h.pixels + (h.height > 0 ? height - 1 - from : from) * stride, line, h.width);
        for (int x = 0; x < LINE; ++x) index[(y % MAP_TILE) * LINE + x] = line[x * h.width / LINE];
        for (int column = 0; (y + 1) % MAP_TILE == 0 && column < MAP_COLUMNS; ++column) {
            for (int i = 0; i < MAP_TILE * MAP_TILE; ++i)
                memcpy(tile + i * 4, colors[index[i / MAP_TILE * LINE + column * MAP_TILE + i % MAP_TILE]], 4);
            rgbdata_t picture = {
                .width = MAP_TILE, .height = MAP_TILE, .depth = 1, .numMips = 1, .type = PF_RGBA_32,
                .flags = IMAGE_HAS_COLOR | IMAGE_HAS_ALPHA, .buffer = tile, .size = MAP_TILE * MAP_TILE * 4,
            };
            const int number = y / MAP_TILE * MAP_COLUMNS + column;
            char name[MAX_QPATH + 16];
            Q_snprintf(name, sizeof(name), "#MAP/%s_%02d.spr", mod->name, number);
            mspriteframe_t *frame = &frames[number];
            frame->width = frame->height = MAP_TILE;
            frame->up = frame->right = MAP_TILE / 2;
            frame->down = frame->left = -MAP_TILE / 2;
            frame->gl_texturenum = GL_LoadTextureInternal(name, &picture, TF_IMAGE);
            sprite->frames[number] = (mspriteframedesc_t){SPR_SINGLE, frame};
        }
    }
    if (sprite) {
        sprite->type = SPR_FWD_PARALLEL_ORIENTED;
        sprite->texFormat = SPR_ALPHTEST;
        sprite->numframes = mod->numframes;
        mod->cache.data = sprite;
    }
    if (tile) Mem_Free(tile);
    if (index) Mem_Free(index);
    FS_Close(file);
    return sprite != NULL;
}

static bool load_sprite(model_t *mod, bool *memory)
{
    size_t bytes = 0;
    file_t *probe = open_file(mod->name, &bytes);
    if (probe) FS_Close(probe);
    void *space = probe ? xash_engine_malloc(bytes + 256) : NULL;
    free(space);
    *memory = probe && !space;
    fs_offset_t size;
    byte *file = space ? FS_LoadFile(mod->name, &size, false) : NULL;
    if (!file) return false;
    qboolean good = false;
    Mem_FreePool(&mod->mempool);
    Mod_LoadSpriteModel(mod, file, size, &good);
    Mem_Free(file);
    if (good) return true;
    // A damaged file: show the default texture in its place.
    if (!mod->mempool) mod->mempool = Mem_AllocPool("damaged sprite");
    Mem_EmptyPool(mod->mempool);
    msprite_t *sprite = Mem_Calloc(mod->mempool, sizeof(*sprite) + mod->numframes * sizeof(sprite->frames[0]));
    mspriteframe_t *frame = Mem_Calloc(mod->mempool, sizeof(*frame));
    frame->width = frame->height = 16;
    frame->up = frame->right = 8;
    frame->down = frame->left = -8;
    frame->gl_texturenum = ref.dllFuncs.GL_FindTexture("*default");
    sprite->numframes = mod->numframes;
    for (int i = 0; i < mod->numframes; ++i) sprite->frames[i] = (mspriteframedesc_t){SPR_SINGLE, frame};
    mod->cache.data = sprite;
    return true;
}

/* ---- Textures of the map */

int Mod_CacheTexture(const char *name, int width, int height, uint32_t offset, uint32_t size, qboolean water)
{
    const int texnum = ref.dllFuncs.GL_CreateTexture(name, width, height, NULL, 0);
    if (texnum > 0 && texnum < MAX_TEXTURES) pictures[texnum] = (picture){0, 0, offset, size, DROPPED, water};
    return texnum;
}

/* The miptex: in the map's file, or in memory when it comes from a WAD file. */
typedef struct { file_t *file; byte *data; uint32_t start, size; } miptex;

static bool fetch(const miptex *from, void *to, uint32_t at, uint32_t bytes)
{
    if (at > from->size || bytes > from->size - at) return false;
    if (from->file) return read_at(from->file, from->start + at, to, bytes);
    memcpy(to, from->data + at, bytes);
    return true;
}

/* compile_ref_soft.py */
byte *xash_ref_R_IndexedTexture(int texnum, int width, int height, const byte *rgb, qboolean masked);

/* As the file has it: 8 bits per pixel, a palette and four mip levels. Half the size of the renderer's own format,
   and read straight to where it stays. The renderer goes through the palette only while it builds surfaces, so
   water, which is drawn from the texture itself, isn't stored this way. */
static bool load_indexed(const miptex *from, int texnum, const char *name)
{
    mip_t mip;
    byte palette[2 + 768];
    if (!fetch(from, &mip, 0, sizeof(mip)) || !mip.width || !mip.height || (mip.width | mip.height) & 15 ||
        mip.width > 4096 || mip.height > 4096) return false;
    const uint32_t pixels = mip.width * mip.height, bytes = pixels / 64 * 85;
    for (uint32_t i = 1, at = mip.offsets[0]; i < 4; ++i)
        if (mip.offsets[i] != (at += pixels >> 2 * (i - 1))) return false;
    if (!fetch(from, palette, mip.offsets[0] + bytes, sizeof(palette)) || (palette[0] | palette[1] << 8) != 256) return false;
    byte *rgb = palette + 2;
    const bool masked = strrchr(name, '{');
    if (!masked) {
        if (Image_ComparePalette(rgb) == PAL_QUAKE1) return false;  // without gamma, and animated at another speed
        for (int i = 0; i < 768; ++i) rgb[i] = TextureToGamma(rgb[i]);
    }
    byte *to = xash_ref_R_IndexedTexture(texnum, mip.width, mip.height, rgb, masked);
    if (!to) return false;
    if (!fetch(from, to, mip.offsets[0], bytes)) Host_Error("Could not read the texture %s\n", name);
    return true;
}

static bool load_converted(const miptex *from, const char *name)
{
    byte *raw = from->data ? from->data : room(host.mempool, from->size);
    rgbdata_t *image = NULL;
    if (raw && (from->data || fetch(from, raw, 0, from->size))) {
        char marked[MAX_VA_STRING];
        Q_snprintf(marked, sizeof(marked), "%s%s", name[0] == '#' ? "" : "#", name);  // it is in the buffer
        Image_SetForceFlags(IL_HOST_ENDIAN);
        image = FS_LoadImage(marked, raw, from->size);
    }
    if (raw && !from->data) Mem_Free(raw);
    if (!image) return false;
    ref.dllFuncs.GL_LoadTextureFromBuffer(name, image, 0, true);
    FS_FreeImage(image);
    return true;
}

static void load_picture(int texnum)
{
    picture *at = &pictures[texnum];
    char name[MAX_VA_STRING];
    Q_strncpy(name, ref.dllFuncs.GL_TextureName(texnum), sizeof(name));
    miptex from = {.size = at->size};
    if (at->size) {
        int count;
        dheader_t header;
        from.file = open_file(Mod_CacheModels(&count)->name, NULL);
        if (from.file && read_at(from.file, 0, &header, sizeof(header)))
            from.start = header.lumps[LUMP_TEXTURES].fileofs + at->offset;
    } else {
        fs_offset_t size = 0;
        from.data = Mod_ReadWadTexture(name, &size);
        from.size = size;
    }
    const bool loads = (from.start || from.data) &&
        ((!at->water && load_indexed(&from, texnum, name)) || load_converted(&from, name));
    if (from.file) FS_Close(from.file);
    if (from.data) Mem_Free(from.data);
    if (!loads) Host_Error("Could not load the texture %s\n", name);
    at->state = PRESENT;
    ++loaded;
    ++reloads;
}

/* The renderer is about to read this texture. */
void xash_texture_use(unsigned texnum)
{
    picture *at = &pictures[texnum < MAX_TEXTURES ? texnum : 0];
    if (at->state == NOT_CACHED) return;
    if (at->used != uses) at->used = ++uses;
    at->frame = host.framecount;
    if (at->state == PRESENT) return;
    load_picture(texnum);
    if (textures_ready) return;
    // The first picture of a map, still behind the loading screen: read what fits beside the models.
    textures_ready = read_ahead = true;
    for (int i = 0; i < MAX_TEXTURES && heap_caps_get_free_size(MALLOC_CAP_SPIRAM) > ROOM_FOR_MODELS; ++i)
        if (pictures[i].state == DROPPED) load_picture(i);
}

/* ---- Reading ahead

   A model that is read when it comes into view stops the game: 220 ms when four players of Counter-Strike appear. So
   what a map is likely to need is read before its first picture is shown, into memory that is free anyway. Nobody has
   used it yet (slot.used is 0), which makes it the first to go. */
enum { AHEAD_SPARE = 3 * 1024 * 1024, AHEAD_LEAST = 2 * 1024 * 1024, AHEAD_US = 2000000 };
static unsigned ahead;  // read, not used and not dropped

/* 0: not worth it. Views of weapons are large, and only one is in hand. */
static int use_rank(const model_t *mod)
{
    static const char *const first[] = {"models/v_knife.mdl", "models/v_usp.mdl", "models/v_glock18.mdl", "models/v_9mmhandgun.mdl"};
    if (mod->type == mod_sprite) {  // the HUD: digits and radar first, then the icons of weapons
        if (Q_strnicmp(mod->name, "sprites/", 8)) return 0;
        const char *name = mod->name + 8;
        if (!Q_strnicmp(name, "640hud7", 7) || !Q_strnicmp(name, "320hud2", 7) || !Q_strnicmp(name, "radar", 5)) return 7;
        return !Q_strnicmp(name, "640hud", 6) || !Q_strnicmp(name, "320hud", 6) ? 2 : 0;
    }
    if (mod->type != mod_studio) return 0;
    for (size_t i = 0; i < ARRAYSIZE(first); ++i) if (!Q_stricmp(mod->name, first[i])) return 3;
    const bool alone = cl.maxclients < 2;
    if (!Q_strnicmp(mod->name, "models/v_", 9)) return 0;
    if (!Q_strnicmp(mod->name, "models/w_", 9)) return 1;
    if (!Q_strnicmp(mod->name, "models/p_", 9)) return alone ? 0 : 4;
    if (Q_strnicmp(mod->name, "models/player/", 14)) return 2;
    if (alone) return 0;
    for (int i = 0; i < cl.maxclients; ++i) {
        const player_info_t *player = &cl.players[i];
        char path[MAX_QPATH + 2 * sizeof(player->model)];
        if (!player->name[0] || !player->model[0]) continue;
        Q_snprintf(path, sizeof(path), "models/player/%s/%s.mdl", player->model, player->model);
        if (!Q_stricmp(mod->name, path)) return 6;
    }
    return 5;
}

/* Once per frame, between two pictures. */
void xash_model_cache_frame(void)
{
    if (ahead && heap_caps_get_free_size(MALLOC_CAP_SPIRAM) < AHEAD_LEAST) {
        ahead = 0;
        for (int i = 0; i < (int)ARRAYSIZE(slots); ++i) {
            model_t *mod = slots[i].lazy && !slots[i].used ? model_at(i) : NULL;
            if (!mod || !mod->cache.data) continue;
            if (!ahead++) drop_model(mod, &slots[i]);
        }
        if (ahead) --ahead;
    }
    if (!read_ahead) return;
    read_ahead = false;
    ahead = 0;
    const int64_t start = esp_timer_get_time();
    bool enough = false;
    for (int rank = 7; rank > 0 && !enough; --rank) {
        for (int i = 0; i < (int)ARRAYSIZE(slots) && !enough; ++i) {
            model_t *mod = slots[i].lazy && !slots[i].overview ? model_at(i) : NULL;
            if (!mod || mod->cache.data || use_rank(mod) != rank) continue;
            enough = heap_caps_get_free_size(MALLOC_CAP_SPIRAM) < AHEAD_SPARE || esp_timer_get_time() - start > AHEAD_US;
            if (enough) break;
            Mod_CacheData(mod, true);
            slots[i].used = 0;
            slots[i].frame = host.framecount - IDLE_FRAMES;
            ++ahead;
        }
    }
    ESP_LOGI("model_cache", "%u models read ahead in %u ms%s", ahead, (unsigned)((esp_timer_get_time() - start) / 1000),
             enough ? ", no more room or time" : "");
}

/* For p4_statlog: what stops the game. */
static void took(const char *what, const char *name, int64_t start)
{
    const int64_t us = esp_timer_get_time() - start;
    if (us > 2000 && xash_statlog_on())
        ESP_LOGI("model_cache", "%s %s %.1f ms", what, name, us / 1000.0);
}

/* ---- Use */

void *Mod_CacheData(model_t *mod, qboolean skins)
{
    slot *at = slot_of(mod);
    if (!at || !at->lazy) return mod->cache.data;
    if (at->used != uses) at->used = ++uses;
    at->frame = host.framecount;
    if (!mod->cache.data) {
        bool memory = false;
        const int64_t start = esp_timer_get_time();
        if (!(mod->type == mod_studio ? load_studio(mod, &memory) :
              at->overview ? load_overview(mod, &memory) : load_sprite(mod, &memory)))
            Host_Error(memory ? "Not enough memory for %s\n" : "Could not load %s\n", mod->name);
        ++loaded;
        ++reloads;
        took("model", mod->name, start);
    }
    if (skins && !at->skins && mod->type == mod_studio) {
        const int64_t start = esp_timer_get_time();
        load_skins(mod, at);
        took("skins of", mod->name, start);
    }
    return mod->cache.data;
}

qboolean Mod_CacheSpriteSize(const model_t *mod, int frame, int *width, int *height)
{
    const slot *at = slot_of(mod);
    if (!at || !at->lazy || frame != 0 || !at->width) return false;
    if (width) *width = at->width;
    if (height) *height = at->height;
    return true;
}

/* The list is in order of use, so the ones being drawn are in front. */
static sequence *loaded_sequence(const cache_user_t *user)
{
    sequence *seq = sequences;
    while (seq && seq->user != user) seq = seq->next;
    if (!seq) return NULL;
    if (seq != sequences) {
        *seq->link = seq->next;
        if (seq->next) seq->next->link = seq->link;
        link_sequence(seq);
    }
    if (seq->used != uses) seq->used = ++uses;
    seq->frame = host.framecount;
    return seq;
}

/* Is this one of the arrays made by load_studio? */
static model_t *owner(const cache_user_t *user, int *index)
{
    int count;
    model_t *known = Mod_CacheModels(&count);
    for (int i = 0; i < count; ++i) {
        const cache_user_t *first = (const cache_user_t *)known[i].submodels;
        if (!slots[i].lazy || known[i].type != mod_studio || !first || user <= first) continue;
        const studiohdr_t *h = known[i].cache.data;
        if (user > first + h->numseq) continue;
        *index = user - first - 1;
        return &known[i];
    }
    return NULL;
}

/* The data of one animation sequence, or NULL when `user` is not one of this cache's. */
void *Mod_CacheSequence(cache_user_t *user)
{
    sequence *seq = loaded_sequence(user);
    if (seq) return seq->data;
    int index;
    model_t *mod = owner(user, &index);
    if (!mod) return NULL;
    const int64_t start = esp_timer_get_time();
    const studiohdr_t *h = mod->cache.data;
    const source *from = (const source *)((cache_user_t *)mod->submodels + h->numseq + 1) + index;
    char name[MAX_QPATH + 8];
    Q_strncpy(name, mod->name, sizeof(name));
    if (from->group) {
        COM_StripExtension(name);
        Q_snprintf(name + strlen(name), sizeof(name) - strlen(name), "%02u.mdl", (unsigned)from->group);
    }
    size_t size;
    file_t *file = open_file(name, &size);
    // Counter-Strike's players blend nine poses, the engine itself reads up to four.
    const mstudioseqdesc_t *desc = (const mstudioseqdesc_t *)((const byte *)h + h->seqindex) + index;
    const size_t least = (size_t)bound(4, desc->numblends, 9) * h->numbones * sizeof(mstudioanim_t);
    size_t bytes = from->size ? from->size : file && size > from->offset ? size - from->offset : 0;
    // A broken file: the model's default pose, all zeros here.
    const size_t needed = (size_t)bound(1, desc->numblends, 9) * h->numbones * sizeof(mstudioanim_t);
    const bool broken = !file || bytes < needed || (size_t)from->offset + bytes > size;
    if (broken) Con_Reportf(S_ERROR "%s has no animation %s\n", name, desc->label);
    // The model stays while its animation is read.
    slot *at = slot_of(mod);
    if (at->used != uses) at->used = ++uses;
    if (broken) bytes = 0;
    seq = room(com_studiocache, sizeof(*seq) + Q_max(bytes, least));
    if (seq) memset((byte *)seq->data + bytes, 0, Q_max(bytes, least) - bytes);
    const bool good = seq && (broken || read_at(file, from->offset, seq->data, bytes));
    if (file) FS_Close(file);
    if (!good) Host_Error(seq ? "Could not read %s\n" : "Not enough memory for %s\n", name);
    seq->user = user;
    seq->used = 0;
    link_sequence(seq);
    user->data = seq->data;
    ++loaded;
    ++reloads;
    loaded_sequence(user);
    took(name, desc->label, start);
    return seq->data;
}

const void *Mod_CacheMainSequence(model_t *mod, int index)
{
    const studiohdr_t *h = Mod_CacheData(mod, false);
    if (!slot_of(mod)->lazy) return NULL;
    cache_user_t *user = (cache_user_t *)mod->submodels;
    const source *from = (const source *)(user + h->numseq + 1);
    return index < h->numseq && from[index].group == 0 ? Mod_CacheSequence(user + index + 1) : NULL;
}

void Mod_CacheDropSequence(model_t *mod, int index)
{
    sequence *seq = loaded_sequence((cache_user_t *)mod->submodels + index + 1);
    if (seq) drop_sequence(seq);
}

/* Most models leave the bounds in the header empty: they come from the vertices and the first animation. */
static void find_bounds(model_t *mod, slot *at)
{
    Mod_StudioFindBounds(mod);
    drop_model(mod, at);  // not used yet
}
