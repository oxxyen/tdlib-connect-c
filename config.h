// config.h
#ifndef CONFIG_H
#define CONFIG_H

// === API Credentials ===
#include <time.h>
static const char* API_ID = "";           // Telegram Desktop
static const char* API_HASH = "";

// === Phone & Auth ===
static char PHONE_NUMBER[32] = "";

// === Bot for Notifications (optional) ===
static const char* BOT_TOKEN = "";
static const char* TARGET_CHANNEL = ""; // ID канала для уведомлений

// === Channels to Monitor (IT-focused) ===
static const char* MONITORED_CHANNELS[] = {
    "@telegram",          // Официальный канал Telegram
    "@linux",             // Linux новости
    "@python_news",       // Python
    "@devops",            // DevOps
    "@ai_news",           // AI / ML
    "@rustlang",          // Rust
    "@golang",            // Go
    "@javascript",        // JavaScript
    "@web3news",          // Web3 / Blockchain
    "@cybersecurity",     // Кибербезопасность
    NULL                  // Завершающий NULL
};

// === Paths ===
static const char* DATA_DIR = "data";
static const char* LOGS_DIR = "logs";
static const char* SESSION_DIR = "tdlib-db";

// === Logging ===
static int LOG_LEVEL = 3; // 0=off, 1=error, 2=warn, 3=info, 4=debug

#endif