#include <arpa/inet.h>
#include <curl/curl.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>

#include <chrono>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <thread>

#include "avocado/core/avocado_util.h"
#include "avocado/engine/transfer/web_drop_server.h"
#include "tests/test_common.h"

namespace fs = std::filesystem;

namespace {

size_t write_cb(char* p, size_t s, size_t n, void* u) {
    static_cast<std::string*>(u)->append(p, s * n);
    return s * n;
}

// Raw loopback HTTP helper to test malformed framing / chunked / smuggling cases libcurl blocks.
std::string raw_http_send(uint16_t port, const std::string& raw_req) {
    int fd = ::socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) return "";
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(port);
    inet_pton(AF_INET, "127.0.0.1", &addr.sin_addr);
    if (::connect(fd, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) != 0) {
        ::close(fd);
        return "";
    }
    ::send(fd, raw_req.data(), raw_req.size(), 0);
    std::string resp;
    char buf[1024];
    for (;;) {
        ssize_t n = ::recv(fd, buf, sizeof(buf), 0);
        if (n <= 0) break;
        resp.append(buf, static_cast<size_t>(n));
    }
    ::close(fd);
    return resp;
}

}  // namespace

static void test_sanitize_filename_edge_cases() {
    avocado::WebDropServer srv;
    TEST_CHECK(srv.sanitize_filename("good\x01\x1f\x7f" "book.epub") == "goodbook.epub");
    std::string long_name(240, 'a');
    long_name += ".epub";
    std::string s2 = srv.sanitize_filename(long_name);
    TEST_CHECK(s2.size() <= 180 && s2.rfind(".epub") == s2.size() - 5);
    TEST_CHECK(srv.sanitize_filename("..").empty());
    TEST_CHECK(srv.sanitize_filename(".").empty());
    TEST_CHECK(srv.sanitize_filename("").empty());
}

