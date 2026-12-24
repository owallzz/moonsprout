# cmake/mppm_android_version_code.cmake: codes rise with every release. Run with `cmake -P`.
include(${CMAKE_CURRENT_LIST_DIR}/../cmake/mppm_android_version_code.cmake)
set(previous 100999) # the highest code Borealis gave a 0.1.0 build
foreach (describe v0.1.0-rc.12-8-dirty v0.1.0-rc.12-250 v0.1.0-rc.13 v0.1.0-rc.13-1 v0.1.0-rc.98 v0.1.0 v0.1.0-3
        v0.1.1-rc.1 v0.1.1 v0.2.0-beta.1 v0.2.0-rc.1 v0.2.0 v1.0.0)
    set(code "")
    mppm_android_version_code(${describe} code)
    if (NOT code GREATER previous)
        message(FATAL_ERROR "${describe}: ${code} is not above ${previous}")
    endif ()
    message(STATUS "${describe}: ${code}")
    set(previous ${code})
endforeach ()
set(code 1)
mppm_android_version_code(UNKNOWN-VERSION code)
if (NOT code EQUAL 1)
    message(FATAL_ERROR "no tag must leave the code alone, got ${code}")
endif ()
