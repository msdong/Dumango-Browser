# The helper that translates on this device with Bergamot. It is a project of its own, built with Bergamot's sources
# and nothing of the browser's, and the browser's build builds it as an external project (Meta/CMake/bergamot.cmake).
cmake_minimum_required(VERSION 3.16)
project(TranslationServer CXX)

include(FetchContent)
FetchContent_Declare(bergamot
    GIT_REPOSITORY https://github.com/browsermt/bergamot-translator.git
    GIT_TAG ${BERGAMOT_COMMIT}
    GIT_SUBMODULES_RECURSE ON
    PATCH_COMMAND ${CMAKE_COMMAND} -P "${CMAKE_CURRENT_SOURCE_DIR}/fix-bergamot-build.cmake"
    UPDATE_DISCONNECTED ON
)
FetchContent_MakeAvailable(bergamot)

add_executable(TranslationServer main.cpp)
target_link_libraries(TranslationServer PRIVATE bergamot-translator)
set_target_properties(TranslationServer PROPERTIES CXX_STANDARD 17)
install(TARGETS TranslationServer RUNTIME DESTINATION .)
