cmake_minimum_required(VERSION 3.16)
project(RemiliaPet VERSION 1.0.16 LANGUAGES CXX)

# CMake < 3.24 没有内置的 CMAKE_COMPILE_WARNING_AS_ERROR；显式补上警告即错误
# （Ubuntu 22.04 发布包容器使用 CMake 3.22，仍须保持与 CI 门禁一致的 Werror）
if(CMAKE_COMPILE_WARNING_AS_ERROR AND CMAKE_VERSION VERSION_LESS "3.24")
    if(MSVC)
        add_compile_options(/WX)
    else()
        add_compile_options(-Werror)
    endif()
endif()

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)

# keyhook_mac.mm 需要 ObjC++ 语言与 C++17（Qt 6 头文件要求），仅 macOS 启用
if(APPLE)
    enable_language(OBJCXX)
    set(CMAKE_OBJCXX_STANDARD 17)
    set(CMAKE_OBJCXX_STANDARD_REQUIRED ON)
endif()

# ── Cross-platform build type detection ──────────────────────────────
# Supported configurations:
#   cmake -B build -DSTATIC_BUILD=ON -DCMAKE_PREFIX_PATH=C:/Qt/6.8.2-static  (Windows x64, single-file static; CI)
#   cmake -B build -DVCPKG_TARGET_TRIPLET=x64-windows-static                 (Windows x64, standalone; legacy fallback)
#   cmake -B build -DVCPKG_TARGET_TRIPLET=x64-windows                        (Windows x64, dynamic)
#   cmake -B build                                                            (macOS/Linux auto-detect)

option(STATIC_BUILD "Build single-file executable with static Qt + static CRT" OFF)
# Detect static Qt via explicit -DSTATIC_BUILD=ON or legacy vcpkg triplet
if(VCPKG_TARGET_TRIPLET MATCHES "static")
    set(STATIC_BUILD ON)
endif()

if(STATIC_BUILD)
    if(MSVC)
        if(VCPKG_TARGET_TRIPLET MATCHES "static-md")
            # static-md: static libs + dynamic CRT (/MD)
            set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>DLL")
            add_link_options(/NODEFAULTLIB:LIBCMT /NODEFAULTLIB:LIBCMTD)
        else()
            # pure static: static libs + static CRT (/MT)
            set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
            add_link_options(/NODEFAULTLIB:MSVCRT /NODEFAULTLIB:MSVCRTD /NODEFAULTLIB:LIBCMTD)
        endif()
    endif()
    # Linux/macOS static: ensure static runtime if using GCC/Clang
    if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
        set(CMAKE_FIND_LIBRARY_SUFFIXES .a ${CMAKE_FIND_LIBRARY_SUFFIXES})
    endif()
endif()

# ── Qt packages ─────────────────────────────────────────────────────
find_package(Qt6 REQUIRED COMPONENTS Core Gui Widgets Network)

# ── Sources ─────────────────────────────────────────────────────────
set(SOURCES
    src/main.cpp
    src/cli.cpp
    src/cli.h
    src/gifascii.cpp
    src/gifascii.h
    src/petwindow.cpp
    src/petwindow.h
    src/audioplayer.cpp
    src/audioplayer.h
    src/inappfiledialog.cpp
    src/inappfiledialog.h
    src/resourcewindow.cpp
    src/resourcewindow.h
    src/keydisplaywindow.cpp
    src/keydisplaywindow.h
    src/gamepadwindow.cpp
    src/gamepadwindow.h
    src/musicwindow.cpp
    src/musicwindow.h
    src/windowbounds.h
    src/gamepad.h
    src/mediainfo.h
    src/keyhook.h
    resources.qrc
)

# ── Platform-specific sources & flags ───────────────────────────────
if(WIN32)
    list(APPEND SOURCES resources.rc)
    list(APPEND SOURCES src/keyhook_win.cpp)
    # 实验性功能（手柄 + SMTC 音乐信息）后端：仅 Windows 实现，其他平台用 stub 保证链接
    list(APPEND SOURCES src/gamepad_win.cpp src/mediainfo_win.cpp)
    set(GUI_TYPE WIN32)
    if(STATIC_BUILD)
        list(APPEND SOURCES src/static_plugins.cpp)
    endif()
elseif(APPLE)
    list(APPEND SOURCES src/keyhook_mac.mm)
    list(APPEND SOURCES src/gamepad_stub.cpp src/mediainfo_stub.cpp)
    set(GUI_TYPE MACOSX_BUNDLE)
    set(MACOSX_BUNDLE_ICON_FILE icon.icns)
else()
    # keyhook_linux.cpp 始终编译：无 X11 环境（如 Flatpak SDK 缺头文件）时内部退化为空实现，
    # 避免 petwindow.cpp 的引用缺符号链接失败
    list(APPEND SOURCES src/keyhook_linux.cpp)
    list(APPEND SOURCES src/gamepad_stub.cpp src/mediainfo_stub.cpp)
    find_package(X11 QUIET)
    set(GUI_TYPE "")
