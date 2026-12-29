#if __has_include("esphome/core/defines.h")
#include "esphome/core/defines.h"
#endif
#if defined(USE_RIDEN_WEB_HTTPS) || defined(RIDEN_CERT_TEST)
#include "dongle_cert.h"

#include <cstdio>
#include <cstring>

#include <mbedtls/asn1write.h>
#include <mbedtls/ecp.h>
#include <mbedtls/oid.h>
#include <mbedtls/pk.h>
#include <mbedtls/sha256.h>
#include <mbedtls/x509_crt.h>

namespace esphome {
namespace riden_web {
namespace cert {

namespace {

// mbedTLS contexts that free themselves.
struct Key {
  mbedtls_pk_context pk;
  Key() { mbedtls_pk_init(&this->pk); }
  ~Key() { mbedtls_pk_free(&this->pk); }
  Key(const Key &) = delete;
  Key &operator=(const Key &) = delete;
  bool parse(const Bytes &der, Random random) {
    return mbedtls_pk_parse_key(&this->pk, der.data(), der.size(), nullptr, 0, random, nullptr) == 0;
  }
};
struct Crt {
  mbedtls_x509_crt crt;
  Crt() { mbedtls_x509_crt_init(&this->crt); }
  ~Crt() { mbedtls_x509_crt_free(&this->crt); }
  Crt(const Crt &) = delete;
  Crt &operator=(const Crt &) = delete;
  bool parse(const Bytes &der) { return !der.empty() && mbedtls_x509_crt_parse_der(&this->crt, der.data(), der.size()) == 0; }
};
struct Writer {
  mbedtls_x509write_cert crt;
  Writer() { mbedtls_x509write_crt_init(&this->crt); }
  ~Writer() { mbedtls_x509write_crt_free(&this->crt); }
  Writer(const Writer &) = delete;
  Writer &operator=(const Writer &) = delete;
};

// 'YYYYMMDDhhmmss'
void write_time(time_t t, char out[16]) {
  struct tm tm {};
  gmtime_r(&t, &tm);
  strftime(out, 16, "%Y%m%d%H%M%S", &tm);
}

std::string authority_name(const std::string &host) { return "CN=" + host + " CA,O=Riden dongle"; }

// One DER element with a length below 64 KB.
Bytes tlv(uint8_t tag, const Bytes &content) {
  Bytes out{tag};
  const size_t n = content.size();
  if (n >= 256) {
    out.insert(out.end(), {0x82, uint8_t(n >> 8), uint8_t(n)});
  } else if (n >= 128) {
    out.insert(out.end(), {0x81, uint8_t(n)});
  } else {
    out.push_back(uint8_t(n));
  }
  out.insert(out.end(), content.begin(), content.end());
  return out;
}
Bytes text(const std::string &s) { return Bytes(s.begin(), s.end()); }
void append(Bytes &to, const Bytes &more) { to.insert(to.end(), more.begin(), more.end()); }

constexpr uint8_t SEQUENCE = 0x30;
constexpr uint8_t DNS_NAME = 0x82;    // GeneralName [2]
constexpr uint8_t IP_ADDRESS = 0x87;  // GeneralName [7]

// Only this dongle's name and private addresses: address and mask, as in RFC 5280, 4.2.1.10.
Bytes name_constraints(const std::string &host) {
  Bytes subtrees;
  auto permit = [&](uint8_t tag, const Bytes &value) { append(subtrees, tlv(SEQUENCE, tlv(tag, value))); };
  permit(DNS_NAME, text(host + ".local"));
  permit(DNS_NAME, text(host));
  permit(IP_ADDRESS, {10, 0, 0, 0, 255, 0, 0, 0});
  permit(IP_ADDRESS, {172, 16, 0, 0, 255, 240, 0, 0});
  permit(IP_ADDRESS, {192, 168, 0, 0, 255, 255, 0, 0});
  permit(IP_ADDRESS, {169, 254, 0, 0, 255, 255, 0, 0});
  permit(IP_ADDRESS, {100, 64, 0, 0, 255, 192, 0, 0});  // carrier-grade NAT, also used by VPNs
  Bytes v6(32, 0);                                      // fc00::/7
  v6[0] = 0xfc, v6[16] = 0xfe;
  permit(IP_ADDRESS, v6);
  Bytes link(32, 0);  // fe80::/10
  link[0] = 0xfe, link[1] = 0x80, link[16] = 0xff, link[17] = 0xc0;
  permit(IP_ADDRESS, link);
  return tlv(SEQUENCE, tlv(0xA0, subtrees));  // permittedSubtrees [0]
}

bool set_extension(mbedtls_x509write_cert &crt, const char *oid, size_t oid_len, bool critical, const Bytes &value) {
  return mbedtls_x509write_crt_set_extension(&crt, oid, oid_len, critical, value.data(), value.size()) == 0;
}

// What both certificates have in common; returns the signed DER.
Bytes finish(Writer &w, const char *subject, const char *issuer, Key &subject_key, Key &issuer_key, time_t from, int days,
             Random random) {
  unsigned char serial[16];
  if (random(nullptr, serial, sizeof(serial)) != 0)
    return {};
  serial[0] = (serial[0] & 0x7F) | 0x40;  // positive, and always 16 bytes
  char not_before[16], not_after[16];
  write_time(from, not_before);
  write_time(from + time_t(days) * 86400, not_after);
  mbedtls_x509write_crt_set_version(&w.crt, MBEDTLS_X509_CRT_VERSION_3);
  mbedtls_x509write_crt_set_md_alg(&w.crt, MBEDTLS_MD_SHA256);
  mbedtls_x509write_crt_set_subject_key(&w.crt, &subject_key.pk);
  mbedtls_x509write_crt_set_issuer_key(&w.crt, &issuer_key.pk);
  if (mbedtls_x509write_crt_set_serial_raw(&w.crt, serial, sizeof(serial)) != 0 ||
      mbedtls_x509write_crt_set_subject_name(&w.crt, subject) != 0 ||
      mbedtls_x509write_crt_set_issuer_name(&w.crt, issuer) != 0 ||
      mbedtls_x509write_crt_set_validity(&w.crt, not_before, not_after) != 0 ||
      mbedtls_x509write_crt_set_subject_key_identifier(&w.crt) != 0 ||
      mbedtls_x509write_crt_set_authority_key_identifier(&w.crt) != 0)
    return {};
  Bytes buf(1536);
  const int len = mbedtls_x509write_crt_der(&w.crt, buf.data(), buf.size(), random, nullptr);
  if (len <= 0)
    return {};
  return Bytes(buf.end() - len, buf.end());  // written at the end of the buffer
}

}  // namespace

Bytes make_key(Random random) {
  Key key;
  if (mbedtls_pk_setup(&key.pk, mbedtls_pk_info_from_type(MBEDTLS_PK_ECKEY)) != 0 ||
      mbedtls_ecp_gen_key(MBEDTLS_ECP_DP_SECP256R1, mbedtls_pk_ec(key.pk), random, nullptr) != 0)
    return {};
  unsigned char buf[200];
  const int len = mbedtls_pk_write_key_der(&key.pk, buf, sizeof(buf));
  if (len <= 0)
    return {};
  Bytes out(buf + sizeof(buf) - len, buf + sizeof(buf));
  memset(buf, 0, sizeof(buf));
  return out;
}

Bytes make_authority(const Bytes &key_der, const std::string &host, time_t from, Random random) {
  Key key;
  Writer w;
  if (!key.parse(key_der, random))
    return {};
  const std::string name = authority_name(host);
  if (mbedtls_x509write_crt_set_basic_constraints(&w.crt, 1, 0) != 0 ||
      mbedtls_x509write_crt_set_key_usage(&w.crt, MBEDTLS_X509_KU_KEY_CERT_SIGN | MBEDTLS_X509_KU_CRL_SIGN) != 0 ||
      // Not critical, although RFC 5280 asks for it: mbedTLS doesn't know the extension and would refuse to load our
      // own certificate. OpenSSL and the browsers enforce it either way (tests/cert.sh).
      !set_extension(w.crt, MBEDTLS_OID_NAME_CONSTRAINTS, MBEDTLS_OID_SIZE(MBEDTLS_OID_NAME_CONSTRAINTS), false,
                     name_constraints(host)))
    return {};
  return finish(w, name.c_str(), name.c_str(), key, key, from, AUTHORITY_DAYS, random);
}

Bytes make_server(const Bytes &authority_key, const Bytes &server_key, const std::string &host,
                  const std::vector<Ipv4> &addresses, time_t from, Random random) {
  Key issuer, key;
  Writer w;
  if (!issuer.parse(authority_key, random) || !key.parse(server_key, random))
    return {};
  Bytes names = tlv(DNS_NAME, text(host + ".local"));
  append(names, tlv(DNS_NAME, text(host)));
  for (const auto &ip : addresses)
    append(names, tlv(IP_ADDRESS, Bytes(ip.begin(), ip.end())));
  const Bytes server_auth = tlv(SEQUENCE, tlv(0x06, {0x2B, 0x06, 0x01, 0x05, 0x05, 0x07, 0x03, 0x01}));
  if (mbedtls_x509write_crt_set_basic_constraints(&w.crt, 0, -1) != 0 ||
      mbedtls_x509write_crt_set_key_usage(&w.crt, MBEDTLS_X509_KU_DIGITAL_SIGNATURE) != 0 ||
      !set_extension(w.crt, MBEDTLS_OID_EXTENDED_KEY_USAGE, MBEDTLS_OID_SIZE(MBEDTLS_OID_EXTENDED_KEY_USAGE), false,
                     server_auth) ||
      !set_extension(w.crt, MBEDTLS_OID_SUBJECT_ALT_NAME, MBEDTLS_OID_SIZE(MBEDTLS_OID_SUBJECT_ALT_NAME), false,
                     tlv(SEQUENCE, names)))
    return {};
  return finish(w, ("CN=" + host + ".local").c_str(), authority_name(host).c_str(), key, issuer, from, SERVER_DAYS, random);
}

bool needs_renewal(const Bytes &server, const std::vector<Ipv4> &addresses, time_t now) {
  Crt c;
  if (!c.parse(server))
    return true;
  for (const auto &ip : addresses) {
    bool found = false;
    for (const mbedtls_x509_sequence *n = &c.crt.subject_alt_names; n != nullptr && !found; n = n->next)
      found = n->buf.tag == IP_ADDRESS && n->buf.len == ip.size() && memcmp(n->buf.p, ip.data(), ip.size()) == 0;
    if (!found)
      return true;
  }
  if (now == 0)
    return false;
  char limit[16], end[16];
  write_time(now + time_t(RENEW_DAYS) * 86400, limit);
  const mbedtls_x509_time &t = c.crt.valid_to;
  snprintf(end, sizeof(end), "%04u%02u%02u%02u%02u%02u", unsigned(t.year) % 10000, unsigned(t.mon) % 100,
           unsigned(t.day) % 100, unsigned(t.hour) % 100, unsigned(t.min) % 100, unsigned(t.sec) % 100);
  return strcmp(end, limit) < 0;
}

bool is_endorsed(const Bytes &candidate, const Bytes &authority, const Bytes &issuer) {
  Crt c, a, i;
  if (!c.parse(candidate) || !a.parse(authority) || !i.parse(issuer))
    return false;
  if (c.crt.pk_raw.len != a.crt.pk_raw.len || memcmp(c.crt.pk_raw.p, a.crt.pk_raw.p, a.crt.pk_raw.len) != 0 ||
      c.crt.subject_raw.len != a.crt.subject_raw.len ||
      memcmp(c.crt.subject_raw.p, a.crt.subject_raw.p, a.crt.subject_raw.len) != 0)
    return false;
  if (c.crt.issuer_raw.len != i.crt.subject_raw.len ||
      memcmp(c.crt.issuer_raw.p, i.crt.subject_raw.p, i.crt.subject_raw.len) != 0 ||
      !mbedtls_x509_crt_get_ca_istrue(&c.crt) || !mbedtls_x509_crt_get_ca_istrue(&i.crt))
    return false;
  // Signature only: the dongle may not know the time.
  unsigned char hash[32];
  if (c.crt.MBEDTLS_PRIVATE(sig_md) != MBEDTLS_MD_SHA256 || mbedtls_sha256(c.crt.tbs.p, c.crt.tbs.len, hash, 0) != 0)
    return false;
  return mbedtls_pk_verify(&i.crt.pk, MBEDTLS_MD_SHA256, hash, sizeof(hash), c.crt.MBEDTLS_PRIVATE(sig).p,
                           c.crt.MBEDTLS_PRIVATE(sig).len) == 0;
}

Bytes parse(const uint8_t *data, size_t size) {
  Bytes copy(data, data + size);
  copy.push_back(0);  // PEM parsing wants a terminated string
  Crt c;
  if (mbedtls_x509_crt_parse(&c.crt, copy.data(), copy.size()) < 0 && mbedtls_x509_crt_parse(&c.crt, data, size) < 0)
    return {};
  if (c.crt.raw.p == nullptr)
    return {};
  return Bytes(c.crt.raw.p, c.crt.raw.p + c.crt.raw.len);
}

std::string to_pem(const Bytes &der) {
  static const char ALPHABET[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
  std::string out = "-----BEGIN CERTIFICATE-----\n";
  for (size_t i = 0; i < der.size(); i += 3) {
    const size_t n = der.size() - i;
    const uint32_t v = der[i] << 16 | (n > 1 ? der[i + 1] << 8 : 0) | (n > 2 ? der[i + 2] : 0);
    out += ALPHABET[v >> 18];
    out += ALPHABET[v >> 12 & 63];
    out += n > 1 ? ALPHABET[v >> 6 & 63] : '=';
    out += n > 2 ? ALPHABET[v & 63] : '=';
    if (i % 48 == 45 || n <= 3)
      out += '\n';
  }
  return out + "-----END CERTIFICATE-----\n";
}

std::string fingerprint(const Bytes &der) {
  unsigned char hash[32];
  if (der.empty() || mbedtls_sha256(der.data(), der.size(), hash, 0) != 0)
    return "";
  std::string out;
  char hex[4];
  for (int i = 0; i < 32; i++) {
    snprintf(hex, sizeof(hex), i ? ":%02X" : "%02X", hash[i]);
    out += hex;
  }
  return out;
}

}  // namespace cert
}  // namespace riden_web
}  // namespace esphome
#endif
