add_cxx_compile_options(-Wvla)

set(SOURCES
    OpenSSL.cpp
    Authentication/HMAC.cpp
    Cipher/AESCBC.cpp
    Cipher/AESGCM.cpp
    KDF/Argon2.cpp
    KDF/PBKDF2.cpp
    Curves/EdwardsCurve.cpp
    Hash/Hash.cpp
    PK/EC.cpp
    PK/P256.cpp
    PK/RSA.cpp
    PK/SPKI.cpp
)

ladybird_lib(LibCrypto crypto)

target_link_libraries(LibCrypto PUBLIC OpenSSL::Crypto)