endif()

add_executable(RemiliaPet ${GUI_TYPE} ${SOURCES})
set_target_properties(RemiliaPet PROPERTIES OUTPUT_NAME "蕾米埃尔桌宠_Qt6")
target_compile_definitions(RemiliaPet PRIVATE REMILIA_PET_VERSION="${PROJECT_VERSION}")

if(APPLE)
    set_target_properties(RemiliaPet PROPERTIES
        MACOSX_BUNDLE TRUE
        MACOSX_BUNDLE_GUI_IDENTIFIER "com.remilia.pet"
        MACOSX_BUNDLE_BUNDLE_VERSION ${PROJECT_VERSION}
        MACOSX_BUNDLE_SHORT_VERSION_STRING ${PROJECT_VERSION}
    )
    # Explicitly copy icon into bundle Resources (more reliable than SOURCES list)
    add_custom_command(TARGET RemiliaPet POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${CMAKE_SOURCE_DIR}/icon.icns"
        "$<TARGET_BUNDLE_CONTENT_DIR:RemiliaPet>/Resources/icon.icns"
        COMMENT "Copying icon.icns to bundle Resources"
    )
endif()

# ── Qt module linkage ───────────────────────────────────────────────
target_link_libraries(RemiliaPet PRIVATE
    Qt6::Core
    Qt6::Gui
    Qt6::Widgets
    Qt6::Network
)

# ── Windows 扩展功能系统库（均为 Windows SDK 自带，零新依赖）──────────
if(WIN32)
    # dinput8/dxguid：DirectInput 手柄轮询；windowsapp：WinRT 总括库（RoGetActivationFactory/RoInitialize，
    # SDK 不单独分发 combase.lib）；ole32：COM 运行时；shell32：终端命令宽字符参数解析；
    # advapi32：终端命令本地 IPC 读取当前用户 SID，按用户隔离命名管道
    target_link_libraries(RemiliaPet PRIVATE dinput8 dxguid windowsapp ole32 shell32 advapi32)
    # C++/WinRT 投影头文件要求 /permissive-（两阶段查找），仅对该 TU 生效；
    # 新版 MSVC 已弃用 <experimental/coroutine>，需显式关闭该弃用错误（STL1011）。
    set_source_files_properties(src/mediainfo_win.cpp PROPERTIES
        COMPILE_OPTIONS "/permissive-"
        COMPILE_DEFINITIONS "_SILENCE_EXPERIMENTAL_COROUTINE_DEPRECATION_WARNINGS")
endif()

if(X11_FOUND)
    target_link_libraries(RemiliaPet PRIVATE X11::X11)
    target_compile_definitions(RemiliaPet PRIVATE KEYHOOK_X11)
endif()
if(APPLE)
    # 键位显示：CGEventTap 在 ApplicationServices（含 CoreGraphics）
    target_link_libraries(RemiliaPet PRIVATE "-framework ApplicationServices")
endif()

# ── Platform-specific system libraries (static builds) ──────────────
if(STATIC_BUILD)
    if(WIN32)
        target_link_libraries(RemiliaPet PRIVATE
            ws2_32 version winmm secur32 ncrypt bcrypt dxguid
        )
    elseif(APPLE)
        target_link_libraries(RemiliaPet PRIVATE
            "-framework AppKit"
            "-framework Security"
        )
    elseif(UNIX)
        target_link_libraries(RemiliaPet PRIVATE
            ${CMAKE_DL_LIBS}
        )
    endif()
endif()

# ── Install rule (Flatpak 需要；本地安装可选) ────────────────────────
if(APPLE)
    install(TARGETS RemiliaPet BUNDLE DESTINATION ".")
else()
    # install(FILES + 生成器表达式) 重命名二进制，行为确定（Flatpak 的 command 校验依赖此名）
    install(FILES "$<TARGET_FILE:RemiliaPet>" DESTINATION bin RENAME remilia-pet)
    # Flatpak 元数据一并由 CMake 安装（post-install 不再依赖环境变量）
    if(EXISTS "${CMAKE_SOURCE_DIR}/deploy/linux/remilia-pet.desktop")
        install(FILES "${CMAKE_SOURCE_DIR}/deploy/linux/remilia-pet.desktop" DESTINATION share/applications)
        install(FILES "${CMAKE_SOURCE_DIR}/icon.png" DESTINATION share/icons/hicolor/256x256/apps RENAME remilia-pet.png)
    endif()
endif()

# ── Build info output ───────────────────────────────────────────────
message(STATUS "Target:       ${CMAKE_SYSTEM_NAME} ${CMAKE_SYSTEM_PROCESSOR}")
message(STATUS "Static build: ${STATIC_BUILD}")
if(DEFINED VCPKG_TARGET_TRIPLET)
    message(STATUS "vcpkg triplet: ${VCPKG_TARGET_TRIPLET}")
endif()
