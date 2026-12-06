
if(NOT EXISTS "${STEAMAPI_DIR}/sdk")
    # If unavailable: download from https://partner.steamgames.com/downloads/steamworks_sdk_165.zip
    # and extract into steamapi/sdk.
    set(STEAMWORKS_SDK "https://github.com/cokkeijigen/krkrz/releases/download/steamsdk165/steamworks_sdk_165.zip")

    get_filename_component(STEAMWORKS_SDK_CACHE_DIR "${CMAKE_CURRENT_BINARY_DIR}" DIRECTORY)
    set(STEAMWORKS_SDK_ZIP_FILE "${STEAMWORKS_SDK_CACHE_DIR}/steamworks_sdk_165.zip")
    set(STEAMWORKS_SDK_HASH_FILE "${STEAMWORKS_SDK_ZIP_FILE}.sha256")

    set(SDK_ZIP_VALID FALSE)
    if(EXISTS "${STEAMWORKS_SDK_ZIP_FILE}")
        if(EXISTS "${STEAMWORKS_SDK_HASH_FILE}")
            file(STRINGS "${STEAMWORKS_SDK_HASH_FILE}" SDK_CACHED_HASH_LINE LIMIT_COUNT 1)
            string(REGEX MATCH "^[0-9a-fA-F]+" SDK_CACHED_HASH "${SDK_CACHED_HASH_LINE}")
            string(TOLOWER "${SDK_CACHED_HASH}" SDK_CACHED_HASH)
            file(SHA256 "${STEAMWORKS_SDK_ZIP_FILE}" SDK_ACTUAL_HASH)
            if(SDK_CACHED_HASH AND SDK_CACHED_HASH STREQUAL SDK_ACTUAL_HASH)
                set(SDK_ZIP_VALID TRUE)
                message(STATUS "Steamworks SDK archive verified, reusing cached download.")
            else()
                message(STATUS "Steamworks SDK archive hash mismatch, discarding cache.")
                file(REMOVE "${STEAMWORKS_SDK_ZIP_FILE}" "${STEAMWORKS_SDK_HASH_FILE}")
            endif()
        else()
            message(STATUS "Steamworks SDK archive present without checksum, adopting it.")
            file(SHA256 "${STEAMWORKS_SDK_ZIP_FILE}" SDK_ACTUAL_HASH)
            file(WRITE "${STEAMWORKS_SDK_HASH_FILE}" "${SDK_ACTUAL_HASH}\n")
            set(SDK_ZIP_VALID TRUE)
        endif()
    elseif(EXISTS "${STEAMWORKS_SDK_HASH_FILE}")
        message(STATUS "Steamworks SDK checksum without archive, refetching both.")
        file(REMOVE "${STEAMWORKS_SDK_HASH_FILE}")
    endif()

    if(NOT SDK_ZIP_VALID)
        message(STATUS "Steamworks SDK not found. Downloading...")
        file(MAKE_DIRECTORY "${STEAMWORKS_SDK_CACHE_DIR}")
        file(DOWNLOAD
            ${STEAMWORKS_SDK}
            ${STEAMWORKS_SDK_ZIP_FILE}
            SHOW_PROGRESS
            STATUS DOWNLOAD_STATUS
            TLS_VERIFY OFF
        )
        list(GET DOWNLOAD_STATUS 0 STATUS_CODE)
        if(NOT STATUS_CODE EQUAL 0)
            list(GET DOWNLOAD_STATUS 1 ERROR_MESSAGE)
            file(REMOVE "${STEAMWORKS_SDK_ZIP_FILE}")
            message(FATAL_ERROR "Failed to download Steamworks SDK: ${ERROR_MESSAGE}")
        endif()
        file(SHA256 "${STEAMWORKS_SDK_ZIP_FILE}" SDK_ACTUAL_HASH)
        file(WRITE "${STEAMWORKS_SDK_HASH_FILE}" "${SDK_ACTUAL_HASH}\n")
    endif()

    message(STATUS "Extracting Steamworks SDK to ${STEAMAPI_DIR}...")
    file(ARCHIVE_EXTRACT INPUT "${STEAMWORKS_SDK_ZIP_FILE}" DESTINATION "${STEAMAPI_DIR}" )

    message(STATUS "Cleaning up cached archive...")
    file(REMOVE "${STEAMWORKS_SDK_ZIP_FILE}" "${STEAMWORKS_SDK_HASH_FILE}")

    message(STATUS "Steamworks SDK successfully installed.")
else()
    message(STATUS "Steamworks SDK already exists at ${STEAMAPI_DIR}")
endif()

if(EXISTS "${STEAMAPI_DIR}/sdk") 
    set(STEAM_SDK_DIR "${STEAMAPI_DIR}/sdk")
    add_library(steam_api SHARED IMPORTED)
    set_target_properties(steam_api PROPERTIES
        INTERFACE_INCLUDE_DIRECTORIES "${STEAM_SDK_DIR}/public/steam/"
    )

    if(CMAKE_SIZEOF_VOID_P EQUAL 8)
        set(STEAM_API_LIB "${STEAM_SDK_DIR}/redistributable_bin/win64/steam_api64.lib")
        set(STEAM_API_DLL "${STEAM_SDK_DIR}/redistributable_bin/win64/steam_api64.dll")

    else()
        set(STEAM_API_LIB "${STEAM_SDK_DIR}/redistributable_bin/steam_api.lib")
        set(STEAM_API_DLL "${STEAM_SDK_DIR}/redistributable_bin/steam_api.dll")
    endif()

    set_target_properties(steam_api PROPERTIES
        IMPORTED_IMPLIB   ${STEAM_API_LIB}
        IMPORTED_LOCATION ${STEAM_API_DLL}
    )

    macro(TARGET_COPY_STEAM_API_DLL TARGT_NAME TARGET_DIR)
        add_custom_command(TARGET ${TARGT_NAME} POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
            ${STEAM_API_DLL} ${TARGET_DIR}
        )
    endmacro()
endif()