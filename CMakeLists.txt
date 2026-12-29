cmake_minimum_required(VERSION 3.22)

# Must be set before project(). 10.13 covers every 2015 Mac; see Documentation/COMPATIBILITY.md.
set(CMAKE_OSX_DEPLOYMENT_TARGET "10.13" CACHE STRING "Oldest supported macOS")

project(StudioForgePro VERSION 0.1.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE Release)
endif()
if(MSVC)
    set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")   # no VC++ redistributable needed
    add_compile_options(/wd4324)    # "structure was padded": intended, for cache-line alignment
endif()

option(SF_ENABLE_ASIO "Build ASIO support on Windows (see LICENSES.md)" ON)
option(SF_WARNINGS_AS_ERRORS "Fail the build on compiler warnings in our code" OFF)
set(SF_SANITIZER "" CACHE STRING "Optional sanitizer: address or thread")

if(SF_SANITIZER)
    add_compile_options(-fsanitize=${SF_SANITIZER} -fno-omit-frame-pointer)
    add_link_options(-fsanitize=${SF_SANITIZER})
endif()

include(FetchContent)
# To build offline, pass -DFETCHCONTENT_SOURCE_DIR_JUCE=/path/to/JUCE
FetchContent_Declare(JUCE
    GIT_REPOSITORY https://github.com/juce-framework/JUCE.git
    GIT_TAG ae9ad0d7bc5f7a96d11c69b23c1560132aadb99a)   # 9.0.7
FetchContent_MakeAvailable(JUCE)

set(SF_DEFINITIONS
    JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0 JUCE_REPORT_APP_USAGE=0 JUCE_STRICT_REFCOUNTEDPOINTER=1
    JUCE_WASAPI=1 JUCE_DIRECTSOUND=0 JUCE_JACK=0
    JUCE_ASIO=$<AND:$<BOOL:${WIN32}>,$<BOOL:${SF_ENABLE_ASIO}>>)

set(SF_CORE_SOURCES
    Source/AudioEngine/AudioEngine.cpp
    Source/AudioEngine/DeviceController.cpp
    Source/AudioEngine/OfflineRenderer.cpp
    Source/AudioEngine/PlaybackStream.cpp
    Source/AudioRecording/RecordingTake.cpp
    Source/ProjectManager/Session.cpp
    Source/ProjectManager/SessionController.cpp)

# --- Application -------------------------------------------------------------
juce_add_gui_app(StudioForgePro
    PRODUCT_NAME "StudioForge Pro"
    COMPANY_NAME "StudioForge"
    BUNDLE_ID com.studioforge.studioforgepro
    DOCUMENT_EXTENSIONS sforge
    ICON_BIG "${CMAKE_CURRENT_SOURCE_DIR}/Resources/Icon/icon-big.png"
    ICON_SMALL "${CMAKE_CURRENT_SOURCE_DIR}/Resources/Icon/icon-small.png"
    MICROPHONE_PERMISSION_ENABLED TRUE
    MICROPHONE_PERMISSION_TEXT "StudioForge Pro records audio from your interface and microphones."
    HARDENED_RUNTIME_ENABLED TRUE
    HARDENED_RUNTIME_OPTIONS com.apple.security.device.audio-input)

target_sources(StudioForgePro PRIVATE ${SF_CORE_SOURCES}
    Source/Themes/StudioLookAndFeel.cpp
    Source/UI/Main.cpp
    Source/UI/MainComponent.cpp
    Source/UI/Timeline.cpp
    Source/UI/TrackControls.cpp)
target_compile_definitions(StudioForgePro PRIVATE ${SF_DEFINITIONS}
    JUCE_APPLICATION_VERSION_STRING="$<TARGET_PROPERTY:StudioForgePro,JUCE_VERSION>")
target_link_libraries(StudioForgePro
    PRIVATE juce::juce_audio_utils
    PUBLIC juce::juce_recommended_config_flags juce::juce_recommended_warning_flags)

# --- Tests -------------------------------------------------------------------
enable_testing()
juce_add_console_app(StudioForgeTests PRODUCT_NAME "StudioForgeTests")
target_sources(StudioForgeTests PRIVATE ${SF_CORE_SOURCES} Tests/Milestone1Tests.cpp)
target_compile_definitions(StudioForgeTests PRIVATE ${SF_DEFINITIONS})
target_link_libraries(StudioForgeTests
    PRIVATE juce::juce_audio_utils
    PUBLIC juce::juce_recommended_config_flags juce::juce_recommended_warning_flags)

if(UNIX AND NOT APPLE AND NOT SF_SANITIZER)
    # Lets the tests catch malloc as well as operator new on the audio thread.
    target_compile_definitions(StudioForgeTests PRIVATE SF_WRAP_MALLOC=1)
    target_link_options(StudioForgeTests PRIVATE -Wl,--wrap=malloc,--wrap=calloc,--wrap=realloc,--wrap=free)
endif()

add_test(NAME Milestone1 COMMAND StudioForgeTests)

if(SF_WARNINGS_AS_ERRORS)
    set_source_files_properties(${SF_CORE_SOURCES} Source/UI/MainComponent.cpp Source/UI/Timeline.cpp Source/UI/TrackControls.cpp
        Source/Themes/StudioLookAndFeel.cpp PROPERTIES COMPILE_OPTIONS "$<IF:$<CXX_COMPILER_ID:MSVC>,/WX,-Werror>")
endif()
