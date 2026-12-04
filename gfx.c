#include "value.h"
#include "raylib.h"
#include <string.h>
#include <math.h>
#include <ctype.h>

static double num(Value v) {
    if (v.type == VAL_INT) return (double)ISK_AS_INT(v);
    if (v.type == VAL_FLOAT) return ISK_AS_FLOAT(v);
    if (v.type == VAL_BOOL) return ISK_AS_BOOL(v) ? 1.0 : 0.0;
    return 0.0;
}

static int inum(Value v) { return (int)num(v); }

static Color color_from(Value v) {
    int64_t raw = ISK_IS_INT(v) ? ISK_AS_INT(v) : (int64_t)num(v);
    Color c = { 255, 255, 255, 255 };
    if (raw > 0xFFFFFF) {
        int64_t t = raw & 0xFFFFFFFFLL;
        c.r = (unsigned char)((t >> 16) & 255);
        c.g = (unsigned char)((t >> 8) & 255);
        c.b = (unsigned char)(t & 255);
        c.a = (unsigned char)((t >> 24) & 255);
    } else {
        c.r = (unsigned char)((raw >> 16) & 255);
        c.g = (unsigned char)((raw >> 8) & 255);
        c.b = (unsigned char)(raw & 255);
    }
    return c;
}

static const char* text_arg(Value v) {
    if (v.type == VAL_OBJ && ISK_AS_OBJ(v)->type == OBJ_STRING) return ISK_AS_STRING(v)->chars;
    return "";
}

static int key_code(const char* name) {
    if (!name || !name[0]) return 0;
    if (name[1] == '\0') {
        char c = (char)tolower((unsigned char)name[0]);
        if (c >= 'a' && c <= 'z') return KEY_A + (c - 'a');
        if (c >= '0' && c <= '9') return KEY_ZERO + (c - '0');
    }
    if (!strcmp(name, "space")) return KEY_SPACE;
    if (!strcmp(name, "enter") || !strcmp(name, "return")) return KEY_ENTER;
    if (!strcmp(name, "escape") || !strcmp(name, "esc")) return KEY_ESCAPE;
    if (!strcmp(name, "left")) return KEY_LEFT;
    if (!strcmp(name, "right")) return KEY_RIGHT;
    if (!strcmp(name, "up")) return KEY_UP;
    if (!strcmp(name, "down")) return KEY_DOWN;
    if (!strcmp(name, "shift")) return KEY_LEFT_SHIFT;
    if (!strcmp(name, "ctrl") || !strcmp(name, "control")) return KEY_LEFT_CONTROL;
    if (!strcmp(name, "alt")) return KEY_LEFT_ALT;
    if (!strcmp(name, "tab")) return KEY_TAB;
    if (!strcmp(name, "backspace")) return KEY_BACKSPACE;
    if (!strcmp(name, "delete")) return KEY_DELETE;
    if (!strcmp(name, "home")) return KEY_HOME;
    if (!strcmp(name, "end")) return KEY_END;
    if (!strcmp(name, "pageup")) return KEY_PAGE_UP;
    if (!strcmp(name, "pagedown")) return KEY_PAGE_DOWN;
    return 0;
}

static bool g_init(VM* vm, int argc, Value* args, Value* out) {
    if (argc < 3) return isk_vm_runtime_error(vm, "gfx.init(width, height, title)");
    SetConfigFlags(FLAG_MSAA_4X_HINT | FLAG_WINDOW_RESIZABLE);
    InitWindow(inum(args[0]), inum(args[1]), text_arg(args[2]));
    SetTargetFPS(60);
    vm->gfx_active = true;
    *out = ISK_BOOL(IsWindowReady());
    return true;
}

static bool g_close(VM* vm, int argc, Value* args, Value* out) {
    (void)argc; (void)args;
    if (IsWindowReady()) CloseWindow();
    vm->gfx_active = false;
    *out = ISK_NIL;
    return true;
}

