// SPDX-License-Identifier: GPL-3.0-or-later
#define _POSIX_C_SOURCE 200809L

#include "knowledge_internal.h"

#include <errno.h>
#include <fcntl.h>
#include <openssl/evp.h>
#include <sqlite3.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>

#define SK_SQLITE_APPLICATION_ID 0x534b4e31
#define SK_SQLITE_USER_VERSION 1

static void set_error(char *error, size_t size, const char *format, ...) {
    if (!error || size == 0) return;
    va_list arguments;
    va_start(arguments, format);
    (void)vsnprintf(error, size, format, arguments);
    va_end(arguments);
}

static int sha256_text(const char *text, char output[SK_HASH_HEX_SIZE]) {
    EVP_MD_CTX *context = EVP_MD_CTX_new();
    unsigned char digest[EVP_MAX_MD_SIZE];
    unsigned int digest_size = 0;
    int valid = context && EVP_DigestInit_ex(context, EVP_sha256(), NULL) == 1
                && EVP_DigestUpdate(context, text, strlen(text)) == 1
                && EVP_DigestFinal_ex(context, digest, &digest_size) == 1;
    if (context) EVP_MD_CTX_free(context);
    if (!valid || digest_size != 32U) return -1;
    for (unsigned i = 0; i < digest_size; i++)
        (void)snprintf(output + i * 2U, 3U, "%02x", digest[i]);
    output[64] = '\0';
    return 0;
}

static int ensure_private_directory(const char *path, char *error, size_t error_size) {
    struct stat status;
    if (lstat(path, &status) == 0) {
        if (!S_ISDIR(status.st_mode) || S_ISLNK(status.st_mode)
            || status.st_uid != geteuid() || (status.st_mode & 0077) != 0) {
            set_error(error, error_size,
                      "index directory must be private, owned and non-symlinked");
            return -1;
        }
        return 0;
    }
    if (errno != ENOENT || mkdir(path, 0700) != 0) {
        set_error(error, error_size, "cannot create private index directory");
        return -1;
    }
    if (lstat(path, &status) != 0 || !S_ISDIR(status.st_mode)
        || S_ISLNK(status.st_mode) || status.st_uid != geteuid()
        || (status.st_mode & 0077) != 0) {
        set_error(error, error_size, "cannot verify private index directory");
        return -1;
    }
    return 0;
}

/* Returns one when no cache location is available in the process environment. */
static int cache_base(char output[SK_PATH_LIMIT + 1U], char *error,
                      size_t error_size) {
    const char *configured = getenv("SYNAPSE_KNOWLEDGE_CACHE_HOME");
    const char *xdg = getenv("XDG_CACHE_HOME");
    const char *home = getenv("HOME");
    if (configured && configured[0]) {
        if (configured[0] != '/' || strlen(configured) > SK_PATH_LIMIT) {
            set_error(error, error_size,
                      "SYNAPSE_KNOWLEDGE_CACHE_HOME must be a bounded absolute path");
            return -1;
        }
        (void)snprintf(output, SK_PATH_LIMIT + 1U, "%s", configured);
        return 0;
    }
    if (xdg && xdg[0]) {
        if (xdg[0] != '/' || strlen(xdg) > SK_PATH_LIMIT) {
            set_error(error, error_size,
                      "XDG_CACHE_HOME must be a bounded absolute path");
            return -1;
        }
        (void)snprintf(output, SK_PATH_LIMIT + 1U, "%s", xdg);
        return 0;
    }
    if (!home || !home[0]) return 1;
    size_t home_size = strlen(home);
    if (home[0] != '/' || home_size + sizeof("/.cache") > SK_PATH_LIMIT) {
        set_error(error, error_size, "HOME cannot identify a bounded cache directory");
        return -1;
    }
    (void)snprintf(output, SK_PATH_LIMIT + 1U, "%s/.cache", home);
    return 0;
}

