#ifndef DB_H
#define DB_H

#include <sqlite3.h>

typedef struct {
    sqlite3* db;
} DBContext;

DBContext* db_init(const char* path);
void db_save_score(DBContext* ctx, const char* name, int score);
void db_print_high_scores(DBContext* ctx);
void db_cleanup(DBContext* ctx);

#endif
