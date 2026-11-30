# Makes the pinned Bergamot sources build with current compilers and run on any x86-64 CPU it supports:
# warnings no longer stop the build, and the headers that newer standard libraries no longer include are named.
foreach (file IN ITEMS 3rd_party/marian-dev/CMakeLists.txt 3rd_party/marian-dev/src/3rd_party/intgemm/CMakeLists.txt)
    file(READ "${file}" contents)
    string(REPLACE "-Werror;" "" contents "${contents}")
    string(REPLACE " -Werror " " " contents "${contents}")
    string(REPLACE "-D_USE_INTERNAL_STRING_VIEW\")" "-D_USE_INTERNAL_STRING_VIEW -include cstdint\")" contents "${contents}")
    file(WRITE "${file}" "${contents}")
endforeach()
