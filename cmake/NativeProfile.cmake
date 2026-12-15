include(GNUInstallDirs)
find_package(Git REQUIRED)
set(AWB_LIBFUTURO_SOURCE "" CACHE PATH "Local checkout of the pinned libfuturo SDK")
set(sdk_revision ee59aae281ff2d21a157c5aa2377197994fec559)
if(AWB_LIBFUTURO_SOURCE)
  execute_process(COMMAND "${GIT_EXECUTABLE}" -C "${AWB_LIBFUTURO_SOURCE}" rev-parse HEAD
    OUTPUT_VARIABLE sdk_head OUTPUT_STRIP_TRAILING_WHITESPACE COMMAND_ERROR_IS_FATAL ANY)
  execute_process(COMMAND "${GIT_EXECUTABLE}" -C "${AWB_LIBFUTURO_SOURCE}" status --porcelain
    OUTPUT_VARIABLE sdk_changes OUTPUT_STRIP_TRAILING_WHITESPACE COMMAND_ERROR_IS_FATAL ANY)
  if(NOT sdk_head STREQUAL sdk_revision OR NOT sdk_changes STREQUAL "")
    message(FATAL_ERROR "The local libfuturo checkout must be clean at ${sdk_revision}")
  endif()
  set(sdk_source "${AWB_LIBFUTURO_SOURCE}")
else()
  include(FetchContent)
  FetchContent_Declare(libfuturo_sdk
    GIT_REPOSITORY https://github.com/szTheory/libfuturo.git
    GIT_TAG "${sdk_revision}"
    GIT_SUBMODULES ""
    SOURCE_SUBDIR awebird-fetch-only)
  FetchContent_MakeAvailable(libfuturo_sdk)
  set(sdk_source "${libfuturo_sdk_SOURCE_DIR}")
endif()

# Keep the upstream checkout immutable. Apply this project’s profile dispatch
# on a configure-owned copy of the source and retain the upstream public header.
set(dispatcher "${CMAKE_CURRENT_BINARY_DIR}/libfuturo-dispatch")
file(MAKE_DIRECTORY "${dispatcher}/src")
configure_file("${sdk_source}/src/synthetic.c" "${dispatcher}/src/synthetic.c" COPYONLY)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
  "${PROJECT_SOURCE_DIR}/native/libfuturo-dispatch.patch")
execute_process(COMMAND "${CMAKE_COMMAND}" -E env
  "GIT_CEILING_DIRECTORIES=${CMAKE_CURRENT_BINARY_DIR}"
  "${GIT_EXECUTABLE}" apply "${PROJECT_SOURCE_DIR}/native/libfuturo-dispatch.patch"
  WORKING_DIRECTORY "${dispatcher}" COMMAND_ERROR_IS_FATAL ANY)
file(STRINGS "${dispatcher}/src/synthetic.c" profile_include REGEX "^#include \"profile.h\"")
if(NOT profile_include)
  message(FATAL_ERROR "The AweBird profile patch did not modify the libfuturo dispatcher")
endif()

add_library(awebird-libfuturo STATIC "${dispatcher}/src/synthetic.c" native/profile.c)
add_library(awebird::libfuturo ALIAS awebird-libfuturo)
set_target_properties(awebird-libfuturo PROPERTIES EXPORT_NAME libfuturo)
target_link_libraries(awebird-libfuturo PRIVATE awebird)
target_include_directories(awebird-libfuturo
  PRIVATE "${sdk_source}/src" "${PROJECT_SOURCE_DIR}/native"
  PUBLIC "$<BUILD_INTERFACE:${sdk_source}/include>"
         "$<BUILD_INTERFACE:${PROJECT_SOURCE_DIR}/include>"
         "$<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>")

set(identity "${sdk_revision}|${CMAKE_SYSTEM_NAME}|${CMAKE_SYSTEM_PROCESSOR}|${CMAKE_C_COMPILER_ID}|${CMAKE_C_COMPILER_VERSION}|${CMAKE_C_FLAGS}|${CMAKE_BUILD_TYPE}")
set(hashed_paths CMakeLists.txt cmake/NativeProfile.cmake native/libfuturo-dispatch.patch
  native/profile.c native/profile.h include/awebird/libfuturo.h include/awebird/machine.h
  src/machine_internal.h src/cpu_internal.h ${machine_sources})
# Every file under src/ shapes the machine, so none may be missing from the hash.
file(GLOB src_files RELATIVE "${PROJECT_SOURCE_DIR}" CONFIGURE_DEPENDS
  "${PROJECT_SOURCE_DIR}/src/*.c" "${PROJECT_SOURCE_DIR}/src/*.h")
