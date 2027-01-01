#include <string>

#include "avocado/core/avocado_util.h"
#include "tests/test_common.h"

static void test_json_escape_and_roundtrip() {
    TEST_CHECK(avocado::json_escape("") == "");
    TEST_CHECK(avocado::json_escape("plain text") == "plain text");
    TEST_CHECK(avocado::json_escape("a\"b\\c\nd\re\tf") == "a\\\"b\\\\c\\nd\\re\\tf");

    std::string ctrl;
    ctrl.push_back('\x01');
    ctrl.push_back('\x1f');
    std::string esc = avocado::json_escape(ctrl);
    TEST_CHECK(esc == "\\u0001\\u001f");

    // UTF-8 multibyte text passes through intact
    std::string bn = "বাংলা ও العربية";
    TEST_CHECK(avocado::json_escape(bn) == bn);
}

static void test_json_extract_edge_cases() {
    // Escaped quotes, embedded fake key inside string, nested object before target key
    const std::string doc =
        R"({"meta":{"vcom_mv":-2400},"msg":"hello \"world\" \"vcom_mv\": -1200","vcom_mv":-1650,"pct":0.75,"big":1735000000})";

    std::string msg;
    TEST_CHECK(avocado::json_extract_str(doc, "msg", msg));
    TEST_CHECK(msg == "hello \"world\" \"vcom_mv\": -1200");

    int vcom = 0;
    TEST_CHECK(avocado::json_extract_int(doc, "vcom_mv", vcom));
    TEST_CHECK(vcom == -1650);

    float pct = 0.0f;
    TEST_CHECK(avocado::json_extract_float(doc, "pct", pct));
    TEST_CHECK(pct > 0.74f && pct < 0.76f);

    uint64_t big = 0;
    TEST_CHECK(avocado::json_extract_u64(doc, "big", big));
    TEST_CHECK(big == 1735000000ull);

    // Missing key & malformed values must return false without UB
    TEST_CHECK(!avocado::json_extract_str(doc, "missing", msg));
    TEST_CHECK(!avocado::json_extract_int(R"({"x":"not_a_num"})", "x", vcom));
    TEST_CHECK(!avocado::json_extract_int(R"({"x":99999999999999999999999999999})", "x", vcom));
    TEST_CHECK(!avocado::json_extract_u64(R"({"x":-5})", "x", big));

    // Prefix collision: "id" must NOT match "grid"
    TEST_CHECK(!avocado::json_extract_str(R"({"grid":"BAD"})", "id", msg));

    // Unicode surrogate-free \u escape decoding
    std::string u;
    TEST_CHECK(avocado::json_extract_str(R"({"s":"A\u0042C\u000aD"})", "s", u));
    TEST_CHECK(u == "ABC\nD");

    // Unterminated string returns false cleanly
    TEST_CHECK(!avocado::json_extract_str(R"({"s":"unterminated)", "s", u));
}

static void test_url_and_path_helpers() {
    const std::string raw = "Hello World! বাংলা /a?b=1&c=2%20";
    std::string enc = avocado::url_encode(raw);
    TEST_CHECK(enc.find(' ') == std::string::npos);
    TEST_CHECK(enc.find('&') == std::string::npos);
    TEST_CHECK(avocado::url_decode(enc) == raw);

    // '+' decoding & truncated % sequences must never read out of bounds
    TEST_CHECK(avocado::url_decode("a+b%21") == "a b!");
    TEST_CHECK(avocado::url_decode("bad%2") == "bad%2");
    TEST_CHECK(avocado::url_decode("end%") == "end%");
    TEST_CHECK(avocado::url_decode("hex%ZZ") == "hex%ZZ");

    // media_rel_key separates subfolders and normalizes slashes
    TEST_CHECK(avocado::media_rel_key("/sdcard/books/A/01.epub") !=
               avocado::media_rel_key("/sdcard/books/B/01.epub"));
    TEST_CHECK(avocado::media_rel_key("/sdcard/books/SciFi/Dune.epub") ==
               avocado::media_rel_key("C:\\books\\SciFi\\Dune.epub"));
    TEST_CHECK(avocado::media_rel_key("/sdcard/books/Classics/books/Dune.epub") == "Classics/books/Dune.epub");
    TEST_CHECK(avocado::media_rel_key("/sdcard/audiobooks/Ch1/01.mp3") !=
               avocado::media_rel_key("/sdcard/audiobooks/Ch2/01.mp3"));

    // strip_trailing_cr
    TEST_CHECK(avocado::strip_trailing_cr("value\r") == "value");
    TEST_CHECK(avocado::strip_trailing_cr("value") == "value");
    TEST_CHECK(avocado::strip_trailing_cr("").empty());
}

