# Compares what the shared library offers and needs with the expected lists. The Linux twin of check_dll.cmake.
# Usage: cmake -DNM=... -DOBJDUMP=... -DLIBRARY=... -DHEADER=... -P check_so.cmake

file(READ "${HEADER}" header)
string(REGEX MATCHALL "WC_CALL wc_[a-z_]+" expected "${header}")
list(TRANSFORM expected REPLACE "WC_CALL " "")
list(SORT expected)

execute_process(COMMAND "${NM}" -D --defined-only "${LIBRARY}" OUTPUT_VARIABLE text COMMAND_ERROR_IS_FATAL ANY)
string(REGEX MATCHALL "[^\n]+" lines "${text}")
list(TRANSFORM lines REPLACE "^.* " "")
list(SORT lines)
if(NOT lines STREQUAL expected OR NOT expected)
    message(FATAL_ERROR "Exports differ.\nExpected: ${expected}\nFound: ${lines}")
endif()

execute_process(COMMAND "${OBJDUMP}" -p "${LIBRARY}" OUTPUT_VARIABLE text COMMAND_ERROR_IS_FATAL ANY)
string(REGEX MATCHALL "NEEDED +[^\n ]+" needed "${text}")
list(TRANSFORM needed REPLACE "NEEDED +" "")
foreach(name IN LISTS needed)
    if(NOT name MATCHES "^(libc|libm|libstdc\\+\\+|libgcc_s|ld-linux-x86-64|libturbojpeg)\\.so")
        message(FATAL_ERROR "Unexpected dependency: ${name}")
    endif()
endforeach()
if(NOT needed)
    message(FATAL_ERROR "The dependency list could not be read.")
endif()
list(LENGTH expected count)
message(STATUS "${count} exports match. Needs: ${needed}")
