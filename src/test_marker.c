/* Marks executables built through astra_add_test_program so shipping
   checks, app builds, and packaging refuse them. */
__attribute__((section(".imtest"), used))
const char astra_test_build_marker[16] = "ASTRA_TEST";
