#include <astra-os/base.h>

int astra_main(void) {
    return astra_print("Hello from Astra SDK: caf\xC3\xA9 \xF0\x9F\x9A\x80\n") ? 0 : 1;
}
