//* scrapper.c
#include <signal.h>
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <pthread.h>
#include <dlfcn.h>
#include <termios.h>
#include <ctype.h>
#include <errno.h>
#include <time.h>
#include <sys/stat.h>
#include <sys/types.h>

//* === External headers ===
#include "td_message_parser.h"
#include "redis_utils.h"

//* === Configuration ===
#include "config.h"

//* === Redis ===
static redis_client_t* g_redis = NULL;
#define REDIS_HOST "" //* HOST REDIS(IP)
#define REDIS_PORT  //* PORT REDIS

//* === TDLib Function Pointers ===
static void* (*td_create)(void);
static void (*td_destroy)(void* client);
static const char* (*td_receive)(void* client, double timeout);
static void (*td_send)(void* client, const char* request);

//* === Global state ===
static void* g_client = NULL;
static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;

//* === Function prototypes ===
static int ensure_dir(const char* path);
static int secure_input(char* buffer, size_t size, int hide_input);
static char* json_escape(const char* input);
static void send_to_telegram(const char* message);
static void log_message(int level, const char* msg);
static long long extract_int_value(const char* json, const char* key);
static void handle_update(const char* update_json, void* client);
static void* receiver_thread(void* arg);
static void subscribe_to_channels(void);

//* === Helper: Create directory if not exists ===
static int ensure_dir(const char* path) {
    if (!path) return -1;
    struct stat st;
    if (stat(path, &st) == 0) {
        return S_ISDIR(st.st_mode) ? 0 : -1;
    }
    return (mkdir(path, 0755) == 0) ? 0 : -1;
}

//* === Helper: Secure input ===
static int secure_input(char* buffer, size_t size, int hide_input) {
    if (!buffer || size == 0) return 0;
    struct termios old_term, new_term;
    if (tcgetattr(STDIN_FILENO, &old_term) != 0) return 0;
    new_term = old_term;
    if (hide_input) new_term.c_lflag &= ~ECHO;
    if (tcsetattr(STDIN_FILENO, TCSANOW, &new_term) != 0) return 0;

    char* result = fgets(buffer, (int)size, stdin);
    tcsetattr(STDIN_FILENO, TCSANOW, &old_term);

    if (!result) return 0;
    buffer[strcspn(buffer, "\n")] = '\0';
    if (hide_input) printf("\n");
    return 1;
}

//* === Helper: Escape JSON string ===
static char* json_escape(const char* input) {
    if (!input) return NULL;
    size_t len = strlen(input);
    char* escaped = malloc(len * 6 + 1);
    if (!escaped) return NULL;

    char* p = escaped;
    for (const char* s = input; *s; s++) {
        switch (*s) {
            case '"':  *p++ = '\\'; *p++ = '"';  break;
            case '\\': *p++ = '\\'; *p++ = '\\'; break;
            case '\n': *p++ = '\\'; *p++ = 'n';  break;
            case '\r': *p++ = '\\'; *p++ = 'r';  break;
            case '\t': *p++ = '\\'; *p++ = 't';  break;
            default:   *p++ = *s; break;
        }
    }
    *p = '\0';
    return escaped;
}

//* === Telegram notification via curl (fallback) ===
static void send_to_telegram(const char* message) {
    if (!message || !BOT_TOKEN[0] || !TARGET_CHANNEL[0]) return;

    char* escaped = json_escape(message);
    if (!escaped) return;

    char* payload = NULL;
    if (asprintf(&payload, "{\"chat_id\":\"%s\",\"text\":\"%s\",\"parse_mode\":\"HTML\"}",
                 TARGET_CHANNEL, escaped) == -1) {
        free(escaped);
        return;
    }
    free(escaped);

    char* cmd = NULL;
    if (asprintf(&cmd, "curl -s -X POST 'https://*api.telegram.org/bot%s/sendMessage' "
                 "-H 'Content-Type: application/json' -d '%s' > /dev/null",
                 BOT_TOKEN, payload) == -1) {
        free(payload);
        return;
    }
    free(payload);

    system(cmd);
    free(cmd);
}

//* === Log to file ===
static void log_message(int level, const char* msg) {
    if (level > LOG_LEVEL || !msg) return;

    time_t now = time(NULL);
    struct tm* t = localtime(&now);
    char date_str[16], time_str[32], log_path[256];
    strftime(date_str, sizeof(date_str), "%Y-%m-%d", t);
    strftime(time_str, sizeof(time_str), "%Y-%m-%d %H:%M:%S", t);
    snprintf(log_path, sizeof(log_path), "%s/%s.log", LOGS_DIR, date_str);

    ensure_dir(LOGS_DIR);
    FILE* f = fopen(log_path, "a");
    if (!f) return;

    const char* level_str = "UNKNOWN";
    switch (level) {
        case 1: level_str = "ERROR"; break;
        case 2: level_str = "WARN";  break;
        case 3: level_str = "INFO";  break;
        case 4: level_str = "DEBUG"; break;
    }

    fprintf(f, "[%s] [%s] %s\n", time_str, level_str, msg);
    fclose(f);
}

