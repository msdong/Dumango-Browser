include(${CMAKE_CURRENT_LIST_DIR}/utils.cmake)

set(HSTS_PRELOAD_PATH "${LADYBIRD_CACHE_DIR}/HSTSPreload" CACHE PATH "Download location for HSTS preload files")
set(HSTS_PRELOAD_DATA_URL "https://raw.githubusercontent.com/chromium/chromium/main/net/http/transport_security_state_static.json")
set(HSTS_PRELOAD_DATA_PATH "${HSTS_PRELOAD_PATH}/transport_security_state_static.json")
set(HSTS_PRELOAD_DATA_HEADER HSTSPreloadData.h)
set(HSTS_PRELOAD_DATA_IMPLEMENTATION HSTSPreloadData.cpp)
# Sites join the preload list every week, so a cached copy older than two weeks is fetched again whenever CMake runs.
# Should that fail, the build goes on with the copy it has.
set(HSTS_PRELOAD_MAXIMUM_AGE_DAYS 14)
if (ENABLE_NETWORK_DOWNLOADS AND EXISTS "${HSTS_PRELOAD_DATA_PATH}")
    file(TIMESTAMP "${HSTS_PRELOAD_DATA_PATH}" hsts_preload_downloaded_at "%s" UTC)
    string(TIMESTAMP hsts_preload_now "%s" UTC)
    math(EXPR hsts_preload_age_days "(${hsts_preload_now} - ${hsts_preload_downloaded_at}) / 86400")
    if (hsts_preload_age_days GREATER_EQUAL HSTS_PRELOAD_MAXIMUM_AGE_DAYS)
        message(STATUS "Refreshing the HSTS preload list, which is ${hsts_preload_age_days} days old")
        set(hsts_preload_fresh_path "${HSTS_PRELOAD_DATA_PATH}.fresh")
        file(DOWNLOAD "${HSTS_PRELOAD_DATA_URL}" "${hsts_preload_fresh_path}" INACTIVITY_TIMEOUT 10 STATUS hsts_preload_status)
        list(GET hsts_preload_status 0 hsts_preload_status_code)
        file(SIZE "${hsts_preload_fresh_path}" hsts_preload_fresh_size)
        # NB: A cut-off or empty answer must not replace a complete list; the real one is about 10 MiB.
        if (hsts_preload_status_code EQUAL 0 AND hsts_preload_fresh_size GREATER 1000000)
            file(RENAME "${hsts_preload_fresh_path}" "${HSTS_PRELOAD_DATA_PATH}")
        else()
            file(REMOVE "${hsts_preload_fresh_path}")
            message(WARNING "Could not refresh the HSTS preload list, keeping the copy from ${hsts_preload_age_days} days ago")
        endif()
    endif()
endif()
if (ENABLE_NETWORK_DOWNLOADS)
    download_file("${HSTS_PRELOAD_DATA_URL}" "${HSTS_PRELOAD_DATA_PATH}")
else()
    message(STATUS "Skipping download of ${HSTS_PRELOAD_DATA_URL}, expecting it to be in ${HSTS_PRELOAD_DATA_PATH}")
endif()
invoke_py_generator(
    "HSTSPreloadData"
    "generate_hsts_preload_data.py"
    "${HSTS_PRELOAD_PATH}/"
    "${HSTS_PRELOAD_DATA_HEADER}"
    "${HSTS_PRELOAD_DATA_IMPLEMENTATION}"
    arguments -p "${HSTS_PRELOAD_DATA_PATH}"
    dependencies "${HSTS_PRELOAD_DATA_PATH}"
)
set(HSTS_PRELOAD_SOURCES
    ${HSTS_PRELOAD_DATA_HEADER}
    ${HSTS_PRELOAD_DATA_IMPLEMENTATION}
)
