"""whisper.cpp and ggml built by Bazel directly: CPU backend only, static.

Mirrors upstream's CMake for a CPU-only build (ggml-base, ggml, ggml-cpu, whisper) without
running CMake. C and C++ sources are separate targets so each gets its own language standard.
"""

load("@rules_cc//cc:defs.bzl", "cc_library")

_GGML_DEFINES = [
    "GGML_VERSION=\\\"0.13.1\\\"",
    "GGML_COMMIT=\\\"whisper.cpp-v1.8.6\\\"",
    "GGML_USE_CPU",
    "GGML_USE_CPU_REPACK",
    # ggml's own matrix kernels (tinyBLAS). Without them every product, and so nearly all of the
    # encoder's time, goes through one dot product at a time.
    "GGML_USE_LLAMAFILE",
    "_XOPEN_SOURCE=600",
] + select({
    "@platforms//os:macos": ["_DARWIN_C_SOURCE"],
    "@platforms//os:linux": ["_GNU_SOURCE"],
    "//conditions:default": [],
})

# Apple silicon: every such Mac has at least the M1's features, so the build does not depend on
# the machine it runs on (upstream's default, -mcpu=native, does).
# Always optimized: unoptimized ggml is many times slower, and a project that takes stt in should
# not have to build itself with -c opt to get a usable recognizer.
_ARCH_COPTS = ["-O3", "-DNDEBUG"] + select({
    "@stt//third_party:macos_arm64": ["-mcpu=apple-m1"],
    "//conditions:default": [],
})

_ARM_C_SRCS = ["ggml/src/ggml-cpu/arch/arm/quants.c"]

_ARM_CC_SRCS = ["ggml/src/ggml-cpu/arch/arm/repack.cpp"]

_X86_C_SRCS = ["ggml/src/ggml-cpu/arch/x86/quants.c"]

_X86_CC_SRCS = ["ggml/src/ggml-cpu/arch/x86/repack.cpp"]

cc_library(
    name = "ggml_headers",
    hdrs = glob([
        "ggml/include/*.h",
        "ggml/src/*.h",
        "ggml/src/ggml-cpu/*.h",
        "ggml/src/ggml-cpu/amx/*.h",
        "ggml/src/ggml-cpu/llamafile/*.h",
    ]),
    includes = [
        "ggml/include",
        "ggml/src",
        "ggml/src/ggml-cpu",
    ],
)

cc_library(
    name = "ggml_c",
    srcs = [
        "ggml/src/ggml.c",
        "ggml/src/ggml-alloc.c",
        "ggml/src/ggml-quants.c",
        "ggml/src/ggml-cpu/ggml-cpu.c",
        "ggml/src/ggml-cpu/quants.c",
    ] + select({
        "@platforms//cpu:arm64": _ARM_C_SRCS,
        "@platforms//cpu:x86_64": _X86_C_SRCS,
        "//conditions:default": [],
    }),
    copts = ["-w", "-std=c11"] + _ARCH_COPTS,
    local_defines = _GGML_DEFINES,
    # GNU ld scans each archive once. ggml_c and ggml call each other, so both archives
    # must be linked in full or a Linux link misses ggml_compute_forward_* and friends.
    alwayslink = True,
    visibility = ["//visibility:public"],
    deps = [":ggml_headers"],
)

cc_library(
    name = "ggml",
    srcs = [
        "ggml/src/ggml.cpp",
        "ggml/src/ggml-backend.cpp",
        "ggml/src/ggml-backend-dl.cpp",
        "ggml/src/ggml-backend-meta.cpp",
        "ggml/src/ggml-backend-reg.cpp",
        "ggml/src/ggml-opt.cpp",
        "ggml/src/ggml-threading.cpp",
        "ggml/src/gguf.cpp",
        "ggml/src/ggml-cpu/ggml-cpu.cpp",
        "ggml/src/ggml-cpu/repack.cpp",
        "ggml/src/ggml-cpu/hbm.cpp",
        "ggml/src/ggml-cpu/traits.cpp",
        "ggml/src/ggml-cpu/amx/amx.cpp",
        "ggml/src/ggml-cpu/amx/mmq.cpp",
        "ggml/src/ggml-cpu/llamafile/sgemm.cpp",
        "ggml/src/ggml-cpu/binary-ops.cpp",
        "ggml/src/ggml-cpu/unary-ops.cpp",
        "ggml/src/ggml-cpu/vec.cpp",
        "ggml/src/ggml-cpu/ops.cpp",
    ] + select({
        "@platforms//cpu:arm64": _ARM_CC_SRCS,
        "@platforms//cpu:x86_64": _X86_CC_SRCS,
        "//conditions:default": [],
    }),
    copts = ["-w", "-std=c++17"] + _ARCH_COPTS,
    linkopts = select({
        "@platforms//os:linux": ["-lm", "-lpthread", "-ldl"],
        "//conditions:default": [],
    }),
    local_defines = _GGML_DEFINES,
    alwayslink = True,
    visibility = ["//visibility:public"],
    deps = [
        ":ggml_c",
        ":ggml_headers",
    ],
)

cc_library(
    name = "whisper",
    srcs = [
        "src/whisper.cpp",
        "src/whisper-arch.h",
    ],
    hdrs = ["include/whisper.h"],
    copts = ["-w", "-std=c++17"] + _ARCH_COPTS,
    includes = ["include"],
    local_defines = ["WHISPER_VERSION=\\\"1.8.6\\\""] + _GGML_DEFINES,
    visibility = ["//visibility:public"],
    deps = [
        ":ggml",
        ":ggml_headers",
    ],
)

# miniaudio v0.11.24, single header: decodes WAV, MP3 and FLAC.
cc_library(
    name = "miniaudio",
    hdrs = ["examples/miniaudio.h"],
    includes = ["examples"],
    visibility = ["//visibility:public"],
)

# A short public-domain speech clip (John F. Kennedy, 1961 inaugural address, 11 s) for tests.
exports_files(
    [
        "samples/jfk.wav",
        "samples/jfk.mp3",
        "LICENSE",
    ],
    visibility = ["//visibility:public"],
)
