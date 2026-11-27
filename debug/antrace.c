#include <windows.h>

void (*__xi_a[])(void) = { 0 };
void (*__xi_z[])(void) = { 0 };
void (*__xc_a[])(void) = { 0 };
void (*__xc_z[])(void) = { 0 };
void (*__xt_a[])(void) = { 0 };
void (*__xt_z[])(void) = { 0 };

static HMODULE g_module;

static unsigned int text_length(const char *text) {
    unsigned int length = 0;
    while (text[length] != 0) {
        ++length;
    }
    return length;
}

static void write_text(HANDLE file, const char *text) {
    DWORD written;
    WriteFile(file, text, text_length(text), &written, 0);
}

static void write_hex(HANDLE file, DWORD value) {
    char text[9];
    const char *digits = "0123456789abcdef";
    int index;
    for (index = 7; index >= 0; --index) {
        text[index] = digits[value & 15];
        value >>= 4;
    }
    text[8] = 0;
    write_text(file, text);
}

static void crash_path(char *path, unsigned int capacity) {
    unsigned int length = GetModuleFileNameA(g_module, path, capacity);
    char *separator;
    if (length == 0 || length >= capacity) {
        path[0] = 0;
        return;
    }
    separator = path + length;
    while (separator > path && separator[-1] != '\\' && separator[-1] != '/') {
        --separator;
    }
    *separator = 0;
    if ((unsigned int)(separator - path) + 15 < capacity) {
        lstrcatA(path, "AN-crash.log");
    }
}

static LONG WINAPI trace_exception(EXCEPTION_POINTERS *exception) {
    char path[512];
    HANDLE file;
    CONTEXT *context;
    EXCEPTION_RECORD *record;
    unsigned int index;
    DWORD stack_value;

    crash_path(path, sizeof(path));
    file = CreateFileA(path, GENERIC_WRITE, FILE_SHARE_READ, 0, CREATE_ALWAYS,
                       FILE_ATTRIBUTE_NORMAL, 0);
    if (file == INVALID_HANDLE_VALUE) {
        return EXCEPTION_CONTINUE_SEARCH;
    }
    record = exception->ExceptionRecord;
    context = exception->ContextRecord;
    write_text(file, "Alien Nations crash\nexception=");
    write_hex(file, record->ExceptionCode);
    write_text(file, " address=");
    write_hex(file, (DWORD)(ULONG_PTR)record->ExceptionAddress);
    if (record->NumberParameters >= 2) {
        write_text(file, " access=");
        write_hex(file, record->ExceptionInformation[0]);
        write_text(file, " fault=");
        write_hex(file, record->ExceptionInformation[1]);
    }
    write_text(file, "\nEIP=");
    write_hex(file, context->Eip);
    write_text(file, " ESP=");
    write_hex(file, context->Esp);
    write_text(file, " EBP=");
    write_hex(file, context->Ebp);
    write_text(file, "\nEAX=");
    write_hex(file, context->Eax);
    write_text(file, " EBX=");
    write_hex(file, context->Ebx);
    write_text(file, " ECX=");
    write_hex(file, context->Ecx);
    write_text(file, " EDX=");
    write_hex(file, context->Edx);
    write_text(file, " ESI=");
    write_hex(file, context->Esi);
    write_text(file, " EDI=");
    write_hex(file, context->Edi);
    write_text(file, "\nstack:");
    for (index = 0; index < 16; ++index) {
        if (IsBadReadPtr((const void *)(ULONG_PTR)(context->Esp + index * 4), 4)) {
            break;
        }
        stack_value = *(DWORD *)(ULONG_PTR)(context->Esp + index * 4);
        write_text(file, " ");
        write_hex(file, stack_value);
    }
    /* Further up: values that point into the game's code, most of them
     * return addresses (a call chain to look up in the disassembly). */
    write_text(file, "\ncode on the stack:");
    for (index = 0; index < 512; ++index) {
        if (IsBadReadPtr((const void *)(ULONG_PTR)(context->Esp + index * 4), 4)) {
            break;
        }
        stack_value = *(DWORD *)(ULONG_PTR)(context->Esp + index * 4);
        if (stack_value >= 0x00401000 && stack_value < 0x004b2000) {
            write_text(file, " ");
            write_hex(file, stack_value);
        }
    }
    write_text(file, "\n");
    CloseHandle(file);
    OutputDebugStringA("Alien Nations crash logged to AN-crash.log");
    return EXCEPTION_CONTINUE_SEARCH;
}

BOOL WINAPI DllMain(HINSTANCE instance, DWORD reason, LPVOID reserved) {
    (void)reserved;
    if (reason == DLL_PROCESS_ATTACH) {
        g_module = instance;
        SetUnhandledExceptionFilter(trace_exception);
    }
    return TRUE;
}
