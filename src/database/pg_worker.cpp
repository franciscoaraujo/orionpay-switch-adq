#include "pg_worker.h"
#include "../common/logger.h"
#include <iostream>
#include <pqxx/pqxx>
#include <optional>
#include <chrono>
#include <ctime>

using namespace std;

PgWorker& PgWorker::get_instance() {
    static PgWorker instance;
    return instance;
}

PgWorker::PgWorker() {}

PgWorker::~PgWorker() {
    if (worker_thread_.joinable()) {
        worker_thread_.request_stop();
        cv_.notify_all();
        worker_thread_.join();
    }
    LOG_INFO("Worker de Banco de Dados PostgreSQL: Desligamento completo.");
}

void PgWorker::start(const string& conn_str) {
    connection_string_ = conn_str;
    worker_thread_ = jthread([this](stop_token stoken) {
        this->worker_loop(stoken);
    });
    LOG_INFO("Worker de Banco de Dados PostgreSQL: Thread dedicada para inserções particionadas iniciada com sucesso.");
}

void PgWorker::enqueue_transaction(const TransactionLog& log) {
    {
        lock_guard<mutex> lock(queue_mutex_);
        log_queue_.push(log);
    }
    cv_.notify_one();
}

void PgWorker::worker_loop(stop_token stoken) {
    unique_ptr<pqxx::connection> conn;
    try {
        conn = make_unique<pqxx::connection>(connection_string_);
        LOG_INFO("Worker de Banco de Dados PostgreSQL: Conexão com o banco de dados estabelecida.");
        conn->prepare(
            "insert_transaction",
            "INSERT INTO switch.transactions ("
            "id, merchant_id, terminal_id, amount, currency_code, mti, pan_masked, "
            "nsu_adquirer, nsu_bandeira, response_code, created_at"
            ") VALUES ($1, $2, $3, $4, $5, $6, $7, $8, $9, $10, $11)"
        );
        LOG_INFO("Worker de Banco de Dados PostgreSQL: Declaração preparada 'insert_transaction' criada.");
        ensure_partitions(*conn);
    } catch (const pqxx::sql_error& e) {
        LOG_ERROR("Worker de Banco de Dados PostgreSQL: Erro de SQL durante conexão ou preparação: {}", e.what());
        return;
    } catch (const exception& e) {
        LOG_ERROR("Worker de Banco de Dados PostgreSQL: Erro geral durante conexão ou preparação: {}", e.what());
        return;
    }

    while (!stoken.stop_requested()) {
        TransactionLog log;
        bool has_log = false;

        {
            unique_lock<mutex> lock(queue_mutex_);
            cv_.wait(lock, stoken, [this]() { return !log_queue_.empty(); });

            if (stoken.stop_requested()) break;

            if (!log_queue_.empty()) {
                log = move(log_queue_.front());
                log_queue_.pop();
                has_log = true;
            }
        }

        if (has_log) {
            if (current_utc_date() != partitions_ensured_for_) {
                ensure_partitions(*conn); // virou o dia (UTC) com o switch no ar
            }
            for (int attempt = 1; attempt <= 2; ++attempt) {
            try {
                pqxx::work W(*conn);

                LOG_INFO("Worker de Banco de Dados PostgreSQL: Persistindo valor '{}' no banco de dados.", log.amount);

                W.exec_prepared(
                    "insert_transaction",
                    log.id,
                    log.merchant_id,
                    log.terminal_id,
                    log.amount,
                    log.currency_code,
                    log.mti,
                    log.pan_masked,
                    log.nsu_adquirer,
                    log.nsu_bandeira,
                    log.response_code,
                    log.created_at
                );
                W.commit();
                LOG_INFO("Worker de Banco de Dados PostgreSQL: Transação {} (MTI: {}) persistida com sucesso.", log.id, log.mti);
                break;
            } catch (const pqxx::sql_error& e) {
                // SQLSTATE 23514: nenhuma partição para o created_at. Cria e tenta de novo uma vez.
                if (attempt == 1 && e.sqlstate() == "23514") {
                    LOG_WARN("Worker de Banco de Dados PostgreSQL: Sem partição para a transação {}. Criando partições e tentando de novo.", log.id);
                    partitions_ensured_for_ = 0;
                    ensure_partitions(*conn);
                    continue;
                }
                LOG_ERROR("Worker de Banco de Dados PostgreSQL: Erro de SQL durante transação {}: {}", log.id, e.what());
                break;
            } catch (const exception& e) {
                LOG_ERROR("Worker de Banco de Dados PostgreSQL: Erro geral durante transação {}: {}", log.id, e.what());
                break;
            }
            }
        }
    }
    LOG_INFO("Worker de Banco de Dados PostgreSQL: Loop do worker finalizado.");
}

int PgWorker::current_utc_date() {
    std::time_t now = std::chrono::system_clock::to_time_t(std::chrono::system_clock::now());
    std::tm utc{};
    gmtime_r(&now, &utc);
    return (utc.tm_year + 1900) * 10000 + (utc.tm_mon + 1) * 100 + utc.tm_mday;
}

void PgWorker::ensure_partitions(pqxx::connection& conn) {
    // Mesmo padrão das partições existentes: switch.transactions_yAAAAmMMdDD, limites à meia-noite UTC.
    const std::string sql =
        "DO $$ DECLARE d date; BEGIN "
        "FOR d IN SELECT generate_series((now() AT TIME ZONE 'UTC')::date, "
        "(now() AT TIME ZONE 'UTC')::date + " + std::to_string(PARTITION_DAYS_AHEAD) + ", interval '1 day')::date LOOP "
        "EXECUTE format('CREATE TABLE IF NOT EXISTS switch.%I PARTITION OF switch.transactions FOR VALUES FROM (%L) TO (%L)', "
        "'transactions_y' || to_char(d, 'YYYY') || 'm' || to_char(d, 'MM') || 'd' || to_char(d, 'DD'), "
        "(d::timestamp AT TIME ZONE 'UTC'), ((d + 1)::timestamp AT TIME ZONE 'UTC')); "
        "END LOOP; END $$;";
    try {
        pqxx::work W(conn);
        W.exec(sql);
        W.commit();
        partitions_ensured_for_ = current_utc_date();
        LOG_INFO("Worker de Banco de Dados PostgreSQL: Partições de switch.transactions garantidas de hoje até +{} dias (UTC).", PARTITION_DAYS_AHEAD);
    } catch (const exception& e) {
        // Não derruba o worker: a próxima gravação tenta de novo (outra instância pode ter criado ao mesmo tempo).
        LOG_ERROR("Worker de Banco de Dados PostgreSQL: Falha ao garantir partições de switch.transactions: {}", e.what());
    }
}