static void test_live_web_drop_api_and_security() {
    avocado::test::TempDir tmp("avocado_test_webdrop");
    std::string cfg_k, cfg_v, up_dest, up_path, ota_path, api_seen;
    bool precached = false;

    avocado::WebDropServer srv;
    TEST_CHECK(srv.start(
        tmp.str(), 0,
        [&](const std::string& k, const std::string& v) { cfg_k = k; cfg_v = v; },
        [&](const std::string& dest, const std::string& path) { up_dest = dest; up_path = path; },
        []() { return std::string("{\"mode\":\"Full Mode\",\"battery\":90,\"books\":2}"); },
        [&]() { precached = true; },
        [&](const std::string& path, std::string& msg) {
            ota_path = path;
            msg = "OTA staged OK";
            return true;
        },
        nullptr,
        [&](const std::string& m, const std::string& tgt, const std::string& b,
            int& code, std::string& ctype, std::string& out_b) {
            if (tgt.rfind("/api/fs/", 0) == 0) return false;
            api_seen = m + ":" + tgt + ":" + b;
            code = 200;
            ctype = "application/json";
            out_b = "{\"ok\":true}";
            return true;
        }));

    TEST_CHECK(srv.auth_required() && srv.auth_token().size() == 6);
    TEST_CHECK(srv.url().find("?token=" + srv.auth_token()) != std::string::npos);
    TEST_CHECK(srv.base_url().find("token") == std::string::npos);

    const std::string base_url = "http://127.0.0.1:" + std::to_string(srv.port()) + "/";
    const std::string auth_hdr = "X-Avocado-Token: " + srv.auth_token();

    CURL* curl = curl_easy_init();
    TEST_CHECK(curl != nullptr);
    std::string resp;
    long code = 0;

    // Query-string ?token= must be rejected on /api/* endpoints (header/cookie only)
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, write_cb);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &resp);
    curl_easy_setopt(curl, CURLOPT_URL, (base_url + "api/status?token=" + srv.auth_token()).c_str());
    TEST_CHECK(curl_easy_perform(curl) == CURLE_OK);
    curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &code);
    TEST_CHECK(code == 401);

    // Unauthenticated API -> 401
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, write_cb);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &resp);
    curl_easy_setopt(curl, CURLOPT_URL, (base_url + "api/status").c_str());
    TEST_CHECK(curl_easy_perform(curl) == CURLE_OK);
    curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &code);
    TEST_CHECK(code == 401);

    // Wrong PIN header -> 401
    struct curl_slist* bad_hdrs = curl_slist_append(nullptr, "X-Avocado-Token: 000000");
    if (srv.auth_token() != "000000") {
        curl_easy_setopt(curl, CURLOPT_HTTPHEADER, bad_hdrs);
        resp.clear();
        TEST_CHECK(curl_easy_perform(curl) == CURLE_OK);
        curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &code);
        TEST_CHECK(code == 401);
    }
    curl_slist_free_all(bad_hdrs);

    // Chunked transfer encoding -> 501
    std::string chunked_resp = raw_http_send(
        srv.port(),
        "POST /upload?dest=books&name=x.txt HTTP/1.1\r\n"
        "Host: 127.0.0.1\r\n"
        "X-Avocado-Token: " + srv.auth_token() + "\r\n"
        "Transfer-Encoding: chunked\r\n\r\n0\r\n\r\n");
    TEST_CHECK(chunked_resp.find("501") != std::string::npos);

    // Authenticated requests via X-Avocado-Token
    struct curl_slist* tok_hdrs = curl_slist_append(nullptr, auth_hdr.c_str());
    curl_easy_setopt(curl, CURLOPT_HTTPHEADER, tok_hdrs);

    resp.clear();
    curl_easy_setopt(curl, CURLOPT_URL, srv.url().c_str());
    TEST_CHECK(curl_easy_perform(curl) == CURLE_OK);
    TEST_CHECK(resp.find("Avocado OS") != std::string::npos);

    resp.clear();
    curl_easy_setopt(curl, CURLOPT_URL, (base_url + "api/status").c_str());
    TEST_CHECK(curl_easy_perform(curl) == CURLE_OK);
    TEST_CHECK(resp.find("\"battery\":90") != std::string::npos);

    // Persistent paired token authorizes API calls cleanly without session 6-digit PIN, and can be revoked
    const std::string durable_tok = avocado::WebDropServer::mint_device_token();
    TEST_CHECK(durable_tok.size() == 32);
    srv.set_trusted_tokens({durable_tok});
    struct curl_slist* pair_hdrs = curl_slist_append(nullptr, ("X-Avocado-Token: " + durable_tok).c_str());
    curl_easy_setopt(curl, CURLOPT_HTTPHEADER, pair_hdrs);
    resp.clear();
    TEST_CHECK(curl_easy_perform(curl) == CURLE_OK);
    curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &code);
    TEST_CHECK(code == 200);
    srv.set_trusted_tokens({});
    resp.clear();
    TEST_CHECK(curl_easy_perform(curl) == CURLE_OK);
    curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &code);
    TEST_CHECK(code == 401);
    curl_easy_setopt(curl, CURLOPT_HTTPHEADER, tok_hdrs);
    curl_slist_free_all(pair_hdrs);

    // Valid TXT upload
    std::string payload = "Hello from Avocado OS phone manager!";
    curl_easy_setopt(curl, CURLOPT_URL, (base_url + "upload?dest=auto&name=UploadedTest.txt").c_str());
    curl_easy_setopt(curl, CURLOPT_POST, 1L);
    curl_easy_setopt(curl, CURLOPT_POSTFIELDS, payload.c_str());
    curl_easy_setopt(curl, CURLOPT_POSTFIELDSIZE, static_cast<long>(payload.size()));
    resp.clear();
    TEST_CHECK(curl_easy_perform(curl) == CURLE_OK);
    TEST_CHECK(fs::exists(tmp.path() / "books" / "UploadedTest.txt"));
    TEST_CHECK(srv.upload_count() == 1);
    TEST_CHECK(up_dest == "books" && up_path == (tmp.path() / "books" / "UploadedTest.txt").string());

    // Valid M3U8 upload
    std::string m3u_payload = "#EXTM3U\n001.mp3\n";
    curl_easy_setopt(curl, CURLOPT_URL, (base_url + "upload?dest=auto&name=chapter_list.m3u8").c_str());
    curl_easy_setopt(curl, CURLOPT_POSTFIELDS, m3u_payload.c_str());
    curl_easy_setopt(curl, CURLOPT_POSTFIELDSIZE, static_cast<long>(m3u_payload.size()));
    resp.clear();
    TEST_CHECK(curl_easy_perform(curl) == CURLE_OK);
    curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &code);
    TEST_CHECK(code == 200 && fs::exists(tmp.path() / "audiobooks" / "chapter_list.m3u8"));

    // Corrupt EPUB -> 422
    std::string bad_payload = "NOT_A_ZIP_FILE_AT_ALL";
    curl_easy_setopt(curl, CURLOPT_URL, (base_url + "upload?dest=auto&name=BadBook.epub").c_str());
    curl_easy_setopt(curl, CURLOPT_POSTFIELDS, bad_payload.c_str());
    curl_easy_setopt(curl, CURLOPT_POSTFIELDSIZE, static_cast<long>(bad_payload.size()));
    resp.clear();
    TEST_CHECK(curl_easy_perform(curl) == CURLE_OK);
    curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &code);
    TEST_CHECK(code == 422 && !fs::exists(tmp.path() / "books" / "BadBook.epub"));

    // /api/precache
    curl_easy_setopt(curl, CURLOPT_URL, (base_url + "api/precache").c_str());
    curl_easy_setopt(curl, CURLOPT_POSTFIELDS, "");
    curl_easy_setopt(curl, CURLOPT_POSTFIELDSIZE, 0L);
    resp.clear();
    TEST_CHECK(curl_easy_perform(curl) == CURLE_OK && precached);

    // /config GDrive folder ID + labeled + invalid
    curl_easy_setopt(curl, CURLOPT_URL, (base_url + "config?k=gdrive_folder_id&v=https%3A%2F%2Fdrive.google.com%2Fdrive%2Ffolders%2FFOLDER99%3Fusp%3Dsharing").c_str());
    TEST_CHECK(curl_easy_perform(curl) == CURLE_OK);
    TEST_CHECK(cfg_k == "gdrive_folder_id" && cfg_v == "FOLDER99");

    curl_easy_setopt(curl, CURLOPT_URL, (base_url + "config?k=gdrive_add_folder&v=Sci-Fi%7Chttps%3A%2F%2Fdrive.google.com%2Fdrive%2Ffolders%2FFOLDER88%3Fusp%3Dsharing").c_str());
    resp.clear();
    TEST_CHECK(curl_easy_perform(curl) == CURLE_OK);
    TEST_CHECK(cfg_k == "gdrive_add_folder" && cfg_v == "Sci-Fi|FOLDER88");

    curl_easy_setopt(curl, CURLOPT_URL, (base_url + "config?k=gdrive_add_folder&v=Bad%7C").c_str());
    resp.clear();
    TEST_CHECK(curl_easy_perform(curl) == CURLE_OK);
    curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &code);
    TEST_CHECK(code == 400);

    // /api/ota: reject non-0xE9, accept 0xE9
    std::string bad_ota(128, '\x00');
    curl_easy_setopt(curl, CURLOPT_URL, (base_url + "api/ota?name=avocado.bin").c_str());
    curl_easy_setopt(curl, CURLOPT_POSTFIELDS, bad_ota.data());
    curl_easy_setopt(curl, CURLOPT_POSTFIELDSIZE, static_cast<long>(bad_ota.size()));
    resp.clear();
    TEST_CHECK(curl_easy_perform(curl) == CURLE_OK);
    curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &code);
    TEST_CHECK(code == 422);

    std::string good_ota(256, '\x00');
    good_ota[0] = static_cast<char>(0xE9);
    curl_easy_setopt(curl, CURLOPT_POSTFIELDS, good_ota.data());
    curl_easy_setopt(curl, CURLOPT_POSTFIELDSIZE, static_cast<long>(good_ota.size()));
    resp.clear();
    TEST_CHECK(curl_easy_perform(curl) == CURLE_OK);
    curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &code);
    TEST_CHECK(code == 200 && !ota_path.empty() && fs::exists(ota_path));

    // /api/books
    curl_easy_setopt(curl, CURLOPT_HTTPGET, 1L);
    curl_easy_setopt(curl, CURLOPT_URL, (base_url + "api/books").c_str());
    resp.clear();
    TEST_CHECK(curl_easy_perform(curl) == CURLE_OK);
    TEST_CHECK(resp.find("UploadedTest.txt") != std::string::npos);

    // /api/fs CRUD + traversal blocking
    curl_easy_setopt(curl, CURLOPT_URL, (base_url + "api/fs/mkdir?root=books&dir=SciFi").c_str());
    curl_easy_setopt(curl, CURLOPT_POST, 1L);
    curl_easy_setopt(curl, CURLOPT_POSTFIELDS, "");
    curl_easy_setopt(curl, CURLOPT_POSTFIELDSIZE, 0L);
    resp.clear();
    TEST_CHECK(curl_easy_perform(curl) == CURLE_OK);
    curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &code);
    TEST_CHECK(code == 200 && fs::is_directory(tmp.path() / "books" / "SciFi"));

    std::string sub_pay = "subdir file body";
    curl_easy_setopt(curl, CURLOPT_URL, (base_url + "upload?dest=books&subdir=SciFi&name=SubBook.txt").c_str());
    curl_easy_setopt(curl, CURLOPT_POSTFIELDS, sub_pay.c_str());
    curl_easy_setopt(curl, CURLOPT_POSTFIELDSIZE, static_cast<long>(sub_pay.size()));
    resp.clear();
    TEST_CHECK(curl_easy_perform(curl) == CURLE_OK);
    TEST_CHECK(fs::exists(tmp.path() / "books" / "SciFi" / "SubBook.txt"));

    curl_easy_setopt(curl, CURLOPT_HTTPGET, 1L);
    curl_easy_setopt(curl, CURLOPT_URL, (base_url + "api/fs/list?root=books&dir=SciFi").c_str());
    resp.clear();
    TEST_CHECK(curl_easy_perform(curl) == CURLE_OK);
    TEST_CHECK(resp.find("SubBook.txt") != std::string::npos);

    curl_easy_setopt(curl, CURLOPT_URL, (base_url + "api/fs/download?root=books&path=SciFi%2FSubBook.txt").c_str());
    resp.clear();
    TEST_CHECK(curl_easy_perform(curl) == CURLE_OK && resp == sub_pay);

    curl_easy_setopt(curl, CURLOPT_URL, (base_url + "api/fs/move?root=books&src=SciFi%2FSubBook.txt&dst=SciFi%2FMoved.txt").c_str());
    curl_easy_setopt(curl, CURLOPT_POST, 1L);
    curl_easy_setopt(curl, CURLOPT_POSTFIELDS, "");
    curl_easy_setopt(curl, CURLOPT_POSTFIELDSIZE, 0L);
    resp.clear();
    TEST_CHECK(curl_easy_perform(curl) == CURLE_OK);
    TEST_CHECK(fs::exists(tmp.path() / "books" / "SciFi" / "Moved.txt"));

    // Colliding move target must return 409 Conflict instead of overwriting
    tmp.write_file("books/SciFi/TargetExists.txt", "keep");
    curl_easy_setopt(curl, CURLOPT_URL, (base_url + "api/fs/move?root=books&src=SciFi%2FMoved.txt&dst=SciFi%2FTargetExists.txt").c_str());
    resp.clear();
    TEST_CHECK(curl_easy_perform(curl) == CURLE_OK);
    curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &code);
    TEST_CHECK(code == 409 && fs::exists(tmp.path() / "books" / "SciFi" / "Moved.txt"));

    // Plugin install requires valid SHA-256 and rejects missing or mismatched checksums
    std::string plugin_elf = "\x7f" "ELF" + std::string(64, 'P');
    const std::string wrong_sha(64, '0');
    std::string no_sha_plug = raw_http_send(
        srv.port(),
        "POST /api/plugins/install?id=testplug HTTP/1.1\r\nHost: 127.0.0.1\r\nConnection: close\r\n"
        "X-Avocado-Token: " + srv.auth_token() + "\r\nContent-Length: " +
        std::to_string(plugin_elf.size()) + "\r\n\r\n" + plugin_elf);
    TEST_CHECK(no_sha_plug.find("422") != std::string::npos);

    std::string bad_sha_plug = raw_http_send(
        srv.port(),
        "POST /api/plugins/install?id=testplug HTTP/1.1\r\nHost: 127.0.0.1\r\nConnection: close\r\n"
        "X-Avocado-Token: " + srv.auth_token() + "\r\nX-Avocado-Sha256: " + wrong_sha +
        "\r\nContent-Length: " + std::to_string(plugin_elf.size()) + "\r\n\r\n" + plugin_elf);
    TEST_CHECK(bad_sha_plug.find("422") != std::string::npos);

    std::string good_sha_plug = raw_http_send(
        srv.port(),
        "POST /api/plugins/install?id=testplug HTTP/1.1\r\nHost: 127.0.0.1\r\nConnection: close\r\n"
        "X-Avocado-Token: " + srv.auth_token() + "\r\nX-Avocado-Sha256: " +
        avocado::sha256_bytes(plugin_elf.data(), plugin_elf.size()) +
        "\r\nContent-Length: " + std::to_string(plugin_elf.size()) + "\r\n\r\n" + plugin_elf);
    TEST_CHECK(good_sha_plug.find("200") != std::string::npos);

    // Cookie-authenticated mutation must block cross-site Origin AND missing Origin/Referer
    std::string csrf_resp = raw_http_send(
        srv.port(),
        "POST /api/precache HTTP/1.1\r\nHost: 127.0.0.1\r\nConnection: close\r\n"
        "Cookie: avocado_token=" + srv.auth_token() + "\r\n"
        "Origin: http://evil.example\r\nContent-Length: 0\r\n\r\n");
    TEST_CHECK(csrf_resp.find("403") != std::string::npos);

    std::string csrf_no_hdr_resp = raw_http_send(
        srv.port(),
        "POST /api/precache HTTP/1.1\r\nHost: 127.0.0.1\r\nConnection: close\r\n"
        "Cookie: avocado_token=" + srv.auth_token() + "\r\n"
        "Content-Length: 0\r\n\r\n");
    TEST_CHECK(csrf_no_hdr_resp.find("403") != std::string::npos);

    // Bad SHA-256 on /api/ota must return 422 before committing
    std::string sha_ota = std::string(1, '\xE9') + std::string(128, 'A');
    const std::string bad_sha = "0000000000000000000000000000000000000000000000000000000000000000";
    std::string bad_sha_resp = raw_http_send(
        srv.port(),
        "POST /api/ota?name=badsha.bin HTTP/1.1\r\nHost: 127.0.0.1\r\n"
        "X-Avocado-Token: " + srv.auth_token() + "\r\nX-Avocado-Sha256: " + bad_sha +
        "\r\nContent-Length: " + std::to_string(sha_ota.size()) + "\r\n\r\n" + sha_ota);
    TEST_CHECK(bad_sha_resp.find("422") != std::string::npos);

    // Malformed sha256 query param must also be rejected cleanly
    std::string bad_qsha_resp = raw_http_send(
        srv.port(),
        "POST /api/ota?name=badq.bin&sha256=not_hex HTTP/1.1\r\nHost: 127.0.0.1\r\n"
        "X-Avocado-Token: " + srv.auth_token() +
        "\r\nContent-Length: " + std::to_string(sha_ota.size()) + "\r\n\r\n" + sha_ota);
    TEST_CHECK(bad_qsha_resp.find("400") != std::string::npos || bad_qsha_resp.find("422") != std::string::npos);

    // Traversal attempts (encoded slash & backslash) must be rejected
    curl_easy_setopt(curl, CURLOPT_HTTPGET, 1L);
    for (const char* bad_p : {"..%2F..%2Fetc%2Fpasswd", "..%5C..%5Cetc%5Cpasswd"}) {
        curl_easy_setopt(curl, CURLOPT_URL, (base_url + "api/fs/download?root=books&path=" + bad_p).c_str());
        resp.clear();
        TEST_CHECK(curl_easy_perform(curl) == CURLE_OK);
        curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &code);
        TEST_CHECK(code == 400 || code == 403 || code == 404);
    }

    curl_easy_setopt(curl, CURLOPT_URL, (base_url + "api/fs/delete?root=books&path=SciFi%2FMoved.txt").c_str());
    curl_easy_setopt(curl, CURLOPT_POST, 1L);
    curl_easy_setopt(curl, CURLOPT_POSTFIELDS, "");
    curl_easy_setopt(curl, CURLOPT_POSTFIELDSIZE, 0L);
    resp.clear();
    TEST_CHECK(curl_easy_perform(curl) == CURLE_OK);
    TEST_CHECK(!fs::exists(tmp.path() / "books" / "SciFi" / "Moved.txt"));

    // /api/logs tail-seek (>12 KB log only returns tail marker, never whole prefix)
    tmp.write_file("metalio/e-ink/settings/avocado.log",
                   std::string("OLD_PREFIX\n") + std::string(12000, 'X') + "\nDIAG_MARKER_V085\n");
    curl_easy_setopt(curl, CURLOPT_HTTPGET, 1L);
    curl_easy_setopt(curl, CURLOPT_URL, (base_url + "api/logs").c_str());
    resp.clear();
    TEST_CHECK(curl_easy_perform(curl) == CURLE_OK);
    TEST_CHECK(resp.find("DIAG_MARKER_V085") != std::string::npos);
    TEST_CHECK(resp.find("OLD_PREFIX") == std::string::npos);

    // Companion API routing
    std::string cat_tsv = "Dune.epub\tDune\tDune\t1\tSci-Fi\n";
    curl_easy_setopt(curl, CURLOPT_URL, (base_url + "api/categories").c_str());
    curl_easy_setopt(curl, CURLOPT_POST, 1L);
    curl_easy_setopt(curl, CURLOPT_POSTFIELDS, cat_tsv.c_str());
    curl_easy_setopt(curl, CURLOPT_POSTFIELDSIZE, static_cast<long>(cat_tsv.size()));
    resp.clear();
    TEST_CHECK(curl_easy_perform(curl) == CURLE_OK && resp == "{\"ok\":true}");
    TEST_CHECK(api_seen.rfind("POST:/api/categories:", 0) == 0);
    TEST_CHECK(api_seen.find("Dune.epub\tDune") != std::string::npos);

    curl_slist_free_all(tok_hdrs);
    curl_easy_cleanup(curl);
    srv.stop();
}

