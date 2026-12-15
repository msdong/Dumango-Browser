set(SOURCES
    FilterSet.cpp
    Manifest.cpp
)

ladybird_lib(LibCRLite crlite EXPLICIT_SYMBOL_EXPORT)
target_link_libraries(LibCRLite PRIVATE LibCore OpenSSL::Crypto)

import_rust_crate(MANIFEST_PATH Rust/Cargo.toml CRATE_NAME libcrlite_rust FEATURES allocator FFI_HEADER RustFFI.h)
target_link_libraries(LibCRLite PRIVATE libcrlite_rust)

get_target_property(_libcrlite_rust_lib libcrlite_rust IMPORTED_LOCATION)
set_property(SOURCE FilterSet.cpp APPEND PROPERTY OBJECT_DEPENDS ${_libcrlite_rust_lib})
