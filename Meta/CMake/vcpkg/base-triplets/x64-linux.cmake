set(VCPKG_CMAKE_SYSTEM_NAME Linux)
set(VCPKG_TARGET_ARCHITECTURE x64)
set(VCPKG_CRT_LINKAGE dynamic)

# Hardware shadow stacks (Intel CET, AMD shadow stack) are only switched on for a process when every library it loads
# is marked as compatible. The dependencies are built with the same control-flow protection as the browser itself,
# and their hand-written assembly, which only uses ordinary calls and returns, is marked by the linker.
string(APPEND VCPKG_C_FLAGS " -fcf-protection=full")
string(APPEND VCPKG_CXX_FLAGS " -fcf-protection=full")
string(APPEND VCPKG_LINKER_FLAGS " -Wl,-z,shstk")
# vcpkg hashes only the triplet file itself, so cached builds without these flags would otherwise be reused.
list(APPEND VCPKG_HASH_ADDITIONAL_FILES "${CMAKE_CURRENT_LIST_FILE}")

include(${CMAKE_CURRENT_LIST_DIR}/base.cmake)

# Ports with build systems of their own, such as libvpx, take the flags from the environment instead. This comes after
# the user variables, which set the environment's linker flags.
set(ENV{CFLAGS} "$ENV{CFLAGS} -fcf-protection=full")
set(ENV{CXXFLAGS} "$ENV{CXXFLAGS} -fcf-protection=full")
set(ENV{LDFLAGS} "$ENV{LDFLAGS} -Wl,-z,shstk")
