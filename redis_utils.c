// redis_utils.c
#include "redis_utils.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

redis_client_t* redis_connect(const char* host, int port) {
    redisContext* ctx = redisConnect(host, port);
    if (!ctx || ctx->err) {
        if (ctx) {
            fprintf(stderr, "❌ Redis error: %s\n", ctx->errstr);
            redisFree(ctx);
        } else {
            fprintf(stderr, "❌ Cannot allocate Redis context\n");
        }
        return NULL;
    }
    redis_client_t* client = malloc(sizeof(redis_client_t));
    client->ctx = ctx;
    return client;
}

void redis_disconnect(redis_client_t* client) {
    if (client && client->ctx) {
        redisFree(client->ctx);
        free(client);
    }
}

int redis_key_exists(redis_client_t* client, const char* key) {
    redisReply* reply = redisCommand(client->ctx, "EXISTS %s", key);
    if (!reply) return 0;
    int exists = (reply->type == REDIS_REPLY_INTEGER && reply->integer == 1);
    freeReplyObject(reply);
    return exists;
}

int redis_setex(redis_client_t* client, const char* key, const char* value, int ttl_sec) {
    redisReply* reply = redisCommand(client->ctx, "SETEX %s %d %s", key, ttl_sec, value);
    if (!reply) return -1;
    int ok = (reply->type == REDIS_REPLY_STATUS && strcmp(reply->str, "OK") == 0);
    freeReplyObject(reply);
    return ok ? 0 : -1;
}

char* redis_get(redis_client_t* client, const char* key) {
    redisReply* reply = redisCommand(client->ctx, "GET %s", key);
    if (!reply || reply->type != REDIS_REPLY_STRING) {
        if (reply) freeReplyObject(reply);
        return NULL;
    }
    char* result = strdup(reply->str);
    freeReplyObject(reply);
    return result;
}

int redis_lpush(redis_client_t* client, const char* key, const char* value) {
    redisReply* reply = redisCommand(client->ctx, "LPUSH %s %s", key, value);
    if (!reply) return -1;
    freeReplyObject(reply);
    return 0;
}