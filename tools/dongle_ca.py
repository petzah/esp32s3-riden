#!/usr/bin/env python3
"""Your own certificate authority for dongles you sell or give away.

Every dongle makes its own authority, and the Android app remembers it when a dongle is added. An endorsed dongle's authority is
also signed by yours, whose certificate is built into the firmware and the app: they can then tell from the
first connection that it is one of your dongles.

  tools/dongle_ca.py create                      make the authority, once (10 years)
  tools/dongle_ca.py endorse 192.168.1.50 [...]  sign the authority of these dongles
  tools/dongle_ca.py sign authority.pem          the same for a downloaded certificate; writes the result to standard output

The private key stays in ~/.config/riden/dongle_ca.pem (--key). Never put it into the firmware, the app or the
repository: whoever has it can make dongles the app trusts at once. Keep a backup. The certificate is public:
components/riden_web/dongle_ca_cert.pem (--cert).

`endorse` asks the dongle's password from RIDEN_PASSWORD or the terminal. Plug the dongle into your own network for it: the first
connection can't be verified yet. A factory reset removes the endorsement, as the dongle then makes a new authority.

Needs the Python package `cryptography`; tools/dongle_ca.sh runs it in Docker instead.
"""

import argparse
import base64
import datetime
import getpass
import ipaddress
import os
from pathlib import Path
import re
import ssl
import sys
import urllib.error
import urllib.request

from cryptography import x509
from cryptography.hazmat.primitives import hashes, serialization
from cryptography.hazmat.primitives.asymmetric import ec
from cryptography.x509.oid import NameOID

ROOT = Path(__file__).resolve().parent.parent
DAYS = 3652
NAME = re.compile(r"riden(-[a-z0-9]+)*-[0-9a-f]{6}")


def now():
    return datetime.datetime.now(datetime.timezone.utc).replace(microsecond=0)


def create(key_file, cert_file):
    if key_file.exists() or cert_file.exists():
        sys.exit(f"{key_file if key_file.exists() else cert_file} already exists: dongles and apps trust it, so it isn't replaced")
    key = ec.generate_private_key(ec.SECP256R1())
    name = x509.Name([x509.NameAttribute(NameOID.COMMON_NAME, "Riden dongle CA"),
                      x509.NameAttribute(NameOID.ORGANIZATION_NAME, "petzah/esp32s3-riden")])
    cert = (x509.CertificateBuilder().subject_name(name).issuer_name(name).public_key(key.public_key())
            .serial_number(x509.random_serial_number())
            .not_valid_before(now()).not_valid_after(now() + datetime.timedelta(days=DAYS))
            .add_extension(x509.BasicConstraints(ca=True, path_length=1), critical=True)
            .add_extension(x509.KeyUsage(key_cert_sign=True, crl_sign=True, digital_signature=False,
                                         content_commitment=False, key_encipherment=False, data_encipherment=False,
                                         key_agreement=False, encipher_only=False, decipher_only=False), critical=True)
            .add_extension(x509.SubjectKeyIdentifier.from_public_key(key.public_key()), critical=False)
            .sign(key, hashes.SHA256()))
    key_file.parent.mkdir(mode=0o700, parents=True, exist_ok=True)
    with open(os.open(key_file, os.O_WRONLY | os.O_CREAT | os.O_EXCL, 0o600), "wb") as f:
        f.write(key.private_bytes(serialization.Encoding.PEM, serialization.PrivateFormat.PKCS8, serialization.NoEncryption()))
    cert_file.write_bytes(cert.public_bytes(serialization.Encoding.PEM))
    print(f"private key: {key_file} (keep it secret, keep a backup)\ncertificate: {cert_file} (public), until {cert.not_valid_after_utc:%Y-%m-%d}")


