#include "test_api.hpp"

#include "audio/wav.hpp"
#include "dsp/signal_gen.hpp"
#include "record/iq_recorder.hpp"
#include "sdr/iq_file_source.hpp"

#include <cmath>
#include <filesystem>
#include <vector>

static std::vector<nesdr::Complex> makeIq(size_t n) {
    using namespace nesdr;
    std::vector<Complex> iq(n, Complex(0, 0));
    double ph = 0;
    generateCarrier(iq.data(), n, 240000.0, 12000.0, 0.5f, ph);
    return iq;
}

static void roundTrip(nesdr::IqFormat fmt, const std::string& ext) {
    using namespace nesdr;
    const auto dir = std::filesystem::temp_directory_path() / "nesdr_iq_test";
    std::filesystem::create_directories(dir);
    auto iq = makeIq(4096);

    IqRecorder rec;
    check(rec.start(dir, fmt, 100.2e6, 240000.0), "IQ recorder start " + ext);
    rec.push(iq.data(), iq.size());
    const auto path = rec.path();
    rec.stop();
    check(std::filesystem::exists(path), "IQ file written " + ext);

    double c = 0, r = 0;
    IqFormat mf = IqFormat::CF32;
    check(readIqMetadata(path, c, r, mf), "IQ metadata readable " + ext);
    checkNear(c, 100.2e6, 1.0, "IQ metadata center " + ext);
    checkNear(r, 240000.0, 1.0, "IQ metadata rate " + ext);

    IqFileSource src;
    src.setRealtime(false);
    check(src.load(path, fmt), "IQ file source load " + ext);
    src.setLoop(false);
    std::vector<Complex> back(iq.size());
    const size_t n = src.read(back.data(), back.size());
    check(n == iq.size(), "IQ replay read count " + ext);
    float err = 0;
    for (size_t i = 0; i < iq.size(); ++i) {
        err += std::abs(back[i] - iq[i]);
    }
    const float tol = (fmt == IqFormat::CU8) ? 0.02f : 0.002f;
    check(err / iq.size() < tol, "IQ round trip " + ext);

    src.seekFraction(0.0);
    checkNear(src.progress(), 0.0, 1e-6, "IQ seek start " + ext);
    src.pause();
    check(!src.playing(), "IQ pause " + ext);
    src.play();
    check(src.playing(), "IQ play " + ext);
}

void test_iq() {
    roundTrip(nesdr::IqFormat::CF32, "cf32");
    roundTrip(nesdr::IqFormat::CU8, "cu8");
    roundTrip(nesdr::IqFormat::CS16, "cs16");
    roundTrip(nesdr::IqFormat::WAV, "wav");
}
