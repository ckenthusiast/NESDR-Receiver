#pragma once

#include <cmath>
#include <iostream>
#include <string>

inline int g_failures = 0;
inline int g_checks = 0;

inline void check(bool cond, const std::string& msg) {
    ++g_checks;
    if (!cond) {
        ++g_failures;
        std::cerr << "FAIL: " << msg << "\n";
    }
}

inline void checkNear(double a, double b, double tol, const std::string& msg) {
    check(std::abs(a - b) <= tol, msg + " (got " + std::to_string(a) + ", expected " +
                                      std::to_string(b) + " +/- " + std::to_string(tol) + ")");
}

void test_fft();
void test_filters();
void test_demod();
void test_squelch();
void test_autotune();
void test_scanner();
void test_wav();
void test_iq();
void test_bookmarks();
void test_simulated();
void test_rds();
void test_snr();
void test_bands();
void test_session();
void test_decoders();
void test_scan();
void test_cleanup();
void test_freqdb();
void test_dab();
void test_civilian_radio();
void test_hardware();
void test_tv();
void test_quick_list();
void test_rf_explorer();
void test_workspace();
void test_ham();
void test_cb();
void test_rtl2832u_usb_dvbt();
