// MrPuzzle - PSP photo viewer (works in PPSSPP and on real PSP)
#include <pspkernel.h>
#include <pspdisplay.h>
#include <pspctrl.h>
#include <pspge.h>
#include <pspaudio.h>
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
#define FILL_CROP 0 // 0 = stretch photo to full screen, 1 = crop to 16:9 (no distortion)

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

/* ---------- sounds (WAV -> 44100 Hz stereo 16-bit) ---------- */
#define NUM_SOUNDS 12
#define SND_MUSIC 11      // provision.wav - starts after START
#define MUSIC_LOOP 0      // 1 = loop forever, 0 = play once
#define MUSIC_VOLUME 60   // percent
#define CHUNK 1024

// index 0 = START sound, then photo sounds: 1.x (1..3), 2.x (4..7), 3.x (8..10)
static const char *SND_NAME[NUM_SOUNDS] = {
    "first_press.wav",
    "1.1.wav", "1.2.wav", "1.3.wav",
    "2.1.wav", "2.2.wav", "2.3.wav", "2.4.wav",
    "3.1.wav", "3.2.wav", "3.3.wav",
    "provision.wav"};
// alternative file names (if you did not rename them)
static const char *SND_ALT[NUM_SOUNDS] = {
    "first press.wav",
    NULL, NULL, NULL,
    NULL, NULL, NULL, NULL,
    NULL, NULL, "33.wav",
    NULL};
static const int PHOTO_FIRST[NUM_PHOTOS] = {1, 4, 8};
static const int PHOTO_COUNT[NUM_PHOTOS] = {3, 4, 3};

typedef struct { int16_t *data; int frames; } Sound;
static Sound snd[NUM_SOUNDS];
static volatile int snd_req = -1;
static volatile int music_start = 0;

static uint32_t rd32(const uint8_t *p) { return p[0] | (p[1] << 8) | (p[2] << 16) | ((uint32_t)p[3] << 24); }
static int rd16(const uint8_t *p) { return p[0] | (p[1] << 8); }

static int16_t read_sample(const uint8_t *p, int fmt, int bits) {
    if (fmt == 3 && bits == 32) {
        float x; memcpy(&x, p, 4);
        if (x > 1.0f) x = 1.0f;
        if (x < -1.0f) x = -1.0f;
        return (int16_t)(x * 32767.0f);
    }
    switch (bits) {
        case 8:  return (int16_t)((p[0] - 128) << 8);
        case 16: return (int16_t)(p[0] | (p[1] << 8));
        case 24: return (int16_t)(p[1] | (p[2] << 8));
        default: return (int16_t)(p[2] | (p[3] << 8)); // 32-bit int
    }
}

