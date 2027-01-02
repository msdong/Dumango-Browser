# FIXME: Send wake-all-pending-transfers.patch upstream. RequestServer needs it to use CURLOPT_PIPEWAIT, and goes without
#        when it is missing.
# FIXME: Send http2-ping-quiet-connection.patch upstream. A request on an HTTP/2 connection that died silently would
#        otherwise wait for the TCP timeout, as a search on a long open page does.
# FIXME: Send http2-await-stream-limit.patch upstream. A burst of requests on a new HTTP/2 connection would otherwise
#        exceed the limit of a server that allows few streams, which then ends the connection.
# FIXME: Drop ladybird_curl_sha512 once the vcpkg baseline has curl 8.24.0 or newer.
# NB: This is vcpkg's own curl port with three more patches, and with the source of a newer version than the one that our
#     vcpkg baseline knows. To update curl, update the version in vcpkg.json here and the hash below.
set(ladybird_curl_patches "${CMAKE_CURRENT_LIST_DIR}/wake-all-pending-transfers.patch" "${CMAKE_CURRENT_LIST_DIR}/http2-ping-quiet-connection.patch" "${CMAKE_CURRENT_LIST_DIR}/http2-await-stream-limit.patch")
set(ladybird_curl_sha512 9a045048a71a88dadb655553b283e7a8747588d662be9f3dc712da608768ccb00356cd755cc76afcd5d7782e805962e18399440544f8df486069ab42e400f882)
set(CURRENT_PORT_DIR "${VCPKG_ROOT_DIR}/ports/curl")

macro(vcpkg_from_github)
    set(ladybird_curl_arguments ${ARGN})
    list(FIND ladybird_curl_arguments SHA512 ladybird_curl_sha512_index)
    math(EXPR ladybird_curl_sha512_index "${ladybird_curl_sha512_index} + 1")
    list(REMOVE_AT ladybird_curl_arguments ${ladybird_curl_sha512_index})
    list(INSERT ladybird_curl_arguments ${ladybird_curl_sha512_index} ${ladybird_curl_sha512})
    _vcpkg_from_github(${ladybird_curl_arguments} ${ladybird_curl_patches})
endmacro()

include("${CURRENT_PORT_DIR}/portfile.cmake")
