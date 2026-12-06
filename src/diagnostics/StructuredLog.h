#pragma once

#include <stddef.h>
#include <stdint.h>
#include <stdarg.h>

#ifdef __cplusplus
extern "C" {
#endif

enum Anyps1LogLevel {
    ANYPS1_LOG_ERROR = 0,
    ANYPS1_LOG_WARNING = 1,
    ANYPS1_LOG_INFO = 2,
    ANYPS1_LOG_DEBUG = 3,
    ANYPS1_LOG_TRACE = 4,
};

int anyps1_log_configure(int argc, char** argv);
int anyps1_log_consume_argument(int argc, char** argv, int index);
int anyps1_log_enabled(
    const char* subsystem,
    Anyps1LogLevel level);
void anyps1_log_record(
    const char* subsystem,
    Anyps1LogLevel level,
    const char* event,
    const char* message,
    const char* fields);
void anyps1_log_subprocess(
    const char* subsystem,
    const char* executable,
    int exit_code,
    const char* stdout_text,
    const char* stderr_text);
void anyps1_log_printf(
    const char* subsystem,
    Anyps1LogLevel level,
    const char* event,
    const char* format,
    ...);
void anyps1_log_shutdown(void);
void anyps1_log_embedded_report(const char* text, size_t length);
void anyps1_log_configuration_failed(void);

const char* anyps1_log_usage(void);
int anyps1_log_configuration_error(char* buffer, size_t capacity);

#ifdef __cplusplus
}
#endif
