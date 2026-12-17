#include "face.h"
#include "display.h"
#include "config.h"

// ---------------------------------------------------------------------------
// Small 1bpp drawing helpers
// ---------------------------------------------------------------------------

static uint32_t hash32(uint32_t x)
{
    x ^= x >> 16;
    x *= 0x7feb352dU;
    x ^= x >> 15;
    x *= 0x846ca68bU;
    x ^= x >> 16;
    return x;
}

static bool in_round_rect(int px, int py, int x, int y, int w, int h, int r)
{
    if (px < x || px >= x + w || py < y || py >= y + h) return false;
    int dx = 0, dy = 0;
    int ix = px - x, iy = py - y;
    if (ix < r) dx = r - 1 - ix;
    else if (ix >= w - r) dx = ix - (w - r);
    if (iy < r) dy = r - 1 - iy;
    else if (iy >= h - r) dy = iy - (h - r);
    return dx * dx + dy * dy <= r * r;
}

static void fill_round_rect(int x, int y, int w, int h, int r, bool on)
{
    for (int j = 0; j < h; j++) {
        for (int i = 0; i < w; i++) {
            if (in_round_rect(x + i, y + j, x, y, w, h, r)) {
                display_pixel(x + i, y + j, on);
            }
        }
    }
}

static void fill_circle(int cx, int cy, int r, bool on)
{
    for (int j = -r; j <= r; j++) {
        for (int i = -r; i <= r; i++) {
            if (i * i + j * j <= r * r) display_pixel(cx + i, cy + j, on);
        }
    }
}

static void draw_ring(int cx, int cy, int r, int t, bool on)
{
    for (int j = -r; j <= r; j++) {
        for (int i = -r; i <= r; i++) {
            int d2 = i * i + j * j;
            int ri = r - t;
            if (d2 <= r * r && d2 >= ri * ri) display_pixel(cx + i, cy + j, on);
        }
    }
}

static void draw_thick_line(int x0, int y0, int x1, int y1, int t)
{
    int dx = (x1 > x0) ? (x1 - x0) : (x0 - x1);
    int dy = (y1 > y0) ? (y1 - y0) : (y0 - y1);
    int sx = x0 < x1 ? 1 : -1;
    int sy = y0 < y1 ? 1 : -1;
    int err = dx - dy;
    int half = t / 2;
    while (1) {
        display_fill_rect(x0 - half, y0 - half, t, t, true);
        if (x0 == x1 && y0 == y1) break;
        int e2 = 2 * err;
        if (e2 > -dy) { err -= dy; x0 += sx; }
        if (e2 < dx) { err += dx; y0 += sy; }
    }
}

// Thick half-circle arc: top_half=true draws the upper half (∩), false the lower (∪).
static void draw_arc(int cx, int cy, int r, int t, bool top_half)
{
    int ri = r - t;
    if (ri < 1) ri = 1;
    for (int j = -r; j <= r; j++) {
        if (top_half && j > 0) continue;
        if (!top_half && j < 0) continue;
        for (int i = -r; i <= r; i++) {
            int d2 = i * i + j * j;
            if (d2 <= r * r && d2 >= ri * ri) display_pixel(cx + i, cy + j, true);
        }
    }
}

static void fill_semicircle(int cx, int cy, int r, bool bottom)
{
    for (int j = 0; j <= r; j++) {
        for (int i = -r; i <= r; i++) {
            if (i * i + j * j > r * r) continue;
            display_pixel(cx + i, bottom ? cy + j : cy - j, true);
        }
    }
}

static void draw_star(int cx, int cy, int r)
{
    draw_thick_line(cx - r, cy, cx + r, cy, 3);
    draw_thick_line(cx, cy - r, cx, cy + r, 3);
    draw_thick_line(cx - r / 2, cy - r / 2, cx + r / 2, cy + r / 2, 2);
    draw_thick_line(cx - r / 2, cy + r / 2, cx + r / 2, cy - r / 2, 2);
}

// ---------------------------------------------------------------------------
// Face parts
// ---------------------------------------------------------------------------

typedef enum {
    EYE_OPEN = 0,
    EYE_HAPPY,   // ∩ arc
    EYE_CLOSED,  // blink line
    EYE_SLEEP,   // ∪ arc
    EYE_STAR,    // sparkle
    EYE_GT,      // >
    EYE_LT,      // <
} eye_t;

typedef enum {
    MOUTH_NONE = 0,
    MOUTH_SMILE,
    MOUTH_BIG,
    MOUTH_OPEN,
    MOUTH_FROWN,
    MOUTH_FLAT,
    MOUTH_O,
    MOUTH_WAVY,
} mouth_t;

