/* Astra UI: portable fixed-point LRU glyph coverage cache.
   No OS calls, no floating point, no libc. */
#include "glyphs.h"
#include "transform.h"

#define ASTRA_GLYPH_MAX_STACK_AXES 16u

typedef struct astra_glyph_entry {
    uint64_t hash;
    uint64_t face_id;
    astra_fixed size_px;
    uint16_t glyph_id;
    uint8_t phase_x;
    uint8_t is_empty;
    uint32_t axis_count;
    astra_glyph_axis *axes;     /* owned canonical copy sorted ascending by tag (NULL when axis_count == 0) */
    int32_t bbox_left;
    int32_t bbox_top;
    int32_t width;
    int32_t height;
    uint32_t *cov;           /* width * height exact [0, ASTRA_ONE] coverage values (NULL when is_empty) */
    size_t cov_bytes;
    size_t axes_bytes;
    size_t total_bytes;
    struct astra_glyph_entry *hash_next;
    struct astra_glyph_entry *lru_prev;
    struct astra_glyph_entry *lru_next;
} astra_glyph_entry;

static void zero_mem(void *p, size_t n) {
    uint8_t *b = (uint8_t *)p;
    for (size_t i = 0; i < n; ++i) b[i] = 0u;
}

static int64_t floor_div_i64(int64_t a, int64_t b) {
    if (a >= 0) return a / b;
    /* b > 0, avoid overflow on INT64_MIN by using unsigned magnitude. */
    uint64_t mag = (uint64_t)(-(a + 1)) + 1u;
    uint64_t ub = (uint64_t)b;
    return -(int64_t)((mag + ub - 1u) / ub);
}

static astra_fixed sat_fx_i64(int64_t v) {
    if (v > (int64_t)INT32_MAX) return INT32_MAX;
    if (v < (int64_t)INT32_MIN) return INT32_MIN;
    return (astra_fixed)v;
}

static bool is_pure_translation(const astra_transform *tr) {
    if (!tr) return true;
    return tr->m11 == ASTRA_TR_ONE && tr->m12 == 0 && tr->m21 == 0 && tr->m22 == ASTRA_TR_ONE;
}

bool astra_glyph_snap_device_origin(const struct astra_transform *tr, astra_fixed x, astra_fixed y,
                                 int32_t *out_cell_x, uint8_t *out_phase_x, int32_t *out_cell_y) {
    if (!is_pure_translation(tr)) return false;
    /* Add translation in 64-bit Q30 before rounding X to 1/4 pixel and Y to whole pixel (ties -> +inf). */
    int64_t x_q30 = astra_fixed_to_q30(x) + (tr ? tr->dx : 0);
    int64_t y_q30 = astra_fixed_to_q30(y) + (tr ? tr->dy : 0);
    const int64_t qstep = ASTRA_TR_ONE / 4;
    const int64_t qhalf = ASTRA_TR_ONE / 8;
    int64_t qx = floor_div_i64(x_q30 + qhalf, qstep);
    int64_t cell_x = floor_div_i64(qx, 4);
    int64_t phase_x = qx - cell_x * 4;
    int64_t cell_y = floor_div_i64(y_q30 + (ASTRA_TR_ONE / 2), ASTRA_TR_ONE);
    if (cell_x < (int64_t)INT32_MIN || cell_x > (int64_t)INT32_MAX ||
        cell_y < (int64_t)INT32_MIN || cell_y > (int64_t)INT32_MAX) {
        return false;
    }
    if (out_cell_x) *out_cell_x = (int32_t)cell_x;
    if (out_phase_x) *out_phase_x = (uint8_t)phase_x;
    if (out_cell_y) *out_cell_y = (int32_t)cell_y;
    return true;
}

static uint64_t hash_key(uint64_t face_id, astra_fixed size_px, uint16_t glyph_id, uint8_t phase_x,
                         const astra_glyph_axis *axes, uint32_t axis_count) {
    uint64_t h = 14695981039346656037ULL;
    uint64_t words[3];
    words[0] = face_id;
    words[1] = ((uint64_t)(uint32_t)size_px << 32) | ((uint64_t)glyph_id << 8) | (uint64_t)phase_x;
    words[2] = (uint64_t)axis_count;
    for (int w = 0; w < 3; ++w) {
        for (int b = 0; b < 8; ++b) {
            h ^= (words[w] >> (b * 8)) & 0xFFu;
            h *= 1099511628211ULL;
        }
    }
    for (uint32_t i = 0; i < axis_count; ++i) {
        uint64_t av = ((uint64_t)axes[i].tag << 32) | (uint64_t)(uint32_t)axes[i].value;
        for (int b = 0; b < 8; ++b) {
            h ^= (av >> (b * 8)) & 0xFFu;
            h *= 1099511628211ULL;
        }
    }
    return h;
}

