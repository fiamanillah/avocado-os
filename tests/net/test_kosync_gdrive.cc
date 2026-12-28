#include <atomic>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#include "avocado/engine/kosync/kosync.h"
#include "avocado/engine/transfer/gdrive_client.h"
#include "tests/test_common.h"

namespace fs = std::filesystem;

namespace {

class MockHttpHal final : public avocado::test::StubHal {
public:
    avocado::HttpResponse http_request(const std::string& method, const std::string& url,
                                       const std::vector<std::string>& headers,
                                       const std::string& body) override {
        last_method = method;
        last_url = url;
        last_headers = headers;
        last_body = body;
        return next_resp;
    }

    bool http_download_file(const std::string&, const std::vector<std::string>&,
                            const std::string& dest, std::string* err_out,
                            avocado::TransferProgressCb progress_cb = nullptr,
                            const std::atomic<bool>* cancel_flag = nullptr) override {
        if (cancel_flag && cancel_flag->load()) {
            if (err_out) *err_out = "Cancelled";
            return false;
        }
        std::ofstream f(dest, std::ios::binary);
        f << "fake-epub-bytes";
        if (progress_cb) {
            progress_cb(8, 15);
            if (cancel_flag && cancel_flag->load()) {
                if (err_out) *err_out = "Cancelled";
                return false;
            }
            progress_cb(15, 15);
        }
        return f.good();
    }

    std::string last_method, last_url, last_body;
    std::vector<std::string> last_headers;
    avocado::HttpResponse next_resp{200, "{}", ""};
};

}  // namespace