static void draw_eye(int cx, int cy, int w, int h, eye_t style, int pdx, int pdy, int open_pct)
{
    switch (style) {
    case EYE_CLOSED:
        draw_thick_line(cx - w / 2 + 3, cy, cx + w / 2 - 3, cy, 3);
        return;
    case EYE_SLEEP:
        draw_arc(cx, cy - h / 4, w / 2 - 2, 3, false);
        return;
    case EYE_HAPPY:
        draw_arc(cx, cy + h / 4, w / 2 - 1, 3, true);
        return;
    case EYE_STAR:
        draw_star(cx, cy, w / 2);
        return;
    case EYE_GT:
        draw_thick_line(cx - w / 4, cy - h / 3, cx + w / 4, cy, 3);
        draw_thick_line(cx - w / 4, cy + h / 3, cx + w / 4, cy, 3);
        return;
    case EYE_LT:
        draw_thick_line(cx + w / 4, cy - h / 3, cx - w / 4, cy, 3);
        draw_thick_line(cx + w / 4, cy + h / 3, cx - w / 4, cy, 3);
        return;
    default:
        break;
    }

    int eh = h * open_pct / 100;
    if (eh <= 5) {
        draw_thick_line(cx - w / 2 + 3, cy, cx + w / 2 - 3, cy, 3);
        return;
    }
    int x = cx - w / 2;
    int y = cy - eh / 2;
    int r = w / 3;
    if (r > eh / 2) r = eh / 2;
    if (r > 8) r = 8;
    fill_round_rect(x, y, w, eh, r, true);

    // Pupil (black) clipped to the eye shape.
    int pr = w / 4;
    if (pr > eh / 2 - 1) pr = eh / 2 - 1;
    if (pr < 2) pr = 2;
    int pcx = cx + pdx;
    int pcy = cy + pdy;
    if (pcy - pr < y + 1) pcy = y + 1 + pr;
    if (pcy + pr > y + eh - 2) pcy = y + eh - 2 - pr;
    for (int j = -pr; j <= pr; j++) {
        for (int i = -pr; i <= pr; i++) {
            if (i * i + j * j > pr * pr) continue;
            int px = pcx + i, py = pcy + j;
            if (in_round_rect(px, py, x, y, w, eh, r)) display_pixel(px, py, false);
        }
    }
    // White highlight inside the pupil.
    display_fill_rect(pcx - pr / 2 - 1, pcy - pr / 2 - 1, 2, 2, true);
}

static void draw_mouth(int cx, int cy, mouth_t m, int amp)
{
    switch (m) {
    case MOUTH_SMILE:
        draw_arc(cx, cy - 2, amp, 2, false);
        break;
    case MOUTH_BIG:
        draw_arc(cx, cy - 4, amp, 4, false);
        break;
    case MOUTH_OPEN:
        fill_semicircle(cx, cy - 2, amp, true);
        break;
    case MOUTH_FROWN:
        draw_arc(cx, cy + 6, amp, 2, true);
        break;
    case MOUTH_FLAT:
        draw_thick_line(cx - amp, cy + 2, cx + amp, cy + 2, 2);
        break;
    case MOUTH_O:
        draw_ring(cx, cy, amp, 2, true);
        break;
    case MOUTH_WAVY: {
        int steps = 6;
        int w = amp * 2;
        int px = cx - amp, py = cy + 2;
        for (int i = 1; i <= steps; i++) {
            int nx = cx - amp + i * w / steps;
            int ny = cy + 2 + ((i & 1) ? -3 : 3);
            draw_thick_line(px, py, nx, ny, 2);
            px = nx;
            py = ny;
        }
        break;
    }
    default:
        break;
    }
}

static void draw_brows(int style, int ox, int oy)
{
    if (style == 1) {  // angry: inner ends lower
        draw_thick_line(28 + ox, 5 + oy, 52 + ox, 12 + oy, 3);
        draw_thick_line(100 + ox, 5 + oy, 76 + ox, 12 + oy, 3);
    } else if (style == 2) {  // worried: inner ends higher
        draw_thick_line(28 + ox, 12 + oy, 52 + ox, 6 + oy, 3);
        draw_thick_line(100 + ox, 12 + oy, 76 + ox, 6 + oy, 3);
    }
}

static void draw_blush(int cx, int cy, bool flip)
{
    for (int dy = 0; dy < 4; dy++) {
        for (int dx = 0; dx < 9; dx++) {
            int sx = flip ? (8 - dx) : dx;
            if (((dx + dy) & 1) == 0 && sx < 6) display_pixel(cx + dx, cy + dy, true);
        }
    }
}

static void draw_sweat(uint32_t t)
{
    uint32_t phase = t % 1400;
    if (phase > 1000) return;
    int y = 12 + (int)(phase * 12 / 1000);
    int x = 108;
    display_pixel(x, y - 3, true);
    display_fill_rect(x - 1, y - 2, 3, 2, true);
    fill_circle(x, y + 1, 2, true);
}

static void draw_zzz(uint32_t t)
{
    for (int k = 0; k < 2; k++) {
        uint32_t prog = ((t / 320) + k * 2) % 6;
        if (prog > 3) continue;
        int x = 100 + (int)prog * 4;
        int y = 8 - (int)prog * 2;
        if (x < OLED_WIDTH - 8) display_text_ascii(x, y, "z", 1);
    }
}