static void test_security_headers_and_rate_limit() {
    avocado::WebDropServer srv;
    TEST_CHECK(srv.sanitize_filename("evil\";name=x.epub") == "evilname=x.epub");
    TEST_CHECK(srv.sanitize_rel_subpath("/sdcard/books/../../etc/passwd") == "sdcard/books/etc/passwd");

    avocado::test::TempDir tmp("web_drop_sec");
    fs::create_directories(tmp.path() / "books" / "SciFi");
    tmp.write_file("books/SciFi/Dune.txt", "hi");
    TEST_CHECK(srv.start(tmp.path().string(), 0, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, true));
    const std::string base_url = "http://127.0.0.1:" + std::to_string(srv.port()) + "/";

    // Subdirectory listing skips recursive all_folders scan by default
    std::string list_resp = raw_http_send(
        srv.port(),
        "GET /api/fs/list?root=books&dir=SciFi HTTP/1.1\r\nHost: 127.0.0.1\r\nX-Avocado-Token: " +
            srv.auth_token() + "\r\n\r\n");
    TEST_CHECK(list_resp.find("\"all_folders\":[]") != std::string::npos);

    // 5 failed auth attempts trigger 429 lockout
    for (int i = 0; i < 5; ++i) {
        std::string r = raw_http_send(
            srv.port(),
            "GET /api/status HTTP/1.1\r\nHost: 127.0.0.1\r\nX-Avocado-Token: 999999\r\n\r\n");
        if (srv.auth_token() != "999999") {
            TEST_CHECK(r.find("401") != std::string::npos);
        }
    }
    if (srv.auth_token() != "999999") {
        std::string locked = raw_http_send(
            srv.port(),
            "GET /api/status HTTP/1.1\r\nHost: 127.0.0.1\r\nX-Avocado-Token: 999999\r\n\r\n");
        TEST_CHECK(locked.find("429") != std::string::npos);
    }
    srv.stop();

    // Restart must reset lockout counters and rate-limit GET /?token=... too
    TEST_CHECK(srv.start(tmp.path().string(), 0, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, true));
    for (int i = 0; i < 5; ++i) {
        std::string r = raw_http_send(
            srv.port(),
            "GET /?token=888888 HTTP/1.1\r\nHost: 127.0.0.1\r\n\r\n");
        if (srv.auth_token() != "888888") {
            TEST_CHECK(r.find("401") != std::string::npos);
        }
    }
    if (srv.auth_token() != "888888") {
        std::string locked_root = raw_http_send(
            srv.port(),
            "GET /?token=888888 HTTP/1.1\r\nHost: 127.0.0.1\r\n\r\n");
        TEST_CHECK(locked_root.find("429") != std::string::npos);
    }
    srv.stop();
}

