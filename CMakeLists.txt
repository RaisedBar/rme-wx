# Cross-platform build for TotalMix Access.
#
#   Windows: cmake --preset windows-vs2022     -> build/windows-vs2022/TotalMixAccess.sln
#            (the hand-maintained TotalMixAccess.sln in the repository root also works)
#   macOS:   cmake --preset macos-xcode        -> build/macos-xcode/TotalMixAccess.xcodeproj
#
# wxWidgets comes from vcpkg in classic mode (vcpkg install wxwidgets); the presets use
# $env{VCPKG_ROOT}/scripts/buildsystems/vcpkg.cmake as the toolchain file.

cmake_minimum_required(VERSION 3.21)

project(TotalMixAccess VERSION 0.3.0 LANGUAGES CXX)
if(APPLE)
    enable_language(OBJCXX)
endif()

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_OBJCXX_STANDARD 20)
set(CMAKE_OBJCXX_STANDARD_REQUIRED ON)
# Portable Windows release: with a static vcpkg triplet (x64-windows-static) link the C runtime
# statically too, so TotalMixAccess.exe runs on its own with no DLLs.
if(MSVC AND VCPKG_TARGET_TRIPLET MATCHES "static")
    set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
endif()
if(APPLE AND NOT CMAKE_OSX_DEPLOYMENT_TARGET)
    set(CMAKE_OSX_DEPLOYMENT_TARGET "11.0" CACHE STRING "Minimum macOS version" FORCE)
endif()

find_package(wxWidgets CONFIG REQUIRED)

if(MSVC)
    set(TM_WARNINGS /W4 /utf-8 /permissive- /Zc:__cplusplus)
else()
    set(TM_WARNINGS -Wall -Wextra -Wno-unused-parameter)
endif()

# ---- Core library (no GUI) -------------------------------------------------------------
add_library(TotalMixCore STATIC
    src/core/Osc.cpp       src/core/Osc.h
    src/core/UdpSocket.cpp src/core/UdpSocket.h
    src/core/Scale.cpp     src/core/Scale.h
    src/core/Params.cpp    src/core/Params.h
    src/core/Link.cpp      src/core/Link.h
    src/core/PortCheck.cpp src/core/PortCheck.h
    src/core/VoiceCommand.cpp     src/core/VoiceCommand.h
    src/core/CommandSequencer.cpp src/core/CommandSequencer.h
    src/core/Workspace.cpp        src/core/Workspace.h
    src/core/ClipCheck.cpp        src/core/ClipCheck.h
    src/core/FeedbackCheck.cpp    src/core/FeedbackCheck.h
    src/core/Mackie.cpp           src/core/Mackie.h
)
target_include_directories(TotalMixCore PUBLIC src/core)
target_compile_options(TotalMixCore PRIVATE ${TM_WARNINGS})
if(WIN32)
    target_compile_definitions(TotalMixCore PUBLIC NOMINMAX UNICODE _UNICODE)
    target_link_libraries(TotalMixCore PUBLIC ws2_32 iphlpapi)
endif()

# ---- Tests ----------------------------------------------------------------------------
enable_testing()
add_executable(TotalMixTests tests/Tests.cpp)
target_link_libraries(TotalMixTests PRIVATE TotalMixCore)
target_compile_options(TotalMixTests PRIVATE ${TM_WARNINGS})
add_test(NAME core COMMAND TotalMixTests)

# ---- GUI application ------------------------------------------------------------------
set(APP_SOURCES
    src/app/App.cpp               src/app/App.h
    src/app/AppContext.h
    src/app/MainFrame.cpp         src/app/MainFrame.h
    src/app/MixerPanel.cpp        src/app/MixerPanel.h
    src/app/PagePanel.cpp         src/app/PagePanel.h
    src/app/BusSelector.cpp       src/app/BusSelector.h
    src/app/ParamControls.cpp     src/app/ParamControls.h
    src/app/ContextHelp.cpp       src/app/ContextHelp.h
    src/app/HelpTexts.cpp
    src/app/OscSettingsDialog.cpp src/app/OscSettingsDialog.h
    src/app/SettingsStore.cpp     src/app/SettingsStore.h
    src/app/ChangeAnnouncer.cpp   src/app/ChangeAnnouncer.h
    src/app/ClipCheckDialog.cpp src/app/ClipCheckDialog.h
    src/app/NoiseCheckDialog.cpp src/app/NoiseCheckDialog.h
    src/app/VoiceSettingsDialog.cpp src/app/VoiceSettingsDialog.h
    src/app/RenameChannelDialog.cpp src/app/RenameChannelDialog.h
    src/app/FeedbackPairsDialog.cpp src/app/FeedbackPairsDialog.h
    src/app/SurfaceSettingsDialog.cpp src/app/SurfaceSettingsDialog.h
    src/app/MidiPort.h
    src/app/VoiceInput.h
    src/app/Accessibility.h
)
if(WIN32)
    list(APPEND APP_SOURCES src/app/Accessibility_msw.cpp src/app/Announce_msw.cpp src/app/VoiceInput_msw.cpp
         src/app/MidiPort_msw.cpp src/app/TotalMixAccess.rc)
