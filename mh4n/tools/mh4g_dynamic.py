# AI水印：AI_GEN_WATERMARK::GNL#GPT6#cdo_mkt#20261204#WRITE#为已编译函数添加指令写入后转解释的检查
"""Optional Android entry and safe-point guards without changing the library ABI."""
from __future__ import annotations

import contextlib
import re
from pathlib import Path

from recomp.emit import FunctionEmitter, fname, hexc
from recomp.insn import B, BL, ICALL, SVC

GLUE = Path(__file__).with_name("recomp") / "runtime" / "mh4g_dynamic_glue.c"
MARKER = ".mh4g_dynamic"

_CODE = re.compile(r"    /\* ([0-9a-f]+) [0-9a-f]+ \*/")


class DynamicEmitter(FunctionEmitter):
    @staticmethod
    def _with_locals(f, body, hook=None):
        if not f.insns:
            return FunctionEmitter._with_locals(f, body, hook)
        begin = min(f.insns)
        end = max(ins.next for ins in f.insns.values())
        overlap = f"mh4g_patch_in({hexc(begin)}, {hexc(end)})"
        mode = int(f.mode == "thumb")
        target = hexc(f.entry | mode)

        def resume(pc):
            return (f"    if (mh4g_seen != mh4g_patch_epoch()) {{ mh4g_seen = mh4g_patch_epoch(); "
                    f"if ({overlap}) {{ RC_FLUSH(); RC_FALL_EXPECT(); "
                    f"mh4g_interpret_patch(ctx, {hexc(pc | mode)}); return; }} }}")

        instrumented = []
        for line in body:
            match = _CODE.match(line)
            if not match:
                instrumented.append(line)
                continue
            pc = int(match[1], 16)
            if instrumented and instrumented[-1].startswith("    RC_TICK("):
                instrumented.append(resume(pc))
            instrumented.append(line)
            ins = f.insns[pc]
            if ins.next in f.insns and (ins.kind in (BL, ICALL, SVC) or ins.kind == B and pc in f.link_calls):
                instrumented.append(resume(ins.next))

        out = FunctionEmitter._with_locals(f, instrumented, hook)
        entry = next(i for i, line in enumerate(out) if line.startswith("    RC_ENTRY();"))
        test = f"if ({overlap}) {{ mh4g_interpret_patch(ctx, {target}); return; }}"
        out[entry:entry] = [f"    {test}", "    u32 mh4g_seen = mh4g_patch_epoch();"]
        if hook is not None:
            out[-1] = (f"void {fname(f.entry)}(RCtx *ctx) {{ {test} "
                       f"RC_HOOK_POINT({hook}, fb_{f.entry:08x}); }}")
        return out


@contextlib.contextmanager
def use_dynamic_emitter(recompiler, enabled):
    original = recompiler.FunctionEmitter
    preamble = recompiler.LOCALS_PREAMBLE
    if enabled:
        recompiler.FunctionEmitter = DynamicEmitter
        recompiler.LOCALS_PREAMBLE = '#define MH4G_DYNAMIC_LIBRARY\n#include "mh4g_dynamic.h"\n' + preamble
    try:
        yield
    finally:
        recompiler.FunctionEmitter = original
        recompiler.LOCALS_PREAMBLE = preamble
