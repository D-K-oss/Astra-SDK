#include <astra-os/base.h>
#include <windows.h>

int astra_main(void) {
    return MessageBoxW(NULL, L"", L"", MB_OK);
}
