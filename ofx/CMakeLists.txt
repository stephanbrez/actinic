cmake_minimum_required(VERSION 3.24)
project(actinic_develop_spike CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)

set(ACTINIC_SDK "/opt/resolve/Developer/OpenFX" CACHE PATH "Resolve's bundled OpenFX SDK")
set(ACTINIC_PLUGIN_ID "org.actinic.DevelopSpike" CACHE STRING "OFX plugin identifier")

option(ACTINIC_TSAN "Build everything with -fsanitize=thread" OFF)
option(ACTINIC_BUILD_TESTS "Build ctest unit tests" ON)

if(ACTINIC_TSAN)
  set(ACTINIC_SAN_FLAGS -fsanitize=thread -g -O1)
endif()

# --- Build id: git sha + sha256 of the plugin sources, computed at configure.
execute_process(COMMAND git rev-parse HEAD
                WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
                OUTPUT_VARIABLE ACT_GIT_SHA OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
if(NOT ACT_GIT_SHA)
  set(ACT_GIT_SHA "nogit")
endif()
set(ACT_FP "")
file(GLOB ACT_SRC_FILES CONFIGURE_DEPENDS
     ${CMAKE_CURRENT_SOURCE_DIR}/src/*.cpp ${CMAKE_CURRENT_SOURCE_DIR}/src/*.hpp
     ${CMAKE_CURRENT_SOURCE_DIR}/src/*.h.in)
foreach(f ${ACT_SRC_FILES})
  file(SHA256 ${f} ACT_H)
  string(APPEND ACT_FP ${ACT_H})
endforeach()
string(APPEND ACT_FP ${ACT_GIT_SHA})
string(SHA256 ACT_SRC_SHA "${ACT_FP}")
# Re-run configure (and re-hash) whenever any source file content changes,
# so the build id always matches the code actually built.
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${ACT_SRC_FILES})
string(SUBSTRING ${ACT_GIT_SHA} 0 8 ACT_GIT8)
string(SUBSTRING ${ACT_SRC_SHA} 0 8 ACT_SRC8)
set(ACTINIC_BUILD_ID "actinic-p1-${ACT_GIT8}+${ACT_SRC8}")
configure_file(src/build_id.h.in ${CMAKE_CURRENT_BINARY_DIR}/generated/build_id.h @ONLY)
message(STATUS "Actinic build id: ${ACTINIC_BUILD_ID}")

find_package(Threads REQUIRED)

# --- Rust FFI staticlib over the pinned negpy_core (VAL-FFI-001..003).
# Plain cargo invocation (no Corrosion). The git dependency is fetched from
# GitHub on the first build (network needed once, then cached by cargo) and
# pinned by the committed Cargo.lock (--locked). The cargo target dir lives
# inside the CMake build dir, never in the source tree.
find_program(CARGO_EXECUTABLE cargo REQUIRED)
set(NEGPY_FFI_DIR ${CMAKE_CURRENT_SOURCE_DIR}/negpy_ffi)
set(NEGPY_FFI_LIB ${CMAKE_CURRENT_BINARY_DIR}/cargo-target/release/libnegpy_ffi.a)
add_custom_target(negpy_ffi_build
  COMMAND ${CMAKE_COMMAND} -E env CARGO_TARGET_DIR=${CMAKE_CURRENT_BINARY_DIR}/cargo-target
          ${CARGO_EXECUTABLE} build --locked --release
  WORKING_DIRECTORY ${NEGPY_FFI_DIR}
  BYPRODUCTS ${NEGPY_FFI_LIB}
  VERBATIM
  COMMENT "cargo build --locked --release (negpy_ffi staticlib)")
add_library(negpy_ffi STATIC IMPORTED GLOBAL)
set_target_properties(negpy_ffi PROPERTIES
  IMPORTED_LOCATION ${NEGPY_FFI_LIB}
  INTERFACE_INCLUDE_DIRECTORIES ${NEGPY_FFI_DIR}/include)

# --- Pure core: no OFX headers, no host dependencies.
add_library(actinic_core STATIC
  src/json.cpp
  src/calibration.cpp
  src/transform.cpp
  src/stats.cpp
  src/render_core.cpp
  src/log.cpp
  src/sha256.cpp)
target_include_directories(actinic_core PUBLIC
  ${CMAKE_CURRENT_SOURCE_DIR}/src
  ${CMAKE_CURRENT_BINARY_DIR}/generated)
target_compile_options(actinic_core PRIVATE -Wall -Wextra ${ACTINIC_SAN_FLAGS})
target_link_libraries(actinic_core PUBLIC Threads::Threads ${ACTINIC_SAN_FLAGS}
  negpy_ffi ${CMAKE_DL_LIBS} m)
add_dependencies(actinic_core negpy_ffi_build)

# --- OpenFX Support Library, compiled in (BSD-3), warnings off for SDK code.
add_library(ofx_support STATIC
  ${ACTINIC_SDK}/Support/Library/ofxsCore.cpp
  ${ACTINIC_SDK}/Support/Library/ofxsImageEffect.cpp
  ${ACTINIC_SDK}/Support/Library/ofxsInteract.cpp
  ${ACTINIC_SDK}/Support/Library/ofxsLog.cpp
  ${ACTINIC_SDK}/Support/Library/ofxsMultiThread.cpp
  ${ACTINIC_SDK}/Support/Library/ofxsParams.cpp
  ${ACTINIC_SDK}/Support/Library/ofxsProperty.cpp
  ${ACTINIC_SDK}/Support/Library/ofxsPropertyValidation.cpp)
target_include_directories(ofx_support PUBLIC
  ${ACTINIC_SDK}/OpenFX-1.4/include
  ${ACTINIC_SDK}/Support/include)
target_compile_options(ofx_support PRIVATE -w ${ACTINIC_SAN_FLAGS})
target_link_libraries(ofx_support PUBLIC Threads::Threads ${ACTINIC_SAN_FLAGS})

# --- The plugin.
add_library(ActinicDevelopSpike MODULE src/actinic_plugin.cpp)
target_compile_options(ActinicDevelopSpike PRIVATE -Wall -Wextra ${ACTINIC_SAN_FLAGS})
target_link_libraries(ActinicDevelopSpike PRIVATE actinic_core ofx_support ${ACTINIC_SAN_FLAGS})
set_target_properties(ActinicDevelopSpike PROPERTIES
  PREFIX ""
  SUFFIX ".ofx"
  LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/ActinicDevelopSpike.ofx.bundle/Contents/Linux-x86-64")

# --- Unit tests.
if(ACTINIC_BUILD_TESTS)
  enable_testing()
  add_library(actinic_test_util INTERFACE)
  target_include_directories(actinic_test_util INTERFACE ${CMAKE_CURRENT_SOURCE_DIR}/tests)

  foreach(t calibration transform stats render_core log sha256)
    add_executable(test_${t} tests/test_${t}.cpp)
    target_link_libraries(test_${t} PRIVATE actinic_core actinic_test_util ${ACTINIC_SAN_FLAGS})
    add_test(NAME test_${t} COMMAND test_${t})
    set_tests_properties(test_${t} PROPERTIES
      ENVIRONMENT "ACTINIC_FIXTURE_DIR=${CMAKE_CURRENT_SOURCE_DIR}/../fixtures/phase1")
  endforeach()

  # VAL-FFI-002/003: negpy_ffi C ABI from C++ (bad inputs + concurrency).
  add_executable(test_negpy_ffi tests/test_negpy_ffi.cpp)
  target_link_libraries(test_negpy_ffi PRIVATE actinic_core actinic_test_util
    ${ACTINIC_SAN_FLAGS})
  add_test(NAME test_negpy_ffi COMMAND test_negpy_ffi)
  # Mixed-mode TSan limitation: the Rust staticlib is uninstrumented (-Zsanitizer
  # needs nightly; only stable 1.99 is installed), so TSan cannot see the atomics
  # inside rayon/crossbeam and flags their allocator effects as races. Suppressed
  # frames: rayon/crossbeam internals only; negpy_core and C++ frames still
  # report. See tests/tsan-negpy-ffi.supp.
  set_tests_properties(test_negpy_ffi PROPERTIES
    ENVIRONMENT "TSAN_OPTIONS=suppressions=${CMAKE_CURRENT_SOURCE_DIR}/tests/tsan-negpy-ffi.supp")
endif()