static int cache_path(const sk_vault *vault, char output[SK_PATH_LIMIT + 1U],
                      char identity[SK_HASH_HEX_SIZE], char *error,
                      size_t error_size) {
    char base[SK_PATH_LIMIT + 1U];
    int base_status = cache_base(base, error, error_size);
    if (base_status != 0) return base_status;
    if (ensure_private_directory(base, error, error_size) != 0) return -1;

    char application[SK_PATH_LIMIT + 1U];
    char indexes[SK_PATH_LIMIT + 1U];
    int application_size = snprintf(application, sizeof(application),
                                    "%s/synapse-knowledge", base);
    int indexes_size = application_size < 0 ? -1 :
                       snprintf(indexes, sizeof(indexes), "%s/indexes", application);
    if (application_size < 0 || indexes_size < 0
        || (size_t)application_size >= sizeof(application)
        || (size_t)indexes_size >= sizeof(indexes)) {
        set_error(error, error_size, "derived index path exceeds bound");
        return -1;
    }
    if (ensure_private_directory(application, error, error_size) != 0
        || ensure_private_directory(indexes, error, error_size) != 0) return -1;
    if (sha256_text(vault->root, identity) != 0) {
        set_error(error, error_size, "cannot derive private vault identity");
        return -1;
    }
    int path_size = snprintf(output, SK_PATH_LIMIT + 1U, "%s/%s.sqlite3",
                             indexes, identity);
    if (path_size < 0 || path_size > (int)SK_PATH_LIMIT) {
        set_error(error, error_size, "derived index file path exceeds bound");
        return -1;
    }
    return 0;
}

static int remove_one(const char *path, char *error, size_t error_size) {
    struct stat status;
    if (lstat(path, &status) != 0) {
        if (errno == ENOENT) return 0;
        set_error(error, error_size, "cannot inspect derived index file");
        return -1;
    }
    if (S_ISDIR(status.st_mode)) {
        set_error(error, error_size, "derived index path names a directory");
        return -1;
    }
    if (unlink(path) != 0) {
        set_error(error, error_size, "cannot remove derived index file");
        return -1;
    }
    return 0;
}

static int remove_database(const char *path, char *error, size_t error_size) {
    if (remove_one(path, error, error_size) != 0) return -1;
    char sidecar[SK_PATH_LIMIT + 6U];
    int size = snprintf(sidecar, sizeof(sidecar), "%s-wal", path);
    if (size < 0 || (size_t)size >= sizeof(sidecar)
        || remove_one(sidecar, error, error_size) != 0) return -1;
    size = snprintf(sidecar, sizeof(sidecar), "%s-shm", path);
    if (size < 0 || (size_t)size >= sizeof(sidecar)
        || remove_one(sidecar, error, error_size) != 0) return -1;
    return 0;
}

static int sqlite_exec_checked(sqlite3 *database, const char *sql,
                               char *error, size_t error_size) {
    if (sqlite3_exec(database, sql, NULL, NULL, NULL) == SQLITE_OK) return 0;
    set_error(error, error_size, "derived index database operation failed");
    return -1;
}

static int pragma_integer(sqlite3 *database, const char *sql, int *value,
                          char *error, size_t error_size) {
    sqlite3_stmt *statement = NULL;
    int result = sqlite3_prepare_v2(database, sql, -1, &statement, NULL);
    if (result != SQLITE_OK || sqlite3_step(statement) != SQLITE_ROW
        || sqlite3_column_type(statement, 0) != SQLITE_INTEGER) {
        if (statement) sqlite3_finalize(statement);
        set_error(error, error_size, "cannot validate derived index database");
        return -1;
    }
    *value = sqlite3_column_int(statement, 0);
    result = sqlite3_step(statement);
    sqlite3_finalize(statement);
    if (result != SQLITE_DONE) {
        set_error(error, error_size, "derived index pragma returned extra data");
        return -1;
    }
    return 0;
}