static void test_kosync_md5_auth_push_pull() {
    TEST_CHECK(avocado::KoSyncClient::md5_string("") == "d41d8cd98f00b204e9800998ecf8427e");
    TEST_CHECK(avocado::KoSyncClient::md5_string("hello") == "5d41402abc4b2a76b9719d911017c592");
    if (fs::exists("simulator/sim_sdcard/books/English/Deep Work.epub")) {
        auto pmd5 = avocado::KoSyncClient::document_partial_md5("simulator/sim_sdcard/books/English/Deep Work.epub");
        TEST_CHECK(pmd5.size() == 32);
    }

    MockHttpHal hal;
    std::string aerr;
    hal.next_resp = {200, "{\"authorized\":\"OK\"}", ""};
    TEST_CHECK(avocado::KoSyncClient::verify_auth(hal, "https://sync.koreader.rocks", "u", "p", &aerr));
    TEST_CHECK(hal.last_method == "GET" && hal.last_url.find("/users/auth") != std::string::npos);

    // Header CRLF injection must be stripped
    TEST_CHECK(avocado::KoSyncClient::verify_auth(hal, "https://sync.koreader.rocks", "alice\r\nX-Evil: 1", "pw"));
    for (const auto& h : hal.last_headers) {
        TEST_CHECK(h.find('\r') == std::string::npos && h.find('\n') == std::string::npos);
    }

    hal.next_resp = {401, "", ""};
    TEST_CHECK(!avocado::KoSyncClient::verify_auth(hal, "https://sync.koreader.rocks", "u", "bad", &aerr));
    TEST_CHECK(!aerr.empty());
    TEST_CHECK(!avocado::KoSyncClient::verify_auth(hal, "ftp://bad", "u", "p", &aerr));
    TEST_CHECK(!avocado::KoSyncClient::verify_auth(hal, "javascript:alert(1)", "u", "p", &aerr));

    hal.next_resp = {200, "{}", ""};
    avocado::KoSyncProgress p{"abc123", "ch2p4", 0.42f, "avocado", 0};
    TEST_CHECK(avocado::KoSyncClient::push_progress(hal, "https://sync.koreader.rocks", "u", "p", p));
    TEST_CHECK(hal.last_method == "PUT");

    // Long xpath + quotes escaping + URL scheme enforcement
    avocado::KoSyncProgress kp;
    kp.document_hash = "abc123";
    kp.progress_xpath = std::string(700, 'x') + "\"end";
    kp.percentage = 0.5f;
    kp.device = "Avocado \"S31\"";
    std::string ko_err;
    TEST_CHECK(!avocado::KoSyncClient::push_progress(hal, "ftp://bad.host", "u", "p", kp, &ko_err));
    TEST_CHECK(avocado::KoSyncClient::push_progress(hal, "https://sync.koreader.rocks", "u", "p", kp, &ko_err));
    TEST_CHECK(hal.last_body.size() > 700 && hal.last_body.back() == '}');
    TEST_CHECK(hal.last_body.find("\\\"end") != std::string::npos);

    hal.next_resp = {200, "{\"percentage\":0.65,\"progress\":\"ch5p1\",\"device\":\"KOReader\",\"timestamp\":1735000000}", ""};
    avocado::KoSyncProgress pulled;
    TEST_CHECK(avocado::KoSyncClient::pull_progress(hal, "https://sync.koreader.rocks", "u", "p", "abc123", pulled));
    TEST_CHECK(pulled.percentage > 0.64f && pulled.progress_xpath == "ch5p1");
    TEST_CHECK(pulled.device == "KOReader" && pulled.timestamp == 1735000000);

    // Reject pull on non-http(s) URL
    TEST_CHECK(!avocado::KoSyncClient::pull_progress(hal, "file:///etc/passwd", "u", "p", "abc123", pulled));
    // Reject CRLF-only username after stripping
    TEST_CHECK(!avocado::KoSyncClient::push_progress(hal, "https://sync.koreader.rocks", "\r\n", "p", { "abc", "x", 0.5f, "", 0 }));
    TEST_CHECK(!avocado::KoSyncClient::pull_progress(hal, "https://sync.koreader.rocks", "\r\n", "p", "abc123", pulled));
    // Non-finite percentage is sanitized to 0.0000
    hal.next_resp = {200, "{}", ""};
    avocado::KoSyncProgress nan_prog{"abc", "x", std::nanf(""), "dev", 0};
    TEST_CHECK(avocado::KoSyncClient::push_progress(hal, "https://sync.koreader.rocks", "u", "p", nan_prog));
    TEST_CHECK(hal.last_body.find("\"percentage\":0.0000") != std::string::npos);
    // Missing percentage/progress resets out cleanly and returns false
    pulled = avocado::KoSyncProgress{"stale", "stale_xpath", 0.99f, "stale_dev", 42};
    hal.next_resp = {200, "{\"device\":\"other\"}", ""};
    TEST_CHECK(!avocado::KoSyncClient::pull_progress(hal, "https://sync.koreader.rocks", "u", "p", "abc123", pulled));
    TEST_CHECK(pulled.percentage == 0.0f && pulled.progress_xpath.empty() && pulled.device.empty());
}

