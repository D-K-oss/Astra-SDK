#include "popup.h"

int32_t astra_popup_scale_dip(int32_t dip, int32_t dpi) {
    if (dip <= 0) return 0;
    if (dpi <= 0) dpi = 96;
    int64_t px = ((int64_t)dip * (int64_t)dpi + 48) / 96;
    if (px < 1) px = 1;
    if (px > 0x3FFFFFFF) px = 0x3FFFFFFF;
    return (int32_t)px;
}

static bool monitor_valid(astra_popup_monitor m) {
    return m.work_area.right > m.work_area.left && m.work_area.bottom > m.work_area.top;
}

static int64_t clamp_i64(int64_t v, int64_t lo, int64_t hi) {
    if (v < lo) return lo;
    if (v > hi) return hi;
    return v;
}

int32_t astra_popup_select_monitor(astra_popup_rect anchor, const astra_popup_monitor *monitors, int32_t monitor_count) {
    if (!monitors || monitor_count <= 0) return -1;

    int64_t ax1 = anchor.left;
    int64_t ay1 = anchor.top;
    int64_t ax2 = anchor.right >= anchor.left ? anchor.right : anchor.left;
    int64_t ay2 = anchor.bottom >= anchor.top ? anchor.bottom : anchor.top;
    int64_t cx = ax1 + (ax2 - ax1) / 2;
    int64_t cy = ay1 + (ay2 - ay1) / 2;

    /* 1. Monitor with largest positive overlap area (matching Windows MonitorFromRect); tie-break by center containment. */
    int32_t best_overlap_idx = -1;
    int64_t best_overlap_area = 0;
    bool best_has_center = false;
    for (int32_t i = 0; i < monitor_count; i++) {
        if (!monitor_valid(monitors[i])) continue;
        astra_popup_rect w = monitors[i].work_area;
        int64_t ol = ax1 > w.left ? ax1 : w.left;
        int64_t ot = ay1 > w.top ? ay1 : w.top;
        int64_t or_ = ax2 < w.right ? ax2 : w.right;
        int64_t ob = ay2 < w.bottom ? ay2 : w.bottom;
        if (or_ > ol && ob > ot) {
            int64_t area = (or_ - ol) * (ob - ot);
            bool has_center = (cx >= w.left && cx < w.right && cy >= w.top && cy < w.bottom);
            if (area > best_overlap_area || (area == best_overlap_area && has_center && !best_has_center)) {
                best_overlap_area = area;
                best_overlap_idx = i;
                best_has_center = has_center;
            }
        }
    }
    if (best_overlap_idx >= 0) return best_overlap_idx;

    /* 2. Monitor containing anchor center (covers degenerate 0-area point anchors). */
    for (int32_t i = 0; i < monitor_count; i++) {
        if (!monitor_valid(monitors[i])) continue;
        astra_popup_rect w = monitors[i].work_area;
        if (cx >= w.left && cx < w.right && cy >= w.top && cy < w.bottom) {
            return i;
        }
    }

    /* 3. Nearest monitor work area by squared distance to anchor center. */
    int32_t best_dist_idx = -1;
    int64_t best_dist2 = 0;
    for (int32_t i = 0; i < monitor_count; i++) {
        if (!monitor_valid(monitors[i])) continue;
        astra_popup_rect w = monitors[i].work_area;
        int64_t nx = clamp_i64(cx, w.left, (int64_t)w.right - 1);
        int64_t ny = clamp_i64(cy, w.top, (int64_t)w.bottom - 1);
        int64_t dx = cx - nx;
        int64_t dy = cy - ny;
        int64_t d2 = dx * dx + dy * dy;
        if (best_dist_idx < 0 || d2 < best_dist2) {
            best_dist2 = d2;
            best_dist_idx = i;
        }
    }
    return best_dist_idx;
}

bool astra_popup_place(astra_popup_rect anchor, int32_t width_dip, int32_t height_dip,
                    astra_popup_placement preferred,
                    const astra_popup_monitor *monitors, int32_t monitor_count,
                    astra_popup_rect *out_rect, int32_t *out_dpi) {
    if (width_dip <= 0 || height_dip <= 0 || !monitors || monitor_count <= 0 || !out_rect) {
        return false;
    }
    int32_t mi = astra_popup_select_monitor(anchor, monitors, monitor_count);
    if (mi < 0) return false;

    astra_popup_rect work = monitors[mi].work_area;
    int32_t dpi = monitors[mi].dpi > 0 ? monitors[mi].dpi : 96;
    int64_t work_w = (int64_t)work.right - (int64_t)work.left;
    int64_t work_h = (int64_t)work.bottom - (int64_t)work.top;
    if (work_w <= 0 || work_h <= 0) return false;

    int64_t w = astra_popup_scale_dip(width_dip, dpi);
    int64_t h = astra_popup_scale_dip(height_dip, dpi);
    if (w > work_w) w = work_w;
    if (h > work_h) h = work_h;

    int64_t x = anchor.left;
    int64_t y = anchor.bottom;

    switch (preferred) {
    case ASTRA_POPUP_BELOW:
        x = anchor.left;
        y = anchor.bottom;
        if (y + h > work.bottom && (int64_t)anchor.top - h >= work.top) {
            y = (int64_t)anchor.top - h;
        }
        break;
    case ASTRA_POPUP_ABOVE:
        x = anchor.left;
        y = (int64_t)anchor.top - h;
        if (y < work.top && (int64_t)anchor.bottom + h <= work.bottom) {
            y = anchor.bottom;
        }
        break;
    case ASTRA_POPUP_RIGHT:
        x = anchor.right;
        y = anchor.top;
        if (x + w > work.right && (int64_t)anchor.left - w >= work.left) {
            x = (int64_t)anchor.left - w;
        }
        break;
    case ASTRA_POPUP_LEFT:
        x = (int64_t)anchor.left - w;
        y = anchor.top;
        if (x < work.left && (int64_t)anchor.right + w <= work.right) {
            x = anchor.right;
        }
        break;
    case ASTRA_POPUP_AT_POINT:
    default:
        x = anchor.left;
        y = anchor.top;
        if (x + w > work.right && (int64_t)anchor.left - w >= work.left) {
            x = (int64_t)anchor.left - w;
        }
        if (y + h > work.bottom && (int64_t)anchor.top - h >= work.top) {
            y = (int64_t)anchor.top - h;
        }
        break;
    }

    /* Guarantee the pop-up is wholly inside the destination monitor work area. */
    if (x + w > work.right) x = (int64_t)work.right - w;
    if (x < work.left) x = work.left;
    if (y + h > work.bottom) y = (int64_t)work.bottom - h;
    if (y < work.top) y = work.top;

    out_rect->left = (int32_t)x;
    out_rect->top = (int32_t)y;
    out_rect->right = (int32_t)(x + w);
    out_rect->bottom = (int32_t)(y + h);
    if (out_dpi) *out_dpi = dpi;
    return true;
}
