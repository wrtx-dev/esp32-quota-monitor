#include "face.h"
#include "display.h"
#include "config.h"

#include <string.h>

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
    int ri = r - t;
    if (ri < 0) ri = 0;
    for (int j = -r; j <= r; j++) {
        for (int i = -r; i <= r; i++) {
            int d2 = i * i + j * j;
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

static void draw_mini_star(int cx, int cy)
{
    display_fill_rect(cx - 1, cy - 1, 3, 3, true);
    display_pixel(cx - 2, cy, true);
    display_pixel(cx + 2, cy, true);
    display_pixel(cx, cy - 2, true);
    display_pixel(cx, cy + 2, true);
}

static void draw_sparkle(int x, int y)
{
    display_pixel(x, y, true);
    display_pixel(x - 1, y, true);
    display_pixel(x + 1, y, true);
    display_pixel(x, y - 1, true);
    display_pixel(x, y + 1, true);
}

static void fill_heart(int cx, int cy, int r)
{
    if (r < 3) r = 3;
    int lr = (r * 55) / 100;
    fill_circle(cx - r / 2, cy - r / 4, lr, true);
    fill_circle(cx + r / 2, cy - r / 4, lr, true);
    int top = cy - r / 6;
    int bot = cy + r;
    int half = (r * 9) / 10;
    for (int y = top; y <= bot; y++) {
        int w = half * (bot - y) / (bot - top);
        display_fill_rect(cx - w, y, w * 2 + 1, 1, true);
    }
}

// ---------------------------------------------------------------------------
// Face parts
// ---------------------------------------------------------------------------

typedef enum {
    EYE_OPEN = 0,
    EYE_HAPPY,   // ∩ arc (smiling eye)
    EYE_CLOSED,  // blink line
    EYE_SLEEP,   // ∪ arc
    EYE_STAR,    // sparkle
    EYE_HEART,   // heart eyes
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
    MOUTH_CAT,    // ω cat mouth
    MOUTH_TONGUE, // smile with tongue out
    MOUTH_GRIN,   // wide open grinning mouth with teeth line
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
    case EYE_HEART:
        fill_heart(cx, cy + 1, w / 2 - 3);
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
    case MOUTH_CAT:
        draw_arc(cx - 6, cy - 1, 6, 2, false);
        draw_arc(cx + 6, cy - 1, 6, 2, false);
        break;
    case MOUTH_TONGUE:
        draw_arc(cx, cy - 2, amp, 3, false);
        fill_semicircle(cx + 2, cy + 2, 5, true);
        for (int j = 3; j <= 6; j++) display_pixel(cx + 2, cy + j, false);
        break;
    case MOUTH_GRIN:
        fill_semicircle(cx, cy - 3, amp, true);
        for (int i = -amp + 2; i <= amp - 2; i++) display_pixel(cx + i, cy - 1, false);
        break;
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

// ---------------------------------------------------------------------------
// Ambient effects
// ---------------------------------------------------------------------------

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

static void draw_tear(uint32_t t)
{
    uint32_t phase = t % 1700;
    if (phase > 1000) return;
    int y = 44 + (int)(phase * 12 / 1000);
    int x = 44;
    fill_circle(x, y, 2, true);
    display_pixel(x, y + 3, true);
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

static void draw_bubble(uint32_t t)
{
    uint32_t phase = t % 2600;
    if (phase > 1700) return;
    int prog = (int)(phase * 10 / 1700);
    int r = 2 + prog * 2 / 3;
    int x = 110 + prog / 3;
    int y = 50 - prog * 2;
    if (x + r > OLED_WIDTH - 2) x = OLED_WIDTH - 2 - r;
    if (y - r < 2) y = 2 + r;
    draw_ring(x, y, r, 1, true);
    display_pixel(x - r / 2, y - r / 2, true);
}

static void draw_hearts(uint32_t t)
{
    for (int k = 0; k < 2; k++) {
        uint32_t phase = (t + k * 750) % 1700;
        if (phase > 1300) continue;
        int prog = (int)(phase * 10 / 1300);
        int x = 18 + k * 84 + (k ? -1 : 1) * (prog / 3);
        int y = 36 - prog * 3;
        if (y < 4) continue;
        fill_heart(x, y, 4);
    }
}

static void draw_orbiting_stars(uint32_t t)
{
    static const int8_t dx[8] = { -46, -33, 0, 33, 46, 33, 0, -33 };
    static const int8_t dy[8] = { -2, 2, 4, 2, -2, -4, -5, -4 };
    int idx = (int)((t / 170) % 8);
    int i2 = (idx + 4) % 8;
    draw_mini_star(64 + dx[idx], 8 + dy[idx]);
    draw_mini_star(64 + dx[i2], 8 + dy[i2]);
}

static void draw_steam(uint32_t t)
{
    for (int k = 0; k < 2; k++) {
        uint32_t phase = (t + k * 520) % 1100;
        if (phase > 900) continue;
        int prog = (int)(phase * 8 / 900);
        int x = 26 + k * 76 + ((prog & 1) ? 1 : -1) * (prog / 2);
        int y = 16 - prog * 2;
        if (y < 3) continue;
        int r = 4 - prog / 3;
        if (r < 1) r = 1;
        draw_ring(x, y, r, 1, true);
    }
}

static void draw_sparkles(uint32_t t)
{
    static const uint8_t pts[6][2] = {
        { 16, 14 }, { 110, 18 }, { 20, 52 }, { 108, 50 }, { 64, 4 }, { 12, 32 },
    };
    for (int i = 0; i < 6; i++) {
        uint32_t phase = (t + (uint32_t)i * 233) % 900;
        if (phase > 600) continue;
        draw_sparkle(pts[i][0], pts[i][1]);
    }
}

static void draw_question(uint32_t t)
{
    uint32_t phase = t % 2400;
    if (phase > 1700) return;
    int bob = ((t / 300) & 1) ? 0 : -2;
    display_text_ascii(102, 5 + bob, "?", 1);
}

// Cool racing goggles: two big white lenses joined by a bridge, with dark
// diagonal shine slashes (replaces the normal eyes during the racing pose).
static void draw_visor(int ox, int oy, uint32_t t)
{
    int lx = 26 + ox, rx = 68 + ox, y = 16 + oy;
    fill_round_rect(lx, y, 34, 27, 9, true);
    fill_round_rect(rx, y, 34, 27, 9, true);
    display_fill_rect(60 + ox, y + 7, 8, 5, true);
    // dark diagonal shine slashes on both lenses
    int shift = (int)((t / 70) % 6);
    for (int j = 0; j < 20; j++) {
        int x1 = lx + 7 + (j * 8) / 20 + shift;
        display_fill_rect(x1, y + 4 + j, 2, 1, false);
        int x2 = rx + 7 + (j * 8) / 20 + shift;
        display_fill_rect(x2, y + 4 + j, 2, 1, false);
    }
    // small glint on the right lens
    display_fill_rect(rx + 23, y + 4, 3, 3, true);
}

static void draw_speed_lines(uint32_t t)
{
    // streaks racing past the face: left side lower, right side upper
    for (int k = 0; k < 4; k++) {
        int phase = (int)((t / 40 + (uint32_t)k * 13) % 30);
        int len = 9 + (k & 1) * 6;
        // right side (upper half), moving right/outwards
        int xr = 104 + phase;
        if (xr < 124) display_fill_rect(xr, 10 + k * 13, len, 2, true);
        // left side (lower half), moving left/outwards
        int xl = 24 - phase;
        if (xl + len > 0) display_fill_rect(xl, 34 + k * 8, len, 2, true);
    }
}

static void draw_racing_flag(uint32_t t)
{
    int bx = 8, by = 3;
    display_fill_rect(bx, by, 2, 20, true);  // pole
    int wave = ((t / 120) & 1) ? 1 : 0;
    for (int gy = 0; gy < 3; gy++) {
        for (int gx = 0; gx < 4; gx++) {
            if (((gx + gy) & 1) == 0) {
                int shift = (gy == 0) ? wave : 0;
                display_fill_rect(bx + 3 + gx * 4 + shift, by + gy * 4, 4, 4, true);
            }
        }
    }
}

static void draw_go_text(uint32_t t)
{
    int bob = ((t / 120) & 1) ? -1 : 0;
    display_text_ascii(100, 52 + bob, "GO!", 1);
}

// ---------------------------------------------------------------------------
// Frame renderer
// ---------------------------------------------------------------------------

typedef struct {
    int ox, oy;
    eye_t left, right;
    bool left_special, right_special;  // exempt from blink override
    int open_pct;
    mouth_t mouth;
    int mouth_amp;
    int brow;        // 0 none, 1 angry, 2 worried
    bool blush;
    bool sweat;
    bool tears;
    bool zzz;
    bool bubble;
    bool hearts;
    bool stars;
    bool steam;
    bool sparkles;
    bool question;
    bool visor;        // racing goggles instead of eyes
    bool speed_lines;
    bool race_flag;
    bool go_text;
} face_cfg_t;

void face_render(uint32_t t_ms, uint8_t mood, bool allow_racing)
{
    display_clear();

    face_cfg_t f;
    memset(&f, 0, sizeof(f));
    f.left = f.right = EYE_OPEN;
    f.open_pct = 100;
    f.mouth = MOUTH_SMILE;
    f.mouth_amp = 8;

    // Blink every ~2.3s (pseudo-random offset), sometimes a quick double blink.
    const uint32_t blink_period = 2300;
    uint32_t bp = t_ms / blink_period;
    uint32_t boff = hash32(bp * 3 + 1) % 900;
    uint32_t bphase = t_ms % blink_period;
    bool blinking = (bphase >= boff) && (bphase < boff + 120);
    if (((hash32(bp * 5 + 7) & 3) == 0) && bphase >= boff + 260 && bphase < boff + 360) {
        blinking = true;
    }

    // Pupil saccades every ~1.15s.
    uint32_t sacc = t_ms / 1150;
    uint32_t hs = hash32(sacc * 7 + 5);
    int pdx = ((int)(hs % 5) - 2) * 3;
    int pdy = ((int)((hs >> 4) % 3) - 1) * 2;

    // Lively variations: every 2.6s a 1.0s "pose" chosen pseudo-randomly.
    const uint32_t vperiod = 2600;
    uint32_t vslot = t_ms / vperiod;
    uint32_t vphase = t_ms % vperiod;
    uint32_t vsel = hash32(vslot * 13 + 3) % 6;
    bool variant = (vphase < 1000);
    // Racing: shown continuously when the standalone RACING expression is
    // selected, and as a rare easter-egg pose inside the happy mood.
    bool racing = (mood == FACE_RACING) ||
                  (allow_racing && (mood == FACE_HAPPY) && (vphase < 1200) &&
                   ((hash32(vslot * 29 + 11) % 6) == 0));

    if (racing) {
        f.visor = true;
        f.mouth = MOUTH_GRIN;
        f.mouth_amp = 8;
        f.speed_lines = true;
        f.race_flag = true;
        f.go_text = true;
        f.ox = ((t_ms / 55) & 1) ? 1 : -1;
        f.oy = ((t_ms / 110) & 1) ? -1 : 0;
        f.blush = true;
        variant = false;  // skip the normal happy poses
        goto draw_frame;
    }

    switch (mood) {
    case FACE_HAPPY:
        f.mouth = MOUTH_SMILE;
        f.mouth_amp = 8;
        f.blush = true;
        if (variant) {
            switch (vsel) {
            case 0:
                f.left = f.right = EYE_HAPPY;
                f.left_special = f.right_special = true;
                f.mouth = MOUTH_BIG;
                f.mouth_amp = 10;
                break;
            case 1:
                f.left = EYE_HAPPY;
                f.left_special = true;
                f.mouth = MOUTH_CAT;
                break;
            case 2:
                f.mouth = MOUTH_OPEN;
                f.mouth_amp = 6;
                f.oy = ((vphase / 140) & 1) ? -2 : 0;
                f.sparkles = true;
                break;
            case 3:
                f.left = f.right = EYE_HEART;
                f.left_special = f.right_special = true;
                f.mouth = MOUTH_BIG;
                f.mouth_amp = 9;
                f.hearts = true;
                break;
            case 4:
                f.left = f.right = EYE_STAR;
                f.left_special = f.right_special = true;
                f.mouth = MOUTH_SMILE;
                f.mouth_amp = 9;
                f.hearts = true;
                f.sparkles = true;
                break;
            default:
                f.mouth = MOUTH_TONGUE;
                f.mouth_amp = 7;
                f.oy = ((vphase / 200) & 1) ? -1 : 0;
                break;
            }
        }
        break;
    case FACE_IDLE:
        f.mouth = MOUTH_SMILE;
        f.mouth_amp = 6;
        if (variant) {
            switch (vsel) {
            case 0:
                pdx = -6;
                pdy = -2;
                f.question = true;
                break;
            case 1:
                pdx = 6;
                pdy = 0;
                break;
            case 2:
                f.left = EYE_HAPPY;
                f.left_special = true;
                break;
            case 3:
                f.mouth = MOUTH_CAT;
                break;
            case 4:
                f.mouth = MOUTH_TONGUE;
                break;
            default:
                f.mouth = MOUTH_O;
                f.mouth_amp = 4;
                f.open_pct = 92;
                break;
            }
        }
        break;
    case FACE_WORRIED:
        f.mouth = MOUTH_FROWN;
        f.mouth_amp = 7;
        f.brow = 2;
        f.sweat = true;
        f.open_pct = 82;
        if (variant) {
            switch (vsel) {
            case 0:
                f.ox = ((vphase / 110) & 1) ? 1 : -1;
                f.open_pct = 68;
                f.mouth = MOUTH_O;
                f.mouth_amp = 4;
                break;
            case 1:
                f.open_pct = 62;
                f.tears = true;
                f.mouth_amp = 6;
                break;
            case 2:
                f.mouth = MOUTH_WAVY;
                f.mouth_amp = 6;
                break;
            default:
                pdy = 3;
                f.mouth_amp = 8;
                break;
            }
        }
        break;
    case FACE_STRESSED:
        f.mouth = MOUTH_FROWN;
        f.mouth_amp = 9;
        f.brow = 1;
        f.open_pct = 55;
        f.ox = ((t_ms / 80) & 1) ? 1 : -1;
        if (variant) {
            switch (vsel) {
            case 0:
                f.left = EYE_GT;
                f.right = EYE_LT;
                f.left_special = f.right_special = true;
                f.mouth = MOUTH_OPEN;
                f.mouth_amp = 5;
                f.steam = true;
                break;
            case 1:
                f.left = EYE_GT;
                f.right = EYE_LT;
                f.left_special = f.right_special = true;
                f.mouth = MOUTH_WAVY;
                f.mouth_amp = 7;
                f.steam = true;
                f.ox = ((vphase / 60) & 1) ? 2 : -2;
                break;
            case 2:
                f.open_pct = 42;
                f.mouth_amp = 10;
                f.steam = true;
                break;
            default:
                f.steam = true;
                break;
            }
        }
        break;
    case FACE_DIZZY:
        f.left = EYE_GT;
        f.right = EYE_LT;
        f.left_special = f.right_special = true;
        f.mouth = MOUTH_WAVY;
        f.mouth_amp = 8;
        f.ox = (int)((t_ms / 150) % 5) - 2;
        f.stars = true;
        if (variant) {
            if (vsel < 2) {
                f.mouth = MOUTH_TONGUE;
                f.mouth_amp = 7;
                f.ox = (int)((t_ms / 90) % 7) - 3;
            } else {
                f.mouth = MOUTH_OPEN;
                f.mouth_amp = 5;
            }
        }
        break;
    case FACE_SLEEPY:
    default:
        f.left = f.right = EYE_SLEEP;
        f.left_special = f.right_special = true;
        f.mouth = MOUTH_FLAT;
        f.mouth_amp = 5;
        f.zzz = true;
        f.bubble = true;
        f.oy = ((t_ms / 1300) & 1) ? 1 : 0;
        if (variant && vsel == 0) {
            f.left = EYE_OPEN;
            f.left_special = false;
            f.open_pct = 45;
            f.bubble = false;
        }
        break;
    }

draw_frame:
    if (blinking && !f.visor) {
        if (!f.left_special && f.left == EYE_OPEN) f.left = EYE_CLOSED;
        if (!f.right_special && f.right == EYE_OPEN) f.right = EYE_CLOSED;
    }

    draw_brows(f.brow, f.ox, f.oy);

    int cy = 30 + f.oy;
    if (f.visor) {
        draw_visor(f.ox, f.oy, t_ms);
    } else {
        draw_eye(44 + f.ox, cy, 30, 32, f.left, pdx, pdy, f.open_pct);
        draw_eye(84 + f.ox, cy, 30, 32, f.right, pdx, pdy, f.open_pct);
    }

    if (f.blush) {
        draw_blush(20 + f.ox, 47 + f.oy, false);
        draw_blush(99 + f.ox, 47 + f.oy, true);
    }
    if (f.mouth != MOUTH_NONE) {
        draw_mouth(64 + f.ox, 52 + f.oy, f.mouth, f.mouth_amp);
    }

    if (f.speed_lines) draw_speed_lines(t_ms);
    if (f.race_flag) draw_racing_flag(t_ms);
    if (f.go_text) draw_go_text(t_ms);
    if (f.sparkles) draw_sparkles(t_ms);
    if (f.hearts) draw_hearts(t_ms);
    if (f.stars) draw_orbiting_stars(t_ms);
    if (f.steam) draw_steam(t_ms);
    if (f.sweat) draw_sweat(t_ms);
    if (f.tears) draw_tear(t_ms);
    if (f.question) draw_question(t_ms);
    if (f.zzz) draw_zzz(t_ms);
    if (f.bubble) draw_bubble(t_ms);

    display_flush();
}
