// SPDX-License-Identifier: MIT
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

#define SK_SEARCH_SQLITE_APPLICATION_ID 0x534b5331
#define SK_SEARCH_SQLITE_USER_VERSION 1

typedef struct {
    fts5_tokenizer_v2 *methods;
    Fts5Tokenizer *instance;
} sk_tokenizer;

typedef struct {
    char values[SK_SEARCH_MAX_TERMS][SK_SEARCH_TOKEN_LIMIT + 1U];
    size_t sizes[SK_SEARCH_MAX_TERMS];
    size_t count;
    int failed;
} sk_query_terms;

typedef struct {
    const sk_query_terms *terms;
    size_t start;
    size_t end;
    int found;
} sk_match_location;

static void set_error(char *error, size_t size, const char *format, ...) {
    if (!error || size == 0) return;
    va_list arguments;
    va_start(arguments, format);
    (void)vsnprintf(error, size, format, arguments);
    va_end(arguments);
}

static int utf8_valid(const unsigned char *data, size_t size) {
    size_t offset = 0;
    while (offset < size) {
        unsigned char ch = data[offset++];
        if (ch < 0x80U) {
            if (ch == 0) return 0;
            continue;
        }
        unsigned length = 0;
        uint32_t code = 0;
        if ((ch & 0xe0U) == 0xc0U) {
            length = 2; code = ch & 0x1fU;
            if (code < 2U) return 0;
        } else if ((ch & 0xf0U) == 0xe0U) {
            length = 3; code = ch & 0x0fU;
        } else if ((ch & 0xf8U) == 0xf0U) {
            length = 4; code = ch & 0x07U;
        } else return 0;
        if (offset + length - 1U > size) return 0;
        for (unsigned index = 1; index < length; index++) {
            unsigned char next = data[offset++];
            if ((next & 0xc0U) != 0x80U) return 0;
            code = (code << 6) | (next & 0x3fU);
        }
        if ((length == 3 && code < 0x800U)
            || (length == 4 && code < 0x10000U)
            || code > 0x10ffffU || (code >= 0xd800U && code <= 0xdfffU)) return 0;
    }
    return 1;
}

static int source_searchable(const char *data, size_t size) {
    return data && memchr(data, '\0', size) == NULL
           && utf8_valid((const unsigned char *)data, size);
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
    for (unsigned index = 0; index < digest_size; index++)
        (void)snprintf(output + index * 2U, 3U, "%02x", digest[index]);
    output[64] = '\0';
    return 0;
}

static int ensure_private_directory(const char *path, char *error, size_t error_size) {
    struct stat status;
    if (lstat(path, &status) == 0) {
        if (!S_ISDIR(status.st_mode) || S_ISLNK(status.st_mode)
            || status.st_uid != geteuid() || (status.st_mode & 0077) != 0) {
            set_error(error, error_size,
                      "search cache directory must be private, owned and non-symlinked");
            return -1;
        }
        return 0;
    }
    if (errno != ENOENT || mkdir(path, 0700) != 0) {
        set_error(error, error_size, "cannot create private search cache directory");
        return -1;
    }
    if (lstat(path, &status) != 0 || !S_ISDIR(status.st_mode)
        || S_ISLNK(status.st_mode) || status.st_uid != geteuid()
        || (status.st_mode & 0077) != 0) {
        set_error(error, error_size, "cannot verify private search cache directory");
        return -1;
    }
    return 0;
}

/* Returns one when no cache location is available in the environment. */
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

static int search_cache_path(const sk_vault *vault,
                             char output[SK_PATH_LIMIT + 1U],
                             char identity[SK_HASH_HEX_SIZE],
                             char *error, size_t error_size) {
    char base[SK_PATH_LIMIT + 1U];
    int status = cache_base(base, error, error_size);
    if (status != 0) return status;
    if (ensure_private_directory(base, error, error_size) != 0) return -1;
    char application[SK_PATH_LIMIT + 1U];
    char search[SK_PATH_LIMIT + 1U];
    int application_size = snprintf(application, sizeof(application),
                                    "%s/synapse-knowledge", base);
    int search_size = application_size < 0 ? -1
        : snprintf(search, sizeof(search), "%s/search", application);
    if (application_size < 0 || search_size < 0
        || (size_t)application_size >= sizeof(application)
        || (size_t)search_size >= sizeof(search)) {
        set_error(error, error_size, "derived search cache path exceeds bound");
        return -1;
    }
    if (ensure_private_directory(application, error, error_size) != 0
        || ensure_private_directory(search, error, error_size) != 0) return -1;
    if (sha256_text(vault->root, identity) != 0) {
        set_error(error, error_size, "cannot derive private vault search identity");
        return -1;
    }
    int path_size = snprintf(output, SK_PATH_LIMIT + 1U, "%s/%s.sqlite3",
                             search, identity);
    if (path_size < 0 || path_size > (int)SK_PATH_LIMIT) {
        set_error(error, error_size, "derived search database path exceeds bound");
        return -1;
    }
    return 0;
}

