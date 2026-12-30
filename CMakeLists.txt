cmake_minimum_required(VERSION 3.15)
project(vulpin VERSION 1.1.1 LANGUAGES C)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)

add_executable(vulpin
  src/vulpin.c
  src/colors.c
)
target_include_directories(vulpin PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/include")
if(UNIX AND NOT APPLE)
  target_link_libraries(vulpin PRIVATE m)
endif()
if(MSVC)
  target_compile_options(vulpin PRIVATE /W4)
else()
  target_compile_options(vulpin PRIVATE -Wall -Wextra -Wpedantic)
endif()

install(TARGETS vulpin RUNTIME DESTINATION bin)

enable_testing()
foreach(test_name IN ITEMS basic callable deferred callable_list callable_plus functions functions_backslash loops control_flow conditional_jump collections try_catch vasm module_app plugin_app arithmetic input)
  set(test_input "${CMAKE_CURRENT_SOURCE_DIR}/tests/${test_name}.vul")
  if(test_name STREQUAL "plugin_app")
    set(test_input "${CMAKE_CURRENT_SOURCE_DIR}/tests/plugin-project/app.vul")
  endif()
  if(test_name STREQUAL "input")
    add_test(
      NAME ${test_name}
      COMMAND ${CMAKE_COMMAND}
        "-DVULPIN=$<TARGET_FILE:vulpin>"
        "-DINPUT=${test_input}"
        "-DEXPECTED=${CMAKE_CURRENT_SOURCE_DIR}/tests/${test_name}.expected"
        "-DSTDIN_FILE=${CMAKE_CURRENT_SOURCE_DIR}/tests/input.stdin"
        -P "${CMAKE_CURRENT_SOURCE_DIR}/tests/check-output.cmake"
    )
  else()
    add_test(
      NAME ${test_name}
      COMMAND ${CMAKE_COMMAND}
        "-DVULPIN=$<TARGET_FILE:vulpin>"
        "-DINPUT=${test_input}"
        "-DEXPECTED=${CMAKE_CURRENT_SOURCE_DIR}/tests/${test_name}.expected"
        -P "${CMAKE_CURRENT_SOURCE_DIR}/tests/check-output.cmake"
    )
  endif()
endforeach()
add_test(
  NAME version
  COMMAND ${CMAKE_COMMAND}
    "-DVULPIN=$<TARGET_FILE:vulpin>"
    -P "${CMAKE_CURRENT_SOURCE_DIR}/tests/check-version.cmake"
)
add_test(
  NAME colored_error
  COMMAND ${CMAKE_COMMAND}
    "-DVULPIN=$<TARGET_FILE:vulpin>"
    "-DINPUT=${CMAKE_CURRENT_SOURCE_DIR}/tests/error.vul"
    -P "${CMAKE_CURRENT_SOURCE_DIR}/tests/check-colored-error.cmake"
)
add_test(
  NAME colored_warning
  COMMAND ${CMAKE_COMMAND}
    "-DVULPIN=$<TARGET_FILE:vulpin>"
    "-DINPUT=${CMAKE_CURRENT_SOURCE_DIR}/tests/warning.vul"
    -P "${CMAKE_CURRENT_SOURCE_DIR}/tests/check-colored-warning.cmake"
)

add_test(
  NAME color_never
  COMMAND ${CMAKE_COMMAND}
    "-DVULPIN=$<TARGET_FILE:vulpin>"
    "-DINPUT=${CMAKE_CURRENT_SOURCE_DIR}/tests/error.vul"
    -P "${CMAKE_CURRENT_SOURCE_DIR}/tests/check-color-never.cmake"
)
