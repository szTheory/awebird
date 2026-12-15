# V30MZ hand vectors

`vectors.inc` holds original, hand-written CPU cases for behavior the project
checks itself. No expected value was taken from AweBird's core. The files here
contain no third-party code, text or data.

## Format

Each record is an ID, a flags mask, the registers before and after, the memory
before, the changed memory, the port accesses, a stored-flags address (0 for
none), the console model (`true` is SPHINX) and the halted state. The register
order is AX, CX, DX, BX, SP, BP, SI, DI, CS, DS, ES, SS, IP, FLAGS. A set mask
bit is compared and a clear bit is ignored. Both sides of a flags comparison
are given the V30MZ fixed bits, `F002`.

`sequences.inc` holds multi-step cases. A sequence record is a vector in the
positional form above, then designated extras: `steps` (the number of
`awb_cpu_step` calls, each of which must report nonzero clocks), `irq` (base,
status and enable port values, the step before which they are raised and the
step after which the status is zeroed, 0 meaning never), `last_clocks` (the
clocks the final step must report, 0 meaning unchecked) and `raw_flags` with
`check_raw_flags` (the stored flags word after the last step must equal it
exactly, with no mask and no fixed bits). The interrupt ports are 0B0 (base),
0B2 (status) and 0B4 (enable); lines `20`, `08`, `08` give vector `23`, whose
table entry is at `0008C`. Sequences print their own count and never mark a
documented cell as checked.

Cases start from CS=1000, IP=0100, DS=2000, ES=3000, SS=4000 and SP=1000, with
the other registers zero and flags `F002` unless a case says otherwise.

## Sources

- **Manual:** NEC V30MZ Preliminary User's Manual, Hardware, document
  A13761EJ1V1UM00, Appendix A Table A-1. It gives encodings, mnemonics and
  clocks. It does not define behavior, and the instruction semantics manual
  (U11301E) was not retrieved.
- **WSCpuTest:** the README of the WonderSwan CPU test at commit `33e0d3b`,
  which reports hardware observations. It has no license, so only facts are
  used, restated here. The test was not run.
- **ws-test-suite:** the WonderSwan test suite by Adrian "asie" Siekierka,
  repository asiekierka/ws-test-suite at commit
  `7dfa0e2e869d08386b685d6a56df0bcfaf181b47`, MIT-style license. Its license
  text is kept verbatim in `LICENSE.ws-test-suite` (SHA-256
  `266d82632cf7ed13f791b599ef6839d3c525f9f6eecfbe36e61dd1f01e77ca38`, fetched once from that
  commit and compared before it entered the tree). Only expectations such as stacked
  IPs are restated here as facts; no assembly text or test source is copied. The suite
  does not state whether its expectations were measured on hardware.
- **8086 family:** the usual meaning of the mnemonic on 8086-compatible CPUs.
  No V30MZ-specific source was consulted for that behavior.

