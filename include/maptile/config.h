/**
 * @file config.h
 * What the compiler is told to do, as macros that the library can test.
 */
#ifndef MAPTILE_CONFIG_H
#define MAPTILE_CONFIG_H

/* 1 when exceptions are on; they are off with -fno-exceptions (gcc, clang) and /EHs-c- (msvc). Then a failure of memory
 * ends the program (the standard library calls abort), and there is nothing to catch. */
#ifndef MAPTILE_HAS_EXCEPTIONS
#if defined(__cpp_exceptions) || defined(__EXCEPTIONS) || defined(_CPPUNWIND)
#define MAPTILE_HAS_EXCEPTIONS 1
#else
#define MAPTILE_HAS_EXCEPTIONS 0
#endif
#endif

#endif // MAPTILE_CONFIG_H
