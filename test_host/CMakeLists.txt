cmake_minimum_required(VERSION 3.16)
project(wt_host_tests C)
set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)
enable_testing()

set(C ${CMAKE_CURRENT_SOURCE_DIR}/../firmware/components)
add_compile_options(-Wall -Wextra)

# name -> sources; each test is an assert-based executable (NDEBUG undefined).
function(wt_test name)
  add_executable(${name} ${name}.c ${ARGN})
  target_include_directories(${name} PRIVATE ${C}/proto ${C}/codec ${C}/jitter ${C}/dsp)
  target_compile_options(${name} PRIVATE -UNDEBUG)
  add_test(NAME ${name} COMMAND ${name})
endfunction()

wt_test(test_proto  ${C}/proto/proto.c)
wt_test(test_adpcm  ${C}/codec/adpcm.c)
wt_test(test_jitter ${C}/jitter/jitter.c)
wt_test(test_dsp    ${C}/dsp/dcblock.c ${C}/dsp/decim.c ${C}/dsp/limiter.c ${C}/dsp/tones.c)
