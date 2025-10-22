// td_message_parser.h
#ifndef TD_MESSAGE_PARSER_H
#define TD_MESSAGE_PARSER_H

#include <time.h>
#include <stddef.h>

typedef struct {
    long long chat_id;
    char chat_title[128];
    time_t date;
    char text[2048];           // caption для фото, текст для сообщения
    char url[256];
    int view_count;
    char forwarded_from[128];
    int has_url;
    int is_photo;              // новое: 1 если фото
    char photo_id[64];         // новое: ID фото в TDLib
} td_message_t;

// Парсит JSON-обновление от TDLib
int parse_td_update(const char* json, td_message_t* out);

// Сохраняет сообщение в JSON-файл в папке `parsed/`
int save_message_to_json_file(const td_message_t* msg);

#endif