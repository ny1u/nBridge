cmake_minimum_required(VERSION 3.22)

project(nBridge VERSION 1.0.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# The UI uses UTF-8 text (for example the middle dot separator). MSVC defaults
# to the system code page for narrow literals, which would turn those bytes into
# mojibake, so compile every target as UTF-8.
if (MSVC)
    add_compile_options(/utf-8)
endif()

if (NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
endif()

set(bridge_formats VST3)
if(APPLE)
    enable_language(OBJCXX)
    set(CMAKE_OBJCXX_STANDARD 20)
    list(APPEND bridge_formats AU)
    set(bridge_process Source/Mac/Process.cpp)
    set(bridge_platform Source/Mac/Capture.mm)
    set_source_files_properties(Source/Mac/Capture.mm PROPERTIES COMPILE_OPTIONS "-fobjc-arc")
elseif(WIN32)
    set(bridge_process Source/MediaTools/FfmpegProcess.cpp)
    set(bridge_platform
        Source/Audio/WasapiCaptureBase.cpp
        Source/Audio/WasapiLoopback.cpp
        Source/Audio/ProcessLoopback.cpp
        Source/Windows/AudioDeviceManager.cpp
        Source/Windows/ApplicationEnumerator.cpp
    )
else()
    message(FATAL_ERROR "nBridge requires Windows or macOS")
endif()

set(NBRIDGE_CORE_SOURCES
    Source/Audio/AudioBufferFIFO.cpp
    $<$<PLATFORM_ID:Windows>:Source/Audio/AudioFormatConverter.cpp>
    Source/Audio/AudioResampler.cpp
)

add_subdirectory(third_party/JUCE EXCLUDE_FROM_ALL)

# Embedded UI resources: logo + local fonts (nothing is loaded from the network).
# Fonts are picked up automatically: drop Google Sans Flex .ttf/.otf files into
# Resources/fonts (e.g. GoogleSansFlex-Regular.ttf, GoogleSansFlex-Medium.ttf,
# GoogleSansFlex-Bold.ttf, or the variable GoogleSansFlex.ttf) and re-run CMake.
file(GLOB NBRIDGE_FONT_FILES CONFIGURE_DEPENDS
     "${CMAKE_CURRENT_SOURCE_DIR}/Resources/fonts/*.ttf"
     "${CMAKE_CURRENT_SOURCE_DIR}/Resources/fonts/*.otf")
juce_add_binary_data(NBridgeAssets
    NAMESPACE NBridgeAssets
    HEADER_NAME NBridgeAssets.h
    SOURCES
        Resources/images/logo.png
        ${NBRIDGE_FONT_FILES})
if (NOT NBRIDGE_FONT_FILES)
    message(WARNING "Google Sans Flex not found in Resources/fonts - the UI will use a system fallback font.")
endif()

option(NBRIDGE_TESTS_ONLY "Build only the audio core tests (development bootstrap)" OFF)
option(NBRIDGE_COPY_PLUGIN_AFTER_BUILD
       "Copy VST3 to the system plugin folder after building (requires write access and no loaded plugin)" OFF)

if (NOT NBRIDGE_TESTS_ONLY)
juce_add_plugin(nBridge
    COMPANY_NAME "ny1u"
    BUNDLE_ID "com.nbridge.audiobridge"
    IS_SYNTH FALSE
    IS_MIDI_EFFECT FALSE
    NEEDS_MIDI_INPUT FALSE
    NEEDS_MIDI_OUTPUT FALSE
    EDITOR_WANTS_KEYBOARD_FOCUS TRUE
    COPY_PLUGIN_AFTER_BUILD ${NBRIDGE_COPY_PLUGIN_AFTER_BUILD}
    PLUGIN_MANUFACTURER_CODE Nbrg
    PLUGIN_CODE Nbr1
    PRODUCT_NAME "nBridge"
    FORMATS ${bridge_formats}
    # nBridge generates audio from WASAPI independently of the host input.
    # Fx|Generator tells VST3 hosts not to suspend processing as an inactive
    # input-driven effect during capture startup or silence.
    VST3_CATEGORIES Fx Generator
)

target_sources(nBridge PRIVATE
    Source/PluginProcessor.cpp
    Source/PluginEditor.cpp
    Source/UserSettings.cpp
    Source/Audio/AudioCaptureManager.cpp
    ${bridge_platform}
    Source/UI/MainView.cpp
    ${bridge_process}
    Source/MediaTools/Mp3Converter.cpp
    Source/MediaTools/LinkImporter.cpp
    Source/UI/MediaToolsView.cpp
    Source/UI/AudioMeter.cpp
    Source/UI/Theme.cpp
    Source/Utils/Logger.cpp
    ${NBRIDGE_CORE_SOURCES}
)

target_include_directories(nBridge PRIVATE Source)

target_compile_definitions(nBridge PRIVATE
    NOMINMAX
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0
    JUCE_VST3_CAN_REPLACE_VST2=0
    JUCE_REPORT_APP_USAGE=0
    JUCE_STRICT_REFCOUNTEDPOINTER=1
    NBRIDGE_VERSION="${PROJECT_VERSION}"
)

target_link_libraries(nBridge PRIVATE
    NBridgeAssets
    juce::juce_audio_processors
    juce::juce_gui_extra
    juce::juce_recommended_config_flags
    $<$<NOT:$<PLATFORM_ID:Darwin>>:juce::juce_recommended_lto_flags>
    juce::juce_recommended_warning_flags
)
if (APPLE)
    set_target_properties(nBridge PROPERTIES OBJCXX_VISIBILITY_PRESET hidden)
    target_link_libraries(nBridge PRIVATE "-framework ScreenCaptureKit" "-framework CoreMedia" "-framework AudioToolbox" "-framework AppKit")
else()
target_link_libraries(nBridge PRIVATE
    ole32
    oleaut32
    uuid
    winmm
    avrt
    mmdevapi
    version
    shlwapi
    shell32
    propsys
    user32
    gdi32
)

endif()

# Optional: ship FFmpeg inside the VST3 bundle (Resources/bin/ffmpeg.exe). FFmpeg is
# run as a separate process (never linked). Use an LGPL build that includes
# libmp3lame and keep its license text next to it - see README.
if (WIN32 AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/Resources/bin/ffmpeg.exe")
    add_custom_command(TARGET nBridge_VST3 POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
                "${CMAKE_CURRENT_SOURCE_DIR}/Resources/bin/ffmpeg.exe"
                "$<TARGET_FILE_DIR:nBridge_VST3>/../Resources/ffmpeg.exe"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
                "${CMAKE_CURRENT_SOURCE_DIR}/Resources/bin/FFmpeg-LICENSE.txt"
                "$<TARGET_FILE_DIR:nBridge_VST3>/../Resources/FFmpeg-LICENSE.txt"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
                "${CMAKE_CURRENT_SOURCE_DIR}/Resources/bin/GPLv3.txt"
                "$<TARGET_FILE_DIR:nBridge_VST3>/../Resources/GPLv3.txt"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
                "${CMAKE_CURRENT_SOURCE_DIR}/Resources/bin/yt-dlp.exe"
                "$<TARGET_FILE_DIR:nBridge_VST3>/../Resources/yt-dlp.exe"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
                "${CMAKE_CURRENT_SOURCE_DIR}/Resources/bin/yt-dlp-LICENSE.txt"
                "$<TARGET_FILE_DIR:nBridge_VST3>/../Resources/yt-dlp-LICENSE.txt"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
                "${CMAKE_CURRENT_SOURCE_DIR}/Resources/bin/spotdl.exe"
                "$<TARGET_FILE_DIR:nBridge_VST3>/../Resources/spotdl.exe"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
                "${CMAKE_CURRENT_SOURCE_DIR}/Resources/bin/spotdl-LICENSE.txt"
                "$<TARGET_FILE_DIR:nBridge_VST3>/../Resources/spotdl-LICENSE.txt"
        VERBATIM)
endif()

juce_generate_juce_header(nBridge)

set_target_properties(nBridge PROPERTIES
    OUTPUT_NAME "nBridge"
)

if(WIN32)
# Package the complete VST3 bundle without requiring access to Program Files.
# Example: cmake --install build --config Release --prefix dist
install(DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/nBridge_artefacts/$<CONFIG>/VST3/nBridge.vst3"
        DESTINATION "."
        COMPONENT nBridge)
install(FILES LICENSE COPYING.txt JUCE-LICENSE.txt VST3-SDK-LICENSE.txt THIRD_PARTY_NOTICES.md DEPENDENCY_NOTICES.txt
        DESTINATION "nBridge.vst3/Contents/Resources" COMPONENT nBridge)
install(FILES Resources/fonts/OFL.txt
        DESTINATION "nBridge.vst3/Contents/Resources"
        RENAME "OFL-GoogleSansFlex.txt"
        COMPONENT nBridge)
if (WIN32 AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/Resources/bin/ffmpeg.exe")
    install(FILES
                Resources/bin/ffmpeg.exe
                Resources/bin/FFmpeg-LICENSE.txt
                Resources/bin/GPLv3.txt
                Resources/bin/yt-dlp.exe
                Resources/bin/yt-dlp-LICENSE.txt
                Resources/bin/spotdl.exe
                Resources/bin/spotdl-LICENSE.txt
            DESTINATION "nBridge.vst3/Contents/Resources"
            COMPONENT nBridge)
endif()
endif()

endif()

# Small, dependency-free unit test executable for the realtime core.
juce_add_console_app(nBridgeTests PRODUCT_NAME "nBridgeTests")
target_sources(nBridgeTests PRIVATE
    Tests/AudioCoreTests.cpp
    ${NBRIDGE_CORE_SOURCES}
)
target_include_directories(nBridgeTests PRIVATE Source)
target_compile_definitions(nBridgeTests PRIVATE
    NOMINMAX
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0
    JUCE_STANDALONE_APPLICATION=1
)
target_link_libraries(nBridgeTests PRIVATE
    juce::juce_audio_basics
    juce::juce_core
    juce::juce_events
    juce::juce_recommended_config_flags
)

if(WIN32)
# Live WASAPI integration test: opens the default playback device through the
# real capture manager and verifies that audio reaches the FIFO.
juce_add_console_app(nBridgeCaptureTest PRODUCT_NAME "nBridgeCaptureTest")
target_sources(nBridgeCaptureTest PRIVATE
    Tests/CaptureIntegrationTest.cpp
    Source/Audio/AudioCaptureManager.cpp
    Source/Audio/WasapiCaptureBase.cpp
    Source/Audio/WasapiLoopback.cpp
    Source/Audio/ProcessLoopback.cpp
    Source/Windows/AudioDeviceManager.cpp
    Source/Windows/ApplicationEnumerator.cpp
    Source/Utils/Logger.cpp
    ${NBRIDGE_CORE_SOURCES}
)
target_include_directories(nBridgeCaptureTest PRIVATE Source)
target_compile_definitions(nBridgeCaptureTest PRIVATE
    NOMINMAX
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0
    JUCE_STANDALONE_APPLICATION=1
)
target_link_libraries(nBridgeCaptureTest PRIVATE
    juce::juce_audio_basics
    juce::juce_gui_basics
    juce::juce_core
    juce::juce_events
    juce::juce_data_structures
    juce::juce_graphics
    juce::juce_recommended_config_flags
    ole32
    oleaut32
    uuid
    winmm
    avrt
    mmdevapi
    version
    shlwapi
    shell32
    propsys
    user32
    gdi32
)

# Drives the real NBridgeAudioProcessor: start/stop capture, run processBlock,
# check settings persistence and construct the editor without a host.
juce_add_console_app(nBridgeProcessorTest PRODUCT_NAME "nBridgeProcessorTest")
target_sources(nBridgeProcessorTest PRIVATE
    Tests/ProcessorIntegrationTest.cpp
    Source/PluginProcessor.cpp
    Source/PluginEditor.cpp
    Source/UserSettings.cpp
    Source/Audio/AudioCaptureManager.cpp
    Source/Audio/WasapiCaptureBase.cpp
    Source/Audio/WasapiLoopback.cpp
    Source/Audio/ProcessLoopback.cpp
    Source/Windows/AudioDeviceManager.cpp
    Source/Windows/ApplicationEnumerator.cpp
    Source/UI/MainView.cpp
    ${bridge_process}
    Source/MediaTools/Mp3Converter.cpp
    Source/MediaTools/LinkImporter.cpp
    Source/UI/MediaToolsView.cpp
    Source/UI/AudioMeter.cpp
    Source/UI/Theme.cpp
    Source/Utils/Logger.cpp
    ${NBRIDGE_CORE_SOURCES}
)
target_include_directories(nBridgeProcessorTest PRIVATE Source)
target_compile_definitions(nBridgeProcessorTest PRIVATE
    NOMINMAX
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0
    JUCE_MODAL_LOOPS_PERMITTED=1
    JUCE_STANDALONE_APPLICATION=1
)
target_link_libraries(nBridgeProcessorTest PRIVATE
    NBridgeAssets
    juce::juce_audio_processors
    juce::juce_gui_extra
    juce::juce_recommended_config_flags
    ole32
    oleaut32
    uuid
    winmm
    avrt
    mmdevapi
    version
    shlwapi
    shell32
    propsys
    user32
    gdi32
)

# Loads the built VST3 through JUCE's VST3 host implementation, instantiates it,
# processes a block and constructs the editor.
endif()
juce_add_console_app(nBridgeVst3LoadTest PRODUCT_NAME "nBridgeVst3LoadTest")
target_sources(nBridgeVst3LoadTest PRIVATE
    Tests/Vst3LoadTest.cpp
)
target_compile_definitions(nBridgeVst3LoadTest PRIVATE
    NOMINMAX
    JUCE_PLUGINHOST_VST3=1
    JUCE_PLUGINHOST_VST=0
    JUCE_MODAL_LOOPS_PERMITTED=1
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0
    JUCE_STANDALONE_APPLICATION=1
)
target_link_libraries(nBridgeVst3LoadTest PRIVATE
    juce::juce_audio_processors
    juce::juce_gui_extra
    juce::juce_recommended_config_flags
)

# The editor snapshot test also exercises the Media Tools page, so it needs
# ffmpeg.exe next to its executable.
if (WIN32 AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/Resources/bin/ffmpeg.exe")
    add_custom_command(TARGET nBridgeProcessorTest POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
                "${CMAKE_CURRENT_SOURCE_DIR}/Resources/bin/ffmpeg.exe"
                "$<TARGET_FILE_DIR:nBridgeProcessorTest>/ffmpeg.exe"
        VERBATIM)
endif()

# Media Tools: link classification, MP4->MP3 conversion and cancel (needs ffmpeg.exe).
juce_add_console_app(nBridgeMediaTest PRODUCT_NAME "nBridgeMediaTest")
target_sources(nBridgeMediaTest PRIVATE
    Tests/MediaToolsTest.cpp
    ${bridge_process}
    Source/MediaTools/Mp3Converter.cpp
    Source/MediaTools/LinkImporter.cpp
)
target_include_directories(nBridgeMediaTest PRIVATE Source)
target_compile_definitions(nBridgeMediaTest PRIVATE
    NOMINMAX
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0
    JUCE_STANDALONE_APPLICATION=1
)
target_link_libraries(nBridgeMediaTest PRIVATE
    juce::juce_core
    juce::juce_events
    juce::juce_recommended_config_flags
)

# The media test looks for ffmpeg.exe, yt-dlp.exe and spotdl.exe next to its own executable.
if (WIN32 AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/Resources/bin/ffmpeg.exe")
    add_custom_command(TARGET nBridgeMediaTest POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
                "${CMAKE_CURRENT_SOURCE_DIR}/Resources/bin/ffmpeg.exe"
                "$<TARGET_FILE_DIR:nBridgeMediaTest>/ffmpeg.exe"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
                "${CMAKE_CURRENT_SOURCE_DIR}/Resources/bin/yt-dlp.exe"
                "$<TARGET_FILE_DIR:nBridgeMediaTest>/yt-dlp.exe"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
                "${CMAKE_CURRENT_SOURCE_DIR}/Resources/bin/spotdl.exe"
                "$<TARGET_FILE_DIR:nBridgeMediaTest>/spotdl.exe"
        VERBATIM)
endif()

if(APPLE)
    juce_add_console_app(nBridgeMacCaptureTest PRODUCT_NAME "nBridgeMacCaptureTest")
    target_sources(nBridgeMacCaptureTest PRIVATE Tests/MacCaptureTest.mm
        Source/Audio/AudioCaptureManager.cpp Source/Utils/Logger.cpp
        ${bridge_platform} ${NBRIDGE_CORE_SOURCES})
    target_include_directories(nBridgeMacCaptureTest PRIVATE Source)
    target_compile_definitions(nBridgeMacCaptureTest PRIVATE JUCE_MODAL_LOOPS_PERMITTED=1
        JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0 JUCE_STANDALONE_APPLICATION=1)
    target_link_libraries(nBridgeMacCaptureTest PRIVATE juce::juce_audio_basics
        juce::juce_gui_basics "-framework ScreenCaptureKit" "-framework CoreMedia"
        "-framework CoreGraphics" "-framework AudioToolbox" "-framework AppKit")
endif()