static void test_gdrive_parser_routing_and_security() {
    avocado::test::TempDir tmp("avocado_test_gdrive");
    const std::string sample_json = R"({"files":[
        {"id":"f1","name":"Dune.epub","mimeType":"application/epub+zip","size":"12345"},
        {"id":"f2","name":"01.mp3","mimeType":"audio/mpeg","size":"9999"},
        {"id":"f3","name":"Books","mimeType":"application/vnd.google-apps.folder"}
    ]})";
    auto files = avocado::GDriveClient::parse_files_json(sample_json);
    TEST_CHECK(files.size() == 3);
    TEST_CHECK(files[0].name == "Dune.epub" && files[0].size_bytes == 12345);
    TEST_CHECK(files[2].is_folder());
    TEST_CHECK(avocado::GDriveClient::target_subdir_for_file("01.mp3") == "audiobooks");
    TEST_CHECK(avocado::GDriveClient::target_subdir_for_file("Lora.ttf") == "fonts");
    TEST_CHECK(avocado::GDriveClient::target_subdir_for_file("en.ifo") == "dict");

    // Brace inside filename + nested object
    auto gf = avocado::GDriveClient::parse_files_json(
        R"({"files":[{"id":"f1","name":"Book } One.epub","mimeType":"application/epub+zip","size":"123","meta":{"k":"v"}}]})");
    TEST_CHECK(gf.size() == 1 && gf[0].id == "f1" && gf[0].name == "Book } One.epub" && gf[0].size_bytes == 123);

    // Share link parsing incl. ?grid= vs &id=
    TEST_CHECK(avocado::GDriveClient::extract_folder_id(
                   "https://drive.google.com/drive/folders/1AbCdEf_987-xyz?usp=sharing") == "1AbCdEf_987-xyz");
    TEST_CHECK(avocado::GDriveClient::extract_folder_id(
                   "https://drive.google.com/open?id=99_Folder-ID&foo=bar") == "99_Folder-ID");
    TEST_CHECK(avocado::GDriveClient::extract_folder_id("  RAW_ID_123  ") == "RAW_ID_123");
    TEST_CHECK(avocado::GDriveClient::extract_folder_id("https://example.com?grid=BAD&id=GOOD123") == "GOOD123");

    MockHttpHal hal;
    std::string saved;
    int prog_hits = 0;
    TEST_CHECK(!avocado::GDriveClient::is_file_on_sd(tmp.str(), "Dune.epub"));
    TEST_CHECK(avocado::GDriveClient::download_file(
        hal, files[0], "KEY", "", tmp.str(), &saved, nullptr,
        [&](uint64_t dl, uint64_t tot) {
            if (dl > 0 && tot >= dl) ++prog_hits;
        }));
    TEST_CHECK(prog_hits >= 2 && fs::exists(saved));
    TEST_CHECK(avocado::GDriveClient::is_file_on_sd(tmp.str(), "Dune.epub"));
    TEST_CHECK(avocado::GDriveClient::local_path_for_file(tmp.str(), "Dune.epub") == saved);

    // Cancel cleans .part
    std::atomic<bool> cancel_now{true};
    std::string cancel_err;
    avocado::GDriveFile f_cancel{"f9", "Cancelled.epub", "application/epub+zip", 4096};
    TEST_CHECK(!avocado::GDriveClient::download_file(
        hal, f_cancel, "KEY", "", tmp.str(), nullptr, &cancel_err, nullptr, &cancel_now));
    TEST_CHECK(cancel_err == "Cancelled");
    TEST_CHECK(!fs::exists(tmp.path() / "books" / "Cancelled.epub"));
    TEST_CHECK(!fs::exists(tmp.path() / "books" / "Cancelled.epub.part"));

    // Invalid IDs / traversal names / native Google Workspace MIME must be rejected
    avocado::GDriveFile bad_id{"../../etc/passwd?x=1", "ok.epub", "application/epub+zip", 100};
    std::string err;
    TEST_CHECK(!avocado::GDriveClient::download_file(hal, bad_id, "KEY", "", tmp.str(), nullptr, &err));
    avocado::GDriveFile bad_name{"valid_ID-123", "..", "application/epub+zip", 100};
    TEST_CHECK(!avocado::GDriveClient::download_file(hal, bad_name, "KEY", "", tmp.str(), nullptr, &err));
    avocado::GDriveFile gdoc{"valid_ID-124", "Notes", "application/vnd.google-apps.document", 0};
    TEST_CHECK(!avocado::GDriveClient::download_file(hal, gdoc, "KEY", "", tmp.str(), nullptr, &err));
    // API key URL-encoding check
    hal.next_resp = {200, R"({"files":[{"id":"f5","name":"A&B.epub","mimeType":"application/epub+zip","size":"10"}]})", ""};
    std::vector<avocado::GDriveFile> listed;
    TEST_CHECK(avocado::GDriveClient::list_folder(hal, "1AbCdEf_987-xyz", "k+y/1=", "", listed));
    TEST_CHECK(listed.size() == 1 && hal.last_url.find("key=k%2By%2F1%3D") != std::string::npos);
    TEST_CHECK(avocado::GDriveClient::local_path_for_file(tmp.str(), "bad\x01name.epub").find('\x01') == std::string::npos);
}

int main() {
    TEST_CASE("kosync_md5_auth_push_pull", test_kosync_md5_auth_push_pull);
    TEST_CASE("gdrive_parser_routing_and_security", test_gdrive_parser_routing_and_security);
    return avocado::test::finish("test_kosync_gdrive");
}
