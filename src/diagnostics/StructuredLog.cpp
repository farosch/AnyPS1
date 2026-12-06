#include "StructuredLog.h"

#if defined(ANYPS1_NATIVE_ENTRY)

#include <cstdarg>
#include <cstddef>
#include <cstdint>
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

namespace {
constexpr std::size_t native_max_path = 4096u;
struct NativeLogState {
    char file_path[native_max_path]{};
    char subsystems[2048]{};
    char configuration_error[1024]{};
    int file = -1;
    Anyps1LogLevel minimum = ANYPS1_LOG_WARNING;
    bool json_lines = false;
    bool all_subsystems = true;
    bool stdout_output = false;
    bool stderr_output = true;
    std::uint64_t max_bytes = 16ull * 1024ull * 1024ull;
    std::uint32_t rotate_count = 2u;
    std::uint64_t sequence = 0u;
};
NativeLogState native_log;
unsigned native_log_spinlock = 0u;

int text_equal(const char* left, const char* right)
{
    return left != nullptr && right != nullptr &&
        std::strcmp(left, right) == 0;
}

void copy_error(const char* message)
{
    std::strncpy(
        native_log.configuration_error,
        message,
        sizeof(native_log.configuration_error) - 1u);
    native_log.configuration_error[
        sizeof(native_log.configuration_error) - 1u] = 0;
}

bool create_log_parent(const char* path)
{
    char parent[native_max_path]{};
    std::strncpy(parent, path, sizeof(parent) - 1u);
    char* end = std::strrchr(parent, '/');
    if (end == nullptr) return true;
    if (end == parent) return true;
    *end = 0;
    for (char* cursor = parent + 1; *cursor; ++cursor) {
        if (*cursor != '/') continue;
        *cursor = 0;
        if (mkdir(parent, 0775) != 0 && errno != EEXIST) return false;
        *cursor = '/';
    }
    return mkdir(parent, 0775) == 0 || errno == EEXIST;
}

bool parse_unsigned(const char* value, std::uint64_t& result)
{
    result = 0u;
    if (value == nullptr || value[0] == 0) return false;
    for (const char* cursor = value; *cursor; ++cursor) {
        if (*cursor < '0' || *cursor > '9') return false;
        result = result * 10u + static_cast<unsigned>(*cursor - '0');
    }
    return true;
}

Anyps1LogLevel parse_level(const char* value)
{
    if (text_equal(value, "error")) return ANYPS1_LOG_ERROR;
    if (text_equal(value, "warning") || text_equal(value, "warn")) {
        return ANYPS1_LOG_WARNING;
    }
    if (text_equal(value, "info")) return ANYPS1_LOG_INFO;
    if (text_equal(value, "debug")) return ANYPS1_LOG_DEBUG;
    if (text_equal(value, "trace")) return ANYPS1_LOG_TRACE;
    copy_error("invalid --log-level value");
    return ANYPS1_LOG_WARNING;
}

bool subsystem_enabled(const char* subsystem)
{
    if (native_log.all_subsystems) return true;
    if (subsystem == nullptr) return false;
    const std::size_t length = std::strlen(subsystem);
    const char* cursor = native_log.subsystems;
    while (*cursor) {
        const char* end = cursor;
        while (*end && *end != ',') ++end;
        const std::size_t item_length =
            static_cast<std::size_t>(end - cursor);
        if (item_length == length &&
            std::strncmp(cursor, subsystem, length) == 0) {
            return true;
        }
        cursor = *end ? end + 1 : end;
    }
    return false;
}

const char* level_name(Anyps1LogLevel level)
{
    switch (level) {
    case ANYPS1_LOG_ERROR: return "error";
    case ANYPS1_LOG_WARNING: return "warning";
    case ANYPS1_LOG_INFO: return "info";
    case ANYPS1_LOG_DEBUG: return "debug";
    case ANYPS1_LOG_TRACE: return "trace";
    }
    return "info";
}

void timestamp(char* output, std::size_t capacity)
{
    struct NativeTimespec {
        long long seconds;
        long long nanoseconds;
    } now{};
    long status = 0;
    asm volatile(
        "syscall"
        : "=a"(status)
        : "0"(228), "D"(0), "S"(&now)
        : "rcx", "r11", "memory");
    (void)status;
    const long long seconds = now.seconds;
    long long days = seconds / 86400;
    long long remainder = seconds % 86400;
    if (remainder < 0) {
        remainder += 86400;
        --days;
    }
    days += 719468;
    const long long era =
        (days >= 0 ? days : days - 146096) / 146097;
    const unsigned day_of_era =
        static_cast<unsigned>(days - era * 146097);
    const unsigned year_of_era =
        (day_of_era - day_of_era / 1460 +
         day_of_era / 36524 - day_of_era / 146096) /
        365;
    long long year =
        static_cast<long long>(year_of_era) + era * 400;
    const unsigned day_of_year =
        day_of_era -
        (365 * year_of_era + year_of_era / 4 - year_of_era / 100);
    const unsigned march_prime =
        (5 * day_of_year + 2) / 153;
    const unsigned day =
        day_of_year -
        (153 * march_prime + 2) / 5 + 1;
    const unsigned month =
        march_prime + (march_prime < 10 ? 3 : -9);
    year += month <= 2;
    char buffer[32];
    std::size_t position = 0;
    const auto append_unsigned = [&](unsigned value, unsigned width) {
        char digits[16];
        unsigned count = 0;
        do {
            digits[count++] = static_cast<char>('0' + value % 10u);
            value /= 10u;
        } while (value != 0u);
        const unsigned digit_count = count;
        for (unsigned padding =
                 digit_count < width ? width - digit_count : 0u;
             padding != 0u && position + 1u < sizeof(buffer);
             --padding) {
            buffer[position++] = '0';
        }
        while (count && position + 1u < sizeof(buffer)) {
            buffer[position++] = digits[--count];
        }
    };
    append_unsigned(static_cast<unsigned>(year), 4);
    buffer[position++] = '-';
    append_unsigned(month, 2);
    buffer[position++] = '-';
    append_unsigned(day, 2);
    buffer[position++] = 'T';
    append_unsigned(static_cast<unsigned>(remainder / 3600), 2);
    buffer[position++] = ':';
    append_unsigned(
        static_cast<unsigned>((remainder % 3600) / 60), 2);
    buffer[position++] = ':';
    append_unsigned(static_cast<unsigned>(remainder % 60), 2);
    buffer[position++] = '.';
    append_unsigned(
        static_cast<unsigned>(now.nanoseconds / 1000000),
        3);
    buffer[position++] = 'Z';
    buffer[position] = 0;
    std::strncpy(output, buffer, capacity - 1u);
    output[capacity - 1u] = 0;
}

std::size_t append_json(
    char* output,
    std::size_t capacity,
    std::size_t position,
    const char* value)
{
    if (value == nullptr) return position;
    while (*value && position + 2u < capacity) {
        const unsigned char character =
            static_cast<unsigned char>(*value++);
        if (character == '"' || character == '\\') {
            output[position++] = '\\';
        }
        if (character == '\n') {
            output[position++] = '\\';
            if (position + 1u < capacity) output[position++] = 'n';
        } else if (character == '\r') {
            output[position++] = '\\';
            if (position + 1u < capacity) output[position++] = 'r';
        } else if (character == '\t') {
            output[position++] = '\\';
            if (position + 1u < capacity) output[position++] = 't';
        } else {
            output[position++] = static_cast<char>(character);
        }
    }
    return position;
}

void append_text(
    char* output,
    std::size_t capacity,
    std::size_t& position,
    const char* value)
{
    if (value == nullptr) return;
    while (*value && position + 1u < capacity) {
        output[position++] = *value++;
    }
}

void append_number(
    char* output,
    std::size_t capacity,
    std::size_t& position,
    std::uint64_t value)
{
    char digits[32];
    std::size_t count = 0u;
    do {
        digits[count++] = static_cast<char>('0' + value % 10u);
        value /= 10u;
    } while (value != 0u);
    while (count && position + 1u < capacity) {
        output[position++] = digits[--count];
    }
}

void rotate_file()
{
    if (native_log.file < 0 || native_log.max_bytes == 0u) return;
    struct stat information{};
    if (fstat(native_log.file, &information) != 0 ||
        static_cast<std::uint64_t>(information.st_size) <
            native_log.max_bytes) {
        return;
    }
    close(native_log.file);
    native_log.file = -1;
    for (std::uint32_t index = native_log.rotate_count;
         index > 0u;
         --index) {
        char source[native_max_path + 32]{};
        char destination[native_max_path + 32]{};
        if (index == 1u) {
            std::snprintf(source, sizeof(source), "%s", native_log.file_path);
        } else {
            std::snprintf(
                source,
                sizeof(source),
                "%s.%u",
                native_log.file_path,
                index - 1u);
        }
        std::snprintf(
            destination,
            sizeof(destination),
            "%s.%u",
            native_log.file_path,
            index);
        rename(source, destination);
    }
    native_log.file = open(
        native_log.file_path,
        O_WRONLY | O_CREAT | O_TRUNC,
        0664);
}
}

