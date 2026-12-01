#include "db.h"
#include <spdlog/spdlog.h>
#include <stdio.h>
#include <stdlib.h>

DBContext* db_init(const char* path) {
    DBContext* ctx = (DBContext*)malloc(sizeof(DBContext));
    if (sqlite3_open(path, &ctx->db) != SQLITE_OK) {
        spdlog::error("db_init: can't open database '{}': {}", path, sqlite3_errmsg(ctx->db));
        free(ctx);
        return NULL;
    }

    const char* sql = "CREATE TABLE IF NOT EXISTS scores (id INTEGER PRIMARY KEY, name TEXT, score INTEGER);";
    char* err_msg = NULL;
    if (sqlite3_exec(ctx->db, sql, 0, 0, &err_msg) != SQLITE_OK) {
        spdlog::error("db_init: SQL error: {}", err_msg ? err_msg : "unknown");
        sqlite3_free(err_msg);
    } else {
        spdlog::info("db_init: opened '{}'", path);
    }

    return ctx;
}

void db_save_score(DBContext* ctx, const char* name, int score) {
    if (!ctx || !ctx->db || !name) return;
    const char* sql = "INSERT INTO scores (name, score) VALUES (?, ?);";
    sqlite3_stmt* stmt = NULL;
    if (sqlite3_prepare_v2(ctx->db, sql, -1, &stmt, NULL) == SQLITE_OK) {
        sqlite3_bind_text(stmt, 1, name, -1, SQLITE_TRANSIENT);
        sqlite3_bind_int(stmt, 2, score);
        if (sqlite3_step(stmt) != SQLITE_DONE) {
            printf("SQL step error: %s\n", sqlite3_errmsg(ctx->db));
        }
    } else {
        printf("SQL prepare error: %s\n", sqlite3_errmsg(ctx->db));
    }
    if (stmt) sqlite3_finalize(stmt);
}

void db_print_high_scores(DBContext* ctx) {
    if (!ctx || !ctx->db) return;
    const char* sql = "SELECT name, score FROM scores ORDER BY score DESC LIMIT 10;";
    sqlite3_stmt* stmt = NULL;
    if (sqlite3_prepare_v2(ctx->db, sql, -1, &stmt, NULL) == SQLITE_OK) {
        printf("High Scores:\n");
        while (sqlite3_step(stmt) == SQLITE_ROW) {
            const unsigned char* player_name = sqlite3_column_text(stmt, 0);
            printf("%s: %d\n", player_name ? (const char*)player_name : "Unknown", sqlite3_column_int(stmt, 1));
        }
    }
    if (stmt) sqlite3_finalize(stmt);
}

void db_cleanup(DBContext* ctx) {
    if (!ctx) return;
    if (ctx->db) sqlite3_close(ctx->db);
    free(ctx);
}
