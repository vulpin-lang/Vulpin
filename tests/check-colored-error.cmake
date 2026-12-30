if(NOT DEFINED VULPIN OR NOT DEFINED INPUT)
  message(FATAL_ERROR "VULPIN and INPUT must be set")
endif()
execute_process(
  COMMAND "${VULPIN}" --color=always "${INPUT}"
  RESULT_VARIABLE result
  OUTPUT_VARIABLE stdout_text
  ERROR_VARIABLE stderr_text
)
if(result EQUAL 0)
  message(FATAL_ERROR "Expected an error exit status, got success. stderr: ${stderr_text}")
endif()
string(ASCII 27 ESC)
set(expected_prefix "${ESC}[1;31m[ERROR]${ESC}[0m")
string(FIND "${stderr_text}" "${expected_prefix}" color_index)
if(color_index EQUAL -1)
  message(FATAL_ERROR "Expected a red [ERROR] diagnostic. stderr: [${stderr_text}]")
endif()
string(FIND "${stderr_text}" "unknown variable 'unknown_variable'" detail_index)
if(detail_index EQUAL -1)
  message(FATAL_ERROR "Error details were missing. stderr: [${stderr_text}]")
endif()