static bool keys_equal(const astra_glyph_entry *e, uint64_t hash, uint64_t face_id, astra_fixed size_px,
                       uint16_t glyph_id, uint8_t phase_x, const astra_glyph_axis *axes, uint32_t axis_count) {
    if (e->hash != hash || e->face_id != face_id || e->size_px != size_px ||
        e->glyph_id != glyph_id || e->phase_x != phase_x || e->axis_count != axis_count) {
        return false;
    }
    for (uint32_t i = 0; i < axis_count; ++i) {
        if (e->axes[i].tag != axes[i].tag || e->axes[i].value != axes[i].value) return false;
    }
    return true;
}

/* Sort axes ascending by tag and reject duplicate tags. Returns false on duplicate tag. */
static bool canonicalize_axes(const astra_glyph_axis *src, uint32_t count, astra_glyph_axis *dst) {
    for (uint32_t i = 0; i < count; ++i) dst[i] = src[i];
    /* Insertion sort: axis_count is tiny in OpenType (typically <= 4). */
    for (uint32_t i = 1; i < count; ++i) {
        astra_glyph_axis cur = dst[i];
        uint32_t j = i;
        while (j > 0 && dst[j - 1u].tag > cur.tag) {
            dst[j] = dst[j - 1u];
            --j;
        }
        dst[j] = cur;
    }
    for (uint32_t i = 1; i < count; ++i) {
        if (dst[i].tag == dst[i - 1u].tag) return false;
    }
    return true;
}

static void lru_unlink(astra_glyph_cache *c, astra_glyph_entry *e) {
    if (e->lru_prev) e->lru_prev->lru_next = e->lru_next;
    else c->lru_head = e->lru_next;
    if (e->lru_next) e->lru_next->lru_prev = e->lru_prev;
    else c->lru_tail = e->lru_prev;
    e->lru_prev = NULL;
    e->lru_next = NULL;
}

static void lru_push_front(astra_glyph_cache *c, astra_glyph_entry *e) {
    e->lru_prev = NULL;
    e->lru_next = c->lru_head;
    if (c->lru_head) c->lru_head->lru_prev = e;
    else c->lru_tail = e;
    c->lru_head = e;
}

static void hash_unlink(astra_glyph_cache *c, astra_glyph_entry *e) {
    uint32_t idx = (uint32_t)(e->hash & (uint64_t)(c->bucket_count - 1u));
    astra_glyph_entry **pp = &c->buckets[idx];
    while (*pp) {
        if (*pp == e) {
            *pp = e->hash_next;
            e->hash_next = NULL;
            return;
        }
        pp = &(*pp)->hash_next;
    }
}

static void free_entry(astra_glyph_cache *c, astra_glyph_entry *e) {
    if (e->cov && e->cov_bytes > 0u) {
        c->alloc.free(c->alloc.ctx, e->cov, e->cov_bytes);
    }
    if (e->axes && e->axes_bytes > 0u) {
        c->alloc.free(c->alloc.ctx, e->axes, e->axes_bytes);
    }
    size_t tot = e->total_bytes;
    c->alloc.free(c->alloc.ctx, e, sizeof(*e));
    if (c->bytes_used >= tot) c->bytes_used -= tot;
    else c->bytes_used = c->bucket_bytes;
    if (c->entry_count > 0u) c->entry_count--;
}

static void evict_tail(astra_glyph_cache *c) {
    astra_glyph_entry *victim = c->lru_tail;
    if (!victim) return;
    lru_unlink(c, victim);
    hash_unlink(c, victim);
    free_entry(c, victim);
    c->stats.evictions++;
}