static bool g_begin(VM* vm, int argc, Value* args, Value* out) {
    (void)vm; (void)argc; (void)args;
    if (IsWindowReady()) BeginDrawing();
    *out = ISK_NIL;
    return true;
}

static bool g_end(VM* vm, int argc, Value* args, Value* out) {
    (void)vm; (void)argc; (void)args;
    if (IsWindowReady()) EndDrawing();
    *out = ISK_NIL;
    return true;
}

static bool g_should_close(VM* vm, int argc, Value* args, Value* out) {
    (void)vm; (void)argc; (void)args;
    *out = ISK_BOOL(WindowShouldClose());
    return true;
}

static bool g_clear(VM* vm, int argc, Value* args, Value* out) {
    (void)vm;
    if (argc >= 3) {
        ClearBackground((Color){ (unsigned char)inum(args[0]), (unsigned char)inum(args[1]), (unsigned char)inum(args[2]), 255 });
    }
    *out = ISK_NIL;
    return true;
}

static bool g_circle(VM* vm, int argc, Value* args, Value* out) {
    (void)vm;
    if (argc >= 4) DrawCircleV((Vector2){ (float)num(args[0]), (float)num(args[1]) }, (float)num(args[2]), color_from(args[3]));
    *out = ISK_NIL;
    return true;
}

static bool g_circle_lines(VM* vm, int argc, Value* args, Value* out) {
    (void)vm;
    if (argc >= 4) DrawCircleLines(inum(args[0]), inum(args[1]), (float)num(args[2]), color_from(args[3]));
    *out = ISK_NIL;
    return true;
}

static bool g_rect(VM* vm, int argc, Value* args, Value* out) {
    (void)vm;
    if (argc >= 5) DrawRectangle(inum(args[0]), inum(args[1]), inum(args[2]), inum(args[3]), color_from(args[4]));
    *out = ISK_NIL;
    return true;
}

static bool g_rect_lines(VM* vm, int argc, Value* args, Value* out) {
    (void)vm;
    if (argc >= 5) DrawRectangleLines(inum(args[0]), inum(args[1]), inum(args[2]), inum(args[3]), color_from(args[4]));
    *out = ISK_NIL;
    return true;
}

static bool g_line(VM* vm, int argc, Value* args, Value* out) {
    (void)vm;
    if (argc >= 5) DrawLine(inum(args[0]), inum(args[1]), inum(args[2]), inum(args[3]), color_from(args[4]));
    *out = ISK_NIL;
    return true;
}

static bool g_triangle(VM* vm, int argc, Value* args, Value* out) {
    (void)vm;
    if (argc >= 7) {
        DrawTriangle((Vector2){ (float)num(args[0]), (float)num(args[1]) },
                     (Vector2){ (float)num(args[2]), (float)num(args[3]) },
                     (Vector2){ (float)num(args[4]), (float)num(args[5]) }, color_from(args[6]));
    }
    *out = ISK_NIL;
    return true;
}

static bool g_poly(VM* vm, int argc, Value* args, Value* out) {
    (void)vm;
    if (argc >= 6) DrawPoly((Vector2){ (float)num(args[0]), (float)num(args[1]) },
                            inum(args[2]), (float)num(args[3]), (float)num(args[4]), color_from(args[5]));
    *out = ISK_NIL;
    return true;
}

static bool g_text(VM* vm, int argc, Value* args, Value* out) {
    (void)vm;
    if (argc >= 5) DrawText(text_arg(args[2]), inum(args[0]), inum(args[1]), inum(args[3]), color_from(args[4]));
    *out = ISK_NIL;
    return true;
}

static bool g_text_width(VM* vm, int argc, Value* args, Value* out) {
    (void)vm;
    if (argc >= 2) *out = ISK_INT(MeasureText(text_arg(args[0]), inum(args[1])));
    else *out = ISK_INT(0);
    return true;
}