static int database_object_count(sqlite3 *database, const char *sql,
                                 int64_t *count, char *error,
                                 size_t error_size) {
    sqlite3_stmt *statement = NULL;
    int result = sqlite3_prepare_v2(database, sql, -1, &statement, NULL);
    if (result != SQLITE_OK || sqlite3_step(statement) != SQLITE_ROW
        || sqlite3_column_type(statement, 0) != SQLITE_INTEGER) {
        if (statement) sqlite3_finalize(statement);
        set_error(error, error_size, "cannot inspect derived index schema");
        return -1;
    }
    *count = sqlite3_column_int64(statement, 0);
    result = sqlite3_step(statement);
    sqlite3_finalize(statement);
    if (result != SQLITE_DONE) {
        set_error(error, error_size, "derived index schema inspection is invalid");
        return -1;
    }
    return 0;
}

static int bind_text(sqlite3_stmt *statement, int index, const char *value) {
    size_t size = strlen(value);
    if (size > INT32_MAX) return SQLITE_TOOBIG;
    return sqlite3_bind_text(statement, index, value, (int)size, SQLITE_TRANSIENT);
}

static int initialize_database(sqlite3 *database, const char *identity,
                               char *error, size_t error_size) {
    int application_id = 0, user_version = 0;
    if (pragma_integer(database, "PRAGMA application_id", &application_id,
                       error, error_size) != 0
        || pragma_integer(database, "PRAGMA user_version", &user_version,
                          error, error_size) != 0) return -1;
    if (application_id == 0 && user_version == 0) {
        int64_t object_count = 0;
        if (database_object_count(database,
                "SELECT count(*) FROM sqlite_schema "
                "WHERE name NOT LIKE 'sqlite_%'",
                &object_count, error, error_size) != 0) return -1;
        if (object_count != 0) {
            set_error(error, error_size,
                      "unrecognized derived index schema; use --rebuild-index");
            return -1;
        }
        const char *schema =
            "BEGIN IMMEDIATE;"
            "PRAGMA application_id=1397444145;"
            "PRAGMA user_version=1;"
            "CREATE TABLE metadata("
            " key TEXT PRIMARY KEY NOT NULL,"
            " value TEXT NOT NULL"
            ") WITHOUT ROWID;"
            "CREATE TABLE notes("
            " id TEXT PRIMARY KEY NOT NULL,"
            " source_sha256 TEXT NOT NULL CHECK(length(source_sha256)=64),"
            " source_bytes INTEGER NOT NULL CHECK(source_bytes>=0),"
            " doc_identity TEXT NOT NULL,"
            " status INTEGER NOT NULL CHECK(status IN (0,1)),"
            " contract BLOB,"
            " CHECK((status=1 AND contract IS NOT NULL) OR"
            "       (status=0 AND contract IS NULL))"
            ") WITHOUT ROWID;";
        if (sqlite_exec_checked(database, schema, error, error_size) != 0) {
            (void)sqlite3_exec(database, "ROLLBACK", NULL, NULL, NULL);
            return -1;
        }
        sqlite3_stmt *insert = NULL;
        if (sqlite3_prepare_v2(database,
                "INSERT INTO metadata(key,value) VALUES('vaultIdentity',?1)",
                -1, &insert, NULL) != SQLITE_OK
            || bind_text(insert, 1, identity) != SQLITE_OK
            || sqlite3_step(insert) != SQLITE_DONE) {
            if (insert) sqlite3_finalize(insert);
            (void)sqlite3_exec(database, "ROLLBACK", NULL, NULL, NULL);
            set_error(error, error_size, "cannot bind derived index to vault identity");
            return -1;
        }
        sqlite3_finalize(insert);
        if (sqlite_exec_checked(database, "COMMIT", error, error_size) != 0) {
            (void)sqlite3_exec(database, "ROLLBACK", NULL, NULL, NULL);
            return -1;
        }
        return 0;
    }
    if (application_id != SK_SQLITE_APPLICATION_ID
        || user_version != SK_SQLITE_USER_VERSION) {
        set_error(error, error_size,
                  "unsupported derived index schema; use --rebuild-index");
        return -1;
    }
    int64_t object_count = 0, expected_count = 0;
    if (database_object_count(database,
            "SELECT count(*) FROM sqlite_schema WHERE name NOT LIKE 'sqlite_%'",
            &object_count, error, error_size) != 0
        || database_object_count(database,
            "SELECT count(*) FROM sqlite_schema WHERE type='table' "
            "AND name IN ('metadata','notes')",
            &expected_count, error, error_size) != 0) return -1;
    if (object_count != 2 || expected_count != 2) {
        set_error(error, error_size,
                  "derived index schema has undeclared objects; use --rebuild-index");
        return -1;
    }
    sqlite3_stmt *statement = NULL;
    if (sqlite3_prepare_v2(database,
            "SELECT value FROM metadata WHERE key='vaultIdentity'", -1,
            &statement, NULL) != SQLITE_OK
        || sqlite3_step(statement) != SQLITE_ROW
        || sqlite3_column_type(statement, 0) != SQLITE_TEXT) {
        if (statement) sqlite3_finalize(statement);
        set_error(error, error_size,
                  "derived index vault identity is invalid; use --rebuild-index");
        return -1;
    }
    const unsigned char *stored_identity = sqlite3_column_text(statement, 0);
    if (!stored_identity || strcmp((const char *)stored_identity, identity) != 0
        || sqlite3_step(statement) != SQLITE_DONE) {
        sqlite3_finalize(statement);
        set_error(error, error_size,
                  "derived index vault identity is invalid; use --rebuild-index");
        return -1;
    }
    sqlite3_finalize(statement);
    return 0;
}

