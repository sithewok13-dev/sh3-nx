"""SHL/SHR must mask the count to five bits, as x86 does.

`shl eax, cl` with cl = 32 or more shifts by cl & 31 on x86. The lifter wrote
`eax = eax << LO8(ecx)`: a C shift of the operand's full width or more, which
is undefined. UBSan caught it in the running game (1 << 32 and 1 << 34). A
host that takes the amount modulo 32 happens to agree; the compiler may not.

The sweep compiles the lifter's statements with -fsanitize=undefined (trapping)
where the compiler has it, and runs them against a reference over every count
from 0 to 40, for the 32-bit and the 8-bit forms, checking the value and CF.
The negative control puts the old unmasked expression back and requires the
sweep to catch it.
"""
import shutil
import subprocess
import tempfile
from pathlib import Path

import pytest

from .disasm import Instruction, Operand
from .lifter import Lifter

_PRELUDE = '''#include <stdint.h>
#include <stdio.h>
static uint32_t eax, ecx;
static uint32_t _fa, _zr;
static int32_t _fas;
static int _cf;
#define LO8(v) ((uint8_t)(v))
#define SET_LO8(r, v) ((r) = ((r) & 0xFFFFFF00u) | (uint8_t)(v))
'''


def _reg(name):
    return Operand(type="reg", reg=name)


def _emitted(mnemonic, dst):
    ops = [_reg(dst), _reg("cl")]
    insn = Instruction(0, 2, mnemonic, f"{dst}, cl", "", operands=ops)
    lifter = Lifter()
    lifter.needs_cf = True
    return " ".join(lifter.lift_instruction(insn))


def _source(body, left, width):
    mask = (1 << width) - 1
    op = "<<" if left else ">>"
    # x86: n = c & 31; the result is the operand shifted by n at its width. CF, for 1 <= n <= width, is the last
    # bit shifted out; n = 0 leaves it alone, and past the width it is undefined (not checked).
    cf_bit = f"{width} - n" if left else "n - 1"
    return _PRELUDE + f'''
int main(void)
{{
    static const uint32_t vals[] = {{ 0u, 1u, 0x80u, 0xFFu, 0x80000000u, 0xFFFFFFFFu, 0x12345678u, 0xDEADBEEFu }};
    int failures = 0;
    for (unsigned i = 0; i < sizeof vals / sizeof vals[0]; i++)
        for (uint32_t c = 0; c <= 40; c++) {{
            uint32_t d = vals[i], n = c & 31u, v = d & 0x{mask:X}u;
            eax = d; ecx = c; _cf = 7;
            {body}
            uint32_t want = (uint32_t)(((uint64_t)v {op} n) & 0x{mask:X}u) | (d & ~0x{mask:X}u);
            int want_cf = n == 0 ? 7 : n <= {width}u ? (int)(((uint64_t)v >> ({cf_bit})) & 1) : _cf;
            if (eax != want || _cf != want_cf) {{
                if (++failures <= 12)
                    printf("d=0x%08X c=%u got 0x%08X cf %d want 0x%08X cf %d\\n", d, c, eax, _cf, want, want_cf);
            }}
        }}
    return failures ? 1 : 0;
}}
'''


def _build_and_run(source, sanitize=True):
    cc = shutil.which("clang") or shutil.which("gcc")
    if not cc:
        pytest.skip("C compiler unavailable")
    with tempfile.TemporaryDirectory() as temp:
        src = Path(temp) / "test.c"
        src.write_text(source)
        exe = Path(temp) / "test.exe"
        flags = ["-O1", "-fsanitize=shift", "-fno-sanitize-recover=shift"] if sanitize else ["-O1"]
        built = subprocess.run([cc, *flags, str(src), "-o", str(exe)], capture_output=True, text=True)
        if built.returncode != 0 and sanitize:
            return _build_and_run(source, sanitize=False)  # no UBSan runtime here: the values are still checked
        assert built.returncode == 0, built.stderr
        return subprocess.run([str(exe)], capture_output=True, text=True)


CASES = [("shl", "eax", True, 32), ("shr", "eax", False, 32), ("shl", "al", True, 8), ("shr", "al", False, 8)]


@pytest.mark.parametrize("mnemonic,dst,left,width", CASES)
def test_matches_x86_at_every_count(mnemonic, dst, left, width):
    ran = _build_and_run(_source(_emitted(mnemonic, dst), left, width))
    assert ran.returncode == 0, ran.stdout + ran.stderr


@pytest.mark.parametrize("mnemonic,dst,left,width", CASES)
def test_the_count_is_masked(mnemonic, dst, left, width):
    assert "& 31u" in _emitted(mnemonic, dst)


def test_negative_control_the_unmasked_shift_is_caught():
    old = "if (LO8(ecx)) _cf = (int)(((eax) >> (32 - (LO8(ecx)))) & 1); eax = eax << LO8(ecx);"
    ran = _build_and_run(_source(old, True, 32))
    assert ran.returncode != 0, "the unmasked shift should be caught:\n" + ran.stdout + ran.stderr
