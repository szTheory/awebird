# SingleStepTests V20 fixtures

`vectors.inc` contains state snapshots adapted from the MIT-licensed
[_SingleStepTests/v20_ `v1_native` corpus](https://github.com/SingleStepTests/v20/tree/ac81c1125c0450da88b5bb420f015584afee58c9/v1_native),
recorded on a NEC V20, at commit `ac81c1125c0450da88b5bb420f015584afee58c9`.
The accompanying [license](LICENSE) covers these data. `metadata.json` is the
upstream file unchanged. It calls itself version 1.0.2, and the upstream
CHANGELOG at the same commit is at 1.0.5. The harness runs offline during CTest.

A V20 is not a V30MZ. Where the two are known to differ, a case is left out or a
flag is ignored, and each is listed below.

## Regeneration

CI never runs the tool and never downloads the corpus. With a copy of the pinned
commit outside this checkout:

```sh
python3 -I tools/curate-cpu-vectors.py CORPUS/v1_native CORPUS/v1_native/metadata.json \
    --inputs tests/fixtures/v20/inputs.sha256 \
    --out tests/fixtures/v20/vectors.inc \
    --tally tests/fixtures/v20/exclusions.txt
```

`inputs.sha256` lists every file the tool reads. A missing, extra or different
file stops the run before any output. The same inputs give the same bytes.

## Selection

The documented forms are those of NEC V30MZ Preliminary User's Manual,
Hardware, document A13761EJ1V1UM00, Appendix A Table A-1, with `82` and `83`
`/1 /4 /6` added by the project. The instruction semantics manual (U11301E) was
not retrieved, so behavior rests on the recorded cases and the cited facts.

A cell is an opcode, a sub-opcode where the reg field selects one, and a
register or memory operand. Each cell takes 8 cases, and each `D8`-`DF` cell
takes 2. Cases that must be present come first: `FF /6` with SP, `27` with AF
set and with AF clear, `F5`, `F8` and `F9` with CF clear and with CF set, and
one `C8` case at level 31. The tool then takes the first case that fills a new
bucket (segment prefix, mod, branch or exception, flags changed, memory
written, shift count), then fills in `idx` order.

No corpus case exists for `8F /0` with a register operand, `9B` or `F4`.

An ID is the file stem and the upstream `idx`. A record holds the state before
and after, the memory before, the changed memory and the port accesses. The
prefetch queue and the bus cycles are dropped. Port accesses are read from the
cycles first: a cycle with bit 0 of column 0 set and `IOR` or `IOW` in column 7
gives the address in column 1, and column 6 of the following `T3` cycle gives
the byte. The port number is the low byte of the address.

## Flags

Both sides of every flags comparison, including a flags word the instruction
stored, are reduced to `(f & 0x0FD5 & mask) | 0xF002`. A set mask bit is
compared and a clear bit is ignored. Bits 12-15 read as one and bit 1 as one on
the V30MZ, so both sides get that image whatever the V20 recorded.

The mask starts from `flags-mask` in `metadata.json` (per reg value for
groups). The curator then adds back the bits the project compares, by a table of
rules each carrying its reason. The test program prints a mask register, one
row per set of vectors that still hide a flag bit, and fails when a vector
hides a bit no row names or a row matches no vector. The bits that are still
ignored:

| Forms | Ignored | Reason |
| --- | --- | --- |
| `C0 C1 /0`-`/3` at count zero | OF | the V20 leaves OF unchanged at a rotate count of zero; the V30MZ count-zero OF rule is held by a hand vector |
| `D2 D3 /0`-`/3` at count zero | OF | same |
| `37` | OF, SF, ZF, PF | undefined after ASCII adjust |
| `3F` | OF, SF, ZF, PF | undefined after ASCII adjust |
| `69` | SF, ZF, AF, PF | undefined after multiply |
| `6B` | SF, ZF, AF, PF | undefined after multiply |
| `F6 /4 /5`, `F7 /4 /5` | SF, ZF, AF, PF | undefined after multiply |
| `F6 /6 /7`, `F7 /6 /7` | OF, SF, ZF, AF, PF, CF | undefined after divide |
| `D4`, `D5` | OF, AF, CF | the V20 AAM and AAD data agree with the rule the core runs; the hand vectors compare every flag, so these bits stay ignored here only because the V20 mask has not been narrowed |

Rules that add bits back to the upstream mask, all compared:

- OF for `27` and `2F`: the V20 follows the combined adjustment.
- AF for `08`-`0D`, `20`-`25`, `30`-`35`, `84`, `85`, `A8`, `A9`, `F6 /0`,
  `F7 /0` and `/1 /4 /6` of `80`-`83`: AND, OR, XOR and TEST clear AF, and the
  V20 data agrees.
- OF and AF for `/4 /5 /7` of `C0 C1 D0`-`D3` at every count from 1 to 31.
- CF for the same forms at every nonzero count, including counts of at least
  the operand width. CF is the last bit shifted out (WSCpuTest, `SHL`, `SHR`
  and `SAR` sections).
- OF for `/0`-`/3` of `C0 C1 D0`-`D3` at every nonzero count.

The core runs every form in the table, `37`, `3F`, multiply, divide and `D4 D5`
since Phase 22, and their V20 vectors execute. The rows are live: the test
program fails if a row stops matching a vector. The ignored bits are the ones
the hand vectors cover instead; the hand-vector rows are in the mask register
in [the V30MZ vector README](../v30mz/README.md).

## Exclusions

`exclusions.txt` gives each file's total, admitted, selected and excluded
counts. A case is excluded under the first class it matches. For every file,
admitted plus excluded equals the corpus total. Over the whole corpus,
2,621,020 cases are admitted and 503,980 excluded, of 3,125,000. Of the
admitted cases 3,848 are selected.

| Class | Cases | Reason |
| --- | ---: | --- |
| `undocumented-file` | 336000 | Files `0F*`, `63`, `66`, `67`, `D6`, `F6.1`, `F7.1`, `C0`-`D3` `.6` and `FF.7`: undocumented forms stay unsupported. |
| `v20-rep-prefix` | 16223 | Prefix `64` or `65` is the V20 REPC or REPNC. |
| `accepted-fpo1-register` | 19998 | `D8`-`DF` with mod=11 runs with no effect by project decision and is not a documented cell. |
| `undocumented-reg-field` | 27441 | `8C` reg 4-7, `8E` reg 1 and 4-7, `C6` and `C7` reg 1-7 are undocumented. |
| `accepted-d4d5-immediate` | 19921 | `D4` and `D5` with a second byte other than `0A` run by project decision and are not documented cells. |
| `shift-count-above-31` | 69757 | The V20 does not mask the shift count. |
| `shift-count-0` | 959 | For `/4 /5 /7` the V20 leaves every flag, and the V30MZ sets SF, ZF and PF from the value. |
| `daa-af-high` | 123 | `27` and `2F` with AF=1, CF=0 and AL `9A`-`9F`: the V20 skips the `60` adjust (64 cases for `27`, 59 for `2F`). |
| `idiv-min-by-zero` | 0 | The most negative value divided by zero returns a result on the V30MZ. The corpus holds no such case. |
| `budget-string-ram` | 11813 | String cases with more than 24 RAM entries, before and after together. Left out for size. |
| `budget-enter-level` | 1745 | `C8` with a level above 3, except one level-31 case. Left out for size. |

The `shift-count-0`, `daa-af-high` and `idiv-min-by-zero` rules rest on the
README of the WonderSwan CPU test (WSCpuTest) at commit `33e0d3b`. It has no
license, so only facts are used, restated here. The `DAA` rule is an inference
from its `DAS` section; in the corpus every `2F` case of the class gives the
original AL minus 6 (59 of 59) and no other `2F` case differs from the
combined-adjustment rule. All three are of medium confidence.

## Disagreements with the core

`tests/cpu-manifest.h` names the cases that fail today. Among these vectors
only one difference appears:

- **B4:** `PUSH SP` stores SP from after the decrement, and the core stores the
  value from before it. It covers every selected `54` case and the `FF /6` case
  with SP. Mapped to Phase 23.

B6, the value of AF after a shift count of zero, is mapped to Phase 22 and has
no case here: AF is ignored after a shift, and count-zero `/4 /5 /7` cases are
excluded.

Cases for forms still on the pending list in `tests/cpu-manifest.h` are kept.
The test requires each to report unsupported until its pending entry is removed.
