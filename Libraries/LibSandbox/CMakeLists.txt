set(SOURCES
    ConnectBroker.cpp
    Sandbox.cpp
)

if (LINUX)
    list(APPEND SOURCES
        FileBroker.cpp
        GpuDriverPaths.cpp
        Seccomp.cpp
    )
endif()

ladybird_lib(LibSandbox sandbox)

if (LINUX OR APPLE)
    target_link_libraries(LibSandbox PRIVATE LibCore)
endif()

# NB: Sandbox debugging traps and logs every refusal and swaps Landlock for the file broker. Like --disable-sandbox, it
#     exists only in builds that a developer asks for it in.
if (LADYBIRD_ALLOW_SANDBOX_DISABLE)
    target_compile_definitions(LibSandbox PRIVATE LADYBIRD_ALLOW_SANDBOX_DEBUGGING)
endif()
