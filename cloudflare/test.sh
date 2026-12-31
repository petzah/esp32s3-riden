#!/bin/sh
# Tests the update server in Docker, on Cloudflare's own runtime.   sh cloudflare/test.sh [serve]
# serve: keeps running with made-up numbers; statistics at http://localhost:8787/stats (password: test-password).
set -e
cd "$(dirname "$0")/.."
# The packages stay in a Docker volume, nothing is installed here.
exec docker run --rm --init -v riden-wrangler:/w -v "$PWD":/src:ro ${1:+-p 127.0.0.1:8787:8787 --name riden-updates-test} -w /w node:22-slim sh -c '
  cmp -s /src/cloudflare/package.json package.json || { cp /src/cloudflare/package.json . && npm install --silent --no-audit --no-fund; }
  # The runtime wants a list of certificate authorities, which this image does not have: use the one in Node.
  node -p "require(\"tls\").rootCertificates.join(\"\\n\")" > ca.pem
  export SSL_CERT_FILE=/w/ca.pem
  exec node --no-warnings /src/cloudflare/test/worker_test.mjs "$@"' sh "$@"