foreach(path IN LISTS src_files)
  if(NOT path IN_LIST hashed_paths)
    message(FATAL_ERROR "${path} is not in the libfuturo build_id hash; add it to hashed_paths in cmake/NativeProfile.cmake")
  endif()
endforeach()
foreach(path IN LISTS hashed_paths)
  set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${PROJECT_SOURCE_DIR}/${path}")
  file(SHA256 "${PROJECT_SOURCE_DIR}/${path}" digest)
  string(APPEND identity "|${path}=${digest}")
endforeach()
string(SHA256 fingerprint "${identity}")
target_compile_definitions(awebird-libfuturo PRIVATE
  LF_HAS_AWEBIRD LF_AWEBIRD_PACKAGE "LF_BUILD_ID=\"awebird-sha256:${fingerprint}\"")
awb_warnings(awebird-libfuturo)

set(package_dir "${CMAKE_INSTALL_LIBDIR}/cmake/awebird-libfuturo")
install(TARGETS awebird-libfuturo awebird EXPORT awebird-libfuturo-targets
  ARCHIVE DESTINATION "${CMAKE_INSTALL_LIBDIR}")
install(EXPORT awebird-libfuturo-targets NAMESPACE awebird:: DESTINATION "${package_dir}")
install(FILES cmake/awebird-libfuturo-config.cmake DESTINATION "${package_dir}")
install(FILES "${sdk_source}/include/libfuturo/libfuturo.h"
  DESTINATION "${CMAKE_INSTALL_INCLUDEDIR}/libfuturo")
install(FILES include/awebird/libfuturo.h DESTINATION "${CMAKE_INSTALL_INCLUDEDIR}/awebird")
install(FILES "${sdk_source}/LICENSE"
  DESTINATION "${CMAKE_INSTALL_DATADIR}/licenses/libfuturo")

if(BUILD_TESTING)
  add_executable(awebird-native-diagnostic tests/native-diagnostic.c)
  target_link_libraries(awebird-native-diagnostic PRIVATE awebird::libfuturo)
  awb_warnings(awebird-native-diagnostic)
  add_dependencies(awebird-native-diagnostic diagnostic_cartridges)
  add_test(NAME native_source COMMAND awebird-native-diagnostic "${landscape}" "${portrait}")
  add_test(NAME native_relocated COMMAND "${CMAKE_COMMAND}"
    "-DBUILD=${CMAKE_CURRENT_BINARY_DIR}" "-DSOURCE=${PROJECT_SOURCE_DIR}"
    "-DCONFIG=$<CONFIG>" "-DPACKAGE_DIR=${package_dir}" "-DCC=${CMAKE_C_COMPILER}"
    "-DLANDSCAPE=${landscape}" "-DPORTRAIT=${portrait}"
    "-DSOURCE_CONSUMER=$<TARGET_FILE:awebird-native-diagnostic>"
    -P "${PROJECT_SOURCE_DIR}/tests/native-relocated.cmake")
  if(AWB_METIS_FIRMWARE)
    add_test(NAME native_cartridge_relocated COMMAND "${CMAKE_COMMAND}"
      "-DBUILD=${CMAKE_CURRENT_BINARY_DIR}" "-DSOURCE=${PROJECT_SOURCE_DIR}"
      "-DCONFIG=$<CONFIG>" "-DPACKAGE_DIR=${package_dir}" "-DCC=${CMAKE_C_COMPILER}"
      "-DFIRMWARE=${AWB_METIS_FIRMWARE}" "-DCART=${sram_cart}"
      -P "${PROJECT_SOURCE_DIR}/tests/native-cartridge-relocated.cmake")
  endif()
  if(AWB_METIS_COLOR_FIRMWARE)
    add_test(NAME native_color_relocated COMMAND "${CMAKE_COMMAND}"
      "-DBUILD=${CMAKE_CURRENT_BINARY_DIR}" "-DSOURCE=${PROJECT_SOURCE_DIR}"
      "-DCONFIG=$<CONFIG>" "-DPACKAGE_DIR=${package_dir}" "-DCC=${CMAKE_C_COMPILER}"
      "-DASWAN=${AWB_METIS_FIRMWARE}" "-DSPHINX=${AWB_METIS_COLOR_FIRMWARE}"
      "-DCART=${color_cart}" "-DSRAM_CART=${sram_cart}" "-DROM=${AWB_WONDERSNAKE_FIXTURE}"
      "-DCOLOR_SRAM_CART=${color_sram_cart}" "-DCOLOR_SRAM_OTHER_CART=${color_sram_other}"
      "-DPYTHON=$<TARGET_FILE:Python3::Interpreter>"
      -P "${PROJECT_SOURCE_DIR}/tests/native-color-relocated.cmake")
  endif()
endif()
