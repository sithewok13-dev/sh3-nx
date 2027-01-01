"""SHL/SHR must mask the count to five bits, as x86 does.

The emitted statement was `eax = eax >> LO8(ecx)`: with cl = 32 that asks C for
a shift by the operand's full width, which is undefined. x86 masks the count and
shifts by nothing. a save checksum builds a rotate as
`shr eax, (0x20 - n)` / `shl edx, n` with n = x & 31, so every n of 0 reaches it
(UBSan reported it on the first quick save).

The sweep compiles the lifter's own statement with UBSan's shift check set to
abort and compares it with x86's answer at every count from 0 to 40. The
negative control puts the old unmasked statement back and requires the
sanitizer to catch it, so the suite cannot pass by being blind.
"""
import shutil
import subprocess
import tempfile
from pathlib import Path

import pytest

from .disasm import Instruction, Operand
from .lifter import Lifter

_VALUES = (0x00000000, 0x00000001, 0x80000000, 0xFFFFFFFF, 0x12345678, 0xDEADBEEF)

_REFERENCE = {"shl": "d << n", "shr": "d >> n"}
_OLD = {"shl": "eax = eax << LO8(ecx);", "shr": "eax = eax >> LO8(ecx);"}


def _emitted(mnemonic):
    ops = [Operand(type="reg", reg="eax"), Operand(type="reg", reg="cl")]
    insn = Instruction(0, 2, mnemonic, "eax, cl", "", operands=ops)
    lifter = Lifter()
    lifter.needs_cf = False
    return " ".join(lifter.lift_instruction(insn))


def _source(mnemonic, body):
    values = ", ".join("0x%08Xu" % v for v in _VALUES)
    return '''#include <stdint.h>
#include <stdio.h>
static volatile uint32_t eax, ecx;
static uint32_t _fa, _zr;
static int32_t _fas;
#define LO8(v) ((uint8_t)(v))
static uint32_t emitted(uint32_t d, uint32_t c) { eax = d; ecx = c; %s (void)_fa; (void)_fas; (void)_zr; return eax; }
static uint32_t reference(uint32_t d, uint32_t c) { uint32_t n = c & 31u; return %s; }
int main(void)
{
    static const uint32_t vals[] = { %s };
    int failures = 0;
    for (unsigned i = 0; i < sizeof vals / sizeof vals[0]; i++)
        for (uint32_t c = 0; c <= 40; c++)
            if (emitted(vals[i], c) != reference(vals[i], c) && ++failures <= 8)
                printf("d=0x%%08X c=%%u\\n", vals[i], c);
    return failures ? 1 : 0;
}
''' % (body, _REFERENCE[mnemonic], values)


def _build_and_run(source):
    cc = shutil.which("clang") or shutil.which("gcc")
    if not cc:
        pytest.skip("C compiler unavailable")
    with tempfile.TemporaryDirectory() as temp:
        src = Path(temp) / "test.c"
        src.write_text(source)
        exe = Path(temp) / "test"
        built = subprocess.run([cc, "-fsanitize=shift", "-fsanitize-trap=shift", str(src), "-o", str(exe)],
                               capture_output=True, text=True)
        if built.returncode != 0 and "sanitize" in built.stderr:
            pytest.skip("compiler without UBSan")
        assert built.returncode == 0, built.stderr
        return subprocess.run([str(exe)], capture_output=True, text=True)


@pytest.mark.parametrize("mnemonic", ("shl", "shr"))
def test_matches_x86_at_every_count(mnemonic):
    ran = _build_and_run(_source(mnemonic, _emitted(mnemonic)))
    assert ran.returncode == 0, ran.stdout + ran.stderr


@pytest.mark.parametrize("mnemonic", ("shl", "shr"))
def test_the_count_is_masked(mnemonic):
    assert "& 31u" in _emitted(mnemonic)


@pytest.mark.parametrize("mnemonic", ("shl", "shr"))
def test_negative_control_the_unmasked_shift_is_caught(mnemonic):
    ran = _build_and_run(_source(mnemonic, _OLD[mnemonic]))
    assert ran.returncode != 0, "a shift by 32 should be caught:\n" + ran.stdout + ran.stderr