extern "C" int anyps1_log_configure(int argc, char** argv)
{
    native_log.configuration_error[0] = 0;
    for (int index = 1; index < argc; ++index) {
        const char* argument = argv[index];
        if (text_equal(argument, "--log-file") ||
            text_equal(argument, "--log-level") ||
            text_equal(argument, "--log-subsystems") ||
            text_equal(argument, "--log-format") ||
            text_equal(argument, "--log-max-size") ||
            text_equal(argument, "--log-rotate-count")) {
            if (index + 1 >= argc) {
                copy_error("logging option requires a value");
                return 0;
            }
            const char* value = argv[++index];
            if (text_equal(argument, "--log-file")) {
                std::strncpy(
                    native_log.file_path,
                    value,
                    sizeof(native_log.file_path) - 1u);
            } else if (text_equal(argument, "--log-level")) {
                native_log.minimum = parse_level(value);
                if (native_log.configuration_error[0]) return 0;
            } else if (text_equal(argument, "--log-subsystems")) {
                native_log.all_subsystems = text_equal(value, "all");
                std::strncpy(
                    native_log.subsystems,
                    value,
                    sizeof(native_log.subsystems) - 1u);
            } else if (text_equal(argument, "--log-format")) {
                if (!text_equal(value, "text") &&
                    !text_equal(value, "jsonl")) {
                    copy_error("--log-format must be text or jsonl");
                    return 0;
                }
                native_log.json_lines = text_equal(value, "jsonl");
            } else if (text_equal(argument, "--log-max-size")) {
                if (!parse_unsigned(value, native_log.max_bytes)) {
                    copy_error("invalid --log-max-size value");
                    return 0;
                }
            } else if (text_equal(argument, "--log-rotate-count")) {
                std::uint64_t count = 0u;
                if (!parse_unsigned(value, count)) {
                    copy_error("invalid --log-rotate-count value");
                    return 0;
                }
                native_log.rotate_count =
                    static_cast<std::uint32_t>(count);
            }
        } else if (text_equal(argument, "--log-stdout")) {
            native_log.stdout_output = true;
            native_log.stderr_output = false;
        } else if (text_equal(argument, "--log-stderr")) {
            native_log.stdout_output = false;
            native_log.stderr_output = true;
        } else if (text_equal(argument, "--log-no-terminal")) {
            native_log.stdout_output = false;
            native_log.stderr_output = false;
        } else if (text_equal(argument, "--log-flush")) {
        }
    }
    if (native_log.file_path[0]) {
        if (!create_log_parent(native_log.file_path)) {
            copy_error("cannot create log directory");
            return 0;
        }
        native_log.file = open(
            native_log.file_path,
            O_WRONLY | O_CREAT | O_TRUNC,
            0664);
        if (native_log.file < 0) {
            copy_error("cannot open log file");
            return 0;
        }
    }
    return 1;
}

extern "C" int anyps1_log_consume_argument(int, char** argv, int index)
{
    const char* argument = argv[index];
    if (text_equal(argument, "--log-file") ||
        text_equal(argument, "--log-level") ||
        text_equal(argument, "--log-subsystems") ||
        text_equal(argument, "--log-format") ||
        text_equal(argument, "--log-max-size") ||
        text_equal(argument, "--log-rotate-count")) return 2;
    if (text_equal(argument, "--log-stdout") ||
        text_equal(argument, "--log-stderr") ||
        text_equal(argument, "--log-no-terminal") ||
        text_equal(argument, "--log-flush")) return 1;
    return 0;
}

extern "C" int anyps1_log_enabled(
    const char* subsystem,
    Anyps1LogLevel level)
{
    return level <= native_log.minimum &&
        subsystem_enabled(subsystem) ? 1 : 0;
}

