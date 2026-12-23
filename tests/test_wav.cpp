#include "test_api.hpp"

#include "audio/wav.hpp"
#include "record/audio_player.hpp"
#include "record/audio_recorder.hpp"
#include "util/paths.hpp"

#include <cmath>
#include <filesystem>
#include <numbers>
#include <vector>

void test_wav() {
    using namespace nesdr;
    const auto dir = std::filesystem::temp_directory_path() / "nesdr_wav_test";
    std::filesystem::create_directories(dir);
    const auto path = dir / "tone.wav";

    WavWriter w;
    check(w.open(path, 48000, 1, 16), "open wav writer");
    std::vector<float> tone(4800);
    for (size_t i = 0; i < tone.size(); ++i) {
        tone[i] = 0.4f * std::sin(2.0f * std::numbers::pi_v<float> * 1000.0f * static_cast<float>(i) / 48000.0f);
    }
    check(w.writeFloat(tone.data(), tone.size()), "write wav samples");
    w.close();
    check(std::filesystem::exists(path), "wav file exists");

    WavReader r;
    check(r.open(path), "open wav reader");
    check(r.info().sampleRate == 48000, "wav sample rate");
    check(r.info().channels == 1, "wav channels");
    check(r.info().frames == tone.size(), "wav frame count");
    auto back = r.readAll();
    check(back.size() == tone.size(), "wav read count");
    float err = 0;
    for (size_t i = 0; i < tone.size(); ++i) {
        err += std::abs(back[i] - tone[i]);
    }
    check(err / tone.size() < 0.002f, "wav round trip accuracy");
    r.close();

    AudioRecorder rec;
    rec.setSquelchTriggered(true);
    check(rec.start(dir, 48000), "audio recorder start");
    rec.push(tone.data(), 480, false);
    check(rec.durationSec() == 0.0, "squelch gate drops closed audio");
    rec.push(tone.data(), 480, true);
    check(rec.durationSec() > 0.0, "squelch gate records open audio");
    rec.stop();

    AudioPlayer player;
    check(player.load(path), "audio player load");
    player.play();
    std::vector<float> out(256);
    const size_t got = player.pull(out.data(), out.size());
    check(got == 256, "audio player pull");
    check(player.progress() > 0.0, "audio player progress");
    player.pause();
    check(!player.playing(), "audio player pause");
    player.seekFraction(0.5);
    checkNear(player.progress(), 0.5, 0.02, "audio player seek");
    player.stop();
    checkNear(player.progress(), 0.0, 1e-6, "audio player stop rewinds");

    auto list = listAudioRecordings(dir);
    check(!list.empty(), "recording browser lists wav files");

    const auto downloads = downloadsDir();
    check(!downloads.empty(), "downloads folder resolves");
    const auto dest = dir / "exported" / "tone-copy.wav";
    std::string error;
    check(copyWavDownload(path, dest, error), "WAV download copies the recording");
    check(std::filesystem::exists(path), "original WAV stays in place after download");
    check(std::filesystem::exists(dest), "downloaded WAV copy exists");
    check(std::filesystem::file_size(path) == std::filesystem::file_size(dest), "downloaded WAV matches the original size");
    check(!copyWavDownload(path, path, error), "download refuses to overwrite the original recording");
    check(std::filesystem::exists(path), "refused download leaves the original WAV in place");
}