static bool g_draw_fps(VM* vm, int argc, Value* args, Value* out) {
    (void)vm;
    if (argc >= 2) DrawFPS(inum(args[0]), inum(args[1]));
    *out = ISK_NIL;
    return true;
}

static bool g_key(VM* vm, int argc, Value* args, Value* out) {
    (void)vm;
    *out = ISK_BOOL(argc >= 1 && IsKeyDown(key_code(text_arg(args[0]))));
    return true;
}

static bool g_key_pressed(VM* vm, int argc, Value* args, Value* out) {
    (void)vm;
    *out = ISK_BOOL(argc >= 1 && IsKeyPressed(key_code(text_arg(args[0]))));
    return true;
}

static bool g_key_released(VM* vm, int argc, Value* args, Value* out) {
    (void)vm;
    *out = ISK_BOOL(argc >= 1 && IsKeyReleased(key_code(text_arg(args[0]))));
    return true;
}

static bool g_mouse_button(VM* vm, int argc, Value* args, Value* out) {
    (void)vm;
    *out = ISK_BOOL(argc >= 1 && IsMouseButtonDown(inum(args[0])));
    return true;
}

static bool g_mouse_pressed(VM* vm, int argc, Value* args, Value* out) {
    (void)vm;
    *out = ISK_BOOL(argc >= 1 && IsMouseButtonPressed(inum(args[0])));
    return true;
}

static bool g_mouse_x(VM* vm, int argc, Value* args, Value* out) {
    (void)vm; (void)argc; (void)args;
    *out = ISK_INT(GetMouseX());
    return true;
}

static bool g_mouse_y(VM* vm, int argc, Value* args, Value* out) {
    (void)vm; (void)argc; (void)args;
    *out = ISK_INT(GetMouseY());
    return true;
}

static bool g_wheel(VM* vm, int argc, Value* args, Value* out) {
    (void)vm; (void)argc; (void)args;
    *out = ISK_FLOAT(GetMouseWheelMove());
    return true;
}

static bool g_time(VM* vm, int argc, Value* args, Value* out) {
    (void)vm; (void)argc; (void)args;
    *out = ISK_FLOAT(GetTime());
    return true;
}

static bool g_dt(VM* vm, int argc, Value* args, Value* out) {
    (void)vm; (void)argc; (void)args;
    *out = ISK_FLOAT(GetFrameTime());
    return true;
}

static bool g_fps(VM* vm, int argc, Value* args, Value* out) {
    (void)vm; (void)argc; (void)args;
    *out = ISK_INT(GetFPS());
    return true;
}

static bool g_set_fps(VM* vm, int argc, Value* args, Value* out) {
    (void)vm;
    if (argc >= 1) SetTargetFPS(inum(args[0]));
    *out = ISK_NIL;
    return true;
}

static bool g_width(VM* vm, int argc, Value* args, Value* out) {
    (void)vm; (void)argc; (void)args;
    *out = ISK_INT(GetScreenWidth());
    return true;
}

static bool g_height(VM* vm, int argc, Value* args, Value* out) {
    (void)vm; (void)argc; (void)args;
    *out = ISK_INT(GetScreenHeight());
    return true;
}

static bool g_rgba(VM* vm, int argc, Value* args, Value* out) {
    (void)vm;
    int r = argc >= 1 ? inum(args[0]) : 0;
    int g = argc >= 2 ? inum(args[1]) : 0;
    int b = argc >= 3 ? inum(args[2]) : 0;
    int a = argc >= 4 ? inum(args[3]) : 255;
    *out = ISK_INT((int64_t)((1ULL << 32) | ((uint64_t)(a & 255) << 24) |
                             ((uint64_t)(r & 255) << 16) | ((uint64_t)(g & 255) << 8) | (uint64_t)(b & 255)));
    return true;
}

static bool g_color(VM* vm, int argc, Value* args, Value* out) {
    (void)vm;
    int r = argc >= 1 ? inum(args[0]) : 0;
    int g = argc >= 2 ? inum(args[1]) : 0;
    int b = argc >= 3 ? inum(args[2]) : 0;
    *out = ISK_INT((int64_t)(((r & 255) << 16) | ((g & 255) << 8) | (b & 255)));
    return true;
}

