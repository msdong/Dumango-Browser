set(SOURCES
    AIA.cpp
    PreloadedIntermediates.cpp
    RevocationFilters.cpp
    AlternativeServiceProbe.cpp
    AlternativeServices.cpp
    CertificateExceptions.cpp
    ConnectionFromClient.cpp
    ControlConnectionFromClient.cpp
    CURL.cpp
    DNSOverHTTPSSocket.cpp
    IdleMemoryRelease.cpp
    OpaqueResponseBlocking.cpp
    Request.cpp
    RequestPipe.cpp
    Resolver.cpp
    ResourceSubstitutionMap.cpp
    SiteCurlMulti.cpp
    TurnStream.cpp
    WebSocketImplCurl.cpp
)

if (LINUX)
    list(APPEND SOURCES SandboxLinux.cpp)
elseif (APPLE)
    list(APPEND SOURCES SandboxMacOS.cpp)
elseif (WIN32)
    list(APPEND SOURCES SandboxWindows.cpp ../WindowsConfinement.cpp)
else()
    list(APPEND SOURCES SandboxUnimplemented.cpp)
endif()

set(GENERATED_SOURCES
    RequestClientEndpoint.h
    RequestServerControlClientEndpoint.h
    RequestServerControlEndpoint.h
    RequestServerEndpoint.h
)

add_library(requestserverservice STATIC ${SOURCES} ${GENERATED_SOURCES})
ladybird_generated_sources(requestserverservice)

add_executable(RequestServer main.cpp)

target_include_directories(requestserverservice PRIVATE ${CMAKE_CURRENT_BINARY_DIR}/../..)
target_include_directories(requestserverservice PRIVATE ${LADYBIRD_SOURCE_DIR}/Services/)

target_link_libraries(RequestServer PRIVATE requestserverservice LibFileSystem)
target_link_libraries(requestserverservice PUBLIC LibCore LibDNS LibHTTP LibIPC LibMain LibRequests LibSandbox LibTLS LibWebSocket LibURL LibTextCodec CURL::libcurl)
target_link_libraries(requestserverservice PRIVATE LibCRLite OpenSSL::Crypto OpenSSL::SSL)

if (WIN32)
    ladybird_windows_bin(RequestServer CONSOLE)
    target_include_directories(requestserverservice PRIVATE ${LADYBIRD_SOURCE_DIR})
    target_link_libraries(requestserverservice PRIVATE advapi32)
endif()

if (${CMAKE_SYSTEM_NAME} MATCHES "SunOS")
    # Solaris has socket and networking related functions in two extra libraries
    target_link_libraries(requestserverservice PUBLIC nsl socket)
endif()
if (HAIKU)
    # Haiku has networking related functions in the network library
    target_link_libraries(RequestServer PRIVATE network)
endif()

ladybird_sign_helper_process(RequestServer)