bool astra_glyph_cache_init(astra_glyph_cache *cache, astra_allocator alloc, size_t max_bytes) {
    if (!cache) return false;
    zero_mem(cache, sizeof(*cache));
    if (!alloc.alloc || !alloc.realloc || !alloc.free) return false;
    cache->alloc = alloc;
    cache->max_bytes = max_bytes;
    cache->stats.max_bytes = max_bytes;

    /* Choose a power-of-2 bucket table sized to at most ~1/8 of max_bytes (capped at 4096 buckets),
       ensuring enough room remains for at least one entry. */
    uint32_t buckets = 0u;
    if (max_bytes >= sizeof(astra_glyph_entry) + 8u * sizeof(astra_glyph_entry *)) {
        size_t target = max_bytes / 128u;
        size_t max_b_bytes = max_bytes - sizeof(astra_glyph_entry);
        uint32_t b = 8u;
        while (b < 4096u && (size_t)(b * 2u) * sizeof(astra_glyph_entry *) <= target &&
               (size_t)(b * 2u) * sizeof(astra_glyph_entry *) <= max_b_bytes) {
            b *= 2u;
        }
        buckets = b;
    }

    if (buckets > 0u) {
        size_t bbytes = (size_t)buckets * sizeof(astra_glyph_entry *);
        astra_glyph_entry **tbl = (astra_glyph_entry **)alloc.alloc(alloc.ctx, bbytes);
        if (!tbl) {
            zero_mem(cache, sizeof(*cache));
            return false;
        }
        zero_mem(tbl, bbytes);
        cache->buckets = tbl;
        cache->bucket_count = buckets;
        cache->bucket_bytes = bbytes;
        cache->bytes_used = bbytes;
        cache->stats.bytes_used = bbytes;
    }
    return true;
}

void astra_glyph_cache_clear(astra_glyph_cache *cache) {
    if (!cache) return;
    astra_glyph_entry *e = cache->lru_head;
    while (e) {
        astra_glyph_entry *next = e->lru_next;
        free_entry(cache, e);
        e = next;
    }
    cache->lru_head = NULL;
    cache->lru_tail = NULL;
    cache->entry_count = 0u;
    if (cache->buckets && cache->bucket_bytes > 0u) {
        zero_mem(cache->buckets, cache->bucket_bytes);
    }
    cache->bytes_used = cache->bucket_bytes;
}

void astra_glyph_cache_destroy(astra_glyph_cache *cache) {
    if (!cache) return;
    astra_glyph_cache_clear(cache);
    if (cache->buckets && cache->bucket_bytes > 0u && cache->alloc.free) {
        cache->alloc.free(cache->alloc.ctx, cache->buckets, cache->bucket_bytes);
    }
    zero_mem(cache, sizeof(*cache));
}

void astra_glyph_cache_invalidate_face(astra_glyph_cache *cache, uint64_t face_id) {
    if (!cache || cache->entry_count == 0u) return;
    astra_glyph_entry *e = cache->lru_head;
    while (e) {
        astra_glyph_entry *next = e->lru_next;
        if (e->face_id == face_id) {
            lru_unlink(cache, e);
            hash_unlink(cache, e);
            free_entry(cache, e);
        }
        e = next;
    }
}

void astra_glyph_cache_get_stats(const astra_glyph_cache *cache, astra_glyph_cache_stats *out) {
    if (!out) return;
    zero_mem(out, sizeof(*out));
    if (!cache) return;
    *out = cache->stats;
    out->bytes_used = cache->bytes_used;
    out->max_bytes = cache->max_bytes;
    out->entry_count = cache->entry_count;
}

void astra_glyph_cache_reset_stats(astra_glyph_cache *cache) {
    if (!cache) return;
    cache->stats.hits = 0u;
    cache->stats.misses = 0u;
    cache->stats.bypasses = 0u;
    cache->stats.evictions = 0u;
    cache->stats.rasterizations = 0u;
}

