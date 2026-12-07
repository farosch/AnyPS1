set(FIXTURE_SOURCE_DIR ${CMAKE_SOURCE_DIR}/tests/fixtures/json)
set(FIXTURE_OUTPUT_DIR ${CMAKE_BINARY_DIR}/tests/fixtures)
set(FIXTURE_MANIFEST ${FIXTURE_OUTPUT_DIR}/fixture-manifest.json)

file(GLOB FIXTURE_JSON_FILES CONFIGURE_DEPENDS
    ${FIXTURE_SOURCE_DIR}/*.json
    ${FIXTURE_SOURCE_DIR}/*/*.json
    ${FIXTURE_SOURCE_DIR}/*/*/*.json
)
set(FIXTURE_PRODUCTS)
foreach(fixture_json IN LISTS FIXTURE_JSON_FILES)
    file(RELATIVE_PATH fixture_relative
        ${FIXTURE_SOURCE_DIR} ${fixture_json})
    file(READ ${fixture_json} fixture_description)
    set(fixture_kind)
    if(fixture_description MATCHES "\"kind\"[ \t\r\n]*:[ \t\r\n]*\"([^\"]+)\"")
        set(fixture_kind "${CMAKE_MATCH_1}")
    endif()
    if(fixture_kind STREQUAL "target_parity")
        string(REGEX REPLACE "\\.json$" ".json" fixture_output
            "${fixture_relative}")
    elseif(fixture_kind STREQUAL "game_package")
        string(REGEX REPLACE "\\.json$" "" fixture_output
            "${fixture_relative}")
    elseif(fixture_kind STREQUAL "psx_exe" OR
           fixture_kind STREQUAL "raw")
        string(REGEX REPLACE "\\.json$" ".ps-exe" fixture_output
            "${fixture_relative}")
    else()
        string(REGEX REPLACE "\\.json$" ".bin" fixture_output
            "${fixture_relative}")
    endif()
    list(APPEND FIXTURE_PRODUCTS
        "${FIXTURE_OUTPUT_DIR}/${fixture_output}")
endforeach()
add_custom_command(
    OUTPUT ${FIXTURE_MANIFEST}
    BYPRODUCTS ${FIXTURE_PRODUCTS}
    COMMAND "${PYTHON_EXECUTABLE}" ${CMAKE_SOURCE_DIR}/tests/fixture_loader.py
        --source ${FIXTURE_SOURCE_DIR}
        --output ${FIXTURE_OUTPUT_DIR}
    DEPENDS ${FIXTURE_JSON_FILES} ${CMAKE_SOURCE_DIR}/tests/fixture_loader.py
    VERBATIM
)
add_custom_target(generate_test_fixtures DEPENDS ${FIXTURE_MANIFEST})