static int remove_one(const char *path, char *error, size_t error_size) {
    struct stat status;
    if (lstat(path, &status) != 0) {
        if (errno == ENOENT) return 0;
        set_error(error, error_size, "cannot inspect derived search database");
        return -1;
    }
    if (S_ISDIR(status.st_mode)) {
        set_error(error, error_size, "derived search path names a directory");
        return -1;
    }
    if (unlink(path) != 0) {
        set_error(error, error_size, "cannot remove derived search database");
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
    set_error(error, error_size, "derived search database operation failed");
    return -1;
}

static int pragma_integer(sqlite3 *database, const char *sql, int *value,
                          char *error, size_t error_size) {
    sqlite3_stmt *statement = NULL;
    int result = sqlite3_prepare_v2(database, sql, -1, &statement, NULL);
    if (result != SQLITE_OK || sqlite3_step(statement) != SQLITE_ROW
        || sqlite3_column_type(statement, 0) != SQLITE_INTEGER) {
        if (statement) sqlite3_finalize(statement);
        set_error(error, error_size, "cannot validate derived search database");
        return -1;
    }
    *value = sqlite3_column_int(statement, 0);
    result = sqlite3_step(statement);
    sqlite3_finalize(statement);
    if (result != SQLITE_DONE) {
        set_error(error, error_size, "derived search pragma returned extra data");
        return -1;
    }
    return 0;
}

static int scalar_count(sqlite3 *database, const char *sql, size_t *count,
                        char *error, size_t error_size) {
    sqlite3_stmt *statement = NULL;
    if (sqlite3_prepare_v2(database, sql, -1, &statement, NULL) != SQLITE_OK
        || sqlite3_step(statement) != SQLITE_ROW
        || sqlite3_column_type(statement, 0) != SQLITE_INTEGER) {
        if (statement) sqlite3_finalize(statement);
        set_error(error, error_size, "cannot count derived search rows");
        return -1;
    }
    sqlite3_int64 value = sqlite3_column_int64(statement, 0);
    int final = sqlite3_step(statement);
    sqlite3_finalize(statement);
    if (value < 0 || (uint64_t)value > SIZE_MAX || final != SQLITE_DONE) {
        set_error(error, error_size, "derived search row count is invalid");
        return -1;
    }
    *count = (size_t)value;
    return 0;
}

static int bind_text(sqlite3_stmt *statement, int index,
                     const char *value, size_t size) {
    if (size > INT32_MAX) return SQLITE_TOOBIG;
    return sqlite3_bind_text(statement, index, value, (int)size, SQLITE_TRANSIENT);
}

static int initialize_database(sqlite3 *database, const char *identity,
                               char *error, size_t error_size) {
    int application_id = 0;
    int user_version = 0;
    if (pragma_integer(database, "PRAGMA application_id", &application_id,
                       error, error_size) != 0
        || pragma_integer(database, "PRAGMA user_version", &user_version,
                          error, error_size) != 0) return -1;
    if (application_id == 0 && user_version == 0) {
        size_t objects = 0;
        if (scalar_count(database,
                "SELECT count(*) FROM sqlite_schema WHERE name NOT LIKE 'sqlite_%'",
                &objects, error, error_size) != 0) return -1;
        if (objects != 0) {
            set_error(error, error_size,
                      "unrecognized search schema; use --rebuild-search-index");
            return -1;
        }
        const char *schema =
            "BEGIN IMMEDIATE;"
            "PRAGMA application_id=1397445425;"
            "PRAGMA user_version=1;"
            "CREATE TABLE metadata("
            " key TEXT PRIMARY KEY NOT NULL,"
            " value TEXT NOT NULL"
            ") WITHOUT ROWID;"
            "CREATE TABLE documents("
            " rowid INTEGER PRIMARY KEY,"
            " id TEXT UNIQUE NOT NULL,"
            " source_sha256 TEXT NOT NULL CHECK(length(source_sha256)=64),"
            " source_bytes INTEGER NOT NULL CHECK(source_bytes>=0),"
            " searchable INTEGER NOT NULL CHECK(searchable IN (0,1))"
            ");"
            "CREATE VIRTUAL TABLE search USING fts5("
            "body,content='',contentless_delete=1,"
            "tokenize='unicode61 remove_diacritics 2');";
        if (sqlite_exec_checked(database, schema, error, error_size) != 0) {
            (void)sqlite3_exec(database, "ROLLBACK", NULL, NULL, NULL);
            set_error(error, error_size,
                      "cannot initialize contentless FTS5 search schema");
            return -1;
        }
        sqlite3_stmt *insert = NULL;
        if (sqlite3_prepare_v2(database,
                "INSERT INTO metadata(key,value) VALUES('vaultIdentity',?1)",
                -1, &insert, NULL) != SQLITE_OK
            || bind_text(insert, 1, identity, strlen(identity)) != SQLITE_OK
            || sqlite3_step(insert) != SQLITE_DONE) {
            if (insert) sqlite3_finalize(insert);
            (void)sqlite3_exec(database, "ROLLBACK", NULL, NULL, NULL);
            set_error(error, error_size,
                      "cannot bind search database to vault identity");
            return -1;
        }
        sqlite3_finalize(insert);
        if (sqlite_exec_checked(database, "COMMIT", error, error_size) != 0) {
            (void)sqlite3_exec(database, "ROLLBACK", NULL, NULL, NULL);
            return -1;
        }
        return 0;
    }
    if (application_id != SK_SEARCH_SQLITE_APPLICATION_ID
        || user_version != SK_SEARCH_SQLITE_USER_VERSION) {
        set_error(error, error_size,
                  "unsupported search schema; use --rebuild-search-index");
        return -1;
    }
    size_t objects = 0;
    size_t expected = 0;
    if (scalar_count(database,
            "SELECT count(*) FROM sqlite_schema WHERE name NOT LIKE 'sqlite_%'",
            &objects, error, error_size) != 0
        || scalar_count(database,
            "SELECT count(*) FROM sqlite_schema WHERE type='table' AND name IN ("
            "'metadata','documents','search','search_config','search_data',"
            "'search_docsize','search_idx')",
            &expected, error, error_size) != 0
        || objects != 7U || expected != 7U) {
        set_error(error, error_size,
                  "search schema has undeclared objects; use --rebuild-search-index");
        return -1;
    }
    sqlite3_stmt *schema_statement = NULL;
    const char *expected_schema =
        "CREATE VIRTUAL TABLE search USING fts5(body,content='',"
        "contentless_delete=1,tokenize='unicode61 remove_diacritics 2')";
    if (sqlite3_prepare_v2(database,
            "SELECT sql FROM sqlite_schema WHERE type='table' AND name='search'",
            -1, &schema_statement, NULL) != SQLITE_OK
        || sqlite3_step(schema_statement) != SQLITE_ROW
        || sqlite3_column_type(schema_statement, 0) != SQLITE_TEXT
        || strcmp((const char *)sqlite3_column_text(schema_statement, 0),
                  expected_schema) != 0
        || sqlite3_step(schema_statement) != SQLITE_DONE) {
        if (schema_statement) sqlite3_finalize(schema_statement);
        set_error(error, error_size,
                  "search table is not contentless; use --rebuild-search-index");
        return -1;
    }
    sqlite3_finalize(schema_statement);
    int secure_delete_pragma = 0;
    if (pragma_integer(database, "PRAGMA secure_delete",
                       &secure_delete_pragma, error, error_size) != 0
        || secure_delete_pragma != 1) {
        set_error(error, error_size,
                  "search secure-delete pragma is invalid; use --rebuild-search-index");
        return -1;
    }
    size_t config_rows = 0;
    if (scalar_count(database, "SELECT count(*) FROM search_config",
                     &config_rows, error, error_size) != 0
        || config_rows != 1U) {
        set_error(error, error_size,
                  "search configuration is invalid; use --rebuild-search-index");
        return -1;
    }
    sqlite3_stmt *configuration = NULL;
    if (sqlite3_prepare_v2(database,
            "SELECT v FROM search_config WHERE k='version'", -1,
            &configuration, NULL) != SQLITE_OK
        || sqlite3_step(configuration) != SQLITE_ROW
        || sqlite3_column_type(configuration, 0) != SQLITE_INTEGER
        || sqlite3_column_int(configuration, 0) != 4
        || sqlite3_step(configuration) != SQLITE_DONE) {
        if (configuration) sqlite3_finalize(configuration);
        set_error(error, error_size,
                  "search configuration is invalid; use --rebuild-search-index");
        return -1;
    }
    sqlite3_finalize(configuration);
    size_t metadata_count = 0;
    if (scalar_count(database, "SELECT count(*) FROM metadata", &metadata_count,
                     error, error_size) != 0 || metadata_count != 1U) {
        set_error(error, error_size,
                  "search metadata is invalid; use --rebuild-search-index");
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
                  "search vault identity is invalid; use --rebuild-search-index");
        return -1;
    }
    const char *stored = (const char *)sqlite3_column_text(statement, 0);
    if (!stored || strcmp(stored, identity) != 0
        || sqlite3_step(statement) != SQLITE_DONE) {
        sqlite3_finalize(statement);
        set_error(error, error_size,
                  "search vault identity is invalid; use --rebuild-search-index");
        return -1;
    }
    sqlite3_finalize(statement);
    return 0;
}

