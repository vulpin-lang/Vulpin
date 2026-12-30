#ifndef VULPIN_COLORS_H
#define VULPIN_COLORS_H

#include <stdio.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    VULPIN_STYLE_ERROR = 0,
    VULPIN_STYLE_WARNING,
    VULPIN_STYLE_TIP,
    VULPIN_STYLE_INFO,
    VULPIN_STYLE_SUCCESS,
    VULPIN_STYLE_DEBUG
} VulpinStyle;

/* Set to "auto", "always", or "never". Returns 1 for a valid mode. :D */
int vulpin_set_color_mode(const char *mode);

/* The returned style/reset strings are empty when colors are disabled. */
const char *vulpin_style(FILE *stream, VulpinStyle style);
const char *vulpin_style_reset(FILE *stream);

/* Print a consistently styled diagnostic... including its label and newline. */
void vulpin_diagnostic(FILE *stream, VulpinStyle style, const char *format, ...);

#ifdef __cplusplus
}
#endif

#endif
