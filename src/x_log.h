// SPDX-License-Identifier: MIT
#ifndef X_LOG_H
#define X_LOG_H
#include <stdarg.h>

/* Classes mirror the Bridge's (DLTB_LOG_CLASS_*), so a line can be forwarded as is. */
enum { XL_INFO = 1, XL_DEBUG = 2, XL_TRACE = 3, XL_WARN = 4, XL_ERROR = 5 };

typedef void (*xl_sink_fn)(int line_class, const char *message);

/* Opens DLTBRuntimeBridge-Overlay.log next to the module, shared with any other process that loads the module. */
void xl_open(const wchar_t *path);
/* Lines of class INFO, WARN and ERROR are also handed to the sink (the Bridge log). */
void xl_set_sink(xl_sink_fn sink);
void xl_log(int line_class, const char *format, ...);
/* Logs at most once per distinct key (a short string); for per-frame failure paths. */
void xl_once(int line_class, const char *key, const char *format, ...);

#endif
