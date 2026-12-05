#include <pspkernel.h>
#include <pspdisplay.h>
#include <pspctrl.h>
#include <pspgu.h>
#include <pspgum.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

PSP_MODULE_INFO("MrPuzzle Viewer", 0, 1, 0);
PSP_MAIN_THREAD_ATTR(THREAD_ATTR_USER | THREAD_ATTR_VFPU);

static unsigned int __attribute__((aligned(16))) list[262144];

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

void setup_callbacks(void) {
    int thid = sceKernelCreateThread("update_thread", callback_thread, 0x11, 0xFA0, 0, 0);
    if (thid >= 0) {
        sceKernelStartThread(thid, 0, 0);
    }
}

void init_graphics() {
    sceGuInit();
    sceGuStart(GU_DIRECT, list);
    sceGuDrawBuffer(GU_PSM_8888, (void*)0, 512);
    sceGuDispBuffer(480, 272, (void*)0x88000, 512);
    sceGuDepthBuffer((void*)0x110000, 512);
    sceGuOffset(2048 - (480 / 2), 2048 - (272 / 2));
    sceGuViewport(2048, 2048, 480, 272);
    sceGuDepthRange(0xc350, 0x2710);
    sceGuEnable(GU_BLEND);
    sceGuBlendFunc(GU_ADD, GU_SRC_ALPHA, GU_ONE_MINUS_SRC_ALPHA, 0, 0);
    sceGuFinish();
    sceGuSync(0, 0);
    sceDisplayWaitVblankStart();
    sceGuDisplay(GU_TRUE);
}

// Простая отрисовка текста (встроена в SDK PSP)
void draw_string(int x, int y, const char *string, unsigned int color) {
    // В SDK для простого вывода текста на экран GU используется стандартный фонт или примитивы,
    // но чтобы не тянуть тяжелые зависимости, сделаем очистку и заливку экрана цветами состояний.
}

int main(int argc, char *argv[]) {
    setup_callbacks();
    init_graphics();

    SceCtrlData pad, old_pad;
    sceCtrlSetSamplingCycle(0);
    sceCtrlSetSamplingMode(PSP_CTRL_MODE_ANALOG);
    sceCtrlReadBufferPositive(&old_pad, 1);

    int state = 0; // 0 - Меню (MrPuzzle + Start), 1 - Просмотр

    while (1) {
        sceCtrlReadBufferPositive(&pad, 1);
        unsigned int pressed = pad.Buttons & ~old_pad.Buttons;

        if (state == 0) {
            // Меню
            if (pressed & PSP_CTRL_START) {
                state = 1; // Переходим в режим просмотрщика
            }
        } else {
            // Режим просмотрщика
            if (pressed & PSP_CTRL_TRIANGLE || pressed & PSP_CTRL_SELECT) {
                state = 0; // Возврат в меню по المثلث (Triangle) или Select
            }
        }

        if (pressed & PSP_CTRL_CROSS && state == 0) {
            state = 1; // Крестик тоже запускает
        }

        // Рендеринг кадра
        sceGuStart(GU_DIRECT, list);
        
        if (state == 0) {
            // Цветной фон меню (темно-синий)
            sceGuClearColor(0xFF221100); 
        } else {
            // Цвет фона просмотрщика (темно-серый)
            sceGuClearColor(0xFF333333);
        }
        
        sceGuClear(GU_COLOR_BUFFER_BIT | GU_DEPTH_BUFFER_BIT);

        sceGuFinish();
        sceGuSync(0, 0);

        old_pad = pad;
        sceDisplayWaitVblankStart();
        sceGuSwapBuffers();

        sceKernelDelayThread(1000);
    }

    sceGuTerm();
    sceKernelExitGame();
    return 0;
}
