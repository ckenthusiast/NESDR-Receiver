#pragma once

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace nesdr {

enum class QuickKind { Dab, DabPlus, Dvbt, AnalogTv };

enum class QuickFilter { All, Dab, Tv };

struct QuickEntry {
    QuickKind kind = QuickKind::Dab;
    std::string name;
    std::string channel;     // DAB block, DVB-T mux label, or analogue preset
    std::string ensemble;
    std::string standard;    // PAL / NTSC for analogue TV
    double frequencyHz = 0.0;
    uint32_t serviceId = 0;
    uint16_t videoPid = 0;
    uint16_t audioPid = 0;
    int lcn = 0;
    float signalDb = -120.0f;
    float snrDb = 0.0f;
    int64_t lastSeenUnix = 0;
};

const char* quickKindLabel(QuickKind kind);
bool quickKindIsDab(QuickKind kind);
bool quickKindIsTv(QuickKind kind);

class QuickList {
public:
    void setPath(std::filesystem::path path);
    const std::filesystem::path& path() const { return path_; }

    bool load();
    bool save() const;
    // Used only when quick_list.json does not exist yet.
    bool importSavedScans(const std::filesystem::path& dabScan, const std::filesystem::path& dvbtChannels);

    void upsert(QuickEntry entry);
    bool removeAt(size_t index);
    void clear();

    const std::vector<QuickEntry>& entries() const { return entries_; }
    std::vector<QuickEntry> filtered(QuickFilter filter) const;
    size_t size() const { return entries_.size(); }

private:
    static std::string identity(const QuickEntry& entry);
    std::filesystem::path path_;
    std::vector<QuickEntry> entries_;
};

}  // namespace nesdr