static int configure_database(sqlite3 *database, const char *identity,
                              int persistent, const char *path,
                              char *error, size_t error_size) {
    (void)sqlite3_extended_result_codes(database, 1);
    (void)sqlite3_busy_timeout(database, 2000);
    (void)sqlite3_enable_load_extension(database, 0);
#ifdef SQLITE_DBCONFIG_DEFENSIVE
    (void)sqlite3_db_config(database, SQLITE_DBCONFIG_DEFENSIVE, 1, NULL);
#endif
#ifdef SQLITE_DBCONFIG_TRUSTED_SCHEMA
    (void)sqlite3_db_config(database, SQLITE_DBCONFIG_TRUSTED_SCHEMA, 0, NULL);
#endif
    (void)sqlite3_limit(database, SQLITE_LIMIT_LENGTH,
                        (int)SK_TOTAL_SOURCE_LIMIT + 1024);
    (void)sqlite3_limit(database, SQLITE_LIMIT_SQL_LENGTH, 1024 * 1024);
    const char *pragmas = persistent
        ? "PRAGMA trusted_schema=OFF;PRAGMA foreign_keys=ON;"
          "PRAGMA secure_delete=ON;PRAGMA temp_store=MEMORY;"
          "PRAGMA journal_mode=WAL;PRAGMA synchronous=NORMAL;"
        : "PRAGMA trusted_schema=OFF;PRAGMA foreign_keys=ON;"
          "PRAGMA secure_delete=ON;PRAGMA temp_store=MEMORY;";
    if (sqlite_exec_checked(database, pragmas, error, error_size) != 0
        || initialize_database(database, identity, error, error_size) != 0) return -1;
    int page_size = 0;
    if (pragma_integer(database, "PRAGMA page_size", &page_size,
                       error, error_size) != 0 || page_size <= 0) return -1;
    uint64_t pages = SK_SEARCH_DATABASE_LIMIT / (uint64_t)page_size;
    if (pages == 0 || pages > INT32_MAX) pages = INT32_MAX;
    char maximum[96];
    (void)snprintf(maximum, sizeof(maximum), "PRAGMA max_page_count=%llu",
                   (unsigned long long)pages);
    int actual = 0;
    if (pragma_integer(database, maximum, &actual, error, error_size) != 0
        || actual <= 0) return -1;
    if (persistent) {
        struct stat status;
        if (!path || chmod(path, 0600) != 0 || lstat(path, &status) != 0
            || !S_ISREG(status.st_mode) || S_ISLNK(status.st_mode)
            || status.st_uid != geteuid() || status.st_nlink != 1
            || (status.st_mode & 0077) != 0) {
            set_error(error, error_size,
                      "cannot protect private derived search database");
            return -1;
        }
    }
    return 0;
}

