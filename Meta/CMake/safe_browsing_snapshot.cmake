# The lists of the protection from phishing as they are when the browser is built, so that a new profile is protected
# from its first page on, before the browser could download them. The browser replaces them with newer ones as soon as
# it may. A copy older than a day is fetched again whenever CMake runs; should that fail, the build goes on with the copy
# it has, or without lists, which the browser then downloads on its first start as before.

set(SAFE_BROWSING_SNAPSHOT_CACHE "${LADYBIRD_CACHE_DIR}/SafeBrowsing")
set(SAFE_BROWSING_SNAPSHOT_DIR "${CMAKE_BINARY_DIR}/safe-browsing-snapshot")
set(SAFE_BROWSING_SNAPSHOT_MAXIMUM_AGE_SECONDS 86400)

# identifier|URL|smallest plausible size in bytes; keep in step with SafeBrowsing::feeds(). Only lists whose licenses
# allow passing them on come with the browser: URLhaus (CC0) and Phishing.Database (MIT). The OpenPhish community feed
# is downloaded by each browser itself.
set(SAFE_BROWSING_SNAPSHOT_FEEDS
    "urlhaus|https://malware-filter.gitlab.io/malware-filter/urlhaus-filter-domains-online.txt|1000"
    "phishingdatabase|https://raw.githubusercontent.com/Phishing-Database/Phishing.Database/master/phishing-domains-ACTIVE.txt|1000000"
)

file(MAKE_DIRECTORY "${SAFE_BROWSING_SNAPSHOT_CACHE}")
file(MAKE_DIRECTORY "${SAFE_BROWSING_SNAPSHOT_DIR}")
string(TIMESTAMP safe_browsing_now "%s" UTC)

set(SAFE_BROWSING_SNAPSHOT_FILES "")
set(safe_browsing_oldest "")
set(safe_browsing_complete TRUE)
foreach(feed IN LISTS SAFE_BROWSING_SNAPSHOT_FEEDS)
    string(REPLACE "|" ";" feed_parts "${feed}")
    list(GET feed_parts 0 feed_identifier)
    list(GET feed_parts 1 feed_url)
    list(GET feed_parts 2 feed_minimum_size)
    set(feed_path "${SAFE_BROWSING_SNAPSHOT_CACHE}/${feed_identifier}.txt")

    set(feed_needs_download TRUE)
    if (EXISTS "${feed_path}")
        file(TIMESTAMP "${feed_path}" feed_downloaded_at "%s" UTC)
        math(EXPR feed_age "${safe_browsing_now} - ${feed_downloaded_at}")
        if (feed_age LESS SAFE_BROWSING_SNAPSHOT_MAXIMUM_AGE_SECONDS)
            set(feed_needs_download FALSE)
        endif()
    endif()

    if (feed_needs_download AND ENABLE_NETWORK_DOWNLOADS)
        message(STATUS "Downloading the phishing list ${feed_identifier} for the browser to start with")
        set(feed_fresh_path "${feed_path}.fresh")
        file(DOWNLOAD "${feed_url}" "${feed_fresh_path}" INACTIVITY_TIMEOUT 20 TIMEOUT 300 STATUS feed_status)
        list(GET feed_status 0 feed_status_code)
        set(feed_fresh_size 0)
        if (EXISTS "${feed_fresh_path}")
            file(SIZE "${feed_fresh_path}" feed_fresh_size)
        endif()
        # NB: A cut-off or empty answer must not replace a complete list.
        if (feed_status_code EQUAL 0 AND feed_fresh_size GREATER feed_minimum_size)
            file(RENAME "${feed_fresh_path}" "${feed_path}")
        else()
            file(REMOVE "${feed_fresh_path}")
            message(WARNING "Could not download the phishing list ${feed_identifier}; keeping the copy there is, if any")
        endif()
    endif()

    if (EXISTS "${feed_path}")
        file(TIMESTAMP "${feed_path}" feed_downloaded_at "%s" UTC)
        if (safe_browsing_oldest STREQUAL "" OR feed_downloaded_at LESS safe_browsing_oldest)
            set(safe_browsing_oldest "${feed_downloaded_at}")
        endif()
        configure_file("${feed_path}" "${SAFE_BROWSING_SNAPSHOT_DIR}/${feed_identifier}.txt" COPYONLY)
        list(APPEND SAFE_BROWSING_SNAPSHOT_FILES "${SAFE_BROWSING_SNAPSHOT_DIR}/${feed_identifier}.txt")
    else()
        set(safe_browsing_complete FALSE)
    endif()
endforeach()

if (SAFE_BROWSING_SNAPSHOT_FILES AND NOT safe_browsing_oldest STREQUAL "")
    # The browser takes the snapshot's lists for a profile whose own lists are older than this time.
    math(EXPR safe_browsing_created_at_ms "${safe_browsing_oldest} * 1000")
    file(WRITE "${SAFE_BROWSING_SNAPSHOT_DIR}/snapshot.json.new" "{\"createdAt\": ${safe_browsing_created_at_ms}}\n")
    configure_file("${SAFE_BROWSING_SNAPSHOT_DIR}/snapshot.json.new" "${SAFE_BROWSING_SNAPSHOT_DIR}/snapshot.json" COPYONLY)
    list(APPEND SAFE_BROWSING_SNAPSHOT_FILES "${SAFE_BROWSING_SNAPSHOT_DIR}/snapshot.json")
    if (NOT safe_browsing_complete)
        message(WARNING "The browser starts with only some of the phishing lists it could bring; it downloads the others on its first start")
    endif()
else()
    set(SAFE_BROWSING_SNAPSHOT_FILES "")
    message(WARNING "The browser starts without phishing lists and downloads them on its first start")
endif()