static int open_database(const char *path, const char *identity, sqlite3 **database_out,
                         char *error, size_t error_size) {
    struct stat status;
    if (lstat(path, &status) == 0) {
        if (!S_ISREG(status.st_mode) || S_ISLNK(status.st_mode)
            || status.st_uid != geteuid() || status.st_nlink != 1
            || (status.st_mode & 0077) != 0) {
            set_error(error, error_size,
                      "derived index must be a private owned regular file");
            return -1;
        }
    } else if (errno != ENOENT) {
        set_error(error, error_size, "cannot inspect derived index file");
        return -1;
    }
    mode_t previous_umask = umask(0077);
    int flags = SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE | SQLITE_OPEN_FULLMUTEX;
#ifdef SQLITE_OPEN_NOFOLLOW
    flags |= SQLITE_OPEN_NOFOLLOW;
#endif
    sqlite3 *database = NULL;
    int result = sqlite3_open_v2(path, &database, flags, NULL);
    (void)umask(previous_umask);
    if (result != SQLITE_OK || !database) {
        if (database) sqlite3_close(database);
        set_error(error, error_size, "cannot open private derived index");
        return -1;
    }
    (void)sqlite3_extended_result_codes(database, 1);
    (void)sqlite3_busy_timeout(database, 2000);
#ifdef SQLITE_DBCONFIG_DEFENSIVE
    (void)sqlite3_db_config(database, SQLITE_DBCONFIG_DEFENSIVE, 1, NULL);
#endif
#ifdef SQLITE_DBCONFIG_TRUSTED_SCHEMA
    (void)sqlite3_db_config(database, SQLITE_DBCONFIG_TRUSTED_SCHEMA, 0, NULL);
#endif
    (void)sqlite3_limit(database, SQLITE_LIMIT_LENGTH, (int)SK_INDEX_CONTRACT_LIMIT);
    (void)sqlite3_limit(database, SQLITE_LIMIT_SQL_LENGTH, 1024 * 1024);
    if (sqlite_exec_checked(database,
            "PRAGMA trusted_schema=OFF;"
            "PRAGMA foreign_keys=ON;"
            "PRAGMA secure_delete=FAST;"
            "PRAGMA temp_store=MEMORY;"
            "PRAGMA journal_mode=WAL;"
            "PRAGMA synchronous=NORMAL;",
            error, error_size) != 0
        || initialize_database(database, identity, error, error_size) != 0) {
        sqlite3_close(database);
        return -1;
    }
    int page_size = 0;
    if (pragma_integer(database, "PRAGMA page_size", &page_size,
                       error, error_size) != 0 || page_size <= 0) {
        sqlite3_close(database);
        return -1;
    }
    uint64_t pages = SK_INDEX_DATABASE_LIMIT / (uint64_t)page_size;
    if (pages == 0 || pages > INT32_MAX) pages = INT32_MAX;
    char pragma[96];
    (void)snprintf(pragma, sizeof(pragma), "PRAGMA max_page_count=%llu",
                   (unsigned long long)pages);
    int actual_pages = 0;
    if (pragma_integer(database, pragma, &actual_pages, error, error_size) != 0
        || actual_pages <= 0) {
        sqlite3_close(database);
        return -1;
    }
    if (chmod(path, 0600) != 0) {
        sqlite3_close(database);
        set_error(error, error_size, "cannot protect private derived index");
        return -1;
    }
    *database_out = database;
    return 0;
}