elseif(APPLE)
    list(APPEND APP_SOURCES src/app/Accessibility_mac.mm src/app/VoiceInput_generic.cpp src/app/MidiPort_generic.cpp)
else()
    list(APPEND APP_SOURCES src/app/Accessibility_generic.cpp src/app/VoiceInput_generic.cpp src/app/MidiPort_generic.cpp)
endif()

add_executable(TotalMixAccess WIN32 MACOSX_BUNDLE ${APP_SOURCES})
target_link_libraries(TotalMixAccess PRIVATE TotalMixCore wx::core wx::base wx::wxxml wx::webview)
target_compile_options(TotalMixAccess PRIVATE $<$<COMPILE_LANGUAGE:CXX>:${TM_WARNINGS}>)

if(WIN32)
    target_link_libraries(TotalMixAccess PRIVATE oleacc uiautomationcore winmm sapi)
    # The application manifest (DPI awareness, common controls v6) comes from wx/msw/wx.rc.
    target_link_options(TotalMixAccess PRIVATE /MANIFEST:NO)
    # wxWebView's Edge backend (F1 help) loads WebView2Loader.dll at run time, so vcpkg's automatic
    # DLL deployment does not copy it. Static triplets link the loader in instead.
    set(TM_WEBVIEW2_LOADER_DIR "${VCPKG_INSTALLED_DIR}/${VCPKG_TARGET_TRIPLET}")
    if(EXISTS "${TM_WEBVIEW2_LOADER_DIR}/bin/WebView2Loader.dll")
        add_custom_command(TARGET TotalMixAccess POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
                "${TM_WEBVIEW2_LOADER_DIR}/$<$<CONFIG:Debug>:debug/>bin/WebView2Loader.dll"
                "$<TARGET_FILE_DIR:TotalMixAccess>"
            COMMENT "Copying WebView2Loader.dll")
    endif()
    # NVDA's controller client, loaded at run time to speak while the app is in the background.
    if(CMAKE_SIZEOF_VOID_P EQUAL 8)
        add_custom_command(TARGET TotalMixAccess POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
                "${CMAKE_CURRENT_SOURCE_DIR}/third_party/nvda-controller-client/x64/nvdaControllerClient.dll"
                "$<TARGET_FILE_DIR:TotalMixAccess>"
            COMMENT "Copying nvdaControllerClient.dll")
    endif()
    # The static wxWebView library asks for WebView2LoaderStatic.lib by name only, so the
    # linker needs vcpkg's lib folder in its search path.
    if(EXISTS "${TM_WEBVIEW2_LOADER_DIR}/lib/WebView2LoaderStatic.lib")
        target_link_directories(TotalMixAccess PRIVATE
            "${TM_WEBVIEW2_LOADER_DIR}/$<$<CONFIG:Debug>:debug/>lib")
    endif()
elseif(APPLE)
    target_link_libraries(TotalMixAccess PRIVATE "-framework AppKit")
    set_target_properties(TotalMixAccess PROPERTIES
        MACOSX_BUNDLE_INFO_PLIST "${CMAKE_CURRENT_SOURCE_DIR}/cmake/Info.plist.in"
        MACOSX_BUNDLE_GUI_IDENTIFIER "com.example.totalmix-access"
        MACOSX_BUNDLE_BUNDLE_NAME "TotalMix Access"
        MACOSX_BUNDLE_BUNDLE_VERSION "${PROJECT_VERSION}"
        MACOSX_BUNDLE_SHORT_VERSION_STRING "${PROJECT_VERSION}"
        XCODE_ATTRIBUTE_PRODUCT_BUNDLE_IDENTIFIER "com.example.totalmix-access"
        XCODE_ATTRIBUTE_CLANG_ENABLE_OBJC_ARC "NO"
        XCODE_ATTRIBUTE_CODE_SIGN_IDENTITY "-"
    )
endif()

set_property(DIRECTORY PROPERTY VS_STARTUP_PROJECT TotalMixAccess)
