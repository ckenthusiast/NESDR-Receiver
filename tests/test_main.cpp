#include "test_api.hpp"

#include <iostream>
#ifndef _WIN32
#include <csignal>
#endif

int main() {
#ifndef _WIN32
    std::signal(SIGPIPE, SIG_IGN);
#endif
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
    test_quick_list();
    test_rf_explorer();
    test_workspace();
    test_ham();
    test_cb();
    test_rtl2832u_usb_dvbt();

    std::cout << "Checks: " << g_checks << "  Failures: " << g_failures << "\n";
    return g_failures == 0 ? 0 : 1;
}
