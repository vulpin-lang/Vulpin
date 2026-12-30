if(NOT DEFINED VULPIN OR NOT DEFINED INPUT)
  message(FATAL_ERROR "VULPIN and INPUT must be set")
endif()
execute_process(
  COMMAND "${VULPIN}" --color=never "${INPUT}"
  RESULT_VARIABLE result
  OUTPUT_VARIABLE stdout_text
  ERROR_VARIABLE stderr_text
)
if(result EQUAL 0)
  message(FATAL_ERROR "Expected an error exit status, got success")
endif()
string(ASCII 27 ESC)
string(FIND "${stderr_text}" "${ESC}" escape_index)
if(NOT escape_index EQUAL -1)
  message(FATAL_ERROR "--color=never emitted an ANSI escape sequence: [${stderr_text}]")
endif()
string(FIND "${stderr_text}" "[ERROR] unknown variable 'unknown_variable'" detail_index)
if(detail_index EQUAL -1)
  message(FATAL_ERROR "Expected a readable plain-text error. stderr: [${stderr_text}]")
endif()
