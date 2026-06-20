// ---------------------------------------------------------------------------
// main.cpp — Win32 entry point.
//
// Keep this file tiny. Everything bootstraps inside App::run() so that
// startup can be unit-tested without going through WinMain.
// ---------------------------------------------------------------------------

#include "App.h"

#include <Windows.h>
#include <combaseapi.h>

int APIENTRY wWinMain(_In_     HINSTANCE hInstance,
                      _In_opt_ HINSTANCE /*hPrevInstance*/,
                      _In_     LPWSTR    /*lpCmdLine*/,
                      _In_     int       nShowCmd)
{
    // MTA — Windows Graphics Capture requires a multi-threaded apartment
    // on the thread that interacts with WinRT capture APIs.
    if (FAILED(::CoInitializeEx(nullptr, COINIT_MULTITHREADED | COINIT_DISABLE_OLE1DDE)))
        return -1;

    steiger::App app{hInstance, nShowCmd};
    const int rc = app.run();

    ::CoUninitialize();
    return rc;
}