| ID | Expected behavior | Source | Confidence |
| --- | --- | --- | --- |
| `hand/shl-count0` | A count of zero sets SF, ZF and PF from the value, keeps CF and, with AF clear in the input, leaves AF clear; OF follows the formula on the unchanged value. All flags compared. | Encoding: manual. Flags: WSCpuTest. | MEDIUM |
| `hand/shr-count0` | As above, for SHR. | Encoding: manual. Flags: WSCpuTest. | MEDIUM |
| `hand/sar-count0` | As above, for SAR. | Encoding: manual. Flags: WSCpuTest. | MEDIUM |
| `hand/daa-9a-af` | AL=`9A` with AF set adds `06` and `60`; OF stays clear. All flags compared. | Encoding: manual. The WSCpuTest DAS section says AL > `99` is compared first and describes DAA as the same calculation, so applying that order to DAA is an inference. | MEDIUM |
| `hand/hlt` | The CPU halts with IP past the one-byte instruction. | Encoding and name: manual. Behavior: 8086 family. | MEDIUM |
| `hand/out-dx-al` | Writes AL to the port in DX. | Encoding: manual. Behavior: 8086 family. | MEDIUM |
| `hand/mov-moffs-al` | Writes AL to the direct address in DS. | Encoding: manual. Behavior: 8086 family. | MEDIUM |
| `hand/rep-stosb` | Stores AL three times at ES:DI and leaves CX zero. | Encoding: manual. Behavior: 8086 family. | MEDIUM |
| `hand/inc-ax` | INC of `7FFF` sets OF, SF, AF and PF and keeps CF. | Encoding: manual. Behavior: 8086 family. | MEDIUM |
| `hand/daa-7a-of` | AL=`7A` adjusts to `80` and sets OF, as the single addition of the combined constant would. | Encoding: manual. OF: WSCpuTest. | MEDIUM |
| `hand/daa-fa-original-al` | AL=`FA`, AF and CF clear: low and high both come from the original AL, so AL becomes `60` with AF and CF set, OF clear (`F017`). | Encoding: manual. Rule: DAA original-AL rule; the V20 data supports the combined constant in all 9,936 admitted cases. | MEDIUM |
| `hand/daa-7f-cf-of` | AL=`7F` with CF set becomes `E5`, AF and CF set, OF set because 127 plus 102 overflows as one add (`F893`). | Same. | MEDIUM |
| `hand/daa-cf-in` | AL=`00` with CF set becomes `60`: CF set, AF clear, OF clear, PF set (`F007`). | Same. | MEDIUM |
| `hand/mulu-aswan` | MULU clears AF, PF and SF, and clears ZF on ASWAN. | Encoding: manual. Flags: WSCpuTest. | MEDIUM |
| `hand/mulu-sphinx` | MULU clears AF, PF and SF, and sets ZF on SPHINX. | Encoding: manual. Flags: WSCpuTest. | MEDIUM |
| `hand/mulu-ff-aswan`, `hand/mulu-ff-sphinx` | MUL BL on AL=`FF`, BL=`02` gives `01FE`; CF and OF set, AF PF SF cleared (input has every status flag set), ZF cleared on ASWAN (`F803`) and set on SPHINX (`F843`). | Encoding: manual. Flags and the model split: WSCpuTest ("allways cleared on ASWAN and allways set on SPHINX"), a single-source fact. | MEDIUM |
| `hand/mulu-w-zero-low-aswan`, `hand/mulu-w-zero-low-sphinx` | MUL BX on `1000` times `0010` gives AX `0000`, DX `0001`; CF and OF set, ZF cleared on ASWAN although AX is zero and set on SPHINX. | Same. | MEDIUM |
| `hand/imul-b-fits-*`, `hand/imul-b-overflow-*`, `hand/imul-w-fits-*` | IMUL clears AF, PF and SF and always sets ZF, on both console models (recorded once per model). CF and OF show whether the upper half is the sign extension of the lower half: `03*04` fits (`F042`), `80*02` gives `FF00` and does not (`F843`), `0003*FFFD` gives `FFFF:FFF7` and fits. | Encoding: manual. CF and OF: manual pp.27-28. Other flags: WSCpuTest. | MEDIUM |
| `hand/imul-6b-fits`, `hand/imul-6b-overflow` | `6B C0 7F` (IMUL AX,AX,7Fh) of `0100` gives `7F00` with CF and OF clear and of `0200` gives `FE00` with CF and OF set. Only CF, OF, TF, IF and DF are compared (mask `0F01`): no source states SF, ZF, AF or PF for `69` and `6B`. | Encoding: manual. CF and OF: manual pp.27-28. | MEDIUM |
| `hand/shl-cl2-of` | For a count above one, OF is CF xor the top bit of the result. All flags compared. | Encoding: manual. OF: WSCpuTest. | MEDIUM |
| `hand/shl-count0-af-of` | SHL AL,CL with CL=0, AL=`80`, AF set: SF set, CF kept, AF cleared, OF = CF xor top bit = 1 (`F882`). | Encoding: manual Table A-1. Count-zero rules: WSCpuTest, an unverified default. | LOW to MEDIUM |
| `hand/shr-count0-af-of` | SHR AL,CL with CL=0, AL=`40`, CF and AF set: CF kept, AF cleared, OF = top bit xor next lower bit = 1 (`F803`). | Same. | LOW to MEDIUM |
| `hand/rol-count0-of` | ROL AL,CL with CL=0, AL=`C0`, AF set: AF, SF, ZF and PF untouched, OF = CF xor top bit = 1 (`F812`). | Same. | LOW to MEDIUM |
| `hand/rol-cl2-of` | ROL `20` by 2 gives `80`, CF 0, OF 1. | Encoding: manual. OF formula: WSCpuTest. | MEDIUM |
| `hand/ror-cl2-of` | ROR `02` by 2 gives `80`, CF 1, OF = 1 xor bit 6 (0) = 1. | Same. | MEDIUM |
| `hand/shl-cl33-as-1` | A count of 33 masks to 1: SHL `40` gives `80`, OF 1. | Count mask: 8086 family and WSCpuTest. | MEDIUM |
| `hand/shl-cl32-as-0` | A count of 32 masks to 0: `C0` kept, SF and PF set, OF 1. | Count mask and count-zero rules as above. | LOW to MEDIUM |
| `hand/shl-mem-cl3-of` | SHL byte [BX] by 3 on `21` gives `08`, CF 1, OF 1, written back. | Encoding: manual. OF formula: WSCpuTest. | MEDIUM |
| `hand/rcl-cl2-of`, `hand/rcr-cl2-of` | RCL `41` by 2 gives `04` with CF 1, OF 1; RCR `03` by 2 gives `80` with CF 1, OF 1. | Encoding: manual. OF formulas: WSCpuTest. | MEDIUM |
| `hand/rcl-cl9-of`, `hand/rcr-cl9-of` | A count of 9 on a byte is a full turn of the nine-bit ring: the value and CF return, OF follows the formula (1 for RCL `81`, 1 for RCR `40`). | Same. | MEDIUM |
| `hand/push-sp` | PUSH SP stores the value SP has after the decrement. | Encoding: manual. Stored value: WSCpuTest. | MEDIUM |
| `hand/push-sp-ff` | `FF F4` (FF /6 with the register SP) stores the same decremented value: SP `1000` stores `0FFE`, IP `0102`. | Encoding: manual. Stored value: V20 hardware corpus (HIGH for the V20) and WSCpuTest facts. | MEDIUM |
| `hand/push-sp-wrap` | PUSH SP with SP `0001` stores `FFFF`; the word is written at SS:FFFF and wraps inside the segment to SS:0000. | Stored value as above; the wrap is written arithmetic. | MEDIUM |
| `hand/pop-rm-bp-disp` | `8F 46 04` (POP [BP+4]) with BP `0200`: the word `1234` from SS:SP is stored at SS:0204 (bytes `34 12`, BP-based addresses use SS), SP rises to `1002`, IP `0103`. | Encoding and clocks: manual Table A-1 (POP mem16). Memory form: V20 hardware corpus. | HIGH for the V20, MEDIUM for the V30MZ |
| `hand/pop-sp-8f` | `8F C4` (POP SP) ends with SP equal to the popped word `5678`, not the incremented `1002`. | Encoding: manual. Result: WSCpuTest (POP SP loads SP from the stack location), facts only; the manual is silent. | MEDIUM |
| `hand/pop-rm-reg` | `8F C1` (POP CX) loads CX with `1234` and adds 2 to SP; nothing is written. No V20 corpus case covers the register form. | Encoding and clocks: manual Table A-1 (POP reg16). | MEDIUM |
| `hand/pop-rm-override` | `26 8F 07` (POP ES:[BX]) with BX `0010`: the word goes to linear `30010`, the source stays SS:SP, IP `0103`. | Encoding: manual. Override rule: written arithmetic. | MEDIUM |
| `hand/pop-rm-overlap` | `8F 46 02` with BP equal to SP `1000`: the word `ABCD` is read before it is written to SS:1002 (bytes `CD AB`). | Encoding: manual. Order: written arithmetic. | MEDIUM |
| `seq/clock-pop-rm-mem`, `seq/clock-pop-rm-reg` | The last step costs 3 clocks for the memory form and 1 for the register form. | Manual Table A-1; WSdev agrees. | MEDIUM |
| `hand/enter-0`, `hand/enter-1`, `hand/enter-2` | `ENTER` (`C8`) at levels 0, 1 and 2: BP is pushed, levels above 1 copy level-1 words from SS:BP-2i, level 1 and above push the frame pointer, BP becomes the frame pointer and SP drops by the size (`0FF6`, `0FF8`, `0FFA`). | Sequence: manual Table A-1 (PREPARE). Levels 0 to 31 checked by hand against the V20 hardware corpus. | HIGH for the V20, MEDIUM for the V30MZ |
| `hand/enter-31` | Level 31 copies thirty words (`0100+i` from SS:(0200-2i) to SS:(0FFE-2i)) and then pushes the frame pointer `0FFE` at `40FC0`; BP `0FFE`, SP `0FC0`. | As above, the V20 level 31 case. | HIGH for the V20, MEDIUM for the V30MZ |
| `hand/enter-32`, `hand/enter-33`, `hand/enter-255` | Only the lower five bits of the level are valid: levels 32, 33 and 255 give the results of levels 0, 1 and 31. The V20 corpus stops at level 31, so this mask rests on the manual (V30MZ versus V30HL table) alone. | Manual only for levels above 31. | MEDIUM-HIGH for what the manual says, MEDIUM for hardware |
| `hand/enter-wrap` | BP `0000` copies from SS:FFFE (the 16-bit wrap of BP-2): the pushed words are `0000`, `7777`, `0FFE`. | Written 16-bit arithmetic on the manual sequence. | MEDIUM |
| `hand/enter-size-wrap` | A frame size of `FFFF` subtracts in 16 bits: SP `0FFE` becomes `0FFF`. | Written 16-bit arithmetic. | MEDIUM |
| `hand/ins-b` | `INSB` (`6C`) with DX `0012`, DI `0200` reads port `0012` and stores the byte at ES:DI (`30200`); DI `0201`, IP `0101`, no flag change. The flat bus answers every port read with `FF`, so the byte order of a word read cannot be told apart by these vectors. | Encoding and clocks: manual Table A-1 (INM) and WSdev. Behavior: V20 hardware corpus; expected values written by hand. | HIGH for the V20, MEDIUM for the V30MZ clock |
| `hand/ins-b-df` | With DF set the same `INSB` stores at `30200` and DI falls to `01FF`. | Manual (direction flag); written arithmetic. | MEDIUM |
| `hand/ins-override-ignored` | `2E 6C`: a segment override does not move the destination of `INSB`, which stays ES:DI; IP `0102`. | Manual (the destination is the DS1 segment); V20 corpus agrees. | MEDIUM |
| `hand/ins-w`, `hand/ins-w-df` | `INSW` (`6D`) reads ports `0012` then `0013` and stores the word at ES:DI (`30200`); DI `0202` (`01FE` with DF). The flat bus answers FF, so the byte order of a word read is not separable here. | Manual Table A-1 (INM); V20 hardware corpus; written arithmetic. | HIGH for the V20, MEDIUM for the V30MZ |
| `hand/ins-wrap` | `INSW` with DI `FFFF` stores the low byte at `3FFFF` and the high byte at `30000` (the wrap stays inside ES); DI `0001`. | Written 16-bit arithmetic. | MEDIUM |
| `hand/ins-port-wrap` | `INSW` with DX `00FF` reads port `00FF` then `0000`: the port number is the low byte of DX and the second port wraps in 8 bits, the rule `IN AX,DX` and `OUT DX,AX` already use. An unverified default. | No source states it. | MEDIUM, unverified |
| `hand/outs-b`, `hand/outs-w` | `OUTSB` (`6E`) writes the byte at DS:SI to port DX and `OUTSW` (`6F`) writes the low byte to DX then the high byte to DX+1; SI rises by 1 or 2. | Manual Table A-1 (OUTM); V20 hardware corpus. | HIGH for the V20, MEDIUM for the V30MZ |
| `hand/outs-override`, `hand/outs-df` | An `ES:` override moves the OUTS source to ES:SI (the INS destination cannot be overridden); DF makes SI fall. | Manual (OUTM names a source segment spec); V20 corpus; written arithmetic. | MEDIUM |
| `hand/rep-ins-cx0` | `F3 6C` with CX 0 does nothing and leaves IP `0102`; the empty repeat costs the same 2 clocks as the other REP string forms. | The existing REP rule; manual REP INM. | MEDIUM |
| `hand/grp82-add-80` | `82 C0 80` (`ADD AL,80`) with AX `0100` leaves AX `0180`, flags `F082`, IP `0103`: opcode `82` takes a byte immediate and does not sign-extend it. An implementation that treats `82` as `83` sign-extends `80` to `FF80` and leaves AX `0080`, so this vector tells the two apart. | Encoding: manual Table A-1 (the immediate group lists `82` with `s` fixed at 0 for AND, OR and XOR and a free `s` bit for ADD, ADDC, SUB, SUBC and CMP). Behavior: V20 hardware corpus (128 cases for `82`, run as real checks). | HIGH for the V20, MEDIUM for the V30MZ |
| `hand/grp82-or`, `hand/grp82-and`, `hand/grp82-xor` | `82 C8 0F` (`/1`), `82 E0 0F` (`/4`) and `82 F0 FF` (`/6`) behave as the `80` forms: AL `FF`, `0A` and `F0` with AH untouched (a sign-extended `FF` would flip AH in the XOR case); CF, OF and AF clear. | The members `/1 /4 /6` are accepted by decision (the manual lists `82` only for the other five); V20 hardware corpus; written arithmetic. | MEDIUM |
| `hand/grp82-cmp` | `82 F8 05` with AL `05`: ZF and PF set, AX unchanged. | Manual Table A-1; V20 corpus. | HIGH for the V20, MEDIUM for the V30MZ |
| `hand/grp82-mem` | `82 06 00 02 01` (`ADD byte [0200],01`) with `FF` at `20200`: the byte `00` is written back, CF ZF AF PF set, IP `0105`. | Manual Table A-1; V20 corpus; written arithmetic. | HIGH for the V20, MEDIUM for the V30MZ |
| `hand/wait`, `seq/clock-wait` | `9B` (WAIT, the manual's POLL) consumes one byte: IP `0101`, no register, flag or memory change, nothing raised; 9 clocks. | Manual Table A-1 (POLL samples the POLLB pin; 9 clocks); WSdev holds POLLB low; WonderSwan CPU Test sees no wait and no exception (facts only). | MEDIUM |
| `hand/fpo1-d8-mod1` | `D8 46 7F` (mod 1, one displacement byte): IP `0103`, nothing else changes, no memory access. | Manual Table A-1 (the FPO1 row prints a memory operand with displacement bytes, handled as a no-op, 1 clock); V20 hardware corpus (IP advances 3 for mod 1); WonderSwan CPU Test names no second byte. No V30MZ hardware datum exists for the memory form. | HIGH for the V20, MEDIUM for the V30MZ |
| `hand/fpo1-d9-mod2` | `D9 86 34 12` (mod 2, two displacement bytes): IP `0104`. A decoder that stops after the ModRM byte would run `34 12` as `XOR AL,12`, so this vector tells the two lengths apart. | The same three sources as above. | HIGH for the V20, MEDIUM for the V30MZ |
| `hand/fpo1-da-direct` | `DA 06 34 12` (mod 0 with rm 6, a direct address): IP `0104`. | The same three sources as above. | HIGH for the V20, MEDIUM for the V30MZ |
| `hand/fpo1-db-mod0` | `DB 07` (mod 0, no displacement): IP `0102`. | The same three sources as above. | HIGH for the V20, MEDIUM for the V30MZ |
| `hand/fpo1-es-override` | `26 D8 46 7F`: an `ES:` override before the escape changes nothing but the length, IP `0104`. | The same three sources as above. | MEDIUM |
| `hand/fpo1-reg-d8` to `hand/fpo1-reg-df` | `D8 C0`, `D9 C1`, `DA C2`, `DB C3`, `DC C4`, `DD C5`, `DE C6`, `DF C7` (mod 3, accepted by decision): the escape consumes the ModRM byte only, IP `0102`, nothing else changes. These give each accepted mod 3 cell a behavior check. | Manual Table A-1 (FPO1 as a no-op); V20 hardware corpus (IP advances 2 for mod 3). No V30MZ datum for the register form. | MEDIUM |
| `seq/clock-fpo1` | `D8 C0` costs 1 clock. | Manual Table A-1 (FPO1, 1 clock). | MEDIUM |
| `seq/rep-insb`, `seq/rep-outsw` | One iteration per step: three `INSB` reads with CX falling to 0, and two `OUTSW` words written low byte then high byte to ports DX and DX+1; IP lands after the instruction. | Manual (REP INM, REP OUTM); written arithmetic. | MEDIUM |
| `seq/rep-ins-irq`, `seq/rep-outs-irq` | An IRQ raised before step 2 of `F3 6C` or `F3 6E` with CX 3 stacks the IP of the `F3` byte (`0100`) after one iteration, CX 2; 32 clocks. The interrupted-repeat rule of the other string forms; held, unverified. | ws-test-suite expectation for the string forms, restated; no source for INS or OUTS. | LOW, held, unverified |
| `F2` before `6C`-`6F` | Treated like `F3` (decision on REPNE, accepted and not listed; the manual lists only `REP INM` and `REP OUTM`). Probed as an accepted form. | Decision. | LOW |
| `seq/clock-enter-0`, `-1`, `-2`, `-31` | The last step costs 8, 14, 23 and 139 clocks (8 at level 0, 14 at level 1, 15 + 4 x level above that). The clock of a masked level above 31 uses the masked level (no source states it, LOW). | Manual Table A-1 and its long-instruction remark; WSdev agrees. | MEDIUM |
| `hand/pusha-sp` | PUSHA pushes AX CX DX BX SP BP SI DI and the fifth word is the original SP `1000`, not `0FFE`; SP ends `0FF0`. Guards the PUSH SP fix against leaking into PUSHA. | Encoding, order and stored SP: manual PUSHA description and V20 hardware corpus. | MEDIUM |
| `hand/int3` | `CC` enters vector 3: it pushes the flag image `F603` (stored `0603`), CS and the IP after the instruction, clears IF and TF, then loads IP and CS from 0000:000C. The stacked bytes are listed exactly. | Encoding and clocks: manual Table A-1. Sequence and flag image: manual p.57 and Figure 3-1. | MEDIUM for the pushed order, HIGH for the image |
| `hand/int-n` | `CD 21` enters vector `21h`: it pushes the flag image `F603` (stored `0603`), CS and the IP after the immediate byte (`0102`, not `0101`), clears IF and TF, then loads IP and CS from 0000:0084. The stacked bytes are listed exactly. | Encoding and clocks: manual Table A-1. Sequence and flag image: manual p.57 and Figure 3-1. | MEDIUM for the pushed order, HIGH for the image |
| `hand/into-clear` | `CE` with OF clear does nothing: IP is `0101`, SP and flags are unchanged and nothing is written. | Encoding and clocks: manual Table A-1. Condition: 8086 family. | MEDIUM |
| `hand/into-taken` | `CE` with OF set (stored `0A02`) enters vector 4 at 0000:0010 = 5000:0200 and pushes the image `FA02`, CS `1000` and IP `0101`; IF and TF clear. | Encoding and clocks: manual Table A-1. Sequence and image: manual p.57 and Figure 3-1. | MEDIUM for the order, HIGH for the image |
| `hand/rep-mov-imm`, `hand/repne-mov-imm` | `F3 B0 12` and `F2 B0 34` set AL, leave CX at 5 and end at `0103`: the repeat prefix is ignored before a non-string instruction. | Decision D2. STSWS and the ws-test-suite `REP DIV` case. | MEDIUM |
| `hand/lock-xchg` | `F0 87 06 20 05` still exchanges AX (`2222`) with the word `1111` at DS:0520. | Encoding: manual Table A-1. No V30MZ source for the effect beyond the manual's BUSLOCK entry. | LOW |
| `hand/pushf` | PUSHF pushes `F003` as bytes `03 F0` for a stored word `0003`: bits 15-12 and bit 1 come from the image, whatever the stored word holds. | Encoding and clocks: manual Table A-1. Image: manual Figure 3-1. | HIGH for the image |
| `hand/popf` | POPF of `0CD5` stores CF, PF, AF, ZF, SF, DF and OF and leaves SP two higher. The fixed bits are not taken from the word. | Encoding and clocks: manual Table A-1. Writable mask `0FD5`: manual Figure 3-1. | HIGH for the image, MEDIUM for the filter |
| `hand/das-9a-af` | DAS on AL=`9A` with AF set: low and high adjusts both apply, AL becomes `34`, AF CF OF set, PF clear (`F813`). OF is the signed overflow of the single subtraction of `66`. | Encoding and clock: manual Table A-1. Rule: WSCpuTest DAS section, facts only; the V20 data supports it where it compares OF. | MEDIUM |
| `hand/das-02-af` | DAS on AL=`02` with AF set: low only, AL becomes `FC`, AF SF PF set, CF and OF clear (`F096`). | Same. | MEDIUM |
| `hand/das-fa-original-al` | DAS on AL=`FA` with AF and CF clear: both nibble tests use the original AL, so the constant is `66` and AL becomes `94`, AF CF SF set, OF clear (`F093`). | Same. | MEDIUM |
| `hand/aaa-0a` | AAA on AX=`000A` (input OF and SF set): adjust, AX becomes `0100`, AF CF ZF PF set, SF and OF cleared (`F057`). | Encoding and clock: manual Table A-1. Rule: WSCpuTest AAA section, facts only. The V20 vectors compare CF and AF only, so SF ZF PF and OF are held by these hand vectors alone. | MEDIUM |
| `hand/aaa-05` | AAA on AX=`0105` (input OF and ZF set): no adjust, AX unchanged, AF CF ZF OF cleared, SF and PF set (`F086`). | Same. | MEDIUM |
| `hand/aaa-af-in` | AAA on AX=`0105` with AF set adjusts although AL is below 10: AX becomes `020B` (`F057`). | Same. | MEDIUM |
| `hand/aas-0a` | AAS on AX=`050A` (input OF and SF set): AX becomes `0404`, flags as AAA (`F057`). | Same, AAS section. | MEDIUM |
| `hand/aas-05` | AAS on AX=`0305` (input OF and ZF set): AX unchanged, `F086`. | Same. | MEDIUM |
| `hand/aad-16` | `D5 10` on AX=`0230`: AL=`30`+`02`*`10`=`50`, AH=`00`, PF set (`F006`). | Encoding: manual Table A-1. Flags: those of the 8-bit add that forms AL (WSCpuTest AAD section, facts only). The V20 vectors compare PF SF ZF only. | MEDIUM |
| `hand/aad-10-carry` | `D5 0A` on AX=`01FE`: `FE`+`0A`=`108`, AL=`08`, AH=`00`, CF and AF set from the add, PF clear (`F013`). | Same. | MEDIUM |
| `hand/aad-10-zero` | `D5 0A` on AX=`0A00` (input OF set): `0A`*`0A`=`64`, AX=`0064`, OF cleared by the add (`F002`). | Same. | MEDIUM |
| `hand/aad-0` | `D5 00` is legal: the product is zero, AL stays `34`, AH is cleared, AX=`0034` (`F002`). It never takes the divide error. | Same. | MEDIUM |
| `hand/aam-16` | `D4 10` on AL=`3C` gives AH=`03`, AL=`0C` (AX `030C`), PF set from AL, AF CF OF cleared from an input that has them set (`F006`). | Encoding: manual Table A-1. Flags: WSCpuTest. | MEDIUM |
| `hand/aam-10` | `D4 0A` on AL=`3C` gives AH=`06`, AL=`00`, ZF and PF set, AF CF OF cleared (`F046`). | Same. | MEDIUM |
| `hand/aam-0` | `D4 00` takes the divide error: vector 0 at `0000:0000` = `5000:0300`, stacked IP `0102` (the instruction after both bytes), stacked CS `1000`, AX unchanged, IF and TF cleared. The six status flags are hidden (mask `0700`, register row `hand/aam-0`) in the registers and in the stacked image. | Encoding: manual. Return address and flags: the next-instruction rule for divide errors (assumption A4); WSCpuTest says only that AX is not modified. | LOW (assumption A4) |
| `hand/div-b-ff-by-1` | `F6 F3` DIV BL on AX=`00FF` by 1: AL=`FF`, AH=`00`; remainder zero and quotient bit 0 set so ZF set, AF PF SF cleared (`F042`). CF and OF hidden (mask `07D4`, register rows `hand/div-` and `hand/idiv-`). | Encoding: manual Table A-1. Quotient, remainder, range and zero rules: Sacred Tech Scroll and WSCpuTest facts, checked against the V20 corpus. Flags: WSCpuTest. | MEDIUM |
| `hand/div-b-rem` | AX=`0064` by 7: AL=`0E`, AH=`02`, ZF clear (`F002`). | Same. | MEDIUM |
| `hand/div-b-q-even-r0` | AX=`0064` by `0A`: AL=`0A`, AH=`00`; remainder zero but quotient bit 0 clear so ZF is clear (`F002`). Separates the ZF formula from "ZF when the remainder is zero". | Flags: WSCpuTest. | MEDIUM |
| `hand/div-b-al-overlap` | `F6 F0` DIV AL on AX=`0005`: the divisor is read before AX is written, 5/5 gives AX=`0001`, ZF set (`F042`). | Operand order: design rule; arithmetic by hand. | MEDIUM |
| `hand/div-b-mem` | `F6 36 00 02` DIV byte [0200], byte 7 at DS:`0200`: AX=`020E` (`F002`); 16 clocks are held by `seq/clock-div-b-mem`. | Encoding: manual Table A-1. Quotient, remainder, range and zero rules: Sacred Tech Scroll and WSCpuTest facts, checked against the V20 corpus. Flags: WSCpuTest. | MEDIUM |
| `hand/div-b-bp-ss` | `F6 76 00` DIV byte [BP+0] with BP=`0300`: BP defaults to SS, so SS:`0300` (7) is the divisor and DS:`0300` (9) is not. | 8086 family. | MEDIUM |
| `hand/div-b-es-override` | `26 F6 36 00 02`: the ES prefix applies to the memory operand (7 at ES:`0200`, 9 at DS:`0200`). | 8086 family. | MEDIUM |
| `hand/fault-div-b-100` | DIV BL, AX=`0100` by 1: the quotient `100h` does not fit a byte. Divide error through vector 0 at `5000:0300`, stacked IP `0102` (after the DIV), CS `1000`, AX and BX unchanged. The six status flags are hidden in the registers and the stacked image (mask `0700`, register row `hand/fault-`). | Range rule: Sacred Tech Scroll, V20 corpus. Return address: see "Divide error entry". | MEDIUM |
| `hand/fault-div-b-ffff-by-ff` | AX=`FFFF` by `FF` is 257 (`101h`): divide error. | Same. | MEDIUM |
| `hand/fault-div-b-zero` | BL=0: divide error, AX=`1234` unchanged. | Same, and WSCpuTest (AX is not modified). | MEDIUM |
| `hand/fault-div-b-ah` | `F6 F4` DIV AH on AX=`0305`: divisor 3, `0305h`/3 = 257: divide error. | Same. | MEDIUM |
| `hand/idiv-b-m7-by-2` | `F6 FB` IDIV BL on AX=`FFF9` (-7) by 2: quotient -3 (`FD`), remainder -1 (`FF`), AX=`FFFD`; SF set, PF clear, ZF clear, AF cleared (`F082`); mask `07D4` (register row `hand/idiv-`: CF and OF hidden). | Encoding: manual Table A-1. Range and zero rules: Sacred Tech Scroll and WSCpuTest facts, checked against the V20 corpus. Flags: WSCpuTest. | MEDIUM |
| `hand/idiv-b-127` | AX=`00FE` by 2: AL=`7F`, AH=`00` (`F002`). | Same. | MEDIUM |
| `hand/idiv-b-m127` | AX=`FF02` (-254) by 2: quotient -127 (`81`), AX=`0081`, SF and PF set (`F086`). | Same. | MEDIUM |
| `hand/idiv-b-zero-quot` | AX=`0001` by 5: quotient 0, remainder 1, AX=`0100`, ZF and PF set from AL (`F046`). | Same. | MEDIUM |
| `hand/idiv-b-mem` | `F6 3E 00 02` IDIV byte [0200], byte 2 at DS:`0200`, AX=`FFF9`: AX=`FFFD` (`F082`). | Same. | MEDIUM |
| `hand/fault-idiv-b-128` | AX=`0100` by 2: quotient +128 is above +127, divide error (mask `0700`, register row `hand/fault-`), AX unchanged. | Range rule: Sacred Tech Scroll, V20 corpus. | MEDIUM |
| `hand/fault-idiv-b-m128` | AX=`FF00` (-256) by 2: quotient -128 faults. The boundary is held: the V20 corpus has one byte case, no hardware measurement was run. | Sacred Tech Scroll, V20 corpus (one case). | MEDIUM |
| `hand/fault-idiv-b-m129` | AX=`FEFE` (-258) by 2: quotient -129, divide error. | Same. | MEDIUM |
| `hand/fault-idiv-b-min-by-m1` | AX=`8000` by `FF` (-1): +32768, divide error; the core divides in 64 bits so the host never sees INT_MIN / -1 in a narrow type. | Same. | MEDIUM |
| `hand/fault-idiv-b-zero` | BL=0, AX=`0005`: divide error. | Same. | MEDIUM |
| `hand/minzero-idiv-b` | AX=`8000` by a zero byte divisor does not fault: AX=`0081`. Status flags hidden (mask `0700`, register row `hand/minzero-`). The pinned V20 corpus has no such case. | WSCpuTest. | LOW |
| `hand/idiv-w-m7-by-2` | `F7 FB` IDIV BX on DX:AX=`FFFFFFF9` (-7) by 2: AX=`FFFD`, DX=`FFFF`; remainder nonzero so ZF clear, AF PF SF cleared (`F002`). | Encoding: manual Table A-1. Range and zero rules: Sacred Tech Scroll and WSCpuTest facts, checked against the V20 corpus. Flags: WSCpuTest. | MEDIUM |
| `hand/idiv-w-32767` | DX:AX=`0000FFFE` by 2: AX=`7FFF`, DX=`0000`, ZF set (`F042`). | Same. | MEDIUM |
| `hand/idiv-w-m32767` | DX:AX=`FFFF0002` (-65534) by 2: AX=`8001`, DX=`0000`, ZF set (`F042`). | Same. | MEDIUM |
| `hand/idiv-w-mem` | `F7 3E 00 02` IDIV word [0200], word 2 at DS:`0200`, DX:AX=`FFFFFFF9`: AX=`FFFD`, DX=`FFFF` (`F002`). | Same. | MEDIUM |
| `hand/fault-idiv-w-32768` | DX:AX=`00010000` by 2: +32768, divide error. | Range rule: Sacred Tech Scroll. | MEDIUM |
| `hand/fault-idiv-w-m32768` | DX:AX=`FFFF0000` by 2: -32768 faults. Unverified default: Sacred Tech Scroll only, the V20 corpus has no word case. | Sacred Tech Scroll only. | MEDIUM-LOW |
| `hand/fault-idiv-w-m32769` | DX:AX=`FFFEFFFE` (-65538) by 2: -32769, divide error. | Range rule. | MEDIUM |
| `hand/fault-idiv-w-min-by-m1` | DX:AX=`80000000` by `FFFF` (-1): +2147483648, divide error, no undefined behavior in the host. | Same. | MEDIUM |
| `hand/fault-idiv-w-zero` | BX=0: divide error. | Same. | MEDIUM |
| `hand/minzero-idiv-w` | DX:AX=`80000000` by a zero word divisor does not fault: DX=`0000`, AX=`8001`. Status flags hidden (mask `0700`). No V20 case. | WSCpuTest. | LOW |
| `hand/div-w-ffff-by-1` | `F7 F3` DIV BX on DX:AX=`0000FFFF` by 1: AX=`FFFF`, DX=`0000`; ZF set, AF PF SF cleared (`F042`). CF and OF hidden (mask `07D4`, register row `hand/div-`). | Encoding: manual Table A-1. Range and zero rules: Sacred Tech Scroll and WSCpuTest facts, checked against the V20 corpus. Flags: WSCpuTest. | MEDIUM |
| `hand/div-w-rem` | DX:AX=`00010000` by 3: AX=`5555`, DX=`0001`, ZF clear (`F002`). | Same. | MEDIUM |
| `hand/div-w-mem` | `F7 36 00 02` DIV word [0200], word 7 at DS:`0200`, DX:AX=`00000064`: AX=`000E`, DX=`0002` (`F002`). | Same. | MEDIUM |
| `hand/fault-div-w-10000` | DX:AX=`00010000` by 1: quotient `10000h`, divide error, DX and AX unchanged (mask `0700`). | Range rule: Sacred Tech Scroll, V20 corpus. | MEDIUM |
| `hand/fault-div-w-zero` | BX=0: divide error, DX:AX unchanged. | Same, and WSCpuTest. | MEDIUM |
| `hand/fault-div-w-dx` | `F7 F2` DIV DX with DX=`0001` AX=`0000`: the divisor is DX, so `00010000h`/1 faults; the divisor is read before DX is written. | Same. | MEDIUM |
| `hand/bound-in-range` | `62 06 00 02` BOUND AX,[0200], bounds `[0001, 000A]` at DS:`0200`, AX=`0005`: no register, flag or memory change, IP `0104` (mask `0FD5`). | Encoding: manual Table A-1. Range rule: Sacred Tech Scroll, WSCpuTest facts, V20 corpus. | MEDIUM |
| `hand/bound-below` | Same bounds, AX=`0000`: vector 5 is taken at `5000:0300`; the stacked IP is `0104` (the instruction after the BOUND), CS `1000`, flags `FAD7`; IF and TF cleared. | Return address: V20 data (see "BOUND"); the manual is silent. | MEDIUM |
| `hand/bound-above` | Same bounds, AX=`000B`: vector 5 is taken, stacked IP `0104`. | Same. | MEDIUM |
| `hand/bound-lower-eq` | BOUND AX,[0200], bounds `[0001, 000A]`, AX=`0001`: equal to the lower bound is in range; nothing changes. | Range rule: Sacred Tech Scroll, V20 corpus. | MEDIUM |
| `hand/bound-upper-eq` | Same bounds, AX=`000A`: equal to the upper bound is in range. | Same. | MEDIUM |
| `hand/bound-negative-in` | Bounds `[FFFB, 000A]` (-5 to 10), AX=`FFFF` (-1): in range; an unsigned compare would fault. Mutation check: an unsigned compare in a scratch copy fails this vector. | "comparison of values are done with signed values" (WSCpuTest README, a fact restated), Sacred Tech Scroll. | MEDIUM |
| `hand/bound-negative-below` | Same bounds, AX=`FFFA` (-6): below the lower bound, vector 5 taken, stacked IP `0104`. | Same. | MEDIUM |
| `hand/bound-lower-gt-upper` | Bounds `[000A, 0001]` (lower above upper), AX=`0005`: below the lower bound, taken; an inverted range is always out of range. | Same; follows from the two compares. | MEDIUM |
| `hand/bound-reg-bx` | `62 1E 00 02` BOUND BX,[0200], AX=`0005` in range and BX=`0020` out of range: taken, so the ModRM reg field names the operand. | Encoding: manual Table A-1 (CHKIND reg16, mem32). | MEDIUM |
| `hand/bound-bp-ss` | `62 46 00` BOUND AX,[BP+0], BP=`0300`: the BP base defaults to SS, so the in-range bounds at SS:`0300` (`40300`) apply, not the out-of-range bounds at DS:`0300` (`20300`). Not taken, IP `0103`. | Default segment rule shared with the other ModRM forms (manual). | MEDIUM |
| `hand/bound-es-override` | `26 62 06 00 02` ES: BOUND AX,[0200]: in-range bounds at ES:`0200` (`30200`) win over the out-of-range bounds at DS:`0200`. Not taken, IP `0105`. | Segment prefix rule (manual). | MEDIUM |
| `hand/bound-offset-wrap` | `62 06 FE FF` BOUND AX,[FFFE]: lower bound from `2FFFE-2FFFF`, upper bound from offset `0000` (linear `20000`), not `30000`; AX=`0005`, not taken. | Same 16-bit offset rule as LES in this core; manual silent on the wrap. | LOW to MEDIUM |

### Sequences

| ID | Expected behavior | Source | Confidence |
| --- | --- | --- | --- |
| `seq/hlt-if0-stays-halted` | `F4` with IF clear halts; an IRQ line raised afterwards changes nothing: IP stays `0101`, SP is unchanged, nothing is written and each step costs one clock. | Encoding: manual Table A-1. The behavior is the project's current one, held on purpose (see below). | LOW as a statement about hardware |
| `seq/hlt-if1-irq-wakes` | `F4` with IF set, then an IRQ line: one step enters vector `23` with IP `0101` and CS `1000` stacked, 32 clocks, halted cleared, IF and TF clear. The stacked flags word is compared masked here; its exact image is asserted by `seq/irq-entry-image`. | Encoding: manual Table A-1. Entry sequence: manual p.57. | MEDIUM |
| `seq/hlt-if1-iret-resumes` | The same with a handler of one `CF` (IRET): the program resumes at `0101`, runs the NOP and ends at `0102` with IF set. | Encoding: manual Table A-1. Return: 8086 family. | MEDIUM |
| `seq/irq-entry-image` | A hardware IRQ with stored flags `0202` pushes the flag image `F202` (bytes `02 F2`), then CS and IP, clears IF and TF, costs 32 clocks and loads vector `23`. | Image: manual Figure 3-1. Entry sequence and clocks: manual p.57 and Table 5-1. | HIGH for the image, MEDIUM for the order |
| `seq/irq-vector-index` | Status and enable `05` enter vector `22` (the highest set bit wins), entry at `00088`. | Existing core rule; vector number is base OR bit. | MEDIUM |
| `seq/iret-pushf-image` | IRET pops flags `F0FF`; a following PUSHF pushes exactly `F0D7` (bytes `D7 F0`). | Image and writable mask `0FD5`: manual Figure 3-1. | MEDIUM |
| `seq/popf-pushf-image` | POPF of `F0FF` then PUSHF pushes exactly `F0D7`. | As above. | MEDIUM |
| `seq/popf-raw-flags`, `seq/popf-raw-flags-bit1` | After POPF the stored flags word is `(word & 0FD5) \| 2`: `00D7` for `F0FF`, `0002` for `0000`. Checked on the raw stored word, because every other observer masks it. | Manual Figure 3-1 and the project flag decisions. | MEDIUM |
| `seq/iret-raw-flags`, `seq/iret-raw-flags-bit1` | The same two raw expectations after IRET. | As above. | MEDIUM |
| `seq/irq-then-iret` | A hardware entry, a handler of one IRET, and a return to the saved IP with IF set, 10 clocks for the IRET. | Encoding and clocks: manual Table A-1. | MEDIUM |
| `seq/int-n-iret` | `INT 21h`, a handler of one `IRET` at 5000:0200, then the program resumes at `0102` (the byte after the operand) with the original flags `0603` and SP `1000`; the `IRET` step costs 10 clocks. | Encoding and clocks: manual Table A-1. Return: 8086 family. | MEDIUM |
| `seq/clock-int3` | `CC` costs 9 clocks. | Manual Table A-1. | HIGH |
| `seq/clock-int-n` | `CD n` costs 10 clocks. | Manual Table A-1. | HIGH |
| `seq/clock-das` | `2F` costs 10 clocks. | Manual Table A-1. | HIGH |
| `seq/clock-aaa` | `37` costs 9 clocks. | Manual Table A-1. | HIGH |
| `seq/clock-aas` | `3F` costs 9 clocks. | Manual Table A-1. | HIGH |
| `seq/clock-aad` | `D5 10` costs 6 clocks. | Manual Table A-1. | HIGH |
| `seq/clock-aam` | `D4 0A` costs 17 clocks. | Manual Table A-1. | HIGH |
| `seq/aam-0-entry` | `D4 00` with an interrupt table entry for vector 0 at `5000:0300`: one step enters the handler, the stack holds the flags image, CS `1000` and IP `0102`, and the step reports 25 clocks. Status flags hidden, as in `hand/aam-0`. | Entry sequence and clocks: manual Table 5-1 and p.57 for the interrupt entry; the return address and the 25-clock cost for a divide error are assumption A4. | LOW (assumption A4) |
| `seq/clock-div-b-reg` | `F6 F3` DIV BL costs 15 clocks. | Manual Table A-1. | HIGH |
| `seq/clock-div-b-mem` | `F6 36 00 02` DIV byte [0200] costs 16 clocks. | Manual Table A-1. | HIGH |
| `seq/div-error-ip` | `F6 F3` with BL=0: one step enters the handler at `5000:0300`; the stack holds the flags image, CS `1000` and IP `0102`; the step reports 25 clocks. Status flags hidden, as in `hand/fault-`. | Entry clocks: manual Table 5-1. Return address and the 25-clock cost for a divide error: assumption A4. | MEDIUM-LOW |
| `seq/clock-idiv-b-reg` | `F6 FB` IDIV BL costs 17 clocks. | Manual Table A-1. | HIGH |
| `seq/clock-idiv-b-mem` | `F6 3E 00 02` IDIV byte [0200] costs 18 clocks. | Manual Table A-1. | HIGH |
| `seq/clock-idiv-w-reg` | `F7 FB` IDIV BX costs 24 clocks. | Manual Table A-1. | HIGH |
| `seq/clock-idiv-w-mem` | `F7 3E 00 02` IDIV word [0200] costs 25 clocks. | Manual Table A-1. | HIGH |
| `seq/clock-div-w-reg` | `F7 F3` DIV BX costs 23 clocks. | Manual Table A-1. | HIGH |
| `seq/clock-div-w-mem` | `F7 36 00 02` DIV word [0200] costs 24 clocks. | Manual Table A-1. | HIGH |
| `seq/clock-iret` | `CF` costs 10 clocks. | Manual Table A-1. | HIGH |
| `seq/clock-into-clear` | `CE` with OF clear costs 6 clocks. | Manual Table A-1. | HIGH |
| `seq/clock-into-taken` | `CE` with OF set costs 13 clocks. | Manual Table A-1. | HIGH |
| `seq/clock-lock-nop` | `F0 90` costs 1 + 3 = 4 clocks: LOCK is one clock, NOP three. | Manual Table A-1. | HIGH for each part |
| `seq/clock-rep-mov-imm` | `F3 B0 12` costs 1 clock, the Table A-1 figure for MOV r8,imm8 (B0-BF). REP adds none, the project's replay-neutral choice; the figure is the manual's, not the core's. | Manual Table A-1 (Phase 20 research, row B0-BF). | MEDIUM |
| `seq/clock-pushf` | `9C` costs 2 clocks. | Manual Table A-1. | HIGH |
| `seq/clock-popf` | `9D` costs 3 clocks. | Manual Table A-1. | HIGH |
| `seq/trap-popf-nop` | `POPF` of `0100` sets TF; the NOP after it runs and then vector 1 is taken with the IP after that NOP (`0102`) stacked, not the IP after the `POPF`. The image is `F102`, the entry costs 25 clocks and TF and IF are clear in the handler. | Manual 5.2, Table 5-1 and p.57. WSdev interrupts page. ws-test-suite `brk_delay_on_popf` (restated as a fact). WSCpuTest `testTrap` reports the same. | MEDIUM |
| `seq/trap-iret-nop` | `IRET` that restores TF is not itself trapped; the NOP after the return is, with stacked IP `0111` and image `F102`. | As above. | MEDIUM |
| `seq/trap-popf-sti` | `POPF` sets TF, `STI` runs, then the trap is taken after the `STI` (stacked IP `0102`, image `F302`): `STI` does not delay a trap. | As above. | MEDIUM |
| `seq/trap-int-n-clears-tf` | With TF set, `INT 21h` clears TF, so no trap follows the `INT`, the handler's NOP or its `IRET`; the NOP after the return is trapped (stacked IP `0103`, image `F102`). | Manual 5.2 (software entries and interrupt entry clear TF) and p.57. | MEDIUM |
| `seq/trap-es-prefix` | With TF set, `26 90` is one instruction; the trap follows it with stacked IP `0102`. | Manual 5.2 (prefixes are part of their instruction). | MEDIUM |
| `seq/trap-mov-ss-no-trap` | `MOV SS,AX` with TF set suppresses the trap that would follow it; the next instruction is trapped, with one frame. | Manual 5.3 and Table 5-1. WSdev. | MEDIUM |
| `seq/trap-pop-ss-no-trap` | The same for `POP SS`. | As above. | MEDIUM |
| `seq/trap-popf-sti-irq-pending` | `POPF` sets TF, then `STI` opens the IRQ window with an IRQ pending: the trap is taken after the `STI` (stacked IP `0102`, image `F302`, 25 clocks) and the IRQ is held back: a trap is not delayed by `STI`. | WSdev. ws-test-suite `brk_no_delay_on_popf_sti` (restated). | MEDIUM |
| `seq/irq-before-trap` | TF and an IRQ both pending: the IRQ is taken first (IP `0101`, image `F302`), entering it drops the pending trap, and after the handler's `IRET` the NOP at `0101` is trapped with stacked IP `0102`, 25 clocks. | Decision D7 (IRQ before trap). Manual Table 5-1 priority. | MEDIUM |
| `seq/win-sti-nop`, `seq/win-sti-es-lodsw`, `seq/win-sti-lock-lodsw` | `STI` taking IF from 0 to 1 delays an IRQ by exactly one instruction, a prefixed one included (stacked IPs `0102`, `0103`, `0103`). | ws-test-suite `interrupt_timing` cases (restated). Manual 5.3. | MEDIUM |
| `seq/win-sti-sti`, `seq/win-sti-popf-if1`, `seq/win-iret-sti` | `STI` after `STI`, `POPF` after `STI` and `STI` after an IRET that set IF open no second window: the IRQ is taken right after the second instruction (stacked IPs `0102`, `0102`, `0111`). | ws-test-suite `interrupt_timing` cases (restated). | MEDIUM |
| `seq/win-popf-nop`, `seq/win-iret-nop` | `POPF` and `IRET` delay an IRQ by one instruction when they take IF from 0 to 1 (stacked IPs `0102`, `0111`; `IRET` ends at SP `1000`, `POPF` at `0FFC`). | Manual 5.3 and Table 5-1. | MEDIUM |
| `seq/win-sti-pop-ss-nop`, `seq/win-sti-mov-ss-nop` | `POP SS` and `MOV SS,AX` delay an IRQ by one instruction whatever IF was (stacked IPs `0103`, `0104`). | Manual 5.3. WSdev. | MEDIUM |
| `seq/win-sti-mov-ax-ss` | `MOV AX,SS` reads the register and opens no window (stacked IP `0103`). | Manual 5.3 (the list names loads, not reads). | MEDIUM |
| `seq/win-sti-pop-ds`, `seq/win-sti-mov-ds`, `seq/win-sti-pop-es`, `seq/win-sti-mov-es` | Loads of DS and ES do not delay an IRQ (D6): the IRQ is taken right after them. | Decision D6. The manual's lead sentence says "segment register" while its list and WSdev name SS only, and STSWS disagrees. | LOW |
| `seq/win-iret-if-already-1` | `IRET` with IF already 1 and a popped IF of 1 opens no window: the IRQ raised before step 2 stacks `0110`. | Decision D6 (the manual speaks of IF changing). | LOW |
| `seq/trap-rep-iteration` | With TF set, `F3 AA` and CX=3 run one iteration per step; the trap follows the first iteration with stacked IP `0100` (the first byte of the prefixed instruction), CX 2, 25 clocks. Held, unverified. | The research default; no source. | LOW, held, unverified |
| `seq/rep-es8-movsb-irq` | `F3`, eight `26` bytes and `A4` with CX=2: an IRQ raised before step 2 enters with stacked IP `0100`, the first prefix byte, after one iteration; 32 clocks. Held, unverified. | ws-test-suite `rep_es8_movsb_irq` expectation (restated; hardware basis unstated). The manual limits restorable prefixes to three, so more than three is unverified. | LOW, held, unverified |

DAS, AAA and AAS run in Phase 22; DAS shares one routine with DAA.

### Clock differences kept for replay neutrality

DAA takes 3 clocks in the core against 10 in manual Table A-1, and the MUL and IMUL memory forms take 5 against 4. They are kept so replay timing does not move.

`INS` takes 6 clocks and `OUTS` 7 in the core, as manual Table A-1 lists them (`INM`, `OUTM`). WSdev prints 5 for all four forms and says its 5 differs from the official datasheet; the manual figures are kept and the 5 is a documented gap, not used. `seq/clock-ins-b` and `seq/clock-outs-b` pin 6 and 7.

`WAIT` takes 9 clocks in the core, as the manual and WonderSwan CPU Test give it; WSdev prints 10. The 9 is kept and the 10 is a documented gap, not used. `seq/clock-wait` pins 9.

## Unverified defaults

Four behaviors are held by the core and by the sequences named below, and none has
a source that settles it. Each is LOW confidence, "held, unverified"; none is
described as verified anywhere in the repository.

| Item | Default held | Held by | Source status | Confidence |
| --- | --- | --- | --- | --- |
| TF with a REP string | One iteration runs per step, the trap follows each iteration and stacks the IP of the first byte of the prefixed instruction. | `seq/trap-rep-iteration` | None. | LOW |
| A trap after `POP SS` or `MOV SS` | The trap is dropped, not deferred: the instruction after the load is trapped, nothing is stacked for the load itself. WSdev says "delayed". The two differ only when the next instruction clears TF, and by decision no vector separates them. | `seq/trap-pop-ss-no-trap`, `seq/trap-mov-ss-no-trap` pin only what both readings share. | WSdev wording against the manual's suppression. | LOW |
| More than three redundant prefixes on an interrupted REP | An interrupted `REP` with eight `ES` prefixes stacks the IP of the first prefix byte. The manual limits restorable prefixes to three. | `seq/rep-es8-movsb-irq` | ws-test-suite expectation, hardware basis unstated. | LOW |
| Loads of DS and ES, and an `IRET` with IF already set | They open no IRQ window (D6). The manual's lead sentence says "segment register" while its list and WSdev name SS only; STSWS disagrees. | `seq/win-sti-pop-ds`, `seq/win-sti-mov-ds`, `seq/win-sti-pop-es`, `seq/win-sti-mov-es`, `seq/win-iret-if-already-1` | Conflicting. | LOW |

## Unverified default, FPO1 memory forms

The coprocessor escapes `D8` to `DF` consume the ModRM byte and the displacement bytes the addressing mode defines (mod 0 with rm 6: two, mod 1: one, mod 2: two, mod 0 otherwise and mod 3: none), read no memory and cost 1 clock. Evidence in rank order: the manual Table A-1 FPO1 row prints a memory operand with displacement bytes and the differences table says it is handled as a no-op (MEDIUM-HIGH for the length); the V20 hardware corpus advances IP by the same lengths (HIGH for the V20); WonderSwan CPU Test lists "2 byte NOPs (1 cycle)" and names no second byte, consistent with the register form (LOW-MEDIUM). Verdict: consume the ModRM byte and the displacement, MEDIUM. Residual risk: no V30MZ hardware datum exists for the memory form, so a V30MZ that consumes only the ModRM byte would differ and nothing here could show it. Held by `hand/fpo1-d8-mod1`, `hand/fpo1-d9-mod2`, `hand/fpo1-da-direct`, `hand/fpo1-db-mod0`, `hand/fpo1-es-override`; a hardware source that disagrees flips the rule in one place (the `decode` call of the `D8` to `DF` case in `src/cpu.c`) and in those vectors.

## Unverified defaults, Phase 22

Two shift rules rest on one unlicensed README and one fault-entry rule on a design assumption; all are held, not verified. Each is
LOW to MEDIUM; a hardware source that disagrees flips each in one place
(`awb_cpu_shift` in `src/cpu_arith.c`) and in the vector that holds it.

| Item | Default held | Held by | Source status | Confidence |
| --- | --- | --- | --- | --- |
| AF after a shift whose count masks to zero | Shifts clear AF; rotates leave it. | `hand/shl-count0-af-of`, `hand/shr-count0-af-of` | WSCpuTest single source. | LOW to MEDIUM |
| OF after a shift or rotate whose count masks to zero | OF follows the same formula on the unchanged value and unchanged CF. | `hand/shl-count0-af-of`, `hand/shr-count0-af-of`, `hand/rol-count0-of`, `hand/shl-cl32-as-0` | WSCpuTest single source. | LOW to MEDIUM |
| OF after a rotate whose count is zero, against the V20 | The V20 leaves OF unchanged at a rotate count of zero, so the V20 vectors ignore OF at that count only; the V30MZ rule above is held by the hand vector. | `hand/rol-count0-of` | The V20 differs; no V30MZ source beyond WSCpuTest. | LOW to MEDIUM |
| Return address and clocks of a divide error from AAM with a zero base | The stacked IP is the address of the instruction after the two-byte AAM and the entry costs 25 clocks (the Table 5-1 entry cost). The pinned V20 corpus keeps only the `0A` base, WSCpuTest says only that AX is not modified, and the manual is silent. The six status flags in the stacked word are hidden. | `hand/aam-0`, `seq/aam-0-entry` | The next-instruction rule for divide errors (assumption A4); no V20 or hardware data. | LOW to MEDIUM |
| IDIV word quotient -32768 | The quotient -32768 faults, like -128 for the byte form. The V20 corpus has one byte case and no word case; the word edge rests on the Sacred Tech Scroll alone. | `hand/fault-idiv-w-m32768` | Unverified default: Sacred Tech Scroll only. | MEDIUM-LOW |
| IDIV of the minimum value by zero | `AX=8000h` by a zero byte divisor does not fault and gives `0081`; `DX:AX=80000000h` by a zero word divisor does not fault and gives `DX=0000 AX=8001`. Flags are hidden. | `hand/minzero-idiv-b`, `hand/minzero-idiv-w` | WSCpuTest only; the pinned V20 corpus has no such case. | LOW |

## Unverified defaults, Phase 23

The instructions added in Phase 23 rest on the manual and on written arithmetic
where no source settles a point. Each default below is held by the vectors
named in the tables above and flips in one place if a hardware source disagrees.

| Default | Source | Confidence |
| --- | --- | --- |
| `INS` and `OUTS` use the low byte of DX as the port, and the second port of a word form is taken in 8 bits, the rule `IN` and `OUT` with DX already use (`hand/ins-port-wrap`) | No source states it; same rule as `IN AX,DX` and `OUT DX,AX` | MEDIUM |
| `F2` before `INS` and `OUTS` acts as `F3` (decision D2) | Decision; the manual lists only `REP INM` and `REP OUTM` | LOW |
| An interrupted `REP INS` or `REP OUTS` restarts at the prefix and traps once per iteration, like the other string forms (`seq/rep-ins-irq`, `seq/rep-outs-irq`) | The string-form rule; no source for `INS` or `OUTS` | LOW |
| The `ENTER` clock at a masked level above 31 uses the masked level (`seq/clock-enter-0`, `-1`, `-2`, `-31` pin the unmasked levels only) | No source states it | LOW |
| `ENTER` masks its level to five bits above level 31 (`hand/enter-32`, `hand/enter-33`, `hand/enter-255`) | The manual's V30MZ and V30HL differences table alone; the V20 corpus stops at level 31 | MEDIUM-HIGH |
| `D8` to `DF` consume the ModRM byte and the displacement, make no memory access and cost 1 clock (see "Unverified default, FPO1 memory forms") | Manual Table A-1 FPO1 row, the V20 corpus, WonderSwan CPU Test; residual risk: no V30MZ hardware datum for the memory form | MEDIUM |
| `WAIT` is a one-byte no-op of 9 clocks (`seq/clock-wait`) | Manual Table A-1 and WonderSwan CPU Test; WSdev prints 10 | MEDIUM |
| `REP INS` and `REP OUTS` cost the single-form clocks (6 and 7) for each iteration and 2 clocks for an empty repeat, like the other REP string forms | Manual Table A-1 for the single forms; the REP rule of the other string forms | LOW |

## Divide error entry

A divide error (a zero divisor, or a quotient that does not fit) enters vector 0 like `INT 0`: flags, CS and IP are pushed, IF and TF are cleared, and the vector is read from `0000:0000`. The return address stacked is the instruction after the whole DIV or IDIV, including its operand bytes and any prefixes (`REP`, `LOCK` or a segment prefix before the DIV do not change that). Three sources agree with that rule: the V20 corpus (stacked addresses of faulting DIV and IDIV), the WonderSwan test suite (`rep_div_by_zero`, a fact restated here under the MIT notice kept in `LICENSE.ws-test-suite`) and WSCpuTest. The manual is silent. The entry costs 25 clocks (manual Table 5-1); whether the failing instruction's own clocks add to that is not stated, and 25 alone is held as an unverified default (assumption A4, MEDIUM-LOW). AX and DX are never modified by a fault.

### Divide-error sequences

| ID | Expected behavior | Source | Confidence |
| --- | --- | --- | --- |
| `seq/div-error-rep-ip` | `F3 F6 F3` (REP, DIV BL) with BL=0: REP before a non-string opcode is ignored; one step enters vector 0 and the stacked IP is `0103`, after the DIV and not at the prefix. 25 clocks. | Fact restated from the WonderSwan test suite `rep_div_by_zero` (MIT notice in `LICENSE.ws-test-suite`); REP rule: decision D2. Entry clock: assumption A4. | MEDIUM |
| `seq/div-error-tf` | TF set before `F6 F3` with BL=0: the entry clears TF, no single-step trap follows it, and step 2 runs the handler's first instruction (a NOP, 3 clocks) as a normal step, ending at `5000:0301` with TF clear. The stacked image keeps TF (`F102`). | Same shape as `seq/trap-int-n-clears-tf` (decision D7); the entry clock is the 25-clock default. | MEDIUM-LOW |
| `seq/div-error-iret` | A handler of one IRET at `5000:0300`: after step 2 execution is back at IP `0102` (the instruction after the DIV) with CS `1000`, SP `1000` and the original flags `0603`; IRET costs 10 clocks. The six status flags are hidden in the stacked image. | IRET: manual Table A-1. Return address: see "Divide error entry" (V20 data, two cited tests; the manual is silent). | MEDIUM |

The 25-clock entry stays an unverified default (assumption A4, MEDIUM-LOW): the manual's Table 5-1 gives the entry cost and does not say whether the failing instruction's own clocks add to it.

## BOUND

`62 /r` with a memory operand (CHKIND reg16, mem32): the word at the effective address is the signed lower bound and the word at the effective address plus two (16-bit offset, same segment) is the signed upper bound. The register named by the ModRM reg field is compared as a signed value; equal to either bound is in range, and a lower bound above the upper bound is always out of range. In range the instruction changes nothing and takes 13 clocks (manual Table A-1). Out of range it enters vector 5 like `INT 5`: flags, CS and IP are pushed with the flags as they were at entry, IF and TF are cleared, and the entry costs 20 clocks (manual Table A-1). The register form (mod=3) and the undocumented bytes stay unsupported.

The stacked return address is the instruction after the BOUND (prefixes, ModRM and displacement included). That rests on the V20 corpus, where all 8,367 taken cases push IP plus the instruction length with the flags unchanged; the manual is silent (decision D6, MEDIUM). The signed compare is stated by the WonderSwan CPU test README (a fact restated here) and the Sacred Tech Scroll.

### BOUND sequences

| ID | Expected behavior | Source | Confidence |
| --- | --- | --- | --- |
| `seq/clock-bound-in` | BOUND AX,[0200] with AX=`0005` inside `[0001, 000A]`: one step, 13 clocks, nothing else changes. | Manual Table A-1. | MEDIUM |
| `seq/clock-bound-out` | AX=`0000` below the lower bound: one step enters vector 5 at `5000:0300`, 20 clocks; stacked IP `0104`, CS `1000`, flags image `F603`, SP `0FFA`, IF cleared in the live flags. | Clocks: manual Table A-1. Return address: see above (V20 data; manual silent). | MEDIUM |
| `seq/bound-iret-resumes` | The same fault with a one-byte IRET handler: step 2 returns to IP `0104` with CS `1000`, SP `1000` and the flags from before the BOUND; IRET costs 10 clocks. | IRET: manual Table A-1; return address as above. | MEDIUM |

## HLT with interrupts disabled (INT-06)

Current behavior: with IF clear, `HLT` halts the CPU and a rising IRQ line does
not wake it; every further step costs one clock and writes nothing. With IF set
the next step enters the interrupt with the IP after the `HLT` stacked, and
`IRET` resumes after the `HLT`. The three tests above pin exactly this
(`seq/hlt-if0-stays-halted`, `seq/hlt-if1-irq-wakes`,
`seq/hlt-if1-iret-resumes`). The project's decision D7 keeps this behavior.

Sources. The one source for waking is the NEC V30MZ Preliminary User's Manual,
document A13761EJ1V1UM00, section 6.3.1(2)(b): with interrupts disabled, an INT input
releases the standby mode and execution resumes at the instruction after the
HALT. The pin deliberately does not follow that rule for IF clear. The second
source is the Sacred Tech Scroll CPU section on HALT. It reuses NEC mnemonics
and the same wake rule and appears to be derived from the manual, so it is not
independent. No hardware observation and no independent second source was
found.

Clocks. Table A-1 and WSdev give `HLT` as 9 clocks; the core keeps 1 so that
the replay digests do not move.

Open question: should HLT with IF clear keep staying halted, as the core does
now, or wake as the manual says? This needs a maintainer decision before any
change; until then these tests guard the current behavior and no other code
depends on the answer.

## V20 differences

Each place where the V30MZ behavior held here differs from what the pinned V20
corpus records, or where the corpus has no case, has one row. A row names its
source, a confidence and the existing vectors that pin the V30MZ rule. The
`v30mz_ledger` test fails when a row names a vector that does not exist, has no
source text or no confidence word, and when this directory holds a file other
than `LICENSE.ws-test-suite`, `README.md`, `sequences.inc` and `vectors.inc` or
the license text no longer matches the digest stated in "Sources". Sources are
cited as facts only; no text from them is copied. Confidence words are HIGH,
MEDIUM-HIGH, MEDIUM, LOW-MEDIUM and LOW.

Two clock differences kept for replay neutrality, DAA at 3 clocks against 10 and
the MUL and IMUL memory forms at 5 against 4 (see "Clock differences kept for
replay neutrality"), are not pinned by any vector and so have no row. That is a
gap, not a claim.

| Form | V20 behavior | V30MZ behavior with source | Confidence | Vectors |
| --- | --- | --- | --- | --- |
| PUSH SP, in both encodings and inside PUSHA | Not a difference: the V20 corpus stores the decremented SP. The core stored the old value, which was wrong against both. | PUSH SP stores SP minus 2, and PUSHA still stores the original SP. Source: WSCpuTest facts, the V20 corpus and the manual PUSHA description. | MEDIUM | `hand/push-sp`, `hand/push-sp-ff`, `hand/push-sp-wrap`, `hand/pusha-sp` |
| ENTER with a level above 31 | The corpus stops at level 31, so the V20 mask is unknown. | The level is masked to five bits: 32, 33 and 255 act as 0, 1 and 31. Source: manual, the V30MZ and V30HL differences table. | MEDIUM-HIGH | `hand/enter-32`, `hand/enter-33`, `hand/enter-255` |
| D8-DF with a memory operand | Reads a word from memory and consumes the displacement bytes. | Consumes the displacement bytes, makes no memory cycle and costs 1 clock. Source: manual Table A-1 FPO1 row; no V30MZ hardware datum for the memory form. | MEDIUM | `hand/fpo1-d8-mod1`, `hand/fpo1-d9-mod2`, `hand/fpo1-da-direct`, `hand/fpo1-db-mod0`, `hand/fpo1-es-override` |
| D8-DF with mod 3 | The corpus excludes the register form. | Consumes the ModRM byte only and changes nothing, accepted by decision. Source: manual Table A-1 (FPO1 as a no-op); no V30MZ datum for the register form. | MEDIUM | `hand/fpo1-reg-d8`, `hand/fpo1-reg-d9`, `hand/fpo1-reg-da`, `hand/fpo1-reg-db`, `hand/fpo1-reg-dc`, `hand/fpo1-reg-dd`, `hand/fpo1-reg-de`, `hand/fpo1-reg-df` |
| WAIT (9B, the manual's POLL) | Waits until the POLL pin is active. | A one-byte no-op of 9 clocks, with POLLB held low. Source: manual Table A-1, WSdev and WSCpuTest facts. | MEDIUM | `hand/wait`, `seq/clock-wait` |
| INS and OUTS with REP | The corpus leaves out REP cases above its memory budget. | One iteration per step, an interrupted repeat stacks the prefix IP, and an empty repeat does nothing. Source: manual REP INM and REP OUTM; interrupted-repeat rule held, unverified. | LOW-MEDIUM | `seq/rep-insb`, `seq/rep-outsw`, `seq/rep-ins-irq`, `seq/rep-outs-irq`, `hand/rep-ins-cx0` |
| Opcode 82 | The corpus records 82 as the byte immediate group. | Runs as the byte immediate group and does not sign-extend, so it differs from 83. Source: manual Table A-1 and the V20 corpus; the forms Table A-1 does not print are by decision. | MEDIUM | `hand/grp82-add-80`, `hand/grp82-or`, `hand/grp82-and`, `hand/grp82-xor`, `hand/grp82-cmp`, `hand/grp82-mem` |
| POP r/m, register form | The corpus has no case for the register form. | POP into a register loads it from the stack and POP SP takes the popped value. Source: manual Table A-1 and WSCpuTest facts. | MEDIUM | `hand/pop-rm-reg`, `hand/pop-sp-8f` |
| Clocks of INS, OUTS and WAIT | Not recorded by the corpus. | INS 6, OUTS 7 and WAIT 9 clocks as manual Table A-1 lists them; WSdev prints 5, 5 and 10 and the difference is a documented gap. Source: manual Table A-1 and WSdev. | MEDIUM | `seq/clock-ins-b`, `seq/clock-outs-b`, `seq/clock-wait` |
| OF after a rotate with count zero | The V20 leaves OF unchanged. | OF follows the rotate formula on the unchanged value. Source: WSCpuTest, a single source. | LOW-MEDIUM | `hand/rol-count0-of` |
| AAM with a zero base | The pinned corpus keeps only the base 0A. | The zero base takes the divide error with the stacked IP after both bytes and 25 clocks. Source: the next-instruction rule for divide errors, held as an assumption. | LOW | `hand/aam-0`, `seq/aam-0-entry` |

## Mutant tests

Each row is a build of `tests/cpu-mutant.c` carrying one defect, registered in `CMakeLists.txt` as `cpu_<name>_rejected`. The test passes only when the CPU test exits with status 1 and prints a message that matches the pattern, which names the opcode or the sequence id the mutant breaks. A group form (the `/n` of F6 and F7) is dropped or turned into a no-op by `AWB_MUTANT_DROP_SUB` and `AWB_MUTANT_NOP_SUB` with `AWB_MUTANT_SUB`, which pick the form by the ModRM reg field after any segment override, LOCK or REP prefix. A function-level mutant replaces one decision inside the core (an IDIV range edge or a BOUND compare rule): the wrapped functions (the IDIV and BOUND decisions and the ENTER level rule) are renamed in a private copy of the arithmetic source and a wrapper in the shim takes the original name, so the renamed function is replaced in that executable only. The Phase 23 additions use a range macro pair for dropping or turning a run of first bytes into no-ops (`AWB_MUTANT_DROP_LO` with `AWB_MUTANT_DROP_HI`, and the same for NOP), post-step rewrites of the pushed or popped word (`AWB_MUTANT_PUSH_SP_OLD`, `AWB_MUTANT_POP_SP_INC_WINS`), a post-step change of IP for `WAIT` and for the D8 to DF displacement rule, and function-level wrappers for the ENTER level rule. The three earlier mutants of INC AX and OUT DX,AL (`cpu_drop_rejected`, `cpu_nop_rejected`, `cpu_skip_out_rejected`) are unchanged.

| Test | Defect modelled | Definition | Pattern |
| --- | --- | --- | --- |
| `cpu_drop_pushf_rejected` | PUSHF is not implemented | `AWB_MUTANT_DROP=0x9c` | `opcode 9C: documented form reports unsupported` |
| `cpu_no_trap_rejected` | the single-step trap is never taken | `AWB_MUTANT_NO_TRAP` | `seq/trap-popf-nop:` |
| `cpu_drop_popf_rejected` | POPF is not implemented | `AWB_MUTANT_DROP=0x9d` | `opcode 9D: documented form reports unsupported` |
| `cpu_drop_int3_rejected` | INT3 is not implemented | `AWB_MUTANT_DROP=0xcc` | `opcode CC: documented form reports unsupported` |
| `cpu_drop_int_n_rejected` | INT n is not implemented | `AWB_MUTANT_DROP=0xcd` | `opcode CD: documented form reports unsupported` |
| `cpu_drop_into_rejected` | INTO is not implemented | `AWB_MUTANT_DROP=0xce` | `opcode CE: documented form reports unsupported` |
| `cpu_drop_iret_rejected` | IRET is not implemented | `AWB_MUTANT_DROP=0xcf` | `opcode CF: documented form reports unsupported` |
| `cpu_drop_sti_rejected` | STI is not implemented | `AWB_MUTANT_DROP=0xfb` | `opcode FB: documented form reports unsupported` |
| `cpu_drop_lock_rejected` | LOCK is not implemented | `AWB_MUTANT_DROP=0xf0` | `opcode F0 before 90 .*documented form reports unsupported` |
| `cpu_drop_rep_rejected` | REP before a non-string opcode is not implemented | `AWB_MUTANT_DROP=0xf3` | `opcode F3 before 90 .*documented form reports unsupported` |
| `cpu_nop_popf_rejected` | POPF does nothing | `AWB_MUTANT_NOP=0x9d` | `hand/popf: SP expected 1002, got 1000` |
| `cpu_nop_int3_rejected` | INT3 does nothing | `AWB_MUTANT_NOP=0xcc` | `hand/int3: SP expected 0FFA, got 1000` |
| `cpu_nop_int_n_rejected` | INT n does nothing | `AWB_MUTANT_NOP=0xcd` | `hand/int-n: SP expected 0FFA, got 1000` |
| `cpu_popf_whole_rejected` | POPF stores the whole popped word | `AWB_MUTANT_POPF_WHOLE` | `seq/popf-raw-flags(-bit1)?: raw flags expected` |
| `cpu_iret_whole_rejected` | IRET stores the whole popped flags word | `AWB_MUTANT_IRET_WHOLE` | `seq/iret-raw-flags(-bit1)?: raw flags expected` |
| `cpu_no_window_sti_rejected` | STI opens no IRQ window | `AWB_MUTANT_NO_WINDOW=0xfb` | `seq/win-sti-nop:` |
| `cpu_no_window_popf_rejected` | POPF opens no IRQ window | `AWB_MUTANT_NO_WINDOW=0x9d` | `seq/win-popf-nop:` |
| `cpu_no_window_iret_rejected` | IRET opens no IRQ window | `AWB_MUTANT_NO_WINDOW=0xcf` | `seq/win-iret-nop:` |
| `cpu_no_window_pop_ss_rejected` | POP SS opens no IRQ window | `AWB_MUTANT_NO_WINDOW=0x17` | `seq/win-sti-pop-ss-nop:` |
| `cpu_no_window_mov_ss_rejected` | MOV to a segment register opens no window (MOV SS included) | `AWB_MUTANT_NO_WINDOW=0x8e` | `seq/win-sti-mov-ss-nop:` |
| `cpu_sti_double_rejected` | STI always opens a window, even with IF already set | `AWB_MUTANT_ALWAYS_WINDOW=0xfb` | `seq/win-(sti-sti|iret-sti):` |
| `cpu_always_window_pop_es_rejected` | POP ES opens a window | `AWB_MUTANT_ALWAYS_WINDOW=0x07` | `seq/win-sti-pop-es:` |
| `cpu_always_window_mov_es_rejected` | MOV to DS or ES opens a window | `AWB_MUTANT_ALWAYS_WINDOW=0x8e` | `seq/win-sti-mov-(ds|es):` |
| `cpu_always_window_iret_rejected` | IRET opens a window with IF already set | `AWB_MUTANT_ALWAYS_WINDOW=0xcf` | `seq/win-iret-if-already-1:` |
| `cpu_trap_after_pop_ss_rejected` | a trap is taken after POP SS | `AWB_MUTANT_TRAP_AFTER=0x17` | `seq/trap-pop-ss-no-trap:` |
| `cpu_trap_after_mov_ss_rejected` | a trap is taken after MOV SS | `AWB_MUTANT_TRAP_AFTER=0x8e` | `seq/trap-mov-ss-no-trap:` |
| `cpu_trap_first_rejected` | a pending trap is taken ahead of an acceptable IRQ | `AWB_MUTANT_TRAP_FIRST` | `seq/irq-before-trap:` |
| `cpu_hlt_wake_rejected` | an IRQ line wakes HLT with IF clear | `AWB_MUTANT_HLT_WAKE` | `seq/hlt-if0-stays-halted:` |
| `cpu_drop_f6_6_rejected` | DIV byte (F6 /6) is not implemented | `AWB_MUTANT_DROP_SUB=0xf6`, `AWB_MUTANT_SUB=6` | `opcode F6 /6 (reg|mem): documented form reports unsupported` |
| `cpu_nop_f6_6_rejected` | DIV byte (F6 /6) does nothing | `AWB_MUTANT_NOP_SUB=0xf6`, `AWB_MUTANT_SUB=6` | `hand/div-b-rem:` |
| `cpu_drop_2f_rejected` | DAS is not implemented | `AWB_MUTANT_DROP=0x2f` | `opcode 2F[^:]*: documented form reports unsupported` |
| `cpu_nop_2f_rejected` | DAS does nothing | `AWB_MUTANT_NOP=0x2f` | `hand/das-9a-af:` |
| `cpu_drop_37_rejected` | AAA is not implemented | `AWB_MUTANT_DROP=0x37` | `opcode 37[^:]*: documented form reports unsupported` |
| `cpu_nop_37_rejected` | AAA does nothing | `AWB_MUTANT_NOP=0x37` | `hand/aaa-0a:` |
| `cpu_drop_3f_rejected` | AAS is not implemented | `AWB_MUTANT_DROP=0x3f` | `opcode 3F[^:]*: documented form reports unsupported` |
| `cpu_nop_3f_rejected` | AAS does nothing | `AWB_MUTANT_NOP=0x3f` | `hand/aas-0a:` |
| `cpu_drop_d4_rejected` | AAM is not implemented | `AWB_MUTANT_DROP=0xd4` | `opcode D4[^:]*: (documented|accepted) form reports unsupported` |
| `cpu_nop_d4_rejected` | AAM does nothing | `AWB_MUTANT_NOP=0xd4` | `hand/aam-16:` |
| `cpu_drop_d5_rejected` | AAD is not implemented | `AWB_MUTANT_DROP=0xd5` | `opcode D5[^:]*: (documented|accepted) form reports unsupported` |
| `cpu_nop_d5_rejected` | AAD does nothing | `AWB_MUTANT_NOP=0xd5` | `hand/aad-16:` |
| `cpu_drop_62_rejected` | BOUND is not implemented | `AWB_MUTANT_DROP=0x62` | `opcode 62[^:]*: documented form reports unsupported` |
| `cpu_nop_62_rejected` | BOUND does nothing | `AWB_MUTANT_NOP=0x62` | `hand/bound-below:` |
| `cpu_drop_f6_7_rejected` | IDIV byte (F6 /7) is not implemented | `AWB_MUTANT_DROP_SUB=0xf6`, `AWB_MUTANT_SUB=7` | `opcode F6 /7 (reg|mem): documented form reports unsupported` |
| `cpu_nop_f6_7_rejected` | IDIV byte (F6 /7) does nothing | `AWB_MUTANT_NOP_SUB=0xf6`, `AWB_MUTANT_SUB=7` | `hand/idiv-b-m7-by-2:` |
| `cpu_drop_f7_6_rejected` | DIV word (F7 /6) is not implemented | `AWB_MUTANT_DROP_SUB=0xf7`, `AWB_MUTANT_SUB=6` | `opcode F7 /6 (reg|mem): documented form reports unsupported` |
| `cpu_nop_f7_6_rejected` | DIV word (F7 /6) does nothing | `AWB_MUTANT_NOP_SUB=0xf7`, `AWB_MUTANT_SUB=6` | `hand/div-w-rem:` |
| `cpu_drop_f7_7_rejected` | IDIV word (F7 /7) is not implemented | `AWB_MUTANT_DROP_SUB=0xf7`, `AWB_MUTANT_SUB=7` | `opcode F7 /7 (reg|mem): documented form reports unsupported` |
| `cpu_nop_f7_7_rejected` | IDIV word (F7 /7) does nothing | `AWB_MUTANT_NOP_SUB=0xf7`, `AWB_MUTANT_SUB=7` | `hand/idiv-w-m7-by-2:` |
| `cpu_div_error_ip_early_rejected` | a divide error stacks the address one byte early | `AWB_MUTANT_DIV_ERROR_IP_EARLY` | `seq/div-error-ip:` |
| `cpu_daa_of_cleared_rejected` | DAA clears OF | `AWB_MUTANT_DAA_OF_CLEARED` | `hand/daa-7a-of:` |
| `cpu_shift_af_count0_rejected` | a shift restores AF at a masked count of zero | `AWB_MUTANT_SHIFT_AF_COUNT0` | `hand/shl-count0-af-of:` |
| `cpu_shift_of_count1_only_rejected` | a shift sets OF only for a count of one | `AWB_MUTANT_SHIFT_OF_COUNT1_ONLY` | `hand/shl-cl2-of:` |
| `cpu_mulu_zf_fixed_rejected` | MUL leaves ZF clear on both console models | `AWB_MUTANT_MULU_ZF_FIXED` | `hand/mulu-ff-sphinx:` |
| `cpu_push_sp_old_rejected` | PUSH SP stores the SP from before the decrement | `AWB_MUTANT_PUSH_SP_OLD` (after the step of `54`, or `FF /6` with mod 3 and rm 4, the pushed word is rewritten to the SP taken before the step) | `hand/push-sp(-ff\|-wrap)?: ` |
| `cpu_drop_8f_0_rejected` | POP r/m16 (8F /0) is not implemented | `AWB_MUTANT_DROP_SUB=0x8f`, `AWB_MUTANT_SUB=0` | `opcode 8F /0 (reg\|mem): documented form reports unsupported` |
| `cpu_nop_8f_0_rejected` | POP r/m16 does nothing | `AWB_MUTANT_NOP_SUB=0x8f`, `AWB_MUTANT_SUB=0` | `hand/pop-rm-bp-disp:` |
| `cpu_pop_sp_inc_wins_rejected` | POP SP ends with the incremented SP instead of the popped word. On a 16-bit machine no addressing mode uses SP as a base, so no real decode-order hazard exists for POP r/m; this mutant is what gives the order of the pop and the register write its teeth | `AWB_MUTANT_POP_SP_INC_WINS` (after the step of `8F /0` with mod 3 and rm 4, SP is set to the SP taken before the step plus 2) | `hand/pop-sp-8f:` |
| `cpu_drop_c8_rejected` | ENTER (C8) is not implemented | `AWB_MUTANT_DROP=0xc8` | `opcode C8[^:]*: documented form reports unsupported` |
| `cpu_nop_c8_rejected` | ENTER does nothing | `AWB_MUTANT_NOP=0xc8` | `hand/enter-0:` |
| `cpu_drop_6c_rejected` | INSB (6C) is not implemented | `AWB_MUTANT_DROP=0x6c` | `opcode 6C[^:]*: documented form reports unsupported` |
| `cpu_nop_6c_rejected` | INSB does nothing | `AWB_MUTANT_NOP=0x6c` | `hand/ins-b:` |
| `cpu_drop_6d_rejected` | INSW (6D) is not implemented | `AWB_MUTANT_DROP=0x6d` | `opcode 6D[^:]*: documented form reports unsupported` |
| `cpu_nop_6d_rejected` | INSW does nothing | `AWB_MUTANT_NOP=0x6d` | `hand/ins-w:` |
| `cpu_drop_6e_rejected` | OUTSB (6E) is not implemented | `AWB_MUTANT_DROP=0x6e` | `opcode 6E[^:]*: documented form reports unsupported` |
| `cpu_nop_6e_rejected` | OUTSB does nothing | `AWB_MUTANT_NOP=0x6e` | `hand/outs-b:` |
| `cpu_drop_6f_rejected` | OUTSW (6F) is not implemented | `AWB_MUTANT_DROP=0x6f` | `opcode 6F[^:]*: documented form reports unsupported` |
| `cpu_nop_6f_rejected` | OUTSW does nothing | `AWB_MUTANT_NOP=0x6f` | `hand/outs-w:` |
| `cpu_drop_82_rejected` | Opcode 82 is not implemented | `AWB_MUTANT_DROP=0x82` | `opcode 82[^:]*: documented form reports unsupported` |
| `cpu_nop_82_rejected` | Opcode 82 does nothing | `AWB_MUTANT_NOP=0x82` | `hand/grp82-` |
| `cpu_drop_9b_rejected` | WAIT (9B) is not implemented | `AWB_MUTANT_DROP=0x9b` | `opcode 9B: documented form reports unsupported` |
| `cpu_wait_skips_byte_rejected` | WAIT also skips the byte after it. A plain no-op of WAIT equals the correct behavior (one byte, nothing else) and would survive, so no such mutant is registered | `AWB_MUTANT_WAIT_SKIPS_BYTE` (after the step of `9B`, IP is advanced by one more byte) | `hand/wait: ` |
| `cpu_drop_d8_df_rejected` | D8 to DF are not implemented | `AWB_MUTANT_DROP_LO=0xd8` with `AWB_MUTANT_DROP_HI=0xdf` | `opcode D[8-9A-F][^:]*: (documented|accepted) form reports unsupported` |
| `cpu_nop_d8_df_rejected` | D8 to DF do nothing and consume no ModRM byte | `AWB_MUTANT_NOP_LO=0xd8` with `AWB_MUTANT_NOP_HI=0xdf` (IP advances by two, the opcode and ModRM bytes) | `hand/fpo1-` |
| `cpu_fpo1_modrm_only_rejected` | A D8 to DF memory form with a displacement consumes only its ModRM byte: the behavior mutant of the displacement rule | `AWB_MUTANT_FPO1_MODRM_ONLY` (after the step, for mod 1, mod 2 or mod 0 with rm 6, IP is set to the start plus prefixes plus two) | `hand/fpo1-` |
| `cpu_nop_d6_rejected` | The unsupported first byte D6 runs as a one-byte no-op: an expected-unsupported form that executes | `AWB_MUTANT_NOP=0xd6` | `opcode D6[^:]*: unsupported form executes` |
| `cpu_enter_level_mask4_rejected` | ENTER masks its level to four bits | `AWB_MUTANT_FN_ENTER_LEVEL_MASK4` | `hand/enter-31:` |
| `cpu_enter_level_unmasked_rejected` | ENTER does not mask its level | `AWB_MUTANT_FN_ENTER_LEVEL_UNMASKED` | `hand/enter-32:` |
| `cpu_bound_unsigned_rejected` | BOUND compares the value and the bounds as unsigned numbers | `AWB_MUTANT_FN_BOUND_UNSIGNED` | `hand/bound-negative-in:` |
| `cpu_bound_equal_out_rejected` | BOUND treats equality with a bound as out of range | `AWB_MUTANT_FN_BOUND_EQUAL_OUT` | `hand/bound-lower-eq:` |
| `cpu_idiv_b_m128_ok_rejected` | IDIV byte accepts the quotient -128 instead of faulting | `AWB_MUTANT_FN_IDIV_B_M128_OK` | `hand/fault-idiv-b-m128:` |
| `cpu_idiv_w_m32768_ok_rejected` | IDIV word accepts the quotient -32768 instead of faulting | `AWB_MUTANT_FN_IDIV_W_M32768_OK` | `hand/fault-idiv-w-m32768:` |

The persistent mutants cover the new opcodes, the writable-flag filter of POPF and IRET (the only checks that see an unfiltered store, because the V20 vectors, the PUSHF image and the flag comparison all mask it), the trap, each inhibit window, the trap order and the HLT pin. Defects of INT n operand order, INTO with OF clear, the CX count of an ignored REP, the LOCK clock, the PUSHF image and the IRQ entry image were each shown to fail the CPU test in a scratch copy and are caught by the hand vectors and sequences named in their messages.

## Mask register

Every flag bit that any vector ignores is listed in the mask register in
`tests/cpu-manifest.h`, and the CPU test prints it at the start of the vector
pass, one row per set of vectors, with the ignored flags, the source, a
confidence word and the reason. The test fails when a vector hides a flag bit
that no row names, and when a row matches no vector that hides one of its bits.
A row for hand vectors is exact: every vector under its ID prefix must hide
precisely the bits it lists. To ignore a flag bit in any vector, add a row with
its source and reason first. The V20 masks are generated by the vector tool from
a table of rules, and the V20 README lists the rows that remain.

Hand vectors that hide bits: `hand/imul-6b-fits` and `hand/imul-6b-overflow`
(mask `0F01`: SF, ZF, AF and PF, for which no source gives a value) and
`hand/aam-0` (mask `0700`: the six status flags in a divide-error entry,
register row `hand/aam-0`; `seq/aam-0-entry` hides the same bits).
Divide vectors: `hand/div-` and `hand/idiv-` success vectors hide CF and OF only
(mask `07D4`, the hidden multiply latch is deferred). The core clears CF and OF after a successful byte IDIV and leaves them unchanged after DIV and word IDIV; no source states either rule firmly, so the vectors do not claim them and no vector can see a change there. `hand/fault-` and
`hand/minzero-` vectors hide the six status flags (mask `0700`). The divide
sequences hide the same bits under this note.

## Fixes

No fix is pending. The CPU test keeps no list of cases that fail for a known
reason: every vector must pass, and a known bug is recorded here and fixed or
accepted by decision. B4, PUSH SP storing SP from before the decrement, was
closed in Phase 23: PUSH SP now stores SP-2 in both encodings and its cases run
as ordinary vectors.

B5, B7 and B8 are fixed. B6, the value of AF after a shift count of zero, is closed by
the count-zero rule held as an unverified default (see "Unverified defaults, Phase 22").