def sign(authority, key, issuer):
    """Signs a dongle's own authority: same name, key and limits, so the dongle's certificates are valid under both."""
    name = authority.subject.get_attributes_for_oid(NameOID.COMMON_NAME)[0].value.removesuffix(" CA")
    # Exactly what a dongle writes there: apps go by it.
    if not NAME.fullmatch(name) or authority.subject.rfc4514_string() != f"O=Riden dongle,CN={name} CA":
        raise ValueError(f"'{name}' isn't a dongle's name")
    if not isinstance(authority.public_key(), ec.EllipticCurvePublicKey):
        raise ValueError("not a dongle's key")
    authority.public_key().verify(authority.signature, authority.tbs_certificate_bytes, ec.ECDSA(hashes.SHA256()))
    own = x509.NameConstraints(
        permitted_subtrees=[x509.DNSName(f"{name}.local"), x509.DNSName(name)]
        + [x509.IPAddress(ipaddress.ip_network(n)) for n in ("10.0.0.0/8", "172.16.0.0/12", "192.168.0.0/16", "169.254.0.0/16",
                                                           "100.64.0.0/10", "fc00::/7", "fe80::/10")], excluded_subtrees=None)
    return (x509.CertificateBuilder().subject_name(authority.subject).issuer_name(issuer.subject)
            .public_key(authority.public_key()).serial_number(x509.random_serial_number())
            .not_valid_before(now()).not_valid_after(issuer.not_valid_after_utc)
            .add_extension(x509.BasicConstraints(ca=True, path_length=0), critical=True)
            .add_extension(x509.KeyUsage(key_cert_sign=True, crl_sign=True, digital_signature=False,
                                         content_commitment=False, key_encipherment=False, data_encipherment=False,
                                         key_agreement=False, encipher_only=False, decipher_only=False), critical=True)
            .add_extension(own, critical=False)  # not critical: mbedTLS on the dongle refuses it otherwise
            .add_extension(x509.SubjectKeyIdentifier.from_public_key(authority.public_key()), critical=False)
            .add_extension(x509.AuthorityKeyIdentifier.from_issuer_public_key(issuer.public_key()), critical=False)
            .sign(key, hashes.SHA256()))


def request(host, path, password, body=None):
    context = ssl.create_default_context()
    context.check_hostname = False
    context.verify_mode = ssl.CERT_NONE  # nothing to verify with before the dongle is endorsed; see above
    login = base64.b64encode(f"admin:{password}".encode()).decode()
    req = urllib.request.Request(f"https://{host}/api/v1/certificate{path}", data=body,
                                 headers={"Authorization": f"Basic {login}", "Content-Type": "application/x-pem-file"})
    with urllib.request.urlopen(req, timeout=20, context=context) as r:
        return r.read()


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--key", type=Path, default=Path.home() / ".config/riden/dongle_ca.pem")
    ap.add_argument("--cert", type=Path, default=ROOT / "components/riden_web/dongle_ca_cert.pem")
    sub = ap.add_subparsers(dest="action", required=True)
    sub.add_parser("create")
    sub.add_parser("endorse").add_argument("host", nargs="+")
    sub.add_parser("sign").add_argument("file", type=Path)
    args = ap.parse_args()
    if args.action == "create":
        return create(args.key, args.cert)
    key = serialization.load_pem_private_key(args.key.read_bytes(), None)
    issuer = x509.load_pem_x509_certificate(args.cert.read_bytes())
    if key.public_key() != issuer.public_key():
        sys.exit(f"{args.key} isn't the key of {args.cert}")
    if args.action == "sign":
        cert = sign(x509.load_pem_x509_certificate(args.file.read_bytes()), key, issuer)
        sys.stdout.write(cert.public_bytes(serialization.Encoding.PEM).decode())
        return 0
    password = os.environ.get("RIDEN_PASSWORD") or getpass.getpass("The dongle's password: ")
    failed = 0
    for host in args.host:
        try:
            authority = x509.load_pem_x509_certificate(request(host, "", password))
            request(host, "", password, sign(authority, key, issuer).public_bytes(serialization.Encoding.PEM))
            print(f"{host}: {authority.subject.get_attributes_for_oid(NameOID.COMMON_NAME)[0].value} endorsed")
        except (OSError, ValueError) as e:
            detail = e.read().decode(errors="replace") if isinstance(e, urllib.error.HTTPError) else e
            print(f"{host}: failed: {detail}", file=sys.stderr)
            failed = 1
    return failed


if __name__ == "__main__":
    sys.exit(main())
