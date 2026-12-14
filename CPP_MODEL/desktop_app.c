#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <inttypes.h>
#include <errno.h>
#include <stdarg.h>
#include <process.h>
#include <wchar.h>
#include <fcntl.h>
#include <io.h>
#include <windows.h>
#include "desktop_app.h"
#include "vm_support.h"
#include "serial_monitor.h"
#include "ps2_sim.h"

typedef struct app_options {
    const char *program;
    const char *output_file;
    const char *state_file;
    uint8_t *input;
    size_t input_size;
    uint32_t baud;
    uint64_t max_instructions;
    uint64_t halts;
    vm_key_event *key_events;
    size_t key_event_count;
    vm_key_event *typed_keys;
    size_t typed_key_count;
    int halts_given;
    int headless;
    int help;
    int explicit_program;
    char default_program[32768];
} app_options;

static int fail(char *error, size_t capacity, const char *format, ...)
{
    va_list args;
    va_start(args, format);
    vsnprintf(error, capacity, format, args);
    va_end(args);
    return 0;
}

static int parse_number(const char *text, const char *option, uint64_t *value,
                        char *error, size_t capacity)
{
    const char *position;
    char *end;
    if (!text[0]) return fail(error, capacity, "Expected an integer after %s", option);
    for (position = text; *position; ++position)
        if (*position < '0' || *position > '9')
            return fail(error, capacity, "Expected an integer after %s", option);
    errno = 0;
    *value = strtoull(text, &end, 10);
    if (errno == ERANGE || *end)
        return fail(error, capacity, "Invalid value for %s", option);
    return 1;
}

static int parse_hex(const char *text, app_options *options,
                     char *error, size_t capacity)
{
    size_t length = strlen(text), count = 0;
    int high = -1;
    uint8_t *bytes = (uint8_t *)malloc(length / 2 + 1);
    const unsigned char *position;
    if (!bytes) return fail(error, capacity, "Could not allocate serial input");
    for (position = (const unsigned char *)text; *position; ++position) {
        unsigned char c = *position;
        int digit;
        if (c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == ':' || c == '_')
            continue;
        digit = c >= '0' && c <= '9' ? c - '0' :
                c >= 'a' && c <= 'f' ? c - 'a' + 10 :
                c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
        if (digit < 0) {
            free(bytes);
            return fail(error, capacity, "--input-hex contains a non-hexadecimal character");
        }
        if (high < 0) high = digit;
        else {
            if (count >= 1024 * 1024) {
                free(bytes);
                return fail(error, capacity, "--input-hex exceeds 1 MiB");
            }
            bytes[count++] = (uint8_t)((high << 4) | digit);
            high = -1;
        }
    }
    if (high >= 0) {
        free(bytes);
        return fail(error, capacity, "--input-hex requires complete byte pairs");
    }
    free(options->input);
    options->input = bytes;
    options->input_size = count;
    return 1;
}

/* "INSTR:+CODE,INSTR:-CODE": press (+) or release (-) a PS/2 Set 2 code (hex,
   0x100 for E0 keys) when the instruction count reaches INSTR. */
static int parse_key_events(const char *text, app_options *options,
                            char *error, size_t capacity)
{
    const char *position = text;
    size_t count = 1, used = 0;
    vm_key_event *events;
    for (; *position; ++position) if (*position == ',') ++count;
    events = (vm_key_event *)calloc(count, sizeof(*events));
    if (!events) return fail(error, capacity, "Could not allocate key events");
    position = text;
    while (*position) {
        char *end;
        unsigned long long at;
        unsigned long code;
        int down;
        if (*position == ',' || *position == ' ') { ++position; continue; }
        if (*position < '0' || *position > '9') goto invalid;
        at = strtoull(position, &end, 10);
        if (*end != ':' || (end[1] != '+' && end[1] != '-')) goto invalid;
        down = end[1] == '+';
        position = end + 2;
        if (!((*position >= '0' && *position <= '9') || (*position >= 'a' && *position <= 'f') ||
              (*position >= 'A' && *position <= 'F'))) goto invalid;
        code = strtoul(position, &end, 16);
        if (code >= PS2_KEY_CODE_COUNT || (*end && *end != ',' && *end != ' ')) goto invalid;
        if (used && at < events[used - 1].at) {
            free(events);
            return fail(error, capacity, "--key-events must be in instruction order");
        }
        events[used].at = at;
        events[used].code = (uint16_t)code;
        events[used].down = (uint8_t)down;
        ++used;
        position = end;
    }
    free(options->key_events);
    options->key_events = events;
    options->key_event_count = used;
    return 1;
invalid:
    free(events);
    return fail(error, capacity,
                "--key-events expects INSTR:+CODE or INSTR:-CODE, CODE in hex below 200");
}