static int load_without_database(sk_vault *vault, int allow_invalid,
                                 sk_index_stats *stats, char *error,
                                 size_t error_size) {
    for (size_t i = 0; i < vault->note_count; i++) {
        char *contract = NULL;
        size_t contract_size = 0;
        if (sk_note_parse_fresh(vault, i, allow_invalid, &contract, &contract_size,
                                error, error_size) != 0) return -1;
        free(contract);
        stats->refreshed_notes++;
    }
    return 0;
}

static int insert_current_id(sqlite3_stmt *statement, const char *id) {
    sqlite3_reset(statement);
    sqlite3_clear_bindings(statement);
    return bind_text(statement, 1, id) == SQLITE_OK
           && sqlite3_step(statement) == SQLITE_DONE ? 0 : -1;
}

/* Returns one for a reusable row, zero for a cache miss and minus one on error. */
static int load_cached_note(sqlite3_stmt *statement, sk_vault *vault,
                            size_t note_index, int allow_invalid,
                            const char *doc_identity, char *error,
                            size_t error_size) {
    sqlite3_reset(statement);
    sqlite3_clear_bindings(statement);
    if (bind_text(statement, 1, vault->notes[note_index].id) != SQLITE_OK) return -1;
    int step = sqlite3_step(statement);
    if (step == SQLITE_DONE) return 0;
    if (step != SQLITE_ROW) return -1;
    if (sqlite3_column_type(statement, 0) != SQLITE_TEXT
        || sqlite3_column_type(statement, 1) != SQLITE_INTEGER
        || sqlite3_column_type(statement, 2) != SQLITE_TEXT
        || sqlite3_column_type(statement, 3) != SQLITE_INTEGER) return 0;
    const char *hash = (const char *)sqlite3_column_text(statement, 0);
    int64_t source_bytes = sqlite3_column_int64(statement, 1);
    const char *cached_doc_identity = (const char *)sqlite3_column_text(statement, 2);
    int status = sqlite3_column_int(statement, 3);
    if (!hash || !cached_doc_identity
        || strcmp(cached_doc_identity, doc_identity) != 0
        || strcmp(hash, vault->notes[note_index].source_sha256) != 0
        || source_bytes < 0
        || (uint64_t)source_bytes != vault->notes[note_index].source_bytes)
        return 0;
    if (status == 0) {
        if (sqlite3_column_type(statement, 4) != SQLITE_NULL) return 0;
        if (!allow_invalid) {
            set_error(error, error_size,
                      "cached note is invalid; repair it or pass --allow-invalid");
            return -1;
        }
        return sk_note_load_cached_invalid(vault, note_index, error, error_size) == 0
               ? 1 : -1;
    }
    if (status != 1 || sqlite3_column_type(statement, 4) != SQLITE_BLOB) return 0;
    int contract_size = sqlite3_column_bytes(statement, 4);
    const char *contract = sqlite3_column_blob(statement, 4);
    if (!contract || contract_size <= 0
        || (size_t)contract_size > SK_INDEX_CONTRACT_LIMIT) return 0;
    if (sk_note_load_contract(vault, note_index, contract, (size_t)contract_size,
                              error, error_size) != 0) {
        set_error(error, error_size,
                  "cached note contract is invalid; use --rebuild-index");
        return -1;
    }
    return 1;
}

