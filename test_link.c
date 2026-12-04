#include "raylib.h"
#include <stdio.h>
int main(void) {
    printf("raylib %s\n", RAYLIB_VERSION);
    InitWindow(320, 200, "link test");
    printf("window ready: %d\n", IsWindowReady());
    CloseWindow();
    return 0;
}
