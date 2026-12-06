add_test(NAME relinked_gpu_viewport COMMAND "${CMAKE_COMMAND}"
    "-DRELINKER=$<TARGET_FILE:anyps1>"
    "-DFIXTURE=${FIXTURE_OUTPUT_DIR}/graphics/direct-and-dma-frame.ps-exe"
    "-DRAW_TRACK=${FIXTURE_OUTPUT_DIR}/disc/raw-data-track.bin"
    -DCHECKSUM=deed6e8f -DEND_PC=8001009c
    -P "${CMAKE_CURRENT_SOURCE_DIR}/check_gpu_viewport.cmake")
add_test(NAME relinked_cd_status_viewport COMMAND "${CMAKE_COMMAND}"
    "-DRELINKER=$<TARGET_FILE:anyps1>"
    "-DFIXTURE=${FIXTURE_OUTPUT_DIR}/graphics/cd-status-before-frame.ps-exe"
    "-DRAW_TRACK=${FIXTURE_OUTPUT_DIR}/disc/raw-data-track.bin"
    -DCHECKSUM=f47b2657 -DEND_PC=80010098
    -P "${CMAKE_CURRENT_SOURCE_DIR}/check_gpu_viewport.cmake")
add_test(NAME relinked_spu_dma_audio COMMAND "${CMAKE_COMMAND}"
    "-DRELINKER=$<TARGET_FILE:anyps1>"
    "-DFIXTURE=${FIXTURE_OUTPUT_DIR}/mips/native-spu-dma4-frame.ps-exe"
    "-DRAW_TRACK=${FIXTURE_OUTPUT_DIR}/disc/raw-data-track.bin"
    -P "${CMAKE_CURRENT_SOURCE_DIR}/check_spu_dma_viewport.cmake")
add_test(NAME native_playable_milestone COMMAND "${CMAKE_COMMAND}"
    "-DRELINKER=$<TARGET_FILE:anyps1>"
    "-DGRAPHICS_FIXTURE=${FIXTURE_OUTPUT_DIR}/graphics/direct-and-dma-frame.ps-exe"
    "-DAUDIO_FIXTURE=${FIXTURE_OUTPUT_DIR}/mips/native-spu-dma4-frame.ps-exe"
    "-DRAW_TRACK=${FIXTURE_OUTPUT_DIR}/disc/raw-data-track.bin"
    -DGRAPHICS_CHECKSUM=deed6e8f
    -P "${CMAKE_CURRENT_SOURCE_DIR}/check_playable_milestone.cmake")
set_tests_properties(native_playable_milestone PROPERTIES ENVIRONMENT
    "ANYPS1_TEST_HEADLESS=1;ANYPS1_TEST_HEADLESS_FRAMES=8;SDL_VIDEO_DRIVER=dummy;SDL_AUDIO_DRIVER=dummy;LD_LIBRARY_PATH=$<TARGET_FILE_DIR:SDL3::SDL3>:$ENV{LD_LIBRARY_PATH}")
add_test(NAME relinked_real_guest_gpu_frame COMMAND "${CMAKE_COMMAND}"
    "-DRELINKER=$<TARGET_FILE:anyps1>"
    "-DFIXTURE=${FIXTURE_OUTPUT_DIR}/graphics/real-guest-frame.ps-exe"
    "-DRAW_TRACK=${FIXTURE_OUTPUT_DIR}/disc/raw-data-track.bin"
    -DVIEWPORT_CHECKSUM=89f18073
    -DVRAM_CHECKSUM=541044ad
    -P "${CMAKE_CURRENT_SOURCE_DIR}/check_real_guest_gpu_frame.cmake")
set_tests_properties(relinked_real_guest_gpu_frame PROPERTIES ENVIRONMENT
    "ANYPS1_TEST_HEADLESS=1;SDL_VIDEO_DRIVER=dummy;SDL_AUDIO_DRIVER=dummy")
set_tests_properties(relinked_spu_dma_audio PROPERTIES ENVIRONMENT
    "ANYPS1_TEST_HEADLESS=1;ANYPS1_TEST_HEADLESS_FRAMES=8;SDL_VIDEO_DRIVER=dummy;SDL_AUDIO_DRIVER=dummy")
set_tests_properties(relinked_gpu_viewport relinked_cd_status_viewport PROPERTIES ENVIRONMENT
    "ANYPS1_TEST_HEADLESS=1;SDL_VIDEO_DRIVER=dummy;SDL_AUDIO_DRIVER=dummy")
add_test(NAME relinked_irq_hook_viewport COMMAND "${CMAKE_COMMAND}"
    "-DRELINKER=$<TARGET_FILE:anyps1>"
    "-DFIXTURE=${FIXTURE_OUTPUT_DIR}/graphics/interrupt-hook-frame.ps-exe"
    "-DRAW_TRACK=${FIXTURE_OUTPUT_DIR}/disc/raw-data-track.bin"
    -DCHECKSUM=f47b2657 -DEND_PC=80010100 -DIRQ_ENTRIES=00000002
    -P "${CMAKE_CURRENT_SOURCE_DIR}/check_gpu_viewport.cmake")
set_tests_properties(relinked_irq_hook_viewport PROPERTIES ENVIRONMENT
    "ANYPS1_TEST_HEADLESS=1;SDL_VIDEODRIVER=dummy;SDL_AUDIODRIVER=dummy;SDL_VIDEO_DRIVER=dummy;SDL_AUDIO_DRIVER=dummy")
if(WIN32)
    add_test(NAME relinked_memory_copy_viewport COMMAND "${CMAKE_COMMAND}"
        "-DRELINKER=$<TARGET_FILE:anyps1>"
        "-DFIXTURE=${FIXTURE_OUTPUT_DIR}/graphics/memory-copy-frame.ps-exe"
        "-DRAW_TRACK=${FIXTURE_OUTPUT_DIR}/disc/raw-data-track.bin"
        -DCHECKSUM=ba1176bb -DEND_PC=800101b8
        -P "${CMAKE_CURRENT_SOURCE_DIR}/check_gpu_viewport.cmake")
    set_tests_properties(relinked_memory_copy_viewport PROPERTIES ENVIRONMENT
        "ANYPS1_TEST_HEADLESS=1;SDL_VIDEO_DRIVER=dummy;SDL_AUDIO_DRIVER=dummy")
    add_test(NAME relinked_cd_sector_viewport COMMAND "${CMAKE_COMMAND}"
        "-DRELINKER=$<TARGET_FILE:anyps1>"
        "-DFIXTURE=${FIXTURE_OUTPUT_DIR}/graphics/read-sector-frame.ps-exe"
        "-DRAW_TRACK=${FIXTURE_OUTPUT_DIR}/disc/raw-data-track.bin"
        -DCHECKSUM=f47b2657 -DEND_PC=80010100 -DEXPECT_CHANGED=1
        -P "${CMAKE_CURRENT_SOURCE_DIR}/check_gpu_viewport.cmake")
    set_tests_properties(relinked_cd_sector_viewport PROPERTIES ENVIRONMENT
        "ANYPS1_TEST_HEADLESS=1;SDL_VIDEO_DRIVER=dummy;SDL_AUDIO_DRIVER=dummy")
endif()