extern "C" void anyps1_log_record(
    const char* subsystem,
    Anyps1LogLevel level,
    const char* event,
    const char* message,
    const char* fields)
{
    if (!anyps1_log_enabled(subsystem, level)) return;
    while (__sync_lock_test_and_set(&native_log_spinlock, 1u) != 0u) {
    }
    char time_text[64];
    timestamp(time_text, sizeof(time_text));
    const std::uint64_t sequence = ++native_log.sequence;
    char output[8192];
    std::size_t position = 0u;
    if (native_log.json_lines) {
        append_text(
            output, sizeof(output), position, "{\"timestamp\":\"");
        append_text(output, sizeof(output), position, time_text);
        append_text(
            output, sizeof(output), position, "\",\"sequence\":");
        append_number(output, sizeof(output), position, sequence);
        append_text(
            output, sizeof(output), position, ",\"subsystem\":\"");
        position = append_json(
            output, sizeof(output), position, subsystem);
        append_text(output, sizeof(output), position, "\",\"level\":\"");
        position = append_json(
            output, sizeof(output), position, level_name(level));
        append_text(output, sizeof(output), position, "\",\"event\":\"");
        position = append_json(output, sizeof(output), position, event);
        append_text(output, sizeof(output), position, "\",\"message\":\"");
        position = append_json(output, sizeof(output), position, message);
        append_text(output, sizeof(output), position, "\"");
        if (fields != nullptr && fields[0]) {
            append_text(output, sizeof(output), position, ",\"fields\":");
            append_text(output, sizeof(output), position, fields);
        }
        append_text(output, sizeof(output), position, "}\n");
    } else {
        append_text(output, sizeof(output), position, "[");
        append_text(output, sizeof(output), position, time_text);
        append_text(output, sizeof(output), position, "][");
        append_text(
            output, sizeof(output), position,
            subsystem == nullptr ? "unknown" : subsystem);
        append_text(output, sizeof(output), position, "][");
        append_text(output, sizeof(output), position, level_name(level));
        append_text(output, sizeof(output), position, "][sequence=");
        append_number(output, sizeof(output), position, sequence);
        append_text(output, sizeof(output), position, "][event=");
        append_text(
            output, sizeof(output), position,
            event == nullptr ? "message" : event);
        append_text(output, sizeof(output), position, "]");
        if (fields != nullptr && fields[0]) {
            append_text(output, sizeof(output), position, "[");
            append_text(output, sizeof(output), position, fields);
            append_text(output, sizeof(output), position, "]");
        }
        append_text(output, sizeof(output), position, " ");
        append_text(
            output,
            sizeof(output),
            position,
            message == nullptr ? "" : message);
        append_text(output, sizeof(output), position, "\n");
    }
    if (native_log.stdout_output) write(1, output, position);
    if (native_log.stderr_output) write(2, output, position);
    if (native_log.file >= 0) {
        rotate_file();
        if (native_log.file >= 0) write(native_log.file, output, position);
    }
    __sync_lock_release(&native_log_spinlock);
}

extern "C" void anyps1_log_subprocess(
    const char*,
    const char*,
    int,
    const char*,
    const char*)
{
}

extern "C" void anyps1_log_printf(
    const char* subsystem,
    Anyps1LogLevel level,
    const char* event,
    const char* format,
    ...)
{
    if (!anyps1_log_enabled(subsystem, level)) return;
    char message[4096];
    va_list arguments;
    va_start(arguments, format);
    std::vsnprintf(message, sizeof(message), format, arguments);
    va_end(arguments);
    anyps1_log_record(subsystem, level, event, message, nullptr);
}

extern "C" void anyps1_log_shutdown(void)
{
    if (native_log.file >= 0) close(native_log.file);
    native_log.file = -1;
}

extern "C" void anyps1_log_embedded_report(
    const char* text,
    std::size_t length)
{
    char report[8192];
    if (length >= sizeof(report)) length = sizeof(report) - 1u;
    std::memcpy(report, text, length);
    report[length] = 0;
    anyps1_log_record(
        "native", ANYPS1_LOG_INFO, "startup_report", report, nullptr);
}

extern "C" void anyps1_log_configuration_failed(void)
{
    anyps1_log_record(
        "cli",
        ANYPS1_LOG_ERROR,
        "invalid_logging_configuration",
        native_log.configuration_error,
        nullptr);
}

extern "C" const char* anyps1_log_usage(void)
{
    return
        "  --log-file <path>\n"
        "  --log-level error|warning|info|debug|trace\n"
        "  --log-subsystems <list>\n"
        "  --log-format text|jsonl\n"
        "  --log-max-size <bytes>\n"
        "  --log-rotate-count <count>\n"
        "  --log-stdout|--log-stderr|--log-no-terminal\n"
        "  --log-flush\n";
}

extern "C" int anyps1_log_configuration_error(
    char* buffer,
    std::size_t capacity)
{
    if (buffer == nullptr || capacity == 0u) return 0;
    std::strncpy(
        buffer,
        native_log.configuration_error,
        capacity - 1u);
    buffer[capacity - 1u] = 0;
    return static_cast<int>(
        std::strlen(native_log.configuration_error));
}

#elif defined(_WIN32)

struct SYSTEMTIME {
    unsigned short wYear;
    unsigned short wMonth;
    unsigned short wDayOfWeek;
    unsigned short wDay;
    unsigned short wHour;
    unsigned short wMinute;
    unsigned short wSecond;
    unsigned short wMilliseconds;
};
struct TIME_ZONE_INFORMATION {
    long Bias;
    char padding[164];
};
union LARGE_INTEGER {
    struct {
        unsigned long LowPart;
        long HighPart;
    };
    long long QuadPart;
};

extern "C" __declspec(dllimport) void* __stdcall GetStdHandle(unsigned long);
extern "C" __declspec(dllimport) int __stdcall WriteFile(
    void*, const void*, unsigned long, unsigned long*, void*);
extern "C" __declspec(dllimport) void* __stdcall CreateFileA(
    const char*, unsigned long, unsigned long, void*, unsigned long,
    unsigned long, void*);
extern "C" __declspec(dllimport) int __stdcall CloseHandle(void*);
extern "C" __declspec(dllimport) unsigned long __stdcall GetLastError();
extern "C" __declspec(dllimport) int __stdcall MoveFileExA(
    const char*, const char*, unsigned long);
extern "C" __declspec(dllimport) int __stdcall CreateDirectoryA(
    const char*, void*);
extern "C" __declspec(dllimport) void __stdcall GetLocalTime(SYSTEMTIME*);
extern "C" __declspec(dllimport) unsigned long __stdcall
GetTimeZoneInformation(TIME_ZONE_INFORMATION*);
extern "C" __declspec(dllimport) int __stdcall FlushFileBuffers(void*);
extern "C" __declspec(dllimport) int __stdcall GetFileSizeEx(
    void*, LARGE_INTEGER*);
extern "C" __declspec(dllimport) int __stdcall lstrcmpiA(
    const char*, const char*);
extern "C" __declspec(dllimport) char* __stdcall lstrcpyA(
    char*, const char*);
extern "C" __declspec(dllimport) int __stdcall lstrcpynA(
    char*, const char*, int);
extern "C" __declspec(dllimport) int __stdcall lstrlenA(const char*);
extern "C" __declspec(dllimport) long __stdcall InterlockedExchange(
    volatile long*, long);

constexpr unsigned MAX_PATH = 260u;
void* const INVALID_HANDLE_VALUE =
    reinterpret_cast<void*>(static_cast<unsigned long long>(-1));
constexpr unsigned long GENERIC_WRITE = 0x40000000u;
constexpr unsigned long FILE_SHARE_READ = 1u;
constexpr unsigned long CREATE_ALWAYS = 2u;
constexpr unsigned long FILE_ATTRIBUTE_NORMAL = 0x80u;
constexpr unsigned long MOVEFILE_REPLACE_EXISTING = 1u;
constexpr unsigned long STD_OUTPUT_HANDLE = 0xfffffff5u;
constexpr unsigned long STD_ERROR_HANDLE = 0xfffffff4u;

