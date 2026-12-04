#pragma once
// SEC-06 (merchant-service): o canal gRPC leva o PAN completo do merchant-service até o switch.
// Com TLS ligado, o switch só sobe com certificado e chave válidos (nunca cai em texto claro sem avisar).

#include <grpcpp/grpcpp.h>
#include <fstream>
#include <memory>
#include <sstream>
#include <stdexcept>
#include <string>
#include "../common/logger.h"

struct GrpcTlsConfig {
    bool enabled = false;
    std::string cert_file; // certificado do servidor (PEM), com SAN "orionpay-switch"
    std::string key_file;  // chave privada (PEM); fica fora do Git (certs/ no .gitignore)
};

inline std::string read_pem_file(const std::string& path) {
    std::ifstream in(path);
    if (!in) {
        throw std::runtime_error("TLS do gRPC ligado, mas não consegui ler " + path);
    }
    std::stringstream buffer;
    buffer << in.rdbuf();
    if (buffer.str().empty()) {
        throw std::runtime_error("TLS do gRPC ligado, mas o arquivo está vazio: " + path);
    }
    return buffer.str();
}

inline std::shared_ptr<::grpc::ServerCredentials> make_grpc_server_credentials(const GrpcTlsConfig& tls) {
    if (!tls.enabled) {
        LOG_WARN("gRPC SEM TLS: o PAN trafega em claro. Use só em desenvolvimento local (grpc_tls.enabled=false).");
        return ::grpc::InsecureServerCredentials();
    }
    ::grpc::SslServerCredentialsOptions options;
    options.pem_key_cert_pairs.push_back({read_pem_file(tls.key_file), read_pem_file(tls.cert_file)});
    LOG_INFO("gRPC com TLS (certificado: {}).", tls.cert_file);
    return ::grpc::SslServerCredentials(options);
}
