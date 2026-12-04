#include "value.h"
#include "lexer.h"
#include "parser.h"
#include "compiler.h"
#include <stdlib.h>
#include <string.h>
#include <stdint.h>

#ifdef _WIN32
/* Declared directly to avoid windows.h's TokenType colliding with ours. */
__declspec(dllimport) unsigned long __stdcall GetModuleFileNameA(void* module, char* filename, unsigned long size);
#endif

/* An executable built by `iskra --build` is a copy of iskra.exe with the
   script appended, followed by an 8-byte length and a 16-byte magic marker.
   Windows ignores trailing bytes after the PE image, so the copy still runs. */
static const unsigned char EMBED_MAGIC[16] = {
    'I', 'S', 'K', 'R', 'A', '_', 'E', 'M', 'B', 'E', 'D', '_', 'V', '1', 0, 0
};
#define EMBED_TRAILER 24

static char* read_file(const char* path, int* out_len) {
    FILE* file = fopen(path, "rb");
    if (!file) return NULL;
    fseek(file, 0, SEEK_END);
    long size = ftell(file);
    fseek(file, 0, SEEK_SET);
    if (size < 0) { fclose(file); return NULL; }
    char* data = (char*)malloc((size_t)size + 1);
    if (!data) { fclose(file); return NULL; }
    size_t got = fread(data, 1, (size_t)size, file);
    fclose(file);
    data[got] = '\0';
    if (out_len) *out_len = (int)got;
    return data;
}

static bool self_path(char* buffer, size_t size) {
#ifdef _WIN32
    unsigned long n = GetModuleFileNameA(NULL, buffer, (unsigned long)size);
    return n > 0 && (size_t)n < size;
#else
    (void)buffer; (void)size;
    return false;
#endif
}

/* Read the script appended to this executable, if any. */
static char* read_embedded_source(void) {
    char path[2048];
    if (!self_path(path, sizeof(path))) return NULL;
    FILE* f = fopen(path, "rb");
    if (!f) return NULL;

    if (fseek(f, 0, SEEK_END) != 0) { fclose(f); return NULL; }
    long size = ftell(f);
    if (size < (long)EMBED_TRAILER) { fclose(f); return NULL; }
    if (fseek(f, size - (long)EMBED_TRAILER, SEEK_SET) != 0) { fclose(f); return NULL; }

    unsigned char trailer[EMBED_TRAILER];
    if (fread(trailer, 1, EMBED_TRAILER, f) != EMBED_TRAILER) { fclose(f); return NULL; }
    if (memcmp(trailer + 8, EMBED_MAGIC, 16) != 0) { fclose(f); return NULL; }

    uint64_t length = 0;
    for (int i = 0; i < 8; i++) length |= (uint64_t)trailer[i] << (8 * i);
    if (length > (uint64_t)(size - (long)EMBED_TRAILER)) { fclose(f); return NULL; }

    long offset = size - (long)EMBED_TRAILER - (long)length;
    if (fseek(f, offset, SEEK_SET) != 0) { fclose(f); return NULL; }
    char* data = (char*)malloc((size_t)length + 1);
    if (!data) { fclose(f); return NULL; }
    size_t got = fread(data, 1, (size_t)length, f);
    fclose(f);
    data[got] = '\0';
    return data;
}

static void default_output_name(const char* input, char* out, size_t size) {
    size_t len = strlen(input);
    if (len + 5 >= size) len = size - 5;
    memcpy(out, input, len);
    out[len] = '\0';

    size_t last_sep = (size_t)-1;
    for (size_t i = 0; i < len; i++)
        if (out[i] == '/' || out[i] == '\\') last_sep = i;

    size_t dot = len;
    for (size_t i = len; i > last_sep + 1; i--) {
        if (out[i - 1] == '.') { dot = i - 1; break; }
    }
    if (dot < len) out[dot] = '\0';
    strncat(out, ".exe", size - strlen(out) - 1);
}