namespace {
struct WindowsLogState {
    char file_path[MAX_PATH]{};
    char subsystems[512]{};
    void* file = INVALID_HANDLE_VALUE;
    bool all_subsystems = true;
    bool json_lines = false;
    bool stdout_output = false;
    bool stderr_output = true;
    bool flush = true;
    Anyps1LogLevel minimum = ANYPS1_LOG_WARNING;
    unsigned long long sequence = 0;
    unsigned long long max_bytes = 16ull * 1024ull * 1024ull;
    unsigned rotate_count = 2;
    char configuration_error[512]{};
};

WindowsLogState windows_log;
volatile long windows_log_spinlock = 0;

bool equal(const char* left, const char* right)
{
    return lstrcmpiA(left, right) == 0;
}

bool parse_unsigned(const char* text, unsigned long long& value)
{
    value = 0u;
    if (text == nullptr || text[0] == 0) return false;
    for (const char* current = text; *current; ++current) {
        if (*current < '0' || *current > '9') return false;
        value = value * 10u + static_cast<unsigned>(*current - '0');
    }
    return true;
}

bool create_log_parent(const char* path)
{
    char parent[MAX_PATH]{};
    lstrcpynA(parent, path, sizeof(parent));
    char* end = parent;
    while (*end) ++end;
    while (end != parent && *end != '\\' && *end != '/') --end;
    if (end == parent) return true;
    *end = 0;
    for (char* cursor = parent; *cursor; ++cursor) {
        if (*cursor != '\\' && *cursor != '/') continue;
        if (cursor != parent && cursor[-1] == ':') continue;
        *cursor = 0;
        if (parent[0] && !CreateDirectoryA(parent, nullptr)) {
            if (GetLastError() != 183u) {
                *cursor = '\\';
                return false;
            }
        }
        *cursor = '\\';
    }
    if (!CreateDirectoryA(parent, nullptr) && GetLastError() != 183u) {
        return false;
    }
    return true;
}

Anyps1LogLevel parse_level(const char* value)
{
    if (equal(value, "error")) return ANYPS1_LOG_ERROR;
    if (equal(value, "warning") || equal(value, "warn")) return ANYPS1_LOG_WARNING;
    if (equal(value, "info")) return ANYPS1_LOG_INFO;
    if (equal(value, "debug")) return ANYPS1_LOG_DEBUG;
    if (equal(value, "trace")) return ANYPS1_LOG_TRACE;
    lstrcpyA(windows_log.configuration_error, "invalid --log-level value");
    return ANYPS1_LOG_WARNING;
}

void append(
    char* output,
    unsigned capacity,
    unsigned& position,
    const char* text)
{
    while (text != nullptr && *text && position + 1u < capacity) {
        output[position++] = *text++;
    }
}

void append_number(
    char* output,
    unsigned capacity,
    unsigned& position,
    unsigned long long value)
{
    char digits[32];
    unsigned count = 0;
    do {
        digits[count++] = static_cast<char>('0' + value % 10u);
        value /= 10u;
    } while (value != 0u);
    while (count && position + 1u < capacity) {
        output[position++] = digits[--count];
    }
}

void append_json(
    char* output,
    unsigned capacity,
    unsigned& position,
    const char* value)
{
    if (value == nullptr) return;
    while (*value && position + 2u < capacity) {
        const char character = *value++;
        if (character == '"' || character == '\\') {
            output[position++] = '\\';
        }
        if (character == '\n') {
            output[position++] = '\\';
            output[position++] = 'n';
        } else if (character == '\r') {
            output[position++] = '\\';
            output[position++] = 'r';
        } else {
            output[position++] = character;
        }
    }
}

bool subsystem_enabled(const char* subsystem)
{
    if (windows_log.all_subsystems) return true;
    const char* current = windows_log.subsystems;
    while (*current) {
        const char* end = current;
        while (*end && *end != ',') ++end;
        unsigned length = static_cast<unsigned>(end - current);
        unsigned name_length = 0;
        while (subsystem[name_length]) ++name_length;
        bool match = length == name_length;
        for (unsigned index = 0; match && index < length; ++index) {
            const char left = static_cast<char>(current[index]);
            const char right = static_cast<char>(subsystem[index]);
            match = left == right ||
                (left >= 'A' && left <= 'Z'
                     ? static_cast<char>(left + ('a' - 'A'))
                     : left) ==
                (right >= 'A' && right <= 'Z'
                     ? static_cast<char>(right + ('a' - 'A'))
                     : right);
        }
        if (match) return true;
        current = *end ? end + 1 : end;
    }
    return false;
}

const char* level_name(Anyps1LogLevel level)
{
    switch (level) {
    case ANYPS1_LOG_ERROR: return "error";
    case ANYPS1_LOG_WARNING: return "warning";
    case ANYPS1_LOG_INFO: return "info";
    case ANYPS1_LOG_DEBUG: return "debug";
    case ANYPS1_LOG_TRACE: return "trace";
    }
    return "info";
}

void append_timestamp(
    char* output,
    unsigned capacity,
    unsigned& position)
{
    SYSTEMTIME local{};
    GetLocalTime(&local);
    TIME_ZONE_INFORMATION zone{};
    GetTimeZoneInformation(&zone);
    auto append_two = [&](unsigned value) {
        if (value < 10u && position + 2u < capacity) output[position++] = '0';
        append_number(output, capacity, position, value);
    };
    append_number(output, capacity, position, local.wYear);
    append(output, capacity, position, "-");
    append_two(local.wMonth);
    append(output, capacity, position, "-");
    append_two(local.wDay);
    append(output, capacity, position, "T");
    append_two(local.wHour);
    append(output, capacity, position, ":");
    append_two(local.wMinute);
    append(output, capacity, position, ":");
    append_two(local.wSecond);
    append(output, capacity, position, ".");
    append_number(output, capacity, position, local.wMilliseconds / 100u);
    append_number(output, capacity, position, (local.wMilliseconds / 10u) % 10u);
    append_number(output, capacity, position, local.wMilliseconds % 10u);
    output[position++] = zone.Bias <= 0 ? '+' : '-';
    unsigned offset = zone.Bias <= 0
        ? static_cast<unsigned>(-zone.Bias)
        : static_cast<unsigned>(zone.Bias);
    append_two(offset / 60u);
    append(output, capacity, position, ":");
    append_two(offset % 60u);
}

void rotate_file()
{
    if (windows_log.file == INVALID_HANDLE_VALUE ||
        windows_log.max_bytes == 0u) {
        return;
    }
    LARGE_INTEGER size{};
    if (!GetFileSizeEx(windows_log.file, &size) ||
        static_cast<unsigned long long>(size.QuadPart) <
            windows_log.max_bytes) {
        return;
    }
    CloseHandle(windows_log.file);
    windows_log.file = INVALID_HANDLE_VALUE;
    for (unsigned index = windows_log.rotate_count; index > 0u; --index) {
        char source[MAX_PATH + 16];
        char destination[MAX_PATH + 16];
        source[0] = destination[0] = 0;
        lstrcpynA(source, windows_log.file_path, sizeof(source));
        if (index > 1u) {
            unsigned position = lstrlenA(source);
            source[position++] = '.';
            append_number(
                source,
                sizeof(source),
                position,
                index - 1u);
            source[position] = 0;
        }
        lstrcpynA(
            destination,
            windows_log.file_path,
            sizeof(destination));
        unsigned position = lstrlenA(destination);
        destination[position++] = '.';
        append_number(
            destination,
            sizeof(destination),
            position,
            index);
        destination[position] = 0;
        MoveFileExA(source, destination, MOVEFILE_REPLACE_EXISTING);
    }
    windows_log.file = CreateFileA(
        windows_log.file_path,
        GENERIC_WRITE,
        FILE_SHARE_READ,
        nullptr,
        CREATE_ALWAYS,
        FILE_ATTRIBUTE_NORMAL,
        nullptr);
}
}

