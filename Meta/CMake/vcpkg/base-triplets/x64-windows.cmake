set(VCPKG_TARGET_ARCHITECTURE x64)
set(VCPKG_CRT_LINKAGE dynamic)

# Windows enforces hardware shadow stacks fully only inside images linked with /CETCOMPAT; in the others a mismatched
# return address is tolerated. The browser's own images have it, and so do the dependencies now.
string(APPEND VCPKG_LINKER_FLAGS " /CETCOMPAT")
# vcpkg hashes only the triplet file itself, so cached builds without this flag would otherwise be reused.
list(APPEND VCPKG_HASH_ADDITIONAL_FILES "${CMAKE_CURRENT_LIST_FILE}")

include(${CMAKE_CURRENT_LIST_DIR}/base.cmake)

# Ports with build systems of their own, such as OpenSSL and FFmpeg, call the linker directly; link.exe and lld-link
# both take extra options from _LINK_.
set(ENV{_LINK_} "$ENV{_LINK_} /CETCOMPAT")
