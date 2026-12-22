// Shims so openNURBS (written for MSVC on Windows) builds with MinGW-w64.
// Force-included only in MinGW builds of openNURBS; see cmake/patches/patch_opennurbs_mingw.py.
#pragma once
#if defined(__MINGW32__)
#include <locale.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#include <wchar.h>
#ifdef __cplusplus
extern "C++" {
#endif
// MinGW's msvcrt lacks some of the locale-taking "_l" scanners; openNURBS only ever
// passes the C locale, which is also the default, so the plain forms are equivalent.
static inline int _vsscanf_s_l(const char* b, const char* f, _locale_t, va_list a) { return vsscanf(b, f, a); }
static inline int _vswscanf_s_l(const wchar_t* b, const wchar_t* f, _locale_t, va_list a) { return vswscanf(b, f, a); }
// POSIX-style "_l" names that openNURBS uses on non-Linux GNU compilers.
static inline int vsnprintf_l(char* b, size_t n, _locale_t, const char* f, va_list a) { return vsnprintf(b, n, f, a); }
static inline int snprintf_l(char* b, size_t n, _locale_t l, const char* f, ...) { va_list a; va_start(a, f); int r = vsnprintf_l(b, n, l, f, a); va_end(a); return r; }
static inline int sprintf_l(char* b, _locale_t, const char* f, ...) { va_list a; va_start(a, f); int r = vsprintf(b, f, a); va_end(a); return r; }
static inline int sscanf_l(const char* b, _locale_t, const char* f, ...) { va_list a; va_start(a, f); int r = vsscanf(b, f, a); va_end(a); return r; }
static inline struct tm* localtime_r(const time_t* t, struct tm* out) { return localtime_s(out, t) == 0 ? out : nullptr; }
#ifdef __cplusplus
}
#endif
#endif
