#include "bookmarks/bookmark_store.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cmath>
#include <fstream>
#include <random>
#include <sstream>

namespace nesdr {

std::string BookmarkStore::makeId() {
    const auto now = std::chrono::steady_clock::now().time_since_epoch().count();
    std::mt19937 rng(static_cast<uint32_t>(now));
    std::uniform_int_distribution<int> dist(0, 15);
    std::string id = "bm_";
    for (int i = 0; i < 12; ++i) {
        id.push_back("0123456789abcdef"[dist(rng)]);
    }
    return id;
}

static nlohmann::json toJson(const Bookmark& b) {
    return nlohmann::json{{"id", b.id},
                          {"name", b.name},
                          {"frequency_hz", b.frequencyHz},
                          {"mode", demodModeName(b.mode)},
                          {"bandwidth_hz", b.bandwidthHz},
                          {"gain_db", b.gainDb},
                          {"notes", b.notes},
                          {"tags", b.tags},
                          {"channel", b.channel},
                          {"group", b.group},
                          {"favourite", b.favourite}};
}

static Bookmark fromJson(const nlohmann::json& j) {
    Bookmark b;
    b.id = j.value("id", BookmarkStore::makeId());
    b.name = j.value("name", "Untitled");
    b.frequencyHz = j.value("frequency_hz", 100.0e6);
    b.mode = demodModeFromName(j.value("mode", "WFM"));
    b.bandwidthHz = j.value("bandwidth_hz", defaultBandwidth(b.mode));
    b.gainDb = j.value("gain_db", 0.0f);
    b.notes = j.value("notes", "");
    b.channel = j.value("channel", "");
    b.group = j.value("group", "");
    b.favourite = j.value("favourite", false);
    if (j.contains("tags") && j["tags"].is_array()) {
        for (const auto& t : j["tags"]) {
            b.tags.push_back(t.get<std::string>());
        }
    }
    return b;
}

bool BookmarkStore::load(const std::filesystem::path& path) {
    std::ifstream in(path);
    if (!in) {
        items_.clear();
        return false;
    }
    try {
        nlohmann::json j;
        in >> j;
        items_.clear();
        const auto& arr = j.contains("bookmarks") ? j["bookmarks"] : j;
        if (!arr.is_array()) {
            return false;
        }
        for (const auto& item : arr) {
            items_.push_back(fromJson(item));
        }
        return true;
    } catch (...) {
        return false;
    }
}

bool BookmarkStore::save(const std::filesystem::path& path) const {
    return exportJson(path);
}

bool BookmarkStore::exportJson(const std::filesystem::path& path) const {
    nlohmann::json j;
    j["bookmarks"] = nlohmann::json::array();
    for (const auto& b : items_) {
        j["bookmarks"].push_back(toJson(b));
    }
    std::ofstream out(path);
    if (!out) {
        return false;
    }
    out << j.dump(2);
    return true;
}

bool BookmarkStore::importJson(const std::filesystem::path& path) {
    BookmarkStore tmp;
    if (!tmp.load(path)) {
        return false;
    }
    for (auto& b : tmp.items_) {
        if (b.id.empty() || find(b.id)) {
            b.id = makeId();
        }
        items_.push_back(std::move(b));
    }
    return true;
}

static std::string csvEscape(const std::string& s) {
    if (s.find_first_of(",\"\n") == std::string::npos) {
        return s;
    }
    std::string o = "\"";
    for (char c : s) {
        if (c == '"') o += "\"\"";
        else o += c;
    }
    o += "\"";
    return o;
}

static std::vector<std::string> csvSplit(const std::string& line) {
    std::vector<std::string> cols;
    std::string cur;
    bool quoted = false;
    for (size_t i = 0; i < line.size(); ++i) {
        const char c = line[i];
        if (quoted) {
            if (c == '"' && i + 1 < line.size() && line[i + 1] == '"') {
                cur.push_back('"');
                ++i;
            } else if (c == '"') {
                quoted = false;
            } else {
                cur.push_back(c);
            }
        } else if (c == '"') {
            quoted = true;
        } else if (c == ',') {
            cols.push_back(cur);
            cur.clear();
        } else {
            cur.push_back(c);
        }
    }
    cols.push_back(cur);
    return cols;
}

bool BookmarkStore::exportCsv(const std::filesystem::path& path) const {
    std::ofstream out(path);
    if (!out) {
        return false;
    }
    out << "name,frequency_hz,mode,bandwidth_hz,gain_db,notes,tags,channel,group,favourite\n";
    for (const auto& b : items_) {
        std::string tags;
        for (size_t i = 0; i < b.tags.size(); ++i) {
            if (i) tags += ";";
            tags += b.tags[i];
        }
        out << csvEscape(b.name) << "," << std::llround(b.frequencyHz) << "," << demodModeName(b.mode)
            << "," << b.bandwidthHz << "," << b.gainDb << "," << csvEscape(b.notes) << ","
            << csvEscape(tags) << "," << csvEscape(b.channel) << "," << csvEscape(b.group) << ","
            << (b.favourite ? "1" : "0") << "\n";
    }
    return true;
}

bool BookmarkStore::importCsv(const std::filesystem::path& path) {
    std::ifstream in(path);
    if (!in) {
        return false;
    }
    std::string line;
    bool header = true;
    while (std::getline(in, line)) {
        if (line.empty()) continue;
        if (header) {
            header = false;
            if (line.find("frequency") != std::string::npos) {
                continue;
            }
        }
        auto cols = csvSplit(line);
        if (cols.size() < 3) continue;
        Bookmark b;
        b.id = makeId();
        b.name = cols[0];
        b.frequencyHz = std::stod(cols[1]);
        b.mode = demodModeFromName(cols[2]);
        b.bandwidthHz = cols.size() > 3 ? std::stof(cols[3]) : defaultBandwidth(b.mode);
        b.gainDb = cols.size() > 4 ? std::stof(cols[4]) : 0.0f;
        b.notes = cols.size() > 5 ? cols[5] : "";
        if (cols.size() > 6) {
            std::stringstream ss(cols[6]);
            std::string tag;
            while (std::getline(ss, tag, ';')) {
                if (!tag.empty()) b.tags.push_back(tag);
            }
        }
        if (cols.size() > 7) b.channel = cols[7];
        if (cols.size() > 8) b.group = cols[8];
        if (cols.size() > 9) b.favourite = cols[9] == "1" || cols[9] == "true";
        items_.push_back(std::move(b));
    }
    return true;
}

Bookmark& BookmarkStore::add(Bookmark b) {
    if (b.id.empty()) {
        b.id = makeId();
    }
    items_.push_back(std::move(b));
    return items_.back();
}

bool BookmarkStore::update(const Bookmark& b) {
    for (auto& item : items_) {
        if (item.id == b.id) {
            item = b;
            return true;
        }
    }
    return false;
}

bool BookmarkStore::remove(const std::string& id) {
    const auto it = std::remove_if(items_.begin(), items_.end(), [&](const Bookmark& b) { return b.id == id; });
    if (it == items_.end()) {
        return false;
    }
    items_.erase(it, items_.end());
    return true;
}

Bookmark* BookmarkStore::find(const std::string& id) {
    for (auto& b : items_) {
        if (b.id == id) return &b;
    }
    return nullptr;
}

static std::string lower(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

std::vector<Bookmark> BookmarkStore::search(const std::string& query, const std::string& tag) const {
    const std::string q = lower(query);
    const std::string t = lower(tag);
    std::vector<Bookmark> out;
    for (const auto& b : items_) {
        bool tagOk = t.empty();
        if (!tagOk) {
            for (const auto& bt : b.tags) {
                if (lower(bt).find(t) != std::string::npos) {
                    tagOk = true;
                    break;
                }
            }
        }
        if (!tagOk) {
            continue;
        }
        if (q.empty()) {
            out.push_back(b);
            continue;
        }
        const std::string freq = std::to_string(static_cast<long long>(std::llround(b.frequencyHz)));
        bool hit = lower(b.name).find(q) != std::string::npos ||
                   lower(b.notes).find(q) != std::string::npos ||
                   lower(b.channel).find(q) != std::string::npos ||
                   lower(b.group).find(q) != std::string::npos ||
                   freq.find(q) != std::string::npos;
        if (!hit) {
            for (const auto& bt : b.tags) {
                if (lower(bt).find(q) != std::string::npos) {
                    hit = true;
                    break;
                }
            }
        }
        if (hit) {
            out.push_back(b);
        }
    }
    return out;
}

std::vector<Bookmark> BookmarkStore::favourites() const {
    std::vector<Bookmark> out;
    for (const auto& b : items_) {
        if (b.favourite) out.push_back(b);
    }
    if (out.empty()) {
        const size_t n = std::min<size_t>(9, items_.size());
        out.insert(out.end(), items_.begin(), items_.begin() + static_cast<std::ptrdiff_t>(n));
    }
    return out;
}

}  // namespace nesdr
