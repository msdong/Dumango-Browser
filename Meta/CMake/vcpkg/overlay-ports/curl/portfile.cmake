# FIXME: Send wake-all-pending-transfers.patch upstream. RequestServer needs it to use CURLOPT_PIPEWAIT, and goes without
#        when it is missing.
# FIXME: Drop poll-idle-connection-input.patch once curl is updated past 8.23.0: It backports curl/curl@ef6b17cf12d4, which
#        keeps an HTTP/1.1 connection with stray input pending from being reused.
# FIXME: Send http2-ping-quiet-connection.patch upstream. A request on an HTTP/2 connection that died silently would
#        otherwise wait for the TCP timeout, as a search on a long open page does.
# FIXME: Send http2-await-stream-limit.patch upstream. A burst of requests on a new HTTP/2 connection would otherwise
#        exceed the limit of a server that allows few streams, which then ends the connection.
# NB: This is vcpkg's own curl port with four more patches. To update curl, update the version in vcpkg.json here.
set(ladybird_curl_patches "${CMAKE_CURRENT_LIST_DIR}/wake-all-pending-transfers.patch" "${CMAKE_CURRENT_LIST_DIR}/poll-idle-connection-input.patch" "${CMAKE_CURRENT_LIST_DIR}/http2-ping-quiet-connection.patch" "${CMAKE_CURRENT_LIST_DIR}/http2-await-stream-limit.patch")
set(CURRENT_PORT_DIR "${VCPKG_ROOT_DIR}/ports/curl")

macro(vcpkg_from_github)
    _vcpkg_from_github(${ARGN} ${ladybird_curl_patches})
endmacro()

include("${CURRENT_PORT_DIR}/portfile.cmake")
