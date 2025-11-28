// pch.h: This is a precompiled header file.
// Files listed below are compiled only once, improving build performance for future builds.
// This also affects IntelliSense performance, including code completion and many code browsing features.
// However, files listed here are ALL re-compiled if any one of them is updated between builds.
// Do not add files here that you will be updating frequently as this negates the performance advantage.

#ifndef PCH_H
#define PCH_H

// Suppress warnings for unsafe string functions (strcpy/strncpy) - đang dùng trong struct constructors
// Đặt ở đây trước tất cả includes để áp dụng cho toàn bộ project
#ifndef _CRT_SECURE_NO_WARNINGS
#define _CRT_SECURE_NO_WARNINGS
#endif

// add headers that you want to pre-compile here
#include "framework.h"

#endif //PCH_H
#pragma once

#define VC_EXTRALEAN
#define WIN32_LEAN_AND_MEAN

#include <afxwin.h>
#include <afxext.h>
#include <afxdialogex.h>

// Winsock2
#include <winsock2.h>
#include <ws2tcpip.h>
#pragma comment(lib, "ws2_32.lib")

// Windows Service API headers
#undef WIN32_LEAN_AND_MEAN  // Must undef to get Service APIs
#include <winsvc.h>
#pragma comment(lib, "advapi32.lib")
#define WIN32_LEAN_AND_MEAN  // Restore for other includes

// STL
#include <vector>
#include <string>// Windows CryptoAPI for password hashing
#include <wincrypt.h>
#pragma comment(lib, "advapi32.lib")


#include <string>