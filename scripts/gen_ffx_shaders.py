#!/usr/bin/env python3
"""Compile the FSR 2 and FSR 3.1 upscaler shaders (third_party/fidelityfx/shaders) into third_party/fidelityfx/ffx_spv.h, which
runtime/up_ffx.cpp hands to AMD's Vulkan code. AMD's own tool for this (FidelityFX_SC) is a Windows program that makes every
variant; the game needs one: HDR colour, motion at the drawn size and without the shift, near = 0, 32-bit maths.

    python scripts/gen_ffx_shaders.py            needs glslangValidator and spirv-opt; only after changing the shaders

The header is kept in git, so a build needs neither."""
import os
import struct
import subprocess
import sys
import tempfile

REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
FFX = os.path.join(REPO, 'third_party', 'fidelityfx')
# (effect, macro prefix, [(pass number in the effect's enum, shader, sharpening)])
EFFECTS = [
    ('fsr2', 'FFX_FSR2', [(0, 'depth_clip', 0), (1, 'reconstruct_previous_depth', 0), (2, 'lock', 0), (3, 'accumulate', 0), (4, 'accumulate', 1),
                          (5, 'rcas', 0), (6, 'compute_luminance_pyramid', 0), (7, 'autogen_reactive', 0), (8, 'tcr_autogen', 0)]),
    ('fsr3upscaler', 'FFX_FSR3UPSCALER', [(0, 'prepare_inputs', 0), (1, 'luma_pyramid', 0), (2, 'shading_change_pyramid', 0), (3, 'shading_change', 0),
                                          (4, 'prepare_reactivity', 0), (5, 'luma_instability', 0), (6, 'accumulate', 0), (7, 'accumulate', 1),
                                          (8, 'rcas', 0), (9, 'debug_view', 0), (10, 'autogen_reactive', 0)]),
]
KINDS = ('cb', 'srv', 'uav', 'srvbuf', 'uavbuf')


def compile_one(effect, prefix, shader, sharpen, tmp):
    src = os.path.join(FFX, 'shaders', effect, 'ffx_%s_%s_pass.glsl' % (effect, shader))
    raw, out = os.path.join(tmp, 'a.spv'), os.path.join(tmp, 'b.spv')
    gpu = os.path.join(FFX, 'include', 'FidelityFX', 'gpu')
    d = {'FFX_GPU': 1, 'FFX_GLSL': 1}
    d.update({'%s_OPTION_%s' % (prefix, k): v for k, v in (
        ('UPSAMPLE_SAMPLERS_USE_DATA_HALF', 0), ('ACCUMULATE_SAMPLERS_USE_DATA_HALF', 0), ('REPROJECT_SAMPLERS_USE_DATA_HALF', 1),
        ('POSTPROCESSLOCKSTATUS_SAMPLERS_USE_DATA_HALF', 0), ('UPSAMPLE_USE_LANCZOS_TYPE', 2), ('REPROJECT_USE_LANCZOS_TYPE', 0),
        ('HDR_COLOR_INPUT', 1), ('LOW_RESOLUTION_MOTION_VECTORS', 1), ('JITTERED_MOTION_VECTORS', 0), ('INVERTED_DEPTH', 0),
        ('APPLY_SHARPENING', sharpen))})
    for argv in (['glslangValidator', '-e', 'main', '--target-env', 'vulkan1.2', '-S', 'comp', '-I' + gpu, '-I' + os.path.join(gpu, effect)] +
                 ['-D%s=%s' % kv for kv in d.items()] + ['-o', raw, src], ['spirv-opt', '-O', raw, '-o', out]):
        r = subprocess.run(argv, capture_output=True, text=True)
        if r.returncode:
            sys.exit('%s: %s' % (src, r.stdout + r.stderr))
    with open(raw, 'rb') as f:              # the bindings of the shader as written: the optimiser drops names with what it drops
        names = reflect(f.read())
    with open(out, 'rb') as f:
        code = f.read()
    used = {(k, b) for k, _, b in reflect(code)}
    return code, [x for x in names if (x[0], x[2]) in used]


def reflect(spv):
    """[(kind, name, binding)] of a SPIR-V module"""
    w = struct.unpack('<%dI' % (len(spv) // 4), spv)
    name, binding, types, out, i, block = {}, {}, {}, [], 5, {}
    variables = []
    while i < len(w):
        n, op = w[i] >> 16, w[i] & 0xffff
        a = w[i + 1:i + n]
        if op == 5:                         # OpName
            name[a[0]] = struct.pack('<%dI' % (len(a) - 1), *a[1:]).split(b'\0')[0].decode()
        elif op == 71:                      # OpDecorate
            if a[1] == 33:
                binding[a[0]] = a[2]
            elif a[1] in (2, 3):
                block[a[0]] = a[1]
            elif a[1] == 24:
                block[(a[0], 'nw')] = 1
        elif op in (25, 26, 27, 28, 29, 30, 32):
            types[a[0]] = (op,) + tuple(a[1:])
        elif op == 59:                      # OpVariable
            variables.append((a[0], a[1], a[2]))
        i += n
    for t, v, storage in variables:
        if v not in binding:
            continue
        ptr = types[t]
        base = ptr[2]
        ty = types[base]
        if ty[0] in (28, 29):
            base = ty[1]
            ty = types[base]
        if ty[0] == 26:                     # a sampler: AMD's code makes those itself
            continue
        if ty[0] == 25:
            kind = 'uav' if ty[6] == 2 else 'srv'
            label = name.get(v) or ''
        else:
            kind = 'cb' if storage == 2 else 'uavbuf'
            label = name.get(base) or ''
            label = label[:-2] if label.endswith('_t') else label
            label = {'cbFSR3UPSCALER': 'cbFSR3Upscaler'}.get(label, label)      # as ffx_fsr3upscaler.cpp's table has it
        out.append((kind, label, binding[v]))
    return sorted(out, key=lambda x: (KINDS.index(x[0]), x[2]))


def main():
    lines = ['/* Made by scripts/gen_ffx_shaders.py from AMD\'s FidelityFX SDK 1.1.4 shaders (MIT licence: LICENSE.txt). Do not edit. */']
    table = []
    with tempfile.TemporaryDirectory() as tmp:
        for effect, prefix, passes in EFFECTS:
            for number, shader, sharpen in passes:
                code, binds = compile_one(effect, prefix, shader, sharpen, tmp)
                ident = 'k_%s_%d' % (effect, number)
                words = struct.unpack('<%dI' % (len(code) // 4), code)
                lines.append('static const uint32_t %s[] = {   /* %s%s */' % (ident, shader, ', sharpening' if sharpen else ''))
                lines += [','.join('0x%x' % x for x in words[k:k + 24]) + ',' for k in range(0, len(words), 24)]
                lines.append('};')
                lines.append('static const FfxBind %s_b[] = {%s};' % (ident, ', '.join('{%d, "%s", %d}' % (KINDS.index(k), n, b) for k, n, b in binds)))
                table.append('    {%d, %d, %s, sizeof %s, %s_b, %d},' % (2 if effect == 'fsr2' else 3, number, ident, ident, ident, len(binds)))
                print('%-14s %2d %-28s %6d bytes  %s' % (effect, number, shader, len(code), ' '.join('%s:%s@%d' % b for b in binds)))
    lines += ['static const FfxPassSpv k_ffx_spv[] = {'] + table + ['};', '']
    with open(os.path.join(FFX, 'ffx_spv.h'), 'w', newline='\n') as f:
        f.write('\n'.join(lines))


if __name__ == '__main__':
    main()
