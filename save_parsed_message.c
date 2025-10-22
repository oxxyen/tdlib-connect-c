// save_parsed_message.c
#include "td_message_parser.h"
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <sys/stat.h>

// Генерация имени файла: parsed/2025-10-23_14-30-00_ChatName.json
static void generate_filename(const td_message_t* msg, char* filename, size_t size) {
    time_t now = time(NULL);
    struct tm* t = localtime(&now);
    char timestamp[32];
    strftime(timestamp, sizeof(timestamp), "%Y-%m-%d_%H-%M-%S", t);

    // Очистка названия чата от недопустимых символов
    char clean_title[128];
    size_t j = 0;
    for (size_t i = 0; i < strlen(msg->chat_title) && j < sizeof(clean_title) - 1; i++) {
        char c = msg->chat_title[i];
        if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
            (c >= '0' && c <= '9') || c == '_' || c == '-' || c == ' ') {
            clean_title[j++] = (c == ' ') ? '_' : c;
        }
    }
    clean_title[j] = '\0';
    if (j == 0) strcpy(clean_title, "unknown");

    snprintf(filename, size, "parsed/%s_%s.json", timestamp, clean_title);
}

int ensure_parsed_dir() {
    
}

int save_message_to_json_file(const td_message_t* msg) {
    if (!msg) return -1;
    if (ensure_parsed_dir() != 0) return -1;

    char filename[256];
    generate_filename(msg, filename, sizeof(filename));

    FILE* f = fopen(filename, "w");
    if (!f) return -1;

    // Экранирование текста для JSON
    char escaped_text[4096] = {0};
    size_t i = 0, j = 0;
    while (msg->text[i] && j < sizeof(escaped_text) - 6) {
        switch (msg->text[i]) {
            case '"':  strcpy(escaped_text + j, "\\\""); j += 2; break;
            case '\\': strcpy(escaped_text + j, "\\\\"); j += 2; break;
            case '\n': strcpy(escaped_text + j, "\\n");  j += 2; break;
            case '\r': strcpy(escaped_text + j, "\\r");  j += 2; break;
            case '\t': strcpy(escaped_text + j, "\\t");  j += 2; break;
            default:   escaped_text[j++] = msg->text[i]; break;
        }
        i++;
    }
    escaped_text[j] = '\0';

    char escaped_url[512] = {0};
    if (msg->has_url) {
        i = j = 0;
        while (msg->url[i] && j < sizeof(escaped_url) - 6) {
            if (msg->url[i] == '"' || msg->url[i] == '\\') {
                escaped_url[j++] = '\\';
            }
            escaped_url[j++] = msg->url[i++];
        }
        escaped_url[j] = '\0';
    }

    fprintf(f, "{\n");
    fprintf(f, "  \"timestamp\": %lld,\n", (long long)msg->date);
    fprintf(f, "  \"chat_id\": %lld,\n", msg->chat_id);
    fprintf(f, "  \"chat_title\": \"%s\",\n", msg->chat_title);
    if (msg->has_url) {
        fprintf(f, "  \"url\": \"%s\",\n", escaped_url);
    }
    fprintf(f, "  \"text\": \"%s\",\n", escaped_text);
    fprintf(f, "  \"view_count\": %d,\n", msg->view_count);
    fprintf(f, "  \"forwarded_from\": \"%s\"\n", msg->forwarded_from);
    fprintf(f, "}\n");

    fclose(f);
    printf("✅ Сохранено: %s\n", filename);
    return 0;
}