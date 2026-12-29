// The dongle's certificates (components/riden_web/dongle_cert.cpp), checked by mbedTLS here and by OpenSSL in
// tests/cert.sh, which builds and runs this in Docker and hands it a directory for the files.
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <sys/random.h>

#include "../components/riden_web/dongle_cert.h"

using namespace esphome::riden_web::cert;

static int failures = 0;
#define CHECK(cond) \
  do { \
    if (!(cond)) { \
      printf("FAILED line %d: %s\n", __LINE__, #cond); \
      failures++; \
    } \
  } while (0)

static int random_bytes(void *, unsigned char *out, size_t n) { return getrandom(out, n, 0) == ssize_t(n) ? 0 : -1; }
static int no_random(void *, unsigned char *, size_t) { return -1; }
static std::string dir;
static void save(const char *name, const std::string &s) {
  std::ofstream f(dir + "/" + name, std::ios::binary);
  f << s;
  f.close();
  CHECK(!f.fail());  // else OpenSSL would check an old file
}
static Bytes load(const char *name) {
  std::ifstream f(dir + "/" + name, std::ios::binary);
  return Bytes(std::istreambuf_iterator<char>(f), {});
}

int main(int argc, char **argv) {
  if (argc < 3)
    return 2;
  dir = argv[1];
  const std::string step = argv[2];
  const time_t now = time(nullptr);
  const Ipv4 home{192, 168, 1, 50}, hotspot{192, 168, 4, 1}, other{10, 1, 2, 3};
  if (step == "make") {
    const Bytes ca_key = make_key(random_bytes), key = make_key(random_bytes);
    CHECK(!ca_key.empty() && !key.empty() && ca_key != key);
    CHECK(make_key(no_random).empty());
    const Bytes ca = make_authority(ca_key, "riden-a1b2c3", now, random_bytes);
    const Bytes server = make_server(ca_key, key, "riden-a1b2c3", {home, hotspot}, now, random_bytes);
    CHECK(!ca.empty() && !server.empty());
    CHECK(make_authority({1, 2, 3}, "riden-a1b2c3", now, random_bytes).empty());
    CHECK(!needs_renewal(server, {home}, now) && !needs_renewal(server, {home, hotspot}, 0));
    CHECK(needs_renewal(server, {home, other}, now) && needs_renewal(server, {other}, 0) && needs_renewal({}, {}, 0));
    CHECK(!needs_renewal(server, {home}, now + (SERVER_DAYS - RENEW_DAYS - 1) * 86400LL));
    CHECK(needs_renewal(server, {home}, now + (SERVER_DAYS - RENEW_DAYS + 1) * 86400LL));
    const std::string pem = to_pem(ca);
    CHECK(parse(reinterpret_cast<const uint8_t *>(pem.data()), pem.size()) == ca);
    CHECK(parse(ca.data(), ca.size()) == ca);
    CHECK(parse(reinterpret_cast<const uint8_t *>("hello"), 5).empty() && parse(nullptr, 0).empty());
    CHECK(!is_endorsed(ca, ca, server) && !is_endorsed(server, ca, ca) && !is_endorsed({}, ca, ca));
    printf("sizes: key %zu, authority %zu, server %zu bytes\n", key.size(), ca.size(), server.size());
    save("ca.pem", pem);
    save("server.pem", to_pem(server));
    save("ca.fingerprint", fingerprint(ca));
    save("ca.key", std::string(ca_key.begin(), ca_key.end()));  // for the test's own server certificates only
    save("server.key", std::string(key.begin(), key.end()));
    // What the authority must not be able to vouch for (cert.sh makes the one for another name).
    save("public.pem", to_pem(make_server(ca_key, key, "riden-a1b2c3", {{8, 8, 8, 8}}, now, random_bytes)));
  } else {  // endorsed by tools/dongle_ca.py
    auto pem = [](const char *name) {
      const Bytes b = load(name);
      return parse(b.data(), b.size());
    };
    const Bytes ca = pem("ca.pem"), vendor = pem("vendor.pem"), good = pem("endorsed.pem");
    CHECK(!good.empty() && is_endorsed(good, ca, vendor));
    CHECK(!is_endorsed(good, ca, ca) && !is_endorsed(good, pem("server.pem"), vendor) && !is_endorsed(ca, ca, vendor));
    CHECK(!is_endorsed(pem("other-endorsed.pem"), ca, vendor));  // for another dongle
    Bytes damaged = good;
    damaged[damaged.size() - 5] ^= 1;
    CHECK(!is_endorsed(damaged, ca, vendor));
  }
  if (failures) {
    printf("%d certificate checks FAILED\n", failures);
  } else {
    printf("certificate checks passed (%s)\n", step.c_str());
  }
  return failures != 0;
}
