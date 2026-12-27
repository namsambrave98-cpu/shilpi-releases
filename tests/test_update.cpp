#include <doctest.h>

#include <akriti/ai/update.hpp>

using namespace ak::ai;

TEST_CASE("update: version order") {
  CHECK(newerVersion("0.2.0", "0.1.9"));
  CHECK(newerVersion("0.10.0", "0.9.1"));
  CHECK(newerVersion("1.0", "0.99.99"));
  CHECK_FALSE(newerVersion("0.1.0", "0.1.0"));
  CHECK_FALSE(newerVersion("0.1", "0.1.0"));
  CHECK_FALSE(newerVersion("0.0.9", "0.1.0"));
  CHECK_FALSE(newerVersion("2.0-beta", "0.1.0"));
  CHECK_FALSE(newerVersion("", "0.1.0"));
  CHECK_FALSE(newerVersion("..\\..\\x", "0.1.0"));
}

TEST_CASE("update: checksum is SHA-256") {
  CHECK(sha256Hex("") == "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");
  CHECK(sha256Hex("abc") == "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
  CHECK(sha256Hex(std::string(1000000, 'a')) == "cdc76e5c9914fb9281a1c7e284d73e67f1809a48a497200e046d39ccc7112cd0");
  CHECK(sha256Hex(std::string(56, 'a')) == "b35439a4ac6f0948b6d6f9e3c6af0f5f590ce20f1bde7090ef7970686ec6738a");
}

TEST_CASE("update: only a safe, complete update list is used") {
  UpdateInfo u;
  std::string why;
  const std::string sum(64, 'a');
  auto list = [&](const std::string& version, const std::string& url, const std::string& sha) {
    return "{\"version\":\"" + version + "\",\"url\":\"" + url + "\",\"sha256\":\"" + sha + "\",\"size\":5,\"notes\":\"n\"}";
  };
  CHECK(readManifest(list("0.2.0", "https://example.com/s.exe", sum), u, why));
  CHECK(u.version == "0.2.0");
  CHECK(u.size == 5);
  CHECK(readManifest(list("0.2.0", "http://127.0.0.1:8000/s.exe", sum), u, why));
  CHECK_FALSE(readManifest(list("0.2.0", "http://example.com/s.exe", sum), u, why));
  CHECK_FALSE(readManifest(list("0.2.0", "file:///C:/s.exe", sum), u, why));
  CHECK_FALSE(readManifest(list("0.2.0", "https://good.com@evil.com/s.exe", sum), u, why));
  CHECK_FALSE(readManifest(list("../0.2.0", "https://example.com/s.exe", sum), u, why));
  CHECK_FALSE(readManifest(list("0.2.0", "https://example.com/s.exe", "abc"), u, why));
  CHECK_FALSE(readManifest("not json", u, why));
  CHECK_FALSE(readManifest("[1,2]", u, why));
  CHECK_FALSE(readManifest("{\"version\":2}", u, why));
  // A setup carries BIM: well past the 128 MB that other answers stop at.
  auto sized = [&](const std::string& size) {
    return "{\"version\":\"0.7.0\",\"url\":\"https://example.com/s.exe\",\"sha256\":\"" + sum + "\",\"size\":" + size + "}";
  };
  CHECK(readManifest(sized("170000000"), u, why));
  CHECK_FALSE(readManifest(sized("600000000"), u, why));
}
