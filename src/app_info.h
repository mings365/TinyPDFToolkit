#pragma once
#define APP_NAME "Tiny PDF Toolkit"
#define APP_VERSION "1.3"
#define APP_FILE_NAME "Tiny PDF Toolkit.exe"
#define APP_VERSION_NUMBER 1,3,0,0
#define APP_WIDE_IMPL(value) L##value
#define APP_WIDE(value) APP_WIDE_IMPL(value)
#define APP_TITLE APP_WIDE(APP_NAME) L" " APP_WIDE(APP_VERSION)

#define APP_HOMEPAGE L"https://github.com/mings365/TinyPDFToolkit"
