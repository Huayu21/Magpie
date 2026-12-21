#pragma once

// Magpie.Bridge 预编译头。无 WinRT、无 MFC/WinUI 依赖——桥是纯 Win32 + STL。

// Windows 头文件
#include <SDKDDKVer.h>
#include <windows.h>

// C++ 运行时头文件
#include <cassert>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

// WIL
#include <wil/resource.h>
#include <wil/win32_helpers.h>
#define WIL_ENABLE_EXCEPTIONS
// 防止编译失败
#define RESOURCE_SUPPRESS_STL
#include <wil/stl.h>
#undef RESOURCE_SUPPRESS_STL
#undef WIL_ENABLE_EXCEPTIONS

#include "CommonDefines.h"
