cmake_minimum_required(VERSION 3.20)
# version.txt is the one version source; release-please edits it. Listing it as
# a configure dependency makes an edit reach the next incremental build.
file(STRINGS "${CMAKE_CURRENT_SOURCE_DIR}/version.txt" AWB_VERSION LIMIT_COUNT 1)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/version.txt")
project(AweBird VERSION "${AWB_VERSION}" LANGUAGES C)

include(CTest)
set(CMAKE_C_STANDARD 17)
set(CMAKE_C_STANDARD_REQUIRED YES)
set(CMAKE_C_EXTENSIONS NO)

function(awb_warnings target)
  if(MSVC)
    target_compile_options(${target} PRIVATE /W4 /WX)
    # The tests use standard C file functions, which MSVC reports as unsafe.
    target_compile_definitions(${target} PRIVATE _CRT_SECURE_NO_WARNINGS)
  else()
    target_compile_options(${target} PRIVATE -Wall -Wextra -Wpedantic -Werror)
  endif()
endfunction()

set(machine_sources
  src/machine.c src/cartridge.c src/bus.c src/cpu.c src/cpu_trap.c src/cpu_arith.c src/display.c src/audio.c)
function(awb_machine_library target)
  add_library(${target} STATIC ${machine_sources})
  target_include_directories(${target} PUBLIC "$<BUILD_INTERFACE:${PROJECT_SOURCE_DIR}/include>")
  awb_warnings(${target})
endfunction()
awb_machine_library(awebird)