static int open_database(const char *path, const char *identity, int persistent,
                         sqlite3 **database_out, char *error, size_t error_size) {
    if (persistent) {
        struct stat status;
        if (lstat(path, &status) == 0) {
            if (!S_ISREG(status.st_mode) || S_ISLNK(status.st_mode)
                || status.st_uid != geteuid() || status.st_nlink != 1
                || (status.st_mode & 0077) != 0) {
                set_error(error, error_size,
                          "search index must be a private owned regular file");
                return -1;
            }
        } else if (errno != ENOENT) {
            set_error(error, error_size, "cannot inspect private search index");
            return -1;
        }
    }
    mode_t previous_umask = umask(0077);
    int flags = SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE | SQLITE_OPEN_FULLMUTEX;
#ifdef SQLITE_OPEN_NOFOLLOW
    if (persistent) flags |= SQLITE_OPEN_NOFOLLOW;
#endif
    sqlite3 *database = NULL;
    int result = sqlite3_open_v2(persistent ? path : ":memory:", &database,
                                 flags, NULL);
    (void)umask(previous_umask);
    if (result != SQLITE_OK || !database) {
        if (database) sqlite3_close(database);
        set_error(error, error_size, "cannot open private derived search index");
        return -1;
    }
    if (configure_database(database, identity, persistent, path,
                           error, error_size) != 0) {
        sqlite3_close(database);
        return -1;
    }
    *database_out = database;
    return 0;
}

static int insert_current_id(sqlite3_stmt *statement, const char *id) {
    sqlite3_reset(statement);
    sqlite3_clear_bindings(statement);
    return bind_text(statement, 1, id, strlen(id)) == SQLITE_OK
           && sqlite3_step(statement) == SQLITE_DONE ? 0 : -1;
}

/* Returns one for a reusable row, zero for refresh and minus one on error. */
static int reusable_document(sqlite3_stmt *statement, sqlite3_stmt *fts_row,
                             const sk_note *note, int *searchable) {
    sqlite3_reset(statement);
    sqlite3_clear_bindings(statement);
    if (bind_text(statement, 1, note->id, strlen(note->id)) != SQLITE_OK) return -1;
    int step = sqlite3_step(statement);
    if (step == SQLITE_DONE) return 0;
    if (step != SQLITE_ROW
        || sqlite3_column_type(statement, 0) != SQLITE_INTEGER
        || sqlite3_column_int64(statement, 0) <= 0
        || sqlite3_column_type(statement, 1) != SQLITE_TEXT
        || sqlite3_column_type(statement, 2) != SQLITE_INTEGER
        || sqlite3_column_type(statement, 3) != SQLITE_INTEGER) return -1;
    const char *hash = (const char *)sqlite3_column_text(statement, 1);
    sqlite3_int64 bytes = sqlite3_column_int64(statement, 2);
    int indexed = sqlite3_column_int(statement, 3);
    int matches = hash && bytes >= 0 && indexed >= 0 && indexed <= 1
                  && strcmp(hash, note->source_sha256) == 0
                  && (uint64_t)bytes == note->source_bytes;
    int final = sqlite3_step(statement);
    if (!hash || bytes < 0 || indexed < 0 || indexed > 1
        || final != SQLITE_DONE) return -1;
    if (!matches) return 0;
    sqlite3_reset(fts_row);
    sqlite3_clear_bindings(fts_row);
    if (bind_text(fts_row, 1, note->id, strlen(note->id)) != SQLITE_OK
        || sqlite3_step(fts_row) != SQLITE_ROW
        || sqlite3_column_type(fts_row, 0) != SQLITE_INTEGER) return -1;
    sqlite3_int64 fts_count = sqlite3_column_int64(fts_row, 0);
    if (sqlite3_step(fts_row) != SQLITE_DONE || fts_count != indexed) return -1;
    *searchable = indexed;
    return 1;
}

static int refresh_one(sqlite3_stmt *lookup, sqlite3_stmt *fts_row,
                       sqlite3_stmt *remove_fts, sqlite3_stmt *upsert,
                       sqlite3_stmt *insert_fts, const sk_vault *vault,
                       size_t note_index, int force,
                       sk_search_index_stats *stats,
                       char *error, size_t error_size) {
    const sk_note *note = &vault->notes[note_index];
    int searchable = 0;
    int reusable = force ? 0
                         : reusable_document(lookup, fts_row, note, &searchable);
    if (reusable < 0) {
        set_error(error, error_size,
                  "derived search document row is invalid; use --rebuild-search-index");
        return -1;
    }
    if (reusable > 0) {
        stats->reused_notes++;
        if (searchable) stats->searchable_notes++;
        else stats->unsearchable_notes++;
        return 0;
    }

    char *source = NULL;
    size_t source_size = 0;
    if (sk_note_read_source(vault, note_index, &source, &source_size,
                            error, error_size) != 0) return -1;
    searchable = source_searchable(source, source_size);

    sqlite3_reset(remove_fts);
    sqlite3_clear_bindings(remove_fts);
    if (bind_text(remove_fts, 1, note->id, strlen(note->id)) != SQLITE_OK
        || sqlite3_step(remove_fts) != SQLITE_DONE) {
        free(source);
        set_error(error, error_size, "cannot replace derived search tokens");
        return -1;
    }
    sqlite3_reset(upsert);
    sqlite3_clear_bindings(upsert);
    if (bind_text(upsert, 1, note->id, strlen(note->id)) != SQLITE_OK
        || bind_text(upsert, 2, note->source_sha256, 64U) != SQLITE_OK
        || note->source_bytes > INT64_MAX
        || sqlite3_bind_int64(upsert, 3, (sqlite3_int64)note->source_bytes)
             != SQLITE_OK
        || sqlite3_bind_int(upsert, 4, searchable) != SQLITE_OK
        || sqlite3_step(upsert) != SQLITE_DONE) {
        free(source);
        set_error(error, error_size, "cannot store derived search document identity");
        return -1;
    }
    if (searchable) {
        sqlite3_reset(insert_fts);
        sqlite3_clear_bindings(insert_fts);
        if (bind_text(insert_fts, 1, note->id, strlen(note->id)) != SQLITE_OK
            || bind_text(insert_fts, 2, source, source_size) != SQLITE_OK
            || sqlite3_step(insert_fts) != SQLITE_DONE) {
            free(source);
            set_error(error, error_size, "cannot index bounded Markdown source");
            return -1;
        }
        stats->searchable_notes++;
    } else stats->unsearchable_notes++;
    free(source);
    stats->refreshed_notes++;
    return 0;
}

