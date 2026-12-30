/* Cross-platform terminal styling for Vulpin diagnostics and CLI output. */
#define _POSIX_C_SOURCE 200809L

#include "vulpin/colors.h"

#include <stdarg.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#include <io.h>
#include <windows.h>
#else
#include <unistd.h>
#endif

#define ANSI_RESET       "\x1b[0m"
#define ANSI_RED         "\x1b[1;31m"
#define ANSI_ORANGE      "\x1b[1;38;5;208m"
#define ANSI_BLUE        "\x1b[1;34m"
#define ANSI_CYAN        "\x1b[1;36m"
#define ANSI_GREEN       "\x1b[1;32m"
#define ANSI_GRAY        "\x1b[90m"

/* 0 = auto, 1 = always, -1 = never. */
static int g_color_mode = 0;

int vulpin_set_color_mode(const char *mode) {
    if (mode == NULL || strcmp(mode, "auto") == 0) {
        g_color_mode = 0;
        return 1;
    }
    if (strcmp(mode, "always") == 0) {
        g_color_mode = 1;
        return 1;
    }
    if (strcmp(mode, "never") == 0) {
        g_color_mode = -1;
        return 1;
    }
    return 0;
}

static int stream_is_terminal(FILE *stream) {
    if (stream == NULL) return 0;
#ifdef _WIN32
    {
        int fd = _fileno(stream);
        return fd >= 0 && _isatty(fd) != 0;
    }
#else
    {
        int fd = fileno(stream);
        return fd >= 0 && isatty(fd) != 0;
    }
#endif
}

#ifdef _WIN32
static int enable_windows_virtual_terminal(FILE *stream) {
    int fd;
    intptr_t raw_handle;
    HANDLE handle;
    DWORD console_mode;

    if (stream == NULL) return 0;
    fd = _fileno(stream);
    if (fd < 0 || _isatty(fd) == 0) return 0;
    raw_handle = _get_osfhandle(fd);
    if (raw_handle == -1) return 0;
    handle = (HANDLE)raw_handle;
    if (!GetConsoleMode(handle, &console_mode)) return 0;
    if ((console_mode & ENABLE_VIRTUAL_TERMINAL_PROCESSING) != 0) return 1;
    return SetConsoleMode(handle, console_mode | ENABLE_VIRTUAL_TERMINAL_PROCESSING) != 0;
}
#endif

static int colors_enabled(FILE *stream) {
    const char *no_color;
    const char *term;
    int is_terminal;

    if (g_color_mode < 0) return 0;
    is_terminal = stream_is_terminal(stream);
    if (g_color_mode == 0) {
        no_color = getenv("NO_COLOR");
        term = getenv("TERM");
        if (no_color != NULL && *no_color != '\0') return 0;
        if (term != NULL && strcmp(term, "dumb") == 0) return 0;
        if (!is_terminal) return 0;
    }

#ifdef _WIN32
    if (is_terminal && !enable_windows_virtual_terminal(stream)) return 0;
#endif
    return 1;
}

const char *vulpin_style(FILE *stream, VulpinStyle style) {
    if (!colors_enabled(stream)) return "";
    switch (style) {
        case VULPIN_STYLE_ERROR:   return ANSI_RED;
        case VULPIN_STYLE_WARNING: return ANSI_ORANGE;
        case VULPIN_STYLE_TIP:     return ANSI_BLUE;
        case VULPIN_STYLE_INFO:    return ANSI_CYAN;
        case VULPIN_STYLE_SUCCESS: return ANSI_GREEN;
        case VULPIN_STYLE_DEBUG:   return ANSI_GRAY;
        default:                   return "";
    }
}

const char *vulpin_style_reset(FILE *stream) {
    return colors_enabled(stream) ? ANSI_RESET : "";
}

static const char *style_label(VulpinStyle style) {
    switch (style) {
        case VULPIN_STYLE_ERROR:   return "ERROR";
        case VULPIN_STYLE_WARNING: return "WARNING";
        case VULPIN_STYLE_TIP:     return "TIP";
        case VULPIN_STYLE_INFO:    return "INFO";
        case VULPIN_STYLE_SUCCESS: return "SUCCESS";
        case VULPIN_STYLE_DEBUG:   return "DEBUG";
        default:                   return "MESSAGE";
    }
}

void vulpin_diagnostic(FILE *stream, VulpinStyle style, const char *format, ...) {
    va_list args;
    const char *color;
    const char *reset;

    if (stream == NULL || format == NULL) return;
    color = vulpin_style(stream, style);
    reset = vulpin_style_reset(stream);
    (void)fprintf(stream, "%s[%s]%s ", color, style_label(style), reset);
    va_start(args, format);
    (void)vfprintf(stream, format, args);
    va_end(args);
    (void)fputc('\n', stream);
}
