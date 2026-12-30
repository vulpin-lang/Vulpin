if(NOT DEFINED VULPIN OR NOT DEFINED INPUT OR NOT DEFINED EXPECTED)
  message(FATAL_ERROR "VULPIN, INPUT, and EXPECTED must be set")
endif()

if(DEFINED STDIN_FILE)
  execute_process(
    COMMAND "${VULPIN}" "${INPUT}"
    INPUT_FILE "${STDIN_FILE}"
    RESULT_VARIABLE result
    OUTPUT_VARIABLE actual
    ERROR_VARIABLE stderr_text
  )
else()
  execute_process(
    COMMAND "${VULPIN}" "${INPUT}"
    RESULT_VARIABLE result
    OUTPUT_VARIABLE actual
    ERROR_VARIABLE stderr_text
  )
endif()
if(NOT result EQUAL 0)
  message(FATAL_ERROR "Vulpin exited with ${result}. stderr: ${stderr_text}")
endif()

file(READ "${EXPECTED}" expected)
string(REPLACE "\r\n" "\n" actual "${actual}")
string(REPLACE "\r\n" "\n" expected "${expected}")
if(NOT actual STREQUAL expected)
  message(FATAL_ERROR "Output mismatch.\nExpected: [${expected}]\nActual:   [${actual}]\nstderr:   [${stderr_text}]")
endif()
