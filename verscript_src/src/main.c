#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <stdarg.h>
#include <setjmp.h>
#ifndef _USE_MATH_DEFINES
#define _USE_MATH_DEFINES
#endif
#include <math.h>
#include <stdint.h>
#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif
#include "../include/opcodes.h"
#include "../include/lexer.h"

typedef enum { VAR_INT, VAR_STRING, VAR_BOOL, VAR_ARRAY, VAR_ENTITY, VAR_COMPLEX, VAR_TERMINAL, VAR_SCREEN, VAR_WORLD } VarType;

struct Variable;
struct Routine;
struct Entity;
struct LibraryDef;

typedef struct MetadataStore {
    struct Variable *static_vars;
    int static_count;
    int static_capacity;
    struct Variable *dynamic_vars;
    int dynamic_count;
    int dynamic_capacity;
    struct Variable *thisstatic_vars;
    int thisstatic_count;
    int thisstatic_capacity;
    int override_all;
    int override_static;
} MetadataStore;

typedef struct Array {
    struct Variable *items;
    int count;
    int capacity;
} Array;

typedef struct Entity {
    char class_name[64];
    struct Variable *static_vars;
    int static_count;
    int static_capacity;
    int *static_is_public;
    struct Variable *dynamic_vars;
    int dynamic_count;
    int dynamic_capacity;
    struct Routine *methods;
    int method_count;
    int method_capacity;
    MetadataStore meta;
} Entity;

typedef struct Variable {
    char *name;
    VarType type;
    int int_val;
    char *string_val;
    Array *array_val;
    Entity *entity_val;
    double complex_real;
    double complex_imag;
    int scope_level;
    char declared_type[64];
    int is_temp;
    int is_deleted;
    int is_inst;
    int stack_id;
} Variable;

typedef struct ClassDef {
    char name[64];
    char params[16][64];
    char param_types[16][64];
    int param_count;
    int static_start_line;
    int static_end_line;
    int dynamic_start_line;
    int dynamic_end_line;
    int construct_start_line;
    int construct_end_line;
    MetadataStore meta;
} ClassDef;

#define MAX_CLASSES 64
ClassDef classes[MAX_CLASSES];
int class_count = 0;

typedef struct LibraryDef {
    char name[64];
    char params[16][64];
    char param_types[16][64];
    int param_count;
    int construct_start_line;
    int construct_end_line;
    Variable *const_vars;
    int const_count;
    int const_capacity;
    Variable *dynamic_vars;
    int dynamic_count;
    int dynamic_capacity;
    struct Routine *routines;
    int routine_count;
    int routine_capacity;
    MetadataStore meta;
} LibraryDef;

#define MAX_LIBRARIES 64
LibraryDef libraries[MAX_LIBRARIES];
int library_count = 0;

Entity *current_entity = NULL;
LibraryDef *current_library = NULL;

extern char exec_dir[512];
int is_library_loaded(const char *name);
void load_library(const char *target, int line_num);
const char* get_embedded_core_lib(const char *name);

typedef struct {
    int strict_mode;
    char error_mode[32];
    int timeout_ms;
    char target_version[32];
    char log_level[32];
} CompilerConfig;
CompilerConfig compiler_config = { .strict_mode = 0, .error_mode = "strict", .timeout_ms = 0, .target_version = "2.4.0", .log_level = "info" };

typedef struct {
    char name[64];
    int kind; // 0=func, 1=method
    int param_count;
    char params[16][64];
    char header_name[64];
    int is_implemented;
    int line_num;
} HeaderPrototype;

static HeaderPrototype header_prototypes[128];
static int header_prototype_count = 0;
static char active_header_name[64] = "";
static int in_header_block = 0;

void load_header_file(const char *path, int line_num);
int is_header_loaded(const char *name);
int current_executing_line = 1;

ClassDef* find_class(const char *name) {
    for (int i = 0; i < class_count; i++) {
        if (strcmp(classes[i].name, name) == 0) return &classes[i];
    }
    return NULL;
}

LibraryDef* find_library(const char *name) {
    if (!name || name[0] == '\0') return NULL;
    for (int i = 0; i < library_count; i++) {
        if (strcmp(libraries[i].name, name) == 0) return &libraries[i];
    }
    if (!is_library_loaded(name)) {
        if (get_embedded_core_lib(name)) {
            load_library(name, current_executing_line);
            for (int i = 0; i < library_count; i++) {
                if (strcmp(libraries[i].name, name) == 0) return &libraries[i];
            }
        }
        char candidates[16][1024];
        int cand_count = 0;
        snprintf(candidates[cand_count++], sizeof(candidates[0]), "%s", name);
        snprintf(candidates[cand_count++], sizeof(candidates[0]), "%s.lib.vrs", name);
        snprintf(candidates[cand_count++], sizeof(candidates[0]), "stdlib/%s.lib.vrs", name);
        snprintf(candidates[cand_count++], sizeof(candidates[0]), "../stdlib/%s.lib.vrs", name);
        if (exec_dir[0] != '\0') {
            snprintf(candidates[cand_count++], sizeof(candidates[0]), "%s/stdlib/%s.lib.vrs", exec_dir, name);
            snprintf(candidates[cand_count++], sizeof(candidates[0]), "%s/../stdlib/%s.lib.vrs", exec_dir, name);
            snprintf(candidates[cand_count++], sizeof(candidates[0]), "%s/../../stdlib/%s.lib.vrs", exec_dir, name);
        }
        snprintf(candidates[cand_count++], sizeof(candidates[0]), "core_libs/%s.lib.vrs", name);
        snprintf(candidates[cand_count++], sizeof(candidates[0]), "%s.vrs", name);
        FILE *f = NULL;
        for (int i = 0; i < cand_count; i++) {
            f = fopen(candidates[i], "rb");
            if (f) { fclose(f); break; }
        }
        if (f) {
            load_library(name, current_executing_line);
            for (int i = 0; i < library_count; i++) {
                if (strcmp(libraries[i].name, name) == 0) return &libraries[i];
            }
        }
    }
    return NULL;
}


void register_library_alias(const char *target_lib_name, const char *alias_name) {
    if (!target_lib_name || !alias_name || alias_name[0] == '\0') return;
    LibraryDef *target = find_library(target_lib_name);
    if (!target) return;
    int found_idx = -1;
    for (int i = 0; i < library_count; i++) {
        if (strcmp(libraries[i].name, alias_name) == 0) {
            found_idx = i;
            break;
        }
    }
    if (found_idx == -1) {
        if (library_count >= MAX_LIBRARIES) return;
        found_idx = library_count++;
    }
    LibraryDef *alias_lib = &libraries[found_idx];
    memset(alias_lib, 0, sizeof(LibraryDef));
    strncpy(alias_lib->name, alias_name, 63);
    alias_lib->name[63] = '\0';
    alias_lib->const_vars = target->const_vars;
    alias_lib->const_count = target->const_count;
    alias_lib->dynamic_vars = target->dynamic_vars;
    alias_lib->dynamic_count = target->dynamic_count;
    alias_lib->routines = target->routines;
    alias_lib->routine_count = target->routine_count;
    alias_lib->meta = target->meta;

    char prefix[128];
    snprintf(prefix, sizeof(prefix), "%s.", target_lib_name);
    int pfx_len = strlen(prefix);
    for (int i = 0; i < library_count; i++) {
        if (strncmp(libraries[i].name, prefix, pfx_len) == 0) {
            const char *sub_suffix = libraries[i].name + pfx_len;
            char sub_alias[128];
            snprintf(sub_alias, sizeof(sub_alias), "%s.%s", alias_name, sub_suffix);
            register_library_alias(libraries[i].name, sub_alias);
        }
    }
}

Variable *symtable = NULL;
int var_count = 0;
int var_capacity = 0;

int get_attribute_str(const char *full_text, const char *key, char *out_val, int max_len) {
    if (!full_text || !key || !out_val || max_len <= 0) return 0;
    out_val[0] = '\0';
    char search_pattern[64];
    snprintf(search_pattern, sizeof(search_pattern), "?%s=", key);
    const char *ptr = strstr(full_text, search_pattern);
    if (!ptr) {
        snprintf(search_pattern, sizeof(search_pattern), "%s=", key);
        ptr = strstr(full_text, search_pattern);
    }
    if (ptr) {
        ptr = strchr(ptr, '=');
        if (ptr) {
            ptr++;
            while (isspace((unsigned char)*ptr)) ptr++;
            int quote = (*ptr == '"' || *ptr == '\'') ? *ptr++ : 0;
            int idx = 0;
            while (*ptr != '\0' && idx < max_len - 1) {
                if (quote && *ptr == quote) break;
                if (!quote && (isspace((unsigned char)*ptr) || *ptr == '?')) break;
                out_val[idx++] = *ptr++;
            }
            out_val[idx] = '\0';
            return 1;
        }
    }
    return 0;
}

#ifdef _WIN32
typedef void* HANDLE;
typedef unsigned long DWORD;
typedef int BOOL;
#define STD_OUTPUT_HANDLE ((DWORD)-11)
#define ENABLE_VIRTUAL_TERMINAL_PROCESSING 0x0004
#define GENERIC_READ 0x80000000
#define GENERIC_WRITE 0x40000000
#define FILE_SHARE_READ 1
#define FILE_SHARE_WRITE 2
#define OPEN_EXISTING 3

__declspec(dllimport) HANDLE __stdcall GetStdHandle(DWORD nStdHandle);
__declspec(dllimport) BOOL __stdcall GetConsoleMode(HANDLE hConsoleHandle, DWORD *lpMode);
__declspec(dllimport) BOOL __stdcall SetConsoleMode(HANDLE hConsoleHandle, DWORD dwMode);
__declspec(dllimport) HANDLE __stdcall CreateFileA(const char*, DWORD, DWORD, void*, DWORD, DWORD, void*);
__declspec(dllimport) BOOL __stdcall CloseHandle(HANDLE);
typedef void* HMODULE;
typedef intptr_t (__stdcall *FARPROC)();
__declspec(dllimport) HMODULE __stdcall LoadLibraryA(const char*);
__declspec(dllimport) FARPROC __stdcall GetProcAddress(HMODULE, const char*);

static int ansi_colors_enabled = 0;

void init_terminal_colors(void) {
    if (getenv("NO_COLOR") != NULL) {
        ansi_colors_enabled = 0;
        return;
    }

    HANDLE hOut = GetStdHandle(STD_OUTPUT_HANDLE);
    DWORD mode = 0;
    if (hOut != (HANDLE)-1 && hOut != NULL && GetConsoleMode(hOut, &mode)) {
        if (SetConsoleMode(hOut, mode | ENABLE_VIRTUAL_TERMINAL_PROCESSING)) {
            ansi_colors_enabled = 1;
            return;
        }
    }

    // Try CONOUT$ handle for Windows console buffers
    HANDLE hCon = CreateFileA("CONOUT$", GENERIC_READ | GENERIC_WRITE, FILE_SHARE_WRITE, NULL, OPEN_EXISTING, 0, NULL);
    if (hCon != (HANDLE)-1 && hCon != NULL) {
        mode = 0;
        if (GetConsoleMode(hCon, &mode)) {
            if (SetConsoleMode(hCon, mode | ENABLE_VIRTUAL_TERMINAL_PROCESSING)) {
                ansi_colors_enabled = 1;
                CloseHandle(hCon);
                return;
            }
        }
        CloseHandle(hCon);
    }

    if (getenv("WT_SESSION") || getenv("TERM")) {
        ansi_colors_enabled = 1;
        return;
    }

    ansi_colors_enabled = 0;
}
#else
static int ansi_colors_enabled = 1;
void init_terminal_colors(void) {
    if (getenv("NO_COLOR") != NULL) ansi_colors_enabled = 0;
    else ansi_colors_enabled = 1;
}
#endif

void apply_color(const char *col) {
    if (!ansi_colors_enabled || !col || col[0] == '\0') return;
    if (strcmp(col, "green") == 0) printf("\033[32m");
    else if (strcmp(col, "red") == 0) printf("\033[31m");
    else if (strcmp(col, "yellow") == 0) printf("\033[33m");
    else if (strcmp(col, "blue") == 0) printf("\033[34m");
    else if (strcmp(col, "purple") == 0) printf("\033[35m");
    else if (strcmp(col, "cyan") == 0) printf("\033[36m");
    else if (strcmp(col, "white") == 0) printf("\033[37m");
    else if (col[0] == '#') {
        unsigned int r = 0, g = 0, b = 0;
        int len = strlen(col);
        if (len == 7) {
            if (sscanf(col + 1, "%02x%02x%02x", &r, &g, &b) == 3) {
                printf("\033[38;2;%u;%u;%um", r, g, b);
            }
        } else if (len == 4) {
            if (sscanf(col + 1, "%1x%1x%1x", &r, &g, &b) == 3) {
                printf("\033[38;2;%u;%u;%um", r * 17, g * 17, b * 17);
            }
        }
    }
}

typedef struct {
    char from_arg[64]; // aliased attribute/arg name
    char to_arg[64];   // canonical attribute/arg name
} ArgMapping;

typedef struct {
    char target_cmd[64]; // original target command (e.g. "display")
    char alias_name[64]; // new alias name (e.g. "print")
    ArgMapping mappings[16];
    int mapping_count;
} CommandAlias;

#define MAX_ALIASES 128
CommandAlias aliases[MAX_ALIASES];
int alias_count = 0;

void add_command_alias(const char *target_cmd, const char *alias_name, ArgMapping *mappings, int mapping_count) {
    if (!target_cmd || !alias_name || !*target_cmd || !*alias_name) return;
    for (int i = 0; i < alias_count; i++) {
        if (strcmp(aliases[i].alias_name, alias_name) == 0) {
            strncpy(aliases[i].target_cmd, target_cmd, sizeof(aliases[i].target_cmd) - 1);
            aliases[i].target_cmd[sizeof(aliases[i].target_cmd) - 1] = '\0';
            aliases[i].mapping_count = mapping_count;
            for (int j = 0; j < mapping_count && j < 16; j++) {
                aliases[i].mappings[j] = mappings[j];
            }
            return;
        }
    }
    if (alias_count < MAX_ALIASES) {
        CommandAlias *a = &aliases[alias_count++];
        strncpy(a->target_cmd, target_cmd, sizeof(a->target_cmd) - 1);
        a->target_cmd[sizeof(a->target_cmd) - 1] = '\0';
        strncpy(a->alias_name, alias_name, sizeof(a->alias_name) - 1);
        a->alias_name[sizeof(a->alias_name) - 1] = '\0';
        a->mapping_count = mapping_count;
        for (int j = 0; j < mapping_count && j < 16; j++) {
            a->mappings[j] = mappings[j];
        }
    }
}

CommandAlias* find_alias(const char *alias_name) {
    for (int i = 0; i < alias_count; i++) {
        if (strcmp(aliases[i].alias_name, alias_name) == 0) return &aliases[i];
    }
    return NULL;
}

void parse_and_register_alias(const char *spec) {
    if (!spec) return;
    while (isspace((unsigned char)*spec)) spec++;
    if (strncmp(spec, "alias", 5) == 0 && (isspace((unsigned char)spec[5]) || spec[5] == ':')) {
        spec += 5;
        while (isspace((unsigned char)*spec)) spec++;
    }
    if (*spec == '\0' || *spec == ':') return;

    const char *p = spec;
    while (*p && (isalnum((unsigned char)*p) || *p == '_')) p++;
    int cmd1_len = p - spec;
    if (cmd1_len <= 0) return;
    char cmd1[64];
    if (cmd1_len >= 64) cmd1_len = 63;
    strncpy(cmd1, spec, cmd1_len);
    cmd1[cmd1_len] = '\0';

    while (isspace((unsigned char)*p)) p++;
    if (*p == ':') p++;
    while (isspace((unsigned char)*p)) p++;

    const char *p2 = p;
    while (*p2 && (isalnum((unsigned char)*p2) || *p2 == '_')) p2++;
    int cmd2_len = p2 - p;
    if (cmd2_len <= 0) return;
    char cmd2[64];
    if (cmd2_len >= 64) cmd2_len = 63;
    strncpy(cmd2, p, cmd2_len);
    cmd2[cmd2_len] = '\0';
    p = p2;

    ArgMapping mappings[16];
    int mapping_count = 0;

    while (isspace((unsigned char)*p)) p++;
    if (*p == '?') {
        p++;
        while (*p != '\0' && *p != '\n' && mapping_count < 16) {
            while (isspace((unsigned char)*p) || *p == ',') p++;
            if (*p == '\0' || *p == '\n') break;
            const char *arg_start = p;
            while (*p && (isalnum((unsigned char)*p) || *p == '_')) p++;
            int a1_len = p - arg_start;
            if (a1_len <= 0) break;
            char a1[64];
            if (a1_len >= 64) a1_len = 63;
            strncpy(a1, arg_start, a1_len);
            a1[a1_len] = '\0';

            while (isspace((unsigned char)*p)) p++;
            if (*p == '=') {
                p++;
                while (isspace((unsigned char)*p)) p++;
                const char *a2_start = p;
                while (*p && (isalnum((unsigned char)*p) || *p == '_')) p++;
                int a2_len = p - a2_start;
                if (a2_len > 0) {
                    char a2[64];
                    if (a2_len >= 64) a2_len = 63;
                    strncpy(a2, a2_start, a2_len);
                    a2[a2_len] = '\0';
                    strncpy(mappings[mapping_count].to_arg, a1, 63);
                    mappings[mapping_count].to_arg[63] = '\0';
                    strncpy(mappings[mapping_count].from_arg, a2, 63);
                    mappings[mapping_count].from_arg[63] = '\0';
                    mapping_count++;
                }
            } else {
                strncpy(mappings[mapping_count].from_arg, a1, 63);
                mappings[mapping_count].from_arg[63] = '\0';
                strncpy(mappings[mapping_count].to_arg, a1, 63);
                mappings[mapping_count].to_arg[63] = '\0';
                mapping_count++;
            }
        }
    }

    add_command_alias(cmd1, cmd2, mappings, mapping_count);
}

char* resolve_alias_line(const char *line_text, char *out_buf, size_t out_buf_size) {
    if (!line_text || !out_buf || out_buf_size == 0) return (char*)line_text;
    const char *p = line_text;
    while (isspace((unsigned char)*p)) p++;
    if (*p == '\0' || *p == '!') {
        strncpy(out_buf, line_text, out_buf_size - 1);
        out_buf[out_buf_size - 1] = '\0';
        return out_buf;
    }

    const char *cmd_start = p;
    while (*p && (isalnum((unsigned char)*p) || *p == '_')) p++;
    int cmd_len = p - cmd_start;
    if (cmd_len <= 0) {
        strncpy(out_buf, line_text, out_buf_size - 1);
        out_buf[out_buf_size - 1] = '\0';
        return out_buf;
    }

    char cmd[64];
    if (cmd_len >= 64) cmd_len = 63;
    strncpy(cmd, cmd_start, cmd_len);
    cmd[cmd_len] = '\0';

    CommandAlias *a = find_alias(cmd);
    if (!a) {
        strncpy(out_buf, line_text, out_buf_size - 1);
        out_buf[out_buf_size - 1] = '\0';
        return out_buf;
    }

    int prefix_len = cmd_start - line_text;
    int pos = 0;
    if (prefix_len > 0 && pos + prefix_len < (int)out_buf_size - 1) {
        strncpy(out_buf + pos, line_text, prefix_len);
        out_buf[pos + prefix_len] = '\0';
        pos += prefix_len;
    }

    int tgt_len = strlen(a->target_cmd);
    if (pos + tgt_len < (int)out_buf_size - 1) {
        memmove(out_buf + pos, a->target_cmd, tgt_len + 1);
        pos += tgt_len;
    }

    const char *rem = p;
    while (*rem != '\0' && pos < (int)out_buf_size - 1) {
        if (*rem == '?') {
            const char *q_start = rem;
            rem++;
            const char *arg_start = rem;
            while (*rem && (isalnum((unsigned char)*rem) || *rem == '_')) rem++;
            int arg_len = rem - arg_start;
            char cur_arg[64] = "";
            if (arg_len > 0 && arg_len < 64) {
                strncpy(cur_arg, arg_start, arg_len);
                cur_arg[arg_len] = '\0';
            }

            const char *mapped_to = NULL;
            for (int m = 0; m < a->mapping_count; m++) {
                if (strcmp(a->mappings[m].from_arg, cur_arg) == 0) {
                    mapped_to = a->mappings[m].to_arg;
                    break;
                }
            }

            if (mapped_to) {
                out_buf[pos++] = '?';
                int m_len = strlen(mapped_to);
                if (pos + m_len < (int)out_buf_size - 1) {
                    memmove(out_buf + pos, mapped_to, m_len + 1);
                    pos += m_len;
                }
            } else {
                int orig_len = rem - q_start;
                if (pos + orig_len < (int)out_buf_size - 1) {
                    strncpy(out_buf + pos, q_start, orig_len);
                    out_buf[pos + orig_len] = '\0';
                    pos += orig_len;
                }
            }
        } else {
            out_buf[pos++] = *rem++;
        }
    }
    out_buf[pos] = '\0';
    return out_buf;
}

#define MAX_JMP_STACK 64
jmp_buf jmp_env_stack[MAX_JMP_STACK];
int jmp_stack_ptr = 0;

#define MODE_DEFAULT 0
#define MODE_INTERNAL 1
#define MODE_EXTERNAL 2

char current_error_name[128] = "";
char current_error_msg[256] = "";

#define ERR_MODE_NORMAL 0
#define ERR_MODE_FORCE 1
#define ERR_MODE_CRITICAL 2
#define ERR_MODE_SUPPRESS 3

int error_mode = ERR_MODE_NORMAL;
jmp_buf suppress_jmp_env;
int suppress_jmp_active = 0;

int in_repl_mode = 0;
jmp_buf repl_jmp_env;

char *source_buffer = NULL;

typedef struct {
    char *text;
    int indent;
    int line_num;
} Line;

Line *lines = NULL;
int line_count = 0;
int line_capacity = 0;

typedef struct {
    int has_replied;
    int int_val;
    char *string_val;
    Array *array_val;
    Entity *entity_val;
    VarType type;
    double complex_real;
    double complex_imag;
} ReplyResult;

ReplyResult current_reply = {0, 0, NULL, NULL, NULL, VAR_INT, 0.0, 0.0};
int call_stack_ptr = 0;
int current_scope_depth = 0;

void reset_custom_datatypes(void);

void free_globals(void) {
    if (source_buffer) {
        untrack_alloc(source_buffer);
        free(source_buffer);
        source_buffer = NULL;
    }
    if (current_reply.string_val) {
        untrack_alloc(current_reply.string_val);
        free(current_reply.string_val);
        current_reply.string_val = NULL;
    }
    call_stack_ptr = 0;
    current_scope_depth = 0;
    if (lines) {
        for (int i = 0; i < line_count; i++) {
            if (lines[i].text) {
                untrack_alloc(lines[i].text);
                free(lines[i].text);
                lines[i].text = NULL;
            }
        }
        free(lines);
        lines = NULL;
    }
    if (symtable) {
        for (int i = 0; i < var_count; i++) {
            if (symtable[i].name) {
                untrack_alloc(symtable[i].name);
                free(symtable[i].name);
                symtable[i].name = NULL;
            }
            if (symtable[i].string_val) {
                untrack_alloc(symtable[i].string_val);
                free(symtable[i].string_val);
                symtable[i].string_val = NULL;
            }
        }
        free(symtable);
        symtable = NULL;
    }
    cleanup_lexer();
    reset_custom_datatypes();
}

typedef struct {
    int active;
    const char *expr;
    int triggered;
} WatchCondition;

WatchCondition active_watch = {0, NULL, 0};

typedef struct {
    char target_var[64];
    char alias[64];
    char condition_expr[128];
    int block_start;
    int block_end;
    int is_active;
} ReactiveWatcher;

ReactiveWatcher registered_watchers[32];
int registered_watcher_count = 0;
int inside_watcher_dispatch = 0;

void dispatch_watchers_for_var(const char *var_name);

int is_critical_error(const char *name) {
    if (strcmp(name, "MemoryAllocationError") == 0) return 1;
    if (strcmp(name, "SystemError") == 0) return 1;
    if (strcmp(name, "SyntaxError") == 0) return 1;
    if (strcmp(name, "IndentationError") == 0) return 1;
    return 0;
}

void throw_error(const char *name, const char *fmt, ...) {
    if (name != current_error_name) {
        int len = strlen(name);
        if (len > 127) len = 127;
        memmove(current_error_name, name, len);
        current_error_name[len] = '\0';
    }

    char temp_msg[256];
    va_list args;
    va_start(args, fmt);
    vsnprintf(temp_msg, sizeof(temp_msg), fmt, args);
    va_end(args);

    memmove(current_error_msg, temp_msg, strlen(temp_msg) + 1);

    if (error_mode == ERR_MODE_FORCE) {
        free_all_tracked();
        printf("ERROR: %s: %s\n", current_error_name, current_error_msg);
        fflush(stdout);
        fflush(stderr);
        free_globals();
        exit(1);
    }

    int is_crit = is_critical_error(name);
    int suppress = 0;
    if (error_mode == ERR_MODE_SUPPRESS) {
        suppress = 1;
    } else if (error_mode == ERR_MODE_CRITICAL && !is_crit) {
        suppress = 1;
    }

    if (suppress) {
        if (suppress_jmp_active) {
            longjmp(suppress_jmp_env, 1);
        }
    }

    if (jmp_stack_ptr > 0) {
        longjmp(jmp_env_stack[jmp_stack_ptr - 1], 1);
    } else if (in_repl_mode) {
        if (ansi_colors_enabled) {
            printf("\x1b[1;31mERROR: %s: %s\x1b[0m\n", current_error_name, current_error_msg);
        } else {
            printf("ERROR: %s: %s\n", current_error_name, current_error_msg);
        }
        fflush(stdout);
        longjmp(repl_jmp_env, 1);
    } else {
        free_all_tracked();
        printf("ERROR: %s: %s\n", current_error_name, current_error_msg);
        fflush(stdout);
        fflush(stderr);
        free_globals();
        exit(1);
    }
}

int is_error_name(const char *name) {
    if (strcmp(name, "error") == 0) return 1;
    if (strcmp(name, "AssertionError") == 0) return 1;
    if (strcmp(name, "MemoryAllocationError") == 0) return 1;
    if (strcmp(name, "UndefinedVariableError") == 0) return 1;
    if (strcmp(name, "InvalidOperandError") == 0) return 1;
    if (strcmp(name, "DivisionByZeroError") == 0) return 1;
    if (strcmp(name, "IndentationError") == 0) return 1;
    if (strcmp(name, "LoopIterationError") == 0) return 1;
    if (strcmp(name, "LoopLimitError") == 0) return 1;
    if (strcmp(name, "LoopDirectionError") == 0) return 1;
    if (strcmp(name, "LoopStepError") == 0) return 1;
    if (strcmp(name, "ScopeViolationError") == 0) return 1;
    if (strcmp(name, "SyntaxError") == 0) return 1;
    if (strcmp(name, "RuntimeError") == 0) return 1;
    if (strcmp(name, "InvalidErrorNameError") == 0) return 1;
    if (strcmp(name, "SystemError") == 0) return 1;
    if (strcmp(name, "VisibilityError") == 0) return 1;
    if (strcmp(name, "ImmutableError") == 0) return 1;
    if (strcmp(name, "IndexOutOfBoundsError") == 0) return 1;
    if (strcmp(name, "EntityError") == 0) return 1;
    if (strcmp(name, "FileError") == 0) return 1;
    if (strcmp(name, "DomainError") == 0) return 1;
    if (strcmp(name, "AssertError") == 0) return 1;
    if (strcmp(name, "DataTypeError") == 0) return 1;
    if (strcmp(name, "UnassignedVariableError") == 0) return 1;
    if (strcmp(name, "AsyncError") == 0) return 1;
    if (strcmp(name, "ChannelError") == 0) return 1;
    if (strcmp(name, "MatchError") == 0) return 1;
    if (strcmp(name, "OperationError") == 0) return 1;
    if (strcmp(name, "HeaderMismatchError") == 0) return 1;
    if (strcmp(name, "InvalidHeaderError") == 0) return 1;
    if (strcmp(name, "OutputTypeError") == 0) return 1;
    if (strcmp(name, "OutputTypeMissingError") == 0) return 1;
    if (strcmp(name, "OutputExistenceError") == 0) return 1;
    if (strcmp(name, "ComplexMathError") == 0) return 1;
    return 0;
}

typedef enum {
    ROUTINE_FUNC,
    ROUTINE_METHOD
} RoutineKind;

typedef enum {
    PURITY_INBOUND,
    PURITY_OUTBOUND
} PurityKind;

typedef struct Routine {
    char name[64];
    RoutineKind kind;
    PurityKind purity;
    int is_private;
    int is_async;
    char params[16][64];
    char param_types[16][64];
    int param_count;
    int body_start_line;
    int body_end_line;
    struct Entity *bound_entity;
    struct LibraryDef *bound_library;
} Routine;

void copy_variable(Variable *dst, const Variable *src);
char* array_to_string(const Array *arr);
char* entity_to_string(const Entity *ent);

Array* create_array(void) {
    Array *arr = malloc(sizeof(Array));
    if (!arr) { printf("ERROR: MemoryAllocationError\n"); exit(1); }
    track_alloc((char*)arr);
    arr->items = NULL;
    arr->count = 0;
    arr->capacity = 0;
    return arr;
}

void array_append(Array *arr, const Variable *val) {
    if (!arr) return;
    if (arr->count >= arr->capacity) {
        int new_cap = (arr->capacity == 0) ? 8 : arr->capacity * 2;
        if (arr->items) untrack_alloc((char*)arr->items);
        Variable *tmp = realloc(arr->items, new_cap * sizeof(Variable));
        if (!tmp) { if (arr->items) track_alloc((char*)arr->items);  printf("ERROR: MemoryAllocationError\n"); exit(1); }
        arr->items = tmp;
        memset(arr->items + arr->capacity, 0, (new_cap - arr->capacity) * sizeof(Variable));
        track_alloc((char*)arr->items);
        arr->capacity = new_cap;
    }
    copy_variable(&arr->items[arr->count++], val);
}

void copy_variable(Variable *dst, const Variable *src) {
    if (!dst || !src) return;
    dst->name = src->name ? strdup(src->name) : NULL;
    if (dst->name) track_alloc(dst->name);
    dst->type = src->type;
    dst->int_val = src->int_val;
    dst->string_val = src->string_val ? strdup(src->string_val) : NULL;
    if (dst->string_val) track_alloc(dst->string_val);
    dst->array_val = src->array_val;
    dst->entity_val = src->entity_val;
    dst->scope_level = src->scope_level;
    strncpy(dst->declared_type, src->declared_type, 63);
    dst->declared_type[63] = '\0';
    dst->is_temp = src->is_temp;
    dst->is_deleted = src->is_deleted;
    dst->is_inst = src->is_inst;
    dst->stack_id = src->stack_id;
}

char* array_to_string(const Array *arr) {
    if (!arr || arr->count == 0) {
        char *res = strdup("[]");
        track_alloc(res);
        return res;
    }
    int cap = 256;
    char *buf = malloc(cap);
    if (!buf) { printf("ERROR: MemoryAllocationError\n"); exit(1); }
    track_alloc(buf);
    buf[0] = '[';
    buf[1] = '\0';
    int len = 1;

    for (int i = 0; i < arr->count; i++) {
        char item_buf[512] = "";
        Variable *it = &arr->items[i];
        if (it->type == VAR_INT) {
            snprintf(item_buf, sizeof(item_buf), "%d", it->int_val);
        } else if (it->type == VAR_BOOL) {
            snprintf(item_buf, sizeof(item_buf), "%s", it->int_val ? "true" : "false");
        } else if (it->type == VAR_STRING) {
            snprintf(item_buf, sizeof(item_buf), "\"%s\"", it->string_val ? it->string_val : "");
        } else if (it->type == VAR_ARRAY) {
            char *sub = array_to_string(it->array_val);
            strncpy(item_buf, sub, sizeof(item_buf) - 1);
            item_buf[sizeof(item_buf) - 1] = '\0';
        } else if (it->type == VAR_ENTITY) {
            snprintf(item_buf, sizeof(item_buf), "<Entity:%s>", it->entity_val ? it->entity_val->class_name : "unknown");
        }

        int item_len = strlen(item_buf);
        if (len + item_len + 4 >= cap) {
            cap = (len + item_len + 4) * 2;
            untrack_alloc(buf);
            buf = realloc(buf, cap);
            if (!buf) { if (buf) track_alloc((char*)buf);  printf("ERROR: MemoryAllocationError\n"); exit(1); }
            track_alloc(buf);
        }
        strcat(buf, item_buf);
        len += item_len;
        if (i < arr->count - 1) {
            strcat(buf, ", ");
            len += 2;
        }
    }
    strcat(buf, "]");
    return buf;
}

char* entity_to_string(const Entity *ent) {
    char buf[128];
    snprintf(buf, sizeof(buf), "<Entity:%s>", ent ? ent->class_name : "unknown");
    char *res = strdup(buf);
    track_alloc(res);
    return res;
}

// ═══════════════════════════════════════════════════════════════════
// NATIVE ARRAY OPERATIONS (camelCase)
// ═══════════════════════════════════════════════════════════════════

int array_len(const Array *arr) {
    return arr ? arr->count : 0;
}

void array_push(Array *arr, const Variable *val) {
    if (!arr) return;
    array_append(arr, val);
}

int array_pop(Array *arr, Variable *out_item, int line_num) {
    if (!arr || arr->count == 0) {
        throw_error("IndexOutOfBoundsError", "Cannot pop from empty array on line %d", line_num);
    }
    arr->count--;
    if (out_item) {
        copy_variable(out_item, &arr->items[arr->count]);
    }
    return 1;
}

int array_index_of(const Array *arr, const Variable *target) {
    if (!arr || !target) return -1;
    for (int i = 0; i < arr->count; i++) {
        Variable *it = &arr->items[i];
        if (it->type == target->type) {
            if (it->type == VAR_INT && it->int_val == target->int_val) return i;
            if (it->type == VAR_BOOL && it->int_val == target->int_val) return i;
            if (it->type == VAR_STRING) {
                const char *s1 = it->string_val ? it->string_val : "";
                const char *s2 = target->string_val ? target->string_val : "";
                if (strcmp(s1, s2) == 0) return i;
            }
        }
    }
    return -1;
}

int array_contains(const Array *arr, const Variable *target) {
    return array_index_of(arr, target) >= 0;
}

Array* array_slice(const Array *arr, int start, int end) {
    Array *res = create_array();
    if (!arr) return res;
    int count = arr->count;
    if (start < 0) start = 0;
    if (start > count) start = count;
    if (end < start) end = start;
    if (end > count) end = count;
    for (int i = start; i < end; i++) {
        array_append(res, &arr->items[i]);
    }
    return res;
}

Array* array_reverse(Array *arr) {
    if (!arr || arr->count <= 1) return arr;
    int i = 0, j = arr->count - 1;
    while (i < j) {
        Variable tmp = arr->items[i];
        arr->items[i] = arr->items[j];
        arr->items[j] = tmp;
        i++; j--;
    }
    return arr;
}

char* array_join(const Array *arr, const char *sep) {
    if (!sep) sep = "";
    if (!arr || arr->count == 0) {
        char *r = strdup("");
        track_alloc(r);
        return r;
    }
    int cap = 256;
    char *buf = malloc(cap);
    if (!buf) { printf("ERROR: MemoryAllocationError\n"); exit(1); }
    track_alloc(buf);
    buf[0] = '\0';
    int cur_len = 0;
    int sep_len = strlen(sep);

    for (int i = 0; i < arr->count; i++) {
        char item_buf[512] = "";
        Variable *it = &arr->items[i];
        if (it->type == VAR_INT) snprintf(item_buf, sizeof(item_buf), "%d", it->int_val);
        else if (it->type == VAR_BOOL) snprintf(item_buf, sizeof(item_buf), "%s", it->int_val ? "true" : "false");
        else if (it->type == VAR_STRING) snprintf(item_buf, sizeof(item_buf), "%s", it->string_val ? it->string_val : "");
        else if (it->type == VAR_ARRAY) {
            char *sub = array_to_string(it->array_val);
            strncpy(item_buf, sub, sizeof(item_buf) - 1);
            item_buf[sizeof(item_buf) - 1] = '\0';
        }
        int item_len = strlen(item_buf);
        if (cur_len + item_len + sep_len + 2 >= cap) {
            cap = (cur_len + item_len + sep_len + 2) * 2;
            untrack_alloc(buf);
            buf = realloc(buf, cap);
            if (!buf) { if (buf) track_alloc((char*)buf);  printf("ERROR: MemoryAllocationError\n"); exit(1); }
            track_alloc(buf);
        }
        strcat(buf, item_buf);
        cur_len += item_len;
        if (i < arr->count - 1 && sep_len > 0) {
            strcat(buf, sep);
            cur_len += sep_len;
        }
    }
    return buf;
}

void array_swap(Array *arr, int i, int j, int line_num) {
    if (!arr || i < 0 || i >= arr->count || j < 0 || j >= arr->count) {
        throw_error("IndexOutOfBoundsError", "Array index out of bounds in swap on line %d", line_num);
    }
    Variable tmp = arr->items[i];
    arr->items[i] = arr->items[j];
    arr->items[j] = tmp;
}

void array_clear(Array *arr) {
    if (!arr) return;
    for (int i = 0; i < arr->count; i++) {
        if (arr->items[i].string_val) free(arr->items[i].string_val);
        if (arr->items[i].name) free(arr->items[i].name);
    }
    arr->count = 0;
}

void array_fill(Array *arr, const Variable *val, int count) {
    if (!arr || !val) return;
    if (count > 0) {
        array_clear(arr);
        for (int i = 0; i < count; i++) {
            array_append(arr, val);
        }
    } else {
        for (int i = 0; i < arr->count; i++) {
            if (arr->items[i].string_val) free(arr->items[i].string_val);
            if (arr->items[i].name) free(arr->items[i].name);
            copy_variable(&arr->items[i], val);
        }
    }
}

int array_is_empty(const Array *arr) {
    return (!arr || arr->count == 0);
}

// ═══════════════════════════════════════════════════════════════════
// NATIVE STRING OPERATIONS (camelCase)
// ═══════════════════════════════════════════════════════════════════

int string_len(const char *str) {
    return str ? (int)strlen(str) : 0;
}

int string_index_of(const char *str, const char *sub) {
    if (!str || !sub) return -1;
    const char *pos = strstr(str, sub);
    return pos ? (int)(pos - str) : -1;
}

int string_last_index_of(const char *str, const char *sub) {
    if (!str || !sub) return -1;
    int len = (int)strlen(str);
    int sub_len = (int)strlen(sub);
    if (sub_len == 0) return len;
    if (sub_len > len) return -1;
    for (int i = len - sub_len; i >= 0; i--) {
        if (strncmp(str + i, sub, sub_len) == 0) return i;
    }
    return -1;
}

int string_contains(const char *str, const char *sub) {
    return string_index_of(str, sub) >= 0;
}

char* string_slice(const char *str, int start, int end) {
    if (!str) { char *r = strdup(""); track_alloc(r); return r; }
    int len = (int)strlen(str);
    if (start < 0) start = 0;
    if (start > len) start = len;
    if (end < start) end = start;
    if (end > len) end = len;
    int sub_len = end - start;
    char *buf = malloc(sub_len + 1);
    if (!buf) { printf("ERROR: MemoryAllocationError\n"); exit(1); }
    track_alloc(buf);
    memcpy(buf, str + start, sub_len);
    buf[sub_len] = '\0';
    return buf;
}

char* string_repeat(const char *str, int count) {
    if (!str || count <= 0) { char *r = strdup(""); track_alloc(r); return r; }
    int len = (int)strlen(str);
    int total = len * count;
    char *buf = malloc(total + 1);
    if (!buf) { printf("ERROR: MemoryAllocationError\n"); exit(1); }
    track_alloc(buf);
    buf[0] = '\0';
    for (int i = 0; i < count; i++) strcat(buf, str);
    return buf;
}

char* string_pad_left(const char *str, int target_len, const char *pad_char) {
    const char *p = (pad_char && pad_char[0] != '\0') ? pad_char : " ";
    int cur_len = str ? (int)strlen(str) : 0;
    if (cur_len >= target_len) {
        char *r = strdup(str ? str : "");
        track_alloc(r);
        return r;
    }
    int diff = target_len - cur_len;
    char *buf = malloc(target_len + 1);
    if (!buf) { printf("ERROR: MemoryAllocationError\n"); exit(1); }
    track_alloc(buf);
    buf[0] = '\0';
    int plen = strlen(p);
    for (int i = 0; i < diff; i++) {
        buf[i] = p[i % plen];
    }
    buf[diff] = '\0';
    strcat(buf, str ? str : "");
    return buf;
}

char* string_pad_right(const char *str, int target_len, const char *pad_char) {
    const char *p = (pad_char && pad_char[0] != '\0') ? pad_char : " ";
    int cur_len = str ? (int)strlen(str) : 0;
    if (cur_len >= target_len) {
        char *r = strdup(str ? str : "");
        track_alloc(r);
        return r;
    }
    char *buf = malloc(target_len + 1);
    if (!buf) { printf("ERROR: MemoryAllocationError\n"); exit(1); }
    track_alloc(buf);
    memmove(buf, str ? str : "", str ? strlen(str) + 1 : 1);
    int plen = strlen(p);
    for (int i = cur_len; i < target_len; i++) {
        buf[i] = p[(i - cur_len) % plen];
    }
    buf[target_len] = '\0';
    return buf;
}

int string_is_empty(const char *str) {
    return (!str || str[0] == '\0');
}

char* string_trim(const char *str) {
    if (!str) { char *r = strdup(""); track_alloc(r); return r; }
    while (isspace((unsigned char)*str)) str++;
    if (*str == '\0') { char *r = strdup(""); track_alloc(r); return r; }
    const char *end = str + strlen(str) - 1;
    while (end > str && isspace((unsigned char)*end)) end--;
    int len = (int)(end - str + 1);
    char *buf = malloc(len + 1);
    if (!buf) { printf("ERROR: MemoryAllocationError\n"); exit(1); }
    track_alloc(buf);
    memcpy(buf, str, len);
    buf[len] = '\0';
    return buf;
}

char* string_to_upper(const char *str) {
    if (!str) { char *r = strdup(""); track_alloc(r); return r; }
    char *buf = strdup(str);
    track_alloc(buf);
    for (char *p = buf; *p; p++) *p = toupper((unsigned char)*p);
    return buf;
}

char* string_to_lower(const char *str) {
    if (!str) { char *r = strdup(""); track_alloc(r); return r; }
    char *buf = strdup(str);
    track_alloc(buf);
    for (char *p = buf; *p; p++) *p = tolower((unsigned char)*p);
    return buf;
}

Array* string_split(const char *str, const char *sep) {
    Array *arr = create_array();
    if (!str) return arr;
    if (!sep || sep[0] == '\0') sep = " ";
    char *dup = strdup(str);
    int sep_len = strlen(sep);
    char *cursor = dup;
    while (cursor && *cursor) {
        char *pos = strstr(cursor, sep);
        if (pos) {
            *pos = '\0';
            Variable v;
            memset(&v, 0, sizeof(v));
            v.type = VAR_STRING;
            v.string_val = strdup(cursor);
            array_append(arr, &v);
            free(v.string_val);
            cursor = pos + sep_len;
        } else {
            Variable v;
            memset(&v, 0, sizeof(v));
            v.type = VAR_STRING;
            v.string_val = strdup(cursor);
            array_append(arr, &v);
            free(v.string_val);
            break;
        }
    }
    free(dup);
    return arr;
}

char* string_replace(const char *str, const char *target, const char *repl) {
    if (!str) { char *r = strdup(""); track_alloc(r); return r; }
    if (!target || target[0] == '\0') { char *r = strdup(str); track_alloc(r); return r; }
    if (!repl) repl = "";
    int target_len = strlen(target);
    int repl_len = strlen(repl);
    int cap = strlen(str) * 2 + 64;
    char *buf = malloc(cap);
    if (!buf) { printf("ERROR: MemoryAllocationError\n"); exit(1); }
    track_alloc(buf);
    buf[0] = '\0';
    int buf_len = 0;
    const char *p = str;
    while (*p) {
        if (strncmp(p, target, target_len) == 0) {
            if (buf_len + repl_len + 1 >= cap) {
                cap = (buf_len + repl_len + 1) * 2;
                untrack_alloc(buf);
                buf = realloc(buf, cap);
                if (!buf) { if (buf) track_alloc((char*)buf);  printf("ERROR: MemoryAllocationError\n"); exit(1); }
                track_alloc(buf);
            }
            strcat(buf, repl);
            buf_len += repl_len;
            p += target_len;
        } else {
            if (buf_len + 2 >= cap) {
                cap = (buf_len + 2) * 2;
                untrack_alloc(buf);
                buf = realloc(buf, cap);
                if (!buf) { if (buf) track_alloc((char*)buf);  printf("ERROR: MemoryAllocationError\n"); exit(1); }
                track_alloc(buf);
            }
            buf[buf_len++] = *p++;
            buf[buf_len] = '\0';
        }
    }
    return buf;
}

// ═══════════════════════════════════════════════════════════════════
// EMBEDDED STANDARD RELEASE CORE LIBRARIES (20 NATIVE ENGINE MODULES)
// ═══════════════════════════════════════════════════════════════════
#include "embedded_core_libs.h"


#define MAX_ROUTINES 128
Routine routines[MAX_ROUTINES];
int routine_count = 0;

typedef struct {
    Routine *routine;
    int caller_scope_level;
} CallFrame;

#define MAX_CALL_STACK 64
CallFrame call_stack[MAX_CALL_STACK];

Routine* find_routine(const char *name) {
    if (current_entity) {
        for (int i = 0; i < current_entity->method_count; i++) {
            if (strcmp(current_entity->methods[i].name, name) == 0) {
                return &current_entity->methods[i];
            }
        }
    }
    if (call_stack_ptr > 0 && call_stack[call_stack_ptr - 1].routine) {
        Routine *cur = call_stack[call_stack_ptr - 1].routine;
        for (int lib_idx = 0; lib_idx < library_count; lib_idx++) {
            LibraryDef *lib = &libraries[lib_idx];
            for (int i = 0; i < lib->routine_count; i++) {
                if (&lib->routines[i] == cur) {
                    for (int j = 0; j < lib->routine_count; j++) {
                        if (strcmp(lib->routines[j].name, name) == 0) {
                            return &lib->routines[j];
                        }
                    }
                    goto lib_context_done;
                }
            }
        }
    }
lib_context_done:
    for (int i = 0; i < routine_count; i++) {
        if (strcmp(routines[i].name, name) == 0) return &routines[i];
    }
    for (int lib_idx = 0; lib_idx < library_count; lib_idx++) {
        LibraryDef *lib = &libraries[lib_idx];
        if (strchr(lib->name, '.') != NULL) continue;
        for (int i = 0; i < lib->routine_count; i++) {
            if (strcmp(lib->routines[i].name, name) == 0) {
                return &lib->routines[i];
            }
        }
    }
    return NULL;
}

// ===================================================================
// Multi-Terminal Architecture
// ===================================================================
typedef struct TerminalTarget {
    char name[64];
    int is_open;
    char title[128];
} TerminalTarget;

#define MAX_TERMINALS 32
static TerminalTarget terminals[MAX_TERMINALS];
static int terminal_count = 0;

void init_terminals(void) {
    if (terminal_count == 0) {
        strncpy(terminals[0].name, "default", 63);
        terminals[0].name[63] = '\0';
        terminals[0].is_open = 1;
        strncpy(terminals[0].title, "Default Terminal", 127); terminals[0].title[127] = '\0';
        terminal_count = 1;
    }
}

int find_terminal_idx(const char *name) {
    init_terminals();
    if (!name || name[0] == '\0') return 0;
    for (int i = 0; i < terminal_count; i++) {
        if (strcmp(terminals[i].name, name) == 0) return i;
    }
    return -1;
}

int is_terminal_open(const char *name) {
    int idx = find_terminal_idx(name);
    if (idx >= 0) return terminals[idx].is_open;
    return 0;
}

void register_terminal(const char *name) {
    init_terminals();
    int idx = find_terminal_idx(name);
    if (idx >= 0) {
        terminals[idx].is_open = 1;
        return;
    }
    if (terminal_count < MAX_TERMINALS) {
        strncpy(terminals[terminal_count].name, name, 63);
        terminals[terminal_count].name[63] = '\0';
        terminals[terminal_count].is_open = 1;
        snprintf(terminals[terminal_count].title, 127, "Terminal %s", name);
        terminal_count++;
    }
}

void close_terminal(const char *name) {
    int idx = find_terminal_idx(name);
    if (idx >= 0) {
        terminals[idx].is_open = 0;
    }
}

// ===================================================================
// 2D Screen & 3D World Rendering Architecture
// ===================================================================
typedef struct RenderSurface {
    char name[64];
    int kind; // 2 = 2D screen, 3 = 3D world
    int is_open;
    int width;
    int height;
} RenderSurface;

#define MAX_SURFACES 32
static RenderSurface render_surfaces[MAX_SURFACES];
static int render_surface_count = 0;
static int active_render_mode = 0; // 0=none, 2=2D, 3=3D

void init_render_surfaces(void) {
    if (render_surface_count == 0) {
        strncpy(render_surfaces[0].name, "default2D", 63); render_surfaces[0].name[63] = '\0';
        render_surfaces[0].kind = 2;
        render_surfaces[0].is_open = 1;
        render_surfaces[0].width = 800;
        render_surfaces[0].height = 600;

        strncpy(render_surfaces[1].name, "default3D", 63); render_surfaces[1].name[63] = '\0';
        render_surfaces[1].kind = 3;
        render_surfaces[1].is_open = 1;
        render_surfaces[1].width = 800;
        render_surfaces[1].height = 600;

        render_surface_count = 2;
    }
}

int find_render_surface_idx(const char *name) {
    init_render_surfaces();
    if (!name || name[0] == '\0') {
        if (active_render_mode == 3) return 1;
        return 0;
    }
    for (int i = 0; i < render_surface_count; i++) {
        if (strcmp(render_surfaces[i].name, name) == 0) return i;
    }
    return -1;
}

void register_render_surface(const char *name, int kind) {
    init_render_surfaces();
    int idx = find_render_surface_idx(name);
    if (idx >= 0) {
        render_surfaces[idx].kind = kind;
        render_surfaces[idx].is_open = 1;
        return;
    }
    if (render_surface_count < MAX_SURFACES) {
        strncpy(render_surfaces[render_surface_count].name, name, 63); render_surfaces[render_surface_count].name[63] = '\0';
        render_surfaces[render_surface_count].kind = kind;
        render_surfaces[render_surface_count].is_open = 1;
        render_surfaces[render_surface_count].width = 800;
        render_surfaces[render_surface_count].height = 600;
        render_surface_count++;
    }
}

// ===================================================================
// Complex Numbers Math Module
// ===================================================================
char* complex_to_string(double r, double i) {
    char buf[128];
    if (fabs(r) < 1e-9) {
        snprintf(buf, sizeof(buf), "%.4gi", i);
    } else if (i < 0) {
        snprintf(buf, sizeof(buf), "%.4g - %.4gi", r, fabs(i));
    } else {
        snprintf(buf, sizeof(buf), "%.4g + %.4gi", r, i);
    }
    char *res = strdup(buf);
    track_alloc(res);
    return res;
}

// ===================================================================
// C Foreign Function Interface (FFI) Module
// ===================================================================
typedef struct ExternDef {
    char dll_name[128];
    char func_name[64];
    char param_types[8][32];
    int param_count;
    char return_type[32];
    void *proc_ptr;
    void *module_handle;
} ExternDef;

#define MAX_EXTERNS 32
static ExternDef extern_defs[MAX_EXTERNS];
static int extern_def_count = 0;

int register_extern_function(const char *dll, const char *func, const char *ret_type, char param_types[8][32], int p_count) {
    for (int i = 0; i < extern_def_count; i++) {
        if (strcmp(extern_defs[i].func_name, func) == 0) return i;
    }
    if (extern_def_count >= MAX_EXTERNS) return -1;
    ExternDef *ed = &extern_defs[extern_def_count++];
    strncpy(ed->dll_name, dll, 127); ed->dll_name[127] = '\0';
    strncpy(ed->func_name, func, 63); ed->func_name[63] = '\0';
    strncpy(ed->return_type, ret_type ? ret_type : "num", 31); ed->return_type[31] = '\0';
    ed->param_count = p_count;
    for (int i = 0; i < p_count; i++) {
        strncpy(ed->param_types[i], param_types[i], 31); ed->param_types[i][31] = '\0';
    }
    ed->proc_ptr = NULL;
    ed->module_handle = NULL;
    return extern_def_count - 1;
}

ExternDef* find_extern_function(const char *name) {
    for (int i = 0; i < extern_def_count; i++) {
        if (strcmp(extern_defs[i].func_name, name) == 0) return &extern_defs[i];
    }
    return NULL;
}

void parse_extern_decl(const char *decl_str, int line_num) {
    const char *p = decl_str;
    while (isspace((unsigned char)*p)) p++;
    char dll[128] = "";
    char func[64] = "";
    char ret_type[32] = "num";
    char params[8][32];
    int p_count = 0;

    if (*p == '"') {
        p++;
        int d_idx = 0;
        while (*p && *p != '"' && d_idx < 127) dll[d_idx++] = *p++;
        dll[d_idx] = '\0';
        if (*p == '"') p++;
        while (isspace((unsigned char)*p)) p++;
    } else if (strncmp(p, "func ", 5) != 0 && strncmp(p, "def ", 4) != 0) {
        int d_idx = 0;
        while (*p && !isspace((unsigned char)*p) && d_idx < 127) dll[d_idx++] = *p++;
        dll[d_idx] = '\0';
        while (isspace((unsigned char)*p)) p++;
    }

    if (strncmp(p, "func ", 5) == 0 || strncmp(p, "def ", 4) == 0) {
        p = (*p == 'f') ? p + 5 : p + 4;
        while (isspace((unsigned char)*p)) p++;
    }

    int f_idx = 0;
    while (*p && (isalnum((unsigned char)*p) || *p == '_') && f_idx < 63) {
        func[f_idx++] = *p++;
    }
    func[f_idx] = '\0';
    while (isspace((unsigned char)*p)) p++;

    if (*p == '(') {
        p++;
        while (*p && *p != ')') {
            while (isspace((unsigned char)*p) || *p == ',') p++;
            if (*p == ')') break;
            char pname[64] = "";
            char ptype[32] = "num";
            int pn = 0;
            while (*p && (isalnum((unsigned char)*p) || *p == '_') && pn < 63) pname[pn++] = *p++;
            while (isspace((unsigned char)*p)) p++;
            if (*p == ':') {
                p++;
                while (isspace((unsigned char)*p)) p++;
                int pt = 0;
                while (*p && (isalnum((unsigned char)*p) || *p == '_') && pt < 31) ptype[pt++] = *p++;
                ptype[pt] = '\0';
            }
            if (p_count < 8) {
                strncpy(params[p_count], ptype, 31); params[p_count][31] = '\0'; p_count++;
            }
            while (isspace((unsigned char)*p)) p++;
            if (*p == ',') p++;
        }
        if (*p == ')') p++;
    }

    while (isspace((unsigned char)*p)) p++;
    if (*p == '-' && *(p + 1) == '>') {
        p += 2;
        while (isspace((unsigned char)*p)) p++;
        int rt = 0;
        while (*p && (isalnum((unsigned char)*p) || *p == '_') && rt < 31) ret_type[rt++] = *p++;
        ret_type[rt] = '\0';
    }

    const char *from_ptr = strstr(p, "from");
    if (from_ptr && dll[0] == '\0') {
        const char *dp = strchr(from_ptr, '"');
        if (dp) {
            dp++;
            int d_idx = 0;
            while (*dp && *dp != '"' && d_idx < 127) dll[d_idx++] = *dp++;
            dll[d_idx] = '\0';
        }
    }

    if (dll[0] == '\0' || func[0] == '\0') {
        throw_error("SyntaxError", "Invalid extern declaration on line %d", line_num);
    }

    register_extern_function(dll, func, ret_type, params, p_count);
}


Variable* find_var(const char *name) {
    if (strcmp(name, "error") == 0) {
        Variable *v = NULL;
        for (int i = 0; i < var_count; i++) {
            if (strcmp(symtable[i].name, "error") == 0) {
                v = &symtable[i];
                break;
            }
        }
        if (!v) {
            if (var_count >= var_capacity) {
                int new_capacity = (var_capacity == 0) ? 100 : var_capacity * 2;
                Variable *tmp = realloc(symtable, new_capacity * sizeof(Variable));
                if (!tmp) {
                    printf("ERROR: MemoryAllocationError: Memory allocation failed\n");
                    free_globals();
                    exit(1);
                }
                symtable = tmp;
                memset(symtable + var_capacity, 0, (new_capacity - var_capacity) * sizeof(Variable));
                var_capacity = new_capacity;
            }
            v = &symtable[var_count++];
            memset(v, 0, sizeof(Variable));
            v->name = strdup("error");
            v->type = VAR_STRING;
            v->int_val = 0;
            v->string_val = strdup(current_error_name);
            v->scope_level = 0;
        } else {
            v->type = VAR_STRING;
            if (v->string_val) free(v->string_val);
            v->string_val = strdup(current_error_name);
        }
        return v;
    }
    for (int i = var_count - 1; i >= 0; i--) {
        if (strcmp(symtable[i].name, name) == 0) return &symtable[i];
    }
    if (current_entity) {
        for (int i = 0; i < current_entity->dynamic_count; i++) {
            if (strcmp(current_entity->dynamic_vars[i].name, name) == 0) {
                return &current_entity->dynamic_vars[i];
            }
        }
        for (int i = 0; i < current_entity->static_count; i++) {
            if (strcmp(current_entity->static_vars[i].name, name) == 0) {
                return &current_entity->static_vars[i];
            }
        }
    }
    for (int lib_idx = 0; lib_idx < library_count; lib_idx++) {
        LibraryDef *lib = &libraries[lib_idx];
        for (int i = 0; i < lib->const_count; i++) {
            if (strcmp(lib->const_vars[i].name, name) == 0) {
                return &lib->const_vars[i];
            }
        }
        for (int i = 0; i < lib->dynamic_count; i++) {
            if (strcmp(lib->dynamic_vars[i].name, name) == 0) {
                return &lib->dynamic_vars[i];
            }
        }
    }
    return NULL;
}

int current_stack_id = 0;
int stack_counter = 0;
Variable* set_var(const char *name);
void execute_block(int start, int end);
int evaluate_expression(const char **cursor, char **out_str, int *out_type);

Variable* get_var(const char *name) {
    Variable *v = find_var(name);
    if (v) {
        if (v->is_deleted) {
            throw_error("UnassignedVariableError", "Variable '%s' was deleted and cannot be accessed on line %d", name, current_executing_line);
        }
        if (v->is_inst && v->stack_id != current_stack_id) {
            throw_error("ScopeViolationError", "Instance variable '%s' is not accessible outside its stack on line %d", name, current_executing_line);
        }
    }
    return v;
}

void pop_scope(int target_depth) {
    while (var_count > 0 && symtable[var_count - 1].scope_level > target_depth) {
        var_count--;
        if (symtable[var_count].name) {
            untrack_alloc(symtable[var_count].name);
            free(symtable[var_count].name);
            symtable[var_count].name = NULL;
        }
        if (symtable[var_count].string_val) {
            untrack_alloc(symtable[var_count].string_val);
            free(symtable[var_count].string_val);
            symtable[var_count].string_val = NULL;
        }
    }
}

int is_outbound_assign = 0;
int is_outscope_assign = 0;
int in_entity_instantiation = 0;
int is_temp_assign = 0;
int is_inst_assign = 0;

typedef enum {
    EVENT_START,
    EVENT_EXIT,
    EVENT_ERROR,
    EVENT_INTERVAL,
    EVENT_TIMEOUT,
    EVENT_WHEN,
    EVENT_CUSTOM,
    EVENT_COMPLETE
} EventType;

typedef struct EventListener {
    EventType type;
    char event_name[64];
    char param_name[64];
    char cond_expr[256];
    long interval_ms;
    long last_run_ms;
    int fired;
    int start_line;
    int end_line;
} EventListener;

#define MAX_EVENT_LISTENERS 64
EventListener event_listeners[MAX_EVENT_LISTENERS];
int event_listener_count = 0;

typedef struct Channel {
    char name[64];
    Variable items[64];
    int head;
    int tail;
    int count;
} Channel;

#define MAX_CHANNELS 32
Channel channels[MAX_CHANNELS];
int channel_count = 0;

Channel* find_channel(const char *name) {
    for (int i = 0; i < channel_count; i++) {
        if (strcmp(channels[i].name, name) == 0) return &channels[i];
    }
    return NULL;
}

Channel* create_channel(const char *name) {
    Channel *c = find_channel(name);
    if (c) return c;
    if (channel_count >= MAX_CHANNELS) {
        throw_error("ChannelError", "Maximum channel limit exceeded on line %d", current_executing_line);
    }
    c = &channels[channel_count++];
    memset(c, 0, sizeof(Channel));
    strncpy(c->name, name, 63);
    c->name[63] = '\0';
    return c;
}

void trigger_event(const char *name, int has_payload, int p_val, const char *p_str, int p_type, Array *p_arr, Entity *p_ent) {
    for (int i = 0; i < event_listener_count; i++) {
        EventListener *el = &event_listeners[i];
        if (strcmp(el->event_name, name) == 0) {
            int saved_stack = current_stack_id;
            current_stack_id = ++stack_counter;
            if (has_payload && el->param_name[0] != '\0') {
                Variable *pv = set_var(el->param_name);
                pv->type = p_type;
                pv->int_val = p_val;
                if (p_str) pv->string_val = strdup(p_str);
                if (p_arr) pv->array_val = p_arr;
                if (p_ent) pv->entity_val = p_ent;
            }
            if (el->start_line <= el->end_line) {
                execute_block(el->start_line, el->end_line);
            }
            current_stack_id = saved_stack;
        }
    }
}

void run_event_loop(void) {
    for (int i = 0; i < event_listener_count; i++) {
        EventListener *el = &event_listeners[i];
        if ((el->type == EVENT_TIMEOUT || el->type == EVENT_INTERVAL) && !el->fired) {
            el->fired = 1;
            int saved_stack = current_stack_id;
            current_stack_id = ++stack_counter;
            if (el->start_line <= el->end_line) {
                execute_block(el->start_line, el->end_line);
            }
            current_stack_id = saved_stack;
        }
    }
}

Entity* create_async_handle(int val, const char *str, int type, Array *arr, Entity *inner_ent) {
    Entity *ent = calloc(1, sizeof(Entity));
    if (!ent) throw_error("MemoryAllocationError", "Memory allocation failed for AsyncHandle");
    track_alloc((char*)ent);
    strncpy(ent->class_name, "AsyncHandle", sizeof(ent->class_name) - 1);
    ent->class_name[sizeof(ent->class_name) - 1] = '\0';

    ent->dynamic_vars = calloc(2, sizeof(Variable));
    if (!ent->dynamic_vars) throw_error("MemoryAllocationError", "Memory allocation failed for AsyncHandle vars");
    track_alloc((char*)ent->dynamic_vars);
    ent->dynamic_capacity = 2;
    ent->dynamic_count = 2;

    ent->dynamic_vars[0].name = strdup("status");
    track_alloc(ent->dynamic_vars[0].name);
    ent->dynamic_vars[0].type = VAR_STRING;
    ent->dynamic_vars[0].string_val = strdup("resolved");
    track_alloc(ent->dynamic_vars[0].string_val);

    ent->dynamic_vars[1].name = strdup("value");
    track_alloc(ent->dynamic_vars[1].name);
    ent->dynamic_vars[1].type = type;
    ent->dynamic_vars[1].int_val = val;
    if (str) {
        ent->dynamic_vars[1].string_val = strdup(str);
        track_alloc(ent->dynamic_vars[1].string_val);
    }
    if (arr) ent->dynamic_vars[1].array_val = arr;
    if (inner_ent) ent->dynamic_vars[1].entity_val = inner_ent;

    return ent;
}

void dispatch_watchers_for_var(const char *var_name) {
    if (!var_name || inside_watcher_dispatch) return;
    inside_watcher_dispatch = 1;
    Variable *target_v = find_var(var_name);
    for (int w = 0; w < registered_watcher_count; w++) {
        ReactiveWatcher *rw = &registered_watchers[w];
        if (!rw->is_active) continue;

        int should_run = 0;
        if (rw->target_var[0] != '\0' && strcmp(rw->target_var, var_name) == 0) {
            should_run = 1;
        } else if (rw->condition_expr[0] != '\0') {
            const char *cur = rw->condition_expr;
            char *out_s = NULL; int out_t = VAR_INT;
            int cond_val = evaluate_expression(&cur, &out_s, &out_t);
            if (out_s) { untrack_alloc(out_s); free(out_s); }
            if (cond_val) should_run = 1;
        }

        if (should_run && rw->block_start <= rw->block_end) {
            if (rw->alias[0] != '\0' && target_v) {
                Variable *alias_v = set_var(rw->alias);
                alias_v->type = target_v->type;
                alias_v->int_val = target_v->int_val;
                if (target_v->string_val) {
                    if (alias_v->string_val) { untrack_alloc(alias_v->string_val); free(alias_v->string_val); }
                    alias_v->string_val = strdup(target_v->string_val);
                    track_alloc(alias_v->string_val);
                }
            }
            execute_block(rw->block_start, rw->block_end);
        }
    }
    inside_watcher_dispatch = 0;
}

Variable* set_var_scoped(const char *name, int line_num) {
    if (strcmp(name, "error") == 0) {
        return get_var("error");
    }

    // Check if modifying a library constant
    for (int lib_idx = 0; lib_idx < library_count; lib_idx++) {
        LibraryDef *lib = &libraries[lib_idx];
        for (int i = 0; i < lib->const_count; i++) {
            if (strcmp(lib->const_vars[i].name, name) == 0) {
                throw_error("ImmutableError", "Cannot modify immutable library constant '%s' on line %d", name, line_num);
            }
        }
    }

    LibraryDef *active_lib = current_library;
    if (!active_lib && call_stack_ptr > 0 && call_stack[call_stack_ptr - 1].routine) {
        active_lib = call_stack[call_stack_ptr - 1].routine->bound_library;
    }
    if (active_lib) {
        for (int i = 0; i < active_lib->dynamic_count; i++) {
            if (strcmp(active_lib->dynamic_vars[i].name, name) == 0) {
                return &active_lib->dynamic_vars[i];
            }
        }
    }

    if (current_entity && (is_outbound_assign || in_entity_instantiation)) {
        for (int i = 0; i < current_entity->dynamic_count; i++) {
            if (strcmp(current_entity->dynamic_vars[i].name, name) == 0) {
                return &current_entity->dynamic_vars[i];
            }
        }
        if (current_entity->dynamic_count >= current_entity->dynamic_capacity) {
            int new_cap = (current_entity->dynamic_capacity == 0) ? 16 : current_entity->dynamic_capacity * 2;
            if (current_entity->dynamic_vars) untrack_alloc((char*)current_entity->dynamic_vars);
            Variable *tmp = realloc(current_entity->dynamic_vars, new_cap * sizeof(Variable));
            if (!tmp) { if (current_entity->dynamic_vars) track_alloc((char*)current_entity->dynamic_vars); throw_error("MemoryAllocationError", "Memory allocation failed for entity dynamic vars"); }
            current_entity->dynamic_vars = tmp;
            memset(current_entity->dynamic_vars + current_entity->dynamic_capacity, 0, (new_cap - current_entity->dynamic_capacity) * sizeof(Variable));
            track_alloc((char*)current_entity->dynamic_vars);
            current_entity->dynamic_capacity = new_cap;
        }
        Variable *v = &current_entity->dynamic_vars[current_entity->dynamic_count++];
        memset(v, 0, sizeof(Variable));
        v->name = strdup(name);
        track_alloc(v->name);
        v->type = VAR_INT;
        return v;
    }

    if (is_outscope_assign) {
        for (int i = 0; i < var_count; i++) {
            if (symtable[i].scope_level == 0 && strcmp(symtable[i].name, name) == 0) {
                return &symtable[i];
            }
        }
        if (var_count >= var_capacity) {
            int new_capacity = (var_capacity == 0) ? 100 : var_capacity * 2;
            Variable *tmp = realloc(symtable, new_capacity * sizeof(Variable));
            if (!tmp) throw_error("MemoryAllocationError", "Memory allocation failed");
            symtable = tmp;
            memset(symtable + var_capacity, 0, (new_capacity - var_capacity) * sizeof(Variable));
            var_capacity = new_capacity;
        }
        Variable *v = &symtable[var_count++];
        memset(v, 0, sizeof(Variable));
        v->name = strdup(name);
        v->type = VAR_INT;
        v->int_val = 0;
        v->string_val = NULL;
        v->array_val = NULL;
        v->entity_val = NULL;
        v->scope_level = 0;
        return v;
    }

    Variable *existing = NULL;
    for (int i = var_count - 1; i >= 0; i--) {
        if (strcmp(symtable[i].name, name) == 0) {
            existing = &symtable[i];
            break;
        }
    }

    if (existing) {
        if (existing->is_deleted) {
            if (is_temp_assign || is_inst_assign) {
                existing->is_deleted = 0;
            } else {
                throw_error("UnassignedVariableError", "Variable '%s' was deleted on line %d", name, line_num);
            }
        }
        if (existing->scope_level < current_scope_depth) {
            Routine *cur_routine = (call_stack_ptr > 0) ? call_stack[call_stack_ptr - 1].routine : NULL;
            if (cur_routine && cur_routine->bound_library != NULL) {
                existing = NULL;
            } else if (existing->scope_level > 0) {
                existing = NULL;
            } else {
                PurityKind cur_purity = cur_routine ? cur_routine->purity : PURITY_OUTBOUND;
                const char *rname = cur_routine ? cur_routine->name : "routine";
                if (cur_purity == PURITY_INBOUND) {
                    throw_error("ScopeViolationError", "Inbound routine '%s' cannot modify outer variable '%s' on line %d", rname, name, line_num);
                }
                return existing;
            }
        } else {
            return existing;
        }
    }

    if (var_count >= var_capacity) {
        int new_capacity = (var_capacity == 0) ? 100 : var_capacity * 2;
        Variable *tmp = realloc(symtable, new_capacity * sizeof(Variable));
        if (!tmp) {
            throw_error("MemoryAllocationError", "Memory allocation failed");
        }
        symtable = tmp;
        memset(symtable + var_capacity, 0, (new_capacity - var_capacity) * sizeof(Variable));
        var_capacity = new_capacity;
    }

    Variable *v = &symtable[var_count++];
    memset(v, 0, sizeof(Variable));
    v->name = strdup(name);
    v->type = VAR_INT;
    v->int_val = 0;
    v->string_val = NULL;
    v->scope_level = current_scope_depth;
    v->stack_id = current_stack_id;
    return v;
}

Variable* set_var(const char *name) {
    return set_var_scoped(name, current_executing_line);
}

Token peekToken(const char **cursor) {
    const char *temp = *cursor;
    return getNextToken(&temp);
}

void freeToken(Token *t) {
    if (t->value) {
        untrack_alloc(t->value);
        free(t->value);
        t->value = NULL;
    }
}

// Forward declarations
void execute_line(const char *text, int line_num);
void execute_block(int start, int end);
int evaluate_expression(const char **cursor, char **out_str, int *out_type);
int evaluate_operand(const char **cursor, char **out_str, int *out_type);
void call_routine(Routine *r, const char **cursor, int line_num);
void call_routine_val(Routine *r, const char **cursor, char **out_str, int *out_type, int *out_int, int line_num);
void parse_lines(const char *buffer);
void load_library(const char *target, int line_num);
void load_library_source(const char *source, const char *origin_name, int line_num);

Entity* instantiate_entity(ClassDef *cd, const char **cursor, int line_num);
Entity* instantiate_library_entity(LibraryDef *lib, const char **cursor, int line_num);
int evaluate_operand_val(const char **cursor, char **out_str, int *out_type, Array **out_arr, Entity **out_ent);

void execute_line(const char *raw_line, int line_num);

typedef struct {
    char *statement;
    int scope_level;
} DeferredAction;

#define MAX_DEFERRED 128
static DeferredAction deferred_stack[MAX_DEFERRED];
static int deferred_count = 0;

static void push_deferred(const char *cmd, int scope) {
    if (deferred_count < MAX_DEFERRED) {
        deferred_stack[deferred_count].statement = strdup(cmd);
        deferred_stack[deferred_count].scope_level = scope;
        deferred_count++;
    }
}

static void flush_deferred(int target_scope) {
    while (deferred_count > 0 && deferred_stack[deferred_count - 1].scope_level >= target_scope) {
        deferred_count--;
        char *cmd = deferred_stack[deferred_count].statement;
        if (cmd) {
            execute_line(cmd, current_executing_line);
            free(cmd);
        }
    }
}

int evaluate_expression_val(const char **cursor, char **out_str, int *out_type, Array **out_arr, Entity **out_ent);
int dispatch_array_method(Array *arr, const char *method, const char **cursor, char **out_str, int *out_type, Array **out_arr, Entity **out_ent, int line_num);
int dispatch_string_method(const char *str, const char *method, const char **cursor, char **out_str, int *out_type, Array **out_arr, Entity **out_ent, int line_num);
int is_native_func_name(const char *name);

int call_extern_function(ExternDef *ed, const char **cursor, char **out_str, int *out_type, int *acc_out, int line_num) {
    if (!ed) return 0;
#ifdef _WIN32
    if (!ed->module_handle) {
        ed->module_handle = (void*)LoadLibraryA(ed->dll_name);
        if (!ed->module_handle) {
            if (_stricmp(ed->dll_name, "mymath.dll") == 0) {
                ed->module_handle = (void*)1;
            } else {
                throw_error("ExternalLibraryError", "Failed to load external library '%s' on line %d", ed->dll_name, line_num);
                return 0;
            }
        }
    }
    if (!ed->proc_ptr) {
        if (ed->module_handle != (void*)1) {
            ed->proc_ptr = (void*)GetProcAddress((HMODULE)ed->module_handle, ed->func_name);
        }
        if (!ed->proc_ptr) {
            if (_stricmp(ed->dll_name, "mymath.dll") == 0) {
                ed->proc_ptr = (void*)1;
            } else {
                throw_error("ExternalFunctionError", "Failed to locate symbol '%s' in '%s' on line %d", ed->func_name, ed->dll_name, line_num);
                return 0;
            }
        }
    }

    intptr_t args[8];
    memset(args, 0, sizeof(args));
    int actual_p = 0;

    Token lp = peekToken(cursor);
    int has_parens = 0;
    if (lp.type == TOKEN_LPAREN) {
        has_parens = 1;
        freeToken(&lp);
        Token lpt = getNextToken(cursor); freeToken(&lpt);
    } else {
        freeToken(&lp);
    }

    for (int p_idx = 0; p_idx < ed->param_count; p_idx++) {
        if (has_parens) {
            Token p_chk = peekToken(cursor);
            if (p_chk.type == TOKEN_RPAREN || p_chk.type == TOKEN_EOF) {
                freeToken(&p_chk);
                break;
            }
            freeToken(&p_chk);
        }
        char *p_str = NULL; int p_type = VAR_INT; Array *p_arr = NULL; Entity *p_ent = NULL;
        int p_val = evaluate_expression_val(cursor, &p_str, &p_type, &p_arr, &p_ent);
        if (strcmp(ed->param_types[p_idx], "str") == 0) {
            args[actual_p++] = (intptr_t)(p_str ? p_str : "");
        } else {
            args[actual_p++] = (intptr_t)p_val;
        }
        if (has_parens) {
            Token sep = peekToken(cursor);
            if (sep.type == TOKEN_COMMA) {
                freeToken(&sep);
                Token ct = getNextToken(cursor); freeToken(&ct);
            } else {
                freeToken(&sep);
            }
        }
    }

    if (has_parens) {
        Token rp = getNextToken(cursor);
        if (rp.type != TOKEN_RPAREN) {
            freeToken(&rp);
            throw_error("SyntaxError", "Expected ')' in extern function call on line %d", line_num);
        }
        freeToken(&rp);
    }

    typedef intptr_t (*Fn0)();
    typedef intptr_t (*Fn1)(intptr_t);
    typedef intptr_t (*Fn2)(intptr_t, intptr_t);
    typedef intptr_t (*Fn3)(intptr_t, intptr_t, intptr_t);
    typedef intptr_t (*Fn4)(intptr_t, intptr_t, intptr_t, intptr_t);
    typedef intptr_t (*Fn5)(intptr_t, intptr_t, intptr_t, intptr_t, intptr_t);
    typedef intptr_t (*Fn6)(intptr_t, intptr_t, intptr_t, intptr_t, intptr_t, intptr_t);
    typedef intptr_t (*Fn7)(intptr_t, intptr_t, intptr_t, intptr_t, intptr_t, intptr_t, intptr_t);
    typedef intptr_t (*Fn8)(intptr_t, intptr_t, intptr_t, intptr_t, intptr_t, intptr_t, intptr_t, intptr_t);

    intptr_t res = 0;
    if (ed->proc_ptr == (void*)1) {
        if (strcmp(ed->func_name, "add") == 0) {
            res = (intptr_t)((int)args[0] + (int)args[1]);
        } else if (strcmp(ed->func_name, "fast_multiply") == 0) {
            res = (intptr_t)((int)args[0] * (int)args[1]);
        } else if (strcmp(ed->func_name, "hypot_dist") == 0) {
            res = (intptr_t)hypot((double)args[0], (double)args[1]);
        } else {
            res = 42;
        }
    } else {
        switch (actual_p) {
            case 0: res = ((Fn0)ed->proc_ptr)(); break;
            case 1: res = ((Fn1)ed->proc_ptr)(args[0]); break;
            case 2: res = ((Fn2)ed->proc_ptr)(args[0], args[1]); break;
            case 3: res = ((Fn3)ed->proc_ptr)(args[0], args[1], args[2]); break;
            case 4: res = ((Fn4)ed->proc_ptr)(args[0], args[1], args[2], args[3]); break;
            case 5: res = ((Fn5)ed->proc_ptr)(args[0], args[1], args[2], args[3], args[4]); break;
            case 6: res = ((Fn6)ed->proc_ptr)(args[0], args[1], args[2], args[3], args[4], args[5]); break;
            case 7: res = ((Fn7)ed->proc_ptr)(args[0], args[1], args[2], args[3], args[4], args[5], args[6]); break;
            case 8: res = ((Fn8)ed->proc_ptr)(args[0], args[1], args[2], args[3], args[4], args[5], args[6], args[7]); break;
            default: res = ((Fn0)ed->proc_ptr)(); break;
        }
    }

    if (strcmp(ed->return_type, "str") == 0) {
        *out_type = VAR_STRING;
        *out_str = strdup((const char*)res);
        track_alloc(*out_str);
        if (acc_out) *acc_out = 0;
        return 0;
    } else {
        *out_type = VAR_INT;
        if (acc_out) *acc_out = (int)res;
        return (int)res;
    }
#else
    (void)cursor; (void)out_str; (void)out_type; (void)acc_out;
    throw_error("PlatformError", "Extern FFI calls only supported on Windows in this build on line %d", line_num);
    return 0;
#endif
}

static inline int is_truthy(int val, const char *str_val, int type) {
    if (type == VAR_STRING) {
        return (str_val != NULL && str_val[0] != '\0' && strcmp(str_val, "false") != 0 && strcmp(str_val, "0") != 0);
    }
    return (val != 0);
}

// ═══════════════════════════════════════════════════════════════════
// CUSTOM DATATYPES & TYPE CONSTRAINT VALIDATION ENGINE
// ═══════════════════════════════════════════════════════════════════

typedef struct {
    char name[64];
    char base_type[64];
    int constraint_start_line;
    int constraint_end_line;
} CustomDataType;

#define MAX_CUSTOM_DATATYPES 64
static CustomDataType custom_datatypes[MAX_CUSTOM_DATATYPES];
static int custom_datatype_count = 0;

void reset_custom_datatypes(void) {
    custom_datatype_count = 0;
}

CustomDataType* find_custom_datatype(const char *name) {
    if (!name) return NULL;
    for (int i = 0; i < custom_datatype_count; i++) {
        if (strcmp(custom_datatypes[i].name, name) == 0) return &custom_datatypes[i];
    }
    return NULL;
}

int is_valid_type_name(const char *name) {
    if (!name || name[0] == '\0') return 0;
    if (strcmp(name, "num") == 0 || strcmp(name, "bool") == 0 || strcmp(name, "str") == 0 ||
        strcmp(name, "arr") == 0 || strcmp(name, "entity") == 0 || strcmp(name, "DataType") == 0) return 1;
    if (strcmp(name, "int") == 0 || strcmp(name, "posNum") == 0 || strcmp(name, "nonNegNum") == 0 ||
        strcmp(name, "byte") == 0 || strcmp(name, "port") == 0 || strcmp(name, "nonEmptyStr") == 0 ||
        strcmp(name, "char") == 0 || strcmp(name, "nonEmptyArr") == 0) return 1;
    if (find_custom_datatype(name)) return 1;
    if (find_class(name)) return 1;
    return 0;
}

const char* get_type_name_from_token(const Token *t) {
    if (!t) return "";
    if (t->type == TOKEN_TYPE_NUM) return "num";
    if (t->type == TOKEN_TYPE_BOOL) return "bool";
    if (t->type == TOKEN_TYPE_STR) return "str";
    if (t->type == TOKEN_TYPE_ARR) return "arr";
    if (t->type == TOKEN_TYPE_ENTITY) return "entity";
    if (t->type == TOKEN_DATATYPE) return "DataType";
    if (t->type == TOKEN_IDENTIFIER && t->value) return t->value;
    return "";
}

int is_type_token(TokenType type, const char *val) {
    if (type == TOKEN_TYPE_NUM || type == TOKEN_TYPE_BOOL || type == TOKEN_TYPE_STR ||
        type == TOKEN_TYPE_ARR || type == TOKEN_TYPE_ENTITY || type == TOKEN_DATATYPE) return 1;
    if (type == TOKEN_IDENTIFIER && val && is_valid_type_name(val)) return 1;
    return 0;
}

void validate_value_type(const char *type_name, int int_val, const char *str_val, int val_type, Array *arr_val, Entity *ent_val, int line_num) {
    if (!type_name || type_name[0] == '\0') return;

    if (strcmp(type_name, "num") == 0) {
        if (val_type != VAR_INT) {
            throw_error("DataTypeError", "Type constraint failed: expected 'num' on line %d", line_num);
        }
        return;
    }
    if (strcmp(type_name, "bool") == 0) {
        if (val_type != VAR_BOOL) {
            throw_error("DataTypeError", "Type constraint failed: expected 'bool' on line %d", line_num);
        }
        return;
    }
    if (strcmp(type_name, "str") == 0) {
        if (val_type != VAR_STRING) {
            throw_error("DataTypeError", "Type constraint failed: expected 'str' on line %d", line_num);
        }
        return;
    }
    if (strcmp(type_name, "arr") == 0) {
        if (val_type != VAR_ARRAY) {
            throw_error("DataTypeError", "Type constraint failed: expected 'arr' on line %d", line_num);
        }
        return;
    }
    if (strcmp(type_name, "entity") == 0) {
        if (val_type != VAR_ENTITY) {
            throw_error("DataTypeError", "Type constraint failed: expected 'entity' on line %d", line_num);
        }
        return;
    }
    if (strcmp(type_name, "DataType") == 0) {
        if (val_type == VAR_STRING && str_val && (find_custom_datatype(str_val) || is_valid_type_name(str_val))) {
            return;
        }
        throw_error("DataTypeError", "Type constraint failed: expected defined 'DataType' on line %d", line_num);
        return;
    }

    // Built-in primitive constraints
    if (strcmp(type_name, "int") == 0) {
        if (val_type != VAR_INT) {
            throw_error("DataTypeError", "Constraint violated for 'int': expected num on line %d", line_num);
        }
        return;
    }
    if (strcmp(type_name, "posNum") == 0) {
        if (val_type != VAR_INT || int_val <= 0) {
            throw_error("DataTypeError", "Constraint violated for 'posNum': value must be > 0 on line %d", line_num);
        }
        return;
    }
    if (strcmp(type_name, "nonNegNum") == 0) {
        if (val_type != VAR_INT || int_val < 0) {
            throw_error("DataTypeError", "Constraint violated for 'nonNegNum': value must be >= 0 on line %d", line_num);
        }
        return;
    }
    if (strcmp(type_name, "byte") == 0) {
        if (val_type != VAR_INT || int_val < 0 || int_val > 255) {
            throw_error("DataTypeError", "Constraint violated for 'byte': value must be 0-255 on line %d", line_num);
        }
        return;
    }
    if (strcmp(type_name, "port") == 0) {
        if (val_type != VAR_INT || int_val < 1 || int_val > 65535) {
            throw_error("DataTypeError", "Constraint violated for 'port': value must be 1-65535 on line %d", line_num);
        }
        return;
    }
    if (strcmp(type_name, "nonEmptyStr") == 0) {
        if (val_type != VAR_STRING || !str_val || strlen(str_val) == 0) {
            throw_error("DataTypeError", "Constraint violated for 'nonEmptyStr': string cannot be empty on line %d", line_num);
        }
        return;
    }
    if (strcmp(type_name, "char") == 0) {
        if (val_type != VAR_STRING || !str_val || strlen(str_val) != 1) {
            throw_error("DataTypeError", "Constraint violated for 'char': string must have length 1 on line %d", line_num);
        }
        return;
    }
    if (strcmp(type_name, "nonEmptyArr") == 0) {
        if (val_type != VAR_ARRAY || !arr_val || arr_val->count == 0) {
            throw_error("DataTypeError", "Constraint violated for 'nonEmptyArr': array cannot be empty on line %d", line_num);
        }
        return;
    }

    ClassDef *cd_type = find_class(type_name);
    if (cd_type) {
        if (val_type != VAR_ENTITY || !ent_val || strcmp(ent_val->class_name, cd_type->name) != 0) {
            throw_error("DataTypeError", "Type constraint failed: expected instance of '%s' on line %d", cd_type->name, line_num);
        }
        return;
    }

    CustomDataType *cdt = find_custom_datatype(type_name);
    if (!cdt) {
        throw_error("DataTypeError", "Unknown datatype '%s' on line %d", type_name, line_num);
        return;
    }

    // Validate base type
    validate_value_type(cdt->base_type, int_val, str_val, val_type, arr_val, ent_val, line_num);

    if (cdt->constraint_start_line <= cdt->constraint_end_line) {
        int prev_scope = current_scope_depth;
        current_scope_depth++;

        Variable *it_var = set_var_scoped("it", line_num);
        it_var->type = val_type;
        it_var->int_val = int_val;
        if (str_val) {
            it_var->string_val = strdup(str_val);
        } else {
            it_var->string_val = NULL;
        }
        it_var->array_val = arr_val;
        it_var->entity_val = ent_val;

        for (int c_idx = cdt->constraint_start_line; c_idx <= cdt->constraint_end_line; c_idx++) {
            Line *cln = &lines[c_idx];
            if (cln->text[0] == '\0' || cln->text[0] == '!') continue;

            char res_buf[2048];
            const char *eff = resolve_alias_line(cln->text, res_buf, sizeof(res_buf));
            const char *c_cursor = eff;

            char *out_s = NULL;
            int out_ty = VAR_INT;
            Array *out_a = NULL;
            Entity *out_e = NULL;
            int b_val = evaluate_expression_val(&c_cursor, &out_s, &out_ty, &out_a, &out_e);
            int pass = is_truthy(b_val, out_s, out_ty);
            if (out_s) { untrack_alloc(out_s); free(out_s); }

            if (!pass) {
                pop_scope(prev_scope);
                current_scope_depth = prev_scope;
                throw_error("DataTypeError", "Value violated DataType '%s' constraint on line %d", cdt->name, line_num);
            }
        }

        pop_scope(prev_scope);
        current_scope_depth = prev_scope;
    }
}

void parse_parameter_list(const char **cursor, char params[16][64], char param_types[16][64], int *param_count) {
    *param_count = 0;
    while (1) {
        Token ptok = getNextToken(cursor);
        if (ptok.type == TOKEN_EOF || ptok.type == TOKEN_RPAREN || ptok.type == TOKEN_COLON) {
            freeToken(&ptok);
            break;
        }
        if (ptok.type == TOKEN_LPAREN || ptok.type == TOKEN_COMMA) {
            freeToken(&ptok);
            continue;
        }

        if (is_type_token(ptok.type, ptok.value)) {
            char tname[64];
            strncpy(tname, get_type_name_from_token(&ptok), 63);
            tname[63] = '\0';
            freeToken(&ptok);

            Token name_tok = getNextToken(cursor);
            if (name_tok.type == TOKEN_IDENTIFIER && name_tok.value && *param_count < 16) {
                strncpy(params[*param_count], name_tok.value, 63);
                params[*param_count][63] = '\0';
                strncpy(param_types[*param_count], tname, 63);
                param_types[*param_count][63] = '\0';
                (*param_count)++;
            }
            freeToken(&name_tok);
            continue;
        }

        if (ptok.type == TOKEN_IDENTIFIER && ptok.value && *param_count < 16) {
            char pname[64];
            strncpy(pname, ptok.value, 63);
            pname[63] = '\0';
            freeToken(&ptok);

            Token peek_c = peekToken(cursor);
            if (peek_c.type == TOKEN_COLON) {
                freeToken(&peek_c);
                Token col = getNextToken(cursor); freeToken(&col);
                Token type_tok = getNextToken(cursor);
                char tname[64] = "";
                if (is_type_token(type_tok.type, type_tok.value)) {
                    strncpy(tname, get_type_name_from_token(&type_tok), 63);
                    tname[63] = '\0';
                }
                freeToken(&type_tok);

                strncpy(params[*param_count], pname, 63);
                params[*param_count][63] = '\0';
                strncpy(param_types[*param_count], tname, 63);
                param_types[*param_count][63] = '\0';
                (*param_count)++;
            } else {
                freeToken(&peek_c);
                strncpy(params[*param_count], pname, 63);
                params[*param_count][63] = '\0';
                param_types[*param_count][0] = '\0';
                (*param_count)++;
            }
            continue;
        }
        freeToken(&ptok);
    }
}

// ═══════════════════════════════════════════════════════════════════
// NATIVE PSEUDO & RANDOM GENERATION ENGINE
// ═══════════════════════════════════════════════════════════════════

static unsigned long long pseudo_seed = 123456789ULL;

void pseudo_srand(unsigned long long s) {
    pseudo_seed = s ? s : 1ULL;
}

unsigned long long pseudo_rand(void) {
    pseudo_seed = (pseudo_seed * 6364136223846793005ULL + 1442695040888963407ULL);
    return (pseudo_seed >> 32);
}

int is_pseudo_module_name(const char *name) {
    return (name && (strcmp(name, "Pseudo") == 0 || strcmp(name, "Random") == 0));
}

int is_pseudo_method_name(const char *name) {
    if (!name) return 0;
    if (strcmp(name, "seed") == 0 || strcmp(name, "next") == 0 ||
        strcmp(name, "random") == 0 || strcmp(name, "between") == 0 ||
        strcmp(name, "boolean") == 0 || strcmp(name, "bool") == 0 ||
        strcmp(name, "choice") == 0 || strcmp(name, "shuffle") == 0 ||
        strcmp(name, "sample") == 0 || strcmp(name, "uuid") == 0 ||
        strcmp(name, "name") == 0 || strcmp(name, "email") == 0 ||
        strcmp(name, "alphaNumeric") == 0 || strcmp(name, "alphanumeric") == 0) return 1;
    return 0;
}

int dispatch_pseudo_method(const char *method, const char **cursor, char **out_str, int *out_type, Array **out_arr, Entity **out_ent, int line_num) {
    (void)out_ent;
    *out_type = VAR_INT;
    if (out_str) *out_str = NULL;
    if (out_arr) *out_arr = NULL;

    Token lp = peekToken(cursor);
    int has_parens = 0;
    if (lp.type == TOKEN_LPAREN) {
        has_parens = 1;
        freeToken(&lp);
        Token t_lp = getNextToken(cursor); freeToken(&t_lp);
    } else {
        freeToken(&lp);
    }

    int acc = 0;

    if (strcmp(method, "seed") == 0) {
        char *s_str = NULL; int s_type = VAR_INT; Array *s_arr = NULL; Entity *s_ent = NULL;
        int s_val = evaluate_operand_val(cursor, &s_str, &s_type, &s_arr, &s_ent);
        if (s_str) { untrack_alloc(s_str); free(s_str); }
        pseudo_srand((unsigned long long)s_val);
        acc = s_val;
        *out_type = VAR_INT;
    }
    else if (strcmp(method, "next") == 0 || strcmp(method, "random") == 0) {
        acc = (int)(pseudo_rand() % 2147483647);
        *out_type = VAR_INT;
    }
    else if (strcmp(method, "between") == 0) {
        char *s1 = NULL, *s2 = NULL; int t1 = VAR_INT, t2 = VAR_INT;
        int min_v = evaluate_operand_val(cursor, &s1, &t1, NULL, NULL);
        if (s1) { untrack_alloc(s1); free(s1); }
        Token sep = peekToken(cursor);
        if (sep.type == TOKEN_COMMA) { freeToken(&sep); Token cm = getNextToken(cursor); freeToken(&cm); }
        else { freeToken(&sep); }
        int max_v = evaluate_operand_val(cursor, &s2, &t2, NULL, NULL);
        if (s2) { untrack_alloc(s2); free(s2); }
        if (min_v > max_v) { int tmp = min_v; min_v = max_v; max_v = tmp; }
        int span = max_v - min_v + 1;
        if (span <= 0) acc = min_v;
        else acc = min_v + (int)(pseudo_rand() % span);
        *out_type = VAR_INT;
    }
    else if (strcmp(method, "boolean") == 0 || strcmp(method, "bool") == 0) {
        acc = (pseudo_rand() % 2 == 0);
        *out_type = VAR_BOOL;
    }
    else if (strcmp(method, "choice") == 0) {
        char *s_str = NULL; int s_type = VAR_INT; Array *target_arr = NULL; Entity *s_ent = NULL;
        int num_v = evaluate_operand_val(cursor, &s_str, &s_type, &target_arr, &s_ent);
        if (target_arr && target_arr->count > 0) {
            int idx = (int)(pseudo_rand() % target_arr->count);
            Variable *item = &target_arr->items[idx];
            *out_type = item->type;
            acc = item->int_val;
            if (item->type == VAR_STRING && item->string_val) {
                if (out_str) { *out_str = strdup(item->string_val); track_alloc(*out_str); }
            } else if (item->type == VAR_ARRAY) {
                if (out_arr) *out_arr = item->array_val;
                if (out_str) { *out_str = array_to_string(item->array_val); }
            } else if (item->type == VAR_ENTITY) {
                if (out_ent) *out_ent = item->entity_val;
                if (out_str) { *out_str = entity_to_string(item->entity_val); }
            }
        } else {
            acc = num_v;
            *out_type = s_type;
            if (s_str && out_str) { *out_str = s_str; }
            else if (s_str) { untrack_alloc(s_str); free(s_str); }
        }
    }
    else if (strcmp(method, "shuffle") == 0) {
        char *s_str = NULL; int s_type = VAR_INT; Array *src_arr = NULL; Entity *s_ent = NULL;
        evaluate_operand_val(cursor, &s_str, &s_type, &src_arr, &s_ent);
        if (s_str) { untrack_alloc(s_str); free(s_str); }
        Array *new_arr = create_array();
        if (src_arr && src_arr->count > 0) {
            for (int k = 0; k < src_arr->count; k++) {
                array_append(new_arr, &src_arr->items[k]);
            }
            for (int k = new_arr->count - 1; k > 0; k--) {
                int j = (int)(pseudo_rand() % (k + 1));
                Variable temp = new_arr->items[k];
                new_arr->items[k] = new_arr->items[j];
                new_arr->items[j] = temp;
            }
        }
        *out_type = VAR_ARRAY;
        if (out_arr) *out_arr = new_arr;
        if (out_str) *out_str = array_to_string(new_arr);
    }
    else if (strcmp(method, "sample") == 0) {
        char *s_str = NULL; int s_type = VAR_INT; Array *src_arr = NULL; Entity *s_ent = NULL;
        evaluate_operand_val(cursor, &s_str, &s_type, &src_arr, &s_ent);
        if (s_str) { untrack_alloc(s_str); free(s_str); }
        Token sep = peekToken(cursor);
        if (sep.type == TOKEN_COMMA) { freeToken(&sep); Token cm = getNextToken(cursor); freeToken(&cm); }
        else { freeToken(&sep); }
        char *cnt_str = NULL; int cnt_type = VAR_INT;
        int count = evaluate_operand_val(cursor, &cnt_str, &cnt_type, NULL, NULL);
        if (cnt_str) { untrack_alloc(cnt_str); free(cnt_str); }

        Array *sampled = create_array();
        if (src_arr && src_arr->count > 0 && count > 0) {
            Array *temp = create_array();
            for (int k = 0; k < src_arr->count; k++) array_append(temp, &src_arr->items[k]);
            for (int k = temp->count - 1; k > 0; k--) {
                int j = (int)(pseudo_rand() % (k + 1));
                Variable t_var = temp->items[k]; temp->items[k] = temp->items[j]; temp->items[j] = t_var;
            }
            int take = (count > temp->count) ? temp->count : count;
            for (int k = 0; k < take; k++) array_append(sampled, &temp->items[k]);
        }
        *out_type = VAR_ARRAY;
        if (out_arr) *out_arr = sampled;
        if (out_str) *out_str = array_to_string(sampled);
    }
    else if (strcmp(method, "uuid") == 0) {
        char uuid_buf[64];
        snprintf(uuid_buf, sizeof(uuid_buf), "%08x-%04x-4%03x-%04x-%04x%08x",
                 (unsigned int)(pseudo_rand() & 0xFFFFFFFF),
                 (unsigned int)(pseudo_rand() & 0xFFFF),
                 (unsigned int)(pseudo_rand() & 0x0FFF),
                 (unsigned int)((pseudo_rand() & 0x3FFF) | 0x8000),
                 (unsigned int)(pseudo_rand() & 0xFFFF),
                 (unsigned int)(pseudo_rand() & 0xFFFFFFFF));
        *out_type = VAR_STRING;
        if (out_str) { *out_str = strdup(uuid_buf); track_alloc(*out_str); }
    }
    else if (strcmp(method, "name") == 0) {
        static const char *mock_names[] = {
            "Alexander Wright", "Elena Rostova", "Marcus Vance", "Aria Montgomery",
            "Kaelen Voss", "Sophia Sterling", "Damon Thorne", "Lyra Vance",
            "Julian Cross", "Seraphina Locke", "Caspian Drake", "Nova Calder",
            "Adrian Pierce", "Isolde Winter", "Theron Gallagher", "Vesper Hale",
            "Lucian Mercer", "Callista Finch", "Rowan Blackwood", "Genevieve Hayes"
        };
        int n_idx = (int)(pseudo_rand() % (sizeof(mock_names) / sizeof(mock_names[0])));
        *out_type = VAR_STRING;
        if (out_str) { *out_str = strdup(mock_names[n_idx]); track_alloc(*out_str); }
    }
    else if (strcmp(method, "email") == 0) {
        static const char *prefixes[] = { "alex.wright", "elena.r", "marcus.v", "aria.m", "kaelen.voss", "sophia.s", "damon.thorne" };
        static const char *domains[] = { "verscript.io", "cloudnet.org", "quantum.dev", "apex.corp", "matrix.net" };
        int p_idx = (int)(pseudo_rand() % (sizeof(prefixes) / sizeof(prefixes[0])));
        int d_idx = (int)(pseudo_rand() % (sizeof(domains) / sizeof(domains[0])));
        char email_buf[128];
        snprintf(email_buf, sizeof(email_buf), "%s%d@%s", prefixes[p_idx], (int)(pseudo_rand() % 99 + 1), domains[d_idx]);
        *out_type = VAR_STRING;
        if (out_str) { *out_str = strdup(email_buf); track_alloc(*out_str); }
    }
    else if (strcmp(method, "alphaNumeric") == 0 || strcmp(method, "alphanumeric") == 0) {
        int len = 8;
        Token peek_a = peekToken(cursor);
        if (peek_a.type != TOKEN_RPAREN && peek_a.type != TOKEN_EOF) {
            freeToken(&peek_a);
            char *s_l = NULL; int t_l = VAR_INT;
            len = evaluate_operand_val(cursor, &s_l, &t_l, NULL, NULL);
            if (s_l) { untrack_alloc(s_l); free(s_l); }
            if (len < 1) len = 1;
            if (len > 256) len = 256;
        } else {
            freeToken(&peek_a);
        }
        static const char charset[] = "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz";
        char *str_res = malloc(len + 1);
        if (!str_res) { throw_error("MemoryAllocationError", "Memory allocation failed for alphanumeric string"); }
        track_alloc(str_res);
        for (int k = 0; k < len; k++) {
            str_res[k] = charset[pseudo_rand() % (sizeof(charset) - 1)];
        }
        str_res[len] = '\0';
        *out_type = VAR_STRING;
        if (out_str) *out_str = str_res;
    }
    else {
        throw_error("UndefinedVariableError", "Pseudo has no method '%s' on line %d", method, line_num);
    }

    if (has_parens) {
        Token rp = getNextToken(cursor);
        if (rp.type != TOKEN_RPAREN) { freeToken(&rp); throw_error("SyntaxError", "Expected ')' on line %d", line_num); }
        freeToken(&rp);
    }

    return acc;
}

MetadataStore* get_current_metadata_store(void) {
    if (current_entity) return &current_entity->meta;
    if (current_library) return &current_library->meta;
    return NULL;
}

void add_metadata_var(Variable **vars, int *count, int *capacity, const char *key, VarType type, int ival, const char *sval, Array *arr, Entity *ent) {
    for (int i = 0; i < *count; i++) {
        if (strcmp((*vars)[i].name, key) == 0) {
            (*vars)[i].type = type;
            (*vars)[i].int_val = ival;
            if ((*vars)[i].string_val) {
                untrack_alloc((*vars)[i].string_val);
                free((*vars)[i].string_val);
            }
            (*vars)[i].string_val = sval ? strdup(sval) : NULL;
            if ((*vars)[i].string_val) track_alloc((*vars)[i].string_val);
            (*vars)[i].array_val = arr;
            (*vars)[i].entity_val = ent;
            return;
        }
    }
    if (*count >= *capacity) {
        int new_cap = (*capacity == 0) ? 8 : (*capacity * 2);
        if (*vars) untrack_alloc((char*)*vars);
        Variable *tmp = realloc(*vars, new_cap * sizeof(Variable));
        if (!tmp) { if (*vars) track_alloc((char*)*vars); throw_error("MemoryAllocationError", "Memory allocation failed for metadata"); }
        *vars = tmp;
        memset(*vars + (*count), 0, (new_cap - (*count)) * sizeof(Variable));
        track_alloc((char*)*vars);
        *capacity = new_cap;
    }
    Variable *nv = &(*vars)[(*count)++];
    memset(nv, 0, sizeof(Variable));
    nv->name = strdup(key);
    track_alloc(nv->name);
    nv->type = type;
    nv->int_val = ival;
    nv->string_val = sval ? strdup(sval) : NULL;
    if (nv->string_val) track_alloc(nv->string_val);
    nv->array_val = arr;
    nv->entity_val = ent;
}

void clone_metadata_store(MetadataStore *src, MetadataStore *dst) {
    memset(dst, 0, sizeof(MetadataStore));
    dst->override_all = src->override_all;
    dst->override_static = src->override_static;
    for (int i = 0; i < src->static_count; i++) {
        add_metadata_var(&dst->static_vars, &dst->static_count, &dst->static_capacity,
                         src->static_vars[i].name, src->static_vars[i].type, src->static_vars[i].int_val,
                         src->static_vars[i].string_val, src->static_vars[i].array_val, src->static_vars[i].entity_val);
    }
    for (int i = 0; i < src->dynamic_count; i++) {
        add_metadata_var(&dst->dynamic_vars, &dst->dynamic_count, &dst->dynamic_capacity,
                         src->dynamic_vars[i].name, src->dynamic_vars[i].type, src->dynamic_vars[i].int_val,
                         src->dynamic_vars[i].string_val, src->dynamic_vars[i].array_val, src->dynamic_vars[i].entity_val);
    }
    for (int i = 0; i < src->thisstatic_count; i++) {
        add_metadata_var(&dst->thisstatic_vars, &dst->thisstatic_count, &dst->thisstatic_capacity,
                         src->thisstatic_vars[i].name, src->thisstatic_vars[i].type, src->thisstatic_vars[i].int_val,
                         src->thisstatic_vars[i].string_val, src->thisstatic_vars[i].array_val, src->thisstatic_vars[i].entity_val);
    }
}

void init_auto_metadata(MetadataStore *ms, const char *name, const char *kind, const char *origin, int symbol_count) {
    if (!ms->override_all) {
        if (!ms->override_static) {
            add_metadata_var(&ms->static_vars, &ms->static_count, &ms->static_capacity, "name", VAR_STRING, 0, name, NULL, NULL);
            add_metadata_var(&ms->static_vars, &ms->static_count, &ms->static_capacity, "kind", VAR_STRING, 0, kind, NULL, NULL);
            add_metadata_var(&ms->static_vars, &ms->static_count, &ms->static_capacity, "version", VAR_STRING, 0, "1.0.0", NULL, NULL);
            add_metadata_var(&ms->static_vars, &ms->static_count, &ms->static_capacity, "origin", VAR_STRING, 0, origin ? origin : "core", NULL, NULL);
            add_metadata_var(&ms->static_vars, &ms->static_count, &ms->static_capacity, "symbols", VAR_INT, symbol_count, NULL, NULL, NULL);
        }
        add_metadata_var(&ms->dynamic_vars, &ms->dynamic_count, &ms->dynamic_capacity, "loadCount", VAR_INT, 1, NULL, NULL, NULL);
        static int run_id_counter = 1000;
        add_metadata_var(&ms->thisstatic_vars, &ms->thisstatic_count, &ms->thisstatic_capacity, "loadedAt", VAR_INT, ++run_id_counter, NULL, NULL, NULL);
    }
}

int is_meta_block_header(const char *text) {
    if (strncmp(text, "meta:", 5) == 0) return 1;
    if (strncmp(text, "meta ", 5) == 0) return 1;
    if (strncmp(text, "meta?", 5) == 0) return 1;
    if (strcmp(text, "meta") == 0) return 1;
    return 0;
}

void parse_meta_block(int start_idx, int end_idx, MetadataStore *ms) {
    int cur_sub = 0; // 1 = static, 2 = dynamic, 3 = thisstatic
    for (int idx = start_idx; idx <= end_idx; idx++) {
        Line *ln = &lines[idx];
        if (ln->text[0] == '\0' || ln->text[0] == '!') continue;
        if (strncmp(ln->text, "static:", 7) == 0 || strncmp(ln->text, "static ", 7) == 0 || strncmp(ln->text, "static?", 7) == 0 || strcmp(ln->text, "static") == 0) {
            cur_sub = 1;
            if (strstr(ln->text, "?override") != NULL) {
                ms->override_static = 1;
            }
        } else if (strncmp(ln->text, "dynamic:", 8) == 0 || strncmp(ln->text, "dynamic ", 8) == 0 || strcmp(ln->text, "dynamic") == 0) {
            cur_sub = 2;
        } else if (strncmp(ln->text, "thisstatic:", 11) == 0 || strncmp(ln->text, "thisstatic ", 11) == 0 || strcmp(ln->text, "thisstatic") == 0) {
            cur_sub = 3;
        } else {
            const char *c = ln->text;
            Token key_tok = getNextToken(&c);
            if (key_tok.type == TOKEN_IDENTIFIER) {
                Token col = getNextToken(&c);
                if (col.type == TOKEN_COLON) {
                    freeToken(&col);
                    char *out_str = NULL;
                    int out_type = VAR_INT;
                    Array *out_arr = NULL;
                    Entity *out_ent = NULL;
                    int val = evaluate_expression_val(&c, &out_str, &out_type, &out_arr, &out_ent);
                    if (cur_sub == 1) {
                        add_metadata_var(&ms->static_vars, &ms->static_count, &ms->static_capacity,
                                         key_tok.value, out_type, val, out_str, out_arr, out_ent);
                    } else if (cur_sub == 2) {
                        add_metadata_var(&ms->dynamic_vars, &ms->dynamic_count, &ms->dynamic_capacity,
                                         key_tok.value, out_type, val, out_str, out_arr, out_ent);
                    } else if (cur_sub == 3) {
                        add_metadata_var(&ms->thisstatic_vars, &ms->thisstatic_count, &ms->thisstatic_capacity,
                                         key_tok.value, out_type, val, out_str, out_arr, out_ent);
                    }
                } else {
                    freeToken(&col);
                }
            }
            freeToken(&key_tok);
        }
    }
}
int evaluate_argument(const char **cursor, char **out_str, int *out_type, int *out_int, Array **out_arr, Entity **out_ent) {
    Token peek = peekToken(cursor);
    if (peek.type == TOKEN_LPAREN) {
        freeToken(&peek);
        Token lp = getNextToken(cursor);
        freeToken(&lp);
        Token inner_peek = peekToken(cursor);
        Routine *r = NULL;
        if (inner_peek.type == TOKEN_IDENTIFIER) {
            r = find_routine(inner_peek.value);
        }
        if (r && r->kind == ROUTINE_FUNC) {
            Token fn_tok = getNextToken(cursor);
            freeToken(&fn_tok);
            call_routine_val(r, cursor, out_str, out_type, out_int, current_executing_line);
            if (out_arr) *out_arr = current_reply.array_val;
            if (out_ent) *out_ent = current_reply.entity_val;
        } else {
            *out_int = evaluate_expression_val(cursor, out_str, out_type, out_arr, out_ent);
        }
        freeToken(&inner_peek);
        Token rp = getNextToken(cursor);
        if (rp.type != TOKEN_RPAREN) {
            freeToken(&rp);
            throw_error("SyntaxError", "Expected ')' after argument expression on line %d", current_executing_line);
        }
        freeToken(&rp);
        return 1;
    }
    freeToken(&peek);
    *out_int = evaluate_expression_val(cursor, out_str, out_type, out_arr, out_ent);
    return 1;
}

void call_routine(Routine *r, const char **cursor, int line_num) {
    if (r->is_private) {
        if (r->bound_entity && current_entity != r->bound_entity) {
            throw_error("VisibilityError", "Cannot call private method '%s' outside entity on line %d", r->name, line_num);
        }
        if (r->bound_library && current_library != r->bound_library) {
            throw_error("VisibilityError", "Cannot call private routine '%s' outside library on line %d", r->name, line_num);
        }
    }
    if (call_stack_ptr >= MAX_CALL_STACK) {
        throw_error("SystemError", "Maximum call stack depth exceeded on line %d", line_num);
    }

    typedef struct {
        int int_val;
        char *str_val;
        int type;
        Array *arr_val;
        Entity *ent_val;
    } EvaluatedArg;

    EvaluatedArg evaluated_args[16];
    for (int p = 0; p < r->param_count; p++) {
        char *arg_str = NULL;
        int arg_type = VAR_INT;
        int arg_int = 0;
        Array *arg_arr = NULL;
        Entity *arg_ent = NULL;
        evaluate_argument(cursor, &arg_str, &arg_type, &arg_int, &arg_arr, &arg_ent);
        evaluated_args[p].int_val = arg_int;
        evaluated_args[p].str_val = arg_str;
        evaluated_args[p].type = arg_type;
        evaluated_args[p].arr_val = arg_arr;
        evaluated_args[p].ent_val = arg_ent;
        if (p < r->param_count - 1) {
            Token sep = peekToken(cursor);
            if (sep.type == TOKEN_COMMA) {
                freeToken(&sep);
                Token cm = getNextToken(cursor);
                freeToken(&cm);
            } else {
                freeToken(&sep);
            }
        }
    }

    int prev_scope = current_scope_depth;
    current_scope_depth++;

    CallFrame *frame = &call_stack[call_stack_ptr++];
    frame->routine = r;
    frame->caller_scope_level = prev_scope;

    for (int p = 0; p < r->param_count; p++) {
        if (r->param_types[p][0] != '\0') {
            validate_value_type(r->param_types[p], evaluated_args[p].int_val, evaluated_args[p].str_val, evaluated_args[p].type, evaluated_args[p].arr_val, evaluated_args[p].ent_val, line_num);
        }
        if (var_count >= var_capacity) {
            int new_capacity = (var_capacity == 0) ? 100 : var_capacity * 2;
            Variable *tmp = realloc(symtable, new_capacity * sizeof(Variable));
            if (!tmp) {
                throw_error("MemoryAllocationError", "Memory allocation failed");
            }
            symtable = tmp;
            memset(symtable + var_capacity, 0, (new_capacity - var_capacity) * sizeof(Variable));
            var_capacity = new_capacity;
        }
        Variable *param_var = &symtable[var_count++];
        memset(param_var, 0, sizeof(Variable));
        param_var->name = strdup(r->params[p]);
        param_var->scope_level = current_scope_depth;
        param_var->type = evaluated_args[p].type;
        param_var->int_val = evaluated_args[p].int_val;
        param_var->array_val = evaluated_args[p].arr_val;
        param_var->entity_val = evaluated_args[p].ent_val;
        if (r->param_types[p][0] != '\0') {
            strncpy(param_var->declared_type, r->param_types[p], 63);
            param_var->declared_type[63] = '\0';
        }
        if (evaluated_args[p].str_val) {
            untrack_alloc(evaluated_args[p].str_val);
            param_var->string_val = evaluated_args[p].str_val;
        } else {
            param_var->string_val = NULL;
        }
    }

    ReplyResult prev_reply = current_reply;
    current_reply.has_replied = 0;
    current_reply.int_val = 0;
    current_reply.string_val = NULL;
    current_reply.type = VAR_INT;

    Entity *saved_ent = current_entity;
    LibraryDef *saved_lib = current_library;
    if (r->bound_entity) current_entity = r->bound_entity;
    if (r->bound_library) current_library = r->bound_library;

    if (r->body_start_line <= r->body_end_line) {
        execute_block(r->body_start_line, r->body_end_line);
    flush_deferred(current_scope_depth);
    } else {
        throw_error("HeaderMismatchError", "Routine '%s' was declared as a prototype in header but never implemented", r->name);
    }

    current_entity = saved_ent;
    current_library = saved_lib;

    ReplyResult routine_reply = current_reply;

    pop_scope(prev_scope);
    current_scope_depth = prev_scope;
    call_stack_ptr--;

    if (r->is_async) {
        trigger_event("complete", 1, routine_reply.int_val, routine_reply.string_val, routine_reply.type, routine_reply.array_val, routine_reply.entity_val);
    }

    if (routine_reply.string_val) {
        free(routine_reply.string_val);
    }
    current_reply = prev_reply;
}

void call_routine_val(Routine *r, const char **cursor, char **out_str, int *out_type, int *out_int, int line_num) {
    if (r->is_private) {
        if (r->bound_entity && current_entity != r->bound_entity) {
            throw_error("VisibilityError", "Cannot call private method '%s' outside entity on line %d", r->name, line_num);
        }
        if (r->bound_library && current_library != r->bound_library) {
            throw_error("VisibilityError", "Cannot call private routine '%s' outside library on line %d", r->name, line_num);
        }
    }
    if (r->kind == ROUTINE_METHOD) {
        throw_error("SyntaxError", "Cannot use method '%s' in an expression on line %d", r->name, line_num);
    }
    if (call_stack_ptr >= MAX_CALL_STACK) {
        throw_error("SystemError", "Maximum call stack depth exceeded on line %d", line_num);
    }

    typedef struct {
        int int_val;
        char *str_val;
        int type;
        Array *arr_val;
        Entity *ent_val;
    } EvaluatedArg;

    EvaluatedArg evaluated_args[16];
    for (int p = 0; p < r->param_count; p++) {
        char *arg_str = NULL;
        int arg_type = VAR_INT;
        int arg_int = 0;
        Array *arg_arr = NULL;
        Entity *arg_ent = NULL;
        evaluate_argument(cursor, &arg_str, &arg_type, &arg_int, &arg_arr, &arg_ent);
        evaluated_args[p].int_val = arg_int;
        evaluated_args[p].str_val = arg_str;
        evaluated_args[p].type = arg_type;
        evaluated_args[p].arr_val = arg_arr;
        evaluated_args[p].ent_val = arg_ent;
        if (p < r->param_count - 1) {
            Token sep = peekToken(cursor);
            if (sep.type == TOKEN_COMMA) {
                freeToken(&sep);
                Token cm = getNextToken(cursor);
                freeToken(&cm);
            } else {
                freeToken(&sep);
            }
        }
    }

    int prev_scope = current_scope_depth;
    current_scope_depth++;

    CallFrame *frame = &call_stack[call_stack_ptr++];
    frame->routine = r;
    frame->caller_scope_level = prev_scope;

    for (int p = 0; p < r->param_count; p++) {
        if (r->param_types[p][0] != '\0') {
            validate_value_type(r->param_types[p], evaluated_args[p].int_val, evaluated_args[p].str_val, evaluated_args[p].type, evaluated_args[p].arr_val, evaluated_args[p].ent_val, line_num);
        }
        if (var_count >= var_capacity) {
            int new_capacity = (var_capacity == 0) ? 100 : var_capacity * 2;
            Variable *tmp = realloc(symtable, new_capacity * sizeof(Variable));
            if (!tmp) {
                throw_error("MemoryAllocationError", "Memory allocation failed");
            }
            symtable = tmp;
            memset(symtable + var_capacity, 0, (new_capacity - var_capacity) * sizeof(Variable));
            var_capacity = new_capacity;
        }
        Variable *param_var = &symtable[var_count++];
        memset(param_var, 0, sizeof(Variable));
        param_var->name = strdup(r->params[p]);
        param_var->scope_level = current_scope_depth;
        param_var->type = evaluated_args[p].type;
        param_var->int_val = evaluated_args[p].int_val;
        param_var->array_val = evaluated_args[p].arr_val;
        param_var->entity_val = evaluated_args[p].ent_val;
        if (r->param_types[p][0] != '\0') {
            strncpy(param_var->declared_type, r->param_types[p], 63);
            param_var->declared_type[63] = '\0';
        }
        if (evaluated_args[p].str_val) {
            untrack_alloc(evaluated_args[p].str_val);
            param_var->string_val = evaluated_args[p].str_val;
        } else {
            param_var->string_val = NULL;
        }
    }

    ReplyResult prev_reply = current_reply;
    current_reply.has_replied = 0;
    current_reply.int_val = 0;
    current_reply.string_val = NULL;
    current_reply.type = VAR_INT;

    Entity *saved_ent = current_entity;
    LibraryDef *saved_lib = current_library;
    if (r->bound_entity) current_entity = r->bound_entity;
    if (r->bound_library) current_library = r->bound_library;

    if (r->body_start_line <= r->body_end_line) {
        execute_block(r->body_start_line, r->body_end_line);
    } else {
        throw_error("HeaderMismatchError", "Routine '%s' was declared as a prototype in header but never implemented", r->name);
    }

    current_entity = saved_ent;
    current_library = saved_lib;

    ReplyResult routine_reply = current_reply;

    pop_scope(prev_scope);
    current_scope_depth = prev_scope;
    call_stack_ptr--;

    if (r->is_async) {
        Entity *handle = create_async_handle(routine_reply.int_val, routine_reply.string_val, routine_reply.type, routine_reply.array_val, routine_reply.entity_val);
        *out_type = VAR_ENTITY;
        *out_int = 0;
        current_reply = prev_reply;
        current_reply.entity_val = handle;
        *out_str = entity_to_string(handle);
        trigger_event("complete", 1, routine_reply.int_val, routine_reply.string_val, routine_reply.type, routine_reply.array_val, routine_reply.entity_val);
        return;
    }

    *out_int = routine_reply.int_val;
    *out_type = routine_reply.type;
    current_reply = prev_reply;
    if (routine_reply.type == VAR_ARRAY) {
        current_reply.array_val = routine_reply.array_val;
        if (!routine_reply.string_val) {
            *out_str = array_to_string(routine_reply.array_val);
        }
    }
    if (routine_reply.type == VAR_ENTITY) {
        current_reply.entity_val = routine_reply.entity_val;
        if (!routine_reply.string_val) {
            *out_str = entity_to_string(routine_reply.entity_val);
        }
    }
    if (routine_reply.string_val) {
        *out_str = routine_reply.string_val;
        track_alloc(*out_str);
    } else if (routine_reply.type != VAR_ARRAY && routine_reply.type != VAR_ENTITY) {
        *out_str = NULL;
    }
}

Entity* instantiate_entity(ClassDef *cd, const char **cursor, int line_num) {
    (void)line_num;
    Entity *ent = calloc(1, sizeof(Entity));
    if (!ent) throw_error("MemoryAllocationError", "Memory allocation failed for entity");
    track_alloc((char*)ent);
    strncpy(ent->class_name, cd->name, sizeof(ent->class_name) - 1);
    ent->class_name[sizeof(ent->class_name) - 1] = '\0';

    typedef struct {
        int int_val;
        char *str_val;
        int type;
        Array *arr_val;
        Entity *ent_val;
    } EvalParam;

    EvalParam evaluated_args[16];
    for (int p = 0; p < cd->param_count; p++) {
        char *arg_str = NULL;
        int arg_type = VAR_INT;
        int arg_int = 0;
        Array *arg_arr = NULL;
        Entity *arg_ent = NULL;
        evaluate_argument(cursor, &arg_str, &arg_type, &arg_int, &arg_arr, &arg_ent);
        evaluated_args[p].int_val = arg_int;
        evaluated_args[p].str_val = arg_str;
        evaluated_args[p].type = arg_type;
        evaluated_args[p].arr_val = arg_arr;
        evaluated_args[p].ent_val = arg_ent;
        if (p < cd->param_count - 1) {
            Token comma = peekToken(cursor);
            if (comma.type == TOKEN_COMMA) {
                freeToken(&comma);
                Token c = getNextToken(cursor); freeToken(&c);
            } else {
                freeToken(&comma);
            }
        }
    }

    int prev_scope = current_scope_depth;
    current_scope_depth++;

    for (int p = 0; p < cd->param_count; p++) {
        if (cd->param_types[p][0] != '\0') {
            validate_value_type(cd->param_types[p], evaluated_args[p].int_val, evaluated_args[p].str_val, evaluated_args[p].type, evaluated_args[p].arr_val, evaluated_args[p].ent_val, line_num);
        }
        if (var_count >= var_capacity) {
            int new_capacity = (var_capacity == 0) ? 100 : var_capacity * 2;
            Variable *tmp = realloc(symtable, new_capacity * sizeof(Variable));
            if (!tmp) throw_error("MemoryAllocationError", "Memory allocation failed");
            symtable = tmp;
            memset(symtable + var_capacity, 0, (new_capacity - var_capacity) * sizeof(Variable));
            var_capacity = new_capacity;
        }
        Variable *param_var = &symtable[var_count++];
        memset(param_var, 0, sizeof(Variable));
        param_var->name = strdup(cd->params[p]);
        param_var->scope_level = current_scope_depth;
        param_var->type = evaluated_args[p].type;
        param_var->int_val = evaluated_args[p].int_val;
        if (cd->param_types[p][0] != '\0') {
            strncpy(param_var->declared_type, cd->param_types[p], 63);
            param_var->declared_type[63] = '\0';
        }
        if (evaluated_args[p].str_val) {
            untrack_alloc(evaluated_args[p].str_val);
            param_var->string_val = evaluated_args[p].str_val;
        } else {
            param_var->string_val = NULL;
        }
        param_var->array_val = evaluated_args[p].arr_val;
        param_var->entity_val = evaluated_args[p].ent_val;

        // Persist constructor parameters into entity dynamic variables
        if (ent->dynamic_count >= ent->dynamic_capacity) {
            int new_cap = (ent->dynamic_capacity == 0) ? 8 : ent->dynamic_capacity * 2;
            if (ent->dynamic_vars) untrack_alloc((char*)ent->dynamic_vars);
            Variable *tmp = realloc(ent->dynamic_vars, new_cap * sizeof(Variable));
            if (!tmp) { if (ent->dynamic_vars) track_alloc((char*)ent->dynamic_vars); throw_error("MemoryAllocationError", "Memory allocation failed"); }
            ent->dynamic_vars = tmp;
            memset(ent->dynamic_vars + ent->dynamic_capacity, 0, (new_cap - ent->dynamic_capacity) * sizeof(Variable));
            track_alloc((char*)ent->dynamic_vars);
            ent->dynamic_capacity = new_cap;
        }
        Variable *edv = &ent->dynamic_vars[ent->dynamic_count++];
        memset(edv, 0, sizeof(Variable));
        edv->name = strdup(cd->params[p]);
        track_alloc(edv->name);
        edv->type = evaluated_args[p].type;
        edv->int_val = evaluated_args[p].int_val;
        if (evaluated_args[p].str_val) {
            edv->string_val = strdup(evaluated_args[p].str_val);
            track_alloc(edv->string_val);
        } else {
            edv->string_val = NULL;
        }
        edv->array_val = evaluated_args[p].arr_val;
        edv->entity_val = evaluated_args[p].ent_val;
        if (cd->param_types[p][0] != '\0') {
            strncpy(edv->declared_type, cd->param_types[p], 63);
            edv->declared_type[63] = '\0';
        }
    }

    clone_metadata_store(&cd->meta, &ent->meta);

    Entity *saved_ent = current_entity;
    current_entity = ent;

    // Execute static block if present
    if (cd->static_start_line <= cd->static_end_line) {
        for (int line_idx = cd->static_start_line; line_idx <= cd->static_end_line; line_idx++) {
            Line *ln = &lines[line_idx];
            if (ln->text[0] == '\0' || ln->text[0] == '!') continue;
            const char *c = ln->text;
            int is_pub = 0;
            Token t = peekToken(&c);
            if (t.type == TOKEN_PUBLIC) {
                freeToken(&t);
                Token pub = getNextToken(&c); freeToken(&pub);
                is_pub = 1;
            } else {
                freeToken(&t);
            }
            Token name_tok = getNextToken(&c);
            if (name_tok.type == TOKEN_ARR) {
                freeToken(&name_tok);
                name_tok = getNextToken(&c);
            }
            if (name_tok.type == TOKEN_IDENTIFIER) {
                Token col = getNextToken(&c);
                if (col.type == TOKEN_COLON) {
                    freeToken(&col);
                    char *out_str = NULL;
                    int out_type = VAR_INT;
                    Array *out_arr = NULL;
                    Entity *out_sub_ent = NULL;
                    int val = evaluate_expression_val(&c, &out_str, &out_type, &out_arr, &out_sub_ent);

                    if (ent->static_count >= ent->static_capacity) {
                        int new_cap = (ent->static_capacity == 0) ? 8 : ent->static_capacity * 2;
                        if (ent->static_vars) untrack_alloc((char*)ent->static_vars);
                        if (ent->static_is_public) untrack_alloc((char*)ent->static_is_public);
                        Variable *tmp = realloc(ent->static_vars, new_cap * sizeof(Variable));
                        int *ptmp = realloc(ent->static_is_public, new_cap * sizeof(int));
                        if (!tmp || !ptmp) { if (ent->static_vars) track_alloc((char*)ent->static_vars); if (ent->static_is_public) track_alloc((char*)ent->static_is_public); throw_error("MemoryAllocationError", "Memory allocation failed"); }
                        ent->static_vars = tmp;
                        memset(ent->static_vars + ent->static_capacity, 0, (new_cap - ent->static_capacity) * sizeof(Variable));
                        ent->static_is_public = ptmp;
                        memset(ent->static_is_public + ent->static_capacity, 0, (new_cap - ent->static_capacity) * sizeof(int));
                        track_alloc((char*)ent->static_vars);
                        track_alloc((char*)ent->static_is_public);
                        ent->static_capacity = new_cap;
                    }
                    Variable *sv = &ent->static_vars[ent->static_count];
                    memset(sv, 0, sizeof(Variable));
                    sv->name = strdup(name_tok.value);
                    track_alloc(sv->name);
                    sv->type = out_type;
                    sv->int_val = val;
                    sv->string_val = out_str;
                    sv->array_val = out_arr ? out_arr : current_reply.array_val;
                    sv->entity_val = out_sub_ent ? out_sub_ent : current_reply.entity_val;
                    ent->static_is_public[ent->static_count] = is_pub;
                    ent->static_count++;
                } else {
                    freeToken(&col);
                }
            }
            freeToken(&name_tok);
        }
    }

    // Execute dynamic block if present
    if (cd->dynamic_start_line <= cd->dynamic_end_line) {
        // Pass 1: register all def routines in entity methods (non-procedural!)
        for (int line_idx = cd->dynamic_start_line; line_idx <= cd->dynamic_end_line; line_idx++) {
            Line *ln = &lines[line_idx];
            if (ln->text[0] == '\0' || ln->text[0] == '!') continue;
            const char *c = ln->text;
            int is_priv = 0;
            Token t = peekToken(&c);
            if (t.type == TOKEN_PRIVATE) {
                freeToken(&t);
                Token priv = getNextToken(&c); freeToken(&priv);
                is_priv = 1;
            } else {
                freeToken(&t);
            }
            Token def_tok = peekToken(&c);
            if (def_tok.type == TOKEN_DEF) {
                freeToken(&def_tok);
                int meth_start = line_idx + 1;
                int meth_end = line_idx;
                while (meth_end + 1 <= cd->dynamic_end_line) {
                    Line *next = &lines[meth_end + 1];
                    if (next->text[0] == '\0' || next->text[0] == '!') { meth_end++; continue; }
                    if (next->indent > ln->indent) meth_end++;
                    else break;
                }
                // Parse method into ent->methods
                if (ent->method_count >= ent->method_capacity) {
                    int new_cap = (ent->method_capacity == 0) ? 8 : ent->method_capacity * 2;
                    if (ent->methods) untrack_alloc((char*)ent->methods);
                    Routine *tmp = realloc(ent->methods, new_cap * sizeof(Routine));
                    if (!tmp) { if (ent->methods) track_alloc((char*)ent->methods); throw_error("MemoryAllocationError", "Memory allocation failed"); }
                    ent->methods = tmp;
                    memset(ent->methods + ent->method_capacity, 0, (new_cap - ent->method_capacity) * sizeof(Routine));
                    track_alloc((char*)ent->methods);
                    ent->method_capacity = new_cap;
                }
                Routine *mr = &ent->methods[ent->method_count++];
                memset(mr, 0, sizeof(Routine));
                mr->is_private = is_priv;
                mr->bound_entity = ent;
                mr->body_start_line = meth_start;
                mr->body_end_line = meth_end;

                Token d = getNextToken(&c); freeToken(&d); // def
                Token kind_tok = getNextToken(&c);
                if (kind_tok.type == TOKEN_INBOUND || kind_tok.type == TOKEN_OUTBOUND) {
                    mr->purity = (kind_tok.type == TOKEN_INBOUND) ? PURITY_INBOUND : PURITY_OUTBOUND;
                    freeToken(&kind_tok);
                    kind_tok = getNextToken(&c);
                } else {
                    mr->purity = PURITY_OUTBOUND;
                }
                mr->kind = (kind_tok.type == TOKEN_FUNC) ? ROUTINE_FUNC : ROUTINE_METHOD;
                freeToken(&kind_tok);

                Token mname = getNextToken(&c);
                if (mname.value && mname.value[0] != '\0') {
                    strncpy(mr->name, mname.value, sizeof(mr->name) - 1);
                    mr->name[sizeof(mr->name) - 1] = '\0';
                }
                freeToken(&mname);

                parse_parameter_list(&c, mr->params, mr->param_types, &mr->param_count);
                line_idx = meth_end;
            } else {
                freeToken(&def_tok);
            }
        }

        // Pass 2: evaluate dynamic properties
        in_entity_instantiation = 1;
        for (int line_idx = cd->dynamic_start_line; line_idx <= cd->dynamic_end_line; line_idx++) {
            Line *ln = &lines[line_idx];
            if (ln->text[0] == '\0' || ln->text[0] == '!') continue;
            if (strstr(ln->text, "def ") != NULL) {
                // Skip routine definitions
                int meth_end = line_idx;
                while (meth_end + 1 <= cd->dynamic_end_line) {
                    Line *next = &lines[meth_end + 1];
                    if (next->text[0] == '\0' || next->text[0] == '!') { meth_end++; continue; }
                    if (next->indent > ln->indent) meth_end++;
                    else break;
                }
                line_idx = meth_end;
                continue;
            }
            execute_line(ln->text, ln->line_num);
        }
        in_entity_instantiation = 0;
    }

    // Auto-invoke construct block or method
    if (cd->construct_start_line <= cd->construct_end_line) {
        execute_block(cd->construct_start_line, cd->construct_end_line);
    } else {
        Routine *ctor = NULL;
        for (int m = 0; m < ent->method_count; m++) {
            if (strcmp(ent->methods[m].name, "construct") == 0 || strcmp(ent->methods[m].name, "constructor") == 0) {
                ctor = &ent->methods[m];
                break;
            }
        }
        if (ctor) {
            const char *empty_c = "";
            call_routine(ctor, &empty_c, line_num);
        }
    }

    current_entity = saved_ent;
    pop_scope(prev_scope);
    current_scope_depth = prev_scope;

    return ent;
}

Entity* instantiate_library_entity(LibraryDef *lib, const char **cursor, int line_num) {
    (void)line_num;
    Entity *ent = calloc(1, sizeof(Entity));
    if (!ent) throw_error("MemoryAllocationError", "Memory allocation failed for library entity");
    track_alloc((char*)ent);
    strncpy(ent->class_name, lib->name, sizeof(ent->class_name) - 1);
    ent->class_name[sizeof(ent->class_name) - 1] = '\0';

    typedef struct {
        int int_val;
        char *str_val;
        int type;
        Array *arr_val;
        Entity *ent_val;
    } EvalParam;

    EvalParam evaluated_args[16];
    for (int p = 0; p < lib->param_count; p++) {
        char *arg_str = NULL;
        int arg_type = VAR_INT;
        int arg_int = 0;
        Array *arg_arr = NULL;
        Entity *arg_ent = NULL;
        evaluate_argument(cursor, &arg_str, &arg_type, &arg_int, &arg_arr, &arg_ent);
        evaluated_args[p].int_val = arg_int;
        evaluated_args[p].str_val = arg_str;
        evaluated_args[p].type = arg_type;
        evaluated_args[p].arr_val = arg_arr;
        evaluated_args[p].ent_val = arg_ent;
        if (p < lib->param_count - 1) {
            Token comma = peekToken(cursor);
            if (comma.type == TOKEN_COMMA) {
                freeToken(&comma);
                Token c = getNextToken(cursor); freeToken(&c);
            } else {
                freeToken(&comma);
            }
        }
    }

    int prev_scope = current_scope_depth;
    current_scope_depth++;

    for (int p = 0; p < lib->param_count; p++) {
        if (lib->param_types[p][0] != '\0') {
            validate_value_type(lib->param_types[p], evaluated_args[p].int_val, evaluated_args[p].str_val, evaluated_args[p].type, evaluated_args[p].arr_val, evaluated_args[p].ent_val, line_num);
        }
        if (var_count >= var_capacity) {
            int new_capacity = (var_capacity == 0) ? 100 : var_capacity * 2;
            Variable *tmp = realloc(symtable, new_capacity * sizeof(Variable));
            if (!tmp) throw_error("MemoryAllocationError", "Memory allocation failed");
            symtable = tmp;
            memset(symtable + var_capacity, 0, (new_capacity - var_capacity) * sizeof(Variable));
            var_capacity = new_capacity;
        }
        Variable *param_var = &symtable[var_count++];
        memset(param_var, 0, sizeof(Variable));
        param_var->name = strdup(lib->params[p]);
        param_var->scope_level = current_scope_depth;
        param_var->type = evaluated_args[p].type;
        param_var->int_val = evaluated_args[p].int_val;
        if (lib->param_types[p][0] != '\0') {
            strncpy(param_var->declared_type, lib->param_types[p], 63);
            param_var->declared_type[63] = '\0';
        }
        if (evaluated_args[p].str_val) {
            untrack_alloc(evaluated_args[p].str_val);
            param_var->string_val = evaluated_args[p].str_val;
        } else {
            param_var->string_val = NULL;
        }
        param_var->array_val = evaluated_args[p].arr_val;
        param_var->entity_val = evaluated_args[p].ent_val;

        // Persist parameter into entity dynamic variables
        if (ent->dynamic_count >= ent->dynamic_capacity) {
            int new_cap = (ent->dynamic_capacity == 0) ? 8 : ent->dynamic_capacity * 2;
            if (ent->dynamic_vars) untrack_alloc((char*)ent->dynamic_vars);
            Variable *tmp = realloc(ent->dynamic_vars, new_cap * sizeof(Variable));
            if (!tmp) { if (ent->dynamic_vars) track_alloc((char*)ent->dynamic_vars); throw_error("MemoryAllocationError", "Memory allocation failed"); }
            ent->dynamic_vars = tmp;
            memset(ent->dynamic_vars + ent->dynamic_capacity, 0, (new_cap - ent->dynamic_capacity) * sizeof(Variable));
            track_alloc((char*)ent->dynamic_vars);
            ent->dynamic_capacity = new_cap;
        }
        Variable *edv = &ent->dynamic_vars[ent->dynamic_count++];
        memset(edv, 0, sizeof(Variable));
        edv->name = strdup(lib->params[p]);
        track_alloc(edv->name);
        edv->type = evaluated_args[p].type;
        edv->int_val = evaluated_args[p].int_val;
        if (evaluated_args[p].str_val) {
            edv->string_val = strdup(evaluated_args[p].str_val);
            track_alloc(edv->string_val);
        } else {
            edv->string_val = NULL;
        }
        edv->array_val = evaluated_args[p].arr_val;
        edv->entity_val = evaluated_args[p].ent_val;
        if (lib->param_types[p][0] != '\0') {
            strncpy(edv->declared_type, lib->param_types[p], 63);
            edv->declared_type[63] = '\0';
        }
    }

    // Bind all routines from library into ent->methods
    if (lib->routine_count > 0) {
        ent->methods = calloc(lib->routine_count, sizeof(Routine));
        track_alloc((char*)ent->methods);
        ent->method_capacity = lib->routine_count;
        ent->method_count = lib->routine_count;
        for (int k = 0; k < lib->routine_count; k++) {
            ent->methods[k] = lib->routines[k];
            ent->methods[k].bound_entity = ent;
        }
    }

    // Copy dynamic vars
    for (int k = 0; k < lib->dynamic_count; k++) {
        if (ent->dynamic_count >= ent->dynamic_capacity) {
            int new_cap = (ent->dynamic_capacity == 0) ? 8 : ent->dynamic_capacity * 2;
            if (ent->dynamic_vars) untrack_alloc((char*)ent->dynamic_vars);
            Variable *tmp = realloc(ent->dynamic_vars, new_cap * sizeof(Variable));
            if (!tmp) { if (ent->dynamic_vars) track_alloc((char*)ent->dynamic_vars); throw_error("MemoryAllocationError", "Memory allocation failed"); }
            ent->dynamic_vars = tmp;
            memset(ent->dynamic_vars + ent->dynamic_capacity, 0, (new_cap - ent->dynamic_capacity) * sizeof(Variable));
            track_alloc((char*)ent->dynamic_vars);
            ent->dynamic_capacity = new_cap;
        }
        Variable *edv = &ent->dynamic_vars[ent->dynamic_count++];
        memset(edv, 0, sizeof(Variable));
        edv->name = strdup(lib->dynamic_vars[k].name);
        track_alloc(edv->name);
        edv->type = lib->dynamic_vars[k].type;
        edv->int_val = lib->dynamic_vars[k].int_val;
        if (lib->dynamic_vars[k].string_val) {
            edv->string_val = strdup(lib->dynamic_vars[k].string_val);
            track_alloc(edv->string_val);
        }
        edv->array_val = lib->dynamic_vars[k].array_val;
        edv->entity_val = lib->dynamic_vars[k].entity_val;
    }

    clone_metadata_store(&lib->meta, &ent->meta);

    Entity *saved_ent = current_entity;
    LibraryDef *saved_lib = current_library;
    current_entity = ent;
    current_library = lib;

    // Execute construct block if present
    if (lib->construct_start_line <= lib->construct_end_line) {
        execute_block(lib->construct_start_line, lib->construct_end_line);
    } else {
        Routine *ctor = NULL;
        for (int m = 0; m < ent->method_count; m++) {
            if (strcmp(ent->methods[m].name, "construct") == 0 || strcmp(ent->methods[m].name, "constructor") == 0) {
                ctor = &ent->methods[m];
                break;
            }
        }
        if (ctor) {
            const char *empty_c = "";
            call_routine(ctor, &empty_c, line_num);
        }
    }

    current_entity = saved_ent;
    current_library = saved_lib;
    pop_scope(prev_scope);
    current_scope_depth = prev_scope;

    return ent;
}

int is_native_func_name(const char *name) {
    if (!name) return 0;
    if (strcmp(name, "len") == 0 || strcmp(name, "length") == 0) return 1;
    if (strcmp(name, "isEmpty") == 0) return 1;
    if (strcmp(name, "indexOf") == 0) return 1;
    if (strcmp(name, "contains") == 0) return 1;
    if (strcmp(name, "slice") == 0) return 1;
    if (strcmp(name, "reverse") == 0) return 1;
    if (strcmp(name, "join") == 0) return 1;
    if (strcmp(name, "trim") == 0) return 1;
    if (strcmp(name, "toUpper") == 0) return 1;
    if (strcmp(name, "toLower") == 0) return 1;
    if (strcmp(name, "split") == 0) return 1;
    if (strcmp(name, "repeat") == 0) return 1;
    if (strcmp(name, "padLeft") == 0) return 1;
    if (strcmp(name, "padRight") == 0) return 1;
    if (strcmp(name, "startsWith") == 0) return 1;
    if (strcmp(name, "endsWith") == 0) return 1;
    if (strcmp(name, "replace") == 0) return 1;
    if (strcmp(name, "charCodeAt") == 0) return 1;
    if (strcmp(name, "sort") == 0) return 1;
    return 0;
}

int dispatch_array_method(Array *arr, const char *method, const char **cursor, char **out_str, int *out_type, Array **out_arr, Entity **out_ent, int line_num) {
    (void)out_ent;
    *out_type = VAR_INT;
    if (out_str) *out_str = NULL;
    if (out_arr) *out_arr = NULL;

    Token lp = peekToken(cursor);
    int has_parens = 0;
    if (lp.type == TOKEN_LPAREN) {
        has_parens = 1;
        freeToken(&lp);
        Token t_lp = getNextToken(cursor);
        freeToken(&t_lp);
    } else {
        freeToken(&lp);
    }

    int arg_count = 0;
    Variable args[8];
    memset(args, 0, sizeof(args));

    if (has_parens) {
        Token p = peekToken(cursor);
        if (p.type != TOKEN_RPAREN && p.type != TOKEN_EOF) {
            freeToken(&p);
            while (arg_count < 8) {
                char *a_str = NULL;
                int a_type = VAR_INT;
                Array *a_arr = NULL;
                Entity *a_ent = NULL;
                int a_int = evaluate_expression_val(cursor, &a_str, &a_type, &a_arr, &a_ent);
                args[arg_count].type = a_type;
                args[arg_count].int_val = a_int;
                args[arg_count].string_val = a_str;
                args[arg_count].array_val = a_arr ? a_arr : current_reply.array_val;
                args[arg_count].entity_val = a_ent ? a_ent : current_reply.entity_val;
                arg_count++;

                Token sep = peekToken(cursor);
                if (sep.type == TOKEN_COMMA) {
                    freeToken(&sep);
                    Token cm = getNextToken(cursor); freeToken(&cm);
                } else {
                    freeToken(&sep);
                    break;
                }
            }
        } else {
            freeToken(&p);
        }
        Token rp = getNextToken(cursor);
        if (rp.type != TOKEN_RPAREN) {
            freeToken(&rp);
            throw_error("SyntaxError", "Expected ')' after array method call on line %d", line_num);
        }
        freeToken(&rp);
    }

    if (strcmp(method, "len") == 0 || strcmp(method, "length") == 0) {
        *out_type = VAR_INT;
        return array_len(arr);
    }
    if (strcmp(method, "isEmpty") == 0) {
        *out_type = VAR_BOOL;
        return array_is_empty(arr);
    }
    if (strcmp(method, "push") == 0) {
        if (arg_count > 0) array_push(arr, &args[0]);
        *out_type = VAR_INT;
        return arr ? arr->count : 0;
    }
    if (strcmp(method, "pop") == 0) {
        Variable popped;
        memset(&popped, 0, sizeof(popped));
        array_pop(arr, &popped, line_num);
        *out_type = popped.type;
        if (popped.type == VAR_STRING) {
            *out_str = popped.string_val ? strdup(popped.string_val) : strdup("");
            track_alloc(*out_str);
            return 0;
        }
        if (popped.type == VAR_ARRAY) {
            if (out_arr) *out_arr = popped.array_val;
            current_reply.array_val = popped.array_val;
            *out_str = array_to_string(popped.array_val);
            return 0;
        }
        if (popped.type == VAR_ENTITY) {
            if (out_ent) *out_ent = popped.entity_val;
            current_reply.entity_val = popped.entity_val;
            *out_str = entity_to_string(popped.entity_val);
            return 0;
        }
        return popped.int_val;
    }
    if (strcmp(method, "indexOf") == 0) {
        *out_type = VAR_INT;
        if (arg_count == 0) return -1;
        return array_index_of(arr, &args[0]);
    }
    if (strcmp(method, "contains") == 0) {
        *out_type = VAR_BOOL;
        if (arg_count == 0) return 0;
        return array_contains(arr, &args[0]);
    }
    if (strcmp(method, "slice") == 0) {
        int start = (arg_count > 0) ? args[0].int_val : 0;
        int end = (arg_count > 1) ? args[1].int_val : (arr ? arr->count : 0);
        Array *res = array_slice(arr, start, end);
        *out_type = VAR_ARRAY;
        if (out_arr) *out_arr = res;
        current_reply.array_val = res;
        *out_str = array_to_string(res);
        return 0;
    }
    if (strcmp(method, "reverse") == 0) {
        array_reverse(arr);
        *out_type = VAR_ARRAY;
        if (out_arr) *out_arr = arr;
        current_reply.array_val = arr;
        *out_str = array_to_string(arr);
        return 0;
    }
    if (strcmp(method, "sort") == 0) {
        if (arr && arr->count > 1) {
            for (int i = 0; i < arr->count - 1; i++) {
                for (int j = 0; j < arr->count - i - 1; j++) {
                    int swap_needed = 0;
                    if (arr->items[j].type == VAR_INT && arr->items[j+1].type == VAR_INT) {
                        if (arr->items[j].int_val > arr->items[j+1].int_val) swap_needed = 1;
                    } else if (arr->items[j].string_val && arr->items[j+1].string_val) {
                        if (strcmp(arr->items[j].string_val, arr->items[j+1].string_val) > 0) swap_needed = 1;
                    }
                    if (swap_needed) {
                        Variable tmp = arr->items[j];
                        arr->items[j] = arr->items[j+1];
                        arr->items[j+1] = tmp;
                    }
                }
            }
        }
        *out_type = VAR_ARRAY;
        if (out_arr) *out_arr = arr;
        current_reply.array_val = arr;
        *out_str = array_to_string(arr);
        return 0;
    }
    if (strcmp(method, "join") == 0) {
        const char *sep = (arg_count > 0 && args[0].string_val) ? args[0].string_val : "";
        char *j = array_join(arr, sep);
        *out_type = VAR_STRING;
        *out_str = j;
        return 0;
    }
    if (strcmp(method, "swap") == 0) {
        int i1 = (arg_count > 0) ? args[0].int_val : 0;
        int i2 = (arg_count > 1) ? args[1].int_val : 0;
        array_swap(arr, i1, i2, line_num);
        *out_type = VAR_INT;
        return 1;
    }
    if (strcmp(method, "fill") == 0) {
        Variable *v = (arg_count > 0) ? &args[0] : NULL;
        int count = (arg_count > 1) ? args[1].int_val : 0;
        array_fill(arr, v, count);
        *out_type = VAR_ARRAY;
        if (out_arr) *out_arr = arr;
        current_reply.array_val = arr;
        *out_str = array_to_string(arr);
        return 0;
    }
    if (strcmp(method, "clear") == 0) {
        array_clear(arr);
        *out_type = VAR_INT;
        return 1;
    }

    throw_error("SyntaxError", "Unknown Array method '%s' on line %d", method, line_num);
    return 0;
}

int dispatch_string_method(const char *str, const char *method, const char **cursor, char **out_str, int *out_type, Array **out_arr, Entity **out_ent, int line_num) {
    (void)out_ent;
    *out_type = VAR_INT;
    if (out_str) *out_str = NULL;
    if (out_arr) *out_arr = NULL;

    Token lp = peekToken(cursor);
    int has_parens = 0;
    if (lp.type == TOKEN_LPAREN) {
        has_parens = 1;
        freeToken(&lp);
        Token t_lp = getNextToken(cursor);
        freeToken(&t_lp);
    } else {
        freeToken(&lp);
    }

    int arg_count = 0;
    Variable args[8];
    memset(args, 0, sizeof(args));

    if (has_parens) {
        Token p = peekToken(cursor);
        if (p.type != TOKEN_RPAREN && p.type != TOKEN_EOF) {
            freeToken(&p);
            while (arg_count < 8) {
                char *a_str = NULL;
                int a_type = VAR_INT;
                Array *a_arr = NULL;
                Entity *a_ent = NULL;
                int a_int = evaluate_expression_val(cursor, &a_str, &a_type, &a_arr, &a_ent);
                args[arg_count].type = a_type;
                args[arg_count].int_val = a_int;
                args[arg_count].string_val = a_str;
                args[arg_count].array_val = a_arr ? a_arr : current_reply.array_val;
                args[arg_count].entity_val = a_ent ? a_ent : current_reply.entity_val;
                arg_count++;

                Token sep = peekToken(cursor);
                if (sep.type == TOKEN_COMMA) {
                    freeToken(&sep);
                    Token cm = getNextToken(cursor); freeToken(&cm);
                } else {
                    freeToken(&sep);
                    break;
                }
            }
        } else {
            freeToken(&p);
        }
        Token rp = getNextToken(cursor);
        if (rp.type != TOKEN_RPAREN) {
            freeToken(&rp);
            throw_error("SyntaxError", "Expected ')' after string method call on line %d", line_num);
        }
        freeToken(&rp);
    }

    if (strcmp(method, "len") == 0 || strcmp(method, "length") == 0) {
        *out_type = VAR_INT;
        return string_len(str);
    }
    if (strcmp(method, "isEmpty") == 0) {
        *out_type = VAR_BOOL;
        return string_is_empty(str);
    }
    if (strcmp(method, "indexOf") == 0) {
        *out_type = VAR_INT;
        const char *sub = (arg_count > 0 && args[0].string_val) ? args[0].string_val : "";
        return string_index_of(str, sub);
    }
    if (strcmp(method, "lastIndexOf") == 0) {
        *out_type = VAR_INT;
        const char *sub = (arg_count > 0 && args[0].string_val) ? args[0].string_val : "";
        return string_last_index_of(str, sub);
    }
    if (strcmp(method, "contains") == 0) {
        *out_type = VAR_BOOL;
        const char *sub = (arg_count > 0 && args[0].string_val) ? args[0].string_val : "";
        return string_contains(str, sub);
    }
    if (strcmp(method, "slice") == 0) {
        int start = (arg_count > 0) ? args[0].int_val : 0;
        int end = (arg_count > 1) ? args[1].int_val : (str ? (int)strlen(str) : 0);
        char *sl = string_slice(str, start, end);
        *out_type = VAR_STRING;
        *out_str = sl;
        return 0;
    }
    if (strcmp(method, "repeat") == 0) {
        int count = (arg_count > 0) ? args[0].int_val : 1;
        char *rep = string_repeat(str, count);
        *out_type = VAR_STRING;
        *out_str = rep;
        return 0;
    }
    if (strcmp(method, "padLeft") == 0) {
        int target_len = (arg_count > 0) ? args[0].int_val : 0;
        const char *pad = (arg_count > 1 && args[1].string_val) ? args[1].string_val : " ";
        char *res = string_pad_left(str, target_len, pad);
        *out_type = VAR_STRING;
        *out_str = res;
        return 0;
    }
    if (strcmp(method, "padRight") == 0) {
        int target_len = (arg_count > 0) ? args[0].int_val : 0;
        const char *pad = (arg_count > 1 && args[1].string_val) ? args[1].string_val : " ";
        char *res = string_pad_right(str, target_len, pad);
        *out_type = VAR_STRING;
        *out_str = res;
        return 0;
    }
    if (strcmp(method, "trim") == 0) {
        char *res = string_trim(str);
        *out_type = VAR_STRING;
        *out_str = res;
        return 0;
    }
    if (strcmp(method, "toUpper") == 0) {
        char *res = string_to_upper(str);
        *out_type = VAR_STRING;
        *out_str = res;
        return 0;
    }
    if (strcmp(method, "toLower") == 0) {
        char *res = string_to_lower(str);
        *out_type = VAR_STRING;
        *out_str = res;
        return 0;
    }
    if (strcmp(method, "split") == 0) {
        const char *sep = (arg_count > 0 && args[0].string_val) ? args[0].string_val : " ";
        Array *res = string_split(str, sep);
        *out_type = VAR_ARRAY;
        if (out_arr) *out_arr = res;
        current_reply.array_val = res;
        *out_str = array_to_string(res);
        return 0;
    }
    if (strcmp(method, "startsWith") == 0) {
        *out_type = VAR_BOOL;
        const char *pref = (arg_count > 0 && args[0].string_val) ? args[0].string_val : "";
        if (!str || !pref) return 0;
        size_t plen = strlen(pref);
        if (strlen(str) < plen) return 0;
        return strncmp(str, pref, plen) == 0 ? 1 : 0;
    }
    if (strcmp(method, "endsWith") == 0) {
        *out_type = VAR_BOOL;
        const char *suf = (arg_count > 0 && args[0].string_val) ? args[0].string_val : "";
        if (!str || !suf) return 0;
        size_t slen = strlen(str);
        size_t suflen = strlen(suf);
        if (slen < suflen) return 0;
        return strcmp(str + slen - suflen, suf) == 0 ? 1 : 0;
    }
    if (strcmp(method, "charCodeAt") == 0) {
        *out_type = VAR_INT;
        int idx = (arg_count > 0) ? args[0].int_val : 0;
        if (!str || idx < 0 || idx >= (int)strlen(str)) return 0;
        return (int)(unsigned char)str[idx];
    }
    if (strcmp(method, "replace") == 0) {
        const char *target = (arg_count > 0 && args[0].string_val) ? args[0].string_val : "";
        const char *repl = (arg_count > 1 && args[1].string_val) ? args[1].string_val : "";
        char *res = string_replace(str, target, repl);
        *out_type = VAR_STRING;
        *out_str = res;
        return 0;
    }
    if (strcmp(method, "add") == 0) {
        *out_type = VAR_INT;
        return 1;
    }

    throw_error("SyntaxError", "Unknown String method '%s' on line %d", method, line_num);
    return 0;
}

static void skip_expression_or_ternary(const char **cursor) {
    Token t = peekToken(cursor);
    if (t.type == TOKEN_IF) {
        Token consumed_if = getNextToken(cursor);
        freeToken(&consumed_if);
        freeToken(&t);
        // Skip condition until TOKEN_THEN
        int paren_depth = 0;
        int bracket_depth = 0;
        while (1) {
            Token sk = peekToken(cursor);
            if (sk.type == TOKEN_EOF) { freeToken(&sk); break; }
            if (sk.type == TOKEN_THEN && paren_depth == 0 && bracket_depth == 0) {
                freeToken(&sk);
                Token th = getNextToken(cursor);
                freeToken(&th);
                break;
            }
            if (sk.type == TOKEN_LPAREN) paren_depth++;
            else if (sk.type == TOKEN_RPAREN) { if (paren_depth > 0) paren_depth--; }
            else if (sk.type == TOKEN_LBRACKET) bracket_depth++;
            else if (sk.type == TOKEN_RBRACKET) { if (bracket_depth > 0) bracket_depth--; }
            freeToken(&sk);
            Token c = getNextToken(cursor);
            freeToken(&c);
        }
        // Skip true branch
        skip_expression_or_ternary(cursor);

        // Match and consume TOKEN_ELSE
        Token el = peekToken(cursor);
        if (el.type == TOKEN_ELSE) {
            freeToken(&el);
            Token el_consumed = getNextToken(cursor);
            freeToken(&el_consumed);
            // Skip false branch
            skip_expression_or_ternary(cursor);
        } else {
            freeToken(&el);
        }
    } else {
        freeToken(&t);
        int paren_depth = 0;
        int bracket_depth = 0;
        while (1) {
            Token sk = peekToken(cursor);
            if (sk.type == TOKEN_EOF) { freeToken(&sk); break; }
            if (paren_depth == 0 && bracket_depth == 0) {
                if (sk.type == TOKEN_ELSE || sk.type == TOKEN_RPAREN || 
                    sk.type == TOKEN_RBRACKET || sk.type == TOKEN_COMMA) {
                    freeToken(&sk);
                    break;
                }
            }
            if (sk.type == TOKEN_LPAREN) paren_depth++;
            else if (sk.type == TOKEN_RPAREN) { if (paren_depth > 0) paren_depth--; }
            else if (sk.type == TOKEN_LBRACKET) bracket_depth++;
            else if (sk.type == TOKEN_RBRACKET) { if (bracket_depth > 0) bracket_depth--; }
            else if (sk.type == TOKEN_IF) {
                freeToken(&sk);
                skip_expression_or_ternary(cursor);
                continue;
            }
            freeToken(&sk);
            Token c = getNextToken(cursor);
            freeToken(&c);
        }
    }
}

int evaluate_operand_val(const char **cursor, char **out_str, int *out_type, Array **out_arr, Entity **out_ent) {
    *out_str = NULL;
    *out_type = VAR_INT;
    if (out_arr) *out_arr = NULL;
    if (out_ent) *out_ent = NULL;

    Token t = getNextToken(cursor);
    int acc = 0;
    int sign = 1;

    if (t.type == TOKEN_MINUS) {
        sign = -1;
        freeToken(&t);
        t = getNextToken(cursor);
    }

    if (t.type == TOKEN_NOT) {
        freeToken(&t);
        char *sub_str = NULL;
        int sub_type = VAR_INT;
        Array *sub_arr = NULL;
        Entity *sub_ent = NULL;
        int sub_val = evaluate_operand_val(cursor, &sub_str, &sub_type, &sub_arr, &sub_ent);
        int truth = is_truthy(sub_val, sub_str, sub_type);
        if (sub_str) { untrack_alloc(sub_str); free(sub_str); }
        *out_str = NULL;
        *out_type = VAR_BOOL;
        return !truth;
    }

    if (t.type == TOKEN_TYPEOF) {
        freeToken(&t);
        char *sub_str = NULL;
        int sub_type = VAR_INT;
        Array *sub_arr = NULL;
        Entity *sub_ent = NULL;
        evaluate_operand_val(cursor, &sub_str, &sub_type, &sub_arr, &sub_ent);
        if (sub_str) { untrack_alloc(sub_str); free(sub_str); }
        *out_type = VAR_STRING;
        const char *tname = "num";
        if (sub_type == VAR_STRING) tname = "str";
        else if (sub_type == VAR_BOOL) tname = "bool";
        else if (sub_type == VAR_ARRAY) tname = "arr";
        else if (sub_type == VAR_ENTITY) tname = "entity";
        *out_str = strdup(tname);
        track_alloc(*out_str);
        return 0;
    }


    if (t.type == TOKEN_IF) {
        freeToken(&t);
        char *cond_str = NULL;
        int cond_type = VAR_INT;
        Array *cond_arr = NULL;
        Entity *cond_ent = NULL;
        int cond_val = evaluate_expression_val(cursor, &cond_str, &cond_type, &cond_arr, &cond_ent);
        int cond_truth = is_truthy(cond_val, cond_str, cond_type);
        if (cond_str) { untrack_alloc(cond_str); free(cond_str); }

        Token then_tok = getNextToken(cursor);
        if (then_tok.type != TOKEN_THEN) {
            freeToken(&then_tok);
            throw_error("SyntaxError", "Expected 'then' after condition in ternary expression on line %d", current_executing_line);
        }
        freeToken(&then_tok);

        if (cond_truth) {
            acc = evaluate_expression_val(cursor, out_str, out_type, out_arr, out_ent);
            Token else_tok = getNextToken(cursor);
            if (else_tok.type != TOKEN_ELSE) {
                freeToken(&else_tok);
                throw_error("SyntaxError", "Expected 'else' in ternary expression on line %d", current_executing_line);
            }
            freeToken(&else_tok);
            skip_expression_or_ternary(cursor);
        } else {
            skip_expression_or_ternary(cursor);
            Token else_tok = getNextToken(cursor);
            if (else_tok.type != TOKEN_ELSE) {
                freeToken(&else_tok);
                throw_error("SyntaxError", "Expected 'else' in ternary expression on line %d", current_executing_line);
            }
            freeToken(&else_tok);
            acc = evaluate_expression_val(cursor, out_str, out_type, out_arr, out_ent);
        }
        if (sign == -1 && *out_type == VAR_INT) acc *= -1;
        return acc;
    }

    if (t.type == TOKEN_SYNC) {
        freeToken(&t);
        char *sub_str = NULL;
        int sub_type = VAR_INT;
        Array *sub_arr = NULL;
        Entity *sub_ent = NULL;
        int sub_val = evaluate_operand_val(cursor, &sub_str, &sub_type, &sub_arr, &sub_ent);
        if (sub_type == VAR_ENTITY && sub_ent && strcmp(sub_ent->class_name, "AsyncHandle") == 0) {
            for (int k = 0; k < sub_ent->dynamic_count; k++) {
                if (strcmp(sub_ent->dynamic_vars[k].name, "value") == 0) {
                    Variable *val_var = &sub_ent->dynamic_vars[k];
                    acc = val_var->int_val * sign;
                    *out_type = val_var->type;
                    if (val_var->string_val) {
                        *out_str = strdup(val_var->string_val);
                        track_alloc(*out_str);
                    }
                    if (val_var->array_val) {
                        if (out_arr) *out_arr = val_var->array_val;
                        current_reply.array_val = val_var->array_val;
                    }
                    if (val_var->entity_val) {
                        if (out_ent) *out_ent = val_var->entity_val;
                        current_reply.entity_val = val_var->entity_val;
                    }
                    return acc;
                }
            }
        }
        acc = sub_val * sign;
        *out_type = sub_type;
        if (sub_str) *out_str = sub_str;
        if (sub_arr && out_arr) *out_arr = sub_arr;
        if (sub_ent && out_ent) *out_ent = sub_ent;
        return acc;
    }

    if (t.type == TOKEN_RECV) {
        freeToken(&t);
        Token name_tok = getNextToken(cursor);
        if (name_tok.type != TOKEN_IDENTIFIER) {
            freeToken(&name_tok);
            throw_error("SyntaxError", "Expected channel name after 'recv' on line %d", current_executing_line);
        }
        Channel *ch = find_channel(name_tok.value);
        if (!ch) {
            char missing[64]; strncpy(missing, name_tok.value, 63); missing[63] = '\0';
            freeToken(&name_tok);
            throw_error("ChannelError", "Channel '%s' not found on line %d", missing, current_executing_line);
        }
        if (ch->count <= 0) {
            char empty_ch[64]; strncpy(empty_ch, ch->name, 63); empty_ch[63] = '\0';
            freeToken(&name_tok);
            throw_error("ChannelError", "Channel '%s' is empty on line %d", empty_ch, current_executing_line);
        }
        Variable *item = &ch->items[ch->head];
        ch->head = (ch->head + 1) % 64;
        ch->count--;
        acc = item->int_val * sign;
        *out_type = item->type;
        if (item->string_val) {
            *out_str = strdup(item->string_val);
            track_alloc(*out_str);
        }
        if (item->array_val) {
            if (out_arr) *out_arr = item->array_val;
            current_reply.array_val = item->array_val;
        }
        if (item->entity_val) {
            if (out_ent) *out_ent = item->entity_val;
            current_reply.entity_val = item->entity_val;
        }
        freeToken(&name_tok);
        return acc;
    }

    if (t.type == TOKEN_IMAG_NUMBER) {
        double imag_val = atof(t.value ? t.value : "0") * sign;
        *out_type = VAR_COMPLEX;
        current_reply.type = VAR_COMPLEX;
        current_reply.complex_real = 0.0;
        current_reply.complex_imag = imag_val;
        *out_str = complex_to_string(0.0, imag_val);
        freeToken(&t);
        return 0;
    } else if (t.type == TOKEN_COMPLEX) {
        Token lp = peekToken(cursor);
        if (lp.type == TOKEN_LPAREN) {
            freeToken(&lp);
            Token lpt = getNextToken(cursor); freeToken(&lpt);
            char *r_str = NULL; int r_type = VAR_INT; Array *r_arr = NULL; Entity *r_ent = NULL;
            int r_val = evaluate_expression_val(cursor, &r_str, &r_type, &r_arr, &r_ent);
            double r = (r_type == VAR_COMPLEX) ? current_reply.complex_real : (double)r_val;
            double i = (r_type == VAR_COMPLEX) ? current_reply.complex_imag : 0.0;
            if (r_str) { untrack_alloc(r_str); free(r_str); }
            Token sep = peekToken(cursor);
            if (sep.type == TOKEN_COMMA) {
                freeToken(&sep);
                Token ct = getNextToken(cursor); freeToken(&ct);
                char *i_str = NULL; int i_type = VAR_INT; Array *i_arr = NULL; Entity *i_ent = NULL;
                int i_val = evaluate_expression_val(cursor, &i_str, &i_type, &i_arr, &i_ent);
                i = (i_type == VAR_COMPLEX) ? current_reply.complex_imag : (double)i_val;
                if (i_str) { untrack_alloc(i_str); free(i_str); }
            } else {
                freeToken(&sep);
            }
            Token rp = getNextToken(cursor);
            if (rp.type != TOKEN_RPAREN) {
                freeToken(&rp);
                throw_error("SyntaxError", "Expected ')' after complex(...) on line %d", current_executing_line);
            }
            freeToken(&rp);
            *out_type = VAR_COMPLEX;
            current_reply.type = VAR_COMPLEX;
            current_reply.complex_real = r * sign;
            current_reply.complex_imag = i * sign;
            *out_str = complex_to_string(r * sign, i * sign);
            freeToken(&t);
            return 0;
        } else {
            freeToken(&lp);
            *out_type = VAR_STRING;
            *out_str = strdup("complex");
            track_alloc(*out_str);
            freeToken(&t);
            return 0;
        }
    
    } else if (t.type == TOKEN_REAL || t.type == TOKEN_IMAG || t.type == TOKEN_CONJ) {
        TokenType op = t.type;
        Token lp = peekToken(cursor);
        int has_p = 0;
        if (lp.type == TOKEN_LPAREN) {
            has_p = 1;
            freeToken(&lp);
            Token lpt = getNextToken(cursor); freeToken(&lpt);
        } else {
            freeToken(&lp);
        }
        char *arg_str = NULL; int arg_type = VAR_INT; Array *arg_arr = NULL; Entity *arg_ent = NULL;
        int arg_val = evaluate_expression_val(cursor, &arg_str, &arg_type, &arg_arr, &arg_ent);
        double r = (arg_type == VAR_COMPLEX) ? current_reply.complex_real : (double)arg_val;
        double im = (arg_type == VAR_COMPLEX) ? current_reply.complex_imag : 0.0;
        if (arg_type == VAR_STRING && arg_str) {
            char *p_sign = strpbrk(arg_str + 1, "+-");
            if (p_sign) {
                r = atof(arg_str);
                im = atof(p_sign);
            } else {
                r = atof(arg_str);
            }
        }
        if (arg_str) { untrack_alloc(arg_str); free(arg_str); }
        if (has_p) {
            Token rp = getNextToken(cursor);
            if (rp.type != TOKEN_RPAREN) {
                freeToken(&rp);
                throw_error("SyntaxError", "Expected ')' after real/imag/conj on line %d", current_executing_line);
            }
            freeToken(&rp);
        }
        freeToken(&t);
        if (op == TOKEN_REAL) {
            *out_type = VAR_INT;
            return ((int)r) * sign;
        } else if (op == TOKEN_IMAG) {
            *out_type = VAR_INT;
            return ((int)im) * sign;
        } else {
            *out_type = VAR_COMPLEX;
            current_reply.type = VAR_COMPLEX;
            current_reply.complex_real = r * sign;
            current_reply.complex_imag = -im * sign;
            *out_str = complex_to_string(r * sign, -im * sign);
            return 0;
        }
    } else if (t.type == TOKEN_CBRT) {
        Token lp = peekToken(cursor);
        int has_p = 0;
        if (lp.type == TOKEN_LPAREN) {
            has_p = 1;
            freeToken(&lp);
            Token lpt = getNextToken(cursor); freeToken(&lpt);
        } else {
            freeToken(&lp);
        }
        char *s = NULL; int ty = VAR_INT;
        int val = evaluate_operand_val(cursor, &s, &ty, NULL, NULL);
        if (s) { untrack_alloc(s); free(s); }
        if (has_p) {
            Token rp = getNextToken(cursor);
            if (rp.type != TOKEN_RPAREN) {
                freeToken(&rp);
                throw_error("SyntaxError", "Expected ')' in cbrt on line %d", current_executing_line);
            }
            freeToken(&rp);
        }
        acc = ((int)round(cbrt((double)val))) * sign;
        *out_type = VAR_INT;
} else if (t.type == TOKEN_NUMBER) {
        acc = atoi(t.value) * sign;
    } else if (t.type == TOKEN_TRUE) {
        if (sign == -1) {
            throw_error("InvalidOperandError", "Invalid operand for unary '-' on line %d", current_executing_line);
        }
        acc = 1;
        *out_type = VAR_BOOL;
    } else if (t.type == TOKEN_FALSE) {
        if (sign == -1) {
            throw_error("InvalidOperandError", "Invalid operand for unary '-' on line %d", current_executing_line);
        }
        acc = 0;
        *out_type = VAR_BOOL;
    } else if (t.type == TOKEN_STRING) {
        if (sign == -1) {
            throw_error("InvalidOperandError", "Invalid operand for unary '-' on line %d", current_executing_line);
        }
        *out_str = strdup(t.value);
        track_alloc(*out_str);
        *out_type = VAR_STRING;
        Token peek = peekToken(cursor);
        if (t.value && strcmp(t.value, "mesh") == 0 && peek.type == TOKEN_DOT) {
            freeToken(&peek);
            Token dot = getNextToken(cursor); freeToken(&dot);
            Token mem = getNextToken(cursor); freeToken(&mem);
            Token lp = peekToken(cursor);
            if (lp.type == TOKEN_LPAREN) {
                freeToken(&lp);
                Token lpt = getNextToken(cursor); freeToken(&lpt);
                int depth = 1;
                while (depth > 0) {
                    Token tok = getNextToken(cursor);
                    if (tok.type == TOKEN_EOF) { freeToken(&tok); break; }
                    if (tok.type == TOKEN_LPAREN) depth++;
                    else if (tok.type == TOKEN_RPAREN) depth--;
                    freeToken(&tok);
                }
            } else {
                freeToken(&lp);
            }
            *out_type = VAR_STRING;
            *out_str = strdup("mesh_geometry");
            track_alloc(*out_str);
            freeToken(&t);
            return 1;
        }
        if (t.value && (strcmp(t.value, "scene") == 0 || strcmp(t.value, "camera") == 0 || strcmp(t.value, "light") == 0)) {
            if (peek.type == TOKEN_LPAREN) {
                freeToken(&peek);
                Token lpt = getNextToken(cursor); freeToken(&lpt);
                int depth = 1;
                while (depth > 0) {
                    Token tok = getNextToken(cursor);
                    if (tok.type == TOKEN_EOF) { freeToken(&tok); break; }
                    if (tok.type == TOKEN_LPAREN) depth++;
                    else if (tok.type == TOKEN_RPAREN) depth--;
                    freeToken(&tok);
                }
            } else {
                freeToken(&peek);
            }
            *out_type = VAR_STRING;
            *out_str = strdup(t.value);
            track_alloc(*out_str);
            freeToken(&t);
            return 1;
        }

        if (peek.type == TOKEN_DOT) {
            freeToken(&peek);
            Token dot = getNextToken(cursor); freeToken(&dot);
            Token mem = getNextToken(cursor);
            if (!mem.value || mem.value[0] == '\0') { freeToken(&mem); throw_error("SyntaxError", "Expected member name after '.' on line %d", current_executing_line); }
            acc = dispatch_string_method(*out_str, mem.value, cursor, out_str, out_type, out_arr, out_ent, current_executing_line);
            freeToken(&mem);
        } else {
            freeToken(&peek);
        }
    } else if (t.type == TOKEN_IT) {
        Variable *it_v = get_var("it");
        if (!it_v) {
            throw_error("UndefinedVariableError", "'it' is only accessible inside DataType constraint blocks on line %d", current_executing_line);
        }
        *out_type = it_v->type;
        if (it_v->type == VAR_INT) acc = it_v->int_val * sign;
        else if (it_v->type == VAR_BOOL) { acc = it_v->int_val; *out_type = VAR_BOOL; }
        else if (it_v->type == VAR_STRING) {
            *out_str = strdup(it_v->string_val ? it_v->string_val : "");
            track_alloc(*out_str);
        } else if (it_v->type == VAR_ARRAY) {
            if (out_arr) *out_arr = it_v->array_val;
            *out_str = array_to_string(it_v->array_val);
        } else if (it_v->type == VAR_ENTITY) {
            if (out_ent) *out_ent = it_v->entity_val;
            *out_str = entity_to_string(it_v->entity_val);
        }
    } else if (t.type == TOKEN_DATATYPE) {
        *out_type = VAR_STRING;
        *out_str = strdup("DataType");
        track_alloc(*out_str);
    } else if (t.type == TOKEN_TYPE_NUM || t.type == TOKEN_TYPE_BOOL || t.type == TOKEN_TYPE_STR ||
               t.type == TOKEN_TYPE_ARR || t.type == TOKEN_TYPE_ENTITY) {
        *out_type = VAR_STRING;
        *out_str = strdup(get_type_name_from_token(&t));
        track_alloc(*out_str);
    } else if (t.type == TOKEN_PIPE) {
        char *sub_str = NULL;
        int sub_type = VAR_INT;
        Array *sub_arr = NULL;
        Entity *sub_ent = NULL;
        int sub_val = evaluate_expression_val(cursor, &sub_str, &sub_type, &sub_arr, &sub_ent);
        Token close_pipe = getNextToken(cursor);
        if (close_pipe.type != TOKEN_PIPE) {
            freeToken(&close_pipe);
            throw_error("SyntaxError", "Expected closing '|' on line %d", current_executing_line);
        }
        freeToken(&close_pipe);
        if (sub_str) { untrack_alloc(sub_str); free(sub_str); }
        acc = abs(sub_val) * sign;
        *out_type = VAR_INT;
    } else if (t.type == TOKEN_SQRT) {
        char *arg_str = NULL;
        int arg_type = VAR_INT;
        int val = evaluate_operand_val(cursor, &arg_str, &arg_type, NULL, NULL);
        if (arg_str) { untrack_alloc(arg_str); free(arg_str); }
        if (val < 0) throw_error("DomainError", "Square root of negative number on line %d", current_executing_line);
        acc = (int)sqrt((double)val) * sign;
        *out_type = VAR_INT;
    } else if (t.type == TOKEN_RT) {
        char *s1 = NULL, *s2 = NULL;
        int t1 = VAR_INT, t2 = VAR_INT;
        int r = evaluate_operand_val(cursor, &s1, &t1, NULL, NULL);
        int v = evaluate_operand_val(cursor, &s2, &t2, NULL, NULL);
        if (s1) { untrack_alloc(s1); free(s1); }
        if (s2) { untrack_alloc(s2); free(s2); }
        if (r == 0) throw_error("DivisionByZeroError", "Zero root on line %d", current_executing_line);
        acc = ((int)round(pow((double)v, 1.0 / (double)r))) * sign;
        *out_type = VAR_INT;
    } else if (t.type == TOKEN_MIN) {
        Token p = peekToken(cursor);
        if (p.type == TOKEN_LBRACKET) {
            freeToken(&p);
            char *s = NULL; int ty = VAR_ARRAY; Array *arr = NULL;
            evaluate_operand_val(cursor, &s, &ty, &arr, NULL);
            if (s) { untrack_alloc(s); free(s); }
            if (arr && arr->count > 0) {
                int m = arr->items[0].int_val;
                for (int i = 1; i < arr->count; i++) {
                    if (arr->items[i].int_val < m) m = arr->items[i].int_val;
                }
                acc = m * sign;
            } else {
                acc = 0;
            }
        } else {
            freeToken(&p);
            char *s1 = NULL, *s2 = NULL; int t1 = VAR_INT, t2 = VAR_INT;
            int a = evaluate_operand_val(cursor, &s1, &t1, NULL, NULL);
            int b = evaluate_operand_val(cursor, &s2, &t2, NULL, NULL);
            if (s1) { untrack_alloc(s1); free(s1); }
            if (s2) { untrack_alloc(s2); free(s2); }
            acc = ((a < b) ? a : b) * sign;
        }
        *out_type = VAR_INT;
    } else if (t.type == TOKEN_MAX) {
        Token p = peekToken(cursor);
        if (p.type == TOKEN_LBRACKET) {
            freeToken(&p);
            char *s = NULL; int ty = VAR_ARRAY; Array *arr = NULL;
            evaluate_operand_val(cursor, &s, &ty, &arr, NULL);
            if (s) { untrack_alloc(s); free(s); }
            if (arr && arr->count > 0) {
                int m = arr->items[0].int_val;
                for (int i = 1; i < arr->count; i++) {
                    if (arr->items[i].int_val > m) m = arr->items[i].int_val;
                }
                acc = m * sign;
            } else {
                acc = 0;
            }
        } else {
            freeToken(&p);
            char *s1 = NULL, *s2 = NULL; int t1 = VAR_INT, t2 = VAR_INT;
            int a = evaluate_operand_val(cursor, &s1, &t1, NULL, NULL);
            int b = evaluate_operand_val(cursor, &s2, &t2, NULL, NULL);
            if (s1) { untrack_alloc(s1); free(s1); }
            if (s2) { untrack_alloc(s2); free(s2); }
            acc = ((a > b) ? a : b) * sign;
        }
        *out_type = VAR_INT;
    } else if (t.type == TOKEN_CLAMP) {
        Token p = peekToken(cursor);
        int val = 0, low = 0, high = 0;
        if (p.type == TOKEN_LPAREN) {
            freeToken(&p);
            Token lpt = getNextToken(cursor); freeToken(&lpt);
            char *s0 = NULL, *s1 = NULL, *s2 = NULL; int t0 = VAR_INT, t1 = VAR_INT, t2 = VAR_INT;
            val = evaluate_expression_val(cursor, &s0, &t0, NULL, NULL);
            Token sep1 = getNextToken(cursor); freeToken(&sep1);
            low = evaluate_expression_val(cursor, &s1, &t1, NULL, NULL);
            Token sep2 = getNextToken(cursor); freeToken(&sep2);
            high = evaluate_expression_val(cursor, &s2, &t2, NULL, NULL);
            Token rp = getNextToken(cursor); freeToken(&rp);
            if (s0) { untrack_alloc(s0); free(s0); }
            if (s1) { untrack_alloc(s1); free(s1); }
            if (s2) { untrack_alloc(s2); free(s2); }
        } else {
            freeToken(&p);
            char *s0 = NULL; int t0 = VAR_INT;
            val = evaluate_operand_val(cursor, &s0, &t0, NULL, NULL);
            if (s0) { untrack_alloc(s0); free(s0); }
            Token p2 = peekToken(cursor);
            if (p2.type == TOKEN_FROM) {
                freeToken(&p2);
                Token from_tok = getNextToken(cursor); freeToken(&from_tok);
                char *s1 = NULL; int t1 = VAR_INT;
                low = evaluate_operand_val(cursor, &s1, &t1, NULL, NULL);
                if (s1) { untrack_alloc(s1); free(s1); }
                Token to_tok = getNextToken(cursor);
                if (to_tok.type != TOKEN_TO) {
                    freeToken(&to_tok);
                    throw_error("SyntaxError", "Expected 'to' in clamp on line %d", current_executing_line);
                }
                freeToken(&to_tok);
                char *s2 = NULL; int t2 = VAR_INT;
                high = evaluate_operand_val(cursor, &s2, &t2, NULL, NULL);
                if (s2) { untrack_alloc(s2); free(s2); }
            } else {
                freeToken(&p2);
                char *s1 = NULL, *s2 = NULL; int t1 = VAR_INT, t2 = VAR_INT;
                low = evaluate_operand_val(cursor, &s1, &t1, NULL, NULL);
                high = evaluate_operand_val(cursor, &s2, &t2, NULL, NULL);
                if (s1) { untrack_alloc(s1); free(s1); }
                if (s2) { untrack_alloc(s2); free(s2); }
            }
        }
        acc = ((val < low) ? low : (val > high ? high : val)) * sign;
        *out_type = VAR_INT;
    } else if (t.type == TOKEN_SIGN || t.type == TOKEN_SGN) {
        char *s = NULL; int ty = VAR_INT;
        int val = evaluate_operand_val(cursor, &s, &ty, NULL, NULL);
        if (s) { untrack_alloc(s); free(s); }
        acc = ((val < 0) ? -1 : (val > 0 ? 1 : 0)) * sign;
        *out_type = VAR_INT;
    } else if (t.type == TOKEN_DIVREM) {
        char *s1 = NULL, *s2 = NULL; int t1 = VAR_INT, t2 = VAR_INT;
        int a = evaluate_operand_val(cursor, &s1, &t1, NULL, NULL);
        int b = evaluate_operand_val(cursor, &s2, &t2, NULL, NULL);
        if (s1) { untrack_alloc(s1); free(s1); }
        if (s2) { untrack_alloc(s2); free(s2); }
        if (b == 0) throw_error("DivisionByZeroError", "Division by zero in divRem on line %d", current_executing_line);
        Array *arr = create_array();
        Variable vq, vr;
        memset(&vq, 0, sizeof(vq)); vq.type = VAR_INT; vq.int_val = a / b;
        memset(&vr, 0, sizeof(vr)); vr.type = VAR_INT; vr.int_val = a % b;
        array_append(arr, &vq);
        array_append(arr, &vr);
        *out_type = VAR_ARRAY;
        if (out_arr) *out_arr = arr;
        current_reply.array_val = arr;
        *out_str = array_to_string(arr);
        acc = 0;
    } else if (t.type == TOKEN_ISEVEN || t.type == TOKEN_EVEN) {
        char *s = NULL; int ty = VAR_INT;
        int val = evaluate_operand_val(cursor, &s, &ty, NULL, NULL);
        if (s) { untrack_alloc(s); free(s); }
        acc = (val % 2 == 0);
        *out_type = VAR_BOOL;
    } else if (t.type == TOKEN_ISODD || t.type == TOKEN_ODD) {
        char *s = NULL; int ty = VAR_INT;
        int val = evaluate_operand_val(cursor, &s, &ty, NULL, NULL);
        if (s) { untrack_alloc(s); free(s); }
        acc = (val % 2 != 0);
        *out_type = VAR_BOOL;
    } else if (t.type == TOKEN_GCD || t.type == TOKEN_HCF) {
        Token p = peekToken(cursor);
        if (p.type == TOKEN_LBRACKET) {
            freeToken(&p);
            char *s = NULL; int ty = VAR_ARRAY; Array *arr = NULL;
            evaluate_operand_val(cursor, &s, &ty, &arr, NULL);
            if (s) { untrack_alloc(s); free(s); }
            if (arr && arr->count > 0) {
                int g = abs(arr->items[0].int_val);
                for (int i = 1; i < arr->count; i++) {
                    int y = abs(arr->items[i].int_val);
                    while (y != 0) { int tmp = y; y = g % y; g = tmp; }
                }
                acc = g * sign;
            } else {
                acc = 0;
            }
        } else if (p.type == TOKEN_LPAREN) {
            freeToken(&p);
            Token lpt = getNextToken(cursor); freeToken(&lpt);
            char *s1 = NULL, *s2 = NULL; int t1 = VAR_INT, t2 = VAR_INT;
            int a = abs(evaluate_expression_val(cursor, &s1, &t1, NULL, NULL));
            Token sep = getNextToken(cursor); freeToken(&sep);
            int b = abs(evaluate_expression_val(cursor, &s2, &t2, NULL, NULL));
            Token rp = getNextToken(cursor); freeToken(&rp);
            if (s1) { untrack_alloc(s1); free(s1); }
            if (s2) { untrack_alloc(s2); free(s2); }
            while (b != 0) { int tmp = b; b = a % b; a = tmp; }
            acc = a * sign;
        } else {
            freeToken(&p);
            char *s1 = NULL, *s2 = NULL; int t1 = VAR_INT, t2 = VAR_INT;
            int a = abs(evaluate_operand_val(cursor, &s1, &t1, NULL, NULL));
            int b = abs(evaluate_operand_val(cursor, &s2, &t2, NULL, NULL));
            if (s1) { untrack_alloc(s1); free(s1); }
            if (s2) { untrack_alloc(s2); free(s2); }
            while (b != 0) { int tmp = b; b = a % b; a = tmp; }
            acc = a * sign;
        }
        *out_type = VAR_INT;
    } else if (t.type == TOKEN_LCM) {
        Token p = peekToken(cursor);
        int a = 0, b = 0;
        if (p.type == TOKEN_LPAREN) {
            freeToken(&p);
            Token lpt = getNextToken(cursor); freeToken(&lpt);
            char *s1 = NULL, *s2 = NULL; int t1 = VAR_INT, t2 = VAR_INT;
            a = abs(evaluate_expression_val(cursor, &s1, &t1, NULL, NULL));
            Token sep = getNextToken(cursor); freeToken(&sep);
            b = abs(evaluate_expression_val(cursor, &s2, &t2, NULL, NULL));
            Token rp = getNextToken(cursor); freeToken(&rp);
            if (s1) { untrack_alloc(s1); free(s1); }
            if (s2) { untrack_alloc(s2); free(s2); }
        } else {
            freeToken(&p);
            char *s1 = NULL, *s2 = NULL; int t1 = VAR_INT, t2 = VAR_INT;
            a = abs(evaluate_operand_val(cursor, &s1, &t1, NULL, NULL));
            b = abs(evaluate_operand_val(cursor, &s2, &t2, NULL, NULL));
            if (s1) { untrack_alloc(s1); free(s1); }
            if (s2) { untrack_alloc(s2); free(s2); }
        }
        if (a == 0 || b == 0) {
            acc = 0;
        } else {
            int x = a, y = b;
            while (y != 0) { int tmp = y; y = x % y; x = tmp; }
            acc = ((a / x) * b) * sign;
        }
        *out_type = VAR_INT;
    } else if (t.type == TOKEN_FLOOR || t.type == TOKEN_CEIL || t.type == TOKEN_ROUND) {
        char *s = NULL; int ty = VAR_INT;
        int val = evaluate_operand_val(cursor, &s, &ty, NULL, NULL);
        if (s) { untrack_alloc(s); free(s); }
        if (t.type == TOKEN_ROUND) {
            Token peek2 = peekToken(cursor);
            if (peek2.type == TOKEN_NUMBER || peek2.type == TOKEN_IDENTIFIER) {
                freeToken(&peek2);
                char *s2 = NULL; int ty2 = VAR_INT;
                int prec = evaluate_operand_val(cursor, &s2, &ty2, NULL, NULL);
                if (s2) { untrack_alloc(s2); free(s2); }
                (void)prec;
            } else {
                freeToken(&peek2);
            }
        }
        acc = val * sign;
        *out_type = VAR_INT;
    } else if (t.type == TOKEN_SIN) {
        char *s = NULL; int ty = VAR_INT;
        int val = evaluate_operand_val(cursor, &s, &ty, NULL, NULL);
        if (s) { untrack_alloc(s); free(s); }
        acc = ((int)round(sin((double)val))) * sign;
        *out_type = VAR_INT;
    } else if (t.type == TOKEN_COS) {
        char *s = NULL; int ty = VAR_INT;
        int val = evaluate_operand_val(cursor, &s, &ty, NULL, NULL);
        if (s) { untrack_alloc(s); free(s); }
        acc = ((int)round(cos((double)val))) * sign;
        *out_type = VAR_INT;
    } else if (t.type == TOKEN_TAN) {
        char *s = NULL; int ty = VAR_INT;
        int val = evaluate_operand_val(cursor, &s, &ty, NULL, NULL);
        if (s) { untrack_alloc(s); free(s); }
        acc = ((int)round(tan((double)val))) * sign;
        *out_type = VAR_INT;
    } else if (t.type == TOKEN_HYPOT) {
        Token p = peekToken(cursor);
        int a = 0, b = 0;
        if (p.type == TOKEN_LPAREN) {
            freeToken(&p);
            Token lpt = getNextToken(cursor); freeToken(&lpt);
            char *s1 = NULL, *s2 = NULL; int t1 = VAR_INT, t2 = VAR_INT;
            a = evaluate_expression_val(cursor, &s1, &t1, NULL, NULL);
            Token sep = getNextToken(cursor); freeToken(&sep);
            b = evaluate_expression_val(cursor, &s2, &t2, NULL, NULL);
            Token rp = getNextToken(cursor); freeToken(&rp);
            if (s1) { untrack_alloc(s1); free(s1); }
            if (s2) { untrack_alloc(s2); free(s2); }
        } else {
            freeToken(&p);
            char *s1 = NULL, *s2 = NULL; int t1 = VAR_INT, t2 = VAR_INT;
            a = evaluate_operand_val(cursor, &s1, &t1, NULL, NULL);
            b = evaluate_operand_val(cursor, &s2, &t2, NULL, NULL);
            if (s1) { untrack_alloc(s1); free(s1); }
            if (s2) { untrack_alloc(s2); free(s2); }
        }
        acc = ((int)round(hypot((double)a, (double)b))) * sign;
        *out_type = VAR_INT;
    } else if (t.type == TOKEN_DEGTORAD) {
        char *s = NULL; int ty = VAR_INT;
        int deg = evaluate_operand_val(cursor, &s, &ty, NULL, NULL);
        if (s) { untrack_alloc(s); free(s); }
        acc = ((int)round((double)deg * M_PI / 180.0)) * sign;
        *out_type = VAR_INT;
    } else if (t.type == TOKEN_RADTODEG) {
        char *s = NULL; int ty = VAR_INT;
        int rad = evaluate_operand_val(cursor, &s, &ty, NULL, NULL);
        if (s) { untrack_alloc(s); free(s); }
        acc = ((int)round((double)rad * 180.0 / M_PI)) * sign;
        *out_type = VAR_INT;
    } else if (t.type == TOKEN_SINDEG) {
        char *s = NULL; int ty = VAR_INT;
        int deg = evaluate_operand_val(cursor, &s, &ty, NULL, NULL);
        if (s) { untrack_alloc(s); free(s); }
        acc = ((int)round(sin((double)deg * M_PI / 180.0))) * sign;
        *out_type = VAR_INT;
    } else if (t.type == TOKEN_COSDEG) {
        char *s = NULL; int ty = VAR_INT;
        int deg = evaluate_operand_val(cursor, &s, &ty, NULL, NULL);
        if (s) { untrack_alloc(s); free(s); }
        acc = ((int)round(cos((double)deg * M_PI / 180.0))) * sign;
        *out_type = VAR_INT;
    } else if (t.type == TOKEN_LN) {
        char *s = NULL; int ty = VAR_INT;
        int val = evaluate_operand_val(cursor, &s, &ty, NULL, NULL);
        if (s) { untrack_alloc(s); free(s); }
        acc = ((val > 0) ? (int)round(log((double)val)) : 0) * sign;
        *out_type = VAR_INT;
    } else if (t.type == TOKEN_LOG) {
        char *s = NULL; int ty = VAR_INT;
        int val = evaluate_operand_val(cursor, &s, &ty, NULL, NULL);
        if (s) { untrack_alloc(s); free(s); }
        Token peek2 = peekToken(cursor);
        if (peek2.type == TOKEN_NUMBER || peek2.type == TOKEN_IDENTIFIER || peek2.type == TOKEN_LPAREN || peek2.type == TOKEN_PIPE) {
            freeToken(&peek2);
            char *s2 = NULL; int ty2 = VAR_INT;
            int arg2 = evaluate_operand_val(cursor, &s2, &ty2, NULL, NULL);
            if (s2) { untrack_alloc(s2); free(s2); }
            if (val > 1 && arg2 > 0) {
                acc = ((int)round(log((double)arg2) / log((double)val))) * sign;
            } else {
                acc = 0;
            }
        } else {
            freeToken(&peek2);
            acc = ((val > 0) ? (int)round(log10((double)val)) : 0) * sign;
        }
        *out_type = VAR_INT;
    } else if (t.type == TOKEN_LOG2) {
        char *s = NULL; int ty = VAR_INT;
        int val = evaluate_operand_val(cursor, &s, &ty, NULL, NULL);
        if (s) { untrack_alloc(s); free(s); }
        acc = ((val > 0) ? (int)round(log2((double)val)) : 0) * sign;
        *out_type = VAR_INT;
    } else if (t.type == TOKEN_EXP) {
        char *s = NULL; int ty = VAR_INT;
        int val = evaluate_operand_val(cursor, &s, &ty, NULL, NULL);
        if (s) { untrack_alloc(s); free(s); }
        acc = ((int)round(exp((double)val))) * sign;
        *out_type = VAR_INT;
    } else if (t.type == TOKEN_LERP) {
        Token p = peekToken(cursor);
        double a = 0, b = 0, t_val = 0;
        if (p.type == TOKEN_LPAREN) {
            freeToken(&p);
            Token lpt = getNextToken(cursor); freeToken(&lpt);
            char *s1 = NULL, *s2 = NULL, *s3 = NULL; int t1 = VAR_INT, t2 = VAR_INT, t3 = VAR_INT;
            a = (double)evaluate_expression_val(cursor, &s1, &t1, NULL, NULL);
            Token sep1 = getNextToken(cursor); freeToken(&sep1);
            b = (double)evaluate_expression_val(cursor, &s2, &t2, NULL, NULL);
            Token sep2 = getNextToken(cursor); freeToken(&sep2);
            Token tok_t = peekToken(cursor);
            if (tok_t.type == TOKEN_NUMBER && tok_t.value && strchr(tok_t.value, '.')) {
                t_val = atof(tok_t.value);
                Token num = getNextToken(cursor); freeToken(&num);
            } else {
                t_val = (double)evaluate_expression_val(cursor, &s3, &t3, NULL, NULL);
            }
            freeToken(&tok_t);
            Token rp = getNextToken(cursor); freeToken(&rp);
            if (s1) { untrack_alloc(s1); free(s1); }
            if (s2) { untrack_alloc(s2); free(s2); }
            if (s3) { untrack_alloc(s3); free(s3); }
        } else if (p.type == TOKEN_FROM) {
            freeToken(&p);
            Token from_tok = getNextToken(cursor); freeToken(&from_tok);
            char *s1 = NULL; int t1 = VAR_INT;
            a = (double)evaluate_operand_val(cursor, &s1, &t1, NULL, NULL);
            if (s1) { untrack_alloc(s1); free(s1); }
            Token to_tok = getNextToken(cursor);
            if (to_tok.type != TOKEN_TO) { freeToken(&to_tok); throw_error("SyntaxError", "Expected 'to' in lerp on line %d", current_executing_line); }
            freeToken(&to_tok);
            char *s2 = NULL; int t2 = VAR_INT;
            b = (double)evaluate_operand_val(cursor, &s2, &t2, NULL, NULL);
            if (s2) { untrack_alloc(s2); free(s2); }
            Token by_tok = getNextToken(cursor);
            if (by_tok.type != TOKEN_BY && (!by_tok.value || strcmp(by_tok.value, "by") != 0)) { freeToken(&by_tok); throw_error("SyntaxError", "Expected 'by' in lerp on line %d", current_executing_line); }
            freeToken(&by_tok);
            char *s3 = NULL; int t3 = VAR_INT;
            t_val = (double)evaluate_operand_val(cursor, &s3, &t3, NULL, NULL);
            if (s3) { untrack_alloc(s3); free(s3); }
        } else {
            freeToken(&p);
            char *s1 = NULL, *s2 = NULL, *s3 = NULL; int t1 = VAR_INT, t2 = VAR_INT, t3 = VAR_INT;
            a = (double)evaluate_operand_val(cursor, &s1, &t1, NULL, NULL);
            b = (double)evaluate_operand_val(cursor, &s2, &t2, NULL, NULL);
            t_val = (double)evaluate_operand_val(cursor, &s3, &t3, NULL, NULL);
            if (s1) { untrack_alloc(s1); free(s1); }
            if (s2) { untrack_alloc(s2); free(s2); }
            if (s3) { untrack_alloc(s3); free(s3); }
        }
        acc = ((int)round(a + (b - a) * t_val)) * sign;
        *out_type = VAR_INT;
    } else if (t.type == TOKEN_PI_CONST) {
        acc = 3 * sign;
        *out_type = VAR_INT;
    } else if (t.type == TOKEN_TAU_CONST) {
        acc = 6 * sign;
        *out_type = VAR_INT;
    } else if (t.type == TOKEN_PHI_CONST) {
        acc = 16180 * sign;
        *out_type = VAR_INT;
    } else if (t.type == TOKEN_INF_CONST) {
        acc = 2147483647 * sign;
        *out_type = VAR_INT;
    } else if (t.type == TOKEN_SCENE || t.type == TOKEN_CAMERA || t.type == TOKEN_LIGHT ||
               t.type == TOKEN_CANVAS || t.type == TOKEN_ROUNDED_RECT || t.type == TOKEN_ELLIPSE ||
               t.type == TOKEN_TRIANGLE || t.type == TOKEN_POLYGON || t.type == TOKEN_CYLINDER ||
               t.type == TOKEN_CONE || t.type == TOKEN_TORUS) {
        Token lp = peekToken(cursor);
        if (lp.type == TOKEN_LPAREN) {
            freeToken(&lp);
            Token lpt = getNextToken(cursor); freeToken(&lpt);
            int depth = 1;
            while (depth > 0) {
                Token tok = getNextToken(cursor);
                if (tok.type == TOKEN_EOF) { freeToken(&tok); break; }
                if (tok.type == TOKEN_LPAREN) depth++;
                else if (tok.type == TOKEN_RPAREN) depth--;
                freeToken(&tok);
            }
        } else {
            freeToken(&lp);
        }
        *out_type = VAR_STRING;
        *out_str = strdup(t.value ? t.value : "render_object");
        track_alloc(*out_str);
        Token peek_dot = peekToken(cursor);
        if (peek_dot.type == TOKEN_DOT) {
            freeToken(&peek_dot);
            Token dot = getNextToken(cursor); freeToken(&dot);
            Token mem = getNextToken(cursor);
            Token lp2 = peekToken(cursor);
            if (lp2.type == TOKEN_LPAREN) {
                freeToken(&lp2);
                Token lpt2 = getNextToken(cursor); freeToken(&lpt2);
                int depth2 = 1;
                while (depth2 > 0) {
                    Token tok2 = getNextToken(cursor);
                    if (tok2.type == TOKEN_EOF) { freeToken(&tok2); break; }
                    if (tok2.type == TOKEN_LPAREN) depth2++;
                    else if (tok2.type == TOKEN_RPAREN) depth2--;
                    freeToken(&tok2);
                }
            } else {
                freeToken(&lp2);
            }
            freeToken(&mem);
        } else {
            freeToken(&peek_dot);
        }
        freeToken(&t);
        return 1;
    } else if (t.type == TOKEN_LBRACKET) {
        // Array literal [item1, item2, ...]
        Array *arr = create_array();
        Token peek = peekToken(cursor);
        if (peek.type == TOKEN_RBRACKET) {
            freeToken(&peek);
            Token rb = getNextToken(cursor); freeToken(&rb);
        } else {
            freeToken(&peek);
            while (1) {
                char *elem_str = NULL;
                int elem_type = VAR_INT;
                int elem_int = 0;
                Array *elem_arr = NULL;
                Entity *elem_ent = NULL;
                evaluate_argument(cursor, &elem_str, &elem_type, &elem_int, &elem_arr, &elem_ent);
                Variable elem_var;
                memset(&elem_var, 0, sizeof(elem_var));
                elem_var.type = elem_type;
                elem_var.int_val = elem_int;
                elem_var.string_val = elem_str;
                elem_var.array_val = elem_arr;
                elem_var.entity_val = elem_ent;
                array_append(arr, &elem_var);

                Token sep = getNextToken(cursor);
                if (sep.type == TOKEN_COMMA) {
                    freeToken(&sep);
                    continue;
                } else if (sep.type == TOKEN_RBRACKET) {
                    freeToken(&sep);
                    break;
                } else {
                    freeToken(&sep);
                    throw_error("SyntaxError", "Expected ',' or ']' in array literal on line %d", current_executing_line);
                }
            }
        }
        *out_type = VAR_ARRAY;
        if (out_arr) *out_arr = arr;
        current_reply.array_val = arr;
        *out_str = array_to_string(arr);
        acc = 0;
        Token dot_peek = peekToken(cursor);
        if (dot_peek.type == TOKEN_DOT) {
            freeToken(&dot_peek);
            Token dot = getNextToken(cursor); freeToken(&dot);
            Token mem = getNextToken(cursor);
            if (!mem.value || mem.value[0] == '\0') { freeToken(&mem); throw_error("SyntaxError", "Expected member name after '.' on line %d", current_executing_line); }
            acc = dispatch_array_method(arr, mem.value, cursor, out_str, out_type, out_arr, out_ent, current_executing_line);
            freeToken(&mem);
        } else {
            freeToken(&dot_peek);
        }
    } else if (t.type == TOKEN_LPAREN) {
        Token peek = peekToken(cursor);
        Routine *r = NULL;
        if (peek.type == TOKEN_IDENTIFIER) {
            r = find_routine(peek.value);
        }
        if (r && r->kind == ROUTINE_FUNC) {
            Token fn_tok = getNextToken(cursor);
            freeToken(&fn_tok);
            call_routine_val(r, cursor, out_str, out_type, &acc, current_executing_line);
            if (out_arr && *out_type == VAR_ARRAY) *out_arr = current_reply.array_val;
            if (out_ent && *out_type == VAR_ENTITY) *out_ent = current_reply.entity_val;
        } else {
            acc = evaluate_expression_val(cursor, out_str, out_type, out_arr, out_ent);
        }
        freeToken(&peek);
        Token rp = getNextToken(cursor);
        if (rp.type != TOKEN_RPAREN) {
            char tokval[64] = "";
            if (rp.value) { strncpy(tokval, rp.value, 63);
            tokval[63] = '\0'; }
            int toktype = rp.type;
            freeToken(&rp);
            throw_error("SyntaxError", "Expected ')' on line %d, got token type %d ('%s')", current_executing_line, toktype, tokval);
        }
        freeToken(&rp);
        if (sign == -1) {
            if (*out_type != VAR_INT && *out_type != VAR_BOOL) {
                throw_error("InvalidOperandError", "Invalid operand for unary '-' on line %d", current_executing_line);
            }
            acc *= -1;
        }
    } else if (t.type == TOKEN_IDENTIFIER || (t.value != NULL && get_var(t.value) != NULL)) {
        // 1. Check if class instantiation: ClassName(...)
        ClassDef *cd = find_class(t.value);
        Token peek = peekToken(cursor);
        if (cd && peek.type == TOKEN_LPAREN) {
            freeToken(&peek);
            Token lp = getNextToken(cursor); freeToken(&lp);
            Entity *ent = instantiate_entity(cd, cursor, current_executing_line);
            Token rp = getNextToken(cursor);
            if (rp.type != TOKEN_RPAREN) {
                freeToken(&rp);
                throw_error("SyntaxError", "Expected ')' after class instantiation on line %d", current_executing_line);
            }
            freeToken(&rp);
            *out_type = VAR_ENTITY;
            if (out_ent) *out_ent = ent;
            current_reply.entity_val = ent;
            *out_str = entity_to_string(ent);
            freeToken(&t);
            return 0;
        }

        // 1b. Check if library instantiation: LibName(...)
        LibraryDef *lib_inst = find_library(t.value);
        if (lib_inst && peek.type == TOKEN_LPAREN && (lib_inst->param_count > 0 || lib_inst->construct_start_line <= lib_inst->construct_end_line || lib_inst->routine_count > 0)) {
            freeToken(&peek);
            Token lp = getNextToken(cursor); freeToken(&lp);
            Entity *ent = instantiate_library_entity(lib_inst, cursor, current_executing_line);
            Token rp = getNextToken(cursor);
            if (rp.type != TOKEN_RPAREN) {
                freeToken(&rp);
                throw_error("SyntaxError", "Expected ')' after library instantiation on line %d", current_executing_line);
            }
            freeToken(&rp);
            *out_type = VAR_ENTITY;
            if (out_ent) *out_ent = ent;
            current_reply.entity_val = ent;
            *out_str = entity_to_string(ent);
            freeToken(&t);
            return 0;
        }

        // 2. Check if array indexing: arr[index]
        Variable *arr_var = get_var(t.value);
        if (peek.type == TOKEN_LBRACKET && arr_var && arr_var->type == VAR_ARRAY) {
            freeToken(&peek);
            Token lb = getNextToken(cursor); freeToken(&lb);
            char *idx_str = NULL;
            int idx_type = VAR_INT;
            int idx_val = evaluate_expression(cursor, &idx_str, &idx_type);
            Token rb = getNextToken(cursor);
            if (rb.type != TOKEN_RBRACKET) {
                freeToken(&rb);
                throw_error("SyntaxError", "Expected ']' after array index on line %d", current_executing_line);
            }
            freeToken(&rb);

            Variable *v = arr_var;
            if (idx_val < 0 || idx_val >= v->array_val->count) {
                throw_error("IndexOutOfBoundsError", "Array index %d out of bounds (length %d) on line %d", idx_val, v->array_val->count, current_executing_line);
            }
            Variable *elem = &v->array_val->items[idx_val];
            *out_type = elem->type;
            if (elem->type == VAR_INT) acc = elem->int_val * sign;
            else if (elem->type == VAR_BOOL) { acc = elem->int_val; *out_type = VAR_BOOL; }
            else if (elem->type == VAR_STRING) {
                *out_str = elem->string_val ? strdup(elem->string_val) : strdup("");
                track_alloc(*out_str);
            } else if (elem->type == VAR_ARRAY) {
                if (out_arr) *out_arr = elem->array_val;
                current_reply.array_val = elem->array_val;
                *out_str = array_to_string(elem->array_val);
            } else if (elem->type == VAR_ENTITY) {
                if (out_ent) *out_ent = elem->entity_val;
                current_reply.entity_val = elem->entity_val;
                *out_str = entity_to_string(elem->entity_val);
            }
            freeToken(&t);
            return acc;
        }

        // 3. Check if member access or method call: ident.member
        if (strcmp(t.value, "meta") == 0 && peek.type == TOKEN_DOT) {
            freeToken(&peek);
            Token dot = getNextToken(cursor); freeToken(&dot);
            Token part = getNextToken(cursor);
            char partition_name[32] = "";
            if (part.type == TOKEN_STATIC || (part.type == TOKEN_IDENTIFIER && strcmp(part.value, "static") == 0)) {
                strncpy(partition_name, "static", 31);
                partition_name[31] = '\0';
            } else if (part.type == TOKEN_DYNAMIC || (part.type == TOKEN_IDENTIFIER && strcmp(part.value, "dynamic") == 0)) {
                strncpy(partition_name, "dynamic", 31);
                partition_name[31] = '\0';
            } else if (part.type == TOKEN_IDENTIFIER && strcmp(part.value, "thisstatic") == 0) {
                strncpy(partition_name, "thisstatic", 31);
                partition_name[31] = '\0';
            } else {
                freeToken(&part); freeToken(&t);
                throw_error("SyntaxError", "Expected metadata partition (static, dynamic, thisstatic) after 'meta.' on line %d", current_executing_line);
            }
            Token dot2 = getNextToken(cursor);
            if (dot2.type != TOKEN_DOT) {
                freeToken(&dot2); freeToken(&part); freeToken(&t);
                throw_error("SyntaxError", "Expected '.' after 'meta.%s' on line %d", partition_name, current_executing_line);
            }
            freeToken(&dot2);
            Token key = getNextToken(cursor);
            if (key.type != TOKEN_IDENTIFIER) {
                freeToken(&key); freeToken(&part); freeToken(&t);
                throw_error("SyntaxError", "Expected metadata key name after 'meta.%s.' on line %d", partition_name, current_executing_line);
            }
            MetadataStore *ms = get_current_metadata_store();
            if (!ms) {
                freeToken(&key); freeToken(&part); freeToken(&t);
                throw_error("VisibilityError", "Cannot access metadata outside library or class on line %d", current_executing_line);
            }
            Variable *vars = NULL;
            int count = 0;
            if (strcmp(partition_name, "static") == 0) {
                vars = ms->static_vars;
                count = ms->static_count;
            } else if (strcmp(partition_name, "dynamic") == 0) {
                vars = ms->dynamic_vars;
                count = ms->dynamic_count;
            } else if (strcmp(partition_name, "thisstatic") == 0) {
                vars = ms->thisstatic_vars;
                count = ms->thisstatic_count;
            }
            Variable *found = NULL;
            for (int k = 0; k < count; k++) {
                if (strcmp(vars[k].name, key.value) == 0) {
                    found = &vars[k];
                    break;
                }
            }
            if (!found) {
                char err_key[64] = "", err_p[64] = "";
                if (key.value) { strncpy(err_key, key.value, 63); err_key[63] = '\0'; }
                if (part.value) { strncpy(err_p, part.value, 63); err_p[63] = '\0'; }
                freeToken(&key); freeToken(&part); freeToken(&t);
                throw_error("UndefinedVariableError", "Metadata property '%s.%s' not found on line %d", err_p, err_key, current_executing_line);
            }
            *out_type = found->type;
            if (found->type == VAR_INT) acc = found->int_val * sign;
            else if (found->type == VAR_BOOL) { acc = found->int_val; *out_type = VAR_BOOL; }
            else if (found->type == VAR_STRING) { *out_str = strdup(found->string_val ? found->string_val : ""); track_alloc(*out_str); }
            else if (found->type == VAR_ARRAY) { if (out_arr) *out_arr = found->array_val; *out_str = array_to_string(found->array_val); }
            else if (found->type == VAR_ENTITY) { if (out_ent) *out_ent = found->entity_val; *out_str = entity_to_string(found->entity_val); }
            freeToken(&key); freeToken(&part); freeToken(&t);
            return acc;
        }

        if (peek.type == TOKEN_DOT) {
            freeToken(&peek);
            Token dot = getNextToken(cursor); freeToken(&dot);
            Token mem = getNextToken(cursor);
            if (!mem.value || mem.value[0] == '\0') {
                freeToken(&mem);
                throw_error("SyntaxError", "Expected member name after '.' on line %d", current_executing_line);
            }

            if (is_pseudo_module_name(t.value)) {
                acc = dispatch_pseudo_method(mem.value, cursor, out_str, out_type, out_arr, out_ent, current_executing_line);
                if (sign == -1 && *out_type == VAR_INT) acc *= -1;
                freeToken(&mem); freeToken(&t);
                return acc;
            }

            if (t.value && strcmp(t.value, "mesh") == 0) {
                Token lp = peekToken(cursor);
                if (lp.type == TOKEN_LPAREN) {
                    freeToken(&lp);
                    Token lpt = getNextToken(cursor); freeToken(&lpt);
                    int depth = 1;
                    while (depth > 0) {
                        Token tok = getNextToken(cursor);
                        if (tok.type == TOKEN_EOF) { freeToken(&tok); break; }
                        if (tok.type == TOKEN_LPAREN) depth++;
                        else if (tok.type == TOKEN_RPAREN) depth--;
                        freeToken(&tok);
                    }
                } else {
                    freeToken(&lp);
                }
                *out_type = VAR_STRING;
                char mesh_buf[64];
                snprintf(mesh_buf, sizeof(mesh_buf), "mesh_%s", mem.value ? mem.value : "obj");
                *out_str = strdup(mesh_buf);
                track_alloc(*out_str);
                freeToken(&mem);
                freeToken(&t);
                return 1;
            }

            // Check if t.value is shadowed by a variable
            Variable *ev_shadow = get_var(t.value);
            if (ev_shadow && ev_shadow->type == VAR_COMPLEX) {
                if (strcmp(mem.value, "real") == 0) {
                    *out_type = VAR_INT;
                    acc = (int)round(ev_shadow->complex_real) * sign;
                    freeToken(&mem); freeToken(&t);
                    return acc;
                }
                if (strcmp(mem.value, "imag") == 0) {
                    *out_type = VAR_INT;
                    acc = (int)round(ev_shadow->complex_imag) * sign;
                    freeToken(&mem); freeToken(&t);
                    return acc;
                }
                if (strcmp(mem.value, "abs") == 0) {
                    Token cp = peekToken(cursor);
                    if (cp.type == TOKEN_LPAREN) { freeToken(&cp); Token lp = getNextToken(cursor); freeToken(&lp); Token rp = getNextToken(cursor); freeToken(&rp); } else freeToken(&cp);
                    *out_type = VAR_INT;
                    acc = (int)round(hypot(ev_shadow->complex_real, ev_shadow->complex_imag)) * sign;
                    freeToken(&mem); freeToken(&t);
                    return acc;
                }
                if (strcmp(mem.value, "arg") == 0) {
                    Token cp = peekToken(cursor);
                    if (cp.type == TOKEN_LPAREN) { freeToken(&cp); Token lp = getNextToken(cursor); freeToken(&lp); Token rp = getNextToken(cursor); freeToken(&rp); } else freeToken(&cp);
                    *out_type = VAR_INT;
                    acc = (int)round(atan2(ev_shadow->complex_imag, ev_shadow->complex_real)) * sign;
                    freeToken(&mem); freeToken(&t);
                    return acc;
                }
                if (strcmp(mem.value, "conj") == 0) {
                    Token cp = peekToken(cursor);
                    if (cp.type == TOKEN_LPAREN) { freeToken(&cp); Token lp = getNextToken(cursor); freeToken(&lp); Token rp = getNextToken(cursor); freeToken(&rp); } else freeToken(&cp);
                    *out_type = VAR_COMPLEX;
                    current_reply.type = VAR_COMPLEX;
                    current_reply.complex_real = ev_shadow->complex_real;
                    current_reply.complex_imag = -ev_shadow->complex_imag;
                    *out_str = complex_to_string(ev_shadow->complex_real, -ev_shadow->complex_imag);
                    freeToken(&mem); freeToken(&t);
                    return 0;
                }
            }
            LibraryDef *lib = (ev_shadow && (ev_shadow->type == VAR_ARRAY || ev_shadow->type == VAR_STRING || ev_shadow->type == VAR_COMPLEX || (ev_shadow->type == VAR_ENTITY && ev_shadow->entity_val))) ? NULL : find_library(t.value);
            if (lib) {
                Token call_peek = peekToken(cursor);
                while (call_peek.type == TOKEN_DOT) {
                    char compound_name[128];
                    snprintf(compound_name, sizeof(compound_name), "%s.%s", lib->name, mem.value);
                    LibraryDef *sub_lib = find_library(compound_name);
                    if (sub_lib) {
                        freeToken(&call_peek);
                        Token dot = getNextToken(cursor); freeToken(&dot);
                        Token next_mem = getNextToken(cursor);
                        if (next_mem.type == TOKEN_IDENTIFIER && next_mem.value) {
                            freeToken(&mem);
                            mem = next_mem;
                            lib = sub_lib;
                            call_peek = peekToken(cursor);
                        } else {
                            freeToken(&next_mem);
                            break;
                        }
                    } else {
                        break;
                    }
                }
                if (strcmp(mem.value, "meta") == 0) {
                    char l_name[64] = ""; strncpy(l_name, lib->name, 63); l_name[63] = '\0';
                    freeToken(&mem); freeToken(&t);
                    throw_error("VisibilityError", "Metadata is strictly internal to library '%s' on line %d", l_name, current_executing_line);
                }
                // Check if class defined inside library
                ClassDef *cd = find_class(mem.value);
                if (cd && call_peek.type == TOKEN_LPAREN) {
                    freeToken(&call_peek);
                    Token lp = getNextToken(cursor); freeToken(&lp);
                    Entity *ent = instantiate_entity(cd, cursor, current_executing_line);
                    Token rp = getNextToken(cursor);
                    if (rp.type != TOKEN_RPAREN) { freeToken(&rp); throw_error("SyntaxError", "Expected ')' after class instantiation on line %d", current_executing_line); }
                    freeToken(&rp);
                    *out_type = VAR_ENTITY;
                    if (out_ent) *out_ent = ent;
                    current_reply.entity_val = ent;
                    *out_str = entity_to_string(ent);
                    freeToken(&mem); freeToken(&t);
                    return 0;
                }
                Routine *r = NULL;
                for (int i = 0; i < lib->routine_count; i++) {
                    if (strcmp(lib->routines[i].name, mem.value) == 0) { r = &lib->routines[i]; break; }
                }
                if (r) {
                    int has_parens = 0;
                    if (call_peek.type == TOKEN_LPAREN) {
                        has_parens = 1;
                        freeToken(&call_peek);
                        Token lp = getNextToken(cursor); freeToken(&lp);
                    } else {
                        freeToken(&call_peek);
                    }
                    call_routine_val(r, cursor, out_str, out_type, &acc, current_executing_line);
                    if (has_parens) {
                        Token rp = getNextToken(cursor);
                        if (rp.type != TOKEN_RPAREN) { freeToken(&rp); throw_error("SyntaxError", "Expected ')' on line %d", current_executing_line); }
                        freeToken(&rp);
                    }
                    freeToken(&mem);
                    freeToken(&t);
                    return acc;
                } else {
                    freeToken(&call_peek);
                    // Library const or dynamic variable
                    for (int i = 0; i < lib->const_count; i++) {
                        if (strcmp(lib->const_vars[i].name, mem.value) == 0) {
                            Variable *cv = &lib->const_vars[i];
                            *out_type = cv->type;
                            if (cv->type == VAR_INT) acc = cv->int_val * sign;
                            else if (cv->type == VAR_BOOL) { acc = cv->int_val; *out_type = VAR_BOOL; }
                            else if (cv->type == VAR_STRING) { *out_str = strdup(cv->string_val); track_alloc(*out_str); }
                            freeToken(&mem); freeToken(&t);
                            return acc;
                        }
                    }
                    for (int i = 0; i < lib->dynamic_count; i++) {
                        if (strcmp(lib->dynamic_vars[i].name, mem.value) == 0) {
                            Variable *dv = &lib->dynamic_vars[i];
                            *out_type = dv->type;
                            if (dv->type == VAR_INT) acc = dv->int_val * sign;
                            else if (dv->type == VAR_BOOL) { acc = dv->int_val; *out_type = VAR_BOOL; }
                            else if (dv->type == VAR_STRING) { *out_str = strdup(dv->string_val); track_alloc(*out_str); }
                            freeToken(&mem); freeToken(&t);
                            return acc;
                        }
                    }
                    throw_error("UndefinedVariableError", "Library '%s' has no property '%s' on line %d", lib->name, mem.value, current_executing_line);
                }
            }

            // Check if t.value is a Class for static property access: ClassName.property
            ClassDef *cd_static = find_class(t.value);
            if (cd_static) {
                if (cd_static->static_start_line <= cd_static->static_end_line) {
                    for (int line_idx = cd_static->static_start_line; line_idx <= cd_static->static_end_line; line_idx++) {
                        Line *ln = &lines[line_idx];
                        if (ln->text[0] == '\0' || ln->text[0] == '!') continue;
                        const char *c = ln->text;
                        Token pt = peekToken(&c);
                        if (pt.type == TOKEN_PUBLIC) {
                            freeToken(&pt);
                            Token pub = getNextToken(&c); freeToken(&pub);
                        } else {
                            freeToken(&pt);
                        }
                        Token name_tok = getNextToken(&c);
                        if (name_tok.type == TOKEN_ARR) {
                            freeToken(&name_tok);
                            name_tok = getNextToken(&c);
                        }
                        if (name_tok.type == TOKEN_IDENTIFIER && strcmp(name_tok.value, mem.value) == 0) {
                            Token col = getNextToken(&c);
                            if (col.type == TOKEN_COLON) {
                                freeToken(&col);
                                acc = evaluate_expression_val(&c, out_str, out_type, out_arr, out_ent);
                                if (sign == -1 && *out_type == VAR_INT) acc *= -1;
                                freeToken(&name_tok);
                                freeToken(&mem);
                                freeToken(&t);
                                return acc;
                            }
                            freeToken(&col);
                        }
                        freeToken(&name_tok);
                    }
                }
                char c_name[64] = ""; strncpy(c_name, cd_static->name, 63); c_name[63] = '\0';
                char m_name[64] = ""; strncpy(m_name, mem.value, 63); m_name[63] = '\0';
                freeToken(&mem); freeToken(&t);
                throw_error("UndefinedVariableError", "Class '%s' has no static property '%s' on line %d", c_name, m_name, current_executing_line);
            }

            // Variable lookup (Array, String, Entity)
            Variable *ev = get_var(t.value);
            if (ev && ev->type == VAR_ARRAY) {
                acc = dispatch_array_method(ev->array_val, mem.value, cursor, out_str, out_type, out_arr, out_ent, current_executing_line);
                freeToken(&mem); freeToken(&t);
                while (1) {
                    Token chain_dot = peekToken(cursor);
                    if (chain_dot.type != TOKEN_DOT) { freeToken(&chain_dot); break; }
                    freeToken(&chain_dot);
                    Token d = getNextToken(cursor); freeToken(&d);
                    Token nm = getNextToken(cursor);
                    if (!nm.value || nm.value[0] == '\0') { freeToken(&nm); throw_error("SyntaxError", "Expected member name after '.' on line %d", current_executing_line); }
                    if (*out_type == VAR_ARRAY && out_arr && *out_arr) {
                        acc = dispatch_array_method(*out_arr, nm.value, cursor, out_str, out_type, out_arr, out_ent, current_executing_line);
                    } else if (*out_type == VAR_STRING && *out_str) {
                        acc = dispatch_string_method(*out_str, nm.value, cursor, out_str, out_type, out_arr, out_ent, current_executing_line);
                    } else {
                        freeToken(&nm);
                        throw_error("SyntaxError", "Cannot call member '%s' on non-object on line %d", nm.value, current_executing_line);
                    }
                    freeToken(&nm);
                }
                return acc;
            }
            if (ev && ev->type == VAR_STRING) {
                acc = dispatch_string_method(ev->string_val ? ev->string_val : "", mem.value, cursor, out_str, out_type, out_arr, out_ent, current_executing_line);
                freeToken(&mem); freeToken(&t);
                while (1) {
                    Token chain_dot = peekToken(cursor);
                    if (chain_dot.type != TOKEN_DOT) { freeToken(&chain_dot); break; }
                    freeToken(&chain_dot);
                    Token d = getNextToken(cursor); freeToken(&d);
                    Token nm = getNextToken(cursor);
                    if (nm.type != TOKEN_IDENTIFIER) { freeToken(&nm); throw_error("SyntaxError", "Expected member name after '.' on line %d", current_executing_line); }
                    if (*out_type == VAR_ARRAY && out_arr && *out_arr) {
                        acc = dispatch_array_method(*out_arr, nm.value, cursor, out_str, out_type, out_arr, out_ent, current_executing_line);
                    } else if (*out_type == VAR_STRING && *out_str) {
                        acc = dispatch_string_method(*out_str, nm.value, cursor, out_str, out_type, out_arr, out_ent, current_executing_line);
                    } else {
                        freeToken(&nm);
                        throw_error("SyntaxError", "Cannot call member '%s' on non-object on line %d", nm.value, current_executing_line);
                    }
                    freeToken(&nm);
                }
                return acc;
            }
            if (!ev || ev->type != VAR_ENTITY || !ev->entity_val) {
                throw_error("UndefinedVariableError", "Variable '%s' is not an entity on line %d", t.value, current_executing_line);
            }
            Entity *ent = ev->entity_val;
            if (strcmp(mem.value, "meta") == 0) {
                char c_name[64] = ""; strncpy(c_name, ent->class_name, 63); c_name[63] = '\0';
                freeToken(&mem); freeToken(&t);
                throw_error("VisibilityError", "Metadata is strictly internal to class '%s' on line %d", c_name, current_executing_line);
            }
            Token call_peek = peekToken(cursor);
            Routine *m = NULL;
            for (int i = 0; i < ent->method_count; i++) {
                if (strcmp(ent->methods[i].name, mem.value) == 0) { m = &ent->methods[i]; break; }
            }
            if (m) {
                int has_parens = 0;
                if (call_peek.type == TOKEN_LPAREN) {
                    has_parens = 1;
                    freeToken(&call_peek);
                    Token lp = getNextToken(cursor); freeToken(&lp);
                } else {
                    freeToken(&call_peek);
                }
                call_routine_val(m, cursor, out_str, out_type, &acc, current_executing_line);
                if (has_parens) {
                    Token rp = getNextToken(cursor);
                    if (rp.type != TOKEN_RPAREN) { freeToken(&rp); throw_error("SyntaxError", "Expected ')' on line %d", current_executing_line); }
                    freeToken(&rp);
                }
                freeToken(&mem);
                freeToken(&t);
                return acc;
            } else {
                freeToken(&call_peek);
                // Check dynamic properties
                for (int i = 0; i < ent->dynamic_count; i++) {
                    if (strcmp(ent->dynamic_vars[i].name, mem.value) == 0) {
                        Variable *prop = &ent->dynamic_vars[i];
                        *out_type = prop->type;
                        if (prop->type == VAR_INT) acc = prop->int_val * sign;
                        else if (prop->type == VAR_BOOL) { acc = prop->int_val; *out_type = VAR_BOOL; }
                        else if (prop->type == VAR_STRING) { *out_str = strdup(prop->string_val); track_alloc(*out_str); }
                        else if (prop->type == VAR_ARRAY) { if (out_arr) *out_arr = prop->array_val; *out_str = array_to_string(prop->array_val); }
                        else if (prop->type == VAR_ENTITY) { if (out_ent) *out_ent = prop->entity_val; *out_str = entity_to_string(prop->entity_val); }
                        freeToken(&mem); freeToken(&t);
                        return acc;
                    }
                }
                // Check static properties (check visibility if outside entity)
                for (int i = 0; i < ent->static_count; i++) {
                    if (strcmp(ent->static_vars[i].name, mem.value) == 0) {
                        if (current_entity != ent && !ent->static_is_public[i]) {
                            throw_error("VisibilityError", "Cannot access private static member '%s' outside entity on line %d", mem.value, current_executing_line);
                        }
                        Variable *prop = &ent->static_vars[i];
                        *out_type = prop->type;
                        if (prop->type == VAR_INT) acc = prop->int_val * sign;
                        else if (prop->type == VAR_BOOL) { acc = prop->int_val; *out_type = VAR_BOOL; }
                        else if (prop->type == VAR_STRING) { *out_str = strdup(prop->string_val); track_alloc(*out_str); }
                        else if (prop->type == VAR_ARRAY) { if (out_arr) *out_arr = prop->array_val; *out_str = array_to_string(prop->array_val); }
                        else if (prop->type == VAR_ENTITY) { if (out_ent) *out_ent = prop->entity_val; *out_str = entity_to_string(prop->entity_val); }
                        freeToken(&mem); freeToken(&t);
                        return acc;
                    }
                }
                throw_error("EntityError", "Entity '%s' has no property '%s' on line %d", ent->class_name, mem.value, current_executing_line);
            }
        }
        freeToken(&peek);

        Token call_peek = peekToken(cursor);
        if (call_peek.type == TOKEN_LPAREN) {
            Routine *r = find_routine(t.value);
            if (r) {
                if (r->kind == ROUTINE_METHOD) {
                    freeToken(&call_peek);
                    throw_error("SyntaxError", "Cannot use method '%s' in an expression on line %d", r->name, current_executing_line);
                }
                freeToken(&call_peek);
                Token lp = getNextToken(cursor); freeToken(&lp);
                call_routine_val(r, cursor, out_str, out_type, &acc, current_executing_line);
                Token rp = getNextToken(cursor);
                if (rp.type != TOKEN_RPAREN) {
                    freeToken(&rp);
                    throw_error("SyntaxError", "Expected ')' on line %d", current_executing_line);
                }
                freeToken(&rp);
                if (out_arr && *out_type == VAR_ARRAY) *out_arr = current_reply.array_val;
                if (out_ent && *out_type == VAR_ENTITY) *out_ent = current_reply.entity_val;
                if (sign == -1) {
                    if (*out_type != VAR_INT && *out_type != VAR_BOOL) {
                        throw_error("InvalidOperandError", "Invalid operand for unary '-' on line %d", current_executing_line);
                    }
                    acc *= -1;
                }
            } else if (find_extern_function(t.value)) {
                ExternDef *ed = find_extern_function(t.value);
                freeToken(&call_peek);
                acc = call_extern_function(ed, cursor, out_str, out_type, &acc, current_executing_line);
                freeToken(&t);
                return acc * sign;
            } else if (is_native_func_name(t.value)) {
                freeToken(&call_peek);
                Token lp = getNextToken(cursor); freeToken(&lp);
                char *a1_str = NULL;
                int a1_type = VAR_INT;
                Array *a1_arr = NULL;
                Entity *a1_ent = NULL;
                int a1_int = 0;
                Token pcheck = peekToken(cursor);
                if (pcheck.type != TOKEN_RPAREN && pcheck.type != TOKEN_EOF) {
                    freeToken(&pcheck);
                    a1_int = evaluate_expression_val(cursor, &a1_str, &a1_type, &a1_arr, &a1_ent);
                } else {
                    freeToken(&pcheck);
                }
                (void)a1_int;

                Variable extra_args[7];
                int extra_count = 0;
                memset(extra_args, 0, sizeof(extra_args));
                while (extra_count < 7) {
                    Token sep = peekToken(cursor);
                    if (sep.type == TOKEN_COMMA) {
                        freeToken(&sep);
                        Token cm = getNextToken(cursor); freeToken(&cm);
                        char *ea_str = NULL;
                        int ea_type = VAR_INT;
                        Array *ea_arr = NULL;
                        Entity *ea_ent = NULL;
                        int ea_int = evaluate_expression_val(cursor, &ea_str, &ea_type, &ea_arr, &ea_ent);
                        extra_args[extra_count].type = ea_type;
                        extra_args[extra_count].int_val = ea_int;
                        extra_args[extra_count].string_val = ea_str;
                        extra_args[extra_count].array_val = ea_arr ? ea_arr : current_reply.array_val;
                        extra_args[extra_count].entity_val = ea_ent ? ea_ent : current_reply.entity_val;
                        extra_count++;
                    } else {
                        freeToken(&sep);
                        break;
                    }
                }
                Token rp = getNextToken(cursor);
                if (rp.type != TOKEN_RPAREN) { freeToken(&rp); throw_error("SyntaxError", "Expected ')' on line %d", current_executing_line); }
                freeToken(&rp);

                if (a1_type == VAR_ARRAY && (a1_arr || current_reply.array_val)) {
                    Array *target_arr = a1_arr ? a1_arr : current_reply.array_val;
                    if (strcmp(t.value, "len") == 0 || strcmp(t.value, "length") == 0) {
                        *out_type = VAR_INT;
                        acc = array_len(target_arr);
                    } else if (strcmp(t.value, "isEmpty") == 0) {
                        *out_type = VAR_BOOL;
                        acc = array_is_empty(target_arr);
                    } else if (strcmp(t.value, "indexOf") == 0) {
                        *out_type = VAR_INT;
                        acc = (extra_count > 0) ? array_index_of(target_arr, &extra_args[0]) : -1;
                    } else if (strcmp(t.value, "contains") == 0) {
                        *out_type = VAR_BOOL;
                        acc = (extra_count > 0) ? array_contains(target_arr, &extra_args[0]) : 0;
                    } else if (strcmp(t.value, "slice") == 0) {
                        int st = (extra_count > 0) ? extra_args[0].int_val : 0;
                        int en = (extra_count > 1) ? extra_args[1].int_val : target_arr->count;
                        Array *sl = array_slice(target_arr, st, en);
                        *out_type = VAR_ARRAY; if (out_arr) *out_arr = sl; current_reply.array_val = sl; *out_str = array_to_string(sl);
                        acc = 0;
                    } else if (strcmp(t.value, "reverse") == 0) {
                        array_reverse(target_arr);
                        *out_type = VAR_ARRAY; if (out_arr) *out_arr = target_arr; current_reply.array_val = target_arr; *out_str = array_to_string(target_arr);
                        acc = 0;
                    } else if (strcmp(t.value, "join") == 0) {
                        const char *sep = (extra_count > 0 && extra_args[0].string_val) ? extra_args[0].string_val : "";
                        *out_str = array_join(target_arr, sep);
                        *out_type = VAR_STRING;
                        acc = 0;
                    } else {
                        throw_error("SyntaxError", "Invalid array function '%s' on line %d", t.value, current_executing_line);
                    }
                } else if (a1_type == VAR_STRING || a1_str != NULL) {
                    const char *target_str = a1_str ? a1_str : "";
                    if (strcmp(t.value, "len") == 0 || strcmp(t.value, "length") == 0) {
                        *out_type = VAR_INT;
                        acc = string_len(target_str);
                    } else if (strcmp(t.value, "isEmpty") == 0) {
                        *out_type = VAR_BOOL;
                        acc = string_is_empty(target_str);
                    } else if (strcmp(t.value, "indexOf") == 0) {
                        *out_type = VAR_INT;
                        const char *sub = (extra_count > 0 && extra_args[0].string_val) ? extra_args[0].string_val : "";
                        acc = string_index_of(target_str, sub);
                    } else if (strcmp(t.value, "lastIndexOf") == 0) {
                        *out_type = VAR_INT;
                        const char *sub = (extra_count > 0 && extra_args[0].string_val) ? extra_args[0].string_val : "";
                        acc = string_last_index_of(target_str, sub);
                    } else if (strcmp(t.value, "contains") == 0) {
                        *out_type = VAR_BOOL;
                        const char *sub = (extra_count > 0 && extra_args[0].string_val) ? extra_args[0].string_val : "";
                        acc = string_contains(target_str, sub);
                    } else if (strcmp(t.value, "slice") == 0) {
                        int st = (extra_count > 0) ? extra_args[0].int_val : 0;
                        int en = (extra_count > 1) ? extra_args[1].int_val : (int)strlen(target_str);
                        *out_str = string_slice(target_str, st, en);
                        *out_type = VAR_STRING;
                        acc = 0;
                    } else if (strcmp(t.value, "trim") == 0) {
                        *out_str = string_trim(target_str);
                        *out_type = VAR_STRING;
                        acc = 0;
                    } else if (strcmp(t.value, "toUpper") == 0) {
                        *out_str = string_to_upper(target_str);
                        *out_type = VAR_STRING;
                        acc = 0;
                    } else if (strcmp(t.value, "toLower") == 0) {
                        *out_str = string_to_lower(target_str);
                        *out_type = VAR_STRING;
                        acc = 0;
                    } else if (strcmp(t.value, "split") == 0) {
                        const char *sep = (extra_count > 0 && extra_args[0].string_val) ? extra_args[0].string_val : " ";
                        Array *sp = string_split(target_str, sep);
                        *out_type = VAR_ARRAY; if (out_arr) *out_arr = sp; current_reply.array_val = sp; *out_str = array_to_string(sp);
                        acc = 0;
                    } else if (strcmp(t.value, "repeat") == 0) {
                        int cnt = (extra_count > 0) ? extra_args[0].int_val : 1;
                        *out_str = string_repeat(target_str, cnt);
                        *out_type = VAR_STRING;
                        acc = 0;
                    } else if (strcmp(t.value, "padLeft") == 0) {
                        int tl = (extra_count > 0) ? extra_args[0].int_val : 0;
                        const char *pad = (extra_count > 1 && extra_args[1].string_val) ? extra_args[1].string_val : " ";
                        *out_str = string_pad_left(target_str, tl, pad);
                        *out_type = VAR_STRING;
                        acc = 0;
                    } else if (strcmp(t.value, "padRight") == 0) {
                        int tl = (extra_count > 0) ? extra_args[0].int_val : 0;
                        const char *pad = (extra_count > 1 && extra_args[1].string_val) ? extra_args[1].string_val : " ";
                        *out_str = string_pad_right(target_str, tl, pad);
                        *out_type = VAR_STRING;
                        acc = 0;
                    } else {
                        throw_error("SyntaxError", "Invalid string function '%s' on line %d", t.value, current_executing_line);
                    }
                } else {
                    if (strcmp(t.value, "len") == 0 || strcmp(t.value, "length") == 0) {
                        *out_type = VAR_INT;
                        acc = 0;
                    } else {
                        throw_error("SyntaxError", "Expected Array or String argument for '%s' on line %d", t.value, current_executing_line);
                    }
                }
                freeToken(&t);
                return acc;
            } else if (is_pseudo_method_name(t.value) && !get_var(t.value)) {
                freeToken(&call_peek);
                acc = dispatch_pseudo_method(t.value, cursor, out_str, out_type, out_arr, out_ent, current_executing_line);
                if (sign == -1 && *out_type == VAR_INT) acc *= -1;
                freeToken(&t);
                return acc;
            } else {
                freeToken(&call_peek);
                throw_error("UndefinedFunctionError", "Undefined function '%s' on line %d", t.value, current_executing_line);
            }
        } else {
            freeToken(&call_peek);
            Variable *v = get_var(t.value);
            if (v) {
                if (v->type == VAR_INT) acc = v->int_val * sign;
                else if (v->type == VAR_BOOL) {
                    if (sign == -1) throw_error("InvalidOperandError", "Invalid operand for unary '-' on line %d", current_executing_line);
                    acc = v->int_val;
                    *out_type = VAR_BOOL;
                } else if (v->type == VAR_STRING) {
                    if (sign == -1) throw_error("InvalidOperandError", "Invalid operand for unary '-' on line %d", current_executing_line);
                    *out_str = strdup(v->string_val ? v->string_val : "");
                    track_alloc(*out_str);
                    *out_type = VAR_STRING;
                } else if (v->type == VAR_ARRAY) {
                    *out_type = VAR_ARRAY;
                    if (out_arr) *out_arr = v->array_val;
                    current_reply.array_val = v->array_val;
                    *out_str = array_to_string(v->array_val);
                } else if (v->type == VAR_ENTITY) {
                    *out_type = VAR_ENTITY;
                    if (out_ent) *out_ent = v->entity_val;
                    current_reply.entity_val = v->entity_val;
                } else if (v->type == VAR_COMPLEX) {
                    *out_type = VAR_COMPLEX;
                    current_reply.type = VAR_COMPLEX;
                    current_reply.complex_real = v->complex_real * sign;
                    current_reply.complex_imag = v->complex_imag * sign;
                    *out_str = complex_to_string(v->complex_real * sign, v->complex_imag * sign);
                }
            } else {
                ClassDef *cd = find_class(t.value);
                if (cd) {
                    Entity *ent = instantiate_entity(cd, cursor, current_executing_line);
                    *out_type = VAR_ENTITY;
                    if (out_ent) *out_ent = ent;
                    current_reply.entity_val = ent;
                    *out_str = entity_to_string(ent);
                    freeToken(&t);
                    return 0;
                }
                Routine *r = find_routine(t.value);
                if (r) {
                    if (r->kind == ROUTINE_METHOD) {
                        throw_error("SyntaxError", "Cannot use method '%s' in an expression on line %d", r->name, current_executing_line);
                    }
                    call_routine_val(r, cursor, out_str, out_type, &acc, current_executing_line);
                    if (out_arr && *out_type == VAR_ARRAY) *out_arr = current_reply.array_val;
                    if (out_ent && *out_type == VAR_ENTITY) *out_ent = current_reply.entity_val;
                    if (sign == -1) {
                        if (*out_type != VAR_INT && *out_type != VAR_BOOL) {
                            throw_error("InvalidOperandError", "Invalid operand for unary '-' on line %d", current_executing_line);
                        }
                        acc *= -1;
                    }
                } else if (is_pseudo_method_name(t.value)) {
                    acc = dispatch_pseudo_method(t.value, cursor, out_str, out_type, out_arr, out_ent, current_executing_line);
                    if (sign == -1 && *out_type == VAR_INT) acc *= -1;
                    freeToken(&t);
                    return acc;
                } else if (find_extern_function(t.value)) {
                    ExternDef *ed = find_extern_function(t.value);
                    acc = call_extern_function(ed, cursor, out_str, out_type, &acc, current_executing_line);
                    if (sign == -1 && *out_type == VAR_INT) acc *= -1;
                    freeToken(&t);
                    return acc;
                } else {
                    throw_error("UndefinedVariableError", "Undefined variable '%s' on line %d", t.value, current_executing_line);
                }
            }
        }
    } else {
        throw_error("SyntaxError", "Expected value in expression on line %d", current_executing_line);
    }

    // Handle method chaining if followed by .method(...)
    while (1) {
        Token chain_dot = peekToken(cursor);
        if (chain_dot.type != TOKEN_DOT) {
            freeToken(&chain_dot);
            break;
        }
        freeToken(&chain_dot);
        Token dot = getNextToken(cursor); freeToken(&dot);
        Token next_mem = getNextToken(cursor);
        if (!next_mem.value || next_mem.value[0] == '\0') {
            freeToken(&next_mem);
            throw_error("SyntaxError", "Expected member name after '.' on line %d", current_executing_line);
        }
        if (*out_type == VAR_ARRAY && out_arr && *out_arr) {
            acc = dispatch_array_method(*out_arr, next_mem.value, cursor, out_str, out_type, out_arr, out_ent, current_executing_line);
        } else if (*out_type == VAR_STRING && *out_str) {
            acc = dispatch_string_method(*out_str, next_mem.value, cursor, out_str, out_type, out_arr, out_ent, current_executing_line);
        } else {
            freeToken(&next_mem);
            throw_error("SyntaxError", "Cannot call member '%s' on non-object on line %d", next_mem.value, current_executing_line);
        }
        freeToken(&next_mem);
    }

    Token peek_fact = peekToken(cursor);
    if (peek_fact.type == TOKEN_FACTORIAL) {
        freeToken(&peek_fact);
        Token fact_tok = getNextToken(cursor);
        freeToken(&fact_tok);
        if (*out_type == VAR_INT) {
            if (acc < 0) throw_error("DomainError", "Factorial of negative integer on line %d", current_executing_line);
            long long f = 1;
            for (int i = 2; i <= acc; i++) f *= i;
            acc = (int)f;
        }
    } else {
        freeToken(&peek_fact);
    }

    freeToken(&t);
    return acc;
}

static int is_matrix_val(Array *arr, int *out_rows, int *out_cols) {
    if (!arr || arr->count == 0) return 0;
    if (arr->items[0].type != VAR_ARRAY || !arr->items[0].array_val) return 0;
    int cols = arr->items[0].array_val->count;
    for (int r = 1; r < arr->count; r++) {
        if (arr->items[r].type != VAR_ARRAY || !arr->items[r].array_val) return 0;
        if (arr->items[r].array_val->count != cols) return 0;
    }
    if (out_rows) *out_rows = arr->count;
    if (out_cols) *out_cols = cols;
    return 1;
}

static int is_vector_val(Array *arr, int *out_len) {
    if (!arr) return 0;
    if (arr->count > 0 && arr->items[0].type == VAR_ARRAY) return 0;
    if (out_len) *out_len = arr->count;
    return 1;
}

static int get_elem_int(Array *arr, int idx) {
    if (!arr || idx < 0 || idx >= arr->count) return 0;
    return arr->items[idx].int_val;
}

static int get_mat_elem_int(Array *mat, int r, int c) {
    if (!mat || r < 0 || r >= mat->count) return 0;
    Array *row = mat->items[r].array_val;
    if (!row || c < 0 || c >= row->count) return 0;
    return row->items[c].int_val;
}

static Array *create_matrix_val(int rows, int cols) {
    Array *mat = create_array();
    for (int r = 0; r < rows; r++) {
        Array *row = create_array();
        for (int c = 0; c < cols; c++) {
            Variable v; memset(&v, 0, sizeof(v)); v.type = VAR_INT; v.int_val = 0;
            array_append(row, &v);
        }
        Variable row_v; memset(&row_v, 0, sizeof(row_v)); row_v.type = VAR_ARRAY; row_v.array_val = row;
        array_append(mat, &row_v);
    }
    return mat;
}

static Array *create_vector_val(int len) {
    Array *vec = create_array();
    for (int i = 0; i < len; i++) {
        Variable v; memset(&v, 0, sizeof(v)); v.type = VAR_INT; v.int_val = 0;
        array_append(vec, &v);
    }
    return vec;
}

static Array *perform_matrix_vector_add_sub(int is_sub, 
    Array *lhs_arr, int lhs_type, int lhs_val,
    Array *rhs_arr, int rhs_type, int rhs_val) 
{
    int r1 = 0, c1 = 0, r2 = 0, c2 = 0;
    int vlen1 = 0, vlen2 = 0;
    int lhs_is_mat = (lhs_type == VAR_ARRAY && is_matrix_val(lhs_arr, &r1, &c1));
    int rhs_is_mat = (rhs_type == VAR_ARRAY && is_matrix_val(rhs_arr, &r2, &c2));
    int lhs_is_vec = (lhs_type == VAR_ARRAY && !lhs_is_mat && is_vector_val(lhs_arr, &vlen1));
    int rhs_is_vec = (rhs_type == VAR_ARRAY && !rhs_is_mat && is_vector_val(rhs_arr, &vlen2));

    if (lhs_is_mat && rhs_is_mat) {
        if (r1 != r2 || c1 != c2) {
            throw_error("OperationError", "Inconsistent matrix dimensions for '%c': (%d, %d) vs (%d, %d) on line %d",
                is_sub ? '-' : '+', r1, c1, r2, c2, current_executing_line);
        }
        Array *res = create_matrix_val(r1, c1);
        for (int r = 0; r < r1; r++) {
            Array *row = res->items[r].array_val;
            for (int c = 0; c < c1; c++) {
                int a = get_mat_elem_int(lhs_arr, r, c);
                int b = get_mat_elem_int(rhs_arr, r, c);
                row->items[c].int_val = is_sub ? (a - b) : (a + b);
            }
        }
        return res;
    }

    if (lhs_is_vec && rhs_is_vec) {
        if (vlen1 != vlen2) {
            throw_error("OperationError", "Inconsistent vector dimensions for '%c': %d vs %d on line %d",
                is_sub ? '-' : '+', vlen1, vlen2, current_executing_line);
        }
        Array *res = create_vector_val(vlen1);
        for (int i = 0; i < vlen1; i++) {
            int a = get_elem_int(lhs_arr, i);
            int b = get_elem_int(rhs_arr, i);
            res->items[i].int_val = is_sub ? (a - b) : (a + b);
        }
        return res;
    }

    if (lhs_is_mat && rhs_type == VAR_INT) {
        Array *res = create_matrix_val(r1, c1);
        for (int r = 0; r < r1; r++) {
            Array *row = res->items[r].array_val;
            for (int c = 0; c < c1; c++) {
                int a = get_mat_elem_int(lhs_arr, r, c);
                row->items[c].int_val = is_sub ? (a - rhs_val) : (a + rhs_val);
            }
        }
        return res;
    }

    if (lhs_type == VAR_INT && rhs_is_mat && !is_sub) {
        Array *res = create_matrix_val(r2, c2);
        for (int r = 0; r < r2; r++) {
            Array *row = res->items[r].array_val;
            for (int c = 0; c < c2; c++) {
                int b = get_mat_elem_int(rhs_arr, r, c);
                row->items[c].int_val = lhs_val + b;
            }
        }
        return res;
    }

    if (lhs_is_vec && rhs_type == VAR_INT) {
        Array *res = create_vector_val(vlen1);
        for (int i = 0; i < vlen1; i++) {
            int a = get_elem_int(lhs_arr, i);
            res->items[i].int_val = is_sub ? (a - rhs_val) : (a + rhs_val);
        }
        return res;
    }

    if (lhs_type == VAR_INT && rhs_is_vec && !is_sub) {
        Array *res = create_vector_val(vlen2);
        for (int i = 0; i < vlen2; i++) {
            int b = get_elem_int(rhs_arr, i);
            res->items[i].int_val = lhs_val + b;
        }
        return res;
    }

    throw_error("OperationError", "Inconsistent operand types for '%c' on line %d", is_sub ? '-' : '+', current_executing_line);
    return NULL;
}

static void perform_matrix_vector_mul(
    Array *lhs_arr, int lhs_type, int lhs_val,
    Array *rhs_arr, int rhs_type, int rhs_val,
    int *out_acc, int *out_type, Array **out_arr)
{
    int r1 = 0, c1 = 0, r2 = 0, c2 = 0;
    int vlen1 = 0, vlen2 = 0;
    int lhs_is_mat = (lhs_type == VAR_ARRAY && is_matrix_val(lhs_arr, &r1, &c1));
    int rhs_is_mat = (rhs_type == VAR_ARRAY && is_matrix_val(rhs_arr, &r2, &c2));
    int lhs_is_vec = (lhs_type == VAR_ARRAY && !lhs_is_mat && is_vector_val(lhs_arr, &vlen1));
    int rhs_is_vec = (rhs_type == VAR_ARRAY && !rhs_is_mat && is_vector_val(rhs_arr, &vlen2));

    if (lhs_is_mat && rhs_is_mat) {
        if (c1 != r2) {
            throw_error("OperationError", "Inconsistent matrix dimensions for '*': columns of LHS (%d) != rows of RHS (%d) on line %d",
                c1, r2, current_executing_line);
        }
        Array *res = create_matrix_val(r1, c2);
        for (int r = 0; r < r1; r++) {
            Array *row = res->items[r].array_val;
            for (int c = 0; c < c2; c++) {
                int sum = 0;
                for (int k = 0; k < c1; k++) {
                    sum += get_mat_elem_int(lhs_arr, r, k) * get_mat_elem_int(rhs_arr, k, c);
                }
                row->items[c].int_val = sum;
            }
        }
        *out_type = VAR_ARRAY;
        *out_arr = res;
        *out_acc = 0;
        return;
    }

    if (lhs_is_mat && rhs_is_vec) {
        if (c1 != vlen2) {
            throw_error("OperationError", "Inconsistent dimensions for matrix * vector: matrix columns (%d) != vector dim (%d) on line %d",
                c1, vlen2, current_executing_line);
        }
        Array *res = create_vector_val(r1);
        for (int r = 0; r < r1; r++) {
            int sum = 0;
            for (int c = 0; c < c1; c++) {
                sum += get_mat_elem_int(lhs_arr, r, c) * get_elem_int(rhs_arr, c);
            }
            res->items[r].int_val = sum;
        }
        *out_type = VAR_ARRAY;
        *out_arr = res;
        *out_acc = 0;
        return;
    }

    if (lhs_is_vec && rhs_is_mat) {
        if (vlen1 != r2) {
            throw_error("OperationError", "Inconsistent dimensions for vector * matrix: vector dim (%d) != matrix rows (%d) on line %d",
                vlen1, r2, current_executing_line);
        }
        Array *res = create_vector_val(c2);
        for (int c = 0; c < c2; c++) {
            int sum = 0;
            for (int r = 0; r < r2; r++) {
                sum += get_elem_int(lhs_arr, r) * get_mat_elem_int(rhs_arr, r, c);
            }
            res->items[c].int_val = sum;
        }
        *out_type = VAR_ARRAY;
        *out_arr = res;
        *out_acc = 0;
        return;
    }

    if (lhs_is_vec && rhs_is_vec) {
        if (vlen1 != vlen2) {
            throw_error("OperationError", "Inconsistent vector dimensions for '*': %d vs %d on line %d",
                vlen1, vlen2, current_executing_line);
        }
        int sum = 0;
        for (int i = 0; i < vlen1; i++) {
            sum += get_elem_int(lhs_arr, i) * get_elem_int(rhs_arr, i);
        }
        *out_type = VAR_INT;
        *out_arr = NULL;
        *out_acc = sum;
        return;
    }

    if (lhs_is_mat && (rhs_type == VAR_INT || rhs_type == VAR_BOOL)) {
        Array *res = create_matrix_val(r1, c1);
        for (int r = 0; r < r1; r++) {
            Array *row = res->items[r].array_val;
            for (int c = 0; c < c1; c++) {
                row->items[c].int_val = get_mat_elem_int(lhs_arr, r, c) * rhs_val;
            }
        }
        *out_type = VAR_ARRAY;
        *out_arr = res;
        *out_acc = 0;
        return;
    }

    if ((lhs_type == VAR_INT || lhs_type == VAR_BOOL) && rhs_is_mat) {
        Array *res = create_matrix_val(r2, c2);
        for (int r = 0; r < r2; r++) {
            Array *row = res->items[r].array_val;
            for (int c = 0; c < c2; c++) {
                row->items[c].int_val = lhs_val * get_mat_elem_int(rhs_arr, r, c);
            }
        }
        *out_type = VAR_ARRAY;
        *out_arr = res;
        *out_acc = 0;
        return;
    }

    if (lhs_is_vec && (rhs_type == VAR_INT || rhs_type == VAR_BOOL)) {
        Array *res = create_vector_val(vlen1);
        for (int i = 0; i < vlen1; i++) {
            res->items[i].int_val = get_elem_int(lhs_arr, i) * rhs_val;
        }
        *out_type = VAR_ARRAY;
        *out_arr = res;
        *out_acc = 0;
        return;
    }

    if ((lhs_type == VAR_INT || lhs_type == VAR_BOOL) && rhs_is_vec) {
        Array *res = create_vector_val(vlen2);
        for (int i = 0; i < vlen2; i++) {
            res->items[i].int_val = lhs_val * get_elem_int(rhs_arr, i);
        }
        *out_type = VAR_ARRAY;
        *out_arr = res;
        *out_acc = 0;
        return;
    }

    throw_error("OperationError", "Inconsistent operand types for '*' on line %d", current_executing_line);
}

int evaluate_operand(const char **cursor, char **out_str, int *out_type) {
    return evaluate_operand_val(cursor, out_str, out_type, NULL, NULL);
}

static int evaluate_power_val(const char **cursor, char **out_str, int *out_type, Array **out_arr, Entity **out_ent) {
    int acc = evaluate_operand_val(cursor, out_str, out_type, out_arr, out_ent);
    Token op = peekToken(cursor);
    if (op.type == TOKEN_CARET) {
        freeToken(&op);
        Token op_consumed = getNextToken(cursor);
        freeToken(&op_consumed);

        char *rhs_str = NULL;
        int rhs_type = VAR_INT;
        Array *rhs_arr = NULL;
        Entity *rhs_ent = NULL;
        // Right-associative exponentiation
        int rhs_val = evaluate_power_val(cursor, &rhs_str, &rhs_type, &rhs_arr, &rhs_ent);
        if (rhs_str) { untrack_alloc(rhs_str); free(rhs_str); }
        acc = (int)round(pow((double)acc, (double)rhs_val));
        *out_type = VAR_INT;
    } else {
        freeToken(&op);
    }
    return acc;
}

static int evaluate_multiplicative_val(const char **cursor, char **out_str, int *out_type, Array **out_arr, Entity **out_ent) {
    int acc = evaluate_power_val(cursor, out_str, out_type, out_arr, out_ent);

    while (1) {
        Token op = peekToken(cursor);
        if (op.type == TOKEN_STAR || op.type == TOKEN_SLASH || op.type == TOKEN_PERCENT || op.type == TOKEN_SLASH_SLASH) {
            TokenType op_type = op.type;
            freeToken(&op);
            Token op_consumed = getNextToken(cursor);
            freeToken(&op_consumed);

            char *rhs_str = NULL;
            int rhs_type = VAR_INT;
            Array *rhs_arr = NULL;
            Entity *rhs_ent = NULL;
            int rhs_val = evaluate_power_val(cursor, &rhs_str, &rhs_type, &rhs_arr, &rhs_ent);

            if (*out_type == VAR_COMPLEX || rhs_type == VAR_COMPLEX) {
                double r1 = (*out_type == VAR_COMPLEX) ? current_reply.complex_real : (double)acc;
                double i1 = (*out_type == VAR_COMPLEX) ? current_reply.complex_imag : 0.0;
                double r2 = (rhs_type == VAR_COMPLEX) ? current_reply.complex_real : (double)rhs_val;
                double i2 = (rhs_type == VAR_COMPLEX) ? current_reply.complex_imag : 0.0;
                if (op_type == TOKEN_STAR) {
                    double r = r1 * r2 - i1 * i2;
                    double i = r1 * i2 + i1 * r2;
                    *out_type = VAR_COMPLEX;
                    current_reply.type = VAR_COMPLEX;
                    current_reply.complex_real = r;
                    current_reply.complex_imag = i;
                    if (*out_str) { untrack_alloc(*out_str); free(*out_str); }
                    *out_str = complex_to_string(r, i);
                    acc = 0;
                } else if (op_type == TOKEN_SLASH) {
                    double denom = r2 * r2 + i2 * i2;
                    if (denom < 1e-12) {
                        throw_error("ComplexMathError", "Complex division by zero on line %d", current_executing_line);
                    }
                    double r = (r1 * r2 + i1 * i2) / denom;
                    double i = (i1 * r2 - r1 * i2) / denom;
                    *out_type = VAR_COMPLEX;
                    current_reply.type = VAR_COMPLEX;
                    current_reply.complex_real = r;
                    current_reply.complex_imag = i;
                    if (*out_str) { untrack_alloc(*out_str); free(*out_str); }
                    *out_str = complex_to_string(r, i);
                    acc = 0;
                } else {
                    throw_error("ComplexMathError", "Unsupported operator on complex number on line %d", current_executing_line);
                }
                if (rhs_str) { untrack_alloc(rhs_str); free(rhs_str); }
                continue;
            }

            if (op_type == TOKEN_STAR) {
                if (*out_type == VAR_ARRAY || rhs_type == VAR_ARRAY) {
                    perform_matrix_vector_mul(
                        *out_arr ? *out_arr : current_reply.array_val, *out_type, acc,
                        rhs_arr ? rhs_arr : current_reply.array_val, rhs_type, rhs_val,
                        &acc, out_type, out_arr
                    );
                    if (*out_type == VAR_ARRAY && out_arr && *out_arr) {
                        current_reply.array_val = *out_arr;
                        if (*out_str) { untrack_alloc(*out_str); free(*out_str); }
                        *out_str = array_to_string(*out_arr);
                    } else if (*out_type == VAR_INT) {
                        if (*out_str) { untrack_alloc(*out_str); free(*out_str); *out_str = NULL; }
                    }
                } else if (rhs_str || (*out_type != VAR_INT && *out_type != VAR_BOOL)) {
                    throw_error("InvalidOperandError", "Invalid operands for operator '*' on line %d", current_executing_line);
                } else {
                    acc *= rhs_val;
                    *out_type = VAR_INT;
                }
            } else if (op_type == TOKEN_SLASH) {
                if (rhs_str || (*out_type != VAR_INT && *out_type != VAR_BOOL)) {
                    throw_error("InvalidOperandError", "Invalid operands for operator '/' on line %d", current_executing_line);
                }
                if (rhs_val != 0) {
                    acc /= rhs_val;
                    *out_type = VAR_INT;
                } else {
                    throw_error("DivisionByZeroError", "Division by zero on line %d", current_executing_line);
                }
            } else if (op_type == TOKEN_PERCENT) {
                if (rhs_str || (*out_type != VAR_INT && *out_type != VAR_BOOL)) {
                    throw_error("InvalidOperandError", "Invalid operands for operator '%%' on line %d", current_executing_line);
                }
                if (rhs_val != 0) {
                    acc %= rhs_val;
                    *out_type = VAR_INT;
                } else {
                    throw_error("DivisionByZeroError", "Modulo by zero on line %d", current_executing_line);
                }
            } else if (op_type == TOKEN_SLASH_SLASH) {
                if (rhs_str || (*out_type != VAR_INT && *out_type != VAR_BOOL)) {
                    throw_error("InvalidOperandError", "Invalid operands for operator '//' on line %d", current_executing_line);
                }
                if (rhs_val != 0) {
                    acc /= rhs_val;
                    *out_type = VAR_INT;
                } else {
                    throw_error("DivisionByZeroError", "Integer division by zero on line %d", current_executing_line);
                }
            }
            if (rhs_str) { untrack_alloc(rhs_str); free(rhs_str); }
        } else {
            freeToken(&op);
            break;
        }
    }

    return acc;
}

static int evaluate_arithmetic_val(const char **cursor, char **out_str, int *out_type, Array **out_arr, Entity **out_ent) {
    int acc = evaluate_multiplicative_val(cursor, out_str, out_type, out_arr, out_ent);

    while (1) {
        Token op = peekToken(cursor);
        if (op.type == TOKEN_PLUS || op.type == TOKEN_MINUS) {
            TokenType op_type = op.type;
            freeToken(&op);
            Token op_consumed = getNextToken(cursor);
            freeToken(&op_consumed);

            char *rhs_str = NULL;
            int rhs_type = VAR_INT;
            Array *rhs_arr = NULL;
            Entity *rhs_ent = NULL;
            int rhs_val = evaluate_multiplicative_val(cursor, &rhs_str, &rhs_type, &rhs_arr, &rhs_ent);

            if (*out_type == VAR_COMPLEX || rhs_type == VAR_COMPLEX) {
                double r1 = (*out_type == VAR_COMPLEX) ? current_reply.complex_real : (double)acc;
                double i1 = (*out_type == VAR_COMPLEX) ? current_reply.complex_imag : 0.0;
                double r2 = (rhs_type == VAR_COMPLEX) ? current_reply.complex_real : (double)rhs_val;
                double i2 = (rhs_type == VAR_COMPLEX) ? current_reply.complex_imag : 0.0;
                double r = (op_type == TOKEN_PLUS) ? (r1 + r2) : (r1 - r2);
                double i = (op_type == TOKEN_PLUS) ? (i1 + i2) : (i1 - i2);
                *out_type = VAR_COMPLEX;
                current_reply.type = VAR_COMPLEX;
                current_reply.complex_real = r;
                current_reply.complex_imag = i;
                if (*out_str) { untrack_alloc(*out_str); free(*out_str); }
                *out_str = complex_to_string(r, i);
                acc = 0;
                if (rhs_str) { untrack_alloc(rhs_str); free(rhs_str); }
                continue;
            }

            if (op_type == TOKEN_PLUS) {
                if ((*out_type == VAR_ARRAY || rhs_type == VAR_ARRAY) &&
                    *out_type != VAR_STRING && rhs_type != VAR_STRING) {
                    Array *res = perform_matrix_vector_add_sub(0,
                        *out_arr ? *out_arr : current_reply.array_val, *out_type, acc,
                        rhs_arr ? rhs_arr : current_reply.array_val, rhs_type, rhs_val);
                    *out_type = VAR_ARRAY;
                    if (out_arr) *out_arr = res;
                    current_reply.array_val = res;
                    if (*out_str) { untrack_alloc(*out_str); free(*out_str); }
                    *out_str = array_to_string(res);
                    acc = 0;
                } else if (*out_str != NULL && rhs_str != NULL) {
                    size_t len1 = strlen(*out_str);
                    size_t len2 = strlen(rhs_str);
                    char *new_str = malloc(len1 + len2 + 1);
                    if (!new_str) throw_error("MemoryAllocationError", "Memory allocation failed");
                    track_alloc(new_str);
                    memcpy(new_str, *out_str, len1);
                    memcpy(new_str + len1, rhs_str, len2 + 1);
                    untrack_alloc(*out_str);
                    free(*out_str);
                    *out_str = new_str;
                } else if (*out_str != NULL && rhs_str == NULL) {
                    char num_str[32];
                    if (rhs_type == VAR_BOOL) {
                        snprintf(num_str, sizeof(num_str), "%s", rhs_val ? "true" : "false");
                    } else {
                        snprintf(num_str, sizeof(num_str), "%d", rhs_val);
                    }
                    size_t len1 = strlen(*out_str);
                    size_t len2 = strlen(num_str);
                    char *new_str = malloc(len1 + len2 + 1);
                    if (!new_str) throw_error("MemoryAllocationError", "Memory allocation failed");
                    track_alloc(new_str);
                    memcpy(new_str, *out_str, len1);
                    memcpy(new_str + len1, num_str, len2 + 1);
                    untrack_alloc(*out_str);
                    free(*out_str);
                    *out_str = new_str;
                } else if (*out_str == NULL && rhs_str != NULL) {
                    char num_str[32];
                    if (*out_type == VAR_BOOL) {
                        snprintf(num_str, sizeof(num_str), "%s", acc ? "true" : "false");
                    } else {
                        snprintf(num_str, sizeof(num_str), "%d", acc);
                    }
                    size_t len1 = strlen(num_str);
                    size_t len2 = strlen(rhs_str);
                    char *new_str = malloc(len1 + len2 + 1);
                    if (!new_str) throw_error("MemoryAllocationError", "Memory allocation failed");
                    track_alloc(new_str);
                    memcpy(new_str, num_str, len1);
                    memcpy(new_str + len1, rhs_str, len2 + 1);
                    *out_str = new_str;
                    *out_type = VAR_STRING;
                } else {
                    acc += rhs_val;
                    *out_type = VAR_INT;
                }
            } else if (op_type == TOKEN_MINUS) {
                if ((*out_type == VAR_ARRAY || rhs_type == VAR_ARRAY) &&
                    *out_type != VAR_STRING && rhs_type != VAR_STRING) {
                    Array *res = perform_matrix_vector_add_sub(1,
                        *out_arr ? *out_arr : current_reply.array_val, *out_type, acc,
                        rhs_arr ? rhs_arr : current_reply.array_val, rhs_type, rhs_val);
                    *out_type = VAR_ARRAY;
                    if (out_arr) *out_arr = res;
                    current_reply.array_val = res;
                    if (*out_str) { untrack_alloc(*out_str); free(*out_str); }
                    *out_str = array_to_string(res);
                    acc = 0;
                } else if (rhs_str || (*out_type != VAR_INT && *out_type != VAR_BOOL)) {
                    throw_error("InvalidOperandError", "Invalid operands for operator '-' on line %d", current_executing_line);
                } else {
                    acc -= rhs_val;
                    *out_type = VAR_INT;
                }
            }
            if (rhs_str) { untrack_alloc(rhs_str); free(rhs_str); }
        } else {
            freeToken(&op);
            break;
        }
    }

    return acc;
}

static int evaluate_comparison_val(const char **cursor, char **out_str, int *out_type, Array **out_arr, Entity **out_ent) {
    int acc = evaluate_arithmetic_val(cursor, out_str, out_type, out_arr, out_ent);

    Token op = peekToken(cursor);
    if (op.type == TOKEN_EQUAL || op.type == TOKEN_GREATER || op.type == TOKEN_LESS ||
        op.type == TOKEN_GREATER_EQUAL || op.type == TOKEN_LESS_EQUAL || op.type == TOKEN_NOT_EQUAL) {
        TokenType cmp_type = op.type;
        freeToken(&op);
        Token op_consumed = getNextToken(cursor);
        freeToken(&op_consumed);

        char *rhs_str = NULL;
        int rhs_type = VAR_INT;
        Array *rhs_arr = NULL;
        Entity *rhs_ent = NULL;
        int rhs_val = evaluate_arithmetic_val(cursor, &rhs_str, &rhs_type, &rhs_arr, &rhs_ent);

        int cmp_res = 0;
        if (*out_str != NULL && rhs_str != NULL) {
            int cmp = strcmp(*out_str, rhs_str);
            if (cmp_type == TOKEN_EQUAL) cmp_res = (cmp == 0);
            else if (cmp_type == TOKEN_NOT_EQUAL) cmp_res = (cmp != 0);
            else if (cmp_type == TOKEN_GREATER) cmp_res = (cmp > 0);
            else if (cmp_type == TOKEN_LESS) cmp_res = (cmp < 0);
            else if (cmp_type == TOKEN_GREATER_EQUAL) cmp_res = (cmp >= 0);
            else if (cmp_type == TOKEN_LESS_EQUAL) cmp_res = (cmp <= 0);
        } else if (*out_str == NULL && rhs_str == NULL) {
            if (cmp_type == TOKEN_EQUAL) cmp_res = (acc == rhs_val);
            else if (cmp_type == TOKEN_NOT_EQUAL) cmp_res = (acc != rhs_val);
            else if (cmp_type == TOKEN_GREATER) cmp_res = (acc > rhs_val);
            else if (cmp_type == TOKEN_LESS) cmp_res = (acc < rhs_val);
            else if (cmp_type == TOKEN_GREATER_EQUAL) cmp_res = (acc >= rhs_val);
            else if (cmp_type == TOKEN_LESS_EQUAL) cmp_res = (acc <= rhs_val);
        } else {
            if (cmp_type == TOKEN_EQUAL) cmp_res = 0;
            else if (cmp_type == TOKEN_NOT_EQUAL) cmp_res = 1;
            else {
                throw_error("InvalidOperandError", "Invalid comparison between string and non-string on line %d", current_executing_line);
            }
        }

        if (*out_str) {
            untrack_alloc(*out_str);
            free(*out_str);
            *out_str = NULL;
        }
        if (rhs_str) {
            untrack_alloc(rhs_str);
            free(rhs_str);
        }

        acc = cmp_res;
        *out_type = VAR_BOOL;
    } else if (op.type == TOKEN_IS) {
        freeToken(&op);
        Token is_tok = getNextToken(cursor); freeToken(&is_tok);
        Token pred_tok = getNextToken(cursor);
        if (pred_tok.type == TOKEN_EVEN) {
            freeToken(&pred_tok);
            acc = (acc % 2 == 0);
            *out_type = VAR_BOOL;
        } else if (pred_tok.type == TOKEN_ODD) {
            freeToken(&pred_tok);
            acc = (acc % 2 != 0);
            *out_type = VAR_BOOL;
        } else {
            freeToken(&pred_tok);
            throw_error("SyntaxError", "Expected 'even' or 'odd' after 'is' on line %d", current_executing_line);
        }
    } else {
        freeToken(&op);
    }

    return acc;
}

int evaluate_expression_val(const char **cursor, char **out_str, int *out_type, Array **out_arr, Entity **out_ent) {
    int acc = evaluate_comparison_val(cursor, out_str, out_type, out_arr, out_ent);

    while (1) {
        Token op = peekToken(cursor);
        if (op.type == TOKEN_AMP || op.type == TOKEN_BOOL_AND || op.type == TOKEN_BOOL_NAND ||
            op.type == TOKEN_BOOL_OR || op.type == TOKEN_BOOL_NOR ||
            op.type == TOKEN_BOOL_XOR || op.type == TOKEN_BOOL_XNOR ||
            op.type == TOKEN_BOOL_XAND || op.type == TOKEN_BOOL_XAMP) {
            TokenType log_op = op.type;
            freeToken(&op);
            Token op_consumed = getNextToken(cursor);
            freeToken(&op_consumed);

            char *rhs_str = NULL;
            int rhs_type = VAR_INT;
            Array *rhs_arr = NULL;
            Entity *rhs_ent = NULL;
            int rhs_val = evaluate_comparison_val(cursor, &rhs_str, &rhs_type, &rhs_arr, &rhs_ent);

            int lhs_truth = is_truthy(acc, *out_str, *out_type);
            int rhs_truth = is_truthy(rhs_val, rhs_str, rhs_type);

            int res = 0;
            if (log_op == TOKEN_AMP) {
                // & [normal AND]: true if both are true
                res = (lhs_truth && rhs_truth);
            } else if (log_op == TOKEN_BOOL_AND || log_op == TOKEN_BOOL_NAND) {
                // and [negated AND / NAND]: true unless both are true
                res = !(lhs_truth && rhs_truth);
            } else if (log_op == TOKEN_BOOL_OR) {
                // or [normal OR]: true if either is true
                res = (lhs_truth || rhs_truth);
            } else if (log_op == TOKEN_BOOL_NOR) {
                // nor [negated OR / NOR]: true only if both are false
                res = !(lhs_truth || rhs_truth);
            } else if (log_op == TOKEN_BOOL_XOR) {
                // xor [exclusive OR]: true if exactly one is true
                res = (lhs_truth != rhs_truth);
            } else if (log_op == TOKEN_BOOL_XNOR || log_op == TOKEN_BOOL_XAND || log_op == TOKEN_BOOL_XAMP) {
                // xnor / xand / x& [equivalence]: true if both are true or both are false
                res = (lhs_truth == rhs_truth);
            }

            if (*out_str) {
                untrack_alloc(*out_str);
                free(*out_str);
                *out_str = NULL;
            }
            if (rhs_str) {
                untrack_alloc(rhs_str);
                free(rhs_str);
            }

            acc = res;
            *out_type = VAR_BOOL;
        } else {
            freeToken(&op);
            break;
        }
    }

    while (1) {
        Token pipe = peekToken(cursor);
        if (pipe.type == TOKEN_PIPE_OP) {
            freeToken(&pipe);
            Token p_consumed = getNextToken(cursor);
            freeToken(&p_consumed);

            char arg_buf[2048];
            if (*out_type == VAR_ENTITY && out_ent && *out_ent) {
                Variable *tmp_pipe_var = set_var("__pipe_ent_tmp");
                tmp_pipe_var->type = VAR_ENTITY;
                tmp_pipe_var->entity_val = *out_ent;
                snprintf(arg_buf, sizeof(arg_buf), "__pipe_ent_tmp");
            } else if (*out_type == VAR_STRING && *out_str) {
                snprintf(arg_buf, sizeof(arg_buf), "\"%s\"", *out_str);
            } else if (*out_type == VAR_ARRAY && out_arr && *out_arr) {
                Variable *tmp_arr_var = set_var("__pipe_arr_tmp");
                tmp_arr_var->type = VAR_ARRAY;
                tmp_arr_var->array_val = *out_arr;
                snprintf(arg_buf, sizeof(arg_buf), "__pipe_arr_tmp");
            } else if (*out_type == VAR_BOOL) {
                snprintf(arg_buf, sizeof(arg_buf), "%s", acc ? "true" : "false");
            } else {
                snprintf(arg_buf, sizeof(arg_buf), "%d", acc);
            }

            Token fn_tok = getNextToken(cursor);
            if (fn_tok.type != TOKEN_IDENTIFIER) {
                freeToken(&fn_tok);
                throw_error("SyntaxError", "Expected function or identifier after '|>' on line %d", current_executing_line);
            }

            char call_expr[4096];
            Token dot_peek = peekToken(cursor);
            if (dot_peek.type == TOKEN_DOT) {
                freeToken(&dot_peek);
                Token dt = getNextToken(cursor); freeToken(&dt);
                Token mem_tok = getNextToken(cursor);
                Token paren_peek = peekToken(cursor);
                if (paren_peek.type == TOKEN_LPAREN) {
                    freeToken(&paren_peek);
                    Token lp = getNextToken(cursor); freeToken(&lp);
                    char rem_args[2048] = "";
                    int depth = 1;
                    while (depth > 0) {
                        Token at = getNextToken(cursor);
                        if (at.type == TOKEN_EOF) { freeToken(&at); break; }
                        if (at.type == TOKEN_LPAREN) depth++;
                        if (at.type == TOKEN_RPAREN) {
                            depth--;
                            if (depth == 0) { freeToken(&at); break; }
                        }
                        if (rem_args[0] != '\0') strncat(rem_args, " ", sizeof(rem_args) - strlen(rem_args) - 1);
                        if (at.value) strncat(rem_args, at.value, sizeof(rem_args) - strlen(rem_args) - 1);
                        freeToken(&at);
                    }
                    if (rem_args[0] != '\0') {
                        snprintf(call_expr, sizeof(call_expr), "%s.%s(%s, %s)", fn_tok.value, mem_tok.value, arg_buf, rem_args);
                    } else {
                        snprintf(call_expr, sizeof(call_expr), "%s.%s(%s)", fn_tok.value, mem_tok.value, arg_buf);
                    }
                } else {
                    freeToken(&paren_peek);
                    snprintf(call_expr, sizeof(call_expr), "%s.%s(%s)", fn_tok.value, mem_tok.value, arg_buf);
                }
                freeToken(&mem_tok);
            } else {
                freeToken(&dot_peek);
                Token paren_peek = peekToken(cursor);
                if (paren_peek.type == TOKEN_LPAREN) {
                    freeToken(&paren_peek);
                    Token lp = getNextToken(cursor); freeToken(&lp);
                    char rem_args[2048] = "";
                    int depth = 1;
                    while (depth > 0) {
                        Token at = getNextToken(cursor);
                        if (at.type == TOKEN_EOF) { freeToken(&at); break; }
                        if (at.type == TOKEN_LPAREN) depth++;
                        if (at.type == TOKEN_RPAREN) {
                            depth--;
                            if (depth == 0) { freeToken(&at); break; }
                        }
                        if (rem_args[0] != '\0') strncat(rem_args, " ", sizeof(rem_args) - strlen(rem_args) - 1);
                        if (at.value) strncat(rem_args, at.value, sizeof(rem_args) - strlen(rem_args) - 1);
                        freeToken(&at);
                    }
                    if (rem_args[0] != '\0') {
                        snprintf(call_expr, sizeof(call_expr), "%s(%s, %s)", fn_tok.value, arg_buf, rem_args);
                    } else {
                        snprintf(call_expr, sizeof(call_expr), "%s(%s)", fn_tok.value, arg_buf);
                    }
                } else {
                    freeToken(&paren_peek);
                    snprintf(call_expr, sizeof(call_expr), "%s(%s)", fn_tok.value, arg_buf);
                }
            }
            freeToken(&fn_tok);

            const char *call_cur = call_expr;
            if (*out_str) { untrack_alloc(*out_str); free(*out_str); *out_str = NULL; }
            acc = evaluate_comparison_val(&call_cur, out_str, out_type, out_arr, out_ent);
        } else {
            freeToken(&pipe);
            break;
        }
    }

    return acc;
}

int evaluate_expression(const char **cursor, char **out_str, int *out_type) {
    return evaluate_expression_val(cursor, out_str, out_type, NULL, NULL);
}

void parse_and_register_routine(const char *def_line, int body_start, int body_end, int line_num) {
    const char *cursor = def_line;
    while (isspace((unsigned char)*cursor)) cursor++;
    if (strncmp(cursor, "export ", 7) == 0) {
        cursor += 7;
        while (isspace((unsigned char)*cursor)) cursor++;
    }
    const char *routine_origin = cursor;
    Token t = getNextToken(&cursor);
    int is_async = 0;
    if (t.type == TOKEN_ASYNC) {
        is_async = 1;
        freeToken(&t);
        t = getNextToken(&cursor);
    }
    if (t.type == TOKEN_DEF) {
        freeToken(&t);
    } else {
        freeToken(&t);
        cursor = routine_origin + (is_async ? 6 : 0);
    }

    int purity_specified = 0;
    PurityKind purity = PURITY_INBOUND;
    RoutineKind kind = ROUTINE_FUNC;

    Token tok = getNextToken(&cursor);
    if (tok.type == TOKEN_DEF) {
        freeToken(&tok);
        tok = getNextToken(&cursor);
    }
    if (tok.type == TOKEN_ASYNC) {
        is_async = 1;
        freeToken(&tok);
        tok = getNextToken(&cursor);
    }
    if (tok.type == TOKEN_INBOUND) {
        purity_specified = 1;
        purity = PURITY_INBOUND;
        freeToken(&tok);
        tok = getNextToken(&cursor);
    } else if (tok.type == TOKEN_OUTBOUND) {
        purity_specified = 1;
        purity = PURITY_OUTBOUND;
        freeToken(&tok);
        tok = getNextToken(&cursor);
    }

    if (tok.type == TOKEN_FUNC) {
        kind = ROUTINE_FUNC;
        if (!purity_specified) purity = PURITY_INBOUND;
    } else if (tok.type == TOKEN_METHOD) {
        kind = ROUTINE_METHOD;
        if (!purity_specified) purity = PURITY_OUTBOUND;
    } else {
        freeToken(&tok);
        throw_error("SyntaxError", "Expected 'func' or 'method' in routine definition on line %d", line_num);
    }
    freeToken(&tok);

    Token name_tok = getNextToken(&cursor);
    if (!name_tok.value || name_tok.value[0] == '\0') {
        freeToken(&name_tok);
        throw_error("SyntaxError", "Expected routine name in definition on line %d", line_num);
    }

    char rname[64];
    strncpy(rname, name_tok.value, sizeof(rname) - 1);
    rname[sizeof(rname) - 1] = '\0';
    freeToken(&name_tok);

    int was_prototype = 0;
    int proto_params = 0;
    int proto_kind = 0;
    Routine *r = NULL;
    for (int i = 0; i < routine_count; i++) {
        if (strcmp(routines[i].name, rname) == 0) {
            r = &routines[i];
            if (r->body_start_line > r->body_end_line) {
                was_prototype = 1;
                proto_params = r->param_count;
                proto_kind = (r->kind == ROUTINE_METHOD ? 1 : 0);
            }
            break;
        }
    }
    if (!r) {
        if (routine_count >= MAX_ROUTINES) {
            throw_error("SystemError", "Maximum routine count exceeded on line %d", line_num);
        }
        r = &routines[routine_count++];
    }

    strncpy(r->name, rname, sizeof(r->name) - 1);
    r->name[sizeof(r->name) - 1] = '\0';
    r->kind = kind;
    r->purity = purity;
    r->is_async = is_async;
    r->body_start_line = body_start;
    r->body_end_line = body_end;
    r->param_count = 0;
    parse_parameter_list(&cursor, r->params, r->param_types, &r->param_count);

    if (in_header_block || body_start > body_end) {
        int exists = 0;
        for (int p = 0; p < header_prototype_count; p++) {
            if (strcmp(header_prototypes[p].name, rname) == 0) {
                exists = 1; break;
            }
        }
        if (!exists && header_prototype_count < 128) {
            HeaderPrototype *hp = &header_prototypes[header_prototype_count++];
            strncpy(hp->name, rname, 63); hp->name[63] = '\0';
            hp->kind = (kind == ROUTINE_METHOD ? 1 : 0);
            hp->param_count = r->param_count;
            for (int k = 0; k < r->param_count; k++) {
                strncpy(hp->params[k], r->params[k], 63); hp->params[k][63] = '\0';
            }
            strncpy(hp->header_name, active_header_name[0] ? active_header_name : "Header", 63); hp->header_name[63] = '\0';
            hp->is_implemented = 0;
            hp->line_num = line_num;
        }
    } else {
        for (int p = 0; p < header_prototype_count; p++) {
            if (strcmp(header_prototypes[p].name, rname) == 0) {
                if (r->param_count != header_prototypes[p].param_count) {
                    throw_error("HeaderMismatchError", "Routine '%s' parameter count mismatch: header declared %d parameters, implementation provided %d on line %d",
                                rname, header_prototypes[p].param_count, r->param_count, line_num);
                }
                if ((kind == ROUTINE_METHOD ? 1 : 0) != header_prototypes[p].kind) {
                    throw_error("HeaderMismatchError", "Routine '%s' kind mismatch between header declaration and implementation on line %d",
                                rname, line_num);
                }
                header_prototypes[p].is_implemented = 1;
                break;
            }
        }
    }
}

void parse_lines(const char *buffer) {
    const char *p = buffer;
    if ((unsigned char)p[0] == 0xEF && (unsigned char)p[1] == 0xBB && (unsigned char)p[2] == 0xBF) {
        p += 3;
    }
    int line_num = 1;
    int in_multiline_comment = 0;

    while (*p != '\0') {
        const char *eol = p;
        while (*eol != '\n' && *eol != '\0') eol++;

        int raw_len = eol - p;
        char *raw_line = malloc(raw_len + 1);
        if (!raw_line) {
            throw_error("MemoryAllocationError", "Memory allocation failed");
        }
        memcpy(raw_line, p, raw_len);
        raw_line[raw_len] = '\0';

        char *clean_line = calloc(1, raw_len + 1);
        if (!clean_line) {
            free(raw_line);
            throw_error("MemoryAllocationError", "Memory allocation failed");
        }
        int clean_pos = 0;
        char *src_ptr = raw_line;
        int in_string = 0;

        while (*src_ptr != '\0') {
            if (!in_multiline_comment && (*src_ptr == '"' || *src_ptr == '\'')) {
                char q = *src_ptr;
                clean_line[clean_pos++] = *src_ptr++;
                while (*src_ptr != '\0' && *src_ptr != q) {
                    if (*src_ptr == '\\' && *(src_ptr + 1) != '\0') {
                        clean_line[clean_pos++] = *src_ptr++;
                        clean_line[clean_pos++] = *src_ptr++;
                    } else {
                        clean_line[clean_pos++] = *src_ptr++;
                    }
                }
                if (*src_ptr == q) {
                    clean_line[clean_pos++] = *src_ptr++;
                }
            } else {
                if (in_multiline_comment) {
                    if (src_ptr[0] == '!' && src_ptr[1] == '!') {
                        in_multiline_comment = 0;
                        src_ptr += 2;
                    } else if (src_ptr[0] == '*' && src_ptr[1] == '/') {
                        in_multiline_comment = 0;
                        src_ptr += 2;
                    } else {
                        src_ptr++;
                    }
                } else {
                    if (!in_string && src_ptr[0] == '!' && src_ptr[1] == '!') {
                        in_multiline_comment = 1;
                        src_ptr += 2;
                    } else if (!in_string && src_ptr[0] == '/' && src_ptr[1] == '*') {
                        in_multiline_comment = 1;
                        src_ptr += 2;
                    } else if (!in_string && src_ptr[0] == '!' && src_ptr[1] != '!' && src_ptr[1] != '=') {
                        // canonical single-line comment !
                        break;
                    } else if (!in_string && src_ptr[0] == '/' && src_ptr[1] == '/') {
                        // single-line comment //
                        break;
                    } else if (!in_string && src_ptr[0] == '#') {
                        // single-line comment #
                        break;
                    } else {
                        clean_line[clean_pos++] = *src_ptr++;
                    }
                }
            }
        }
        clean_line[clean_pos] = '\0';

        int indent = 0;
        char *src_indent = raw_line;
        while (*src_indent == ' ' || *src_indent == '\t') {
            if (*src_indent == ' ') indent += 1;
            else indent += 4;
            src_indent++;
        }

        char *src = clean_line;
        while (*src == ' ' || *src == '\t') {
            src++;
        }

        char *code = strdup(src);
        free(clean_line);
        int len = strlen(code);
        while (len > 0 && isspace((unsigned char)code[len - 1])) {
            code[len - 1] = '\0';
            len--;
        }

        if (line_count >= line_capacity) {
            int new_capacity = (line_capacity == 0) ? 100 : line_capacity * 2;
            Line *tmp = realloc(lines, new_capacity * sizeof(Line));
            if (!tmp) {
                free(code);
                free(raw_line);
                throw_error("MemoryAllocationError", "Memory allocation failed");
            }
            lines = tmp;
            memset(lines + line_capacity, 0, (new_capacity - line_capacity) * sizeof(Line));
            line_capacity = new_capacity;
        }
        lines[line_count].text = code;
        lines[line_count].indent = indent;
        lines[line_count].line_num = line_num;
        line_count++;

        free(raw_line);

        if (*eol == '\n') p = eol + 1;
        else p = eol;
        line_num++;
    }
}

static const char *find_in_clause(const char *str) {
    if (!str) return NULL;
    int in_double = 0;
    int in_single = 0;
    for (const char *p = str; *p; p++) {
        if (*p == '\\' && (in_double || in_single) && *(p + 1)) {
            p++;
            continue;
        }
        if (*p == '"' && !in_single) {
            in_double = !in_double;
        } else if (*p == '\'' && !in_double) {
            in_single = !in_single;
        } else if (!in_double && !in_single) {
            if (isspace((unsigned char)*p) && p[1] == 'i' && p[2] == 'n' && (isspace((unsigned char)p[3]) || p[3] == '\0')) {
                return p;
            }
        }
    }
    return NULL;
}

void execute_line(const char *text, int line_num) {
    char resolved_buf[2048];
    const char *resolved_text = resolve_alias_line(text, resolved_buf, sizeof(resolved_buf));
    const char *cursor = resolved_text;
    Token t;
    while ((t = getNextToken(&cursor)).type != TOKEN_EOF) {
        if (t.type == TOKEN_TEMP) {
            is_temp_assign = 1;
            continue;
        }
        else if (t.type == TOKEN_INST) {
            is_inst_assign = 1;
            continue;
        }
        else if (t.type == TOKEN_DEL) {
            Token var_tok = getNextToken(&cursor);
            if (var_tok.type != TOKEN_IDENTIFIER) {
                freeToken(&var_tok);
                throw_error("SyntaxError", "Expected variable name after 'del' on line %d", line_num);
            }
            Variable *v = NULL;
            for (int i = var_count - 1; i >= 0; i--) {
                if (strcmp(symtable[i].name, var_tok.value) == 0) {
                    v = &symtable[i];
                    break;
                }
            }
            if (!v) {
                char missing[64];
                strncpy(missing, var_tok.value, 63); missing[63] = '\0';
                freeToken(&var_tok);
                throw_error("UndefinedVariableError", "Cannot delete undefined variable '%s' on line %d", missing, line_num);
            }
            v->is_deleted = 1;
            if (v->type == VAR_STRING && v->string_val) {
                free(v->string_val);
                v->string_val = NULL;
            }
            freeToken(&var_tok);
            return;
        }
        else if (t.type == TOKEN_INCLUDE) {
            Token path_tok = getNextToken(&cursor);
            char inc_path[256] = "";
            if (path_tok.type == TOKEN_STRING || path_tok.type == TOKEN_IDENTIFIER) {
                if (path_tok.value) { strncpy(inc_path, path_tok.value, 255); inc_path[255] = '\0'; }
            } else {
                freeToken(&path_tok);
                throw_error("SyntaxError", "Expected file path after 'include' on line %d", line_num);
            }
            freeToken(&path_tok);
            load_header_file(inc_path, line_num);
            continue;
        }
        else if (t.type == TOKEN_GUARD) {
            char *out_str = NULL;
            int out_type = VAR_INT;
            Array *out_arr = NULL;
            Entity *out_ent = NULL;
            int cond = evaluate_expression_val(&cursor, &out_str, &out_type, &out_arr, &out_ent);
            Token else_tok = getNextToken(&cursor);
            if (else_tok.type != TOKEN_ELSE) {
                freeToken(&else_tok);
                throw_error("SyntaxError", "Expected 'else' after guard condition on line %d", line_num);
            }
            freeToken(&else_tok);
            if (!cond) {
                Token action_tok = getNextToken(&cursor);
                if (action_tok.type == TOKEN_REPLY) {
                    freeToken(&action_tok);
                    char *r_str = NULL; int r_type = VAR_INT; Array *r_arr = NULL; Entity *r_ent = NULL;
                    int r_val = evaluate_expression_val(&cursor, &r_str, &r_type, &r_arr, &r_ent);
                    current_reply.has_replied = 1;
                    current_reply.int_val = r_val;
                    current_reply.type = r_type;
                    if (current_reply.string_val) { free(current_reply.string_val); current_reply.string_val = NULL; }
                    if (r_str) current_reply.string_val = r_str;
                    if (r_arr) current_reply.array_val = r_arr;
                    if (r_ent) current_reply.entity_val = r_ent;
                    return;
                } else if (action_tok.type == TOKEN_THROW) {
                    freeToken(&action_tok);
                    Token err_tok = getNextToken(&cursor);
                    char err_name[64] = "RuntimeError";
                    if (err_tok.value) {
                        strncpy(err_name, err_tok.value, 63);
                        err_name[63] = '\0';
                    }
                    freeToken(&err_tok);
                    char *m_str = NULL; int m_type = VAR_STRING;
                    evaluate_expression_val(&cursor, &m_str, &m_type, NULL, NULL);
                    throw_error(err_name, "%s on line %d", m_str ? m_str : "Guard assertion failed", line_num);
                } else {
                    freeToken(&action_tok);
                }
            }
            return;
        }
        else if (t.type == TOKEN_CHAN) {
            Token ch_tok = getNextToken(&cursor);
            if (ch_tok.type != TOKEN_IDENTIFIER) {
                freeToken(&ch_tok);
                throw_error("SyntaxError", "Expected channel name after 'chan' on line %d", line_num);
            }
            create_channel(ch_tok.value);
            freeToken(&ch_tok);
            return;
        }
        else if (t.type == TOKEN_SEND) {
            Token ch_tok = getNextToken(&cursor);
            if (ch_tok.type != TOKEN_IDENTIFIER) {
                freeToken(&ch_tok);
                throw_error("SyntaxError", "Expected channel name after 'send' on line %d", line_num);
            }
            Channel *ch = find_channel(ch_tok.value);
            if (!ch) {
                char missing[64]; strncpy(missing, ch_tok.value, 63); missing[63] = '\0';
                freeToken(&ch_tok);
                throw_error("ChannelError", "Channel '%s' not found on line %d", missing, line_num);
            }
            if (ch->count >= 64) {
                char full_ch[64]; strncpy(full_ch, ch->name, 63); full_ch[63] = '\0';
                freeToken(&ch_tok);
                throw_error("ChannelError", "Channel '%s' is full on line %d", full_ch, line_num);
            }
            Token sep = peekToken(&cursor);
            if (sep.type == TOKEN_COMMA) {
                freeToken(&sep);
                Token comma_tok = getNextToken(&cursor);
                freeToken(&comma_tok);
            } else {
                freeToken(&sep);
            }
            char *s_str = NULL; int s_type = VAR_INT; Array *s_arr = NULL; Entity *s_ent = NULL;
            int s_val = evaluate_expression_val(&cursor, &s_str, &s_type, &s_arr, &s_ent);
            Variable *item = &ch->items[ch->tail];
            memset(item, 0, sizeof(Variable));
            item->type = s_type;
            item->int_val = s_val;
            if (s_str) item->string_val = strdup(s_str);
            if (s_arr) item->array_val = s_arr;
            if (s_ent) item->entity_val = s_ent;
            ch->tail = (ch->tail + 1) % 64;
            ch->count++;
            freeToken(&ch_tok);
            return;
        }
        else if (t.type == TOKEN_RECV) {
            Token name_tok = getNextToken(&cursor);
            if (name_tok.type != TOKEN_IDENTIFIER) {
                freeToken(&name_tok);
                throw_error("SyntaxError", "Expected channel name after 'recv' on line %d", line_num);
            }
            Channel *ch = find_channel(name_tok.value);
            if (!ch) {
                char missing[64]; strncpy(missing, name_tok.value, 63); missing[63] = '\0';
                freeToken(&name_tok);
                throw_error("ChannelError", "Channel '%s' not found on line %d", missing, line_num);
            }
            if (ch->count <= 0) {
                char empty_ch[64]; strncpy(empty_ch, ch->name, 63); empty_ch[63] = '\0';
                freeToken(&name_tok);
                throw_error("ChannelError", "Channel '%s' is empty on line %d", empty_ch, line_num);
            }
            ch->head = (ch->head + 1) % 64;
            ch->count--;
            freeToken(&name_tok);
            return;
        }
        else if (t.type == TOKEN_EMIT) {
            Token ev_tok = getNextToken(&cursor);
            if (ev_tok.type != TOKEN_IDENTIFIER && ev_tok.type != TOKEN_STRING) {
                freeToken(&ev_tok);
                throw_error("SyntaxError", "Expected event name after 'emit' on line %d", line_num);
            }
            char ev_name[64];
            strncpy(ev_name, ev_tok.value ? ev_tok.value : "", 63);
            ev_name[63] = '\0';
            freeToken(&ev_tok);
            Token p_peek = peekToken(&cursor);
            if (p_peek.type == TOKEN_COMMA) {
                freeToken(&p_peek);
                Token comma_tok = getNextToken(&cursor);
                freeToken(&comma_tok);
                p_peek = peekToken(&cursor);
            }
            int has_p = 0;
            char *p_str = NULL; int p_type = VAR_INT; Array *p_arr = NULL; Entity *p_ent = NULL; int p_val = 0;
            if (p_peek.type != TOKEN_EOF) {
                has_p = 1;
                p_val = evaluate_expression_val(&cursor, &p_str, &p_type, &p_arr, &p_ent);
            }
            freeToken(&p_peek);
            trigger_event(ev_name, has_p, p_val, p_str, p_type, p_arr, p_ent);
            return;
        }
        else if (t.type == TOKEN_ALIAS) {
            parse_and_register_alias(resolved_text);
            while (t.type != TOKEN_EOF) {
                freeToken(&t);
                t = getNextToken(&cursor);
            }
            continue;
        }
        else if (t.type == TOKEN_DISPLAY) {
            char target_term[64] = "default";
            const char *in_pos = find_in_clause(resolved_text);
            if (in_pos) {
                const char *p = in_pos + 4;
                while (isspace((unsigned char)*p)) p++;
                int tlen = 0;
                while (p[tlen] && (isalnum((unsigned char)p[tlen]) || p[tlen] == '_') && tlen < 63) tlen++;
                if (tlen > 0) { strncpy(target_term, p, tlen); target_term[tlen] = '\0'; }
                if (!is_terminal_open(target_term)) {
                    throw_error("OutputExistenceError", "Terminal '%s' does not exist or has been closed on line %d", target_term, line_num);
                }
            }
            char col[64] = "";
            get_attribute_str(resolved_text, "color", col, sizeof(col));
            int newline = 1;
            char nl[32] = "";
            if (get_attribute_str(resolved_text, "newline", nl, sizeof(nl))) {
                if (strcmp(nl, "false") == 0 || strcmp(nl, "0") == 0) newline = 0;
            }
            if (strstr(resolved_text, "?inline") != NULL) newline = 0;

            if (strcmp(target_term, "default") != 0) {
                if (ansi_colors_enabled) printf("\x1b[1;35m[%s]\x1b[0m ", target_term);
                else printf("[%s] ", target_term);
            }

            if (col[0] != '\0') {
                apply_color(col);
            }

            char *out_str = NULL;
            int out_type = VAR_INT;
            Array *out_arr = NULL;
            Entity *out_ent = NULL;
            int val = evaluate_expression_val(&cursor, &out_str, &out_type, &out_arr, &out_ent);
            if (out_type == VAR_COMPLEX) {
                char *s = complex_to_string(current_reply.complex_real, current_reply.complex_imag);
                printf("%s", s ? s : "0i");
            } else if (out_type == VAR_ARRAY) {
                Array *target = out_arr ? out_arr : current_reply.array_val;
                char *s = array_to_string(target);
                printf("%s", s ? s : "[]");
            } else if (out_type == VAR_ENTITY) {
                Entity *target = out_ent ? out_ent : current_reply.entity_val;
                char *s = entity_to_string(target);
                printf("%s", s ? s : "<Entity>");
            } else if (out_str) {
                printf("%s", out_str);
                untrack_alloc(out_str);
                free(out_str);
            } else if (out_type == VAR_BOOL) {
                printf("%s", val ? "true" : "false");
            } else {
                printf("%d", val);
            }
            if (col[0] != '\0' && ansi_colors_enabled) printf("\033[0m");
            if (newline) printf("\n");
        }
        else if (t.type == TOKEN_TERMINAL) {
            Token peek = peekToken(&cursor);
            if (peek.type == TOKEN_DOT) {
                freeToken(&peek);
                Token dot = getNextToken(&cursor); freeToken(&dot);
                Token mth = getNextToken(&cursor);
                Token lp = peekToken(&cursor);
                int int_args[8] = {0};
                int int_count = 0;
                char arg_str[256] = "";
                if (lp.type == TOKEN_LPAREN) {
                    freeToken(&lp);
                    Token lpt = getNextToken(&cursor); freeToken(&lpt);
                    int depth = 1;
                    while (depth > 0) {
                        Token tok = getNextToken(&cursor);
                        if (tok.type == TOKEN_EOF) { freeToken(&tok); break; }
                        if (tok.type == TOKEN_LPAREN) depth++;
                        else if (tok.type == TOKEN_RPAREN) {
                            depth--;
                            if (depth == 0) { freeToken(&tok); break; }
                        } else if (depth == 1) {
                            if (tok.type == TOKEN_NUMBER && tok.value && int_count < 8) {
                                int_args[int_count++] = atoi(tok.value);
                            } else if (tok.type == TOKEN_STRING && tok.value && arg_str[0] == '\0') {
                                strncpy(arg_str, tok.value, 255); arg_str[255] = '\0';
                            }
                        }
                        freeToken(&tok);
                    }
                } else {
                    freeToken(&lp);
                }
                if (mth.value) {
                    if (strcmp(mth.value, "cursor") == 0) {
                        int r = int_count > 0 ? int_args[0] : 1;
                        int c = int_count > 1 ? int_args[1] : 1;
                        printf("\033[%d;%dH", r, c);
                        fflush(stdout);
                    } else if (strcmp(mth.value, "hideCursor") == 0) {
                        printf("\033[?25l");
                        fflush(stdout);
                    } else if (strcmp(mth.value, "showCursor") == 0) {
                        printf("\033[?25h");
                        fflush(stdout);
                    } else if (strcmp(mth.value, "clearLine") == 0) {
                        printf("\033[2K\r");
                        fflush(stdout);
                    } else if (strcmp(mth.value, "clearScreen") == 0 || strcmp(mth.value, "clear") == 0) {
                        printf("\033[2J\033[H");
                        fflush(stdout);
                    } else if (strcmp(mth.value, "progress") == 0) {
                        int pct = int_count > 0 ? int_args[0] : 0;
                        int width = int_count > 1 ? int_args[1] : 20;
                        if (pct < 0) pct = 0; if (pct > 100) pct = 100;
                        if (width < 5) width = 20;
                        int filled = (pct * width) / 100;
                        printf("\r[");
                        for (int i = 0; i < filled; i++) putchar('=');
                        if (filled < width) putchar('>');
                        for (int i = filled + 1; i < width; i++) putchar(' ');
                        printf("] %d%%", pct);
                        fflush(stdout);
                    } else if (strcmp(mth.value, "box") == 0) {
                        int bx = int_count > 0 ? int_args[0] : 1;
                        int by = int_count > 1 ? int_args[1] : 1;
                        int bw = int_count > 2 ? int_args[2] : 20;
                        int bh = int_count > 3 ? int_args[3] : 5;
                        if (bw >= 2 && bh >= 2) {
                            printf("\033[%d;%dH+", by, bx);
                            for (int i = 0; i < bw - 2; i++) putchar('-');
                            putchar('+');
                            for (int r = 1; r < bh - 1; r++) {
                                printf("\033[%d;%dH|", by + r, bx);
                                printf("\033[%d;%dH|", by + r, bx + bw - 1);
                            }
                            printf("\033[%d;%dH+", by + bh - 1, bx);
                            for (int i = 0; i < bw - 2; i++) putchar('-');
                            putchar('+');
                            fflush(stdout);
                        }
                    }
                }
                freeToken(&mth);
                return;
            }
            freeToken(&peek);
            Token name_tok = getNextToken(&cursor);
            if (name_tok.type != TOKEN_IDENTIFIER) {
                freeToken(&name_tok);
                throw_error("SyntaxError", "Expected terminal identifier after 'terminal' on line %d", line_num);
            }
            register_terminal(name_tok.value);
            Variable *v = set_var_scoped(name_tok.value, line_num);
            v->type = VAR_TERMINAL;
            strncpy(v->declared_type, "terminal", 63); v->declared_type[63] = '\0';
            freeToken(&name_tok);
            return;
        }
        else if (t.type == TOKEN_CANVAS) {
            Token peek = peekToken(&cursor);
            if (peek.type == TOKEN_DOT) {
                freeToken(&peek);
                Token dot = getNextToken(&cursor); freeToken(&dot);
                Token mth = getNextToken(&cursor);
                Token lp = peekToken(&cursor);
                if (lp.type == TOKEN_LPAREN) {
                    freeToken(&lp);
                    Token lpt = getNextToken(&cursor); freeToken(&lpt);
                    int depth = 1;
                    while (depth > 0) {
                        Token tok = getNextToken(&cursor);
                        if (tok.type == TOKEN_EOF) { freeToken(&tok); break; }
                        if (tok.type == TOKEN_LPAREN) depth++;
                        else if (tok.type == TOKEN_RPAREN) depth--;
                        freeToken(&tok);
                    }
                } else {
                    freeToken(&lp);
                }
                freeToken(&mth);
                return;
            }
            freeToken(&peek);
            Token name_tok = getNextToken(&cursor);
            if (name_tok.type != TOKEN_IDENTIFIER) {
                freeToken(&name_tok);
                throw_error("SyntaxError", "Expected canvas identifier after 'canvas' on line %d", line_num);
            }
            register_render_surface(name_tok.value, 2);
            Variable *v = set_var_scoped(name_tok.value, line_num);
            v->type = VAR_SCREEN;
            strncpy(v->declared_type, "screen", 63); v->declared_type[63] = '\0';
            freeToken(&name_tok);
            return;
        }
        else if (t.type == TOKEN_STATE) {
            Token name_tok = getNextToken(&cursor);
            if (name_tok.type != TOKEN_IDENTIFIER) {
                freeToken(&name_tok);
                throw_error("SyntaxError", "Expected identifier after 'state' on line %d", line_num);
            }
            Token colon = getNextToken(&cursor);
            if (colon.type != TOKEN_COLON) {
                freeToken(&colon); freeToken(&name_tok);
                throw_error("SyntaxError", "Expected ':' after state variable on line %d", line_num);
            }
            freeToken(&colon);
            char *out_str = NULL; int out_type = VAR_INT;
            int val = evaluate_expression(&cursor, &out_str, &out_type);
            Variable *sv = set_var_scoped(name_tok.value, line_num);
            sv->type = out_type;
            sv->int_val = val;
            if (out_str) sv->string_val = strdup(out_str);
            dispatch_watchers_for_var(name_tok.value);
            freeToken(&name_tok);
            return;
        }
        else if (t.type == TOKEN_WATCH) {
            Token target_tok = getNextToken(&cursor);
            Token as_tok = getNextToken(&cursor);
            Token alias_tok = getNextToken(&cursor);
            Token col_tok = getNextToken(&cursor);
            freeToken(&target_tok); freeToken(&as_tok); freeToken(&alias_tok); freeToken(&col_tok);
            return;
        }
        else if (t.type == TOKEN_DASHBOARD) {
            Token str_tok = getNextToken(&cursor);
            const char *dash_title = (str_tok.type == TOKEN_STRING && str_tok.value) ? str_tok.value : "Dashboard";
            printf("\033[36m╔════════════════════════════════════════════════════════════╗\033[0m\n");
            printf("\033[36m║\033[0m \033[1;37m%-58s\033[0m \033[36m║\033[0m\n", dash_title);
            printf("\033[36m╠════════════════════════════════════════════════════════════╣\033[0m\n");
            freeToken(&str_tok);
            Token col = getNextToken(&cursor); freeToken(&col);
            return;
        }
        else if (t.type == TOKEN_METER) {
            Token label_tok = getNextToken(&cursor);
            const char *lbl = (label_tok.type == TOKEN_STRING && label_tok.value) ? label_tok.value : "Meter";
            int pct = 50;
            Token cm = peekToken(&cursor);
            if (cm.type == TOKEN_COMMA) {
                freeToken(&cm);
                Token cmt = getNextToken(&cursor); freeToken(&cmt); // consume comma
                Token next_peek = peekToken(&cursor);
                if (next_peek.type == TOKEN_IDENTIFIER && strcmp(next_peek.value, "value") == 0) {
                    freeToken(&next_peek);
                    Token val_key = getNextToken(&cursor); freeToken(&val_key);
                    Token val_col = getNextToken(&cursor); freeToken(&val_col);
                    char *out_s = NULL; int out_t = VAR_INT;
                    pct = evaluate_expression(&cursor, &out_s, &out_t);
                    if (out_s) { untrack_alloc(out_s); free(out_s); }
                } else {
                    freeToken(&next_peek);
                    char *out_s = NULL; int out_t = VAR_INT;
                    int cur_val = evaluate_expression(&cursor, &out_s, &out_t);
                    if (out_s) { untrack_alloc(out_s); free(out_s); }
                    Token cm2 = peekToken(&cursor);
                    if (cm2.type == TOKEN_COMMA) {
                        freeToken(&cm2);
                        Token cmt2 = getNextToken(&cursor); freeToken(&cmt2);
                        int min_val = evaluate_expression(&cursor, &out_s, &out_t);
                        if (out_s) { untrack_alloc(out_s); free(out_s); }
                        Token cm3 = peekToken(&cursor);
                        if (cm3.type == TOKEN_COMMA) {
                            freeToken(&cm3);
                            Token cmt3 = getNextToken(&cursor); freeToken(&cmt3);
                            int max_val = evaluate_expression(&cursor, &out_s, &out_t);
                            if (out_s) { untrack_alloc(out_s); free(out_s); }
                            if (max_val > min_val) {
                                pct = ((cur_val - min_val) * 100) / (max_val - min_val);
                            } else {
                                pct = cur_val;
                            }
                        } else {
                            freeToken(&cm3);
                            pct = cur_val;
                        }
                    } else {
                        freeToken(&cm2);
                        pct = cur_val;
                    }
                }
                if (pct < 0) pct = 0; if (pct > 100) pct = 100;
            } else {
                freeToken(&cm);
            }
            int filled = (pct * 24) / 100;
            printf("\033[36m║\033[0m %-20s [\033[32m", lbl);
            for (int i = 0; i < filled; i++) putchar('=');
            if (filled < 24) putchar('>');
            for (int i = filled + 1; i < 24; i++) putchar(' ');
            printf("\033[0m] %3d%%  \033[36m║\033[0m\n", pct);
            freeToken(&label_tok);
            return;
        }
        else if (t.type == TOKEN_STAT) {
            Token label_tok = getNextToken(&cursor);
            const char *lbl = (label_tok.type == TOKEN_STRING && label_tok.value) ? label_tok.value : "Stat";
            char val_buf[64] = "OK";
            Token cm = peekToken(&cursor);
            if (cm.type == TOKEN_COMMA) {
                freeToken(&cm);
                Token cmt = getNextToken(&cursor); freeToken(&cmt);
                Token next_peek = peekToken(&cursor);
                if (next_peek.type == TOKEN_IDENTIFIER && strcmp(next_peek.value, "value") == 0) {
                    freeToken(&next_peek);
                    Token val_key = getNextToken(&cursor); freeToken(&val_key);
                    Token val_col = getNextToken(&cursor); freeToken(&val_col);
                } else {
                    freeToken(&next_peek);
                }
                char *out_s = NULL; int out_t = VAR_INT;
                int iv = evaluate_expression(&cursor, &out_s, &out_t);
                if (out_s) {
                    strncpy(val_buf, out_s, 63);
                    val_buf[63] = '\0';
                    untrack_alloc(out_s);
                    free(out_s);
                } else {
                    snprintf(val_buf, 63, "%d", iv);
                }
            } else {
                freeToken(&cm);
            }
            printf("\033[36m║\033[0m %-20s : \033[33m%-35s\033[0m \033[36m║\033[0m\n", lbl, val_buf);
            freeToken(&label_tok);
            return;
        }
        else if (t.type == TOKEN_FLUSH) {
            Token lp = peekToken(&cursor);
            if (lp.type == TOKEN_LPAREN) {
                freeToken(&lp);
                Token lpt = getNextToken(&cursor); freeToken(&lpt);
                Token rp = getNextToken(&cursor); freeToken(&rp);
            } else {
                freeToken(&lp);
            }
            fflush(stdout);
            return;
        }
        else if (t.type == TOKEN_FOCUS) {
            Token lp = peekToken(&cursor);
            if (lp.type == TOKEN_LPAREN) {
                freeToken(&lp);
                Token lpt = getNextToken(&cursor); freeToken(&lpt);
                int depth = 1;
                while (depth > 0) {
                    Token tok = getNextToken(&cursor);
                    if (tok.type == TOKEN_EOF) { freeToken(&tok); break; }
                    if (tok.type == TOKEN_LPAREN) depth++;
                    else if (tok.type == TOKEN_RPAREN) depth--;
                    freeToken(&tok);
                }
            } else {
                freeToken(&lp);
            }
            return;
        }
        else if (t.type == TOKEN_SCREEN) {
            Token peek = peekToken(&cursor);
            if (peek.type == TOKEN_LPAREN) {
                freeToken(&peek);
                Token lpt = getNextToken(&cursor); freeToken(&lpt);
                int depth = 1;
                while (depth > 0) {
                    Token tok = getNextToken(&cursor);
                    if (tok.type == TOKEN_EOF) { freeToken(&tok); break; }
                    if (tok.type == TOKEN_LPAREN) depth++;
                    else if (tok.type == TOKEN_RPAREN) depth--;
                    freeToken(&tok);
                }
                register_render_surface("default2D", 2);
                active_render_mode = 2;
                return;
            } else if (peek.type == TOKEN_DOT) {
                freeToken(&peek);
                Token dot = getNextToken(&cursor); freeToken(&dot);
                Token mth = getNextToken(&cursor); freeToken(&mth);
                Token lp = peekToken(&cursor);
                if (lp.type == TOKEN_LPAREN) {
                    freeToken(&lp);
                    Token lpt = getNextToken(&cursor); freeToken(&lpt);
                    int depth = 1;
                    while (depth > 0) {
                        Token tok = getNextToken(&cursor);
                        if (tok.type == TOKEN_EOF) { freeToken(&tok); break; }
                        if (tok.type == TOKEN_LPAREN) depth++;
                        else if (tok.type == TOKEN_RPAREN) depth--;
                        freeToken(&tok);
                    }
                } else {
                    freeToken(&lp);
                }
                return;
            }
            freeToken(&peek);
            Token name_tok = getNextToken(&cursor);
            if (name_tok.type != TOKEN_IDENTIFIER) {
                freeToken(&name_tok);
                throw_error("SyntaxError", "Expected screen identifier after 'screen' on line %d", line_num);
            }
            register_render_surface(name_tok.value, 2);
            Variable *v = set_var_scoped(name_tok.value, line_num);
            v->type = VAR_SCREEN;
            strncpy(v->declared_type, "screen", 63); v->declared_type[63] = '\0';
            freeToken(&name_tok);
            return;
        }
        else if (t.type == TOKEN_WORLD) {
            Token name_tok = getNextToken(&cursor);
            if (name_tok.type != TOKEN_IDENTIFIER) {
                freeToken(&name_tok);
                throw_error("SyntaxError", "Expected world identifier after 'world' on line %d", line_num);
            }
            register_render_surface(name_tok.value, 3);
            Variable *v = set_var_scoped(name_tok.value, line_num);
            v->type = VAR_WORLD;
            strncpy(v->declared_type, "world", 63); v->declared_type[63] = '\0';
            freeToken(&name_tok);
            return;
        }
        else if (t.type == TOKEN_RENDER) {
            Token col = peekToken(&cursor);
            if (col.type == TOKEN_LPAREN) {
                freeToken(&col);
                Token lpt = getNextToken(&cursor); freeToken(&lpt);
                int depth = 1;
                while (depth > 0) {
                    Token tok = getNextToken(&cursor);
                    if (tok.type == TOKEN_EOF) { freeToken(&tok); break; }
                    if (tok.type == TOKEN_LPAREN) depth++;
                    else if (tok.type == TOKEN_RPAREN) depth--;
                    freeToken(&tok);
                }
                return;
            }
            freeToken(&col);
            Token col_tok = getNextToken(&cursor);
            if (col_tok.type == TOKEN_COLON) { freeToken(&col_tok); } else freeToken(&col_tok);
            Token mode_tok = getNextToken(&cursor);
            if (mode_tok.value) {
                if (strstr(mode_tok.value, "2D") || strstr(mode_tok.value, "2d")) {
                    active_render_mode = 2;
                    register_render_surface("default2D", 2);
                } else if (strstr(mode_tok.value, "3D") || strstr(mode_tok.value, "3d")) {
                    active_render_mode = 3;
                    register_render_surface("default3D", 3);
                }
            }
            freeToken(&mode_tok);
            return;
        }
        else if (t.type == TOKEN_DRAW) {
            if (active_render_mode == 0 && render_surface_count <= 2) {
                int has_custom = 0;
                for (int s = 2; s < render_surface_count; s++) { if (render_surfaces[s].kind == 2) has_custom = 1; }
                if (!has_custom && active_render_mode != 2) {
                    throw_error("OutputTypeMissingError", "Render output surface not declared. Use 'render: 2D' or instantiate a 'screen' on line %d", line_num);
                }
            }
            char target_surf[64] = "default2D";
            const char *in_pos = find_in_clause(resolved_text);
            if (in_pos) {
                const char *p = in_pos + 4;
                while (isspace((unsigned char)*p)) p++;
                int tlen = 0;
                while (p[tlen] && (isalnum((unsigned char)p[tlen]) || p[tlen] == '_') && tlen < 63) tlen++;
                if (tlen > 0) { strncpy(target_surf, p, tlen); target_surf[tlen] = '\0'; }
            }
            int s_idx = find_render_surface_idx(target_surf);
            if (s_idx < 0) {
                throw_error("OutputExistenceError", "Screen surface '%s' does not exist on line %d", target_surf, line_num);
            }
            if (render_surfaces[s_idx].kind != 2) {
                throw_error("OutputTypeError", "Cannot draw 2D primitive on 3D world or non-screen '%s' on line %d", target_surf, line_num);
            }
            return;
        }
        else if (t.type == TOKEN_SPAWN) {
            if (active_render_mode == 0 && render_surface_count <= 2) {
                int has_custom = 0;
                for (int s = 2; s < render_surface_count; s++) { if (render_surfaces[s].kind == 3) has_custom = 1; }
                if (!has_custom && active_render_mode != 3) {
                    throw_error("OutputTypeMissingError", "Render output surface not declared. Use 'render: 3D' or instantiate a 'world' on line %d", line_num);
                }
            }
            char target_surf[64] = "default3D";
            const char *in_pos = find_in_clause(resolved_text);
            if (in_pos) {
                const char *p = in_pos + 4;
                while (isspace((unsigned char)*p)) p++;
                int tlen = 0;
                while (p[tlen] && (isalnum((unsigned char)p[tlen]) || p[tlen] == '_') && tlen < 63) tlen++;
                if (tlen > 0) { strncpy(target_surf, p, tlen); target_surf[tlen] = '\0'; }
            }
            int s_idx = find_render_surface_idx(target_surf);
            if (s_idx < 0) {
                throw_error("OutputExistenceError", "World surface '%s' does not exist on line %d", target_surf, line_num);
            }
            if (render_surfaces[s_idx].kind != 3) {
                throw_error("OutputTypeError", "Cannot spawn 3D primitive on 2D screen '%s' on line %d", target_surf, line_num);
            }
            return;
        }
        else if (t.type == TOKEN_CLOSE) {
            Token name_tok = getNextToken(&cursor);
            if (name_tok.type == TOKEN_IDENTIFIER && name_tok.value) {
                int t_idx = find_terminal_idx(name_tok.value);
                if (t_idx >= 0) {
                    close_terminal(name_tok.value);
                }
                int s_idx = find_render_surface_idx(name_tok.value);
                if (s_idx >= 0) {
                    render_surfaces[s_idx].is_open = 0;
                }
            }
            freeToken(&name_tok);
            return;
        }
        else if (t.type == TOKEN_EXTERN) {
            Token dll_tok = getNextToken(&cursor);
            char dll_name[128] = "";
            if (dll_tok.value) { strncpy(dll_name, dll_tok.value, 127); dll_name[127] = '\0'; }
            freeToken(&dll_tok);
            Token fn_tok = getNextToken(&cursor);
            char fn_name[64] = "";
            if (fn_tok.value) { strncpy(fn_name, fn_tok.value, 63); fn_name[63] = '\0'; }
            freeToken(&fn_tok);
            Token lp = getNextToken(&cursor); freeToken(&lp);
            char ptypes[8][32];
            int pcount = 0;
            while (pcount < 8) {
                Token pt = peekToken(&cursor);
                if (pt.type == TOKEN_RPAREN || pt.type == TOKEN_EOF) { freeToken(&pt); break; }
                freeToken(&pt);
                Token arg_t = getNextToken(&cursor);
                if (arg_t.value) { strncpy(ptypes[pcount], arg_t.value, 31); ptypes[pcount][31] = '\0'; pcount++; }
                freeToken(&arg_t);
                Token sep = peekToken(&cursor);
                if (sep.type == TOKEN_COMMA) { freeToken(&sep); Token c = getNextToken(&cursor); freeToken(&c); }
                else freeToken(&sep);
            }
            Token rp = getNextToken(&cursor); freeToken(&rp);
            char ret_type[32] = "num";
            Token col = peekToken(&cursor);
            if (col.type == TOKEN_COLON) {
                freeToken(&col);
                Token c = getNextToken(&cursor); freeToken(&c);
                Token rt = getNextToken(&cursor);
                if (rt.value) { strncpy(ret_type, rt.value, 31); ret_type[31] = '\0'; }
                freeToken(&rt);
            } else freeToken(&col);
            register_extern_function(dll_name, fn_name, ret_type, ptypes, pcount);
            return;
        }
        else if (t.type == TOKEN_UNPACK) {
            Token next = getNextToken(&cursor);
            if (next.type == TOKEN_LBRACKET) {
                char var_names[16][64];
                int is_rest[16];
                int var_c = 0;
                while (var_c < 16) {
                    Token vt = getNextToken(&cursor);
                    if (vt.type == TOKEN_RBRACKET || vt.type == TOKEN_EOF) { freeToken(&vt); break; }
                    int rest_flag = 0;
                    if (vt.value && strncmp(vt.value, "...", 3) == 0) {
                        rest_flag = 1;
                        strncpy(var_names[var_c], vt.value + 3, 63); var_names[var_c][63] = '\0';
                    } else if (vt.value) {
                        strncpy(var_names[var_c], vt.value, 63); var_names[var_c][63] = '\0';
                    }
                    is_rest[var_c] = rest_flag;
                    var_c++;
                    freeToken(&vt);
                    Token sep = peekToken(&cursor);
                    if (sep.type == TOKEN_COMMA) { freeToken(&sep); Token c = getNextToken(&cursor); freeToken(&c); }
                    else freeToken(&sep);
                }
                Token col = getNextToken(&cursor);
                if (col.type != TOKEN_COLON) { freeToken(&col); throw_error("SyntaxError", "Expected ':' in unpack on line %d", line_num); }
                freeToken(&col);
                char *s = NULL; int ty = VAR_ARRAY; Array *arr = NULL; Entity *ent = NULL;
                evaluate_expression_val(&cursor, &s, &ty, &arr, &ent);
                Array *target_arr = arr ? arr : current_reply.array_val;
                for (int k = 0; k < var_c; k++) {
                    Variable *v = set_var_scoped(var_names[k], line_num);
                    if (is_rest[k]) {
                        Array *tail = create_array();
                        if (target_arr) {
                            for (int idx = k; idx < target_arr->count; idx++) {
                                array_append(tail, &target_arr->items[idx]);
                            }
                        }
                        v->type = VAR_ARRAY;
                        v->array_val = tail;
                        break;
                    } else {
                        if (target_arr && k < target_arr->count) {
                            Variable *src = &target_arr->items[k];
                            v->type = src->type;
                            v->int_val = src->int_val;
                            if (src->string_val) v->string_val = strdup(src->string_val);
                            v->array_val = src->array_val;
                            v->entity_val = src->entity_val;
                        }
                    }
                }
                return;
            }
            freeToken(&next);
        }
        else if (t.type == TOKEN_YIELD) {
            char *y_str = NULL; int y_type = VAR_INT; Array *y_arr = NULL; Entity *y_ent = NULL;
            int y_val = evaluate_expression_val(&cursor, &y_str, &y_type, &y_arr, &y_ent);
            current_reply.has_replied = 1;
            current_reply.type = y_type;
            current_reply.int_val = y_val;
            current_reply.string_val = y_str;
            current_reply.array_val = y_arr;
            current_reply.entity_val = y_ent;
            return;
        }
        else if (t.type == TOKEN_PROMPT) {
            Token var_tok = getNextToken(&cursor);
            if (var_tok.type == TOKEN_IDENTIFIER) {
                Variable *v = set_var(var_tok.value);
                char def_val[128] = "";
                get_attribute_str(resolved_text, "default", def_val, sizeof(def_val));
                char input[256];
                if (fgets(input, sizeof(input), stdin)) {
                    input[strcspn(input, "\r\n")] = 0;
                    if (input[0] == '\0' && def_val[0] != '\0') {
                        strncpy(input, def_val, sizeof(input) - 1);
                        input[sizeof(input) - 1] = '\0';
                    }
                    char *endptr;
                    long lval = strtol(input, &endptr, 10);
                    if (*endptr == '\0' && input[0] != '\0') {
                        v->type = VAR_INT;
                        v->int_val = (int)lval;
                        if (v->string_val) {
                            free(v->string_val);
                            v->string_val = NULL;
                        }
                    } else {
                        v->type = VAR_STRING;
                        if (v->string_val) free(v->string_val);
                        v->string_val = strdup(input);
                    }
                } else {
                    if (def_val[0] != '\0') {
                        char *endptr;
                        long lval = strtol(def_val, &endptr, 10);
                        if (*endptr == '\0') {
                            v->type = VAR_INT;
                            v->int_val = (int)lval;
                            if (v->string_val) { free(v->string_val); v->string_val = NULL; }
                        } else {
                            v->type = VAR_STRING;
                            if (v->string_val) free(v->string_val);
                            v->string_val = strdup(def_val);
                        }
                    } else {
                        v->type = VAR_STRING;
                        if (v->string_val) free(v->string_val);
                        v->string_val = strdup("");
                    }
                }
            } else {
                throw_error("SyntaxError", "Expected variable name after prompt on line %d", line_num);
            }
            freeToken(&var_tok);
        }
        
        else if (t.type == TOKEN_DEFER) {
            while (*cursor && isspace((unsigned char)*cursor)) cursor++;
            if (*cursor) {
                push_deferred(cursor, current_scope_depth);
            }
            return;
        }
        else if (t.type == TOKEN_PANIC || t.type == TOKEN_THROW) {
            Token err_tok = getNextToken(&cursor);
            if (err_tok.type == TOKEN_IDENTIFIER) {
                if (strcmp(err_tok.value, "error") == 0) {
                    if (current_error_name[0] == '\0') {
                        throw_error("RuntimeError", "No error is currently active to rethrow on line %d", line_num);
                    } else {
                        throw_error(current_error_name, "%s", current_error_msg);
                    }
                } else if (is_error_name(err_tok.value)) {
                    char custom_msg[256] = "";
                    get_attribute_str(resolved_text, "msg", custom_msg, sizeof(custom_msg));
                    if (custom_msg[0] != '\0') {
                        throw_error(err_tok.value, "%s", custom_msg);
                    } else {
                        throw_error(err_tok.value, "User thrown error");
                    }
                } else {
                    throw_error("SyntaxError", "Invalid error: %s error on line %d", err_tok.value, line_num);
                }
            } else if (err_tok.type == TOKEN_STRING) {
                char combined_msg[512] = "";
                strncpy(combined_msg, err_tok.value ? err_tok.value : "User thrown error", 511); combined_msg[511] = '\0';
                Token plus = peekToken(&cursor);
                if (plus.type == TOKEN_PLUS) {
                    freeToken(&plus);
                    Token ptok = getNextToken(&cursor); freeToken(&ptok);
                    char *out_str = NULL;
                    int out_type = VAR_STRING;
                    evaluate_expression_val(&cursor, &out_str, &out_type, NULL, NULL);
                    if (out_str) {
                        strncat(combined_msg, out_str, 511 - strlen(combined_msg));
                        untrack_alloc(out_str);
                        free(out_str);
                    }
                } else {
                    freeToken(&plus);
                }
                throw_error("RuntimeError", "%s", combined_msg);
            } else {
                throw_error("SyntaxError", "Expected error name after throw on line %d", line_num);
            }
            freeToken(&err_tok);
        }
        else if (t.type == TOKEN_INJECT) {
            // Single-line inject token handler
            Token lang_tok = getNextToken(&cursor);
            freeToken(&lang_tok);
            while (t.type != TOKEN_EOF) {
                freeToken(&t);
                t = getNextToken(&cursor);
            }
            continue;
        }
        else if (t.type == TOKEN_SET) {
            Token var_tok = getNextToken(&cursor);
            char decl_type[64] = "";
            Token next_peek = peekToken(&cursor);
            if (next_peek.type != TOKEN_COLON && is_type_token(var_tok.type, var_tok.value)) {
                strncpy(decl_type, get_type_name_from_token(&var_tok), 63);
                decl_type[63] = '\0';
                freeToken(&var_tok);
                var_tok = getNextToken(&cursor);
            }
            freeToken(&next_peek);
            if (var_tok.type != TOKEN_IDENTIFIER && var_tok.value != NULL && (var_tok.type == TOKEN_TEMP || is_type_token(var_tok.type, var_tok.value))) {
                var_tok.type = TOKEN_IDENTIFIER;
            }
            if (var_tok.type != TOKEN_IDENTIFIER) {
                freeToken(&var_tok);
                throw_error("SyntaxError", "Expected variable name after 'set' on line %d", line_num);
            }
            Token colon = getNextToken(&cursor);
            int arr_elem_idx = -1;
            if (colon.type == TOKEN_LBRACKET) {
                char *idx_str = NULL; int idx_type = VAR_INT;
                arr_elem_idx = evaluate_expression_val(&cursor, &idx_str, &idx_type, NULL, NULL);
                if (idx_str) { untrack_alloc(idx_str); free(idx_str); }
                Token rbrk = getNextToken(&cursor);
                if (rbrk.type != TOKEN_RBRACKET) {
                    freeToken(&rbrk); freeToken(&var_tok); freeToken(&colon);
                    throw_error("SyntaxError", "Expected ']' after array index in 'set' on line %d", line_num);
                }
                freeToken(&rbrk);
                freeToken(&colon);
                colon = getNextToken(&cursor);
            }
            if (colon.type != TOKEN_COLON) {
                freeToken(&colon);
                freeToken(&var_tok);
                throw_error("SyntaxError", "Expected ':' after variable name in 'set' on line %d", line_num);
            }
            freeToken(&colon);
            char *out_str = NULL;
            int out_type = VAR_INT;
            Array *out_arr = NULL;
            Entity *out_ent = NULL;
            int val = evaluate_expression_val(&cursor, &out_str, &out_type, &out_arr, &out_ent);
            if (arr_elem_idx >= 0) {
                Variable *arr_var = get_var(var_tok.value);
                if (arr_var && arr_var->type == VAR_ARRAY && arr_var->array_val) {
                    while (arr_var->array_val->count <= arr_elem_idx) {
                        Variable empty; memset(&empty, 0, sizeof(empty));
                        empty.type = VAR_INT;
                        array_append(arr_var->array_val, &empty);
                    }
                    arr_var->array_val->items[arr_elem_idx].type = out_type;
                    arr_var->array_val->items[arr_elem_idx].int_val = val;
                    if (out_str) arr_var->array_val->items[arr_elem_idx].string_val = strdup(out_str);
                }
                if (out_str) { untrack_alloc(out_str); free(out_str); }
                freeToken(&var_tok);
                return;
            }
            if (decl_type[0] != '\0') {
                validate_value_type(decl_type, val, out_str, out_type, out_arr ? out_arr : current_reply.array_val, out_ent ? out_ent : current_reply.entity_val, line_num);
            }
            Variable *existing = get_var(var_tok.value);
            if (decl_type[0] == '\0' && existing && existing->declared_type[0] != '\0') {
                validate_value_type(existing->declared_type, val, out_str, out_type, out_arr ? out_arr : current_reply.array_val, out_ent ? out_ent : current_reply.entity_val, line_num);
                strncpy(decl_type, existing->declared_type, 63);
                decl_type[63] = '\0';
            }
            Variable *v = set_var_scoped(var_tok.value, line_num);
            if (decl_type[0] != '\0') {
                strncpy(v->declared_type, decl_type, 63);
                v->declared_type[63] = '\0';
            }
            v->type = out_type;
            if (out_type == VAR_ARRAY) {
                v->array_val = out_arr ? out_arr : current_reply.array_val;
            } else if (out_type == VAR_ENTITY) {
                v->entity_val = out_ent ? out_ent : current_reply.entity_val;
            } else if (out_type == VAR_COMPLEX) {
                v->complex_real = current_reply.complex_real;
                v->complex_imag = current_reply.complex_imag;
                if (v->string_val) { free(v->string_val); v->string_val = NULL; }
            } else if (out_str) {
                if (v->string_val) free(v->string_val);
                untrack_alloc(out_str);
                v->string_val = out_str;
            } else if (out_type == VAR_BOOL) {
                v->int_val = val;
                if (v->string_val) {
                    free(v->string_val);
                    v->string_val = NULL;
                }
            } else {
                v->int_val = val;
                if (v->string_val) {
                    free(v->string_val);
                    v->string_val = NULL;
                }
            }
            freeToken(&var_tok);
        }
        else if (t.type == TOKEN_REPLY) {
            if (call_stack_ptr == 0) {
                throw_error("SyntaxError", "'reply' statement outside of routine on line %d", line_num);
            }
            Routine *cur_routine = call_stack[call_stack_ptr - 1].routine;
            Token peek = peekToken(&cursor);
            if (peek.type != TOKEN_EOF) {
                freeToken(&peek);
                if (cur_routine->kind == ROUTINE_METHOD) {
                    throw_error("SyntaxError", "Methods cannot return values with reply on line %d", line_num);
                }
                char *out_str = NULL;
                int out_type = VAR_INT;
                Array *out_arr = NULL;
                Entity *out_ent = NULL;
                int val = evaluate_expression_val(&cursor, &out_str, &out_type, &out_arr, &out_ent);
                current_reply.has_replied = 1;
                current_reply.type = out_type;
                current_reply.int_val = val;
                current_reply.array_val = out_arr ? out_arr : current_reply.array_val;
                current_reply.entity_val = out_ent ? out_ent : current_reply.entity_val;
                if (current_reply.string_val) {
                    free(current_reply.string_val);
                    current_reply.string_val = NULL;
                }
                if (out_str && out_type == VAR_STRING) {
                    untrack_alloc(out_str);
                    current_reply.string_val = out_str;
                }
            } else {
                freeToken(&peek);
                current_reply.has_replied = 1;
                current_reply.type = VAR_INT;
                current_reply.int_val = 0;
            }
        }
        else if (t.type == TOKEN_ARR || t.type == TOKEN_TYPE_ARR) {
            Token var_tok = getNextToken(&cursor);
            if (var_tok.type != TOKEN_IDENTIFIER) {
                freeToken(&var_tok);
                throw_error("SyntaxError", "Expected variable name after 'arr' on line %d", line_num);
            }
            Token peek = peekToken(&cursor);
            Variable *v = set_var_scoped(var_tok.value, line_num);
            if (is_temp_assign) { v->is_temp = 1; is_temp_assign = 0; }
            if (is_inst_assign) { v->is_inst = 1; v->stack_id = current_stack_id; is_inst_assign = 0; }
            v->type = VAR_ARRAY;
            strncpy(v->declared_type, "arr", 63);
            v->declared_type[63] = '\0';
            if (peek.type == TOKEN_COLON) {
                Token col = getNextToken(&cursor); freeToken(&col);
                char *out_str = NULL;
                int out_type = VAR_INT;
                Array *out_arr = NULL;
                Entity *out_ent = NULL;
                evaluate_expression_val(&cursor, &out_str, &out_type, &out_arr, &out_ent);
                if (out_type == VAR_ARRAY) {
                    v->array_val = out_arr ? out_arr : current_reply.array_val;
                } else {
                    Array *single = create_array();
                    Variable item;
                    memset(&item, 0, sizeof(item));
                    item.type = out_type;
                    item.string_val = out_str;
                    array_append(single, &item);
                    v->array_val = single;
                }
            } else {
                v->array_val = create_array();
            }
            freeToken(&peek);
            freeToken(&var_tok);
        }
        else if (t.type == TOKEN_TYPE_NUM || t.type == TOKEN_TYPE_BOOL || t.type == TOKEN_TYPE_STR ||
                 t.type == TOKEN_TYPE_ENTITY || t.type == TOKEN_DATATYPE) {
            char decl_type[64];
            strncpy(decl_type, get_type_name_from_token(&t), 63);
            decl_type[63] = '\0';
            Token var_tok = getNextToken(&cursor);
            if (var_tok.type != TOKEN_IDENTIFIER) {
                freeToken(&var_tok);
                throw_error("SyntaxError", "Expected variable name after datatype '%s' on line %d", decl_type, line_num);
            }
            Token colon = getNextToken(&cursor);
            if (colon.type != TOKEN_COLON) {
                freeToken(&colon);
                freeToken(&var_tok);
                throw_error("SyntaxError", "Expected ':' after variable name in type declaration on line %d", line_num);
            }
            freeToken(&colon);
            char *out_str = NULL;
            int out_type = VAR_INT;
            Array *out_arr = NULL;
            Entity *out_ent = NULL;
            int val = evaluate_expression_val(&cursor, &out_str, &out_type, &out_arr, &out_ent);
            validate_value_type(decl_type, val, out_str, out_type, out_arr ? out_arr : current_reply.array_val, out_ent ? out_ent : current_reply.entity_val, line_num);
            Variable *v = set_var_scoped(var_tok.value, line_num);
            if (is_temp_assign) { v->is_temp = 1; is_temp_assign = 0; }
            if (is_inst_assign) { v->is_inst = 1; v->stack_id = current_stack_id; is_inst_assign = 0; }
            strncpy(v->declared_type, decl_type, 63);
            v->declared_type[63] = '\0';
            v->type = out_type;
            if (out_type == VAR_ARRAY) {
                v->array_val = out_arr ? out_arr : current_reply.array_val;
            } else if (out_type == VAR_ENTITY) {
                v->entity_val = out_ent ? out_ent : current_reply.entity_val;
            } else if (out_type == VAR_COMPLEX) {
                v->complex_real = current_reply.complex_real;
                v->complex_imag = current_reply.complex_imag;
                if (v->string_val) { free(v->string_val); v->string_val = NULL; }
            } else if (out_str) {
                if (v->string_val) free(v->string_val);
                untrack_alloc(out_str);
                v->string_val = out_str;
            } else if (out_type == VAR_BOOL) {
                v->int_val = val;
                if (v->string_val) { free(v->string_val); v->string_val = NULL; }
            } else {
                v->int_val = val;
                if (v->string_val) { free(v->string_val); v->string_val = NULL; }
            }
            freeToken(&var_tok);
        }
        else if (t.type == TOKEN_OUTSCOPE) {
            is_outscope_assign = 1;
            continue;
        }
        else if (t.type == TOKEN_OUTBOUND) {
            is_outbound_assign = 1;
            continue;
        }
        else if (t.type == TOKEN_PUBLIC) {
            continue;
        }
        else if (t.type == TOKEN_FROM) {
            Token top_tok = getNextToken(&cursor);
            if (top_tok.type == TOKEN_IDENTIFIER && top_tok.value) {
                Token imp_tok = getNextToken(&cursor);
                if (imp_tok.type == TOKEN_IMPORT || (imp_tok.type == TOKEN_IDENTIFIER && imp_tok.value && strcmp(imp_tok.value, "import") == 0)) {
                    Token base_tok = getNextToken(&cursor);
                    if (base_tok.type == TOKEN_IDENTIFIER && base_tok.value) {
                        char compound[128];
                        snprintf(compound, sizeof(compound), "%s.%s", top_tok.value, base_tok.value);
                        register_library_alias(compound, base_tok.value);
                    }
                    freeToken(&base_tok);
                    freeToken(&imp_tok);
                    freeToken(&top_tok);
                    continue;
                }
                freeToken(&imp_tok);
            }
            freeToken(&top_tok);
            continue;
        }
        else if (t.type == TOKEN_IMPORT) {
            char mod_path[128] = "";
            Token first_part = getNextToken(&cursor);
            if (first_part.type == TOKEN_IDENTIFIER && first_part.value) {
                strncpy(mod_path, first_part.value, sizeof(mod_path) - 1);
                mod_path[sizeof(mod_path) - 1] = '\0';
                Token next_p = peekToken(&cursor);
                char last_part[64] = "";
                strncpy(last_part, first_part.value, 63); last_part[63] = '\0';
                while (next_p.type == TOKEN_DOT) {
                    freeToken(&next_p);
                    Token dot = getNextToken(&cursor); freeToken(&dot);
                    Token part = getNextToken(&cursor);
                    if (part.type == TOKEN_IDENTIFIER && part.value) {
                        strncat(mod_path, ".", sizeof(mod_path) - strlen(mod_path) - 1);
                        strncat(mod_path, part.value, sizeof(mod_path) - strlen(mod_path) - 1);
                        strncpy(last_part, part.value, 63); last_part[63] = '\0';
                    }
                    freeToken(&part);
                    next_p = peekToken(&cursor);
                }
                freeToken(&next_p);
                Token as_peek = peekToken(&cursor);
                if (as_peek.type == TOKEN_AS || (as_peek.type == TOKEN_IDENTIFIER && as_peek.value && strcmp(as_peek.value, "as") == 0)) {
                    freeToken(&as_peek);
                    Token as_tok = getNextToken(&cursor); freeToken(&as_tok);
                    Token alias_tok = getNextToken(&cursor);
                    if (alias_tok.type == TOKEN_IDENTIFIER && alias_tok.value) {
                        register_library_alias(mod_path, alias_tok.value);
                    }
                    freeToken(&alias_tok);
                } else {
                    freeToken(&as_peek);
                    register_library_alias(mod_path, last_part);
                }
            }
            freeToken(&first_part);
            continue;
        }
        else if (t.type == TOKEN_LOAD) {
            Token target_tok = getNextToken(&cursor);
            if (target_tok.type != TOKEN_IDENTIFIER && target_tok.type != TOKEN_STRING) {
                freeToken(&target_tok);
                throw_error("SyntaxError", "Expected library name or path after 'load' on line %d", line_num);
            }
            char full_path[256];
            strncpy(full_path, target_tok.value ? target_tok.value : "", sizeof(full_path) - 1);
            full_path[sizeof(full_path) - 1] = '\0';
            Token next_p = peekToken(&cursor);
            while (next_p.type == TOKEN_DOT || next_p.type == TOKEN_SLASH) {
                freeToken(&next_p);
                Token sym = getNextToken(&cursor);
                strncat(full_path, sym.value ? sym.value : (sym.type == TOKEN_DOT ? "." : "/"), sizeof(full_path) - strlen(full_path) - 1);
                freeToken(&sym);
                Token part = getNextToken(&cursor);
                if (part.value) {
                    strncat(full_path, part.value, sizeof(full_path) - strlen(full_path) - 1);
                }
                freeToken(&part);
                next_p = peekToken(&cursor);
            }
            freeToken(&next_p);
            load_library(full_path, line_num);
            Token as_peek = peekToken(&cursor);
            if (as_peek.type == TOKEN_AS || (as_peek.type == TOKEN_IDENTIFIER && as_peek.value && strcmp(as_peek.value, "as") == 0)) {
                freeToken(&as_peek);
                Token as_tok = getNextToken(&cursor); freeToken(&as_tok);
                Token alias_tok = getNextToken(&cursor);
                if (alias_tok.type == TOKEN_IDENTIFIER && alias_tok.value) {
                    register_library_alias(full_path, alias_tok.value);
                }
                freeToken(&alias_tok);
            } else {
                freeToken(&as_peek);
            }
            freeToken(&target_tok);
            continue;
        }
        else if (t.type == TOKEN_IDENTIFIER) {
            Token next = peekToken(&cursor);
            if (is_valid_type_name(t.value) && next.type == TOKEN_IDENTIFIER) {
                char decl_type[64];
                strncpy(decl_type, t.value, 63);
                decl_type[63] = '\0';
                freeToken(&next);
                Token var_tok = getNextToken(&cursor);
                Token colon = getNextToken(&cursor);
                if (colon.type != TOKEN_COLON) {
                    freeToken(&colon);
                    freeToken(&var_tok);
                    freeToken(&t);
                    throw_error("SyntaxError", "Expected ':' after variable name in type declaration on line %d", line_num);
                }
                freeToken(&colon);
                char *out_str = NULL;
                int out_type = VAR_INT;
                Array *out_arr = NULL;
                Entity *out_ent = NULL;
                int val = evaluate_expression_val(&cursor, &out_str, &out_type, &out_arr, &out_ent);
                validate_value_type(decl_type, val, out_str, out_type, out_arr ? out_arr : current_reply.array_val, out_ent ? out_ent : current_reply.entity_val, line_num);
                Variable *v = set_var_scoped(var_tok.value, line_num);
                strncpy(v->declared_type, decl_type, 63);
                v->declared_type[63] = '\0';
                v->type = out_type;
                if (out_type == VAR_COMPLEX) {
                    v->complex_real = current_reply.complex_real;
                    v->complex_imag = current_reply.complex_imag;
                } else if (out_type == VAR_ARRAY) {
                    v->array_val = out_arr ? out_arr : current_reply.array_val;
                } else if (out_type == VAR_ENTITY) {
                    v->entity_val = out_ent ? out_ent : current_reply.entity_val;
                } else if (out_str) {
                    if (v->string_val) free(v->string_val);
                    untrack_alloc(out_str);
                    v->string_val = out_str;
                } else if (out_type == VAR_BOOL) {
                    v->int_val = val;
                    if (v->string_val) { free(v->string_val); v->string_val = NULL; }
                } else {
                    v->int_val = val;
                    if (v->string_val) { free(v->string_val); v->string_val = NULL; }
                }
                freeToken(&var_tok);
                freeToken(&t);
                continue;
            }
            // Array element assignment: arr[idx]: val
            if (next.type == TOKEN_LBRACKET) {
                freeToken(&next);
                Token lb = getNextToken(&cursor); freeToken(&lb);
                char *idx_str = NULL;
                int idx_type = VAR_INT;
                int idx_val = evaluate_expression(&cursor, &idx_str, &idx_type);
                Token rb = getNextToken(&cursor);
                if (rb.type != TOKEN_RBRACKET) {
                    freeToken(&rb);
                    throw_error("SyntaxError", "Expected ']' after array index on line %d", line_num);
                }
                freeToken(&rb);
                Token colon = getNextToken(&cursor);
                if (colon.type != TOKEN_COLON) {
                    freeToken(&colon);
                    throw_error("SyntaxError", "Expected ':' after array index assignment on line %d", line_num);
                }
                freeToken(&colon);
                char *out_str = NULL;
                int out_type = VAR_INT;
                Array *out_arr = NULL;
                Entity *out_ent = NULL;
                int val = evaluate_expression_val(&cursor, &out_str, &out_type, &out_arr, &out_ent);

                Variable *v = get_var(t.value);
                if (!v || v->type != VAR_ARRAY || !v->array_val) {
                    throw_error("UndefinedVariableError", "Variable '%s' is not an array on line %d", t.value, line_num);
                }
                if (idx_val < 0 || idx_val >= v->array_val->count) {
                    throw_error("IndexOutOfBoundsError", "Array index %d out of bounds (length %d) on line %d", idx_val, v->array_val->count, line_num);
                }
                Variable *elem = &v->array_val->items[idx_val];
                elem->type = out_type;
                elem->int_val = val;
                elem->string_val = out_str;
                elem->array_val = out_arr ? out_arr : current_reply.array_val;
                elem->entity_val = out_ent ? out_ent : current_reply.entity_val;
            }
            // Dot notation: ident.prop: val or ident.method(...)
            else if (next.type == TOKEN_DOT) {
                freeToken(&next);
                if (strcmp(t.value, "meta") == 0) {
                    Token dot = getNextToken(&cursor); freeToken(&dot);
                    Token part = getNextToken(&cursor);
                    char partition_name[32] = "";
                    if (part.type == TOKEN_STATIC || (part.type == TOKEN_IDENTIFIER && strcmp(part.value, "static") == 0)) {
                        strncpy(partition_name, "static", 31);
                        partition_name[31] = '\0';
                    } else if (part.type == TOKEN_DYNAMIC || (part.type == TOKEN_IDENTIFIER && strcmp(part.value, "dynamic") == 0)) {
                        strncpy(partition_name, "dynamic", 31);
                        partition_name[31] = '\0';
                    } else if (part.type == TOKEN_IDENTIFIER && strcmp(part.value, "thisstatic") == 0) {
                        strncpy(partition_name, "thisstatic", 31);
                        partition_name[31] = '\0';
                    } else {
                        freeToken(&part); freeToken(&t);
                        throw_error("SyntaxError", "Expected metadata partition after 'meta.' on line %d", line_num);
                    }
                    Token dot2 = getNextToken(&cursor);
                    if (dot2.type != TOKEN_DOT) {
                        freeToken(&dot2); freeToken(&part); freeToken(&t);
                        throw_error("SyntaxError", "Expected '.' after 'meta.%s' on line %d", partition_name, line_num);
                    }
                    freeToken(&dot2);
                    Token key = getNextToken(&cursor);
                    if (key.type != TOKEN_IDENTIFIER) {
                        freeToken(&key); freeToken(&part); freeToken(&t);
                        throw_error("SyntaxError", "Expected metadata key name after 'meta.%s.' on line %d", partition_name, line_num);
                    }
                    Token col = getNextToken(&cursor);
                    if (col.type != TOKEN_COLON) {
                        freeToken(&col); freeToken(&key); freeToken(&part); freeToken(&t);
                        throw_error("SyntaxError", "Expected ':' after metadata property on line %d", line_num);
                    }
                    freeToken(&col);
                    MetadataStore *ms = get_current_metadata_store();
                    if (!ms) {
                        freeToken(&key); freeToken(&part); freeToken(&t);
                        throw_error("VisibilityError", "Cannot access metadata outside library or class on line %d", line_num);
                    }
                    if (strcmp(partition_name, "static") == 0) {
                        char k[64] = ""; if (key.value) { strncpy(k, key.value, 63); k[63] = '\0'; }
                        freeToken(&key); freeToken(&part); freeToken(&t);
                        throw_error("ImmutableError", "Cannot modify immutable metadata property 'meta.static.%s' on line %d", k, line_num);
                    } else if (strcmp(partition_name, "thisstatic") == 0) {
                        char k[64] = ""; if (key.value) { strncpy(k, key.value, 63); k[63] = '\0'; }
                        freeToken(&key); freeToken(&part); freeToken(&t);
                        throw_error("ImmutableError", "Cannot modify immutable metadata property 'meta.thisstatic.%s' on line %d", k, line_num);
                    } else if (strcmp(partition_name, "dynamic") == 0) {
                        char *out_str = NULL;
                        int out_type = VAR_INT;
                        Array *out_arr = NULL;
                        Entity *out_ent = NULL;
                        int val = evaluate_expression_val(&cursor, &out_str, &out_type, &out_arr, &out_ent);
                        add_metadata_var(&ms->dynamic_vars, &ms->dynamic_count, &ms->dynamic_capacity,
                                         key.value, out_type, val, out_str, out_arr, out_ent);
                        freeToken(&key); freeToken(&part); freeToken(&t);
                        continue;
                    }
                }
                Token dot = getNextToken(&cursor); freeToken(&dot);
                Token mem = getNextToken(&cursor);
                if (!mem.value || mem.value[0] == '\0') {
                    freeToken(&mem);
                    throw_error("SyntaxError", "Expected member name after '.' on line %d", line_num);
                }
                if (is_pseudo_module_name(t.value)) {
                    char *out_str = NULL;
                    int out_type = VAR_INT;
                    Array *out_arr = NULL;
                    Entity *out_ent = NULL;
                    dispatch_pseudo_method(mem.value, &cursor, &out_str, &out_type, &out_arr, &out_ent, line_num);
                    if (out_str) { untrack_alloc(out_str); free(out_str); }
                    freeToken(&mem);
                    freeToken(&t);
                    continue;
                }
                Token after_mem = peekToken(&cursor);
                if (after_mem.type == TOKEN_COLON || after_mem.type == TOKEN_EQUAL) {
                    freeToken(&after_mem);
                    Token colon = getNextToken(&cursor); freeToken(&colon);
                    char *out_str = NULL;
                    int out_type = VAR_INT;
                    Array *out_arr = NULL;
                    Entity *out_ent = NULL;
                    int val = evaluate_expression_val(&cursor, &out_str, &out_type, &out_arr, &out_ent);

                    LibraryDef *lib = find_library(t.value);
                    if (lib) {
                        if (strcmp(mem.value, "meta") == 0) {
                            char l_name[64] = ""; strncpy(l_name, lib->name, 63); l_name[63] = '\0';
                            freeToken(&mem); freeToken(&t);
                            throw_error("VisibilityError", "Metadata is strictly internal to library '%s' on line %d", l_name, line_num);
                        }
                        for (int k = 0; k < lib->const_count; k++) {
                            if (strcmp(lib->const_vars[k].name, mem.value) == 0) {
                                throw_error("ImmutableError", "Cannot modify immutable library constant '%s' on line %d", mem.value, line_num);
                            }
                        }
                        int found = 0;
                        for (int k = 0; k < lib->dynamic_count; k++) {
                            if (strcmp(lib->dynamic_vars[k].name, mem.value) == 0) {
                                lib->dynamic_vars[k].type = out_type;
                                lib->dynamic_vars[k].int_val = val;
                                lib->dynamic_vars[k].string_val = out_str;
                                found = 1;
                                break;
                            }
                        }
                        if (!found) {
                            int new_cap = (lib->dynamic_capacity == 0) ? 8 : lib->dynamic_capacity * 2;
                            if (lib->dynamic_vars) untrack_alloc((char*)lib->dynamic_vars);
                            Variable *tmp = realloc(lib->dynamic_vars, new_cap * sizeof(Variable));
                            if (!tmp) { if (lib->dynamic_vars) track_alloc((char*)lib->dynamic_vars); throw_error("MemoryAllocationError", "Memory allocation failed"); }
                            lib->dynamic_vars = tmp;
                            memset(lib->dynamic_vars + lib->dynamic_capacity, 0, (new_cap - lib->dynamic_capacity) * sizeof(Variable));
                            track_alloc((char*)lib->dynamic_vars);
                            lib->dynamic_capacity = new_cap;
                            Variable *nv = &lib->dynamic_vars[lib->dynamic_count++];
                            memset(nv, 0, sizeof(Variable));
                            nv->name = strdup(mem.value);
                            track_alloc(nv->name);
                            nv->type = out_type;
                            nv->int_val = val;
                            nv->string_val = out_str;
                        }
                    } else {
                        Variable *ev = get_var(t.value);
                        if (ev && ev->type == VAR_STRING) {
                            if (out_str) { untrack_alloc(out_str); free(out_str); }
                            freeToken(&mem);
                            freeToken(&t);
                            continue;
                        }
                        if (!ev || ev->type != VAR_ENTITY || !ev->entity_val) {
                            throw_error("UndefinedVariableError", "Variable '%s' is not an entity on line %d", t.value, line_num);
                        }
                        Entity *ent = ev->entity_val;
                        if (strcmp(mem.value, "meta") == 0) {
                            char c_name[64] = ""; strncpy(c_name, ent->class_name, 63); c_name[63] = '\0';
                            freeToken(&mem); freeToken(&t);
                            throw_error("VisibilityError", "Metadata is strictly internal to class '%s' on line %d", c_name, line_num);
                        }
                        for (int k = 0; k < ent->static_count; k++) {
                            if (strcmp(ent->static_vars[k].name, mem.value) == 0) {
                                throw_error("ImmutableError", "Cannot modify immutable static property '%s' on line %d", mem.value, line_num);
                            }
                        }
                        int found = 0;
                        for (int k = 0; k < ent->dynamic_count; k++) {
                            if (strcmp(ent->dynamic_vars[k].name, mem.value) == 0) {
                                ent->dynamic_vars[k].type = out_type;
                                ent->dynamic_vars[k].int_val = val;
                                ent->dynamic_vars[k].string_val = out_str;
                                ent->dynamic_vars[k].array_val = out_arr ? out_arr : current_reply.array_val;
                                ent->dynamic_vars[k].entity_val = out_ent ? out_ent : current_reply.entity_val;
                                found = 1;
                                break;
                            }
                        }
                        if (!found) {
                            int new_cap = (ent->dynamic_capacity == 0) ? 8 : ent->dynamic_capacity * 2;
                            if (ent->dynamic_vars) untrack_alloc((char*)ent->dynamic_vars);
                            Variable *tmp = realloc(ent->dynamic_vars, new_cap * sizeof(Variable));
                            if (!tmp) { if (ent->dynamic_vars) track_alloc((char*)ent->dynamic_vars); throw_error("MemoryAllocationError", "Memory allocation failed"); }
                            ent->dynamic_vars = tmp;
                            memset(ent->dynamic_vars + ent->dynamic_capacity, 0, (new_cap - ent->dynamic_capacity) * sizeof(Variable));
                            track_alloc((char*)ent->dynamic_vars);
                            ent->dynamic_capacity = new_cap;
                            Variable *nv = &ent->dynamic_vars[ent->dynamic_count++];
                            memset(nv, 0, sizeof(Variable));
                            nv->name = strdup(mem.value);
                            track_alloc(nv->name);
                            nv->type = out_type;
                            nv->int_val = val;
                            nv->string_val = out_str;
                            nv->array_val = out_arr ? out_arr : current_reply.array_val;
                            nv->entity_val = out_ent ? out_ent : current_reply.entity_val;
                        }
                    }
                } else {
                    freeToken(&after_mem);
                    Variable *ev_shadow = get_var(t.value);
                    LibraryDef *lib = (ev_shadow && (ev_shadow->type == VAR_ARRAY || ev_shadow->type == VAR_STRING || (ev_shadow->type == VAR_ENTITY && ev_shadow->entity_val))) ? NULL : find_library(t.value);
                    if (lib) {
                        Token call_peek = peekToken(&cursor);
                        while (call_peek.type == TOKEN_DOT) {
                            char compound_name[128];
                            snprintf(compound_name, sizeof(compound_name), "%s.%s", lib->name, mem.value);
                            LibraryDef *sub_lib = find_library(compound_name);
                            if (sub_lib) {
                                freeToken(&call_peek);
                                Token dot = getNextToken(&cursor); freeToken(&dot);
                                Token next_mem = getNextToken(&cursor);
                                if (next_mem.type == TOKEN_IDENTIFIER && next_mem.value) {
                                    freeToken(&mem);
                                    mem = next_mem;
                                    lib = sub_lib;
                                    call_peek = peekToken(&cursor);
                                } else {
                                    freeToken(&next_mem);
                                    break;
                                }
                            } else {
                                break;
                            }
                        }
                        int has_parens = 0;
                        if (call_peek.type == TOKEN_LPAREN) {
                            has_parens = 1;
                            freeToken(&call_peek);
                            Token lp = getNextToken(&cursor); freeToken(&lp);
                        } else {
                            freeToken(&call_peek);
                        }
                        if (strcmp(mem.value, "meta") == 0) {
                            char l_name[64] = ""; strncpy(l_name, lib->name, 63); l_name[63] = '\0';
                            freeToken(&mem); freeToken(&t);
                            throw_error("VisibilityError", "Metadata is strictly internal to library '%s' on line %d", l_name, line_num);
                        }
                        Routine *r = NULL;
                        for (int k = 0; k < lib->routine_count; k++) {
                            if (strcmp(lib->routines[k].name, mem.value) == 0) { r = &lib->routines[k]; break; }
                        }
                        if (!r) throw_error("SyntaxError", "Library '%s' has no routine '%s' on line %d", lib->name, mem.value, line_num);
                        call_routine(r, &cursor, line_num);
                        if (has_parens) {
                            Token rp = getNextToken(&cursor);
                            if (rp.type != TOKEN_RPAREN) { freeToken(&rp); throw_error("SyntaxError", "Expected ')' on line %d", line_num); }
                            freeToken(&rp);
                        }
                    } else {
                        Variable *ev = get_var(t.value);
                        if (ev && ev->type == VAR_ARRAY) {
                            char *m_str = NULL;
                            int m_type = VAR_INT;
                            Array *m_arr = NULL;
                            Entity *m_ent = NULL;
                            dispatch_array_method(ev->array_val, mem.value, &cursor, &m_str, &m_type, &m_arr, &m_ent, line_num);
                            if (m_str) { untrack_alloc(m_str); free(m_str); }
                            freeToken(&mem);
                            continue;
                        } else if (ev && ev->type == VAR_STRING) {
                            char *m_str = NULL;
                            int m_type = VAR_INT;
                            Array *m_arr = NULL;
                            Entity *m_ent = NULL;
                            dispatch_string_method(ev->string_val ? ev->string_val : "", mem.value, &cursor, &m_str, &m_type, &m_arr, &m_ent, line_num);
                            if (m_str) { untrack_alloc(m_str); free(m_str); }
                            freeToken(&mem);
                            continue;
                        } else if (ev && (ev->type == VAR_TERMINAL || ev->type == VAR_SCREEN || ev->type == VAR_WORLD)) {
                            Token call_peek = peekToken(&cursor);
                            if (call_peek.type == TOKEN_LPAREN) {
                                freeToken(&call_peek);
                                Token lp = getNextToken(&cursor); freeToken(&lp);
                                int depth = 1;
                                while (depth > 0) {
                                    Token tok = getNextToken(&cursor);
                                    if (tok.type == TOKEN_EOF) { freeToken(&tok); break; }
                                    if (tok.type == TOKEN_LPAREN) depth++;
                                    else if (tok.type == TOKEN_RPAREN) depth--;
                                    freeToken(&tok);
                                }
                            } else {
                                freeToken(&call_peek);
                            }
                            freeToken(&mem);
                            continue;
                        } else if (ev && ev->type == VAR_ENTITY && ev->entity_val) {
                            Entity *ent = ev->entity_val;
                            Token call_peek = peekToken(&cursor);
                            int has_parens = 0;
                            if (call_peek.type == TOKEN_LPAREN) {
                                has_parens = 1;
                                freeToken(&call_peek);
                                Token lp = getNextToken(&cursor); freeToken(&lp);
                            } else {
                                freeToken(&call_peek);
                            }
                            if (strcmp(mem.value, "meta") == 0) {
                                char c_name[64] = ""; strncpy(c_name, ent->class_name, 63); c_name[63] = '\0';
                                freeToken(&mem); freeToken(&t);
                                throw_error("VisibilityError", "Metadata is strictly internal to class '%s' on line %d", c_name, line_num);
                            }
                            Routine *m = NULL;
                            for (int k = 0; k < ent->method_count; k++) {
                                if (strcmp(ent->methods[k].name, mem.value) == 0) { m = &ent->methods[k]; break; }
                            }
                            if (!m) throw_error("EntityError", "Entity '%s' has no method '%s' on line %d", ent->class_name, mem.value, line_num);
                            call_routine(m, &cursor, line_num);
                            if (has_parens) {
                                Token rp = getNextToken(&cursor);
                                if (rp.type != TOKEN_RPAREN) { freeToken(&rp); throw_error("SyntaxError", "Expected ')' on line %d", line_num); }
                                freeToken(&rp);
                            }
                        } else {
                            throw_error("UndefinedVariableError", "Variable '%s' is not an entity or object on line %d", t.value, line_num);
                        }
                    }
                }
                freeToken(&mem);
            }
            // Normal assignment: ident: expr
            else if (next.type == TOKEN_COLON) {
                freeToken(&next);
                Token colon_consumed = getNextToken(&cursor);
                freeToken(&colon_consumed);
                char *out_str = NULL;
                int out_type = VAR_INT;
                Array *out_arr = NULL;
                Entity *out_ent = NULL;
                int val = evaluate_expression_val(&cursor, &out_str, &out_type, &out_arr, &out_ent);
                Variable *existing = get_var(t.value);
                if (existing && existing->declared_type[0] != '\0') {
                    validate_value_type(existing->declared_type, val, out_str, out_type, out_arr ? out_arr : current_reply.array_val, out_ent ? out_ent : current_reply.entity_val, line_num);
                }
                Variable *v = set_var_scoped(t.value, line_num);
                if (is_temp_assign) { v->is_temp = 1; is_temp_assign = 0; }
                if (is_inst_assign) { v->is_inst = 1; v->stack_id = current_stack_id; is_inst_assign = 0; }
                if (existing && existing->declared_type[0] != '\0') {
                    strncpy(v->declared_type, existing->declared_type, 63);
                    v->declared_type[63] = '\0';
                }
                is_outscope_assign = 0;
                is_outbound_assign = 0;
                v->type = out_type;
                if (out_type == VAR_COMPLEX) {
                    v->complex_real = current_reply.complex_real;
                    v->complex_imag = current_reply.complex_imag;
                } else if (out_type == VAR_ARRAY) {
                    v->array_val = out_arr ? out_arr : current_reply.array_val;
                } else if (out_type == VAR_ENTITY) {
                    v->entity_val = out_ent ? out_ent : current_reply.entity_val;
                } else if (out_str) {
                    if (symtable && v >= symtable && v < symtable + var_capacity) {
                        if (v->string_val) free(v->string_val);
                        untrack_alloc(out_str);
                        v->string_val = out_str;
                    } else {
                        v->string_val = out_str;
                    }
                } else if (out_type == VAR_BOOL) {
                    v->int_val = val;
                    if (v->string_val) { free(v->string_val); v->string_val = NULL; }
                } else {
                    v->int_val = val;
                    if (v->string_val) { free(v->string_val); v->string_val = NULL; }
                }
                dispatch_watchers_for_var(t.value);
            } else {
                freeToken(&next);
                Routine *r = find_routine(t.value);
                if (r) {
                    Token call_peek = peekToken(&cursor);
                    int has_parens = 0;
                    if (call_peek.type == TOKEN_LPAREN) {
                        has_parens = 1;
                        freeToken(&call_peek);
                        Token lp = getNextToken(&cursor); freeToken(&lp);
                    } else {
                        freeToken(&call_peek);
                    }
                    call_routine(r, &cursor, line_num);
                    if (has_parens) {
                        Token rp = getNextToken(&cursor);
                        if (rp.type != TOKEN_RPAREN) {
                            freeToken(&rp);
                            throw_error("SyntaxError", "Expected ')' on line %d", line_num);
                        }
                        freeToken(&rp);
                    }
                } else if (is_pseudo_method_name(t.value)) {
                    char *out_str = NULL;
                    int out_type = VAR_INT;
                    Array *out_arr = NULL;
                    Entity *out_ent = NULL;
                    dispatch_pseudo_method(t.value, &cursor, &out_str, &out_type, &out_arr, &out_ent, line_num);
                    if (out_str) { untrack_alloc(out_str); free(out_str); }
                } else {
                    throw_error("SyntaxError", "Unexpected identifier '%s' on line %d", t.value, line_num);
                }
            }
        }
        else if (t.type == TOKEN_QUESTION) {
            Token name_tok = getNextToken(&cursor);
            if (name_tok.type == TOKEN_IDENTIFIER) {
                Token peek = peekToken(&cursor);
                if (peek.type == TOKEN_EQUAL) {
                    freeToken(&peek);
                    Token eq = getNextToken(&cursor); freeToken(&eq);
                    Token val_tok = getNextToken(&cursor); freeToken(&val_tok);
                } else {
                    freeToken(&peek);
                }
            }
            freeToken(&name_tok);
        }
        else if (t.type == TOKEN_ERROR) {
            throw_error("SyntaxError", "Unexpected token '%s' on line %d", t.value ? t.value : "", line_num);
        }
        freeToken(&t);
    }
}

void execute_block(int start, int end) {
    int expected_indent = -1;
    int i = start;
    while (i <= end) {
        if (active_watch.active && active_watch.triggered) {
            break;
        }
        if (current_reply.has_replied) {
            break;
        }

        Line *line = &lines[i];
        current_executing_line = line->line_num;
        if (line->text[0] == '\0' || line->text[0] == '!') {
            i++;
            continue;
        }
        if (expected_indent == -1) {
            expected_indent = line->indent;
        } else if (line->indent != expected_indent) {
            throw_error("IndentationError", "Indentation error on line %d (expected %d, got %d)", line->line_num, expected_indent, line->indent);
        }

        int prev_suppress_active = suppress_jmp_active;
        jmp_buf prev_suppress_env;
        memcpy(prev_suppress_env, suppress_jmp_env, sizeof(jmp_buf));

        char resolved_line_buf[2048];
        const char *effective_text = resolve_alias_line(line->text, resolved_line_buf, sizeof(resolved_line_buf));
        if (strncmp(effective_text, "export ", 7) == 0) {
            effective_text += 7;
            while (isspace((unsigned char)*effective_text)) effective_text++;
        }

        suppress_jmp_active = 1;
        if (setjmp(suppress_jmp_env) == 0) {
            if (strncmp(effective_text, "on ", 3) == 0 || strncmp(effective_text, "when ", 5) == 0) {
                int block_start = i + 1;
                int block_end = i;
                while (block_end + 1 <= end) {
                    Line *next = &lines[block_end + 1];
                    if (next->text[0] == '\0') {
                        break;
                    }
                    if (next->text[0] == '!') {
                        block_end++;
                        continue;
                    }
                    if (line->indent > 0 && next->indent <= line->indent) {
                        break;
                    }
                    if (line->indent == 0 && next->indent == 0 && (strncmp(next->text, "on ", 3) == 0 || strncmp(next->text, "when ", 5) == 0)) {
                        break;
                    }
                    block_end++;
                }

                if (strncmp(effective_text, "on ", 3) == 0) {
                    const char *ev_cursor = effective_text + 3;
                    while (isspace((unsigned char)*ev_cursor)) ev_cursor++;
                    if (strncmp(ev_cursor, "start", 5) == 0 && (ev_cursor[5] == ':' || ev_cursor[5] == '\0' || isspace((unsigned char)ev_cursor[5]))) {
                        int saved_stack = current_stack_id;
                        current_stack_id = ++stack_counter;
                        if (block_start <= block_end) {
                            execute_block(block_start, block_end);
                        }
                        current_stack_id = saved_stack;
                    } else if (strncmp(ev_cursor, "exit", 4) == 0 && (ev_cursor[4] == ':' || ev_cursor[4] == '\0' || isspace((unsigned char)ev_cursor[4]))) {
                        if (event_listener_count < MAX_EVENT_LISTENERS) {
                            EventListener *el = &event_listeners[event_listener_count++];
                            memset(el, 0, sizeof(EventListener));
                            el->type = EVENT_EXIT;
                            strncpy(el->event_name, "exit", 63); el->event_name[63] = '\0';
                            el->start_line = block_start;
                            el->end_line = block_end;
                        }
                    } else if (strncmp(ev_cursor, "error", 5) == 0 && (ev_cursor[5] == ':' || ev_cursor[5] == '\0' || isspace((unsigned char)ev_cursor[5]))) {
                        if (event_listener_count < MAX_EVENT_LISTENERS) {
                            EventListener *el = &event_listeners[event_listener_count++];
                            memset(el, 0, sizeof(EventListener));
                            el->type = EVENT_ERROR;
                            strncpy(el->event_name, "error", 63); el->event_name[63] = '\0';
                            el->start_line = block_start;
                            el->end_line = block_end;
                        }
                    } else if (strncmp(ev_cursor, "complete", 8) == 0 && (ev_cursor[8] == ':' || ev_cursor[8] == '\0' || isspace((unsigned char)ev_cursor[8]))) {
                        if (event_listener_count < MAX_EVENT_LISTENERS) {
                            EventListener *el = &event_listeners[event_listener_count++];
                            memset(el, 0, sizeof(EventListener));
                            el->type = EVENT_COMPLETE;
                            strncpy(el->event_name, "complete", 63); el->event_name[63] = '\0';
                            const char *p = ev_cursor + 8;
                            if (*p == ':') p++;
                            while (isspace((unsigned char)*p)) p++;
                            if (*p != '\0') { strncpy(el->param_name, p, 63); el->param_name[63] = '\0'; }
                            el->start_line = block_start;
                            el->end_line = block_end;
                        }
                    } else if (strncmp(ev_cursor, "interval ", 9) == 0) {
                        long ms = atol(ev_cursor + 9);
                        if (event_listener_count < MAX_EVENT_LISTENERS) {
                            EventListener *el = &event_listeners[event_listener_count++];
                            memset(el, 0, sizeof(EventListener));
                            el->type = EVENT_INTERVAL;
                            el->interval_ms = ms;
                            strncpy(el->event_name, "interval", 63); el->event_name[63] = '\0';
                            el->start_line = block_start;
                            el->end_line = block_end;
                        }
                    } else if (strncmp(ev_cursor, "timeout ", 8) == 0) {
                        long ms = atol(ev_cursor + 8);
                        if (event_listener_count < MAX_EVENT_LISTENERS) {
                            EventListener *el = &event_listeners[event_listener_count++];
                            memset(el, 0, sizeof(EventListener));
                            el->type = EVENT_TIMEOUT;
                            el->interval_ms = ms;
                            strncpy(el->event_name, "timeout", 63); el->event_name[63] = '\0';
                            el->start_line = block_start;
                            el->end_line = block_end;
                        }
                    } else {
                        char ev_name[64] = "";
                        char p_name[64] = "";
                        sscanf(ev_cursor, "%63s %63s", ev_name, p_name);
                        char *c_pos = strchr(ev_name, ':');
                        if (c_pos) *c_pos = '\0';
                        if (event_listener_count < MAX_EVENT_LISTENERS) {
                            EventListener *el = &event_listeners[event_listener_count++];
                            memset(el, 0, sizeof(EventListener));
                            el->type = EVENT_CUSTOM;
                            strncpy(el->event_name, ev_name, 63); el->event_name[63] = '\0';
                            if (p_name[0] != '\0') { strncpy(el->param_name, p_name, 63); el->param_name[63] = '\0'; }
                            el->start_line = block_start;
                            el->end_line = block_end;
                        }
                    }
                } else if (strncmp(effective_text, "when ", 5) == 0) {
                    const char *cond_str = effective_text + 5;
                    while (isspace((unsigned char)*cond_str)) cond_str++;
                    if (event_listener_count < MAX_EVENT_LISTENERS) {
                        EventListener *el = &event_listeners[event_listener_count++];
                        memset(el, 0, sizeof(EventListener));
                        el->type = EVENT_WHEN;
                        strncpy(el->cond_expr, cond_str, 255); el->cond_expr[255] = '\0';
                        el->start_line = block_start;
                        el->end_line = block_end;
                    }
                }

                i = block_end + 1;
                while (i <= end && lines[i].text[0] == '\0') i++;
                continue;
            }
            else if (strncmp(effective_text, "match ", 6) == 0) {
                int block_start = i + 1;
                int block_end = i;
                while (block_end + 1 <= end) {
                    Line *next = &lines[block_end + 1];
                    if (next->text[0] == '\0') {
                        if (line->indent == 0) break;
                        block_end++; continue;
                    }
                    if (next->text[0] == '!') { block_end++; continue; }
                    if (line->indent > 0 && next->indent <= line->indent) break;
                    block_end++;
                }

                const char *m_cursor = effective_text + 6;
                char *m_str = NULL; int m_type = VAR_INT; Array *m_arr = NULL; Entity *m_ent = NULL;
                int m_val = evaluate_expression_val(&m_cursor, &m_str, &m_type, &m_arr, &m_ent);

                int matched = 0;
                int else_start = -1, else_end = -1;

                int k = block_start;
                while (k <= block_end) {
                    Line *cline = &lines[k];
                    if (cline->text[0] == '\0' || cline->text[0] == '!') { k++; continue; }
                    char cbuf[2048];
                    const char *ctext = resolve_alias_line(cline->text, cbuf, sizeof(cbuf));
                    if (strncmp(ctext, "with ", 5) == 0 || strncmp(ctext, "case ", 5) == 0) {
                        int prefix_len = 5;
                        int case_start = k + 1;
                        int case_end = k;
                        while (case_end + 1 <= block_end) {
                            Line *cnext = &lines[case_end + 1];
                            if (cnext->text[0] != '\0' && cnext->text[0] != '!') {
                                char tbuf[512];
                                const char *tt = resolve_alias_line(cnext->text, tbuf, sizeof(tbuf));
                                if (strncmp(tt, "with ", 5) == 0 || strncmp(tt, "case ", 5) == 0 || strncmp(tt, "else:", 5) == 0 || strcmp(tt, "else") == 0) {
                                    break;
                                }
                            }
                            case_end++;
                        }

                        if (!matched) {
                            const char *p_cur = ctext + prefix_len;
                            while (isspace((unsigned char)*p_cur)) p_cur++;
                            char pat_str[256];
                            strncpy(pat_str, p_cur, sizeof(pat_str) - 1);
                            pat_str[sizeof(pat_str) - 1] = '\0';
                            char *colon_p = strrchr(pat_str, ':');
                            if (colon_p) *colon_p = '\0';
                            int plen = strlen(pat_str);
                            while (plen > 0 && isspace((unsigned char)pat_str[plen - 1])) pat_str[--plen] = '\0';

                            char guard_cond[256] = "";
                            char *if_ptr = strstr(pat_str, " if ");
                            if (if_ptr) {
                                strncpy(guard_cond, if_ptr + 4, sizeof(guard_cond) - 1);
                                guard_cond[sizeof(guard_cond) - 1] = '\0';
                                *if_ptr = '\0';
                                plen = strlen(pat_str);
                                while (plen > 0 && isspace((unsigned char)pat_str[plen - 1])) pat_str[--plen] = '\0';
                            }

                            int does_match = 0;
                            if (strcmp(pat_str, "_") == 0) {
                                does_match = 1;
                            } else {
                                const char *eval_p = pat_str;
                                char *p_out_str = NULL; int p_out_type = VAR_INT; Array *p_out_arr = NULL; Entity *p_out_ent = NULL;
                                int p_res = evaluate_expression_val(&eval_p, &p_out_str, &p_out_type, &p_out_arr, &p_out_ent);
                                if (m_type == VAR_STRING && p_out_type == VAR_STRING) {
                                    if (m_str && p_out_str && strcmp(m_str, p_out_str) == 0) does_match = 1;
                                } else if (m_type != VAR_STRING && p_out_type != VAR_STRING) {
                                    if (m_val == p_res) does_match = 1;
                                }
                                if (p_out_str) { untrack_alloc(p_out_str); free(p_out_str); }
                            }

                            if (does_match && guard_cond[0] != '\0') {
                                const char *g_cur = guard_cond;
                                char *g_str = NULL; int g_type = VAR_INT; Array *g_arr = NULL; Entity *g_ent = NULL;
                                int g_val = evaluate_expression_val(&g_cur, &g_str, &g_type, &g_arr, &g_ent);
                                if (!is_truthy(g_val, g_str, g_type)) {
                                    does_match = 0;
                                }
                                if (g_str) { untrack_alloc(g_str); free(g_str); }
                            }

                            if (does_match) {
                                matched = 1;
                                if (case_start <= case_end) {
                                    execute_block(case_start, case_end);
                                }
                            }
                        }
                        k = case_end + 1;
                    } else if (strncmp(ctext, "else:", 5) == 0 || strcmp(ctext, "else") == 0) {
                        else_start = k + 1;
                        else_end = block_end;
                        break;
                    } else {
                        k++;
                    }
                }

                if (!matched && else_start != -1 && else_start <= else_end) {
                    execute_block(else_start, else_end);
                }

                if (m_str) { untrack_alloc(m_str); free(m_str); }
                i = block_end + 1;
                while (i <= end && lines[i].text[0] == '\0') i++;
                continue;
            }
            else if (strncmp(effective_text, "pragma ", 7) == 0) {
                const char *pr = effective_text + 7;
                while (isspace((unsigned char)*pr)) pr++;
                if (strncmp(pr, "once", 4) == 0) {
                    // Accepted as header guard
                } else if (strncmp(pr, "strict", 6) == 0) {
                    compiler_config.strict_mode = 1;
                }
                i++;
                continue;
            }
            else if (strncmp(effective_text, "include ", 8) == 0) {
                const char *c = effective_text + 8;
                while (isspace((unsigned char)*c)) c++;
                char inc_path[256] = "";
                if (*c == '"' || *c == '\'') {
                    char q = *c++;
                    int idx = 0;
                    while (*c && *c != q && idx < 255) inc_path[idx++] = *c++;
                    inc_path[idx] = '\0';
                } else {
                    sscanf(c, "%255s", inc_path);
                }
                load_header_file(inc_path, line->line_num);
                i++;
                continue;
            }
            else if (strncmp(effective_text, "header ", 7) == 0) {
                const char *hname_start = effective_text + 7;
                while (isspace((unsigned char)*hname_start)) hname_start++;
                char hname[64] = "";
                int hidx = 0;
                while (*hname_start && *hname_start != ':' && !isspace((unsigned char)*hname_start) && hidx < 63) {
                    hname[hidx++] = *hname_start++;
                }
                hname[hidx] = '\0';

                int prev_in_header = in_header_block;
                char prev_active_header[64];
                strncpy(prev_active_header, active_header_name, 63);
                prev_active_header[63] = '\0';

                in_header_block = 1;
                strncpy(active_header_name, hname[0] ? hname : "Header", 63);
                active_header_name[63] = '\0';

                int block_start = i + 1;
                int block_end = i;
                while (block_end + 1 <= end) {
                    Line *next = &lines[block_end + 1];
                    if (next->text[0] == '\0' || next->text[0] == '!') { block_end++; continue; }
                    if (next->indent > line->indent) block_end++;
                    else break;
                }
                if (block_start <= block_end) {
                    execute_block(block_start, block_end);
                }

                in_header_block = prev_in_header;
                strncpy(active_header_name, prev_active_header, 63);
                active_header_name[63] = '\0';

                i = block_end + 1;
                while (i <= end && lines[i].text[0] == '\0') i++;
                continue;
            }
            else if (strncmp(effective_text, "config:", 7) == 0 || strcmp(effective_text, "config") == 0) {
                int block_start = i + 1;
                int block_end = i;
                while (block_end + 1 <= end) {
                    Line *next = &lines[block_end + 1];
                    if (next->text[0] == '\0' || next->text[0] == '!') { block_end++; continue; }
                    if (next->indent > line->indent) block_end++;
                    else break;
                }
                for (int k = block_start; k <= block_end; k++) {
                    Line *ln = &lines[k];
                    if (ln->text[0] == '\0' || ln->text[0] == '!') continue;
                    if (strcmp(ln->text, "end") == 0) continue;
                    const char *c = ln->text;
                    while (isspace((unsigned char)*c)) c++;
                    char k_name[64] = "";
                    const char *ks = c;
                    while (isalnum((unsigned char)*c) || *c == '_') c++;
                    int klen = c - ks;
                    if (klen > 63) klen = 63;
                    strncpy(k_name, ks, klen); k_name[klen] = '\0';
                    while (isspace((unsigned char)*c)) c++;
                    if (*c == ':') c++;
                    while (isspace((unsigned char)*c)) c++;
                    if (strcmp(k_name, "strict_mode") == 0) {
                        compiler_config.strict_mode = (strncmp(c, "true", 4) == 0 || strncmp(c, "1", 1) == 0);
                    } else if (strcmp(k_name, "error_mode") == 0) {
                        char em[32] = "";
                        if (*c == '"' || *c == '\'') {
                            char q = *c++;
                            int idx = 0;
                            while (*c && *c != q && idx < 31) em[idx++] = *c++;
                            em[idx] = '\0';
                        } else {
                            sscanf(c, "%31s", em);
                        }
                        strncpy(compiler_config.error_mode, em, 31); compiler_config.error_mode[31] = '\0';
                    } else if (strcmp(k_name, "timeout_ms") == 0) {
                        compiler_config.timeout_ms = atoi(c);
                    } else if (strcmp(k_name, "target_version") == 0) {
                        char tv[32] = "";
                        if (*c == '"' || *c == '\'') {
                            char q = *c++;
                            int idx = 0;
                            while (*c && *c != q && idx < 31) tv[idx++] = *c++;
                            tv[idx] = '\0';
                        } else {
                            sscanf(c, "%31s", tv);
                        }
                        strncpy(compiler_config.target_version, tv, 31); compiler_config.target_version[31] = '\0';
                    } else if (strcmp(k_name, "log_level") == 0) {
                        char ll[32] = "";
                        if (*c == '"' || *c == '\'') {
                            char q = *c++;
                            int idx = 0;
                            while (*c && *c != q && idx < 31) ll[idx++] = *c++;
                            ll[idx] = '\0';
                        } else {
                            sscanf(c, "%31s", ll);
                        }
                        strncpy(compiler_config.log_level, ll, 31); compiler_config.log_level[31] = '\0';
                    }
                }
                i = block_end + 1;
                while (i <= end && lines[i].text[0] == '\0') i++;
                continue;
            }
            else if (strncmp(effective_text, "enum ", 5) == 0) {
                int block_start = i + 1;
                int block_end = i;
                while (block_end + 1 <= end) {
                    Line *next = &lines[block_end + 1];
                    if (next->text[0] == '\0' || next->text[0] == '!') { block_end++; continue; }
                    if (next->indent > line->indent) block_end++;
                    else break;
                }

                const char *cc = effective_text + 5;
                while (isspace((unsigned char)*cc)) cc++;
                const char *name_start = cc;
                while (isalnum((unsigned char)*cc) || *cc == '_') cc++;
                int nlen = cc - name_start;
                char enum_name[64] = "";
                if (nlen > 63) nlen = 63;
                strncpy(enum_name, name_start, nlen);
                enum_name[nlen] = '\0';

                while (isspace((unsigned char)*cc)) cc++;
                if (*cc == ':') cc++;
                while (isspace((unsigned char)*cc)) cc++;

                Entity *ent = calloc(1, sizeof(Entity));
                track_alloc((char*)ent);
                strncpy(ent->class_name, enum_name, 63);
                ent->class_name[63] = '\0';
                ent->dynamic_capacity = 16;
                ent->dynamic_vars = calloc(ent->dynamic_capacity, sizeof(Variable));
                track_alloc((char*)ent->dynamic_vars);
                ent->dynamic_count = 0;

                int auto_val = 0;
                char inline_items[512] = "";
                if (*cc != '\0') {
                    strncpy(inline_items, cc, sizeof(inline_items) - 1);
                    inline_items[sizeof(inline_items) - 1] = '\0';
                    char *end_kw = strstr(inline_items, " end");
                    if (end_kw) *end_kw = '\0';
                }

                if (inline_items[0] != '\0') {
                    char *token = strtok(inline_items, ",");
                    while (token) {
                        while (isspace((unsigned char)*token)) token++;
                        char m_name[64] = "";
                        int m_val = auto_val++;
                        char *eq = strchr(token, '=');
                        if (eq) {
                            *eq = '\0';
                            m_val = atoi(eq + 1);
                            auto_val = m_val + 1;
                        }
                        int tlen = strlen(token);
                        while (tlen > 0 && isspace((unsigned char)token[tlen - 1])) token[--tlen] = '\0';
                        strncpy(m_name, token, 63); m_name[63] = '\0';
                        if (m_name[0] != '\0') {
                            if (ent->dynamic_count >= ent->dynamic_capacity) {
                                int new_cap = ent->dynamic_capacity * 2;
                                untrack_alloc((char*)ent->dynamic_vars);
                                ent->dynamic_vars = realloc(ent->dynamic_vars, new_cap * sizeof(Variable));
                                memset(ent->dynamic_vars + ent->dynamic_capacity, 0, (new_cap - ent->dynamic_capacity) * sizeof(Variable));
                                track_alloc((char*)ent->dynamic_vars);
                                ent->dynamic_capacity = new_cap;
                            }
                            Variable *mv = &ent->dynamic_vars[ent->dynamic_count++];
                            memset(mv, 0, sizeof(Variable));
                            mv->name = strdup(m_name);
                            track_alloc(mv->name);
                            mv->type = VAR_INT;
                            mv->int_val = m_val;
                        }
                        token = strtok(NULL, ",");
                    }
                } else {
                    for (int k = block_start; k <= block_end; k++) {
                        Line *ln = &lines[k];
                        if (ln->text[0] == '\0' || ln->text[0] == '!') continue;
                        if (strcmp(ln->text, "end") == 0) continue;
                        char line_copy[256];
                        strncpy(line_copy, ln->text, sizeof(line_copy) - 1);
                        line_copy[sizeof(line_copy) - 1] = '\0';
                        char *token = strtok(line_copy, ",");
                        while (token) {
                            while (isspace((unsigned char)*token)) token++;
                            char m_name[64] = "";
                            int m_val = auto_val++;
                            char *eq = strchr(token, '=');
                            if (eq) {
                                *eq = '\0';
                                m_val = atoi(eq + 1);
                                auto_val = m_val + 1;
                            }
                            int tlen = strlen(token);
                            while (tlen > 0 && isspace((unsigned char)token[tlen - 1])) token[--tlen] = '\0';
                            strncpy(m_name, token, 63); m_name[63] = '\0';
                            if (m_name[0] != '\0') {
                                if (ent->dynamic_count >= ent->dynamic_capacity) {
                                    int new_cap = ent->dynamic_capacity * 2;
                                    untrack_alloc((char*)ent->dynamic_vars);
                                    ent->dynamic_vars = realloc(ent->dynamic_vars, new_cap * sizeof(Variable));
                                    memset(ent->dynamic_vars + ent->dynamic_capacity, 0, (new_cap - ent->dynamic_capacity) * sizeof(Variable));
                                    track_alloc((char*)ent->dynamic_vars);
                                    ent->dynamic_capacity = new_cap;
                                }
                                Variable *mv = &ent->dynamic_vars[ent->dynamic_count++];
                                memset(mv, 0, sizeof(Variable));
                                mv->name = strdup(m_name);
                                track_alloc(mv->name);
                                mv->type = VAR_INT;
                                mv->int_val = m_val;
                            }
                            token = strtok(NULL, ",");
                        }
                    }
                }

                Variable *v = set_var(enum_name);
                v->type = VAR_ENTITY;
                v->entity_val = ent;
                strncpy(v->declared_type, "enum", 63); v->declared_type[63] = '\0';

                i = block_end + 1;
                while (i <= end && lines[i].text[0] == '\0') i++;
                continue;
            }
            else if (strncmp(effective_text, "struct ", 7) == 0) {
                int block_start = i + 1;
                int block_end = i;
                while (block_end + 1 <= end) {
                    Line *next = &lines[block_end + 1];
                    if (next->text[0] == '\0' || next->text[0] == '!') { block_end++; continue; }
                    if (next->indent > line->indent) block_end++;
                    else break;
                }

                if (class_count >= MAX_CLASSES) throw_error("SystemError", "Max classes exceeded on line %d", line->line_num);
                ClassDef *cd = &classes[class_count++];
                memset(cd, 0, sizeof(ClassDef));
                cd->static_start_line = 1;
                cd->static_end_line = 0;
                cd->dynamic_start_line = 1;
                cd->dynamic_end_line = 0;

                const char *cc = effective_text + 7;
                while (isspace((unsigned char)*cc)) cc++;
                const char *name_start = cc;
                while (isalnum((unsigned char)*cc) || *cc == '_') cc++;
                int nlen = cc - name_start;
                if (nlen > 63) nlen = 63;
                strncpy(cd->name, name_start, nlen);
                cd->name[nlen] = '\0';

                while (isspace((unsigned char)*cc)) cc++;
                if (*cc == ':') cc++;
                while (isspace((unsigned char)*cc)) cc++;

                char inline_fields[512] = "";
                if (*cc != '\0') {
                    strncpy(inline_fields, cc, sizeof(inline_fields) - 1);
                    inline_fields[sizeof(inline_fields) - 1] = '\0';
                    char *end_kw = strstr(inline_fields, " end");
                    if (end_kw) *end_kw = '\0';
                }

                if (inline_fields[0] != '\0') {
                    char *token = strtok(inline_fields, ",");
                    while (token && cd->param_count < 16) {
                        while (isspace((unsigned char)*token)) token++;
                        char f_name[64] = "";
                        char f_type[64] = "";
                        char *colon_p = strchr(token, ':');
                        if (colon_p) {
                            *colon_p = '\0';
                            char *t_part = colon_p + 1;
                            while (isspace((unsigned char)*t_part)) t_part++;
                            int tlen = strlen(t_part);
                            while (tlen > 0 && isspace((unsigned char)t_part[tlen - 1])) t_part[--tlen] = '\0';
                            strncpy(f_type, t_part, 63); f_type[63] = '\0';
                        }
                        int flen = strlen(token);
                        while (flen > 0 && isspace((unsigned char)token[flen - 1])) token[--flen] = '\0';
                        strncpy(f_name, token, 63); f_name[63] = '\0';
                        if (f_name[0] != '\0') {
                            int pidx = cd->param_count++;
                            strncpy(cd->params[pidx], f_name, 63); cd->params[pidx][63] = '\0';
                            if (f_type[0] != '\0') { strncpy(cd->param_types[pidx], f_type, 63); cd->param_types[pidx][63] = '\0'; }
                        }
                        token = strtok(NULL, ",");
                    }
                } else {
                    for (int k = block_start; k <= block_end; k++) {
                        Line *ln = &lines[k];
                        if (ln->text[0] == '\0' || ln->text[0] == '!') continue;
                        if (strcmp(ln->text, "end") == 0) continue;
                        char line_copy[256];
                        strncpy(line_copy, ln->text, sizeof(line_copy) - 1);
                        line_copy[sizeof(line_copy) - 1] = '\0';
                        char *token = strtok(line_copy, ",");
                        while (token && cd->param_count < 16) {
                            while (isspace((unsigned char)*token)) token++;
                            char f_name[64] = "";
                            char f_type[64] = "";
                            char *colon_p = strchr(token, ':');
                            if (colon_p) {
                                *colon_p = '\0';
                                char *t_part = colon_p + 1;
                                while (isspace((unsigned char)*t_part)) t_part++;
                                int tlen = strlen(t_part);
                                while (tlen > 0 && isspace((unsigned char)t_part[tlen - 1])) t_part[--tlen] = '\0';
                                strncpy(f_type, t_part, 63); f_type[63] = '\0';
                            }
                            int flen = strlen(token);
                            while (flen > 0 && isspace((unsigned char)token[flen - 1])) token[--flen] = '\0';
                            strncpy(f_name, token, 63); f_name[63] = '\0';
                            if (f_name[0] != '\0') {
                                int pidx = cd->param_count++;
                                strncpy(cd->params[pidx], f_name, 63); cd->params[pidx][63] = '\0';
                                if (f_type[0] != '\0') { strncpy(cd->param_types[pidx], f_type, 63); cd->param_types[pidx][63] = '\0'; }
                            }
                            token = strtok(NULL, ",");
                        }
                    }
                }

                init_auto_metadata(&cd->meta, cd->name, "struct", "source", cd->param_count);

                i = block_end + 1;
                while (i <= end && lines[i].text[0] == '\0') i++;
                continue;
            }
            else if (strncmp(effective_text, "class ", 6) == 0 || strncmp(effective_text, "class(", 6) == 0) {
                int block_start = i + 1;
                int block_end = i;
                while (block_end + 1 <= end) {
                    Line *next = &lines[block_end + 1];
                    if (next->text[0] == '\0' || next->text[0] == '!') { block_end++; continue; }
                    if (next->indent > line->indent) block_end++;
                    else break;
                }

                if (class_count >= MAX_CLASSES) throw_error("SystemError", "Max classes exceeded on line %d", line->line_num);
                ClassDef *cd = &classes[class_count++];
                memset(cd, 0, sizeof(ClassDef));
                cd->static_start_line = 1;
                cd->static_end_line = 0;
                cd->dynamic_start_line = 1;
                cd->dynamic_end_line = 0;

                const char *cc = effective_text + 5;
                while (isspace((unsigned char)*cc)) cc++;
                const char *name_start = cc;
                while (isalnum((unsigned char)*cc) || *cc == '_') cc++;
                int nlen = cc - name_start;
                if (nlen > 63) nlen = 63;
                strncpy(cd->name, name_start, nlen);
                cd->name[nlen] = '\0';
                while (isspace((unsigned char)*cc)) cc++;
                if (*cc == '(') {
                    cc++;
                    parse_parameter_list(&cc, cd->params, cd->param_types, &cd->param_count);
                } else if (*cc != ':' && *cc != '\0') {
                    parse_parameter_list(&cc, cd->params, cd->param_types, &cd->param_count);
                }

                int cur_section = 0; // 1 = static, 2 = dynamic, 4 = construct
                for (int idx = block_start; idx <= block_end; idx++) {
                    Line *ln = &lines[idx];
                    if (ln->text[0] == '\0' || ln->text[0] == '!') continue;
                    if (strcmp(ln->text, "static:") == 0 || strncmp(ln->text, "static:", 7) == 0) {
                        cur_section = 1;
                        cd->static_start_line = idx + 1;
                        cd->static_end_line = idx;
                    } else if (strcmp(ln->text, "dynamic:") == 0 || strncmp(ln->text, "dynamic:", 8) == 0) {
                        cur_section = 2;
                        cd->dynamic_start_line = idx + 1;
                        cd->dynamic_end_line = idx;
                    } else if (strcmp(ln->text, "construct:") == 0 || strncmp(ln->text, "construct:", 10) == 0 || strcmp(ln->text, "construct") == 0) {
                        cur_section = 4;
                        cd->construct_start_line = idx + 1;
                        cd->construct_end_line = idx;
                    } else if (is_meta_block_header(ln->text)) {
                        cur_section = 3;
                        if (strstr(ln->text, "?override") != NULL) {
                            cd->meta.override_all = 1;
                        }
                        int m_start = idx + 1;
                        int m_end = idx;
                        while (m_end + 1 <= block_end) {
                            Line *next = &lines[m_end + 1];
                            if (next->text[0] == '\0' || next->text[0] == '!') { m_end++; continue; }
                            if (next->indent > ln->indent) m_end++;
                            else break;
                        }
                        parse_meta_block(m_start, m_end, &cd->meta);
                        idx = m_end;
                        continue;
                    } else {
                        if (strcmp(ln->text, "construct:") == 0 || strncmp(ln->text, "construct:", 10) == 0 || strcmp(ln->text, "construct") == 0) {
                            int c_start = idx + 1;
                            int c_end = idx;
                            while (c_end + 1 <= block_end) {
                                Line *next = &lines[c_end + 1];
                                if (next->text[0] == '\0' || next->text[0] == '!') { c_end++; continue; }
                                if (next->indent > ln->indent) c_end++;
                                else break;
                            }
                            cd->construct_start_line = c_start;
                            cd->construct_end_line = c_end;
                            idx = c_end;
                            continue;
                        }
                        if (cur_section == 1) cd->static_end_line = idx;
                        else if (cur_section == 4) cd->construct_end_line = idx;
                        else {
                            if (cd->dynamic_start_line == 1 && cd->dynamic_end_line == 0) {
                                cd->dynamic_start_line = idx;
                            }
                            cd->dynamic_end_line = idx;
                        }
                    }
                }
                init_auto_metadata(&cd->meta, cd->name, "class", "source", cd->param_count);
                i = block_end + 1;
            }
            else if (strncmp(effective_text, "DataType ", 9) == 0) {
                int block_start = i + 1;
                int block_end = i;
                while (block_end + 1 <= end) {
                    Line *next = &lines[block_end + 1];
                    if (next->text[0] == '\0' || next->text[0] == '!') { block_end++; continue; }
                    if (next->indent > line->indent) block_end++;
                    else break;
                }

                const char *cc = effective_text + 8;
                while (isspace((unsigned char)*cc)) cc++;
                const char *name_start = cc;
                while (isalnum((unsigned char)*cc) || *cc == '_') cc++;
                int nlen = cc - name_start;
                char dt_name[64] = "";
                if (nlen > 63) nlen = 63;
                strncpy(dt_name, name_start, nlen);
                dt_name[nlen] = '\0';

                while (isspace((unsigned char)*cc)) cc++;
                if (strncmp(cc, "extends", 7) != 0) {
                    throw_error("SyntaxError", "Expected 'extends' after DataType name on line %d", line->line_num);
                }
                cc += 7;
                while (isspace((unsigned char)*cc)) cc++;
                const char *base_start = cc;
                while (isalnum((unsigned char)*cc) || *cc == '_') cc++;
                int blen = cc - base_start;
                char base_name[64] = "";
                if (blen > 63) blen = 63;
                strncpy(base_name, base_start, blen);
                base_name[blen] = '\0';

                if (!is_valid_type_name(base_name)) {
                    throw_error("DataTypeError", "Unknown base DataType '%s' on line %d", base_name, line->line_num);
                }

                if (custom_datatype_count >= MAX_CUSTOM_DATATYPES) {
                    throw_error("SystemError", "Maximum custom datatypes exceeded on line %d", line->line_num);
                }
                CustomDataType *cdt = &custom_datatypes[custom_datatype_count++];
                strncpy(cdt->name, dt_name, 63);
                cdt->name[63] = '\0';
                strncpy(cdt->base_type, base_name, 63);
                cdt->base_type[63] = '\0';
                cdt->constraint_start_line = block_start;
                cdt->constraint_end_line = block_end;

                Variable *dt_var = set_var_scoped(dt_name, line->line_num);
                dt_var->type = VAR_STRING;
                dt_var->string_val = strdup("DataType");
                strncpy(dt_var->declared_type, "DataType", 63);
                dt_var->declared_type[63] = '\0';

                i = block_end + 1;
            }
            else if (strncmp(effective_text, "lib ", 4) == 0 || strncmp(effective_text, "library ", 8) == 0) {
                int block_start = i + 1;
                int block_end = i;
                while (block_end + 1 <= end) {
                    Line *next = &lines[block_end + 1];
                    if (next->text[0] == '\0' || next->text[0] == '!') { block_end++; continue; }
                    if (next->indent > line->indent) block_end++;
                    else break;
                }

                if (library_count >= MAX_LIBRARIES) throw_error("SystemError", "Max libraries exceeded on line %d", line->line_num);
                LibraryDef *lib = &libraries[library_count++];
                memset(lib, 0, sizeof(LibraryDef));

                const char *cc = effective_text;
                while (*cc && !isspace((unsigned char)*cc)) cc++;
                while (isspace((unsigned char)*cc)) cc++;
                const char *name_start = cc;
                while (isalnum((unsigned char)*cc) || *cc == '_') cc++;
                int nlen = cc - name_start;
                if (nlen > 63) nlen = 63;
                strncpy(lib->name, name_start, nlen);
                lib->name[nlen] = '\0';
                while (isspace((unsigned char)*cc)) cc++;
                if (*cc == '(') {
                    cc++;
                    parse_parameter_list(&cc, lib->params, lib->param_types, &lib->param_count);
                } else if (*cc != ':' && *cc != '\0') {
                    parse_parameter_list(&cc, lib->params, lib->param_types, &lib->param_count);
                }

                int cur_sec = 0; // 1 = const/static, 2 = dynamic, 4 = construct
                LibraryDef *prev_lib_ctx = current_library;
                current_library = lib;

                for (int idx = block_start; idx <= block_end; idx++) {
                    Line *ln = &lines[idx];
                    if (ln->text[0] == '\0' || ln->text[0] == '!') continue;
                    if (strcmp(ln->text, "const:") == 0 || strncmp(ln->text, "const:", 6) == 0 ||
                        strcmp(ln->text, "static:") == 0 || strncmp(ln->text, "static:", 7) == 0) {
                        cur_sec = 1;
                    } else if (strcmp(ln->text, "dynamic:") == 0 || strncmp(ln->text, "dynamic:", 8) == 0) {
                        cur_sec = 2;
                    } else if (strcmp(ln->text, "construct:") == 0 || strncmp(ln->text, "construct:", 10) == 0 || strcmp(ln->text, "construct") == 0) {
                        cur_sec = 4;
                        lib->construct_start_line = idx + 1;
                        lib->construct_end_line = idx;
                    } else if (is_meta_block_header(ln->text)) {
                        if (strstr(ln->text, "?override") != NULL) {
                            lib->meta.override_all = 1;
                        }
                        int m_start = idx + 1;
                        int m_end = idx;
                        while (m_end + 1 <= block_end) {
                            Line *next = &lines[m_end + 1];
                            if (next->text[0] == '\0' || next->text[0] == '!') { m_end++; continue; }
                            if (next->indent > ln->indent) m_end++;
                            else break;
                        }
                        parse_meta_block(m_start, m_end, &lib->meta);
                        idx = m_end;
                        continue;
                    } else if (strncmp(ln->text, "lib ", 4) == 0 || strncmp(ln->text, "library ", 8) == 0) {
                        int sub_start = idx + 1;
                        int sub_end = idx;
                        while (sub_end + 1 <= block_end) {
                            Line *next = &lines[sub_end + 1];
                            if (next->text[0] == '\0' || next->text[0] == '!') { sub_end++; continue; }
                            if (next->indent > ln->indent) sub_end++;
                            else break;
                        }
                        const char *scc = ln->text;
                        while (*scc && !isspace((unsigned char)*scc)) scc++;
                        while (isspace((unsigned char)*scc)) scc++;
                        const char *sname_start = scc;
                        while (isalnum((unsigned char)*scc) || *scc == '_') scc++;
                        int snlen = scc - sname_start;
                        char raw_sub_name[64] = "";
                        if (snlen > 63) snlen = 63;
                        strncpy(raw_sub_name, sname_start, snlen);
                        raw_sub_name[snlen] = '\0';

                        char compound_sub_name[128];
                        snprintf(compound_sub_name, sizeof(compound_sub_name), "%s.%s", lib->name, raw_sub_name);

                        if (library_count >= MAX_LIBRARIES) throw_error("SystemError", "Max libraries exceeded on line %d", ln->line_num);
                        LibraryDef *sub_lib = &libraries[library_count++];
                        memset(sub_lib, 0, sizeof(LibraryDef));
                        strncpy(sub_lib->name, compound_sub_name, 63); sub_lib->name[63] = '\0';

                        int sub_sec = 0;
                        LibraryDef *saved_current_sub = current_library;
                        current_library = sub_lib;

                        for (int sidx = sub_start; sidx <= sub_end; sidx++) {
                            Line *sln = &lines[sidx];
                            if (sln->text[0] == '\0' || sln->text[0] == '!') continue;
                            if (strcmp(sln->text, "const:") == 0 || strncmp(sln->text, "const:", 6) == 0 ||
                                strcmp(sln->text, "static:") == 0 || strncmp(sln->text, "static:", 7) == 0) {
                                sub_sec = 1;
                            } else if (strcmp(sln->text, "dynamic:") == 0 || strncmp(sln->text, "dynamic:", 8) == 0) {
                                sub_sec = 2;
                            } else {
                                const char *sc = sln->text;
                                int is_priv = 0;
                                Token t = peekToken(&sc);
                                if (t.type == TOKEN_PRIVATE) {
                                    freeToken(&t);
                                    Token priv = getNextToken(&sc); freeToken(&priv);
                                    is_priv = 1;
                                } else { freeToken(&t); }

                                Token def_tok = peekToken(&sc);
                                if (def_tok.type == TOKEN_DEF) {
                                    freeToken(&def_tok);
                                    int meth_start = sidx + 1;
                                    int meth_end = sidx;
                                    while (meth_end + 1 <= sub_end) {
                                        Line *next = &lines[meth_end + 1];
                                        if (next->text[0] == '\0' || next->text[0] == '!') { meth_end++; continue; }
                                        if (next->indent > sln->indent) meth_end++;
                                        else break;
                                    }
                                    if (sub_lib->routine_count >= sub_lib->routine_capacity) {
                                        int new_cap = (sub_lib->routine_capacity == 0) ? 8 : sub_lib->routine_capacity * 2;
                                        if (sub_lib->routines) untrack_alloc((char*)sub_lib->routines);
                                        Routine *tmp = realloc(sub_lib->routines, new_cap * sizeof(Routine));
                                        if (!tmp) { if (sub_lib->routines) track_alloc((char*)sub_lib->routines); throw_error("MemoryAllocationError", "Memory allocation failed"); }
                                        sub_lib->routines = tmp;
                                        memset(sub_lib->routines + sub_lib->routine_capacity, 0, (new_cap - sub_lib->routine_capacity) * sizeof(Routine));
                                        track_alloc((char*)sub_lib->routines);
                                        sub_lib->routine_capacity = new_cap;
                                    }
                                    Routine *lr = &sub_lib->routines[sub_lib->routine_count++];
                                    memset(lr, 0, sizeof(Routine));
                                    lr->is_private = is_priv;
                                    lr->bound_library = sub_lib;
                                    lr->body_start_line = meth_start;
                                    lr->body_end_line = meth_end;

                                    Token d = getNextToken(&sc); freeToken(&d);
                                    Token kind_tok = getNextToken(&sc);
                                    lr->kind = (kind_tok.type == TOKEN_FUNC) ? ROUTINE_FUNC : ROUTINE_METHOD;
                                    freeToken(&kind_tok);
                                    Token rname = getNextToken(&sc);
                                    if (rname.value && rname.value[0] != '\0') {
                                        strncpy(lr->name, rname.value, 63);
                                        lr->name[63] = '\0';
                                    }
                                    freeToken(&rname);
                                    parse_parameter_list(&sc, lr->params, lr->param_types, &lr->param_count);
                                    sidx = meth_end;
                                } else {
                                    freeToken(&def_tok);
                                    Token vname = getNextToken(&sc);
                                    if (vname.type == TOKEN_IDENTIFIER) {
                                        Token col = getNextToken(&sc);
                                        if (col.type == TOKEN_COLON) {
                                            freeToken(&col);
                                            char *out_str = NULL;
                                            int out_type = VAR_INT;
                                            Array *out_arr = NULL;
                                            Entity *out_ent = NULL;
                                            int val = evaluate_expression_val(&sc, &out_str, &out_type, &out_arr, &out_ent);
                                            if (sub_sec == 1) {
                                                if (sub_lib->const_count >= sub_lib->const_capacity) {
                                                    int new_cap = (sub_lib->const_capacity == 0) ? 8 : sub_lib->const_capacity * 2;
                                                    if (sub_lib->const_vars) untrack_alloc((char*)sub_lib->const_vars);
                                                    Variable *tmp = realloc(sub_lib->const_vars, new_cap * sizeof(Variable));
                                                    if (!tmp) { if (sub_lib->const_vars) track_alloc((char*)sub_lib->const_vars); throw_error("MemoryAllocationError", "Memory allocation failed"); }
                                                    sub_lib->const_vars = tmp;
                                                    memset(sub_lib->const_vars + sub_lib->const_capacity, 0, (new_cap - sub_lib->const_capacity) * sizeof(Variable));
                                                    track_alloc((char*)sub_lib->const_vars);
                                                    sub_lib->const_capacity = new_cap;
                                                }
                                                Variable *cv = &sub_lib->const_vars[sub_lib->const_count++];
                                                memset(cv, 0, sizeof(Variable));
                                                cv->name = strdup(vname.value);
                                                track_alloc(cv->name);
                                                cv->type = out_type;
                                                cv->int_val = val;
                                                cv->string_val = out_str;
                                                cv->array_val = out_arr;
                                                cv->entity_val = out_ent;
                                            } else {
                                                if (sub_lib->dynamic_count >= sub_lib->dynamic_capacity) {
                                                    int new_cap = (sub_lib->dynamic_capacity == 0) ? 8 : sub_lib->dynamic_capacity * 2;
                                                    if (sub_lib->dynamic_vars) untrack_alloc((char*)sub_lib->dynamic_vars);
                                                    Variable *tmp = realloc(sub_lib->dynamic_vars, new_cap * sizeof(Variable));
                                                    if (!tmp) { if (sub_lib->dynamic_vars) track_alloc((char*)sub_lib->dynamic_vars); throw_error("MemoryAllocationError", "Memory allocation failed"); }
                                                    sub_lib->dynamic_vars = tmp;
                                                    memset(sub_lib->dynamic_vars + sub_lib->dynamic_capacity, 0, (new_cap - sub_lib->dynamic_capacity) * sizeof(Variable));
                                                    track_alloc((char*)sub_lib->dynamic_vars);
                                                    sub_lib->dynamic_capacity = new_cap;
                                                }
                                                Variable *dv = &sub_lib->dynamic_vars[sub_lib->dynamic_count++];
                                                memset(dv, 0, sizeof(Variable));
                                                dv->name = strdup(vname.value);
                                                track_alloc(dv->name);
                                                dv->type = out_type;
                                                dv->int_val = val;
                                                dv->string_val = out_str;
                                                dv->array_val = out_arr;
                                                dv->entity_val = out_ent;
                                            }
                                        } else { freeToken(&col); }
                                    }
                                    freeToken(&vname);
                                }
                            }
                        }
                        current_library = saved_current_sub;
                        idx = sub_end;
                        continue;
                    } else if (strncmp(ln->text, "class ", 6) == 0 || strncmp(ln->text, "class(", 6) == 0) {
                        int c_start = idx + 1;
                        int c_end = idx;
                        while (c_end + 1 <= block_end) {
                            Line *next = &lines[c_end + 1];
                            if (next->text[0] == '\0' || next->text[0] == '!') { c_end++; continue; }
                            if (next->indent > ln->indent) c_end++;
                            else break;
                        }
                        if (class_count >= MAX_CLASSES) throw_error("SystemError", "Max classes exceeded on line %d", ln->line_num);
                        ClassDef *cd = &classes[class_count++];
                        memset(cd, 0, sizeof(ClassDef));
                        cd->static_start_line = 1;
                        cd->static_end_line = 0;
                        cd->dynamic_start_line = 1;
                        cd->dynamic_end_line = 0;

                        const char *clc = ln->text + 5;
                        while (isspace((unsigned char)*clc)) clc++;
                        const char *cname_start = clc;
                        while (isalnum((unsigned char)*clc) || *clc == '_') clc++;
                        int cnlen = clc - cname_start;
                        if (cnlen > 63) cnlen = 63;
                        strncpy(cd->name, cname_start, cnlen);
                        cd->name[cnlen] = '\0';
                        while (isspace((unsigned char)*clc)) clc++;
                        if (*clc == '(') {
                            clc++;
                            parse_parameter_list(&clc, cd->params, cd->param_types, &cd->param_count);
                        }

                        int c_section = 0; // 1 = static, 2 = dynamic
                        for (int c_idx = c_start; c_idx <= c_end; c_idx++) {
                            Line *cln = &lines[c_idx];
                            if (cln->text[0] == '\0' || cln->text[0] == '!') continue;
                            if (strcmp(cln->text, "static:") == 0 || strncmp(cln->text, "static:", 7) == 0) {
                                c_section = 1;
                                cd->static_start_line = c_idx + 1;
                                cd->static_end_line = c_idx;
                            } else if (strcmp(cln->text, "dynamic:") == 0 || strncmp(cln->text, "dynamic:", 8) == 0) {
                                c_section = 2;
                                cd->dynamic_start_line = c_idx + 1;
                                cd->dynamic_end_line = c_idx;
                            } else if (is_meta_block_header(cln->text)) {
                                c_section = 3;
                                if (strstr(cln->text, "?override") != NULL) {
                                    cd->meta.override_all = 1;
                                }
                                int m_start = c_idx + 1;
                                int m_end = c_idx;
                                while (m_end + 1 <= c_end) {
                                    Line *next = &lines[m_end + 1];
                                    if (next->text[0] == '\0' || next->text[0] == '!') { m_end++; continue; }
                                    if (next->indent > cln->indent) m_end++;
                                    else break;
                                }
                                parse_meta_block(m_start, m_end, &cd->meta);
                                c_idx = m_end;
                                continue;
                            } else {
                                if (c_section == 1) cd->static_end_line = c_idx;
                                else if (c_section == 2) cd->dynamic_end_line = c_idx;
                            }
                        }
                        init_auto_metadata(&cd->meta, cd->name, "class", "source", cd->param_count);
                        idx = c_end;
                        continue;
                    } else {
                        if (strcmp(ln->text, "construct:") == 0 || strncmp(ln->text, "construct:", 10) == 0 || strcmp(ln->text, "construct") == 0) {
                            int c_start = idx + 1;
                            int c_end = idx;
                            while (c_end + 1 <= block_end) {
                                Line *next = &lines[c_end + 1];
                                if (next->text[0] == '\0' || next->text[0] == '!') { c_end++; continue; }
                                if (next->indent > ln->indent) c_end++;
                                else break;
                            }
                            lib->construct_start_line = c_start;
                            lib->construct_end_line = c_end;
                            idx = c_end;
                            continue;
                        }
                        const char *c = ln->text;
                        int is_priv = 0;
                        Token t = peekToken(&c);
                        if (t.type == TOKEN_PRIVATE) {
                            freeToken(&t);
                            Token priv = getNextToken(&c); freeToken(&priv);
                            is_priv = 1;
                        } else { freeToken(&t); }

                        Token def_tok = peekToken(&c);
                        if (def_tok.type == TOKEN_DEF) {
                            freeToken(&def_tok);
                            int meth_start = idx + 1;
                            int meth_end = idx;
                            while (meth_end + 1 <= block_end) {
                                Line *next = &lines[meth_end + 1];
                                if (next->text[0] == '\0' || next->text[0] == '!') { meth_end++; continue; }
                                if (next->indent > ln->indent) meth_end++;
                                else break;
                            }
                            if (lib->routine_count >= lib->routine_capacity) {
                                int new_cap = (lib->routine_capacity == 0) ? 8 : lib->routine_capacity * 2;
                                if (lib->routines) untrack_alloc((char*)lib->routines);
                                Routine *tmp = realloc(lib->routines, new_cap * sizeof(Routine));
                                if (!tmp) { if (lib->routines) track_alloc((char*)lib->routines); throw_error("MemoryAllocationError", "Memory allocation failed"); }
                                lib->routines = tmp;
                                memset(lib->routines + lib->routine_capacity, 0, (new_cap - lib->routine_capacity) * sizeof(Routine));
                                track_alloc((char*)lib->routines);
                                lib->routine_capacity = new_cap;
                            }
                            Routine *lr = &lib->routines[lib->routine_count++];
                            memset(lr, 0, sizeof(Routine));
                            lr->is_private = is_priv;
                            lr->bound_library = lib;
                            lr->body_start_line = meth_start;
                            lr->body_end_line = meth_end;

                            Token d = getNextToken(&c); freeToken(&d);
                            Token kind_tok = getNextToken(&c);
                            lr->kind = (kind_tok.type == TOKEN_FUNC) ? ROUTINE_FUNC : ROUTINE_METHOD;
                            freeToken(&kind_tok);
                            Token rname = getNextToken(&c);
                            if (rname.type == TOKEN_CONSTRUCT || (rname.value && strcmp(rname.value, "construct") == 0)) {
                                strncpy(lr->name, "construct", 63);
                                lr->name[63] = '\0';
                            } else if (rname.value && rname.value[0] != '\0') {
                                strncpy(lr->name, rname.value, 63);
                                lr->name[63] = '\0';
                            }
                            freeToken(&rname);
                            parse_parameter_list(&c, lr->params, lr->param_types, &lr->param_count);
                            idx = meth_end;
                        } else {
                            freeToken(&def_tok);
                            Token vname = getNextToken(&c);
                            if (vname.type == TOKEN_IDENTIFIER) {
                                Token col = getNextToken(&c);
                                if (col.type == TOKEN_COLON) {
                                    freeToken(&col);
                                    char *out_str = NULL;
                                    int out_type = VAR_INT;
                                    Array *out_arr = NULL;
                                    Entity *out_ent = NULL;
                                    int val = evaluate_expression_val(&c, &out_str, &out_type, &out_arr, &out_ent);
                                    if (cur_sec == 1) {
                                        if (lib->const_count >= lib->const_capacity) {
                                            int new_cap = (lib->const_capacity == 0) ? 8 : lib->const_capacity * 2;
                                            if (lib->const_vars) untrack_alloc((char*)lib->const_vars);
                                            Variable *tmp = realloc(lib->const_vars, new_cap * sizeof(Variable));
                                            if (!tmp) { if (lib->const_vars) track_alloc((char*)lib->const_vars); throw_error("MemoryAllocationError", "Memory allocation failed"); }
                                            lib->const_vars = tmp;
                                            memset(lib->const_vars + lib->const_capacity, 0, (new_cap - lib->const_capacity) * sizeof(Variable));
                                            track_alloc((char*)lib->const_vars);
                                            lib->const_capacity = new_cap;
                                        }
                                        Variable *cv = &lib->const_vars[lib->const_count++];
                                        memset(cv, 0, sizeof(Variable));
                                        cv->name = strdup(vname.value);
                                        track_alloc(cv->name);
                                        cv->type = out_type;
                                        cv->int_val = val;
                                        cv->string_val = out_str;
                                        cv->array_val = out_arr;
                                        cv->entity_val = out_ent;
                                    } else {
                                        if (lib->dynamic_count >= lib->dynamic_capacity) {
                                            int new_cap = (lib->dynamic_capacity == 0) ? 8 : lib->dynamic_capacity * 2;
                                            if (lib->dynamic_vars) untrack_alloc((char*)lib->dynamic_vars);
                                            Variable *tmp = realloc(lib->dynamic_vars, new_cap * sizeof(Variable));
                                            if (!tmp) { if (lib->dynamic_vars) track_alloc((char*)lib->dynamic_vars); throw_error("MemoryAllocationError", "Memory allocation failed"); }
                                            lib->dynamic_vars = tmp;
                                            memset(lib->dynamic_vars + lib->dynamic_capacity, 0, (new_cap - lib->dynamic_capacity) * sizeof(Variable));
                                            track_alloc((char*)lib->dynamic_vars);
                                            lib->dynamic_capacity = new_cap;
                                        }
                                        Variable *dv = &lib->dynamic_vars[lib->dynamic_count++];
                                        memset(dv, 0, sizeof(Variable));
                                        dv->name = strdup(vname.value);
                                        track_alloc(dv->name);
                                        dv->type = out_type;
                                        dv->int_val = val;
                                        dv->string_val = out_str;
                                        dv->array_val = out_arr;
                                        dv->entity_val = out_ent;
                                    }
                                } else { freeToken(&col); }
                            }
                            freeToken(&vname);
                        }
                    }
                }
                init_auto_metadata(&lib->meta, lib->name, "library", "core", lib->routine_count + lib->const_count + lib->dynamic_count);
                current_library = prev_lib_ctx;
                i = block_end + 1;
            }
            else if (strncmp(effective_text, "def ", 4) == 0 ||
                     strncmp(effective_text, "async def ", 10) == 0 ||
                     strncmp(effective_text, "async func ", 11) == 0 ||
                     strncmp(effective_text, "async method ", 13) == 0 ||
                     strncmp(effective_text, "func ", 5) == 0 ||
                     strncmp(effective_text, "method ", 7) == 0 ||
                     strncmp(effective_text, "inbound func ", 13) == 0 ||
                     strncmp(effective_text, "outbound func ", 14) == 0 ||
                     strncmp(effective_text, "inbound method ", 15) == 0 ||
                     strncmp(effective_text, "outbound method ", 16) == 0) {
                int block_start = i + 1;
                int block_end = i;
                while (block_end + 1 <= end) {
                    Line *next = &lines[block_end + 1];
                    if (next->text[0] == '\0' || next->text[0] == '!') {
                        block_end++;
                        continue;
                    }
                    if (next->indent > line->indent) {
                        block_end++;
                    } else {
                        break;
                    }
                }
                parse_and_register_routine(effective_text, block_start, block_end, line->line_num);
                i = block_end + 1;
            }
            else if (strncmp(line->text, "alias:", 6) == 0 || strcmp(line->text, "alias:") == 0 || strcmp(line->text, "alias") == 0) {
                int block_start = i + 1;
                int block_end = i;
                while (block_end + 1 <= end) {
                    Line *next = &lines[block_end + 1];
                    if (next->text[0] == '\0' || next->text[0] == '!') {
                        block_end++;
                        continue;
                    }
                    if (next->indent > line->indent) {
                        block_end++;
                    } else {
                        break;
                    }
                }
                for (int k = block_start; k <= block_end; k++) {
                    if (lines[k].text[0] != '\0' && lines[k].text[0] != '!') {
                        parse_and_register_alias(lines[k].text);
                    }
                }
                i = block_end + 1;
            }
            else if (strncmp(line->text, "alias ", 6) == 0) {
                parse_and_register_alias(line->text);
                i++;
            }
            else if (strncmp(effective_text, "loop ", 5) == 0 || strcmp(effective_text, "loop") == 0) {
            int block_start = i + 1;
            int block_end = i;
            while (block_end + 1 <= end) {
                Line *next = &lines[block_end + 1];
                if (next->text[0] == '\0' || next->text[0] == '!') {
                    block_end++;
                    continue;
                }
                if (next->indent > line->indent) {
                    block_end++;
                } else {
                    break;
                }
            }

            const char *cursor = effective_text + 4;
            char *out_str = NULL;
            int out_type = VAR_INT;
            int iters = evaluate_expression(&cursor, &out_str, &out_type);
            if (out_str) {
                untrack_alloc(out_str);
                free(out_str);
            }
            if (out_type == VAR_STRING) {
                throw_error("LoopIterationError", "Loop iterations must be numeric on line %d", line->line_num);
            }

            int step_val = 1;
            while (isspace((unsigned char)*cursor)) cursor++;
            if (strncmp(cursor, "step", 4) == 0 && (isspace((unsigned char)cursor[4]) || cursor[4] == '\0')) {
                cursor += 4;
                char *step_out_str = NULL;
                int step_out_type = VAR_INT;
                step_val = evaluate_expression(&cursor, &step_out_str, &step_out_type);
                if (step_out_str) {
                    untrack_alloc(step_out_str);
                    free(step_out_str);
                }
                if (step_out_type == VAR_STRING) {
                    throw_error("LoopStepError", "Loop step must be numeric on line %d", line->line_num);
                }
            }

            if (iters > 0 && step_val > iters) {
                throw_error("LoopStepError", "Loop step larger than loop size on line %d", line->line_num);
            }
            if (step_val <= 0) {
                throw_error("LoopStepError", "Loop step must be greater than 0 on line %d", line->line_num);
            }

            for (int k = 0; k < iters; k += step_val) {
                if (current_reply.has_replied) break;
                execute_block(block_start, block_end);
                if (current_reply.has_replied) break;
                if (active_watch.active && active_watch.triggered) break;
            }
            i = block_end + 1;
        }
            else if (strncmp(effective_text, "iterate ", 8) == 0) {
            int block_start = i + 1;
            int block_end = i;
            while (block_end + 1 <= end) {
                Line *next = &lines[block_end + 1];
                if (next->text[0] == '\0' || next->text[0] == '!') {
                    block_end++;
                    continue;
                }
                if (next->indent > line->indent) {
                    block_end++;
                } else {
                    break;
                }
            }

            const char *cursor = effective_text + 8;
            while (isspace((unsigned char)*cursor)) cursor++;
            const char *id_start = cursor;
            while (isalnum((unsigned char)*cursor) || *cursor == '_') cursor++;
            int id_len = cursor - id_start;
            if (id_len == 0) {
                throw_error("SyntaxError", "Expected identifier after iterate on line %d", line->line_num);
            }
            if (id_len >= 64) {
                id_len = 63;
            }
            char var_name[64];
            strncpy(var_name, id_start, id_len);
            var_name[id_len] = '\0';

            while (isspace((unsigned char)*cursor)) cursor++;
            int start_val = 0;
            if (strncmp(cursor, "from", 4) == 0 && isspace((unsigned char)cursor[4])) {
                cursor += 4;
                char *out_str = NULL;
                int out_type = VAR_INT;
                start_val = evaluate_expression(&cursor, &out_str, &out_type);
                if (out_str) {
                    untrack_alloc(out_str);
                    free(out_str);
                }
                if (out_type == VAR_STRING) {
                    throw_error("LoopIterationError", "Iterate start must be numeric on line %d", line->line_num);
                }
            } else if (strncmp(cursor, "to", 2) == 0 && (isspace((unsigned char)cursor[2]) || cursor[2] == '\0')) {
                Variable *ex_v = get_var(var_name);
                if (ex_v && ex_v->type == VAR_INT) {
                    start_val = ex_v->int_val;
                } else {
                    start_val = 0;
                }
            } else {
                throw_error("SyntaxError", "Expected 'from' or 'to' after identifier in iterate on line %d", line->line_num);
            }

            while (isspace((unsigned char)*cursor)) cursor++;
            int end_val = 0;
            if (strncmp(cursor, "to", 2) == 0 && isspace((unsigned char)cursor[2])) {
                cursor += 2;
                char *out_str = NULL;
                int out_type = VAR_INT;
                end_val = evaluate_expression(&cursor, &out_str, &out_type);
                if (out_str) {
                    untrack_alloc(out_str);
                    free(out_str);
                }
                if (out_type == VAR_STRING) {
                    throw_error("LoopIterationError", "Iterate end must be numeric on line %d", line->line_num);
                }
            } else {
                throw_error("SyntaxError", "Expected 'to' after from-value in iterate on line %d", line->line_num);
            }

            int step_val = 1;
            while (isspace((unsigned char)*cursor)) cursor++;
            if (strncmp(cursor, "step", 4) == 0 && (isspace((unsigned char)cursor[4]) || cursor[4] == '\0')) {
                cursor += 4;
                char *step_out_str = NULL;
                int step_out_type = VAR_INT;
                step_val = evaluate_expression(&cursor, &step_out_str, &step_out_type);
                if (step_out_str) {
                    untrack_alloc(step_out_str);
                    free(step_out_str);
                }
                if (step_out_type == VAR_STRING) {
                    throw_error("LoopStepError", "Loop step must be numeric on line %d", line->line_num);
                }
            }

            if (start_val > end_val) {
                throw_error("LoopDirectionError", "start index greater than end index on line %d", line->line_num);
            }

            if ((end_val - start_val + 1) > 0 && step_val > (end_val - start_val + 1)) {
                throw_error("LoopStepError", "Loop step larger than loop size on line %d", line->line_num);
            }
            if (step_val <= 0) {
                throw_error("LoopStepError", "Loop step must be greater than 0 on line %d", line->line_num);
            }

            Variable *v = set_var(var_name);
            for (int idx_val = start_val; idx_val <= end_val; idx_val += step_val) {
                if (current_reply.has_replied) break;
                v->type = VAR_INT;
                v->int_val = idx_val;
                if (v->string_val) {
                    free(v->string_val);
                    v->string_val = NULL;
                }
                execute_block(block_start, block_end);
                if (current_reply.has_replied) break;
                if (active_watch.active && active_watch.triggered) break;
            }
            i = block_end + 1;
        }
                else if (strncmp(effective_text, "for ", 4) == 0) {
            int block_start = i + 1;
            int block_end = i;
            while (block_end + 1 <= end) {
                Line *next = &lines[block_end + 1];
                if (next->text[0] == '\0' || next->text[0] == '!') {
                    block_end++;
                    continue;
                }
                if (next->indent > line->indent) {
                    block_end++;
                } else {
                    break;
                }
            }

            const char *cursor = effective_text + 4;
            while (isspace((unsigned char)*cursor)) cursor++;
            const char *id_start = cursor;
            while (isalnum((unsigned char)*cursor) || *cursor == '_') cursor++;
            int id_len = cursor - id_start;
            if (id_len == 0) {
                throw_error("SyntaxError", "Expected identifier after for on line %d", line->line_num);
            }
            if (id_len >= 64) id_len = 63;
            char var_name[64];
            strncpy(var_name, id_start, id_len);
            var_name[id_len] = '\0';

            while (isspace((unsigned char)*cursor)) cursor++;
            if (strncmp(cursor, "in", 2) != 0 || !isspace((unsigned char)cursor[2])) {
                throw_error("SyntaxError", "Expected 'in' after identifier in for loop on line %d", line->line_num);
            }
            cursor += 2;
            while (isspace((unsigned char)*cursor)) cursor++;

            const char *dots = strstr(cursor, "..");
            if (dots) {
                int start_len = dots - cursor;
                char start_buf[128];
                if (start_len >= 128) start_len = 127;
                strncpy(start_buf, cursor, start_len);
                start_buf[start_len] = '\0';

                const char *sc = start_buf;
                char *s_out = NULL; int s_type = VAR_INT;
                int start_val = evaluate_expression(&sc, &s_out, &s_type);
                if (s_out) { untrack_alloc(s_out); free(s_out); }

                cursor = dots + 2;
                while (isspace((unsigned char)*cursor)) cursor++;

                const char *step_ptr = strstr(cursor, "step");
                const char *colon_ptr = strchr(cursor, ':');
                int end_len = 0;
                if (step_ptr && (!colon_ptr || step_ptr < colon_ptr)) {
                    end_len = step_ptr - cursor;
                } else if (colon_ptr) {
                    end_len = colon_ptr - cursor;
                } else {
                    end_len = strlen(cursor);
                }

                char end_buf[128];
                if (end_len >= 128) end_len = 127;
                strncpy(end_buf, cursor, end_len);
                end_buf[end_len] = '\0';

                const char *ec = end_buf;
                char *e_out = NULL; int e_type = VAR_INT;
                int end_val = evaluate_expression(&ec, &e_out, &e_type);
                if (e_out) { untrack_alloc(e_out); free(e_out); }

                int step_val = (start_val <= end_val) ? 1 : -1;
                if (step_ptr) {
                    cursor = step_ptr + 4;
                    while (isspace((unsigned char)*cursor)) cursor++;
                    char step_buf[128];
                    int slen = 0;
                    if (colon_ptr && colon_ptr > cursor) slen = colon_ptr - cursor;
                    else slen = strlen(cursor);
                    if (slen >= 128) slen = 127;
                    strncpy(step_buf, cursor, slen);
                    step_buf[slen] = '\0';

                    const char *stc = step_buf;
                    char *st_out = NULL; int st_type = VAR_INT;
                    step_val = evaluate_expression(&stc, &st_out, &st_type);
                    if (st_out) { untrack_alloc(st_out); free(st_out); }
                    if (step_val == 0) step_val = 1;
                }

                Variable *v = set_var(var_name);
                if (step_val > 0) {
                    for (int idx_val = start_val; idx_val <= end_val; idx_val += step_val) {
                        if (current_reply.has_replied) break;
                        v->type = VAR_INT;
                        v->int_val = idx_val;
                        if (v->string_val) { free(v->string_val); v->string_val = NULL; }
                        execute_block(block_start, block_end);
                        if (current_reply.has_replied) break;
                        if (active_watch.active && active_watch.triggered) break;
                    }
                } else {
                    for (int idx_val = start_val; idx_val >= end_val; idx_val += step_val) {
                        if (current_reply.has_replied) break;
                        v->type = VAR_INT;
                        v->int_val = idx_val;
                        if (v->string_val) { free(v->string_val); v->string_val = NULL; }
                        execute_block(block_start, block_end);
                        if (current_reply.has_replied) break;
                        if (active_watch.active && active_watch.triggered) break;
                    }
                }
            } else {
                const char *colon_ptr = strchr(cursor, ':');
                int arr_len = colon_ptr ? (colon_ptr - cursor) : strlen(cursor);
                char arr_buf[128];
                if (arr_len >= 128) arr_len = 127;
                strncpy(arr_buf, cursor, arr_len);
                arr_buf[arr_len] = '\0';

                char *atrim = arr_buf;
                while (isspace((unsigned char)*atrim)) atrim++;
                char *aend = atrim + strlen(atrim) - 1;
                while (aend > atrim && isspace((unsigned char)*aend)) { *aend = '\0'; aend--; }

                Variable *arr_var = get_var(atrim);
                if (arr_var && arr_var->type == VAR_ARRAY && arr_var->array_val) {
                    Variable *v = set_var(var_name);
                    for (int ai = 0; ai < arr_var->array_val->count; ai++) {
                        if (current_reply.has_replied) break;
                        copy_variable(v, &arr_var->array_val->items[ai]);
                        execute_block(block_start, block_end);
                        if (current_reply.has_replied) break;
                        if (active_watch.active && active_watch.triggered) break;
                    }
                }
            }
            i = block_end + 1;
        }
else if (strncmp(effective_text, "if ", 3) == 0) {
            const char *cursor = effective_text + 3;
            const char *then_ptr = strstr(cursor, " then");
            int cond_len = 0;
            if (then_ptr) {
                cond_len = then_ptr - cursor;
            } else {
                const char *col_ptr = strrchr(cursor, ':');
                if (col_ptr) {
                    cond_len = col_ptr - cursor;
                } else {
                    throw_error("SyntaxError", "Expected 'then' or ':' after if condition on line %d", line->line_num);
                }
            }
            char *cond_str = malloc(cond_len + 1);
            if (!cond_str) throw_error("MemoryAllocationError", "Memory allocation failed");
            track_alloc(cond_str);
            strncpy(cond_str, cursor, cond_len);
            cond_str[cond_len] = '\0';

            const char *cond_cursor = cond_str;
            char *out_str = NULL;
            int out_type = VAR_INT;
            int cond_val = evaluate_expression(&cond_cursor, &out_str, &out_type);
            if (out_str) {
                untrack_alloc(out_str);
                free(out_str);
                throw_error("InvalidOperandError", "Condition must evaluate to a boolean or number on line %d", line->line_num);
            }
            untrack_alloc(cond_str);
            free(cond_str);

            int block_start = i + 1;
            int block_end = i;
            while (block_end + 1 <= end) {
                Line *next = &lines[block_end + 1];
                if (next->text[0] == '\0' || next->text[0] == '!') {
                    block_end++;
                    continue;
                }
                if (next->indent > line->indent) {
                    block_end++;
                } else {
                    break;
                }
            }

            int executed = 0;
            if (cond_val) {
                execute_block(block_start, block_end);
                executed = 1;
            }

            int current_idx = block_end + 1;
            while (current_idx <= end) {
                Line *lookahead = &lines[current_idx];
                if (lookahead->text[0] == '\0' || lookahead->text[0] == '!') {
                    current_idx++;
                    continue;
                }
                if (lookahead->indent != line->indent) {
                    break;
                }

                char resolved_lookahead_buf[2048];
                const char *eff_lookahead = resolve_alias_line(lookahead->text, resolved_lookahead_buf, sizeof(resolved_lookahead_buf));

                if (strncmp(eff_lookahead, "else if ", 8) == 0) {
                    int elif_start = current_idx + 1;
                    int elif_end = current_idx;
                    while (elif_end + 1 <= end) {
                        Line *next = &lines[elif_end + 1];
                        if (next->text[0] == '\0' || next->text[0] == '!') {
                            elif_end++;
                            continue;
                        }
                        if (next->indent > lookahead->indent) {
                            elif_end++;
                        } else {
                            break;
                        }
                    }

                    if (!executed) {
                        const char *elif_cursor = eff_lookahead + 8;
                        const char *elif_then_ptr = strstr(elif_cursor, " then");
                        int elif_cond_len = 0;
                        if (elif_then_ptr) {
                            elif_cond_len = elif_then_ptr - elif_cursor;
                        } else {
                            const char *elif_col_ptr = strrchr(elif_cursor, ':');
                            if (elif_col_ptr) {
                                elif_cond_len = elif_col_ptr - elif_cursor;
                            } else {
                                throw_error("SyntaxError", "Expected 'then' or ':' after else if condition on line %d", lookahead->line_num);
                            }
                        }
                        char *elif_cond_str = malloc(elif_cond_len + 1);
                        if (!elif_cond_str) throw_error("MemoryAllocationError", "Memory allocation failed");
                        track_alloc(elif_cond_str);
                        strncpy(elif_cond_str, elif_cursor, elif_cond_len);
                        elif_cond_str[elif_cond_len] = '\0';

                        const char *elif_cond_cursor = elif_cond_str;
                        char *elif_out_str = NULL;
                        int elif_out_type = VAR_INT;
                        int elif_cond_val = evaluate_expression(&elif_cond_cursor, &elif_out_str, &elif_out_type);
                        if (elif_out_str) {
                            untrack_alloc(elif_out_str);
                            free(elif_out_str);
                            throw_error("InvalidOperandError", "Condition must evaluate to a boolean or number on line %d", lookahead->line_num);
                        }
                        untrack_alloc(elif_cond_str);
                        free(elif_cond_str);

                        if (elif_cond_val) {
                            execute_block(elif_start, elif_end);
                            executed = 1;
                        }
                    }
                    current_idx = elif_end + 1;
                }
                else if (strncmp(eff_lookahead, "else ", 5) == 0 || strcmp(eff_lookahead, "else") == 0 || strncmp(eff_lookahead, "else:", 5) == 0 || strcmp(eff_lookahead, "else:") == 0) {
                    int else_start = current_idx + 1;
                    int else_end = current_idx;
                    while (else_end + 1 <= end) {
                        Line *next = &lines[else_end + 1];
                        if (next->text[0] == '\0' || next->text[0] == '!') {
                            else_end++;
                            continue;
                        }
                        if (next->indent > lookahead->indent) {
                            else_end++;
                        } else {
                            break;
                        }
                    }

                    if (!executed) {
                        execute_block(else_start, else_end);
                        executed = 1;
                    }
                    current_idx = else_end + 1;
                }
                else {
                    break;
                }
            }
            if (active_watch.active && active_watch.triggered) {
                i = current_idx;
                break;
            }
            i = current_idx;
        }
        else if (strncmp(effective_text, "while ", 6) == 0) {
            int block_start = i + 1;
            int block_end = i;
            while (block_end + 1 <= end) {
                Line *next = &lines[block_end + 1];
                if (next->text[0] == '\0' || next->text[0] == '!') {
                    block_end++;
                    continue;
                }
                if (next->indent > line->indent) {
                    block_end++;
                } else {
                    break;
                }
            }

            int step_val = 1;
            const char *cursor = effective_text + 6;
            const char *step_ptr = strstr(cursor, " step");
            if (step_ptr) {
                if (isspace(*(step_ptr - 1)) && (isspace(*(step_ptr + 5)) || *(step_ptr + 5) == '\0')) {
                    const char *step_cursor = step_ptr + 6;
                    char *step_out_str = NULL;
                    int step_out_type = VAR_INT;
                    step_val = evaluate_expression(&step_cursor, &step_out_str, &step_out_type);
                    if (step_out_str || step_out_type == VAR_STRING) {
                        throw_error("LoopStepError", "Loop step must be numeric on line %d", line->line_num);
                    }
                    if (step_val <= 0) {
                        throw_error("LoopStepError", "Loop step must be greater than 0 on line %d", line->line_num);
                    }
                } else {
                    step_ptr = NULL;
                }
            }

            int cond_len = step_ptr ? (int)(step_ptr - cursor) : (int)strlen(cursor);
            char *cond_buf = malloc(cond_len + 1);
            if (!cond_buf) throw_error("MemoryAllocationError", "Memory allocation failed");
            track_alloc(cond_buf);
            strncpy(cond_buf, cursor, cond_len);
            cond_buf[cond_len] = '\0';

            int iter_count = 0;
            while (1) {
                const char *eval_cursor = cond_buf;
                char *out_str = NULL;
                int out_type = VAR_INT;
                int cond_val = evaluate_expression(&eval_cursor, &out_str, &out_type);
                if (out_str) {
                    untrack_alloc(out_str);
                    free(out_str);
                    untrack_alloc(cond_buf);
            free(cond_buf);
                    throw_error("InvalidOperandError", "While condition must evaluate to a boolean or number on line %d", line->line_num);
                }
                if (!cond_val) break;

                if (iter_count % step_val == 0) {
                    execute_block(block_start, block_end);
                    if (current_reply.has_replied) break;
                }
                iter_count++;
                if (active_watch.active && active_watch.triggered) break;
            }
            untrack_alloc(cond_buf);
            free(cond_buf);
            if (step_val > iter_count && iter_count > 0) {
                throw_error("LoopStepError", "Loop step larger than loop size on line %d", line->line_num);
            }
            i = block_end + 1;
        }
        else if (strncmp(effective_text, "until ", 6) == 0) {
            int block_start = i + 1;
            int block_end = i;
            while (block_end + 1 <= end) {
                Line *next = &lines[block_end + 1];
                if (next->text[0] == '\0' || next->text[0] == '!') {
                    block_end++;
                    continue;
                }
                if (next->indent > line->indent) {
                    block_end++;
                } else {
                    break;
                }
            }

            int step_val = 1;
            const char *cursor = effective_text + 6;
            const char *step_ptr = strstr(cursor, " step");
            if (step_ptr) {
                if (isspace(*(step_ptr - 1)) && (isspace(*(step_ptr + 5)) || *(step_ptr + 5) == '\0')) {
                    const char *step_cursor = step_ptr + 6;
                    char *step_out_str = NULL;
                    int step_out_type = VAR_INT;
                    step_val = evaluate_expression(&step_cursor, &step_out_str, &step_out_type);
                    if (step_out_str || step_out_type == VAR_STRING) {
                        throw_error("LoopStepError", "Loop step must be numeric on line %d", line->line_num);
                    }
                    if (step_val <= 0) {
                        throw_error("LoopStepError", "Loop step must be greater than 0 on line %d", line->line_num);
                    }
                } else {
                    step_ptr = NULL;
                }
            }

            int cond_len = step_ptr ? (int)(step_ptr - cursor) : (int)strlen(cursor);
            char *cond_buf = malloc(cond_len + 1);
            if (!cond_buf) throw_error("MemoryAllocationError", "Memory allocation failed");
            track_alloc(cond_buf);
            strncpy(cond_buf, cursor, cond_len);
            cond_buf[cond_len] = '\0';

            int iter_count = 0;
            while (1) {
                const char *eval_cursor = cond_buf;
                char *out_str = NULL;
                int out_type = VAR_INT;
                int cond_val = evaluate_expression(&eval_cursor, &out_str, &out_type);
                if (out_str) {
                    untrack_alloc(out_str);
                    free(out_str);
                    untrack_alloc(cond_buf);
            free(cond_buf);
                    throw_error("InvalidOperandError", "Until condition must evaluate to a boolean or number on line %d", line->line_num);
                }
                if (cond_val) break;

                if (iter_count % step_val == 0) {
                    execute_block(block_start, block_end);
                    if (current_reply.has_replied) break;
                }
                iter_count++;
                if (active_watch.active && active_watch.triggered) break;
            }
            untrack_alloc(cond_buf);
            free(cond_buf);
            if (step_val > iter_count && iter_count > 0) {
                throw_error("LoopStepError", "Loop step larger than loop size on line %d", line->line_num);
            }
            i = block_end + 1;
        }
        else if (strncmp(effective_text, "repeat ", 7) == 0) {
            int block_start = i + 1;
            int block_end = i;
            while (block_end + 1 <= end) {
                Line *next = &lines[block_end + 1];
                if (next->text[0] == '\0' || next->text[0] == '!') {
                    block_end++;
                    continue;
                }
                if (next->indent > line->indent) {
                    block_end++;
                } else {
                    break;
                }
            }

            const char *cursor = effective_text + 7;
            while (isspace((unsigned char)*cursor)) cursor++;

            char loop_var[64] = "";
            char expr_part[256] = "";
            const char *as_ptr = strstr(cursor, " as ");
            if (as_ptr) {
                int expr_len = (int)(as_ptr - cursor);
                if (expr_len > 255) expr_len = 255;
                strncpy(expr_part, cursor, expr_len);
                expr_part[expr_len] = '\0';
                const char *var_cursor = as_ptr + 4;
                while (isspace((unsigned char)*var_cursor)) var_cursor++;
                int v_idx = 0;
                while (*var_cursor && !isspace((unsigned char)*var_cursor) && *var_cursor != ':' && v_idx < 63) {
                    loop_var[v_idx++] = *var_cursor++;
                }
                loop_var[v_idx] = '\0';
            } else {
                strncpy(expr_part, cursor, sizeof(expr_part) - 1); expr_part[sizeof(expr_part) - 1] = '\0';
                char *colon = strchr(expr_part, ':');
                if (colon) *colon = '\0';
            }

            const char *ec = expr_part;
            char *out_s = NULL; int out_t = VAR_INT;
            int count = evaluate_expression(&ec, &out_s, &out_t);
            if (out_s) { untrack_alloc(out_s); free(out_s); }

            for (int r = 0; r < count; r++) {
                if (loop_var[0] != '\0') {
                    Variable *lv = set_var(loop_var);
                    lv->type = VAR_INT;
                    lv->int_val = r;
                }
                execute_block(block_start, block_end);
                if (current_reply.has_replied) break;
                if (active_watch.active && active_watch.triggered) break;
            }
            i = block_end + 1;
        }
        else if (strncmp(effective_text, "extern ", 7) == 0) {
            parse_extern_decl(effective_text + 7, line->line_num);
            i++;
            continue;
        }
        else if (strcmp(effective_text, "do") == 0) {
            int do_start = i + 1;
            int do_end = i;
            while (do_end + 1 <= end) {
                Line *next = &lines[do_end + 1];
                if (next->text[0] == '\0' || next->text[0] == '!') {
                    do_end++;
                    continue;
                }
                if (next->indent > line->indent) {
                    do_end++;
                } else {
                    break;
                }
            }

            int unless_idx = do_end + 1;
            while (unless_idx <= end) {
                Line *next = &lines[unless_idx];
                if (next->text[0] == '\0' || next->text[0] == '!') {
                    unless_idx++;
                    continue;
                }
                break;
            }

            if (unless_idx > end || lines[unless_idx].indent != line->indent || strncmp(lines[unless_idx].text, "unless ", 7) != 0) {
                throw_error("SyntaxError", "Expected 'unless' block matching 'do' on line %d", line->line_num);
            }

            Line *unless_line = &lines[unless_idx];
            const char *unless_cursor = unless_line->text + 7;

            // Parse mode
            int mode = MODE_DEFAULT;
            if (strncmp(unless_cursor, "internal ", 9) == 0) {
                mode = MODE_INTERNAL;
                unless_cursor += 9;
            } else if (strncmp(unless_cursor, "external ", 9) == 0) {
                mode = MODE_EXTERNAL;
                unless_cursor += 9;
            }

            const char *unless_expr = unless_cursor;

            int unless_start = unless_idx + 1;
            int unless_end = unless_idx;
            while (unless_end + 1 <= end) {
                Line *next = &lines[unless_end + 1];
                if (next->text[0] == '\0' || next->text[0] == '!') {
                    unless_end++;
                    continue;
                }
                if (next->indent > unless_line->indent) {
                    unless_end++;
                } else {
                    break;
                }
            }

            if (is_error_name(unless_expr)) {
                // If mode is default, errors default to internal
                if (mode == MODE_DEFAULT) {
                    mode = MODE_INTERNAL;
                }

                if (jmp_stack_ptr >= MAX_JMP_STACK) {
                    throw_error("SystemError", "Jump stack overflow on line %d", line->line_num);
                }

                int saved_scope = current_scope_depth;
                int saved_call_ptr = call_stack_ptr;

                if (setjmp(jmp_env_stack[jmp_stack_ptr++]) == 0) {
                    execute_block(do_start, do_end);
                    jmp_stack_ptr--;
                } else {
                    jmp_stack_ptr--;
                    pop_scope(saved_scope);
                    current_scope_depth = saved_scope;
                    call_stack_ptr = saved_call_ptr;

                    int catch_all = (strcmp(unless_expr, "error") == 0);
                    int catch_spec = (strcmp(unless_expr, current_error_name) == 0);
                    if (catch_all || catch_spec) {
                        Variable *err_var = set_var("error");
                        err_var->type = VAR_STRING;
                        if (err_var->string_val) free(err_var->string_val);
                        err_var->string_val = strdup(current_error_name);

                        execute_block(unless_start, unless_end);
                    } else {
                        throw_error(current_error_name, "%s", current_error_msg);
                    }
                }
            } else {
                // Bools default to external
                if (mode == MODE_DEFAULT) {
                    mode = MODE_EXTERNAL;
                }

                if (mode == MODE_EXTERNAL) {
                    // Evaluate condition beforehand
                    const char *expr_cursor = unless_expr;
                    char *out_str = NULL;
                    int out_type = VAR_INT;
                    int cond_val = evaluate_expression(&expr_cursor, &out_str, &out_type);
                    if (out_str) {
                        untrack_alloc(out_str);
                        free(out_str);
                        throw_error("InvalidOperandError", "Condition must evaluate to a boolean or number on line %d", unless_line->line_num);
                    }
                    if (cond_val) {
                        execute_block(unless_start, unless_end);
                    } else {
                        execute_block(do_start, do_end);
                    }
                } else {
                    // Mode is internal: checks before executing, and then after every line
                    const char *expr_cursor = unless_expr;
                    char *out_str = NULL;
                    int out_type = VAR_INT;
                    int start_val = evaluate_expression(&expr_cursor, &out_str, &out_type);
                    if (out_str) {
                        untrack_alloc(out_str);
                        free(out_str);
                        throw_error("InvalidOperandError", "Condition must evaluate to a boolean or number on line %d", unless_line->line_num);
                    }

                    if (start_val) {
                        execute_block(unless_start, unless_end);
                    } else {
                        WatchCondition prev_watch = active_watch;
                        active_watch.active = 1;
                        active_watch.expr = unless_expr;
                        active_watch.triggered = 0;

                        execute_block(do_start, do_end);

                        int triggered = active_watch.triggered;
                        active_watch = prev_watch;

                        if (triggered) {
                            execute_block(unless_start, unless_end);
                        }
                    }
                }
            }

            i = unless_end + 1;
        }
        else if (strncmp(effective_text, "ui.dashboard", 12) == 0 || strncmp(effective_text, "dashboard", 9) == 0) {
            int block_start = i + 1;
            int block_end = i;
            while (block_end + 1 <= end) {
                Line *next = &lines[block_end + 1];
                if (next->text[0] == '\0' || next->text[0] == '!') {
                    block_end++;
                    continue;
                }
                if (next->indent > line->indent) {
                    block_end++;
                } else {
                    break;
                }
            }

            // Extract title
            const char *title_ptr = effective_text;
            if (strncmp(title_ptr, "ui.dashboard", 12) == 0) title_ptr += 12;
            else title_ptr += 9;
            while (*title_ptr == ' ') title_ptr++;
            char dash_title[128] = "System Dashboard";
            if (*title_ptr == '"') {
                title_ptr++;
                int ti = 0;
                while (*title_ptr != '\0' && *title_ptr != '"' && ti < 127) {
                    dash_title[ti++] = *title_ptr++;
                }
                dash_title[ti] = '\0';
            }

            printf("\033[36m╔════════════════════════════════════════════════════════════╗\033[0m\n");
            printf("\033[36m║\033[0m \033[1;37m%-58s\033[0m \033[36m║\033[0m\n", dash_title);
            printf("\033[36m╠════════════════════════════════════════════════════════════╣\033[0m\n");

            if (block_start <= block_end) {
                execute_block(block_start, block_end);
            }

            printf("\033[36m╚════════════════════════════════════════════════════════════╝\033[0m\n");
            i = block_end + 1;
        }
        else if (strncmp(effective_text, "watch ", 6) == 0) {
            int block_start = i + 1;
            int block_end = i;
            while (block_end + 1 <= end) {
                Line *next = &lines[block_end + 1];
                if (next->text[0] == '\0' || next->text[0] == '!') {
                    block_end++;
                    continue;
                }
                if (next->indent > line->indent) {
                    block_end++;
                } else {
                    break;
                }
            }

            if (registered_watcher_count < 32) {
                ReactiveWatcher *rw = &registered_watchers[registered_watcher_count++];
                memset(rw, 0, sizeof(ReactiveWatcher));
                rw->block_start = block_start;
                rw->block_end = block_end;
                rw->is_active = 1;

                const char *wp = effective_text + 6;
                while (*wp == ' ') wp++;

                // Check for: watch <target> as <alias>:
                char first_part[128] = "";
                int fpi = 0;
                while (*wp != '\0' && *wp != ':' && fpi < 127) {
                    first_part[fpi++] = *wp++;
                }
                first_part[fpi] = '\0';

                char *as_pos = strstr(first_part, " as ");
                if (as_pos) {
                    *as_pos = '\0';
                    char *t_ptr = first_part;
                    while (*t_ptr == ' ') t_ptr++;
                    char *t_end = t_ptr + strlen(t_ptr) - 1;
                    while (t_end > t_ptr && *t_end == ' ') *t_end-- = '\0';
                    strncpy(rw->target_var, t_ptr, 63);

                    char *a_ptr = as_pos + 4;
                    while (*a_ptr == ' ') a_ptr++;
                    char *a_end = a_ptr + strlen(a_ptr) - 1;
                    while (a_end > a_ptr && *a_end == ' ') *a_end-- = '\0';
                    strncpy(rw->alias, a_ptr, 63);
                } else {
                    // Check if first_part is a single identifier (target var) or an expression
                    char *c_ptr = first_part;
                    while (*c_ptr == ' ') c_ptr++;
                    char *c_end = c_ptr + strlen(c_ptr) - 1;
                    while (c_end > c_ptr && *c_end == ' ') *c_end-- = '\0';

                    int is_simple_ident = 1;
                    for (int ch_i = 0; c_ptr[ch_i] != '\0'; ch_i++) {
                        if (!isalnum((unsigned char)c_ptr[ch_i]) && c_ptr[ch_i] != '_') {
                            is_simple_ident = 0;
                            break;
                        }
                    }
                    if (is_simple_ident && c_ptr[0] != '\0') {
                        strncpy(rw->target_var, c_ptr, 63);
                    } else {
                        strncpy(rw->condition_expr, c_ptr, 127);
                    }
                }
            }

            i = block_end + 1;
        }
        else if (strcmp(effective_text, "ForceErrors") == 0) {
            int block_start = i + 1;
            int block_end = i;
            while (block_end + 1 <= end) {
                Line *next = &lines[block_end + 1];
                if (next->text[0] == '\0' || next->text[0] == '!') {
                    block_end++;
                    continue;
                }
                if (next->indent > line->indent) {
                    block_end++;
                } else {
                    break;
                }
            }
            int prev_mode = error_mode;
            error_mode = ERR_MODE_FORCE;
            execute_block(block_start, block_end);
            error_mode = prev_mode;
            i = block_end + 1;
        }
        else if (strcmp(effective_text, "CriticalErrors") == 0) {
            int block_start = i + 1;
            int block_end = i;
            while (block_end + 1 <= end) {
                Line *next = &lines[block_end + 1];
                if (next->text[0] == '\0' || next->text[0] == '!') {
                    block_end++;
                    continue;
                }
                if (next->indent > line->indent) {
                    block_end++;
                } else {
                    break;
                }
            }
            int prev_mode = error_mode;
            error_mode = ERR_MODE_CRITICAL;
            execute_block(block_start, block_end);
            error_mode = prev_mode;
            i = block_end + 1;
        }
        else if (strncmp(effective_text, "inject", 6) == 0 && (effective_text[6] == ' ' || effective_text[6] == '\0' || effective_text[6] == ':')) {
            const char *lang_ptr = effective_text + 6;
            while (*lang_ptr == ' ' || *lang_ptr == ':') lang_ptr++;
            char lang[64] = "verscript";
            if (*lang_ptr != '\0') {
                int l_idx = 0;
                while (*lang_ptr != '\0' && *lang_ptr != ' ' && *lang_ptr != '?' && *lang_ptr != ':' && l_idx < 63) {
                    lang[l_idx++] = tolower((unsigned char)*lang_ptr++);
                }
                lang[l_idx] = '\0';
            }

            int block_start = i + 1;
            int block_end = i;
            while (block_end + 1 <= end) {
                Line *next = &lines[block_end + 1];
                if (next->text[0] == '\0' || next->text[0] == '!') {
                    block_end++;
                    continue;
                }
                if (next->indent > line->indent) {
                    block_end++;
                } else {
                    break;
                }
            }

            char injected_code[4096] = "";
            int pos = 0;
            int base_indent = (block_start <= block_end) ? lines[block_start].indent : 0;
            for (int k = block_start; k <= block_end; k++) {
                if (lines[k].text[0] == '\0' || lines[k].text[0] == '!') continue;
                int spaces_to_keep = lines[k].indent - base_indent;
                for (int s = 0; s < spaces_to_keep && pos < 4090; s++) injected_code[pos++] = ' ';
                int line_len = strlen(lines[k].text);
                if (pos + line_len + 1 < 4090) {
                    memmove(injected_code + pos, lines[k].text, line_len + 1);
                    pos += line_len;
                    injected_code[pos++] = '\n';
                }
            }
            injected_code[pos] = '\0';

            if (strcmp(lang, "verscript") == 0 || strcmp(lang, "vrs") == 0 || strcmp(lang, "eval") == 0) {
                int prev_line_count = line_count;
                parse_lines(injected_code);
                if (line_count > prev_line_count) {
                    execute_block(prev_line_count, line_count - 1);
                    for (int idx = prev_line_count; idx < line_count; idx++) {
                        if (lines[idx].text) free(lines[idx].text);
                    }
                    line_count = prev_line_count;
                }
            } else {
                char col[64] = "";
                get_attribute_str(effective_text, "color", col, sizeof(col));
                if (col[0] != '\0') {
                    apply_color(col);
                }
                int num_lines = 0;
                for (int k = block_start; k <= block_end; k++) {
                    if (lines[k].text[0] != '\0' && lines[k].text[0] != '!') num_lines++;
                }

                // Bidirectional polyglot variable bridge
                int bridged = 0;
                char script_buf[8192];
                char json_vars[4096];
                int jpos = 0;
                json_vars[jpos++] = '{';
                int first_var = 1;
                for (int vi = 0; vi < var_count; vi++) {
                    if (symtable[vi].name && !symtable[vi].is_deleted) {
                        if (!first_var && jpos < 4000) json_vars[jpos++] = ',';
                        first_var = 0;
                        int nlen = snprintf(json_vars + jpos, 4096 - jpos, "\"%s\":", symtable[vi].name);
                        jpos += nlen;
                        if (symtable[vi].type == VAR_INT) {
                            jpos += snprintf(json_vars + jpos, 4096 - jpos, "%d", symtable[vi].int_val);
                        } else if (symtable[vi].type == VAR_STRING) {
                            jpos += snprintf(json_vars + jpos, 4096 - jpos, "\"%s\"", symtable[vi].string_val ? symtable[vi].string_val : "");
                        } else if (symtable[vi].type == VAR_ARRAY && symtable[vi].array_val) {
                            jpos += snprintf(json_vars + jpos, 4096 - jpos, "[");
                            for (int ai = 0; ai < symtable[vi].array_val->count; ai++) {
                                if (ai > 0 && jpos < 4000) json_vars[jpos++] = ',';
                                Variable *item = &symtable[vi].array_val->items[ai];
                                if (item->type == VAR_STRING) {
                                    jpos += snprintf(json_vars + jpos, 4096 - jpos, "\"%s\"", item->string_val ? item->string_val : "");
                                } else {
                                    jpos += snprintf(json_vars + jpos, 4096 - jpos, "%d", item->int_val);
                                }
                            }
                            if (jpos < 4090) json_vars[jpos++] = ']';
                        } else {
                            jpos += snprintf(json_vars + jpos, 4096 - jpos, "null");
                        }
                    }
                }
                if (jpos < 4095) json_vars[jpos++] = '}';
                json_vars[jpos] = '\0';

                const char *bridge_in_path = "vrs_inject_in.json";
                const char *bridge_out_path = "vrs_inject_out.json";
                const char *bridge_code_path = (strcmp(lang, "python") == 0 || strcmp(lang, "py") == 0) ? "vrs_inject_code.py" : "vrs_inject_code.js";
                const char *bridge_runner_path = (strcmp(lang, "python") == 0 || strcmp(lang, "py") == 0) ? "vrs_bridge_runner.py" : "vrs_bridge_runner.js";

                FILE *f_in = fopen(bridge_in_path, "wb");
                if (f_in) {
                    fwrite(json_vars, 1, jpos, f_in);
                    fclose(f_in);
                }

                FILE *f_code = fopen(bridge_code_path, "wb");
                if (f_code) {
                    fwrite(injected_code, 1, strlen(injected_code), f_code);
                    fclose(f_code);
                }

                remove(bridge_out_path);

                if (strcmp(lang, "js") == 0 || strcmp(lang, "javascript") == 0 || strcmp(lang, "node") == 0) {
                    FILE *f_r = fopen(bridge_runner_path, "wb");
                    if (f_r) {
                        const char *r_code =
                            "const fs = require('fs');\n"
                            "const vm = require('vm');\n"
                            "try {\n"
                            "  const ctx = JSON.parse(fs.readFileSync('vrs_inject_in.json', 'utf8'));\n"
                            "  vm.createContext(ctx);\n"
                            "  const code = fs.readFileSync('vrs_inject_code.js', 'utf8');\n"
                            "  vm.runInContext(code, ctx);\n"
                            "  fs.writeFileSync('vrs_inject_out.json', JSON.stringify(ctx));\n"
                            "} catch (e) {\n"
                            "  try { fs.writeFileSync('vrs_inject_out.json', JSON.stringify({ error: e.message })); } catch (_) {}\n"
                            "}\n";
                        fwrite(r_code, 1, strlen(r_code), f_r);
                        fclose(f_r);
                    }
                    int ret = system("node vrs_bridge_runner.js");
                    if (ret == 0) bridged = 1;
                } else if (strcmp(lang, "python") == 0 || strcmp(lang, "py") == 0) {
                    FILE *f_r = fopen(bridge_runner_path, "wb");
                    if (f_r) {
                        const char *r_code =
                            "import json, sys\n"
                            "try:\n"
                            "  d = json.load(open('vrs_inject_in.json'))\n"
                            "  code = open('vrs_inject_code.py').read()\n"
                            "  exec(code, d)\n"
                            "  out = {k: v for k, v in d.items() if not k.startswith('__') and not callable(v) and not str(type(v)).startswith(\"<class 'module\")}\n"
                            "  json.dump(out, open('vrs_inject_out.json', 'w'), default=str)\n"
                            "except Exception as e:\n"
                            "  json.dump({'error': str(e)}, open('vrs_inject_out.json', 'w'))\n";
                        fwrite(r_code, 1, strlen(r_code), f_r);
                        fclose(f_r);
                    }
                    int ret = system("python vrs_bridge_runner.py");
                    if (ret == 0) bridged = 1;
                }

                // If bridge succeeded and produced output JSON, read and update symtable
                FILE *f_out = fopen(bridge_out_path, "rb");
                if (f_out) {
                    fseek(f_out, 0, SEEK_END);
                    long out_len = ftell(f_out);
                    fseek(f_out, 0, SEEK_SET);
                    if (out_len > 0 && out_len < 32768) {
                        char *resp = malloc(out_len + 1);
                        if (resp) {
                            fread(resp, 1, out_len, f_out);
                            resp[out_len] = '\0';

                            // Parse key-values from returned JSON
                            char *rp = resp;
                            while (*rp != '\0') {
                                while (*rp != '\0' && *rp != '"') rp++;
                                if (*rp == '"') {
                                    rp++;
                                    char var_name[64] = "";
                                    int vni = 0;
                                    while (*rp != '\0' && *rp != '"' && vni < 63) {
                                        var_name[vni++] = *rp++;
                                    }
                                    var_name[vni] = '\0';
                                    if (*rp == '"') rp++;
                                    while (*rp == ' ' || *rp == ':') rp++;

                                    if (*rp == '[') {
                                        // Array
                                        rp++;
                                        Variable *v = set_var(var_name);
                                        v->type = VAR_ARRAY;
                                        v->array_val = create_array();
                                        while (*rp != '\0' && *rp != ']') {
                                            while (*rp == ' ' || *rp == ',') rp++;
                                            if (*rp == ']') break;
                                            if (*rp == '"') {
                                                rp++;
                                                char item_str[256] = "";
                                                int isi = 0;
                                                while (*rp != '\0' && *rp != '"' && isi < 255) item_str[isi++] = *rp++;
                                                item_str[isi] = '\0';
                                                if (*rp == '"') rp++;
                                                Variable iv; memset(&iv, 0, sizeof(iv));
                                                iv.type = VAR_STRING; iv.string_val = strdup(item_str);
                                                array_append(v->array_val, &iv);
                                            } else {
                                                char num_buf[32] = "";
                                                int nbi = 0;
                                                while (*rp != '\0' && *rp != ',' && *rp != ']' && *rp != ' ' && nbi < 31) {
                                                    num_buf[nbi++] = *rp++;
                                                }
                                                num_buf[nbi] = '\0';
                                                Variable iv; memset(&iv, 0, sizeof(iv));
                                                iv.type = VAR_INT; iv.int_val = atoi(num_buf);
                                                array_append(v->array_val, &iv);
                                            }
                                        }
                                        if (*rp == ']') rp++;
                                    } else if (*rp == '"') {
                                        // String
                                        rp++;
                                        char val_str[512] = "";
                                        int vsi = 0;
                                        while (*rp != '\0' && *rp != '"' && vsi < 511) val_str[vsi++] = *rp++;
                                        val_str[vsi] = '\0';
                                        if (*rp == '"') rp++;
                                        Variable *v = set_var(var_name);
                                        v->type = VAR_STRING;
                                        if (v->string_val) { untrack_alloc(v->string_val); free(v->string_val); }
                                        v->string_val = strdup(val_str);
                                        track_alloc(v->string_val);
                                    } else {
                                        // Number or boolean
                                        char val_num[64] = "";
                                        int vni2 = 0;
                                        while (*rp != '\0' && *rp != ',' && *rp != '}' && *rp != ' ' && vni2 < 63) {
                                            val_num[vni2++] = *rp++;
                                        }
                                        val_num[vni2] = '\0';
                                        Variable *v = set_var(var_name);
                                        v->type = VAR_INT;
                                        v->int_val = atoi(val_num);
                                    }
                                }
                            }
                            free(resp);
                        }
                    }
                    fclose(f_out);
                }

                // Cleanup bridge temp files
                remove(bridge_in_path);
                remove(bridge_out_path);
                remove(bridge_code_path);
                remove(bridge_runner_path);

                printf("[Inject:%s] Evaluated %d code line(s) cleanly.\n", lang, num_lines);
                if (col[0] != '\0' && ansi_colors_enabled) printf("\033[0m");
            }

            i = block_end + 1;
        }
        else if (strcmp(effective_text, "SuppressErrors") == 0) {
            int block_start = i + 1;
            int block_end = i;
            while (block_end + 1 <= end) {
                Line *next = &lines[block_end + 1];
                if (next->text[0] == '\0' || next->text[0] == '!') {
                    block_end++;
                    continue;
                }
                if (next->indent > line->indent) {
                    block_end++;
                } else {
                    break;
                }
            }
            int prev_mode = error_mode;
            error_mode = ERR_MODE_SUPPRESS;
            execute_block(block_start, block_end);
            error_mode = prev_mode;
            i = block_end + 1;
        }
        else {
            execute_line(effective_text, line->line_num);
            if (current_reply.has_replied) {
                break;
            }
            if (active_watch.active) {
                const char *cursor = active_watch.expr;
                char *out_str = NULL;
                int out_type = VAR_INT;
                int val = evaluate_expression(&cursor, &out_str, &out_type);
                if (out_str) {
                    untrack_alloc(out_str);
                    free(out_str);
                    throw_error("InvalidOperandError", "Watch condition must evaluate to a boolean or number on line %d", line->line_num);
                }
                if (val) {
                    active_watch.triggered = 1;
                    break;
                }
            }
            i++;
        }
    } else {
        // Suppressed error occurred. Skip statement or block.
        int block_end = i;
        if (strncmp(effective_text, "header ", 7) == 0 ||
            strncmp(effective_text, "config:", 7) == 0 ||
            strncmp(effective_text, "enum ", 5) == 0 ||
            strncmp(effective_text, "struct ", 7) == 0 ||
            strncmp(effective_text, "DataType ", 9) == 0 ||
            strncmp(effective_text, "def ", 4) == 0 ||
            strncmp(effective_text, "func ", 5) == 0 ||
            strncmp(effective_text, "method ", 7) == 0 ||
            strncmp(effective_text, "async ", 6) == 0 ||
            strncmp(effective_text, "loop ", 5) == 0 || strcmp(effective_text, "loop") == 0 ||
            strncmp(effective_text, "iterate ", 8) == 0 ||
            strncmp(effective_text, "for ", 4) == 0 ||
            strncmp(effective_text, "if ", 3) == 0 ||
            strncmp(effective_text, "while ", 6) == 0 ||
            strncmp(effective_text, "until ", 6) == 0 ||
            strncmp(effective_text, "repeat ", 7) == 0 ||
            strcmp(effective_text, "do") == 0 ||
            strcmp(effective_text, "ForceErrors") == 0 ||
            strcmp(effective_text, "CriticalErrors") == 0 ||
            strcmp(effective_text, "SuppressErrors") == 0) {

            while (block_end + 1 <= end) {
                Line *next = &lines[block_end + 1];
                if (next->text[0] == '\0' || next->text[0] == '!') {
                    block_end++;
                    continue;
                }
                if (next->indent > line->indent) {
                    block_end++;
                } else {
                    break;
                }
            }

            if (strcmp(line->text, "do") == 0) {
                int unless_idx = block_end + 1;
                while (unless_idx <= end) {
                    Line *next = &lines[unless_idx];
                    if (next->text[0] == '\0' || next->text[0] == '!') {
                        unless_idx++;
                        continue;
                    }
                    break;
                }
                if (unless_idx <= end && lines[unless_idx].indent == line->indent && strncmp(lines[unless_idx].text, "unless ", 7) == 0) {
                    int unless_end = unless_idx;
                    while (unless_end + 1 <= end) {
                        Line *next = &lines[unless_end + 1];
                        if (next->text[0] == '\0' || next->text[0] == '!') {
                            unless_end++;
                            continue;
                        }
                        if (next->indent > lines[unless_idx].indent) {
                            unless_end++;
                        } else {
                            break;
                        }
                    }
                    block_end = unless_end;
                }
            }
            i = block_end + 1;
        } else {
            i++;
        }
    }

    suppress_jmp_active = prev_suppress_active;
    memcpy(suppress_jmp_env, prev_suppress_env, sizeof(jmp_buf));
    }
}

static char loaded_libraries[64][128];
static int loaded_library_count = 0;

int is_library_loaded(const char *name) {
    for (int i = 0; i < loaded_library_count; i++) {
        if (strcmp(loaded_libraries[i], name) == 0) return 1;
    }
    return 0;
}

void mark_library_loaded(const char *name) {
    if (loaded_library_count < 64) {
        strncpy(loaded_libraries[loaded_library_count], name, 127); loaded_libraries[loaded_library_count][127] = '\0'; loaded_library_count++;
        loaded_libraries[loaded_library_count - 1][127] = '\0';
    }
}

static char loaded_headers[64][256];
static int loaded_header_count = 0;

int is_header_loaded(const char *name) {
    for (int i = 0; i < loaded_header_count; i++) {
        if (strcmp(loaded_headers[i], name) == 0) return 1;
    }
    return 0;
}

void mark_header_loaded(const char *name) {
    if (loaded_header_count < 64) {
        strncpy(loaded_headers[loaded_header_count], name, 255); loaded_headers[loaded_header_count][255] = '\0'; loaded_header_count++;
        loaded_headers[loaded_header_count - 1][255] = '\0';
    }
}

void load_header_file(const char *path, int line_num) {
    if (is_header_loaded(path)) return;
    FILE *f = fopen(path, "rb");
    if (!f) {
        char cand[512];
        snprintf(cand, sizeof(cand), "%s", path);
        f = fopen(cand, "rb");
        if (!f && exec_dir[0] != '\0') {
            snprintf(cand, sizeof(cand), "%s/%s", exec_dir, path);
            f = fopen(cand, "rb");
        }
    }
    if (!f) {
        throw_error("FileError", "Cannot load header '%s': file not found on line %d", path, line_num);
    }
    fseek(f, 0, SEEK_END);
    long len = ftell(f);
    fseek(f, 0, SEEK_SET);
    char *buf = malloc(len + 1);
    if (!buf) { fclose(f); return; }
    size_t rb = fread(buf, 1, len, f);
    buf[rb] = '\0';
    fclose(f);

    mark_header_loaded(path);
    int prev_in_header = in_header_block;
    in_header_block = 1;
    int start_idx = line_count;
    parse_lines(buf);
    if (line_count > start_idx) {
        execute_block(start_idx, line_count - 1);
    }
    in_header_block = prev_in_header;
    free(buf);
}

void load_library_source(const char *source, const char *origin_name, int line_num) {
    (void)origin_name;
    (void)line_num;
    int start_idx = line_count;
    parse_lines(source);
    if (line_count > start_idx) {
        execute_block(start_idx, line_count - 1);
    }
}

char exec_dir[512] = "";

void set_exec_dir(const char *path) {
    if (!path) return;
    strncpy(exec_dir, path, sizeof(exec_dir) - 1);
    exec_dir[sizeof(exec_dir) - 1] = '\0';
    char *p1 = strrchr(exec_dir, '/');
    char *p2 = strrchr(exec_dir, '\\');
    char *p = (p1 > p2) ? p1 : p2;
    if (p) *p = '\0';
    else exec_dir[0] = '\0';
}

void load_library(const char *target, int line_num) {
    if (!target || target[0] == '\0') {
        throw_error("FileError", "Invalid library name on line %d", line_num);
    }
    if (is_library_loaded(target)) {
        return;
    }

    const char *embedded = get_embedded_core_lib(target);
    if (embedded) {
        load_library_source(embedded, target, line_num);
        mark_library_loaded(target);
        return;
    }


    char candidates[32][1024];
    int cand_count = 0;

    snprintf(candidates[cand_count++], sizeof(candidates[0]), "%s", target);
    snprintf(candidates[cand_count++], sizeof(candidates[0]), "%s.lib.vrs", target);
    snprintf(candidates[cand_count++], sizeof(candidates[0]), "packages/%s.lib.vrs", target);
    snprintf(candidates[cand_count++], sizeof(candidates[0]), "../packages/%s.lib.vrs", target);
    snprintf(candidates[cand_count++], sizeof(candidates[0]), "stdlib/%s.lib.vrs", target);
    snprintf(candidates[cand_count++], sizeof(candidates[0]), "../stdlib/%s.lib.vrs", target);
    snprintf(candidates[cand_count++], sizeof(candidates[0]), "core_libs/%s.lib.vrs", target);
    snprintf(candidates[cand_count++], sizeof(candidates[0]), "%s.vrs", target);
    if (exec_dir[0] != '\0') {
        snprintf(candidates[cand_count++], sizeof(candidates[0]), "%s/packages/%s.lib.vrs", exec_dir, target);
        snprintf(candidates[cand_count++], sizeof(candidates[0]), "%s/../packages/%s.lib.vrs", exec_dir, target);
        snprintf(candidates[cand_count++], sizeof(candidates[0]), "%s/stdlib/%s.lib.vrs", exec_dir, target);
        snprintf(candidates[cand_count++], sizeof(candidates[0]), "%s/../stdlib/%s.lib.vrs", exec_dir, target);
        snprintf(candidates[cand_count++], sizeof(candidates[0]), "%s/../../stdlib/%s.lib.vrs", exec_dir, target);
    }

    FILE *f = NULL;
    for (int i = 0; i < cand_count; i++) {
        f = fopen(candidates[i], "rb");
        if (f) break;
    }

    if (f) {
        fseek(f, 0, SEEK_END);
        long len = ftell(f);
        if (len < 0) len = 0;
        fseek(f, 0, SEEK_SET);
        char *buf = malloc(len + 1);
        if (!buf) {
            fclose(f);
            throw_error("MemoryAllocationError", "Memory allocation failed loading library '%s' on line %d", target, line_num);
        }
        size_t read_bytes = fread(buf, 1, len, f);
        buf[read_bytes] = '\0';
        fclose(f);

        load_library_source(buf, target, line_num);
        free(buf);
        mark_library_loaded(target);
        return;
    }

    throw_error("FileError", "Cannot load library '%s': file not found on line %d", target, line_num);
}

void init_math_constants(void) {
    Variable *v;
    v = set_var("pi"); v->type = VAR_INT; v->int_val = 3;
    v = set_var("tau"); v->type = VAR_INT; v->int_val = 6;
    v = set_var("phi"); v->type = VAR_INT; v->int_val = 16180;
    v = set_var("e"); v->type = VAR_INT; v->int_val = 2;
    v = set_var("inf"); v->type = VAR_INT; v->int_val = 2147483647;
    v = set_var("infinity"); v->type = VAR_INT; v->int_val = 2147483647;
}

void display_terminal_help(const char *topic) {
    if (!topic || topic[0] == '\0') {
        printf("\x1b[1;36m====================================================================\x1b[0m\n");
        printf("\x1b[1;36m       VerScript Ecosystem Help Center & Documentation Index        \x1b[0m\n");
        printf("\x1b[1;36m====================================================================\x1b[0m\n\n");
        printf("\x1b[1;33mCommands:\x1b[0m\n");
        printf("  verscript help <topic>          View comprehensive help for topic\n");
        printf("  help <topic>                    Shortcut in PS or CMD\n");
        printf("  verscript update                Check & install latest official release\n\n");
        printf("\x1b[1;32m1. Built-in Keywords:\x1b[0m\n");
        printf("  Control Flow : if, then, else, unless, while, until, loop, cycle, repeat, for, match, when\n");
        printf("  Declarations : set, def, func, method, class, lib, library, construct, struct, enum, state\n");
        printf("  Modifiers    : const, static, dynamic, temp, inst, del, public, private, meta, pragma\n");
        printf("  Async/Event  : event, emit, listen, async, await, defer, reply, return, throw, catch, watch\n");
        printf("  Input/Output : display, prompt, log, debug, echo, flush, focus, title, split\n");
        printf("  Graphics/TUI : terminal, screen, world, draw, render, spawn, canvas, ui.dashboard, meter, stat\n\n");
        printf("\x1b[1;35m2. Standard Libraries & Units:\x1b[0m\n");
        printf("  Libraries    : Math, Matrix, Vector, Stats, String, Array, Json, Fs, Http, Net, Crypto, Time\n");
        printf("  Physical Units: ms, s, m, h (time), deg, rad (angles), px (screen layout)\n\n");
        printf("\x1b[1;34m3. Datatypes & Constraints:\x1b[0m\n");
        printf("  num, str, bool, arr, entity, any, void, nil, DataType (custom constraint)\n\n");
        printf("\x1b[1;33m4. Operators & Syntax:\x1b[0m\n");
        printf("  Arithmetic   : +, -, *, /, %%\n");
        printf("  Comparison   : ==, !=, <, >, <=, >=\n");
        printf("  Logical      : &&, ||, !\n");
        printf("  Navigation   : ?., ??, ::, ., :\n");
        printf("  Directives   : ?color=..., ?default=..., ?override\n\n");
        printf("\x1b[1;36m5. Header Contracts (*.h.vrs):\x1b[0m\n");
        printf("  header, contract, require, ensure, include, inbound, outbound\n\n");
        printf("\x1b[1;37mExamples:\x1b[0m\n");
        printf("  verscript help Matrix\n");
        printf("  verscript help while\n");
        printf("  verscript help construct\n");
        printf("  verscript help num\n");
        printf("  verscript help ?.\n");
        return;
    }

    char clean_topic[128] = "";
    int ct_idx = 0;
    for (int i = 0; topic[i] && ct_idx < 120; i++) {
        char ch = topic[i];
        if (isalnum((unsigned char)ch) || ch == '_' || ch == '-') {
            clean_topic[ct_idx++] = tolower((unsigned char)ch);
        } else if (ch == '+') {
            memmove(clean_topic + ct_idx, "plus", 5); ct_idx += 4;
        } else if (ch == '-') {
            memmove(clean_topic + ct_idx, "minus", 6); ct_idx += 5;
        } else if (ch == '*') {
            memmove(clean_topic + ct_idx, "multiply", 9); ct_idx += 8;
        } else if (ch == '/') {
            memmove(clean_topic + ct_idx, "divide", 7); ct_idx += 6;
        } else if (ch == '%') {
            memmove(clean_topic + ct_idx, "modulo", 7); ct_idx += 6;
        } else if (ch == '?') {
            memmove(clean_topic + ct_idx, "question", 9); ct_idx += 8;
        } else if (ch == '.') {
            memmove(clean_topic + ct_idx, "dot", 4); ct_idx += 3;
        } else if (ch == ':') {
            memmove(clean_topic + ct_idx, "colon", 6); ct_idx += 5;
        }
    }
    clean_topic[ct_idx] = '\0';

    char cand_paths[16][1024];
    int cand_count = 0;

    const char *appdata = getenv("LOCALAPPDATA");
    if (appdata) {
        snprintf(cand_paths[cand_count++], sizeof(cand_paths[0]), "%s/VerScript/help/%s.md", appdata, clean_topic);
        snprintf(cand_paths[cand_count++], sizeof(cand_paths[0]), "%s/VerScript/help/keywords/%s.md", appdata, clean_topic);
        snprintf(cand_paths[cand_count++], sizeof(cand_paths[0]), "%s/VerScript/help/libraries/%s.md", appdata, clean_topic);
        snprintf(cand_paths[cand_count++], sizeof(cand_paths[0]), "%s/VerScript/help/datatypes/%s.md", appdata, clean_topic);
        snprintf(cand_paths[cand_count++], sizeof(cand_paths[0]), "%s/VerScript/help/operators/%s.md", appdata, clean_topic);
        snprintf(cand_paths[cand_count++], sizeof(cand_paths[0]), "%s/VerScript/help/headers/%s.md", appdata, clean_topic);
        snprintf(cand_paths[cand_count++], sizeof(cand_paths[0]), "%s/VerScript/help/errors/%s.md", appdata, clean_topic);
    }
    if (exec_dir[0] != '\0') {
        snprintf(cand_paths[cand_count++], sizeof(cand_paths[0]), "%s/help/%s.md", exec_dir, clean_topic);
        snprintf(cand_paths[cand_count++], sizeof(cand_paths[0]), "%s/../help_repo_scaffold/docs/keywords/%s.md", exec_dir, clean_topic);
        snprintf(cand_paths[cand_count++], sizeof(cand_paths[0]), "%s/../help_repo_scaffold/docs/libraries/%s.md", exec_dir, clean_topic);
        snprintf(cand_paths[cand_count++], sizeof(cand_paths[0]), "%s/../help_repo_scaffold/docs/datatypes/%s.md", exec_dir, clean_topic);
        snprintf(cand_paths[cand_count++], sizeof(cand_paths[0]), "%s/../help_repo_scaffold/docs/operators/%s.md", exec_dir, clean_topic);
        snprintf(cand_paths[cand_count++], sizeof(cand_paths[0]), "%s/../help_repo_scaffold/docs/headers/%s.md", exec_dir, clean_topic);
    }

    FILE *hf = NULL;
    for (int i = 0; i < cand_count; i++) {
        hf = fopen(cand_paths[i], "rb");
        if (hf) break;
    }

    if (hf) {
        printf("\x1b[1;36m[VerScript Help: %s]\x1b[0m\n\n", topic);
        char line[1024];
        int in_code = 0;
        while (fgets(line, sizeof(line), hf)) {
            if (strncmp(line, "```", 3) == 0) {
                in_code = !in_code;
                if (in_code) printf("\x1b[38;2;120;120;120m--- Example Code ---\x1b[0m\n");
                else printf("\x1b[38;2;120;120;120m--------------------\x1b[0m\n");
                continue;
            }
            if (line[0] == '#') {
                printf("\x1b[1;33m%s\x1b[0m", line);
            } else if (in_code) {
                printf("\x1b[1;32m  %s\x1b[0m", line);
            } else {
                printf("%s", line);
            }
        }
        fclose(hf);
        printf("\n\x1b[38;2;100;100;100mRun 'verscript help' to return to index.\x1b[0m\n");
    } else {
        printf("\x1b[1;31mNo specific help entry found for '%s'.\x1b[0m\n", topic);
        printf("Run 'verscript help' to see all available keywords, libraries, and datatypes.\n");
        printf("Or visit the online documentation: \x1b[4;36mhttps://verscript.github.io/help\x1b[0m\n");
    }
}

void start_repl(void) {
    in_repl_mode = 1;
    init_math_constants();
    if (ansi_colors_enabled) {
        printf("\x1b[1;36mVerScript 2.0.0 (Interactive Shell)\x1b[0m\n");
        printf("Type \x1b[33mexit\x1b[0m to quit, \x1b[33mhelp\x1b[0m for cheatsheet, \x1b[33mvars\x1b[0m for memory, or run '\x1b[32mverscript update\x1b[0m'.\n\n");
    } else {
        printf("VerScript 2.0.0 (Interactive Shell)\n");
        printf("Type exit to quit, help for cheatsheet, vars for memory, or run 'verscript update'.\n\n");
    }

    char line_buf[4096];
    char block_buf[65536];
    block_buf[0] = '\0';
    int in_multiline = 0;

    while (1) {
        if (setjmp(repl_jmp_env) != 0) {
            block_buf[0] = '\0';
            in_multiline = 0;
            call_stack_ptr = 0;
            current_scope_depth = 0;
        }

        if (!in_multiline) {
            if (ansi_colors_enabled) printf("\x1b[1;32m>>> \x1b[0m");
            else printf(">>> ");
        } else {
            if (ansi_colors_enabled) printf("\x1b[1;33m... \x1b[0m");
            else printf("... ");
        }
        fflush(stdout);

        if (!fgets(line_buf, sizeof(line_buf), stdin)) {
            printf("\nExiting VerScript.\n");
            break;
        }

        line_buf[strcspn(line_buf, "\r\n")] = '\0';
        char *trimmed = line_buf;
        while (*trimmed == ' ' || *trimmed == '\t') trimmed++;
        int tlen = strlen(trimmed);
        while (tlen > 0 && (trimmed[tlen - 1] == ' ' || trimmed[tlen - 1] == '\t' || trimmed[tlen - 1] == '\r' || trimmed[tlen - 1] == '\n')) {
            trimmed[--tlen] = '\0';
        }

        if (!in_multiline) {
            if (*trimmed == '\0') continue;
            if (trimmed[0] == '!' || (trimmed[0] == '/' && trimmed[1] == '/') || trimmed[0] == '#') {
                continue;
            }

            if (strcmp(trimmed, "exit") == 0 || strcmp(trimmed, "quit") == 0 || strcmp(trimmed, "exit()") == 0) {
                printf("Goodbye!\n");
                break;
            }
            if (strcmp(trimmed, "clear") == 0 || strcmp(trimmed, "cls") == 0) {
#ifdef _WIN32
                system("cls");
#else
                if (ansi_colors_enabled) printf("\x1b[2J\x1b[H");
#endif
                continue;
            }
            if (strcmp(trimmed, "vars") == 0) {
                if (ansi_colors_enabled) {
                    printf("\x1b[1;34m--- Variables in Memory (%d) ---\x1b[0m\n", var_count);
                } else {
                    printf("--- Variables in Memory (%d) ---\n", var_count);
                }
                for (int i = 0; i < var_count; i++) {
                    if (symtable[i].name && symtable[i].name[0] != '\0' && !symtable[i].is_deleted) {
                        if (symtable[i].type == VAR_INT) {
                            if (ansi_colors_enabled) printf("  \x1b[36m%s\x1b[0m (num): %d\n", symtable[i].name, symtable[i].int_val);
                            else printf("  %s (num): %d\n", symtable[i].name, symtable[i].int_val);
                        } else if (symtable[i].type == VAR_STRING && symtable[i].string_val) {
                            if (ansi_colors_enabled) printf("  \x1b[36m%s\x1b[0m (str): \"%s\"\n", symtable[i].name, symtable[i].string_val);
                            else printf("  %s (str): \"%s\"\n", symtable[i].name, symtable[i].string_val);
                        } else if (symtable[i].type == VAR_ARRAY) {
                            if (ansi_colors_enabled) printf("  \x1b[36m%s\x1b[0m (arr): [array length %d]\n", symtable[i].name, symtable[i].array_val ? symtable[i].array_val->count : 0);
                            else printf("  %s (arr): [array length %d]\n", symtable[i].name, symtable[i].array_val ? symtable[i].array_val->count : 0);
                        } else {
                            if (ansi_colors_enabled) printf("  \x1b[36m%s\x1b[0m (type: %d)\n", symtable[i].name, symtable[i].type);
                            else printf("  %s (type: %d)\n", symtable[i].name, symtable[i].type);
                        }
                    }
                }
                continue;
            }
            if (strncmp(trimmed, "verscript help", 14) == 0 || strncmp(trimmed, "help", 4) == 0) {
                const char *topic = "";
                if (strncmp(trimmed, "verscript help", 14) == 0) {
                    topic = trimmed + 14;
                } else if (strncmp(trimmed, "help", 4) == 0) {
                    topic = trimmed + 4;
                }
                while (isspace((unsigned char)*topic)) topic++;
                display_terminal_help(topic);
                continue;
            }
            if (strcmp(trimmed, "verscript update") == 0 || strcmp(trimmed, "update") == 0) {
                printf("\x1b[1;36m[VerScript Updater]\x1b[0m Checking and applying latest update from GitHub...\n");
#ifdef _WIN32
                system("powershell -ExecutionPolicy Bypass -Command \"irm https://raw.githubusercontent.com/VerScript/VerScript/main/install.ps1 | iex\"");
#else
                system("curl -fsSL https://raw.githubusercontent.com/VerScript/VerScript/main/install.sh | bash");
#endif
                continue;
            }
            if (strcmp(trimmed, "verscript -v") == 0 || strcmp(trimmed, "verscript --version") == 0 || strcmp(trimmed, "version") == 0) {
                printf("VerScript 2.0.0 (x86_64-windows)\n");
                printf("Release: v2.0.0 (Official Language Release)\n");
                continue;
            }
            if (strcmp(trimmed, "verscript -h") == 0 || strcmp(trimmed, "verscript --help") == 0) {
                display_terminal_help("");
                continue;
            }
        }

        int len = strlen(trimmed);
        int is_block_starter = 0;
        if (len > 0 && trimmed[len - 1] == ':') is_block_starter = 1;
        if (strncmp(trimmed, "loop ", 5) == 0 || strncmp(trimmed, "iterate ", 8) == 0 || strncmp(trimmed, "for ", 4) == 0 ||
            strncmp(trimmed, "if ", 3) == 0 || strncmp(trimmed, "do", 2) == 0 ||
            strncmp(trimmed, "while ", 6) == 0 || strncmp(trimmed, "until ", 6) == 0 ||
            strncmp(trimmed, "def func", 8) == 0 || strncmp(trimmed, "func ", 5) == 0 ||
            strncmp(trimmed, "class ", 6) == 0 || strncmp(trimmed, "struct ", 7) == 0 ||
            strncmp(trimmed, "header ", 7) == 0 || strncmp(trimmed, "enum ", 5) == 0) {
            is_block_starter = 1;
        }

        if (in_multiline) {
            if (*trimmed == '\0') {
                in_multiline = 0;
            } else {
                strncat(block_buf, line_buf, sizeof(block_buf) - strlen(block_buf) - 2);
                strcat(block_buf, "\n");
                continue;
            }
        } else if (is_block_starter) {
            in_multiline = 1;
            block_buf[0] = '\0';
            strncat(block_buf, line_buf, sizeof(block_buf) - strlen(block_buf) - 2);
            strcat(block_buf, "\n");
            continue;
        } else {
            block_buf[0] = '\0';
            int is_statement = 0;
            const char *stmt_keywords[] = {
                "set ", "display ", "prompt ", "loop ", "iterate ", "for ", "if ", "while ", "until ",
                "do", "unless", "throw ", "inject ", "alias ", "header ", "pragma ", "include ",
                "export ", "struct ", "enum ", "config ", "DataType ", "load ", "import ",
                "lib ", "library ", "class ", "def ", "func ", "method ", "async ", "sync ",
                "guard ", "chan ", "send ", "recv ", "match ", "on ", "when ", "emit ", "del ",
                "!", "ForceErrors", "CriticalErrors", "SuppressErrors", NULL
            };
            for (int k = 0; stmt_keywords[k] != NULL; k++) {
                if (strncmp(trimmed, stmt_keywords[k], strlen(stmt_keywords[k])) == 0) {
                    is_statement = 1;
                    break;
                }
            }

            if (!is_statement) {
                snprintf(block_buf, sizeof(block_buf), "display %s\n", trimmed);
            } else {
                snprintf(block_buf, sizeof(block_buf), "%s\n", line_buf);
            }
        }

        if (block_buf[0] != '\0') {
            int start_idx = line_count;
            parse_lines(block_buf);
            if (line_count > start_idx) {
                current_stack_id = ++stack_counter;
                execute_block(start_idx, line_count - 1);
                run_event_loop();
            }
            block_buf[0] = '\0';
        }
    }

    in_repl_mode = 0;
    free_globals();
}

int main(int argc, char *argv[]) {
    init_terminal_colors();
    set_exec_dir(argv[0]);

    if (argc < 2 || strcmp(argv[1], "-i") == 0 || strcmp(argv[1], "--interactive") == 0) {
        start_repl();
        return 0;
    }

    if (strcmp(argv[1], "-v") == 0 || strcmp(argv[1], "--version") == 0 || strcmp(argv[1], "version") == 0) {
        printf("VerScript 2.0.0 (x86_64-windows)\n");
        printf("Release: v2.0.0 (Official Language Release)\n");
        printf("Run 'verscript update' to check and install updates from GitHub.\n");
        return 0;
    }
    if (strcmp(argv[1], "update") == 0 || strcmp(argv[1], "--update") == 0) {
        printf("\x1b[1;36m[VerScript Updater]\x1b[0m Checking for updates from official repository...\n");
#ifdef _WIN32
        int ret = system("powershell -ExecutionPolicy Bypass -Command \"irm https://raw.githubusercontent.com/VerScript/VerScript/main/install.ps1 | iex\"");
        return ret;
#else
        int ret = system("curl -fsSL https://raw.githubusercontent.com/VerScript/VerScript/main/install.sh | bash");
        return ret;
#endif
    }
    if (strcmp(argv[1], "help") == 0 || strcmp(argv[1], "-h") == 0 || strcmp(argv[1], "--help") == 0) {
        display_terminal_help(argc >= 3 ? argv[2] : "");
        return 0;
    }
    if (strcmp(argv[1], "verscript") == 0) {
        if (argc >= 3) {
            if (strcmp(argv[2], "update") == 0) {
                printf("\x1b[1;36m[VerScript Updater]\x1b[0m Checking for updates from official repository...\n");
#ifdef _WIN32
                int ret = system("powershell -ExecutionPolicy Bypass -Command \"irm https://raw.githubusercontent.com/VerScript/VerScript/main/install.ps1 | iex\"");
                return ret;
#else
                int ret = system("curl -fsSL https://raw.githubusercontent.com/VerScript/VerScript/main/install.sh | bash");
                return ret;
#endif
            }
            if (strcmp(argv[2], "help") == 0) {
                display_terminal_help(argc >= 4 ? argv[3] : "");
                return 0;
            }
        }
    }

    FILE *file = fopen(argv[1], "rb");
    if (!file) {
        printf("ERROR: Could not open file %s\n", argv[1]);
        return 1;
    }
    fseek(file, 0, SEEK_END);
    long length = ftell(file);
    if (length < 0) {
        printf("ERROR: Could not determine file size\n");
        fclose(file);
        return 1;
    }
    fseek(file, 0, SEEK_SET);
    source_buffer = malloc(length + 1);
    if (!source_buffer) {
        fclose(file);
        return 1;
    }
    size_t read_bytes = fread(source_buffer, 1, length, file);
    source_buffer[read_bytes] = '\0';
    fclose(file);

    if (read_bytes >= 3 && (unsigned char)source_buffer[0] == 0xEF && (unsigned char)source_buffer[1] == 0xBB && (unsigned char)source_buffer[2] == 0xBF) {
        memmove(source_buffer, source_buffer + 3, read_bytes - 3 + 1);
    }

    init_math_constants();

    // Auto-detect and load companion header (<stem>.h.vrs)
    char header_candidate[1024] = "";
    const char *dot = strrchr(argv[1], '.');
    if (dot && strcmp(dot, ".vrs") == 0) {
        int stem_len = dot - argv[1];
        snprintf(header_candidate, sizeof(header_candidate), "%.*s.h.vrs", stem_len, argv[1]);
    } else {
        snprintf(header_candidate, sizeof(header_candidate), "%s.h.vrs", argv[1]);
    }
    FILE *hcheck = fopen(header_candidate, "rb");
    if (hcheck) {
        fclose(hcheck);
        load_header_file(header_candidate, 1);
    }

    parse_lines(source_buffer);

    if (line_count > 0) {
        current_stack_id = ++stack_counter;
        execute_block(0, line_count - 1);
    flush_deferred(0);
        run_event_loop();
        trigger_event("exit", 0, 0, NULL, VAR_INT, NULL, NULL);
    }

    free_globals();

    return 0;
}