static int refresh_database(sqlite3 *database, const sk_vault *vault, int force,
                            sk_search_index_stats *stats,
                            char *error, size_t error_size) {
    const char *sql[] = {
        "INSERT INTO current_ids(id) VALUES(?1)",
        "SELECT rowid,source_sha256,source_bytes,searchable FROM documents WHERE id=?1",
        "SELECT count(*) FROM search WHERE rowid IN "
        "(SELECT rowid FROM documents WHERE id=?1)",
        "DELETE FROM search WHERE rowid IN (SELECT rowid FROM documents WHERE id=?1)",
        "INSERT INTO documents(id,source_sha256,source_bytes,searchable) "
        "VALUES(?1,?2,?3,?4) ON CONFLICT(id) DO UPDATE SET "
        "source_sha256=excluded.source_sha256,source_bytes=excluded.source_bytes,"
        "searchable=excluded.searchable",
        "INSERT INTO search(rowid,body) "
        "SELECT rowid,?2 FROM documents WHERE id=?1"
    };
    sqlite3_stmt *current = NULL;
    sqlite3_stmt *lookup = NULL;
    sqlite3_stmt *fts_row = NULL;
    sqlite3_stmt *remove_fts = NULL;
    sqlite3_stmt *upsert = NULL;
    sqlite3_stmt *insert_fts = NULL;
    if (sqlite_exec_checked(database,
            "BEGIN IMMEDIATE;DROP TABLE IF EXISTS temp.current_ids;"
            "CREATE TEMP TABLE current_ids(id TEXT PRIMARY KEY) WITHOUT ROWID;",
            error, error_size) != 0) return -1;
    if (sqlite3_prepare_v2(database, sql[0], -1, &current, NULL) != SQLITE_OK
        || sqlite3_prepare_v2(database, sql[1], -1, &lookup, NULL) != SQLITE_OK
        || sqlite3_prepare_v2(database, sql[2], -1, &fts_row, NULL) != SQLITE_OK
        || sqlite3_prepare_v2(database, sql[3], -1, &remove_fts, NULL) != SQLITE_OK
        || sqlite3_prepare_v2(database, sql[4], -1, &upsert, NULL) != SQLITE_OK
        || sqlite3_prepare_v2(database, sql[5], -1, &insert_fts, NULL) != SQLITE_OK) {
        set_error(error, error_size, "cannot prepare derived search refresh");
        goto fail;
    }
    for (size_t index = 0; index < vault->note_count; index++) {
        if (insert_current_id(current, vault->notes[index].id) != 0) {
            set_error(error, error_size, "cannot record current search identity");
            goto fail;
        }
        if (refresh_one(lookup, fts_row, remove_fts, upsert, insert_fts,
                        vault, index, force, stats, error, error_size) != 0) goto fail;
    }
    if (scalar_count(database,
            "SELECT count(*) FROM documents WHERE id NOT IN (SELECT id FROM current_ids)",
            &stats->removed_notes, error, error_size) != 0
        || sqlite_exec_checked(database,
            "DELETE FROM search WHERE rowid IN (SELECT rowid FROM documents "
            "WHERE id NOT IN (SELECT id FROM current_ids));"
            "DELETE FROM documents WHERE id NOT IN (SELECT id FROM current_ids);",
            error, error_size) != 0) goto fail;
    size_t documents = 0;
    size_t searchable = 0;
    size_t tokens = 0;
    if (scalar_count(database, "SELECT count(*) FROM documents", &documents,
                     error, error_size) != 0
        || scalar_count(database,
            "SELECT count(*) FROM documents WHERE searchable=1", &searchable,
            error, error_size) != 0
        || scalar_count(database, "SELECT count(*) FROM search", &tokens,
                        error, error_size) != 0
        || documents != vault->note_count || searchable != stats->searchable_notes
        || tokens != searchable
        || stats->searchable_notes + stats->unsearchable_notes != vault->note_count) {
        set_error(error, error_size,
                  "derived search generation is inconsistent; use --rebuild-search-index");
        goto fail;
    }
    if (sqlite_exec_checked(database,
            "INSERT INTO search(search) VALUES('integrity-check');COMMIT;",
            error, error_size) != 0) goto fail_no_rollback;
    sqlite3_finalize(insert_fts); sqlite3_finalize(upsert);
    sqlite3_finalize(remove_fts); sqlite3_finalize(fts_row);
    sqlite3_finalize(lookup); sqlite3_finalize(current);
    return 0;

fail:
    sqlite3_finalize(insert_fts); sqlite3_finalize(upsert);
    sqlite3_finalize(remove_fts); sqlite3_finalize(fts_row);
    sqlite3_finalize(lookup); sqlite3_finalize(current);
    (void)sqlite3_exec(database, "ROLLBACK", NULL, NULL, NULL);
    return -1;
fail_no_rollback:
    sqlite3_finalize(insert_fts); sqlite3_finalize(upsert);
    sqlite3_finalize(remove_fts); sqlite3_finalize(fts_row);
    sqlite3_finalize(lookup); sqlite3_finalize(current);
    (void)sqlite3_exec(database, "ROLLBACK", NULL, NULL, NULL);
    return -1;
}