/* Shift all path vertices by (dx, dy) in 16.16 fixed point. */
static void translate_path_fx(astra_path *path, astra_fixed dx, astra_fixed dy) {
    if (dx == 0 && dy == 0) return;
    for (uint32_t i = 0; i < path->count; ++i) {
        astra_path_seg *s = &path->segs[i];
        if (s->cmd == ASTRA_PATH_MOVE || s->cmd == ASTRA_PATH_LINE) {
            s->x1 = sat_fx_i64((int64_t)s->x1 + dx);
            s->y1 = sat_fx_i64((int64_t)s->y1 + dy);
        } else if (s->cmd == ASTRA_PATH_QUAD) {
            s->x1 = sat_fx_i64((int64_t)s->x1 + dx);
            s->y1 = sat_fx_i64((int64_t)s->y1 + dy);
            s->x2 = sat_fx_i64((int64_t)s->x2 + dx);
            s->y2 = sat_fx_i64((int64_t)s->y2 + dy);
        } else if (s->cmd == ASTRA_PATH_CUBIC) {
            s->x1 = sat_fx_i64((int64_t)s->x1 + dx);
            s->y1 = sat_fx_i64((int64_t)s->y1 + dy);
            s->x2 = sat_fx_i64((int64_t)s->x2 + dx);
            s->y2 = sat_fx_i64((int64_t)s->y2 + dy);
            s->x3 = sat_fx_i64((int64_t)s->x3 + dx);
            s->y3 = sat_fx_i64((int64_t)s->y3 + dy);
        }
    }
}

/* Draw directly via the bounded outline rasteriser (bypassing cache storage). */
static bool draw_outline_direct(astra_surface *surface, astra_allocator scratch_alloc, const astra_font *font,
                                uint16_t glyph_id, astra_fixed x, astra_fixed y, astra_fixed size_px,
                                uint32_t argb, bool use_snapped_device,
                                int32_t cell_x, uint8_t phase_x, int32_t cell_y,
                                uint64_t *out_rasterized) {
    astra_path path;
    if (!astra_path_init(&path, scratch_alloc, ASTRA_FILL_NON_ZERO)) return false;
    bool ok = astra_font_glyph_outline(font, glyph_id, size_px, &path);
    if (ok && path.count > 0u) {
        if (out_rasterized) (*out_rasterized)++;
        if (use_snapped_device) {
            translate_path_fx(&path, (astra_fixed)((int32_t)phase_x * (ASTRA_ONE / 4)), 0);
            const astra_transform *saved_tr = surface->transform;
            astra_transform int_tr = { ASTRA_TR_ONE, 0, 0, ASTRA_TR_ONE, (int64_t)cell_x * ASTRA_TR_ONE, (int64_t)cell_y * ASTRA_TR_ONE };
            surface->transform = &int_tr;
            astra_path_data view = astra_path_view(&path);
            ok = astra_path_fill_argb(surface, scratch_alloc, &view, argb);
            surface->transform = saved_tr;
        } else {
            translate_path_fx(&path, x, y);
            astra_path_data view = astra_path_view(&path);
            ok = astra_path_fill_argb(surface, scratch_alloc, &view, argb);
        }
    }
    astra_path_destroy(&path);
    return ok;
}