// returns interleaved stereo 44100 Hz buffer (malloc) or NULL
static int16_t *load_wav(const char *path, int *out_frames) {
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;

    uint8_t hdr[12];
    if (fread(hdr, 1, 12, f) != 12 || memcmp(hdr, "RIFF", 4) || memcmp(hdr + 8, "WAVE", 4)) { fclose(f); return NULL; }

    int fmt = 0, ch = 0, bits = 0;
    uint32_t rate = 0, dsize = 0;
    uint8_t *data = NULL;

    for (;;) {
        uint8_t ck[8];
        if (fread(ck, 1, 8, f) != 8) break;
        uint32_t sz = rd32(ck + 4);
        if (!memcmp(ck, "fmt ", 4)) {
            uint8_t b[40];
            memset(b, 0, sizeof(b));
            uint32_t n = sz < 40 ? sz : 40;
            if (fread(b, 1, n, f) != n) break;
            if (sz > n) fseek(f, sz - n, SEEK_CUR);
            if (sz & 1) fseek(f, 1, SEEK_CUR);
            fmt = rd16(b); ch = rd16(b + 2); rate = rd32(b + 4); bits = rd16(b + 14);
            if (fmt == 0xFFFE) fmt = rd16(b + 24);
        } else if (!memcmp(ck, "data", 4)) {
            long cur = ftell(f);
            fseek(f, 0, SEEK_END);
            long end = ftell(f);
            fseek(f, cur, SEEK_SET);
            if (sz == 0 || sz > (uint32_t)(end - cur)) sz = (uint32_t)(end - cur);
            data = (uint8_t *)malloc(sz ? sz : 1);
            if (data) dsize = (uint32_t)fread(data, 1, sz, f);
            break;
        } else {
            fseek(f, sz + (sz & 1), SEEK_CUR);
        }
    }
    fclose(f);
    if (!data) return NULL;

    int ok = (fmt == 1 && (bits == 8 || bits == 16 || bits == 24 || bits == 32)) || (fmt == 3 && bits == 32);
    if (!ok || ch < 1 || rate < 1000) { free(data); return NULL; }

    int bps = bits / 8;
    uint32_t n = dsize / (uint32_t)(bps * ch);
    if (n < 2) { free(data); return NULL; }

    int16_t *tmp = (int16_t *)malloc((size_t)n * 2 * sizeof(int16_t));
    if (!tmp) { free(data); return NULL; }
    for (uint32_t i = 0; i < n; i++) {
        const uint8_t *p = data + (size_t)i * bps * ch;
        int16_t l = read_sample(p, fmt, bits);
        int16_t r = ch > 1 ? read_sample(p + bps, fmt, bits) : l;
        tmp[i * 2] = l;
        tmp[i * 2 + 1] = r;
    }
    free(data);

    uint32_t of = (uint32_t)(((uint64_t)n * 44100) / rate);
    if (of < 1) of = 1;
    int16_t *out = (int16_t *)malloc((size_t)of * 2 * sizeof(int16_t));
    if (!out) { free(tmp); return NULL; }
    for (uint32_t i = 0; i < of; i++) {
        uint64_t pos = (uint64_t)i * rate;
        uint32_t idx = (uint32_t)(pos / 44100);
        int frac = (int)(pos % 44100);
        uint32_t nx = idx + 1 < n ? idx + 1 : n - 1;
        if (idx >= n) idx = n - 1;
        for (int c = 0; c < 2; c++) {
            int a = tmp[idx * 2 + c], b = tmp[nx * 2 + c];
            out[i * 2 + c] = (int16_t)(a + (b - a) * frac / 44100);
        }
    }
    free(tmp);
    *out_frames = (int)of;
    return out;
}

static void load_sounds(const char *base) {
    for (int i = 0; i < NUM_SOUNDS; i++) {
        char path[300];
        snd[i].data = NULL;
        snd[i].frames = 0;
        const char *names[2] = {SND_NAME[i], SND_ALT[i]};
        for (int k = 0; k < 2 && !snd[i].data; k++) {
            if (!names[k]) continue;
            snprintf(path, sizeof(path), "%s%s", base, names[k]);
            snd[i].data = load_wav(path, &snd[i].frames);
            if (!snd[i].data) snd[i].data = load_wav(names[k], &snd[i].frames);
        }
    }
}

static void play_sound(int i) {
    if (i >= 0 && i < NUM_SOUNDS && snd[i].data) snd_req = i;
}

// mixes music + one effect into buf; returns 0 if nothing is playing
static int sfx_cur = -1, sfx_pos = 0, mus_pos = 0, mus_active = 0;

