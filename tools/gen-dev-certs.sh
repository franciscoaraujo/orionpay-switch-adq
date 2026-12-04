#!/usr/bin/env bash
# SEC-06: gera uma CA de DESENVOLVIMENTO e o certificado do servidor gRPC do switch.
# Uso: tools/gen-dev-certs.sh [pasta]   (padrão: certs/)
# Saída: ca.crt (vai para o merchant-service em SWITCH_GRPC_TRUST_CERT), switch.crt e switch.key (ficam no switch).
# Nome no certificado: orionpay-switch (o merchant-service usa SWITCH_GRPC_AUTHORITY=orionpay-switch).
# Em produção, use certificados emitidos pela CA interna; nunca estes.
set -euo pipefail
DIR="${1:-certs}"
mkdir -p "$DIR"
cd "$DIR"

openssl req -x509 -newkey rsa:2048 -nodes -days 825 -subj "/CN=OrionPay Dev CA" \
    -keyout ca.key -out ca.crt 2>/dev/null

openssl req -newkey rsa:2048 -nodes -subj "/CN=orionpay-switch" \
    -keyout switch.key -out switch.csr 2>/dev/null

cat > switch.ext <<EXT
basicConstraints=CA:FALSE
keyUsage=digitalSignature,keyEncipherment
extendedKeyUsage=serverAuth
subjectAltName=DNS:orionpay-switch,DNS:localhost,IP:127.0.0.1
EXT

openssl x509 -req -in switch.csr -CA ca.crt -CAkey ca.key -CAcreateserial -days 825 \
    -extfile switch.ext -out switch.crt 2>/dev/null

rm -f switch.csr switch.ext ca.srl
chmod 600 ca.key switch.key
echo "Certificados em $(pwd): ca.crt, switch.crt, switch.key (e ca.key, só para emitir outros)"
