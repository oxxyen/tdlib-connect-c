// td_message_parser.c
#include "td_message_parser.h"
#include <string.h>
#include <stdlib.h>
#include <stdio.h>
#include <sys/stat.h>
#include <hiredis/hiredis.h>

// Вспомогательная: создать папку, если не существует
static int ensure_parsed_dir(void) {
    struct stat st;
    if (stat("parsed", &st) == 0) {
        return S_ISDIR(st.st_mode) ? 0 : -1;
    }
    return mkdir("parsed", 0755);
}

// Вспомогательная: извлечь число
static long long extract_int_value(const char* json, const char* key) {
    const char* p = strstr(json, key);
    if (!p) return 0;
    p += strlen(key);
    while (*p && (*p == ' ' || *p == ':')) p++;
    if (*p == '"') p++;
    char* end;
    return strtoll(p, &end, 10);
}

// Вспомогательная: извлечь строку в буфер
static void extract_string_value(const char* json, const char* key, char* out, size_t size) {
    if (!json || !key || !out || size == 0) {
        if (out && size > 0) out[0] = '\0';
        return;
    }
    const char* p = strstr(json, key);
    if (!p) { out[0] = '\0'; return; }
    p += strlen(key);
    while (*p && (*p == ' ' || *p == ':')) p++;
    if (*p == '"') p++;
    size_t i = 0;
    while (*p && *p != '"' && i < size - 1) {
        if (*p == '\\' && *(p + 1) == 'u') {
            out[i++] = *p++;
            if (i < size - 1) out[i++] = *p++;
            if (i < size - 1) out[i++] = *p++;
            if (i < size - 1) out[i++] = *p++;
            if (i < size - 1) out[i++] = *p++;
        } else {
            out[i++] = *p++;
        }
    }
    out[i] = '\0';
}

// Извлечь URL из entities
static void extract_url(const char* json, const char* full_text, char* url, size_t url_size, int* has_url) {
    *has_url = 0;
    const char* entities = strstr(json, "\"entities\":[");
    if (!entities) return;

    const char* entity = strchr(entities, '{');
    if (!entity) return;

    if (!strstr(entity, "\"@type\":\"textEntityTypeUrl\"")) return;

    long long offset = extract_int_value(entity, "\"offset\":");
    long long length = extract_int_value(entity, "\"length\":");

    if (offset == 0 && length > 0 && length < (long long)url_size) {
        strncpy(url, full_text, (size_t)length);
        url[length] = '\0';
        *has_url = 1;
    }
}

int parse_td_update(const char* json, td_message_t* out) {
    if (!json || !out) return -1;
    memset(out, 0, sizeof(td_message_t));
    strncpy(out->chat_title, "unknown", sizeof(out->chat_title) - 1);
    strncpy(out->forwarded_from, "none", sizeof(out->forwarded_from) - 1);

    if (!strstr(json, "\"@type\":\"updateNewMessage\"")) return -1;

    out->chat_id = extract_int_value(json, "\"chat_id\":");
    if (out->chat_id == 0) return -1;

    out->date = (time_t)extract_int_value(json, "\"date\":");
    out->view_count = (int)extract_int_value(json, "\"view_count\":");

    extract_string_value(json, "\"author_signature\":\"", out->forwarded_from, sizeof(out->forwarded_from));

    // Попытка найти title в message
    const char* msg = strstr(json, "\"message\":{");
    if (msg) extract_string_value(msg, "\"title\":\"", out->chat_title, sizeof(out->chat_title));

    extract_string_value(json, "\"text\":\"", out->text, sizeof(out->text));
    if (out->text[0] == '\0') return -1;

    extract_url(json, out->text, out->url, sizeof(out->url), &out->has_url);

    // Удалить URL из начала текста
    if (out->has_url) {
        size_t skip = strlen(out->url);
        while (skip < sizeof(out->text) && out->text[skip] == ' ') skip++;
        memmove(out->text, out->text + skip, sizeof(out->text) - skip);
    }

    return 0;
}

// --- Redis integration (Senior approach) ---
#include <hiredis/hiredis.h>

void* redis_init(const char* host, int port) {
    if (!host) host = "127.0.0.1";
    if (port <= 0) port = 6379;

    redisContext* ctx = redisConnect(host, port);
    if (!ctx || ctx->err) {
        fprintf(stderr, "❌ Redis error: %s\n", ctx ? ctx->errstr : "OOM");
        if (ctx) redisFree(ctx);
        return NULL;
    }
    printf("✅ Подключено к Redis %s:%d\n", host, port);
    return ctx;
}

void redis_destroy(void* ctx) {
    if (ctx) redisFree((redisContext*)ctx);
}

int redis_save_if_new(void* redis_ctx, const td_message_t* msg, long long message_id) {
    if (!redis_ctx || !msg || message_id <= 0) return -1;

    redisContext* ctx = (redisContext*)redis_ctx;

    // Key: "seen:{chat_id}:{message_id}"
    char key[128];
    snprintf(key, sizeof(key), "seen:%lld:%lld", msg->chat_id, message_id);

    // Check
    redisReply* reply = redisCommand(ctx, "EXISTS %s", key);
    if (!reply || ctx->err) goto fail;
    int exists = (reply->type == REDIS_REPLY_INTEGER && reply->integer == 1);
    freeReplyObject(reply);

    if (exists) return 1; // back

    // Save with TTL = 30 days (2592000 sec)
    reply = redisCommand(ctx, "SET %s 1 EX %d", key, 2592000);
    if (!reply || ctx->err) goto fail;
    freeReplyObject(reply);

    return 0; // new message

fail:
    if (reply) freeReplyObject(reply);
    fprintf(stderr, "❌ Redis command failed: %s\n", ctx->errstr);
    return -1;
}