static int prepare_database(const sk_vault *vault, sk_search_index_mode mode,
                            sqlite3 **database_out, sk_search_index_stats *stats,
                            char *error, size_t error_size) {
    memset(stats, 0, sizeof(*stats));
    char identity[SK_HASH_HEX_SIZE];
    if (sha256_text(vault->root, identity) != 0) {
        set_error(error, error_size, "cannot derive bounded search identity");
        return -1;
    }
    int persistent = mode != SK_SEARCH_INDEX_DISABLED;
    char path[SK_PATH_LIMIT + 1U] = {0};
    if (persistent) {
        int path_status = search_cache_path(vault, path, identity,
                                            error, error_size);
        if (path_status == 1 && mode == SK_SEARCH_INDEX_AUTO) persistent = 0;
        else if (path_status != 0) {
            if (path_status == 1)
                set_error(error, error_size,
                          "no private search cache directory is available");
            return -1;
        }
    }
    if (persistent && mode == SK_SEARCH_INDEX_REBUILD
        && remove_database(path, error, error_size) != 0) return -1;
    sqlite3 *database = NULL;
    if (open_database(path, identity, persistent, &database,
                      error, error_size) != 0) return -1;
    stats->persistent = persistent;
    int force = !persistent || mode == SK_SEARCH_INDEX_REBUILD;
    if (refresh_database(database, vault, force, stats,
                         error, error_size) != 0) {
        sqlite3_close(database);
        return -1;
    }
    *database_out = database;
    return 0;
}

int sk_search_refresh(const sk_vault *vault, sk_search_index_mode mode,
                      sk_search_index_stats *stats,
                      char *error, size_t error_size) {
    if (!vault || !stats || mode == SK_SEARCH_INDEX_DISABLED) {
        set_error(error, error_size, "persistent search refresh requires a cache");
        return -1;
    }
    sqlite3 *database = NULL;
    if (prepare_database(vault, mode, &database, stats,
                         error, error_size) != 0) return -1;
    if (sqlite3_close(database) != SQLITE_OK) {
        set_error(error, error_size, "cannot close derived search database");
        return -1;
    }
    return 0;
}

static int fts_api(sqlite3 *database, fts5_api **api_out) {
    *api_out = NULL;
    sqlite3_stmt *statement = NULL;
    if (sqlite3_prepare_v2(database, "SELECT fts5(?1)", -1,
                           &statement, NULL) != SQLITE_OK) return -1;
    int bound = sqlite3_bind_pointer(statement, 1, api_out,
                                     "fts5_api_ptr", NULL);
    int stepped = bound == SQLITE_OK ? sqlite3_step(statement) : SQLITE_ERROR;
    sqlite3_finalize(statement);
    return stepped == SQLITE_ROW && *api_out ? 0 : -1;
}

static int tokenizer_open(sqlite3 *database, sk_tokenizer *tokenizer,
                          char *error, size_t error_size) {
    memset(tokenizer, 0, sizeof(*tokenizer));
    fts5_api *api = NULL;
    void *context = NULL;
    if (fts_api(database, &api) != 0 || api->iVersion < 3
        || !api->xFindTokenizer_v2
        || api->xFindTokenizer_v2(api, "unicode61", &context,
                                  &tokenizer->methods) != SQLITE_OK
        || !tokenizer->methods || !tokenizer->methods->xCreate
        || !tokenizer->methods->xDelete || !tokenizer->methods->xTokenize) {
        set_error(error, error_size, "SQLite FTS5 unicode61 tokenizer is unavailable");
        return -1;
    }
    const char *arguments[] = {"remove_diacritics", "2"};
    if (tokenizer->methods->xCreate(context, arguments, 2,
                                    &tokenizer->instance) != SQLITE_OK
        || !tokenizer->instance) {
        set_error(error, error_size, "cannot create bounded search tokenizer");
        return -1;
    }
    return 0;
}

static void tokenizer_close(sk_tokenizer *tokenizer) {
    if (tokenizer && tokenizer->methods && tokenizer->instance)
        tokenizer->methods->xDelete(tokenizer->instance);
    if (tokenizer) memset(tokenizer, 0, sizeof(*tokenizer));
}

static int collect_query_token(void *opaque, int flags, const char *token,
                               int token_size, int start, int end) {
    (void)flags; (void)start; (void)end;
    sk_query_terms *terms = opaque;
    if (!terms || !token || token_size <= 0
        || (size_t)token_size > SK_SEARCH_TOKEN_LIMIT) {
        if (terms) terms->failed = 1;
        return SQLITE_TOOBIG;
    }
    for (size_t index = 0; index < terms->count; index++) {
        if (terms->sizes[index] == (size_t)token_size
            && memcmp(terms->values[index], token, (size_t)token_size) == 0)
            return SQLITE_OK;
    }
    if (terms->count >= SK_SEARCH_MAX_TERMS) {
        terms->failed = 1;
        return SQLITE_TOOBIG;
    }
    memcpy(terms->values[terms->count], token, (size_t)token_size);
    terms->values[terms->count][token_size] = '\0';
    terms->sizes[terms->count] = (size_t)token_size;
    terms->count++;
    return SQLITE_OK;
}