static int build_exe(const char* input, const char* output_arg) {
    int script_len = 0;
    char* script = read_file(input, &script_len);
    if (!script) {
        fprintf(stderr, "iskra: cannot read '%s'\n", input);
        return 2;
    }

    char output[2048];
    if (output_arg) {
        if (strlen(output_arg) >= sizeof(output)) {
            fprintf(stderr, "iskra: output path is too long\n");
            free(script);
            return 2;
        }
        strcpy(output, output_arg);
    } else {
        default_output_name(input, output, sizeof(output));
    }

    char self[2048];
    if (!self_path(self, sizeof(self))) {
        fprintf(stderr, "iskra: cannot locate the interpreter executable\n");
        free(script);
        return 2;
    }

    FILE* src = fopen(self, "rb");
    if (!src) {
        fprintf(stderr, "iskra: cannot open '%s'\n", self);
        free(script);
        return 2;
    }
    FILE* dst = fopen(output, "wb");
    if (!dst) {
        fprintf(stderr, "iskra: cannot write '%s' (is it running or read-only?)\n", output);
        fclose(src);
        free(script);
        return 2;
    }

    char buffer[65536];
    size_t got;
    while ((got = fread(buffer, 1, sizeof(buffer), src)) > 0) {
        if (fwrite(buffer, 1, got, dst) != got) {
            fprintf(stderr, "iskra: write failed for '%s'\n", output);
            fclose(src); fclose(dst);
            free(script);
            return 2;
        }
    }
    fclose(src);

    unsigned char length_bytes[8];
    uint64_t length = (uint64_t)script_len;
    for (int i = 0; i < 8; i++) length_bytes[i] = (unsigned char)((length >> (8 * i)) & 0xFF);

    bool ok = fwrite(script, 1, (size_t)script_len, dst) == (size_t)script_len &&
              fwrite(length_bytes, 1, 8, dst) == 8 &&
              fwrite(EMBED_MAGIC, 1, 16, dst) == 16;
    if (fclose(dst) != 0) ok = false;
    free(script);

    if (!ok) {
        fprintf(stderr, "iskra: failed to finish '%s'\n", output);
        return 2;
    }
    printf("Built %s (%d bytes of Iskra source)\n", output, script_len);
    return 0;
}

static int run_source(VM* vm, const char* source, const char* name, bool check_only) {
    vm->gc_enabled = false;
    TokenArray tokens;
    if (!isk_tokenize(vm, source, &tokens)) {
        isk_tokens_free(&tokens);
        vm->gc_enabled = true;
        return 1;
    }
    bool ok = false;
    Node* program = isk_parse_ex(vm, &tokens, name, &ok);
    isk_tokens_free(&tokens);
    if (!ok) {
        isk_node_free(program);
        vm->gc_enabled = true;
        return 1;
    }
    ObjFunction* script = isk_compile(vm, program, &ok);
    isk_node_free(program);
    if (!ok) {
        vm->gc_enabled = true;
        return 1;
    }
    if (check_only) {
        printf("%s: syntax OK\n", name);
        vm->gc_enabled = true;
        return 0;
    }
    bool ran = isk_vm_run(vm, script);
    vm->gc_enabled = true;
    return ran ? 0 : 1;
}

static void setup_vm(VM* vm, int argc, char** argv, int arg_start) {
    isk_vm_init(vm);
    vm->gc_enabled = false;
    ObjList* arg_list = isk_list_new(vm);
    isk_vm_push(vm, ISK_OBJ(arg_list));
    for (int i = arg_start; i < argc; i++) {
        ObjString* s = isk_string_new(vm, argv[i], (int)strlen(argv[i]));
        isk_vm_push(vm, ISK_OBJ(s));
        isk_list_push(vm, arg_list, ISK_OBJ(s));
        isk_vm_pop(vm);
    }
    isk_define_global(vm, "args", ISK_OBJ(arg_list));
    isk_vm_pop(vm);
    vm->gc_enabled = true;
}

