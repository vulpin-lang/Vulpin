if(NOT DEFINED VULPIN OR NOT DEFINED INPUT)
  message(FATAL_ERROR "VULPIN and INPUT must be set")
endif()
execute_process(
  COMMAND "${VULPIN}" --color=always "${INPUT}"
  RESULT_VARIABLE result
  OUTPUT_VARIABLE stdout_text
  ERROR_VARIABLE stderr_text
)
if(NOT result EQUAL 0)
  message(FATAL_ERROR "Expected a warning-only successful run, got ${result}. stderr: ${stderr_text}")
endif()
string(ASCII 27 ESC)
set(expected_prefix "${ESC}[1;38;5;208m[WARNING]${ESC}[0m")
string(FIND "${stderr_text}" "${expected_prefix}" color_index)
if(color_index EQUAL -1)
  message(FATAL_ERROR "Expected an orange [WARNING] diagnostic. stderr: [${stderr_text}]")
endif()
string(FIND "${stderr_text}" "variable to delete was not found" detail_index)
if(detail_index EQUAL -1)
  message(FATAL_ERROR "Warning details were missing. stderr: [${stderr_text}]")
endif()