extern "C" int anyps1_log_configure(int argc, char** argv)
{
    windows_log.configuration_error[0] = 0;
    for (int index = 1; index < argc; ++index) {
        const char* argument = argv[index];
        if (equal(argument, "--log-file") ||
            equal(argument, "--log-level") ||
            equal(argument, "--log-subsystems") ||
            equal(argument, "--log-format") ||
            equal(argument, "--log-max-size") ||
            equal(argument, "--log-rotate-count")) {
            if (index + 1 >= argc) {
                lstrcpyA(
                    windows_log.configuration_error,
                    "logging option requires a value");
                return 0;
            }
            const char* value = argv[++index];
            if (equal(argument, "--log-file")) {
                lstrcpynA(
                    windows_log.file_path,
                    value,
                    sizeof(windows_log.file_path));
            } else if (equal(argument, "--log-level")) {
                windows_log.minimum = parse_level(value);
                if (windows_log.configuration_error[0]) return 0;
            } else if (equal(argument, "--log-subsystems")) {
                windows_log.all_subsystems = equal(value, "all");
                lstrcpynA(
                    windows_log.subsystems,
                    value,
                    sizeof(windows_log.subsystems));
            } else if (equal(argument, "--log-format")) {
                if (!equal(value, "text") && !equal(value, "jsonl")) {
                    lstrcpyA(
                        windows_log.configuration_error,
                        "--log-format must be text or jsonl");
                    return 0;
                }
                windows_log.json_lines = equal(value, "jsonl");
            } else if (equal(argument, "--log-max-size")) {
                if (!parse_unsigned(value, windows_log.max_bytes)) {
                    lstrcpyA(
                        windows_log.configuration_error,
                        "invalid --log-max-size value");
                    return 0;
                }
            } else if (equal(argument, "--log-rotate-count")) {
                unsigned long long rotate_count = 0;
                if (!parse_unsigned(value, rotate_count)) {
                    lstrcpyA(
                        windows_log.configuration_error,
                        "invalid --log-rotate-count value");
                    return 0;
                }
                windows_log.rotate_count =
                    static_cast<unsigned>(rotate_count);
            }
        } else if (equal(argument, "--log-stdout")) {
            windows_log.stdout_output = true;
            windows_log.stderr_output = false;
        } else if (equal(argument, "--log-stderr")) {
            windows_log.stdout_output = false;
            windows_log.stderr_output = true;
        } else if (equal(argument, "--log-no-terminal")) {
            windows_log.stdout_output = false;
            windows_log.stderr_output = false;
        } else if (equal(argument, "--log-flush")) {
            windows_log.flush = true;
        }
    }
    if (windows_log.file_path[0]) {
        if (!create_log_parent(windows_log.file_path)) {
            lstrcpyA(
                windows_log.configuration_error,
                "cannot create log directory");
            return 0;
        }
        windows_log.file = CreateFileA(
            windows_log.file_path,
            GENERIC_WRITE,
            FILE_SHARE_READ,
            nullptr,
            CREATE_ALWAYS,
            FILE_ATTRIBUTE_NORMAL,
            nullptr);
        if (windows_log.file == INVALID_HANDLE_VALUE) {
            lstrcpyA(
                windows_log.configuration_error,
                "cannot open log file");
            return 0;
        }
    }
    return 1;
}

extern "C" int anyps1_log_consume_argument(int, char** argv, int index)
{
    const char* argument = argv[index];
    if (equal(argument, "--log-file") ||
        equal(argument, "--log-level") ||
        equal(argument, "--log-subsystems") ||
        equal(argument, "--log-format") ||
        equal(argument, "--log-max-size") ||
        equal(argument, "--log-rotate-count")) return 2;
    if (equal(argument, "--log-stdout") ||
        equal(argument, "--log-stderr") ||
        equal(argument, "--log-no-terminal") ||
        equal(argument, "--log-flush")) return 1;
    return 0;
}

extern "C" int anyps1_log_enabled(
    const char* subsystem,
    Anyps1LogLevel level)
{
    return level <= windows_log.minimum &&
        subsystem_enabled(subsystem) ? 1 : 0;
}

extern "C" void anyps1_log_record(
    const char* subsystem,
    Anyps1LogLevel level,
    const char* event,
    const char* message,
    const char* fields)
{
    if (!anyps1_log_enabled(subsystem, level)) return;
    while (InterlockedExchange(&windows_log_spinlock, 1) != 0) {
    }
    char output[2048];
    unsigned position = 0;
    const unsigned long long sequence = ++windows_log.sequence;
    if (windows_log.json_lines) {
        append(output, sizeof(output), position,
               "{\"timestamp\":\"");
        append_timestamp(output, sizeof(output), position);
        append(output, sizeof(output), position,
               "\",\"sequence\":");
        append_number(output, sizeof(output), position, sequence);
        append(output, sizeof(output), position,
               ",\"subsystem\":\"");
        append_json(output, sizeof(output), position, subsystem);
        append(output, sizeof(output), position,
               "\",\"level\":\"");
        append_json(output, sizeof(output), position, level_name(level));
        append(output, sizeof(output), position,
               "\",\"event\":\"");
        append_json(output, sizeof(output), position, event);
        append(output, sizeof(output), position,
               "\",\"message\":\"");
        append_json(output, sizeof(output), position, message);
        append(output, sizeof(output), position, "\"");
        if (fields && fields[0]) {
            append(output, sizeof(output), position, ",\"fields\":");
            append(output, sizeof(output), position, fields);
        }
        append(output, sizeof(output), position, "}\n");
    } else {
        append(output, sizeof(output), position, "[");
        append_timestamp(output, sizeof(output), position);
        append(output, sizeof(output), position, "][");
        append(output, sizeof(output), position, subsystem);
        append(output, sizeof(output), position, "][");
        append(output, sizeof(output), position, level_name(level));
        append(output, sizeof(output), position, "][sequence=");
        append_number(output, sizeof(output), position, sequence);
        append(output, sizeof(output), position, "][event=");
        append(output, sizeof(output), position, event);
        append(output, sizeof(output), position, "]");
        if (fields && fields[0]) {
            append(output, sizeof(output), position, "[");
            append(output, sizeof(output), position, fields);
            append(output, sizeof(output), position, "]");
        }
        append(output, sizeof(output), position, " ");
        append(output, sizeof(output), position, message);
        append(output, sizeof(output), position, "\n");
    }
    unsigned long written = 0;
    if (windows_log.stdout_output) {
        WriteFile(
            GetStdHandle(STD_OUTPUT_HANDLE),
            output,
            position,
            &written,
            nullptr);
    }
    if (windows_log.stderr_output) {
        WriteFile(
            GetStdHandle(STD_ERROR_HANDLE),
            output,
            position,
            &written,
            nullptr);
    }
    if (windows_log.file != INVALID_HANDLE_VALUE) {
        rotate_file();
        WriteFile(
            windows_log.file,
            output,
            position,
            &written,
            nullptr);
        if (windows_log.flush) FlushFileBuffers(windows_log.file);
    }
    InterlockedExchange(&windows_log_spinlock, 0);
}

