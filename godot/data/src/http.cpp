#include "ow/data.hpp"

#include <curl/curl.h>
#include <zstd.h>

#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>

namespace ow {

std::string join_path(const std::string& a, const std::string& b) {
  if (a.empty()) return b;
  if (b.empty()) return a;
  if (a.back() == '/') return a + b;
  return a + "/" + b;
}

bool ensure_dir(const std::string& path) {
  if (path.empty()) return false;
  std::string cur;
  std::size_t i = 0;
  if (path[0] == '/') {
    cur = "/";
    i = 1;
  }
  while (i <= path.size()) {
    std::size_t j = path.find('/', i);
    if (j == std::string::npos) j = path.size();
    std::string part = path.substr(i, j - i);
    if (!part.empty()) {
      if (cur.empty() || cur == "/")
        cur += part;
      else
        cur += "/" + part;
      if (mkdir(cur.c_str(), 0755) != 0 && errno != EEXIST) return false;
    }
    i = j + 1;
  }
  return true;
}

bool read_file(const std::string& path, std::vector<std::uint8_t>& out) {
  FILE* f = std::fopen(path.c_str(), "rb");
  if (!f) return false;
  if (std::fseek(f, 0, SEEK_END) != 0) {
    std::fclose(f);
    return false;
  }
  long n = std::ftell(f);
  if (n < 0) {
    std::fclose(f);
    return false;
  }
  std::fseek(f, 0, SEEK_SET);
  out.resize(static_cast<std::size_t>(n));
  bool ok = n == 0 || std::fread(out.data(), 1, out.size(), f) == out.size();
  std::fclose(f);
  return ok;
}

bool write_file_atomic(const std::string& path, const void* data, std::size_t size) {
  std::string tmp = path + ".tmp" + std::to_string(static_cast<long>(getpid()));
  FILE* f = std::fopen(tmp.c_str(), "wb");
  if (!f) return false;
  bool ok = size == 0 || std::fwrite(data, 1, size, f) == size;
  if (std::fclose(f) != 0) ok = false;
  if (!ok) {
    std::remove(tmp.c_str());
    return false;
  }
  if (std::rename(tmp.c_str(), path.c_str()) != 0) {
    std::remove(tmp.c_str());
    return false;
  }
  return true;
}

bool zstd_compress(const void* data, std::size_t size, std::vector<std::uint8_t>& out) {
  std::size_t bound = ZSTD_compressBound(size);
  out.resize(bound);
  std::size_t n = ZSTD_compress(out.data(), out.size(), data, size, 6);
  if (ZSTD_isError(n)) {
    out.clear();
    return false;
  }
  out.resize(n);
  return true;
}

bool zstd_decompress(const void* data, std::size_t size, std::vector<std::uint8_t>& out) {
  if (size < 4) return false;
  unsigned long long want = ZSTD_getFrameContentSize(data, size);
  if (want == ZSTD_CONTENTSIZE_ERROR || want == ZSTD_CONTENTSIZE_UNKNOWN) return false;
  // A corrupt cache file must not make us try to allocate gigabytes.
  if (want > 512ULL * 1024 * 1024) return false;
  out.resize(static_cast<std::size_t>(want));
  std::size_t n = ZSTD_decompress(out.data(), out.size(), data, size);
  if (ZSTD_isError(n)) {
    out.clear();
    return false;
  }
  out.resize(n);
  return true;
}

static std::size_t write_cb(char* ptr, std::size_t size, std::size_t nmemb, void* userdata) {
  auto* body = static_cast<std::string*>(userdata);
  body->append(ptr, size * nmemb);
  return size * nmemb;
}

static std::size_t write_vec_cb(char* ptr, std::size_t size, std::size_t nmemb, void* userdata) {
  auto* out = static_cast<std::vector<std::uint8_t>*>(userdata);
  std::size_t n = size * nmemb;
  out->insert(out->end(), reinterpret_cast<std::uint8_t*>(ptr),
              reinterpret_cast<std::uint8_t*>(ptr) + n);
  return n;
}

static void global_init_once() {
  static bool done = [] {
    curl_global_init(CURL_GLOBAL_DEFAULT);
    return true;
  }();
  (void)done;
}

HttpResponse http_post(const std::string& url, const std::string& body,
                       const std::string& content_type, const std::string& user_agent,
                       int connect_timeout_s, int timeout_s) {
  global_init_once();
  HttpResponse r;
  CURL* c = curl_easy_init();
  if (!c) {
    r.error = "curl init failed";
    return r;
  }
  struct curl_slist* hdr = nullptr;
  if (!content_type.empty()) hdr = curl_slist_append(hdr, ("Content-Type: " + content_type).c_str());
  curl_easy_setopt(c, CURLOPT_URL, url.c_str());
  curl_easy_setopt(c, CURLOPT_POST, 1L);
  curl_easy_setopt(c, CURLOPT_POSTFIELDS, body.c_str());
  curl_easy_setopt(c, CURLOPT_POSTFIELDSIZE, static_cast<long>(body.size()));
  curl_easy_setopt(c, CURLOPT_HTTPHEADER, hdr);
  curl_easy_setopt(c, CURLOPT_USERAGENT, user_agent.c_str());
  curl_easy_setopt(c, CURLOPT_CONNECTTIMEOUT, static_cast<long>(connect_timeout_s));
  curl_easy_setopt(c, CURLOPT_TIMEOUT, static_cast<long>(timeout_s));
  curl_easy_setopt(c, CURLOPT_FOLLOWLOCATION, 1L);
  curl_easy_setopt(c, CURLOPT_NOSIGNAL, 1L);
  curl_easy_setopt(c, CURLOPT_ACCEPT_ENCODING, "");  // gzip/deflate reply support
  curl_easy_setopt(c, CURLOPT_WRITEFUNCTION, write_cb);
  curl_easy_setopt(c, CURLOPT_WRITEDATA, &r.body);
  CURLcode rc = curl_easy_perform(c);
  curl_easy_getinfo(c, CURLINFO_RESPONSE_CODE, &r.status);
  if (rc != CURLE_OK) r.error = curl_easy_strerror(rc);
  if (hdr) curl_slist_free_all(hdr);
  curl_easy_cleanup(c);
  return r;
}

HttpResponse http_get(const std::string& url, const std::string& user_agent, int timeout_s) {
  global_init_once();
  HttpResponse r;
  CURL* c = curl_easy_init();
  if (!c) {
    r.error = "curl init failed";
    return r;
  }
  curl_easy_setopt(c, CURLOPT_URL, url.c_str());
  curl_easy_setopt(c, CURLOPT_USERAGENT, user_agent.c_str());
  curl_easy_setopt(c, CURLOPT_CONNECTTIMEOUT, 5L);
  curl_easy_setopt(c, CURLOPT_TIMEOUT, static_cast<long>(timeout_s));
  curl_easy_setopt(c, CURLOPT_FOLLOWLOCATION, 1L);
  curl_easy_setopt(c, CURLOPT_NOSIGNAL, 1L);
  curl_easy_setopt(c, CURLOPT_WRITEFUNCTION, write_cb);
  curl_easy_setopt(c, CURLOPT_WRITEDATA, &r.body);
  CURLcode rc = curl_easy_perform(c);
  curl_easy_getinfo(c, CURLINFO_RESPONSE_CODE, &r.status);
  if (rc != CURLE_OK) r.error = curl_easy_strerror(rc);
  curl_easy_cleanup(c);
  return r;
}

bool http_range(const std::string& url, std::uint64_t start, std::uint64_t end,
                const std::string& user_agent, std::vector<std::uint8_t>& out,
                std::string& error, int timeout_s) {
  global_init_once();
  out.clear();
  CURL* c = curl_easy_init();
  if (!c) {
    error = "curl init failed";
    return false;
  }
  std::string range = "bytes=" + std::to_string(start) + "-" + std::to_string(end);
  curl_easy_setopt(c, CURLOPT_URL, url.c_str());
  curl_easy_setopt(c, CURLOPT_RANGE, range.c_str());
  struct curl_slist* hdr = curl_slist_append(nullptr, ("Range: " + range).c_str());
  curl_easy_setopt(c, CURLOPT_HTTPHEADER, hdr);
  curl_easy_setopt(c, CURLOPT_USERAGENT, user_agent.c_str());
  curl_easy_setopt(c, CURLOPT_CONNECTTIMEOUT, 5L);
  curl_easy_setopt(c, CURLOPT_TIMEOUT, static_cast<long>(timeout_s));
  curl_easy_setopt(c, CURLOPT_FOLLOWLOCATION, 1L);
  curl_easy_setopt(c, CURLOPT_NOSIGNAL, 1L);
  curl_easy_setopt(c, CURLOPT_WRITEFUNCTION, write_vec_cb);
  curl_easy_setopt(c, CURLOPT_WRITEDATA, &out);
  CURLcode rc = curl_easy_perform(c);
  long status = 0;
  curl_easy_getinfo(c, CURLINFO_RESPONSE_CODE, &status);
  curl_slist_free_all(hdr);
  curl_easy_cleanup(c);
  if (rc != CURLE_OK) {
    error = std::string("download failed for ") + url + ": " + curl_easy_strerror(rc);
    return false;
  }
  if (status != 206 && !(status == 200 && start == 0)) {
    error = "download failed for " + url + ": HTTP " + std::to_string(status);
    return false;
  }
  std::uint64_t want = end - start + 1;
  if (out.size() < want) {
    error = "short read for " + url + ": got " + std::to_string(out.size()) + " bytes, expected " +
            std::to_string(want);
    return false;
  }
  if (out.size() > want) out.resize(static_cast<std::size_t>(want));
  return true;
}

}  // namespace ow
