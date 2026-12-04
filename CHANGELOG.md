# Histórico de Alterações - OrionPay Switch

Este arquivo documenta as principais alterações e correções de bugs implementadas no projeto.

## Dezembro de 2026

### TLS no gRPC com o merchant-service (SEC-06)

- **Ação**: o servidor gRPC usa `SslServerCredentials` quando `grpc_tls.enabled` é `true` no `config.json` (`cert_file`, `key_file`). Com TLS ligado e certificado ilegível, o switch **não sobe**. Sem a seção, sobe em texto claro com `LOG_WARN` (só para desenvolvimento).
- **Motivação**: o canal leva o PAN completo do merchant-service até o switch e estava em texto claro (`InsecureServerCredentials`).
- **Certificados de desenvolvimento**: `tools/gen-dev-certs.sh` gera uma CA e o certificado do switch (SAN `orionpay-switch`, `localhost`, `127.0.0.1`) em `certs/` (fora do Git). O `ca.crt` vai para o merchant-service (`SWITCH_GRPC_TRUST_CERT`). Em produção, use certificados da CA interna.

### Partições diárias de `switch.transactions` criadas pelo próprio switch

- **Ação**: o `PgWorker` garante as partições de hoje até +7 dias (UTC) ao conectar, de novo quando o dia (UTC) vira, e cria e tenta de novo quando um INSERT falha por falta de partição (SQLSTATE 23514).
- **Motivação**: nenhum código criava as partições. Sem a do dia, o INSERT falhava e o registro da transação se perdia (só um `LOG_ERROR`). Visto no teste ponta a ponta de 2026-12-03.
- **Requisito**: o usuário do banco precisa de `CREATE` no schema `switch`.

### Códigos de resposta do emissor repassados ao merchant-service

- **Ação**: `61` mapeado como "Limite Excedido"; qualquer outro código ISO válido (2 alfanuméricos) que o switch não conhece passa a ser repassado como está, em vez de virar `96`.
- **Motivação**: a recusa por limite chegava ao lojista como "erro desconhecido".

### PAN mascarado em todos os logs

- **Ação**: `common::mask_pan` / `mask_pan_in` (`src/common/pan_mask.h`) aplicados em `grpc_server.cpp`, `router.cpp`, `database_manager.cpp` e `visanet_client.cpp` (dumps hexadecimais ISO 8583 e campos decodificados). O dump recebido da VisaNet passou de INFO para DEBUG.
- **Motivação**: o PAN completo aparecia em INFO (inclusive com o rótulo "PAN (Completo)") e dentro dos dumps hex, onde o DE 2 em BCD expõe os dígitos. Viola PCI-DSS e a regra do `CLAUDE.md`.
- Observação: o `CLAUDE.md` citava `Tokenizer::maskPan`, que não existe; o helper novo é `common::mask_pan`.


### Contrato gRPC: NSU e código de autorização na resposta (DB-05 do merchant-service)

- **Ação**: `AuthorizeResponse` ganhou `nsu_acquirer` (4), `nsu_brand` (5) e `authorization_code` (6), preenchidos em `Router::process_authorization_sync`.
- **Motivação**: o switch gravava o NSU em `switch.transactions`, mas não o devolvia. Sem ele, o merchant-service gravava o código de resposta (`"00"`) como NSU. O merchant-service agora recusa venda aprovada sem NSU ou código de autorização.
- **Implementação**:
  - `nsu_acquirer` = STAN (DE 11) enviado à bandeira.
  - `nsu_brand` = RRN (DE 37) da resposta, quando presente.
  - `authorization_code` = DE 38 da resposta. A coluna `switch.transactions.nsu_bandeira` continua recebendo o DE 38, como antes.
  - Aprovação sem DE 38 gera `LOG_ERROR`, porque o merchant-service vai recusar a venda.
- **Deploy**: este switch sobe **antes** do merchant-service com o contrato novo. Os campos são compatíveis: um cliente antigo ignora campos que não conhece.

## Março de 2024 (ou Mês Atual)

### Correção de Build: Adição da Dependência `librdkafka`

