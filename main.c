// MrPuzzle - PSP photo viewer (works in PPSSPP and on real PSP)
#include <pspkernel.h>
#include <pspdisplay.h>
#include <pspctrl.h>
#include <pspge.h>
#include <png.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>

PSP_MODULE_INFO("MrPuzzle", PSP_MODULE_USER, 1, 0);
PSP_MAIN_THREAD_ATTR(PSP_THREAD_ATTR_USER);

#define SCR_W 480
#define SCR_H 272
#define BUF_W 512
#define NUM_PHOTOS 3

#define RGB(r, g, b) (0xFF000000u | ((uint32_t)(b) << 16) | ((uint32_t)(g) << 8) | (uint32_t)(r))

/* ---------- HOME button / exit ---------- */
static int exit_callback(int a1, int a2, void *c) {
    sceKernelExitGame();
    return 0;
}
static int callback_thread(SceSize args, void *argp) {
    int cbid = sceKernelCreateCallback("Exit Callback", exit_callback, NULL);
    sceKernelRegisterExitCallback(cbid);
    sceKernelSleepThreadCB();
    return 0;
}
static void setup_callbacks(void) {
    int thid = sceKernelCreateThread("update_thread", callback_thread, 0x11, 0xFA0, 0, NULL);
    if (thid >= 0) sceKernelStartThread(thid, 0, NULL);
}

/* ---------- framebuffer ---------- */
static uint32_t *fb; // uncached VRAM

static void fb_init(void) {
    void *vram = sceGeEdramGetAddr();
    fb = (uint32_t *)((uintptr_t)vram | 0x40000000);
    sceDisplaySetMode(0, SCR_W, SCR_H);
    sceDisplaySetFrameBuf(vram, BUF_W, PSP_DISPLAY_PIXEL_FORMAT_8888, PSP_DISPLAY_SETBUF_NEXTFRAME);
}

static void fill_rect(int x, int y, int w, int h, uint32_t c) {
    for (int j = y; j < y + h; j++) {
        if (j < 0 || j >= SCR_H) continue;
        for (int i = x; i < x + w; i++) {
            if (i < 0 || i >= SCR_W) continue;
            fb[j * BUF_W + i] = c;
        }
    }
}

/* ---------- tiny 5x7 font (only letters we need) ---------- */
static const char FONT_CHARS[] = "MrPuzleSTAR";
static const uint8_t FONT[11][7] = {
    {0x11, 0x1B, 0x15, 0x15, 0x11, 0x11, 0x11}, // M
    {0x00, 0x00, 0x16, 0x19, 0x10, 0x10, 0x10}, // r
    {0x1E, 0x11, 0x11, 0x1E, 0x10, 0x10, 0x10}, // P
    {0x00, 0x00, 0x11, 0x11, 0x11, 0x13, 0x0D}, // u
    {0x00, 0x00, 0x1F, 0x02, 0x04, 0x08, 0x1F}, // z
    {0x0C, 0x04, 0x04, 0x04, 0x04, 0x04, 0x0E}, // l
    {0x00, 0x00, 0x0E, 0x11, 0x1F, 0x10, 0x0E}, // e
    {0x0F, 0x10, 0x10, 0x0E, 0x01, 0x01, 0x1E}, // S
    {0x1F, 0x04, 0x04, 0x04, 0x04, 0x04, 0x04}, // T
    {0x0E, 0x11, 0x11, 0x1F, 0x11, 0x11, 0x11}, // A
    {0x1E, 0x11, 0x11, 0x1E, 0x14, 0x12, 0x11}, // R
};

static int text_width(const char *s, int scale) {
    int n = (int)strlen(s);
    return n > 0 ? n * 6 * scale - scale : 0;
}

static void draw_text(const char *s, int x, int y, int scale, uint32_t color) {
    for (; *s; s++, x += 6 * scale) {
        const char *p = strchr(FONT_CHARS, *s);
        if (!p) continue;
        const uint8_t *g = FONT[p - FONT_CHARS];
        for (int row = 0; row < 7; row++)
            for (int col = 0; col < 5; col++)
                if (g[row] & (0x10 >> col))
                    fill_rect(x + col * scale, y + row * scale, scale, scale, color);
    }
}

/* ---------- title screen ---------- */
static void draw_title(void) {
    for (int y = 0; y < SCR_H; y++) {
        int r = 25 + y * 40 / SCR_H, g = 10 + y * 10 / SCR_H, b = 60 + y * 60 / SCR_H;
        fill_rect(0, y, SCR_W, 1, RGB(r, g, b));
    }

    const char *title = "MrPuzzle";
    int tw = text_width(title, 8);
    int tx = (SCR_W - tw) / 2, ty = 65;
    draw_text(title, tx + 5, ty + 5, 8, RGB(10, 0, 30)); // shadow
    draw_text(title, tx, ty, 8, RGB(255, 255, 255));

    int bw = 180, bh = 52, bx = (SCR_W - bw) / 2, by = 165;
    fill_rect(bx, by, bw, bh, RGB(255, 255, 255));           // border
    fill_rect(bx + 3, by + 3, bw - 6, bh - 6, RGB(110, 50, 190)); // fill
    const char *label = "START";
    int lw = text_width(label, 4);
    draw_text(label, (SCR_W - lw) / 2, by + (bh - 28) / 2, 4, RGB(255, 255, 255));
}

