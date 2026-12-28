add_cxx_compile_options(-Wvla)

set(SOURCES
    CertificateVerification.cpp
    TLSv12.cpp
)

if (WIN32)
    list(APPEND SOURCES SystemRootsWindows.cpp)
endif()

ladybird_lib(LibTLS tls)
target_link_libraries(LibTLS PRIVATE LibCore LibCrypto LibFileSystem)

target_link_libraries(LibTLS PUBLIC OpenSSL::SSL)

if (WIN32)
    target_link_libraries(LibTLS PRIVATE crypt32)
endif()
