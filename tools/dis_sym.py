"""Disassemble a function found by name, to confirm its calling convention.

Static inspection only: reads the shipped exe, maps the RVA, and prints the
first instructions. The point is to settle argument/return registers before
writing a call site, because a wrong guess corrupts memory instead of failing
loudly.
"""
import sys, os
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from dump_prologue import EXE, sections, rva_to_off
from capstone import Cs, CS_ARCH_X86, CS_MODE_64


def main(argv):
    rva = int(argv[1], 0)
    count = int(argv[2]) if len(argv) > 2 else 40
    data = open(EXE, "rb").read()
    off, sec = rva_to_off(sections(data), rva)
    if off is None:
        print("rva not mapped"); return 1
    code = data[off:off + count * 15]
    md = Cs(CS_ARCH_X86, CS_MODE_64)
    print(f"RVA {rva:#x}  ({sec})")
    for ins in md.disasm(code, rva):
        print(f"  {ins.address:#010x}  {ins.mnemonic:<7} {ins.op_str}")
        if ins.mnemonic == "ret":
            break
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