/* ---------- PNG loading (scaled to fit screen, keeps aspect ratio) ---------- */
static int load_png(const char *path, uint32_t *dst) {
    FILE *fp = fopen(path, "rb");
    if (!fp) return -1;

    uint8_t sig[8];
    if (fread(sig, 1, 8, fp) != 8 || png_sig_cmp(sig, 0, 8)) { fclose(fp); return -2; }

    png_structp png = png_create_read_struct(PNG_LIBPNG_VER_STRING, NULL, NULL, NULL);
    png_infop info = png ? png_create_info_struct(png) : NULL;
    if (!png || !info) {
        if (png) png_destroy_read_struct(&png, NULL, NULL);
        fclose(fp);
        return -3;
    }

    uint8_t *volatile row = NULL;
    if (setjmp(png_jmpbuf(png))) {
        free(row);
        png_destroy_read_struct(&png, &info, NULL);
        fclose(fp);
        return -4;
    }

    png_init_io(png, fp);
    png_set_sig_bytes(png, 8);
    png_read_info(png, info);

    png_uint_32 w, h;
    int depth, ctype, interlace;
    png_get_IHDR(png, info, &w, &h, &depth, &ctype, &interlace, NULL, NULL);
    if (interlace != PNG_INTERLACE_NONE || w == 0 || h == 0) png_error(png, "unsupported png");

    if (depth == 16) png_set_strip_16(png);
    if (ctype == PNG_COLOR_TYPE_PALETTE) png_set_palette_to_rgb(png);
    if (ctype == PNG_COLOR_TYPE_GRAY && depth < 8) png_set_expand_gray_1_2_4_to_8(png);
    if (ctype == PNG_COLOR_TYPE_GRAY || ctype == PNG_COLOR_TYPE_GRAY_ALPHA) png_set_gray_to_rgb(png);
    if (ctype & PNG_COLOR_MASK_ALPHA) png_set_strip_alpha(png);
    png_set_filler(png, 0xFF, PNG_FILLER_AFTER);
    png_read_update_info(png, info);

    row = (uint8_t *)malloc(png_get_rowbytes(png, info));
    if (!row) png_error(png, "no memory");

    float sx = (float)SCR_W / (float)w, sy = (float)SCR_H / (float)h;
    float sc = sx < sy ? sx : sy;
    int dw = (int)(w * sc), dh = (int)(h * sc);
    if (dw < 1) dw = 1;
    if (dh < 1) dh = 1;
    if (dw > SCR_W) dw = SCR_W;
    if (dh > SCR_H) dh = SCR_H;
    int ox = (SCR_W - dw) / 2, oy = (SCR_H - dh) / 2;

    int cur = -1;
    for (int dy = 0; dy < dh; dy++) {
        int srow = (int)(((long long)dy * h) / dh);
        while (cur < srow) { png_read_row(png, row, NULL); cur++; }
        uint32_t *out = dst + (oy + dy) * BUF_W + ox;
        for (int dx = 0; dx < dw; dx++) {
            int scol = (int)(((long long)dx * w) / dw);
            const uint8_t *p = row + scol * 4;
            out[dx] = 0xFF000000u | ((uint32_t)p[2] << 16) | ((uint32_t)p[1] << 8) | p[0];
        }
    }

    free(row);
    png_destroy_read_struct(&png, &info, NULL);
    fclose(fp);
    return 0;
}

/* ---------- main ---------- */
int main(int argc, char *argv[]) {
    setup_callbacks();
    fb_init();
    sceCtrlSetSamplingCycle(0);
    sceCtrlSetSamplingMode(PSP_CTRL_MODE_DIGITAL);

    // folder where EBOOT.PBP lives
    char base[256] = "";
    if (argc > 0 && argv[0]) {
        strncpy(base, argv[0], sizeof(base) - 1);
        char *slash = strrchr(base, '/');
        if (slash) slash[1] = 0; else base[0] = 0;
    }

    // load photos 1.png, 2.png, 3.png
    uint32_t *photos[NUM_PHOTOS];
    for (int i = 0; i < NUM_PHOTOS; i++) {
        photos[i] = (uint32_t *)malloc(BUF_W * SCR_H * 4);
        for (int k = 0; k < BUF_W * SCR_H; k++) photos[i][k] = RGB(0, 0, 0);
        char path[300];
        snprintf(path, sizeof(path), "%s%d.png", base, i + 1);
        if (load_png(path, photos[i]) != 0) {
            snprintf(path, sizeof(path), "%d.png", i + 1);
            if (load_png(path, photos[i]) != 0)
                for (int k = 0; k < BUF_W * SCR_H; k++) photos[i][k] = RGB(120, 0, 0); // red = file not found
        }
    }

    int in_title = 1, index = 0, dirty = 1;
    unsigned int old = 0;
    SceCtrlData pad;

    while (1) {
        sceCtrlPeekBufferPositive(&pad, 1);
        unsigned int pressed = pad.Buttons & ~old;
        old = pad.Buttons;

        if (in_title) {
            if (pressed & (PSP_CTRL_START | PSP_CTRL_CROSS)) {
                in_title = 0;
                index = 0;
                dirty = 1;
            }
        } else {
            if (pressed & PSP_CTRL_RIGHT) { index = (index + 1) % NUM_PHOTOS; dirty = 1; }
            if (pressed & PSP_CTRL_LEFT)  { index = (index + NUM_PHOTOS - 1) % NUM_PHOTOS; dirty = 1; }
        }

        if (dirty) {
            if (in_title) draw_title();
            else memcpy(fb, photos[index], BUF_W * SCR_H * 4);
            dirty = 0;
        }
        sceDisplayWaitVblankStart();
    }
    return 0;
}
