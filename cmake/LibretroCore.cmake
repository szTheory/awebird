set(libretro_header_revision ae22debd425c33fe355ac2e51d9a140d7e8b3fa6)
set(libretro_header_sha256 469b0fbe2919ca9f5372b48a94ff8af51f70ee00c364798ec70670ecf6b7f9da)
set(AWB_LIBRETRO_HEADER "" CACHE FILEPATH "Path to the exact pinned libretro.h for offline builds")
if(AWB_LIBRETRO_HEADER)
  file(SHA256 "${AWB_LIBRETRO_HEADER}" supplied_sha)
  if(NOT supplied_sha STREQUAL libretro_header_sha256)
    message(FATAL_ERROR "AWB_LIBRETRO_HEADER does not match the pinned libretro API header")
  endif()
  set(libretro_header "${AWB_LIBRETRO_HEADER}")
else()
  set(libretro_header "${CMAKE_CURRENT_BINARY_DIR}/libretro-abi/libretro.h")
  if(NOT EXISTS "${libretro_header}")
    file(MAKE_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/libretro-abi")
    file(DOWNLOAD "https://raw.githubusercontent.com/libretro/libretro-common/${libretro_header_revision}/include/libretro.h"
      "${libretro_header}.download" EXPECTED_HASH "SHA256=${libretro_header_sha256}" TLS_VERIFY ON TIMEOUT 30)
    file(RENAME "${libretro_header}.download" "${libretro_header}")
  endif()
  file(SHA256 "${libretro_header}" downloaded_sha)
  if(NOT downloaded_sha STREQUAL libretro_header_sha256)
    message(FATAL_ERROR "Cached libretro API header does not match the pinned revision")
  endif()
endif()
get_filename_component(libretro_include "${libretro_header}" DIRECTORY)
function(awb_libretro_core target machine)
  set_target_properties(${machine} PROPERTIES POSITION_INDEPENDENT_CODE ON)
  add_library(${target} SHARED libretro/core.c libretro/backing.c libretro/sha256.c)
  set_target_properties(${target} PROPERTIES PREFIX "" C_VISIBILITY_PRESET hidden)
  target_compile_definitions(${target} PRIVATE _POSIX_C_SOURCE=200809L _DARWIN_C_SOURCE _DEFAULT_SOURCE
    "AWB_VERSION=\"${PROJECT_VERSION}\"")
  target_include_directories(${target} PRIVATE "${libretro_include}")
  target_link_libraries(${target} PRIVATE ${machine})
  awb_warnings(${target})
endfunction()
awb_libretro_core(awebird_libretro awebird)
if(BUILD_TESTING)
  set(AWB_CHIPS1_FIXTURE "" CACHE FILEPATH "Path to the pinned Chips1 Arrow Test fixture")
  add_test(NAME libretro_abi COMMAND Python3::Interpreter -B "${PROJECT_SOURCE_DIR}/tests/libretro-abi.py"
    "$<TARGET_FILE:awebird_libretro>" "${landscape}" "${portrait}" "${sram_cart}" "${AWB_METIS_FIRMWARE}")
  add_test(NAME libretro_audio COMMAND Python3::Interpreter -B "${PROJECT_SOURCE_DIR}/tests/libretro-audio.py"
    "$<TARGET_FILE:awebird_libretro>")

  # The core reports the committed version, and the probe rejects any other.
  add_test(NAME libretro_version COMMAND Python3::Interpreter -B "${PROJECT_SOURCE_DIR}/tests/version.py"
    core "$<TARGET_FILE:awebird_libretro>" "${PROJECT_SOURCE_DIR}/version.txt")
  set(other_version "${CMAKE_CURRENT_BINARY_DIR}/version-other.txt")
  file(WRITE "${other_version}" "0.0.0\n")
  add_test(NAME libretro_version_rejects_other COMMAND "${CMAKE_COMMAND}"
    "-DPATTERN=library_version" -P "${PROJECT_SOURCE_DIR}/tests/expect-failure.cmake" --
    "${Python3_EXECUTABLE}" -B "${PROJECT_SOURCE_DIR}/tests/version.py"
    core "$<TARGET_FILE:awebird_libretro>" "${other_version}")

  # Planted faults in the publisher; no network. The check loads the built core.
  set(release_tool Python3::Interpreter -I -B "${PROJECT_SOURCE_DIR}/tests/release-tool.py")
  add_test(NAME release_check COMMAND ${release_tool} check "$<TARGET_FILE:awebird_libretro>")
  add_test(NAME release_target COMMAND ${release_tool} target)
  add_test(NAME release_config COMMAND ${release_tool} config)

  # Direct-boot fixtures for the public sweep self-test. ALL is load-bearing:
  # CTest must see the fixtures without an explicit build step. These use
  # generated content only and never the owner corpus.
  set(sweep_fixture_dir "${CMAKE_CURRENT_BINARY_DIR}/sweep-fixtures")
  set(sweep_uniform "${sweep_fixture_dir}/sweep-uniform.ws")
  set(sweep_landscape "${sweep_fixture_dir}/awebird-landscape.ws")
  add_custom_command(OUTPUT "${sweep_uniform}" "${sweep_landscape}"
    COMMAND ${CMAKE_COMMAND} -E make_directory "${sweep_fixture_dir}"
    COMMAND Python3::Interpreter -B "${PROJECT_SOURCE_DIR}/tools/generate-sweep-uniform.py" "${sweep_uniform}"
    COMMAND ${CMAKE_COMMAND} -E copy "${landscape}" "${sweep_landscape}"
    DEPENDS tools/generate-sweep-uniform.py tools/wonderswan_rom.py "${landscape}" VERBATIM)
  add_custom_target(sweep_fixtures ALL DEPENDS "${sweep_uniform}" "${sweep_landscape}")
  add_test(NAME sweep_selftest COMMAND Python3::Interpreter -I -B
    "${PROJECT_SOURCE_DIR}/tests/sweep-selftest.py"
    --sweep "${PROJECT_SOURCE_DIR}/tools/sweep.py"
    --core "$<TARGET_FILE:awebird_libretro>"
    --fixtures "${sweep_fixture_dir}")
  if(AWB_METIS_FIRMWARE)
    set(menu_cart "${CMAKE_CURRENT_BINARY_DIR}/awebird-menu.ws")
    add_custom_command(OUTPUT "${menu_cart}"
      COMMAND Python3::Interpreter -B "${PROJECT_SOURCE_DIR}/tools/generate-menu.py" "${menu_cart}"
      DEPENDS tools/generate-menu.py tools/wonderswan_rom.py VERBATIM)
    add_custom_target(menu_cartridge ALL DEPENDS "${menu_cart}")
    add_test(NAME libretro_menu COMMAND Python3::Interpreter -B "${PROJECT_SOURCE_DIR}/tests/libretro-menu.py"
      "$<TARGET_FILE:awebird_libretro>" "${AWB_METIS_FIRMWARE}" "${menu_cart}")
    add_test(NAME libretro_instructions COMMAND Python3::Interpreter -B
      "${PROJECT_SOURCE_DIR}/tests/libretro-instructions.py" "$<TARGET_FILE:awebird_libretro>"
      "${AWB_METIS_FIRMWARE}" "${instructions_cart}" "${instructions_broken}" ${instructions_broken_row})
    foreach(row IN LISTS instructions_new_rows)
      string(REPLACE "-" "_" row_id "${row}")
      add_test(NAME libretro_instructions_row_${row_id} COMMAND Python3::Interpreter -B
        "${PROJECT_SOURCE_DIR}/tests/libretro-instructions.py" "$<TARGET_FILE:awebird_libretro>"
        "${AWB_METIS_FIRMWARE}" "${instructions_cart}"
        "${CMAKE_CURRENT_BINARY_DIR}/awebird-instructions-broken-${row}.ws" ${row})
    endforeach()
    # Type-2 SRAM: a 32 KiB backing round trip, a clean reset and a refusal.
    add_test(NAME libretro_type2 COMMAND Python3::Interpreter -B
      "${PROJECT_SOURCE_DIR}/tests/libretro-type2.py"
      "$<TARGET_FILE:awebird_libretro>" "${AWB_METIS_FIRMWARE}" "${type2_cart}")
  endif()
  if(AWB_CHIPS1_FIXTURE)
    if(NOT AWB_METIS_FIRMWARE)
      message(FATAL_ERROR "AWB_CHIPS1_FIXTURE requires AWB_METIS_FIRMWARE")
    endif()
    add_test(NAME libretro_chips1 COMMAND Python3::Interpreter -B "${PROJECT_SOURCE_DIR}/tests/libretro-chips1.py"
      "$<TARGET_FILE:awebird_libretro>" "${AWB_METIS_FIRMWARE}" "${AWB_CHIPS1_FIXTURE}")
  endif()
  if(AWB_METIS_COLOR_FIRMWARE)
    if(NOT AWB_METIS_FIRMWARE)
      message(FATAL_ERROR "AWB_METIS_COLOR_FIRMWARE requires AWB_METIS_FIRMWARE")
    endif()
    add_test(NAME libretro_color COMMAND Python3::Interpreter -B "${PROJECT_SOURCE_DIR}/tests/libretro-color.py"
      "$<TARGET_FILE:awebird_libretro>" "${AWB_METIS_FIRMWARE}" "${AWB_METIS_COLOR_FIRMWARE}" "${color_cart}")
  endif()
  if(AWB_WONDERSNAKE_FIXTURE)
    add_test(NAME libretro_wondersnake COMMAND Python3::Interpreter -B "${PROJECT_SOURCE_DIR}/tests/libretro-wondersnake.py"
      "$<TARGET_FILE:awebird_libretro>" "${AWB_WONDERSNAKE_FIXTURE}" --sphinx "${AWB_METIS_COLOR_FIRMWARE}")
  endif()
  # Off by default. A close-out run turns it on so a missing input is an error
  # instead of a replay_baseline_open test that is quietly not registered.
  option(AWB_REQUIRE_OPEN_REPLAY "Fail configuration unless replay_baseline_open can be registered" OFF)
  if(AWB_REQUIRE_OPEN_REPLAY AND NOT (AWB_METIS_FIRMWARE AND AWB_METIS_COLOR_FIRMWARE
      AND AWB_CHIPS1_FIXTURE AND AWB_WONDERSNAKE_FIXTURE))
    message(FATAL_ERROR "AWB_REQUIRE_OPEN_REPLAY needs both Metis firmware images and "
      "the Chips1 and Wondersnake fixtures")
  endif()
  # Off by default. A local proof turns it on so a missing frontend is an error
  # instead of a frontend_smoke test that is quietly not registered.
  set(AWB_RETROARCH "" CACHE FILEPATH "Pinned RetroArch binary for the headless frontend smoke")
  option(AWB_REQUIRE_FRONTEND_SMOKE "Fail configuration unless frontend_smoke can be registered" OFF)
  if(AWB_REQUIRE_FRONTEND_SMOKE AND NOT EXISTS "${AWB_RETROARCH}")
    message(FATAL_ERROR "AWB_REQUIRE_FRONTEND_SMOKE needs AWB_RETROARCH pointing at the pinned binary")
  endif()
  if(AWB_RETROARCH)
    set(frontend_smoke_tool Python3::Interpreter -B "${PROJECT_SOURCE_DIR}/tests/libretro-smoke.py")
    set(frontend_smoke_inputs --retroarch "${AWB_RETROARCH}"
      --core "$<TARGET_FILE:awebird_libretro>"
      --landscape "${landscape}" --uniform "${sweep_uniform}" --speaker "${speaker_cart}")
    # The harness removes any receipt left by an earlier run before it does
    # anything else, so a stale pass cannot satisfy the dependent check.
    add_test(NAME frontend_smoke COMMAND ${frontend_smoke_tool} ${frontend_smoke_inputs} --receipt "${CMAKE_CURRENT_BINARY_DIR}/frontend-smoke-receipt.json")
    # A pass receipt must be complete: identity, geometry, PCM and the paired
    # differential. The check reads the file the run wrote and never re-records.
    # The fixture makes CTest run the writer even when only the reader is
    # selected, so `ctest -R '^frontend_smoke_receipt$'` cannot read a stale file.
    set_tests_properties(frontend_smoke PROPERTIES FIXTURES_SETUP frontend_smoke_artifact TIMEOUT 180)
    add_test(NAME frontend_smoke_receipt COMMAND ${frontend_smoke_tool}
      --check-receipt "${CMAKE_CURRENT_BINARY_DIR}/frontend-smoke-receipt.json")
    set_tests_properties(frontend_smoke_receipt PROPERTIES FIXTURES_REQUIRED frontend_smoke_artifact TIMEOUT 60)

    # A planted mode passes only on exit status 1 plus its own token on stderr.
    function(awb_frontend_smoke_rejects name pattern)
      add_test(NAME ${name} COMMAND "${CMAKE_COMMAND}" "-DPATTERN=${pattern}"
        -P "${PROJECT_SOURCE_DIR}/tests/expect-failure.cmake" --
        "${Python3_EXECUTABLE}" -B "${PROJECT_SOURCE_DIR}/tests/libretro-smoke.py"
        ${frontend_smoke_inputs} --receipt "${CMAKE_CURRENT_BINARY_DIR}/${name}-receipt.json" ${ARGN})
      set_tests_properties(${name} PROPERTIES TIMEOUT 120)
    endfunction()
    awb_frontend_smoke_rejects(frontend_smoke_no_input_rejected
      "frontend-smoke: missing-input-cue" --perturb no-input)
    awb_frontend_smoke_rejects(frontend_smoke_silent_audio_rejected
      "frontend-smoke: silent-audio" --perturb silent-audio)
    awb_frontend_smoke_rejects(frontend_smoke_uniform_video_rejected
      "frontend-smoke: uniform-video" --perturb uniform-video)
    awb_frontend_smoke_rejects(frontend_smoke_missing_capture_rejected
      "frontend-smoke: missing-capture" --perturb missing-capture)

    # The binary fail-closed modes run before any launch, so they do not use
    # the shared helper's real --retroarch.
    add_test(NAME frontend_smoke_missing_retroarch_rejected COMMAND "${CMAKE_COMMAND}"
      "-DPATTERN=frontend-smoke: missing-retroarch"
      -P "${PROJECT_SOURCE_DIR}/tests/expect-failure.cmake" --
      "${Python3_EXECUTABLE}" -B "${PROJECT_SOURCE_DIR}/tests/libretro-smoke.py"
      --retroarch "${CMAKE_CURRENT_BINARY_DIR}/absent-retroarch"
      --core "$<TARGET_FILE:awebird_libretro>"
      --landscape "${landscape}" --uniform "${sweep_uniform}" --speaker "${speaker_cart}"
      --receipt "${CMAKE_CURRENT_BINARY_DIR}/frontend_smoke_missing_retroarch_rejected-receipt.json")
    add_test(NAME frontend_smoke_missing_ffmpeg_rejected COMMAND "${CMAKE_COMMAND}"
      "-DPATTERN=frontend-smoke: missing-ffmpeg"
      -P "${PROJECT_SOURCE_DIR}/tests/expect-failure.cmake" --
      "${CMAKE_COMMAND}" -E env "PATH=${CMAKE_CURRENT_BINARY_DIR}/absent-tools"
      "${Python3_EXECUTABLE}" -B "${PROJECT_SOURCE_DIR}/tests/libretro-smoke.py"
      --retroarch "${AWB_RETROARCH}"
      --core "$<TARGET_FILE:awebird_libretro>"
      --landscape "${landscape}" --uniform "${sweep_uniform}" --speaker "${speaker_cart}"
      --receipt "${CMAKE_CURRENT_BINARY_DIR}/frontend_smoke_missing_ffmpeg_rejected-receipt.json")
    # The stub ffmpeg is never executed: the harness stops at missing-ffprobe.
    set(ffmpeg_only_tools "${CMAKE_CURRENT_BINARY_DIR}/smoke-ffmpeg-only-tools")
    file(MAKE_DIRECTORY "${ffmpeg_only_tools}")
    file(WRITE "${ffmpeg_only_tools}/ffmpeg" "#!/bin/sh\nexit 0\n")
    file(CHMOD "${ffmpeg_only_tools}/ffmpeg" PERMISSIONS
      OWNER_READ OWNER_WRITE OWNER_EXECUTE GROUP_READ GROUP_EXECUTE WORLD_READ WORLD_EXECUTE)
    add_test(NAME frontend_smoke_missing_ffprobe_rejected COMMAND "${CMAKE_COMMAND}"
      "-DPATTERN=frontend-smoke: missing-ffprobe"
      -P "${PROJECT_SOURCE_DIR}/tests/expect-failure.cmake" --
      "${CMAKE_COMMAND}" -E env "PATH=${ffmpeg_only_tools}"
      "${Python3_EXECUTABLE}" -B "${PROJECT_SOURCE_DIR}/tests/libretro-smoke.py"
      --retroarch "${AWB_RETROARCH}"
      --core "$<TARGET_FILE:awebird_libretro>"
      --landscape "${landscape}" --uniform "${sweep_uniform}" --speaker "${speaker_cart}"
      --receipt "${CMAKE_CURRENT_BINARY_DIR}/frontend_smoke_missing_ffprobe_rejected-receipt.json")
    set_tests_properties(frontend_smoke_missing_retroarch_rejected frontend_smoke_missing_ffmpeg_rejected frontend_smoke_missing_ffprobe_rejected PROPERTIES TIMEOUT 60)
  endif()
  if(AWB_METIS_FIRMWARE AND AWB_METIS_COLOR_FIRMWARE)
    set(replay_tool Python3::Interpreter -B "${PROJECT_SOURCE_DIR}/tests/libretro-replay.py")
    set(replay_inputs --carts "${CMAKE_CURRENT_BINARY_DIR}"
      --aswan "${AWB_METIS_FIRMWARE}" --sphinx "${AWB_METIS_COLOR_FIRMWARE}"
      --baseline "${PROJECT_SOURCE_DIR}/tests/fixtures/replay-v1.7.json")
    add_test(NAME replay_baseline COMMAND ${replay_tool}
      "$<TARGET_FILE:awebird_libretro>" ${replay_inputs} --set generated)
    if(AWB_CHIPS1_FIXTURE AND AWB_WONDERSNAKE_FIXTURE)
      add_test(NAME replay_baseline_open COMMAND ${replay_tool}
        "$<TARGET_FILE:awebird_libretro>" ${replay_inputs} --set open
        --chips1 "${AWB_CHIPS1_FIXTURE}" --wondersnake "${AWB_WONDERSNAKE_FIXTURE}")
    endif()

    # The comparison must fail for an altered build, a skipped script and altered digests.
    awb_libretro_core(awebird_libretro_wrong_line awebird_wrong_line)
    function(awb_replay_rejects name core pattern)
      add_test(NAME ${name} COMMAND "${CMAKE_COMMAND}" "-DPATTERN=${pattern}"
        -P "${PROJECT_SOURCE_DIR}/tests/expect-failure.cmake" --
        "${Python3_EXECUTABLE}" -B "${PROJECT_SOURCE_DIR}/tests/libretro-replay.py"
        "$<TARGET_FILE:${core}>" ${replay_inputs} --set generated ${ARGN})
    endfunction()
    awb_replay_rejects(replay_rejects_mutant awebird_libretro_wrong_line
      "replay mismatch: diag-landscape-direct: video differs")
    awb_replay_rejects(replay_rejects_missing awebird_libretro
      "replay missing: menu did not run" --drop menu)
    awb_replay_rejects(replay_rejects_audio awebird_libretro
      "replay mismatch: menu: audio differs" --perturb audio)
    awb_replay_rejects(replay_rejects_save awebird_libretro
      "replay mismatch: sram-write: save bytes differ" --perturb save)
    # A correction is the only way a recorded digest may differ: a stale one and
    # one whose candidate is not the run fail, and a matching one is accepted.
    awb_replay_rejects(replay_rejects_stale_correction awebird_libretro
      "replay mismatch: menu: audio correction is stale"
      --perturb stale-correction)
    awb_replay_rejects(replay_rejects_wrong_correction awebird_libretro
      "replay mismatch: menu: audio differs from baseline and the correction candidate does not match"
      --perturb wrong-correction)
    # No pass-pattern property: CTest then requires exit status 0.
    add_test(NAME replay_accepts_correction COMMAND ${replay_tool}
      "$<TARGET_FILE:awebird_libretro>" ${replay_inputs} --set generated --perturb accepted-correction)
  endif()
endif()