extern "C" void anyps1_log_subprocess(
    const char*,
    const char*,
    int,
    const char*,
    const char*)
{
}

extern "C" void anyps1_log_printf(
    const char* subsystem,
    Anyps1LogLevel level,
    const char* event,
    const char* format,
    ...)
{
    if (!anyps1_log_enabled(subsystem, level)) return;
    anyps1_log_record(
        subsystem, level, event, format, nullptr);
}

extern "C" void anyps1_log_shutdown(void)
{
    if (windows_log.file != INVALID_HANDLE_VALUE) {
        CloseHandle(windows_log.file);
        windows_log.file = INVALID_HANDLE_VALUE;
    }
}

extern "C" void anyps1_log_embedded_report(
    const char* text,
    size_t length)
{
    char output[2048];
    if (length >= sizeof(output)) length = sizeof(output) - 1u;
    for (size_t index = 0; index < length; ++index) {
        output[index] = text[index];
    }
    output[length] = 0;
    anyps1_log_record(
        "native", ANYPS1_LOG_INFO, "startup_report", output, nullptr);
}

extern "C" void anyps1_log_configuration_failed(void)
{
    anyps1_log_record(
        "cli",
        ANYPS1_LOG_ERROR,
        "invalid_logging_configuration",
        windows_log.configuration_error,
        nullptr);
}

extern "C" const char* anyps1_log_usage(void)
{
    return
        "  --log-file <path>\n"
        "  --log-level error|warning|info|debug|trace\n"
        "  --log-subsystems <list>\n"
        "  --log-format text|jsonl\n"
        "  --log-max-size <bytes>\n"
        "  --log-rotate-count <count>\n"
        "  --log-stdout|--log-stderr|--log-no-terminal\n"
        "  --log-flush\n";
}

extern "C" int anyps1_log_configuration_error(
    char* buffer,
    size_t capacity)
{
    if (buffer == nullptr || capacity == 0u) return 0;
    lstrcpynA(buffer, windows_log.configuration_error, capacity);
    return lstrlenA(windows_log.configuration_error);
}

#else

#include <algorithm>
#include <cerrno>
#include <chrono>
#include <cctype>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iomanip>
#include <pthread.h>
#include <sstream>
#include <string>
#include <vector>

#include <filesystem>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

namespace {

struct LogState {
    Anyps1LogLevel minimum_level = ANYPS1_LOG_WARNING;
    bool json_lines = false;
    bool configured = false;
    bool terminal_stdout = false;
    bool terminal_stderr = true;
    bool flush = false;
    bool all_subsystems = true;
    char subsystems[2048]{};
    char file_path[4096]{};
    std::uint64_t max_file_bytes = 16ull * 1024ull * 1024ull;
    std::uint32_t rotate_count = 2u;
    std::uint64_t file_bytes = 0u;
    int file = -1;
    pthread_mutex_t mutex = PTHREAD_MUTEX_INITIALIZER;
    std::uint64_t sequence = 0u;
    char configuration_error[1024]{};
};

LogState state{};

LogState& log_state() { return state; }

std::string lower(std::string value)
{
    std::transform(
        value.begin(),
        value.end(),
        value.begin(),
        [](unsigned char character) {
            return static_cast<char>(std::tolower(character));
        });
    return value;
}

const char* level_name(Anyps1LogLevel level)
{
    switch (level) {
    case ANYPS1_LOG_ERROR: return "error";
    case ANYPS1_LOG_WARNING: return "warning";
    case ANYPS1_LOG_INFO: return "info";
    case ANYPS1_LOG_DEBUG: return "debug";
    case ANYPS1_LOG_TRACE: return "trace";
    }
    return "info";
}

Anyps1LogLevel parse_level(
    const char* text,
    std::string& error)
{
    const std::string normalized = lower(text == nullptr ? "" : text);
    if (normalized == "error") return ANYPS1_LOG_ERROR;
    if (normalized == "warning" || normalized == "warn") {
        return ANYPS1_LOG_WARNING;
    }
    if (normalized == "info") return ANYPS1_LOG_INFO;
    if (normalized == "debug") return ANYPS1_LOG_DEBUG;
    if (normalized == "trace") return ANYPS1_LOG_TRACE;
    error = "invalid --log-level value";
    return ANYPS1_LOG_WARNING;
}

std::string iso_timestamp()
{
    const auto now = std::chrono::system_clock::now();
    const auto milliseconds =
        std::chrono::duration_cast<std::chrono::milliseconds>(
            now.time_since_epoch()) % 1000;
    const std::time_t seconds =
        std::chrono::system_clock::to_time_t(now);
    std::tm local{};
#ifdef _WIN32
    localtime_s(&local, &seconds);
#else
    localtime_r(&seconds, &local);
#endif
    std::ostringstream output;
    output << std::put_time(&local, "%Y-%m-%dT%H:%M:%S")
           << '.' << std::setw(3) << std::setfill('0')
           << milliseconds.count();
    const long offset_seconds =
#ifdef _WIN32
        -_timezone
#else
        -timezone
#endif
        + (local.tm_isdst > 0 ? 3600 : 0);
    const long absolute = offset_seconds < 0
        ? -offset_seconds
        : offset_seconds;
    output << (offset_seconds >= 0 ? '+' : '-')
           << std::setw(2) << std::setfill('0')
           << (absolute / 3600)
           << ':'
           << std::setw(2) << std::setfill('0')
           << ((absolute % 3600) / 60);
    return output.str();
}

std::string json_string(const char* value)
{
    std::ostringstream output;
    output << '"';
    if (value != nullptr) {
        for (const unsigned char character : std::string(value)) {
            switch (character) {
            case '"': output << "\\\""; break;
            case '\\': output << "\\\\"; break;
            case '\b': output << "\\b"; break;
            case '\f': output << "\\f"; break;
            case '\n': output << "\\n"; break;
            case '\r': output << "\\r"; break;
            case '\t': output << "\\t"; break;
            default:
                if (character < 0x20u) {
                    output << "\\u" << std::hex << std::setw(4)
                           << std::setfill('0')
                           << static_cast<unsigned>(character) << std::dec;
                } else {
                    output << static_cast<char>(character);
                }
            }
        }
    }
    output << '"';
    return output.str();
}

bool should_emit(
    const LogState& state,
    const char* subsystem,
    Anyps1LogLevel level)
{
    if (level > state.minimum_level) return false;
    if (state.all_subsystems) return true;
    if (subsystem == nullptr) return false;
    const std::string requested = lower(subsystem);
    const std::string configured(state.subsystems);
    std::size_t start = 0u;
    for (;;) {
        const std::size_t comma = configured.find(',', start);
        if (configured.substr(start, comma - start) == requested) {
            return true;
        }
        if (comma == std::string::npos) return false;
        start = comma + 1u;
    }
}

void rotate(LogState& state)
{
    if (state.max_file_bytes == 0u ||
        state.file_path[0] == '\0' ||
        state.file_bytes < state.max_file_bytes) {
        return;
    }
    if (state.file >= 0) close(state.file);
    state.file = -1;
    for (std::uint32_t index = state.rotate_count; index > 0u; --index) {
        const std::filesystem::path source =
            index == 1u
                ? std::filesystem::path(state.file_path)
                : std::filesystem::path(
                    std::string(state.file_path) + "." +
                        std::to_string(index - 1u));
        const std::filesystem::path destination(
            std::string(state.file_path) + "." + std::to_string(index));
        std::error_code error;
        if (std::filesystem::exists(source, error)) {
            std::filesystem::rename(
                source,
                destination,
                error);
            if (error) {
                std::filesystem::remove(source, error);
                error.clear();
            }
        }
    }
    state.file = open(
        state.file_path,
        O_WRONLY | O_CREAT | O_TRUNC,
        0664);
    state.file_bytes = 0u;
}

void emit_line(LogState& state, const std::string& line)
{
    if (state.terminal_stdout) {
        std::fputs(line.c_str(), stdout);
        if (state.flush) std::fflush(stdout);
    }
    if (state.terminal_stderr) {
        std::fputs(line.c_str(), stderr);
        if (state.flush) std::fflush(stderr);
    }
    if (state.file_path[0] != '\0' && state.file >= 0) {
        rotate(state);
        ::write(state.file, line.data(), line.size());
        state.file_bytes += line.size();
    }
}

std::string format_text(
    const char* timestamp,
    std::uint64_t sequence,
    const char* subsystem,
    Anyps1LogLevel level,
    const char* event,
    const char* message,
    const char* fields)
{
    std::ostringstream output;
    output << '[' << timestamp << ']'
           << '[' << (subsystem == nullptr ? "unknown" : subsystem) << ']'
           << '[' << level_name(level) << ']'
           << "[sequence=" << sequence << ']'
           << "[event=" << (event == nullptr ? "message" : event) << ']';
    if (fields != nullptr && fields[0] != '\0') {
        output << '[' << fields << ']';
    }
    output << ' ' << (message == nullptr ? "" : message) << '\n';
    return output.str();
}

std::string format_json(
    const char* timestamp,
    std::uint64_t sequence,
    const char* subsystem,
    Anyps1LogLevel level,
    const char* event,
    const char* message,
    const char* fields)
{
    std::ostringstream output;
    output << "{\"timestamp\":" << json_string(timestamp)
           << ",\"sequence\":" << sequence
           << ",\"subsystem\":"
           << json_string(subsystem == nullptr ? "unknown" : subsystem)
           << ",\"level\":" << json_string(level_name(level))
           << ",\"event\":"
           << json_string(event == nullptr ? "message" : event)
           << ",\"message\":"
           << json_string(message == nullptr ? "" : message);
    if (fields != nullptr && fields[0] != '\0') {
        output << ",\"fields\":" << fields;
    }
    output << "}\n";
    return output.str();
}

std::uint64_t parse_size(
    const char* text,
    std::string& error)
{
    if (text == nullptr || *text == '\0') {
        error = "invalid --log-max-size value";
        return 0u;
    }
    char* end = nullptr;
    const auto result = std::strtoull(text, &end, 10);
    if (end == text || *end != '\0') {
        error = "invalid --log-max-size value";
        return 0u;
    }
    return result;
}

}