static void repl(VM* vm) {
    printf("Iskra %s — simple like Python, fast like C\n", ISKRA_VERSION);
    printf("Type :help for help, :quit to exit. Blocks work on one line: if x: print(x)\n");
    char line[8192];
    for (;;) {
        printf("iskra> ");
        fflush(stdout);
        if (!fgets(line, sizeof(line), stdin)) break;
        if (!strcmp(line, ":quit\n") || !strcmp(line, ":q\n")) break;
        if (!strcmp(line, ":help\n")) {
            printf("  :help   show this help\n");
            printf("  :quit   exit\n");
            printf("  let x = 10\n");
            printf("  fn add(a, b): return a + b\n");
            printf("  for i in range(5): print(i)\n");
            continue;
        }
        run_source(vm, line, "<repl>", false);
    }
}

static void usage(void) {
    printf("Iskra %s — a small, fast, Python-like language\n\n", ISKRA_VERSION);
    printf("Usage:\n");
    printf("  iskra <file.isk> [args...]   run a program\n");
    printf("  iskra -e \"code\" [args...]    evaluate code\n");
    printf("  iskra --check <file.isk>     compile without running\n");
    printf("  iskra --build <file.isk> [-o <app.exe>]\n");
    printf("                               build a standalone executable\n");
    printf("  iskra                        start the REPL\n");
    printf("  iskra -h | --help            show this help\n");
    printf("  iskra -v | --version         show version\n\n");
    printf("Examples:\n");
    printf("  iskra examples/hello.isk\n");
    printf("  iskra examples/fib.isk\n");
    printf("  iskra examples/particles.isk\n");
    printf("  iskra --build examples/hello.isk\n");
    printf("  iskra --build examples/particles.isk -o particles.exe\n");
}

int main(int argc, char** argv) {
    /* A built executable carries its script inside itself. */
    char* embedded = read_embedded_source();
    if (embedded) {
        VM vm;
        setup_vm(&vm, argc, argv, 1);
        char app_path[2048];
        const char* app_name = self_path(app_path, sizeof(app_path)) ? app_path : "<app>";
        int status = run_source(&vm, embedded, app_name, false);
        free(embedded);
        isk_vm_free(&vm);
        return status;
    }

    const char* file = NULL;
    const char* eval = NULL;
    bool check = false;
    int arg_start = argc;

    for (int i = 1; i < argc; i++) {
        const char* a = argv[i];
        if (!strcmp(a, "-h") || !strcmp(a, "--help")) { usage(); return 0; }
        if (!strcmp(a, "-v") || !strcmp(a, "--version")) {
            printf("Iskra %s (gcc %s)\n", ISKRA_VERSION, __VERSION__);
            return 0;
        }
        if (!strcmp(a, "--build") || !strcmp(a, "-b")) {
            if (i + 1 >= argc) { fprintf(stderr, "iskra: --build needs a .isk file\n"); return 2; }
            const char* input = argv[++i];
            const char* output = NULL;
            if (i + 1 < argc && (!strcmp(argv[i + 1], "-o") || !strcmp(argv[i + 1], "--output"))) {
                if (i + 2 >= argc) { fprintf(stderr, "iskra: -o needs a path\n"); return 2; }
                output = argv[i + 2];
                i += 2;
            }
            return build_exe(input, output);
        }
        if (!strcmp(a, "-e") || !strcmp(a, "--eval")) {
            if (i + 1 >= argc) { fprintf(stderr, "iskra: -e needs code\n"); return 2; }
            eval = argv[++i];
            arg_start = i + 1;
            break;
        }
        if (!strcmp(a, "--check")) { check = true; continue; }
        if (a[0] == '-') { fprintf(stderr, "iskra: unknown option '%s'\n", a); return 2; }
        file = a;
        arg_start = i + 1;
        break;
    }

    VM vm;
    setup_vm(&vm, argc, argv, arg_start);

    int status = 0;
    if (eval) {
        status = run_source(&vm, eval, "<eval>", check);
    } else if (file) {
        int len = 0;
        char* source = read_file(file, &len);
        if (!source) {
            fprintf(stderr, "iskra: cannot read '%s'\n", file);
            isk_vm_free(&vm);
            return 2;
        }
        status = run_source(&vm, source, file, check);
        free(source);
    } else {
        repl(&vm);
    }
    isk_vm_free(&vm);
    return status;
}
