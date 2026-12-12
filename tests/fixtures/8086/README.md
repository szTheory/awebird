# SingleStepTests 8086 fixtures

`vectors.inc` contains state snapshots adapted from the MIT-licensed
[_SingleStepTests/8086_ v1 corpus](https://github.com/SingleStepTests/8086/tree/26c3a7815e8837db75e066fb5ada4da5a003d625/v1).
Each ID gives the opcode file stem and the original `test_num`. The accompanying
[license](LICENSE) covers these data. The harness runs offline during CTest.

The sample covers shared 8086 and V30MZ forms of XOR, INC, DEC, unsigned
branches, MOV and LEA. It includes register byte lanes, taken and untaken
branches with both displacement signs, and LEA's three memory encoding modes.
Selection required instruction bytes available in initial memory and all
observed addresses inside original WonderSwan RAM. This allows tests to use
the ordinary machine bus. The selected MOV and XOR hardware vectors use
register operands. The original CPU suite tests their memory paths separately.

The register order in each snapshot is AX, CX, DX, BX, SP, BP, SI, DI, CS, DS,
ES, SS, IP, FLAGS. The final snapshot inherits unlisted registers and memory
from the initial state. The flags mask retains architectural status and control
bits shared by the two CPUs. It excludes AF for XOR because its result is
undefined. The data omit prefetch and bus-cycle traces. The V30MZ-specific
instruction cases use original inputs in `tests/cpu-retail-boot.c`.
