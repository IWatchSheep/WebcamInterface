# Compares what the DLL offers and needs with the expected lists.
# Usage: cmake -DDUMPBIN=... -DDLL=... -DHEADER=... -P check_dll.cmake

function(dump option output)
    execute_process(COMMAND "${DUMPBIN}" /nologo ${option} "${DLL}"
        OUTPUT_VARIABLE text RESULT_VARIABLE result)
    if(NOT result EQUAL 0)
        message(FATAL_ERROR "dumpbin ${option} failed.")
    endif()
    set(${output} "${text}" PARENT_SCOPE)
endfunction()

file(READ "${HEADER}" header)
string(REGEX MATCHALL "WC_CALL wc_[a-z_]+" expected "${header}")
list(TRANSFORM expected REPLACE "WC_CALL " "")
list(SORT expected)

dump(/exports text)
string(REGEX MATCHALL "\n +[0-9]+ +[0-9A-F]+ +[0-9A-F]+ +[^ \r\n]+" lines "${text}")
list(TRANSFORM lines REPLACE "^.* " "")
list(SORT lines)
if(NOT lines STREQUAL expected OR NOT expected)
    message(FATAL_ERROR "Exports differ.\nExpected: ${expected}\nFound: ${lines}")
endif()

dump(/dependents text)
# The report starts with the path of the DLL itself.
string(REGEX REPLACE "Dump of file[^\n]*" "" text "${text}")
string(REGEX MATCHALL "[^ \r\n]+\\.dll" needed "${text}")
set(found 0)
foreach(name IN LISTS needed)
    string(TOLOWER "${name}" name)
    if(name MATCHES "^(mf|mfplat|mfreadwrite|ole32|kernel32)\\.dll$")
        math(EXPR found "${found} + 1")
    elseif(NOT name MATCHES "^(msvcp140(_[a-z0-9_]+)?|vcruntime140(_1)?|ucrtbase)d?\\.dll$" AND
           NOT name MATCHES "^api-ms-win-crt-[a-z0-9-]+\\.dll$")
        message(FATAL_ERROR "Unexpected dependency: ${name}")
    endif()
endforeach()
if(found EQUAL 0)
    message(FATAL_ERROR "The dependency list could not be read.")
endif()
list(LENGTH expected count)
message(STATUS "${count} exports match. Needs: ${needed}")
