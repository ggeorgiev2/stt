load("@rules_cc//cc:defs.bzl", "cc_library")

# The config.h that upstream's CMake would generate, kept in the stt repository.
genrule(
    name = "config_h",
    srcs = ["@stt//third_party:samplerate_config.h"],
    outs = ["generated/config.h"],
    cmd = "cp $< $@",
)

cc_library(
    name = "samplerate",
    srcs = [
        "src/samplerate.c",
        "src/src_linear.c",
        "src/src_sinc.c",
        "src/src_zoh.c",
        ":config_h",
    ] + glob(["src/*.h"]),
    hdrs = ["include/samplerate.h"],
    copts = ["-w", "-O3"],
    includes = [
        "generated",
        "include",
    ],
    linkopts = select({
        "@platforms//os:linux": ["-lm"],
        "//conditions:default": [],
    }),
    local_defines = ["HAVE_CONFIG_H"],
    visibility = ["//visibility:public"],
)