if(BUILD_TESTING)
  find_package(Python3 REQUIRED COMPONENTS Interpreter)
  set(landscape "${CMAKE_CURRENT_BINARY_DIR}/awebird-landscape.ws")
  set(portrait "${CMAKE_CURRENT_BINARY_DIR}/awebird-portrait.ws")
  set(sram_cart "${CMAKE_CURRENT_BINARY_DIR}/awebird-sram.ws")
  set(sram_other "${CMAKE_CURRENT_BINARY_DIR}/awebird-sram-portrait.ws")
  add_custom_command(OUTPUT "${landscape}" "${portrait}" "${sram_cart}" "${sram_other}"
    COMMAND Python3::Interpreter -B "${PROJECT_SOURCE_DIR}/tools/generate-diagnostic.py" "${landscape}"
    COMMAND Python3::Interpreter -B "${PROJECT_SOURCE_DIR}/tools/generate-diagnostic.py" "${portrait}" --portrait
    COMMAND Python3::Interpreter -B "${PROJECT_SOURCE_DIR}/tools/generate-diagnostic.py" "${sram_cart}" --sram
    COMMAND Python3::Interpreter -B "${PROJECT_SOURCE_DIR}/tools/generate-diagnostic.py" "${sram_other}" --sram --portrait
    DEPENDS tools/generate-diagnostic.py tools/wonderswan_rom.py VERBATIM)
  add_custom_target(diagnostic_cartridges ALL DEPENDS "${landscape}" "${portrait}" "${sram_cart}" "${sram_other}")

  set(type2_cart "${CMAKE_CURRENT_BINARY_DIR}/awebird-type2-sram.ws")
  add_custom_command(OUTPUT "${type2_cart}"
    COMMAND Python3::Interpreter -B "${PROJECT_SOURCE_DIR}/tools/generate-type2-sram.py" "${type2_cart}"
    DEPENDS tools/generate-type2-sram.py tools/wonderswan_rom.py VERBATIM)
  add_custom_target(type2_cartridge ALL DEPENDS "${type2_cart}")

  add_executable(awebird-cpu-retail-boot tests/cpu-retail-boot.c)
  target_include_directories(awebird-cpu-retail-boot PRIVATE src)
  target_link_libraries(awebird-cpu-retail-boot PRIVATE awebird)
  awb_warnings(awebird-cpu-retail-boot)
  add_test(NAME cpu_retail_boot COMMAND awebird-cpu-retail-boot)

  add_executable(awebird-cpu-vectors tests/cpu-vectors.c)
  target_include_directories(awebird-cpu-vectors PRIVATE src)
  target_link_libraries(awebird-cpu-vectors PRIVATE awebird)
  awb_warnings(awebird-cpu-vectors)
  add_test(NAME cpu_vectors COMMAND awebird-cpu-vectors)

  # src/cpu.c on a flat test bus. Linking awebird here would also bring in bus.c.
  add_library(awebird-cpu-harness OBJECT tests/cpu-opcodes.c tests/flat-bus.c)
  # The vector tables are #included by tests/cpu-opcodes.c. List them as explicit
  # dependencies so that editing one rebuilds the harness and every mutant that links it.
  set_source_files_properties(tests/cpu-opcodes.c PROPERTIES OBJECT_DEPENDS
    "${PROJECT_SOURCE_DIR}/tests/fixtures/v30mz/vectors.inc;${PROJECT_SOURCE_DIR}/tests/fixtures/v30mz/sequences.inc;${PROJECT_SOURCE_DIR}/tests/fixtures/v20/vectors.inc")
  target_include_directories(awebird-cpu-harness PRIVATE include src tests)
  awb_warnings(awebird-cpu-harness)
  add_executable(awebird-cpu-opcodes src/cpu.c src/cpu_trap.c src/cpu_arith.c)
  target_include_directories(awebird-cpu-opcodes PRIVATE include src)
  target_link_libraries(awebird-cpu-opcodes PRIVATE awebird-cpu-harness)
  awb_warnings(awebird-cpu-opcodes)
  add_test(NAME cpu_opcodes COMMAND awebird-cpu-opcodes)
  add_test(NAME cpu_opcodes_selftest COMMAND awebird-cpu-opcodes --self-test)

  # Mutants of opcode 40 (INC AX) that the coverage gate and vectors must reject.
  # The rename is private to this object so that no shipped library sees it.
  add_library(awebird-cpu-renamed OBJECT src/cpu.c src/cpu_trap.c src/cpu_arith.c)
  target_include_directories(awebird-cpu-renamed PRIVATE include src)
  target_compile_definitions(awebird-cpu-renamed PRIVATE awb_cpu_step=awb_cpu_step_real)
  awb_warnings(awebird-cpu-renamed)

  # Function-level mutants replace one decision inside src/cpu_arith.c. The wrapped
  # functions are renamed to _real in a private copy of that file, and the step
  # rename is applied again to src/cpu.c and src/cpu_trap.c, so a wrapper in the shim
  # takes the original name in that executable only and no shipped target sees it.
  add_library(awebird-cpu-arith-real OBJECT src/cpu_arith.c)
  target_include_directories(awebird-cpu-arith-real PRIVATE include src)
  target_compile_definitions(awebird-cpu-arith-real PRIVATE
    awb_cpu_idiv8=awb_cpu_idiv8_real awb_cpu_idiv16=awb_cpu_idiv16_real
    awb_cpu_bound_fault=awb_cpu_bound_fault_real awb_cpu_enter_level=awb_cpu_enter_level_real)
  awb_warnings(awebird-cpu-arith-real)
  add_library(awebird-cpu-wrapped OBJECT src/cpu.c src/cpu_trap.c)
  target_include_directories(awebird-cpu-wrapped PRIVATE include src)
  target_compile_definitions(awebird-cpu-wrapped PRIVATE awb_cpu_step=awb_cpu_step_real)
  awb_warnings(awebird-cpu-wrapped)
  foreach(mutant drop nop)
    string(TOUPPER ${mutant} kind)
    add_executable(awebird-cpu-${mutant} tests/cpu-mutant.c)
    target_include_directories(awebird-cpu-${mutant} PRIVATE include src)
    target_compile_definitions(awebird-cpu-${mutant} PRIVATE AWB_MUTANT_${kind}=0x40)
    target_link_libraries(awebird-cpu-${mutant} PRIVATE awebird-cpu-harness awebird-cpu-renamed)
    awb_warnings(awebird-cpu-${mutant})
  endforeach()
  # OUT DX,AL with its port write removed, which only the port comparison sees.
  add_executable(awebird-cpu-skip-out tests/cpu-mutant.c)
  target_include_directories(awebird-cpu-skip-out PRIVATE include src)
  target_compile_definitions(awebird-cpu-skip-out PRIVATE AWB_MUTANT_SKIP_OUT=0xee)
  target_link_libraries(awebird-cpu-skip-out PRIVATE awebird-cpu-harness awebird-cpu-renamed)
  awb_warnings(awebird-cpu-skip-out)
  add_test(NAME cpu_drop_rejected COMMAND "${CMAKE_COMMAND}"
    "-DPATTERN=opcode 40: documented form reports unsupported"
    -P "${PROJECT_SOURCE_DIR}/tests/expect-failure.cmake" -- $<TARGET_FILE:awebird-cpu-drop>)
  add_test(NAME cpu_nop_rejected COMMAND "${CMAKE_COMMAND}"
    "-DPATTERN=hand/inc-ax: AX expected 8000"
    -P "${PROJECT_SOURCE_DIR}/tests/expect-failure.cmake" -- $<TARGET_FILE:awebird-cpu-nop>)
  add_test(NAME cpu_skip_out_rejected COMMAND "${CMAKE_COMMAND}"
    "-DPATTERN=hand/out-dx-al: port access count expected 0001, got 0000"
    -P "${PROJECT_SOURCE_DIR}/tests/expect-failure.cmake" -- $<TARGET_FILE:awebird-cpu-skip-out>)

  # One mutant per executable: awebird-cpu-mutant-<name> is tests/cpu-mutant.c built
  # with one definition, and cpu_<name>_rejected requires the harness to exit 1 with a
  # message that matches the pattern, which names the opcode or the sequence id.
  function(awb_cpu_mutant name definition pattern)
    add_executable(awebird-cpu-mutant-${name} tests/cpu-mutant.c)
    target_include_directories(awebird-cpu-mutant-${name} PRIVATE include src)
    target_compile_definitions(awebird-cpu-mutant-${name} PRIVATE ${definition})
    target_link_libraries(awebird-cpu-mutant-${name} PRIVATE awebird-cpu-harness awebird-cpu-renamed)
    awb_warnings(awebird-cpu-mutant-${name})
    add_test(NAME cpu_${name}_rejected COMMAND "${CMAKE_COMMAND}" "-DPATTERN=${pattern}"
      -P "${PROJECT_SOURCE_DIR}/tests/expect-failure.cmake" -- $<TARGET_FILE:awebird-cpu-mutant-${name}>)
  endfunction()
  awb_cpu_mutant(drop_pushf AWB_MUTANT_DROP=0x9c "opcode 9C: documented form reports unsupported")
  awb_cpu_mutant(no_trap AWB_MUTANT_NO_TRAP "seq/trap-popf-nop: ")
  awb_cpu_mutant(drop_popf AWB_MUTANT_DROP=0x9d "opcode 9D: documented form reports unsupported")
  awb_cpu_mutant(drop_int3 AWB_MUTANT_DROP=0xcc "opcode CC: documented form reports unsupported")
  awb_cpu_mutant(drop_int_n AWB_MUTANT_DROP=0xcd "opcode CD: documented form reports unsupported")
  awb_cpu_mutant(drop_into AWB_MUTANT_DROP=0xce "opcode CE: documented form reports unsupported")
  awb_cpu_mutant(drop_iret AWB_MUTANT_DROP=0xcf "opcode CF: documented form reports unsupported")
  awb_cpu_mutant(drop_sti AWB_MUTANT_DROP=0xfb "opcode FB: documented form reports unsupported")
  awb_cpu_mutant(drop_lock AWB_MUTANT_DROP=0xf0 "opcode F0 before 90 .*documented form reports unsupported")
  awb_cpu_mutant(drop_rep AWB_MUTANT_DROP=0xf3 "opcode F3 before 90 .*documented form reports unsupported")
  awb_cpu_mutant(nop_popf AWB_MUTANT_NOP=0x9d "hand/popf: SP expected 1002, got 1000")
  awb_cpu_mutant(nop_int3 AWB_MUTANT_NOP=0xcc "hand/int3: SP expected 0FFA, got 1000")
  awb_cpu_mutant(nop_int_n AWB_MUTANT_NOP=0xcd "hand/int-n: SP expected 0FFA, got 1000")
  awb_cpu_mutant(popf_whole AWB_MUTANT_POPF_WHOLE "seq/popf-raw-flags(-bit1)?: raw flags expected")
  awb_cpu_mutant(iret_whole AWB_MUTANT_IRET_WHOLE "seq/iret-raw-flags(-bit1)?: raw flags expected")
  awb_cpu_mutant(no_window_sti AWB_MUTANT_NO_WINDOW=0xfb "seq/win-sti-nop: ")
  awb_cpu_mutant(no_window_popf AWB_MUTANT_NO_WINDOW=0x9d "seq/win-popf-nop: ")
  awb_cpu_mutant(no_window_iret AWB_MUTANT_NO_WINDOW=0xcf "seq/win-iret-nop: ")
  awb_cpu_mutant(no_window_pop_ss AWB_MUTANT_NO_WINDOW=0x17 "seq/win-sti-pop-ss-nop: ")
  awb_cpu_mutant(no_window_mov_ss AWB_MUTANT_NO_WINDOW=0x8e "seq/win-sti-mov-ss-nop: ")
  awb_cpu_mutant(sti_double AWB_MUTANT_ALWAYS_WINDOW=0xfb "seq/win-(sti-sti|iret-sti): ")
  awb_cpu_mutant(always_window_pop_es AWB_MUTANT_ALWAYS_WINDOW=0x07 "seq/win-sti-pop-es: ")
  awb_cpu_mutant(always_window_mov_es AWB_MUTANT_ALWAYS_WINDOW=0x8e "seq/win-sti-mov-(ds|es): ")
  awb_cpu_mutant(always_window_iret AWB_MUTANT_ALWAYS_WINDOW=0xcf "seq/win-iret-if-already-1: ")
  awb_cpu_mutant(trap_after_pop_ss AWB_MUTANT_TRAP_AFTER=0x17 "seq/trap-pop-ss-no-trap: ")
  awb_cpu_mutant(trap_after_mov_ss AWB_MUTANT_TRAP_AFTER=0x8e "seq/trap-mov-ss-no-trap: ")
  awb_cpu_mutant(trap_first AWB_MUTANT_TRAP_FIRST "seq/irq-before-trap: ")
  awb_cpu_mutant(prefix_closes_window AWB_MUTANT_PREFIX_CLOSES_WINDOW "seq/win-sti-(es|lock)-lodsw: ")
  awb_cpu_mutant(tf_after AWB_MUTANT_TF_AFTER "seq/trap-(popf-nop|iret-nop|popf-sti): ")
  awb_cpu_mutant(rep_restart_skips AWB_MUTANT_REP_RESTART_SKIPS "seq/(trap-rep-iteration|rep-es8-movsb-irq): ")
  awb_cpu_mutant(hlt_wake AWB_MUTANT_HLT_WAKE "seq/hlt-if0-stays-halted: ")
  # Phase 22 forms: a drop and a no-op of F6 /6 (DIV byte), by the ModRM reg field.
  awb_cpu_mutant(drop_f6_6 "AWB_MUTANT_DROP_SUB=0xf6;AWB_MUTANT_SUB=6"
    "opcode F6 /6 (reg|mem): documented form reports unsupported")
  awb_cpu_mutant(nop_f6_6 "AWB_MUTANT_NOP_SUB=0xf6;AWB_MUTANT_SUB=6" "hand/div-b-rem: ")
  awb_cpu_mutant(drop_2f AWB_MUTANT_DROP=0x2f "opcode 2F[^:]*: documented form reports unsupported")
  awb_cpu_mutant(nop_2f AWB_MUTANT_NOP=0x2f "hand/das-9a-af: ")
  awb_cpu_mutant(drop_37 AWB_MUTANT_DROP=0x37 "opcode 37[^:]*: documented form reports unsupported")
  awb_cpu_mutant(nop_37 AWB_MUTANT_NOP=0x37 "hand/aaa-0a: ")
  awb_cpu_mutant(drop_3f AWB_MUTANT_DROP=0x3f "opcode 3F[^:]*: documented form reports unsupported")
  awb_cpu_mutant(nop_3f AWB_MUTANT_NOP=0x3f "hand/aas-0a: ")
  awb_cpu_mutant(drop_d4 AWB_MUTANT_DROP=0xd4 "opcode D4[^:]*: (documented|accepted) form reports unsupported")
  awb_cpu_mutant(nop_d4 AWB_MUTANT_NOP=0xd4 "hand/aam-16: ")
  awb_cpu_mutant(drop_d5 AWB_MUTANT_DROP=0xd5 "opcode D5[^:]*: (documented|accepted) form reports unsupported")
  awb_cpu_mutant(nop_d5 AWB_MUTANT_NOP=0xd5 "hand/aad-16: ")
  awb_cpu_mutant(drop_62 AWB_MUTANT_DROP=0x62 "opcode 62[^:]*: documented form reports unsupported")
  awb_cpu_mutant(nop_62 AWB_MUTANT_NOP=0x62 "hand/bound-below: ")
  awb_cpu_mutant(drop_f6_7 "AWB_MUTANT_DROP_SUB=0xf6;AWB_MUTANT_SUB=7"
    "opcode F6 /7 (reg|mem): documented form reports unsupported")
  awb_cpu_mutant(nop_f6_7 "AWB_MUTANT_NOP_SUB=0xf6;AWB_MUTANT_SUB=7" "hand/idiv-b-m7-by-2: ")
  awb_cpu_mutant(drop_f7_6 "AWB_MUTANT_DROP_SUB=0xf7;AWB_MUTANT_SUB=6"
    "opcode F7 /6 (reg|mem): documented form reports unsupported")
  awb_cpu_mutant(nop_f7_6 "AWB_MUTANT_NOP_SUB=0xf7;AWB_MUTANT_SUB=6" "hand/div-w-rem: ")
  awb_cpu_mutant(drop_f7_7 "AWB_MUTANT_DROP_SUB=0xf7;AWB_MUTANT_SUB=7"
    "opcode F7 /7 (reg|mem): documented form reports unsupported")
  awb_cpu_mutant(nop_f7_7 "AWB_MUTANT_NOP_SUB=0xf7;AWB_MUTANT_SUB=7" "hand/idiv-w-m7-by-2: ")
  # Arithmetic behavior mutants: wrong state after the real step, each caught by a named vector.
  awb_cpu_mutant(div_error_ip_early AWB_MUTANT_DIV_ERROR_IP_EARLY "seq/div-error-ip: ")
  awb_cpu_mutant(daa_of_cleared AWB_MUTANT_DAA_OF_CLEARED "hand/daa-7a-of: ")
  awb_cpu_mutant(shift_af_count0 AWB_MUTANT_SHIFT_AF_COUNT0 "hand/shl-count0-af-of: ")
  awb_cpu_mutant(shift_of_count1_only AWB_MUTANT_SHIFT_OF_COUNT1_ONLY "hand/shl-cl2-of: ")
  awb_cpu_mutant(mulu_zf_fixed AWB_MUTANT_MULU_ZF_FIXED "hand/mulu-ff-sphinx: ")
  awb_cpu_mutant(push_sp_old AWB_MUTANT_PUSH_SP_OLD "hand/push-sp(-ff|-wrap)?: ")
  awb_cpu_mutant(pop_sp_inc_wins AWB_MUTANT_POP_SP_INC_WINS "hand/pop-sp-8f: ")
  awb_cpu_mutant(drop_8f_0 "AWB_MUTANT_DROP_SUB=0x8f;AWB_MUTANT_SUB=0"
    "opcode 8F /0 (reg|mem): documented form reports unsupported")
  awb_cpu_mutant(nop_8f_0 "AWB_MUTANT_NOP_SUB=0x8f;AWB_MUTANT_SUB=0" "hand/pop-rm-bp-disp: ")
  awb_cpu_mutant(drop_c8 AWB_MUTANT_DROP=0xc8 "opcode C8[^:]*: documented form reports unsupported")
  awb_cpu_mutant(nop_c8 AWB_MUTANT_NOP=0xc8 "hand/enter-0: ")
  awb_cpu_mutant(drop_6c AWB_MUTANT_DROP=0x6c "opcode 6C[^:]*: documented form reports unsupported")
  awb_cpu_mutant(nop_6c AWB_MUTANT_NOP=0x6c "hand/ins-b: ")
  awb_cpu_mutant(drop_6d AWB_MUTANT_DROP=0x6d "opcode 6D[^:]*: documented form reports unsupported")
  awb_cpu_mutant(nop_6d AWB_MUTANT_NOP=0x6d "hand/ins-w: ")
  awb_cpu_mutant(drop_6e AWB_MUTANT_DROP=0x6e "opcode 6E[^:]*: documented form reports unsupported")
  awb_cpu_mutant(nop_6e AWB_MUTANT_NOP=0x6e "hand/outs-b: ")
  awb_cpu_mutant(drop_6f AWB_MUTANT_DROP=0x6f "opcode 6F[^:]*: documented form reports unsupported")
  awb_cpu_mutant(nop_6f AWB_MUTANT_NOP=0x6f "hand/outs-w: ")
  # Phase 23: opcode 82, WAIT and the D8 to DF escapes.
  awb_cpu_mutant(drop_82 AWB_MUTANT_DROP=0x82 "opcode 82[^:]*: documented form reports unsupported")
  awb_cpu_mutant(nop_82 AWB_MUTANT_NOP=0x82 "hand/grp82-")
  awb_cpu_mutant(drop_9b AWB_MUTANT_DROP=0x9b "opcode 9B: documented form reports unsupported")
  awb_cpu_mutant(wait_skips_byte AWB_MUTANT_WAIT_SKIPS_BYTE "hand/wait: ")
  awb_cpu_mutant(drop_d8_df "AWB_MUTANT_DROP_LO=0xd8;AWB_MUTANT_DROP_HI=0xdf"
    "opcode D[8-9A-F][^:]*: (documented|accepted) form reports unsupported")
  awb_cpu_mutant(nop_d8_df "AWB_MUTANT_NOP_LO=0xd8;AWB_MUTANT_NOP_HI=0xdf" "hand/fpo1-")
  awb_cpu_mutant(fpo1_modrm_only AWB_MUTANT_FPO1_MODRM_ONLY "hand/fpo1-")
  awb_cpu_mutant(nop_d6 AWB_MUTANT_NOP=0xd6 "opcode D6[^:]*: unsupported form executes")

  # Function-level mutants: the shim wraps one function of src/cpu_arith.c.
  function(awb_cpu_fn_mutant name definition pattern)
    add_executable(awebird-cpu-mutant-${name} tests/cpu-mutant.c)
    target_include_directories(awebird-cpu-mutant-${name} PRIVATE include src)
    target_compile_definitions(awebird-cpu-mutant-${name} PRIVATE ${definition})
    target_link_libraries(awebird-cpu-mutant-${name} PRIVATE awebird-cpu-harness
      awebird-cpu-wrapped awebird-cpu-arith-real)
    awb_warnings(awebird-cpu-mutant-${name})
    add_test(NAME cpu_${name}_rejected COMMAND "${CMAKE_COMMAND}" "-DPATTERN=${pattern}"
      -P "${PROJECT_SOURCE_DIR}/tests/expect-failure.cmake" -- $<TARGET_FILE:awebird-cpu-mutant-${name}>)
  endfunction()
  awb_cpu_fn_mutant(bound_unsigned AWB_MUTANT_FN_BOUND_UNSIGNED "hand/bound-negative-in: ")
  awb_cpu_fn_mutant(bound_equal_out AWB_MUTANT_FN_BOUND_EQUAL_OUT "hand/bound-lower-eq: ")
  awb_cpu_fn_mutant(idiv_b_m128_ok AWB_MUTANT_FN_IDIV_B_M128_OK "hand/fault-idiv-b-m128: ")
  awb_cpu_fn_mutant(idiv_w_m32768_ok AWB_MUTANT_FN_IDIV_W_M32768_OK "hand/fault-idiv-w-m32768: ")
  awb_cpu_fn_mutant(enter_level_mask4 AWB_MUTANT_FN_ENTER_LEVEL_MASK4 "hand/enter-31: ")
  awb_cpu_fn_mutant(enter_level_unmasked AWB_MUTANT_FN_ENTER_LEVEL_UNMASKED "hand/enter-32: ")

  # expect-failure refuses arguments that a CMake list would split or drop.
  foreach(bad empty semicolon)
    set(bad_argument "")
    if(bad STREQUAL "semicolon")
      set(bad_argument "a\\;b")
    endif()
    add_test(NAME expect_failure_rejects_${bad}_argument COMMAND "${CMAKE_COMMAND}" -DPATTERN=x
      -P "${PROJECT_SOURCE_DIR}/tests/expect-failure.cmake" -- "${CMAKE_COMMAND}" "${bad_argument}")
    set_tests_properties(expect_failure_rejects_${bad}_argument PROPERTIES
      PASS_REGULAR_EXPRESSION "may not be empty or contain a semicolon")
  endforeach()

  # The vendored V20 data stays licensed, within its size budget and accounted for.
  add_test(NAME vector_budget COMMAND Python3::Interpreter -B -c [==[
import pathlib
import sys

def need(ok, reason):
    if not ok:
        sys.exit("vector_budget: " + reason)

root = pathlib.Path(sys.argv[1])
for name in ("LICENSE", "README.md", "metadata.json", "inputs.sha256",
             "exclusions.txt", "vectors.inc"):
    need((root / name).is_file(), name + " is missing")
size = (root / "vectors.inc").stat().st_size
need(0 < size <= 2000000, f"vectors.inc is {size} bytes, allowed 1 to 2000000")
inputs = {line.split()[1] for line in (root / "inputs.sha256").read_text().splitlines()}
inputs.discard("v1_native/metadata.json")
files = []
for line in (root / "exclusions.txt").read_text().splitlines():
    if line.startswith(("#", "TOTAL ")):
        continue
    name, *pairs = line.split()
    counts = {key: int(value) for key, value in (pair.split("=") for pair in pairs)}
    need({"total", "admitted", "selected"} <= set(counts), name + ": counts are missing")
    total, admitted, selected = (counts.pop(key) for key in ("total", "admitted", "selected"))
    need(total == admitted + sum(counts.values()),
         name + ": total is not admitted plus excluded")
    need(selected <= admitted, name + ": more cases selected than admitted")
    files.append(name)
need(inputs and len(files) == len(set(files)) and set(files) == inputs,
     "exclusions.txt and inputs.sha256 name different files")
]==] "${PROJECT_SOURCE_DIR}/tests/fixtures/v20")

  add_test(NAME version_surfaces COMMAND Python3::Interpreter -I -B "${PROJECT_SOURCE_DIR}/tests/version.py"
    surfaces "${PROJECT_SOURCE_DIR}")
  # The V20 difference ledger names real vectors and the v30mz fixtures stay licensed.
  # The guards need sh and a Git checkout; the title check needs sh.
  if(UNIX)
    add_test(NAME public_guards COMMAND Python3::Interpreter -I -B "${PROJECT_SOURCE_DIR}/tests/public-guards.py")
    add_test(NAME title_check COMMAND Python3::Interpreter -I -B "${PROJECT_SOURCE_DIR}/tests/title-check.py")
  endif()
  add_test(NAME v30mz_ledger COMMAND Python3::Interpreter -I -B "${PROJECT_SOURCE_DIR}/tests/v30mz-ledger.py"
    "${PROJECT_SOURCE_DIR}/tests/fixtures/v30mz/README.md"
    "${PROJECT_SOURCE_DIR}/tests/fixtures/v30mz/vectors.inc"
    "${PROJECT_SOURCE_DIR}/tests/fixtures/v30mz/sequences.inc"
    "${PROJECT_SOURCE_DIR}/tests/fixtures/v30mz")

  add_executable(awebird-monochrome-display tests/monochrome-display.c)
  target_include_directories(awebird-monochrome-display PRIVATE src)
  target_link_libraries(awebird-monochrome-display PRIVATE awebird)
  awb_warnings(awebird-monochrome-display)
  add_test(NAME monochrome_display COMMAND awebird-monochrome-display)

  set(uart_cart "${CMAKE_CURRENT_BINARY_DIR}/awebird-uart-poll.ws")
  add_custom_command(OUTPUT "${uart_cart}"
    COMMAND Python3::Interpreter -B "${PROJECT_SOURCE_DIR}/tools/generate-uart-poll.py" "${uart_cart}"
    DEPENDS tools/generate-uart-poll.py tools/wonderswan_rom.py VERBATIM)
  add_custom_target(uart_cartridge DEPENDS "${uart_cart}")
  awb_machine_library(awebird_uart_not_ready)
  target_compile_definitions(awebird_uart_not_ready PRIVATE AWB_TEST_UART_NOT_READY)
  foreach(variant IN ITEMS awebird awebird_uart_not_ready)
    add_executable(${variant}-uart tests/uart.c)
    add_dependencies(${variant}-uart uart_cartridge)
    target_include_directories(${variant}-uart PRIVATE src)
    target_link_libraries(${variant}-uart PRIVATE ${variant})
    awb_warnings(${variant}-uart)
  endforeach()
  add_test(NAME uart_poll COMMAND awebird-uart "${uart_cart}")
  add_test(NAME uart_not_ready_rejected COMMAND "${CMAKE_COMMAND}"
    "-DPATTERN=UART: awb_read"
    -P "${PROJECT_SOURCE_DIR}/tests/expect-failure.cmake"
    -- $<TARGET_FILE:awebird_uart_not_ready-uart> "${uart_cart}")

  set(speaker_cart "${CMAKE_CURRENT_BINARY_DIR}/awebird-speaker-tone.ws")
  add_custom_command(OUTPUT "${speaker_cart}"
    COMMAND Python3::Interpreter -B "${PROJECT_SOURCE_DIR}/tools/generate-speaker-tone.py" "${speaker_cart}"
    DEPENDS tools/generate-speaker-tone.py tools/wonderswan_rom.py VERBATIM)
  add_custom_target(speaker_cartridge ALL DEPENDS "${speaker_cart}")
  add_executable(awebird-audio-speaker tests/audio-speaker.c)
  # Resolve awb_tick_audio from the muted object instead of the production archive.
  add_executable(awebird-audio-speaker-muted tests/audio-speaker.c src/audio.c)
  target_compile_definitions(awebird-audio-speaker-muted PRIVATE AWB_TEST_MUTE_SPEAKER)
  foreach(target IN ITEMS awebird-audio-speaker awebird-audio-speaker-muted)
    add_dependencies(${target} speaker_cartridge)
    target_link_libraries(${target} PRIVATE awebird)
    awb_warnings(${target})
  endforeach()
  add_test(NAME audio_speaker COMMAND awebird-audio-speaker "${speaker_cart}")
  add_test(NAME audio_speaker_muted_rejected COMMAND "${CMAKE_COMMAND}"
    "-DPATTERN=speaker PCM mismatch: route=0x01 clock=256 expected=[(]11136,11136[)] actual=[(]0,0[)]"
    -P "${PROJECT_SOURCE_DIR}/tests/expect-failure.cmake"
    -- $<TARGET_FILE:awebird-audio-speaker-muted> "${speaker_cart}")

  add_executable(awebird-hblank-timer tests/hblank-timer.c)
  target_include_directories(awebird-hblank-timer PRIVATE src)
  target_link_libraries(awebird-hblank-timer PRIVATE awebird)
  awb_warnings(awebird-hblank-timer)
  add_test(NAME hblank_timer COMMAND awebird-hblank-timer)

  add_executable(awebird-color-machine tests/color-machine.c)
  target_include_directories(awebird-color-machine PRIVATE src)
  target_link_libraries(awebird-color-machine PRIVATE awebird)
  awb_warnings(awebird-color-machine)
  add_test(NAME color_machine COMMAND awebird-color-machine)

  add_executable(awebird-diagnostic tests/diagnostic.c)
  target_link_libraries(awebird-diagnostic PRIVATE awebird)
  add_dependencies(awebird-diagnostic diagnostic_cartridges)
  awb_warnings(awebird-diagnostic)
  add_test(NAME diagnostic COMMAND awebird-diagnostic "${landscape}" "${portrait}")

  add_executable(awebird-firmware-overlay tests/firmware-overlay.c)
  target_link_libraries(awebird-firmware-overlay PRIVATE awebird)
  add_dependencies(awebird-firmware-overlay diagnostic_cartridges)
  awb_warnings(awebird-firmware-overlay)
  add_test(NAME generated_firmware_overlay COMMAND awebird-firmware-overlay "${landscape}")

  add_executable(awebird-sram-session tools/sram-session.c)
  target_link_libraries(awebird-sram-session PRIVATE awebird)
  add_dependencies(awebird-sram-session diagnostic_cartridges)
  awb_warnings(awebird-sram-session)

  add_executable(awebird-type2-sram tests/type2-sram.c)
  target_link_libraries(awebird-type2-sram PRIVATE awebird)
  add_dependencies(awebird-type2-sram type2_cartridge diagnostic_cartridges)
  awb_warnings(awebird-type2-sram)

  # Planted failure: the machine still admits type 2 at 32768, but segment 1
  # masks to the authored 8 KiB geometry. The test must fail at the named
  # 0x1006 marker, not at load.
  awb_machine_library(awebird_type2_8k)
  target_compile_definitions(awebird_type2_8k PRIVATE AWB_TEST_SRAM_MASK_8K)
  add_executable(awebird-type2-sram-mutant tests/type2-sram.c)
  target_link_libraries(awebird-type2-sram-mutant PRIVATE awebird_type2_8k)
  add_dependencies(awebird-type2-sram-mutant type2_cartridge diagnostic_cartridges)
  awb_warnings(awebird-type2-sram-mutant)

  add_executable(awebird-open-firmware tests/open-firmware.c)
  target_link_libraries(awebird-open-firmware PRIVATE awebird)
  add_dependencies(awebird-open-firmware diagnostic_cartridges)
  awb_warnings(awebird-open-firmware)
  # Rows after the first sixteen in tools/generate-instructions.py ORDER, in order.
  set(instructions_new_rows das aaa aas aam aad div idiv div-err bound push-sp pop-rm enter ins outs alu-imm wait fpo)
  set(AWB_METIS_FIRMWARE "" CACHE FILEPATH "Stock pinned Metis ASWAN 4 KiB firmware")
  # Off by default. A close-out run turns it on so a missing input is an error
  # instead of type2_sram being quietly not registered.
  option(AWB_REQUIRE_SRAM_REGRESSION "Fail configuration unless type2_sram can be registered" OFF)
  if(AWB_REQUIRE_SRAM_REGRESSION AND NOT AWB_METIS_FIRMWARE)
    message(FATAL_ERROR "AWB_REQUIRE_SRAM_REGRESSION needs the pinned Metis ASWAN firmware")
  endif()
  add_test(NAME instruction_rows COMMAND Python3::Interpreter -I -B "${PROJECT_SOURCE_DIR}/tests/instruction-rows.py"
    "${PROJECT_SOURCE_DIR}/tools/generate-instructions.py" "${PROJECT_SOURCE_DIR}/tests/instruction-stub.c"
    "${PROJECT_SOURCE_DIR}/tests/libretro-instructions.py" "${PROJECT_SOURCE_DIR}/README.md" ${instructions_new_rows})
  if(AWB_METIS_FIRMWARE)
    file(SHA256 "${AWB_METIS_FIRMWARE}" metis_sha256)
    if(NOT metis_sha256 STREQUAL "7a091071403e97679c8a274441403194f666c9829e95f0e7940220d1f518ad45")
      message(FATAL_ERROR "AWB_METIS_FIRMWARE must contain the pinned stock Metis ASWAN build")
    endif()
    add_test(NAME metis_boot COMMAND awebird-open-firmware "${AWB_METIS_FIRMWARE}" "${landscape}")

    # One PASS row per instruction. The broken cart inverts one row's expectation.
    # Rows added after the first sixteen each get their own broken cart and tests.
    set(instructions_cart "${CMAKE_CURRENT_BINARY_DIR}/awebird-instructions.ws")
    set(instructions_broken "${CMAKE_CURRENT_BINARY_DIR}/awebird-instructions-broken.ws")
    set(instructions_broken_row xlat)
    add_custom_command(OUTPUT "${instructions_cart}" "${instructions_broken}"
      COMMAND Python3::Interpreter -B "${PROJECT_SOURCE_DIR}/tools/generate-instructions.py"
        "${instructions_cart}"
      COMMAND Python3::Interpreter -B "${PROJECT_SOURCE_DIR}/tools/generate-instructions.py"
        "${instructions_broken}" --expect-wrong ${instructions_broken_row}
      DEPENDS tools/generate-instructions.py tools/wonderswan_rom.py VERBATIM)
    add_custom_target(instruction_cartridges ALL
      DEPENDS "${instructions_cart}" "${instructions_broken}")
    set(instruction_row_carts "")
    foreach(row IN LISTS instructions_new_rows)
      string(REPLACE "-" "_" row_id "${row}")
      set(row_cart "${CMAKE_CURRENT_BINARY_DIR}/awebird-instructions-broken-${row}.ws")
      add_custom_command(OUTPUT "${row_cart}"
        COMMAND Python3::Interpreter -B "${PROJECT_SOURCE_DIR}/tools/generate-instructions.py"
          "${row_cart}" --expect-wrong ${row}
        DEPENDS tools/generate-instructions.py tools/wonderswan_rom.py VERBATIM)
      list(APPEND instruction_row_carts "${row_cart}")
    endforeach()
    add_custom_target(instruction_row_cartridges ALL DEPENDS ${instruction_row_carts})
    add_executable(awebird-instruction-stub tests/instruction-stub.c libretro/sha256.c)
    target_include_directories(awebird-instruction-stub PRIVATE libretro)
    target_link_libraries(awebird-instruction-stub PRIVATE awebird)
    add_dependencies(awebird-instruction-stub instruction_cartridges instruction_row_cartridges)
    awb_warnings(awebird-instruction-stub)
    add_test(NAME instructions_metis COMMAND awebird-instruction-stub "${AWB_METIS_FIRMWARE}"
      "${instructions_cart}" "${instructions_broken}" ${instructions_broken_row})
    foreach(row IN LISTS instructions_new_rows)
      string(REPLACE "-" "_" row_id "${row}")
      add_test(NAME instructions_row_${row_id} COMMAND awebird-instruction-stub "${AWB_METIS_FIRMWARE}"
        "${instructions_cart}" "${CMAKE_CURRENT_BINARY_DIR}/awebird-instructions-broken-${row}.ws" ${row})
    endforeach()

    if(UNIX)
      add_test(NAME sram_restart COMMAND Python3::Interpreter "${PROJECT_SOURCE_DIR}/tests/sram-restart.py"
        "$<TARGET_FILE:awebird-sram-session>" "${AWB_METIS_FIRMWARE}" "${sram_cart}" "${sram_other}"
        "${PROJECT_SOURCE_DIR}/tools/sram-save.py")
    endif()
    add_test(NAME type2_sram COMMAND awebird-type2-sram "${AWB_METIS_FIRMWARE}"
      "${type2_cart}" "${landscape}" "${sram_cart}")
    # The mutant must fail for the marker reason, not a load refusal.
    add_test(NAME type2_sram_mask_rejected COMMAND "${CMAKE_COMMAND}"
      "-DPATTERN=type2 marker offset 0x1006"
      -P "${PROJECT_SOURCE_DIR}/tests/expect-failure.cmake"
      -- $<TARGET_FILE:awebird-type2-sram-mutant> "${AWB_METIS_FIRMWARE}"
      "${type2_cart}" "${landscape}" "${sram_cart}")
  endif()

  set(AWB_METIS_COLOR_FIRMWARE "" CACHE FILEPATH "Stock pinned Metis SPHINX 8 KiB firmware")
  set(AWB_WONDERSNAKE_FIXTURE "" CACHE FILEPATH "Path to the pinned Wondersnake source build")
  if(AWB_WONDERSNAKE_FIXTURE AND NOT AWB_METIS_COLOR_FIRMWARE)
    message(FATAL_ERROR "AWB_WONDERSNAKE_FIXTURE requires AWB_METIS_COLOR_FIRMWARE")
  endif()
  if(AWB_METIS_COLOR_FIRMWARE)
    file(SHA256 "${AWB_METIS_COLOR_FIRMWARE}" color_firmware_sha)
    if(NOT color_firmware_sha STREQUAL "469d028988c1fe4f5ce5de21cb8aeeb5ebe4baa367c2e5d691b754b843c551a4")
      message(FATAL_ERROR "AWB_METIS_COLOR_FIRMWARE must contain the pinned stock Metis SPHINX build")
    endif()
    set(color_cart "${CMAKE_CURRENT_BINARY_DIR}/awebird-color.wsc")
    set(color_sram_cart "${CMAKE_CURRENT_BINARY_DIR}/awebird-color-sram.wsc")
    set(color_sram_other "${CMAKE_CURRENT_BINARY_DIR}/awebird-color-sram-other.wsc")
    add_custom_command(OUTPUT "${color_cart}" "${color_sram_cart}" "${color_sram_other}"
      COMMAND Python3::Interpreter -B "${PROJECT_SOURCE_DIR}/tools/generate-color-diagnostic.py" "${color_cart}"
      COMMAND Python3::Interpreter -B "${PROJECT_SOURCE_DIR}/tools/generate-color-diagnostic.py" "${color_sram_cart}" --sram
      COMMAND Python3::Interpreter -B "${PROJECT_SOURCE_DIR}/tools/generate-color-diagnostic.py" "${color_sram_other}" --sram --second-identity
      DEPENDS tools/generate-color-diagnostic.py tools/wonderswan_rom.py VERBATIM)
    add_custom_target(color_cartridge ALL DEPENDS "${color_cart}" "${color_sram_cart}" "${color_sram_other}")
  endif()

  awb_machine_library(awebird_wrong_line)
  target_compile_definitions(awebird_wrong_line PRIVATE AWB_TEST_DELAY_LINE_IRQ)
  add_executable(awebird-wrong-line tests/diagnostic.c)
  target_link_libraries(awebird-wrong-line PRIVATE awebird_wrong_line)
  add_dependencies(awebird-wrong-line diagnostic_cartridges)
  awb_warnings(awebird-wrong-line)
  add_test(NAME wrong_line_rejected COMMAND "${CMAKE_COMMAND}"
    "-DRUNNER=$<TARGET_FILE:awebird-wrong-line>" "-DLANDSCAPE=${landscape}" "-DPORTRAIT=${portrait}"
    -P "${PROJECT_SOURCE_DIR}/tests/expect-wrong-line.cmake")
endif()

option(AWB_ENABLE_LIBFUTURO "Build the pinned libfuturo profiles and package" OFF)
if(AWB_ENABLE_LIBFUTURO)
  include(cmake/NativeProfile.cmake)
endif()

option(AWB_ENABLE_LIBRETRO "Build the experimental macOS/Linux libretro core" OFF)
if(AWB_ENABLE_LIBRETRO)
  if(NOT UNIX)
    message(FATAL_ERROR "The libretro development core currently requires a POSIX host")
  endif()
  include(cmake/LibretroCore.cmake)
endif()
