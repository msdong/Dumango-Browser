# The helper that translates pages on this device with Bergamot, the engine Firefox translates with. It is built from
# pinned sources as a project of its own, for any x86-64 CPU with SSE4.1: the matrix code picks the faster kernels of
# the CPU it runs on by itself.
include(ExternalProject)

set(BERGAMOT_COMMIT 9271618ebbdc5d21ac4dc4df9e72beb7ce644774)

# The same control-flow protection as the browser, so that the helper can run with a hardware shadow stack.
set(BERGAMOT_HARDENING_ARGS "")
if (LINUX AND CMAKE_SYSTEM_PROCESSOR MATCHES "x86_64|AMD64")
    list(APPEND BERGAMOT_HARDENING_ARGS
        -DCMAKE_C_FLAGS=-fcf-protection=full
        -DCMAKE_CXX_FLAGS=-fcf-protection=full
        -DCMAKE_EXE_LINKER_FLAGS=-Wl,-z,shstk
    )
endif()

ExternalProject_Add(translation-server
    SOURCE_DIR "${LADYBIRD_SOURCE_DIR}/Services/TranslationServer"
    PREFIX "${CMAKE_BINARY_DIR}/TranslationServer"
    CMAKE_ARGS
        -DCMAKE_BUILD_TYPE=Release
        -DCMAKE_POLICY_VERSION_MINIMUM=3.5
        -DCMAKE_C_COMPILER=${CMAKE_C_COMPILER}
        -DCMAKE_CXX_COMPILER=${CMAKE_CXX_COMPILER}
        -DCMAKE_INSTALL_PREFIX=${CMAKE_BINARY_DIR}/${IN_BUILD_PREFIX}${CMAKE_INSTALL_LIBEXECDIR}
        -DBERGAMOT_COMMIT=${BERGAMOT_COMMIT}
        -DBUILD_ARCH=x86-64-v2
        -DCOMPILE_CUDA=OFF
        -DUSE_WASM_COMPATIBLE_SOURCE=OFF
        -DUSE_RUY=ON
        -DUSE_RUY_SGEMM=ON
        -DCOMPILE_TESTS=OFF
        -DCOMPILE_UNIT_TESTS=OFF
        -DSSPLIT_USE_INTERNAL_PCRE2=OFF
        ${BERGAMOT_HARDENING_ARGS}
    # NB: The helper builds again whenever its sources change, which its own build finds out quickly.
    BUILD_ALWAYS ON
    BUILD_BYPRODUCTS "${CMAKE_BINARY_DIR}/${IN_BUILD_PREFIX}${CMAKE_INSTALL_LIBEXECDIR}/TranslationServer"
)
# NB: The package holds the browser's runtime component only, which the helper has to be part of.
install(PROGRAMS "${CMAKE_BINARY_DIR}/${IN_BUILD_PREFIX}${CMAKE_INSTALL_LIBEXECDIR}/TranslationServer" DESTINATION ${CMAKE_INSTALL_LIBEXECDIR} COMPONENT dumango_Runtime)
