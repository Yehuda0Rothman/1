cmake_minimum_required(VERSION 3.20)
project(V32NativeEngine VERSION 0.1.0 LANGUAGES CXX)

option(V32_BUILD_TESTS "Build v32 engine tests" ON)
option(V32_NATIVE_TUNING "Tune native build for the current CPU" OFF)

add_library(v32_core v32_engine.cpp)
target_include_directories(v32_core PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_compile_features(v32_core PUBLIC cxx_std_20)

if(MSVC)
  target_compile_options(v32_core PRIVATE /O2 /W4 /permissive-)
else()
  target_compile_options(v32_core PRIVATE -O3 -Wall -Wextra -Wpedantic)
  if(V32_NATIVE_TUNING AND NOT EMSCRIPTEN)
    target_compile_options(v32_core PRIVATE -march=native)
  endif()
endif()

if(EMSCRIPTEN)
  # WebAssembly SIMD accelerates the same portable C++ core in supported browsers.
  target_compile_options(v32_core PRIVATE -msimd128)
  add_executable(v32_engine_wasm wasm_api.cpp)
  target_link_libraries(v32_engine_wasm PRIVATE v32_core)
  set_target_properties(v32_engine_wasm PROPERTIES OUTPUT_NAME "v32-engine" SUFFIX ".js")
  target_link_options(v32_engine_wasm PRIVATE
    "-O3"
    "-sMODULARIZE=1"
    "-sEXPORT_NAME=createv32Engine"
    "-sENVIRONMENT=web,worker"
    "-sALLOW_MEMORY_GROWTH=1"
    "-sNO_EXIT_RUNTIME=1"
    "-sEXPORTED_FUNCTIONS=_v32_set_fen,_v32_search,_v32_perft,_v32_clear_hash,_v32_new_game,_malloc,_free"
    "-sEXPORTED_RUNTIME_METHODS=ccall,cwrap"
  )
else()
  add_executable(v32_engine main.cpp)
  target_link_libraries(v32_engine PRIVATE v32_core)
  set_target_properties(v32_engine PROPERTIES OUTPUT_NAME "v32-engine")
endif()

if(V32_BUILD_TESTS AND NOT EMSCRIPTEN)
  enable_testing()
  add_executable(v32_perft_tests tests/perft_tests.cpp)
  target_link_libraries(v32_perft_tests PRIVATE v32_core)
  add_test(NAME v32_perft_tests COMMAND v32_perft_tests)
  add_executable(v32_search_tests tests/search_tests.cpp)
  target_link_libraries(v32_search_tests PRIVATE v32_core)
  add_test(NAME v32_search_tests COMMAND v32_search_tests)
  add_executable(v32_see_tests tests/see_tests.cpp)
  target_link_libraries(v32_see_tests PRIVATE v32_core)
  add_test(NAME v32_see_tests COMMAND v32_see_tests)
endif()