static int render_chunk(int16_t *buf) {
    if (snd_req >= 0) { sfx_cur = snd_req; snd_req = -1; sfx_pos = 0; }
    if (music_start) { music_start = 0; mus_pos = 0; mus_active = snd[SND_MUSIC].data != NULL; }
    if (sfx_cur < 0 && !mus_active) return 0;

    for (int i = 0; i < CHUNK; i++) {
        int l = 0, r = 0;
        if (mus_active) {
            if (mus_pos >= snd[SND_MUSIC].frames) {
                if (MUSIC_LOOP) mus_pos = 0; else mus_active = 0;
            }
            if (mus_active) {
                l += snd[SND_MUSIC].data[mus_pos * 2] * MUSIC_VOLUME / 100;
                r += snd[SND_MUSIC].data[mus_pos * 2 + 1] * MUSIC_VOLUME / 100;
                mus_pos++;
            }
        }
        if (sfx_cur >= 0) {
            if (sfx_pos < snd[sfx_cur].frames) {
                l += snd[sfx_cur].data[sfx_pos * 2];
                r += snd[sfx_cur].data[sfx_pos * 2 + 1];
                sfx_pos++;
            } else {
                sfx_cur = -1;
            }
        }
        if (l > 32767) l = 32767;
        if (l < -32768) l = -32768;
        if (r > 32767) r = 32767;
        if (r < -32768) r = -32768;
        buf[i * 2] = (int16_t)l;
        buf[i * 2 + 1] = (int16_t)r;
    }
    return 1;
}

static int audio_thread(SceSize args, void *argp) {
    static int16_t buf[CHUNK * 2] __attribute__((aligned(64)));
    int ch = sceAudioChReserve(PSP_AUDIO_NEXT_CHANNEL, CHUNK, PSP_AUDIO_FORMAT_STEREO);
    for (;;) {
        if (ch < 0 || !render_chunk(buf)) { sceKernelDelayThread(4000); continue; }
        sceAudioOutputBlocking(ch, PSP_AUDIO_VOLUME_MAX, buf);
    }
    return 0;
}

static void start_audio(void) {
    int thid = sceKernelCreateThread("audio_thread", audio_thread, 0x12, 0x10000, PSP_THREAD_ATTR_USER, NULL);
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

    // source window that gets mapped onto the whole screen
    int x0 = 0, y0 = 0, sw = (int)w, sh = (int)h;
    if (FILL_CROP) { // crop to 16:9 without distortion
        if ((long long)w * SCR_H > (long long)h * SCR_W) {
            sw = (int)(((long long)h * SCR_W) / SCR_H);
            x0 = ((int)w - sw) / 2;
        } else {
            sh = (int)(((long long)w * SCR_H) / SCR_W);
            y0 = ((int)h - sh) / 2;
        }
    }

    int cur = -1;
    for (int dy = 0; dy < SCR_H; dy++) {
        int srow = y0 + (int)(((long long)dy * sh) / SCR_H);
        while (cur < srow) { png_read_row(png, row, NULL); cur++; }
        uint32_t *out = dst + dy * BUF_W;
        for (int dx = 0; dx < SCR_W; dx++) {
            int scol = x0 + (int)(((long long)dx * sw) / SCR_W);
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

    load_sounds(base);
    start_audio();
    srand((unsigned int)sceKernelGetSystemTimeLow());

    int first_a_pressed = 0; // first_press.wav plays only once, on the very first A
    int first_done[NUM_PHOTOS] = {0, 0, 0};
    int last_k[NUM_PHOTOS] = {0, 0, 0};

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
                music_start = 1; // provision.wav
            }
        } else {
            if (pressed & PSP_CTRL_RIGHT) { index = (index + 1) % NUM_PHOTOS; dirty = 1; }
            if (pressed & PSP_CTRL_LEFT)  { index = (index + NUM_PHOTOS - 1) % NUM_PHOTOS; dirty = 1; }

            // A (Cross/Circle): very first press = first_press.wav; after that on each photo: first X.1, then random from the rest
            if ((pressed & (PSP_CTRL_CROSS | PSP_CTRL_CIRCLE)) && !first_a_pressed) {
                first_a_pressed = 1;
                play_sound(0); // first_press.wav
            } else if (pressed & (PSP_CTRL_CROSS | PSP_CTRL_CIRCLE)) {
                int k = 0;
                if (!first_done[index]) {
                    first_done[index] = 1;
                } else {
                    int n = PHOTO_COUNT[index] - 1; // sounds X.2 ... X.n
                    if (n > 0) {
                        do { k = 1 + rand() % n; } while (n > 1 && k == last_k[index]);
                    }
                }
                last_k[index] = k;
                play_sound(PHOTO_FIRST[index] + k);
            }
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
