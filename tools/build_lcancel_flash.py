"""Builds Nintendont/kernel/gecko/g_opt_lcancel.bin from tools/ppc/lcancel_*.s (why it is not Slippi's own: there)."""
from build_online_boot import ROOT, assemble, c2

OUT = ROOT / 'Nintendont/kernel/gecko/g_opt_lcancel.bin'

if __name__ == '__main__':
    code = (c2(0x800C0148, assemble(ROOT / 'tools/ppc/lcancel_color.s'))
            + c2(0x8008D690, assemble(ROOT / 'tools/ppc/lcancel_trigger.s')))
    OUT.write_bytes(code)
    print(f'{OUT.name}: {len(code)} bytes')
