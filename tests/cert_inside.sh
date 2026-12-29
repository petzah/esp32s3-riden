#!/bin/sh
# Runs in the image of tests/cert.sh. $1: the repository, $2: an empty directory.
set -eu
SRC=$1; cd "$2"
g++ -std=c++20 -Wall -Wextra -Werror -DRIDEN_CERT_TEST "$SRC/tests/test_dongle_cert.cpp" "$SRC/components/riden_web/dongle_cert.cpp" -o t -lmbedx509 -lmbedcrypto
CA="python3 $SRC/tools/dongle_ca.py --key vendor.key --cert vendor.pem"
fail() { echo "FAILED: $*"; exit 1; }
accepted() { openssl verify "$@" >log 2>&1 || { cat log; fail "refused: $*"; }; }
refused() { want=$1; shift; if openssl verify "$@" >log 2>&1; then fail "accepted: $*"; fi; grep -q "$want" log || { cat log; fail "wrong reason: $*"; }; }

./t . make
[ "$(openssl x509 -in ca.pem -noout -fingerprint -sha256 | cut -d= -f2)" = "$(cat ca.fingerprint)" ] || fail fingerprint
HOST=riden-a1b2c3.local
accepted -x509_strict -purpose sslserver -verify_hostname $HOST -CAfile ca.pem server.pem 2>/dev/null ||
  accepted -purpose sslserver -verify_hostname $HOST -CAfile ca.pem server.pem
accepted -verify_ip 192.168.1.50 -CAfile ca.pem server.pem
refused "hostname mismatch" -verify_hostname riden-ffffff.local -CAfile ca.pem server.pem
refused "permitted subtree violation" -CAfile ca.pem public.pem

# With the dongle's key taken out of its flash, another site's certificate still isn't accepted.
openssl req -new -newkey ec -pkeyopt ec_paramgen_curve:P-256 -nodes -keyout x.key -subj /CN=example.com -out x.csr 2>/dev/null
printf 'subjectAltName=DNS:example.com\n' >x.ext
openssl x509 -req -in x.csr -CA ca.pem -CAkey ca.key -CAkeyform DER -days 30 -extfile x.ext -out foreign.pem 2>/dev/null
refused "permitted subtree violation" -CAfile ca.pem foreign.pem

# The vendor's authority: endorsing keeps the limits and doesn't make the dongle's authority any wider.
$CA create >/dev/null
[ "$(stat -c %a vendor.key)" = 600 ] || fail "the private key is readable by others"
if $CA create >/dev/null 2>&1; then fail "the authority was replaced"; fi
$CA sign ca.pem >endorsed.pem
accepted -purpose sslserver -verify_hostname $HOST -CAfile vendor.pem -untrusted endorsed.pem server.pem
refused "unable to get" -CAfile vendor.pem server.pem
refused "permitted subtree violation" -CAfile vendor.pem -untrusted endorsed.pem foreign.pem
if $CA sign vendor.pem >/dev/null 2>&1; then fail "signed something that isn't a dongle"; fi
mkdir other; ./t other make >/dev/null; $CA sign other/ca.pem >other-endorsed.pem
./t . endorsed
echo "All certificate tests passed"
