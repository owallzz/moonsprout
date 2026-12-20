# CI and release builds only (the Windows jobs of ci.yml and release.yml): included after each project() via CMAKE_PROJECT_INCLUDE.
# CMake tells clang-cl to write gcc-style depfiles (-clang:-MD -clang:-MF), a side output that the
# compiler cache doesn't produce on a hit. Use cl-style /showIncludes instead: the cache replays it
# with the compiler's output, and Ninja reads it directly.
foreach(lang C CXX)
    if(CMAKE_${lang}_COMPILER_FRONTEND_VARIANT STREQUAL "MSVC")
        set(CMAKE_DEPFILE_FLAGS_${lang} "/showIncludes")
        set(CMAKE_${lang}_DEPFILE_FORMAT msvc)
    endif()
endforeach()
