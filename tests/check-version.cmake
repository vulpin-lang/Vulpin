if(NOT DEFINED VULPIN)
  message(FATAL_ERROR "VULPIN was not set")
endif()
foreach(version_arg IN ITEMS --version -V version)
  execute_process(
    COMMAND "${VULPIN}" "${version_arg}"
    RESULT_VARIABLE result
    OUTPUT_VARIABLE actual
    ERROR_VARIABLE stderr_text
  )
  if(NOT result EQUAL 0)
    message(FATAL_ERROR "${version_arg} exited with ${result}. stderr: ${stderr_text}")
  endif()
  if(NOT actual STREQUAL "Vulpin 1.1.1\n")
    message(FATAL_ERROR "${version_arg} should print 'Vulpin 1.1.1', got: [${actual}]")
  endif()
  if(NOT stderr_text STREQUAL "")
    message(FATAL_ERROR "${version_arg} wrote unexpected stderr: ${stderr_text}")
  endif()
endforeach()
