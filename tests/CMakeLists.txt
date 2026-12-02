include(cmake/Fixtures.cmake)
include(cmake/HeadlessRuntime.cmake)
include(cmake/FormatAndRelinker.cmake)
include(cmake/Subsystems.cmake)
include(cmake/PeTargets.cmake)
include(cmake/NativeUnits.cmake)

get_property(anyps1_tests DIRECTORY PROPERTY TESTS)
foreach(anyps1_test IN LISTS anyps1_tests)
    if(anyps1_test MATCHES "^pe_")
        set_tests_properties(
            ${anyps1_test}
            PROPERTIES LABELS windows-target)
    endif()
endforeach()