//* === Helper: Extract integer from JSON string ===
static long long extract_int_value(const char* json, const char* key) {
    if (!json || !key) return 0;
    const char* p = strstr(json, key);
    if (!p) return 0;
    p += strlen(key);
    while (*p && (*p == ' ' || *p == ':')) p++;
    if (*p == '"') p++;
    char* end;
    return strtoll(p, &end, 10);
}

//* === Handle TDLib updates ===
static void handle_update(const char* update_json, void* client) {
    if (!update_json || !client) return;

    //* === New message handling ===
    if (strstr(update_json, "\"@type\":\"updateNewMessage\"")) {
        long long message_id = extract_int_value(update_json, "\"id\":");
        if (message_id <= 0) {
            log_message(2, "Не удалось извлечь message_id");
            return;
        }

        //* Deduplication
        if (g_redis) {
            char key[64];
            snprintf(key, sizeof(key), "msg:%lld", message_id);
            if (redis_key_exists(g_redis, key)) {
                log_message(3, "Пропуск: дубликат message_id");
                return;
            }
        }

        td_message_t msg;
        if (parse_td_update(update_json, &msg) != 0) {
            log_message(1, "Ошибка парсинга сообщения");
            return;
        }

        //* Send to Redis queue for Node.js processor
        if (g_redis) {
            char json_payload[4096];
            int len = snprintf(json_payload, sizeof(json_payload),
                "{\"timestamp\":%lld,\"chat_id\":%lld,\"chat_title\":\"%s\","
                "\"url\":\"%s\",\"text\":\"%s\",\"forwarded_from\":\"%s\"}",
                (long long)msg.date,
                msg.chat_id,
                msg.chat_title,
                msg.has_url ? msg.url : "",
                msg.text,
                msg.forwarded_from
            );

            if (len > 0 && len < (int)sizeof(json_payload)) {
                if (redis_lpush(g_redis, "queue:messages", json_payload) == 0) {
                    log_message(3, "Сообщение отправлено в Redis очередь");
                } else {
                    log_message(2, "Ошибка отправки в Redis очередь");
                }
            }
        }

        //* Mark as processed (30 days)
        if (g_redis) {
            char key[64];
            snprintf(key, sizeof(key), "msg:%lld", message_id);
            redis_setex(g_redis, key, "1", 2592000);
        }

        return;
    }

    //* === Authorization: SMS code ===
    if (strstr(update_json, "\"@type\":\"authorizationStateWaitCode\"")) {
        printf("\n📱 Введите SMS-код (5–6 цифр): ");
        char code[16] = {0};
        if (secure_input(code, sizeof(code), 0)) {
            size_t len = strlen(code);
            if (len >= 5 && len <= 6) {
                int valid = 1;
                for (size_t i = 0; i < len; i++) {
                    if (!isdigit((unsigned char)code[i])) { valid = 0; break; }
                }
                if (valid) {
                    char request[128];
                    snprintf(request, sizeof(request),
                        "{\"@type\":\"checkAuthenticationCode\",\"code\":\"%s\"}", code);
                    td_send(client, request);
                    printf("✅ Код отправлен.\n");
                    return;
                }
            }
            printf("❌ Неверный формат кода.\n");
        }
    }

    //* === Authorization: 2FA password ===
    if (strstr(update_json, "\"@type\":\"authorizationStateWaitPassword\"")) {
        const char* hint_start = strstr(update_json, "\"password_hint\":\"");
        if (hint_start) {
            const char* hint = hint_start + 17;
            const char* hint_end = strchr(hint, '"');
            if (hint_end && hint_end > hint) {
                char hint_str[128] = {0};
                size_t hint_len = (size_t)(hint_end - hint);
                if (hint_len >= sizeof(hint_str)) hint_len = sizeof(hint_str) - 1;
                memcpy(hint_str, hint, hint_len);
                printf("\n🔐 Требуется пароль 2FA. Подсказка: %s\n", hint_str);
            }
        }
        printf("Введите пароль 2FA: ");
        char password[256] = {0};
        if (secure_input(password, sizeof(password), 1)) {
            char request[512];
            snprintf(request, sizeof(request),
                "{\"@type\":\"checkAuthenticationPassword\",\"password\":\"%s\"}", password);
            td_send(client, request);
            printf("✅ Пароль отправлен.\n");
        }
    }
}

//* === Receiver thread ===
static void* receiver_thread(void* arg) {
    void* client = arg;
    while (1) {
        const char* update = td_receive(client, 1.0);
        if (update) {
            handle_update(update, client);
        }
    }
    return NULL;
}