static int store_note(sqlite3_stmt *statement, const sk_note *note,
                      const char *doc_identity, const char *contract,
                      size_t contract_size) {
    sqlite3_reset(statement);
    sqlite3_clear_bindings(statement);
    if (bind_text(statement, 1, note->id) != SQLITE_OK
        || bind_text(statement, 2, note->source_sha256) != SQLITE_OK
        || note->source_bytes > INT64_MAX
        || sqlite3_bind_int64(statement, 3, (sqlite3_int64)note->source_bytes)
             != SQLITE_OK
        || bind_text(statement, 4, doc_identity) != SQLITE_OK
        || sqlite3_bind_int(statement, 5, note->parsed ? 1 : 0) != SQLITE_OK)
        return -1;
    if (note->parsed) {
        if (!contract || contract_size == 0 || contract_size > INT32_MAX
            || sqlite3_bind_blob(statement, 6, contract, (int)contract_size,
                                 SQLITE_TRANSIENT) != SQLITE_OK) return -1;
    } else if (sqlite3_bind_null(statement, 6) != SQLITE_OK) return -1;
    return sqlite3_step(statement) == SQLITE_DONE ? 0 : -1;
}

static int scalar_count(sqlite3 *database, const char *sql, size_t *count,
                        char *error, size_t error_size) {
    sqlite3_stmt *statement = NULL;
    if (sqlite3_prepare_v2(database, sql, -1, &statement, NULL) != SQLITE_OK
        || sqlite3_step(statement) != SQLITE_ROW
        || sqlite3_column_type(statement, 0) != SQLITE_INTEGER) {
        if (statement) sqlite3_finalize(statement);
        set_error(error, error_size, "cannot count derived index rows");
        return -1;
    }
    int64_t value = sqlite3_column_int64(statement, 0);
    int final = sqlite3_step(statement);
    sqlite3_finalize(statement);
    if (value < 0 || (uint64_t)value > SIZE_MAX || final != SQLITE_DONE) {
        set_error(error, error_size, "derived index row count is invalid");
        return -1;
    }
    *count = (size_t)value;
    return 0;
}