- **Ação**: Adicionada a dependência da biblioteca `librdkafka` ao `CMakeLists.txt`.
- **Motivação**: O build estava falhando com o erro `fatal error: rdkafkacpp.h: No such file or directory`, pois a biblioteca do Kafka estava sendo usada no código, mas não era declarada no sistema de build.
- **Implementação**:
  - Adicionada a instrução `find_package(RdKafka REQUIRED)` para que o CMake encontre a biblioteca no sistema.
  - Adicionada a biblioteca ao `target_link_libraries` com `RdKafka::rdkafkacpp`.
  - Atualizado o `README.md` com a instrução para instalar a dependência (`sudo apt install librdkafka-dev`).

### Documentação: Guia de Implantação no README

- **Ação**: Atualização do arquivo `README.md` com instruções detalhadas de deployment.
- **Motivação**: Fornecer um guia claro para a equipe de infraestrutura sobre como preparar um servidor Linux, compilar o código usando Ninja e executar a aplicação em produção.
- **Implementação**: 
  - Adicionada seção "Guia de Implantação (Deployment em Servidor Linux)".
  - Especificados os requisitos mínimos de infraestrutura.
  - Documentados os comandos apt-get para instalar compiladores (GCC 13) e bibliotecas.
  - Explicado o processo de build com o gerador Ninja.
  - Documentadas as variáveis de ambiente obrigatórias e fornecido um exemplo de arquivo de serviço do Systemd.

### Migração do gRPC/Protobuf para Binários do Sistema

- **Ação**: Remoção do `FetchContent` para as bibliotecas gRPC e Protobuf no `CMakeLists.txt`.
- **Motivação**: Reduzir drasticamente o tempo de compilação.
- **Implementação**:
  - Instruções para instalar os pacotes via APT (`protobuf-compiler libprotobuf-dev libgrpc++-dev protobuf-compiler-grpc`) no ambiente WSL.
  - Substituição da lógica de compilação em tempo real (`FetchContent`) por chamadas `find_package(gRPC REQUIRED)` e `find_package(Protobuf REQUIRED)`.
  - Atualização do `add_custom_command` que gera o código gRPC para utilizar os binários instalados no sistema (`find_program` para `protoc` e `grpc_cpp_plugin`) ao invés de buscar os "targets" gerados localmente.
  - Atualização do `target_link_libraries` para usar os namespaces do sistema (`gRPC::grpc++`, `protobuf::libprotobuf`).


### Correção de Build e Otimização do CMake

Esta sessão focou em resolver problemas de compilação relacionados às dependências do gRPC e em otimizar significativamente o tempo de build do projeto.

#### 1. Resolução de Erros de Compilação do gRPC (abseil-cpp)

- **Sintoma**: Erros de compilação no `abseil-cpp` (dependência do gRPC) ao usar o GCC 13+, reclamando da ausência de `<cstdint>` (tipos como `uint8_t`, `uint64_t` não declarados).
- **Causa Raiz**: O projeto utilizava a versão `v1.46.3` do gRPC, cuja versão embarcada do `abseil-cpp` era antiga e incompatível com os cabeçalhos mais estritos do GCC 13+ (que removeu algumas inclusões transitórias padrão).
- **Correção**: Atualizamos a tag do gRPC no `CMakeLists.txt` de `v1.46.3` para `v1.62.0`. A versão mais recente do gRPC traz uma versão atualizada do `abseil-cpp` que já inclui explicitamente as bibliotecas padrão do C++ necessárias (`<cstdint>`).

#### 2. Correção na Descoberta do Plugin do gRPC (protoc)

- **Sintoma**: Após resolver os erros de compilação, o passo de geração de código gRPC falhava com a mensagem `_PROTOBUF_PROTOC_EXECUTABLE-NOTFOUND: Not a directory`.
- **Causa Raiz**: O uso de `FetchContent` faz com que o `protoc` e o `grpc_cpp_plugin` sejam alvos (targets) construídos localmente na mesma árvore de build, não ferramentas instaladas no sistema. A tentativa de pegar a propriedade `IMPORTED_LOCATION` desses targets antes de eles serem construídos falhava.
- **Correção**: Alteramos o `add_custom_command` no `CMakeLists.txt` para utilizar expressões geradoras (generator expressions) do CMake: `$<TARGET_FILE:protoc>` e `$<TARGET_FILE:grpc_cpp_plugin>`. O CMake avalia essas expressões automaticamente quando os executáveis são linkados.