static int query_terms(const sk_tokenizer *tokenizer, const char *query,
                       sk_query_terms *terms, char **expression_out,
                       char *error, size_t error_size) {
    memset(terms, 0, sizeof(*terms));
    *expression_out = NULL;
    size_t query_size = query ? strlen(query) : 0;
    if (query_size == 0 || query_size > SK_SEARCH_QUERY_LIMIT
        || !utf8_valid((const unsigned char *)query, query_size)) {
        set_error(error, error_size, "search query must be bounded valid UTF-8");
        return -1;
    }
    for (size_t index = 0; index < query_size; index++) {
        unsigned char ch = (unsigned char)query[index];
        if (ch < 0x20U || ch == 0x7fU) {
            set_error(error, error_size, "search query contains a control character");
            return -1;
        }
    }
    int tokenized = tokenizer->methods->xTokenize(
        tokenizer->instance, terms, FTS5_TOKENIZE_QUERY,
        query, (int)query_size, NULL, 0, collect_query_token);
    if (tokenized != SQLITE_OK || terms->failed || terms->count == 0) {
        set_error(error, error_size,
                  "search query has no bounded searchable terms");
        return -1;
    }
    size_t capacity = 1U;
    for (size_t index = 0; index < terms->count; index++) {
        if (capacity > SIZE_MAX - terms->sizes[index] * 2U - 12U) return -1;
        capacity += terms->sizes[index] * 2U + 12U;
    }
    char *expression = malloc(capacity);
    if (!expression) return -1;
    size_t used = 0;
    for (size_t index = 0; index < terms->count; index++) {
        if (index) {
            memcpy(expression + used, " AND ", 5U);
            used += 5U;
        }
        expression[used++] = '"';
        for (size_t offset = 0; offset < terms->sizes[index]; offset++) {
            char ch = terms->values[index][offset];
            if (ch == '"') expression[used++] = '"';
            expression[used++] = ch;
        }
        expression[used++] = '"';
        expression[used++] = '*';
    }
    expression[used] = '\0';
    *expression_out = expression;
    return 0;
}

static int locate_match_token(void *opaque, int flags, const char *token,
                              int token_size, int start, int end) {
    (void)flags;
    sk_match_location *location = opaque;
    if (!location || !token || token_size <= 0 || start < 0 || end <= start)
        return SQLITE_ERROR;
    for (size_t index = 0; index < location->terms->count; index++) {
        size_t term_size = location->terms->sizes[index];
        if ((size_t)token_size >= term_size
            && memcmp(token, location->terms->values[index], term_size) == 0) {
            if (!location->found || (size_t)start < location->start) {
                location->start = (size_t)start;
                location->end = (size_t)end;
                location->found = 1;
            }
        }
    }
    return SQLITE_OK;
}

static int build_snippet(const sk_tokenizer *tokenizer,
                         const sk_query_terms *terms,
                         const char *source, size_t source_size,
                         sk_search_result *result,
                         char *error, size_t error_size) {
    if (source_size > INT32_MAX) {
        set_error(error, error_size, "search result source exceeds tokenizer bound");
        return -1;
    }
    sk_match_location match = {.terms = terms};
    int tokenized = tokenizer->methods->xTokenize(
        tokenizer->instance, &match, FTS5_TOKENIZE_DOCUMENT,
        source, (int)source_size, NULL, 0, locate_match_token);
    if (tokenized != SQLITE_OK || !match.found || match.end > source_size) {
        set_error(error, error_size,
                  "search tokens do not match authoritative source");
        return -1;
    }
    if (match.end - match.start > SK_SEARCH_SNIPPET_LIMIT / 2U) {
        match.end = match.start + SK_SEARCH_SNIPPET_LIMIT / 2U;
        while (match.end > match.start
               && match.end < source_size
               && ((unsigned char)source[match.end] & 0xc0U) == 0x80U)
            match.end--;
        if (match.end == match.start) {
            set_error(error, error_size, "cannot bound matched source token");
            return -1;
        }
    }
    size_t line_start = match.start;
    while (line_start > 0 && source[line_start - 1U] != '\n') line_start--;
    size_t line_end = match.end;
    while (line_end < source_size && source[line_end] != '\n') line_end++;
    size_t start = line_start;
    size_t end = line_end;
    if (end - start > SK_SEARCH_SNIPPET_LIMIT) {
        start = match.start > 80U ? match.start - 80U : line_start;
        if (start < line_start) start = line_start;
        while (start < match.start
               && ((unsigned char)source[start] & 0xc0U) == 0x80U) start++;
        end = start + SK_SEARCH_SNIPPET_LIMIT;
        if (end > line_end) end = line_end;
        while (end > match.end && end < source_size
               && ((unsigned char)source[end] & 0xc0U) == 0x80U) end--;
        if (end < match.end) end = match.end;
    }
    if (end < start || end - start > SK_SEARCH_SNIPPET_LIMIT
        || match.start < start || match.end > end) {
        set_error(error, error_size, "cannot bound authoritative search snippet");
        return -1;
    }
    char *snippet = malloc(end - start + 1U);
    if (!snippet) return -1;
    memcpy(snippet, source + start, end - start);
    snippet[end - start] = '\0';
    result->snippet_start_byte = start;
    result->snippet_end_byte = end;
    result->match_start_byte = match.start;
    result->match_end_byte = match.end;
    result->snippet = snippet;
    return 0;
}

static int note_index_for_id(const sk_vault *vault, const char *id,
                             size_t *index_out) {
    size_t low = 0;
    size_t high = vault->note_count;
    while (low < high) {
        size_t middle = low + (high - low) / 2U;
        int order = strcmp(vault->notes[middle].id, id);
        if (order < 0) low = middle + 1U;
        else high = middle;
    }
    if (low >= vault->note_count || strcmp(vault->notes[low].id, id) != 0) return -1;
    *index_out = low;
    return 0;
}

