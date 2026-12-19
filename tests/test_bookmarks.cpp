#include "test_api.hpp"

#include "bookmarks/bookmark_store.hpp"

#include <filesystem>

void test_bookmarks() {
    using namespace nesdr;
    const auto dir = std::filesystem::temp_directory_path() / "nesdr_bm_test";
    std::filesystem::create_directories(dir);
    const auto jsonPath = dir / "bookmarks.json";
    const auto csvPath = dir / "bookmarks.csv";

    BookmarkStore store;
    Bookmark a;
    a.name = "BBC Radio 4";
    a.frequencyHz = 92.7e6;
    a.mode = DemodMode::WFM;
    a.bandwidthHz = 150000;
    a.gainDb = 28.0f;
    a.notes = "FM broadcast";
    a.tags = {"fm", "uk"};
    store.add(a);

    Bookmark b;
    b.name = "Airband Guard";
    b.frequencyHz = 121.5e6;
    b.mode = DemodMode::AM;
    b.tags = {"air"};
    auto& added = store.add(b);

    check(store.all().size() == 2, "bookmark add");
    check(store.search("bbc").size() == 1, "bookmark search by name");
    check(store.search("", "air").size() == 1, "bookmark filter by tag");

    added.notes = "121.5 MHz emergency";
    check(store.update(added), "bookmark edit");
    check(store.find(added.id)->notes.find("emergency") != std::string::npos, "bookmark edit persisted in memory");

    check(store.save(jsonPath), "bookmark JSON save");
    BookmarkStore loaded;
    check(loaded.load(jsonPath), "bookmark JSON load");
    check(loaded.all().size() == 2, "bookmark JSON count");
    check(loaded.search("BBC").size() == 1, "bookmark JSON content");

    check(store.exportCsv(csvPath), "bookmark CSV export");
    BookmarkStore csv;
    check(csv.importCsv(csvPath), "bookmark CSV import");
    check(csv.all().size() == 2, "bookmark CSV count");
    check(csv.search("Airband").size() == 1, "bookmark CSV content");

    check(store.remove(added.id), "bookmark delete");
    check(store.all().size() == 1, "bookmark delete count");
}