static int refresh_database(sqlite3 *database, sk_vault *vault, int allow_invalid,
                            int force_refresh, const char *doc_identity,
                            sk_index_stats *stats, char *error,
                            size_t error_size) {
    const char *prepare_sql[] = {
        "INSERT INTO current_ids(id) VALUES(?1)",
        "SELECT source_sha256,source_bytes,doc_identity,status,contract "
        "FROM notes WHERE id=?1",
        "INSERT INTO notes(id,source_sha256,source_bytes,doc_identity,status,contract) "
        "VALUES(?1,?2,?3,?4,?5,?6) ON CONFLICT(id) DO UPDATE SET "
        "source_sha256=excluded.source_sha256,source_bytes=excluded.source_bytes,"
        "doc_identity=excluded.doc_identity,status=excluded.status,"
        "contract=excluded.contract"
    };
    sqlite3_stmt *current = NULL, *lookup = NULL, *store = NULL;
    if (sqlite_exec_checked(database,
            "BEGIN IMMEDIATE;"
            "DROP TABLE IF EXISTS temp.current_ids;"
            "CREATE TEMP TABLE current_ids(id TEXT PRIMARY KEY) WITHOUT ROWID;",
            error, error_size) != 0) return -1;
    if (sqlite3_prepare_v2(database, prepare_sql[0], -1, &current, NULL) != SQLITE_OK
        || sqlite3_prepare_v2(database, prepare_sql[1], -1, &lookup, NULL) != SQLITE_OK
        || sqlite3_prepare_v2(database, prepare_sql[2], -1, &store, NULL) != SQLITE_OK) {
        set_error(error, error_size, "cannot prepare derived index refresh");
        goto fail;
    }
    for (size_t i = 0; i < vault->note_count; i++) {
        if (insert_current_id(current, vault->notes[i].id) != 0) {
            set_error(error, error_size, "cannot record current note identity");
            goto fail;
        }
        int cached = force_refresh ? 0
                     : load_cached_note(lookup, vault, i, allow_invalid,
                                        doc_identity, error, error_size);
        if (cached < 0) goto fail;
        if (cached > 0) {
            stats->reused_notes++;
            continue;
        }
        char *contract = NULL;
        size_t contract_size = 0;
        if (sk_note_parse_fresh(vault, i, allow_invalid, &contract, &contract_size,
                                error, error_size) != 0) {
            free(contract);
            goto fail;
        }
        if (store_note(store, &vault->notes[i], doc_identity,
                       contract, contract_size) != 0) {
            free(contract);
            set_error(error, error_size, "cannot store refreshed note contract");
            goto fail;
        }
        free(contract);
        stats->refreshed_notes++;
    }
    if (scalar_count(database,
            "SELECT count(*) FROM notes WHERE id NOT IN (SELECT id FROM current_ids)",
            &stats->removed_notes, error, error_size) != 0
        || sqlite_exec_checked(database,
            "DELETE FROM notes WHERE id NOT IN (SELECT id FROM current_ids);",
            error, error_size) != 0
        || sqlite_exec_checked(database, "COMMIT", error, error_size) != 0)
        goto fail_no_rollback;
    sqlite3_finalize(store); sqlite3_finalize(lookup); sqlite3_finalize(current);
    return 0;

fail:
    sqlite3_finalize(store); sqlite3_finalize(lookup); sqlite3_finalize(current);
    (void)sqlite3_exec(database, "ROLLBACK", NULL, NULL, NULL);
    return -1;
fail_no_rollback:
    sqlite3_finalize(store); sqlite3_finalize(lookup); sqlite3_finalize(current);
    (void)sqlite3_exec(database, "ROLLBACK", NULL, NULL, NULL);
    return -1;
}

int sk_index_load_contracts(sk_vault *vault, int allow_invalid,
                            sk_index_mode index_mode, sk_index_stats *stats,
                            char *error, size_t error_size) {
    sk_index_stats local = {0};
    if (!stats) stats = &local;
    memset(stats, 0, sizeof(*stats));
    char doc_identity[SK_DOC_IDENTITY_LIMIT + 1U];
    if (sk_doc_identity(doc_identity, error, error_size) != 0) return -1;
    if (index_mode == SK_INDEX_DISABLED)
        return load_without_database(vault, allow_invalid, stats, error, error_size);

    char path[SK_PATH_LIMIT + 1U];
    char identity[SK_HASH_HEX_SIZE];
    int path_status = cache_path(vault, path, identity, error, error_size);
    if (path_status == 1 && index_mode == SK_INDEX_AUTO)
        return load_without_database(vault, allow_invalid, stats, error, error_size);
    if (path_status != 0) {
        if (path_status == 1)
            set_error(error, error_size, "no private index directory is available");
        return -1;
    }
    if (index_mode == SK_INDEX_REBUILD
        && remove_database(path, error, error_size) != 0) return -1;
    sqlite3 *database = NULL;
    if (open_database(path, identity, &database, error, error_size) != 0) return -1;
    stats->persistent = 1;
    int result = refresh_database(database, vault, allow_invalid,
                                  index_mode == SK_INDEX_REBUILD, doc_identity,
                                  stats, error, error_size);
    if (sqlite3_close(database) != SQLITE_OK && result == 0) {
        set_error(error, error_size, "cannot close derived index database");
        return -1;
    }
    return result;
}