//* === Subscribe to monitored channels ===
static void subscribe_to_channels(void) {
    for (int i = 0; MONITORED_CHANNELS[i]; i++) {
        const char* username = MONITORED_CHANNELS[i];
        char request[256];
        snprintf(request, sizeof(request),
            "{\"@type\":\"searchPublicChat\",\"username\":\"%s\"}",
            username[0] == '@' ? username + 1 : username
        );
        td_send(g_client, request);
        printf("🔍 Поиск канала: %s\n", username);
    }
}

//* === Signal handler for graceful shutdown ===
static void signal_handler(int sig) {
    printf("\n🛑 Получен сигнал %d. Завершение...\n", sig);
    if (g_redis) {
        redis_disconnect(g_redis);
        g_redis = NULL;
    }
    if (g_client) {
        td_destroy(g_client);
        g_client = NULL;
    }
    exit(EXIT_SUCCESS);
}

//* === Main ===
int main(int argc, char* argv[]) {
    if (argc > 1) {
        strncpy(PHONE_NUMBER, argv[1], sizeof(PHONE_NUMBER) - 1);
        PHONE_NUMBER[sizeof(PHONE_NUMBER) - 1] = '\0';
    }

    signal(SIGINT, signal_handler);
    signal(SIGTERM, signal_handler);

    //* Initialize Redis
    g_redis = redis_connect(REDIS_HOST, REDIS_PORT);
    if (!g_redis) {
        fprintf(stderr, "⚠️  Redis недоступен. Продолжаю без очереди.\n");
    }

    //* Ensure directories
    ensure_dir(DATA_DIR);
    ensure_dir(LOGS_DIR);
    ensure_dir(SESSION_DIR);

    //* Load TDLib
    void* lib = dlopen("libtdjson.so", RTLD_LAZY);
    if (!lib) {
        fprintf(stderr, "❌ dlopen(libtdjson.so): %s\n", dlerror());
        return EXIT_FAILURE;
    }

#define LOAD_SYM(dest, name) do { \
        dest = dlsym(lib, #name); \
        if (!dest) { \
            fprintf(stderr, "❌ Символ отсутствует: %s\n", #name); \
            dlclose(lib); \
            return EXIT_FAILURE; \
        } \
    } while(0)

    LOAD_SYM(td_create,   td_json_client_create);
    LOAD_SYM(td_destroy,  td_json_client_destroy);
    LOAD_SYM(td_receive,  td_json_client_receive);
    LOAD_SYM(td_send,     td_json_client_send);

    g_client = td_create();
    if (!g_client) {
        fprintf(stderr, "❌ Не удалось создать TDLib клиент\n");
        dlclose(lib);
        return EXIT_FAILURE;
    }

    //* TDLib setup
    char set_log[64];
    snprintf(set_log, sizeof(set_log), "{\"@type\":\"setLogVerbosityLevel\",\"new_verbosity_level\":%d}", LOG_LEVEL);
    td_send(g_client, set_log);

    char params[1024];
    int len = snprintf(params, sizeof(params),
        "{\"@type\":\"setTdlibParameters\","
        "\"database_directory\":\"%s\","
        "\"use_message_database\":true,"
        "\"use_secret_chats\":false,"
        "\"api_id\":%s,"
        "\"api_hash\":\"%s\","
        "\"system_language_code\":\"ru\","
        "\"device_model\":\"Linux\","
        "\"application_version\":\"2.0\"}",
        SESSION_DIR, API_ID, API_HASH
    );
    if (len < 0 || (size_t)len >= sizeof(params)) {
        fprintf(stderr, "❌ Ошибка формирования параметров TDLib\n");
        td_destroy(g_client);
        dlclose(lib);
        return EXIT_FAILURE;
    }
    td_send(g_client, params);

    //* Send phone number
    char auth_req[128];
    snprintf(auth_req, sizeof(auth_req),
        "{\"@type\":\"setAuthenticationPhoneNumber\",\"phone_number\":\"%s\"}",
        PHONE_NUMBER);
    td_send(g_client, auth_req);
    printf("📞 Отправлен запрос на %s\n", PHONE_NUMBER);

    //* Start receiver
    pthread_t receiver_thr;
    if (pthread_create(&receiver_thr, NULL, receiver_thread, g_client) != 0) {
        fprintf(stderr, "❌ Не удалось запустить поток приёма\n");
        td_destroy(g_client);
        dlclose(lib);
        return EXIT_FAILURE;
    }

    //* Subscribe to channels
    sleep(5);
    subscribe_to_channels();

    //* Keep alive
    while (1) {
        sleep(10);
    }

    //* Unreachable due to infinite loop, but kept for clarity
    pthread_join(receiver_thr, NULL);
    if (g_redis) redis_disconnect(g_redis);
    td_destroy(g_client);
    dlclose(lib);
    return EXIT_SUCCESS;
}