/* The file's text as key changes on an ABNT2 keyboard. Byte 3 is Ctrl+C. */
static int parse_type_file(const char *path, app_options *options,
                           char *error, size_t capacity)
{
    enum { SHIFT = 0x12, CONTROL = 0x14, KEY_C = 0x21 };
    FILE *file = fopen(path, "rb");
    long size;
    size_t used = 0;
    int c, held_shift = 0;
    vm_key_event *events;
    if (!file) return fail(error, capacity, "Could not open text to type: %s", path);
    if (fseek(file, 0, SEEK_END) || (size = ftell(file)) < 0) {
        fclose(file);
        return fail(error, capacity, "Could not determine the size of the text to type");
    }
    rewind(file);
    events = (vm_key_event *)calloc((size_t)size * 4 + 1, sizeof(*events));
    if (!events) { fclose(file); return fail(error, capacity, "Could not allocate typed keys"); }
#define KEY(code_, down_) (events[used].code = (uint16_t)(code_), events[used++].down = (uint8_t)(down_))
    while ((c = fgetc(file)) != EOF) {
        int shifted = 0;
        uint16_t code = c == 3 ? KEY_C : ps2_abnt2_key((char)c, &shifted);
        if (c == '\r') continue;
        if (!code) {
            free(events);
            fclose(file);
            return fail(error, capacity, "No ABNT2 key types byte %d in %s", c, path);
        }
        if (shifted != held_shift) KEY(SHIFT, shifted);
        held_shift = shifted;
        if (c == 3) KEY(CONTROL, 1);
        KEY(code, 1);
        KEY(code, 0);
        if (c == 3) KEY(CONTROL, 0);
    }
    if (held_shift) KEY(SHIFT, 0);
#undef KEY
    fclose(file);
    free(options->typed_keys);
    options->typed_keys = events;
    options->typed_key_count = used;
    return 1;
}

static int file_exists(const char *path)
{
    DWORD attributes = GetFileAttributesA(path);
    return attributes != INVALID_FILE_ATTRIBUTES && !(attributes & FILE_ATTRIBUTE_DIRECTORY);
}

static int default_in_directory(app_options *options, const char *directory)
{
    size_t length = strlen(directory);
    if (length + sizeof("\\prog.bin") > sizeof(options->default_program)) return 0;
    memcpy(options->default_program, directory, length);
    memcpy(options->default_program + length, "\\prog.bin", sizeof("\\prog.bin"));
    if (!file_exists(options->default_program)) return 0;
    options->program = options->default_program;
    return 1;
}

static void find_default_program(app_options *options)
{
    char executable[32768], *separator;
    DWORD length;
    if (options->explicit_program || file_exists(options->program)) return;
    length = GetModuleFileNameA(NULL, executable, sizeof(executable));
    if (!length || length >= sizeof(executable)) return;
    separator = strrchr(executable, '\\');
    if (!separator) return;
    *separator = '\0';
    if (default_in_directory(options, executable)) return;
    separator = strrchr(executable, '\\');
    if (!separator) return;
    *separator = '\0';
    default_in_directory(options, executable);
}

