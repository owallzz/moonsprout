# CI only (ci.yml, Windows job): included after each project() via CMAKE_PROJECT_INCLUDE.
# CMake tells clang-cl to write gcc-style depfiles (-clang:-MD -clang:-MF), which ccache rejects as
# an unsupported option, so every compile went uncached. Use cl-style /showIncludes instead, which
# ccache supports and Ninja reads directly.
foreach(lang C CXX)
    if(CMAKE_${lang}_COMPILER_FRONTEND_VARIANT STREQUAL "MSVC")
        set(CMAKE_DEPFILE_FLAGS_${lang} "/showIncludes")
        set(CMAKE_${lang}_DEPFILE_FORMAT msvc)
    endif()
endforeach()
