#include "tv/mpeg_ts.hpp"

#include <algorithm>

namespace nesdr {

uint32_t MpegTsParser::crc32Mpeg(const uint8_t* data, size_t size) {
    uint32_t crc = 0xFFFFFFFFu;
    for (size_t i = 0; i < size; ++i) {
        crc ^= static_cast<uint32_t>(data[i]) << 24;
        for (int bit = 0; bit < 8; ++bit) {
            if (crc & 0x80000000u) crc = (crc << 1) ^ 0x04C11DB7u;
            else crc <<= 1;
        }
    }
    return crc;
}

std::string MpegTsParser::decodeDvbText(const uint8_t* data, size_t size) {
    if (!data || size == 0) return {};
    size_t i = 0;
    // DVB strings may start with a charset selector below 0x20.
    if (data[0] < 0x20) {
        i = 1;
        if (data[0] == 0x10 && size >= 3) i = 3;
        else if (data[0] == 0x1F && size >= 2) i = 2;
    }
    std::string out;
    for (; i < size; ++i) {
        const unsigned char c = data[i];
        if (c < 0x20 || c == 0x86 || c == 0x87) continue;
        if (c < 0x80) {
            out.push_back(static_cast<char>(c));
        } else {
            out.push_back(static_cast<char>(0xC0 | (c >> 6)));
            out.push_back(static_cast<char>(0x80 | (c & 0x3F)));
        }
    }
    while (!out.empty() && out.back() == ' ') out.pop_back();
    return out;
}

void MpegTsParser::reset() {
    sync_.clear();
    sections_.clear();
    services_.clear();
    havePat_ = false;
    haveSdt_ = false;
    haveNit_ = false;
}

void MpegTsParser::push(const uint8_t* data, size_t size) {
    if (!data || size == 0) return;
    sync_.insert(sync_.end(), data, data + size);
    size_t i = 0;
    while (i < sync_.size()) {
        if (sync_[i] != 0x47) {
            ++i;
            continue;
        }
        if (sync_.size() - i < 188) break;
        if (i + 188 < sync_.size() && sync_[i + 188] != 0x47) {
            ++i;
            continue;
        }
        pushPacket(sync_.data() + i);
        i += 188;
    }
    if (i > 0) sync_.erase(sync_.begin(), sync_.begin() + static_cast<std::ptrdiff_t>(i));
    if (sync_.size() > 188 * 8) sync_.erase(sync_.begin(), sync_.end() - 187);
}

void MpegTsParser::pushPacket(const uint8_t* packet) {
    if (packet[1] & 0x80) return;  // transport error
    const uint16_t pid = static_cast<uint16_t>(((packet[1] & 0x1F) << 8) | packet[2]);
    const int adaptation = (packet[3] >> 4) & 0x3;
    if (adaptation == 0 || adaptation == 2) return;
    size_t offset = 4;
    if (adaptation == 3) {
        const size_t adaptLen = packet[4];
        offset = 5 + adaptLen;
        if (offset >= 188) return;
    }
    const bool pusi = (packet[1] & 0x40) != 0;
    pushSectionBytes(pid, packet + offset, 188 - offset, pusi);
}

void MpegTsParser::pushSectionBytes(uint16_t pid, const uint8_t* data, size_t size, bool start) {
    if (pid != 0x0000 && pid != 0x0010 && pid != 0x0011) {
        bool knownPmt = false;
        for (const auto& svc : services_) {
            if (svc.pmtPid == pid) knownPmt = true;
        }
        if (!knownPmt) return;
    }
    auto& slot = sections_[pid];
    size_t offset = 0;
    if (start) {
        if (size < 1) return;
        const size_t pointer = data[0];
        offset = 1 + pointer;
        if (offset > size) return;
        slot.bytes.clear();
        slot.expected = 0;
        slot.active = true;
    } else if (!slot.active) {
        return;
    }
    slot.bytes.insert(slot.bytes.end(), data + offset, data + size);
    while (slot.active && slot.bytes.size() >= 3) {
        if (slot.expected == 0) {
            const int sectionLength = ((slot.bytes[1] & 0x0F) << 8) | slot.bytes[2];
            slot.expected = 3 + sectionLength;
            if (slot.expected < 12 || slot.expected > 1024) {
                slot.active = false;
                slot.bytes.clear();
                return;
            }
        }
        if (static_cast<int>(slot.bytes.size()) < slot.expected) return;
        std::vector<uint8_t> section(slot.bytes.begin(), slot.bytes.begin() + slot.expected);
        slot.bytes.erase(slot.bytes.begin(), slot.bytes.begin() + slot.expected);
        slot.expected = 0;
        finishSection(pid, section);
        if (slot.bytes.empty()) slot.active = false;
        else slot.active = true;
    }
}

void MpegTsParser::finishSection(uint16_t pid, const std::vector<uint8_t>& section) {
    if (section.size() < 12) return;
    if (crc32Mpeg(section.data(), section.size()) != 0) return;
    if (pid == 0x0000 && section[0] == 0x00) parsePat(section.data(), section.size());
    else if (pid == 0x0011 && section[0] == 0x42) parseSdt(section.data(), section.size());
    else if (pid == 0x0010 && (section[0] == 0x40 || section[0] == 0x41)) parseNit(section.data(), section.size());
    else parsePmt(pid, section.data(), section.size());
}

TsService& MpegTsParser::serviceForProgram(uint16_t program) {
    for (auto& svc : services_) {
        if (svc.programNumber == program) return svc;
    }
    TsService svc;
    svc.programNumber = program;
    services_.push_back(svc);
    return services_.back();
}

void MpegTsParser::parsePat(const uint8_t* section, size_t size) {
    const size_t end = size - 4;
    for (size_t i = 8; i + 4 <= end; i += 4) {
        const uint16_t program = static_cast<uint16_t>((section[i] << 8) | section[i + 1]);
        const uint16_t pid = static_cast<uint16_t>(((section[i + 2] & 0x1F) << 8) | section[i + 3]);
        if (program == 0) continue;  // NIT
        auto& svc = serviceForProgram(program);
        svc.pmtPid = pid;
    }
    havePat_ = true;
}

void MpegTsParser::parsePmt(uint16_t pid, const uint8_t* section, size_t size) {
    if (section[0] != 0x02 || size < 16) return;
    const uint16_t program = static_cast<uint16_t>((section[3] << 8) | section[4]);
    TsService* svc = nullptr;
    for (auto& item : services_) {
        if (item.pmtPid == pid || item.programNumber == program) svc = &item;
    }
    if (!svc) {
        auto& created = serviceForProgram(program);
        created.pmtPid = pid;
        svc = &created;
    }
    svc->programNumber = program;
    svc->pmtPid = pid;
    const int infoLen = ((section[10] & 0x0F) << 8) | section[11];
    size_t i = 12 + static_cast<size_t>(infoLen);
    const size_t end = size - 4;
    while (i + 5 <= end) {
        const uint8_t type = section[i];
        const uint16_t epid = static_cast<uint16_t>(((section[i + 1] & 0x1F) << 8) | section[i + 2]);
        const int esLen = ((section[i + 3] & 0x0F) << 8) | section[i + 4];
        if (type == 0x01 || type == 0x02 || type == 0x1B) {
            if (svc->videoPid == 0) {
                svc->videoPid = epid;
                svc->videoType = type;
            }
        } else if (type == 0x03 || type == 0x04 || type == 0x0F || type == 0x11 || type == 0x81) {
            if (svc->audioPid == 0) {
                svc->audioPid = epid;
                svc->audioType = type;
            }
        } else if (type == 0x06) {
            // AC-3 is often carried as private PES with descriptor 0x6A.
            size_t d = i + 5;
            const size_t dend = std::min(end, i + 5 + static_cast<size_t>(esLen));
            while (d + 2 <= dend) {
                const uint8_t tag = section[d];
                const uint8_t len = section[d + 1];
                if (tag == 0x6A && svc->audioPid == 0) {
                    svc->audioPid = epid;
                    svc->audioType = 0x81;
                }
                d += 2 + len;
            }
        }
        i += 5 + static_cast<size_t>(esLen);
    }
}

void MpegTsParser::parseSdt(const uint8_t* section, size_t size) {
    const size_t end = size - 4;
    size_t i = 11;
    while (i + 5 <= end) {
        const uint16_t serviceId = static_cast<uint16_t>((section[i] << 8) | section[i + 1]);
        const int loopLen = ((section[i + 3] & 0x0F) << 8) | section[i + 4];
        size_t d = i + 5;
        const size_t dend = std::min(end, d + static_cast<size_t>(loopLen));
        std::string name;
        std::string provider;
        uint8_t serviceType = 0;
        while (d + 2 <= dend) {
            const uint8_t tag = section[d];
            const uint8_t len = section[d + 1];
            if (d + 2 + len > dend) break;
            if (tag == 0x48 && len >= 3) {
                serviceType = section[d + 2];
                const uint8_t provLen = section[d + 3];
                if (4 + provLen <= len) {
                    provider = decodeDvbText(section + d + 4, provLen);
                    const size_t nameAt = d + 4 + provLen;
                    if (nameAt < d + 2 + len) {
                        const uint8_t nameLen = section[nameAt];
                        if (nameAt + 1 + nameLen <= d + 2 + len) {
                            name = decodeDvbText(section + nameAt + 1, nameLen);
                        }
                    }
                }
            }
            d += 2 + len;
        }
        auto& svc = serviceForProgram(serviceId);
        if (!name.empty()) svc.name = name;
        if (!provider.empty()) svc.provider = provider;
        if (serviceType) svc.serviceType = serviceType;
        i = dend;
    }
    haveSdt_ = true;
}

void MpegTsParser::parseNit(const uint8_t* section, size_t size) {
    if (size < 16) return;
    const size_t end = size - 4;
    const int networkLen = ((section[8] & 0x0F) << 8) | section[9];
    size_t i = 10 + static_cast<size_t>(networkLen);
    if (i + 2 > end) return;
    const int loopLen = ((section[i] & 0x0F) << 8) | section[i + 1];
    i += 2;
    const size_t loopEnd = std::min(end, i + static_cast<size_t>(loopLen));
    while (i + 6 <= loopEnd) {
        const int descLen = ((section[i + 4] & 0x0F) << 8) | section[i + 5];
        size_t d = i + 6;
        const size_t dend = std::min(loopEnd, d + static_cast<size_t>(descLen));
        while (d + 2 <= dend) {
            const uint8_t tag = section[d];
            const uint8_t len = section[d + 1];
            if (d + 2 + len > dend) break;
            // UK D-Book logical channel descriptor.
            if (tag == 0x83) {
                size_t p = d + 2;
                const size_t pend = d + 2 + len;
                while (p + 4 <= pend) {
                    const uint16_t serviceId = static_cast<uint16_t>((section[p] << 8) | section[p + 1]);
                    const int lcn = ((section[p + 2] & 0x03) << 8) | section[p + 3];
                    auto& svc = serviceForProgram(serviceId);
                    if (lcn > 0) svc.lcn = lcn;
                    p += 4;
                }
            }
            d += 2 + len;
        }
        i = dend;
    }
    haveNit_ = true;
}

}  // namespace nesdr
