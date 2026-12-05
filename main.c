#include <pspkernel.h>
#include <pspctrl.h>
#include <SDL/SDL.h>
#include <SDL/SDL_image.h>
#include <stdio.h>

PSP_MODULE_INFO("ImageViewer", 0, 1, 0);
PSP_MAIN_THREAD_ATTR(THREAD_ATTR_USER | THREAD_ATTR_VFPU);

int exit_callback(int arg1, int arg2, void *common) {
    sceKernelExitGame();
    return 0;
}

int callback_thread(SceSize args, void *argp) {
    int cbid = sceKernelCreateCallback("Exit Callback", exit_callback, NULL);
    sceKernelRegisterExitCallback(cbid);
    sceKernelSleepThreadCB();
    return 0;
}

int setup_callbacks(void) {
    int thid = sceKernelCreateThread("update_thread", callback_thread, 0x11, 0xFA0, 0, 0);
    if (thid >= 0) {
        sceKernelStartThread(thid, 0, 0);
    }
    return thid;
}

int main(int argc, char *argv[]) {
    setup_callbacks();

    if (SDL_Init(SDL_INIT_VIDEO) < 0) {
        sceKernelExitGame();
        return 1;
    }

    SDL_Surface *screen = SDL_SetVideoMode(480, 272, 32, SDL_SWSURFACE);
    if (!screen) {
        SDL_Quit();
        sceKernelExitGame();
        return 1;
    }

    IMG_Init(IMG_INIT_PNG | IMG_INIT_JPG);

    const char *files[] = {"1.png", "2.png", "3.png", "4.png"};
    const int total_images = 4;
    int current = 0;
    int need_redraw = 1;

    SceCtrlData pad, old_pad;
    sceCtrlSetSamplingCycle(0);
    sceCtrlSetSamplingMode(PSP_CTRL_MODE_ANALOG);
    sceCtrlReadBufferPositive(&old_pad, 1);

    while (1) {
        sceCtrlReadBufferPositive(&pad, 1);
        unsigned int pressed = pad.Buttons & ~old_pad.Buttons;

        if (pressed & PSP_CTRL_RIGHT) {
            current = (current + 1) % total_images;
            need_redraw = 1;
        } else if (pressed & PSP_CTRL_LEFT) {
            current = (current - 1 + total_images) % total_images;
            need_redraw = 1;
        } else if (pressed & PSP_CTRL_START) {
            break;
        }

        if (need_redraw) {
            SDL_FillRect(screen, NULL, SDL_MapRGB(screen->format, 0, 0, 0));
            SDL_Surface *img = IMG_Load(files[current]);
            if (img) {
                SDL_Surface *opt = SDL_DisplayFormat(img);
                SDL_FreeSurface(img);
                if (opt) {
                    SDL_Rect dst = {0, 0, 480, 272};
                    SDL_BlitSurface(opt, NULL, screen, &dst);
                    SDL_FreeSurface(opt);
                }
            }
            SDL_Flip(screen);
            need_redraw = 0;
        }

        old_pad = pad;
        sceKernelDelayThread(16000);
    }

    IMG_Quit();
    SDL_Quit();
    sceKernelExitGame();
    return 0;
}