static int parse_options(int argc, char **argv, app_options *options,
                         char *error, size_t capacity)
{
    int i;
    memset(options, 0, sizeof(*options));
    options->program = "prog.bin";
    options->baud = 115200;
    for (i = 1; i < argc; ++i) {
        const char *argument = argv[i], *value;
        uint64_t number;
        if (!strcmp(argument, "--headless")) options->headless = 1;
        else if (!strcmp(argument, "--help") || !strcmp(argument, "-h")) options->help = 1;
        else if (!strcmp(argument, "--input-hex") || !strcmp(argument, "--output-file") ||
                 !strcmp(argument, "--state-file") || !strcmp(argument, "--max-instructions") ||
                 !strcmp(argument, "--baud") || !strcmp(argument, "--halts") ||
                 !strcmp(argument, "--key-events") || !strcmp(argument, "--type-file")) {
            if (++i >= argc) return fail(error, capacity, "Missing value after %s", argument);
            value = argv[i];
            if (!strcmp(argument, "--input-hex")) {
                if (!parse_hex(value, options, error, capacity)) return 0;
            }
            else if (!strcmp(argument, "--output-file")) options->output_file = value;
            else if (!strcmp(argument, "--state-file")) options->state_file = value;
            else if (!strcmp(argument, "--type-file")) {
                if (!parse_type_file(value, options, error, capacity)) return 0;
            }
            else if (!strcmp(argument, "--key-events")) {
                if (!parse_key_events(value, options, error, capacity)) return 0;
            }
            else {
                if (!parse_number(value, argument, &number, error, capacity)) return 0;
                if (!strcmp(argument, "--max-instructions")) options->max_instructions = number;
                else if (!strcmp(argument, "--halts")) {
                    options->halts = number;
                    options->halts_given = 1;
                }
                else {
                    if (number < 300 || number > 2000000)
                        return fail(error, capacity, "Baud rate must be between 300 and 2000000");
                    options->baud = (uint32_t)number;
                }
            }
        }
        else if (!argument[0] || argument[0] == '-')
            return fail(error, capacity, "Unknown option: %s", argument);
        else if (options->explicit_program)
            return fail(error, capacity, "Specify only one bytecode program");
        else {
            options->program = argument;
            options->explicit_program = 1;
        }
    }
    if (!options->headless && (options->input_size || options->output_file || options->key_event_count ||
                               options->typed_key_count))
        return fail(error, capacity, "--input-hex, --output-file, --key-events and --type-file require --headless");
    /* The board restarts after every HALT. Headless runs stop at the first by default. */
    if (!options->halts_given) options->halts = options->headless ? 1 : 0;
    find_default_program(options);
    return 1;
}

static int load_program(const char *path, char *error, size_t capacity)
{
    static uint8_t program[VM_SRAM_SIZE];
    FILE *file = fopen(path, "rb");
    long size;
    size_t count;
    if (!file) return fail(error, capacity, "Could not open bytecode program: %s", path);
    if (fseek(file, 0, SEEK_END) || (size = ftell(file)) < 0) {
        fclose(file);
        return fail(error, capacity, "Could not determine bytecode program size");
    }
    if (!size || size > VM_SRAM_SIZE) {
        fclose(file);
        return fail(error, capacity, !size ? "Bytecode program is empty" :
                    "Bytecode program exceeds 65536-byte external SRAM");
    }
    rewind(file);
    count = fread(program, 1, (size_t)size, file);
    fclose(file);
    if (count != (size_t)size)
        return fail(error, capacity, "Could not read the complete bytecode program");
    return vm_set_program(program, count);
}

static const char *vm_status(const vm_context *context)
{
    if (context->result == VM_HALTED) return "halted";
    if (context->result == VM_ERROR) return "error";
    return "stopped";
}

static void execute(vm_context *context)
{
    SERIAL_SNAPSHOT snapshot;
    context->result = vm_run_board(context);
    if (context->result == VM_INSTRUCTION_LIMIT)
        snprintf(context->error, sizeof(context->error), "Instruction limit reached");
    /* Stopping ends instructions, while the UART drains the final stop bit. */
    serial_flush(context->serial);
    serial_get_snapshot(context->serial, &snapshot);
    if (snapshot.failed) {
        context->result = VM_ERROR;
        snprintf(context->error, sizeof(context->error), "Serial transport allocation failed");
    }
    InterlockedExchange(&context->done, 1);
}