static void test_cooperative_stop_abort_and_manifest() {
    avocado::WebDropServer srv;
    avocado::test::TempDir tmp("web_drop_stop");
    fs::create_directories(tmp.path() / "books");
    auto on_api = [](const std::string& method, const std::string& target, const std::string&,
                     int& out_code, std::string& out_ctype, std::string& out_body) -> bool {
        if (method == "GET" && target == "/api/sync/manifest") {
            out_code = 200;
            out_ctype = "text/tab-separated-values; charset=utf-8";
            out_body = "# v5\nDune.epub\t1111222233334444\t1024\t1700000000\t42\t3\t1\t0\t120\t1700000100\t2\t1\tSci-Fi\n";
            return true;
        }
        return false;
    };
    TEST_CHECK(srv.start(tmp.path().string(), 0, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, on_api, true));
    TEST_CHECK(srv.is_running());

    // 1. /api/sync/manifest returns TSV cleanly
    std::string man_resp = raw_http_send(
        srv.port(),
        "GET /api/sync/manifest HTTP/1.1\r\nHost: 127.0.0.1\r\nConnection: close\r\nX-Avocado-Token: " +
            srv.auth_token() + "\r\n\r\n");
    TEST_CHECK(man_resp.find("200 OK") != std::string::npos);
    TEST_CHECK(man_resp.find("Dune.epub\t1111222233334444") != std::string::npos);

    // 2. Cooperative stop aborts a stalled HTTP body reader rapidly (< 500 ms instead of waiting seconds for timeout)
    int stalled_fd = ::socket(AF_INET, SOCK_STREAM, 0);
    TEST_CHECK(stalled_fd >= 0);
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(srv.port());
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    TEST_CHECK(::connect(stalled_fd, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) == 0);
    std::string partial_post =
        "POST /upload?name=slow.epub HTTP/1.1\r\nHost: 127.0.0.1\r\n"
        "X-Avocado-Token: " + srv.auth_token() + "\r\nContent-Length: 65536\r\n\r\n";
    ssize_t sent = ::send(stalled_fd, partial_post.data(), partial_post.size(), 0);
    TEST_CHECK(sent == static_cast<ssize_t>(partial_post.size()));
    std::this_thread::sleep_for(std::chrono::milliseconds(30));

    auto t0 = std::chrono::steady_clock::now();
    srv.request_stop();
    srv.stop();
    auto elapsed_ms = std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now() - t0).count();
    ::close(stalled_fd);
    TEST_CHECK(!srv.is_running());
    TEST_CHECK(elapsed_ms < 500);

    // 3. Cooperative stop also aborts a stalled pre-header client AND partial /api/ota upload rapidly
    TEST_CHECK(srv.start(tmp.path().string(), 0, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, on_api, true));
    addr.sin_port = htons(srv.port());
    int prehdr_fd = ::socket(AF_INET, SOCK_STREAM, 0);
    TEST_CHECK(prehdr_fd >= 0);
    TEST_CHECK(::connect(prehdr_fd, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) == 0);
    const char* half_hdr = "GET /api/status HT";
    TEST_CHECK(::send(prehdr_fd, half_hdr, std::strlen(half_hdr), 0) == static_cast<ssize_t>(std::strlen(half_hdr)));
    std::this_thread::sleep_for(std::chrono::milliseconds(30));

    auto t1 = std::chrono::steady_clock::now();
    srv.request_stop();
    srv.stop();
    auto prehdr_ms = std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now() - t1).count();
    ::close(prehdr_fd);
    TEST_CHECK(!srv.is_running() && prehdr_ms < 500);

    TEST_CHECK(srv.start(tmp.path().string(), 0, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, on_api, true));
    addr.sin_port = htons(srv.port());
    int ota_fd = ::socket(AF_INET, SOCK_STREAM, 0);
    TEST_CHECK(ota_fd >= 0);
    TEST_CHECK(::connect(ota_fd, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) == 0);
    std::string partial_ota =
        "POST /api/ota?name=fw.bin HTTP/1.1\r\nHost: 127.0.0.1\r\n"
        "X-Avocado-Token: " + srv.auth_token() + "\r\nContent-Length: 131072\r\n\r\n";
    TEST_CHECK(::send(ota_fd, partial_ota.data(), partial_ota.size(), 0) == static_cast<ssize_t>(partial_ota.size()));
    std::this_thread::sleep_for(std::chrono::milliseconds(30));

    auto t2 = std::chrono::steady_clock::now();
    srv.request_stop();
    srv.stop();
    auto ota_ms = std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now() - t2).count();
    ::close(ota_fd);
    TEST_CHECK(!srv.is_running() && ota_ms < 500);

    // 4. Strict uint64_t Content-Length parsing rejects 2^32 + 64 wraparound & non-digit suffixes with 413
    TEST_CHECK(srv.start(tmp.path().string(), 0, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, on_api, true));
    addr.sin_port = htons(srv.port());
    for (const char* bad_cl : {"4294967360", "100abc"}) {
        int fd = ::socket(AF_INET, SOCK_STREAM, 0);
        TEST_CHECK(fd >= 0);
        TEST_CHECK(::connect(fd, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) == 0);
        std::string req =
            "POST /upload?dest=books&name=bad.txt HTTP/1.1\r\nHost: 127.0.0.1\r\n"
            "X-Avocado-Token: " + srv.auth_token() + "\r\nContent-Length: " + bad_cl + "\r\n\r\n";
        TEST_CHECK(::send(fd, req.data(), req.size(), 0) == static_cast<ssize_t>(req.size()));
        char rbuf[256] = {};
        ssize_t n = ::recv(fd, rbuf, sizeof(rbuf) - 1, 0);
        ::close(fd);
        TEST_CHECK(n > 0 && std::strstr(rbuf, "413 Payload Too Large") != nullptr);
    }
    srv.stop();
}

int main() {
    TEST_CASE("sanitize_filename_edge_cases", test_sanitize_filename_edge_cases);
    TEST_CASE("live_web_drop_api_and_security", test_live_web_drop_api_and_security);
    TEST_CASE("security_headers_and_rate_limit", test_security_headers_and_rate_limit);
    TEST_CASE("cooperative_stop_abort_and_manifest", test_cooperative_stop_abort_and_manifest);
    return avocado::test::finish("test_web_drop");
}
