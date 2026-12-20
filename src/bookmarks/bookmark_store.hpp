#pragma once

#include "util/types.hpp"

#include <filesystem>
#include <string>
#include <vector>

namespace nesdr {

struct Bookmark {
    std::string id;
    std::string name;
    double frequencyHz = 100.0e6;
    DemodMode mode = DemodMode::WFM;
    float bandwidthHz = 150000.0f;
    float gainDb = 0.0f;
    std::string notes;
    std::vector<std::string> tags;
    std::string channel;
    std::string group;
    bool favourite = false;
};

class BookmarkStore {
public:
    bool load(const std::filesystem::path& path);
    bool save(const std::filesystem::path& path) const;
    bool importJson(const std::filesystem::path& path);
    bool exportJson(const std::filesystem::path& path) const;
    bool importCsv(const std::filesystem::path& path);
    bool exportCsv(const std::filesystem::path& path) const;

    Bookmark& add(Bookmark b);
    bool update(const Bookmark& b);
    bool remove(const std::string& id);
    Bookmark* find(const std::string& id);
    const std::vector<Bookmark>& all() const { return items_; }
    std::vector<Bookmark> search(const std::string& query, const std::string& tag = {}) const;
    std::vector<Bookmark> favourites() const;
    void clear() { items_.clear(); }

    static std::string makeId();

private:
    std::vector<Bookmark> items_;
};

}  // namespace nesdr
