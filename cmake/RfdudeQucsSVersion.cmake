# Determines the Qucs-S version written in the clipboard export and stores it in
# RFDUDE_QUCS_S_VERSION_RESOLVED.
#
# Qucs-S only pastes clipboard text whose header version equals its own version.
#
# Determine the Qucs-S version using a 3-tier fallback (same as the Qucs-S SP viewer):
#   1. Parent directory VERSION file  -> built as part of the Qucs-S source tree
#   2. Download from GitHub (current) -> standalone build with Internet access
#   3. Hardcoded fallback             -> standalone build, no Internet access
set(_rfdude_qucs_fallback "26.2.0")
set(_rfdude_qucs_version "")

if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/../VERSION")
    # Tier 1: the application is part of the Qucs-S tree.
    file(STRINGS "${CMAKE_CURRENT_SOURCE_DIR}/../VERSION" _rfdude_qucs_version)
    string(STRIP "${_rfdude_qucs_version}" _rfdude_qucs_version)
    message(STATUS "Qucs-S version from parent VERSION file: ${_rfdude_qucs_version}")
else()
    # Tier 2: standalone build: fetch the VERSION file of the current branch from GitHub.
    set(_rfdude_qucs_url "https://raw.githubusercontent.com/ra3xdh/qucs_s/current/VERSION")
    set(_rfdude_qucs_file "${CMAKE_BINARY_DIR}/qucs_s_upstream_version.txt")
    file(DOWNLOAD "${_rfdude_qucs_url}" "${_rfdude_qucs_file}"
        TIMEOUT 5
        STATUS _rfdude_qucs_status
        TLS_VERIFY ON
    )
    list(GET _rfdude_qucs_status 0 _rfdude_qucs_code)
    if(_rfdude_qucs_code EQUAL 0)
        file(STRINGS "${_rfdude_qucs_file}" _rfdude_qucs_version)
        string(STRIP "${_rfdude_qucs_version}" _rfdude_qucs_version)
        message(STATUS "Qucs-S version fetched from GitHub: ${_rfdude_qucs_version}")
    endif()
endif()

# Tier 3: nothing usable (no Internet, or the file did not hold a plain version number, which
# matters because the value ends up in a compile definition): use the hardcoded fallback.
if(NOT _rfdude_qucs_version MATCHES "^[0-9]+(\\.[0-9]+)+$")
    set(_rfdude_qucs_version "${_rfdude_qucs_fallback}")
    message(WARNING "Could not determine the Qucs-S version, using fallback: ${_rfdude_qucs_version}")
endif()

set(RFDUDE_QUCS_S_VERSION_RESOLVED "${_rfdude_qucs_version}")
message(STATUS "Qucs-S version for the clipboard export: ${RFDUDE_QUCS_S_VERSION_RESOLVED}")