void sk_search_response_free(sk_search_response *response) {
    if (!response) return;
    for (size_t index = 0; index < response->result_count; index++)
        free(response->results[index].snippet);
    free(response->results);
    free(response->query);
    memset(response, 0, sizeof(*response));
}

int sk_search_execute(const sk_vault *vault, const char *query, size_t limit,
                      sk_search_index_mode mode, sk_search_response *response,
                      char *error, size_t error_size) {
    if (!vault || !query || !response || limit == 0
        || limit > SK_SEARCH_RESULT_LIMIT) {
        set_error(error, error_size, "invalid bounded search request");
        return -1;
    }
    memset(response, 0, sizeof(*response));
    sqlite3 *database = NULL;
    if (prepare_database(vault, mode, &database, &response->stats,
                         error, error_size) != 0) return -1;
    sk_tokenizer tokenizer;
    if (tokenizer_open(database, &tokenizer, error, error_size) != 0) {
        sqlite3_close(database);
        return -1;
    }
    sk_query_terms terms;
    char *expression = NULL;
    if (query_terms(&tokenizer, query, &terms, &expression,
                    error, error_size) != 0) goto fail;
    response->query = strdup(query);
    response->limit = limit;
    response->results = calloc(limit, sizeof(*response->results));
    if (!response->query || !response->results) goto fail;

    sqlite3_stmt *count = NULL;
    if (sqlite3_prepare_v2(database,
            "SELECT count(*) FROM search WHERE search MATCH ?1",
            -1, &count, NULL) != SQLITE_OK
        || bind_text(count, 1, expression, strlen(expression)) != SQLITE_OK
        || sqlite3_step(count) != SQLITE_ROW
        || sqlite3_column_type(count, 0) != SQLITE_INTEGER) {
        if (count) sqlite3_finalize(count);
        set_error(error, error_size, "cannot count bounded search matches");
        goto fail;
    }
    sqlite3_int64 matches = sqlite3_column_int64(count, 0);
    int count_final = sqlite3_step(count);
    sqlite3_finalize(count);
    if (matches < 0 || (uint64_t)matches > vault->note_count
        || count_final != SQLITE_DONE) {
        set_error(error, error_size, "search match count is invalid");
        goto fail;
    }
    response->total_matches = (size_t)matches;

    sqlite3_stmt *select = NULL;
    if (sqlite3_prepare_v2(database,
            "SELECT d.id,d.source_sha256,d.source_bytes,d.searchable "
            "FROM search JOIN documents d ON d.rowid=search.rowid "
            "WHERE search MATCH ?1 "
            "ORDER BY bm25(search),d.id COLLATE BINARY LIMIT ?2",
            -1, &select, NULL) != SQLITE_OK
        || bind_text(select, 1, expression, strlen(expression)) != SQLITE_OK
        || sqlite3_bind_int64(select, 2, (sqlite3_int64)limit) != SQLITE_OK) {
        if (select) sqlite3_finalize(select);
        set_error(error, error_size, "cannot prepare bounded search results");
        goto fail;
    }
    int step = SQLITE_ROW;
    while ((step = sqlite3_step(select)) == SQLITE_ROW) {
        if (response->result_count >= limit
            || sqlite3_column_type(select, 0) != SQLITE_TEXT
            || sqlite3_column_type(select, 1) != SQLITE_TEXT
            || sqlite3_column_type(select, 2) != SQLITE_INTEGER
            || sqlite3_column_type(select, 3) != SQLITE_INTEGER) {
            set_error(error, error_size, "derived search result row is invalid");
            sqlite3_finalize(select);
            goto fail;
        }
        const char *id = (const char *)sqlite3_column_text(select, 0);
        const char *hash = (const char *)sqlite3_column_text(select, 1);
        sqlite3_int64 bytes = sqlite3_column_int64(select, 2);
        int searchable = sqlite3_column_int(select, 3);
        size_t note_index = 0;
        if (!id || !hash || bytes < 0 || searchable != 1
            || note_index_for_id(vault, id, &note_index) != 0
            || strcmp(hash, vault->notes[note_index].source_sha256) != 0
            || (uint64_t)bytes != vault->notes[note_index].source_bytes) {
            set_error(error, error_size,
                      "search result does not match authoritative inventory");
            sqlite3_finalize(select);
            goto fail;
        }
        sk_search_result *result = &response->results[response->result_count];
        result->note_index = note_index;
        result->rank = response->result_count + 1U;
        char *source = NULL;
        size_t source_size = 0;
        if (sk_note_read_source(vault, note_index, &source, &source_size,
                                error, error_size) != 0
            || !source_searchable(source, source_size)
            || build_snippet(&tokenizer, &terms, source, source_size,
                             result, error, error_size) != 0) {
            free(source);
            sqlite3_finalize(select);
            goto fail;
        }
        free(source);
        response->result_count++;
    }
    sqlite3_finalize(select);
    if (step != SQLITE_DONE
        || response->result_count > response->total_matches
        || response->result_count > limit) {
        set_error(error, error_size, "bounded search results are incomplete");
        goto fail;
    }
    free(expression);
    tokenizer_close(&tokenizer);
    if (sqlite3_close(database) != SQLITE_OK) {
        set_error(error, error_size, "cannot close derived search database");
        sk_search_response_free(response);
        return -1;
    }
    return 0;

fail:
    free(expression);
    tokenizer_close(&tokenizer);
    sqlite3_close(database);
    sk_search_response_free(response);
    if (error && error_size && !error[0])
        set_error(error, error_size, "cannot complete bounded full-text search");
    return -1;
}
