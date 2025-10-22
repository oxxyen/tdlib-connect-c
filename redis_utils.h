// redis_utils.h
#ifndef REDIS_UTILS_H
#define REDIS_UTILS_H

#include <hiredis/hiredis.h>

typedef struct {
    redisContext* ctx;
} redis_client_t;

// Инициализация подключения
redis_client_t* redis_connect(const char* host, int port);

// Закрытие
void redis_disconnect(redis_client_t* client);

// Проверить, существует ли ключ
int redis_key_exists(redis_client_t* client, const char* key);

// Установить строку с TTL (в секундах)
int redis_setex(redis_client_t* client, const char* key, const char* value, int ttl_sec);

// Получить строку
char* redis_get(redis_client_t* client, const char* key);

int redis_lpush(redis_client_t* client, const char* key, const char* value);

#endif