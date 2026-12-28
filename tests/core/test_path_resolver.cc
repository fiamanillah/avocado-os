#include <cstdint>
#include <filesystem>
#include <fstream>
#include <string>

#include "avocado/core/avocado_paths.h"
#include "tests/test_common.h"

namespace fs = std::filesystem;

static void test_duoreader_layout_and_cache() {
    avocado::test::TempDir tmp("avocado_test_paths");
    avocado::PathResolver paths(tmp.str());
    paths.ensure_directories();

    std::ofstream(paths.books_dir() + "/alpha.epub") << "epub";
    std::ofstream(paths.books_dir() + "/beta.txt") << "txt";
    std::ofstream(paths.books_dir() + "/ignore.pdf") << "pdf";
    fs::create_directories(paths.legacy_books_dir());
    std::ofstream(paths.legacy_books_dir() + "/legacy.epub") << "old";

    std::ofstream(paths.fonts_dir() + "/Reader.ttf") << "ttf";
    fs::create_directories(paths.legacy_fonts_dir());
    std::ofstream(paths.legacy_fonts_dir() + "/Legacy.ttf") << "ttf";
    std::ofstream(paths.legacy_fonts_dir() + "/IgnoredCff.otf") << "otf";

    fs::create_directories(paths.audiobooks_dir() + "/Dune");
    std::ofstream(paths.music_dir() + "/track.mp3") << "mp3";
    std::ofstream(paths.dict_dir() + "/en_en.ifo") << "ifo";
    std::ofstream(paths.wallpapers_dir() + "/dawn.jpg") << "jpg";
    std::ofstream(paths.recordings_dir() + "/REC_20261220_001000.wav") << "RIFF1234";
    std::ofstream(paths.cache_dir() + "/thumb1.athm") << "0123456789";

    TEST_CHECK(paths.list_books().size() == 3);
    TEST_CHECK(paths.list_fonts().size() == 2);
    TEST_CHECK(paths.list_audiobooks().size() == 2);
    TEST_CHECK(paths.list_dictionaries().size() == 1);
    TEST_CHECK(paths.list_wallpapers().size() == 1);
    TEST_CHECK(paths.list_recordings().size() == 1);

    auto st = paths.compute_storage_stats();
    TEST_CHECK(st.books.count == 3 && st.fonts.count == 2 && st.dictionaries.count == 1);
    TEST_CHECK(st.music.count == 1 && st.recordings.count == 1 && st.cache.count == 1);
    TEST_CHECK(st.cache.bytes == 10 && st.total_bytes > 0);
    TEST_CHECK(st.free_bytes <= st.total_bytes && st.used_bytes <= st.total_bytes);
    TEST_CHECK(paths.clear_thumbnail_cache() == 10);
    TEST_CHECK(paths.compute_storage_stats().cache.count == 0);
}

static void test_missing_dirs_and_nested_discovery() {
    avocado::test::TempDir tmp("avocado_test_paths_empty");
    avocado::PathResolver paths(tmp.str());

    // Without ensure_directories(), all scanners must return empty cleanly without throwing
    TEST_CHECK(paths.list_books().empty());
    TEST_CHECK(paths.list_books_recursive().empty());
    TEST_CHECK(paths.list_fonts().empty());
    TEST_CHECK(paths.list_audiobooks().empty());
    TEST_CHECK(paths.list_dictionaries().empty());
    TEST_CHECK(paths.list_wallpapers().empty());
    TEST_CHECK(paths.list_recordings().empty());
    TEST_CHECK(paths.clear_thumbnail_cache() == 0);

    // Nested subfolders + uppercase extensions + hidden/dot files
    tmp.write_file("books/SciFi/Sub/DUNE.EPUB", "epub");
    tmp.write_file("books/.hidden.epub", "ignore");
    tmp.write_file("books/notes.TXT", "txt");
    tmp.write_file("books/archive.zip", "ignore");
    auto rec = paths.list_books_recursive();
    TEST_CHECK(rec.size() == 2);
}

static void test_atomic_replace_repeated_and_backup_restore() {
    avocado::test::TempDir tmp("avocado_test_atomic");
    std::string dst = (tmp.path() / "target.dat").string();
    for (int round = 1; round <= 5; ++round) {
        std::string t = dst + ".tmp";
        {
            std::ofstream out(t, std::ios::trunc);
            out << "round=" << round << "\n";
        }
        TEST_CHECK(avocado::atomic_replace_file(t, dst));
        TEST_CHECK(!fs::exists(t));
        std::ifstream in(dst);
        std::string line;
        std::getline(in, line);
        TEST_CHECK(line == "round=" + std::to_string(round));
    }
    // Missing source temp file must leave existing destination untouched!
    TEST_CHECK(!avocado::atomic_replace_file(dst + ".missing", dst));
    std::ifstream in(dst);
    std::string line;
    std::getline(in, line);
    TEST_CHECK(line == "round=5");
}

int main() {
    TEST_CASE("duoreader_layout_and_cache", test_duoreader_layout_and_cache);
    TEST_CASE("missing_dirs_and_nested_discovery", test_missing_dirs_and_nested_discovery);
    TEST_CASE("atomic_replace_repeated_and_backup_restore", test_atomic_replace_repeated_and_backup_restore);
    return avocado::test::finish("test_path_resolver");
}
