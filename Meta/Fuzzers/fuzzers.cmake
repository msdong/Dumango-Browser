set(FUZZER_TARGETS
    Base64Roundtrip
    BMPLoader
    CookieParser
    GIFLoader
    ICOLoader
    Js
    JsJit
    JsonParser
    MatroskaReader
    PNGLoader
    RegexECMA262
    TextDecoder
    URL
    WasmParser
    WOFF
    XML
)

if (TARGET LibWeb)
    list(APPEND FUZZER_TARGETS CSSParser HTMLParser)
endif()

# What the browser process takes from renderers and from the profile's files.
if (TARGET LibWebView)
    list(APPEND FUZZER_TARGETS HostRules ProfileStores RequestServerMessages WebContentClientMessages WebUIClientMessages WebWorkerClientMessages)
endif()

set(FUZZER_DEPENDENCIES_BMPLoader LibGfx LibImageDecoders)
set(FUZZER_DEPENDENCIES_CookieParser LibHTTP LibURL)
set(FUZZER_DEPENDENCIES_CSSParser LibWeb)
set(FUZZER_DEPENDENCIES_HTMLParser LibWeb)
set(FUZZER_DEPENDENCIES_HostRules LibURL LibWebView)
set(FUZZER_DEPENDENCIES_ProfileStores LibCore LibWebView)
set(FUZZER_DEPENDENCIES_WebContentClientMessages LibIPC LibWebCommon)
set(FUZZER_DEPENDENCIES_RequestServerMessages LibIPC LibRequests LibWebCommon)
set(FUZZER_DEPENDENCIES_WebUIClientMessages LibIPC LibWebCommon)
set(FUZZER_DEPENDENCIES_WebWorkerClientMessages LibIPC LibWebCommon)
set(FUZZER_DEPENDENCIES_GIFLoader LibGfx LibImageDecoders)
set(FUZZER_DEPENDENCIES_ICOLoader LibGfx LibImageDecoders)
set(FUZZER_DEPENDENCIES_Js LibJSStandalone LibGC)
set(FUZZER_DEPENDENCIES_JsJit LibJSStandalone LibGC)
set(FUZZER_DEPENDENCIES_MatroskaReader LibMedia)
set(FUZZER_DEPENDENCIES_PNGLoader LibGfx LibImageDecoders)
set(FUZZER_DEPENDENCIES_RegexECMA262 LibRegex)
set(FUZZER_DEPENDENCIES_TextDecoder LibTextCodec)
set(FUZZER_DEPENDENCIES_URL LibURL)
set(FUZZER_DEPENDENCIES_WasmParser LibWasm)
set(FUZZER_DEPENDENCIES_WOFF LibGfx)
set(FUZZER_DEPENDENCIES_XML LibXML)
