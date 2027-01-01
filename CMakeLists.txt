cmake_minimum_required(VERSION 3.22)

# Must be set before project(). Every 2015 Mac can run 10.15; see Documentation/COMPATIBILITY.md. The NAM engine needs it.
set(CMAKE_OSX_DEPLOYMENT_TARGET "10.15" CACHE STRING "Oldest supported macOS")

project(StudioForgePro VERSION 0.12.0 LANGUAGES C CXX)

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
option(SF_AVX2 "Let captured amps use AVX2, about twice as fast. Intel only; needs a processor from 2013 or later" OFF)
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

# Time-stretching and pitch shifting: headers only.
FetchContent_Declare(STRETCH
    GIT_REPOSITORY https://github.com/Signalsmith-Audio/signalsmith-stretch.git
    GIT_TAG a670068d9aeb64913331d5cc29337b19a457a7df     # 1.4.0
    SOURCE_SUBDIR none)
FetchContent_Declare(STRETCH_LINEAR
    GIT_REPOSITORY https://github.com/Signalsmith-Audio/linear.git
    GIT_TAG de55e6a50ffcf6f8f43f649692d94691c7025151     # 0.6.4
    SOURCE_SUBDIR none)
FetchContent_MakeAvailable(STRETCH STRETCH_LINEAR)
add_library(sf_stretch INTERFACE)
target_include_directories(sf_stretch SYSTEM INTERFACE "${stretch_SOURCE_DIR}/include" "${stretch_linear_SOURCE_DIR}/include")

# Neural Amp Modeler's engine, for captured amps.
FetchContent_Declare(NAMCORE
    GIT_REPOSITORY https://github.com/sdatkinson/NeuralAmpModelerCore.git
    GIT_TAG 98e6836298529c130241c3a54fc990a2c841f3ec     # 0.7.0
    GIT_SUBMODULES ""                                    # what is needed is in the repository itself
    SOURCE_SUBDIR none)
FetchContent_Declare(EIGEN
    GIT_REPOSITORY https://gitlab.com/libeigen/eigen.git
    GIT_TAG bc3b39870ecb690a623a3f49149a358b95c5781d     # 5.0, the version NAM itself uses
    SOURCE_SUBDIR none)
FetchContent_MakeAvailable(NAMCORE EIGEN)
file(GLOB SF_NAM_SOURCES "${namcore_SOURCE_DIR}/NAM/*.cpp" "${namcore_SOURCE_DIR}/NAM/wavenet/*.cpp")
# An object library, because each kind of network registers itself and a static library would leave those out.
add_library(sf_nam OBJECT ${SF_NAM_SOURCES} Source/Guitar/NamModel.cpp Source/Guitar/nam/a2_model.cpp)
# Hidden symbols keep each app's and plugin's copy of the engine to itself. macOS otherwise shares its list of
# network types between a DAW and a plugin it loads, and the second to register is refused.
set_target_properties(sf_nam PROPERTIES POSITION_INDEPENDENT_CODE ON CXX_VISIBILITY_PRESET hidden VISIBILITY_INLINES_HIDDEN ON)
target_include_directories(sf_nam BEFORE PRIVATE Source/Guitar/nam)              # our json.hpp comes first
target_include_directories(sf_nam SYSTEM PRIVATE "${namcore_SOURCE_DIR}" "${namcore_SOURCE_DIR}/NAM" "${eigen_SOURCE_DIR}")
target_compile_definitions(sf_nam PRIVATE NAM_SAMPLE_FLOAT NAM_ENABLE_A2_FAST EIGEN_MPL2_ONLY EIGEN_NO_DEBUG NOMINMAX _USE_MATH_DEFINES)
if(MSVC)
    target_compile_options(sf_nam PRIVATE /w /bigobj $<$<NOT:$<CONFIG:Debug>>:/O2>)
else()
    target_compile_options(sf_nam PRIVATE -w -O3)        # far too slow to play through without, even in a debug build
    if(SF_AVX2)
        target_compile_options(sf_nam PRIVATE -mavx2 -mfma)
    endif()
endif()

# The MP3 encoder. Only its library is built, with our own short configuration in place of its configure script.
FetchContent_Declare(LAME
    GIT_REPOSITORY https://github.com/rbrito/lame.git
    GIT_TAG af984672a95bb0eedc9f3193604e269c97cca162     # 3.99.5
    SOURCE_SUBDIR none)
