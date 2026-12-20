#pragma once

#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

namespace nesdr {

struct TsService {
    uint16_t programNumber = 0;
    uint16_t pmtPid = 0;
    uint16_t videoPid = 0;
    uint16_t audioPid = 0;
    uint8_t videoType = 0;
    uint8_t audioType = 0;
    uint8_t serviceType = 0;
    int lcn = 0;
    std::string name;
    std::string provider;
};

// Pure C++ MPEG-TS PSI/SI parser. Feed 188-byte packets, or any byte stream
// that contains them. PAT, PMT and SDT are assembled and CRC-checked.
class MpegTsParser {
public:
    void reset();
    void push(const uint8_t* data, size_t size);

    const std::vector<TsService>& services() const { return services_; }
    bool havePat() const { return havePat_; }
    bool haveSdt() const { return haveSdt_; }
    bool haveNit() const { return haveNit_; }

    static uint32_t crc32Mpeg(const uint8_t* data, size_t size);
    static std::string decodeDvbText(const uint8_t* data, size_t size);

private:
    struct Assembly {
        std::vector<uint8_t> bytes;
        int expected = 0;
        bool active = false;
    };

    void pushPacket(const uint8_t* packet);
    void pushSectionBytes(uint16_t pid, const uint8_t* data, size_t size, bool start);
    void finishSection(uint16_t pid, const std::vector<uint8_t>& section);
    void parsePat(const uint8_t* section, size_t size);
    void parsePmt(uint16_t pid, const uint8_t* section, size_t size);
    void parseSdt(const uint8_t* section, size_t size);
    void parseNit(const uint8_t* section, size_t size);
    TsService& serviceForProgram(uint16_t program);
    void rebuildIndex();

    std::vector<uint8_t> sync_;
    std::unordered_map<uint16_t, Assembly> sections_;
    std::vector<TsService> services_;
    bool havePat_ = false;
    bool haveSdt_ = false;
    bool haveNit_ = false;
};

}  // namespace nesdr