static unsigned __stdcall vm_thread(void *parameter)
{
    execute((vm_context *)parameter);
    return 0;
}

static void status_text(void *parameter, char *buffer, size_t capacity)
{
    vm_context *context = (vm_context *)parameter;
    LONG halts = InterlockedCompareExchange(&context->halts, 0, 0);
    if (!InterlockedCompareExchange(&context->done, 0, 0)) {
        if (halts) snprintf(buffer, capacity, "running, restarted after %ld HALT(s)", (long)halts);
        else snprintf(buffer, capacity, "running");
    }
    else if (context->error[0])
        snprintf(buffer, capacity, "%s: %s", vm_status(context), context->error);
    else
        snprintf(buffer, capacity, "%s", vm_status(context));
}

static void write_json_string(FILE *file, const char *text)
{
    const unsigned char *position;
    fputc('"', file);
    for (position = (const unsigned char *)text; *position; ++position) {
        unsigned char c = *position;
        if (c == '"' || c == '\\') { fputc('\\', file); fputc(c, file); }
        else if (c < 32) fprintf(file, "\\u%04x", (unsigned)c);
        else fputc(c, file);
    }
    fputc('"', file);
}

static int write_state(const app_options *options, const vm_context *context,
                       char *error, size_t capacity)
{
    FILE *file;
    SERIAL_SNAPSHOT snapshot;
    int i, failed;
    if (!options->state_file) return 1;
    file = fopen(options->state_file, "w");
    if (!file) return fail(error, capacity, "Could not open state output file");
    serial_get_snapshot(context->serial, &snapshot);
    fputs("{\n  \"status\": ", file);
    write_json_string(file, vm_status(context));
    fputs(",\n  \"error\": ", file);
    write_json_string(file, context->error);
    fprintf(file, ",\n  \"instructions\": %" PRIu64 ",\n  \"halts\": %ld,\n  \"registers\": [",
            context->instructions, (long)context->halts);
    for (i = 0; i < VM_REGS_SIZE; ++i) {
        if (i) fputs(", ", file);
        fprintf(file, "%" PRIu32, REGS[i]);
    }
    fprintf(file, "],\n  \"serial\": {\"rx_dropped\": %" PRIu64
            ", \"rx_received\": %" PRIu64 ", \"tx_transmitted\": %" PRIu64
            ", \"framing_errors\": %" PRIu64 "}\n}\n",
            snapshot.rx_dropped, snapshot.rx_received,
            snapshot.tx_transmitted, snapshot.framing_errors);
    failed = ferror(file);
    if (fclose(file)) failed = 1;
    return !failed || fail(error, capacity, "Could not write state output file");
}

static int exit_code(const vm_context *context)
{
    if (context->result == VM_HALTED) return 0;
    if (context->result == VM_ERROR) return 1;
    return 2;
}

static int run_headless(const app_options *options, char *error, size_t capacity)
{
    SERIAL_SIM *serial = serial_create(options->baud, 0);
    vm_context context;
    FILE *output = stdout;
    uint8_t bytes[4096];
    size_t count;
    int result = 1, write_failed = 0;
    if (!serial) { fail(error, capacity, "Could not create serial transport"); return 1; }
    memset(&context, 0, sizeof(context));
    context.serial = serial;
    context.max_instructions = options->max_instructions;
    context.stop_after_halts = options->halts;
    context.key_events = options->key_events;
    context.key_event_count = options->key_event_count;
    context.typed_keys = options->typed_keys;
    context.typed_key_count = options->typed_key_count;
    if (options->input_size &&
        (!serial_host_send(serial, options->input, options->input_size) ||
         !serial_advance(serial, serial_host_frame_ns(options->baud) * options->input_size))) {
        fail(error, capacity, "Could not queue headless serial input");
        goto cleanup;
    }
    if (!serial_start_worker(serial)) {
        fail(error, capacity, "Could not start UART thread");
        goto cleanup;
    }
    execute(&context);
    if (options->output_file) {
        output = fopen(options->output_file, "wb");
        if (!output) { fail(error, capacity, "Could not open serial output file"); goto cleanup; }
    }
    else _setmode(_fileno(stdout), _O_BINARY);
    while ((count = serial_host_receive(serial, bytes, sizeof(bytes))) != 0)
        if (fwrite(bytes, 1, count, output) != count) { write_failed = 1; break; }
    if (output != stdout) {
        if (fclose(output)) write_failed = 1;
        output = stdout;
    }
    if (write_failed) { fail(error, capacity, "Could not write serial output file"); goto cleanup; }
    if (!write_state(options, &context, error, capacity)) goto cleanup;
    if (context.error[0]) fprintf(stderr, "%s\n", context.error);
    result = exit_code(&context);
cleanup:
    serial_close(serial);
    serial_destroy(serial);
    return result;
}