static void test_sha256_vectors() {
    TEST_CHECK(avocado::sha256_bytes("", 0) ==
               "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");
    TEST_CHECK(avocado::sha256_bytes("abc", 3) ==
               "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
    avocado::test::TempDir tmp("avocado_sha");
    const std::string p = (tmp.path() / "sample.bin").string();
    tmp.write_file("sample.bin", "abc");
    TEST_CHECK(avocado::sha256_file(p) ==
               "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
}

static void test_http_redirect_and_bt_uart_helpers() {
    TEST_CHECK(avocado::is_http_or_https_url("https://sync.koreader.rocks/users/auth"));
    TEST_CHECK(avocado::is_http_or_https_url("http://192.168.1.10:8080/"));
    TEST_CHECK(!avocado::is_http_or_https_url("file:///etc/passwd"));
    TEST_CHECK(!avocado::is_http_or_https_url("ftp://example.com/a"));

    const std::string orig = avocado::http_url_origin_host("https://Api.GoogleApis.com:443/drive/v3/files");
    TEST_CHECK(orig == "api.googleapis.com");
    TEST_CHECK(!avocado::should_strip_headers_on_redirect(orig, "https://api.googleapis.com/upload"));
    TEST_CHECK(avocado::should_strip_headers_on_redirect(orig, "https://evil.example.org/steal"));
    TEST_CHECK(avocado::is_sensitive_http_header("Authorization"));
    TEST_CHECK(avocado::is_sensitive_http_header("x-auth-key"));
    TEST_CHECK(avocado::is_sensitive_http_header("X-Auth-User"));
    TEST_CHECK(avocado::is_sensitive_http_header("Cookie"));
    TEST_CHECK(!avocado::is_sensitive_http_header("Accept"));

    auto ev = avocado::parse_bt_uart_line("AT+BT:aa11bb22cc33, QCY MeloBuds");
    TEST_CHECK(ev.kind == avocado::BtUartEventKind::DeviceFound);
    TEST_CHECK(ev.addr == "AA11BB22CC33");
    TEST_CHECK(ev.name == "QCY MeloBuds");

    // Device names containing CONNECTED must still parse as DeviceFound rather than Connected
    auto ev_tricky = avocado::parse_bt_uart_line("AT+BT:112233445566CONNECTED Speaker");
    TEST_CHECK(ev_tricky.kind == avocado::BtUartEventKind::DeviceFound);

    TEST_CHECK(avocado::parse_bt_uart_line("UNCONNECTED").kind == avocado::BtUartEventKind::None);
    TEST_CHECK(avocado::parse_bt_uart_line("NOT CONNECTED").kind == avocado::BtUartEventKind::None);
    TEST_CHECK(avocado::parse_bt_uart_line("A2DP DISCONNECTED").kind == avocado::BtUartEventKind::Disconnected);
    TEST_CHECK(avocado::parse_bt_uart_line("CONNECT SUCCESS").kind == avocado::BtUartEventKind::Connected);
    TEST_CHECK(avocado::parse_bt_uart_line("CONNECT FAIL").kind == avocado::BtUartEventKind::ConnectFailed);
    TEST_CHECK(avocado::parse_bt_uart_line("SET MODE 2").kind == avocado::BtUartEventKind::Mode2Ready);

    // HTTPS downgrade detection, constant-time hex compare, and nested JSON object walker
    TEST_CHECK(avocado::should_block_https_downgrade("https://github.com/a.bin", "http://mirror.example/a.bin"));
    TEST_CHECK(!avocado::should_block_https_downgrade("https://github.com/a.bin", "https://objects.githubusercontent.com/a.bin"));
    TEST_CHECK(!avocado::should_block_https_downgrade("http://192.168.1.5/a", "http://192.168.1.5/b"));
    const std::string h = "BA7816BF8F01CFEA414140DE5DAE2223B00361A396177A9CB410FF61F20015AD";
    const std::string h_low = "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad";
    TEST_CHECK(avocado::is_valid_sha256_hex(h));
    TEST_CHECK(avocado::ct_equal_hex(h, h_low));
    TEST_CHECK(!avocado::is_valid_sha256_hex("zzzz"));
    TEST_CHECK(!avocado::ct_equal_hex(h_low, "ca7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad"));

    const std::string nested = R"({"items":[{"id":"a","meta":{"x":1},"note":"brace } in str"},{"id":"b"}]})";
    size_t arr = nested.find('[');
    std::vector<std::string> ids;
    avocado::json_for_each_object(nested, arr + 1, [&](std::string_view sv) {
        std::string id;
        avocado::json_extract_str(std::string(sv), "id", id);
        ids.push_back(std::move(id));
    });
    TEST_CHECK(ids.size() == 2 && ids[0] == "a" && ids[1] == "b");

    // GitHub /releases/latest JSON with nested uploader:{} between name and browser_download_url
    const std::string gh_rel =
        R"({"tag_name":"v0.8.62","assets":[{"id":1,"name":"avocado-app-v0.8.62.bin","uploader":{"login":"fiamanillah","id":1},"browser_download_url":"https://github.com/fiamanillah/avocado-os/releases/download/v0.8.62/avocado-app-v0.8.62.bin"}]})";
    std::string gh_tag, gh_url;
    TEST_CHECK(avocado::extract_github_ota_release(gh_rel, gh_tag, gh_url));
    TEST_CHECK(gh_tag == "v0.8.62");
    TEST_CHECK(gh_url == "https://github.com/fiamanillah/avocado-os/releases/download/v0.8.62/avocado-app-v0.8.62.bin");
}

int main() {
    TEST_CASE("json_escape_and_roundtrip", test_json_escape_and_roundtrip);
    TEST_CASE("json_extract_edge_cases", test_json_extract_edge_cases);
    TEST_CASE("url_and_path_helpers", test_url_and_path_helpers);
    TEST_CASE("sha256_vectors", test_sha256_vectors);
    TEST_CASE("http_redirect_and_bt_uart_helpers", test_http_redirect_and_bt_uart_helpers);
    return avocado::test::finish("test_util_security");
}
