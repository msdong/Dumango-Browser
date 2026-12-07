# Starts a small probe confined exactly as the browser confines its renderers and its network service, and checks from
# outside which operations the confined probe could still perform.
add_executable(WindowsSandboxProbe
    WindowsSandboxProbe.cpp
    ${LADYBIRD_SOURCE_DIR}/Services/RendererSandboxWindows.cpp
    ${LADYBIRD_SOURCE_DIR}/Services/RequestServer/SandboxWindows.cpp
    ${LADYBIRD_SOURCE_DIR}/Services/WindowsConfinement.cpp
)
target_include_directories(WindowsSandboxProbe PRIVATE ${LADYBIRD_SOURCE_DIR} ${LADYBIRD_SOURCE_DIR}/Services)
target_link_libraries(WindowsSandboxProbe PRIVATE AK LibCore advapi32 user32 ws2_32)
ladybird_windows_bin(WindowsSandboxProbe CONSOLE)

ladybird_test(TestWindowsSandbox.cpp WindowsSandbox LIBS LibCore LibFileSystem)
target_link_libraries(TestWindowsSandbox PRIVATE ws2_32)
add_dependencies(TestWindowsSandbox WindowsSandboxProbe)
target_compile_definitions(TestWindowsSandbox PRIVATE WINDOWS_SANDBOX_PROBE_PATH="$<TARGET_FILE:WindowsSandboxProbe>")
