"""Collect the static libraries of //:stt and merge them into one archive."""

load("@rules_cc//cc/common:cc_info.bzl", "CcInfo")

def _stt_static_impl(ctx):
    archives = []
    seen = {}
    for dep in ctx.attr.deps:
        for linker_input in dep[CcInfo].linking_context.linker_inputs.to_list():
            for library in linker_input.libraries:
                artifact = library.pic_static_library or library.static_library
                if artifact == None:
                    continue
                if artifact.path in seen:
                    continue
                seen[artifact.path] = True
                archives.append(artifact)
    if not archives:
        fail("no static libraries found in deps")
    output = ctx.outputs.out
    args = ctx.actions.args()
    args.add(ctx.file._merge)
    args.add(output)
    args.add_all(archives)
    ctx.actions.run(
        executable = "python3",
        arguments = [args],
        inputs = archives + [ctx.file._merge],
        outputs = [output],
        mnemonic = "MergeSttStatic",
    )
    return [DefaultInfo(files = depset([output]))]

stt_static = rule(
    implementation = _stt_static_impl,
    attrs = {
        "deps": attr.label_list(providers = [CcInfo]),
        "out": attr.output(mandatory = True),
        "_merge": attr.label(
            default = "//tools:merge_archives.py",
            allow_single_file = True,
        ),
    },
)