bool astra_glyph_cache_draw_axes(astra_glyph_cache *cache, astra_surface *surface, astra_allocator scratch_alloc,
                              const astra_font *font, const astra_glyph_axis *axes, uint32_t axis_count,
                              uint16_t glyph_id, astra_fixed x, astra_fixed y, astra_fixed size_px, uint32_t argb) {
    if (!cache || !surface || !font || !font->data || glyph_id >= font->metrics.num_glyphs || size_px <= 0) {
        return false;
    }
    if (!scratch_alloc.alloc || !scratch_alloc.realloc || !scratch_alloc.free) return false;
    if (axis_count > 0u && !axes) return false;

    /* Canonicalize axis coordinates and refuse duplicate tags before touching surface or cache. */
    astra_glyph_axis stack_axes[ASTRA_GLYPH_MAX_STACK_AXES];
    astra_glyph_axis *canon = stack_axes;
    size_t canon_heap_bytes = 0u;
    if (axis_count > ASTRA_GLYPH_MAX_STACK_AXES) {
        if ((size_t)axis_count > (SIZE_MAX / sizeof(astra_glyph_axis))) return false;
        canon_heap_bytes = (size_t)axis_count * sizeof(astra_glyph_axis);
        canon = (astra_glyph_axis *)scratch_alloc.alloc(scratch_alloc.ctx, canon_heap_bytes);
        if (!canon) return false;
    }
    if (axis_count > 0u && !canonicalize_axes(axes, axis_count, canon)) {
        if (canon_heap_bytes > 0u) scratch_alloc.free(scratch_alloc.ctx, canon, canon_heap_bytes);
        return false;
    }

    int32_t cell_x = 0, cell_y = 0;
    uint8_t phase_x = 0u;
    if (!astra_glyph_snap_device_origin(surface->transform, x, y, &cell_x, &phase_x, &cell_y)) {
        if (canon_heap_bytes > 0u) scratch_alloc.free(scratch_alloc.ctx, canon, canon_heap_bytes);
        cache->stats.bypasses++;
        return draw_outline_direct(surface, scratch_alloc, font, glyph_id, x, y, size_px, argb,
                                   false, 0, 0u, 0, &cache->stats.rasterizations);
    }

    /* Zero-capacity cache bypasses directly to the snapped outline path. */
    size_t axes_bytes = (size_t)axis_count * sizeof(astra_glyph_axis);
    if (cache->bucket_count == 0u ||
        sizeof(astra_glyph_entry) > SIZE_MAX - axes_bytes ||
        cache->max_bytes < cache->bucket_bytes ||
        sizeof(astra_glyph_entry) + axes_bytes > cache->max_bytes - cache->bucket_bytes) {
        if (canon_heap_bytes > 0u) scratch_alloc.free(scratch_alloc.ctx, canon, canon_heap_bytes);
        cache->stats.bypasses++;
        return draw_outline_direct(surface, scratch_alloc, font, glyph_id, x, y, size_px, argb,
                                   true, cell_x, phase_x, cell_y, &cache->stats.rasterizations);
    }

    /* Step 1: O(1) hash lookup BEFORE any outline extraction or rasterization. */
    uint64_t h = hash_key(font->face_id, size_px, glyph_id, phase_x, canon, axis_count);
    uint32_t bidx = (uint32_t)(h & (uint64_t)(cache->bucket_count - 1u));
    for (astra_glyph_entry *e = cache->buckets[bidx]; e; e = e->hash_next) {
        if (keys_equal(e, h, font->face_id, size_px, glyph_id, phase_x, canon, axis_count)) {
            if (canon_heap_bytes > 0u) scratch_alloc.free(scratch_alloc.ctx, canon, canon_heap_bytes);
            if (e != cache->lru_head) {
                lru_unlink(cache, e);
                lru_push_front(cache, e);
            }
            cache->stats.hits++;
            if (!e->is_empty && e->cov) {
                astra_path_blend_coverage(surface, cell_x + e->bbox_left, cell_y + e->bbox_top,
                                       e->width, e->height, e->cov, argb);
            }
            return true;
        }
    }

    /* Step 2: Cache miss -> extract outline at (phase_x * 0.25, 0) and rasterize unclipped coverage
       with pre-allocation admission check against remaining cache capacity. */
    size_t entry_meta_bytes = sizeof(astra_glyph_entry) + axes_bytes;
    size_t max_cov_bytes = (cache->max_bytes - cache->bucket_bytes) - entry_meta_bytes;

    astra_path path;
    if (!astra_path_init(&path, scratch_alloc, ASTRA_FILL_NON_ZERO)) {
        if (canon_heap_bytes > 0u) scratch_alloc.free(scratch_alloc.ctx, canon, canon_heap_bytes);
        return false;
    }
    if (!astra_font_glyph_outline(font, glyph_id, size_px, &path)) {
        astra_path_destroy(&path);
        if (canon_heap_bytes > 0u) scratch_alloc.free(scratch_alloc.ctx, canon, canon_heap_bytes);
        return false;
    }

    int bbox_l = 0, bbox_t = 0, w = 0, h_px = 0;
    uint32_t *scratch_cov = NULL;
    bool oversized = false;
    if (path.count > 0u) {
        translate_path_fx(&path, (astra_fixed)((int32_t)phase_x * (ASTRA_ONE / 4)), 0);
        astra_path_data view = astra_path_view(&path);
        if (!astra_path_rasterize_coverage(scratch_alloc, &view, max_cov_bytes,
                                        &bbox_l, &bbox_t, &w, &h_px, &scratch_cov, &oversized)) {
            astra_path_destroy(&path);
            if (canon_heap_bytes > 0u) scratch_alloc.free(scratch_alloc.ctx, canon, canon_heap_bytes);
            return false;
        }
    }
    astra_path_destroy(&path);

    if (oversized) {
        if (canon_heap_bytes > 0u) scratch_alloc.free(scratch_alloc.ctx, canon, canon_heap_bytes);
        cache->stats.bypasses++;
        return draw_outline_direct(surface, scratch_alloc, font, glyph_id, x, y, size_px, argb,
                                   true, cell_x, phase_x, cell_y, &cache->stats.rasterizations);
    }

    bool is_empty = (w <= 0 || h_px <= 0 || scratch_cov == NULL);
    size_t cov_bytes = is_empty ? 0u : ((size_t)w * (size_t)h_px * sizeof(uint32_t));
    size_t total_bytes = entry_meta_bytes + cov_bytes;

    /* Evict least recently used entries BEFORE allocating from cache->alloc so peak live bytes never exceed max_bytes. */
    while (cache->lru_tail && cache->bytes_used + total_bytes > cache->max_bytes) {
        evict_tail(cache);
    }

    astra_glyph_entry *entry = (astra_glyph_entry *)cache->alloc.alloc(cache->alloc.ctx, sizeof(*entry));
    astra_glyph_axis *owned_axes = NULL;
    uint32_t *cov = NULL;
    if (entry && axis_count > 0u) {
        owned_axes = (astra_glyph_axis *)cache->alloc.alloc(cache->alloc.ctx, axes_bytes);
    }
    if (entry && (axis_count == 0u || owned_axes) && !is_empty) {
        cov = (uint32_t *)cache->alloc.alloc(cache->alloc.ctx, cov_bytes);
    }
    if (!entry || (axis_count > 0u && !owned_axes) || (!is_empty && !cov)) {
        if (cov && cov_bytes > 0u) cache->alloc.free(cache->alloc.ctx, cov, cov_bytes);
        if (owned_axes) cache->alloc.free(cache->alloc.ctx, owned_axes, axes_bytes);
        if (entry) cache->alloc.free(cache->alloc.ctx, entry, sizeof(*entry));
        if (scratch_cov && cov_bytes > 0u) scratch_alloc.free(scratch_alloc.ctx, scratch_cov, cov_bytes);
        if (canon_heap_bytes > 0u) scratch_alloc.free(scratch_alloc.ctx, canon, canon_heap_bytes);
        return false;
    }
    if (!is_empty) {
        size_t px_count = (size_t)w * (size_t)h_px;
        for (size_t i = 0; i < px_count; ++i) cov[i] = scratch_cov[i];
        scratch_alloc.free(scratch_alloc.ctx, scratch_cov, cov_bytes);
    }

    zero_mem(entry, sizeof(*entry));
    entry->hash = h;
    entry->face_id = font->face_id;
    entry->size_px = size_px;
    entry->glyph_id = glyph_id;
    entry->phase_x = phase_x;
    entry->is_empty = is_empty ? 1u : 0u;
    entry->axis_count = axis_count;
    entry->axes = owned_axes;
    entry->axes_bytes = axes_bytes;
    for (uint32_t i = 0; i < axis_count; ++i) owned_axes[i] = canon[i];
    if (canon_heap_bytes > 0u) scratch_alloc.free(scratch_alloc.ctx, canon, canon_heap_bytes);

    entry->bbox_left = bbox_l;
    entry->bbox_top = bbox_t;
    entry->width = w;
    entry->height = h_px;
    entry->cov = cov;
    entry->cov_bytes = cov_bytes;
    entry->total_bytes = total_bytes;

    entry->hash_next = cache->buckets[bidx];
    cache->buckets[bidx] = entry;
    lru_push_front(cache, entry);
    cache->bytes_used += total_bytes;
    cache->entry_count++;
    cache->stats.misses++;
    if (!is_empty) {
        cache->stats.rasterizations++;
        astra_path_blend_coverage(surface, cell_x + bbox_l, cell_y + bbox_t, w, h_px, cov, argb);
    }
    return true;
}

bool astra_glyph_cache_draw(astra_glyph_cache *cache, astra_surface *surface, astra_allocator scratch_alloc,
                         const astra_font *font, uint16_t glyph_id,
                         astra_fixed x, astra_fixed y, astra_fixed size_px, uint32_t argb) {
    return astra_glyph_cache_draw_axes(cache, surface, scratch_alloc, font, NULL, 0u,
                                    glyph_id, x, y, size_px, argb);
}
