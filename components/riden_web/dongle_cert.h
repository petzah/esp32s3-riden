#pragma once
// The dongle's own certificates for HTTPS (mbedTLS; no ESPHome, so tests/test_dongle_cert.cpp runs it on Linux).
//
// Every dongle makes its own certificate authority on its first start: an EC P-256 key that never leaves the
// dongle and a certificate for 10 years. With it, the dongle signs the certificate its web server shows, and signs a
// new one when its address changes. A phone or browser only has to trust the authority once.
//
// The authority is limited to this dongle's name and to private addresses (name constraints): installed in a browser,
// it can't vouch for any other site, even if somebody takes the key out of a stolen dongle.

#include <array>
#include <cstdint>
#include <ctime>
#include <string>
#include <vector>

namespace esphome {
namespace riden_web {
namespace cert {

using Bytes = std::vector<uint8_t>;
// Fills a buffer with random bytes, returns 0 (mbedTLS' f_rng).
using Random = int (*)(void *, unsigned char *, size_t);

constexpr int AUTHORITY_DAYS = 3652;  // 10 years
// Apple refuses server certificates of more than 825 days, also from authorities the user installed.
constexpr int SERVER_DAYS = 820;
constexpr int RENEW_DAYS = 90;

using Ipv4 = std::array<uint8_t, 4>;

// A new P-256 key (DER). Takes a few 100 ms on the dongle. Empty: failed.
Bytes make_key(Random random);
// The authority's certificate (DER) for the dongle `host` (riden-a1b2c3), signed with its own key.
Bytes make_authority(const Bytes &key, const std::string &host, time_t from, Random random);
// The web server's certificate (DER) for <host>.local, <host> and the given addresses, signed by the authority.
Bytes make_server(const Bytes &authority_key, const Bytes &server_key, const std::string &host,
                  const std::vector<Ipv4> &addresses, time_t from, Random random);

// Whether the server certificate has to be made again: it doesn't cover all addresses, or it ends within RENEW_DAYS.
// now: 0 if the dongle doesn't know the time.
bool needs_renewal(const Bytes &server, const std::vector<Ipv4> &addresses, time_t now);

// Whether `candidate` (DER) is the authority of this dongle (same key and name), signed by `issuer` (DER), and may sign.
bool is_endorsed(const Bytes &candidate, const Bytes &authority, const Bytes &issuer);

// DER of the first certificate in a PEM or DER text; empty if there is none.
Bytes parse(const uint8_t *data, size_t size);
std::string to_pem(const Bytes &der);
// SHA-256 as "AB:CD:…": of the certificate, as browsers show it.
std::string fingerprint(const Bytes &der);

}  // namespace cert
}  // namespace riden_web
}  // namespace esphome
