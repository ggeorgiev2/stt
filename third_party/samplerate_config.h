/* Minimal config.h for Bazel cc_library build of libsamplerate 0.2.2 (see upstream CMake). */
#ifndef LIBSAMPLERATE_CONFIG_H_
#define LIBSAMPLERATE_CONFIG_H_

#define PACKAGE "libsamplerate"
#define VERSION "0.2.2"

#define CPU_CLIPS_NEGATIVE 0
#define CPU_CLIPS_POSITIVE 0
#define CPU_IS_BIG_ENDIAN 0
#define CPU_IS_LITTLE_ENDIAN 1

#define HAVE_ALARM 0
#define HAVE_ALSA 0
#define HAVE_FFTW3 0
#define HAVE_LRINT 0
#define HAVE_LRINTF 0
#define HAVE_SIGALRM 0
#define HAVE_SIGNAL 0
#define HAVE_SNDFILE 0
#define HAVE_STDBOOL_H
#define HAVE_STDINT_H 1
#define HAVE_SYS_TIMES_H 0
#define HAVE_UNISTD_H
#define HAVE_VISIBILITY

#define ENABLE_SINC_FAST_CONVERTER
#define ENABLE_SINC_MEDIUM_CONVERTER
#define ENABLE_SINC_BEST_CONVERTER

#define SIZEOF_INT 4
#define SIZEOF_LONG 8

#endif  // LIBSAMPLERATE_CONFIG_H_
