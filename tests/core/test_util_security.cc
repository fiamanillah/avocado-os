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

int main() {
    TEST_CASE("json_escape_and_roundtrip", test_json_escape_and_roundtrip);
    TEST_CASE("json_extract_edge_cases", test_json_extract_edge_cases);
    TEST_CASE("url_and_path_helpers", test_url_and_path_helpers);
    TEST_CASE("sha256_vectors", test_sha256_vectors);
    return avocado::test::finish("test_util_security");
}