static int run_gui(const app_options *options, char *error, size_t capacity)
{
    SERIAL_SIM *serial = serial_create(options->baud, 1);
    vm_context context;
    HANDLE thread;
    wchar_t title[512], filename[400] = {0};
    const char *base, *slash;
    int result;
    if (!serial) { fail(error, capacity, "Could not create serial transport"); return 1; }
    memset(&context, 0, sizeof(context));
    context.serial = serial;
    context.max_instructions = options->max_instructions;
    context.stop_after_halts = options->halts;
    base = options->program;
    slash = strrchr(base, '\\');
    if (slash) base = slash + 1;
    slash = strrchr(base, '/');
    if (slash) base = slash + 1;
    MultiByteToWideChar(CP_ACP, 0, base, -1, filename, 400);
    filename[399] = L'\0';
    swprintf(title, sizeof(title) / sizeof(title[0]), L"MPC-328P Serial Monitor - %ls", filename);
    thread = (HANDLE)_beginthreadex(NULL, 0, vm_thread, &context, 0, NULL);
    if (!thread) {
        serial_destroy(serial);
        fail(error, capacity, "Could not start VM thread");
        return 1;
    }
    result = serial_monitor_run(serial, &context.stop_requested, &context.done,
                                status_text, &context, title);
    InterlockedExchange(&context.stop_requested, 1);
    serial_close(serial);
    WaitForSingleObject(thread, INFINITE);
    CloseHandle(thread);
    if (!write_state(options, &context, error, capacity)) result = 1;
    if (!result && !(context.result == VM_STOPPED && !context.error[0])) result = exit_code(&context);
    serial_destroy(serial);
    return result;
}

int run_application(int argc, char **argv)
{
    app_options options;
    char error[512] = "";
    int result = 1, headless = 0, i;
    memset(&options, 0, sizeof(options));
    for (i = 1; i < argc; ++i) if (!strcmp(argv[i], "--headless")) headless = 1;
    if (!parse_options(argc, argv, &options, error, sizeof(error))) goto finish;
    if (options.help) {
        puts("Usage: vm.exe [program.bin] [--baud 115200] [--max-instructions N] [--halts N]\n"
             "       vm.exe program.bin --headless [--input-hex HEX] [--key-events EVENTS]\n"
             "              [--type-file FILE] [--output-file FILE] [--state-file FILE]\n"
             "--halts N: stop after N HALTs (headless default 1, window default 0 = never)\n"
             "--key-events: INSTR:+CODE or INSTR:-CODE, comma separated, CODE in hex\n"
             "              (PS/2 Set 2, 100 added for E0 keys, e.g. 0:+175 holds Up)\n"
             "--type-file: type the file's text on an ABNT2 keyboard as the program reads it;\n"
             "             byte 3 is Ctrl+C");
        result = 0;
        goto finish;
    }
    if (!load_program(options.program, error, sizeof(error))) goto finish;
    result = options.headless ? run_headless(&options, error, sizeof(error)) :
                               run_gui(&options, error, sizeof(error));
finish:
    free(options.input);
    free(options.key_events);
    free(options.typed_keys);
    if (error[0]) {
        fprintf(stderr, "%s\n", error);
        if (!headless) MessageBoxA(NULL, error, "MPC-328P Model", MB_OK | MB_ICONERROR);
    }
    return result;
}

int main(int argc, char **argv)
{
    return run_application(argc, argv);
}
