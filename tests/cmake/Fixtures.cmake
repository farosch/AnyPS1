set(FIXTURE_SOURCE_DIR ${CMAKE_SOURCE_DIR}/tests/fixtures/json)
set(FIXTURE_OUTPUT_DIR ${CMAKE_BINARY_DIR}/tests/fixtures)
set(FIXTURE_MANIFEST ${FIXTURE_OUTPUT_DIR}/fixture-manifest.json)

file(COPY ${CMAKE_SOURCE_DIR}/tests/fixtures/cue
    DESTINATION ${FIXTURE_OUTPUT_DIR})

file(GLOB FIXTURE_JSON_FILES CONFIGURE_DEPENDS
    ${FIXTURE_SOURCE_DIR}/*.json
    ${FIXTURE_SOURCE_DIR}/*/*.json
    ${FIXTURE_SOURCE_DIR}/*/*/*.json
)
add_custom_command(
    OUTPUT ${FIXTURE_MANIFEST}
    COMMAND "${PYTHON_EXECUTABLE}" ${CMAKE_SOURCE_DIR}/tests/fixture_loader.py
        --source ${FIXTURE_SOURCE_DIR}
        --output ${FIXTURE_OUTPUT_DIR}
    DEPENDS ${FIXTURE_JSON_FILES} ${CMAKE_SOURCE_DIR}/tests/fixture_loader.py
    VERBATIM
)
add_custom_target(generate_test_fixtures DEPENDS ${FIXTURE_MANIFEST})
