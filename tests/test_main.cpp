#include "test_api.hpp"

#include <iostream>

int main() {
    test_fft();
    test_filters();
    test_demod();
    test_squelch();
    test_autotune();
    test_scanner();
    test_wav();
    test_iq();
    test_bookmarks();
    test_simulated();
    test_rds();
    test_snr();
    test_bands();
    test_session();
    test_decoders();
    test_scan();
    test_cleanup();
    test_freqdb();
    test_dab();
    test_civilian_radio();
    test_hardware();
    test_tv();

    std::cout << "Checks: " << g_checks << "  Failures: " << g_failures << "\n";
    return g_failures == 0 ? 0 : 1;
}
