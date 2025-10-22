cmake_minimum_required(VERSION 3.14)
project(scraper C)

set(CMAKE_C_STANDARD 11)
set(CMAKE_BUILD_TYPE Release)

# === Пути к TDLib ===
set(TD_DIR "${CMAKE_SOURCE_DIR}/td")
set(TD_BUILD_DIR "${TD_DIR}/build")

# === Найти TDJSON ===
find_library(TDJSON_LIB
    NAMES tdjson
    PATHS ${TD_BUILD_DIR}
    NO_DEFAULT_PATH
    REQUIRED
)

find_path(TD_INCLUDE_DIR
    NAMES td/telegram/td_json_client.h
    PATHS ${TD_DIR}
    NO_DEFAULT_PATH
    REQUIRED
)

# === Найти hiredis (Redis) ===
find_library(HIREDIS_LIB
    NAMES hiredis
    REQUIRED
)

find_path(HIREDIS_INCLUDE_DIR
    NAMES hiredis/hiredis.h
    REQUIRED
)

# === Исходники ===
set(SOURCES
    scrapper.c
    td_message_parser.c
    save_parsed_message.c
    redis_utils.c  
)

# === Цель ===
add_executable(scraper ${SOURCES})

# === Заголовки ===
target_include_directories(scraper PRIVATE
    ${TD_INCLUDE_DIR}
    ${HIREDIS_INCLUDE_DIR}
)

# === Линковка ===
target_link_libraries(scraper
    ${TDJSON_LIB}
    ${HIREDIS_LIB}
    pthread
    dl
    m
)