// ---------------------------------------------------------------------------
// Frame renderer
// ---------------------------------------------------------------------------

void face_render(uint32_t t_ms, uint8_t mood)
{
    display_clear();

    int ox = 0, oy = 0;
    eye_t left = EYE_OPEN, right = EYE_OPEN;
    int open_pct = 100;
    mouth_t mouth = MOUTH_SMILE;
    int mouth_amp = 8;
    int brow = 0;
    bool blush = false, sweat = false, zzz = false;
    bool left_special = false, right_special = false;

    // Blink: every ~2.4s for ~130ms at a pseudo-random offset within the period.
    uint32_t blink_period = 2400;
    uint32_t bp = t_ms / blink_period;
    uint32_t boff = hash32(bp * 3 + 1) % 800;
    uint32_t bphase = t_ms % blink_period;
    bool blinking = (bphase >= boff) && (bphase < boff + 130);

    // Pupil saccades every ~1.4s.
    uint32_t sacc = t_ms / 1400;
    uint32_t hs = hash32(sacc * 7 + 5);
    int pdx = ((int)(hs % 3) - 1) * 5;
    int pdy = ((int)((hs >> 4) % 3) - 1) * 2;

    // Lively variations: every 3.6s a 1.2s "pose".
    uint32_t vperiod = 3600;
    uint32_t vslot = t_ms / vperiod;
    uint32_t vphase = t_ms % vperiod;
    uint32_t vsel = hash32(vslot * 11 + 9) % 4;
    bool variant = vphase < 1200;

    switch (mood) {
    case FACE_HAPPY:
        mouth = MOUTH_SMILE;
        blush = true;
        if (variant) {
            if (vsel == 0) {
                left = right = EYE_HAPPY;
                left_special = right_special = true;
                mouth = MOUTH_BIG;
                mouth_amp = 10;
            } else if (vsel == 1) {
                left = EYE_HAPPY;
                left_special = true;
                mouth = MOUTH_SMILE;
            } else if (vsel == 2) {
                mouth = MOUTH_OPEN;
                mouth_amp = 6;
                oy = ((vphase / 150) & 1) ? -2 : 0;
            } else {
                left = right = EYE_STAR;
                left_special = right_special = true;
                mouth = MOUTH_BIG;
                mouth_amp = 10;
            }
        }
        break;
    case FACE_IDLE:
        mouth = MOUTH_SMILE;
        mouth_amp = 6;
        if (variant) {
            if (vsel == 0) pdx = -6;
            else if (vsel == 1) pdx = 6;
            else if (vsel == 2) { mouth = MOUTH_O; mouth_amp = 4; }
        }
        break;
    case FACE_WORRIED:
        mouth = MOUTH_FROWN;
        mouth_amp = 7;
        brow = 2;
        sweat = true;
        open_pct = 82;
        if (variant) {
            ox = ((vphase / 120) & 1) ? 1 : -1;
            open_pct = 68;
            mouth = MOUTH_O;
            mouth_amp = 4;
        }
        break;
    case FACE_STRESSED:
        mouth = MOUTH_FROWN;
        mouth_amp = 9;
        brow = 1;
        open_pct = 55;
        ox = ((t_ms / 90) & 1) ? 1 : -1;
        if (variant) {
            left = EYE_GT;
            right = EYE_LT;
            left_special = right_special = true;
            mouth = MOUTH_OPEN;
            mouth_amp = 5;
        }
        break;
    case FACE_DIZZY:
        left = EYE_GT;
        right = EYE_LT;
        left_special = right_special = true;
        mouth = MOUTH_WAVY;
        mouth_amp = 8;
        ox = (int)((t_ms / 160) % 4) - 2;
        break;
    case FACE_SLEEPY:
    default:
        left = right = EYE_SLEEP;
        left_special = right_special = true;
        mouth = MOUTH_FLAT;
        mouth_amp = 5;
        zzz = true;
        oy = ((t_ms / 1200) & 1) ? 1 : 0;
        break;
    }

    if (blinking) {
        if (!left_special) left = EYE_CLOSED;
        if (!right_special) right = EYE_CLOSED;
    }

    draw_brows(brow, ox, oy);

    int cy = 30 + oy;
    draw_eye(44 + ox, cy, 30, 32, left, pdx, pdy, open_pct);
    draw_eye(84 + ox, cy, 30, 32, right, pdx, pdy, open_pct);

    if (blush) {
        draw_blush(20 + ox, 47 + oy, false);
        draw_blush(99 + ox, 47 + oy, true);
    }
    draw_mouth(64 + ox, 52 + oy, mouth, mouth_amp);
    if (sweat) draw_sweat(t_ms);
    if (zzz) draw_zzz(t_ms);

    display_flush();
}