#### 3. Otimização do Tempo de Compilação (Build mais rápido)

- **Sintoma**: O processo de compilação (especialmente no primeiro build) era extremamente lento, devido à necessidade de baixar e compilar todo o ecossistema do gRPC e Protobuf do zero.
- **Correções Implementadas**:
  - **Desativação de Testes e Plugins Não Utilizados**: Adicionamos diretivas ao `CMakeLists.txt` para desabilitar a compilação de testes e de plugins de geração de código do gRPC para outras linguagens não usadas no projeto (Python, C#, Ruby, Node, PHP, etc.):
    ```cmake
    set(gRPC_BUILD_TESTS OFF CACHE BOOL "Disable gRPC tests" FORCE)
    set(gRPC_BUILD_CSHARP_EXT OFF CACHE BOOL "Disable C# ext" FORCE)
    # ... e vários outros
    ```
  - **Shallow Clone**: A diretiva `GIT_SHALLOW TRUE` foi mantida no `FetchContent_Declare` do gRPC para garantir que apenas o último commit da tag específica seja baixado, economizando tempo de rede.
  - **Uso do Ninja**: Foi sugerida (e adotada) a utilização do sistema de build `Ninja` (`-G Ninja`) em vez do `Unix Makefiles`. O Ninja é significativamente mais rápido em aproveitar a compilação paralela e detectar mudanças. (Isso exigiu uma limpeza de cache do CMake/apagamento da pasta `cmake-build-debug`).

## Maio de 2024

### 20/05/2024: Correção do Fluxo de Transação e Decodificação ISO8583

O objetivo desta sessão de desenvolvimento foi diagnosticar e corrigir uma falha completa no processamento de transações que se manifestava com um erro de tradução de PIN no HSM.

#### 1. Diagnóstico Inicial: Falha na Tradução de PIN

- **Sintoma**: Os logs mostravam o erro `HSM Worker: PIN Translation FAILED for Seq ID X. Status Code: 1`.
- **Investigação**: A análise do `hsm_worker.cpp` revelou que o **PAN (Primary Account Number)** e o **KCV (Key Check Value)** estavam com valores fixos ("hardcoded") no código. O HSM rejeitava a operação porque os dados não correspondiam à transação real.
- **Primeira Correção**: O arquivo `crypto/hsm_worker.cpp` foi modificado para extrair dinamicamente o PAN do Campo 2 da mensagem ISO8583.

#### 2. Diagnóstico Secundário: Falha na Decodificação da Mensagem

- **Sintoma**: Após a primeira correção, um novo erro surgiu: `HSM Worker: PIN Block (Field 52) not found`. Além disso, os logs do `Router` mostravam um MTI vazio (`Router received transaction MTI=`), indicando que a mensagem ISO8583 não estava sendo processada corretamente desde o início.
- **Investigação**: O problema foi rastreado regressivamente:
    1.  O `HsmWorker` não recebia o Campo 52 porque o `Router` já lhe entregava uma mensagem malformada.
    2.  O `Router` recebia uma mensagem com MTI vazio, indicando que o erro ocorria antes.
    3.  A investigação nos levou ao `TcpServer` e, finalmente, à classe `Session` (`network/session.cpp`), que é responsável por ler os dados da rede.
- **Causa Raiz**: Foi descoberto que a linha de código `msg->parse(data_, length);` em `network/session.cpp` estava comentada. Sem essa linha, os bytes recebidos do `merchant-service` nunca eram decodificados para o formato ISO8583, resultando em um objeto `IsoMessage` vazio sendo passado para o resto do sistema.

#### 3. Correção Final

- **Solução**: A linha `msg->parse(data_, length);` foi descomentada em `network/session.cpp`.
- **Resultado**: O sistema passou a decodificar corretamente as mensagens recebidas, o MTI foi populado, o Campo 52 (PIN Block) foi encontrado, e o fluxo de transação até o `HsmWorker` foi restaurado.

---