extern "C" int anyps1_log_configure(int argc, char** argv)
{
    LogState& state = log_state();
    pthread_mutex_lock(&state.mutex);
    state.configuration_error[0] = '\0';
    for (int index = 1; index < argc; ++index) {
        const std::string argument =
            argv[index] == nullptr ? "" : argv[index];
        const char* value = nullptr;
        if (argument == "--log-file" ||
            argument == "--log-level" ||
            argument == "--log-subsystems" ||
            argument == "--log-format" ||
            argument == "--log-max-size" ||
            argument == "--log-rotate-count") {
            if (index + 1 >= argc) {
                std::snprintf(
                    state.configuration_error,
                    sizeof(state.configuration_error),
                    "%s requires a value",
                    argument.c_str());
                pthread_mutex_unlock(&state.mutex);
                return 0;
            }
            value = argv[++index];
        }
        if (argument == "--log-file") {
            std::strncpy(
                state.file_path,
                value,
                sizeof(state.file_path) - 1u);
            state.file_path[sizeof(state.file_path) - 1u] = '\0';
        } else if (argument == "--log-level") {
            std::string error;
            state.minimum_level = parse_level(
                value, error);
            if (!error.empty()) {
                std::strncpy(
                    state.configuration_error,
                    error.c_str(),
                    sizeof(state.configuration_error) - 1u);
                pthread_mutex_unlock(&state.mutex);
                return 0;
            }
        } else if (argument == "--log-subsystems") {
            state.all_subsystems = false;
            state.subsystems[0] = '\0';
            std::string remaining(value == nullptr ? "" : value);
            std::size_t start = 0u;
            for (;;) {
                const std::size_t comma = remaining.find(',', start);
                const std::string item = lower(
                    remaining.substr(start, comma - start));
                if (item == "all") {
                    state.all_subsystems = true;
                } else if (!item.empty()) {
                    if (state.subsystems[0] != '\0') {
                        std::strncat(
                            state.subsystems, ",",
                            sizeof(state.subsystems) -
                                std::strlen(state.subsystems) - 1u);
                    }
                    std::strncat(
                        state.subsystems,
                        item.c_str(),
                        sizeof(state.subsystems) -
                            std::strlen(state.subsystems) - 1u);
                }
                if (comma == std::string::npos) break;
                start = comma + 1u;
            }
        } else if (argument == "--log-format") {
            const std::string format = lower(value);
            if (format != "text" && format != "jsonl") {
                std::strcpy(
                    state.configuration_error,
                    "--log-format must be text or jsonl");
                pthread_mutex_unlock(&state.mutex);
                return 0;
            }
            state.json_lines = format == "jsonl";
        } else if (argument == "--log-max-size") {
            std::string error;
            state.max_file_bytes = parse_size(value, error);
            if (!error.empty()) {
                std::strncpy(
                    state.configuration_error,
                    error.c_str(),
                    sizeof(state.configuration_error) - 1u);
                pthread_mutex_unlock(&state.mutex);
                return 0;
            }
        } else if (argument == "--log-rotate-count") {
            std::string error;
            state.rotate_count = static_cast<std::uint32_t>(
                parse_size(value, error));
            if (!error.empty()) {
                std::strncpy(
                    state.configuration_error,
                    error.c_str(),
                    sizeof(state.configuration_error) - 1u);
                pthread_mutex_unlock(&state.mutex);
                return 0;
            }
        } else if (argument == "--log-stdout") {
            state.terminal_stdout = true;
            state.terminal_stderr = false;
        } else if (argument == "--log-stderr") {
            state.terminal_stdout = false;
            state.terminal_stderr = true;
        } else if (argument == "--log-no-terminal") {
            state.terminal_stdout = false;
            state.terminal_stderr = false;
        } else if (argument == "--log-flush") {
            state.flush = true;
        }
    }
    if (state.file_path[0] != '\0') {
        const std::filesystem::path path(state.file_path);
        std::error_code error;
        if (path.has_parent_path()) {
            std::filesystem::create_directories(
                path.parent_path(), error);
            if (error) {
                std::snprintf(
                    state.configuration_error,
                    sizeof(state.configuration_error),
                    "cannot create log directory: %s",
                    error.message().c_str());
                pthread_mutex_unlock(&state.mutex);
                return 0;
            }
        }
        state.file = open(
            state.file_path,
            O_WRONLY | O_CREAT | O_TRUNC,
            0664);
        if (state.file < 0) {
            std::snprintf(
                state.configuration_error,
                sizeof(state.configuration_error),
                "cannot open log file: %s",
                state.file_path);
            pthread_mutex_unlock(&state.mutex);
            return 0;
        }
    }
    state.configured = true;
    pthread_mutex_unlock(&state.mutex);
    return 1;
}