FetchContent_MakeAvailable(LAME)
file(GLOB SF_LAME_SOURCES "${lame_SOURCE_DIR}/libmp3lame/*.c")
list(FILTER SF_LAME_SOURCES EXCLUDE REGEX "mpglib_interface")     # decoding, which JUCE does instead
add_library(sf_lame STATIC ${SF_LAME_SOURCES})
target_include_directories(sf_lame PUBLIC "${lame_SOURCE_DIR}/include"
    PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/Source/Export/lame" "${lame_SOURCE_DIR}/libmp3lame" "${lame_SOURCE_DIR}/mpglib")
target_compile_definitions(sf_lame PRIVATE HAVE_CONFIG_H)
if(MSVC)
    target_compile_definitions(sf_lame PRIVATE _CRT_SECURE_NO_WARNINGS _CRT_NONSTDC_NO_DEPRECATE)
    target_compile_options(sf_lame PRIVATE /w)
else()
    target_compile_options(sf_lame PRIVATE -w)
endif()

set(SF_DEFINITIONS
    JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0 JUCE_REPORT_APP_USAGE=0 JUCE_STRICT_REFCOUNTEDPOINTER=1
    JUCE_PLUGINHOST_VST3=1 JUCE_PLUGINHOST_AU=$<BOOL:${APPLE}> JUCE_USE_MP3AUDIOFORMAT=1 JUCE_WASAPI=1 JUCE_DIRECTSOUND=0 JUCE_JACK=0
    JUCE_ASIO=$<AND:$<BOOL:${WIN32}>,$<BOOL:${SF_ENABLE_ASIO}>>)

set(SF_CORE_SOURCES
    Source/AudioEditing/AudioImport.cpp
    Source/AudioEditing/ClipEditing.cpp
    Source/AudioEditing/Comping.cpp
    Source/AudioEditing/Stretch.cpp
    Source/AudioEngine/AudioEngine.cpp
    Source/AudioEngine/DeviceController.cpp
    Source/AudioEngine/PlaybackStream.cpp
    Source/AudioEngine/WorkerPool.cpp
    Source/AudioRecording/RecordingTake.cpp
    Source/Instruments/BuiltInInstruments.cpp
    Source/MIDI/MidiEngine.cpp
    Source/Mastering/Loudness.cpp
    Source/Mastering/MasterMonitor.cpp
    Source/Mastering/MasteringEffects.cpp
    Source/Mastering/Reference.cpp
    Source/Export/AudioExport.cpp
    Source/Guitar/BassRig.cpp
    Source/Guitar/DualAmp.cpp
    Source/Guitar/GuitarAmp.cpp
    Source/Guitar/GuitarEffects.cpp
    Source/Guitar/PitchDetector.cpp
    Source/Guitar/Response.cpp
    Source/Mixer/BuiltInEffects.cpp
    Source/Mixer/Compressors.cpp
    Source/Mixer/EffectBase.cpp
    Source/Mixer/Equalisers.cpp
    Source/Mixer/LiveMix.cpp
    Source/Mixer/MixGraph.cpp
    Source/PluginHost/PluginHost.cpp
    Source/PluginHost/PluginSlot.cpp
    Source/ProjectManager/Session.cpp
    Source/ProjectManager/SessionController.cpp)

# What JUCE needs to load Audio Units.
set(SF_HOST_LIBRARIES "")
if(APPLE)
    set(SF_HOST_LIBRARIES "-framework CoreAudioKit" "-framework AudioUnit")
endif()

# --- Application -------------------------------------------------------------
juce_add_gui_app(StudioForgePro
    PRODUCT_NAME "581"
    COMPANY_NAME "581"
    BUNDLE_ID com.studioforge.studioforgepro
    DOCUMENT_EXTENSIONS sforge
    ICON_BIG "${CMAKE_CURRENT_SOURCE_DIR}/Resources/Icon/icon-big.png"
    ICON_SMALL "${CMAKE_CURRENT_SOURCE_DIR}/Resources/Icon/icon-small.png"
    MICROPHONE_PERMISSION_ENABLED TRUE
    MICROPHONE_PERMISSION_TEXT "581 records audio from your interface and microphones."
    HARDENED_RUNTIME_ENABLED TRUE
    HARDENED_RUNTIME_OPTIONS
        com.apple.security.device.audio-input
        com.apple.security.cs.disable-library-validation        # load plugins signed by other companies
        com.apple.security.cs.allow-jit                         # both needed by some plugins' own engines
        com.apple.security.cs.allow-unsigned-executable-memory)

target_sources(StudioForgePro PRIVATE ${SF_CORE_SOURCES}
    Source/Themes/StudioLookAndFeel.cpp
    Source/Themes/Theme.cpp
    Source/UI/ArrangeEditor.cpp
    Source/UI/ExportPanel.cpp
    Source/UI/Main.cpp
    Source/UI/MainComponent.cpp
    Source/UI/MasteringView.cpp
    Source/UI/MixerUi.cpp
    Source/UI/PianoRoll.cpp
    Source/UI/PluginUi.cpp
    Source/UI/ThemePanel.cpp
    Source/UI/Timeline.cpp Source/UI/TakesEditor.cpp
    Source/UI/TrackControls.cpp
    Source/UI/TunerWindow.cpp)
target_compile_definitions(StudioForgePro PRIVATE ${SF_DEFINITIONS}
    JUCE_APPLICATION_VERSION_STRING="$<TARGET_PROPERTY:StudioForgePro,JUCE_VERSION>")
target_link_libraries(StudioForgePro
    PRIVATE juce::juce_audio_utils juce::juce_audio_processors juce::juce_dsp sf_lame sf_stretch sf_nam ${SF_HOST_LIBRARIES}
    PUBLIC juce::juce_recommended_config_flags juce::juce_recommended_warning_flags)

# In Xcode, offer the app itself, at full speed, instead of a list of every internal target.
set_target_properties(StudioForgePro PROPERTIES XCODE_GENERATE_SCHEME ON XCODE_SCHEME_LAUNCH_CONFIGURATION Release)

# --- 581 Amps ----------------------------------------------------------------
# The amps and effects by themselves: an app, a VST3 and, on a Mac, an Audio Unit.
set(SF_AMPS_SOURCES
    Source/Amps/RigEditor.cpp
    Source/Amps/RigProcessor.cpp)
set(SF_EFFECT_SOURCES ${SF_CORE_SOURCES})
list(FILTER SF_EFFECT_SOURCES INCLUDE REGEX "Source/(Guitar|Mixer/(BuiltIn|Compressors|EffectBase|Equalisers)|Mastering/(Loudness|MasteringEffects)|PluginHost/PluginSlot)")
set(SF_AMPS_FORMATS Standalone VST3)
if(APPLE)
    list(APPEND SF_AMPS_FORMATS AU)
endif()
juce_add_plugin(StudioForgeAmps
    PRODUCT_NAME "581 Amps"
    COMPANY_NAME "581"
    BUNDLE_ID com.studioforge.amps581
    PLUGIN_MANUFACTURER_CODE Sf58
    PLUGIN_CODE Amp1
    FORMATS ${SF_AMPS_FORMATS}
    VST3_CATEGORIES Fx Distortion
    AU_MAIN_TYPE kAudioUnitType_Effect
    VST3_AUTO_MANIFEST FALSE
    COPY_PLUGIN_AFTER_BUILD FALSE
    ICON_BIG "${CMAKE_CURRENT_SOURCE_DIR}/Resources/Icon/icon-big.png"
    ICON_SMALL "${CMAKE_CURRENT_SOURCE_DIR}/Resources/Icon/icon-small.png"
    MICROPHONE_PERMISSION_ENABLED TRUE
    MICROPHONE_PERMISSION_TEXT "581 Amps plays the guitar plugged into your interface."
    HARDENED_RUNTIME_ENABLED TRUE
    HARDENED_RUNTIME_OPTIONS com.apple.security.device.audio-input)
target_sources(StudioForgeAmps PRIVATE ${SF_EFFECT_SOURCES} ${SF_AMPS_SOURCES}
    Source/Themes/StudioLookAndFeel.cpp Source/Themes/Theme.cpp Source/UI/TunerWindow.cpp)
target_compile_definitions(StudioForgeAmps PUBLIC JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0 JUCE_REPORT_APP_USAGE=0 JUCE_STRICT_REFCOUNTEDPOINTER=1
    JUCE_VST3_CAN_REPLACE_VST2=0 JUCE_WASAPI=1 JUCE_DIRECTSOUND=0 JUCE_JACK=0 JUCE_ASIO=$<AND:$<BOOL:${WIN32}>,$<BOOL:${SF_ENABLE_ASIO}>>)
target_link_libraries(StudioForgeAmps
    PRIVATE juce::juce_audio_utils juce::juce_audio_processors juce::juce_dsp
    PUBLIC juce::juce_recommended_config_flags juce::juce_recommended_warning_flags)
# The shared part is a static library, so the NAM engine goes straight into each finished file instead: see sf_nam.
foreach(format ${SF_AMPS_FORMATS})
    target_sources(StudioForgeAmps_${format} PRIVATE $<TARGET_OBJECTS:sf_nam>)
endforeach()
set_target_properties(StudioForgeAmps_Standalone PROPERTIES XCODE_GENERATE_SCHEME ON XCODE_SCHEME_LAUNCH_CONFIGURATION Release)

# --- Tests -------------------------------------------------------------------
enable_testing()
juce_add_console_app(StudioForgeTests PRODUCT_NAME "StudioForgeTests")
target_sources(StudioForgeTests PRIVATE ${SF_CORE_SOURCES} Tests/Milestone1Tests.cpp Tests/PluginTests.cpp Tests/EditingTests.cpp Tests/MixerTests.cpp Tests/MasteringTests.cpp Tests/ThemeTests.cpp Tests/PerformanceTests.cpp Tests/CompingTests.cpp Tests/TempoTests.cpp Tests/StretchTests.cpp Tests/GuitarTests.cpp Tests/AmpsTests.cpp ${SF_AMPS_SOURCES} Source/UI/TunerWindow.cpp Source/Themes/Theme.cpp Source/Themes/StudioLookAndFeel.cpp)
target_compile_definitions(StudioForgeTests PRIVATE ${SF_DEFINITIONS} SF_AMPS_IN_TESTS=1 SF_NAM_EXAMPLES="${namcore_SOURCE_DIR}/example_models")
target_link_libraries(StudioForgeTests
    PRIVATE juce::juce_audio_utils juce::juce_audio_processors juce::juce_dsp sf_lame sf_stretch sf_nam ${SF_HOST_LIBRARIES}
    PUBLIC juce::juce_recommended_config_flags juce::juce_recommended_warning_flags)

if(UNIX AND NOT APPLE AND NOT SF_SANITIZER)
    # Lets the tests catch malloc as well as operator new on the audio thread.
    target_compile_definitions(StudioForgeTests PRIVATE SF_WRAP_MALLOC=1)
    target_link_options(StudioForgeTests PRIVATE -Wl,--wrap=malloc,--wrap=calloc,--wrap=realloc,--wrap=free)
endif()

# Real VST3 plugins for the hosting tests: one with a known delay, one that dies while being scanned.
# TestDelay carries a moduleinfo.json, as most plugins do; TestCrash can't, since writing one would run it.
set(SF_MANIFEST_TestDelay TRUE)
set(SF_MANIFEST_TestCrash FALSE)
set(SF_CODE_TestDelay Sfdl)
set(SF_CODE_TestCrash Sfcr)
foreach(plugin TestDelay TestCrash)
    juce_add_plugin(SF${plugin}
        PRODUCT_NAME "SF${plugin}"
        COMPANY_NAME "SF Tests"
        BUNDLE_ID com.studioforge.tests.SF${plugin}
        PLUGIN_MANUFACTURER_CODE Sftt
        PLUGIN_CODE ${SF_CODE_${plugin}}
        FORMATS VST3
        VST3_CATEGORIES Fx
        VST3_AUTO_MANIFEST ${SF_MANIFEST_${plugin}}
        COPY_PLUGIN_AFTER_BUILD FALSE)
    target_sources(SF${plugin} PRIVATE Tests/Plugins/${plugin}.cpp)
    target_compile_definitions(SF${plugin} PUBLIC JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0 JUCE_VST3_CAN_REPLACE_VST2=0)
    target_link_libraries(SF${plugin} PRIVATE juce::juce_audio_processors PUBLIC juce::juce_recommended_config_flags)
    add_dependencies(StudioForgeTests SF${plugin}_VST3)
    target_compile_definitions(StudioForgeTests PRIVATE
        SF_${plugin}_PATH="$<GENEX_EVAL:$<TARGET_PROPERTY:SF${plugin}_VST3,JUCE_PLUGIN_ARTEFACT_FILE>>")
endforeach()

add_dependencies(StudioForgeTests StudioForgeAmps_VST3)
target_compile_definitions(StudioForgeTests PRIVATE
    SF_AMPS_PATH="$<GENEX_EVAL:$<TARGET_PROPERTY:StudioForgeAmps_VST3,JUCE_PLUGIN_ARTEFACT_FILE>>")

add_test(NAME Milestone1 COMMAND StudioForgeTests)

if(SF_WARNINGS_AS_ERRORS)
    set_source_files_properties(${SF_CORE_SOURCES} ${SF_AMPS_SOURCES} Source/UI/ArrangeEditor.cpp Source/UI/MainComponent.cpp Source/UI/ExportPanel.cpp Source/UI/MasteringView.cpp Source/UI/MixerUi.cpp Source/UI/PianoRoll.cpp Source/UI/PluginUi.cpp Source/UI/Timeline.cpp Source/UI/TakesEditor.cpp Source/UI/TrackControls.cpp Source/UI/TunerWindow.cpp
        Source/Themes/StudioLookAndFeel.cpp Source/Themes/Theme.cpp Source/UI/ThemePanel.cpp PROPERTIES COMPILE_OPTIONS "$<IF:$<CXX_COMPILER_ID:MSVC>,/WX,-Werror>")
endif()
