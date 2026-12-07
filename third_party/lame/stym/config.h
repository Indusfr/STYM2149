/* STYM2149: configuration of LAME 3.100's libmp3lame for the MP3 export of the YM Player (D-675), in place of the
 * config.h that LAME's configure script writes. Written for STYM2149 (not part of LAME's distribution): portable C
 * on every platform of the builds (Windows MSVC, Linux GCC/Clang, macOS Clang, x86-64 and arm64), without the
 * NASM or SSE code paths and without the mpglib decoder. */
#ifndef STYM_LAME_CONFIG_H
#define STYM_LAME_CONFIG_H

#define STDC_HEADERS 1
#define HAVE_ERRNO_H 1
#define HAVE_FCNTL_H 1
#define HAVE_LIMITS_H 1
#define HAVE_STDINT_H 1
#define HAVE_INTTYPES_H 1
#define HAVE_STRCHR 1
#define HAVE_MEMCPY 1

#define PACKAGE "lame"
#define VERSION "3.100"
#define PROTOTYPES 1

/* Faster log implementation with enough precision (LAME's default). */
#define USE_FAST_LOG 1

#define LAME_LIBRARY_BUILD 1

typedef long double ieee854_float80_t;
typedef double ieee754_float64_t;
typedef float ieee754_float32_t;

#ifdef _MSC_VER
#pragma warning(disable : 4305 4244 4267 4996)
#endif

#endif