extern "C" int anyps1_log_consume_argument(
    int,
    char** argv,
    int index)
{
    if (argv[index] == nullptr) return 0;
    const std::string argument(argv[index]);
    if (argument == "--log-file" ||
        argument == "--log-level" ||
        argument == "--log-subsystems" ||
        argument == "--log-format" ||
        argument == "--log-max-size" ||
        argument == "--log-rotate-count") {
        return 2;
    }
    if (argument == "--log-stdout" ||
        argument == "--log-stderr" ||
        argument == "--log-no-terminal" ||
        argument == "--log-flush") {
        return 1;
    }
    return 0;
}

extern "C" int anyps1_log_enabled(
    const char* subsystem,
    Anyps1LogLevel level)
{
    const LogState& state = log_state();
    return should_emit(state, subsystem, level) ? 1 : 0;
}

extern "C" void anyps1_log_record(
    const char* subsystem,
    Anyps1LogLevel level,
    const char* event,
    const char* message,
    const char* fields)
{
    LogState& state = log_state();
    pthread_mutex_lock(&state.mutex);
    if (!should_emit(state, subsystem, level)) {
        pthread_mutex_unlock(&state.mutex);
        return;
    }
    const std::string timestamp = iso_timestamp();
    const std::uint64_t sequence = ++state.sequence;
    const std::string line = state.json_lines
        ? format_json(
            timestamp.c_str(), sequence, subsystem, level, event, message,
            fields)
        : format_text(
            timestamp.c_str(), sequence, subsystem, level, event, message,
            fields);
    emit_line(state, line);
    pthread_mutex_unlock(&state.mutex);
}

extern "C" void anyps1_log_subprocess(
    const char* subsystem,
    const char* executable,
    int exit_code,
    const char* stdout_text,
    const char* stderr_text)
{
    std::ostringstream fields;
    fields << "{\"executable\":" << json_string(executable)
           << ",\"exitCode\":" << exit_code << '}';
    if (stdout_text != nullptr && stdout_text[0] != '\0') {
        anyps1_log_record(
            subsystem, ANYPS1_LOG_DEBUG, "subprocess_stdout",
            stdout_text, fields.str().c_str());
    }
    if (stderr_text != nullptr && stderr_text[0] != '\0') {
        anyps1_log_record(
            subsystem,
            exit_code == 0 ? ANYPS1_LOG_DEBUG : ANYPS1_LOG_ERROR,
            "subprocess_stderr",
            stderr_text,
            fields.str().c_str());
    }
}

extern "C" void anyps1_log_printf(
    const char* subsystem,
    Anyps1LogLevel level,
    const char* event,
    const char* format,
    ...)
{
    if (format == nullptr ||
        !anyps1_log_enabled(subsystem, level)) {
        return;
    }
    va_list arguments;
    va_start(arguments, format);
    va_list sizing;
    va_copy(sizing, arguments);
    const int length = std::vsnprintf(
        nullptr, 0u, format, sizing);
    va_end(sizing);
    if (length < 0) {
        va_end(arguments);
        return;
    }
    std::vector<char> message(
        static_cast<std::size_t>(length) + 1u);
    std::vsnprintf(
        message.data(),
        message.size(),
        format,
        arguments);
    va_end(arguments);
    while (!message.empty() &&
           (message.back() == '\0' || message.back() == '\n' ||
            message.back() == '\r')) {
        message.pop_back();
    }
    message.push_back('\0');
    anyps1_log_record(
        subsystem, level, event, message.data(), nullptr);
}

extern "C" void anyps1_log_shutdown(void)
{
    LogState& state = log_state();
    pthread_mutex_lock(&state.mutex);
    if (state.file >= 0) close(state.file);
    state.file = -1;
    pthread_mutex_unlock(&state.mutex);
}

extern "C" void anyps1_log_embedded_report(
    const char* text,
    std::size_t length)
{
    if (text == nullptr || length == 0u) return;
    const std::string report(text, length);
    anyps1_log_record(
        "native",
        ANYPS1_LOG_INFO,
        "startup_report",
        report.c_str(),
        nullptr);
}

extern "C" void anyps1_log_configuration_failed(void)
{
    const char* error = log_state().configuration_error;
    anyps1_log_record(
        "cli",
        ANYPS1_LOG_ERROR,
        "invalid_logging_configuration",
        error[0] == '\0'
            ? "invalid logging configuration"
            : error,
        nullptr);
}

extern "C" const char* anyps1_log_usage(void)
{
    return
        "  --log-file <path>            Write the unified log\n"
        "  --log-level <level>          error|warning|info|debug|trace\n"
        "  --log-subsystems <list>      Comma-separated subsystem names\n"
        "  --log-format <format>        text|jsonl\n"
        "  --log-max-size <bytes>       Rotate the log at this size (0 disables)\n"
        "  --log-rotate-count <count>   Rotated files to retain\n"
        "  --log-stdout                 Mirror records to stdout\n"
        "  --log-stderr                 Mirror records to stderr (default)\n"
        "  --log-no-terminal            Do not mirror to a terminal\n"
        "  --log-flush                  Flush every record\n";
}

extern "C" int anyps1_log_configuration_error(
    char* buffer,
    std::size_t capacity)
{
    const char* error = log_state().configuration_error;
    if (buffer == nullptr || capacity == 0u) return 0;
    std::strncpy(
        buffer,
        error,
        capacity - 1u);
    buffer[capacity - 1u] = '\0';
    return static_cast<int>(std::strlen(error));
}

#endif