static bool g_random_color(VM* vm, int argc, Value* args, Value* out) {
    (void)vm; (void)argc; (void)args;
    *out = ISK_INT((int64_t)(0xFF000000u | ((uint32_t)(GetRandomValue(0, 255) << 16) |
                     (uint32_t)(GetRandomValue(0, 255) << 8) | (uint32_t)GetRandomValue(0, 255))));
    return true;
}

static bool g_screenshot(VM* vm, int argc, Value* args, Value* out) {
    (void)vm;
    if (argc >= 1) TakeScreenshot(text_arg(args[0]));
    *out = ISK_NIL;
    return true;
}

static void add_gfx(VM* vm, ObjMap* map, const char* name, NativeFn fn, int arity) {
    ObjString* key = isk_string_new(vm, name, (int)strlen(name));
    ObjNative* native = isk_native_new(vm, name, fn, arity);
    isk_vm_push(vm, ISK_OBJ(key));
    isk_vm_push(vm, ISK_OBJ(native));
    isk_map_set(vm, map, ISK_OBJ(key), ISK_OBJ(native));
    isk_vm_pop(vm);
    isk_vm_pop(vm);
}

void isk_install_gfx(VM* vm) {
    ObjMap* map = isk_map_new(vm);
    isk_vm_push(vm, ISK_OBJ(map));
    add_gfx(vm, map, "init", g_init, -1);
    add_gfx(vm, map, "close", g_close, 0);
    add_gfx(vm, map, "begin", g_begin, 0);
    add_gfx(vm, map, "end", g_end, 0);
    add_gfx(vm, map, "frame", g_end, 0);
    add_gfx(vm, map, "should_close", g_should_close, 0);
    add_gfx(vm, map, "clear", g_clear, -1);
    add_gfx(vm, map, "circle", g_circle, -1);
    add_gfx(vm, map, "circle_lines", g_circle_lines, -1);
    add_gfx(vm, map, "rect", g_rect, -1);
    add_gfx(vm, map, "rect_lines", g_rect_lines, -1);
    add_gfx(vm, map, "line", g_line, -1);
    add_gfx(vm, map, "triangle", g_triangle, -1);
    add_gfx(vm, map, "poly", g_poly, -1);
    add_gfx(vm, map, "text", g_text, -1);
    add_gfx(vm, map, "text_width", g_text_width, -1);
    add_gfx(vm, map, "draw_fps", g_draw_fps, -1);
    add_gfx(vm, map, "key", g_key, -1);
    add_gfx(vm, map, "key_pressed", g_key_pressed, -1);
    add_gfx(vm, map, "key_released", g_key_released, -1);
    add_gfx(vm, map, "mouse_button", g_mouse_button, -1);
    add_gfx(vm, map, "mouse_pressed", g_mouse_pressed, -1);
    add_gfx(vm, map, "mouse_x", g_mouse_x, 0);
    add_gfx(vm, map, "mouse_y", g_mouse_y, 0);
    add_gfx(vm, map, "wheel", g_wheel, 0);
    add_gfx(vm, map, "time", g_time, 0);
    add_gfx(vm, map, "dt", g_dt, 0);
    add_gfx(vm, map, "fps", g_fps, 0);
    add_gfx(vm, map, "set_fps", g_set_fps, -1);
    add_gfx(vm, map, "width", g_width, 0);
    add_gfx(vm, map, "height", g_height, 0);
    add_gfx(vm, map, "rgba", g_rgba, -1);
    add_gfx(vm, map, "color", g_color, -1);
    add_gfx(vm, map, "random_color", g_random_color, 0);
    add_gfx(vm, map, "screenshot", g_screenshot, -1);
    isk_define_global(vm, "gfx", ISK_OBJ(map));
    isk_vm_pop(vm);
}
